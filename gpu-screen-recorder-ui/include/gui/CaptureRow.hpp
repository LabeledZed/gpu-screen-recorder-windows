#pragma once

#include "ActionButton.hpp"
#include "Button.hpp"

#include <memory>
#include <vector>

namespace gsr {
    class CaptureRow : public Widget {
    public:
        CaptureRow(const char *title, mgl::Texture *icon, float width);
        CaptureRow(const CaptureRow&) = delete;
        CaptureRow& operator=(const CaptureRow&) = delete;

        bool on_event(mgl::Event &event, mgl::Window &window, mgl::vec2f offset) override;
        void draw(mgl::Window &window, mgl::vec2f offset) override;

        mgl::vec2f get_size() override;
        float get_min_width();
        void set_width(float width);

        ActionButton* add_action(mgl::Texture *icon, const char *text, std::function<void()> on_click);
        void set_settings_action(std::function<void()> on_click);
        void set_status(std::string_view status, bool active);
        void reserve_width_for_status(std::string_view status);
    private:
        void update_layout();
        mgl::vec2f get_header_size();
        float get_actions_width();
        float get_action_height();
    private:
        float width;
        float height = 0.0f;
        mgl::Sprite icon_sprite;
        mgl::Text title;
        mgl::Text status;
        float reserved_status_width = 0.0f;
        bool active = false;
        std::vector<std::unique_ptr<ActionButton>> actions;
        Button settings_button;
        mgl::vec2f header_position;
    };
}
