#pragma once

#include "CaptureStatus.hpp"
#include "GsrInfo.hpp"
#include "Config.hpp"
#include "VideoEditorJobs.hpp"
#include "RecordedVideos.hpp"
#include "gui/VideoEditorContext.hpp"
#include "WindowUtils.hpp"
#include "GlobalHotkeys/GlobalHotkeysJoystick.hpp"
#include "AudioPlayer.hpp"
#include "Clipboard/Clipboard.hpp"
#include "CursorTracker/CursorTracker.hpp"
#include "RegionSelector/RegionSelector.hpp"
#include "DesktopEnvironment/DesktopEnvironment.hpp"
#include "gui/SettingsPage.hpp"

#include <mglpp/window/Event.hpp>
#include <mglpp/graphics/Color.hpp>
#include <mglpp/system/Clock.hpp>

#include <memory>
#include <optional>

struct wl_display;

namespace gsr {
    class GlobalHotkeys;
    class Ui;

    enum class NotificationType {
        NONE,
        RECORD,
        REPLAY,
        STREAM,
        SCREENSHOT,
        NOTICE,
        VIDEO_EDITOR
    };

    enum class NotificationLevel {
        INFO,
        ERROR,
    };

    enum class RecordForceType {
        NONE,
        REGION,
        WINDOW
    };

    enum class ScreenshotForceType {
        NONE,
        REGION,
        WINDOW
    };

    enum class NotificationSpeed {
        SLOW,
        NORMAL,
        FAST
    };

    enum class GameReplayAction {
        IDLE,
        START,
        STOP
    };

    struct CapturedApplication {
        std::string window_title;
        std::string game_name;
    };

    struct CaptureSelection {
        RegionSelector::SelectionType type = RegionSelector::SelectionType::NONE;
        Region region;
        Window window = None;
    };

    struct PendingRecordStart {
        RecordForceType force_type = RecordForceType::NONE;
        std::string record_area_option;
        std::string capture_target;
        CaptureSelection capture_selection;
    };

    struct ReplaySuspension {
        std::optional<PendingRecordStart> record_start;
        bool resume_pending = false;
        bool replay_launched_manually = false;
        CaptureSelection replay_capture_selection;
    };

    class App {
    public:
        // |wayland_dpy| is a borrowed Wayland display owned by the caller. It
        // must outlive the App. Pass nullptr on X11 sessions.
        App(std::string resources_path, GsrInfo gsr_info, SupportedCaptureOptions capture_options, egl_functions egl_funcs, struct wl_display *wayland_dpy);
        App(const App&) = delete;
        App& operator=(const App&) = delete;
        ~App();

        void handle_events();
        // Returns false if not visible
        bool draw();
        void wait_for_events();

        void show();
        void hide_next_frame();
        void toggle_show();
        void toggle_record(RecordForceType force_type);
        void start_record();
        void stop_record();
        void toggle_pause();
        void toggle_stream();
        void start_stream();
        void stop_stream();
        void toggle_replay();
        void start_replay();
        void stop_replay();
        void save_replay();
        void save_replay_1_min();
        void save_replay_10_min();
        void take_screenshot();
        void take_screenshot_region();
        void take_screenshot_window();
        void show_notification(const char *str, double timeout_seconds, mgl::Color icon_color, mgl::Color bg_color, NotificationType notification_type, const char *capture_target = nullptr, NotificationLevel notification_level = NotificationLevel::INFO);
        bool is_open() const;
        RecordingStatus get_recording_status() const;
        bool is_recording() const;
        bool is_recording_paused() const;
        bool should_exit(std::string &reason) const;
        void exit(std::string_view reason);
        void go_back_to_old_ui();
        void cancel_region_selection();

        const Config& get_config() const;
        Config& get_config();
        const GsrInfo& get_gsr_info() const;
        const std::string& get_resources_path() const;
        egl_functions get_egl_functions() const;
        Display* get_x11_display() const;
        struct wl_display* get_wayland_display() const;
        CursorTracker* get_cursor_tracker() const;
        void reload_config();

