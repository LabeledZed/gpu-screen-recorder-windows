#include "../../include/recorder/video_codec.h"
#include "../../include/ffmpeg_utils.h"
#include "../../include/log.h"

#include <assert.h>
#include <string.h>

#include <libavutil/opt.h>

int video_quality_to_h264_equivalent_qp(gsr_video_quality video_quality) {
    switch(video_quality) {
        case GSR_VIDEO_QUALITY_MEDIUM:    return 35;
        case GSR_VIDEO_QUALITY_HIGH:      return 30;
        case GSR_VIDEO_QUALITY_VERY_HIGH: return 25;
        case GSR_VIDEO_QUALITY_ULTRA:     return 22;
    }
    return 22;
}

static int video_quality_to_codec_quality_value(enum AVCodecID codec_id, gsr_video_quality video_quality) {
    const int h264_qp = video_quality_to_h264_equivalent_qp(video_quality);
    switch(codec_id) {
        case AV_CODEC_ID_H264:
        case AV_CODEC_ID_HEVC:
            return h264_qp;
        case AV_CODEC_ID_AV1:
        case AV_CODEC_ID_VP9:
            return h264_qp * 4;
        case AV_CODEC_ID_VP8:
            return h264_qp * 2;
        default:
            return h264_qp;
    }
}

static float get_hdr_qp_multiplier(enum AVCodecID codec_id) {
    // 8 bit / 10 bit = 80%
    const float multiplier = 8.0f/10.0f;
    switch(codec_id) {
        case AV_CODEC_ID_H264:
        case AV_CODEC_ID_HEVC:
            return multiplier;
        default:
            return multiplier * 0.7f;
    }
}

int video_codec_get_qp(enum AVCodecID codec_id, gsr_video_quality video_quality, bool hdr) {
    const float qp_multiply = hdr ? get_hdr_qp_multiplier(codec_id) : 1.0f;
    return video_quality_to_codec_quality_value(codec_id, video_quality) * qp_multiply;
}

AVCodecContext *create_video_codec_context(enum AVPixelFormat pix_fmt, const AVCodec *codec, const gsr_egl *egl, const gsr_recorder_settings *settings, int width, int height) {
    const bool use_software_video_encoder = settings->video_encoder == GSR_VIDEO_ENCODER_HW_CPU;
    const bool hdr = video_codec_is_hdr(settings->video_codec);
    AVCodecContext *codec_context = avcodec_alloc_context3(codec);

    //double fps_ratio = (double)fps / 30.0;

    assert(codec->type == AVMEDIA_TYPE_VIDEO);
    codec_context->codec_id = codec->id;
    codec_context->width = width;
    codec_context->height = height;
    // Timebase: This is the fundamental unit of time (in seconds) in terms
    // of which frame timestamps are represented. For fixed-fps content,
    // timebase should be 1/framerate and timestamp increments should be
    // identical to 1
    codec_context->time_base.num = 1;
    codec_context->time_base.den = settings->framerate_mode == GSR_FRAMERATE_MODE_CONSTANT ? settings->fps : AV_TIME_BASE;
    codec_context->framerate.num = settings->fps;
    codec_context->framerate.den = 1;
    codec_context->sample_aspect_ratio.num = 0;
    codec_context->sample_aspect_ratio.den = 0;
    if(settings->low_latency_recording) {
        codec_context->flags |= (AV_CODEC_FLAG_CLOSED_GOP | AV_CODEC_FLAG_LOW_DELAY);
        codec_context->flags2 |= AV_CODEC_FLAG2_FAST;
        //codec_context->gop_size = std::numeric_limits<int>::max();
        //codec_context->keyint_min = std::numeric_limits<int>::max();
        codec_context->gop_size = settings->fps * settings->keyint;
    } else {
        // High values reduce file size but increases time it takes to seek
        codec_context->gop_size = settings->fps * settings->keyint;
    }
    codec_context->max_b_frames = 0;
    codec_context->pix_fmt = pix_fmt;
    codec_context->color_range = settings->color_range == GSR_COLOR_RANGE_LIMITED ? AVCOL_RANGE_MPEG : AVCOL_RANGE_JPEG;
    if(hdr) {
        codec_context->color_primaries = AVCOL_PRI_BT2020;
        codec_context->color_trc = AVCOL_TRC_SMPTE2084;
        codec_context->colorspace = AVCOL_SPC_BT2020_NCL;
    } else {
        codec_context->color_primaries = AVCOL_PRI_BT709;
        codec_context->color_trc = AVCOL_TRC_BT709;
        codec_context->colorspace = AVCOL_SPC_BT709;
    }
    //codec_context->chroma_sample_location = AVCHROMA_LOC_CENTER;
    // Can't use this because it's fucking broken in ffmpeg 8 or new mesa. It produces garbage output
    //if(codec->id == AV_CODEC_ID_HEVC)
    //    codec_context->codec_tag = MKTAG('h', 'v', 'c', '1'); // QuickTime on MacOS requires this or the video wont be playable

    if(settings->bitrate_mode == GSR_BITRATE_MODE_CBR) {
        codec_context->bit_rate = settings->video_bitrate;
        codec_context->rc_max_rate = codec_context->bit_rate;
        //codec_context->rc_min_rate = codec_context->bit_rate;
        codec_context->rc_buffer_size = codec_context->bit_rate;//codec_context->bit_rate / 10;
        codec_context->rc_initial_buffer_occupancy = 0;//codec_context->bit_rate;//codec_context->bit_rate * 1000;
    } else if(settings->bitrate_mode == GSR_BITRATE_MODE_VBR) {
        const int quality = video_codec_get_qp(codec_context->codec_id, settings->video_quality, hdr);
        codec_context->qmin = quality;
        codec_context->qmax = quality;
        /* On Windows, setting bit_rate/rc_max_rate to 100000 caps QSV, MediaFoundation, AMF, and NVENC
           to 100 kbps. Use a quality-driven (0) or resolution-scaled bitrate configured per encoder in open_video_hardware. */
        codec_context->bit_rate = 0;
        codec_context->rc_max_rate = 0;
        codec_context->rc_buffer_size = 0;
        codec_context->rc_initial_buffer_occupancy = 0;
    } else {
        //codec_context->rc_buffer_size = 50000 * 1000;
    }
    //codec_context->profile = FF_PROFILE_H264_MAIN;
    if (codec_context->codec_id == AV_CODEC_ID_MPEG1VIDEO)
        codec_context->mb_decision = 2;

    (void)use_software_video_encoder;
    (void)egl;

    //av_opt_set(codec_context->priv_data, "bsf", "hevc_metadata=colour_primaries=9:transfer_characteristics=16:matrix_coefficients=9", 0);

    if(settings->tune == GSR_TUNE_QUALITY) {
        // WebRTC (whip) doesn't support b-frames
        if(settings->container_format && strcmp(settings->container_format, "whip") == 0)
            gsr_log(GSR_LOG_LEVEL_WARNING, "whip (webrtc) doesn't support b-frames, ignoring b-frames that would otherwise be enabled by -tune quality");
        else if(codec_context->codec_id == AV_CODEC_ID_H264)
            codec_context->max_b_frames = 2;
    }

    codec_context->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

    return codec_context;
}


