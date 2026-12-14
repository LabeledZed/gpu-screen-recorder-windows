#ifdef _WIN32

#include "../../include/codec_query/d3d11.h"
#include "../../include/log.h"

#include <libavcodec/avcodec.h>
#include <libavutil/log.h>
#include <libavutil/opt.h>

#include <string.h>

static bool probe_encoder_open(const char *encoder_name, enum AVPixelFormat pix_fmt, int width, int height);

static const char* gsr_d3d11_get_primary_encoder_name(gsr_video_codec video_codec, gsr_gpu_vendor vendor) {
    switch(video_codec) {
        case GSR_VIDEO_CODEC_H264:
        case GSR_VIDEO_CODEC_H264_VULKAN:
            switch(vendor) {
                case GSR_GPU_VENDOR_AMD:    return "h264_amf";
                case GSR_GPU_VENDOR_NVIDIA: return "h264_nvenc";
                case GSR_GPU_VENDOR_INTEL:  return "h264_qsv";
                default:                    return "h264_mf";
            }
        case GSR_VIDEO_CODEC_HEVC:
        case GSR_VIDEO_CODEC_HEVC_HDR:
        case GSR_VIDEO_CODEC_HEVC_10BIT:
        case GSR_VIDEO_CODEC_HEVC_VULKAN:
        case GSR_VIDEO_CODEC_HEVC_HDR_VULKAN:
        case GSR_VIDEO_CODEC_HEVC_10BIT_VULKAN:
            switch(vendor) {
                case GSR_GPU_VENDOR_AMD:    return "hevc_amf";
                case GSR_GPU_VENDOR_NVIDIA: return "hevc_nvenc";
                case GSR_GPU_VENDOR_INTEL:  return "hevc_qsv";
                default:                    return "hevc_mf";
            }
        case GSR_VIDEO_CODEC_AV1:
        case GSR_VIDEO_CODEC_AV1_HDR:
        case GSR_VIDEO_CODEC_AV1_10BIT:
        case GSR_VIDEO_CODEC_AV1_VULKAN:
        case GSR_VIDEO_CODEC_AV1_HDR_VULKAN:
        case GSR_VIDEO_CODEC_AV1_10BIT_VULKAN:
            switch(vendor) {
                case GSR_GPU_VENDOR_AMD:    return "av1_amf";
                case GSR_GPU_VENDOR_NVIDIA: return "av1_nvenc";
                case GSR_GPU_VENDOR_INTEL:  return "av1_qsv";
                default:                    return "av1_mf";
            }
        case GSR_VIDEO_CODEC_VP8:
        case GSR_VIDEO_CODEC_VP9:
            return NULL;
    }
    return NULL;
}

static const char* gsr_d3d11_get_mf_fallback_name(gsr_video_codec video_codec) {
    switch(video_codec) {
        case GSR_VIDEO_CODEC_H264:
        case GSR_VIDEO_CODEC_H264_VULKAN:
            return "h264_mf";
        case GSR_VIDEO_CODEC_HEVC:
        case GSR_VIDEO_CODEC_HEVC_HDR:
        case GSR_VIDEO_CODEC_HEVC_10BIT:
        case GSR_VIDEO_CODEC_HEVC_VULKAN:
        case GSR_VIDEO_CODEC_HEVC_HDR_VULKAN:
        case GSR_VIDEO_CODEC_HEVC_10BIT_VULKAN:
            return "hevc_mf";
        case GSR_VIDEO_CODEC_AV1:
        case GSR_VIDEO_CODEC_AV1_HDR:
        case GSR_VIDEO_CODEC_AV1_10BIT:
        case GSR_VIDEO_CODEC_AV1_VULKAN:
        case GSR_VIDEO_CODEC_AV1_HDR_VULKAN:
        case GSR_VIDEO_CODEC_AV1_10BIT_VULKAN:
            return "av1_mf";
        default:
            return NULL;
    }
}

static bool gsr_d3d11_codec_is_10bit(gsr_video_codec video_codec) {
    switch(video_codec) {
        case GSR_VIDEO_CODEC_HEVC_HDR:
        case GSR_VIDEO_CODEC_HEVC_10BIT:
        case GSR_VIDEO_CODEC_HEVC_HDR_VULKAN:
        case GSR_VIDEO_CODEC_HEVC_10BIT_VULKAN:
        case GSR_VIDEO_CODEC_AV1_HDR:
        case GSR_VIDEO_CODEC_AV1_10BIT:
        case GSR_VIDEO_CODEC_AV1_HDR_VULKAN:
        case GSR_VIDEO_CODEC_AV1_10BIT_VULKAN:
            return true;
        default:
            return false;
    }
}

