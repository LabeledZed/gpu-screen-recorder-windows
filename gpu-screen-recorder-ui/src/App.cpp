#include "../include/App.hpp"
#include "../include/OverlayUi.hpp"
#include "../include/WindowedUi.hpp"
#include "../include/Theme.hpp"
#include "../include/Config.hpp"
#include "../include/Process.hpp"
#include "../include/Utils.hpp"
#include "../include/RecordedVideos.hpp"
#include "../include/gui/Utils.hpp"
#include "../include/Translation.hpp"
#include "../include/WindowUtils.hpp"
#include "../include/GlobalHotkeys/GlobalHotkeys.hpp"
#include "../include/Win32Compat.hpp"
#include "../include/DesktopEnvironment/DesktopEnvironmentWin32.hpp"
#include "../include/GlobalHotkeys/GlobalHotkeysWin32.hpp"
#include "../include/CursorTracker/CursorTrackerWin32.hpp"
#include "../include/Clipboard/ClipboardWin32.hpp"
#include "../include/RegionSelector/RegionSelectorWin32.hpp"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#undef ERROR
#include <io.h>
#include <thread>
#include <atomic>

#include <string.h>
#include <assert.h>
#include <limits.h>
#include <malloc.h>
#include <stdexcept>
#include <algorithm>
#include <inttypes.h>
#include <math.h>

#include <mglpp/window/Event.hpp>
#include <mglpp/system/Utf8.hpp>

extern "C" {
#include <mgl/mgl.h>
}

namespace gsr {
    static const double replay_status_update_check_timeout_seconds = 1.5;
    static const double saving_notification_timeout_seconds = 0.5;
    static const double short_notification_timeout_seconds = 2.0;
    static const double notification_timeout_seconds = 3.0;
    static const double notification_error_timeout_seconds = 5.0;
    static const double cursor_tracker_update_timeout_seconds = 0.1;
    static const double game_tracker_status_check_timeout_seconds = 2.0;
    static const double slow_process_stop_timeout_seconds = 0.5;

    static char hex_value_to_str(uint8_t v) {
        if(v <= 9)
            return '0' + v;
        else if(v >= 10 && v <= 15)
            return 'A' + (v - 10);
        else
            return '0';
    }

    // Excludes alpha
    static std::string color_to_hex_str(mgl::Color color) {
        std::string result;
        result.resize(6);

        result[0] = hex_value_to_str((color.r & 0xF0) >> 4);
        result[1] = hex_value_to_str(color.r & 0x0F);

        result[2] = hex_value_to_str((color.g & 0xF0) >> 4);
        result[3] = hex_value_to_str(color.g & 0x0F);

        result[4] = hex_value_to_str((color.b & 0xF0) >> 4);
        result[5] = hex_value_to_str(color.b & 0x0F);

        return result;
    }

    static std::string color_to_hex_str_rgba(mgl::Color color) {
        std::string result = color_to_hex_str(color);
        result.push_back(hex_value_to_str((color.a & 0xF0) >> 4));
        result.push_back(hex_value_to_str(color.a & 0x0F));
        return result;
    }

    static std::string win32_get_temp_dir() {
        WCHAR buf[MAX_PATH + 1];
        DWORD len = GetTempPathW(MAX_PATH, buf);
        if(len == 0 || len > MAX_PATH)
            return ".";
        std::string dir = win32_wide_to_utf8(std::wstring(buf, len));
        for(char &c : dir) if(c == '\\') c = '/';
        while(dir.size() > 1 && dir.back() == '/')
            dir.pop_back();
        return dir;
    }

    static std::string win32_generate_gsr_ipc_socket_path() {
        static std::atomic<uint64_t> counter{1};
        const uint64_t seq = counter.fetch_add(1);
        WCHAR buf[MAX_PATH + 1];
        DWORD len = GetTempPathW(MAX_PATH, buf);
        std::string dir;
        if(len == 0 || len > MAX_PATH) {
            dir = ".";
        } else {
            WCHAR sbuf[MAX_PATH + 1];
            DWORD slen = GetShortPathNameW(buf, sbuf, MAX_PATH);
            dir = win32_wide_to_utf8((slen > 0 && slen <= MAX_PATH) ? std::wstring(sbuf, slen) : std::wstring(buf, len));
            for(char &c : dir) if(c == '\\') c = '/';
            while(dir.size() > 1 && dir.back() == '/') dir.pop_back();
        }
        return dir + "/gsr-rec-" + std::to_string((unsigned long)GetCurrentProcessId()) + "-" + std::to_string(seq) + ".sock";
    }

    static void win32_gsr_ipc_send_async(std::string socket_path, std::string command_name, std::string data_json = "") {
        if(socket_path.empty())
            return;
        std::thread([socket_path = std::move(socket_path), command_name = std::move(command_name), data_json = std::move(data_json)]() {
            win32_gsr_ipc_send(socket_path, command_name.c_str(), data_json.empty() ? nullptr : data_json.c_str(), nullptr, nullptr, 15000);
        }).detach();
    }

    static bool win32_read_pipe_lines(int fd, std::string &buf, const std::function<void(std::string&)> &on_line) {
        if(fd < 0)
            return false;

        bool got_any = false;
        char tmp[1024];
        while(true) {
            const int avail = win32_pipe_bytes_available(fd);
            if(avail <= 0)
                break;
            const int to_read = avail < (int)sizeof(tmp) ? avail : (int)sizeof(tmp);
            const int n = _read(fd, tmp, (unsigned int)to_read);
            if(n <= 0)
                break;
            for(int i = 0; i < n; ++i) {
                if(tmp[i] != '\r')
                    buf.push_back(tmp[i]);
            }
            got_any = true;
        }

        size_t nl = 0;
        while((nl = buf.find('\n')) != std::string::npos) {
            std::string line = buf.substr(0, nl);
            buf.erase(0, nl + 1);
            on_line(line);
        }
        return got_any;
    }

    static std::string get_power_supply_online_filepath() {
        return "";
    }

    static bool are_all_audio_tracks_available_to_capture(const std::vector<AudioTrack> &audio_tracks) {
        const auto audio_devices = get_audio_devices();
        for(const AudioTrack &audio_track : audio_tracks) {
            for(const std::string &audio_input : audio_track.audio_inputs) {
                std::string_view audio_track_name(audio_input.c_str());
                const bool is_app_audio = starts_with(audio_track_name, "app:");
                if(is_app_audio)
                    continue;

                if(starts_with(audio_track_name, "device:"))
                    audio_track_name.remove_prefix(7);

                auto it = std::find_if(audio_devices.begin(), audio_devices.end(), [&](const auto &audio_device) {
                    return audio_device.name == audio_track_name;
                });
                if(it == audio_devices.end()) {
                    //fprintf(stderr, "Audio not ready\n");
                    return false;
                }
            }
        }
        return true;
    }

    static bool is_webcam_available_to_capture(const RecordOptions &record_options) {
        if(record_options.webcam_source.empty())
            return true;

        const auto cameras = get_v4l2_devices();
        for(const GsrCamera &camera : cameras) {
            if(camera.path == record_options.webcam_source)
                return true;
        }
        return false;
    }

    static Hotkey config_hotkey_to_hotkey(ConfigHotkey config_hotkey) {
        return {
            (uint32_t)mgl::Keyboard::key_to_x11_keysym((mgl::Keyboard::Key)config_hotkey.key),
            config_hotkey.modifiers,
            config_hotkey.keycode >= 0 ? (uint32_t)config_hotkey.keycode : 0
        };
    }

    static void bind_keyboard_hotkeys(GlobalHotkeys *global_hotkeys, App *app, bool enable_region_exit) {
        global_hotkeys->bind_key_press(
            config_hotkey_to_hotkey(app->get_config().main_config.show_hide_hotkey),
            "toggle_show", [app](const std::string &id) {
                fprintf(stderr, "pressed %s\n", id.c_str());
                app->toggle_show();
            });

        global_hotkeys->bind_key_press(
            config_hotkey_to_hotkey(app->get_config().record_config.start_stop_hotkey),
            "record", [app](const std::string &id) {
                fprintf(stderr, "pressed %s\n", id.c_str());
                app->toggle_record(RecordForceType::NONE);
            });

        global_hotkeys->bind_key_press(
            config_hotkey_to_hotkey(app->get_config().record_config.pause_unpause_hotkey),
            "pause", [app](const std::string &id) {
                fprintf(stderr, "pressed %s\n", id.c_str());
                app->toggle_pause();
            });

        global_hotkeys->bind_key_press(
            config_hotkey_to_hotkey(app->get_config().record_config.start_stop_region_hotkey),
            "record_region", [app](const std::string &id) {
                fprintf(stderr, "pressed %s\n", id.c_str());
                app->toggle_record(RecordForceType::REGION);
            });

        global_hotkeys->bind_key_press(
            config_hotkey_to_hotkey(app->get_config().record_config.start_stop_window_hotkey),
            "record_window", [app](const std::string &id) {
                fprintf(stderr, "pressed %s\n", id.c_str());
                app->toggle_record(RecordForceType::WINDOW);
            });


        global_hotkeys->bind_key_press(
            config_hotkey_to_hotkey(app->get_config().replay_config.start_stop_hotkey),
            "replay_start", [app](const std::string &id) {
                fprintf(stderr, "pressed %s\n", id.c_str());
                app->toggle_replay();
            });

        global_hotkeys->bind_key_press(
            config_hotkey_to_hotkey(app->get_config().replay_config.save_hotkey),
            "replay_save", [app](const std::string &id) {
                fprintf(stderr, "pressed %s\n", id.c_str());
                app->save_replay();
            });

        global_hotkeys->bind_key_press(
            config_hotkey_to_hotkey(app->get_config().replay_config.save_1_min_hotkey),
            "replay_save_1_min", [app](const std::string &id) {
                fprintf(stderr, "pressed %s\n", id.c_str());
                app->save_replay_1_min();
            });

        global_hotkeys->bind_key_press(
            config_hotkey_to_hotkey(app->get_config().replay_config.save_10_min_hotkey),
            "replay_save_10_min", [app](const std::string &id) {
                fprintf(stderr, "pressed %s\n", id.c_str());
                app->save_replay_10_min();
            });

        if(app->get_config().screenshot_config.enabled) {
            global_hotkeys->bind_key_press(
                config_hotkey_to_hotkey(app->get_config().screenshot_config.take_screenshot_hotkey),
                "take_screenshot", [app](const std::string &id) {
                    fprintf(stderr, "pressed %s\n", id.c_str());
                    app->take_screenshot();
                });

            global_hotkeys->bind_key_press(
                config_hotkey_to_hotkey(app->get_config().screenshot_config.take_screenshot_region_hotkey),
                "take_screenshot_region", [app](const std::string &id) {
                    fprintf(stderr, "pressed %s\n", id.c_str());
                    app->take_screenshot_region();
                });

            global_hotkeys->bind_key_press(
                config_hotkey_to_hotkey(app->get_config().screenshot_config.take_screenshot_window_hotkey),
                "take_screenshot_window", [app](const std::string &id) {
                    fprintf(stderr, "pressed %s\n", id.c_str());
                    app->take_screenshot_window();
                });
        }

        global_hotkeys->bind_key_press(
            config_hotkey_to_hotkey(ConfigHotkey{ mgl::Keyboard::Key::Escape, HOTKEY_MOD_LCTRL | HOTKEY_MOD_LSHIFT | HOTKEY_MOD_LALT }),
            "exit", [app](const std::string &id) {
                fprintf(stderr, "pressed %s\n", id.c_str());
                app->go_back_to_old_ui();
            });

        if(enable_region_exit) {
            global_hotkeys->bind_key_press(
                config_hotkey_to_hotkey(ConfigHotkey{ mgl::Keyboard::Key::Escape }),
                "cancel_region_selection", [app](const std::string &id) {
                    fprintf(stderr, "pressed %s\n", id.c_str());
                    app->cancel_region_selection();
                });
        }
    }

    static GlobalHotkeysWin32::GrabMode win32_grab_mode_from_option(std::string_view hotkey_option) {
        if(hotkey_option == "enable_hotkeys_virtual_devices")
            return GlobalHotkeysWin32::GrabMode::VIRTUAL;
        else if(hotkey_option == "enable_hotkeys_no_grab")
            return GlobalHotkeysWin32::GrabMode::NO_GRAB;
        else
            return GlobalHotkeysWin32::GrabMode::ALL;
    }

    static std::unique_ptr<GlobalHotkeysWin32> register_win32_hotkeys(App *app, GlobalHotkeysWin32::GrabMode grab_mode, bool enable_region_exit) {
        auto global_hotkeys = std::make_unique<GlobalHotkeysWin32>(grab_mode);
        if(!global_hotkeys->start())
            fprintf(stderr, "error: failed to start global hotkeys\n");

        bind_keyboard_hotkeys(global_hotkeys.get(), app, enable_region_exit);
        return global_hotkeys;
    }


