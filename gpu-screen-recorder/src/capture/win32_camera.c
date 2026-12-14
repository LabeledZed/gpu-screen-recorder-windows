#ifdef _WIN32

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>

#include "../../include/capture/v4l2.h"
#include "../../include/egl.h"
#include "../../include/utils.h"
#include "../../include/log.h"

#ifndef GL_TEXTURE_SWIZZLE_A
#define GL_TEXTURE_SWIZZLE_A 0x8E45
#endif
#ifndef GL_ONE
#define GL_ONE 1
#endif
#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif

const char* gsr_capture_v4l2_pixfmt_to_string(gsr_capture_v4l2_pixfmt pixfmt) {
    switch(pixfmt) {
        case GSR_CAPTURE_V4L2_PIXFMT_AUTO:  return "auto";
        case GSR_CAPTURE_V4L2_PIXFMT_YUYV:  return "yuyv";
        case GSR_CAPTURE_V4L2_PIXFMT_MJPEG: return "mjpeg";
    }
    return "yuyv";
}

uint32_t gsr_capture_v4l2_framerate_to_number(gsr_capture_v4l2_framerate framerate) {
    if(framerate.numerator == 0)
        return 0;
    return (uint32_t)round((double)framerate.denominator / (double)framerate.numerator);
}

static bool mf_subtype_to_gsr_pixfmt(const GUID *subtype, gsr_capture_v4l2_pixfmt *out_fmt, bool allow_fallback) {
    if(IsEqualGUID(subtype, &MFVideoFormat_YUY2)) {
        *out_fmt = GSR_CAPTURE_V4L2_PIXFMT_YUYV;
        return true;
    }
    if(IsEqualGUID(subtype, &MFVideoFormat_MJPG)) {
        *out_fmt = GSR_CAPTURE_V4L2_PIXFMT_MJPEG;
        return true;
    }
    if(allow_fallback && (
        IsEqualGUID(subtype, &MFVideoFormat_NV12) ||
        IsEqualGUID(subtype, &MFVideoFormat_RGB32) ||
        IsEqualGUID(subtype, &MFVideoFormat_RGB24) ||
        IsEqualGUID(subtype, &MFVideoFormat_I420) ||
        IsEqualGUID(subtype, &MFVideoFormat_IYUV) ||
        IsEqualGUID(subtype, &MFVideoFormat_UYVY)))
    {
        *out_fmt = GSR_CAPTURE_V4L2_PIXFMT_YUYV;
        return true;
    }
    return false;
}

static bool mf_get_type_info(IMFMediaType *mt, UINT32 *out_w, UINT32 *out_h, UINT32 *out_fps_num, UINT32 *out_fps_den, GUID *out_subtype) {
    UINT64 frame_size = 0;
    if(FAILED(IMFMediaType_GetUINT64(mt, &MF_MT_FRAME_SIZE, &frame_size)))
        return false;
    *out_w = (UINT32)(frame_size >> 32);
    *out_h = (UINT32)(frame_size & 0xFFFFFFFFu);
    if(*out_w == 0 || *out_h == 0)
        return false;

    UINT64 frame_rate = 0;
    if(SUCCEEDED(IMFMediaType_GetUINT64(mt, &MF_MT_FRAME_RATE, &frame_rate))) {
        *out_fps_num = (UINT32)(frame_rate >> 32);
        *out_fps_den = (UINT32)(frame_rate & 0xFFFFFFFFu);
    } else {
        *out_fps_num = 30;
        *out_fps_den = 1;
    }
    if(*out_fps_num == 0 || *out_fps_den == 0) {
        *out_fps_num = 30;
        *out_fps_den = 1;
    }

    if(FAILED(IMFMediaType_GetGUID(mt, &MF_MT_SUBTYPE, out_subtype)))
        return false;

    return true;
}

typedef struct {
    gsr_capture_v4l2_supported_setup setup;
    uint32_t fps_rounded;
} win32_listed_setup;

static bool setup_already_listed(const win32_listed_setup *list, size_t count, gsr_capture_v4l2_pixfmt pixfmt, uint32_t w, uint32_t h, uint32_t fps) {
    for(size_t i = 0; i < count; ++i) {
        if(list[i].setup.pixfmt == pixfmt &&
           list[i].setup.resolution.width == w &&
           list[i].setup.resolution.height == h &&
           list[i].fps_rounded == fps)
            return true;
    }
    return false;
}

