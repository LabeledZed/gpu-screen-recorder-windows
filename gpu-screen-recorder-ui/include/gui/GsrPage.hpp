#pragma once

#include "Page.hpp"
#include "Button.hpp"

#include <functional>
#include <mglpp/graphics/Text.hpp>

namespace gsr {
    class GsrPage : public Page {
    public:
        GsrPage(const char *top_text, const char *bottom_text);
        GsrPage(const GsrPage&) = delete;
        GsrPage& operator=(const GsrPage&) = delete;

        bool on_event(mgl::Event &event, mgl::Window &window, mgl::vec2f offset) override;
        void draw(mgl::Window &window, mgl::vec2f offset) override;

        mgl::vec2f get_size() override;
        mgl::vec2f get_inner_size() override;

        void set_width(float width);
        void add_button(const std::string &text, const std::string &id, mgl::Color color);
        void set_button_visible(const std::string &id, bool visible);
        void set_icon(mgl::Texture *texture);
        void set_header_widget(std::unique_ptr<Widget> widget);

        void on_window_resized() override;

        static float get_compact_min_window_width();

        std::function<void(const std::string &id)> on_click;
        std::function<void()> on_resized;
    private:
        void draw_page_label(mgl::Window &window, mgl::vec2f body_pos);
        void draw_buttons(mgl::Window &window, mgl::vec2f body_pos, mgl::vec2f body_size);
        void position_side_header_widget(mgl::vec2f body_pos);
        void draw_header(mgl::Window &window);
        float draw_header_label(mgl::Window &window, mgl::vec2f header_pos);
        float draw_header_buttons(mgl::Window &window, mgl::vec2f header_right_pos);
        void position_header_widget(float header_y, float space_start_x, float space_end_x);
        void draw_children(mgl::Window &window, mgl::vec2f position);

        bool uses_compact_layout();
        float get_page_width() const;
        float get_header_y() const;
        float get_compact_header_bottom() const;
        float get_border_size() const;
        mgl::vec2f get_content_position();
        mgl::vec2f get_children_position();
        mgl::vec2f get_margin_top_left();
        mgl::vec2f get_margin_size();
        float get_side_header_widget_area_height();
    private:
        struct ButtonItem {
            std::unique_ptr<Button> button;
            std::string id;
            mgl::Color color;
        };

        float width = 0.0f;
        mgl::Text top_text;
        mgl::Text bottom_text;
        mgl::Texture *icon_texture = nullptr;
        std::vector<ButtonItem> buttons;
        std::unique_ptr<Widget> header_widget;
    };
}