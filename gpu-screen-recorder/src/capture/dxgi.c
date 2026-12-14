#ifdef _WIN32

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../include/capture/dxgi.h"
#include "../../include/egl.h"
#include "../../include/utils.h"
#include "../../include/window/window.h"
#include "../../include/log.h"

#include <libavutil/mastering_display_metadata.h>

#ifndef GL_TEXTURE_SWIZZLE_A
#define GL_TEXTURE_SWIZZLE_A 0x8E45
#endif
#ifndef GL_ONE
#define GL_ONE 1
#endif
#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
#ifndef GL_HALF_FLOAT
#define GL_HALF_FLOAT 0x140B
#endif
#ifndef GL_RGB10_A2
#define GL_RGB10_A2 0x8059
#endif
#ifndef GL_UNSIGNED_INT_2_10_10_10_REV
#define GL_UNSIGNED_INT_2_10_10_10_REV 0x8368
#endif

#define GSR_DXGI_SDR_WHITE_NITS 203.0f
#define GSR_DXGI_SCRGB_WHITE_NITS 80.0f
#define GSR_DXGI_PQ_MAX_NITS 10000.0f

static const float GSR_BT709_TO_BT2020[9] = {
    0.627404f, 0.329283f, 0.043313f,
    0.069097f, 0.919540f, 0.011362f,
    0.016391f, 0.088013f, 0.895595f
};

typedef struct {
    gsr_capture_dxgi_params params;

    char display_name[64];
    vec2i monitor_pos;
    vec2i monitor_size;
    vec2i tex_size;
    vec2i capture_pos;
    vec2i capture_size;
    vec2i output_size;
    DXGI_FORMAT tex_format;
    DXGI_MODE_ROTATION dupl_rotation;
    DXGI_MODE_ROTATION cached_rot_mode;
    vec2i cached_rot_tex_size;
    vec2i cached_logical_size;
    gsr_rotation active_rotation;

    IDXGIOutputDuplication *duplication;
    /* Optional secondary D3D11 device when target monitor is on another GPU adapter */
    ID3D11Device *dup_device;
    ID3D11DeviceContext *dup_context;
    ID3D11Texture2D *gpu_tex;
    ID3D11Texture2D *staging_tex;
    GSR_WIN32_HANDLE interop_handle;
    unsigned int gl_tex;
    bool using_interop;
    bool have_frame;
    bool frame_damaged;
    bool using_gdi_fallback;
    bool acquired_this_tick;
    bool schedule_clear;

    /* GDI fallback resources */
    HDC gdi_screen_dc;
    HDC gdi_mem_dc;
    HBITMAP gdi_bitmap;
    void *gdi_bits;
    vec2i gdi_size;

    /* Hardware pointer overlay state from DXGI */
    unsigned int cursor_tex;
    vec2i cursor_size;
    vec2i cursor_pos;
    bool cursor_visible;
    bool cursor_tex_valid;
    uint8_t *cursor_shape_buf;
    UINT cursor_shape_buf_cap;

    /* HDR state */
    bool monitor_hdr_valid;
    gsr_monitor_hdr_info monitor_hdr_info;

    /* Dynamic focused-monitor tracking */
    bool follow_focused_monitor;
    double last_focus_check_time;

    double last_recreate_attempt;
} gsr_capture_dxgi;

static bool dxgi_get_focused_monitor_name(char *out_name, size_t out_size) {
    if(!out_name || out_size == 0)
        return false;
    out_name[0] = '\0';

    HMONITOR hmon = NULL;
    HWND fg = GetForegroundWindow();
    if(fg) {
        WCHAR cls[64];
        cls[0] = L'\0';
        GetClassNameW(fg, cls, (int)(sizeof(cls) / sizeof(cls[0])));
        const bool is_desktop_or_shell =
            wcscmp(cls, L"Progman") == 0 ||
            wcscmp(cls, L"WorkerW") == 0 ||
            wcscmp(cls, L"Shell_TrayWnd") == 0 ||
            wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0;
        if(!is_desktop_or_shell)
            hmon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    }

    if(!hmon) {
        POINT pt;
        if(GetCursorPos(&pt))
            hmon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    }
    if(!hmon)
        return false;

    MONITORINFOEXW mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if(!GetMonitorInfoW(hmon, (MONITORINFO*)&mi))
        return false;

    char utf8[64];
    utf8[0] = '\0';
    WideCharToMultiByte(CP_UTF8, 0, mi.szDevice, -1, utf8, (int)sizeof(utf8), NULL, NULL);
    const char *clean = utf8;
    if(strncmp(clean, "\\\\.\\", 4) == 0)
        clean += 4;
    if(clean[0] == '\0')
        return false;

    snprintf(out_name, out_size, "%s", clean);
    return true;
}

static void dxgi_release_textures(gsr_capture_dxgi *self);

static void dxgi_release_duplication(gsr_capture_dxgi *self) {
    const bool had_dup_device = (self->dup_device != NULL);
    if(self->duplication) {
        IDXGIOutputDuplication_Release(self->duplication);
        self->duplication = NULL;
    }
    if(self->dup_context) {
        ID3D11DeviceContext_Release(self->dup_context);
        self->dup_context = NULL;
    }
    if(self->dup_device) {
        ID3D11Device_Release(self->dup_device);
        self->dup_device = NULL;
    }
    /* Release staging/GPU textures bound to a destroyed secondary D3D11 device so they are recreated cleanly */
    if(had_dup_device) {
        dxgi_release_textures(self);
        self->tex_size = (vec2i){0, 0};
    }
    self->dupl_rotation = DXGI_MODE_ROTATION_IDENTITY;
    self->cached_rot_mode = DXGI_MODE_ROTATION_UNSPECIFIED;
    self->cached_rot_tex_size = (vec2i){0, 0};
    self->active_rotation = GSR_ROT_0;
}

static void dxgi_release_textures(gsr_capture_dxgi *self) {
    gsr_egl *egl = self->params.egl;
    if(self->interop_handle && egl && egl->wgl_dx_device && egl->wglDXUnregisterObjectNV) {
        egl->wglDXUnregisterObjectNV(egl->wgl_dx_device, self->interop_handle);
        self->interop_handle = NULL;
    }
    if(self->gl_tex && egl && egl->glDeleteTextures) {
        egl->glDeleteTextures(1, &self->gl_tex);
        self->gl_tex = 0;
    }
    if(self->gpu_tex) {
        ID3D11Texture2D_Release(self->gpu_tex);
        self->gpu_tex = NULL;
    }
    if(self->staging_tex) {
        ID3D11Texture2D_Release(self->staging_tex);
        self->staging_tex = NULL;
    }
    self->using_interop = false;
}