void gsr_capture_v4l2_list_devices(v4l2_devices_query_callback callback, void *userdata) {
    if(!callback)
        return;

    HRESULT co_hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    const bool co_inited = (co_hr == S_OK || co_hr == S_FALSE);
    if(FAILED(MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET))) {
        if(co_inited) CoUninitialize();
        return;
    }

    IMFAttributes *attrs = NULL;
    IMFActivate **devices = NULL;
    UINT32 count = 0;
    if(SUCCEEDED(MFCreateAttributes(&attrs, 1)) && attrs) {
        if(SUCCEEDED(IMFAttributes_SetGUID(attrs, &MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, &MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID))) {
            MFEnumDeviceSources(attrs, &devices, &count);
        }
        IMFAttributes_Release(attrs);
    }

    for(UINT32 i = 0; i < count; ++i) {
        IMFMediaSource *source = NULL;
        if(FAILED(IMFActivate_ActivateObject(devices[i], &IID_IMFMediaSource, (void**)&source)) || !source)
            continue;

        IMFSourceReader *reader = NULL;
        if(SUCCEEDED(MFCreateSourceReaderFromMediaSource(source, NULL, &reader)) && reader) {
            win32_listed_setup listed[256];
            size_t num_listed = 0;

            /* First pass: native YUY2 and MJPG; second pass fallback for NV12/RGB virtual cameras */
            for(int pass = 0; pass < 2; ++pass) {
                if(pass == 1 && num_listed > 0)
                    break;
                const bool allow_fallback = (pass == 1);

                for(DWORD mt_idx = 0; mt_idx < 512 && num_listed < 256; ++mt_idx) {
                    IMFMediaType *mt = NULL;
                    HRESULT hr = IMFSourceReader_GetNativeMediaType(reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, mt_idx, &mt);
                    if(hr == MF_E_NO_MORE_TYPES)
                        break;
                    if(FAILED(hr) || !mt)
                        continue;

                    UINT32 w = 0, h = 0, fps_num = 0, fps_den = 1;
                    GUID subtype = GUID_NULL;
                    if(mf_get_type_info(mt, &w, &h, &fps_num, &fps_den, &subtype)) {
                        gsr_capture_v4l2_pixfmt pixfmt = GSR_CAPTURE_V4L2_PIXFMT_YUYV;
                        if(mf_subtype_to_gsr_pixfmt(&subtype, &pixfmt, allow_fallback)) {
                            const gsr_capture_v4l2_framerate fr = { .denominator = fps_num, .numerator = fps_den };
                            const uint32_t fps_rounded = gsr_capture_v4l2_framerate_to_number(fr);
                            if(fps_rounded > 0 && !setup_already_listed(listed, num_listed, pixfmt, w, h, fps_rounded)) {
                                listed[num_listed].setup = (gsr_capture_v4l2_supported_setup){
                                    .pixfmt = pixfmt,
                                    .resolution = { w, h },
                                    .framerate = fr
                                };
                                listed[num_listed].fps_rounded = fps_rounded;
                                ++num_listed;
                            }
                        }
                    }
                    IMFMediaType_Release(mt);
                }
            }

            char path[64];
            snprintf(path, sizeof(path), "/dev/video%u", (unsigned int)i);
            for(size_t k = 0; k < num_listed; ++k) {
                callback(path, &listed[k].setup, userdata);
            }

            IMFSourceReader_Release(reader);
        }

        IMFMediaSource_Shutdown(source);
        IMFMediaSource_Release(source);
    }

    if(devices) {
        for(UINT32 i = 0; i < count; ++i)
            IMFActivate_Release(devices[i]);
        CoTaskMemFree(devices);
    }

    MFShutdown();
    if(co_inited)
        CoUninitialize();
}

typedef struct {
    gsr_capture_v4l2_params params;
    char device_path[256];

    bool co_inited;
    bool mf_inited;
    IMFMediaSource *media_source;
    IMFSourceReader *reader;

    vec2i capture_size;
    unsigned int gl_tex;

    CRITICAL_SECTION frame_cs;
    bool cs_inited;
    uint8_t *frame_bgra;
    size_t frame_bgra_cap;
    int frame_w;
    int frame_h;
    bool frame_dirty;
    bool got_first_frame;

    volatile LONG stop_flag;
    HANDLE capture_thread;
} gsr_capture_win32_camera;

