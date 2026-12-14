#pragma once

#include "Widget.hpp"

#include <functional>
#include <mglpp/graphics/Text.hpp>
#include <mglpp/graphics/Sprite.hpp>

namespace gsr {
    class ActionButton : public Widget {
    public:
        ActionButton(mgl::Texture *icon, const char *text);
        ActionButton(const ActionButton&) = delete;
        ActionButton& operator=(const ActionButton&) = delete;

        bool on_event(mgl::Event &event, mgl::Window &window, mgl::vec2f offset) override;
        void draw(mgl::Window &window, mgl::vec2f offset) override;

        mgl::vec2f get_size() override;

        void set_icon(mgl::Texture *icon);
        void set_text(std::string_view text);
        void reserve_width_for_text(std::string_view text);
        void set_description(std::string_view description);
        void set_enabled(bool enabled);

        std::function<void()> on_click;
    private:
        float get_icon_size();
    private:
        mgl::Sprite icon_sprite;
        mgl::Text text;
        mgl::Text description;
        float reserved_text_width = 0.0f;
        bool enabled = true;
    };
}
