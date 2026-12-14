#include "../../include/gui/GsrPage.hpp"
#include "../../include/gui/Utils.hpp"
#include "../../include/Theme.hpp"

#include <mglpp/graphics/Sprite.hpp>
#include <mglpp/window/Window.hpp>

#include <cmath>

namespace gsr {
    static const float button_spacing_scale = 0.015f;
    static const float side_width_scale = 16.0f / 9.0f / 10.0f;
    static const float horizontal_spacing_scale = 16.0f / 9.0f / 50.0f;
    static const float button_height_scale = 1.0f / 15.0f;
    static const float page_width_scale = 0.716f;
    static const float page_height_scale = 0.7f;
    static const float margin_scale = 0.02f;
    static const float outer_margin_scale = 0.02f;
    static const float compact_header_height_scale = 0.037f;
    static const float compact_margin_scale = 0.013f;
    static const float compact_scrollbar_margin_scale = 0.004f;
    static const float compact_min_window_width_scale = 0.695f;
    static const float compact_header_padding_scale = 0.012f;
    static const float compact_button_padding_scale = 0.012f;
    static const float compact_button_spacing_scale = 0.008f;
    static const float side_header_widget_spacing_scale = 0.018f;

    static float scaled(float scale) {
        return std::floor(scale * get_theme().scale_height);
    }

    static float get_side_width() {
        return scaled(side_width_scale);
    }

    static float get_side_button_height() {
        return scaled(button_height_scale);
    }

    static float get_header_height() {
        return scaled(compact_header_height_scale);
    }

    static void set_button_width_to_text(Button *button, float height) {
        button->set_size(mgl::vec2f(0.0f, height));
        button->set_size(mgl::vec2f(button->get_size().x + 2.0f * scaled(compact_button_padding_scale), height));
    }

    GsrPage::GsrPage(const char *top_text, const char *bottom_text) :
        top_text(top_text, get_theme().title_font_desc.c_str()),
        bottom_text(bottom_text, get_theme().title_font_desc.c_str()),
        icon_texture(&get_theme().settings_texture)
    {

    }

    bool GsrPage::on_event(mgl::Event &event, mgl::Window &window, mgl::vec2f) {
        if(!visible)
            return true;

        for(size_t i = 0; i < buttons.size(); ++i) {
            ButtonItem &button_item = buttons[i];
            if(!button_item.button->on_event(event, window, mgl::vec2f(0.0f, 0.0f)))
                return false;
        }

        if(header_widget && !header_widget->on_event(event, window, mgl::vec2f(0.0f, 0.0f)))
            return false;

        const mgl::vec2f content_page_position = get_children_position();

        Widget *selected_widget = selected_child_widget;

        if(selected_widget && selected_widget != header_widget.get()) {
            if(!selected_widget->on_event(event, window, content_page_position))
                return false;
        }

        // Process widgets by visibility (backwards)
        return widgets.for_each_reverse([selected_widget, &window, &event, content_page_position](std::unique_ptr<Widget> &widget) {
            Widget *p = widget.get();
            if(p != selected_widget) {
                if(!p->on_event(event, window, content_page_position))
                    return false;
            }
            return true;
        });
    }

    void GsrPage::draw(mgl::Window &window, mgl::vec2f) {
        if(!visible)
            return;

        if(uses_compact_layout()) {
            if(!get_theme().windowed) {
                const mgl::vec2f page_position(0.0f, get_theme().top_bar_height);
                const mgl::vec2f page_size = get_theme().window_size.floor() - page_position;
                draw_rectangle_with_top_accent(window, page_position, page_size, get_color_theme().page_bg_color, get_color_theme().tint_color, get_border_size());
            }
            draw_header(window);
        } else {
            const mgl::vec2f content_page_position = get_content_position();
            const mgl::vec2f content_page_size = get_size();
            draw_rectangle_with_top_accent(window, content_page_position, content_page_size, get_color_theme().page_bg_color, get_color_theme().tint_color, get_border_size());
            draw_page_label(window, content_page_position);
            draw_buttons(window, content_page_position, content_page_size);
            position_side_header_widget(content_page_position);
        }

        draw_children(window, get_children_position());
        if(header_widget)
            header_widget->draw(window, mgl::vec2f(0.0f, 0.0f));
    }

