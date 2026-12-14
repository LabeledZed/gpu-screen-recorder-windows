#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "win32_utf8_argv.h"
#include <dxgi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <propvarutil.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <signal.h>
#include <string>
#include <vector>

static volatile sig_atomic_t g_cancelled = 0;
static void sig_handler(int) { g_cancelled = 1; }

struct Section {
    double start = 0.0;
    double end = 0.0;
};

struct AudioStreamSpec {
    int stream_index = 0;
    double volume = 1.0;
};

struct EditorArgs {
    std::string input_filepath;
    std::string output_filepath;
    std::vector<Section> sections;
    std::vector<AudioStreamSpec> audio_streams;
    bool has_audio_streams_arg = false;
    bool merge_audio = false;
    bool report_progress = false;
    bool precise = false;
    bool tonemap = false;
    bool yuv420 = false;
    std::string video_codec = "h264";
    std::string audio_codec = "aac";
    std::string device_id;
    double target_size_mib = 0.0;
    int max_width = 0;
    int max_height = 0;
};

static std::wstring utf8_to_wide(const std::string &s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

static std::string wide_to_utf8(const std::wstring &ws) {
    if (ws.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, ws.data(), (int)ws.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), (int)ws.size(), &out[0], n, nullptr, nullptr);
    return out;
}

static void list_gpus() {
    IDXGIFactory1 *factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&factory)) || !factory)
        return;

    struct GpuEntry {
        UINT idx;
        UINT vendor_id;
        UINT device_id;
        UINT subsys_id;
        bool has_output;
        std::string name;
    };
    std::vector<GpuEntry> entries;
    std::vector<LUID> seen_luids;

    for (UINT i = 0; ; ++i) {
        IDXGIAdapter1 *adapter = nullptr;
        if (factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND)
            break;
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            bool dup_luid = false;
            for (const LUID &l : seen_luids) {
                if (l.LowPart == desc.AdapterLuid.LowPart && l.HighPart == desc.AdapterLuid.HighPart) {
                    dup_luid = true;
                    break;
                }
            }
            if (!dup_luid) {
                seen_luids.push_back(desc.AdapterLuid);
                IDXGIOutput *out = nullptr;
                bool has_out = SUCCEEDED(adapter->EnumOutputs(0, &out)) && out != nullptr;
                if (out) out->Release();

                std::string name = wide_to_utf8(desc.Description);
                /* Deduplicate ghost/duplicate DXGI entries for the exact same physical GPU model */
                bool merged = false;
                for (auto &e : entries) {
                    if (e.vendor_id == desc.VendorId && e.device_id == desc.DeviceId &&
                        e.subsys_id == desc.SubSysId && e.name == name) {
                        if (has_out && !e.has_output) {
                            e.idx = i;
                            e.has_output = true;
                        }
                        merged = true;
                        break;
                    }
                }
                if (!merged)
                    entries.push_back({ i, desc.VendorId, desc.DeviceId, desc.SubSysId, has_out, std::move(name) });
            }
        }
        adapter->Release();
    }
    factory->Release();

    for (const auto &e : entries)
        printf("dxgi:%u|%s\n", e.idx, e.name.c_str());
    fflush(stdout);
}

static UINT detect_primary_gpu_vendor(const std::string &device_id) {
    UINT wanted_idx = 0;
    bool has_wanted = false;
    if (device_id.rfind("dxgi:", 0) == 0) {
        wanted_idx = (UINT)strtoul(device_id.c_str() + 5, nullptr, 10);
        has_wanted = true;
    }

    IDXGIFactory1 *factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&factory)) || !factory)
        return 0;

    UINT vendor = 0;
    for (UINT i = 0; ; ++i) {
        IDXGIAdapter1 *adapter = nullptr;
        if (factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND)
            break;
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            if (!has_wanted || i == wanted_idx) {
                vendor = desc.VendorId;
                adapter->Release();
                break;
            }
        }
        adapter->Release();
    }
    factory->Release();
    return vendor;
}

static bool parse_sections(const char *str, std::vector<Section> &out) {
    out.clear();
    if (!str || !*str) return true;
    const char *p = str;
    while (*p) {
        const char *semi = strchr(p, ';');
        std::string tok = semi ? std::string(p, (size_t)(semi - p)) : std::string(p);
        double s = 0.0, e = 0.0;
        if (sscanf(tok.c_str(), "%lf-%lf", &s, &e) != 2 || e <= s || s < 0.0)
            return false;
        out.push_back({ s, e });
        if (!semi) break;
        p = semi + 1;
    }
    return true;
}