static void dxgi_release_gdi(gsr_capture_dxgi *self) {
    if(self->gdi_bitmap) {
        DeleteObject(self->gdi_bitmap);
        self->gdi_bitmap = NULL;
    }
    if(self->gdi_mem_dc) {
        DeleteDC(self->gdi_mem_dc);
        self->gdi_mem_dc = NULL;
    }
    if(self->gdi_screen_dc) {
        ReleaseDC(NULL, self->gdi_screen_dc);
        self->gdi_screen_dc = NULL;
    }
    self->gdi_bits = NULL;
    self->gdi_size = (vec2i){0, 0};
}

static void dxgi_format_to_gl(DXGI_FORMAT fmt, int *internal_fmt, unsigned int *gl_fmt, unsigned int *gl_type, int *bpp) {
    switch(fmt) {
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
            *internal_fmt = GL_RGBA16F;
            *gl_fmt = GL_RGBA;
            *gl_type = GL_HALF_FLOAT;
            *bpp = 8;
            break;
        case DXGI_FORMAT_R10G10B10A2_UNORM:
            *internal_fmt = GL_RGB10_A2;
            *gl_fmt = GL_RGBA;
            *gl_type = GL_UNSIGNED_INT_2_10_10_10_REV;
            *bpp = 4;
            break;
        default:
            *internal_fmt = GL_RGBA8;
            *gl_fmt = GL_BGRA;
            *gl_type = GL_UNSIGNED_BYTE;
            *bpp = 4;
            break;
    }
}

static bool dxgi_setup_textures(gsr_capture_dxgi *self, int width, int height, DXGI_FORMAT fmt) {
    dxgi_release_textures(self);
    gsr_egl *egl = self->params.egl;

    self->tex_size = (vec2i){ width, height };
    self->tex_format = fmt;

    egl->glGenTextures(1, &self->gl_tex);
    if(self->gl_tex == 0)
        return false;

    /* WGL_NV_DX_interop2 can only share textures on egl->d3d11_device (same adapter) */
    if(!self->dup_device && egl->wgl_dx_interop_supported && egl->wgl_dx_device && egl->d3d11_device) {
        D3D11_TEXTURE2D_DESC desc;
        memset(&desc, 0, sizeof(desc));
        desc.Width = (UINT)width;
        desc.Height = (UINT)height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = fmt;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;

        if(SUCCEEDED(ID3D11Device_CreateTexture2D(egl->d3d11_device, &desc, NULL, &self->gpu_tex)) && self->gpu_tex) {
            self->interop_handle = egl->wglDXRegisterObjectNV(
                egl->wgl_dx_device, self->gpu_tex, self->gl_tex, GL_TEXTURE_2D, WGL_ACCESS_READ_ONLY_NV);
            if(self->interop_handle) {
                egl->glBindTexture(GL_TEXTURE_2D, self->gl_tex);
                egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ONE);
                egl->glBindTexture(GL_TEXTURE_2D, 0);
                self->using_interop = true;
                return true;
            }
            ID3D11Texture2D_Release(self->gpu_tex);
            self->gpu_tex = NULL;
        }
    }

    /* CPU staging fallback */
    int internal_fmt = GL_RGBA8;
    unsigned int gl_fmt = GL_BGRA;
    unsigned int gl_type = GL_UNSIGNED_BYTE;
    int bpp = 4;
    dxgi_format_to_gl(fmt, &internal_fmt, &gl_fmt, &gl_type, &bpp);

    egl->glBindTexture(GL_TEXTURE_2D, self->gl_tex);
    egl->glTexImage2D(GL_TEXTURE_2D, 0, internal_fmt, width, height, 0, gl_fmt, gl_type, NULL);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ONE);
    egl->glBindTexture(GL_TEXTURE_2D, 0);

    ID3D11Device *staging_dev = self->dup_device ? self->dup_device : egl->d3d11_device;
    if(staging_dev) {
        D3D11_TEXTURE2D_DESC sdesc;
        memset(&sdesc, 0, sizeof(sdesc));
        sdesc.Width = (UINT)width;
        sdesc.Height = (UINT)height;
        sdesc.MipLevels = 1;
        sdesc.ArraySize = 1;
        sdesc.Format = fmt;
        sdesc.SampleDesc.Count = 1;
        sdesc.Usage = D3D11_USAGE_STAGING;
        sdesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ID3D11Device_CreateTexture2D(staging_dev, &sdesc, NULL, &self->staging_tex);
    }

    self->using_interop = false;
    return true;
}

static bool dxgi_setup_gdi_fallback(gsr_capture_dxgi *self, int width, int height) {
    dxgi_release_gdi(self);

    self->gdi_screen_dc = GetDC(NULL);
    if(!self->gdi_screen_dc)
        return false;

    self->gdi_mem_dc = CreateCompatibleDC(self->gdi_screen_dc);
    if(!self->gdi_mem_dc) {
        dxgi_release_gdi(self);
        return false;
    }

    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height; /* top-down DIB */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    self->gdi_bitmap = CreateDIBSection(self->gdi_mem_dc, &bmi, DIB_RGB_COLORS, &self->gdi_bits, NULL, 0);
    if(!self->gdi_bitmap || !self->gdi_bits) {
        dxgi_release_gdi(self);
        return false;
    }

    SelectObject(self->gdi_mem_dc, self->gdi_bitmap);
    self->gdi_size = (vec2i){ width, height };
    return true;
}

static const GUID GSR_IID_IDXGIOutput5 =
    { 0x80a07424, 0xab52, 0x42eb, { 0x83, 0x3c, 0x0c, 0x42, 0xfd, 0x28, 0x2d, 0x98 } };

static bool dxgi_try_duplicate_output(gsr_capture_dxgi *self, IDXGIOutput *output, ID3D11Device *device) {
    HRESULT hr = E_FAIL;
    if(self->params.hdr || self->monitor_hdr_valid) {
        IDXGIOutput5 *out5 = NULL;
        if(SUCCEEDED(IDXGIOutput_QueryInterface(output, &GSR_IID_IDXGIOutput5, (void**)&out5)) && out5) {
            static const DXGI_FORMAT hdr_formats[] = {
                DXGI_FORMAT_R16G16B16A16_FLOAT,
                DXGI_FORMAT_R10G10B10A2_UNORM,
                DXGI_FORMAT_B8G8R8A8_UNORM
            };
            hr = IDXGIOutput5_DuplicateOutput1(out5, (IUnknown*)device, 0, 3, hdr_formats, &self->duplication);
            IDXGIOutput5_Release(out5);
        }
    }

    if(FAILED(hr) || !self->duplication) {
        IDXGIOutput1 *out1 = NULL;
        hr = IDXGIOutput_QueryInterface(output, &IID_IDXGIOutput1, (void**)&out1);
        if(SUCCEEDED(hr) && out1) {
            hr = IDXGIOutput1_DuplicateOutput(out1, (IUnknown*)device, &self->duplication);
            IDXGIOutput1_Release(out1);
        }
    }

    if(FAILED(hr) || !self->duplication) {
        gsr_log(GSR_LOG_LEVEL_WARNING, "dxgi: DuplicateOutput failed (0x%08lx), falling back to GDI capture", (unsigned long)hr);
        return false;
    }

    DXGI_OUTDUPL_DESC dupl_desc;
    memset(&dupl_desc, 0, sizeof(dupl_desc));
    IDXGIOutputDuplication_GetDesc(self->duplication, &dupl_desc);
    self->dupl_rotation = dupl_desc.Rotation;
    return true;
}

