#include "../../include/gui/List.hpp"
#include "../../include/Theme.hpp"

static float floor(float f) {
    return (int)f;
}

namespace gsr {
    // TODO: Add homogeneous option, using a specified max size of this list.

    List::List(Orientation orientation, Alignment content_alignment) : orientation(orientation), content_alignment(content_alignment) {}
    
    bool List::on_event(mgl::Event &event, mgl::Window &window, mgl::vec2f) {
        if(!visible)
            return true;

        // We want to store the selected child widget since it can change in the event loop below
        Widget *selected_widget = selected_child_widget;
        if(selected_widget) {
            if(!selected_widget->on_event(event, window, mgl::vec2f(0.0f, 0.0f)))
                return false;
        }

        // Process widgets by visibility (backwards)
        return widgets.for_each_reverse([selected_widget, &event, &window](std::unique_ptr<Widget> &widget) {
            // Ignore offset because widgets are positioned with offset in ::draw, this solution is simpler
            Widget *p = widget.get();
            if(p != selected_widget) {
                if(!p->on_event(event, window, mgl::vec2f(0.0f, 0.0f)))
                    return false;
            }
            return true;
        });
    }

    List::~List() {
        widgets.for_each([this](std::unique_ptr<Widget> &widget) {
            if(widget->parent_widget == this)
                widget->parent_widget = nullptr;
            return true;
        }, true);
    }

    void List::draw(mgl::Window &window, mgl::vec2f offset) {
        if(!visible)
            return;

        mgl::vec2f draw_pos = position + offset;
        offset = {0.0f, 0.0f};
        Widget *selected_widget = selected_child_widget;

        // TODO: Handle start/end alignment
        switch(orientation) {
            case Orientation::VERTICAL: {
                const mgl::vec2f size = get_size();
                const mgl::vec2f parent_inner_size = parent_widget ? parent_widget->get_inner_size() : mgl::vec2f(0.0f, 0.0f);
                const float spacing = get_spacing();
                bool first_visible_widget = true;
                for(size_t i = 0; i < widgets.size(); ++i) {
                    auto &widget = widgets[i];
                    if(!widget->visible)
                        continue;

                    if(!first_visible_widget)
                        draw_pos.y += spacing;
                    first_visible_widget = false;

                    const auto widget_size = widget->get_size();
                    // TODO: Do this parent widget alignment for horizontal alignment and for other types of widget alignment
                    // and other widgets.
                    // Also take this widget alignment into consideration in get_size.
                    if(widget->get_horizontal_alignment() == Widget::Alignment::CENTER && parent_inner_size.x > 0.001f)
                        offset.x = floor(parent_inner_size.x * 0.5f - widget_size.x * 0.5f);
                    else if(content_alignment == Alignment::CENTER)
                        offset.x = floor(size.x * 0.5f - widget_size.x * 0.5f);
                    else
                        offset.x = 0.0f;

                    widget->set_position(draw_pos + offset);
                    if(widget.get() != selected_widget)
                        widget->draw(window, mgl::vec2f(0.0f, 0.0f));
                    draw_pos.y += widget_size.y;
                }
                break;
            }
            case Orientation::HORIZONTAL: {
                layout_horizontal_rows([&window, draw_pos, selected_widget](Widget &widget, mgl::vec2f widget_position) {
                    widget.set_position(draw_pos + widget_position);
                    if(&widget != selected_widget)
                        widget.draw(window, mgl::vec2f(0.0f, 0.0f));
                });
                break;
            }
        }

        if(selected_widget)
            selected_widget->draw(window, mgl::vec2f(0.0f, 0.0f));
    }

    void List::add_widget(std::unique_ptr<Widget> widget) {
        widget->parent_widget = this;
        widgets.push_back(std::move(widget));
    }

    void List::remove_widget(Widget *widget) {
        widgets.remove(widget);
    }

    void List::replace_widget(Widget *widget, std::unique_ptr<Widget> new_widget) {
        widgets.replace_item(widget, std::move(new_widget));
    }

    void List::clear() {
        widgets.clear();
    }

    void List::for_each_child_widget(std::function<bool(std::unique_ptr<Widget> &widget)> callback) {
        widgets.for_each(callback);
    }

    Widget* List::get_child_widget_by_index(size_t index) const {
        if(index < widgets.size())
            return widgets[index].get();
        else
            return nullptr;
    }

    size_t List::get_num_children() const {
        return widgets.size();
    }

    void List::set_spacing(float spacing) {
        spacing_scale = spacing;
    }

    float List::get_spacing() const {
        return floor(spacing_scale * get_theme().scale_height);
    }

    void List::set_wrap_width(float width) {
        wrap_width = width;
    }

    mgl::vec2f List::layout_horizontal_rows(const std::function<void(Widget &widget, mgl::vec2f position)> &place_widget) {
        const float spacing = get_spacing();
        mgl::vec2f size;
        float row_y = 0.0f;
        size_t row_start = 0;

        while(row_start < widgets.size()) {
            float row_width = 0.0f;
            float row_height = 0.0f;
            bool row_has_widgets = false;
            size_t row_end = row_start;
            for(; row_end < widgets.size(); ++row_end) {
                Widget *widget = widgets[row_end].get();
                if(!widget->visible)
                    continue;

                const mgl::vec2f widget_size = widget->get_size();
                const float new_row_width = row_has_widgets ? row_width + spacing + widget_size.x : widget_size.x;
                if(row_has_widgets && wrap_width > 0.001f && new_row_width > wrap_width)
                    break;

                row_width = new_row_width;
                row_height = std::max(row_height, widget_size.y);
                row_has_widgets = true;
            }

            if(!row_has_widgets)
                break;

            if(place_widget) {
                float x = 0.0f;
                bool first_widget_in_row = true;
                for(size_t i = row_start; i < row_end; ++i) {
                    Widget *widget = widgets[i].get();
                    if(!widget->visible)
                        continue;

                    if(!first_widget_in_row)
                        x += spacing;
                    first_widget_in_row = false;

                    const mgl::vec2f widget_size = widget->get_size();
                    const float y = content_alignment == Alignment::CENTER ? floor(row_height * 0.5f - widget_size.y * 0.5f) : 0.0f;
                    place_widget(*widget, mgl::vec2f(x, row_y + y));
                    x += widget_size.x;
                }
            }

            size.x = std::max(size.x, row_width);
            size.y = row_y + row_height;
            row_y += row_height + spacing;
            row_start = row_end;
        }
        return size;
    }

    // TODO: Cache result
    mgl::vec2f List::get_size() {
        if(!visible)
            return {0.0f, 0.0f};

        mgl::vec2f size;
        switch(orientation) {
            case Orientation::VERTICAL: {
                const float spacing = get_spacing();
                bool first_visible_widget = true;
                for(size_t i = 0; i < widgets.size(); ++i) {
                    auto &widget = widgets[i];
                    if(!widget->visible)
                        continue;

                    if(!first_visible_widget)
                        size.y += spacing;
                    first_visible_widget = false;

                    const auto widget_size = widget->get_size();
                    size.x = std::max(size.x, widget_size.x);
                    size.y += widget_size.y;
                }
                break;
            }
            case Orientation::HORIZONTAL: {
                size = layout_horizontal_rows(nullptr);
                break;
            }
        }
        return size;
    }
}