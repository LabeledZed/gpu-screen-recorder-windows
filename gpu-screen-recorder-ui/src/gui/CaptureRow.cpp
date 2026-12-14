#include "../../include/gui/CaptureRow.hpp"
#include "../../include/gui/Utils.hpp"
#include "../../include/Theme.hpp"

#include <mglpp/window/Window.hpp>

#include <cmath>

namespace gsr {
    static const float padding_horizontal_scale = 0.015f;
    static const float padding_vertical_scale = 0.013f;
    static const float icon_height_scale = 0.037f;
    static const float header_spacing_scale = 0.011f;
    static const float action_spacing_scale = 0.0075f;

    static mgl::vec2f get_padding() {
        return (mgl::vec2f(padding_horizontal_scale, padding_vertical_scale) * get_theme().scale_height).floor();
    }

    static float scaled(float scale) {
        return std::floor(scale * get_theme().scale_height);
    }

    CaptureRow::CaptureRow(const char *title, mgl::Texture *icon, float width) :
        width(width),
        icon_sprite(icon),
        title(title, get_theme().title_font_desc.c_str()),
        status("", get_theme().body_font_desc.c_str()),
        settings_button(get_theme().body_font_desc.c_str(), "", mgl::vec2f(0.0f, 0.0f), get_color_theme().widget_bg_color)
    {
        settings_button.set_icon(&get_theme().settings_extra_small_texture);
        settings_button.set_icon_padding_scale(1.2f);
    }

    bool CaptureRow::on_event(mgl::Event &event, mgl::Window &window, mgl::vec2f offset) {
        if(!visible)
            return true;

        update_layout();
        const mgl::vec2f draw_pos = position + offset;

        if(!settings_button.on_event(event, window, draw_pos))
            return false;

        for(auto &action : actions) {
            if(!action->on_event(event, window, draw_pos))
                return false;
        }
        return true;
    }

    void CaptureRow::draw(mgl::Window &window, mgl::vec2f offset) {
        if(!visible)
            return;

        update_layout();
        const mgl::vec2f draw_pos = (position + offset).floor();
        draw_rectangle(window, draw_pos, get_size(), get_color_theme().panel_bg_color);

        const float icon_height = scaled(icon_height_scale);
        icon_sprite.set_height((int)icon_height);
        icon_sprite.set_color(active ? get_color_theme().tint_color : mgl::Color(255, 255, 255));
        icon_sprite.set_position((draw_pos + header_position + mgl::vec2f(0.0f, get_header_size().y * 0.5f - icon_height * 0.5f)).floor());
        window.draw(icon_sprite);

        const mgl::vec2f text_pos = draw_pos + header_position + mgl::vec2f(icon_sprite.get_size().x + scaled(header_spacing_scale), 0.0f);
        const float text_height = title.get_bounds().size.y + status.get_bounds().size.y;
        title.set_position((text_pos + mgl::vec2f(0.0f, get_header_size().y * 0.5f - text_height * 0.5f)).floor());
        window.draw(title);

        status.set_color(active ? get_color_theme().tint_color : mgl::Color(150, 150, 150));
        status.set_position((title.get_position() + mgl::vec2f(0.0f, title.get_bounds().size.y)).floor());
        window.draw(status);

        for(auto &action : actions) {
            action->draw(window, draw_pos);
        }
        settings_button.draw(window, draw_pos);
    }

    mgl::vec2f CaptureRow::get_size() {
        if(!visible)
            return {0.0f, 0.0f};

        update_layout();
        return mgl::vec2f(width, height).floor();
    }

    float CaptureRow::get_min_width() {
        const mgl::vec2f padding = get_padding();
        const float settings_width = scaled(action_spacing_scale) + get_action_height();
        return std::ceil(padding.x * 2.0f + get_header_size().x + scaled(header_spacing_scale) + get_actions_width() + settings_width);
    }

    void CaptureRow::set_width(float width) {
        this->width = width;
    }

    ActionButton* CaptureRow::add_action(mgl::Texture *icon, const char *text, std::function<void()> on_click) {
        auto action = std::make_unique<ActionButton>(icon, text);
        action->on_click = std::move(on_click);
        ActionButton *action_ptr = action.get();
        actions.push_back(std::move(action));
        return action_ptr;
    }

    void CaptureRow::set_settings_action(std::function<void()> on_click) {
        settings_button.on_click = std::move(on_click);
    }

    void CaptureRow::set_status(std::string_view status, bool active) {
        this->status.set_string(status);
        this->active = active;
    }

    void CaptureRow::reserve_width_for_status(std::string_view status) {
        const float status_width = mgl::Text(status, get_theme().body_font_desc.c_str()).get_bounds().size.x;
        reserved_status_width = std::max(reserved_status_width, status_width);
    }

    void CaptureRow::update_layout() {
        const mgl::vec2f padding = get_padding();
        const mgl::vec2f header_size = get_header_size();
        const float action_spacing = scaled(action_spacing_scale);
        const float action_height = get_action_height();
        const float line_height = std::max(header_size.y, action_height);
        const float actions_y = padding.y + (line_height - action_height) * 0.5f;
        header_position = mgl::vec2f(padding.x, padding.y + (line_height - header_size.y) * 0.5f).floor();

        const float settings_x = width - padding.x - action_height;
        settings_button.set_size(mgl::vec2f(action_height, action_height));
        settings_button.set_position(mgl::vec2f(settings_x, actions_y).floor());

        mgl::vec2f action_pos(settings_x - action_spacing - get_actions_width(), actions_y);
        for(auto &action : actions) {
            action->set_position(action_pos.floor());
            action_pos.x += action->get_size().x + action_spacing;
        }

        height = padding.y * 2.0f + line_height;
    }

    mgl::vec2f CaptureRow::get_header_size() {
        const float icon_height = scaled(icon_height_scale);
        icon_sprite.set_height((int)icon_height);
        const float status_width = std::max(status.get_bounds().size.x, reserved_status_width);
        const float text_width = std::max(title.get_bounds().size.x, status_width);
        const float text_height = title.get_bounds().size.y + status.get_bounds().size.y;
        return mgl::vec2f(icon_sprite.get_size().x + scaled(header_spacing_scale) + text_width, std::max(icon_height, text_height)).floor();
    }

    float CaptureRow::get_actions_width() {
        float actions_width = 0.0f;
        for(auto &action : actions) {
            if(actions_width > 0.0f)
                actions_width += scaled(action_spacing_scale);
            actions_width += action->get_size().x;
        }
        return actions_width;
    }

    float CaptureRow::get_action_height() {
        return actions.empty() ? 0.0f : actions.front()->get_size().y;
    }
}