static int parse_video_device_index(const char *path) {
    if(!path)
        return -1;
    if(strncmp(path, "/dev/video", 10) == 0) {
        char *end = NULL;
        long idx = strtol(path + 10, &end, 10);
        if(end && *end == '\0' && idx >= 0 && idx < 64)
            return (int)idx;
    }
    return -1;
}

static void win32_camera_copy_sample_bgra(gsr_capture_win32_camera *self, IMFSample *sample) {
    IMFMediaBuffer *buf = NULL;
    if(FAILED(IMFSample_ConvertToContiguousBuffer(sample, &buf)) || !buf)
        return;

    const int w = self->capture_size.x;
    const int h = self->capture_size.y;
    if(w <= 0 || h <= 0) {
        IMFMediaBuffer_Release(buf);
        return;
    }

    INT32 default_stride = w * 4;
    IMFMediaType *cur_type = NULL;
    if(SUCCEEDED(IMFSourceReader_GetCurrentMediaType(self->reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur_type)) && cur_type) {
        UINT32 stride_u32 = 0;
        if(SUCCEEDED(IMFMediaType_GetUINT32(cur_type, &MF_MT_DEFAULT_STRIDE, &stride_u32)))
            default_stride = (INT32)stride_u32;
        IMFMediaType_Release(cur_type);
    }

    BYTE *src_data = NULL;
    LONG pitch = default_stride;
    bool locked_2d = false;
    IMF2DBuffer *buf2d = NULL;
    if(SUCCEEDED(IMFMediaBuffer_QueryInterface(buf, &IID_IMF2DBuffer, (void**)&buf2d)) && buf2d) {
        if(SUCCEEDED(IMF2DBuffer_Lock2D(buf2d, &src_data, &pitch))) {
            locked_2d = true;
        } else {
            IMF2DBuffer_Release(buf2d);
            buf2d = NULL;
        }
    }

    DWORD max_len = 0, cur_len = 0;
    BYTE *base_ptr = NULL;
    if(!locked_2d) {
        if(FAILED(IMFMediaBuffer_Lock(buf, &src_data, &max_len, &cur_len))) {
            IMFMediaBuffer_Release(buf);
            return;
        }
        base_ptr = src_data;
        if(pitch < 0)
            src_data += (size_t)(-pitch) * (size_t)(h - 1);
    }

    const size_t needed = (size_t)w * (size_t)h * 4;
    EnterCriticalSection(&self->frame_cs);
    if(self->frame_bgra_cap < needed) {
        uint8_t *nb = realloc(self->frame_bgra, needed);
        if(nb) {
            self->frame_bgra = nb;
            self->frame_bgra_cap = needed;
        }
    }
    if(self->frame_bgra && self->frame_bgra_cap >= needed) {
        const size_t row_bytes = (size_t)w * 4;
        for(int y = 0; y < h; ++y) {
            const BYTE *src_row = src_data + (ptrdiff_t)y * (ptrdiff_t)pitch;
            if(!locked_2d && base_ptr) {
                if(src_row < base_ptr || (size_t)(src_row - base_ptr) + row_bytes > (size_t)cur_len)
                    continue;
            }
            memcpy(self->frame_bgra + (size_t)y * row_bytes, src_row, row_bytes);
        }
        self->frame_w = w;
        self->frame_h = h;
        self->frame_dirty = true;
        self->got_first_frame = true;
    }
    LeaveCriticalSection(&self->frame_cs);

    if(locked_2d) {
        IMF2DBuffer_Unlock2D(buf2d);
        IMF2DBuffer_Release(buf2d);
    } else {
        IMFMediaBuffer_Unlock(buf);
    }
    IMFMediaBuffer_Release(buf);
}

