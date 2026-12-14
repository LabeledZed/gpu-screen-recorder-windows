#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <afunix.h>
#include <windows.h>
#include "win32_utf8_argv.h"
#include <mmsystem.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <propvarutil.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

struct Win32VideoShmHeader {
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    volatile LONG frame_seq;
    volatile LONG active_slot;
    uint32_t reserved[3];
};

struct PlayRange {
    double start = 0.0;
    double end = 0.0;
};

struct AudioTrackInfo {
    DWORD mf_stream_index = 0;
    int stream_index = 0;
    std::string name;
    bool enabled = true;
    bool needs_resync = false;
    double volume = 1.0;
    std::vector<int16_t> pending_pcm; /* interleaved stereo 48kHz S16LE */
};

static std::wstring utf8_to_wide(const std::string &s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

class WaveOutPlayer {
public:
    static constexpr int SAMPLE_RATE = 48000;
    static constexpr int CHANNELS = 2;
    static constexpr int NUM_BUFS = 8;
    static constexpr int FRAMES_PER_BUF = 960; /* 20ms */

    bool init() {
        if (hwo) return true;
        WAVEFORMATEX wfx{};
        wfx.wFormatTag = WAVE_FORMAT_PCM;
        wfx.nChannels = CHANNELS;
        wfx.nSamplesPerSec = SAMPLE_RATE;
        wfx.wBitsPerSample = 16;
        wfx.nBlockAlign = (WORD)(CHANNELS * 2);
        wfx.nAvgBytesPerSec = SAMPLE_RATE * wfx.nBlockAlign;
        if (waveOutOpen(&hwo, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
            hwo = nullptr;
            return false;
        }
        for (int i = 0; i < NUM_BUFS; ++i) {
            bufs[i].assign((size_t)FRAMES_PER_BUF * CHANNELS, 0);
            memset(&hdrs[i], 0, sizeof(WAVEHDR));
            hdrs[i].lpData = (LPSTR)bufs[i].data();
            hdrs[i].dwBufferLength = (DWORD)(bufs[i].size() * sizeof(int16_t));
            hdrs[i].dwFlags = WHDR_DONE;
        }
        return true;
    }

    void reset() {
        if (!hwo) return;
        waveOutReset(hwo);
        for (int i = 0; i < NUM_BUFS; ++i) {
            if (hdrs[i].dwFlags & WHDR_PREPARED)
                waveOutUnprepareHeader(hwo, &hdrs[i], sizeof(WAVEHDR));
            hdrs[i].dwFlags = WHDR_DONE;
        }
    }

    void close() {
        if (!hwo) return;
        reset();
        waveOutClose(hwo);
        hwo = nullptr;
    }

    ~WaveOutPlayer() { close(); }

    int free_buffer_count() const {
        if (!hwo) return 0;
        int c = 0;
        for (int i = 0; i < NUM_BUFS; ++i)
            if (!(hdrs[i].dwFlags & WHDR_INQUEUE))
                ++c;
        return c;
    }

    bool submit_samples(const int16_t *pcm, size_t sample_count) {
        if (!hwo || sample_count == 0) return false;
        for (int i = 0; i < NUM_BUFS; ++i) {
            if (!(hdrs[i].dwFlags & WHDR_INQUEUE)) {
                if (hdrs[i].dwFlags & WHDR_PREPARED)
                    waveOutUnprepareHeader(hwo, &hdrs[i], sizeof(WAVEHDR));
                bufs[i].assign(pcm, pcm + sample_count);
                memset(&hdrs[i], 0, sizeof(WAVEHDR));
                hdrs[i].lpData = (LPSTR)bufs[i].data();
                hdrs[i].dwBufferLength = (DWORD)(sample_count * sizeof(int16_t));
                if (waveOutPrepareHeader(hwo, &hdrs[i], sizeof(WAVEHDR)) == MMSYSERR_NOERROR) {
                    if (waveOutWrite(hwo, &hdrs[i], sizeof(WAVEHDR)) == MMSYSERR_NOERROR)
                        return true;
                }
                return false;
            }
        }
        return false;
    }

private:
    HWAVEOUT hwo = nullptr;
    WAVEHDR hdrs[NUM_BUFS]{};
    std::vector<int16_t> bufs[NUM_BUFS];
};

class VideoPlayerWin32 {
public:
    SOCKET sock = INVALID_SOCKET;
    IMFSourceReader *reader = nullptr;
    WaveOutPlayer audio_out;

    HANDLE shm_handle = nullptr;
    void *shm_view = nullptr;
    std::string shm_name;
    int width = 0;
    int height = 0;
    double duration_sec = 0.0;
    double frame_duration_sec = 1.0 / 30.0;
    int64_t input_file_size = 0;

    bool loaded = false;
    bool paused = false;
    bool eof_video = false;
    double master_volume = 1.0;

    double current_pos_sec = 0.0;
    double next_video_pts_sec = -1.0;
    IMFSample *staged_sample = nullptr;

    /* Cached Media Foundation output buffer layout (refreshed on open or format change) */
    bool mf_layout_cached = false;
    UINT32 cached_cur_w = 0;
    UINT32 cached_cur_h = 0;
    INT32 cached_stride = 0;
    int cached_crop_x = 0;
    int cached_crop_y = 0;
    int cached_vis_w = 0;
    int cached_vis_h = 0;

    std::chrono::steady_clock::time_point play_wall_anchor;
    double play_media_anchor = 0.0;
    std::chrono::steady_clock::time_point last_progress_sent;

    std::vector<PlayRange> play_ranges;
    std::vector<AudioTrackInfo> audio_tracks;
    int shm_gen = 0;

    ~VideoPlayerWin32() {
        close_media();
    }

    void send_line(const std::string &line) {
        if (sock == INVALID_SOCKET) return;
        std::string msg = line + "\n";
        size_t off = 0;
        while (off < msg.size()) {
            int n = send(sock, msg.data() + off, (int)(msg.size() - off), 0);
            if (n > 0) {
                off += (size_t)n;
                continue;
            }
            if (n == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) {
                fd_set wfds;
                FD_ZERO(&wfds);
                FD_SET(sock, &wfds);
                struct timeval tv{ 1, 0 };
                if (select(0, nullptr, &wfds, nullptr, &tv) > 0)
                    continue;
            }
            break;
        }
    }

    void send_progress() {
        char buf[128];
        snprintf(buf, sizeof(buf), "event progress %.6f %.6f %s",
                 current_pos_sec, duration_sec, paused ? "paused" : "playing");
        send_line(buf);
        last_progress_sent = std::chrono::steady_clock::now();
    }

    void close_shm() {
        if (shm_view) {
            UnmapViewOfFile(shm_view);
            shm_view = nullptr;
        }
        if (shm_handle) {
            CloseHandle(shm_handle);
            shm_handle = nullptr;
        }
        shm_name.clear();
    }

    void release_staged_sample() {
        if (staged_sample) {
            staged_sample->Release();
            staged_sample = nullptr;
        }
    }

    void close_media() {
        audio_out.reset();
        release_staged_sample();
        if (reader) {
            reader->Release();
            reader = nullptr;
        }
        close_shm();
        audio_tracks.clear();
        mf_layout_cached = false;
        loaded = false;
        eof_video = false;
        width = height = 0;
        duration_sec = 0.0;
        current_pos_sec = 0.0;
        input_file_size = 0;
    }

    void reset_clock_anchor(double pos_sec) {
        current_pos_sec = pos_sec;
        play_media_anchor = pos_sec;
        play_wall_anchor = std::chrono::steady_clock::now();
    }

    void upload_rgba_to_shm(const uint8_t *rgba) {
        if (!shm_view || !rgba || width <= 0 || height <= 0) return;
        auto *hdr = reinterpret_cast<Win32VideoShmHeader*>(shm_view);
        const size_t frame_bytes = (size_t)width * (size_t)height * 4;
        const LONG next_slot = (hdr->active_slot == 0) ? 1 : 0;
        uint8_t *dst = reinterpret_cast<uint8_t*>(shm_view) + sizeof(Win32VideoShmHeader) + (size_t)next_slot * frame_bytes;
        memcpy(dst, rgba, frame_bytes);
        MemoryBarrier();
        InterlockedExchange(&hdr->active_slot, next_slot);
        MemoryBarrier();
        InterlockedIncrement(&hdr->frame_seq);
    }

    static void query_mf_visible_rect(IMFMediaType *mt, int container_w, int container_h,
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
        if (container_w > 0 && container_h > 0 && container_w <= (int)buf_w && container_h <= (int)buf_h) {
            vis_w = container_w;
            vis_h = container_h;
        }
    }

    void refresh_mf_layout() {
        cached_cur_w = (UINT32)width;
        cached_cur_h = (UINT32)height;
        cached_stride = width * 4;
        cached_crop_x = 0;
        cached_crop_y = 0;
        cached_vis_w = width;
        cached_vis_h = height;
        if (!reader) return;
        IMFMediaType *cur_type = nullptr;
        if (SUCCEEDED(reader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur_type)) && cur_type) {
            MFGetAttributeSize(cur_type, MF_MT_FRAME_SIZE, &cached_cur_w, &cached_cur_h);
            if (FAILED(cur_type->GetUINT32(MF_MT_DEFAULT_STRIDE, (UINT32*)&cached_stride)))
                cached_stride = (INT32)(cached_cur_w * 4);
            query_mf_visible_rect(cur_type, width, height, cached_cur_w, cached_cur_h,
                                  cached_crop_x, cached_crop_y, cached_vis_w, cached_vis_h);
            cur_type->Release();
        }
        mf_layout_cached = true;
    }

    bool read_video_sample(IMFSample **out_sample, double &out_pts_sec) {
        *out_sample = nullptr;
        if (!reader) return false;
        for (int tries = 0; tries < 200; ++tries) {
            DWORD sidx = 0, flags = 0;
            LONGLONG ts = 0;
            IMFSample *sample = nullptr;
            HRESULT hr = reader->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &sidx, &flags, &ts, &sample);
            if (FAILED(hr)) {
                eof_video = true;
                return false;
            }
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
                mf_layout_cached = false;
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
                if (sample) sample->Release();
                eof_video = true;
                return false;
            }
            if (!sample) continue;
            *out_sample = sample;
            out_pts_sec = (double)ts / 10000000.0;
            return true;
        }
        return false;
    }

    bool upload_sample_to_shm(IMFSample *sample) {
        if (!reader || !sample || !shm_view || width <= 0 || height <= 0) return false;

        if (!mf_layout_cached)
            refresh_mf_layout();

        IMFMediaBuffer *buf = nullptr;
        HRESULT hr = sample->ConvertToContiguousBuffer(&buf);
        if (FAILED(hr) || !buf)
            return false;

        BYTE *src_data = nullptr;
        LONG pitch = cached_stride;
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
        BYTE *base_ptr = nullptr;
        if (!locked_2d) {
            if (FAILED(buf->Lock(&src_data, &max_len, &cur_len))) {
                buf->Release();
                return false;
            }
            base_ptr = src_data;
            if (pitch < 0 && cached_cur_h > 0)
                src_data += (size_t)(-pitch) * (size_t)(cached_cur_h - 1);
        }

        auto *hdr = reinterpret_cast<Win32VideoShmHeader*>(shm_view);
        const size_t dst_stride = (size_t)width * 4;
        const size_t frame_bytes = dst_stride * (size_t)height;
        const LONG next_slot = (hdr->active_slot == 0) ? 1 : 0;
        uint8_t *dst_base = reinterpret_cast<uint8_t*>(shm_view) + sizeof(Win32VideoShmHeader) + (size_t)next_slot * frame_bytes;

        int copy_w = std::min(width, cached_vis_w);
        int copy_h = std::min(height, cached_vis_h);
        if (cached_cur_w > 0 && cached_crop_x + copy_w > (int)cached_cur_w)
            copy_w = std::max(0, (int)cached_cur_w - cached_crop_x);
        if (cached_cur_h > 0 && cached_crop_y + copy_h > (int)cached_cur_h)
            copy_h = std::max(0, (int)cached_cur_h - cached_crop_y);

        const size_t copy_row_bytes = (size_t)copy_w * 4;
        if (copy_w == width && copy_h == height && cached_crop_x == 0 && cached_crop_y == 0 &&
            pitch == (LONG)dst_stride && (locked_2d || (size_t)cur_len >= frame_bytes))
        {
            memcpy(dst_base, src_data, frame_bytes);
        } else {
            if (copy_w < width || copy_h < height)
                memset(dst_base, 0, frame_bytes);
            for (int y = 0; y < copy_h; ++y) {
                const BYTE *row = src_data + (ptrdiff_t)(y + cached_crop_y) * (ptrdiff_t)pitch + (ptrdiff_t)cached_crop_x * 4;
                if (!locked_2d && base_ptr) {
                    if (row < base_ptr || (size_t)(row - base_ptr) + copy_row_bytes > (size_t)cur_len)
                        continue;
                }
                memcpy(dst_base + (size_t)y * dst_stride, row, copy_row_bytes);
            }
        }

        if (locked_2d) {
            buf2d->Unlock2D();
            buf2d->Release();
        } else {
            buf->Unlock();
        }
        buf->Release();

        MemoryBarrier();
        InterlockedExchange(&hdr->active_slot, next_slot);
        MemoryBarrier();
        InterlockedIncrement(&hdr->frame_seq);
        return true;
    }

    void pump_audio() {
        if (!reader || paused || audio_tracks.empty()) return;
        if (audio_out.free_buffer_count() <= 1) return;

        /* Ensure each enabled audio track has enough PCM buffered */
        const size_t chunk_samples = (size_t)WaveOutPlayer::FRAMES_PER_BUF * WaveOutPlayer::CHANNELS;
        for (AudioTrackInfo &track : audio_tracks) {
            if (!track.enabled) {
                track.pending_pcm.clear();
                track.needs_resync = true;
                continue;
            }
            int reads = 0;
            int skipped = 0;
            while (track.pending_pcm.size() < chunk_samples && reads < 12 && skipped < 4000) {
                DWORD sidx = 0, flags = 0;
                LONGLONG ts = 0;
                IMFSample *sample = nullptr;
                HRESULT hr = reader->ReadSample(track.mf_stream_index, 0, &sidx, &flags, &ts, &sample);
                if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
                    if (sample) sample->Release();
                    track.needs_resync = false;
                    break;
                }
                if (!sample) continue;

                const double sample_sec = (double)ts / 10000000.0;
                if (track.needs_resync) {
                    if (sample_sec < current_pos_sec - 0.05) {
                        sample->Release();
                        ++skipped;
                        continue;
                    }
                    track.needs_resync = false;
                }
                ++reads;

                IMFMediaBuffer *buf = nullptr;
                if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf)) && buf) {
                    BYTE *data = nullptr;
                    DWORD max_len = 0, cur_len = 0;
                    if (SUCCEEDED(buf->Lock(&data, &max_len, &cur_len)) && cur_len >= 2) {
                        const int16_t *pcm = reinterpret_cast<const int16_t*>(data);
                        size_t count = cur_len / sizeof(int16_t);
                        track.pending_pcm.insert(track.pending_pcm.end(), pcm, pcm + count);
                        buf->Unlock();
                    }
                    buf->Release();
                }
                sample->Release();
            }
        }

        while (audio_out.free_buffer_count() > 1) {
            bool any_ready = false;
            for (const AudioTrackInfo &t : audio_tracks) {
                if (t.enabled && t.pending_pcm.size() >= chunk_samples) {
                    any_ready = true;
                    break;
                }
            }
            if (!any_ready) break;

            std::vector<int16_t> mixed(chunk_samples, 0);
            for (AudioTrackInfo &t : audio_tracks) {
                if (!t.enabled || t.pending_pcm.empty()) continue;
                size_t n = std::min(chunk_samples, t.pending_pcm.size());
                double gain = master_volume * t.volume;
                for (size_t i = 0; i < n; ++i) {
                    int32_t v = (int32_t)mixed[i] + (int32_t)std::lround(t.pending_pcm[i] * gain);
                    mixed[i] = (int16_t)std::clamp(v, -32768, 32767);
                }
                t.pending_pcm.erase(t.pending_pcm.begin(), t.pending_pcm.begin() + (ptrdiff_t)n);
            }
            audio_out.submit_samples(mixed.data(), mixed.size());
        }
    }

    bool do_seek(double target_sec, bool precise, double min_anchor_sec = -1.0) {
        if (!reader || !loaded) return false;
        target_sec = std::clamp(target_sec, 0.0, duration_sec);
        audio_out.reset();
        for (AudioTrackInfo &t : audio_tracks) {
            t.pending_pcm.clear();
            t.needs_resync = false;
        }
        release_staged_sample();
        eof_video = false;

        PROPVARIANT pos;
        PropVariantInit(&pos);
        pos.vt = VT_I8;
        pos.hVal.QuadPart = (LONGLONG)(target_sec * 10000000.0);
        HRESULT hr = reader->SetCurrentPosition(GUID_NULL, pos);
        PropVariantClear(&pos);
        if (FAILED(hr))
            return false;

        /* Skip intermediate frames without expensive RGBA conversion; convert only the final kept sample */
        IMFSample *kept_sample = nullptr;
        double pts = target_sec;
        bool got = false;
        const int max_skip = precise ? 600 : 1;
        const auto seek_start_wall = std::chrono::steady_clock::now();
        for (int i = 0; i < max_skip; ++i) {
            IMFSample *next_sample = nullptr;
            double next_pts = 0.0;
            if (!read_video_sample(&next_sample, next_pts) || !next_sample)
                break;
            if (kept_sample)
                kept_sample->Release();
            kept_sample = next_sample;
            pts = next_pts;
            got = true;
            if (!precise || pts >= target_sec - frame_duration_sec * 0.5)
                break;
            if (i >= 16 && std::chrono::duration<double>(std::chrono::steady_clock::now() - seek_start_wall).count() >= 1.5)
                break;
        }
        if (kept_sample) {
            upload_sample_to_shm(kept_sample);
            kept_sample->Release();
            double anchor_pts = pts;
            if (min_anchor_sec >= 0.0 && anchor_pts < min_anchor_sec)
                anchor_pts = min_anchor_sec;
            reset_clock_anchor(anchor_pts);
        } else {
            reset_clock_anchor(min_anchor_sec >= 0.0 ? std::max(target_sec, min_anchor_sec) : target_sec);
        }

        /* Advance each enabled audio stream past pre-seek keyframe samples so audio stays tightly in sync with video */
        const double sync_pts = got ? pts : target_sec;
        if (sync_pts > 0.05) {
            for (AudioTrackInfo &track : audio_tracks) {
                if (!track.enabled)
                    continue;
                for (int tries = 0; tries < 400; ++tries) {
                    DWORD sidx = 0, flags = 0;
                    LONGLONG ts = 0;
                    IMFSample *sample = nullptr;
                    HRESULT ahr = reader->ReadSample(track.mf_stream_index, 0, &sidx, &flags, &ts, &sample);
                    if (FAILED(ahr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
                        if (sample) sample->Release();
                        break;
                    }
                    if (!sample) continue;
                    double apts = (double)ts / 10000000.0;
                    if (apts >= sync_pts - 0.03) {
                        IMFMediaBuffer *abuf = nullptr;
                        if (SUCCEEDED(sample->ConvertToContiguousBuffer(&abuf)) && abuf) {
                            BYTE *adata = nullptr;
                            DWORD max_l = 0, cur_l = 0;
                            if (SUCCEEDED(abuf->Lock(&adata, &max_l, &cur_l)) && cur_l >= 2) {
                                const int16_t *pcm = reinterpret_cast<const int16_t*>(adata);
                                track.pending_pcm.insert(track.pending_pcm.end(), pcm, pcm + (cur_l / sizeof(int16_t)));
                                abuf->Unlock();
                            }
                            abuf->Release();
                        }
                        sample->Release();
                        break;
                    }
                    sample->Release();
                }
            }
        }
        return true;
    }

    void handle_play(double start_pos, const std::string &filepath) {
        close_media();

        std::wstring wpath = utf8_to_wide(filepath);
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(wpath.c_str(), GetFileExInfoStandard, &fad)) {
            LARGE_INTEGER li;
            li.LowPart = fad.nFileSizeLow;
            li.HighPart = (LONG)fad.nFileSizeHigh;
            input_file_size = li.QuadPart;
        }

        IMFAttributes *attrs = nullptr;
        MFCreateAttributes(&attrs, 2);
        if (attrs) {
            attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
            attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        }

        HRESULT hr = MFCreateSourceReaderFromURL(wpath.c_str(), attrs, &reader);
        if (attrs) attrs->Release();
        if (FAILED(hr) || !reader) {
            send_line("error failed to open video file");
            return;
        }

        /* Duration */
        PROPVARIANT dur_var;
        PropVariantInit(&dur_var);
        if (SUCCEEDED(reader->GetPresentationAttribute((DWORD)MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &dur_var)) &&
            (dur_var.vt == VT_UI8 || dur_var.vt == VT_I8)) {
            uint64_t d = (dur_var.vt == VT_UI8) ? dur_var.uhVal.QuadPart : (uint64_t)dur_var.hVal.QuadPart;
            duration_sec = (double)d / 10000000.0;
        }
        PropVariantClear(&dur_var);

        /* Configure video stream */
        IMFMediaType *vtype = nullptr;
        MFCreateMediaType(&vtype);
        vtype->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        vtype->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        hr = reader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, vtype);
        vtype->Release();
        if (FAILED(hr)) {
            close_media();
            send_line("error failed to configure video decoder");
            return;
        }

        IMFMediaType *cur_vtype = nullptr;
        if (SUCCEEDED(reader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur_vtype)) && cur_vtype) {
            UINT32 w = 0, h = 0;
            MFGetAttributeSize(cur_vtype, MF_MT_FRAME_SIZE, &w, &h);
            width = (int)w;
            height = (int)h;
            UINT32 fps_num = 30, fps_den = 1;
            if (SUCCEEDED(MFGetAttributeRatio(cur_vtype, MF_MT_FRAME_RATE, &fps_num, &fps_den)) && fps_num > 0 && fps_den > 0)
                frame_duration_sec = (double)fps_den / (double)fps_num;
            cur_vtype->Release();
        }
        if (width <= 0 || height <= 0) {
            close_media();
            send_line("error invalid video dimensions");
            return;
        }

        /* Enumerate & configure audio streams */
        audio_tracks.clear();
        for (DWORD i = 0; i < 32; ++i) {
            IMFMediaType *nat = nullptr;
            hr = reader->GetNativeMediaType(i, 0, &nat);
            if (hr == MF_E_INVALIDSTREAMNUMBER)
                break;
            if (FAILED(hr) || !nat)
                continue;

            GUID major = GUID_NULL;
            nat->GetGUID(MF_MT_MAJOR_TYPE, &major);
            nat->Release();

            if (major == MFMediaType_Audio) {
                IMFMediaType *atype = nullptr;
                MFCreateMediaType(&atype);
                atype->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
                atype->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
                atype->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, WaveOutPlayer::CHANNELS);
                atype->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, WaveOutPlayer::SAMPLE_RATE);
                atype->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
                atype->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, WaveOutPlayer::CHANNELS * 2);
                atype->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, WaveOutPlayer::SAMPLE_RATE * WaveOutPlayer::CHANNELS * 2);
                if (SUCCEEDED(reader->SetCurrentMediaType(i, nullptr, atype))) {
                    reader->SetStreamSelection(i, TRUE);
                    AudioTrackInfo info;
                    info.mf_stream_index = i;
                    info.stream_index = (int)audio_tracks.size();
                    info.name = "Audio Track " + std::to_string(audio_tracks.size() + 1);
                    audio_tracks.push_back(std::move(info));
                }
                atype->Release();
            }
        }
        if (!audio_tracks.empty())
            audio_out.init();

        /* Create double-buffered named shared memory for tear-free RGBA frames */
        shm_name = "Local\\gsr_vp_" + std::to_string((unsigned long)GetCurrentProcessId()) + "_" + std::to_string(++shm_gen);
        size_t shm_bytes = sizeof(Win32VideoShmHeader) + (size_t)width * (size_t)height * 4 * 2;
        shm_handle = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                        (DWORD)((uint64_t)shm_bytes >> 32), (DWORD)(shm_bytes & 0xFFFFFFFFULL),
                                        shm_name.c_str());
        if (!shm_handle) {
            close_media();
            send_line("error failed to create shared memory");
            return;
        }
        shm_view = MapViewOfFile(shm_handle, FILE_MAP_ALL_ACCESS, 0, 0, shm_bytes);
        if (!shm_view) {
            close_media();
            send_line("error failed to map shared memory");
            return;
        }
        auto *hdr = reinterpret_cast<Win32VideoShmHeader*>(shm_view);
        memset(hdr, 0, sizeof(*hdr));
        hdr->width = (uint32_t)width;
        hdr->height = (uint32_t)height;
        hdr->stride = (uint32_t)(width * 4);
        hdr->frame_seq = 0;
        hdr->active_slot = 0;

        loaded = true;
        paused = false;
        do_seek(start_pos, true);

        char resp[256];
        snprintf(resp, sizeof(resp), "ok %d %d %s %.6f", width, height, shm_name.c_str(), duration_sec);
        send_line(resp);
        send_progress();
    }

    static std::vector<PlayRange> parse_ranges(const char *str) {
        std::vector<PlayRange> out;
        if (!str) return out;
        while (*str == ' ') ++str;
        while (*str) {
            double s = 0.0, e = 0.0;
            const char *semi = strchr(str, ';');
            std::string tok = semi ? std::string(str, (size_t)(semi - str)) : std::string(str);
            if (sscanf(tok.c_str(), "%lf-%lf", &s, &e) == 2 && e > s)
                out.push_back({ s, e });
            if (!semi) break;
            str = semi + 1;
        }
        std::sort(out.begin(), out.end(), [](const PlayRange &a, const PlayRange &b) {
            return a.start < b.start;
        });
        return out;
    }

    bool handle_command(const std::string &line) {
        if (line == "quit")
            return false;

        if (line.rfind("play ", 0) == 0) {
            const char *p = line.c_str() + 5;
            char *end = nullptr;
            double start_pos = strtod(p, &end);
            while (end && *end == ' ') ++end;
            handle_play(start_pos, end ? std::string(end) : "");
            return true;
        }

        if (line.rfind("set_paused ", 0) == 0) {
            bool new_paused = (line.find("true") != std::string::npos);
            if (new_paused != paused) {
                paused = new_paused;
                if (paused) {
                    audio_out.reset();
                } else {
                    if (eof_video && current_pos_sec >= duration_sec - 0.05) {
                        double restart_pos = play_ranges.empty() ? 0.0 : play_ranges.front().start;
                        do_seek(restart_pos, true, play_ranges.empty() ? -1.0 : restart_pos);
                    } else
                        reset_clock_anchor(current_pos_sec);
                }
            }
            send_line("ok");
            send_progress();
            return true;
        }

        if (line.rfind("set_volume ", 0) == 0) {
            master_volume = std::clamp(strtod(line.c_str() + 11, nullptr), 0.0, 1.0);
            send_line("ok");
            return true;
        }

        if (line.rfind("set_play_ranges", 0) == 0) {
            play_ranges = parse_ranges(line.c_str() + 15);
            send_line("ok");
            return true;
        }

        if (line.rfind("get_sections_size", 0) == 0) {
            auto ranges = parse_ranges(line.c_str() + 17);
            double sel_dur = 0.0;
            if (ranges.empty()) {
                sel_dur = duration_sec;
            } else {
                for (const auto &r : ranges)
                    sel_dur += std::max(0.0, r.end - r.start);
            }
            int64_t est_bytes = input_file_size;
            if (duration_sec > 0.001 && input_file_size > 0)
                est_bytes = (int64_t)std::llround((double)input_file_size * std::clamp(sel_dur / duration_sec, 0.0, 1.0));
            char resp[64];
            snprintf(resp, sizeof(resp), "ok %lld", (long long)est_bytes);
            send_line(resp);
            return true;
        }

        if (line == "get_audio_tracks") {
            std::string resp = "ok " + std::to_string(audio_tracks.size());
            for (const auto &t : audio_tracks)
                resp += "\t" + std::to_string(t.stream_index) + " " + t.name;
            send_line(resp);
            return true;
        }

        if (line.rfind("set_audio_tracks ", 0) == 0) {
            const char *p = line.c_str() + 17;
            size_t idx = 0;
            while (*p && idx < audio_tracks.size()) {
                const bool was_enabled = audio_tracks[idx].enabled;
                const bool now_enabled = (*p == '1');
                audio_tracks[idx].enabled = now_enabled;
                if (!was_enabled && now_enabled) {
                    audio_tracks[idx].pending_pcm.clear();
                    audio_tracks[idx].needs_resync = true;
                }
                const char *comma = strchr(p, ',');
                if (!comma) break;
                p = comma + 1;
                ++idx;
            }
            send_line("ok");
            return true;
        }

        if (line.rfind("set_audio_track_volumes ", 0) == 0) {
            const char *p = line.c_str() + 24;
            size_t idx = 0;
            while (*p && idx < audio_tracks.size()) {
                audio_tracks[idx].volume = std::clamp(strtod(p, nullptr), 0.0, 1.0);
                const char *comma = strchr(p, ',');
                if (!comma) break;
                p = comma + 1;
                ++idx;
            }
            send_line("ok");
            return true;
        }

        if (line.rfind("seek_fast ", 0) == 0 || line.rfind("seek ", 0) == 0) {
            bool fast = (line.rfind("seek_fast ", 0) == 0);
            const char *p = line.c_str() + (fast ? 10 : 5);
            double pos = strtod(p, nullptr);
            do_seek(pos, !fast);
            send_line("ok");
            send_progress();
            return true;
        }

        if (line.rfind("seek_relative_keyframe ", 0) == 0 || line.rfind("seek_relative ", 0) == 0) {
            bool fast = (line.rfind("seek_relative_keyframe ", 0) == 0);
            const char *p = line.c_str() + (fast ? 23 : 14);
            double delta = strtod(p, nullptr);
            do_seek(current_pos_sec + delta, !fast);
            send_line("ok");
            send_progress();
            return true;
        }

        if (line.rfind("step_frames ", 0) == 0) {
            int n = atoi(line.c_str() + 12);
            paused = true;
            audio_out.reset();
            if (n > 0 && loaded) {
                release_staged_sample();
                IMFSample *kept = nullptr;
                double pts = current_pos_sec;
                for (int i = 0; i < n; ++i) {
                    IMFSample *next_s = nullptr;
                    double next_pts = pts;
                    if (!read_video_sample(&next_s, next_pts) || !next_s)
                        break;
                    if (kept) kept->Release();
                    kept = next_s;
                    pts = next_pts;
                }
                if (kept) {
                    upload_sample_to_shm(kept);
                    kept->Release();
                    reset_clock_anchor(pts);
                }
            } else if (n < 0 && loaded) {
                do_seek(std::max(0.0, current_pos_sec + (double)n * frame_duration_sec), true);
            }
            send_line("ok");
            send_progress();
            return true;
        }

        if (line == "stop") {
            close_media();
            send_line("ok");
            return true;
        }

        send_line("ok");
        return true;
    }

    void tick_playback() {
        if (!loaded || paused || eof_video) return;

        auto now = std::chrono::steady_clock::now();
        double elapsed = std::chrono::duration<double>(now - play_wall_anchor).count();
        double media_time = play_media_anchor + elapsed;

        /* Enforce active play ranges */
        if (!play_ranges.empty()) {
            bool inside = false;
            for (size_t i = 0; i < play_ranges.size(); ++i) {
                if (media_time >= play_ranges[i].start - 0.05 && media_time <= play_ranges[i].end) {
                    inside = true;
                    break;
                }
                if (media_time < play_ranges[i].start - 0.05) {
                    do_seek(play_ranges[i].start, true, play_ranges[i].start);
                    send_progress();
                    return;
                }
            }
            if (!inside) {
                /* Past last range: jump back to start of first range and pause */
                paused = true;
                audio_out.reset();
                do_seek(play_ranges.front().start, true, play_ranges.front().start);
                send_progress();
                return;
            }
        }

        if (!staged_sample) {
            if (!read_video_sample(&staged_sample, next_video_pts_sec) || !staged_sample) {
                paused = true;
                audio_out.reset();
                current_pos_sec = duration_sec;
                send_progress();
                return;
            }
        }

        if (staged_sample && media_time >= next_video_pts_sec) {
            /* Drop late intermediate frames without pixel copy if decode fell behind */
            for (int drop = 0; drop < 4 && (media_time - next_video_pts_sec) > frame_duration_sec * 1.5; ++drop) {
                IMFSample *newer = nullptr;
                double newer_pts = next_video_pts_sec;
                if (!read_video_sample(&newer, newer_pts) || !newer)
                    break;
                staged_sample->Release();
                staged_sample = newer;
                next_video_pts_sec = newer_pts;
                if (next_video_pts_sec >= media_time)
                    break;
            }
            upload_sample_to_shm(staged_sample);
            staged_sample->Release();
            staged_sample = nullptr;
            current_pos_sec = next_video_pts_sec;
        }

        pump_audio();

        if (std::chrono::duration<double>(now - last_progress_sent).count() >= 0.05)
            send_progress();
    }

    long compute_wait_usec() const {
        if (!loaded || paused || eof_video)
            return 15000;
        if (!staged_sample)
            return 0;
        double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - play_wall_anchor).count();
        double media_time = play_media_anchor + elapsed;
        double remaining = next_video_pts_sec - media_time;
        if (remaining <= 0.0005)
            return 0;
        long usec = (long)(remaining * 1000000.0);
        return std::clamp(usec, 500L, 4000L);
    }
};