static bool dxgi_create_duplication(gsr_capture_dxgi *self) {
    dxgi_release_duplication(self);
    gsr_egl *egl = self->params.egl;
    if(!egl->d3d11_device || !egl->dxgi_adapter)
        return false;

    IDXGIOutput *matched_output = NULL;
    IDXGIOutput *first_output = NULL;
    IDXGIOutput *out = NULL;
    for(UINT j = 0; IDXGIAdapter1_EnumOutputs(egl->dxgi_adapter, j, &out) != DXGI_ERROR_NOT_FOUND; ++j) {
        DXGI_OUTPUT_DESC odesc;
        if(SUCCEEDED(IDXGIOutput_GetDesc(out, &odesc))) {
            char utf8_name[64];
            WideCharToMultiByte(CP_UTF8, 0, odesc.DeviceName, -1, utf8_name, (int)sizeof(utf8_name), NULL, NULL);
            if(!first_output) {
                first_output = out;
                IDXGIOutput_AddRef(first_output);
            }
            if(monitor_names_equal(utf8_name, self->display_name)) {
                matched_output = out;
                break;
            }
        }
        IDXGIOutput_Release(out);
    }

    if(matched_output) {
        if(first_output)
            IDXGIOutput_Release(first_output);
        const bool ok = dxgi_try_duplicate_output(self, matched_output, egl->d3d11_device);
        IDXGIOutput_Release(matched_output);
        if(!ok)
            return false;
        if(!self->gl_tex || (!self->using_interop && egl->wgl_dx_interop_supported))
            dxgi_setup_textures(self, self->monitor_size.x, self->monitor_size.y, DXGI_FORMAT_B8G8R8A8_UNORM);
        self->using_gdi_fallback = false;
        return true;
    }

    /* Monitor was not found on egl->dxgi_adapter; search all adapters before giving up */
    if(self->display_name[0] != '\0') {
        IDXGIFactory1 *factory = NULL;
        if(SUCCEEDED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void**)&factory)) && factory) {
            IDXGIAdapter1 *adapter = NULL;
            for(UINT a = 0; IDXGIFactory1_EnumAdapters1(factory, a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
                IDXGIOutput *aout = NULL;
                for(UINT j = 0; IDXGIAdapter1_EnumOutputs(adapter, j, &aout) != DXGI_ERROR_NOT_FOUND; ++j) {
                    DXGI_OUTPUT_DESC odesc;
                    if(SUCCEEDED(IDXGIOutput_GetDesc(aout, &odesc))) {
                        char utf8_name[64];
                        WideCharToMultiByte(CP_UTF8, 0, odesc.DeviceName, -1, utf8_name, (int)sizeof(utf8_name), NULL, NULL);
                        if(monitor_names_equal(utf8_name, self->display_name)) {
                            D3D_FEATURE_LEVEL fl;
                            static const D3D_FEATURE_LEVEL levels[] = {
                                D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0
                            };
                            if(SUCCEEDED(D3D11CreateDevice((IDXGIAdapter*)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0,
                                                           levels, 4, D3D11_SDK_VERSION, &self->dup_device, &fl, &self->dup_context)) &&
                               self->dup_device && self->dup_context)
                            {
                                if(dxgi_try_duplicate_output(self, aout, self->dup_device)) {
                                    IDXGIOutput_Release(aout);
                                    IDXGIAdapter1_Release(adapter);
                                    IDXGIFactory1_Release(factory);
                                    if(first_output)
                                        IDXGIOutput_Release(first_output);
                                    /* Force staging texture setup on secondary device */
                                    dxgi_setup_textures(self, self->monitor_size.x, self->monitor_size.y, DXGI_FORMAT_B8G8R8A8_UNORM);
                                    self->using_gdi_fallback = false;
                                    gsr_log(GSR_LOG_LEVEL_INFO, "dxgi: duplicating monitor \"%s\" via secondary adapter %u", self->display_name, a);
                                    return true;
                                }
                                dxgi_release_duplication(self);
                            }
                            IDXGIOutput_Release(aout);
                            break;
                        }
                    }
                    IDXGIOutput_Release(aout);
                }
                IDXGIAdapter1_Release(adapter);
            }
            IDXGIFactory1_Release(factory);
        }

        if(first_output)
            IDXGIOutput_Release(first_output);
        gsr_log(GSR_LOG_LEVEL_WARNING, "dxgi: monitor \"%s\" not found on any DXGI adapter, using GDI fallback", self->display_name);
        return false;
    }

    if(!first_output)
        return false;

    const bool ok = dxgi_try_duplicate_output(self, first_output, egl->d3d11_device);
    IDXGIOutput_Release(first_output);
    if(!ok)
        return false;

    self->using_gdi_fallback = false;
    return true;
}