static bool parse_audio_streams(const char *str, std::vector<AudioStreamSpec> &out) {
    out.clear();
    if (!str || !*str) return true;
    const char *p = str;
    while (*p) {
        const char *comma = strchr(p, ',');
        std::string tok = comma ? std::string(p, (size_t)(comma - p)) : std::string(p);
        AudioStreamSpec spec{};
        spec.volume = 1.0;
        size_t colon = tok.find(':');
        if (colon != std::string::npos) {
            spec.stream_index = atoi(tok.substr(0, colon).c_str());
            spec.volume = std::clamp(strtod(tok.substr(colon + 1).c_str(), nullptr), 0.0, 2.0);
        } else {
            spec.stream_index = atoi(tok.c_str());
        }
        out.push_back(spec);
        if (!comma) break;
        p = comma + 1;
    }
    return true;
}

static bool parse_args(int argc, char **argv, EditorArgs &args) {
    std::vector<std::string> pos;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--precise") == 0) args.precise = true;
        else if (strcmp(argv[i], "--progress") == 0) args.report_progress = true;
        else if (strcmp(argv[i], "--merge-audio") == 0) args.merge_audio = true;
        else if (strcmp(argv[i], "--tonemap") == 0) args.tonemap = true;
        else if (strcmp(argv[i], "--yuv420") == 0) args.yuv420 = true;
        else if (strcmp(argv[i], "--device") == 0 && i + 1 < argc) args.device_id = argv[++i];
        else if (strcmp(argv[i], "--video-codec") == 0 && i + 1 < argc) args.video_codec = argv[++i];
        else if (strcmp(argv[i], "--audio-codec") == 0 && i + 1 < argc) args.audio_codec = argv[++i];
        else if (strcmp(argv[i], "--target-size") == 0 && i + 1 < argc) args.target_size_mib = strtod(argv[++i], nullptr);
        else if (strcmp(argv[i], "--resolution") == 0 && i + 1 < argc) {
            int w = 0, h = 0;
            if (sscanf(argv[++i], "%dx%d", &w, &h) != 2 || w <= 0 || h <= 0) return false;
            args.max_width = w;
            args.max_height = h;
        } else if (strcmp(argv[i], "--sections") == 0 && i + 1 < argc) {
            if (!parse_sections(argv[++i], args.sections)) return false;
        } else if (strcmp(argv[i], "--audio-streams") == 0 && i + 1 < argc) {
            args.has_audio_streams_arg = true;
            if (!parse_audio_streams(argv[++i], args.audio_streams)) return false;
        } else if (argv[i][0] != '-') {
            pos.emplace_back(argv[i]);
        } else {
            return false;
        }
    }
    if (pos.size() != 2) return false;
    args.input_filepath = pos[0];
    args.output_filepath = pos[1];
    return true;
}

static const AVCodec* open_best_video_encoder(const EditorArgs &args, int width, int height,
                                              AVRational fps, int64_t bitrate,
                                              AVCodecContext **out_ctx, AVPixelFormat *out_pixfmt,
                                              bool global_header) {
    std::vector<std::pair<std::string, AVPixelFormat>> candidates;
    const bool force_cpu = (args.device_id == "cpu");
    const UINT vendor = force_cpu ? 0 : detect_primary_gpu_vendor(args.device_id);

    auto add_hw = [&](const std::string &codec) {
        if (vendor == 0x1002) { /* AMD */
            candidates.push_back({ codec + "_amf", AV_PIX_FMT_NV12 });
            candidates.push_back({ codec + "_mf", AV_PIX_FMT_NV12 });
        } else if (vendor == 0x10DE) { /* NVIDIA */
            candidates.push_back({ codec + "_nvenc", AV_PIX_FMT_NV12 });
            candidates.push_back({ codec + "_mf", AV_PIX_FMT_NV12 });
        } else if (vendor == 0x8086) { /* Intel */
            candidates.push_back({ codec + "_qsv", AV_PIX_FMT_NV12 });
            candidates.push_back({ codec + "_mf", AV_PIX_FMT_NV12 });
        } else {
            candidates.push_back({ codec + "_amf", AV_PIX_FMT_NV12 });
            candidates.push_back({ codec + "_nvenc", AV_PIX_FMT_NV12 });
            candidates.push_back({ codec + "_qsv", AV_PIX_FMT_NV12 });
            candidates.push_back({ codec + "_mf", AV_PIX_FMT_NV12 });
        }
    };

    if (args.video_codec == "vp8" || args.video_codec == "vp9") {
        fprintf(stderr, "gsr-video-editor: video codec '%s' is not available in the bundled Windows FFmpeg libraries\n", args.video_codec.c_str());
        return nullptr;
    }

    if (!force_cpu) {
        if (args.video_codec == "hevc") add_hw("hevc");
        else if (args.video_codec == "av1") add_hw("av1");
        else add_hw("h264");
    }
    /* Always allow libx264 fallback (unless AV1 was explicitly requested for webm) */
    if (args.video_codec != "av1")
        candidates.push_back({ "libx264", AV_PIX_FMT_YUV420P });

    for (const auto &[name, pixfmt] : candidates) {
        const AVCodec *codec = avcodec_find_encoder_by_name(name.c_str());
        if (!codec) continue;

        AVCodecContext *ctx = avcodec_alloc_context3(codec);
        if (!ctx) continue;

        ctx->width = width;
        ctx->height = height;
        ctx->pix_fmt = pixfmt;
        ctx->time_base = AVRational{ 1, 1000000 }; /* microsecond timebase for VFR/cuts */
        ctx->framerate = fps;
        ctx->gop_size = std::max(1, (int)std::lround(av_q2d(fps) * 2.0));
        ctx->max_b_frames = 0;
        ctx->color_range = AVCOL_RANGE_MPEG;
        ctx->colorspace = AVCOL_SPC_BT709;
        ctx->color_primaries = AVCOL_PRI_BT709;
        ctx->color_trc = AVCOL_TRC_BT709;
        if (global_header)
            ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

        AVDictionary *opts = nullptr;
        if (bitrate > 0) {
            ctx->bit_rate = bitrate;
            ctx->rc_max_rate = (int64_t)(bitrate * 1.25);
            ctx->rc_buffer_size = (int)(bitrate * 2);
        } else {
            ctx->bit_rate = 10000000;
            if (name == "libx264") {
                av_dict_set(&opts, "crf", "20", 0);
                av_dict_set(&opts, "preset", "veryfast", 0);
            } else if (name.find("_amf") != std::string::npos) {
                av_dict_set(&opts, "rc", "cqp", 0);
                av_dict_set(&opts, "qp_i", "20", 0);
                av_dict_set(&opts, "qp_p", "20", 0);
            }
        }
        if (name == "libx264") {
            av_dict_set(&opts, "preset", "veryfast", 0);
            av_dict_set(&opts, "tune", "zerolatency", 0);
        }

        if (avcodec_open2(ctx, codec, &opts) == 0) {
            av_dict_free(&opts);
            *out_ctx = ctx;
            *out_pixfmt = pixfmt;
            return codec;
        }
        av_dict_free(&opts);
        avcodec_free_context(&ctx);
    }
    return nullptr;
}

