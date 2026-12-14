#include "../include/WindowedUi.hpp"
#include "../include/App.hpp"
#include "../include/Theme.hpp"
#include "../include/gui/WindowedFrontPage.hpp"
#include "../include/gui/GsrPage.hpp"
#include "../include/gui/Utils.hpp"
#include "../include/WindowUtils.hpp"

#include <cmath>

extern "C" {
#include <mgl/mgl.h>
}

namespace gsr {
    static const float reference_scale_height = 1080.0f;
    static const mgl::vec2i fallback_window_size(800, 450);
    static const float other_pages_min_height_scale = 0.6f;

    static mgl::vec2i get_saved_other_pages_window_size(const MainConfig &main_config, float scale) {
        return (mgl::vec2f(main_config.windowed_pages_width, main_config.windowed_pages_height) * scale).to_vec2i();
    }

    WindowedUi::WindowedUi(App &app) : Ui(app) {}

    WindowedUi::~WindowedUi() {
        hide();
    }

    void WindowedUi::show() {
        if(visible)
            return;

        window.reset();
        deinit_theme();

        const GsrInfo &gsr_info = app.get_gsr_info();
        set_window_system(gsr_info.system_info.display_server == DisplayServer::WAYLAND && app.get_wayland_display());

        if(!create_window(get_creation_window_size()))
            return;

        visible = true;
        recreate_pages();

        // Resizing a Wayland window before its first frame isn't reliable (KWin keeps the size it was created with),
        // so the window is created again with the size that depends on the scale and the content.
        const mgl::vec2i front_page_size = sizing.front_page_size;
        if(front_page_size.x != window_size.x || front_page_size.y != window_size.y) {
            close_all_pages();
            remove_widgets_to_be_removed();
            window.reset();
            deinit_theme();
            if(!create_window(front_page_size)) {
                visible = false;
                return;
            }
            recreate_pages();
        }

        update_window_sizing();
        center_window_on_cursor_monitor();
        window->set_visible(true);
        draw();
    }

    bool WindowedUi::hides_for_other_windows() const {
        return false;
    }

    std::unique_ptr<FrontPage> WindowedUi::create_front_page() {
        auto page = std::make_unique<WindowedFrontPage>(app.get_config(), app.get_gsr_info());
        page->on_min_size_changed = [this]() {
            update_front_page_window_size();
        };
        windowed_front_page = page.get();
        return page;
    }

    void WindowedUi::recreate_pages() {
        Ui::recreate_pages();
        update_front_page_window_size();
    }

    mgl::Color WindowedUi::get_clear_color() const {
        return get_color_theme().page_bg_color;
    }

    void WindowedUi::on_hide() {
        if(sizing.other_pages_size_changed) {
            sizing.other_pages_size_changed = false;
            save_config(app.get_config());
        }

        windowed_front_page = nullptr;
    }

    bool WindowedUi::on_event_before_pages(mgl::Event &event) {
        switch(event.type) {
            case mgl::Event::Closed:
                close_all_pages();
                return false;
            case mgl::Event::Resized:
                on_window_resized();
                remember_other_pages_window_size();
                return false;
            default:
                return true;
        }
    }

    bool WindowedUi::back_key_closes_ui() const {
        return false;
    }

    void WindowedUi::update() {
        update_window_sizing();
        update_window_fullscreen();
    }

    bool WindowedUi::create_window(mgl::vec2i size) {
        mgl::Window::CreateParams window_create_params;
        window_create_params.size = size;
        window_create_params.hidden = true;
        window_create_params.background_color = get_color_theme().page_bg_color;
        window_create_params.window_type = MGL_WINDOW_TYPE_NORMAL;
        window_create_params.graphics_api = MGL_GRAPHICS_API_EGL;
        window_create_params.class_name = "gpu-screen-recorder";

        window = std::make_unique<mgl::Window>();
        if(!window->create("GPU Screen Recorder", window_create_params)) {
            fprintf(stderr, "error: failed to create window\n");
            window.reset();
            return false;
        }

        if(!init_theme(app.get_config(), app.get_resources_path())) {
            fprintf(stderr, "Error: failed to load theme\n");
            window.reset();
            return false;
        }

        get_theme().windowed = true;
        fullscreen = false;
        update_scale();
        update_window_size();
        return true;
    }

