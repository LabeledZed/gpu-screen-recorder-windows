#include "../include/Ui.hpp"
#include "../include/App.hpp"
#include "../include/Theme.hpp"
#include "../include/gui/FrontPage.hpp"
#include "../include/gui/SettingsPage.hpp"
#include "../include/gui/ScreenshotSettingsPage.hpp"
#include "../include/gui/GlobalSettingsPage.hpp"
#include "../include/gui/RecordedVideosPage.hpp"
#include "../include/gui/Utils.hpp"

#include <malloc.h>

extern "C" {
#include <mgl/mgl.h>
}

namespace gsr {
    static const double max_event_wait_seconds = 0.05;

    static bool is_back_key_released(const mgl::Event &event) {
        return event.type == mgl::Event::KeyReleased
            && event.key.code == mgl::Keyboard::Escape
            && !event.key.key_states.alt && !event.key.key_states.control && !event.key.key_states.shift && !event.key.key_states.system;
    }

    static std::unique_ptr<SettingsPage> create_capture_settings_page(SettingsPage::Type type, App &app, PageStack *page_stack) {
        auto page = std::make_unique<SettingsPage>(type, &app.get_gsr_info(), app.get_config(), page_stack, app.supports_window_title(), app.properly_supports_clipboard());
        page->on_config_changed = [&app, type]() {
            app.on_capture_settings_changed(type);
        };
        page->on_reset_portal_selection = [&app]() {
            app.reset_portal_selection();
        };
        return page;
    }

    Ui::Ui(App &app) : app(app) {}

    void Ui::hide() {
        if(!visible)
            return;

        reload_ui = false;
        reopen_settings_after_reload = false;
        pending_settings_scroll_y = 0;

        close_all_pages();
        remove_widgets_to_be_removed();
        on_hide();

        visible = false;
        drawn_first_frame = false;
        drew_previous_iteration = false;

        if(window) {
            window->set_visible(false);
            window.reset();
        }

        deinit_theme();
#ifdef __GLIBC__
        malloc_trim(0);
#endif
    }

    bool Ui::is_visible() const {
        return visible;
    }

    void Ui::close_all_pages() {
        while(!page_stack.empty()) {
            page_stack.pop();
        }
        front_page = nullptr;
    }

    void Ui::handle_events() {
        if(!visible || !window)
            return;

        handle_injected_events();

        while(window->poll_event(event)) {
            if(!app.forward_event_to_global_hotkeys(event))
                continue;
            on_event(event);
        }
    }

    bool Ui::draw() {
        if(!visible || !window)
            return false;

        if(reload_ui)
            reload_pages();

        if(page_stack.empty()) {
            hide();
            return false;
        }

        update();
        front_page->set_status(app.get_capture_status());
        page_stack.update();

        const bool redraw = take_redraw_request();
        if(redraw && !drew_previous_iteration)
            set_frame_delta_seconds(0.0);
        drew_previous_iteration = redraw;

        if(redraw)
            render();
        return true;
    }

    void Ui::wait_for_events() {
        if(!visible || !window || is_redraw_requested())
            return;

        wait_for_window_events(max_event_wait_seconds);
    }

    void Ui::render() {
        window->clear(get_clear_color());
        draw_background();

        page_stack.draw(*window, mgl::vec2f(0.0f, 0.0f));
        draw_tooltip(*window);

        draw_foreground();

        if(!drawn_first_frame) {
            drawn_first_frame = true;
            send_initial_mouse_position();
        }

        window->display();
    }

    void Ui::open_replay_settings_page() {
        page_stack.push(create_capture_settings_page(SettingsPage::Type::REPLAY, app, &page_stack));
    }

    void Ui::open_record_settings_page() {
        page_stack.push(create_capture_settings_page(SettingsPage::Type::RECORD, app, &page_stack));
    }

    void Ui::open_stream_settings_page() {
        page_stack.push(create_capture_settings_page(SettingsPage::Type::STREAM, app, &page_stack));
    }

    void Ui::open_screenshot_settings_page() {
        if(!app.get_config().screenshot_config.enabled)
            return;

        auto page = std::make_unique<ScreenshotSettingsPage>(&app.get_gsr_info(), app.get_config(), &page_stack, app.supports_window_title(), app.properly_supports_clipboard());
        page->on_config_changed = [this]() {
            app.on_screenshot_settings_changed();
        };
        page->on_reset_portal_selection = [this]() {
            app.reset_portal_selection();
        };
        page_stack.push(std::move(page));
    }

    void Ui::open_recorded_videos_page() {
        void *egl_display = mgl_window_get_egl_display(window->internal_window());
        page_stack.push(std::make_unique<RecordedVideosPage>(&page_stack, app.get_video_editor_context(egl_display)));
    }

