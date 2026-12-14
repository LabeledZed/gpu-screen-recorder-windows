#include "../include/GsrInfo.hpp"
#include "../include/App.hpp"
#include "../include/Utils.hpp"
#include "../include/gui/Utils.hpp"
#include "../include/Process.hpp"
#include "../include/Rpc.hpp"
#include "../include/Theme.hpp"
#include "../include/Tray/Tray.hpp"
#include "../include/Translation.hpp"
#include "../include/WaylandHostBridge.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#undef ERROR
#include "../include/Win32Compat.hpp"
#include "../include/win32_utf8_argv.h"
#include <signal.h>
#include <stdlib.h> // getenv
#include <string.h>
#include <limits.h>
#include <locale.h> // setlocale
#include <malloc.h>

#include <mglpp/mglpp.hpp>
#include <mglpp/system/Clock.hpp>

// TODO: Make keyboard/controller controllable for steam deck (and other controllers).
// TODO: Make sure the overlay always stays on top. Test with starting the overlay and then opening youtube in fullscreen.
//       This is done in OverlayUi::force_window_on_top, but it's not called right now. It cant be used because the overlay will be on top of
//       notifications.

extern "C" {
#include <mgl/mgl.h>
}

static sig_atomic_t running = 1;
static sig_atomic_t killed = 0;
static void sigint_handler(int signal) {
    (void)signal;
    killed = 1;
    running = 0;
}


static std::string get_recording_status_text(const gsr::App *app) {
    std::string result;
    const auto append_status = [&result](const char *status) {
        if(!result.empty())
            result += ' ';
        result += status;
    };

    const gsr::RecordingStatus recording_status = app->get_recording_status();
    if(recording_status == gsr::RecordingStatus::REPLAY)
        append_status("replay");
    if(app->is_recording())
        append_status("record");
    if(recording_status == gsr::RecordingStatus::STREAM)
        append_status("stream");

    if(result.empty())
        result = "idle";

    result += '\n';
    return result;
}

static void rpc_add_commands(gsr::Rpc *rpc, gsr::App *app) {
    const std::pair<const char*, std::function<void()>> commands[] = {
        { "show_ui",                [app]() { app->show(); } },
        { "toggle-show",            [app]() { app->toggle_show(); } },
        { "toggle-record",          [app]() { app->toggle_record(gsr::RecordForceType::NONE); } },
        { "start-record",           [app]() { app->start_record(); } },
        { "stop-record",            [app]() { app->stop_record(); } },
        { "toggle-pause",           [app]() { app->toggle_pause(); } },
        { "toggle-record-region",   [app]() { app->toggle_record(gsr::RecordForceType::REGION); } },
        { "toggle-record-window",   [app]() { app->toggle_record(gsr::RecordForceType::WINDOW); } },
        { "toggle-replay",          [app]() { app->toggle_replay(); } },
        { "start-replay",           [app]() { app->start_replay(); } },
        { "stop-replay",            [app]() { app->stop_replay(); } },
        { "replay-save",            [app]() { app->save_replay(); } },
        { "replay-save-1-min",      [app]() { app->save_replay_1_min(); } },
        { "replay-save-10-min",     [app]() { app->save_replay_10_min(); } },
        { "take-screenshot",        [app]() { app->take_screenshot(); } },
        { "take-screenshot-region", [app]() { app->take_screenshot_region(); } },
        { "take-screenshot-window", [app]() { app->take_screenshot_window(); } },
        { "reload-config",          [app]() { app->reload_config(); } },
    };

    for(const auto &[command_name, command] : commands) {
        rpc->add_handler(command_name, [command](const std::string &name) {
            fprintf(stderr, "rpc command executed: %s\n", name.c_str());
            command();
            return std::string();
        });
    }

    rpc->add_handler("recording-status", [app](const std::string&) {
        return get_recording_status_text(app);
    });
}


static gsr::TrayIcon get_tray_icon(const gsr::App *app) {
    if(app->is_recording_paused())
        return gsr::TrayIcon::PAUSED;
    else if(app->get_recording_status() != gsr::RecordingStatus::NONE)
        return gsr::TrayIcon::RECORDING;
    else
        return gsr::TrayIcon::IDLE;
}