static DWORD WINAPI win32_camera_thread_func(LPVOID param) {
    gsr_capture_win32_camera *self = (gsr_capture_win32_camera*)param;
    HRESULT co_hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    const bool co_inited = (co_hr == S_OK || co_hr == S_FALSE);

    while(!InterlockedCompareExchange(&self->stop_flag, 0, 0)) {
        DWORD stream_idx = 0;
        DWORD flags = 0;
        LONGLONG ts = 0;
        IMFSample *sample = NULL;
        HRESULT hr = IMFSourceReader_ReadSample(
            self->reader,
            (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM,
            0, &stream_idx, &flags, &ts, &sample);

        if(InterlockedCompareExchange(&self->stop_flag, 0, 0)) {
            if(sample) IMFSample_Release(sample);
            break;
        }

        if(FAILED(hr)) {
            if(sample) IMFSample_Release(sample);
            Sleep(10);
            continue;
        }
        if(flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            if(sample) IMFSample_Release(sample);
            break;
        }
        if(sample) {
            win32_camera_copy_sample_bgra(self, sample);
            IMFSample_Release(sample);
        }
    }

    if(co_inited)
        CoUninitialize();
    return 0;
}

static IMFMediaType* win32_camera_pick_native_type(IMFSourceReader *reader, gsr_capture_v4l2_pixfmt req_fmt, uint32_t req_w, uint32_t req_h, uint32_t req_fps, vec2i drawn_max) {
    IMFMediaType *best = NULL;
    int best_score = -1000000;

    for(DWORD idx = 0; idx < 512; ++idx) {
        IMFMediaType *mt = NULL;
        HRESULT hr = IMFSourceReader_GetNativeMediaType(reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, idx, &mt);
        if(hr == MF_E_NO_MORE_TYPES)
            break;
        if(FAILED(hr) || !mt)
            continue;

        UINT32 w = 0, h = 0, fps_num = 0, fps_den = 1;
        GUID subtype = GUID_NULL;
        if(mf_get_type_info(mt, &w, &h, &fps_num, &fps_den, &subtype)) {
            gsr_capture_v4l2_pixfmt fmt = GSR_CAPTURE_V4L2_PIXFMT_YUYV;
            if(mf_subtype_to_gsr_pixfmt(&subtype, &fmt, true)) {
                const uint32_t fps = (uint32_t)round((double)fps_num / (double)fps_den);
                int score = 0;

                if(req_fmt != GSR_CAPTURE_V4L2_PIXFMT_AUTO) {
                    if(fmt == req_fmt) score += 5000;
                    else score -= 5000;
                } else {
                    if(IsEqualGUID(&subtype, &MFVideoFormat_YUY2)) score += 300;
                    else if(IsEqualGUID(&subtype, &MFVideoFormat_MJPG)) score += 200;
                    else if(IsEqualGUID(&subtype, &MFVideoFormat_NV12)) score += 250;
                }

                if(req_w > 0 && req_h > 0) {
                    if(w == req_w && h == req_h) score += 10000;
                    else score -= (int)(abs((int)w - (int)req_w) + abs((int)h - (int)req_h));
                } else if(drawn_max.x > 0 && drawn_max.y > 0) {
                    if((int)w >= drawn_max.x && (int)h >= drawn_max.y)
                        score += 2000 - (int)((w * h) / 10000);
                    else
                        score += (int)((w * h) / 10000);
                } else {
                    score += (int)((w * h) / 10000);
                }

                if(req_fps > 0) {
                    if(fps == req_fps) score += 4000;
                    else score -= abs((int)fps - (int)req_fps) * 50;
                } else {
                    score += (int)fps * 20;
                }

                if(!best || score > best_score) {
                    if(best) IMFMediaType_Release(best);
                    best = mt;
                    best_score = score;
                    mt = NULL;
                }
            }
        }
        if(mt)
            IMFMediaType_Release(mt);
    }

    return best;
}

static int gsr_capture_win32_camera_start(gsr_capture *cap, gsr_capture_metadata *capture_metadata) {
    gsr_capture_win32_camera *self = cap->priv;
    gsr_egl *egl = self->params.egl;

    const int dev_index = parse_video_device_index(self->device_path);
    if(dev_index < 0) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "win32_camera: invalid camera device path \"%s\"", self->device_path);
        return -1;
    }

    HRESULT co_hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    self->co_inited = (co_hr == S_OK || co_hr == S_FALSE);
    if(FAILED(MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET))) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "win32_camera: MFStartup failed");
        return -1;
    }
    self->mf_inited = true;

    IMFAttributes *attrs = NULL;
    IMFActivate **devices = NULL;
    UINT32 count = 0;
    if(SUCCEEDED(MFCreateAttributes(&attrs, 1)) && attrs) {
        if(SUCCEEDED(IMFAttributes_SetGUID(attrs, &MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, &MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID))) {
            MFEnumDeviceSources(attrs, &devices, &count);
        }
        IMFAttributes_Release(attrs);
    }

    if(!devices || (UINT32)dev_index >= count) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "win32_camera: camera \"%s\" not found (found %u devices)", self->device_path, (unsigned int)count);
        if(devices) {
            for(UINT32 i = 0; i < count; ++i) IMFActivate_Release(devices[i]);
            CoTaskMemFree(devices);
        }
        return -1;
    }

    HRESULT hr = IMFActivate_ActivateObject(devices[dev_index], &IID_IMFMediaSource, (void**)&self->media_source);
    for(UINT32 i = 0; i < count; ++i)
        IMFActivate_Release(devices[i]);
    CoTaskMemFree(devices);

    if(FAILED(hr) || !self->media_source) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "win32_camera: failed to activate camera \"%s\" (0x%08lx)", self->device_path, (unsigned long)hr);
        return -1;
    }

    IMFAttributes *reader_attrs = NULL;
    if(SUCCEEDED(MFCreateAttributes(&reader_attrs, 2)) && reader_attrs) {
        IMFAttributes_SetUINT32(reader_attrs, &MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        IMFAttributes_SetUINT32(reader_attrs, &MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    }

    hr = MFCreateSourceReaderFromMediaSource(self->media_source, reader_attrs, &self->reader);
    if(reader_attrs)
        IMFAttributes_Release(reader_attrs);

    if(FAILED(hr) || !self->reader) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "win32_camera: MFCreateSourceReaderFromMediaSource failed (0x%08lx)", (unsigned long)hr);
        return -1;
    }

    IMFMediaType *native_mt = win32_camera_pick_native_type(
        self->reader,
        self->params.pixfmt,
        self->params.camera_resolution.width,
        self->params.camera_resolution.height,
        self->params.camera_fps,
        capture_metadata->recording_size);

    UINT32 sel_w = 0, sel_h = 0, sel_fps_num = 30, sel_fps_den = 1;
    GUID sel_subtype = GUID_NULL;
    if(native_mt) {
        mf_get_type_info(native_mt, &sel_w, &sel_h, &sel_fps_num, &sel_fps_den, &sel_subtype);
        IMFSourceReader_SetCurrentMediaType(self->reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, native_mt);
        IMFMediaType_Release(native_mt);
    }

    IMFMediaType *out_mt = NULL;
    if(SUCCEEDED(MFCreateMediaType(&out_mt)) && out_mt) {
        IMFMediaType_SetGUID(out_mt, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
        IMFMediaType_SetGUID(out_mt, &MF_MT_SUBTYPE, &MFVideoFormat_RGB32);
        if(sel_w > 0 && sel_h > 0)
            IMFMediaType_SetUINT64(out_mt, &MF_MT_FRAME_SIZE, ((UINT64)sel_w << 32) | (UINT64)sel_h);
        hr = IMFSourceReader_SetCurrentMediaType(self->reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, out_mt);
        IMFMediaType_Release(out_mt);
    } else {
        hr = E_FAIL;
    }

    if(FAILED(hr)) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "win32_camera: failed to configure RGB32 output type (0x%08lx)", (unsigned long)hr);
        return -1;
    }

    IMFMediaType *actual_mt = NULL;
    if(SUCCEEDED(IMFSourceReader_GetCurrentMediaType(self->reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &actual_mt)) && actual_mt) {
        UINT64 fs = 0;
        if(SUCCEEDED(IMFMediaType_GetUINT64(actual_mt, &MF_MT_FRAME_SIZE, &fs))) {
            sel_w = (UINT32)(fs >> 32);
            sel_h = (UINT32)(fs & 0xFFFFFFFFu);
        }
        IMFMediaType_Release(actual_mt);
    }

    if(sel_w == 0 || sel_h == 0) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "win32_camera: invalid camera dimensions");
        return -1;
    }

    self->capture_size = (vec2i){ (int)sel_w, (int)sel_h };
    if(self->params.output_resolution.x > 0 && self->params.output_resolution.y > 0)
        capture_metadata->video_size = scale_keep_aspect_ratio(self->capture_size, self->params.output_resolution);
    else
        capture_metadata->video_size = self->capture_size;

    egl->glGenTextures(1, &self->gl_tex);
    if(self->gl_tex == 0) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "win32_camera: failed to create OpenGL texture");
        return -1;
    }

    egl->glBindTexture(GL_TEXTURE_2D, self->gl_tex);
    egl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, self->capture_size.x, self->capture_size.y, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ONE);
    egl->glBindTexture(GL_TEXTURE_2D, 0);

    InitializeCriticalSection(&self->frame_cs);
    self->cs_inited = true;
    self->stop_flag = 0;

    self->capture_thread = CreateThread(NULL, 0, win32_camera_thread_func, self, 0, NULL);
    if(!self->capture_thread) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "win32_camera: failed to create capture thread");
        return -1;
    }

    gsr_log(GSR_LOG_LEVEL_INFO, "win32_camera: started \"%s\" (%dx%d)", self->device_path, self->capture_size.x, self->capture_size.y);
    return 0;
}