static void dxgi_update_cursor_texture(gsr_capture_dxgi *self, const DXGI_OUTDUPL_POINTER_SHAPE_INFO *shape_info, const uint8_t *shape_data, UINT shape_size) {
    gsr_egl *egl = self->params.egl;
    int width = (int)shape_info->Width;
    int height = (int)shape_info->Height;
    if(shape_info->Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME)
        height /= 2;

    if(width <= 0 || height <= 0 || width > 512 || height > 512)
        return;

    uint8_t *rgba = calloc((size_t)width * (size_t)height, 4);
    if(!rgba)
        return;

    if(shape_info->Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR) {
        for(int y = 0; y < height; ++y) {
            const UINT row_off = (UINT)y * shape_info->Pitch;
            if(row_off + (UINT)width * 4 > shape_size)
                break;
            const uint8_t *src = shape_data + row_off;
            uint8_t *dst = rgba + (size_t)y * (size_t)width * 4;
            for(int x = 0; x < width; ++x) {
                dst[x * 4 + 0] = src[x * 4 + 2]; /* R */
                dst[x * 4 + 1] = src[x * 4 + 1]; /* G */
                dst[x * 4 + 2] = src[x * 4 + 0]; /* B */
                dst[x * 4 + 3] = src[x * 4 + 3]; /* A */
            }
        }
    } else if(shape_info->Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MASKED_COLOR) {
        for(int y = 0; y < height; ++y) {
            const UINT row_off = (UINT)y * shape_info->Pitch;
            if(row_off + (UINT)width * 4 > shape_size)
                break;
            const uint8_t *src = shape_data + row_off;
            uint8_t *dst = rgba + (size_t)y * (size_t)width * 4;
            for(int x = 0; x < width; ++x) {
                const uint8_t mask = src[x * 4 + 3];
                if(mask == 0) {
                    dst[x * 4 + 0] = src[x * 4 + 2];
                    dst[x * 4 + 1] = src[x * 4 + 1];
                    dst[x * 4 + 2] = src[x * 4 + 0];
                    dst[x * 4 + 3] = 255;
                } else {
                    /* XOR pixel - render visible contrast */
                    const bool nonzero = (src[x * 4 + 0] | src[x * 4 + 1] | src[x * 4 + 2]) != 0;
                    dst[x * 4 + 0] = src[x * 4 + 2];
                    dst[x * 4 + 1] = src[x * 4 + 1];
                    dst[x * 4 + 2] = src[x * 4 + 0];
                    dst[x * 4 + 3] = nonzero ? 255 : 0;
                }
            }
        }
    } else if(shape_info->Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME) {
        const UINT xor_base = (UINT)height * shape_info->Pitch;
        for(int y = 0; y < height; ++y) {
            for(int x = 0; x < width; ++x) {
                const UINT byte_idx = (UINT)y * shape_info->Pitch + (UINT)(x / 8);
                const uint8_t bit = (uint8_t)(0x80 >> (x & 7));
                if(xor_base + byte_idx >= shape_size)
                    continue;
                const bool and_bit = (shape_data[byte_idx] & bit) != 0;
                const bool xor_bit = (shape_data[xor_base + byte_idx] & bit) != 0;
                uint8_t *dst = rgba + ((size_t)y * (size_t)width + (size_t)x) * 4;
                if(!and_bit && !xor_bit) {
                    dst[0] = 0; dst[1] = 0; dst[2] = 0; dst[3] = 255;
                } else if(!and_bit && xor_bit) {
                    dst[0] = 255; dst[1] = 255; dst[2] = 255; dst[3] = 255;
                } else if(and_bit && xor_bit) {
                    dst[0] = 255; dst[1] = 255; dst[2] = 255; dst[3] = 220;
                } else {
                    dst[0] = 0; dst[1] = 0; dst[2] = 0; dst[3] = 0;
                }
            }
        }
    }

    if(!self->cursor_tex)
        egl->glGenTextures(1, &self->cursor_tex);

    egl->glBindTexture(GL_TEXTURE_2D, self->cursor_tex);
    egl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    egl->glBindTexture(GL_TEXTURE_2D, 0);

    self->cursor_size = (vec2i){ width, height };
    self->cursor_tex_valid = true;
    free(rgba);
}