const char* gsr_d3d11_get_encoder_name(gsr_video_codec video_codec, gsr_gpu_vendor vendor) {
    const enum AVPixelFormat probe_fmt = gsr_d3d11_codec_is_10bit(video_codec) ? AV_PIX_FMT_P010 : AV_PIX_FMT_NV12;
    const char *primary = gsr_d3d11_get_primary_encoder_name(video_codec, vendor);
    if(primary && probe_encoder_open(primary, probe_fmt, 640, 360))
        return primary;

    const char *mf_fallback = gsr_d3d11_get_mf_fallback_name(video_codec);
    if(mf_fallback && (!primary || strcmp(mf_fallback, primary) != 0) &&
       probe_encoder_open(mf_fallback, probe_fmt, 640, 360))
    {
        return mf_fallback;
    }

    return primary;
}

static bool probe_encoder_open(const char *encoder_name, enum AVPixelFormat pix_fmt, int width, int height) {
    if(!encoder_name)
        return false;

    const AVCodec *codec = avcodec_find_encoder_by_name(encoder_name);
    if(!codec)
        return false;

    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    if(!ctx)
        return false;

    ctx->width = width;
    ctx->height = height;
    ctx->time_base = (AVRational){1, 60};
    ctx->framerate = (AVRational){60, 1};
    ctx->pix_fmt = pix_fmt;

    const int prev_level = av_log_get_level();
    av_log_set_level(AV_LOG_QUIET);
    const int ret = avcodec_open2(ctx, codec, NULL);
    av_log_set_level(prev_level);

    avcodec_free_context(&ctx);
    return ret == 0;
}

bool gsr_get_supported_video_codecs_d3d11(gsr_supported_video_codecs *video_codecs, gsr_gpu_vendor vendor, bool cleanup) {
    (void)cleanup;
    memset(video_codecs, 0, sizeof(*video_codecs));

    const char *h264_name = gsr_d3d11_get_encoder_name(GSR_VIDEO_CODEC_H264, vendor);
    const char *hevc_name = gsr_d3d11_get_encoder_name(GSR_VIDEO_CODEC_HEVC, vendor);
    const char *av1_name  = gsr_d3d11_get_encoder_name(GSR_VIDEO_CODEC_AV1, vendor);

    if(probe_encoder_open(h264_name, AV_PIX_FMT_NV12, 640, 360)) {
        video_codecs->h264.supported = true;
        video_codecs->h264.max_resolution = (vec2i){4096, 4096};
        if(vendor == GSR_GPU_VENDOR_NVIDIA && probe_encoder_open(h264_name, AV_PIX_FMT_YUV444P, 640, 360))
            video_codecs->h264.yuv444.supported = true;
    }

    if(probe_encoder_open(hevc_name, AV_PIX_FMT_NV12, 640, 360)) {
        video_codecs->hevc.supported = true;
        video_codecs->hevc.max_resolution = (vec2i){8192, 8192};
        if(vendor == GSR_GPU_VENDOR_NVIDIA && probe_encoder_open(hevc_name, AV_PIX_FMT_YUV444P, 640, 360))
            video_codecs->hevc.yuv444.supported = true;

        if(probe_encoder_open(hevc_name, AV_PIX_FMT_P010, 640, 360)) {
            video_codecs->hevc_10bit.supported = true;
            video_codecs->hevc_10bit.max_resolution = (vec2i){8192, 8192};
            video_codecs->hevc_hdr.supported = true;
            video_codecs->hevc_hdr.max_resolution = (vec2i){8192, 8192};
        }
    }

    if(av1_name && probe_encoder_open(av1_name, AV_PIX_FMT_NV12, 640, 360)) {
        video_codecs->av1.supported = true;
        video_codecs->av1.max_resolution = (vec2i){8192, 8192};

        if(probe_encoder_open(av1_name, AV_PIX_FMT_P010, 640, 360)) {
            video_codecs->av1_10bit.supported = true;
            video_codecs->av1_10bit.max_resolution = (vec2i){8192, 8192};
            video_codecs->av1_hdr.supported = true;
            video_codecs->av1_hdr.max_resolution = (vec2i){8192, 8192};
        }
    }

    return true;
}

#endif /* _WIN32 */
