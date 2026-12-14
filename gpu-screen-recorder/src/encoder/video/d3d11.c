#ifdef _WIN32

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>

#include "../../../include/encoder/video/d3d11.h"
#include "../../../include/egl.h"
#include "../../../include/utils.h"
#include "../../../include/log.h"

#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/mastering_display_metadata.h>

#include <stdlib.h>
#include <string.h>

#define LINESIZE_ALIGNMENT 4

typedef HRESULT (WINAPI *PFN_D3DCompile)(
    LPCVOID pSrcData, SIZE_T SrcDataSize, LPCSTR pSourceName,
    const D3D_SHADER_MACRO *pDefines, ID3DInclude *pInclude,
    LPCSTR pEntrypoint, LPCSTR pTarget, UINT Flags1, UINT Flags2,
    ID3DBlob **ppCode, ID3DBlob **ppErrorMsgs);

static const char *fullscreen_vs_hlsl =
    "struct VSOut { float4 pos : SV_Position; };\n"
    "VSOut main(uint id : SV_VertexID) {\n"
    "    VSOut o;\n"
    "    float2 uv = float2((id << 1) & 2, id & 2);\n"
    "    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);\n"
    "    return o;\n"
    "}\n";

static const char *copy_y_ps_hlsl =
    "Texture2D<float> srcTex : register(t0);\n"
    "float main(float4 pos : SV_Position) : SV_Target {\n"
    "    return srcTex.Load(int3((int)pos.x, (int)pos.y, 0));\n"
    "}\n";

static const char *copy_uv_ps_hlsl =
    "Texture2D<float2> srcTex : register(t0);\n"
    "float2 main(float4 pos : SV_Position) : SV_Target {\n"
    "    return srcTex.Load(int3((int)pos.x, (int)pos.y, 0));\n"
    "}\n";

typedef struct {
    gsr_video_encoder_d3d11_params params;
    gsr_video_encoder_texture_format texture_format;

    unsigned int target_textures[GSR_COLOR_CONVERSION_MAX_DESTINATION_TEXTURES];
    vec2i texture_sizes[GSR_COLOR_CONVERSION_MAX_DESTINATION_TEXTURES];

    /* Zero-copy D3D11 + WGL_NV_DX_interop2 state */
    bool zero_copy_active;
    AVBufferRef *hw_device_ctx;
    AVBufferRef *hw_frames_ctx;
    ID3D11Texture2D *interop_tex[2];
    ID3D11ShaderResourceView *interop_srv[2];
    GSR_WIN32_HANDLE interop_handles[2];
    bool interop_locked;

    HMODULE d3dcompiler_lib;
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps_y;
    ID3D11PixelShader *ps_uv;
    ID3D11RasterizerState *rs_state;
    ID3D11BlendState *blend_state;
    ID3D11DepthStencilState *ds_state;
} gsr_video_encoder_d3d11;

static gsr_destination_color d3d11_get_destination_color(const gsr_video_encoder_d3d11_params *params) {
    if(params->yuv444)
        return params->color_depth == GSR_COLOR_DEPTH_10_BITS ? GSR_DESTINATION_COLOR_YUV444P16 : GSR_DESTINATION_COLOR_YUV444P;
    return params->color_depth == GSR_COLOR_DEPTH_10_BITS ? GSR_DESTINATION_COLOR_P010 : GSR_DESTINATION_COLOR_NV12;
}

