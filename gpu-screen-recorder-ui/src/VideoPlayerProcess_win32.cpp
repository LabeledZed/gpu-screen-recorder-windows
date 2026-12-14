#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <afunix.h>
#include <windows.h>

#include "../include/VideoPlayerProcess.hpp"
#include "../include/Process.hpp"
#include "../include/Utils.hpp"
#include "../include/gui/Utils.hpp"
#include "../include/Win32Compat.hpp"

extern "C" {
#include <mgl/mgl.h>
}

#include <algorithm>
#include <atomic>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif
#ifndef GL_TEXTURE_SWIZZLE_A
#define GL_TEXTURE_SWIZZLE_A 0x8E45
#endif
#ifndef GL_ONE
#define GL_ONE 1
#endif

namespace gsr {

struct Win32VideoShmHeader {
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    volatile LONG frame_seq;
    volatile LONG active_slot;
    uint32_t reserved[3];
};

static const auto response_timeout = std::chrono::seconds(5);
static const auto play_response_timeout = std::chrono::seconds(30);
static const size_t max_play_ranges = 256;
static const int process_exit_timeout_ms = 1000;

static void ensure_wsa_vp() {
    static bool inited = false;
    if(!inited) {
        WSADATA wd;
        WSAStartup(MAKEWORD(2, 2), &wd);
        inited = true;
    }
}

static void sock_nonblock(SOCKET s) {
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
}

static bool parse_audio_track(const std::string &str, PlayerAudioTrack &track) {
    const size_t space = str.find(' ');
    if(space == std::string::npos || sscanf(str.c_str(), "%d", &track.stream_index) != 1)
        return false;
    track.name = str.substr(space + 1);
    return true;
}

static bool parse_audio_tracks_response(const std::string &response, std::vector<PlayerAudioTrack> &tracks) {
    int num_tracks = 0;
    if(sscanf(response.c_str(), "ok %d", &num_tracks) != 1 || num_tracks < 0)
        return false;
    size_t separator = response.find('\t');
    while(separator != std::string::npos && (int)tracks.size() < num_tracks) {
        const size_t next_separator = response.find('\t', separator + 1);
        const size_t track_length = next_separator == std::string::npos ? std::string::npos : next_separator - separator - 1;
        PlayerAudioTrack track;
        if(!parse_audio_track(response.substr(separator + 1, track_length), track))
            return false;
        tracks.push_back(std::move(track));
        separator = next_separator;
    }
    return true;
}

VideoPlayerProcess::VideoPlayerProcess(VideoPlayerContext context) : context(std::move(context)) {}

VideoPlayerProcess::~VideoPlayerProcess() {
    release_video_texture();
    terminate_process(false);
}

bool VideoPlayerProcess::start(std::string &error) {
    ensure_wsa_vp();
    terminate_process(false);

    static std::atomic<int> sock_counter{1};
    WCHAR wtmp[MAX_PATH];
    DWORD wlen = GetTempPathW(MAX_PATH, wtmp);
    if(wlen == 0 || wlen >= MAX_PATH)
        wcscpy(wtmp, L"C:\\Windows\\Temp\\");
    WCHAR wshort[MAX_PATH];
    DWORD slen = GetShortPathNameW(wtmp, wshort, MAX_PATH);
    std::string tmp_dir = win32_wide_to_utf8((slen > 0 && slen < MAX_PATH) ? wshort : wtmp);
    std::string spath = tmp_dir + "gsr-vp-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(sock_counter.fetch_add(1)) + ".sock";
    DeleteFileW(win32_utf8_to_wide(spath).c_str());

    SOCKET srv = socket(AF_UNIX, SOCK_STREAM, 0);
    if(srv == INVALID_SOCKET) {
        error = "failed to create AF_UNIX socket";
        return false;
    }

    SOCKADDR_UN addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if(spath.size() >= sizeof(addr.sun_path)) {
        closesocket(srv);
        error = "socket path too long";
        return false;
    }
    memcpy(addr.sun_path, spath.c_str(), spath.size() + 1);

    if(bind(srv, (struct sockaddr*)&addr, (int)sizeof(addr)) == SOCKET_ERROR || listen(srv, 1) == SOCKET_ERROR) {
        closesocket(srv);
        DeleteFileW(win32_utf8_to_wide(spath).c_str());
        error = "failed to bind/listen on AF_UNIX socket";
        return false;
    }

    const char *args[] = { context.program_path.c_str(), spath.c_str(), nullptr };
    connection.process_id = exec_program(args, nullptr, true);
    if(connection.process_id == -1) {
        closesocket(srv);
        DeleteFileW(win32_utf8_to_wide(spath).c_str());
        error = "failed to launch " + context.program_path;
        return false;
    }

    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(srv, &rfds);
    struct timeval tv = { 4, 0 };
    if(select(0, &rfds, nullptr, nullptr, &tv) <= 0) {
        closesocket(srv);
        DeleteFileW(win32_utf8_to_wide(spath).c_str());
        terminate_process(true);
        error = "video player did not connect in time";
        return false;
    }

    SOCKET client = accept(srv, nullptr, nullptr);
    closesocket(srv);
    DeleteFileW(win32_utf8_to_wide(spath).c_str());
    if(client == INVALID_SOCKET) {
        terminate_process(true);
        error = "failed to accept video player connection";
        return false;
    }

    sock_nonblock(client);
    connection.win_socket = (uintptr_t)client;
    connection.socket_fd = 1;
    connection.sock_path = spath;
    connection.last_response_time = std::chrono::steady_clock::now();
    return true;
}

void VideoPlayerProcess::play(const std::string &filepath, double start_position_seconds) {
    if(filepath.find('\n') != std::string::npos) {
        report_error("invalid file path");
        return;
    }
    char start_position[64];
    snprintf(start_position, sizeof(start_position), "%.6f", std::max(0.0, start_position_seconds));
    playing = false;
    playback_progress.position_seconds = std::max(0.0, start_position_seconds);
    send_request(RequestType::PLAY, std::string("play ") + start_position + " " + filepath);
}

void VideoPlayerProcess::set_paused(bool paused) {
    playback_progress.paused = paused;
    send_request(RequestType::SET_PAUSED, paused ? "set_paused true" : "set_paused false");
}

void VideoPlayerProcess::set_volume(double volume) {
    char command[64];
    snprintf(command, sizeof(command), "set_volume %.3f", std::clamp(volume, 0.0, 1.0));
    send_request(RequestType::OTHER, command);
}

static std::string ranges_to_argument(const std::vector<VideoSection> &ranges) {
    std::string argument;
    const size_t num_ranges = std::min(ranges.size(), max_play_ranges);
    for(size_t i = 0; i < num_ranges; ++i) {
        char range[64];
        snprintf(range, sizeof(range), "%c%.3f-%.3f", i == 0 ? ' ' : ';', ranges[i].start_seconds, ranges[i].end_seconds);
        argument += range;
    }
    return argument;
}

void VideoPlayerProcess::set_play_ranges(const std::vector<VideoSection> &ranges) {
    send_request(RequestType::OTHER, "set_play_ranges" + ranges_to_argument(ranges));
}

void VideoPlayerProcess::request_sections_size(const std::vector<VideoSection> &sections) {
    send_request(RequestType::GET_SECTIONS_SIZE, "get_sections_size" + ranges_to_argument(sections));
}

void VideoPlayerProcess::request_audio_tracks() {
    send_request(RequestType::GET_AUDIO_TRACKS, "get_audio_tracks");
}

void VideoPlayerProcess::set_audio_tracks(const std::vector<bool> &enabled) {
    std::string command = "set_audio_tracks ";
    for(size_t i = 0; i < enabled.size(); ++i) {
        if(i > 0) command += ',';
        command += enabled[i] ? '1' : '0';
    }
    send_request(RequestType::OTHER, command);
}

void VideoPlayerProcess::set_audio_track_volumes(const std::vector<double> &volumes) {
    std::string command = "set_audio_track_volumes ";
    for(size_t i = 0; i < volumes.size(); ++i) {
        char volume[32];
        snprintf(volume, sizeof(volume), "%s%.3f", i == 0 ? "" : ",", std::clamp(volumes[i], 0.0, 1.0));
        command += volume;
    }
    send_request(RequestType::OTHER, command);
}

void VideoPlayerProcess::seek(double position_seconds, SeekMode mode, SeekType type) {
    position_seconds = std::clamp(position_seconds, 0.0, playback_progress.duration_seconds);
    char command[64];
    snprintf(command, sizeof(command), "%s %.6f %s", mode == SeekMode::FAST ? "seek_fast" : "seek", position_seconds,
             type == SeekType::IN_PROGRESS ? "in_progress" : "end");
    playback_progress.position_seconds = position_seconds;
    send_request(RequestType::SEEK, command);
}

void VideoPlayerProcess::seek_relative(double seconds, SeekMode mode) {
    char command[64];
    snprintf(command, sizeof(command), "%s %.6f", mode == SeekMode::FAST ? "seek_relative_keyframe" : "seek_relative", seconds);
    send_request(RequestType::OTHER, command);
}

void VideoPlayerProcess::step_frames(int num_frames) {
    playback_progress.paused = true;
    send_request(RequestType::OTHER, "step_frames " + std::to_string(num_frames));
}

void VideoPlayerProcess::stop() {
    playing = false;
    send_request(RequestType::OTHER, "stop");
}

void VideoPlayerProcess::process_events() {
    if(connection.socket_fd == -1)
        return;

    const bool connected = flush_send_buffer() && read_available_data();
    std::string line;
    while(connection.socket_fd != -1 && pop_line(line))
        handle_line(line);

    /* Upload latest decoded RGBA video frame from double-buffered shared memory if changed */
    if(connection.shm_view && video_texture_id && connection.shm_width > 0 && connection.shm_height > 0) {
        const auto *hdr = reinterpret_cast<const Win32VideoShmHeader*>(connection.shm_view);
        uint32_t seq = (uint32_t)__atomic_load_n(&hdr->frame_seq, __ATOMIC_ACQUIRE);
        if(seq != connection.last_frame_seq) {
            const size_t frame_bytes = (size_t)connection.shm_width * (size_t)connection.shm_height * 4;
            mgl_context *mgl = mgl_get_context();
            mgl->gl.glBindTexture(GL_TEXTURE_2D, video_texture_id);
            for(int attempt = 0; attempt < 2; ++attempt) {
                const uint32_t seq_before = (uint32_t)__atomic_load_n(&hdr->frame_seq, __ATOMIC_ACQUIRE);
                const uint32_t slot = (uint32_t)__atomic_load_n(&hdr->active_slot, __ATOMIC_ACQUIRE) & 1u;
                const uint8_t *pixels = reinterpret_cast<const uint8_t*>(connection.shm_view) + sizeof(Win32VideoShmHeader) + (size_t)slot * frame_bytes;
                mgl->gl.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, connection.shm_width, connection.shm_height, GL_BGRA, GL_UNSIGNED_BYTE, pixels);
                const uint32_t seq_after = (uint32_t)__atomic_load_n(&hdr->frame_seq, __ATOMIC_ACQUIRE);
                seq = seq_after;
                if(seq_after == seq_before || (uint32_t)(seq_after - seq_before) == 1u)
                    break;
            }
            mgl->gl.glBindTexture(GL_TEXTURE_2D, 0);
            connection.last_frame_seq = seq;
            request_redraw();
        }
    }

