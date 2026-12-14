#pragma once

#include <optional>
#include <stdint.h>
#include <string>
#include <vector>
#include <time.h>

namespace gsr {
    enum class RecordedVideoType {
        REPLAY,
        REGULAR,
        STREAM,
        EDIT
    };

    struct RecordedVideo {
        RecordedVideoType type = RecordedVideoType::REGULAR;
        time_t timestamp = 0;
        std::string filepath;
        std::optional<double> duration_seconds;
        std::string game_title;
        int64_t file_size = -1;
    };

    struct RecordedGame {
        std::string title;
        RecordedVideo newest_video;
        int num_videos = 0;
        int64_t total_file_size = 0;
    };

    enum class RecordedVideoSortOrder {
        NAME,
        SIZE,
        DATE_RECORDED
    };

    const char* recorded_video_type_to_string(RecordedVideoType type);
    std::string get_recorded_video_cache_name(const std::string &filepath);

    void add_recorded_video(RecordedVideoType type, const std::string &filepath, const std::string &game_title, const std::string &metadata_program_path);
    std::vector<RecordedVideo> get_existing_recorded_videos_newest_first();
    std::vector<RecordedGame> get_recorded_games(const std::vector<RecordedVideo> &videos);
    void sort_recorded_videos(std::vector<RecordedVideo> &videos, RecordedVideoSortOrder sort_order);
    void sort_recorded_games(std::vector<RecordedGame> &games, RecordedVideoSortOrder sort_order);
    size_t get_num_recorded_videos_added_this_session();
    std::vector<RecordedVideo> get_recorded_videos_added_this_session(size_t first_index);
    bool delete_recorded_video(const std::string &filepath);
}
