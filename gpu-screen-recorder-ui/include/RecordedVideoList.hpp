#pragma once

#include "RecordedVideos.hpp"
#include "BackgroundTask.hpp"

#include <functional>
#include <string>
#include <vector>

namespace gsr {
    class RecordedVideoList {
    public:
        RecordedVideoList();
        RecordedVideoList(const RecordedVideoList&) = delete;
        RecordedVideoList& operator=(const RecordedVideoList&) = delete;

        bool update();
        void delete_video(const std::string &filepath);
        void set_sort_order(RecordedVideoSortOrder new_sort_order);

        const std::vector<RecordedVideo>& get_videos() const;
        bool is_loaded() const;

        std::function<void(const RecordedVideo &video)> on_delete_failed;
    private:
        struct VideoDeletionResult {
            RecordedVideo video;
            bool deleted = false;
        };

        bool take_loaded_videos();
        bool take_videos_added_this_session();
        bool take_finished_video_deletions();
        void add_video(RecordedVideo video);
        void remove_video(const std::string &filepath);
    private:
        std::vector<RecordedVideo> videos;
        RecordedVideoSortOrder sort_order = RecordedVideoSortOrder::DATE_RECORDED;
        bool loaded = false;
        BackgroundTask<std::vector<RecordedVideo>> loading_task;
        std::vector<BackgroundTask<VideoDeletionResult>> deletion_tasks;
        size_t num_session_videos_seen = 0;
    };
}