    if(connection.socket_fd == -1)
        return;

    if(!connected) {
        terminate_process(false);
        report_error("the video player stopped unexpectedly");
    } else if(has_stalled_request()) {
        terminate_process(true);
        report_error("the video player stopped responding");
    }
}

bool VideoPlayerProcess::is_running() const { return connection.socket_fd != -1; }
bool VideoPlayerProcess::is_playing() const { return playing; }
bool VideoPlayerProcess::is_seeking() const { return has_pending_request(RequestType::SEEK); }
mgl::Texture* VideoPlayerProcess::get_video_texture() { return video_texture_id ? &video_texture : nullptr; }
PlaybackProgress VideoPlayerProcess::get_playback_progress() const { return playback_progress; }

void VideoPlayerProcess::send_request(RequestType type, const std::string &command) {
    if(connection.socket_fd == -1) return;
    connection.send_buffer += command;
    connection.send_buffer += '\n';
    connection.pending_requests.push_back({ type, std::chrono::steady_clock::now() });
    if(!flush_send_buffer()) {
        terminate_process(false);
        report_error("the video player stopped unexpectedly");
    }
}

bool VideoPlayerProcess::flush_send_buffer() {
    SOCKET s = (SOCKET)connection.win_socket;
    while(!connection.send_buffer.empty()) {
        int sent = send(s, connection.send_buffer.data(), (int)connection.send_buffer.size(), 0);
        if(sent < 0) {
            int err = WSAGetLastError();
            return err == WSAEWOULDBLOCK;
        }
        connection.send_buffer.erase(0, (size_t)sent);
    }
    return true;
}

