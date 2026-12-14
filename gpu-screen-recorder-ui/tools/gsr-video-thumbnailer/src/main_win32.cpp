#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "win32_utf8_argv.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <propvarutil.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define THUMBNAIL_MAX_WIDTH  640
#define THUMBNAIL_MAX_HEIGHT 360

static std::wstring utf8_to_wide(const char *s) {
    if (!s || !*s) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring w((size_t)n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
    return w;
}

static void query_mf_visible_rect(IMFMediaType *mt, UINT32 container_w, UINT32 container_h,
                                  UINT32 buf_w, UINT32 buf_h,
                                  int &crop_x, int &crop_y, int &vis_w, int &vis_h) {
    crop_x = 0;
    crop_y = 0;
    vis_w = (int)buf_w;
    vis_h = (int)buf_h;
    if (mt) {
        MFVideoArea area{};
        UINT32 blob_size = 0;
        if ((SUCCEEDED(mt->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, (UINT8*)&area, sizeof(area), &blob_size)) && blob_size == sizeof(area) &&
             area.Area.cx > 0 && area.Area.cy > 0) ||
            (SUCCEEDED(mt->GetBlob(MF_MT_GEOMETRIC_APERTURE, (UINT8*)&area, sizeof(area), &blob_size)) && blob_size == sizeof(area) &&
             area.Area.cx > 0 && area.Area.cy > 0)) {
            int ox = std::max(0, (int)area.OffsetX.value);
            int oy = std::max(0, (int)area.OffsetY.value);
            int aw = (int)area.Area.cx;
            int ah = (int)area.Area.cy;
            if (ox + aw <= (int)buf_w && oy + ah <= (int)buf_h) {
                crop_x = ox;
                crop_y = oy;
                vis_w = aw;
                vis_h = ah;
                return;
            }
        }
    }
    if (container_w > 0 && container_h > 0 && container_w <= buf_w && container_h <= buf_h) {
        vis_w = (int)container_w;
        vis_h = (int)container_h;
    }
}

static bool decode_frame(IMFSourceReader *reader, UINT32 container_w, UINT32 container_h,
                         std::vector<uint8_t> &out_rgb, int &out_w, int &out_h) {
    for (int tries = 0; tries < 60; ++tries) {
        DWORD stream_idx = 0, flags = 0;
        LONGLONG ts = 0;
        IMFSample *sample = nullptr;
        HRESULT hr = reader->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &stream_idx, &flags, &ts, &sample);
        if (FAILED(hr))
            return false;
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            if (sample) sample->Release();
            return false;
        }
        if (!sample)
            continue;

        IMFMediaType *cur_type = nullptr;
        if (FAILED(reader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur_type)) || !cur_type) {
            sample->Release();
            return false;
        }

        UINT32 width = 0, height = 0;
        MFGetAttributeSize(cur_type, MF_MT_FRAME_SIZE, &width, &height);
        INT32 default_stride = 0;
        if (FAILED(cur_type->GetUINT32(MF_MT_DEFAULT_STRIDE, (UINT32*)&default_stride)))
            default_stride = (INT32)(width * 4);
        int crop_x = 0, crop_y = 0, vis_w = (int)width, vis_h = (int)height;
        query_mf_visible_rect(cur_type, container_w, container_h, width, height, crop_x, crop_y, vis_w, vis_h);
        cur_type->Release();

        if (width == 0 || height == 0 || vis_w <= 0 || vis_h <= 0) {
            sample->Release();
            return false;
        }

        IMFMediaBuffer *buf = nullptr;
        hr = sample->ConvertToContiguousBuffer(&buf);
        if (FAILED(hr) || !buf) {
            sample->Release();
            return false;
        }

        BYTE *src_data = nullptr;
        LONG pitch = default_stride;
        bool locked_2d = false;
        IMF2DBuffer *buf2d = nullptr;
        if (SUCCEEDED(buf->QueryInterface(IID_PPV_ARGS(&buf2d))) && buf2d) {
            if (SUCCEEDED(buf2d->Lock2D(&src_data, &pitch)))
                locked_2d = true;
            else {
                buf2d->Release();
                buf2d = nullptr;
            }
        }
        DWORD max_len = 0, cur_len = 0;
        if (!locked_2d) {
            if (FAILED(buf->Lock(&src_data, &max_len, &cur_len))) {
                buf->Release();
                sample->Release();
                return false;
            }
            if (pitch < 0)
                src_data += (size_t)(-pitch) * (size_t)(height - 1);
        }

        out_w = vis_w;
        out_h = vis_h;
        out_rgb.resize((size_t)out_w * (size_t)out_h * 3);

        for (int y = 0; y < out_h; ++y) {
            const BYTE *row = src_data + (ptrdiff_t)(y + crop_y) * (ptrdiff_t)pitch + (ptrdiff_t)crop_x * 4;
            uint8_t *dst = out_rgb.data() + (size_t)y * (size_t)out_w * 3;
            for (int x = 0; x < out_w; ++x) {
                /* MFVideoFormat_RGB32 is BGRX in memory */
                dst[x * 3 + 0] = row[x * 4 + 2];
                dst[x * 3 + 1] = row[x * 4 + 1];
                dst[x * 3 + 2] = row[x * 4 + 0];
            }
        }

        if (locked_2d) {
            buf2d->Unlock2D();
            buf2d->Release();
        } else {
            buf->Unlock();
        }
        buf->Release();
        sample->Release();
        return true;
    }
    return false;
}

