#include "../../include/gui/Subsection.hpp"
#include "../../include/gui/List.hpp"
#include "../../include/gui/Utils.hpp"
#include "../../include/Theme.hpp"

#include <mglpp/window/Window.hpp>

namespace gsr {
    static const float margin_top_scale = 0.012f;
    static const float margin_bottom_scale = 0.012f;
    static const float margin_left_scale = 0.015f;
    static const float margin_right_scale = 0.015f;
    static const float title_spacing_scale = 0.010f;

    static mgl::vec2f get_margin_top_left() {
        return mgl::vec2f(margin_left_scale, margin_top_scale) * mgl::vec2f(get_theme().scale_height, get_theme().scale_height);
    }

    static mgl::vec2f get_margin_size() {
        return mgl::vec2f(margin_left_scale + margin_right_scale, margin_top_scale + margin_bottom_scale) * mgl::vec2f(get_theme().scale_height, get_theme().scale_height);
    }

    Subsection::Subsection(const char *title, std::unique_ptr<Widget> inner_widget) :
        label(get_theme().title_font_desc.c_str(), title ? title : "", get_color_theme().text_color),
        inner_widget(std::move(inner_widget)),
        bg_color(get_color_theme().panel_bg_color)
    {
        this->inner_widget->parent_widget = this;
    }

    Subsection::~Subsection() {
        if(inner_widget->parent_widget == this)
            inner_widget->parent_widget = nullptr;
    }
    
    bool Subsection::on_event(mgl::Event &event, mgl::Window &window, mgl::vec2f) {
        if(!visible)
            return true;

        return inner_widget->on_event(event, window, mgl::vec2f(0.0f, 0.0f));
    }

    void Subsection::draw(mgl::Window &window, mgl::vec2f offset) {
        if(!visible)
            return;

        mgl::vec2f draw_pos = position + offset;
        if(!label.get_text().empty())
            label.draw(window, draw_pos);

        draw_pos.y += get_title_height();
        draw_rectangle(window, draw_pos, get_background_size(), bg_color);

        inner_widget->set_position(draw_pos + get_margin_top_left());
        inner_widget->draw(window, mgl::vec2f(0.0f, 0.0f));
    }

    mgl::vec2f Subsection::get_size() {
        if(!visible)
            return {0.0f, 0.0f};

        return mgl::vec2f(get_width(), get_title_height() + inner_widget->get_size().y + get_margin_size().y);
    }

    mgl::vec2f Subsection::get_inner_size() {
        if(!visible)
            return {0.0f, 0.0f};

        return get_size() - get_margin_size();
    }

    float Subsection::get_width() {
        for(Widget *parent = parent_widget; parent; parent = parent->parent_widget) {
            if(Subsection *parent_subsection = dynamic_cast<Subsection*>(parent))
                return parent_subsection->get_width() - get_margin_size().x;
            else if(!dynamic_cast<List*>(parent))
                return parent->get_inner_size().x;
        }
        return inner_widget->get_size().x + get_margin_size().x;
    }

    float Subsection::get_title_height() {
        return !label.get_text().empty() ? (label.get_size().y + title_spacing_scale * get_theme().scale_height) : 0.0f;
    }

    Widget* Subsection::get_inner_widget() {
        return inner_widget.get();
    }

    void Subsection::set_bg_color(mgl::Color color) {
        bg_color = color;
    }

    mgl::FloatRect Subsection::get_background_rect() {
        return mgl::FloatRect(inner_widget->get_position() - get_margin_top_left(), get_background_size());
    }

    mgl::vec2f Subsection::get_background_size() {
        return get_size() - mgl::vec2f(0.0f, get_title_height());
    }
}
