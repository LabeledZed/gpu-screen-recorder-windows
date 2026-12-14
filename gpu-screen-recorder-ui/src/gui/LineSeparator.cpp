#include "../../include/gui/LineSeparator.hpp"
#include "../../include/gui/Subsection.hpp"
#include "../../include/gui/Utils.hpp"
#include "../../include/Theme.hpp"

#include <mglpp/window/Window.hpp>

namespace gsr {
    static const float height_scale = 0.001f;

    static Subsection* get_parent_subsection(Widget *widget) {
        for(Widget *parent = widget->get_parent_widget(); parent; parent = parent->get_parent_widget()) {
            Subsection *subsection = dynamic_cast<Subsection*>(parent);
            if(subsection)
                return subsection;
        }
        return nullptr;
    }

    LineSeparator::LineSeparator(Orientation orientation) : orientation(orientation) {
        
    }

    bool LineSeparator::on_event(mgl::Event&, mgl::Window&, mgl::vec2f) {
        return true;
    }

    void LineSeparator::draw(mgl::Window &window, mgl::vec2f offset) {
        if(!visible)
            return;

        mgl::vec2f draw_pos = position + offset;
        mgl::vec2f size = get_size();

        Subsection *subsection = get_parent_subsection(this);
        if(subsection) {
            const mgl::FloatRect background_rect = subsection->get_background_rect();
            draw_pos.x = background_rect.position.x;
            size.x = background_rect.size.x;
        } else if(parent_widget) {
            size.x = parent_widget->get_size().x;
        }

        draw_rectangle(window, draw_pos.floor(), size.floor(), get_color_theme().page_bg_color);
    }

    mgl::vec2f LineSeparator::get_size() {
        if(!visible)
            return {0.0f, 0.0f};

        return mgl::vec2f(0.0f, std::max(1.0f, height_scale * get_theme().scale_height)).floor();
    }
}