static void resize_rgb_bilinear(const std::vector<uint8_t> &src, int sw, int sh,
                                std::vector<uint8_t> &dst, int dw, int dh) {
    dst.resize((size_t)dw * (size_t)dh * 3);
    const float x_ratio = (float)sw / (float)dw;
    const float y_ratio = (float)sh / (float)dh;

    for (int y = 0; y < dh; ++y) {
        float sy = (y + 0.5f) * y_ratio - 0.5f;
        int y0 = std::clamp((int)std::floor(sy), 0, sh - 1);
        int y1 = std::min(y0 + 1, sh - 1);
        float fy = std::clamp(sy - (float)y0, 0.0f, 1.0f);

        for (int x = 0; x < dw; ++x) {
            float sx = (x + 0.5f) * x_ratio - 0.5f;
            int x0 = std::clamp((int)std::floor(sx), 0, sw - 1);
            int x1 = std::min(x0 + 1, sw - 1);
            float fx = std::clamp(sx - (float)x0, 0.0f, 1.0f);

            const uint8_t *p00 = src.data() + ((size_t)y0 * sw + x0) * 3;
            const uint8_t *p10 = src.data() + ((size_t)y0 * sw + x1) * 3;
            const uint8_t *p01 = src.data() + ((size_t)y1 * sw + x0) * 3;
            const uint8_t *p11 = src.data() + ((size_t)y1 * sw + x1) * 3;
            uint8_t *out = dst.data() + ((size_t)y * dw + x) * 3;

            for (int c = 0; c < 3; ++c) {
                float top = p00[c] * (1.0f - fx) + p10[c] * fx;
                float bot = p01[c] * (1.0f - fx) + p11[c] * fx;
                float val = top * (1.0f - fy) + bot * fy;
                out[c] = (uint8_t)std::clamp((int)std::lround(val), 0, 255);
            }
        }
    }
}

struct JpgWriteCtx {
    FILE *fp;
};

static void jpg_write_cb(void *ctx, void *data, int size) {
    JpgWriteCtx *w = static_cast<JpgWriteCtx*>(ctx);
    if (w && w->fp && size > 0)
        fwrite(data, 1, (size_t)size, w->fp);
}