    mgl::vec2i WindowedUi::get_creation_window_size() const {
        if(sizing.front_page_size.x <= 0 || sizing.front_page_size.y <= 0)
            return fallback_window_size;

        return sizing.front_page_size;
    }

    void WindowedUi::on_window_resized() {
        const float prev_scale = scale;
        update_scale();
        update_window_size();

        if(std::abs(scale - prev_scale) > 0.001f)
            reload_pages_next_frame();
        else
            page_stack.on_window_resized();
    }

    void WindowedUi::update_scale() {
        scale = window->get_scale();
        get_theme().set_scale_height(std::floor(reference_scale_height * scale));
    }

    void WindowedUi::update_window_size() {
        window_size = window->get_size();
        get_theme().set_window_size(window_size.to_vec2f());
    }

    void WindowedUi::update_window_fullscreen() {
        const Page *top_page = page_stack.top();
        const bool page_is_fullscreen = top_page && top_page->is_fullscreen();
        if(page_is_fullscreen == fullscreen)
            return;

        window->set_fullscreen(page_is_fullscreen);
        fullscreen = page_is_fullscreen;
    }

    mgl::vec2i WindowedUi::get_front_page_window_size() {
        const float width = std::max(windowed_front_page->get_min_width(), GsrPage::get_compact_min_window_width());
        return mgl::vec2f(width, windowed_front_page->get_height_for_width(width)).to_vec2i();
    }

    mgl::vec2i WindowedUi::get_other_pages_min_window_size() const {
        const int min_height = (int)(other_pages_min_height_scale * get_theme().scale_height);
        return mgl::vec2i(sizing.front_page_size.x, std::max(sizing.front_page_size.y, min_height));
    }

    void WindowedUi::update_front_page_window_size() {
        sizing.front_page_size = get_front_page_window_size();
        sizing.update_pending = true;
    }

    void WindowedUi::update_window_sizing() {
        const bool showing_front_page = page_stack.top() == front_page;
        if(fullscreen || (showing_front_page == sizing.showing_front_page && !sizing.update_pending))
            return;

        sizing.showing_front_page = showing_front_page;
        sizing.update_pending = false;
        if(showing_front_page) {
            window->set_size_limits(sizing.front_page_size, sizing.front_page_size);
            resize_window(sizing.front_page_size);
        } else {
            const mgl::vec2i min_size = get_other_pages_min_window_size();
            window->set_size_limits(min_size, mgl::vec2i(0, 0));
            resize_window(max_vec2i(get_saved_other_pages_window_size(app.get_config().main_config, scale), min_size));
        }
    }

    void WindowedUi::resize_window(mgl::vec2i size) {
        if(size.x == window_size.x && size.y == window_size.y)
            return;

        window->set_size(size);
        on_window_resized();
        request_redraw();
    }

    void WindowedUi::remember_other_pages_window_size() {
        if(sizing.showing_front_page || fullscreen)
            return;

        MainConfig &main_config = app.get_config().main_config;
        const int width = std::round(window_size.x / scale);
        const int height = std::round(window_size.y / scale);
        if(width == main_config.windowed_pages_width && height == main_config.windowed_pages_height)
            return;

        main_config.windowed_pages_width = width;
        main_config.windowed_pages_height = height;
        sizing.other_pages_size_changed = true;
    }

    void WindowedUi::center_window_on_cursor_monitor() {
        Display *display = app.get_x11_display();

        const std::vector<Monitor> monitors = get_monitors(display);
        if(monitors.empty())
            return;

        Window cursor_window = None;
        const Monitor *monitor = find_monitor_at_position(monitors, get_cursor_position(display, &cursor_window));
        if(!monitor)
            monitor = &monitors.front();

        window->set_position(monitor->position + (monitor->size - window_size) / 2);
    }
}
