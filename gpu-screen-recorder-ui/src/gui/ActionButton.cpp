#include "../../include/gui/ActionButton.hpp"
#include "../../include/gui/Utils.hpp"
#include "../../include/Theme.hpp"

#include <mglpp/window/Window.hpp>
#include <mglpp/window/Event.hpp>
#include <mglpp/system/FloatRect.hpp>

#include <cmath>

namespace gsr {
    static const float padding_horizontal_scale = 0.011f;
    static const float icon_spacing_scale = 0.0055f;
    static const float border_scale = 0.0015f;

    static mgl::vec2f get_padding() {
        return mgl::vec2f(padding_horizontal_scale * get_theme().scale_height, get_text_widget_padding().vertical);
    }

    static mgl::Color with_alpha(mgl::Color color, uint8_t alpha) {
        color.a = alpha;
        return color;
    }

    ActionButton::ActionButton(mgl::Texture *icon, const char *text) :
        icon_sprite(icon),
        text(text, get_theme().body_font_desc.c_str()),
        description("", get_theme().body_font_desc.c_str())
    {

    }

    bool ActionButton::on_event(mgl::Event &event, mgl::Window&, mgl::vec2f offset) {
        if(!visible || !enabled)
            return true;

        if(event.type == mgl::Event::MouseButtonPressed && event.mouse_button.button == mgl::Mouse::Left) {
            const bool clicked_inside = mgl::FloatRect(position + offset, get_size()).contains({ (float)event.mouse_button.x, (float)event.mouse_button.y });
            if(clicked_inside) {
                if(on_click)
                    on_click();
                return false;
            }
        }
        return true;
    }

    void ActionButton::draw(mgl::Window &window, mgl::vec2f offset) {
        if(!visible)
            return;

        const mgl::vec2f draw_pos = (position + offset).floor();
        const mgl::vec2f size = get_size();
        const mgl::vec2f padding = get_padding();
        draw_rectangle(window, draw_pos, size, get_color_theme().widget_bg_color);

        const float icon_size = get_icon_size();
        const float text_height = text.get_bounds().size.y;
        const mgl::vec2f text_line_pos = (draw_pos + padding).floor();
        if(icon_sprite.get_texture() && icon_sprite.get_texture()->is_valid()) {
            icon_sprite.set_height((int)icon_size);
            icon_sprite.set_position((text_line_pos + mgl::vec2f(0.0f, text_height * 0.5f - icon_size * 0.5f)).floor());
            icon_sprite.set_color(enabled ? mgl::Color(255, 255, 255, 255) : mgl::Color(255, 255, 255, 80));
            window.draw(icon_sprite);
        }

        text.set_position((text_line_pos + mgl::vec2f(icon_size + icon_spacing_scale * get_theme().scale_height, 0.0f)).floor());
        text.set_color(enabled ? mgl::Color(255, 255, 255, 255) : mgl::Color(255, 255, 255, 80));
        window.draw(text);

        description.set_position((text_line_pos + mgl::vec2f(0.0f, text_height)).floor());
        description.set_color(with_alpha(get_color_theme().text_color, enabled ? 120 : 40));
        window.draw(description);

        const bool mouse_inside = enabled && mgl::FloatRect(draw_pos, size).contains(window.get_mouse_position().to_vec2f()) && !has_parent_with_selected_child_widget();
        if(mouse_inside)
            draw_rectangle_outline(window, draw_pos, size, get_color_theme().tint_color, std::max(1.0f, border_scale * get_theme().scale_height));
    }

    mgl::vec2f ActionButton::get_size() {
        if(!visible)
            return {0.0f, 0.0f};

        const mgl::vec2f padding = get_padding();
        const float text_width = std::max(text.get_bounds().size.x, reserved_text_width);
        const float text_line_width = get_icon_size() + icon_spacing_scale * get_theme().scale_height + text_width;
        const float content_width = std::max(text_line_width, description.get_bounds().size.x);
        const float content_height = text.get_bounds().size.y * 2.0f;
        return (mgl::vec2f(content_width, content_height) + padding * 2.0f).floor();
    }

    void ActionButton::set_icon(mgl::Texture *icon) {
        icon_sprite.set_texture(icon);
    }

    void ActionButton::set_text(std::string_view text) {
        this->text.set_string(text);
    }

    void ActionButton::reserve_width_for_text(std::string_view text) {
        const float text_width = mgl::Text(text, get_theme().body_font_desc.c_str()).get_bounds().size.x;
        reserved_text_width = std::max(reserved_text_width, text_width);
    }

    void ActionButton::set_description(std::string_view description) {
        this->description.set_string(description);
    }

    void ActionButton::set_enabled(bool enabled) {
        this->enabled = enabled;
    }

    float ActionButton::get_icon_size() {
        return std::floor(text.get_bounds().size.y * 0.75f);
    }
}