static int gsr_capture_win32_camera_capture(gsr_capture *cap, gsr_capture_metadata *capture_metadata, gsr_color_conversion *color_conversion) {
    gsr_capture_win32_camera *self = cap->priv;
    gsr_egl *egl = self->params.egl;

    bool have_frame = false;
    EnterCriticalSection(&self->frame_cs);
    if(self->frame_dirty && self->frame_bgra && self->frame_w == self->capture_size.x && self->frame_h == self->capture_size.y) {
        egl->glBindTexture(GL_TEXTURE_2D, self->gl_tex);
        egl->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, self->capture_size.x, self->capture_size.y, GL_BGRA, GL_UNSIGNED_BYTE, self->frame_bgra);
        egl->glBindTexture(GL_TEXTURE_2D, 0);
        self->frame_dirty = false;
    }
    have_frame = self->got_first_frame;
    LeaveCriticalSection(&self->frame_cs);

    if(!have_frame)
        return -1;

    const vec2i output_size = scale_keep_aspect_ratio(self->capture_size, capture_metadata->recording_size);
    const vec2i target_pos = gsr_capture_get_target_position(output_size, capture_metadata);

    gsr_color_conversion_draw(
        color_conversion, self->gl_tex,
        target_pos, output_size,
        (vec2i){0, 0}, self->capture_size, self->capture_size,
        GSR_ROT_0, capture_metadata->flip, GSR_SOURCE_COLOR_RGB, false);

    return 0;
}