static bool init_d3d11_copy_shaders(gsr_video_encoder_d3d11 *self, ID3D11Device *dev) {
    self->d3dcompiler_lib = LoadLibraryA("d3dcompiler_47.dll");
    if(!self->d3dcompiler_lib)
        return false;

    PFN_D3DCompile compile_fn = (PFN_D3DCompile)(void*)GetProcAddress(self->d3dcompiler_lib, "D3DCompile");
    if(!compile_fn)
        return false;

    ID3DBlob *vs_blob = NULL, *psy_blob = NULL, *psuv_blob = NULL, *err = NULL;
    HRESULT hr = compile_fn(fullscreen_vs_hlsl, strlen(fullscreen_vs_hlsl), NULL, NULL, NULL, "main", "vs_4_0", 0, 0, &vs_blob, &err);
    if(err) { ID3D10Blob_Release(err); err = NULL; }
    if(FAILED(hr) || !vs_blob)
        return false;

    hr = compile_fn(copy_y_ps_hlsl, strlen(copy_y_ps_hlsl), NULL, NULL, NULL, "main", "ps_4_0", 0, 0, &psy_blob, &err);
    if(err) { ID3D10Blob_Release(err); err = NULL; }
    if(FAILED(hr) || !psy_blob) {
        ID3D10Blob_Release(vs_blob);
        return false;
    }

    hr = compile_fn(copy_uv_ps_hlsl, strlen(copy_uv_ps_hlsl), NULL, NULL, NULL, "main", "ps_4_0", 0, 0, &psuv_blob, &err);
    if(err) { ID3D10Blob_Release(err); err = NULL; }
    if(FAILED(hr) || !psuv_blob) {
        ID3D10Blob_Release(vs_blob);
        ID3D10Blob_Release(psy_blob);
        return false;
    }

    hr = ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vs_blob), ID3D10Blob_GetBufferSize(vs_blob), NULL, &self->vs);
    if(SUCCEEDED(hr))
        hr = ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psy_blob), ID3D10Blob_GetBufferSize(psy_blob), NULL, &self->ps_y);
    if(SUCCEEDED(hr))
        hr = ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psuv_blob), ID3D10Blob_GetBufferSize(psuv_blob), NULL, &self->ps_uv);

    ID3D10Blob_Release(vs_blob);
    ID3D10Blob_Release(psy_blob);
    ID3D10Blob_Release(psuv_blob);

    if(FAILED(hr))
        return false;

    D3D11_RASTERIZER_DESC rsd;
    memset(&rsd, 0, sizeof(rsd));
    rsd.FillMode = D3D11_FILL_SOLID;
    rsd.CullMode = D3D11_CULL_NONE;
    rsd.DepthClipEnable = FALSE;
    ID3D11Device_CreateRasterizerState(dev, &rsd, &self->rs_state);

    D3D11_BLEND_DESC bsd;
    memset(&bsd, 0, sizeof(bsd));
    bsd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    ID3D11Device_CreateBlendState(dev, &bsd, &self->blend_state);

    D3D11_DEPTH_STENCIL_DESC dsd;
    memset(&dsd, 0, sizeof(dsd));
    dsd.DepthEnable = FALSE;
    ID3D11Device_CreateDepthStencilState(dev, &dsd, &self->ds_state);

    return self->vs && self->ps_y && self->ps_uv;
}

static void d3d11_release_zero_copy(gsr_video_encoder_d3d11 *self) {
    gsr_egl *egl = self->params.egl;
    if(self->interop_locked && egl && egl->wgl_dx_device && egl->wglDXUnlockObjectsNV) {
        egl->wglDXUnlockObjectsNV(egl->wgl_dx_device, 2, self->interop_handles);
        self->interop_locked = false;
    }

    for(int i = 0; i < 2; ++i) {
        if(self->interop_handles[i] && egl && egl->wgl_dx_device && egl->wglDXUnregisterObjectNV) {
            egl->wglDXUnregisterObjectNV(egl->wgl_dx_device, self->interop_handles[i]);
            self->interop_handles[i] = NULL;
        }
        if(self->interop_srv[i]) {
            ID3D11ShaderResourceView_Release(self->interop_srv[i]);
            self->interop_srv[i] = NULL;
        }
        if(self->interop_tex[i]) {
            ID3D11Texture2D_Release(self->interop_tex[i]);
            self->interop_tex[i] = NULL;
        }
    }

    if(self->ds_state) { ID3D11DepthStencilState_Release(self->ds_state); self->ds_state = NULL; }
    if(self->blend_state) { ID3D11BlendState_Release(self->blend_state); self->blend_state = NULL; }
    if(self->rs_state) { ID3D11RasterizerState_Release(self->rs_state); self->rs_state = NULL; }
    if(self->ps_uv) { ID3D11PixelShader_Release(self->ps_uv); self->ps_uv = NULL; }
    if(self->ps_y) { ID3D11PixelShader_Release(self->ps_y); self->ps_y = NULL; }
    if(self->vs) { ID3D11VertexShader_Release(self->vs); self->vs = NULL; }
    if(self->d3dcompiler_lib) { FreeLibrary(self->d3dcompiler_lib); self->d3dcompiler_lib = NULL; }

    av_buffer_unref(&self->hw_frames_ctx);
    av_buffer_unref(&self->hw_device_ctx);
    self->zero_copy_active = false;
}