int main(int argc, char **argv) {
    gsr_win32_utf8_argv utf8_argv_state;
    gsr_win32_get_utf8_argv(&argc, &argv, &utf8_argv_state);

    if (argc != 2) {
        fprintf(stderr, "usage: %s <af_unix_socket_path>\n", argv[0]);
        return 1;
    }

    WSADATA wd;
    WSAStartup(MAKEWORD(2, 2), &wd);

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool co_inited = SUCCEEDED(hr);
    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_FULL))) {
        if (co_inited) CoUninitialize();
        return 1;
    }

    SOCKET s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) {
        MFShutdown();
        if (co_inited) CoUninitialize();
        return 1;
    }

    SOCKADDR_UN addr{};
    addr.sun_family = AF_UNIX;
    if (strlen(argv[1]) >= sizeof(addr.sun_path)) {
        closesocket(s);
        MFShutdown();
        if (co_inited) CoUninitialize();
        return 1;
    }
    strcpy(addr.sun_path, argv[1]);

    if (connect(s, (struct sockaddr*)&addr, (int)sizeof(addr)) == SOCKET_ERROR) {
        closesocket(s);
        MFShutdown();
        if (co_inited) CoUninitialize();
        return 1;
    }

    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);

    timeBeginPeriod(1);

    VideoPlayerWin32 player;
    player.sock = s;

    std::string recv_buf;
    bool running = true;
    while (running) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(s, &rfds);
        struct timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = player.compute_wait_usec();
        int sr = select(0, &rfds, nullptr, nullptr, &tv);
        if (sr > 0 && FD_ISSET(s, &rfds)) {
            char tmp[1024];
            for (;;) {
                int n = recv(s, tmp, (int)sizeof(tmp), 0);
                if (n > 0) {
                    for (int i = 0; i < n; ++i)
                        if (tmp[i] != '\r')
                            recv_buf.push_back(tmp[i]);
                } else if (n == 0) {
                    running = false;
                    break;
                } else {
                    if (WSAGetLastError() != WSAEWOULDBLOCK)
                        running = false;
                    break;
                }
            }
            size_t nl = 0;
            while (running && (nl = recv_buf.find('\n')) != std::string::npos) {
                std::string line = recv_buf.substr(0, nl);
                recv_buf.erase(0, nl + 1);
                if (!player.handle_command(line))
                    running = false;
            }
        }

        if (running)
            player.tick_playback();
    }

    player.close_media();
    timeEndPeriod(1);
    closesocket(s);
    MFShutdown();
    if (co_inited) CoUninitialize();
    return 0;
}

#endif /* _WIN32 */