    void GsrPage::draw_page_label(mgl::Window &window, mgl::vec2f body_pos) {
        const mgl::vec2f background_size = mgl::vec2f(get_side_width(), get_side_width());
        const mgl::vec2f background_pos = body_pos.floor() - mgl::vec2f(background_size.x + scaled(horizontal_spacing_scale), 0.0f).floor();
        draw_rectangle(window, background_pos, background_size, mgl::Color(0, 0, 0, 255));

        const int text_margin = background_size.y * 0.085;

        top_text.set_position((background_pos + mgl::vec2f(background_size.x * 0.5f - top_text.get_bounds().size.x * 0.5f, text_margin)).floor());
        window.draw(top_text);

        mgl::Sprite icon(icon_texture);
        icon.set_height((int)(background_size.y * 0.5f));
        icon.set_position((background_pos + background_size * 0.5f - icon.get_size() * 0.5f).floor());
        window.draw(icon);

        bottom_text.set_position((background_pos + mgl::vec2f(background_size.x * 0.5f - bottom_text.get_bounds().size.x * 0.5f, background_size.y - bottom_text.get_bounds().size.y - text_margin)).floor());
        window.draw(bottom_text);
    }

    void GsrPage::draw_buttons(mgl::Window &window, mgl::vec2f body_pos, mgl::vec2f body_size) {
        float offset_y = 0.0f;
        for(size_t i = 0; i < buttons.size(); ++i) {
            ButtonItem &button_item = buttons[i];
            if(!button_item.button->is_visible())
                continue;

            button_item.button->set_size(mgl::vec2f(get_side_width(), get_side_button_height()));
            button_item.button->set_bg_color(button_item.color);
            button_item.button->set_bg_hover_color(button_item.color);
            button_item.button->set_position(body_pos + mgl::vec2f(body_size.x + scaled(horizontal_spacing_scale), offset_y).floor());
            button_item.button->draw(window, mgl::vec2f(0.0f, 0.0f));
            offset_y += button_item.button->get_size().y + scaled(button_spacing_scale);
        }
    }

    void GsrPage::position_side_header_widget(mgl::vec2f body_pos) {
        if(!header_widget)
            return;

        const mgl::vec2f margin_top_left = get_margin_top_left();
        const float inner_width = get_size().x - get_margin_size().x;
        const float x = inner_width * 0.5f - header_widget->get_size().x * 0.5f;
        header_widget->set_position((body_pos + margin_top_left + mgl::vec2f(x, 0.0f)).floor());
    }

    void GsrPage::draw_header(mgl::Window &window) {
        const float margin = scaled(compact_margin_scale);
        const float header_y = get_header_y();
        const float label_end_x = margin + draw_header_label(window, mgl::vec2f(margin, header_y));
        const float buttons_start_x = draw_header_buttons(window, mgl::vec2f(std::floor(get_theme().window_size.x) - margin, header_y));
        position_header_widget(header_y, label_end_x, buttons_start_x);
    }

    float GsrPage::draw_header_label(mgl::Window &window, mgl::vec2f header_pos) {
        const float header_height = get_header_height();
        const float padding = scaled(compact_header_padding_scale);

        mgl::Sprite icon(icon_texture);
        icon.set_height((int)(header_height * 0.6f));

        const mgl::vec2f background_size = mgl::vec2f(std::max(header_height, padding + icon.get_size().x + padding), header_height).floor();
        draw_rectangle(window, header_pos.floor(), background_size, mgl::Color(0, 0, 0, 255));

        icon.set_position((header_pos + background_size * 0.5f - icon.get_size() * 0.5f).floor());
        window.draw(icon);
        return background_size.x;
    }

    float GsrPage::draw_header_buttons(mgl::Window &window, mgl::vec2f header_right_pos) {
        const float header_height = get_header_height();
        float offset_x = header_right_pos.x;
        for(auto it = buttons.rbegin(); it != buttons.rend(); ++it) {
            Button *button = it->button.get();
            if(!button->is_visible())
                continue;

            const bool same_color_as_page = it->color == get_color_theme().page_bg_color;
            const mgl::Color bg_color = same_color_as_page ? get_color_theme().widget_bg_color : it->color;
            button->set_bg_color(bg_color);
            button->set_bg_hover_color(bg_color);
            set_button_width_to_text(button, header_height);

            offset_x -= button->get_size().x;
            button->set_position(mgl::vec2f(offset_x, header_right_pos.y).floor());
            button->draw(window, mgl::vec2f(0.0f, 0.0f));
            offset_x -= scaled(compact_button_spacing_scale);
        }
        return offset_x + scaled(compact_button_spacing_scale);
    }

    void GsrPage::position_header_widget(float header_y, float space_start_x, float space_end_x) {
        if(!header_widget)
            return;

        const float spacing = scaled(compact_button_spacing_scale);
        const mgl::vec2f widget_size = header_widget->get_size();
        const float centered_x = get_theme().window_size.x * 0.5f - widget_size.x * 0.5f;
        const float x = std::max(space_start_x + spacing, std::min(centered_x, space_end_x - spacing - widget_size.x));
        header_widget->set_position(mgl::vec2f(x, header_y + get_header_height() * 0.5f - widget_size.y * 0.5f).floor());
    }