static bool codec_supports_d3d11_hwframes(const AVCodecContext *codec_ctx) {
    if(!codec_ctx || !codec_ctx->codec || !codec_ctx->codec->name)
        return false;
    const char *name = codec_ctx->codec->name;
    return strstr(name, "_amf") != NULL || strstr(name, "_nvenc") != NULL;
}

static bool d3d11_try_setup_zero_copy(gsr_video_encoder_d3d11 *self, AVCodecContext *codec_ctx, AVFrame *frame) {
    gsr_egl *egl = self->params.egl;
    if(!self->params.use_d3d11_hwframes || self->params.yuv444 || !codec_supports_d3d11_hwframes(codec_ctx))
        return false;
    if(!egl->d3d11_device || !egl->d3d11_context || !egl->wgl_dx_interop_supported || !egl->wgl_dx_device)
        return false;

    const bool is_10bit = self->params.color_depth == GSR_COLOR_DEPTH_10_BITS;
    const enum AVPixelFormat sw_fmt = is_10bit ? AV_PIX_FMT_P010 : AV_PIX_FMT_NV12;
    const DXGI_FORMAT y_fmt = is_10bit ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
    const DXGI_FORMAT uv_fmt = is_10bit ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM;

    if(!init_d3d11_copy_shaders(self, egl->d3d11_device))
        goto fail;

    self->hw_device_ctx = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
    if(!self->hw_device_ctx)
        goto fail;

    AVHWDeviceContext *dev_ctx = (AVHWDeviceContext*)self->hw_device_ctx->data;
    AVD3D11VADeviceContext *d3d_dev = (AVD3D11VADeviceContext*)dev_ctx->hwctx;
    ID3D11Device_AddRef(egl->d3d11_device);
    ID3D11DeviceContext_AddRef(egl->d3d11_context);
    d3d_dev->device = egl->d3d11_device;
    d3d_dev->device_context = egl->d3d11_context;

    if(av_hwdevice_ctx_init(self->hw_device_ctx) < 0)
        goto fail;

    self->hw_frames_ctx = av_hwframe_ctx_alloc(self->hw_device_ctx);
    if(!self->hw_frames_ctx)
        goto fail;

    AVHWFramesContext *fc = (AVHWFramesContext*)self->hw_frames_ctx->data;
    fc->format = AV_PIX_FMT_D3D11;
    fc->sw_format = sw_fmt;
    fc->width = codec_ctx->width;
    fc->height = codec_ctx->height;
    fc->initial_pool_size = 0; /* single-texture allocation required for AMF/NVENC D3D11 RTV */
    AVD3D11VAFramesContext *d3d_fc = (AVD3D11VAFramesContext*)fc->hwctx;
    d3d_fc->BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;

    if(av_hwframe_ctx_init(self->hw_frames_ctx) < 0)
        goto fail;

    /* Create 2 D3D11 textures for Y and UV planes registered into OpenGL via WGL_NV_DX_interop2 */
    const DXGI_FORMAT plane_fmts[2] = { y_fmt, uv_fmt };
    for(int i = 0; i < 2; ++i) {
        const gsr_video_encoder_plane_format *plane = &self->texture_format.planes[i];
        self->texture_sizes[i] = (vec2i){ codec_ctx->width / plane->size_divisor, codec_ctx->height / plane->size_divisor };

        D3D11_TEXTURE2D_DESC td;
        memset(&td, 0, sizeof(td));
        td.Width = (UINT)self->texture_sizes[i].x;
        td.Height = (UINT)self->texture_sizes[i].y;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = plane_fmts[i];
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;

        if(FAILED(ID3D11Device_CreateTexture2D(egl->d3d11_device, &td, NULL, &self->interop_tex[i])) || !self->interop_tex[i])
            goto fail;

        if(FAILED(ID3D11Device_CreateShaderResourceView(egl->d3d11_device, (ID3D11Resource*)self->interop_tex[i], NULL, &self->interop_srv[i])) || !self->interop_srv[i])
            goto fail;

        egl->glGenTextures(1, &self->target_textures[i]);
        if(self->target_textures[i] == 0)
            goto fail;

        self->interop_handles[i] = egl->wglDXRegisterObjectNV(
            egl->wgl_dx_device, self->interop_tex[i], self->target_textures[i], GL_TEXTURE_2D, WGL_ACCESS_WRITE_DISCARD_NV);
        if(!self->interop_handles[i])
            goto fail;
    }

    /* Lock interop handles so gsr_color_conversion_init can attach them to FBOs immediately */
    if(!egl->wglDXLockObjectsNV(egl->wgl_dx_device, 2, self->interop_handles))
        goto fail;
    self->interop_locked = true;

    codec_ctx->pix_fmt = AV_PIX_FMT_D3D11;
    codec_ctx->hw_frames_ctx = av_buffer_ref(self->hw_frames_ctx);
    frame->format = AV_PIX_FMT_D3D11;
    self->zero_copy_active = true;
    return true;

fail:
    d3d11_release_zero_copy(self);
    egl->glDeleteTextures(GSR_COLOR_CONVERSION_MAX_DESTINATION_TEXTURES, self->target_textures);
    for(int i = 0; i < GSR_COLOR_CONVERSION_MAX_DESTINATION_TEXTURES; ++i)
        self->target_textures[i] = 0;
    return false;
}

