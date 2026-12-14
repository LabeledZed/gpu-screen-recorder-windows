#include "../include/RecordedVideoList.hpp"

#include <algorithm>

namespace gsr {
    RecordedVideoList::RecordedVideoList() : num_session_videos_seen(get_num_recorded_videos_added_this_session()) {
        loading_task.start(get_existing_recorded_videos_newest_first);
    }

    bool RecordedVideoList::update() {
        bool changed = take_loaded_videos();
        if(loaded)
            changed |= take_videos_added_this_session();
        changed |= take_finished_video_deletions();

        if(changed)
            sort_recorded_videos(videos, sort_order);
        return changed;
    }

    void RecordedVideoList::delete_video(const std::string &filepath) {
        const auto it = std::find_if(videos.begin(), videos.end(), [&filepath](const RecordedVideo &video) {
            return video.filepath == filepath;
        });
        if(it == videos.end())
            return;

        RecordedVideo video = std::move(*it);
        videos.erase(it);

        BackgroundTask<VideoDeletionResult> &deletion_task = deletion_tasks.emplace_back();
        deletion_task.start([video = std::move(video)]() {
            const bool deleted = delete_recorded_video(video.filepath);
            return VideoDeletionResult{video, deleted};
        });
    }

    void RecordedVideoList::set_sort_order(RecordedVideoSortOrder new_sort_order) {
        sort_order = new_sort_order;
        sort_recorded_videos(videos, sort_order);
    }

    const std::vector<RecordedVideo>& RecordedVideoList::get_videos() const {
        return videos;
    }

    bool RecordedVideoList::is_loaded() const {
        return loaded;
    }

    bool RecordedVideoList::take_loaded_videos() {
        std::optional<std::vector<RecordedVideo>> loaded_videos = loading_task.take_result();
        if(!loaded_videos)
            return false;

        videos = std::move(*loaded_videos);
        loaded = true;
        return true;
    }

    bool RecordedVideoList::take_videos_added_this_session() {
        std::vector<RecordedVideo> added_videos = get_recorded_videos_added_this_session(num_session_videos_seen);
        num_session_videos_seen += added_videos.size();
        for(RecordedVideo &video : added_videos) {
            add_video(std::move(video));
        }
        return !added_videos.empty();
    }

    bool RecordedVideoList::take_finished_video_deletions() {
        bool changed = false;
        for(auto it = deletion_tasks.begin(); it != deletion_tasks.end();) {
            std::optional<VideoDeletionResult> result = it->take_result();
            if(!result) {
                ++it;
                continue;
            }

            if(!result->deleted) {
                if(on_delete_failed)
                    on_delete_failed(result->video);
                add_video(std::move(result->video));
                changed = true;
            }
            it = deletion_tasks.erase(it);
        }
        return changed;
    }

    void RecordedVideoList::add_video(RecordedVideo video) {
        remove_video(video.filepath);
        videos.push_back(std::move(video));
    }

    void RecordedVideoList::remove_video(const std::string &filepath) {
        videos.erase(std::remove_if(videos.begin(), videos.end(), [&filepath](const RecordedVideo &video) {
            return video.filepath == filepath;
        }), videos.end());
    }
}