static bool dxgi_acquire_frame(gsr_capture_dxgi *self) {
    gsr_egl *egl = self->params.egl;
    if(!self->duplication) {
        const double now = clock_get_monotonic_seconds();
        if(now - self->last_recreate_attempt >= 1.0) {
            self->last_recreate_attempt = now;
            dxgi_create_duplication(self);
        }
        if(!self->duplication)
            return false;
    }

    DXGI_OUTDUPL_FRAME_INFO frame_info;
    memset(&frame_info, 0, sizeof(frame_info));
    IDXGIResource *desktop_res = NULL;
    const int max_attempts = self->have_frame ? 1 : 4;
    for(int attempt = 0; attempt < max_attempts; ++attempt) {
        const UINT timeout_ms = self->have_frame ? 0 : 16;
        HRESULT hr = IDXGIOutputDuplication_AcquireNextFrame(self->duplication, timeout_ms, &frame_info, &desktop_res);

        if(hr == DXGI_ERROR_WAIT_TIMEOUT) {
            if(self->have_frame)
                return true;
            continue;
        }

        if(hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) {
            dxgi_release_duplication(self);
            self->using_gdi_fallback = true;
            self->have_frame = false;
            self->last_recreate_attempt = clock_get_monotonic_seconds();
            return false;
        }

        if(FAILED(hr) || !desktop_res)
            return self->have_frame;

        /* Pointer update */
        if(frame_info.LastMouseUpdateTime.QuadPart != 0) {
            self->cursor_visible = frame_info.PointerPosition.Visible != 0;
            self->cursor_pos = (vec2i){ frame_info.PointerPosition.Position.x, frame_info.PointerPosition.Position.y };
            self->frame_damaged = true;
        }

        if(self->params.record_cursor && frame_info.PointerShapeBufferSize > 0) {
            if(frame_info.PointerShapeBufferSize > self->cursor_shape_buf_cap) {
                uint8_t *nb = realloc(self->cursor_shape_buf, frame_info.PointerShapeBufferSize);
                if(nb) {
                    self->cursor_shape_buf = nb;
                    self->cursor_shape_buf_cap = frame_info.PointerShapeBufferSize;
                }
            }
            if(self->cursor_shape_buf && frame_info.PointerShapeBufferSize <= self->cursor_shape_buf_cap) {
                UINT req_size = 0;
                DXGI_OUTDUPL_POINTER_SHAPE_INFO shape_info;
                memset(&shape_info, 0, sizeof(shape_info));
                if(SUCCEEDED(IDXGIOutputDuplication_GetFramePointerShape(
                    self->duplication, self->cursor_shape_buf_cap, self->cursor_shape_buf, &req_size, &shape_info)))
                {
                    dxgi_update_cursor_texture(self, &shape_info, self->cursor_shape_buf, req_size);
                }
            }
        }

        const bool has_desktop_image = (frame_info.LastPresentTime.QuadPart != 0 || frame_info.AccumulatedFrames > 0);
        if(has_desktop_image) {
            ID3D11Texture2D *desktop_tex = NULL;
            if(SUCCEEDED(IDXGIResource_QueryInterface(desktop_res, &IID_ID3D11Texture2D, (void**)&desktop_tex)) && desktop_tex) {
                D3D11_TEXTURE2D_DESC ddesc;
                ID3D11Texture2D_GetDesc(desktop_tex, &ddesc);

                if(self->cached_rot_mode != self->dupl_rotation ||
                   self->cached_rot_tex_size.x != (int)ddesc.Width ||
                   self->cached_rot_tex_size.y != (int)ddesc.Height)
                {
                    gsr_rotation rot = GSR_ROT_0;
                    vec2i logical_size = { (int)ddesc.Width, (int)ddesc.Height };
                    if(self->dupl_rotation == DXGI_MODE_ROTATION_ROTATE90 || self->dupl_rotation == DXGI_MODE_ROTATION_ROTATE270) {
                        /* Check logical monitor dimensions once per mode change to detect whether driver pre-rotated the surface */
                        gsr_monitor cur_mon;
                        if(get_monitor_by_name(egl->window, NULL, GSR_CONNECTION_WIN32, self->display_name, &cur_mon) &&
                           cur_mon.size.x == (int)ddesc.Height && cur_mon.size.y == (int)ddesc.Width)
                        {
                            rot = (self->dupl_rotation == DXGI_MODE_ROTATION_ROTATE90) ? GSR_ROT_90 : GSR_ROT_270;
                            logical_size = cur_mon.size;
                        }
                    } else if(self->dupl_rotation == DXGI_MODE_ROTATION_ROTATE180) {
                        rot = GSR_ROT_180;
                    }
                    self->active_rotation = rot;
                    self->cached_logical_size = logical_size;
                    self->cached_rot_mode = self->dupl_rotation;
                    self->cached_rot_tex_size = (vec2i){ (int)ddesc.Width, (int)ddesc.Height };
                }
                const vec2i logical_size = self->cached_logical_size;

                const bool size_changed = (logical_size.x != self->monitor_size.x || logical_size.y != self->monitor_size.y);
                const bool tex_changed = ((int)ddesc.Width != self->tex_size.x || (int)ddesc.Height != self->tex_size.y || ddesc.Format != self->tex_format);
                if(size_changed) {
                    self->monitor_size = logical_size;
                    if(self->params.region_size.x > 0 && self->params.region_size.y > 0) {
                        self->capture_pos = self->params.region_position;
                        self->capture_size = self->params.region_size;
                        if(self->capture_pos.x < 0) self->capture_pos.x = 0;
                        if(self->capture_pos.y < 0) self->capture_pos.y = 0;
                        if(self->capture_pos.x >= self->monitor_size.x) self->capture_pos.x = 0;
                        if(self->capture_pos.y >= self->monitor_size.y) self->capture_pos.y = 0;
                        if(self->capture_pos.x + self->capture_size.x > self->monitor_size.x)
                            self->capture_size.x = self->monitor_size.x - self->capture_pos.x;
                        if(self->capture_pos.y + self->capture_size.y > self->monitor_size.y)
                            self->capture_size.y = self->monitor_size.y - self->capture_pos.y;
                    } else {
                        self->capture_pos = (vec2i){ 0, 0 };
                        self->capture_size = self->monitor_size;
                    }
                    self->schedule_clear = true;
                }
                if(tex_changed) {
                    dxgi_setup_textures(self, (int)ddesc.Width, (int)ddesc.Height, ddesc.Format);
                }

                ID3D11DeviceContext *d3d_ctx = self->dup_context ? self->dup_context : egl->d3d11_context;
                if(self->using_interop && self->gpu_tex && !self->dup_device) {
                    ID3D11DeviceContext_CopyResource(d3d_ctx, (ID3D11Resource*)self->gpu_tex, (ID3D11Resource*)desktop_tex);
                    ID3D11DeviceContext_Flush(d3d_ctx);
                    self->have_frame = true;
                    self->frame_damaged = true;
                } else if(self->staging_tex && d3d_ctx) {
                    ID3D11DeviceContext_CopyResource(d3d_ctx, (ID3D11Resource*)self->staging_tex, (ID3D11Resource*)desktop_tex);
                    D3D11_MAPPED_SUBRESOURCE mapped;
                    if(SUCCEEDED(ID3D11DeviceContext_Map(d3d_ctx, (ID3D11Resource*)self->staging_tex, 0, D3D11_MAP_READ, 0, &mapped))) {
                        int internal_fmt = GL_RGBA8;
                        unsigned int gl_fmt = GL_BGRA;
                        unsigned int gl_type = GL_UNSIGNED_BYTE;
                        int bpp = 4;
                        dxgi_format_to_gl(self->tex_format, &internal_fmt, &gl_fmt, &gl_type, &bpp);
                        egl->glBindTexture(GL_TEXTURE_2D, self->gl_tex);
                        if(mapped.RowPitch == (UINT)(self->tex_size.x * bpp)) {
                            egl->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, self->tex_size.x, self->tex_size.y, gl_fmt, gl_type, mapped.pData);
                        } else {
                            for(int y = 0; y < self->tex_size.y; ++y) {
                                egl->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y, self->tex_size.x, 1, gl_fmt, gl_type, (const uint8_t*)mapped.pData + (size_t)y * mapped.RowPitch);
                            }
                        }
                        egl->glBindTexture(GL_TEXTURE_2D, 0);
                        ID3D11DeviceContext_Unmap(d3d_ctx, (ID3D11Resource*)self->staging_tex, 0);
                        self->have_frame = true;
                        self->frame_damaged = true;
                    }
                }
                ID3D11Texture2D_Release(desktop_tex);
            }
        }

        IDXGIResource_Release(desktop_res);
        desktop_res = NULL;
        IDXGIOutputDuplication_ReleaseFrame(self->duplication);

        if(self->have_frame)
            return true;
    }

    return self->have_frame;
}

