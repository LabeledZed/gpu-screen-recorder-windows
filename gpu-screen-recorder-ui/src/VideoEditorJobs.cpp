#include "../include/VideoEditorJobs.hpp"
#include "../include/Process.hpp"
#include "../include/Utils.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <errno.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include "../include/Win32Compat.hpp"
#include <stdio.h>
#include <utility>

namespace gsr {
    static std::string seconds_to_string(double seconds) {
        const long long milliseconds = std::llround(seconds * 1000.0);
        char str[64];
        snprintf(str, sizeof(str), "%lld.%03lld", milliseconds / 1000, milliseconds % 1000);
        return str;
    }

    static std::string sections_to_argument(const std::vector<VideoSection> &sections) {
        std::string argument;
        for(const VideoSection &section : sections) {
            if(!argument.empty())
                argument += ';';
            argument += seconds_to_string(section.start_seconds) + "-" + seconds_to_string(section.end_seconds);
        }
        return argument;
    }


    static const auto cancel_timeout = std::chrono::seconds(2);
    static const size_t max_running_jobs = 2;

    VideoEditorJobs::VideoEditorJobs(std::string editor_program_path) : editor_program_path(std::move(editor_program_path)) {
    }

    VideoEditorJobs::~VideoEditorJobs() {
        for(Job &job : jobs) {
            cancel_job(job);
        }

        const auto kill_deadline = std::chrono::steady_clock::now() + cancel_timeout;
        for(const Job &job : jobs) {
            if(job.is_queued())
                continue;

            const auto time_left = std::chrono::duration_cast<std::chrono::milliseconds>(kill_deadline - std::chrono::steady_clock::now());
            kill_process_after_timeout(job.pid, std::max(0, (int)time_left.count()));
            if(job.progress_pipe.fd >= 0) _close(job.progress_pipe.fd);
        }
    }

    static std::optional<double> get_output_duration_seconds(const RecordedVideo &input_video, const std::vector<VideoSection> &sections) {
        if(sections.empty())
            return input_video.duration_seconds;
        return get_sections_duration_seconds(sections);
    }

    static void parse_progress_line(std::string_view line, VideoEditorJobProgress &progress) {
        const char *end = line.data() + line.size();
        int percentage = 0;
        const std::from_chars_result percentage_result = std::from_chars(line.data(), end, percentage);
        if(percentage_result.ec != std::errc() || percentage_result.ptr == end || *percentage_result.ptr != ' ')
            return;

        int64_t output_size_bytes = 0;
        const std::from_chars_result size_result = std::from_chars(percentage_result.ptr + 1, end, output_size_bytes);
        if(size_result.ec != std::errc() || size_result.ptr != end)
            return;

        progress.percentage = std::clamp(percentage, 0, 100);
        progress.output_size_bytes = std::max<int64_t>(0, output_size_bytes);
    }

    void VideoEditorJobs::read_progress(ProgressPipe &progress_pipe) {
        char buffer[256];
        for(;;) {
            int avail = win32_pipe_bytes_available(progress_pipe.fd);
            if(avail <= 0)
                break;
            int to_read = std::min(avail, (int)sizeof(buffer));
            int bytes_read = _read(progress_pipe.fd, buffer, (unsigned int)to_read);
            if(bytes_read > 0) {
                for(int i = 0; i < bytes_read; ++i)
                    if(buffer[i] != '\r')
                        progress_pipe.buffer.push_back(buffer[i]);
            } else {
                break;
            }
        }

        const size_t last_newline = progress_pipe.buffer.rfind('\n');
        if(last_newline == std::string::npos)
            return;

        string_split_char(std::string_view(progress_pipe.buffer).substr(0, last_newline), '\n', [&progress_pipe](std::string_view line) {
            parse_progress_line(line, progress_pipe.progress);
            return true;
        });
        progress_pipe.buffer.erase(0, last_newline + 1);
    }