static bool gsr_capture_win32_camera_is_damaged(gsr_capture *cap) {
    gsr_capture_win32_camera *self = cap->priv;
    bool dirty = false;
    if(self->cs_inited) {
        EnterCriticalSection(&self->frame_cs);
        dirty = self->frame_dirty;
        LeaveCriticalSection(&self->frame_cs);
    }
    return dirty;
}

static void gsr_capture_win32_camera_clear_damage(gsr_capture *cap) {
    (void)cap;
}

static void gsr_capture_win32_camera_destroy(gsr_capture *cap) {
    if(cap->priv) {
        gsr_capture_win32_camera *self = cap->priv;
        InterlockedExchange(&self->stop_flag, 1);

        if(self->media_source)
            IMFMediaSource_Shutdown(self->media_source);

        if(self->capture_thread) {
            WaitForSingleObject(self->capture_thread, 3000);
            CloseHandle(self->capture_thread);
            self->capture_thread = NULL;
        }

        if(self->reader) {
            IMFSourceReader_Release(self->reader);
            self->reader = NULL;
        }
        if(self->media_source) {
            IMFMediaSource_Release(self->media_source);
            self->media_source = NULL;
        }

        if(self->gl_tex && self->params.egl && self->params.egl->glDeleteTextures) {
            self->params.egl->glDeleteTextures(1, &self->gl_tex);
            self->gl_tex = 0;
        }

        if(self->cs_inited) {
            DeleteCriticalSection(&self->frame_cs);
            self->cs_inited = false;
        }

        free(self->frame_bgra);
        self->frame_bgra = NULL;

        if(self->mf_inited) {
            MFShutdown();
            self->mf_inited = false;
        }
        if(self->co_inited) {
            CoUninitialize();
            self->co_inited = false;
        }

        free(self);
        cap->priv = NULL;
    }
    free(cap);
}

gsr_capture* gsr_capture_v4l2_create(const gsr_capture_v4l2_params *params) {
    if(!params || !params->egl || !params->device_path)
        return NULL;

    gsr_capture *cap = calloc(1, sizeof(gsr_capture));
    gsr_capture_win32_camera *self = calloc(1, sizeof(gsr_capture_win32_camera));
    if(!cap || !self) {
        free(cap);
        free(self);
        return NULL;
    }

    self->params = *params;
    snprintf(self->device_path, sizeof(self->device_path), "%s", params->device_path);
    self->params.device_path = self->device_path;

    *cap = (gsr_capture){
        .start = gsr_capture_win32_camera_start,
        .capture = gsr_capture_win32_camera_capture,
        .is_damaged = gsr_capture_win32_camera_is_damaged,
        .clear_damage = gsr_capture_win32_camera_clear_damage,
        .destroy = gsr_capture_win32_camera_destroy,
        .priv = self
    };
    return cap;
}

#endif /* _WIN32 */