bool open_video_software(AVCodecContext *codec_context, const gsr_recorder_settings *settings) {
    const bool hdr = video_codec_is_hdr(settings->video_codec);
    AVDictionary *options = NULL;

    if(settings->bitrate_mode == GSR_BITRATE_MODE_QP)
        av_dict_set_int(&options, "qp", video_codec_get_qp(codec_context->codec_id, settings->video_quality, hdr), 0);

    av_dict_set(&options, "preset", "veryfast", 0);
    av_dict_set(&options, "tune", "zerolatency", 0);
    av_dict_set_int(&options, "forced-idr", 1, 0);

    if(codec_context->codec_id == AV_CODEC_ID_H264) {
        av_dict_set(&options, "coder", "cabac", 0); // TODO: cavlc is faster than cabac but worse compression. Which to use?
    }

    av_dict_set(&options, "strict", "experimental", 0);

    if(settings->ffmpeg_video_opts)
        av_dict_parse_string(&options, settings->ffmpeg_video_opts, "=", ";", 0);

    int ret = avcodec_open2(codec_context, codec_context->codec, &options);
    if (ret < 0) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "Could not open video codec: %s", gsr_av_error_to_string(ret));
        return false;
    }

    return true;
}


bool open_video_hardware(AVCodecContext *codec_context, bool low_power, const gsr_egl *egl, const gsr_recorder_settings *settings) {
    (void)low_power;
    const gsr_color_depth color_depth = video_codec_to_bit_depth(settings->video_codec);
    const bool hdr = video_codec_is_hdr(settings->video_codec);
    const int qp = video_codec_get_qp(codec_context->codec_id, settings->video_quality, hdr);
    AVDictionary *options = NULL;

    const char *codec_name = (codec_context->codec && codec_context->codec->name) ? codec_context->codec->name : "";
    const bool is_amf = strstr(codec_name, "_amf") != NULL;
    const bool is_nvenc = strstr(codec_name, "_nvenc") != NULL;
    const bool is_qsv = strstr(codec_name, "_qsv") != NULL;

    if(is_amf) {
        /* AMD AMF options */
        av_dict_set(&options, "usage", settings->low_latency_recording ? "ultralowlatency" : "transcoding", 0);
        av_dict_set(&options, "quality", settings->tune == GSR_TUNE_QUALITY ? "quality" : "speed", 0);
        switch(settings->bitrate_mode) {
            case GSR_BITRATE_MODE_QP:
                av_dict_set(&options, "rc", "cqp", 0);
                av_dict_set_int(&options, "qp_i", qp, 0);
                av_dict_set_int(&options, "qp_p", qp, 0);
                if(codec_context->codec_id == AV_CODEC_ID_H264)
                    av_dict_set_int(&options, "qp_b", qp, 0);
                break;
            case GSR_BITRATE_MODE_VBR:
                av_dict_set(&options, "rc", "qvbr", 0);
                av_dict_set_int(&options, "qvbr_quality_level", qp, 0);
                break;
            case GSR_BITRATE_MODE_CBR:
                av_dict_set(&options, "rc", "cbr", 0);
                break;
        }
        if(codec_context->codec_id == AV_CODEC_ID_H264)
            av_dict_set(&options, "profile", "high", 0);
        else if(codec_context->codec_id == AV_CODEC_ID_HEVC)
            av_dict_set(&options, "profile", color_depth == GSR_COLOR_DEPTH_10_BITS ? "main10" : "main", 0);
    } else if(is_nvenc) {
        /* NVIDIA NVENC options */
        av_dict_set(&options, "tune", "ll", 0);
        av_dict_set(&options, "delay", "0", 0);
        av_dict_set_int(&options, "forced-idr", 1, 0);
        if(settings->bitrate_mode == GSR_BITRATE_MODE_QP) {
            av_dict_set(&options, "rc", "constqp", 0);
            av_dict_set_int(&options, "qp", qp, 0);
        } else if(settings->bitrate_mode == GSR_BITRATE_MODE_VBR) {
            av_dict_set(&options, "rc", "vbr", 0);
            av_dict_set_int(&options, "cq", qp, 0);
        } else if(settings->bitrate_mode == GSR_BITRATE_MODE_CBR) {
            av_dict_set(&options, "rc", "cbr", 0);
        }
        if(settings->tune == GSR_TUNE_QUALITY) {
            av_dict_set(&options, "multipass", "fullres", 0);
            av_dict_set(&options, "preset", "p6", 0);
            av_dict_set_int(&options, "rc-lookahead", 0, 0);
        }
    } else if(is_qsv) {
        /* Intel QSV options: bit_rate == 0 with global_quality uses ICQ (quality-driven VBR) */
        av_dict_set(&options, "preset", settings->tune == GSR_TUNE_QUALITY ? "slow" : "veryfast", 0);
        if(settings->bitrate_mode == GSR_BITRATE_MODE_QP || settings->bitrate_mode == GSR_BITRATE_MODE_VBR)
            codec_context->global_quality = qp;
    } else {
        /* MediaFoundation fallback */
        if(settings->bitrate_mode == GSR_BITRATE_MODE_CBR) {
            av_dict_set(&options, "rate_control", "cbr", 0);
        } else {
            int mf_quality = 75;
            switch(settings->video_quality) {
                case GSR_VIDEO_QUALITY_MEDIUM:    mf_quality = 65; break;
                case GSR_VIDEO_QUALITY_HIGH:      mf_quality = 75; break;
                case GSR_VIDEO_QUALITY_VERY_HIGH: mf_quality = 85; break;
                case GSR_VIDEO_QUALITY_ULTRA:     mf_quality = 95; break;
            }
            av_dict_set(&options, "rate_control", "quality", 0);
            av_dict_set_int(&options, "quality", mf_quality, 0);
        }
    }

    av_dict_set(&options, "strict", "experimental", 0);
    if(settings->ffmpeg_video_opts)
        av_dict_parse_string(&options, settings->ffmpeg_video_opts, "=", ";", 0);

    int ret = avcodec_open2(codec_context, codec_context->codec, &options);
    av_dict_free(&options);
    if(ret < 0) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "Could not open video codec: %s", gsr_av_error_to_string(ret));
        return false;
    }
    return true;
}

enum AVPixelFormat get_pixel_format(gsr_video_codec video_codec, gsr_gpu_vendor vendor, gsr_pixel_format pixel_format, bool use_software_video_encoder) {
    if(use_software_video_encoder) {
        return pixel_format == GSR_PIXEL_FORMAT_YUV444 ? AV_PIX_FMT_YUV444P : AV_PIX_FMT_NV12;
    } else {
        (void)vendor;
        if(pixel_format == GSR_PIXEL_FORMAT_YUV444)
            return video_codec_to_bit_depth(video_codec) == GSR_COLOR_DEPTH_10_BITS ? AV_PIX_FMT_YUV444P16 : AV_PIX_FMT_YUV444P;
        return video_codec_to_bit_depth(video_codec) == GSR_COLOR_DEPTH_10_BITS ? AV_PIX_FMT_P010 : AV_PIX_FMT_NV12;
    }
}