static bool d3d11_setup_sw_fallback(gsr_video_encoder_d3d11 *self, AVCodecContext *codec_ctx, AVFrame *frame) {
    const bool is_10bit = self->params.color_depth == GSR_COLOR_DEPTH_10_BITS;
    enum AVPixelFormat sw_fmt;
    if(self->params.yuv444)
        sw_fmt = is_10bit ? AV_PIX_FMT_YUV444P16 : AV_PIX_FMT_YUV444P;
    else
        sw_fmt = is_10bit ? AV_PIX_FMT_P010 : AV_PIX_FMT_NV12;

    codec_ctx->pix_fmt = sw_fmt;
    frame->format = sw_fmt;

    if(av_frame_get_buffer(frame, LINESIZE_ALIGNMENT) < 0 || av_frame_make_writable(frame) < 0) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_video_encoder_d3d11: av_frame_get_buffer failed");
        return false;
    }

    for(int i = 0; i < self->texture_format.num_planes; ++i) {
        const gsr_video_encoder_plane_format *plane = &self->texture_format.planes[i];
        self->texture_sizes[i] = (vec2i){ codec_ctx->width / plane->size_divisor, codec_ctx->height / plane->size_divisor };
        self->target_textures[i] = gl_create_texture(self->params.egl, self->texture_sizes[i].x, self->texture_sizes[i].y, plane->internal_format, plane->format, GL_NEAREST);
        if(self->target_textures[i] == 0) {
            gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_video_encoder_d3d11: failed to create opengl texture");
            return false;
        }
    }

    self->zero_copy_active = false;
    return true;
}

static bool gsr_video_encoder_d3d11_start(gsr_video_encoder *encoder, AVCodecContext *video_codec_context, AVFrame *frame) {
    gsr_video_encoder_d3d11 *self = encoder->priv;

    video_codec_context->width = FFALIGN(video_codec_context->width, LINESIZE_ALIGNMENT);
    video_codec_context->height = FFALIGN(video_codec_context->height, 2);

    frame->width = video_codec_context->width;
    frame->height = video_codec_context->height;

    if(d3d11_try_setup_zero_copy(self, video_codec_context, frame)) {
        gsr_log(GSR_LOG_LEVEL_INFO, "d3d11 encoder: using zero-copy D3D11 GPU pipeline");
        return true;
    }

    gsr_log(GSR_LOG_LEVEL_INFO, "d3d11 encoder: using system-memory NV12/P010 upload path");
    return d3d11_setup_sw_fallback(self, video_codec_context, frame);
}