int main(int argc, char **argv) {
    gsr_win32_utf8_argv utf8_argv_state;
    gsr_win32_get_utf8_argv(&argc, &argv, &utf8_argv_state);

    if (argc != 3) {
        fprintf(stderr, "usage: %s <video-filepath> <output-jpeg-filepath>\n", argv[0]);
        return 1;
    }

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool co_inited = SUCCEEDED(hr);
    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_FULL))) {
        if (co_inited) CoUninitialize();
        return 1;
    }

    IMFAttributes *attrs = nullptr;
    MFCreateAttributes(&attrs, 2);
    if (attrs) {
        attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    }

    std::wstring winput = utf8_to_wide(argv[1]);
    IMFSourceReader *reader = nullptr;
    hr = MFCreateSourceReaderFromURL(winput.c_str(), attrs, &reader);
    if (attrs) attrs->Release();

    if (FAILED(hr) || !reader) {
        fprintf(stderr, "gsr-video-thumbnailer: failed to open %s\n", argv[1]);
        MFShutdown();
        if (co_inited) CoUninitialize();
        return 1;
    }

    reader->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    reader->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);

    IMFMediaType *out_type = nullptr;
    MFCreateMediaType(&out_type);
    out_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    out_type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    hr = reader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, out_type);
    out_type->Release();
    if (FAILED(hr)) {
        fprintf(stderr, "gsr-video-thumbnailer: failed to set RGB32 output\n");
        reader->Release();
        MFShutdown();
        if (co_inited) CoUninitialize();
        return 1;
    }

    /* Capture container display dimensions before ReadSample expands MF_MT_FRAME_SIZE to macroblock-aligned size */
    UINT32 container_w = 0, container_h = 0;
    {
        IMFMediaType *init_type = nullptr;
        if (SUCCEEDED(reader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &init_type)) && init_type) {
            MFGetAttributeSize(init_type, MF_MT_FRAME_SIZE, &container_w, &container_h);
            init_type->Release();
        }
    }

    /* Seek to ~15% (capped at 3s) for a representative frame */
    PROPVARIANT dur_var;
    PropVariantInit(&dur_var);
    if (SUCCEEDED(reader->GetPresentationAttribute((DWORD)MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &dur_var)) &&
        (dur_var.vt == VT_UI8 || dur_var.vt == VT_I8)) {
        uint64_t dur = (dur_var.vt == VT_UI8) ? dur_var.uhVal.QuadPart : (uint64_t)dur_var.hVal.QuadPart;
        uint64_t seek_pos = dur / 7;
        if (seek_pos > 30000000ULL) seek_pos = 30000000ULL;
        if (seek_pos > 2000000ULL) {
            PROPVARIANT pos_var;
            PropVariantInit(&pos_var);
            pos_var.vt = VT_I8;
            pos_var.hVal.QuadPart = (LONGLONG)seek_pos;
            reader->SetCurrentPosition(GUID_NULL, pos_var);
            PropVariantClear(&pos_var);
        }
    }
    PropVariantClear(&dur_var);

    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    bool ok = decode_frame(reader, container_w, container_h, rgb, w, h);
    if (!ok) {
        /* Fallback to start of stream */
        PROPVARIANT pos_var;
        PropVariantInit(&pos_var);
        pos_var.vt = VT_I8;
        pos_var.hVal.QuadPart = 0;
        reader->SetCurrentPosition(GUID_NULL, pos_var);
        PropVariantClear(&pos_var);
        ok = decode_frame(reader, container_w, container_h, rgb, w, h);
    }

    reader->Release();
    MFShutdown();
    if (co_inited) CoUninitialize();

    if (!ok || w <= 0 || h <= 0) {
        fprintf(stderr, "gsr-video-thumbnailer: failed to decode video frame from %s\n", argv[1]);
        return 1;
    }

    int tw = w, th = h;
    if (tw > THUMBNAIL_MAX_WIDTH || th > THUMBNAIL_MAX_HEIGHT) {
        double scale = std::min((double)THUMBNAIL_MAX_WIDTH / (double)tw, (double)THUMBNAIL_MAX_HEIGHT / (double)th);
        tw = std::max(1, (int)std::lround(tw * scale));
        th = std::max(1, (int)std::lround(th * scale));
    }

    std::vector<uint8_t> thumb_rgb;
    const uint8_t *write_pixels = rgb.data();
    if (tw != w || th != h) {
        resize_rgb_bilinear(rgb, w, h, thumb_rgb, tw, th);
        write_pixels = thumb_rgb.data();
    }

    std::string tmp_path = std::string(argv[2]) + "." + std::to_string((unsigned long)GetCurrentProcessId()) + ".tmp";
    std::wstring wtmp = utf8_to_wide(tmp_path.c_str());
    std::wstring wout = utf8_to_wide(argv[2]);

    FILE *fp = _wfopen(wtmp.c_str(), L"wb");
    if (!fp) {
        fprintf(stderr, "gsr-video-thumbnailer: failed to open temp file %s\n", tmp_path.c_str());
        return 1;
    }

    JpgWriteCtx ctx{ fp };
    int wrote = stbi_write_jpg_to_func(jpg_write_cb, &ctx, tw, th, 3, write_pixels, 85);
    fclose(fp);

    if (!wrote) {
        DeleteFileW(wtmp.c_str());
        return 1;
    }

    if (!MoveFileExW(wtmp.c_str(), wout.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(wtmp.c_str());
        return 1;
    }

    return 0;
}

#endif /* _WIN32 */
