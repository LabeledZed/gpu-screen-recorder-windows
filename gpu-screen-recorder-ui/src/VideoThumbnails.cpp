#include "../include/VideoThumbnails.hpp"
#include "../include/Process.hpp"
#include "../include/RecordedVideos.hpp"
#include "../include/Utils.hpp"

#include <algorithm>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../include/Win32Compat.hpp"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

namespace gsr {
    static const time_t stale_temp_thumbnail_seconds = 60;


    static std::string get_thumbnails_dir() {
        return get_cache_dir() + "/thumbnails";
    }

    static std::string get_thumbnail_filepath(const std::string &video_filepath) {
        return get_thumbnails_dir() + "/" + get_recorded_video_cache_name(video_filepath) + ".jpg";
    }

    void remove_video_thumbnail(const std::string &video_filepath) {
        DeleteFileW(win32_utf8_to_wide(get_thumbnail_filepath(video_filepath)).c_str());
    }

    VideoThumbnails::VideoThumbnails(std::string thumbnailer_program_path) :
        thumbnailer_program_path(std::move(thumbnailer_program_path)),
        thumbnails_dir(get_thumbnails_dir())
    {
        worker.thread = std::thread(&VideoThumbnails::worker_main, this);
    }

    VideoThumbnails::~VideoThumbnails() {
        {
            std::lock_guard<std::mutex> lock(worker.mutex);
            worker.stop = true;
            if(worker.thumbnailer_pid != -1)
                kill_process_after_timeout(worker.thumbnailer_pid, 0);
        }
        worker.wakeup.notify_one();
        worker.thread.join();
    }

    void VideoThumbnails::set_wanted_thumbnails(const std::vector<std::string> &video_filepaths_in_load_order) {
        wanted_video_filepaths.clear();
        wanted_video_filepaths.insert(video_filepaths_in_load_order.begin(), video_filepaths_in_load_order.end());
        for(auto it = textures.begin(); it != textures.end();) {
            if(wanted_video_filepaths.count(it->first) == 0)
                it = textures.erase(it);
            else
                ++it;
        }

        {
            std::lock_guard<std::mutex> lock(worker.mutex);
            received_images.swap(worker.loaded_images);
            worker.queue.clear();
            for(const std::string &video_filepath : video_filepaths_in_load_order) {
                if(should_load_thumbnail(video_filepath))
                    worker.queue.push_back(video_filepath);
            }
        }
        worker.wakeup.notify_one();
        create_textures_from_received_images();
    }

    bool VideoThumbnails::update() {
        {
            std::lock_guard<std::mutex> lock(worker.mutex);
            received_images.swap(worker.loaded_images);
        }

        const bool received_new_images = !received_images.empty();
        create_textures_from_received_images();
        return received_new_images;
    }

    mgl::Texture* VideoThumbnails::get_thumbnail(const std::string &video_filepath) {
        auto it = textures.find(video_filepath);
        return it == textures.end() ? nullptr : &it->second;
    }

    bool VideoThumbnails::should_load_thumbnail(const std::string &video_filepath) const {
        const bool is_received = std::any_of(received_images.begin(), received_images.end(), [&video_filepath](const LoadedImage &loaded_image) {
            return loaded_image.video_filepath == video_filepath;
        });
        return !is_received && video_filepath != worker.current_video_filepath && textures.count(video_filepath) == 0
            && failed_video_filepaths.count(video_filepath) == 0;
    }

    void VideoThumbnails::create_textures_from_received_images() {
        for(LoadedImage &loaded_image : received_images) {
            if(!loaded_image.image) {
                failed_video_filepaths.insert(loaded_image.video_filepath);
                continue;
            }

            if(wanted_video_filepaths.count(loaded_image.video_filepath) == 0)
                continue;

            mgl::Texture texture;
            if(texture.load_from_image(*loaded_image.image))
                textures.emplace(std::move(loaded_image.video_filepath), std::move(texture));
            else
                failed_video_filepaths.insert(std::move(loaded_image.video_filepath));
        }
        received_images.clear();
    }

    static void remove_stale_temp_thumbnails(const std::string &thumbnails_dir) {
        std::wstring pat = win32_utf8_to_wide(thumbnails_dir + "/*.jpg.*");
        WIN32_FIND_DATAW fd;
        HANDLE hf = FindFirstFileW(pat.c_str(), &fd);
        if(hf == INVALID_HANDLE_VALUE)
            return;
        const time_t now = time(nullptr);
        do {
            if(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            ULARGE_INTEGER ull;
            ull.LowPart = fd.ftLastWriteTime.dwLowDateTime;
            ull.HighPart = fd.ftLastWriteTime.dwHighDateTime;
            time_t mtime = (time_t)((ull.QuadPart - 116444736000000000ULL) / 10000000ULL);
            if(now - mtime >= stale_temp_thumbnail_seconds) {
                std::wstring full = win32_utf8_to_wide(thumbnails_dir + "/") + fd.cFileName;
                DeleteFileW(full.c_str());
            }
        } while(FindNextFileW(hf, &fd));
        FindClose(hf);
    }

    void VideoThumbnails::worker_main() {
        create_directory_recursive(thumbnails_dir.data());
        remove_stale_temp_thumbnails(thumbnails_dir);
        for(;;) {
            std::string video_filepath;
            {
                std::unique_lock<std::mutex> lock(worker.mutex);
                worker.wakeup.wait(lock, [this] { return worker.stop || !worker.queue.empty(); });
                if(worker.stop)
                    return;

                video_filepath = std::move(worker.queue.front());
                worker.queue.erase(worker.queue.begin());
                worker.current_video_filepath = video_filepath;
            }

            std::unique_ptr<mgl::Image> image = load_thumbnail_image(video_filepath);

            std::lock_guard<std::mutex> lock(worker.mutex);
            worker.current_video_filepath.clear();
            worker.loaded_images.push_back({std::move(video_filepath), std::move(image)});
        }
    }

    std::unique_ptr<mgl::Image> VideoThumbnails::load_thumbnail_image(const std::string &video_filepath) {
        const std::string thumbnail_filepath = get_thumbnail_filepath(video_filepath);
        const bool exists = GetFileAttributesW(win32_utf8_to_wide(thumbnail_filepath).c_str()) != INVALID_FILE_ATTRIBUTES;
        if(!exists && !generate_thumbnail(video_filepath, thumbnail_filepath))
            return nullptr;

        auto image = std::make_unique<mgl::Image>();
        if(!image->load_from_file(thumbnail_filepath.c_str())) {
            fprintf(stderr, "gsr-ui error: failed to load thumbnail %s, removing it\n", thumbnail_filepath.c_str());
            DeleteFileW(win32_utf8_to_wide(thumbnail_filepath).c_str());
            return nullptr;
        }
        return image;
    }

    bool VideoThumbnails::generate_thumbnail(const std::string &video_filepath, const std::string &thumbnail_filepath) {
        const char *args[] = { thumbnailer_program_path.c_str(), video_filepath.c_str(), thumbnail_filepath.c_str(), nullptr };
        pid_t pid = -1;
        {
            std::lock_guard<std::mutex> lock(worker.mutex);
            if(worker.stop)
                return false;

            pid = exec_program(args, nullptr, false);
            worker.thumbnailer_pid = pid;
        }

        if(pid == -1)
            return false;

        int exit_code = 1;
        win32_process_wait(pid, &exit_code);
        std::lock_guard<std::mutex> lock(worker.mutex);
        worker.thumbnailer_pid = -1;
        return exit_code == 0;
    }
}
