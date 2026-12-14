#include "../include/VideoEditState.hpp"
#include "../include/RecordedVideos.hpp"
#include "../include/Utils.hpp"
#include "../external/picojson.h"

#include <algorithm>
#include <cmath>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../include/Win32Compat.hpp"

namespace gsr {
    static std::string get_video_edit_states_dir() {
        return get_state_dir() + "/edited";
    }

    static std::string get_video_edit_state_filepath(const std::string &video_filepath) {
        return get_video_edit_states_dir() + "/" + get_recorded_video_cache_name(video_filepath) + ".json";
    }

    static bool json_to_seconds(const picojson::value &json, double &seconds) {
        if(!json.is<double>())
            return false;

        seconds = json.get<double>();
        return std::isfinite(seconds) && seconds >= 0.0;
    }

    static bool json_to_section(const picojson::value &json, VideoSection &section) {
        return json.is<picojson::object>()
            && json_to_seconds(json.get("start"), section.start_seconds)
            && json_to_seconds(json.get("end"), section.end_seconds)
            && section.end_seconds > section.start_seconds;
    }

    static bool json_to_sections(const picojson::value &json, std::vector<VideoSection> &sections) {
        if(!json.is<picojson::array>())
            return false;

        double previous_end_seconds = 0.0;
        for(const picojson::value &section_json : json.get<picojson::array>()) {
            VideoSection section;
            if(!json_to_section(section_json, section) || section.start_seconds < previous_end_seconds)
                return false;

            previous_end_seconds = section.end_seconds;
            sections.push_back(section);
        }
        return true;
    }

    static std::vector<bool> json_to_audio_tracks(const picojson::value &json) {
        std::vector<bool> audio_tracks;
        if(!json.is<picojson::array>())
            return audio_tracks;

        for(const picojson::value &enabled : json.get<picojson::array>()) {
            audio_tracks.push_back(!enabled.is<bool>() || enabled.get<bool>());
        }
        return audio_tracks;
    }

    static std::vector<double> json_to_audio_track_volumes(const picojson::value &json) {
        std::vector<double> volumes;
        if(!json.is<picojson::array>())
            return volumes;

        for(const picojson::value &volume : json.get<picojson::array>()) {
            const bool valid = volume.is<double>() && std::isfinite(volume.get<double>());
            volumes.push_back(valid ? std::clamp(volume.get<double>(), 0.0, 1.0) : 1.0);
        }
        return volumes;
    }

    static picojson::value section_to_json(const VideoSection &section) {
        picojson::object section_json;
        section_json["start"] = picojson::value(section.start_seconds);
        section_json["end"] = picojson::value(section.end_seconds);
        return picojson::value(std::move(section_json));
    }

    VideoEditState load_video_edit_state(const std::string &video_filepath) {
        VideoEditState state;
        std::string content;
        if(!file_get_content(get_video_edit_state_filepath(video_filepath).c_str(), content))
            return state;

        picojson::value json;
        if(!picojson::parse(json, content).empty() || !json.is<picojson::object>())
            return state;

        if(!json_to_sections(json.get("sections"), state.sections))
            state.sections.clear();

        if(!json_to_seconds(json.get("position"), state.position_seconds))
            state.position_seconds = 0.0;
        state.audio_tracks = json_to_audio_tracks(json.get("audio_tracks"));
        state.audio_track_volumes = json_to_audio_track_volumes(json.get("audio_track_volumes"));
        const picojson::value &merge_audio_tracks = json.get("merge_audio_tracks");
        state.merge_audio_tracks = merge_audio_tracks.is<bool>() && merge_audio_tracks.get<bool>();
        return state;
    }

    void save_video_edit_state(const std::string &video_filepath, const VideoEditState &state) {
        std::string states_dir = get_video_edit_states_dir();
        if(create_directory_recursive(states_dir.data()) != 0) {
            fprintf(stderr, "gsr-ui error: failed to create directory %s, error: %s\n", states_dir.c_str(), strerror(errno));
            return;
        }

        picojson::array sections_json;
        sections_json.reserve(state.sections.size());
        for(const VideoSection &section : state.sections) {
            sections_json.push_back(section_to_json(section));
        }

        picojson::object root_json;
        root_json["sections"] = picojson::value(std::move(sections_json));
        root_json["position"] = picojson::value(state.position_seconds);

        picojson::array audio_tracks_json;
        for(bool enabled : state.audio_tracks) {
            audio_tracks_json.push_back(picojson::value(enabled));
        }
        root_json["audio_tracks"] = picojson::value(std::move(audio_tracks_json));

        picojson::array audio_track_volumes_json;
        for(double volume : state.audio_track_volumes) {
            audio_track_volumes_json.push_back(picojson::value(volume));
        }
        root_json["audio_track_volumes"] = picojson::value(std::move(audio_track_volumes_json));
        root_json["merge_audio_tracks"] = picojson::value(state.merge_audio_tracks);

        const std::string state_filepath = get_video_edit_state_filepath(video_filepath);
        if(!file_overwrite(state_filepath.c_str(), picojson::value(std::move(root_json)).serialize(true)))
            fprintf(stderr, "gsr-ui error: failed to write %s\n", state_filepath.c_str());
    }

    void remove_video_edit_state(const std::string &video_filepath) {
        DeleteFileW(win32_utf8_to_wide(get_video_edit_state_filepath(video_filepath)).c_str());
    }
}