    void Ui::open_settings_page(int scroll_y) {
        auto page = std::make_unique<GlobalSettingsPage>(&app, &app.get_gsr_info(), app.get_config(), &page_stack);
        page->set_scroll_y(scroll_y);

        page->on_startup_changed = [this](bool enable, int exit_status) {
            app.on_startup_changed(enable, exit_status);
        };

        page->on_click_exit_program_button = [this](std::string_view reason) {
            app.exit(reason);
        };

        page->on_keyboard_hotkey_changed = [this](std::string_view hotkey_option) {
            app.recreate_global_hotkeys(hotkey_option);
        };

        page->on_joystick_hotkey_changed = [this](std::string_view hotkey_option) {
            app.recreate_joystick_hotkeys(hotkey_option);
        };

        page->on_page_closed = [this]() {
            if(front_page)
                front_page->set_hotkeys(app.get_config());
        };

        page->on_ui_reload_required = [this](int scroll_y) {
            pending_settings_scroll_y = scroll_y;
            reload_ui = true;
            reopen_settings_after_reload = true;
        };

        page_stack.push(std::move(page));
    }

    void Ui::recreate_pages() {
        close_all_pages();

        auto page = create_front_page();
        page->on_action = [this](FrontPageAction action) {
            on_front_page_action(action);
        };
        front_page = page.get();
        page_stack.push(std::move(page));

        front_page->set_status(app.get_capture_status());
    }

    bool Ui::on_event_before_pages(mgl::Event&) {
        return true;
    }

    bool Ui::back_key_closes_ui() const {
        return true;
    }

    void Ui::wait_for_window_events(double timeout_seconds) {
        window->wait_for_events(timeout_seconds);
    }

    void Ui::reload_pages_next_frame() {
        reload_ui = true;
    }

    bool Ui::set_window_system(bool wayland) {
        const mgl_window_system window_system = wayland ? MGL_WINDOW_SYSTEM_WAYLAND : MGL_WINDOW_SYSTEM_X11;
        if(mgl_get_context()->window_system == window_system)
            return true;

        if(mgl_set_window_system(window_system, app.get_wayland_display()) != 0) {
            fprintf(stderr, "gsr-ui error: failed to switch to %s\n", wayland ? "Wayland" : "X11");
            return false;
        }
        return true;
    }

    void Ui::on_event(mgl::Event &event) {
        if(!visible || !window)
            return;

        if(event.type != mgl::Event::Unknown)
            request_redraw();

        if(!on_event_before_pages(event))
            return;

        if(!page_stack.on_event(event, *window, mgl::vec2f(0.0f, 0.0f)))
            return;

        if(is_back_key_released(event) && (back_key_closes_ui() || page_stack.top() != front_page))
            page_stack.pop();
    }

    void Ui::on_front_page_action(FrontPageAction action) {
        switch(action) {
            case FrontPageAction::TOGGLE_REPLAY:
                app.toggle_replay();
                break;
            case FrontPageAction::SAVE_REPLAY:
                app.save_replay();
                break;
            case FrontPageAction::SAVE_REPLAY_1_MIN:
                app.save_replay_1_min();
                break;
            case FrontPageAction::SAVE_REPLAY_10_MIN:
                app.save_replay_10_min();
                break;
            case FrontPageAction::OPEN_REPLAY_SETTINGS:
                open_replay_settings_page();
                break;
            case FrontPageAction::TOGGLE_RECORD:
                app.toggle_record(RecordForceType::NONE);
                break;
            case FrontPageAction::TOGGLE_RECORD_PAUSE:
                app.toggle_pause();
                break;
            case FrontPageAction::OPEN_RECORD_SETTINGS:
                open_record_settings_page();
                break;
            case FrontPageAction::TOGGLE_STREAM:
                app.toggle_stream();
                break;
            case FrontPageAction::OPEN_STREAM_SETTINGS:
                open_stream_settings_page();
                break;
            case FrontPageAction::OPEN_VIDEO_EDITOR:
                open_recorded_videos_page();
                break;
            case FrontPageAction::OPEN_SCREENSHOT_SETTINGS:
                open_screenshot_settings_page();
                break;
            case FrontPageAction::OPEN_SETTINGS:
                open_settings_page();
                break;
            case FrontPageAction::SWITCH_UI_MODE:
                app.request_ui_mode_switch();
                break;
        }
    }

    void Ui::reload_pages() {
        const bool reopen_settings = reopen_settings_after_reload;
        const int settings_scroll_y = pending_settings_scroll_y;
        reload_ui = false;
        reopen_settings_after_reload = false;
        pending_settings_scroll_y = 0;

        recreate_pages();
        if(reopen_settings)
            open_settings_page(settings_scroll_y);
    }

    void Ui::send_initial_mouse_position() {
        mgl::Event mouse_move_event;
        mouse_move_event.type = mgl::Event::MouseMoved;
        mouse_move_event.mouse_move.x = window->get_mouse_position().x;
        mouse_move_event.mouse_move.y = window->get_mouse_position().y;
        on_event(mouse_move_event);
    }
}