static bool dxgi_capture_gdi_fallback(gsr_capture_dxgi *self) {
    gsr_egl *egl = self->params.egl;
    if(self->gdi_size.x != self->monitor_size.x || self->gdi_size.y != self->monitor_size.y) {
        if(!dxgi_setup_gdi_fallback(self, self->monitor_size.x, self->monitor_size.y))
            return false;
    }

    if(!BitBlt(self->gdi_mem_dc, 0, 0, self->monitor_size.x, self->monitor_size.y,
               self->gdi_screen_dc, self->monitor_pos.x, self->monitor_pos.y, SRCCOPY | CAPTUREBLT))
        return false;

    if(self->params.record_cursor) {
        CURSORINFO ci;
        memset(&ci, 0, sizeof(ci));
        ci.cbSize = sizeof(ci);
        if(GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && ci.hCursor) {
            ICONINFO ii;
            if(GetIconInfo(ci.hCursor, &ii)) {
                const int cx = ci.ptScreenPos.x - self->monitor_pos.x - (int)ii.xHotspot;
                const int cy = ci.ptScreenPos.y - self->monitor_pos.y - (int)ii.yHotspot;
                DrawIconEx(self->gdi_mem_dc, cx, cy, ci.hCursor, 0, 0, 0, NULL, DI_NORMAL);
                if(ii.hbmMask) DeleteObject(ii.hbmMask);
                if(ii.hbmColor) DeleteObject(ii.hbmColor);
            }
        }
    }

    if(self->tex_format != DXGI_FORMAT_B8G8R8A8_UNORM ||
       self->tex_size.x != self->monitor_size.x || self->tex_size.y != self->monitor_size.y)
    {
        dxgi_setup_textures(self, self->monitor_size.x, self->monitor_size.y, DXGI_FORMAT_B8G8R8A8_UNORM);
    }

    if(self->using_interop && self->gpu_tex && egl->d3d11_context) {
        /* Upload directly into the D3D11 interop texture so WGL_NV_DX_interop2 stays intact for subsequent DXGI frames */
        ID3D11DeviceContext_UpdateSubresource(egl->d3d11_context, (ID3D11Resource*)self->gpu_tex, 0, NULL, self->gdi_bits, (UINT)(self->monitor_size.x * 4), 0);
        ID3D11DeviceContext_Flush(egl->d3d11_context);
    } else if(self->using_interop) {
        /* Switch gl_tex to non-interop upload texture */
        dxgi_release_textures(self);
        egl->glGenTextures(1, &self->gl_tex);
        egl->glBindTexture(GL_TEXTURE_2D, self->gl_tex);
        egl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, self->monitor_size.x, self->monitor_size.y, 0, GL_BGRA, GL_UNSIGNED_BYTE, self->gdi_bits);
        egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ONE);
        egl->glBindTexture(GL_TEXTURE_2D, 0);
    } else {
        egl->glBindTexture(GL_TEXTURE_2D, self->gl_tex);
        egl->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, self->monitor_size.x, self->monitor_size.y, GL_BGRA, GL_UNSIGNED_BYTE, self->gdi_bits);
        egl->glBindTexture(GL_TEXTURE_2D, 0);
    }

    self->have_frame = true;
    self->frame_damaged = true;
    return true;
}

static bool dxgi_switch_monitor(gsr_capture_dxgi *self, const char *new_display_name) {
    gsr_egl *egl = self->params.egl;
    gsr_monitor new_mon;
    memset(&new_mon, 0, sizeof(new_mon));
    if(!get_monitor_by_name(egl->window, NULL, GSR_CONNECTION_WIN32, new_display_name, &new_mon))
        return false;

    snprintf(self->display_name, sizeof(self->display_name), "%s", new_mon.name);
    self->monitor_pos = new_mon.pos;
    self->monitor_size = new_mon.size;
    self->capture_pos = (vec2i){0, 0};
    self->capture_size = new_mon.size;
    self->monitor_hdr_valid = gsr_window_get_monitor_hdr_info(egl->window, self->display_name, &self->monitor_hdr_info);
    self->schedule_clear = true;
    self->have_frame = false;
    self->cursor_tex_valid = false;
    self->frame_damaged = true;

    if(!dxgi_create_duplication(self)) {
        self->using_gdi_fallback = true;
        self->last_recreate_attempt = clock_get_monotonic_seconds();
        dxgi_setup_gdi_fallback(self, self->monitor_size.x, self->monitor_size.y);
    }

    gsr_log(GSR_LOG_LEVEL_INFO, "dxgi: focused monitor switched to \"%s\" (%dx%d)",
            self->display_name, self->monitor_size.x, self->monitor_size.y);
    return true;
}

static void dxgi_check_focused_monitor(gsr_capture_dxgi *self) {
    if(!self->follow_focused_monitor)
        return;

    const double now = clock_get_monotonic_seconds();
    if(now - self->last_focus_check_time < 0.1)
        return;
    self->last_focus_check_time = now;

    char focused_name[64];
    if(dxgi_get_focused_monitor_name(focused_name, sizeof(focused_name)) &&
       !monitor_names_equal(focused_name, self->display_name))
    {
        dxgi_switch_monitor(self, focused_name);
    }
}

static int gsr_capture_dxgi_start(gsr_capture *cap, gsr_capture_metadata *capture_metadata) {
    gsr_capture_dxgi *self = cap->priv;
    gsr_egl *egl = self->params.egl;

    self->follow_focused_monitor = self->params.follow_focused_monitor ||
        (self->params.display_to_capture && strcmp(self->params.display_to_capture, "focused_monitor") == 0);
    self->last_focus_check_time = clock_get_monotonic_seconds();

    char initial_display[64];
    const char *target_display = self->params.display_to_capture;
    if(self->follow_focused_monitor) {
        if(dxgi_get_focused_monitor_name(initial_display, sizeof(initial_display)))
            target_display = initial_display;
        else
            target_display = "screen";
    }

    gsr_monitor mon;
    memset(&mon, 0, sizeof(mon));
    if(!get_monitor_by_name(egl->window, NULL, GSR_CONNECTION_WIN32, target_display, &mon)) {
        if(!self->follow_focused_monitor || !get_monitor_by_name(egl->window, NULL, GSR_CONNECTION_WIN32, "screen", &mon)) {
            gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_capture_dxgi_start: monitor \"%s\" not found", target_display ? target_display : "");
            return -1;
        }
    }

    snprintf(self->display_name, sizeof(self->display_name), "%s", mon.name);
    self->monitor_pos = mon.pos;
    self->monitor_size = mon.size;
    self->monitor_hdr_valid = gsr_window_get_monitor_hdr_info(egl->window, self->display_name, &self->monitor_hdr_info);

    if(self->params.region_size.x > 0 && self->params.region_size.y > 0) {
        self->capture_pos = self->params.region_position;
        self->capture_size = self->params.region_size;
        if(self->capture_pos.x < 0) self->capture_pos.x = 0;
        if(self->capture_pos.y < 0) self->capture_pos.y = 0;
        if(self->capture_pos.x + self->capture_size.x > self->monitor_size.x)
            self->capture_size.x = self->monitor_size.x - self->capture_pos.x;
        if(self->capture_pos.y + self->capture_size.y > self->monitor_size.y)
            self->capture_size.y = self->monitor_size.y - self->capture_pos.y;
    } else {
        self->capture_pos = (vec2i){0, 0};
        self->capture_size = self->monitor_size;
    }

    if(self->capture_size.x <= 0 || self->capture_size.y <= 0) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_capture_dxgi_start: invalid capture size %dx%d", self->capture_size.x, self->capture_size.y);
        return -1;
    }

    if(self->params.output_resolution.x > 0 && self->params.output_resolution.y > 0) {
        self->output_size = scale_keep_aspect_ratio(self->capture_size, self->params.output_resolution);
    } else {
        self->output_size = self->capture_size;
    }

    capture_metadata->video_size = self->output_size;
    capture_metadata->recording_size = self->output_size;

    if(!dxgi_setup_textures(self, self->monitor_size.x, self->monitor_size.y, DXGI_FORMAT_B8G8R8A8_UNORM)) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_capture_dxgi_start: failed to setup capture textures");
        return -1;
    }

    if(!dxgi_create_duplication(self)) {
        self->using_gdi_fallback = true;
        self->last_recreate_attempt = clock_get_monotonic_seconds();
        if(!dxgi_setup_gdi_fallback(self, self->monitor_size.x, self->monitor_size.y)) {
            gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_capture_dxgi_start: both DXGI duplication and GDI fallback failed");
            return -1;
        }
    }

    self->frame_damaged = true;
    return 0;
}