    static std::string audio_streams_to_argument(const std::vector<VideoEditorAudioStream> &streams) {
        std::string argument;
        for(const VideoEditorAudioStream &stream : streams) {
            char stream_argument[64];
            snprintf(stream_argument, sizeof(stream_argument), "%s%d:%.3f", argument.empty() ? "" : ",", stream.stream_index, stream.volume);
            argument += stream_argument;
        }
        return argument;
    }

    static std::string resolution_to_argument(mgl::vec2i resolution) {
        return std::to_string(resolution.x) + "x" + std::to_string(resolution.y);
    }

    static std::vector<VideoEditorGpu> parse_gpus(std::string_view output) {
        std::vector<VideoEditorGpu> gpus;
        string_split_char(output, '\n', [&gpus](std::string_view line) {
            const size_t separator = line.find('|');
            if(separator != std::string_view::npos)
                gpus.push_back({ std::string(line.substr(0, separator)), std::string(line.substr(separator + 1)) });
            return true;
        });
        return gpus;
    }

    const std::vector<VideoEditorGpu>& VideoEditorJobs::get_gpus() {
        if(gpus)
            return *gpus;

        const char *args[] = { editor_program_path.c_str(), "--list-gpus", nullptr };
        std::string output;
        if(exec_program_get_stdout(args, output) == 0)
            gpus = parse_gpus(output);
        else
            gpus.emplace();
        return *gpus;
    }

    void VideoEditorJobs::start(const RecordedVideo &input_video, const std::vector<VideoEditorOutput> &outputs, const VideoEditorOptions &options) {
        for(const VideoEditorOutput &output : outputs) {
            Job job;
            job.info = { next_job_id++, input_video.filepath, output.filepath, input_video.game_title, get_output_duration_seconds(input_video, output.sections), options };
            job.sections = output.sections;
            jobs.push_back(std::move(job));
        }

        ++active_jobs_change_counter;
        start_queued_jobs();
    }

    bool VideoEditorJobs::launch_job(Job &job) {
        const VideoEditorOptions &options = job.info.options;
        const std::optional<VideoEditorAudio> &audio = options.audio;
        const VideoEditorVideo &video = options.video;
        const std::string sections_argument = sections_to_argument(job.sections);
        const std::string audio_streams_argument = audio ? audio_streams_to_argument(audio->streams) : "";
        const std::string target_size_argument = video.target_size_mib ? format_decimal_number(*video.target_size_mib, 6) : "";
        const std::string resolution_argument = video.resolution ? resolution_to_argument(*video.resolution) : "";

        std::vector<const char*> args = { editor_program_path.c_str(), "--progress" };
        if(options.precise)
            args.push_back("--precise");
        if(audio)
            args.insert(args.end(), { "--audio-streams", audio_streams_argument.c_str() });
        if(audio && audio->merge)
            args.push_back("--merge-audio");
        if(options.audio_codec)
            args.insert(args.end(), { "--audio-codec", options.audio_codec->c_str() });
        if(video.codec)
            args.insert(args.end(), { "--video-codec", video.codec->c_str() });
        if(video.target_size_mib)
            args.insert(args.end(), { "--target-size", target_size_argument.c_str() });
        if(video.resolution)
            args.insert(args.end(), { "--resolution", resolution_argument.c_str() });
        if(video.tonemap)
            args.push_back("--tonemap");
        if(video.yuv420)
            args.push_back("--yuv420");
        if(options.device)
            args.insert(args.end(), { "--device", options.device->c_str() });
        if(!job.sections.empty())
            args.insert(args.end(), { "--sections", sections_argument.c_str() });
        args.insert(args.end(), { job.info.input_filepath.c_str(), job.info.output_filepath.c_str(), nullptr });

        int progress_fd = -1;
        const pid_t pid = exec_program(args.data(), &progress_fd);
        if(pid == -1)
            return false;


        job.pid = pid;
        job.progress_pipe.fd = progress_fd;
        return true;
    }

