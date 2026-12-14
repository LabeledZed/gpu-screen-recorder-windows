#pragma once

#include "VideoSection.hpp"

#include <string>
#include <vector>

namespace gsr {
    struct VideoEditState {
        std::vector<VideoSection> sections;
        double position_seconds = 0.0;
        std::vector<bool> audio_tracks;
        std::vector<double> audio_track_volumes;
        bool merge_audio_tracks = false;
    };

    VideoEditState load_video_edit_state(const std::string &video_filepath);
    void save_video_edit_state(const std::string &video_filepath, const VideoEditState &state);
    void remove_video_edit_state(const std::string &video_filepath);
}