static void gsr_video_encoder_d3d11_prepare_frame(gsr_video_encoder *encoder, AVFrame *frame, gsr_color_conversion *color_conversion) {
    (void)color_conversion;
    gsr_video_encoder_d3d11 *self = encoder->priv;
    gsr_egl *egl = self->params.egl;

    if(self->zero_copy_active) {
        if(!self->interop_locked) {
            if(egl->wglDXLockObjectsNV(egl->wgl_dx_device, 2, self->interop_handles))
                self->interop_locked = true;
        }
        /* Acquire a fresh D3D11 hwframe surface for this frame while preserving color & HDR side data */
        const int width = frame->width;
        const int height = frame->height;
        const enum AVColorRange cr = frame->color_range;
        const enum AVColorPrimaries cp = frame->color_primaries;
        const enum AVColorTransferCharacteristic trc = frame->color_trc;
        const enum AVColorSpace cs = frame->colorspace;
        const enum AVChromaLocation cl = frame->chroma_location;
        bool has_mdm = false;
        bool has_clm = false;
        AVMasteringDisplayMetadata saved_mdm;
        AVContentLightMetadata saved_clm;
        const AVFrameSideData *sd_mdm = av_frame_get_side_data(frame, AV_FRAME_DATA_MASTERING_DISPLAY_METADATA);
        if(sd_mdm && sd_mdm->size >= sizeof(saved_mdm)) {
            memcpy(&saved_mdm, sd_mdm->data, sizeof(saved_mdm));
            has_mdm = true;
        }
        const AVFrameSideData *sd_clm = av_frame_get_side_data(frame, AV_FRAME_DATA_CONTENT_LIGHT_LEVEL);
        if(sd_clm && sd_clm->size >= sizeof(saved_clm)) {
            memcpy(&saved_clm, sd_clm->data, sizeof(saved_clm));
            has_clm = true;
        }
        av_frame_unref(frame);
        if(av_hwframe_get_buffer(self->hw_frames_ctx, frame, 0) < 0) {
            gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_video_encoder_d3d11: av_hwframe_get_buffer failed");
            return;
        }
        frame->width = width;
        frame->height = height;
        frame->color_range = cr;
        frame->color_primaries = cp;
        frame->color_trc = trc;
        frame->colorspace = cs;
        frame->chroma_location = cl;
        if(has_mdm) {
            AVMasteringDisplayMetadata *dst_mdm = av_mastering_display_metadata_create_side_data(frame);
            if(dst_mdm)
                *dst_mdm = saved_mdm;
        }
        if(has_clm) {
            AVContentLightMetadata *dst_clm = av_content_light_metadata_create_side_data(frame);
            if(dst_clm)
                *dst_clm = saved_clm;
        }
    } else {
        av_frame_make_writable(frame);
    }
}

static void d3d11_render_plane(gsr_video_encoder_d3d11 *self, ID3D11RenderTargetView *rtv, ID3D11ShaderResourceView *srv, ID3D11PixelShader *ps, int w, int h) {
    ID3D11DeviceContext *ctx = self->params.egl->d3d11_context;

    D3D11_VIEWPORT vp;
    vp.TopLeftX = 0.0f;
    vp.TopLeftY = 0.0f;
    vp.Width = (FLOAT)w;
    vp.Height = (FLOAT)h;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;

    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, NULL);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(ctx, self->rs_state);
    ID3D11DeviceContext_OMSetBlendState(ctx, self->blend_state, NULL, 0xFFFFFFFF);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, self->ds_state, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, self->vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &srv);
    ID3D11DeviceContext_Draw(ctx, 3, 0);

    ID3D11ShaderResourceView *null_srv = NULL;
    ID3D11RenderTargetView *null_rtv = NULL;
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &null_srv);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &null_rtv, NULL);
}