    void VideoEditorJobs::cancel_job(Job &job) {
        if(job.cancelled)
            return;

        if(!job.is_queued())
            kill_process_after_timeout(job.pid, 0);
        job.cancelled = true;
        job.cancel_time = std::chrono::steady_clock::now();
        ++active_jobs_change_counter;
    }

    void VideoEditorJobs::cancel(uint64_t id) {
        for(Job &job : jobs) {
            if(job.info.id == id)
                cancel_job(job);
        }
    }

    void VideoEditorJobs::cancel_all() {
        for(Job &job : jobs) {
            cancel_job(job);
        }
    }

    std::vector<VideoEditorJobInfo> VideoEditorJobs::get_active_jobs() const {
        std::vector<VideoEditorJobInfo> active_jobs;
        for(const Job &job : jobs) {
            if(!job.cancelled)
                active_jobs.push_back(job.info);
        }
        return active_jobs;
    }

    size_t VideoEditorJobs::get_num_active_jobs() const {
        return std::count_if(jobs.begin(), jobs.end(), [](const Job &job) {
            return !job.cancelled;
        });
    }

    bool VideoEditorJobs::is_rendering_to(const std::string &output_filepath) const {
        return std::any_of(jobs.begin(), jobs.end(), [&output_filepath](const Job &job) {
            return !job.cancelled && job.info.output_filepath == output_filepath;
        });
    }

    bool VideoEditorJobs::is_queued(uint64_t id) const {
        return std::any_of(jobs.begin(), jobs.end(), [id](const Job &job) {
            return job.info.id == id && job.is_queued();
        });
    }

    uint64_t VideoEditorJobs::get_active_jobs_change_counter() const {
        return active_jobs_change_counter;
    }

    VideoEditorJobProgress VideoEditorJobs::get_progress(uint64_t id) const {
        for(const Job &job : jobs) {
            if(job.info.id == id)
                return job.progress_pipe.progress;
        }
        return {};
    }

    void VideoEditorJobs::update() {
        poll_jobs();
        start_queued_jobs();
        run_callbacks();
    }

    void VideoEditorJobs::poll_jobs() {
        for(auto it = jobs.begin(); it != jobs.end();) {
            if(it->is_queued()) {
                it = it->cancelled ? jobs.erase(it) : it + 1;
                continue;
            }

            read_progress(it->progress_pipe);

            int exit_code = 1;
            if(!win32_process_try_wait(it->pid, &exit_code)) {
                if(it->cancelled && std::chrono::steady_clock::now() - it->cancel_time >= cancel_timeout)
                    kill_process_after_timeout(it->pid, 0);
                ++it;
                continue;
            }
            const bool success = (exit_code == 0);
            if(!it->cancelled || success) {
                finished_jobs.push_back({std::move(it->info.output_filepath), std::move(it->info.game_title), success});
                ++active_jobs_change_counter;
            }
            if(it->progress_pipe.fd >= 0) _close(it->progress_pipe.fd);
            it = jobs.erase(it);
        }
    }

    void VideoEditorJobs::start_queued_jobs() {
        size_t num_running_jobs = std::count_if(jobs.begin(), jobs.end(), [](const Job &job) {
            return !job.is_queued();
        });

        for(auto it = jobs.begin(); it != jobs.end() && num_running_jobs < max_running_jobs;) {
            if(!it->is_queued() || it->cancelled) {
                ++it;
                continue;
            }

            if(launch_job(*it)) {
                ++num_running_jobs;
                ++active_jobs_change_counter;
                ++it;
                continue;
            }

            finished_jobs.push_back({std::move(it->info.output_filepath), std::move(it->info.game_title), false});
            ++active_jobs_change_counter;
            it = jobs.erase(it);
        }
    }

    void VideoEditorJobs::run_callbacks() {
        const std::vector<VideoEditorFinishedJob> finished = std::exchange(finished_jobs, {});
        if(on_finished) {
            for(const VideoEditorFinishedJob &finished_job : finished) {
                on_finished(finished_job);
            }
        }
    }
}