    static NotificationSpeed to_notification_speed(const std::string &notification_speed_str) {
        if(notification_speed_str == "slow")
            return NotificationSpeed::SLOW;
        else if(notification_speed_str == "normal")
            return NotificationSpeed::NORMAL;
        else if(notification_speed_str == "fast")
            return NotificationSpeed::FAST;
        else {
            assert(false);
            return NotificationSpeed::NORMAL;
        }
    }

    static pid_t launch_gsr_game_tracker(int *stdout_fd) {
        const std::string tracker_path = win32_resolve_tool_path("gsr-game-tracker");
        const char *args[] = { tracker_path.c_str(), NULL };
        return exec_program(args, stdout_fd, false);
    }

    App::App(std::string resources_path, GsrInfo gsr_info, SupportedCaptureOptions capture_options, egl_functions egl_funcs, struct wl_display *wayland_dpy) :
        resources_path(std::move(resources_path)),
        gsr_info(std::move(gsr_info)),
        egl_funcs(egl_funcs),
        config(capture_options),
        current_recording_config(capture_options)
    {
        // wayland_dpy is borrowed from main(); never disconnected here.
        this->wayland_dpy = wayland_dpy;

        gsr_icon_path = this->resources_path + "images/gpu_screen_recorder_logo.png";
        video_editor_icon_path = this->resources_path + "images/video_editor.png";

        video_editor_jobs = std::make_unique<VideoEditorJobs>(get_tool_path("gsr-video-editor"));
        video_editor_jobs->on_finished = [this](const VideoEditorFinishedJob &finished_job) {
            on_video_edit_finished(finished_job);
        };

        std::optional<Config> new_config = read_config(capture_options);
        if(new_config)
            config = std::move(new_config.value());

        init_color_theme(config, this->gsr_info);

        power_supply_online_filepath = get_power_supply_online_filepath();
        replay_startup_mode = replay_startup_string_to_type(config.replay_config.turn_on_replay_automatically_mode.c_str());
        set_notification_speed(to_notification_speed(config.main_config.notification_speed));

        if(config.main_config.hotkeys_enable_option == "disable_hotkeys" || config.main_config.hotkeys_enable_option.empty())
            config.main_config.hotkeys_enable_option = "enable_hotkeys";
        global_hotkeys = register_win32_hotkeys(this, win32_grab_mode_from_option(config.main_config.hotkeys_enable_option), on_region_selected != nullptr);

        cursor_tracker = std::make_unique<CursorTrackerWin32>();
        desktop_environment = std::make_unique<DesktopEnvironmentWin32>();
        window_title_supported = true;
        region_selector = std::make_unique<RegionSelectorWin32>();
        clipboard = std::make_unique<ClipboardWin32>();

        desktop_environment->start();

        gsr_game_tracker_process_id = launch_gsr_game_tracker(&gsr_game_tracker_process_output_fd);
        if(gsr_game_tracker_process_id > 0) {
        } else {
            fprintf(stderr, "Warning: failed to launch gsr-game-tracker. The feature to start replay when a game starts will not work\n");
        }

        ui = create_ui();
    }

    App::~App() {
        hide();
        ui.reset();

        if(notification_process > 0) {
            kill_process_after_timeout(notification_process, 0);
            notification_process = -1;
        }

        if(gpu_screen_recorder_process > 0) {
            if(!gsr_ipc_socket_path.empty())
                win32_gsr_ipc_send(gsr_ipc_socket_path, "stop", nullptr, nullptr, nullptr, 3000);
            kill_process_after_timeout(gpu_screen_recorder_process, 5000);
            gpu_screen_recorder_process = -1;
        }
        if(!gsr_ipc_socket_path.empty()) {
            DeleteFileW(win32_utf8_to_wide(gsr_ipc_socket_path).c_str());
            gsr_ipc_socket_path.clear();
        }

        if(gpu_screen_recorder_screenshot_process > 0) {
            kill_process_after_timeout(gpu_screen_recorder_screenshot_process, 2000);
            gpu_screen_recorder_screenshot_process = -1;
        }

        if(gsr_game_tracker_process_id > 0) {
            kill_process_after_timeout(gsr_game_tracker_process_id, 0);
            gsr_game_tracker_process_id = -1;
        }

        region_selector.reset();
        desktop_environment.reset();

        close_gsr_game_tracker_output();
        close_gpu_screen_recorder_output();
        deinit_color_theme();


        // wayland_dpy is borrowed from main() — do not disconnect.
    }

    void App::close_gsr_game_tracker_output() {
        if(gsr_game_tracker_process_output_file) {
            fclose(gsr_game_tracker_process_output_file);
            gsr_game_tracker_process_output_file = nullptr;
        }

        if(gsr_game_tracker_process_output_fd >= 0) {
            _close(gsr_game_tracker_process_output_fd);
            gsr_game_tracker_output_buf.clear();
            gsr_game_tracker_process_output_fd = -1;
        }
    }

    void App::close_gpu_screen_recorder_output() {
        if(gpu_screen_recorder_process_output_file) {
            fclose(gpu_screen_recorder_process_output_file);
            gpu_screen_recorder_process_output_file = nullptr;
        }

        if(gpu_screen_recorder_process_output_fd >= 0) {
            _close(gpu_screen_recorder_process_output_fd);
            gsr_output_buf.clear();
            gpu_screen_recorder_process_output_fd = -1;
        }
    }

    void App::request_gpu_screen_recorder_process_stop() {
        win32_gsr_ipc_send_async(gsr_ipc_socket_path, "stop");
        gpu_screen_recorder_process_stop_requested = true;
        gpu_screen_recorder_process_stop_clock.restart();
    }

    bool App::is_gpu_screen_recorder_process_running() const {
        return gpu_screen_recorder_process > 0 && !gpu_screen_recorder_process_stop_requested;
    }

    bool App::is_gpu_screen_recorder_process_slow_to_stop() {
        return gpu_screen_recorder_process_stop_requested && gpu_screen_recorder_process_stop_clock.get_elapsed_time_seconds() >= slow_process_stop_timeout_seconds;
    }

    void App::stop_region_selection() {
        if(on_region_selected) {
            on_region_selected = nullptr;
            rebind_all_keyboard_hotkeys();
        }
    }

    void App::handle_x11_events() {
    }

    void App::handle_wayland_events() {
        region_selector->handle_event(nullptr);
    }

    void App::handle_events() {
        if(global_hotkeys_ungrab_keyboard) {
            global_hotkeys_ungrab_keyboard = false;
            show_notification(
                TR("Some keyboard remapping software conflicts with GPU Screen Recorder on your system.\n"
                "Keyboards have been ungrabbed, applications will now receive the hotkeys you press.")
                , 7.0, mgl::Color(255, 255, 255), mgl::Color(255, 0, 0), NotificationType::NOTICE, nullptr, NotificationLevel::ERROR);

            config.main_config.hotkeys_enable_option = "enable_hotkeys_no_grab";
            save_config(config);
            recreate_global_hotkeys("enable_hotkeys_no_grab");
        }

        if(global_hotkeys)
            global_hotkeys->poll_events();

        if(global_hotkeys_js)
            global_hotkeys_js->poll_events();

        if(gsr::get_frame_start_time_seconds() - cursor_tracker_update_time >= cursor_tracker_update_timeout_seconds) {
            cursor_tracker_update_time = gsr::get_frame_start_time_seconds();
            if(cursor_tracker)
                cursor_tracker->update();
        }

        desktop_environment->update();
        handle_x11_events();
        handle_wayland_events();

        if(region_selector->take_canceled()) {
            stop_region_selection();
        } else if(region_selector->take_selection() && on_region_selected) {
            switch(region_selector->get_selection_type()) {
                case RegionSelector::SelectionType::NONE: {
                    break;
                }
                case RegionSelector::SelectionType::REGION: {
                    capture_selection = { RegionSelector::SelectionType::REGION, region_selector->get_region_selection(x11_dpy, wayland_dpy), None };
                    on_region_selected();
                    break;
                }
                case RegionSelector::SelectionType::WINDOW: {
                    const Window selected_window = region_selector->get_window_selection();
                    if(selected_window) {
                        capture_selection = { RegionSelector::SelectionType::WINDOW, Region{}, selected_window };
                        on_region_selected();
                    } else {
                        show_notification(TR("No window selected"), notification_timeout_seconds, mgl::Color(255, 255, 255), mgl::Color(255, 0, 0), NotificationType::NOTICE, nullptr, NotificationLevel::ERROR);
                    }
                    break;
                }
            }
            stop_region_selection();
        }

        ui->handle_events();
    }

    bool App::draw() {
        remove_widgets_to_be_removed();

        update_notification_process_status();
        process_gsr_game_tracker_output();
        process_gsr_output();
        update_gsr_process_status();
        update_replay_suspension();
        update_gsr_screenshot_process_status();
        video_editor_jobs->update();
        replay_status_update_status();

        update_gsr_game_tracker_replay_status();

        if(hide_ui) {
            hide_ui = false;
            hide();
            return false;
        }

        if(ui_mode_switch_requested) {
            ui_mode_switch_requested = false;
            switch_ui_mode();
            return ui->is_visible();
        }

        if(start_region_capture) {
            start_region_capture = false;
            if(ui->hides_for_other_windows())
                hide();
            rebind_all_keyboard_hotkeys();
            if(!region_selector->start(RegionSelector::SelectionType::REGION, get_color_theme().tint_color)) {
                show_notification(TR("Failed to start region capture"), notification_error_timeout_seconds, mgl::Color(255, 255, 255), mgl::Color(255, 0, 0), NotificationType::NOTICE, nullptr, NotificationLevel::ERROR);
                stop_region_selection();
            }
        }

        if(start_window_capture) {
            start_window_capture = false;
            if(ui->hides_for_other_windows())
                hide();
            rebind_all_keyboard_hotkeys();
            if(!region_selector->start(RegionSelector::SelectionType::WINDOW, get_color_theme().tint_color)) {
                show_notification(TR("Failed to start window capture"), notification_error_timeout_seconds, mgl::Color(255, 255, 255), mgl::Color(255, 0, 0), NotificationType::NOTICE, nullptr, NotificationLevel::ERROR);
                stop_region_selection();
            }
        }

        if(region_selector->is_started()) {
            Sleep(5);
            return true;
        }

        return ui->draw();
    }

    void App::wait_for_events() {
        if(!region_selector->is_started())
            ui->wait_for_events();
    }

    void App::show() {
        if(region_selector->is_started())
            return;

        ui->show();
    }

    void App::recreate_global_hotkeys(std::string_view hotkey_option) {
        global_hotkeys.reset();
        global_hotkeys = register_win32_hotkeys(this, win32_grab_mode_from_option(hotkey_option), on_region_selected != nullptr);
    }

    void App::open_replay_settings_page() {
        ui->open_replay_settings_page();
    }

    void App::open_record_settings_page() {
        ui->open_record_settings_page();
    }

    void App::open_stream_settings_page() {
        ui->open_stream_settings_page();
    }

    void App::open_screenshot_settings_page() {
        if(!config.screenshot_config.enabled)
            return;
        ui->open_screenshot_settings_page();
    }

    void App::open_recorded_videos_page() {
        ui->open_recorded_videos_page();
    }

    void App::request_ui_mode_switch() {
        ui_mode_switch_requested = true;
    }

    std::unique_ptr<Ui> App::create_ui() {
        if(config.main_config.ui_mode == "windowed")
            return std::make_unique<WindowedUi>(*this);
        else
            return std::make_unique<OverlayUi>(*this);
    }

    void App::switch_ui_mode() {
        hide();
        config.main_config.ui_mode = config.main_config.ui_mode == "windowed" ? "overlay" : "windowed";
        save_config(config);
        ui = create_ui();
        show();
    }