        void unbind_all_keyboard_hotkeys();
        void rebind_all_keyboard_hotkeys();
        void unbind_all_joystick_hotkeys();
        void recreate_global_hotkeys(std::string_view hotkey_option);
        void recreate_joystick_hotkeys(std::string_view hotkey_enable_option);
        void rebind_all_joystick_hotkeys();
        // Returns false if the event was consumed by the global hotkeys
        bool forward_event_to_global_hotkeys(mgl::Event &event);

        void set_notification_speed(NotificationSpeed notification_speed);

        void open_replay_settings_page();
        void open_record_settings_page();
        void open_stream_settings_page();
        void open_screenshot_settings_page();
        void open_recorded_videos_page();
        void request_ui_mode_switch();

        CaptureStatus get_capture_status();
        bool supports_window_title() const;
        bool properly_supports_clipboard() const;
        std::string get_tool_path(const char *tool_name) const;
        VideoEditorContext get_video_editor_context(void *egl_display);

        void on_capture_settings_changed(SettingsPage::Type type);
        void on_screenshot_settings_changed();
        void on_startup_changed(bool enable, int exit_status);
        void reset_portal_selection();

        bool global_hotkeys_ungrab_keyboard = false;
    private:
        const char* notification_type_to_string(NotificationType notification_type);
        void update_upause_status();

        void hide();
        void hide_next_frame_if_covering_screen();
        std::unique_ptr<Ui> create_ui();
        void switch_ui_mode();

        void handle_x11_events();
        void handle_wayland_events();

        void on_video_edit_finished(const VideoEditorFinishedJob &finished_job);
        void copy_video_to_clipboard(const std::string &filepath);

        void close_gsr_game_tracker_output();
        void close_gpu_screen_recorder_output();
        void request_gpu_screen_recorder_process_stop();
        bool is_gpu_screen_recorder_process_running() const;
        bool is_gpu_screen_recorder_process_slow_to_stop();

        double get_time_passed_in_replay_buffer_seconds();
        double get_replay_buffer_duration_seconds();
        double get_recording_duration_seconds();
        void update_notification_process_status();
        std::string get_focused_game_name(const FocusedWindow &focused_window);
        void rename_file_to_game_name(std::string &filepath, const std::string &game_name);
        void save_video_in_current_game_directory(std::string &video_filepath, const std::string &game_name, NotificationType notification_type);
        CapturedApplication get_captured_application();
        bool organize_captured_file(std::string &filepath, const CapturedApplication &captured_application, const std::string &organize_into_folders, const std::string &name_after_captured_application, NotificationType notification_type);
        bool save_recorded_video(std::string &filepath, RecordedVideoType type, const std::string &organize_into_folders, const std::string &name_after_captured_application, NotificationType notification_type);
        void on_replay_saved(const char *replay_saved_filepath);
        void process_gsr_game_tracker_output();
        void process_gsr_output();
        void process_remaining_replay_recording_output();
        void process_gsr_output_line(char *line);
        void on_gsr_process_error(int exit_code, NotificationType notification_type);
        void update_gsr_process_status();
        void update_gsr_screenshot_process_status();

        void replay_status_update_status();
        void update_power_supply_status();
        bool replay_program_autostart_capture_options_available();
        void update_replay_program_startup_status();
        void update_gsr_game_tracker_replay_status();

        void on_stop_recording(int exit_code, std::string &video_filepath);

        void prepare_gsr_output_for_reading();
        void on_press_save_replay();
        void on_press_save_replay_1_min_replay();
        void on_press_save_replay_10_min_replay();
        bool on_press_start_replay(bool disable_notification, bool finished_selection, bool launched_manually = false);
        void on_press_start_record(bool finished_selection, RecordForceType force_type);
        void start_recording_process(const std::string &record_area_option, const std::string &capture_target, RecordForceType force_type);
        void on_press_start_stream(bool finished_selection);
        void on_press_take_screenshot(bool finished_selection, ScreenshotForceType force_type);
        bool start_capture_selection_if_needed(const std::string &capture_area_option, std::function<void()> on_selected);

        void suspend_replay_and_start_recording(PendingRecordStart record_start);
        void update_replay_suspension();
        void resume_suspended_replay();