static void usage() {
    printf("usage: gsr-ui [action]\n");
    printf("OPTIONS:\n");
    printf("  action  The launch action. Should be either \"launch-show\", \"launch-hide\", \"launch-hide-announce\" or \"launch-daemon\". Optional, defaults to \"launch-hide\".\n");
    printf("          If \"launch-show\" is used then the program starts and the UI is immediately opened and can be shown/hidden with Alt+Z.\n");
    printf("          If \"launch-hide\" is used then the program starts but the UI is not opened until Alt+Z is pressed. The UI will be opened if the program is already running in another process.\n");
    printf("          If \"launch-hide-announce\" is used then the program starts but the UI is not opened until Alt+Z is pressed and a notification tells the user to press Alt+Z. The UI will be opened if the program is already running in another process.\n");
    printf("          If \"launch-daemon\" is used then the program starts but the UI is not opened until Alt+Z is pressed. The UI will not be opened if the program is already running in another process.\n");
    exit(1);
}

enum class LaunchAction {
    LAUNCH_SHOW,
    LAUNCH_HIDE,
    LAUNCH_HIDE_ANNOUNCE,
    LAUNCH_DAEMON,
    INSTALL_STARTUP
};

int main(int argc, char **argv) {
    gsr_win32_utf8_argv utf8_argv_state;
    gsr_win32_get_utf8_argv(&argc, &argv, &utf8_argv_state);
    setlocale(LC_ALL, "C"); // Sigh... stupid C
#ifdef __GLIBC__
    mallopt(M_MMAP_THRESHOLD, 65536);
#endif

    const std::string resources_path = gsr::win32_get_exe_dir() + "/";

    std::optional<gsr::Config> config = read_config(gsr::SupportedCaptureOptions{});
    gsr::Translation::instance().init((resources_path + "translations/").c_str(), config.has_value() ? config.value().main_config.language.c_str() : nullptr);


    LaunchAction launch_action = LaunchAction::LAUNCH_HIDE_ANNOUNCE;
    if(argc == 1) {
        launch_action = LaunchAction::LAUNCH_HIDE_ANNOUNCE;
    } else if(argc == 2) {
        const char *launch_action_opt = argv[1];
        if(strcmp(launch_action_opt, "launch-show") == 0) {
            launch_action = LaunchAction::LAUNCH_SHOW;
        } else if(strcmp(launch_action_opt, "launch-hide") == 0) {
            launch_action = LaunchAction::LAUNCH_HIDE;
        } else if(strcmp(launch_action_opt, "launch-hide-announce") == 0) {
            launch_action = LaunchAction::LAUNCH_HIDE_ANNOUNCE;
        } else if(strcmp(launch_action_opt, "launch-daemon") == 0) {
            launch_action = LaunchAction::LAUNCH_DAEMON;
        } else if(strcmp(launch_action_opt, "install-startup") == 0) {
            launch_action = LaunchAction::INSTALL_STARTUP;
        } else {
            printf("error: invalid action \"%s\", expected \"launch-show\", \"launch-hide\", \"launch-hide-announce\" or \"launch-daemon\".\n", launch_action_opt);
            usage();
        }
    } else {
        usage();
    }

    if(launch_action == LaunchAction::INSTALL_STARTUP)
        return gsr::set_xdg_autostart(true);


    const std::string gsr_icon_path = resources_path + "images/gpu_screen_recorder_logo.png";
    const char *rounded_corners_str = config.has_value() && !config.value().main_config.rounded_corners ? "no" : "yes";
    std::string show_hide_hotkey_str = "Alt+Z";
    if(config.has_value())
        show_hide_hotkey_str = config.value().main_config.show_hide_hotkey.to_string(true, true);

    auto rpc = std::make_unique<gsr::Rpc>();
    const gsr::RpcOpenResult rpc_open_result = rpc->open("gsr-ui");

    if(rpc_open_result == gsr::RpcOpenResult::OK) {
        if(launch_action == LaunchAction::LAUNCH_DAEMON)
            return 0;

        if(rpc->write("show_ui\n", 8)) {
            fprintf(stderr, "Error: another instance of gsr-ui is already running, opening that one instead\n");
        } else {
            fprintf(stderr, "Error: failed to send command to running gsr-ui instance, user will have to open the UI manually with %s\n", show_hide_hotkey_str.c_str());
            const std::string msg = TRF("Another instance of GPU Screen Recorder UI is already running. Press %s to open the UI.", show_hide_hotkey_str.c_str());
            const char *args[] = {
                "gsr-notify", "--text", msg.c_str(), "--timeout", "5.0",
                "--icon-color", "ffffff", "--icon", gsr_icon_path.c_str(), "--bg-color", "ff0000", "--rounded-corners", rounded_corners_str, nullptr
            };
            gsr::exec_program_daemonized(args);
        }
        return 1;
    } else if(rpc_open_result == gsr::RpcOpenResult::NOT_RESPONDING) {
        fprintf(stderr, "Error: another instance of gsr-ui is already running but it's not responding\n");
        return 1;
    }

    if(!rpc->create("gsr-ui"))
        fprintf(stderr, "Error: Failed to create rpc\n");

    // Registered as early as possible, KDE Plasma shows its own tray item for flatpak applications without windows or a tray item
    auto tray = std::make_unique<gsr::Tray>();
    tray->init(resources_path, !config.has_value() || config.value().main_config.show_tray_icon);

    if(gsr::pidof("gpu-screen-recorder", -1) != -1) {
        const char *args[] = {
            "gsr-notify", "--text", TR("GPU Screen Recorder is already running in another process. Please close it before using GPU Screen Recorder UI."),
            "--timeout", "5.0", "--icon-color", "ffffff", "--icon", gsr_icon_path.c_str(), "--bg-color", "ff0000", "--rounded-corners", rounded_corners_str, nullptr
        };
        gsr::exec_program_daemonized(args);
    }

    if(mgl_init(MGL_WINDOW_SYSTEM_NATIVE) != 0) {
        fprintf(stderr, "Error: failed to initialize mgl\n");
        return 1;
    }

    signal(SIGINT, sigint_handler);
    signal(SIGTERM, sigint_handler);

    gsr::GsrInfo gsr_info;
    // TODO: Show the error in ui
    gsr::GsrInfoExitStatus gsr_info_exit_status = gsr::get_gpu_screen_recorder_info(&gsr_info);
    if(gsr_info_exit_status != gsr::GsrInfoExitStatus::OK) {
        fprintf(stderr, "Error: failed to get gpu-screen-recorder info, error: %d\n", (int)gsr_info_exit_status);
        exit(1);
    }


    gsr::SupportedCaptureOptions capture_options = gsr::get_supported_capture_options(gsr_info);

    egl_functions egl_funcs;
    memset(&egl_funcs, 0, sizeof(egl_funcs));

    fprintf(stderr, "Info: gsr ui is now ready, waiting for inputs. Press %s to show/hide the overlay\n", show_hide_hotkey_str.c_str());

    auto app = std::make_unique<gsr::App>(resources_path, std::move(gsr_info), std::move(capture_options), egl_funcs, nullptr);
    const bool windowed_mode = app->get_config().main_config.ui_mode == "windowed";
    if(launch_action == LaunchAction::LAUNCH_SHOW || (launch_action == LaunchAction::LAUNCH_HIDE_ANNOUNCE && windowed_mode))
        app->show();
    else if(launch_action == LaunchAction::LAUNCH_HIDE_ANNOUNCE) {
        const std::string msg = TRF("Press %s to open the GPU Screen Recorder UI", show_hide_hotkey_str.c_str());
        app->show_notification(msg.c_str(), 5.0, mgl::Color(255, 255, 255), gsr::get_color_theme().tint_color, gsr::NotificationType::NOTICE, nullptr, gsr::NotificationLevel::ERROR);
    }

    rpc_add_commands(rpc.get(), app.get());

    tray->on_show_ui = [&app]() { app->show(); };
    tray->on_hide_ui = [&app]() { app->hide_next_frame(); };
    tray->on_quit = [&app]() { app->exit("exit"); };

    std::string exit_reason;
    mgl::Clock timer;
    double frame_prev_time = 0.0;

    while(running && mgl_is_connected_to_display_server() && !app->should_exit(exit_reason)) {
        const double frame_start_time_seconds = timer.get_elapsed_time_seconds();
        const double frame_delta_seconds = frame_start_time_seconds - frame_prev_time;
        frame_prev_time = frame_start_time_seconds;
        gsr::set_frame_delta_seconds(frame_delta_seconds);
        gsr::set_frame_start_time_seconds(frame_start_time_seconds);

        rpc->poll();
        tray->set_icon(get_tray_icon(app.get()));
        tray->set_ui_visible(app->is_open());
        tray->set_enabled(app->get_config().main_config.show_tray_icon);
        tray->poll();
        app->handle_events();
        if(app->draw()) {
            app->wait_for_events();
        } else {
            Sleep(20);
        }
    }

    const bool connected_to_display_server = mgl_is_connected_to_display_server();

    fprintf(stderr, "Info: shutting down!\n");
    rpc.reset();
    tray.reset();
    app.reset();
    mgl_deinit();
    if(exit_reason == "exit") {
        return 0;
    }

    if(killed)
        return 0;

    if(connected_to_display_server)
        return 1;

    return 0;
}