bool VideoPlayerProcess::read_available_data() {
    SOCKET s = (SOCKET)connection.win_socket;
    for(;;) {
        char buf[512];
        int n = recv(s, buf, (int)sizeof(buf), 0);
        if(n > 0) {
            for(int i = 0; i < n; ++i)
                if(buf[i] != '\r')
                    connection.receive_buffer.push_back(buf[i]);
            continue;
        }
        if(n == 0) return false;
        int err = WSAGetLastError();
        return err == WSAEWOULDBLOCK;
    }
}

bool VideoPlayerProcess::pop_line(std::string &line) {
    size_t nl = connection.receive_buffer.find('\n');
    if(nl == std::string::npos) return false;
    line = connection.receive_buffer.substr(0, nl);
    connection.receive_buffer.erase(0, nl + 1);
    return true;
}

void VideoPlayerProcess::handle_line(const std::string &line) {
    if(starts_with(line, "event ")) {
        handle_event(line);
        return;
    }
    if(connection.pending_requests.empty()) return;
    RequestType type = connection.pending_requests.front().type;
    connection.pending_requests.pop_front();
    connection.last_response_time = std::chrono::steady_clock::now();
    handle_response(type, line);
}

void VideoPlayerProcess::handle_event(const std::string &line) {
    double pos = 0.0, dur = 0.0;
    char state[32] = "";
    if(sscanf(line.c_str(), "event progress %lf %lf %31s", &pos, &dur, state) == 3) {
        if(!has_pending_request(RequestType::SEEK))
            playback_progress.position_seconds = pos;
        playback_progress.duration_seconds = dur;
        if(!has_pending_request(RequestType::SET_PAUSED))
            playback_progress.paused = (strcmp(state, "paused") == 0);
    } else if(starts_with(line, "event error ")) {
        report_error(line.substr(12));
    }
}

