#include "../include/RecordedVideos.hpp"
#include "../include/VideoMetadata.hpp"
#include "../include/VideoEditState.hpp"
#include "../include/VideoThumbnails.hpp"
#include "../include/Sha256.hpp"
#include "../include/Utils.hpp"
#include "../external/picojson.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <errno.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../include/Win32Compat.hpp"
#include <mutex>
#include <stdio.h>
#include <string.h>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace gsr {
    static std::mutex recorded_videos_file_mutex;
    static std::mutex added_recorded_videos_mutex;
    static std::vector<RecordedVideo> added_recorded_videos;

    static std::string get_recorded_videos_filepath() {
        return get_state_dir() + "/recorded_videos.json";
    }


    static std::string_view filepath_get_filename_view(std::string_view filepath) {
        const size_t last_slash_index = filepath.find_last_of("/\\");
        return last_slash_index == std::string_view::npos ? filepath : filepath.substr(last_slash_index + 1);
    }

    std::string get_recorded_video_cache_name(const std::string &filepath) {
        return sha256_hex(filepath_get_filename(filepath.c_str()));
    }

    const char* recorded_video_type_to_string(RecordedVideoType type) {
        switch(type) {
            case RecordedVideoType::REPLAY:  return "replay";
            case RecordedVideoType::REGULAR: return "regular";
            case RecordedVideoType::STREAM:  return "stream";
            case RecordedVideoType::EDIT:    return "edit";
        }
        return "regular";
    }

    static bool parse_recorded_video_type(std::string_view str, RecordedVideoType &type) {
        for(RecordedVideoType candidate : {RecordedVideoType::REPLAY, RecordedVideoType::REGULAR, RecordedVideoType::STREAM, RecordedVideoType::EDIT}) {
            if(str == recorded_video_type_to_string(candidate)) {
                type = candidate;
                return true;
            }
        }
        return false;
    }

    static std::string recorded_video_to_json_line(const RecordedVideo &video) {
        picojson::object json;
        json["type"] = picojson::value(recorded_video_type_to_string(video.type));
        json["timestamp"] = picojson::value((double)video.timestamp);
        json["filepath"] = picojson::value(video.filepath);
        if(video.duration_seconds)
            json["duration"] = picojson::value(*video.duration_seconds);
        if(!video.game_title.empty())
            json["game_title"] = picojson::value(video.game_title);
        return picojson::value(std::move(json)).serialize() + "\n";
    }

    static bool json_to_non_negative_number(const picojson::value &json, double &number) {
        if(!json.is<double>() || !std::isfinite(json.get<double>()) || json.get<double>() < 0.0)
            return false;

        number = json.get<double>();
        return true;
    }

    static bool parse_recorded_video_line(std::string_view line, RecordedVideo &video) {
        picojson::value json;
        std::string error;
        picojson::parse(json, line.data(), line.data() + line.size(), &error);
        if(!error.empty() || !json.is<picojson::object>())
            return false;

        const picojson::value &type = json.get("type");
        const picojson::value &filepath = json.get("filepath");
        double timestamp = 0.0;
        if(!type.is<std::string>() || !parse_recorded_video_type(type.get<std::string>(), video.type))
            return false;
        if(!json_to_non_negative_number(json.get("timestamp"), timestamp) || !filepath.is<std::string>() || filepath.get<std::string>().empty())
            return false;

        video.timestamp = (time_t)timestamp;
        video.filepath = filepath.get<std::string>();

        double duration_seconds = 0.0;
        if(json_to_non_negative_number(json.get("duration"), duration_seconds))
            video.duration_seconds = duration_seconds;

        const picojson::value &game_title = json.get("game_title");
        if(game_title.is<std::string>())
            video.game_title = game_title.get<std::string>();
        return true;
    }

    static bool append_recorded_video(const RecordedVideo &video) {
        std::string state_dir = get_state_dir();
        if(create_directory_recursive(state_dir.data()) != 0) {
            fprintf(stderr, "gsr-ui error: failed to create directory %s, error: %s\n", state_dir.c_str(), strerror(errno));
            return false;
        }

        const std::string recorded_videos_filepath = get_recorded_videos_filepath();
        std::lock_guard<std::mutex> lock(recorded_videos_file_mutex);
        FILE *f = _wfopen(win32_utf8_to_wide(recorded_videos_filepath).c_str(), L"ab");
        if(!f) {
            fprintf(stderr, "gsr-ui error: failed to open %s\n", recorded_videos_filepath.c_str());
            return false;
        }
        const std::string line = recorded_video_to_json_line(video);
        const bool written = fwrite(line.data(), 1, line.size(), f) == line.size();
        fclose(f);
        return written;
    }

    void add_recorded_video(RecordedVideoType type, const std::string &filepath, const std::string &game_title, const std::string &metadata_program_path) {
        if(filepath.empty())
            return;

        RecordedVideo video;
        video.type = type;
        video.timestamp = time(nullptr);
        video.filepath = filepath;
        video.game_title = game_title;
        std::thread([metadata_program_path, video = std::move(video)]() mutable {
            video.duration_seconds = get_video_metadata(metadata_program_path, video.filepath).duration_seconds;
            video.file_size = get_regular_file_size(video.filepath.c_str());
            if(append_recorded_video(video) && video.file_size >= 0) {
                std::lock_guard<std::mutex> lock(added_recorded_videos_mutex);
                added_recorded_videos.push_back(std::move(video));
            }
        }).detach();
    }

    size_t get_num_recorded_videos_added_this_session() {
        std::lock_guard<std::mutex> lock(added_recorded_videos_mutex);
        return added_recorded_videos.size();
    }

    std::vector<RecordedVideo> get_recorded_videos_added_this_session(size_t first_index) {
        std::lock_guard<std::mutex> lock(added_recorded_videos_mutex);
        if(first_index >= added_recorded_videos.size())
            return {};
        return std::vector<RecordedVideo>(added_recorded_videos.begin() + first_index, added_recorded_videos.end());
    }

    static bool read_recorded_videos_file(std::string &content) {
        std::lock_guard<std::mutex> lock(recorded_videos_file_mutex);
        return file_get_content(get_recorded_videos_filepath().c_str(), content);
    }

    std::vector<RecordedVideo> get_existing_recorded_videos_newest_first() {
        std::vector<RecordedVideo> videos;
        std::string content;
        if(!read_recorded_videos_file(content))
            return videos;

        string_split_char(content, '\n', [&videos](std::string_view line) {
            RecordedVideo video;
            if(!parse_recorded_video_line(line, video))
                return true;

            video.file_size = get_regular_file_size(video.filepath.c_str());
            if(video.file_size >= 0)
                videos.push_back(std::move(video));
            return true;
        });

        std::reverse(videos.begin(), videos.end());
        std::stable_sort(videos.begin(), videos.end(), [](const RecordedVideo &a, const RecordedVideo &b) {
            return a.timestamp > b.timestamp;
        });

        std::unordered_set<std::string> seen_filepaths;
        videos.erase(std::remove_if(videos.begin(), videos.end(), [&seen_filepaths](const RecordedVideo &video) {
            return !seen_filepaths.insert(video.filepath).second;
        }), videos.end());
        return videos;
    }

    std::vector<RecordedGame> get_recorded_games(const std::vector<RecordedVideo> &videos) {
        std::vector<RecordedGame> games;
        std::unordered_map<std::string, size_t> game_index_by_title;
        for(const RecordedVideo &video : videos) {
            if(video.game_title.empty())
                continue;

            const auto [it, inserted] = game_index_by_title.try_emplace(video.game_title, games.size());
            if(inserted)
                games.push_back({video.game_title, video, 0, 0});

            RecordedGame &game = games[it->second];
            if(video.timestamp > game.newest_video.timestamp)
                game.newest_video = video;
            ++game.num_videos;
            game.total_file_size += video.file_size;
        }
        return games;
    }

    static bool string_less_case_insensitive(std::string_view a, std::string_view b) {
        return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char c1, char c2) {
            return tolower((unsigned char)c1) < tolower((unsigned char)c2);
        });
    }

    void sort_recorded_videos(std::vector<RecordedVideo> &videos, RecordedVideoSortOrder sort_order) {
        std::stable_sort(videos.begin(), videos.end(), [sort_order](const RecordedVideo &a, const RecordedVideo &b) {
            switch(sort_order) {
                case RecordedVideoSortOrder::NAME:          return string_less_case_insensitive(filepath_get_filename_view(a.filepath), filepath_get_filename_view(b.filepath));
                case RecordedVideoSortOrder::SIZE:          return a.file_size > b.file_size;
                case RecordedVideoSortOrder::DATE_RECORDED: return a.timestamp > b.timestamp;
            }
            return false;
        });
    }

    void sort_recorded_games(std::vector<RecordedGame> &games, RecordedVideoSortOrder sort_order) {
        std::stable_sort(games.begin(), games.end(), [sort_order](const RecordedGame &a, const RecordedGame &b) {
            switch(sort_order) {
                case RecordedVideoSortOrder::NAME:          return string_less_case_insensitive(a.title, b.title);
                case RecordedVideoSortOrder::SIZE:          return a.total_file_size > b.total_file_size;
                case RecordedVideoSortOrder::DATE_RECORDED: return a.newest_video.timestamp > b.newest_video.timestamp;
            }
            return false;
        });
    }

    static void remove_recorded_video_entries(const std::string &filepath, bool &other_entry_has_same_filename) {
        other_entry_has_same_filename = false;
        const std::string recorded_videos_filepath = get_recorded_videos_filepath();
        std::lock_guard<std::mutex> lock(recorded_videos_file_mutex);
        std::string content;
        if(!file_get_content(recorded_videos_filepath.c_str(), content))
            return;

        const std::string_view filename = filepath_get_filename_view(filepath);
        std::string new_content;
        string_split_char(content, '\n', [&](std::string_view line) {
            RecordedVideo video;
            const bool is_parsed = parse_recorded_video_line(line, video);
            if(is_parsed && video.filepath == filepath)
                return true;

            if(is_parsed && filepath_get_filename_view(video.filepath) == filename && get_regular_file_size(video.filepath.c_str()) >= 0)
                other_entry_has_same_filename = true;

            if(!line.empty()) {
                new_content += line;
                new_content += '\n';
            }
            return true;
        });

        const std::string temp_filepath = recorded_videos_filepath + ".tmp";
        if(!file_overwrite(temp_filepath.c_str(), new_content) ||
           !MoveFileExW(win32_utf8_to_wide(temp_filepath).c_str(), win32_utf8_to_wide(recorded_videos_filepath).c_str(), MOVEFILE_REPLACE_EXISTING))
            fprintf(stderr, "gsr-ui error: failed to write %s\n", recorded_videos_filepath.c_str());
    }

    bool delete_recorded_video(const std::string &filepath) {
        if(!DeleteFileW(win32_utf8_to_wide(filepath).c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) {
            fprintf(stderr, "gsr-ui error: failed to delete %s\n", filepath.c_str());
            return false;
        }

        bool other_entry_has_same_filename = false;
        remove_recorded_video_entries(filepath, other_entry_has_same_filename);
        if(!other_entry_has_same_filename) {
            remove_video_thumbnail(filepath);
            remove_video_edit_state(filepath);
        }
        return true;
    }
}