static void gsr_video_encoder_d3d11_copy_textures_to_frame(gsr_video_encoder *encoder, AVFrame *frame, gsr_color_conversion *color_conversion) {
    gsr_video_encoder_d3d11 *self = encoder->priv;
    gsr_egl *egl = self->params.egl;

    if(self->zero_copy_active) {
        egl->glFlush();
        if(self->interop_locked) {
            egl->wglDXUnlockObjectsNV(egl->wgl_dx_device, 2, self->interop_handles);
            self->interop_locked = false;
        }

        ID3D11Texture2D *dst_tex = (ID3D11Texture2D*)frame->data[0];
        if(!dst_tex)
            return;

        const bool is_10bit = self->params.color_depth == GSR_COLOR_DEPTH_10_BITS;
        D3D11_RENDER_TARGET_VIEW_DESC y_desc;
        memset(&y_desc, 0, sizeof(y_desc));
        y_desc.Format = is_10bit ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
        y_desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;

        D3D11_RENDER_TARGET_VIEW_DESC uv_desc;
        memset(&uv_desc, 0, sizeof(uv_desc));
        uv_desc.Format = is_10bit ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM;
        uv_desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;

        ID3D11RenderTargetView *y_rtv = NULL, *uv_rtv = NULL;
        if(SUCCEEDED(ID3D11Device_CreateRenderTargetView(egl->d3d11_device, (ID3D11Resource*)dst_tex, &y_desc, &y_rtv)) && y_rtv) {
            d3d11_render_plane(self, y_rtv, self->interop_srv[0], self->ps_y, self->texture_sizes[0].x, self->texture_sizes[0].y);
            ID3D11RenderTargetView_Release(y_rtv);
        }
        if(SUCCEEDED(ID3D11Device_CreateRenderTargetView(egl->d3d11_device, (ID3D11Resource*)dst_tex, &uv_desc, &uv_rtv)) && uv_rtv) {
            d3d11_render_plane(self, uv_rtv, self->interop_srv[1], self->ps_uv, self->texture_sizes[1].x, self->texture_sizes[1].y);
            ID3D11RenderTargetView_Release(uv_rtv);
        }
        ID3D11DeviceContext_Flush(egl->d3d11_context);
        return;
    }

#ifndef GL_PACK_ROW_LENGTH
#define GL_PACK_ROW_LENGTH 0x0D02
#endif
    const bool is_10bit = self->params.color_depth == GSR_COLOR_DEPTH_10_BITS;
    const unsigned int data_type = is_10bit ? GL_UNSIGNED_SHORT : GL_UNSIGNED_BYTE;
    const int elem_bytes = is_10bit ? 2 : 1;
    for(int i = 0; i < self->texture_format.num_planes; ++i) {
        const gsr_video_encoder_plane_format *plane = &self->texture_format.planes[i];
        const int components = (plane->format == GL_RG) ? 2 : 1;
        const int bpp = components * elem_bytes;
        const int plane_w = frame->width / plane->size_divisor;
        const int plane_h = frame->height / plane->size_divisor;
        const int row_pixels = (bpp > 0 && frame->linesize[i] > plane_w * bpp) ? (frame->linesize[i] / bpp) : 0;
        if(row_pixels > 0)
            egl->glPixelStorei(GL_PACK_ROW_LENGTH, row_pixels);
        gsr_color_conversion_read_destination_texture(
            color_conversion, i, 0, 0,
            plane_w, plane_h,
            plane->format, data_type, frame->data[i]);
        if(row_pixels > 0)
            egl->glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    }
}

static void gsr_video_encoder_d3d11_get_textures(gsr_video_encoder *encoder, unsigned int *textures, vec2i *texture_sizes, int *num_textures, gsr_destination_color *destination_color) {
    gsr_video_encoder_d3d11 *self = encoder->priv;
    for(int i = 0; i < self->texture_format.num_planes; ++i) {
        textures[i] = self->target_textures[i];
        texture_sizes[i] = self->texture_sizes[i];
    }
    *num_textures = self->texture_format.num_planes;
    *destination_color = self->texture_format.destination_color;
}

static void gsr_video_encoder_d3d11_destroy(gsr_video_encoder *encoder, AVCodecContext *video_codec_context) {
    (void)video_codec_context;
    gsr_video_encoder_d3d11 *self = encoder->priv;
    if(self) {
        d3d11_release_zero_copy(self);
        if(self->params.egl && self->params.egl->glDeleteTextures)
            self->params.egl->glDeleteTextures(GSR_COLOR_CONVERSION_MAX_DESTINATION_TEXTURES, self->target_textures);
        free(self);
    }
    free(encoder);
}

gsr_video_encoder* gsr_video_encoder_d3d11_create(const gsr_video_encoder_d3d11_params *params) {
    gsr_video_encoder *encoder = calloc(1, sizeof(gsr_video_encoder));
    gsr_video_encoder_d3d11 *self = calloc(1, sizeof(gsr_video_encoder_d3d11));
    if(!encoder || !self) {
        free(encoder);
        free(self);
        return NULL;
    }

    self->params = *params;
    self->texture_format = gsr_video_encoder_get_texture_format(d3d11_get_destination_color(params));

    *encoder = (gsr_video_encoder){
        .start = gsr_video_encoder_d3d11_start,
        .destroy = gsr_video_encoder_d3d11_destroy,
        .prepare_frame = gsr_video_encoder_d3d11_prepare_frame,
        .copy_textures_to_frame = gsr_video_encoder_d3d11_copy_textures_to_frame,
        .get_textures = gsr_video_encoder_d3d11_get_textures,
        .priv = self
    };
    return encoder;
}

#endif /* _WIN32 */