void VideoPlayerProcess::handle_response(RequestType type, const std::string &response) {
    if(starts_with(response, "error ")) {
        report_request_error(type, response.substr(6));
        return;
    }
    switch(type) {
        case RequestType::PLAY:
            handle_play_response(response, -1);
            break;
        case RequestType::GET_AUDIO_TRACKS:
            handle_audio_tracks_response(response);
            break;
        case RequestType::GET_SECTIONS_SIZE:
            handle_sections_size_response(response);
            break;
        default:
            break;
    }
}

void VideoPlayerProcess::handle_play_response(const std::string &response, int) {
    int w = 0, h = 0;
    char shm_name[128] = "";
    double dur = 0.0;
    if(sscanf(response.c_str(), "ok %d %d %127s %lf", &w, &h, shm_name, &dur) != 4 || w <= 0 || h <= 0) {
        report_error("invalid play response from video player");
        return;
    }

    release_video_texture();
    HANDLE hmap = OpenFileMappingA(FILE_MAP_READ, FALSE, shm_name);
    if(!hmap) {
        report_error("failed to open video player shared memory");
        return;
    }
    size_t sz = sizeof(Win32VideoShmHeader) + (size_t)w * (size_t)h * 4 * 2;
    void *view = MapViewOfFile(hmap, FILE_MAP_READ, 0, 0, sz);
    if(!view) {
        CloseHandle(hmap);
        report_error("failed to map video player shared memory");
        return;
    }

    connection.shm_handle = hmap;
    connection.shm_view = view;
    connection.shm_size = sz;
    connection.shm_width = w;
    connection.shm_height = h;
    connection.last_frame_seq = 0;

    mgl_context *mgl = mgl_get_context();
    mgl->gl.glGenTextures(1, &video_texture_id);
    mgl->gl.glBindTexture(GL_TEXTURE_2D, video_texture_id);
    mgl->gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    mgl->gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    mgl->gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    mgl->gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    mgl->gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ONE);
    mgl->gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
    mgl->gl.glBindTexture(GL_TEXTURE_2D, 0);

    video_texture = mgl::Texture(video_texture_id, MGL_TEXTURE_FORMAT_RGBA);
    if(video_texture.internal_texture()) {
        video_texture.internal_texture()->width = w;
        video_texture.internal_texture()->height = h;
    }

    playback_progress.duration_seconds = dur;
    playing = true;
    if(on_play_started)
        on_play_started();
}

