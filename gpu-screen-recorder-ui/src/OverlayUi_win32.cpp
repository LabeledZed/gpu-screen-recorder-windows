#ifdef _WIN32

#include "../include/OverlayUi.hpp"
#include "../include/App.hpp"
#include "../include/Theme.hpp"
#include "../include/Utils.hpp"
#include "../include/gui/OverlayFrontPage.hpp"
#include "../include/gui/Utils.hpp"
#include "../include/CursorTracker/CursorTracker.hpp"

#include <cmath>
#include <algorithm>
#include <mglpp/system/FloatRect.hpp>

extern "C" {
#include <mgl/mgl.h>
}

namespace gsr {

static const mgl::Color bg_color(0, 0, 0, 120);

OverlayUi::OverlayUi(App &app) : Ui(app) {}

OverlayUi::~OverlayUi() {
    hide();
}

void OverlayUi::show() {
    if(visible)
        return;

    window.reset();
    deinit_theme();

    const std::vector<Monitor> monitors = get_monitors(nullptr);
    if(monitors.empty()) {
        fprintf(stderr, "gsr warning: no monitors found, not showing overlay\n");
        return;
    }

    const Monitor *focused_monitor = nullptr;
    if(CursorTracker *ct = app.get_cursor_tracker()) {
        ct->update();
        if(auto ci = ct->get_latest_cursor_info()) {
            focused_monitor = find_monitor_by_name(monitors, ci->monitor_name);
        }
    }
    if(!focused_monitor) {
        Window w = None;
        focused_monitor = find_monitor_at_position(monitors, get_cursor_position(nullptr, &w));
    }
    if(!focused_monitor)
        focused_monitor = &monitors.front();

    window_pos = focused_monitor->position;
    window_size = focused_monitor->size;

    mgl::Window::CreateParams params;
    params.position = window_pos;
    params.size = window_size;
    params.min_size = window_size;
    params.max_size = window_size;
    params.hidden = true;
    params.override_redirect = true;
    params.support_alpha = true;
    params.hide_decorations = true;
    params.background_color = mgl::Color(0, 0, 0, 0);
    params.window_type = MGL_WINDOW_TYPE_OVERLAY;
    params.graphics_api = MGL_GRAPHICS_API_EGL;
    params.class_name = "gpu-screen-recorder";

    window = std::make_unique<mgl::Window>();
    if(!window->create("GPU Screen Recorder", params)) {
        fprintf(stderr, "error: failed to create overlay window\n");
        window.reset();
        return;
    }

    if(!init_theme(app.get_config(), app.get_resources_path())) {
        fprintf(stderr, "error: failed to load theme\n");
        window.reset();
        return;
    }

    get_theme().windowed = false;
    get_theme().set_window_size(window_size.to_vec2f());
    get_theme().set_scale_height((float)window_size.y);

    visible = true;
    recreate_pages();
    window->set_visible(true);
    draw();
}

bool OverlayUi::hides_for_other_windows() const {
    return true;
}

std::unique_ptr<FrontPage> OverlayUi::create_front_page() {
    return std::make_unique<OverlayFrontPage>(app.get_config(), app.get_gsr_info(), window_size.to_vec2f());
}

void OverlayUi::recreate_pages() {
    create_top_bar();
    Ui::recreate_pages();
}

mgl::Color OverlayUi::get_clear_color() const {
    return bg_color;
}

void OverlayUi::on_hide() {}
void OverlayUi::handle_injected_events() {}

bool OverlayUi::on_event_before_pages(mgl::Event &event) {
    if(event.type == mgl::Event::Closed) {
        close_all_pages();
        return false;
    }

    const Page *top_page = page_stack.top();
    if(top_page && top_page->is_fullscreen())
        return true;

    return top_bar.close_button.widget.on_event(event, *window, mgl::vec2f(0.0f, 0.0f))
        && top_bar.switch_mode_button.widget.on_event(event, *window, mgl::vec2f(0.0f, 0.0f));
}

void OverlayUi::update() {}

void OverlayUi::wait_for_window_events(double timeout_seconds) {
    Ui::wait_for_window_events(timeout_seconds);
}

void OverlayUi::draw_background() {
    window->draw(top_bar.background);
    window->draw(top_bar.text);
    window->draw(top_bar.logo_sprite);
    top_bar.close_button.widget.draw(*window, mgl::vec2f(0.0f, 0.0f));
    top_bar.switch_mode_button.widget.draw(*window, mgl::vec2f(0.0f, 0.0f));
}

void OverlayUi::draw_foreground() {}

void OverlayUi::create_top_bar() {
    top_bar.background = mgl::Rectangle(mgl::vec2f(get_theme().window_size.x, get_theme().scale_height * 0.06f).floor());
    top_bar.background.set_color(mgl::Color(0, 0, 0, 180));
    const mgl::vec2f top_bar_size = top_bar.background.get_size();
    get_theme().top_bar_height = top_bar_size.y;

    top_bar.text = mgl::Text("GPU Screen Recorder", get_theme().top_bar_font_desc.c_str());
    top_bar.text.set_position((top_bar.background.get_position() + top_bar_size * 0.5f - top_bar.text.get_bounds().size * 0.5f).floor());

    top_bar.logo_sprite = mgl::Sprite(&get_theme().logo_texture);
    top_bar.logo_sprite.set_height((int)(top_bar_size.y * 0.65f));
    top_bar.logo_sprite.set_position(mgl::vec2f(
        (top_bar_size.y - top_bar.logo_sprite.get_size().y) * 0.5f,
        top_bar_size.y * 0.5f - top_bar.logo_sprite.get_size().y * 0.5f
    ).floor());

    const mgl::vec2f button_size = mgl::vec2f(top_bar_size.y * 0.35f, top_bar_size.y * 0.35f).floor();
    const float button_y = std::floor(top_bar_size.y * 0.5f - button_size.y * 0.5f);
    const float close_button_x = std::floor(get_theme().window_size.x - button_size.x - top_bar.logo_sprite.get_position().x);

    top_bar.close_button.widget.set_size(button_size);
    top_bar.close_button.widget.set_position(mgl::vec2f(close_button_x, button_y));
    setup_top_bar_button(top_bar.close_button, &get_theme().close_texture, [this]() {
        close_all_pages();
    });

    top_bar.switch_mode_button.widget.set_size(button_size);
    top_bar.switch_mode_button.widget.set_position(mgl::vec2f(std::floor(close_button_x - button_size.x * 2.0f), button_y));
    setup_top_bar_button(top_bar.switch_mode_button, &get_theme().fullscreen_exit_texture, [this]() {
        app.request_ui_mode_switch();
    });
}

void OverlayUi::setup_top_bar_button(TopBarButton &button, mgl::Texture *texture, std::function<void()> on_click) {
    button.widget.draw_handler = [texture](mgl::Window &window, mgl::vec2f pos, mgl::vec2f size) {
        const int border_size = std::max(1.0f, 0.0015f * get_theme().scale_height);
        const float padding_size = std::max(1.0f, 0.003f * get_theme().scale_height);
        const mgl::vec2f padding(padding_size, padding_size);
        if(mgl::FloatRect(pos, size).contains(window.get_mouse_position().to_vec2f()))
            draw_rectangle_outline(window, pos.floor(), size.floor(), get_color_theme().tint_color, border_size);

        mgl::Sprite sprite(texture);
        sprite.set_position(pos + padding);
        sprite.set_size(size - padding * 2.0f);
        window.draw(sprite);
    };

    button.widget.event_handler = [&button, on_click = std::move(on_click)](mgl::Event &event, mgl::Window&, mgl::vec2f pos, mgl::vec2f size) {
        if(event.type == mgl::Event::MouseButtonPressed && event.mouse_button.button == mgl::Mouse::Left) {
            button.pressed_inside = mgl::FloatRect(pos, size).contains(mgl::vec2f(event.mouse_button.x, event.mouse_button.y));
        } else if(event.type == mgl::Event::MouseButtonReleased && event.mouse_button.button == mgl::Mouse::Left && button.pressed_inside) {
            if(mgl::FloatRect(pos, size).contains(mgl::vec2f(event.mouse_button.x, event.mouse_button.y))) {
                on_click();
                return false;
            }
        }
        return true;
    };
}

} // namespace gsr

#endif /* _WIN32 */