        void add_region_command(std::vector<const char*> &args, char *region_str, int region_str_size);
        void add_common_gpu_screen_recorder_args(std::vector<const char*> &args, const MainConfig &main_config, const RecordOptions &record_options, const std::vector<std::string> &audio_tracks, const std::string &video_bitrate, const char *region, char *region_str, int region_str_size, const std::string &region_area_option, RecordForceType force_type = RecordForceType::NONE);

        std::string get_capture_target(const std::string &capture_target, const SupportedCaptureOptions &capture_options);

        void stop_region_selection();
    private:
        std::string resources_path;
        GsrInfo gsr_info;
        egl_functions egl_funcs;
        Config config;
        Config current_recording_config;

        std::string gsr_icon_path;
        std::string video_editor_icon_path;

        std::unique_ptr<Ui> ui;

        pid_t gpu_screen_recorder_process = -1;
        bool gpu_screen_recorder_process_stop_requested = false;
        mgl::Clock gpu_screen_recorder_process_stop_clock;
        pid_t notification_process = -1;
        int gpu_screen_recorder_process_output_fd = -1;
        FILE *gpu_screen_recorder_process_output_file = nullptr;
        pid_t gpu_screen_recorder_screenshot_process = -1;

        RecordingStatus recording_status = RecordingStatus::NONE;
        bool paused = false;
        mgl::Clock paused_clock;
        double paused_total_time_seconds = 0.0;

        double replay_status_update_time = 0.0;
        std::string power_supply_online_filepath;
        bool power_supply_connected = false;
        bool replay_program_startup_power_supply_connected = false;

        std::string record_filepath;
        std::string screenshot_filepath;

        bool do_exit = false;
        std::string exit_reason;

        std::unique_ptr<GlobalHotkeys> global_hotkeys = nullptr;
        std::unique_ptr<GlobalHotkeysJoystick> global_hotkeys_js = nullptr;
        Display *x11_dpy = nullptr;
        std::string gsr_ipc_socket_path;
        std::string gsr_output_buf;
        std::string gsr_game_tracker_output_buf;

        int gsr_game_tracker_process_output_fd = -1;
        FILE *gsr_game_tracker_process_output_file = nullptr;
        pid_t gsr_game_tracker_process_id = -1;
        GameReplayAction game_replay_action = GameReplayAction::IDLE;
        // Name of the running game. This is the game name reported by gsr-game-tracker, or the title of the first focused window that belongs to the game.
        // Empty if no game is running or the name couldn't be resolved
        std::string tracked_game_name;
        bool game_running = false;
        double game_tracker_status_updated_start_time = 0.0;

        struct wl_display *wayland_dpy = nullptr;

        double replay_save_time = 0.0;
        bool replay_save_show_notification = false;
        ReplayStartupMode replay_startup_mode = ReplayStartupMode::TURN_ON_AT_SYSTEM_STARTUP;
        bool replay_launched_manually = false;
        bool replay_launched_once = false;
        bool replay_recording = false;
        int replay_save_duration_min = 0;
        mgl::Clock replay_duration_clock;
        double replay_saved_duration_sec = 0.0;
        bool replay_restart_on_save = false;
        ReplaySuspension replay_suspension;

        mgl::Clock recording_duration_clock;
        mgl::Clock streaming_duration_clock;

        AudioPlayer audio_player;
    
        std::unique_ptr<RegionSelector> region_selector;
        bool start_region_capture = false;
        std::function<void()> on_region_selected;
        CaptureSelection capture_selection;

        bool start_window_capture = false;

        std::string recording_capture_target;
        std::string screenshot_capture_target;

        std::unique_ptr<CursorTracker> cursor_tracker;
        double cursor_tracker_update_time = 0.0;

        bool hide_ui = false;
        bool ui_mode_switch_requested = false;
        double notification_duration_multiplier = 1.0;
        std::unique_ptr<Clipboard> clipboard;
        bool wayland_native_clipboard = false;

        bool window_title_supported = false;
        std::unique_ptr<DesktopEnvironment> desktop_environment;
        std::unique_ptr<VideoEditorJobs> video_editor_jobs;
    };
}