void VideoPlayerProcess::handle_audio_tracks_response(const std::string &response) {
    std::vector<PlayerAudioTrack> tracks;
    if(parse_audio_tracks_response(response, tracks) && on_audio_tracks_received)
        on_audio_tracks_received(std::move(tracks));
}

void VideoPlayerProcess::handle_sections_size_response(const std::string &response) {
    int64_t bytes = 0;
    if(sscanf(response.c_str(), "ok %" SCNd64, &bytes) == 1 && on_sections_size_received)
        on_sections_size_received(bytes);
}

bool VideoPlayerProcess::has_pending_request(RequestType type) const {
    for(const auto &r : connection.pending_requests)
        if(r.type == type) return true;
    return false;
}

bool VideoPlayerProcess::has_stalled_request() const {
    if(connection.pending_requests.empty()) return false;
    const auto &front = connection.pending_requests.front();
    const auto timeout = (front.type == RequestType::PLAY) ? play_response_timeout : response_timeout;
    return std::chrono::steady_clock::now() - front.sent_time > timeout;
}

int VideoPlayerProcess::pop_received_fd() { return -1; }

void VideoPlayerProcess::report_error(const std::string &error) {
    playing = false;
    if(on_error) on_error(error);
}

void VideoPlayerProcess::report_request_error(RequestType type, const std::string &error) {
    if(type == RequestType::PLAY)
        report_error(error);
}

void VideoPlayerProcess::terminate_process(bool kill_immediately) {
    if((SOCKET)connection.win_socket != INVALID_SOCKET) {
        if(!kill_immediately) {
            const char *quit_cmd = "quit\n";
            send((SOCKET)connection.win_socket, quit_cmd, 5, 0);
        }
        closesocket((SOCKET)connection.win_socket);
        connection.win_socket = (uintptr_t)INVALID_SOCKET;
    }
    connection.socket_fd = -1;
    connection.send_buffer.clear();
    connection.receive_buffer.clear();
    connection.pending_requests.clear();
    playing = false;

    if(connection.process_id != -1) {
        kill_process_after_timeout(connection.process_id, kill_immediately ? 0 : process_exit_timeout_ms);
        connection.process_id = -1;
    }
    if(!connection.sock_path.empty()) {
        DeleteFileW(win32_utf8_to_wide(connection.sock_path).c_str());
        connection.sock_path.clear();
    }
}

bool VideoPlayerProcess::import_video_texture(const VideoDmabuf&) { return false; }

void VideoPlayerProcess::release_video_texture() {
    if(connection.shm_view) {
        UnmapViewOfFile(connection.shm_view);
        connection.shm_view = nullptr;
    }
    if(connection.shm_handle) {
        CloseHandle((HANDLE)connection.shm_handle);
        connection.shm_handle = nullptr;
    }
    connection.shm_size = 0;
    connection.shm_width = 0;
    connection.shm_height = 0;
    connection.last_frame_seq = 0;

    video_texture = mgl::Texture();
    if(video_texture_id) {
        mgl_context *mgl = mgl_get_context();
        if(mgl && mgl->gl.glDeleteTextures)
            mgl->gl.glDeleteTextures(1, &video_texture_id);
        video_texture_id = 0;
    }
}

} // namespace gsr

#endif /* _WIN32 */