static void gsr_capture_dxgi_tick(gsr_capture *cap) {
    gsr_capture_dxgi *self = cap->priv;
    dxgi_check_focused_monitor(self);
    dxgi_acquire_frame(self);
    self->acquired_this_tick = true;
}

static void dxgi_apply_hdr_color_transforms(gsr_capture_dxgi *self, gsr_color_conversion *color_conversion) {
    const bool is_scrgb = !self->using_gdi_fallback && self->tex_format == DXGI_FORMAT_R16G16B16A16_FLOAT;
    const bool is_pq10 = !self->using_gdi_fallback && self->tex_format == DXGI_FORMAT_R10G10B10A2_UNORM && self->monitor_hdr_valid;
    const float peak_nits = (self->monitor_hdr_valid && self->monitor_hdr_info.max_peak_luminance > 0.0f)
        ? self->monitor_hdr_info.max_peak_luminance : 1000.0f;
    const float sdr_white_nits = (self->monitor_hdr_valid && self->monitor_hdr_info.sdr_white_luminance > 0.0f)
        ? self->monitor_hdr_info.sdr_white_luminance : GSR_DXGI_SDR_WHITE_NITS;

    if(is_scrgb) {
        /* Windows DWM scRGB: linear BT.709 where 1.0 = 80 nits -> linear BT.2020 normalized to 10000 nits -> PQ */
        float m[9];
        const float scale = GSR_DXGI_SCRGB_WHITE_NITS / GSR_DXGI_PQ_MAX_NITS;
        for(int i = 0; i < 9; ++i)
            m[i] = GSR_BT709_TO_BT2020[i] * scale;
        gsr_color_conversion_set_color_matrix(color_conversion, m, GSR_COLOR_MATRIX_TRANSFER_LINEAR_TO_PQ);
        gsr_color_conversion_set_hdr_to_sdr_tone_mapping(color_conversion, !self->params.hdr, peak_nits, sdr_white_nits);
    } else if(is_pq10) {
        gsr_color_conversion_set_color_matrix(color_conversion, NULL, GSR_COLOR_MATRIX_TRANSFER_PQ);
        gsr_color_conversion_set_hdr_to_sdr_tone_mapping(color_conversion, !self->params.hdr, peak_nits, sdr_white_nits);
    } else if(self->params.hdr) {
        /* 8-bit SDR surface recorded into an HDR BT.2020 PQ stream */
        float m[9];
        const float scale = GSR_DXGI_SDR_WHITE_NITS / GSR_DXGI_PQ_MAX_NITS;
        for(int i = 0; i < 9; ++i)
            m[i] = GSR_BT709_TO_BT2020[i] * scale;
        gsr_color_conversion_set_color_matrix(color_conversion, m, GSR_COLOR_MATRIX_TRANSFER_GAMMA22_TO_PQ);
        gsr_color_conversion_set_hdr_to_sdr_tone_mapping(color_conversion, false, 0.0f, 0.0f);
    } else {
        gsr_color_conversion_set_color_matrix(color_conversion, NULL, GSR_COLOR_MATRIX_TRANSFER_PQ);
        gsr_color_conversion_set_hdr_to_sdr_tone_mapping(color_conversion, false, 0.0f, 0.0f);
    }
}

