#pragma once

#include "Widget.hpp"
#include "Label.hpp"
#include <mglpp/system/FloatRect.hpp>
#include <memory>

namespace gsr {
    class Subsection : public Widget {
    public:
        Subsection(const char *title, std::unique_ptr<Widget> inner_widget);
        Subsection(const Subsection&) = delete;
        Subsection& operator=(const Subsection&) = delete;
        virtual ~Subsection() override;

        bool on_event(mgl::Event &event, mgl::Window &window, mgl::vec2f offset) override;
        void draw(mgl::Window &window, mgl::vec2f offset) override;

        mgl::vec2f get_size() override;
        mgl::vec2f get_inner_size() override;

        Widget* get_inner_widget();
        void set_bg_color(mgl::Color color);
        mgl::FloatRect get_background_rect();
    private:
        float get_width();
        float get_title_height();
        mgl::vec2f get_background_size();
    private:
        Label label;
        std::unique_ptr<Widget> inner_widget;
        mgl::Color bg_color;
    };
}