    VideoEditorContext App::get_video_editor_context(void *egl_display) {
        VideoEditorContext context;
        context.video_player.program_path = get_tool_path("gsr-video-player");
        context.video_player.egl_display = egl_display;
        context.video_player.egl_funcs = egl_funcs;
        context.thumbnailer_program_path = get_tool_path("gsr-video-thumbnailer");
        context.config = &config;
        context.gsr_info = &gsr_info;
        context.editor_jobs = video_editor_jobs.get();
        context.hide_overlay = [this]() {
            hide_next_frame_if_covering_screen();
        };
        context.show_error = [this](const char *message) {
            show_notification(message, notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), NotificationType::VIDEO_EDITOR, nullptr, NotificationLevel::ERROR);
        };
        context.show_info = [this](const char *message) {
            show_notification(message, notification_timeout_seconds, mgl::Color(255, 255, 255), get_color_theme().tint_color, NotificationType::VIDEO_EDITOR);
        };
        context.copy_to_clipboard = [this, show_info = context.show_info](const std::string &filepath) {
            copy_video_to_clipboard(filepath);
            show_info(TR("Copied the video to the clipboard"));
        };
        return context;
    }

    std::string App::get_tool_path(const char *tool_name) const {
        return win32_resolve_tool_path(tool_name);
    }

    void App::on_video_edit_finished(const VideoEditorFinishedJob &finished_job) {
        if(finished_job.success) {
            add_recorded_video(RecordedVideoType::EDIT, finished_job.output_filepath, finished_job.game_title, get_tool_path("gsr-video-metadata"));
            const size_t num_videos_left = video_editor_jobs->get_num_active_jobs();
            const std::string message = num_videos_left == 0
                ? TR("Finished rendering the edited video")
                : TRF("Finished rendering the edited video, videos left in the render queue: %d", (int)num_videos_left);
            show_notification(message.c_str(), notification_timeout_seconds, mgl::Color(255, 255, 255), get_color_theme().tint_color, NotificationType::VIDEO_EDITOR);
        } else {
            fprintf(stderr, "gsr-ui error: failed to render the edited video %s\n", finished_job.output_filepath.c_str());
            show_notification(TR("Failed to render the edited video"), notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), NotificationType::VIDEO_EDITOR, nullptr, NotificationLevel::ERROR);
        }
    }

    bool App::properly_supports_clipboard() const {
        return true;
    }

    void App::copy_video_to_clipboard(const std::string &filepath) {
        if(clipboard)
            clipboard->set_current_file(filepath, Clipboard::FileType::VIDEO);
    }

    void App::reset_portal_selection() {
        remove_portal_restore_token();
        show_notification(TR("Portal selection reset. The portal will ask what you want to record the next time you use it."), 5.0, mgl::Color(255, 255, 255), get_color_theme().tint_color, NotificationType::NOTICE, nullptr, NotificationLevel::ERROR);
    }

    void App::on_capture_settings_changed(SettingsPage::Type type) {
        switch(type) {
            case SettingsPage::Type::REPLAY: {
                replay_startup_mode = replay_startup_string_to_type(config.replay_config.turn_on_replay_automatically_mode.c_str());
                if(recording_status == RecordingStatus::REPLAY)
                    show_notification(TR("Replay settings have been modified. You may need to restart replay to apply the changes."), notification_timeout_seconds, mgl::Color(255, 255, 255), get_color_theme().tint_color, NotificationType::REPLAY);
                break;
            }
            case SettingsPage::Type::RECORD: {
                if(recording_status == RecordingStatus::RECORD)
                    show_notification(TR("Recording settings have been modified. You may need to restart recording to apply the changes."), notification_timeout_seconds, mgl::Color(255, 255, 255), get_color_theme().tint_color, NotificationType::RECORD);
                break;
            }
            case SettingsPage::Type::STREAM: {
                if(recording_status == RecordingStatus::STREAM)
                    show_notification(TR("Streaming settings have been modified. You may need to restart streaming to apply the changes."), notification_timeout_seconds, mgl::Color(255, 255, 255), get_color_theme().tint_color, NotificationType::STREAM);
                break;
            }
        }
    }

    void App::on_screenshot_settings_changed() {
    }

    void App::on_startup_changed(bool enable, int exit_status) {
        if(exit_status == 0)
            return;

        if(enable)
            show_notification(TR("Failed to add GPU Screen Recorder to system startup"), notification_timeout_seconds, mgl::Color(255, 255, 255), mgl::Color(255, 0, 0), NotificationType::NOTICE, nullptr, NotificationLevel::ERROR);
        else
            show_notification(TR("Failed to remove GPU Screen Recorder from system startup"), notification_timeout_seconds, mgl::Color(255, 255, 255), mgl::Color(255, 0, 0), NotificationType::NOTICE, nullptr, NotificationLevel::ERROR);
    }

    void App::hide() {
        if(!ui->is_visible())
            return;

        hide_ui = false;
        start_region_capture = false;
        start_window_capture = false;
        ui->hide();
    }

    void App::hide_next_frame() {
        hide_ui = true;
    }

    void App::hide_next_frame_if_covering_screen() {
        if(ui->hides_for_other_windows())
            hide_ui = true;
    }

    void App::toggle_show() {
        if(ui->is_visible()) {
            // We dont want to hide immediately because hide is called in mgl event callback, in which it destroys the mgl window.
            // Instead remove all pages and wait until next iteration to close the UI (which happens when there are no pages to render).
            ui->close_all_pages();
        } else {
            show();
        }
    }

    void App::toggle_record(RecordForceType force_type) {
        on_press_start_record(false, force_type);
    }

    bool App::is_recording() const {
        switch(recording_status) {
            case RecordingStatus::NONE:
                return false;
            case RecordingStatus::RECORD:
                return true;
            case RecordingStatus::REPLAY:
            case RecordingStatus::STREAM:
                return replay_recording;
        }
        return false;
    }

    void App::start_record() {
        if(!is_recording())
            toggle_record(RecordForceType::NONE);
    }

    void App::stop_record() {
        if(is_recording())
            toggle_record(RecordForceType::NONE);
    }

    void App::toggle_pause() {
        if(recording_status != RecordingStatus::RECORD || !is_gpu_screen_recorder_process_running())
            return;

        win32_gsr_ipc_send_async(gsr_ipc_socket_path, "toggle-pause");
        paused = !paused;

        if(paused) {
            paused_clock.restart();
            if(config.record_config.record_options.show_notifications)
                show_notification(TR("Recording has been paused"), notification_timeout_seconds, mgl::Color(255, 255, 255), get_color_theme().tint_color, NotificationType::RECORD);
        } else {
            paused_total_time_seconds += paused_clock.get_elapsed_time_seconds();
            if(config.record_config.record_options.show_notifications)
                show_notification(TR("Recording has been unpaused"), notification_timeout_seconds, mgl::Color(255, 255, 255), get_color_theme().tint_color, NotificationType::RECORD);
        }
    }

    void App::update_upause_status() {
        paused = false;
        paused_clock.restart();
        paused_total_time_seconds = 0.0;
    }

    void App::toggle_stream() {
    }

    void App::start_stream() {
    }

    void App::stop_stream() {
    }

    void App::toggle_replay() {
        on_press_start_replay(false, false, true);
    }

    void App::start_replay() {
        if(recording_status != RecordingStatus::REPLAY)
            toggle_replay();
    }

    void App::stop_replay() {
        if(recording_status == RecordingStatus::REPLAY)
            toggle_replay();
    }

    void App::save_replay() {
        on_press_save_replay();
    }

    void App::save_replay_1_min() {
        on_press_save_replay_1_min_replay();
    }

    void App::save_replay_10_min() {
        on_press_save_replay_10_min_replay();
    }

    void App::take_screenshot() {
        if(!config.screenshot_config.enabled)
            return;
        on_press_take_screenshot(false, ScreenshotForceType::NONE);
    }

    void App::take_screenshot_region() {
        if(!config.screenshot_config.enabled)
            return;
        on_press_take_screenshot(false, ScreenshotForceType::REGION);
    }

    void App::take_screenshot_window() {
        if(!config.screenshot_config.enabled)
            return;
        on_press_take_screenshot(false, ScreenshotForceType::WINDOW);
    }

    const char* App::notification_type_to_string(NotificationType notification_type) {
        switch(notification_type) {
            case NotificationType::NONE:         return nullptr;
            case NotificationType::RECORD:       return "record";
            case NotificationType::REPLAY:       return "replay";
            case NotificationType::STREAM:       return "stream";
            case NotificationType::SCREENSHOT:   return "screenshot";
            case NotificationType::NOTICE:       return gsr_icon_path.c_str();
            case NotificationType::VIDEO_EDITOR: return video_editor_icon_path.c_str();
        }
        return nullptr;
    }

    static void truncate_string(std::string &str, int max_length) {
        int index = 0;
        size_t byte_index = 0;

        while(index < max_length && byte_index < str.size()) {
            uint32_t codepoint = 0;
            size_t codepoint_length = 0;
            mgl::utf8_decode((const unsigned char*)str.c_str() + byte_index, str.size() - byte_index, &codepoint, &codepoint_length);
            if(codepoint_length == 0)
                codepoint_length = 1;

            index += 1;
            byte_index += codepoint_length;
        }

        if(byte_index < str.size()) {
            str.erase(byte_index);
            str += "...";
        }
    }

    static const size_t max_game_name_size_bytes = 200;

    static void truncate_string_bytes(std::string &str, size_t max_size_bytes) {
        if(str.size() <= max_size_bytes)
            return;

        size_t byte_index = 0;
        while(byte_index < str.size()) {
            uint32_t codepoint = 0;
            size_t codepoint_length = 0;
            mgl::utf8_decode((const unsigned char*)str.c_str() + byte_index, str.size() - byte_index, &codepoint, &codepoint_length);
            if(codepoint_length == 0)
                codepoint_length = 1;

            if(byte_index + codepoint_length > max_size_bytes)
                break;

            byte_index += codepoint_length;
        }

        str.erase(byte_index);
    }

    static bool is_hex_num(char c) {
        return (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f') || (c >= '0' && c <= '9');
    }

    static bool contains_non_hex_number(const char *str) {
        bool hex_start = false;
        size_t len = strlen(str);
        if(len >= 2 && memcmp(str, "0x", 2) == 0) {
            str += 2;
            len -= 2;
            hex_start = true;
        }

        bool is_hex = false;
        for(size_t i = 0; i < len; ++i) {
            char c = str[i];
            if(c == '\0')
                return false;
            if(!is_hex_num(c))
                return true;
            if((c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f'))
                is_hex = true;
        }

        return is_hex && !hex_start;
    }

    static bool is_number(const char *str) {
        const char *p = str;
        while(*p) {
            char c = *p;
            if(c < '0' || c > '9')
                return false;
            ++p;
        }
        return true;
    }

    static bool is_capture_target_monitor(const char *capture_target) {
        return strcmp(capture_target, "window") != 0 && strcmp(capture_target, "focused") != 0 && strcmp(capture_target, "region") != 0 && strcmp(capture_target, "portal") != 0 && contains_non_hex_number(capture_target);
    }

    static std::string capture_target_get_notification_name(Display *x11_dpy, const char *capture_target, bool save) {
        std::string result;
        if(strcmp(capture_target, "focused_monitor") == 0) {
            result = TR("focused monitor");
        } else if(is_capture_target_monitor(capture_target)) {
            result = TR("this monitor");
        } else if(is_number(capture_target)) {
            int64_t window_id = None;
            sscanf(capture_target, "%" PRIi64, &window_id);

            const std::optional<std::string> window_title = get_window_title(x11_dpy, (Window)window_id);
            if(save) {
                result = TR("window");
            } else if(window_title) {
                result = strip(window_title.value());
                truncate_string(result, 30);
                result = TRF("window \"%s\"", result.c_str());
            } else {
                result = TRF("window %s", capture_target);
            }
        } else {
            result = TR(capture_target);
        }
        return result;
    }

    static std::string get_valid_monitor_x11(const std::string &target_monitor_name, const std::vector<Monitor> &monitors) {
        const Monitor *monitor = find_monitor_by_name(monitors, target_monitor_name);
        return monitor ? monitor->name : "";
    }

    static std::string get_focused_monitor_by_cursor(Display *x11_dpy, CursorTracker *cursor_tracker, const GsrInfo &gsr_info, const std::vector<Monitor> &x11_monitors) {
        std::optional<CursorInfo> cursor_info;
        if(cursor_tracker) {
            cursor_tracker->update();
            cursor_info = cursor_tracker->get_latest_cursor_info();
        }

        std::string focused_monitor_name;
        if(cursor_info) {
            focused_monitor_name = std::move(cursor_info->monitor_name);
        }
        else {
            Window x11_cursor_window = None;
            mgl::vec2i cursor_position = get_cursor_position(x11_dpy, &x11_cursor_window);
            const Monitor *focused_monitor = find_monitor_at_position(x11_monitors, cursor_position);
            if(focused_monitor)
                focused_monitor_name = focused_monitor->name;
        }

        return focused_monitor_name;
    }

    void App::show_notification(const char *str, double timeout_seconds, mgl::Color icon_color, mgl::Color bg_color, NotificationType notification_type, const char *capture_target, NotificationLevel notification_level) {
        if(notification_level != NotificationLevel::ERROR)
            timeout_seconds *= notification_duration_multiplier;

        char timeout_seconds_str[32];
        snprintf(timeout_seconds_str, sizeof(timeout_seconds_str), "%f", timeout_seconds);

        const ColorTheme &color_theme = get_color_theme();
        const std::string icon_color_str = color_to_hex_str(icon_color);
        const std::string bg_color_str = color_to_hex_str(bg_color);
        const std::string content_bg_color_str = color_to_hex_str_rgba(
            mgl::Color(color_theme.panel_bg_color.r, color_theme.panel_bg_color.g, color_theme.panel_bg_color.b, 235));
        const std::string text_color_str = color_to_hex_str(color_theme.text_color);
        const char *notification_args[24] = {
            "gsr-notify", "--text", str, "--timeout", timeout_seconds_str,
            "--icon-color", icon_color_str.c_str(), "--bg-color", bg_color_str.c_str(),
            "--content-bg-color", content_bg_color_str.c_str(), "--text-color", text_color_str.c_str(),
            "--rounded-corners", config.main_config.rounded_corners ? "yes" : "no",
        };

        int arg_index = 15;
        const char *notification_type_str = notification_type_to_string(notification_type);
        if(notification_type_str) {
            notification_args[arg_index++] = "--icon";
            notification_args[arg_index++] = notification_type_str;
        }

        Display *display = x11_dpy;

        std::string monitor_name;
        const auto monitors = get_monitors(display);

        if(capture_target && strcmp(capture_target, "focused_monitor") != 0 && is_capture_target_monitor(capture_target))
            monitor_name = capture_target;
        else
            monitor_name = get_focused_monitor_by_cursor(x11_dpy, cursor_tracker.get(), gsr_info, monitors);

        monitor_name = get_valid_monitor_x11(monitor_name, monitors);
        if(!monitor_name.empty()) {
            notification_args[arg_index++] = "--monitor";
            notification_args[arg_index++] = monitor_name.c_str();
        } else if(!monitors.empty()) {
            notification_args[arg_index++] = "--monitor";
            notification_args[arg_index++] = monitors.front().name.c_str();
        }

        notification_args[arg_index++] = nullptr;

        if(notification_process > 0) {
            kill_process_after_timeout(notification_process, 0);
        }

        notification_process = exec_program(notification_args, NULL);
    }

    bool App::is_open() const {
        return ui->is_visible();
    }

    RecordingStatus App::get_recording_status() const {
        return recording_status;
    }

    bool App::is_recording_paused() const {
        return recording_status == RecordingStatus::RECORD && paused;
    }

    bool App::should_exit(std::string &reason) const {
        reason.clear();
        if(do_exit)
            reason = exit_reason;
        return do_exit;
    }

    void App::exit(std::string_view reason) {
        do_exit = true;
        exit_reason = reason;
    }

    void App::go_back_to_old_ui() {
        const bool inside_flatpak = getenv("FLATPAK_ID") != NULL;
        exit(inside_flatpak ? "back-to-old-ui" : "exit");
    }

    void App::cancel_region_selection() {
        if(region_selector)
            region_selector->cancel();
    }

    const Config& App::get_config() const {
        return config;
    }

    Config& App::get_config() {
        return config;
    }

    const GsrInfo& App::get_gsr_info() const {
        return gsr_info;
    }

    const std::string& App::get_resources_path() const {
        return resources_path;
    }

    egl_functions App::get_egl_functions() const {
        return egl_funcs;
    }

    Display* App::get_x11_display() const {
        return x11_dpy;
    }

    struct wl_display* App::get_wayland_display() const {
        return wayland_dpy;
    }

    CursorTracker* App::get_cursor_tracker() const {
        return cursor_tracker.get();
    }

    bool App::forward_event_to_global_hotkeys(mgl::Event &event) {
        return !global_hotkeys || global_hotkeys->on_event(event);
    }

    CaptureStatus App::get_capture_status() {
        CaptureStatus status;
        status.recording_status = recording_status;
        status.paused = paused;
        status.stopping = is_gpu_screen_recorder_process_slow_to_stop();
        status.recording_in_session = replay_recording;
        status.replay_time_seconds = current_recording_config.replay_config.replay_time;
        if(status.is_replay_active())
            status.replay_buffer_seconds = get_replay_buffer_duration_seconds();
        if(status.is_recording_active())
            status.recording_seconds = get_recording_duration_seconds();
        if(status.is_streaming_active())
            status.streaming_seconds = streaming_duration_clock.get_elapsed_time_seconds();
        return status;
    }

    bool App::supports_window_title() const {
        return window_title_supported;
    }

    void App::reload_config() {
        const SupportedCaptureOptions capture_options = get_supported_capture_options(gsr_info);
        std::optional<Config> new_config = read_config(capture_options);
        if(new_config)
            config = std::move(new_config.value());
    }

    void App::unbind_all_keyboard_hotkeys() {
        if(global_hotkeys)
            global_hotkeys->unbind_all_keys();
    }

    void App::rebind_all_keyboard_hotkeys() {
        unbind_all_keyboard_hotkeys();
        if(global_hotkeys)
            bind_keyboard_hotkeys(global_hotkeys.get(), this, on_region_selected != nullptr);
    }

    void App::unbind_all_joystick_hotkeys() {
    }

    void App::recreate_joystick_hotkeys(std::string_view hotkey_enable_option) {
        global_hotkeys_js.reset();
        (void)hotkey_enable_option;
    }

    void App::rebind_all_joystick_hotkeys() {
    }

    void App::set_notification_speed(NotificationSpeed notification_speed) {
        switch(notification_speed) {
            case NotificationSpeed::SLOW:
                notification_duration_multiplier = 2.0;
                break;
            case NotificationSpeed::NORMAL:
                notification_duration_multiplier = 1.0;
                break;
            case NotificationSpeed::FAST:
                notification_duration_multiplier = 0.3;
                break;
        }
    }

    void App::update_notification_process_status() {
        if(notification_process <= 0)
            return;

        if(!win32_process_try_wait(notification_process, nullptr))
            return;

        notification_process = -1;
    }

    static void string_replace_characters(char *str, const char *characters_to_replace, char new_character) {
        for(; *str != '\0'; ++str) {
            for(const char *p = characters_to_replace; *p != '\0'; ++p) {
                if(*str == *p)
                    *str = new_character;
            }
        }
    }

    static std::string to_duration_string(double duration_sec) {
        int seconds = ceil(duration_sec);

        const int hours = seconds / 60 / 60;
        seconds -= (hours * 60 * 60);

        const int minutes = seconds / 60;
        seconds -= (minutes * 60);

        std::string result;
        if(hours > 0) {
            if (Translation::instance().plural_numbers_are_complex()) {
                result += TRPF("%d hour", hours, hours);
            }
            else {
                if(hours == 1)
                    result += TRF("%d hour", hours);
                else
                    result += TRF("%d hours", hours);
            }
        }

        if(minutes > 0) {
            if(!result.empty())
                result += " ";

            if (Translation::instance().plural_numbers_are_complex()) {
                result += TRPF("%d minute", minutes, minutes);
            }
            else {
                if(minutes == 1)
                    result += TRF("%d minute", minutes);
                else
                    result += TRF("%d minutes", minutes);
            }
        }

        if(seconds > 0 || (hours == 0 && minutes == 0)) {
            if(!result.empty())
                result += " ";

            if (Translation::instance().plural_numbers_are_complex()) {
                result += TRPF("%d second", seconds, seconds);
            }
            else {
                if(seconds == 1)
                    result += TRF("%d second", seconds);
                else
                    result += TRF("%d seconds", seconds);
            }
        }

        return result;
    }

    double App::get_replay_buffer_duration_seconds() {
        return std::min(replay_duration_clock.get_elapsed_time_seconds(), (double)current_recording_config.replay_config.replay_time);
    }

    double App::get_recording_duration_seconds() {
        return recording_duration_clock.get_elapsed_time_seconds() - paused_total_time_seconds - (paused ? paused_clock.get_elapsed_time_seconds() : 0.0);
    }

    double App::get_time_passed_in_replay_buffer_seconds() {
        double replay_duration_sec = replay_saved_duration_sec;
        if(replay_duration_sec > current_recording_config.replay_config.replay_time)
            replay_duration_sec = current_recording_config.replay_config.replay_time;
        if(replay_save_duration_min > 0 && replay_duration_sec > replay_save_duration_min * 60)
            replay_duration_sec = replay_save_duration_min * 60;
        return replay_duration_sec;
    }

    static Clipboard::FileType filename_to_clipboard_file_type(const std::string &filename) {
        if(ends_with(filename, ".jpg") || ends_with(filename, ".jpeg"))
            return Clipboard::FileType::JPG;
        else if(ends_with(filename, ".png"))
            return Clipboard::FileType::PNG;
        assert(false);
        return Clipboard::FileType::PNG;
    }

    // Returns true if the process (or one of its parent processes) is a game.
    // This is checked by gsr-game-tracker on the host, since the process ids are host process ids
    static bool is_game_process_tree_pid(pid_t pid) {
        const std::string pid_str = std::to_string(pid);
        std::string output;
        const std::string tracker_path = win32_resolve_tool_path("gsr-game-tracker");
        const char *args[] = { tracker_path.c_str(), "--check-pid", pid_str.c_str(), NULL };
        return exec_program_get_stdout(args, output, false) == 0;
    }

    // Returns an empty string if the focused window doesn't belong to a game
    std::string App::get_focused_game_name(const FocusedWindow &focused_window) {
        if(!game_running || focused_window.pid <= 0 || !is_game_process_tree_pid(focused_window.pid))
            return "";

        // Games that aren't steam games don't have a name, so the focused window title is used instead
        if(tracked_game_name.empty())
            tracked_game_name = focused_window.title;
        return tracked_game_name;
    }

    static std::string sanitize_application_name(const std::string &app_name) {
        std::string name = strip(window_title_utf8_sanitize(app_name.c_str(), app_name.size()));
        truncate_string_bytes(name, max_game_name_size_bytes);
        return strip(name);
    }

    static std::string application_name_to_filename(const std::string &app_name) {
        std::string filename = sanitize_application_name(app_name);
        // Windows doesn't like these characters, and linux doesn't like "/", which is included there as well
        string_replace_characters(filename.data(), "<>:\"/\\|?*", ' ');
        filename = strip(filename);
        // "." and ".." would refer to the save directory itself when saving in the game folder
        if(filename == "." || filename == "..")
            filename.clear();
        return filename;
    }

    static std::string get_captured_application_folder_name(const std::string &option, const std::string &focused_game_name, const std::string &focused_window_title) {
        if(option == "yes_only_games") {
            std::string name = application_name_to_filename(focused_game_name);
            if(name.empty())
                name = "Desktop";
            return name;
        }

        if(option != "yes")
            return "";

        std::string name = application_name_to_filename(focused_game_name.empty() ? focused_window_title : focused_game_name);
        if(name.empty())
            name = "Desktop";
        return name;
    }

    static std::string get_captured_application_name(const std::string &option, const std::string &focused_game_name, const std::string &focused_window_title) {
        if(option == "yes_only_games")
            return application_name_to_filename(focused_game_name);

        if(option != "yes")
            return "";

        std::string name = application_name_to_filename(focused_game_name.empty() ? focused_window_title : focused_game_name);
        if(name.empty())
            name = "Desktop";
        return name;
    }

    void App::rename_file_to_game_name(std::string &filepath, const std::string &game_name) {
        if(game_name.empty())
            return;

        const std::string filename = filepath_get_filename(filepath.c_str());
        std::string new_filepath = filepath_get_directory(filepath.c_str()) + "/" + game_name + " - " + get_date_str(true) + filepath_get_file_extension(filename);
        if(MoveFileExW(win32_utf8_to_wide(filepath).c_str(), win32_utf8_to_wide(new_filepath).c_str(), MOVEFILE_REPLACE_EXISTING) != 0)
            filepath = std::move(new_filepath);
    }

    void App::save_video_in_current_game_directory(std::string &video_filepath, const std::string &game_name, NotificationType notification_type) {
        const std::string video_filename = filepath_get_filename(video_filepath.c_str());
        std::string focused_window_name = game_name;

        std::string video_directory = filepath_get_directory(video_filepath.c_str()) + "/" + focused_window_name;
        create_directory_recursive(video_directory.data());

        const std::string new_video_filepath = video_directory + "/" + video_filename;
        if(MoveFileExW(win32_utf8_to_wide(video_filepath).c_str(), win32_utf8_to_wide(new_video_filepath).c_str(), MOVEFILE_REPLACE_EXISTING) != 0)
            video_filepath = new_video_filepath;

        truncate_string(focused_window_name, 40);
        const char *capture_target = nullptr;
        char msg[512];

        switch(notification_type) {
            case NotificationType::RECORD: {
                if(!config.record_config.record_options.show_notifications)
                    return;

                const std::string duration_str = to_duration_string(get_recording_duration_seconds());
                snprintf(msg, sizeof(msg), TR("Saved a %s recording of %s to \"%s\""),
                    duration_str.c_str(),
                    capture_target_get_notification_name(x11_dpy, recording_capture_target.c_str(), true).c_str(), focused_window_name.c_str());
                capture_target = recording_capture_target.c_str();
                break;
            }
            case NotificationType::REPLAY: {
                if(!config.replay_config.record_options.show_notifications)
                    return;

                const std::string duration_str = to_duration_string(get_time_passed_in_replay_buffer_seconds());
                snprintf(msg, sizeof(msg), TR("Saved a %s replay of %s to \"%s\""),
                    duration_str.c_str(),
                    capture_target_get_notification_name(x11_dpy, recording_capture_target.c_str(), true).c_str(), focused_window_name.c_str());
                capture_target = recording_capture_target.c_str();
                break;
            }
            case NotificationType::SCREENSHOT: {
                if(!config.screenshot_config.show_notifications)
                    return;

                snprintf(msg, sizeof(msg), TR("Saved a screenshot of %s to \"%s\""),
                    capture_target_get_notification_name(x11_dpy, screenshot_capture_target.c_str(), true).c_str(), focused_window_name.c_str());
                capture_target = screenshot_capture_target.c_str();
                break;
            }
            case NotificationType::NONE:
            case NotificationType::STREAM:
            case NotificationType::NOTICE:
            case NotificationType::VIDEO_EDITOR:
                break;
        }
        show_notification(msg, notification_timeout_seconds, mgl::Color(255, 255, 255), get_color_theme().tint_color, notification_type, capture_target);
    }

    static bool organizes_captured_files(const std::string &organize_into_folders, const std::string &name_after_captured_application) {
        return organize_into_folders != "no" || name_after_captured_application != "no";
    }

    CapturedApplication App::get_captured_application() {
        const FocusedWindow focused_window = desktop_environment->get_focused_window();
        return { focused_window.title, get_focused_game_name(focused_window) };
    }

    // Returns true if the file was moved into a game folder, in which case a notification has already been shown
    bool App::organize_captured_file(std::string &filepath, const CapturedApplication &captured_application, const std::string &organize_into_folders, const std::string &name_after_captured_application, NotificationType notification_type) {
        const std::string folder_name = get_captured_application_folder_name(organize_into_folders, captured_application.game_name, captured_application.window_title);
        const std::string file_game_name = get_captured_application_name(name_after_captured_application, captured_application.game_name, captured_application.window_title);

        rename_file_to_game_name(filepath, file_game_name);

        if(folder_name.empty())
            return false;

        save_video_in_current_game_directory(filepath, folder_name, notification_type);
        return true;
    }

    bool App::save_recorded_video(std::string &filepath, RecordedVideoType type, const std::string &organize_into_folders, const std::string &name_after_captured_application, NotificationType notification_type) {
        const CapturedApplication captured_application = get_captured_application();
        const bool saved_in_game_folder = organize_captured_file(filepath, captured_application, organize_into_folders, name_after_captured_application, notification_type);
        add_recorded_video(type, filepath, sanitize_application_name(captured_application.game_name), get_tool_path("gsr-video-metadata"));
        return saved_in_game_folder;
    }

    static void run_custom_script(const std::string &custom_script, std::initializer_list<const char*> script_args) {
        if(strip(custom_script).empty())
            return;

        std::string cmd = strip(custom_script);
        if(!cmd.empty() && cmd.front() != '"' && cmd.find(' ') != std::string::npos) {
            std::wstring wpath = win32_utf8_to_wide(cmd);
            DWORD attrs = GetFileAttributesW(wpath.c_str());
            if(attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY))
                cmd = "\"" + cmd + "\"";
        }
        for(const char *arg : script_args) {
            cmd += " \"";
            if(arg) cmd += arg;
            cmd += "\"";
        }
        const char *args[] = { "cmd.exe", "/C", cmd.c_str(), nullptr };
        exec_program_on_host_daemonized(args);
    }

    void App::on_replay_saved(const char *replay_saved_filepath) {
        replay_save_show_notification = false;

        std::string filepath = replay_saved_filepath;
        const bool saved_in_game_folder = save_recorded_video(filepath, RecordedVideoType::REPLAY, config.replay_config.organize_into_folders, config.replay_config.name_after_captured_application, NotificationType::REPLAY);
        if(!saved_in_game_folder && config.replay_config.record_options.show_notifications) {
            const std::string duration_str = to_duration_string(get_time_passed_in_replay_buffer_seconds());

            char msg[512];
            snprintf(msg, sizeof(msg), TR("Saved a %s replay of %s"),
                duration_str.c_str(),
                capture_target_get_notification_name(x11_dpy, recording_capture_target.c_str(), true).c_str());
            show_notification(msg, notification_timeout_seconds, mgl::Color(255, 255, 255), get_color_theme().tint_color, NotificationType::REPLAY, recording_capture_target.c_str());
        }

        if(config.replay_config.save_video_to_clipboard)
            copy_video_to_clipboard(filepath);

        run_custom_script(config.replay_config.custom_script, { filepath.c_str(), "replay" });
    }

    void App::process_gsr_game_tracker_output() {
        if(gsr_game_tracker_process_output_fd >= 0) {
            win32_read_pipe_lines(gsr_game_tracker_process_output_fd, gsr_game_tracker_output_buf, [this](std::string &line_str) {
                const char *line = line_str.c_str();
                if(strncmp(line, "Game launched", 13) == 0) {
                    game_tracker_status_updated_start_time = gsr::get_frame_start_time_seconds();
                    game_replay_action = GameReplayAction::START;
                    game_running = true;
                    tracked_game_name.clear();

                    int name_offset = 0;
                    sscanf(line + 13, " %*d %n", &name_offset);
                    if(name_offset > 0) {
                        tracked_game_name = line + 13 + name_offset;
                        while(!tracked_game_name.empty() && (tracked_game_name.back() == '\n' || tracked_game_name.back() == '\r'))
                            tracked_game_name.pop_back();
                    }
                } else if(strncmp(line, "Game exited", 11) == 0) {
                    game_tracker_status_updated_start_time = gsr::get_frame_start_time_seconds();
                    game_replay_action = GameReplayAction::STOP;
                    game_running = false;
                    tracked_game_name.clear();
                }
            });
        }
    }

    void App::process_gsr_output() {
        if(replay_save_show_notification && gsr::get_frame_start_time_seconds() - replay_save_time >= saving_notification_timeout_seconds) {
            replay_save_show_notification = false;
            if(config.replay_config.record_options.show_notifications)
                show_notification(TR("Saving replay, this might take some time"), notification_timeout_seconds, mgl::Color(255, 255, 255), get_color_theme().tint_color, NotificationType::REPLAY);
        }

        if(gpu_screen_recorder_process_output_fd >= 0) {
            win32_read_pipe_lines(gpu_screen_recorder_process_output_fd, gsr_output_buf, [this](std::string &line_str) {
                process_gsr_output_line(line_str.data());
            });
        }
    }

    void App::process_remaining_replay_recording_output() {
        if(gpu_screen_recorder_process_output_fd < 0)
            return;
        win32_read_pipe_lines(gpu_screen_recorder_process_output_fd, gsr_output_buf, [this](std::string &line_str) {
            if(replay_recording)
                process_gsr_output_line(line_str.data());
        });
    }

    void App::process_gsr_output_line(char *line) {
        int line_len = strlen(line);
        if(line_len == 0)
            return;

        if(line[line_len - 1] == '\n') {
            line[line_len - 1] = '\0';
            line_len -= 1;
        }

        const std::string_view line_view{line, (size_t)line_len};
        if(starts_with(line_view, "gsr error: ")) {
            //show_notification(line + 11, notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), recording_status_to_notification_type(recording_status), nullptr, NotificationLevel::ERROR);
            if(replay_recording && ends_with(line_view, "recording")) {
                std::string dummy;
                on_stop_recording(1, dummy);
            } else if(recording_status == RecordingStatus::REPLAY && ends_with(line_view, "replay")) {
                show_notification(TR("Failed to save replay, make sure the replay save directory is mounted and writable"), notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), NotificationType::REPLAY, nullptr, NotificationLevel::ERROR);
                replay_save_show_notification = false;
            }
            return;
        }

        const std::string video_filepath = filepath_get_filename(line);
        if(replay_recording && starts_with(video_filepath, "Video_")) {
            record_filepath = line;
            on_stop_recording(0, record_filepath);
            return;
        }

        switch(recording_status) {
            case RecordingStatus::NONE:
                break;
            case RecordingStatus::REPLAY:
                on_replay_saved(line);
                break;
            case RecordingStatus::RECORD:
                break;
            case RecordingStatus::STREAM:
                break;
        }
    }

    void App::on_gsr_process_error(int exit_code, NotificationType notification_type) {
        fprintf(stderr, "Warning: gpu-screen-recorder (%d) exited with exit status %d\n", (int)gpu_screen_recorder_process, exit_code);
        if(exit_code == 50) {
            show_notification(TR("Desktop portal capture failed. Either you canceled the desktop portal or your Wayland compositor doesn't support desktop portal capture or it's incorrectly setup on your system."), notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), notification_type, nullptr, NotificationLevel::ERROR);
        } else if(exit_code == 51) {
            show_notification(TR("Monitor capture failed. The monitor you are trying to capture is invalid. Please validate your capture settings."), notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), notification_type, nullptr, NotificationLevel::ERROR);
        } else if(exit_code == 52) {
            show_notification(TR("Capture failed. Neither H264, HEVC nor AV1 video codecs are supported on your system or you are trying to capture at a resolution higher than your system supports for each video codec."), 10.0, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), notification_type, nullptr, NotificationLevel::ERROR);
        } else if(exit_code == 53) {
            show_notification(TR("Capture failed. Your system doesn't support the resolution you are trying to record at with the video codec you have chosen. Change capture resolution or video codec and try again. Note: AV1 supports the highest resolution, then HEVC and then H264."), 10.0, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), notification_type, nullptr, NotificationLevel::ERROR);
        } else if(exit_code == 54) {
            show_notification(TR("Capture failed. Your system doesn't support the video codec you have chosen. Change video codec and try again."), notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), notification_type, nullptr, NotificationLevel::ERROR);
        } else if(exit_code == 60) {
            show_notification(TR("Stopped capture because the user canceled the desktop portal"), notification_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), notification_type, nullptr, NotificationLevel::ERROR);
        } else {
            const char *prefix = "";
            switch(notification_type) {
                case NotificationType::NONE:
                case NotificationType::NOTICE:
                case NotificationType::VIDEO_EDITOR:
                    break;
                case NotificationType::SCREENSHOT:
                    prefix = TR("Failed to take a screenshot");
                    break;
                case NotificationType::RECORD:
                    prefix = TR("Failed to start/save recording");
                    break;
                case NotificationType::REPLAY:
                    prefix = TR("Replay stopped because of an error");
                    break;
                case NotificationType::STREAM:
                    prefix = TR("Streaming stopped because of an error");
                    break;
            }

            char msg[256];
            snprintf(msg, sizeof(msg), TR("%s. Verify if settings are correct"), prefix);
            show_notification(msg, notification_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), notification_type, nullptr, NotificationLevel::ERROR);
        }
    }

    void App::update_gsr_process_status() {
        if(gpu_screen_recorder_process <= 0)
            return;

        int exit_code = -1;
        if(!win32_process_try_wait(gpu_screen_recorder_process, &exit_code))
            return;
        if(!gsr_ipc_socket_path.empty()) {
            DeleteFileW(win32_utf8_to_wide(gsr_ipc_socket_path).c_str());
            gsr_ipc_socket_path.clear();
        }

        process_remaining_replay_recording_output();
        close_gpu_screen_recorder_output();

        const bool stop_requested = gpu_screen_recorder_process_stop_requested;
        gpu_screen_recorder_process_stop_requested = false;

        switch(recording_status) {
            case RecordingStatus::NONE:
                break;
            case RecordingStatus::REPLAY: {
                replay_save_duration_min = 0;
                replay_recording = false;
                if(stop_requested)
                    replay_launched_manually = false;

                if(exit_code == 0) {
                    if(config.replay_config.record_options.show_notifications && !replay_suspension.record_start)
                        show_notification(TR("Replay stopped"), short_notification_timeout_seconds, mgl::Color(255, 255, 255), get_color_theme().tint_color, NotificationType::REPLAY);
                } else {
                    on_gsr_process_error(exit_code, NotificationType::REPLAY);
                }

                break;
            }
            case RecordingStatus::RECORD: {
                on_stop_recording(exit_code, record_filepath);
                break;
            }
            case RecordingStatus::STREAM: {
                replay_recording = false;
                if(exit_code == 0) {
                    if(config.streaming_config.record_options.show_notifications)
                        show_notification(TR("Streaming has stopped"), short_notification_timeout_seconds, mgl::Color(255, 255, 255), get_color_theme().tint_color, NotificationType::STREAM);
                } else {
                    on_gsr_process_error(exit_code, NotificationType::STREAM);
                }
                break;
            }
        }

        gpu_screen_recorder_process = -1;
        recording_status = RecordingStatus::NONE;
        update_upause_status();
        record_filepath.clear();
        if(!stop_requested)
            replay_launched_manually = true;
    }

    void App::update_gsr_screenshot_process_status() {
        if(gpu_screen_recorder_screenshot_process <= 0)
            return;

        int exit_code = -1;
        if(!win32_process_try_wait(gpu_screen_recorder_screenshot_process, &exit_code))
            return;

        if(exit_code == 0) {
            const ScreenshotConfig &screenshot_config = config.screenshot_config;
            const bool saved_in_game_folder = screenshot_config.save_screenshot_to_disk
                && organizes_captured_files(screenshot_config.organize_into_folders, screenshot_config.name_after_captured_application)
                && organize_captured_file(screenshot_filepath, get_captured_application(), screenshot_config.organize_into_folders, screenshot_config.name_after_captured_application, NotificationType::SCREENSHOT);
            if(!saved_in_game_folder && config.screenshot_config.show_notifications) {
                char msg[512];
                snprintf(msg, sizeof(msg), TR("Saved a screenshot of %s"), capture_target_get_notification_name(x11_dpy, screenshot_capture_target.c_str(), true).c_str());
                show_notification(msg, notification_timeout_seconds, mgl::Color(255, 255, 255), get_color_theme().tint_color, NotificationType::SCREENSHOT, screenshot_capture_target.c_str());
            }

            if(config.screenshot_config.save_screenshot_to_clipboard && clipboard)
                clipboard->set_current_file(screenshot_filepath, filename_to_clipboard_file_type(screenshot_filepath));

            run_custom_script(config.screenshot_config.custom_script, { screenshot_filepath.c_str() });
        } else {
            fprintf(stderr, "Warning: gpu-screen-recorder (%d) exited with exit status %d\n", (int)gpu_screen_recorder_screenshot_process, exit_code);
            show_notification(TR("Failed to take a screenshot. Verify if settings are correct"), notification_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), NotificationType::SCREENSHOT, nullptr, NotificationLevel::ERROR);
        }

        gpu_screen_recorder_screenshot_process = -1;
    }

    void App::replay_status_update_status() {
        const double frame_start_time_seconds = gsr::get_frame_start_time_seconds();
        if(frame_start_time_seconds - replay_status_update_time < replay_status_update_check_timeout_seconds)
            return;

        replay_status_update_time = frame_start_time_seconds;
        update_power_supply_status();
        update_replay_program_startup_status();
    }

    // TODO: Instead of checking power supply status periodically listen to power supply event
    void App::update_power_supply_status() {
        if(replay_startup_mode == ReplayStartupMode::DONT_TURN_ON_AUTOMATICALLY)
            return;

        SYSTEM_POWER_STATUS sps;
        if(GetSystemPowerStatus(&sps))
            power_supply_connected = (sps.ACLineStatus != 0);
        else
            power_supply_connected = true;
    }

    bool App::replay_program_autostart_capture_options_available() {
        return are_all_audio_tracks_available_to_capture(config.replay_config.record_options.audio_tracks_list) && is_webcam_available_to_capture(config.replay_config.record_options);
    }

    void App::update_replay_program_startup_status() {
        if(replay_startup_mode != ReplayStartupMode::TURN_ON_AT_SYSTEM_STARTUP || gpu_screen_recorder_process_stop_requested)
            return;

        if(config.replay_config.only_start_replay_if_power_supply_connected) {
            if(recording_status == RecordingStatus::NONE) {
                if(replay_program_autostart_capture_options_available() || replay_launched_once) {
                    const bool power_supply_connected_status_changed = power_supply_connected != replay_program_startup_power_supply_connected;
                    replay_program_startup_power_supply_connected = power_supply_connected;

                    if(power_supply_connected_status_changed && power_supply_connected)
                        on_press_start_replay(false, false);
                }
            } else if(recording_status == RecordingStatus::REPLAY) {
                const bool power_supply_connected_status_changed = power_supply_connected != replay_program_startup_power_supply_connected;
                replay_program_startup_power_supply_connected = power_supply_connected;

                if(power_supply_connected_status_changed && !power_supply_connected && !replay_launched_manually)
                    on_press_start_replay(false, false);
            }
        } else {
            if(recording_status == RecordingStatus::NONE && !replay_launched_once) {
                if(replay_program_autostart_capture_options_available())
                    on_press_start_replay(false, false);
            }
        }
    }

    void App::update_gsr_game_tracker_replay_status() {
        if(replay_startup_mode != ReplayStartupMode::TURN_ON_AT_GAME_LAUNCH)
            return;

        if(gsr::get_frame_start_time_seconds() - game_tracker_status_updated_start_time < game_tracker_status_check_timeout_seconds)
            return;

        if(gpu_screen_recorder_process_stop_requested)
            return;

        const bool power_supply_allows_start = !config.replay_config.only_start_replay_if_power_supply_connected || power_supply_connected;
        const bool power_supply_disconnected = config.replay_config.only_start_replay_if_power_supply_connected && !power_supply_connected;

        if(replay_launched_manually)
            game_replay_action = GameReplayAction::IDLE;

        if(recording_status == RecordingStatus::NONE && game_replay_action == GameReplayAction::START && power_supply_allows_start) {
            on_press_start_replay(false, false);
        } else if(recording_status == RecordingStatus::REPLAY && (game_replay_action == GameReplayAction::STOP || power_supply_disconnected)) {
            on_press_start_replay(false, false);
        }

        game_replay_action = GameReplayAction::IDLE;
    }

    void App::suspend_replay_and_start_recording(PendingRecordStart record_start) {
        replay_suspension.record_start = std::move(record_start);
        replay_suspension.resume_pending = true;
        replay_suspension.replay_launched_manually = replay_launched_manually;
        request_gpu_screen_recorder_process_stop();
    }

    void App::update_replay_suspension() {
        if(gpu_screen_recorder_process > 0 || region_selector->is_started())
            return;

        if(replay_suspension.record_start) {
            const PendingRecordStart record_start = std::move(*replay_suspension.record_start);
            replay_suspension.record_start.reset();

            capture_selection = record_start.capture_selection;
            start_recording_process(record_start.record_area_option, record_start.capture_target, record_start.force_type);
            if(recording_status == RecordingStatus::RECORD)
                return;
        }

        if(replay_suspension.resume_pending) {
            replay_suspension.resume_pending = false;
            resume_suspended_replay();
        }
    }

    static bool capture_selection_matches_area_option(const CaptureSelection &capture_selection, const std::string &capture_area_option) {
        if(capture_area_option == "region")
            return capture_selection.type == RegionSelector::SelectionType::REGION;
        else if(capture_area_option == "window")
            return capture_selection.type == RegionSelector::SelectionType::WINDOW;
        else
            return true;
    }

    void App::resume_suspended_replay() {
        const bool power_supply_allows_resume = !config.replay_config.only_start_replay_if_power_supply_connected || power_supply_connected;
        const bool game_allows_resume = replay_startup_mode != ReplayStartupMode::TURN_ON_AT_GAME_LAUNCH || game_running;
        if(!replay_suspension.replay_launched_manually && !(power_supply_allows_resume && game_allows_resume))
            return;

        capture_selection = replay_suspension.replay_capture_selection;
        const bool finished_selection = capture_selection_matches_area_option(capture_selection, config.replay_config.record_options.record_area_option);
        on_press_start_replay(true, finished_selection, replay_suspension.replay_launched_manually);
    }

    void App::on_stop_recording(int exit_code, std::string &video_filepath) {
        if(recording_status == RecordingStatus::NONE)
            return;

        if(exit_code == 0) {
            const RecordedVideoType video_type = recording_status == RecordingStatus::STREAM ? RecordedVideoType::STREAM : RecordedVideoType::REGULAR;
            const bool saved_in_game_folder = save_recorded_video(video_filepath, video_type, config.record_config.organize_into_folders, config.record_config.name_after_captured_application, NotificationType::RECORD);
            if(!saved_in_game_folder && config.record_config.record_options.show_notifications) {
                const std::string duration_str = to_duration_string(get_recording_duration_seconds());

                char msg[512];
                snprintf(msg, sizeof(msg), TR("Saved a %s recording of %s"),
                    duration_str.c_str(),
                    capture_target_get_notification_name(x11_dpy, recording_capture_target.c_str(), true).c_str());
                show_notification(msg, notification_timeout_seconds, mgl::Color(255, 255, 255), get_color_theme().tint_color, NotificationType::RECORD, recording_capture_target.c_str());
            }

            if(config.record_config.save_video_to_clipboard)
                copy_video_to_clipboard(video_filepath);

            run_custom_script(config.record_config.custom_script, { video_filepath.c_str(), "regular" });
        } else {
            on_gsr_process_error(exit_code, NotificationType::RECORD);
        }

        replay_recording = false;
    }

    static std::string container_to_file_extension(const std::string &container) {
        if(container == "matroska")
            return "mkv";
        else if(container == "mpegts")
            return "ts";
        else if(container == "hls")
            return "m3u8";
        else
            return container;
    }

    static std::vector<std::string> create_audio_tracks_cli_args(const std::vector<AudioTrack> &audio_tracks, const GsrInfo &gsr_info) {
        std::vector<std::string> result;
        result.reserve(audio_tracks.size());

        for(const AudioTrack &audio_track : audio_tracks) {
            bool has_audio = false;
            std::string audio_track_merged;
            int num_app_audio = 0;

            if(!audio_track.name.empty())
                audio_track_merged = "name:" + audio_track.name;

            for(const std::string &audio_input_name : audio_track.audio_inputs) {
                std::string new_audio_input_name = audio_input_name;
                const bool is_app_audio = starts_with(new_audio_input_name, "app:");
                if(is_app_audio && !gsr_info.system_info.supports_app_audio)
                    continue;

                if(is_app_audio && audio_track.application_audio_invert)
                    new_audio_input_name.replace(0, 4, "app-inverse:");

                if(is_app_audio)
                    ++num_app_audio;

                if(!audio_track_merged.empty())
                    audio_track_merged += "|";

                audio_track_merged += new_audio_input_name;
                has_audio = true;
            }

            if(num_app_audio == 0 && audio_track.application_audio_invert) {
                if(!audio_track_merged.empty())
                    audio_track_merged += "|";

                audio_track_merged += "app-inverse:";
                has_audio = true;
            }

            if(has_audio)
                result.push_back(std::move(audio_track_merged));
        }

        return result;
    }

    void App::add_region_command(std::vector<const char*> &args, char *region_str, int region_str_size) {
        Region region = capture_selection.region;
        if(region.size.x <= 32 && region.size.y <= 32) {
            region.size.x = 0;
            region.size.y = 0;
        }
        snprintf(region_str, region_str_size, "%dx%d+%d+%d", region.size.x, region.size.y, region.pos.x, region.pos.y);
        args.push_back("-region");
        args.push_back(region_str);
    }

    void App::add_common_gpu_screen_recorder_args(
        std::vector<const char*> &args,
        const MainConfig &main_config,
        const RecordOptions &record_options,
        const std::vector<std::string> &audio_tracks,
        const std::string &video_bitrate,
        const char *region,
        char *region_str,
        int region_str_size,
        const std::string &region_area_option,
        RecordForceType force_type)
    {
        if(record_options.video_quality == "custom") {
            args.push_back("-bm");
            args.push_back("cbr");
            args.push_back("-q");
            args.push_back(video_bitrate.c_str());
        } else {
            args.push_back("-q");
            args.push_back(record_options.video_quality.c_str());
        }

        if(region_area_option == "focused" || record_options.change_video_resolution) {
            args.push_back("-s");
            args.push_back(region);
        }

        for(const std::string &audio_track : audio_tracks) {
            args.push_back("-a");
            args.push_back(audio_track.c_str());
        }

        if(force_type != RecordForceType::WINDOW) {
            args.push_back("-restore-portal-session");
            args.push_back("yes");
        }

        if(record_options.low_power_mode) {
            args.push_back("-low-power");
            args.push_back("yes");
        }

        if(main_config.exclude_metadata) {
            args.push_back("-exclude-metadata");
            args.push_back("yes");
        }

        if(region_area_option == "region")
            add_region_command(args, region_str, region_str_size);
    }

    static bool validate_capture_target(const std::string &capture_target, const SupportedCaptureOptions &capture_options) {
        if(capture_target == "window") {
            return capture_options.window;
        } else if(capture_target == "focused") {
            return capture_options.focused;
        } else if(capture_target == "region") {
            return capture_options.region;
        } else if(capture_target == "portal") {
            return capture_options.portal;
        } else if(capture_target == "focused_monitor") {
            return !capture_options.monitors.empty();
        } else {
            for(const GsrMonitor &monitor : capture_options.monitors) {
                if(capture_target == monitor.name)
                    return true;
            }
            return false;
        }
    }

    std::string App::get_capture_target(const std::string &capture_target, const SupportedCaptureOptions &capture_options) {
        if(capture_target == "window") {
            return std::to_string(capture_selection.window);
        } else if(capture_target == "focused_monitor") {
            return capture_options.monitors.empty() ? "" : "focused_monitor";
        } else {
            return capture_target;
        }
    }

    void App::prepare_gsr_output_for_reading() {
        gsr_output_buf.clear();
    }

    void App::on_press_save_replay() {
        if(recording_status != RecordingStatus::REPLAY || !is_gpu_screen_recorder_process_running())
            return;

        replay_save_duration_min = 0;
        replay_save_show_notification = true;
        replay_save_time = gsr::get_frame_start_time_seconds();
        replay_saved_duration_sec = replay_duration_clock.get_elapsed_time_seconds();
        if(replay_restart_on_save)
            replay_duration_clock.restart();

        win32_gsr_ipc_send_async(gsr_ipc_socket_path, "save-replay");
    }

    void App::on_press_save_replay_1_min_replay() {
        if(recording_status != RecordingStatus::REPLAY || !is_gpu_screen_recorder_process_running())
            return;

        if(current_recording_config.replay_config.replay_time < 60)
            return;

        replay_save_duration_min = 1;
        replay_save_show_notification = true;
        replay_save_time = gsr::get_frame_start_time_seconds();
        replay_saved_duration_sec = replay_duration_clock.get_elapsed_time_seconds();
        win32_gsr_ipc_send_async(gsr_ipc_socket_path, "save-replay", "{\"seconds\":60}");
    }

    void App::on_press_save_replay_10_min_replay() {
        if(recording_status != RecordingStatus::REPLAY || !is_gpu_screen_recorder_process_running())
            return;

        if(current_recording_config.replay_config.replay_time < 60 * 10)
            return;

        replay_save_duration_min = 10;
        replay_save_show_notification = true;
        replay_save_time = gsr::get_frame_start_time_seconds();
        replay_saved_duration_sec = replay_duration_clock.get_elapsed_time_seconds();
        win32_gsr_ipc_send_async(gsr_ipc_socket_path, "save-replay", "{\"seconds\":600}");
    }

    static const char* change_container_if_codec_not_supported(const char *video_codec, const char *container) {
        // gpu-screen-recorder falls back to a whip (webrtc) compatible video codec automatically
        if(strcmp(container, "whip") == 0)
            return container;

        if(strcmp(video_codec, "vp8") == 0 || strcmp(video_codec, "vp9") == 0) {
            if(strcmp(container, "webm") != 0 && strcmp(container, "matroska") != 0) {
                fprintf(stderr, "Warning: container '%s' is not compatible with video codec '%s', using webm container instead\n", container, video_codec);
                return "webm";
            }
        } else if(strcmp(container, "webm") == 0) {
            fprintf(stderr, "Warning: container webm is not compatible with video codec '%s', using mp4 container instead\n",  video_codec);
            return "mp4";
        }
        return container;
    }

    static void choose_video_codec_and_container_with_fallback(const char **video_codec, const char **container, const char **encoder) {
        *encoder = "gpu";
        if(strcmp(*video_codec, "h264_software") == 0) {
            *video_codec = "h264";
            *encoder = "cpu";
        }
        *container = change_container_if_codec_not_supported(*video_codec, *container);

        // if(record_options.enable_vulkan_video_encoding && strcmp(*encoder, "gpu") == 0) {
        //     if(strcmp(*video_codec, "auto") == 0)
        //         *video_codec = "h264_vulkan";
        //     else if(strcmp(*video_codec, "h264") == 0)
        //         *video_codec = "h264_vulkan";
        //     else if(strcmp(*video_codec, "hevc") == 0)
        //         *video_codec = "hevc_vulkan";
        //     else if(strcmp(*video_codec, "hevc_hdr") == 0)
        //         *video_codec = "hevc_hdr_vulkan";
        //     else if(strcmp(*video_codec, "hevc_10bit") == 0)
        //         *video_codec = "hevc_10bit_vulkan";
        //     else if(strcmp(*video_codec, "av1") == 0)
        //         *video_codec = "av1_vulkan";
        //     else if(strcmp(*video_codec, "av1_hdr") == 0)
        //         *video_codec = "av1_hdr_vulkan";
        //     else if(strcmp(*video_codec, "av1_10bit") == 0)
        //         *video_codec = "av1_10bit_vulkan";
        // }
    }

    static std::string get_framerate_mode_validate(const RecordOptions &record_options, const GsrInfo &gsr_info) {
        (void)gsr_info;
        std::string framerate_mode = record_options.framerate_mode;
        if(framerate_mode == "auto")
            framerate_mode = "vfr";
        return framerate_mode;
    }

    struct CameraAlignment {
        std::string halign;
        std::string valign;
        mgl::vec2i pos;
    };

    static CameraAlignment position_to_alignment(mgl::vec2i pos, mgl::vec2i size) {
        const mgl::vec2i pos_overflow = mgl::vec2i(100, 100) - (pos + size);
        if(pos_overflow.x < 0)
            pos.x += pos_overflow.x;
        if(pos_overflow.y < 0)
            pos.y += pos_overflow.y;

        if(pos.x < 0)
            pos.x = 0;
        if(pos.y < 0)
            pos.y = 0;

        CameraAlignment camera_alignment;
        const mgl::vec2i center = pos + size/2;

        if(center.x < 50) {
            camera_alignment.halign = "start";
            camera_alignment.pos.x = pos.x;
        } else {
            camera_alignment.halign = "end";
            camera_alignment.pos.x = -(100 - (pos.x + size.x));
        }

        if(center.y < 50) {
            camera_alignment.valign = "start";
            camera_alignment.pos.y = pos.y;
        } else {
            camera_alignment.valign = "end";
            camera_alignment.pos.y = -(100 - (pos.y + size.y));
        }

        return camera_alignment;
    }

    static std::string compose_capture_source_arg(const std::string &capture_target, const RecordOptions &record_options) {
        std::string capture_source_arg = capture_target;
        if(!record_options.webcam_source.empty()) {
            const mgl::vec2i webcam_size(record_options.webcam_width, record_options.webcam_height);
            const CameraAlignment camera_alignment = position_to_alignment(mgl::vec2i(record_options.webcam_x, record_options.webcam_y), webcam_size);

            capture_source_arg += "|" + record_options.webcam_source;
            capture_source_arg += ";halign=" + camera_alignment.halign;
            capture_source_arg += ";valign=" + camera_alignment.valign;
            capture_source_arg += ";x=" + std::to_string(camera_alignment.pos.x) + "%";
            capture_source_arg += ";y=" + std::to_string(camera_alignment.pos.y) + "%";
            capture_source_arg += ";width=" + std::to_string(webcam_size.x) + "%";
            capture_source_arg += ";height=" + std::to_string(webcam_size.y) + "%";
            capture_source_arg += ";pixfmt=" + record_options.webcam_video_format;
            capture_source_arg += ";camera_width=" + std::to_string(record_options.webcam_camera_width);
            capture_source_arg += ";camera_height=" + std::to_string(record_options.webcam_camera_height);
            capture_source_arg += ";camera_fps=" + std::to_string(record_options.webcam_camera_fps);
            if(record_options.webcam_flip_horizontally)
                capture_source_arg += ";hflip=true";
        }
        return capture_source_arg;
    }

    bool App::on_press_start_replay(bool disable_notification, bool finished_selection, bool launched_manually) {
        if(region_selector->is_started() || gpu_screen_recorder_process_stop_requested)
            return false;

        switch(recording_status) {
            case RecordingStatus::NONE:
            case RecordingStatus::REPLAY:
                break;
            case RecordingStatus::RECORD:
                show_notification(TR("Unable to start replay when recording. Stop recording before starting replay."), notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), NotificationType::RECORD, nullptr, NotificationLevel::ERROR);
                return false;
            case RecordingStatus::STREAM:
                show_notification(TR("Unable to start replay when streaming. Stop streaming before starting replay."), notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), NotificationType::STREAM, nullptr, NotificationLevel::ERROR);
                return false;
        }

        update_upause_status();
        replay_launched_manually = launched_manually;
        replay_launched_once = true;

        if(gpu_screen_recorder_process > 0) {
            request_gpu_screen_recorder_process_stop();
            return true;
        }

        close_gpu_screen_recorder_output();

        if(!finished_selection && start_capture_selection_if_needed(config.replay_config.record_options.record_area_option, [disable_notification, launched_manually, this]() {
            on_press_start_replay(disable_notification, true, launched_manually);
        }))
            return false;

        const SupportedCaptureOptions capture_options = get_supported_capture_options(gsr_info);
        recording_capture_target = get_capture_target(config.replay_config.record_options.record_area_option, capture_options);
        if(!validate_capture_target(config.replay_config.record_options.record_area_option, capture_options)) {
            char err_msg[256];
            snprintf(err_msg, sizeof(err_msg), TR("Failed to start replay, capture target \"%s\" is invalid. Please change capture target in settings"), recording_capture_target.c_str());
            show_notification(err_msg, notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), NotificationType::REPLAY, nullptr, NotificationLevel::ERROR);
            return false;
        }

        // TODO: Validate input, fallback to valid values
        const std::string fps = std::to_string(config.replay_config.record_options.fps);
        const std::string video_bitrate = std::to_string(config.replay_config.record_options.video_bitrate);
        const std::string output_directory = config.replay_config.save_directory;
        const std::vector<std::string> audio_tracks = create_audio_tracks_cli_args(config.replay_config.record_options.audio_tracks_list, gsr_info);
        const std::string framerate_mode = get_framerate_mode_validate(config.replay_config.record_options, gsr_info);
        const std::string replay_time = std::to_string(config.replay_config.replay_time);
        const char *container = config.replay_config.container.c_str();
        const char *video_codec = config.replay_config.record_options.video_codec.c_str();
        const char *encoder = "gpu";
        choose_video_codec_and_container_with_fallback(&video_codec, &container, &encoder);

        char size[64];
        size[0] = '\0';
        if(config.replay_config.record_options.record_area_option == "focused")
            snprintf(size, sizeof(size), "%dx%d", (int)config.replay_config.record_options.record_area_width, (int)config.replay_config.record_options.record_area_height);

        if(config.replay_config.record_options.record_area_option != "focused" && config.replay_config.record_options.change_video_resolution)
            snprintf(size, sizeof(size), "%dx%d", (int)config.replay_config.record_options.video_width, (int)config.replay_config.record_options.video_height);

        const std::string capture_source_arg = compose_capture_source_arg(recording_capture_target, config.replay_config.record_options);

        std::vector<const char*> args = {
            "gpu-screen-recorder", "-w", capture_source_arg.c_str(),
            "-c", container,
            "-ac", config.replay_config.record_options.audio_codec.c_str(),
            "-cursor", config.replay_config.record_options.record_cursor ? "yes" : "no",
            "-cr", config.replay_config.record_options.color_range.c_str(),
            "-pixfmt", config.replay_config.record_options.pixel_format.c_str(),
            "-fm", framerate_mode.c_str(),
            "-k", video_codec,
            "-encoder", encoder,
            "-f", fps.c_str(),
            "-r", replay_time.c_str(),
            "-v", "no",
            "-fallback-cpu-encoding", "yes",
            "-o", output_directory.c_str()
        };

        if(config.replay_config.restart_replay_on_save) {
            args.push_back("-restart-replay-on-save");
            args.push_back("yes");
            replay_restart_on_save = true;
        } else {
            replay_restart_on_save = false;
        }

        args.push_back("-replay-storage");
        args.push_back(config.replay_config.replay_storage.c_str());

        char region_str[128];
        add_common_gpu_screen_recorder_args(args, config.main_config, config.replay_config.record_options, audio_tracks, video_bitrate, size, region_str, sizeof(region_str), config.replay_config.record_options.record_area_option);

        args.push_back("-ro");
        args.push_back(config.record_config.save_directory.c_str());

        {
            std::string dir_copy = output_directory;
            create_directory_recursive(dir_copy.data());
            std::string rec_dir_copy = config.record_config.save_directory;
            create_directory_recursive(rec_dir_copy.data());
        }
        gsr_ipc_socket_path = win32_generate_gsr_ipc_socket_path();
        args.push_back("-ipc");
        args.push_back(gsr_ipc_socket_path.c_str());

        args.push_back(nullptr);

        current_recording_config = config;

        gpu_screen_recorder_process = exec_program(args.data(), &gpu_screen_recorder_process_output_fd);
        if(gpu_screen_recorder_process == -1) {
            show_notification(TR("Failed to launch gpu-screen-recorder to start replay"), notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), NotificationType::REPLAY, nullptr, NotificationLevel::ERROR);
            return false;
        } else {
            recording_status = RecordingStatus::REPLAY;
            replay_suspension.replay_capture_selection = capture_selection;
        }

        prepare_gsr_output_for_reading();

        // TODO: Start recording after this notification has disappeared to make sure it doesn't show up in the video.
        // Make clear to the user that the recording starts after the notification is gone.
        // Maybe have the option in notification to show timer until its getting hidden, then the notification can say:
        // Starting recording in 3...
        // 2...
        // 1...
        // TODO: Do not run this is a daemon. Instead get the pid and when launching another notification close the current notification
        // program and start another one. This can also be used to check when the notification has finished by checking with waitpid NOWAIT
        // to see when the program has exit.
        if(!disable_notification && config.replay_config.record_options.show_notifications) {
            char msg[256];
            snprintf(msg, sizeof(msg), TR("Started replaying %s"), capture_target_get_notification_name(x11_dpy, recording_capture_target.c_str(), false).c_str());
            show_notification(msg, short_notification_timeout_seconds, get_color_theme().tint_color, get_color_theme().tint_color, NotificationType::REPLAY, recording_capture_target.c_str());
        }

        if(config.replay_config.record_options.record_area_option == "portal")
            hide_next_frame_if_covering_screen();

        // TODO: This will be incorrect if the user uses portal capture, as capture wont start until the user has
        // selected what to capture and accepted it.
        replay_duration_clock.restart();
        return true;
    }

    void App::on_press_start_record(bool finished_selection, RecordForceType force_type) {
        if(region_selector->is_started() || gpu_screen_recorder_process_stop_requested)
            return;

        switch(recording_status) {
            case RecordingStatus::NONE:
                break;
            case RecordingStatus::RECORD: {
                if(gpu_screen_recorder_process > 0)
                    request_gpu_screen_recorder_process_stop();
                return;
            }
            case RecordingStatus::REPLAY: {
                if(gpu_screen_recorder_process <= 0)
                    return;

                if(!replay_recording) {
                    if(config.replay_config.suspend_replay_while_recording)
                        break;

                    if(force_type != RecordForceType::NONE) {
                        show_notification(TR("Unable to record a region or window when replay is turned on. Turn off replay or enable \"Suspend replay while recording\" in replay settings."), notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), NotificationType::REPLAY, nullptr, NotificationLevel::ERROR);
                        return;
                    }

                    if(config.record_config.record_options.show_notifications)
                        show_notification(TR("Started recording in the replay session"), short_notification_timeout_seconds, get_color_theme().tint_color, get_color_theme().tint_color, NotificationType::RECORD);

                    // TODO: This will be incorrect if the user uses portal capture, as capture wont start until the user has
                    // selected what to capture and accepted it.
                    recording_duration_clock.restart();
                    update_upause_status();
                }

                replay_recording = true;
                win32_gsr_ipc_send_async(gsr_ipc_socket_path, "toggle-replay-recording");
                return;
            }
            case RecordingStatus::STREAM: {
                return;
            }
        }

        std::string record_area_option;
        switch(force_type) {
            case RecordForceType::NONE:
                record_area_option = config.record_config.record_options.record_area_option;
                break;
            case RecordForceType::REGION:
                record_area_option = "region";
                break;
            case RecordForceType::WINDOW:
                record_area_option = "window";
                break;
        }

        if(!finished_selection && start_capture_selection_if_needed(record_area_option, [this, force_type]() {
            on_press_start_record(true, force_type);
        }))
            return;

        const SupportedCaptureOptions capture_options = get_supported_capture_options(gsr_info);
        std::string capture_target = get_capture_target(record_area_option, capture_options);
        if(!validate_capture_target(record_area_option, capture_options)) {
            char err_msg[256];
            snprintf(err_msg, sizeof(err_msg), TR("Failed to start recording, capture target \"%s\" is invalid. Please change capture target in settings"), capture_target.c_str());
            show_notification(err_msg, notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), NotificationType::RECORD, nullptr, NotificationLevel::ERROR);
            return;
        }

        if(recording_status == RecordingStatus::REPLAY) {
            suspend_replay_and_start_recording(PendingRecordStart{ force_type, std::move(record_area_option), std::move(capture_target), capture_selection });
            return;
        }

        start_recording_process(record_area_option, capture_target, force_type);
    }

    void App::start_recording_process(const std::string &record_area_option, const std::string &capture_target, RecordForceType force_type) {
        close_gpu_screen_recorder_output();
        update_upause_status();

        recording_capture_target = capture_target;
        record_filepath.clear();

        // TODO: Validate input, fallback to valid values
        const std::string fps = std::to_string(config.record_config.record_options.fps);
        const std::string video_bitrate = std::to_string(config.record_config.record_options.video_bitrate);
        const std::string output_file = config.record_config.save_directory + "/Video_" + get_date_str(false) + "." + container_to_file_extension(config.record_config.container.c_str());
        const std::vector<std::string> audio_tracks = create_audio_tracks_cli_args(config.record_config.record_options.audio_tracks_list, gsr_info);
        const std::string framerate_mode = get_framerate_mode_validate(config.record_config.record_options, gsr_info);
        const char *container = config.record_config.container.c_str();
        const char *video_codec = config.record_config.record_options.video_codec.c_str();
        const char *encoder = "gpu";
        choose_video_codec_and_container_with_fallback(&video_codec, &container, &encoder);

        char size[64];
        size[0] = '\0';
        if(record_area_option == "focused")
            snprintf(size, sizeof(size), "%dx%d", (int)config.record_config.record_options.record_area_width, (int)config.record_config.record_options.record_area_height);

        if(record_area_option != "focused" && config.record_config.record_options.change_video_resolution)
            snprintf(size, sizeof(size), "%dx%d", (int)config.record_config.record_options.video_width, (int)config.record_config.record_options.video_height);

        const std::string capture_source_arg = compose_capture_source_arg(recording_capture_target, config.record_config.record_options);

        std::vector<const char*> args = {
            "gpu-screen-recorder", "-w", capture_source_arg.c_str(),
            "-c", container,
            "-ac", config.record_config.record_options.audio_codec.c_str(),
            "-cursor", config.record_config.record_options.record_cursor ? "yes" : "no",
            "-cr", config.record_config.record_options.color_range.c_str(),
            "-pixfmt", config.record_config.record_options.pixel_format.c_str(),
            "-fm", framerate_mode.c_str(),
            "-k", video_codec,
            "-encoder", encoder,
            "-f", fps.c_str(),
            "-v", "no",
            "-fallback-cpu-encoding", "yes",
            "-o", output_file.c_str()
        };

        const std::string hotkey_window_capture_portal_session_token_filepath = get_config_dir() + "/gsr-ui-window-capture-token";
        if(record_area_option == "portal") {
            hide_next_frame_if_covering_screen();
            if(force_type == RecordForceType::WINDOW) {
                args.push_back("-portal-session-token-filepath");
                args.push_back(hotkey_window_capture_portal_session_token_filepath.c_str());
            }
        }

        char region_str[128];
        add_common_gpu_screen_recorder_args(args, config.main_config, config.record_config.record_options, audio_tracks, video_bitrate, size, region_str, sizeof(region_str), record_area_option, force_type);

        {
            std::string dir_copy = config.record_config.save_directory;
            create_directory_recursive(dir_copy.data());
        }
        gsr_ipc_socket_path = win32_generate_gsr_ipc_socket_path();
        args.push_back("-ipc");
        args.push_back(gsr_ipc_socket_path.c_str());

        args.push_back(nullptr);

        current_recording_config = config;

        record_filepath = output_file;
        gpu_screen_recorder_process = exec_program(args.data(), &gpu_screen_recorder_process_output_fd);
        if(gpu_screen_recorder_process == -1) {
            show_notification(TR("Failed to launch gpu-screen-recorder to start recording"), notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), NotificationType::RECORD, nullptr, NotificationLevel::ERROR);
            return;
        } else {
            recording_status = RecordingStatus::RECORD;
        }

        prepare_gsr_output_for_reading();

        // TODO: Start recording after this notification has disappeared to make sure it doesn't show up in the video.
        // Make clear to the user that the recording starts after the notification is gone.
        // Maybe have the option in notification to show timer until its getting hidden, then the notification can say:
        // Starting recording in 3...
        // 2...
        // 1...
        if(config.record_config.record_options.show_notifications) {
            char msg[256];
            snprintf(msg, sizeof(msg), TR("Started recording %s"), capture_target_get_notification_name(x11_dpy, recording_capture_target.c_str(), false).c_str());
            show_notification(msg, short_notification_timeout_seconds, get_color_theme().tint_color, get_color_theme().tint_color, NotificationType::RECORD, recording_capture_target.c_str());
        }

        // TODO: This will be incorrect if the user uses portal capture, as capture wont start until the user has
        // selected what to capture and accepted it.
        recording_duration_clock.restart();
    }


    void App::on_press_start_stream(bool finished_selection) {
        (void)finished_selection;
        return;
    }

    void App::on_press_take_screenshot(bool finished_selection, ScreenshotForceType force_type) {
        if(!config.screenshot_config.enabled)
            return;

        if(region_selector->is_started())
            return;

        if(gpu_screen_recorder_screenshot_process > 0) {
            fprintf(stderr, "Error: failed to take screenshot, another screenshot is currently being saved\n");
            return;
        }

        std::string record_area_option;
        switch(force_type) {
            case ScreenshotForceType::NONE:
                record_area_option = config.screenshot_config.record_area_option;
                break;
            case ScreenshotForceType::REGION:
                record_area_option = "region";
                break;
            case ScreenshotForceType::WINDOW:
                record_area_option = "window";
                break;
        }

        if(!finished_selection && start_capture_selection_if_needed(record_area_option, [this, force_type]() {
            on_press_take_screenshot(true, force_type);
        }))
            return;

        const SupportedCaptureOptions capture_options = get_supported_capture_options(gsr_info);
        screenshot_capture_target = get_capture_target(record_area_option, capture_options);
        if(!validate_capture_target(record_area_option, capture_options)) {
            char err_msg[256];
            snprintf(err_msg, sizeof(err_msg), TR("Failed to take a screenshot, capture target \"%s\" is invalid. Please change capture target in settings"), screenshot_capture_target.c_str());
            show_notification(err_msg, notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), NotificationType::SCREENSHOT, nullptr, NotificationLevel::ERROR);
            return;
        }

        // TODO: Validate input, fallback to valid values
        std::string output_file;
        if(config.screenshot_config.save_screenshot_to_disk) {
            std::string dir_copy = config.screenshot_config.save_directory;
            create_directory_recursive(dir_copy.data());
            output_file = config.screenshot_config.save_directory + "/Screenshot_" + get_date_str(false) + "." + config.screenshot_config.image_format; // TODO: Validate image format
        } else {
            output_file = win32_get_temp_dir() + "/gsr_ui_clipboard_screenshot." + config.screenshot_config.image_format;
        }

        const bool capture_cursor = force_type == ScreenshotForceType::NONE && config.screenshot_config.record_cursor;

        std::vector<const char*> args = {
            "gpu-screen-recorder", "-w", screenshot_capture_target.c_str(),
            "-cursor", capture_cursor ? "yes" : "no",
            "-v", "no",
            "-q", config.screenshot_config.image_quality.c_str(),
            "-o", output_file.c_str()
        };

        char size[64];
        size[0] = '\0';
        if(config.screenshot_config.change_image_resolution) {
            snprintf(size, sizeof(size), "%dx%d", (int)config.screenshot_config.image_width, (int)config.screenshot_config.image_height);
            args.push_back("-s");
            args.push_back(size);
        }

        if(force_type != ScreenshotForceType::WINDOW) {
            args.push_back("-restore-portal-session");
            args.push_back("yes");
        }

        const std::string hotkey_window_capture_portal_session_token_filepath = get_config_dir() + "/gsr-ui-window-capture-token";
        if(record_area_option == "portal") {
            hide_next_frame_if_covering_screen();
            if(force_type == ScreenshotForceType::WINDOW) {
                args.push_back("-portal-session-token-filepath");
                args.push_back(hotkey_window_capture_portal_session_token_filepath.c_str());
            }
        }

        char region_str[128];
        if(record_area_option == "region")
            add_region_command(args, region_str, sizeof(region_str));

        args.push_back(nullptr);

        if(clipboard && config.screenshot_config.save_screenshot_to_clipboard)
            clipboard->set_current_file("", Clipboard::FileType::JPG);

        screenshot_filepath = output_file;
        gpu_screen_recorder_screenshot_process = exec_program(args.data(), nullptr);
        if(gpu_screen_recorder_screenshot_process == -1) {
            show_notification(TR("Failed to launch gpu-screen-recorder to take a screenshot"), notification_error_timeout_seconds, mgl::Color(255, 0, 0), mgl::Color(255, 0, 0), NotificationType::SCREENSHOT, nullptr, NotificationLevel::ERROR);
        }
    }

    bool App::start_capture_selection_if_needed(const std::string &capture_area_option, std::function<void()> on_selected) {
        if(capture_area_option == "region")
            start_region_capture = true;
        else if(capture_area_option == "window")
            start_window_capture = true;
        else
            return false;

        on_region_selected = std::move(on_selected);
        return true;
    }
}