static int gsr_capture_dxgi_capture(gsr_capture *cap, gsr_capture_metadata *capture_metadata, gsr_color_conversion *color_conversion) {
    gsr_capture_dxgi *self = cap->priv;
    gsr_egl *egl = self->params.egl;

    bool ok = false;
    if(self->acquired_this_tick) {
        self->acquired_this_tick = false;
        ok = (!self->using_gdi_fallback && self->have_frame);
    } else {
        dxgi_check_focused_monitor(self);
        ok = dxgi_acquire_frame(self);
    }

    if(!ok) {
        if(!dxgi_capture_gdi_fallback(self))
            return -1;
    }

    if(self->schedule_clear) {
        self->schedule_clear = false;
        gsr_color_conversion_clear(color_conversion);
    }

    const vec2i output_size = scale_keep_aspect_ratio(self->capture_size, capture_metadata->recording_size);
    const vec2i target_pos = gsr_capture_get_target_position(output_size, capture_metadata);

    if(self->using_interop && self->interop_handle) {
        if(!egl->wglDXLockObjectsNV(egl->wgl_dx_device, 1, &self->interop_handle))
            return -1;
    }

    /* DXGI/D3D11 B8G8R8A8 texture maps to RGB when swizzled via GSR_SOURCE_COLOR_BGR if uploaded as RGBA,
       but with WGL_NV_DX_interop2 on B8G8R8A8_UNORM, OpenGL samples R,G,B in the correct channel order already! */
    const gsr_source_color src_color = GSR_SOURCE_COLOR_RGB;
    const gsr_rotation draw_rot = self->using_gdi_fallback ? GSR_ROT_0 : self->active_rotation;
    const vec2i draw_tex_size = self->using_gdi_fallback ? self->monitor_size : self->tex_size;

    dxgi_apply_hdr_color_transforms(self, color_conversion);

    gsr_color_conversion_draw(
        color_conversion, self->gl_tex,
        target_pos, output_size,
        self->capture_pos, self->capture_size, draw_tex_size,
        draw_rot, capture_metadata->flip, src_color, false);

    if(self->using_interop && self->interop_handle) {
        egl->wglDXUnlockObjectsNV(egl->wgl_dx_device, 1, &self->interop_handle);
    }

    /* Draw DXGI hardware pointer overlay when active and not using GDI fallback */
    if(!self->using_gdi_fallback && self->params.record_cursor && self->cursor_visible && self->cursor_tex_valid) {
        const double sx = (double)output_size.x / (double)self->capture_size.x;
        const double sy = (double)output_size.y / (double)self->capture_size.y;
        const vec2i cpos = {
            target_pos.x + (int)((self->cursor_pos.x - self->capture_pos.x) * sx),
            target_pos.y + (int)((self->cursor_pos.y - self->capture_pos.y) * sy)
        };
        const vec2i csize = {
            (int)(self->cursor_size.x * sx),
            (int)(self->cursor_size.y * sy)
        };

        int dst_x1 = cpos.x;
        int dst_y1 = cpos.y;
        int dst_x2 = cpos.x + csize.x;
        int dst_y2 = cpos.y + csize.y;
        const int clip_x1 = target_pos.x;
        const int clip_y1 = target_pos.y;
        const int clip_x2 = target_pos.x + output_size.x;
        const int clip_y2 = target_pos.y + output_size.y;

        if(dst_x2 > clip_x1 && dst_y2 > clip_y1 && dst_x1 < clip_x2 && dst_y1 < clip_y2 && csize.x > 0 && csize.y > 0) {
            int src_x1 = 0, src_y1 = 0;
            int src_x2 = self->cursor_size.x, src_y2 = self->cursor_size.y;
            if(dst_x1 < clip_x1) { src_x1 += (int)((clip_x1 - dst_x1) / sx); dst_x1 = clip_x1; }
            if(dst_y1 < clip_y1) { src_y1 += (int)((clip_y1 - dst_y1) / sy); dst_y1 = clip_y1; }
            if(dst_x2 > clip_x2) { src_x2 -= (int)((dst_x2 - clip_x2) / sx); dst_x2 = clip_x2; }
            if(dst_y2 > clip_y2) { src_y2 -= (int)((dst_y2 - clip_y2) / sy); dst_y2 = clip_y2; }

            if(src_x2 > src_x1 && src_y2 > src_y1 && dst_x2 > dst_x1 && dst_y2 > dst_y1) {
                gsr_color_conversion_set_hdr_to_sdr_tone_mapping(color_conversion, false, 0.0f, 0.0f);
                if(self->params.hdr) {
                    float m[9];
                    const float scale = GSR_DXGI_SDR_WHITE_NITS / GSR_DXGI_PQ_MAX_NITS;
                    for(int i = 0; i < 9; ++i)
                        m[i] = GSR_BT709_TO_BT2020[i] * scale;
                    gsr_color_conversion_set_color_matrix(color_conversion, m, GSR_COLOR_MATRIX_TRANSFER_GAMMA22_TO_PQ);
                } else {
                    gsr_color_conversion_set_color_matrix(color_conversion, NULL, GSR_COLOR_MATRIX_TRANSFER_PQ);
                }
                egl->glEnable(GL_BLEND);
                egl->glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                gsr_color_conversion_draw(
                    color_conversion, self->cursor_tex,
                    (vec2i){ dst_x1, dst_y1 }, (vec2i){ dst_x2 - dst_x1, dst_y2 - dst_y1 },
                    (vec2i){ src_x1, src_y1 }, (vec2i){ src_x2 - src_x1, src_y2 - src_y1 }, self->cursor_size,
                    GSR_ROT_0, capture_metadata->flip, GSR_SOURCE_COLOR_RGB, false);
                egl->glDisable(GL_BLEND);
            }
        }
    }

    gsr_color_conversion_set_hdr_to_sdr_tone_mapping(color_conversion, false, 0.0f, 0.0f);
    gsr_color_conversion_set_color_matrix(color_conversion, NULL, GSR_COLOR_MATRIX_TRANSFER_PQ);

    return 0;
}

static bool gsr_capture_dxgi_get_hdr_metadata(gsr_capture *cap, AVMasteringDisplayMetadata *mdm, AVContentLightMetadata *clm) {
    gsr_capture_dxgi *self = cap->priv;
    if(!self->monitor_hdr_valid)
        return false;

    const gsr_monitor_hdr_info *hdr = &self->monitor_hdr_info;
    if(hdr->primaries_valid) {
        mdm->display_primaries[0][0] = av_d2q(hdr->primaries.red_x, 50000);
        mdm->display_primaries[0][1] = av_d2q(hdr->primaries.red_y, 50000);
        mdm->display_primaries[1][0] = av_d2q(hdr->primaries.green_x, 50000);
        mdm->display_primaries[1][1] = av_d2q(hdr->primaries.green_y, 50000);
        mdm->display_primaries[2][0] = av_d2q(hdr->primaries.blue_x, 50000);
        mdm->display_primaries[2][1] = av_d2q(hdr->primaries.blue_y, 50000);
        mdm->white_point[0] = av_d2q(hdr->primaries.white_x, 50000);
        mdm->white_point[1] = av_d2q(hdr->primaries.white_y, 50000);
        mdm->has_primaries = 1;
    }
    mdm->min_luminance = av_d2q(0.005, 10000);
    mdm->max_luminance = av_d2q(hdr->max_peak_luminance, 10000);
    mdm->has_luminance = 1;

    clm->MaxCLL = (unsigned int)hdr->max_peak_luminance;
    clm->MaxFALL = (unsigned int)(hdr->max_peak_luminance * 0.5f);
    return true;
}

static bool gsr_capture_dxgi_is_damaged(gsr_capture *cap) {
    gsr_capture_dxgi *self = cap->priv;
    return self->frame_damaged || self->using_gdi_fallback || !self->have_frame;
}

static void gsr_capture_dxgi_clear_damage(gsr_capture *cap) {
    gsr_capture_dxgi *self = cap->priv;
    self->frame_damaged = false;
}

static void gsr_capture_dxgi_destroy(gsr_capture *cap) {
    if(cap->priv) {
        gsr_capture_dxgi *self = cap->priv;
        dxgi_release_duplication(self);
        dxgi_release_textures(self);
        dxgi_release_gdi(self);
        if(self->cursor_tex && self->params.egl && self->params.egl->glDeleteTextures) {
            self->params.egl->glDeleteTextures(1, &self->cursor_tex);
            self->cursor_tex = 0;
        }
        free(self->cursor_shape_buf);
        free(self);
        cap->priv = NULL;
    }
    free(cap);
}

gsr_capture* gsr_capture_dxgi_create(const gsr_capture_dxgi_params *params) {
    if(!params || !params->egl)
        return NULL;

    gsr_capture *cap = calloc(1, sizeof(gsr_capture));
    gsr_capture_dxgi *self = calloc(1, sizeof(gsr_capture_dxgi));
    if(!cap || !self) {
        free(cap);
        free(self);
        return NULL;
    }

    self->params = *params;

    *cap = (gsr_capture){
        .start = gsr_capture_dxgi_start,
        .tick = gsr_capture_dxgi_tick,
        .capture = gsr_capture_dxgi_capture,
        .get_frame_hdr_metadata = gsr_capture_dxgi_get_hdr_metadata,
        .is_damaged = gsr_capture_dxgi_is_damaged,
        .clear_damage = gsr_capture_dxgi_clear_damage,
        .destroy = gsr_capture_dxgi_destroy,
        .priv = self
    };
    return cap;
}

#endif /* _WIN32 */
