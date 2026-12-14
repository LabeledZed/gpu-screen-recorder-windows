#pragma once

#include "VideoSection.hpp"
#include "RecordedVideos.hpp"

#include <mglpp/system/vec.hpp>

#include <chrono>
#include <functional>
#include <optional>
#include <stdint.h>
#include <string>
#include <vector>
#include <sys/types.h>

namespace gsr {
    struct VideoEditorAudioStream {
        int stream_index = -1;
        double volume = 1.0;
    };

    struct VideoEditorAudio {
        std::vector<VideoEditorAudioStream> streams;
        bool merge = false;
    };

    struct VideoEditorVideo {
        std::optional<std::string> codec;
        std::optional<double> target_size_mib;
        std::optional<mgl::vec2i> resolution;
        bool tonemap = false;
        bool yuv420 = false;
    };

    struct VideoEditorGpu {
        std::string id;
        std::string name;
    };

    struct VideoEditorOptions {
        bool precise = true;
        std::optional<std::string> device;
        std::optional<VideoEditorAudio> audio;
        std::optional<std::string> audio_codec;
        VideoEditorVideo video;
    };

    struct VideoEditorOutput {
        std::string filepath;
        std::vector<VideoSection> sections;
    };

    struct VideoEditorJobInfo {
        uint64_t id = 0;
        std::string input_filepath;
        std::string output_filepath;
        std::string game_title;
        std::optional<double> duration_seconds;
        VideoEditorOptions options;
    };

    struct VideoEditorJobProgress {
        int percentage = 0;
        int64_t output_size_bytes = 0;
    };

    struct VideoEditorFinishedJob {
        std::string output_filepath;
        std::string game_title;
        bool success = false;
    };

    class VideoEditorJobs {
    public:
        explicit VideoEditorJobs(std::string editor_program_path);
        VideoEditorJobs(const VideoEditorJobs&) = delete;
        VideoEditorJobs& operator=(const VideoEditorJobs&) = delete;
        ~VideoEditorJobs();

        const std::vector<VideoEditorGpu>& get_gpus();
        void start(const RecordedVideo &input_video, const std::vector<VideoEditorOutput> &outputs, const VideoEditorOptions &options);
        void update();
        void cancel(uint64_t id);
        void cancel_all();

        std::vector<VideoEditorJobInfo> get_active_jobs() const;
        size_t get_num_active_jobs() const;
        bool is_rendering_to(const std::string &output_filepath) const;
        bool is_queued(uint64_t id) const;
        uint64_t get_active_jobs_change_counter() const;
        VideoEditorJobProgress get_progress(uint64_t id) const;

        std::function<void(const VideoEditorFinishedJob &finished_job)> on_finished;
    private:
        struct ProgressPipe {
            int fd = -1;
            std::string buffer;
            VideoEditorJobProgress progress;
        };

        struct Job {
            bool is_queued() const { return pid == -1; }

            VideoEditorJobInfo info;
            std::vector<VideoSection> sections;
            pid_t pid = -1;
            ProgressPipe progress_pipe;
            std::chrono::steady_clock::time_point cancel_time;
            bool cancelled = false;
        };

        static void read_progress(ProgressPipe &progress_pipe);
        bool launch_job(Job &job);
        void cancel_job(Job &job);
        void poll_jobs();
        void start_queued_jobs();
        void run_callbacks();
    private:
        std::string editor_program_path;
        std::optional<std::vector<VideoEditorGpu>> gpus;
        std::vector<Job> jobs;
        uint64_t next_job_id = 1;
        uint64_t active_jobs_change_counter = 0;
        std::vector<VideoEditorFinishedJob> finished_jobs;
    };
}