static int drain_encoder(AVCodecContext *enc, AVFormatContext *ofmt, AVStream *ost, AVPacket *pkt) {
    for (;;) {
        int ret = avcodec_receive_packet(enc, pkt);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
            return 0;
        if (ret < 0)
            return ret;
        av_packet_rescale_ts(pkt, enc->time_base, ost->time_base);
        pkt->stream_index = ost->index;
        ret = av_interleaved_write_frame(ofmt, pkt);
        av_packet_unref(pkt);
        if (ret < 0)
            return ret;
    }
}

static int64_t current_output_bytes(AVFormatContext *ofmt) {
    if (ofmt && ofmt->pb)
        return avio_size(ofmt->pb) >= 0 ? avio_size(ofmt->pb) : avio_tell(ofmt->pb);
    return 0;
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

static bool edit_video_win32(const EditorArgs &args) {
    std::wstring winput = utf8_to_wide(args.input_filepath);
    IMFAttributes *attrs = nullptr;
    MFCreateAttributes(&attrs, 2);
    if (attrs) {
        attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    }

    IMFSourceReader *reader = nullptr;
    HRESULT hr = MFCreateSourceReaderFromURL(winput.c_str(), attrs, &reader);
    if (attrs) attrs->Release();
    if (FAILED(hr) || !reader) {
        fprintf(stderr, "gsr-video-editor: failed to open input %s\n", args.input_filepath.c_str());
        return false;
    }

    /* Duration */
    double input_duration = 0.0;
    PROPVARIANT dur_var;
    PropVariantInit(&dur_var);
    if (SUCCEEDED(reader->GetPresentationAttribute((DWORD)MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &dur_var)) &&
        (dur_var.vt == VT_UI8 || dur_var.vt == VT_I8)) {
        uint64_t d = (dur_var.vt == VT_UI8) ? dur_var.uhVal.QuadPart : (uint64_t)dur_var.hVal.QuadPart;
        input_duration = (double)d / 10000000.0;
    }
    PropVariantClear(&dur_var);

    /* Configure video stream to RGB32 */
    IMFMediaType *vtype = nullptr;
    MFCreateMediaType(&vtype);
    vtype->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    vtype->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    hr = reader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, vtype);
    vtype->Release();
    if (FAILED(hr)) {
        fprintf(stderr, "gsr-video-editor: failed to configure MF video stream\n");
        reader->Release();
        return false;
    }

    UINT32 in_w = 0, in_h = 0, fps_num = 60, fps_den = 1;
    IMFMediaType *cur_vtype = nullptr;
    if (SUCCEEDED(reader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur_vtype)) && cur_vtype) {
        MFGetAttributeSize(cur_vtype, MF_MT_FRAME_SIZE, &in_w, &in_h);
        if (FAILED(MFGetAttributeRatio(cur_vtype, MF_MT_FRAME_RATE, &fps_num, &fps_den)) || fps_num == 0 || fps_den == 0) {
            fps_num = 60; fps_den = 1;
        }
        cur_vtype->Release();
    }
    if (in_w == 0 || in_h == 0) {
        reader->Release();
        return false;
    }

    int out_w = (int)in_w;
    int out_h = (int)in_h;
    if (args.max_width > 0 && args.max_height > 0 && (out_w > args.max_width || out_h > args.max_height)) {
        double scale = std::min((double)args.max_width / out_w, (double)args.max_height / out_h);
        out_w = std::max(2, ((int)std::lround(out_w * scale)) & ~1);
        out_h = std::max(2, ((int)std::lround(out_h * scale)) & ~1);
    } else {
        out_w &= ~1;
        out_h &= ~1;
    }

    /* Find actual MF video stream index and enumerate input audio streams */
    DWORD video_mf_idx = 0;
    bool found_video_idx = false;
    struct InputAudio {
        DWORD mf_idx = 0;
        int logical_idx = 0;
        double volume = 1.0;
        bool selected = true;
    };
    std::vector<InputAudio> in_audios;
    int audio_ordinal = 0;
    for (DWORD i = 0; i < 32; ++i) {
        IMFMediaType *nat = nullptr;
        hr = reader->GetNativeMediaType(i, 0, &nat);
        if (hr == MF_E_INVALIDSTREAMNUMBER) break;
        if (FAILED(hr) || !nat) continue;
        GUID major = GUID_NULL;
        nat->GetGUID(MF_MT_MAJOR_TYPE, &major);
        nat->Release();
        if (major == MFMediaType_Video && !found_video_idx) {
            video_mf_idx = i;
            found_video_idx = true;
        } else if (major == MFMediaType_Audio) {
            InputAudio ia;
            ia.mf_idx = i;
            ia.logical_idx = audio_ordinal++;
            ia.selected = !args.has_audio_streams_arg;
            ia.volume = 1.0;
            if (args.has_audio_streams_arg) {
                for (const auto &sp : args.audio_streams) {
                    if (sp.stream_index == ia.logical_idx) {
                        ia.selected = true;
                        ia.volume = sp.volume;
                        break;
                    }
                }
            }
            if (ia.selected) {
                IMFMediaType *atype = nullptr;
                MFCreateMediaType(&atype);
                atype->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
                atype->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
                atype->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
                atype->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
                atype->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
                atype->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
                atype->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 48000 * 4);
                if (SUCCEEDED(reader->SetCurrentMediaType(i, nullptr, atype))) {
                    reader->SetStreamSelection(i, TRUE);
                    in_audios.push_back(ia);
                }
                atype->Release();
            } else {
                reader->SetStreamSelection(i, FALSE);
            }
        }
    }

    /* Sections */
    std::vector<Section> sections = args.sections;
    if (sections.empty()) {
        sections.push_back({ 0.0, input_duration > 0.0 ? input_duration : 36000.0 });
    }
    double total_out_duration = 0.0;
    for (const auto &sec : sections)
        total_out_duration += std::max(0.0, sec.end - sec.start);

    /* Open FFmpeg output container */
    AVFormatContext *ofmt = nullptr;
    if (avformat_alloc_output_context2(&ofmt, nullptr, nullptr, args.output_filepath.c_str()) < 0 || !ofmt) {
        fprintf(stderr, "gsr-video-editor: failed to create output context for %s\n", args.output_filepath.c_str());
        reader->Release();
        return false;
    }

    const bool global_header = (ofmt->oformat->flags & AVFMT_GLOBALHEADER) != 0;

    /* Audio encoder setup */
    int num_out_audio = in_audios.empty() ? 0 : (args.merge_audio ? 1 : (int)in_audios.size());
    const int64_t audio_bitrate_per_stream = 128000;
    const char *req_acodec = "aac";
    if (args.audio_codec == "opus") req_acodec = "libopus";
    else if (args.audio_codec == "flac") req_acodec = "flac";
    else if (args.audio_codec == "mp3") req_acodec = "libmp3lame";
    const AVCodec *acodec = avcodec_find_encoder_by_name(req_acodec);
    if (!acodec) acodec = avcodec_find_encoder_by_name("aac");

    struct OutAudioTrack {
        AVStream *st = nullptr;
        AVCodecContext *enc = nullptr;
        SwrContext *swr = nullptr;
        AVFrame *frame = nullptr;
        std::vector<int16_t> pcm_fifo; /* interleaved stereo 48kHz S16LE */
        int64_t next_pts = 0;
    };
    std::vector<OutAudioTrack> out_audios;

    /* Calculate target video bitrate if --target-size requested */
    int64_t video_bitrate = 0;
    if (args.target_size_mib > 0.0 && total_out_duration > 0.1) {
        double total_bits = args.target_size_mib * 1048576.0 * 8.0 * 0.94;
        double total_bps = total_bits / total_out_duration;
        double audio_bps = (double)num_out_audio * (double)audio_bitrate_per_stream;
        video_bitrate = (int64_t)std::max(250000.0, total_bps - audio_bps);
    }

    AVCodecContext *venc = nullptr;
    AVPixelFormat enc_pixfmt = AV_PIX_FMT_NV12;
    const AVCodec *vcodec = open_best_video_encoder(args, out_w, out_h, AVRational{ (int)fps_num, (int)fps_den },
                                                    video_bitrate, &venc, &enc_pixfmt, global_header);
    if (!vcodec || !venc) {
        fprintf(stderr, "gsr-video-editor: failed to open video encoder\n");
        avformat_free_context(ofmt);
        reader->Release();
        return false;
    }

    AVStream *vst = avformat_new_stream(ofmt, vcodec);
    vst->time_base = venc->time_base;
    avcodec_parameters_from_context(vst->codecpar, venc);

    for (int i = 0; i < num_out_audio && acodec; ++i) {
        OutAudioTrack oat{};
        oat.enc = avcodec_alloc_context3(acodec);
        oat.enc->sample_rate = 48000;
        av_channel_layout_default(&oat.enc->ch_layout, 2);
        oat.enc->bit_rate = audio_bitrate_per_stream;
        oat.enc->time_base = AVRational{ 1, 48000 };
        if (acodec->id == AV_CODEC_ID_OPUS)
            oat.enc->sample_fmt = AV_SAMPLE_FMT_FLT;
        else if (acodec->id == AV_CODEC_ID_FLAC)
            oat.enc->sample_fmt = AV_SAMPLE_FMT_S16;
        else
            oat.enc->sample_fmt = AV_SAMPLE_FMT_FLTP;
        if (global_header)
            oat.enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        if (avcodec_open2(oat.enc, acodec, nullptr) < 0) {
            avcodec_free_context(&oat.enc);
            out_audios.push_back(std::move(oat)); /* preserve track index alignment */
            continue;
        }
        oat.st = avformat_new_stream(ofmt, acodec);
        oat.st->time_base = oat.enc->time_base;
        avcodec_parameters_from_context(oat.st->codecpar, oat.enc);

        AVChannelLayout in_layout{};
        av_channel_layout_default(&in_layout, 2);
        swr_alloc_set_opts2(&oat.swr,
                            &oat.enc->ch_layout, oat.enc->sample_fmt, oat.enc->sample_rate,
                            &in_layout, AV_SAMPLE_FMT_S16, 48000, 0, nullptr);
        swr_init(oat.swr);

        oat.frame = av_frame_alloc();
        oat.frame->nb_samples = oat.enc->frame_size > 0 ? oat.enc->frame_size : 1024;
        oat.frame->format = oat.enc->sample_fmt;
        av_channel_layout_copy(&oat.frame->ch_layout, &oat.enc->ch_layout);
        oat.frame->sample_rate = oat.enc->sample_rate;
        av_frame_get_buffer(oat.frame, 0);

        out_audios.push_back(std::move(oat));
    }

    if (!(ofmt->oformat->flags & AVFMT_NOFILE)) {
        if (avio_open(&ofmt->pb, args.output_filepath.c_str(), AVIO_FLAG_WRITE) < 0) {
            fprintf(stderr, "gsr-video-editor: failed to open output %s\n", args.output_filepath.c_str());
            avcodec_free_context(&venc);
            for (auto &oa : out_audios) {
                av_frame_free(&oa.frame);
                swr_free(&oa.swr);
                avcodec_free_context(&oa.enc);
            }
            avformat_free_context(ofmt);
            reader->Release();
            return false;
        }
    }

    AVDictionary *mux_opts = nullptr;
    if (args.output_filepath.size() >= 4 && _stricmp(args.output_filepath.c_str() + args.output_filepath.size() - 4, ".mp4") == 0)
        av_dict_set(&mux_opts, "movflags", "+faststart", 0);

    if (avformat_write_header(ofmt, &mux_opts) < 0) {
        av_dict_free(&mux_opts);
        fprintf(stderr, "gsr-video-editor: failed to write output header\n");
        if (!(ofmt->oformat->flags & AVFMT_NOFILE))
            avio_closep(&ofmt->pb);
        avcodec_free_context(&venc);
        for (auto &oa : out_audios) {
            av_frame_free(&oa.frame);
            swr_free(&oa.swr);
            avcodec_free_context(&oa.enc);
        }
        avformat_free_context(ofmt);
        reader->Release();
        DeleteFileW(utf8_to_wide(args.output_filepath).c_str());
        return false;
    }
    av_dict_free(&mux_opts);

    SwsContext *sws = sws_getContext((int)in_w, (int)in_h, AV_PIX_FMT_BGRA,
                                     out_w, out_h, enc_pixfmt,
                                     SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (sws) {
        const int *coeffs = sws_getCoefficients(SWS_CS_ITU709);
        sws_setColorspaceDetails(sws, coeffs, 1, coeffs, 0, 0, 1 << 16, 1 << 16);
    }
    AVFrame *vframe = av_frame_alloc();
    vframe->format = enc_pixfmt;
    vframe->width = out_w;
    vframe->height = out_h;
    av_frame_get_buffer(vframe, 32);

    AVPacket *pkt = av_packet_alloc();
    int64_t last_vpts_us = -1;
    double out_time_offset = 0.0;
    int last_pct = -1;
    bool ok = true;

    auto flush_audio_fifos = [&](bool pad_final) {
        for (auto &oa : out_audios) {
            if (!oa.enc || !oa.frame)
                continue;
            const size_t frame_samples = (size_t)oa.frame->nb_samples * 2;
            while (oa.pcm_fifo.size() >= frame_samples || (pad_final && !oa.pcm_fifo.empty())) {
                std::vector<int16_t> chunk(frame_samples, 0);
                size_t n = std::min(frame_samples, oa.pcm_fifo.size());
                memcpy(chunk.data(), oa.pcm_fifo.data(), n * sizeof(int16_t));
                oa.pcm_fifo.erase(oa.pcm_fifo.begin(), oa.pcm_fifo.begin() + (ptrdiff_t)n);

                av_frame_make_writable(oa.frame);
                const uint8_t *in_ptr[1] = { reinterpret_cast<const uint8_t*>(chunk.data()) };
                swr_convert(oa.swr, oa.frame->data, oa.frame->nb_samples, in_ptr, oa.frame->nb_samples);
                oa.frame->pts = oa.next_pts;
                oa.next_pts += oa.frame->nb_samples;
                if (avcodec_send_frame(oa.enc, oa.frame) >= 0)
                    drain_encoder(oa.enc, ofmt, oa.st, pkt);
            }
        }
    };

    for (size_t si = 0; si < sections.size() && ok && !g_cancelled; ++si) {
        const Section &sec = sections[si];
        PROPVARIANT pos;
        PropVariantInit(&pos);
        pos.vt = VT_I8;
        pos.hVal.QuadPart = (LONGLONG)(sec.start * 10000000.0);
        reader->SetCurrentPosition(GUID_NULL, pos);
        PropVariantClear(&pos);

        bool video_done = false;
        std::vector<bool> audio_done(in_audios.size(), false);
        std::vector<std::vector<int16_t>> merge_bufs(args.merge_audio ? in_audios.size() : 0);

        auto drain_merge_bufs = [&](bool flush_all) {
            if (!args.merge_audio || out_audios.empty() || !out_audios[0].enc || !out_audios[0].frame)
                return;
            const size_t frame_samples = (size_t)out_audios[0].frame->nb_samples * 2;
            for (;;) {
                size_t ready_len = SIZE_MAX;
                size_t max_len = 0;
                for (size_t ai = 0; ai < merge_bufs.size(); ++ai) {
                    max_len = std::max(max_len, merge_bufs[ai].size());
                    if (!audio_done[ai])
                        ready_len = std::min(ready_len, merge_bufs[ai].size());
                }
                if (!flush_all) {
                    if (ready_len == SIZE_MAX || ready_len < frame_samples)
                        break;
                    size_t take = (ready_len / frame_samples) * frame_samples;
                    size_t base = out_audios[0].pcm_fifo.size();
                    out_audios[0].pcm_fifo.resize(base + take, 0);
                    for (auto &b : merge_bufs) {
                        size_t n = std::min(take, b.size());
                        for (size_t k = 0; k < n; ++k) {
                            int32_t v = (int32_t)out_audios[0].pcm_fifo[base + k] + (int32_t)b[k];
                            out_audios[0].pcm_fifo[base + k] = (int16_t)std::clamp(v, -32768, 32767);
                        }
                        if (n > 0)
                            b.erase(b.begin(), b.begin() + (ptrdiff_t)n);
                    }
                    flush_audio_fifos(false);
                } else {
                    if (max_len == 0)
                        break;
                    size_t base = out_audios[0].pcm_fifo.size();
                    out_audios[0].pcm_fifo.resize(base + max_len, 0);
                    for (auto &b : merge_bufs) {
                        for (size_t k = 0; k < b.size(); ++k) {
                            int32_t v = (int32_t)out_audios[0].pcm_fifo[base + k] + (int32_t)b[k];
                            out_audios[0].pcm_fifo[base + k] = (int16_t)std::clamp(v, -32768, 32767);
                        }
                        b.clear();
                    }
                    flush_audio_fifos(false);
                    break;
                }
            }
        };

        while (!g_cancelled && (!video_done || std::any_of(audio_done.begin(), audio_done.end(), [](bool d){ return !d; }))) {
            DWORD req_stream = (DWORD)MF_SOURCE_READER_ANY_STREAM;
            if (video_done) {
                for (size_t ai = 0; ai < in_audios.size(); ++ai) {
                    if (!audio_done[ai]) { req_stream = in_audios[ai].mf_idx; break; }
                }
            }
            DWORD sidx = 0, flags = 0;
            LONGLONG ts = 0;
            IMFSample *sample = nullptr;
            hr = reader->ReadSample(req_stream, 0, &sidx, &flags, &ts, &sample);
            if (FAILED(hr)) { ok = false; break; }

            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
                if (sample) sample->Release();
                bool matched = false;
                if (sidx == video_mf_idx) { video_done = true; matched = true; }
                for (size_t ai = 0; ai < in_audios.size(); ++ai)
                    if (in_audios[ai].mf_idx == sidx) { audio_done[ai] = true; matched = true; }
                if (!matched) {
                    video_done = true;
                    std::fill(audio_done.begin(), audio_done.end(), true);
                }
                continue;
            }
            if (!sample) continue;

            double pts_sec = (double)ts / 10000000.0;

            /* Check if this is video stream */
            bool is_audio = false;
            size_t audio_idx = 0;
            for (size_t ai = 0; ai < in_audios.size(); ++ai) {
                if (in_audios[ai].mf_idx == sidx) {
                    is_audio = true;
                    audio_idx = ai;
                    break;
                }
            }
            if (!is_audio && sidx != video_mf_idx) {
                sample->Release();
                continue;
            }

            if (!is_audio) {
                if (pts_sec > sec.end) {
                    video_done = true;
                    sample->Release();
                    continue;
                }
                if (pts_sec < sec.start - 0.002) {
                    sample->Release();
                    continue;
                }

                IMFMediaType *ct = nullptr;
                INT32 stride = (INT32)(in_w * 4);
                UINT32 buf_w = in_w, buf_h = in_h;
                int crop_x = 0, crop_y = 0, vis_w = (int)in_w, vis_h = (int)in_h;
                if (SUCCEEDED(reader->GetCurrentMediaType(sidx, &ct)) && ct) {
                    MFGetAttributeSize(ct, MF_MT_FRAME_SIZE, &buf_w, &buf_h);
                    if (FAILED(ct->GetUINT32(MF_MT_DEFAULT_STRIDE, (UINT32*)&stride)))
                        stride = (INT32)(buf_w * 4);
                    query_mf_visible_rect(ct, in_w, in_h, buf_w, buf_h, crop_x, crop_y, vis_w, vis_h);
                    ct->Release();
                }

                IMFMediaBuffer *buf = nullptr;
                if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf)) && buf) {
                    BYTE *src_data = nullptr;
                    LONG pitch = stride;
                    bool locked_2d = false;
                    IMF2DBuffer *buf2d = nullptr;
                    if (SUCCEEDED(buf->QueryInterface(IID_PPV_ARGS(&buf2d))) && buf2d) {
                        if (SUCCEEDED(buf2d->Lock2D(&src_data, &pitch))) locked_2d = true;
                        else { buf2d->Release(); buf2d = nullptr; }
                    }
                    DWORD max_l = 0, cur_l = 0;
                    if (!locked_2d && SUCCEEDED(buf->Lock(&src_data, &max_l, &cur_l))) {
                        if (pitch < 0) src_data += (size_t)(-pitch) * (size_t)(buf_h - 1);
                    }

                    if (src_data) {
                        av_frame_make_writable(vframe);
                        const uint8_t *cropped_src = src_data + (ptrdiff_t)crop_y * (ptrdiff_t)pitch + (ptrdiff_t)crop_x * 4;
                        const uint8_t *src_slices[1] = { cropped_src };
                        int src_strides[1] = { (int)pitch };
                        int scale_h = std::min((int)in_h, vis_h);
                        sws_scale(sws, src_slices, src_strides, 0, scale_h, vframe->data, vframe->linesize);

                        int64_t out_pts_us = (int64_t)std::llround((out_time_offset + (pts_sec - sec.start)) * 1000000.0);
                        if (out_pts_us <= last_vpts_us)
                            out_pts_us = last_vpts_us + 1;
                        last_vpts_us = out_pts_us;
                        vframe->pts = out_pts_us;

                        if (avcodec_send_frame(venc, vframe) < 0 || drain_encoder(venc, ofmt, vst, pkt) < 0)
                            ok = false;

                        if (locked_2d) { buf2d->Unlock2D(); buf2d->Release(); }
                        else buf->Unlock();
                    }
                    buf->Release();
                }
                sample->Release();

                if (args.report_progress && total_out_duration > 0.01) {
                    double done_sec = out_time_offset + std::max(0.0, pts_sec - sec.start);
                    int pct = std::clamp((int)std::lround((done_sec / total_out_duration) * 99.0), 0, 99);
                    if (pct != last_pct) {
                        last_pct = pct;
                        printf("%d %lld\n", pct, (long long)current_output_bytes(ofmt));
                        fflush(stdout);
                    }
                }
            } else {
                if (pts_sec > sec.end) {
                    audio_done[audio_idx] = true;
                    sample->Release();
                    continue;
                }
                if (pts_sec < sec.start - 0.025) {
                    sample->Release();
                    continue;
                }
                IMFMediaBuffer *buf = nullptr;
                if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf)) && buf) {
                    BYTE *data = nullptr;
                    DWORD max_l = 0, cur_l = 0;
                    if (SUCCEEDED(buf->Lock(&data, &max_l, &cur_l)) && cur_l >= 2) {
                        const int16_t *pcm = reinterpret_cast<const int16_t*>(data);
                        size_t n = cur_l / sizeof(int16_t);
                        double vol = in_audios[audio_idx].volume;
                        std::vector<int16_t> *target = nullptr;
                        if (args.merge_audio && audio_idx < merge_bufs.size())
                            target = &merge_bufs[audio_idx];
                        else if (!args.merge_audio && audio_idx < out_audios.size() && out_audios[audio_idx].enc)
                            target = &out_audios[audio_idx].pcm_fifo;
                        if (target) {
                            size_t old_sz = target->size();
                            target->resize(old_sz + n);
                            for (size_t k = 0; k < n; ++k) {
                                int32_t v = (int32_t)std::lround(pcm[k] * vol);
                                (*target)[old_sz + k] = (int16_t)std::clamp(v, -32768, 32767);
                            }
                        }
                        buf->Unlock();
                    }
                    buf->Release();
                }
                sample->Release();

                if (args.merge_audio)
                    drain_merge_bufs(false);
                else
                    flush_audio_fifos(false);
            }
        }

        if (args.merge_audio)
            drain_merge_bufs(true);
        else
            flush_audio_fifos(false);

        out_time_offset += std::max(0.0, sec.end - sec.start);
        /* Keep audio timeline aligned across multi-section cuts if a track ended early */
        if (si + 1 < sections.size() && !out_audios.empty()) {
            const int64_t expected_frames = (int64_t)std::llround(out_time_offset * 48000.0);
            for (auto &oa : out_audios) {
                if (!oa.enc)
                    continue;
                int64_t have_frames = oa.next_pts + (int64_t)(oa.pcm_fifo.size() / 2);
                if (expected_frames > have_frames && (expected_frames - have_frames) < 48000 * 10) {
                    oa.pcm_fifo.resize(oa.pcm_fifo.size() + (size_t)(expected_frames - have_frames) * 2, 0);
                }
            }
            flush_audio_fifos(false);
        }
    }

    if (ok && !g_cancelled) {
        flush_audio_fifos(true);
        avcodec_send_frame(venc, nullptr);
        drain_encoder(venc, ofmt, vst, pkt);
        for (auto &oa : out_audios) {
            if (!oa.enc)
                continue;
            avcodec_send_frame(oa.enc, nullptr);
            drain_encoder(oa.enc, ofmt, oa.st, pkt);
        }
        if (av_write_trailer(ofmt) < 0)
            ok = false;
    }

    int64_t final_bytes = current_output_bytes(ofmt);

    av_packet_free(&pkt);
    av_frame_free(&vframe);
    sws_freeContext(sws);
    avcodec_free_context(&venc);
    for (auto &oa : out_audios) {
        av_frame_free(&oa.frame);
        swr_free(&oa.swr);
        avcodec_free_context(&oa.enc);
    }
    if (!(ofmt->oformat->flags & AVFMT_NOFILE))
        avio_closep(&ofmt->pb);
    avformat_free_context(ofmt);
    reader->Release();

    if (g_cancelled || !ok) {
        DeleteFileW(utf8_to_wide(args.output_filepath).c_str());
        return false;
    }

    if (args.report_progress) {
        printf("100 %lld\n", (long long)final_bytes);
        fflush(stdout);
    }
    return true;
}

int main(int argc, char **argv) {
    gsr_win32_utf8_argv utf8_argv_state;
    gsr_win32_get_utf8_argv(&argc, &argv, &utf8_argv_state);

    if (argc == 2 && strcmp(argv[1], "--list-gpus") == 0) {
        list_gpus();
        return 0;
    }

    EditorArgs args;
    if (!parse_args(argc, argv, args)) {
        fprintf(stderr, "usage: %s [--progress] [--sections ...] [--video-codec ...] [--audio-codec ...] <input> <output>\n", argv[0]);
        return 1;
    }

    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    av_log_set_level(AV_LOG_ERROR);
    signal(SIGINT, sig_handler);
    signal(SIGTERM, sig_handler);

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool co_inited = SUCCEEDED(hr);
    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_FULL))) {
        if (co_inited) CoUninitialize();
        return 1;
    }

    bool ok = edit_video_win32(args);

    MFShutdown();
    if (co_inited) CoUninitialize();
    return ok ? 0 : 1;
}

#endif /* _WIN32 */