    void GsrPage::draw_children(mgl::Window &window, mgl::vec2f position) {
        Widget *selected_widget = selected_child_widget;

        const mgl::Scissor prev_scissor = window.get_scissor();
        window.set_scissor({position.to_vec2i(), get_inner_size().to_vec2i()});

        for(size_t i = 0; i < widgets.size(); ++i) {
            auto &widget = widgets[i];
            if(widget.get() != selected_widget)
                widget->draw(window, position);
        }

        if(selected_widget && selected_widget != header_widget.get())
            selected_widget->draw(window, position);

        window.set_scissor(prev_scissor);
    }

    mgl::vec2f GsrPage::get_size() {
        if(!visible)
            return {0.0f, 0.0f};

        if(uses_compact_layout()) {
            const mgl::vec2f window_size = get_theme().window_size.floor();
            return mgl::vec2f(window_size.x, window_size.y - get_compact_header_bottom());
        } else {
            return mgl::vec2f(get_page_width(), scaled(page_height_scale));
        }
    }

    mgl::vec2f GsrPage::get_inner_size() {
        if(!visible)
            return {0.0f, 0.0f};

        return get_size() - get_margin_size() - mgl::vec2f(0.0f, get_side_header_widget_area_height());
    }

    void GsrPage::set_width(float width) {
        this->width = width;
    }

    void GsrPage::add_button(const std::string &text, const std::string &id, mgl::Color color) {
        auto button = std::make_unique<Button>(get_theme().title_font_desc.c_str(), text.c_str(), mgl::vec2f(get_side_width(), get_side_button_height()), color);
        button->set_border_scale(0.003f);
        button->on_click = [this, id]() {
            if(on_click)
                on_click(id);
        };
        buttons.push_back({ std::move(button), id, color });
    }

    void GsrPage::set_button_visible(const std::string &id, bool visible) {
        for(ButtonItem &button_item : buttons) {
            if(button_item.id == id)
                button_item.button->set_visible(visible);
        }
    }

    void GsrPage::set_icon(mgl::Texture *texture) {
        icon_texture = texture;
    }

    void GsrPage::set_header_widget(std::unique_ptr<Widget> widget) {
        widget->parent_widget = this;
        header_widget = std::move(widget);
    }

    void GsrPage::on_window_resized() {
        if(on_resized)
            on_resized();
    }

    float GsrPage::get_compact_min_window_width() {
        return scaled(compact_min_window_width_scale);
    }

    bool GsrPage::uses_compact_layout() {
        if(get_theme().windowed)
            return true;

        const float outer_margin = scaled(outer_margin_scale);
        const float side_layout_width = get_page_width() + 2.0f * (get_side_width() + scaled(horizontal_spacing_scale) + outer_margin);
        const float side_layout_height = scaled(page_height_scale) + 2.0f * outer_margin;
        const mgl::vec2f window_size = get_theme().window_size;
        return window_size.x < side_layout_width || window_size.y < side_layout_height;
    }

    float GsrPage::get_page_width() const {
        if(width > 0.0f)
            return std::floor(width);
        else
            return scaled(page_width_scale);
    }

    float GsrPage::get_header_y() const {
        const float accent_height = get_theme().windowed ? 0.0f : std::floor(get_border_size());
        return get_theme().top_bar_height + accent_height + scaled(compact_margin_scale);
    }

    float GsrPage::get_compact_header_bottom() const {
        return get_header_y() + get_header_height();
    }

    float GsrPage::get_border_size() const {
        return 0.004f * get_theme().scale_height;
    }

    mgl::vec2f GsrPage::get_content_position() {
        if(uses_compact_layout())
            return mgl::vec2f(0.0f, get_compact_header_bottom());
        else
            return mgl::vec2f(get_theme().window_size * 0.5f - get_size() * 0.5f).floor();
    }

    mgl::vec2f GsrPage::get_children_position() {
        return get_content_position() + get_margin_top_left() + mgl::vec2f(0.0f, get_side_header_widget_area_height());
    }

    mgl::vec2f GsrPage::get_margin_top_left() {
        if(uses_compact_layout())
            return mgl::vec2f(scaled(compact_margin_scale), scaled(compact_margin_scale));
        else
            return mgl::vec2f(scaled(margin_scale), std::floor(get_border_size() + scaled(margin_scale)));
    }

    mgl::vec2f GsrPage::get_margin_size() {
        if(uses_compact_layout())
            return mgl::vec2f(scaled(compact_margin_scale) + scaled(compact_scrollbar_margin_scale), 2.0f * scaled(compact_margin_scale));
        else
            return mgl::vec2f(2.0f * scaled(margin_scale), get_border_size() + 2.0f * scaled(margin_scale));
    }

    float GsrPage::get_side_header_widget_area_height() {
        if(!header_widget || !header_widget->is_visible() || uses_compact_layout())
            return 0.0f;
        else
            return header_widget->get_size().y + scaled(side_header_widget_spacing_scale);
    }
}
