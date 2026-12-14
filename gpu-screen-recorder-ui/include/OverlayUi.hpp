#pragma once

#include "Ui.hpp"
#include "WindowUtils.hpp"
#include "gui/CustomRendererWidget.hpp"

#include <mglpp/graphics/Texture.hpp>
#include <mglpp/graphics/Sprite.hpp>
#include <mglpp/graphics/Rectangle.hpp>
#include <mglpp/graphics/Text.hpp>

namespace gsr {
    class OverlayUi : public Ui {
    public:
        OverlayUi(App &app);
        OverlayUi(const OverlayUi&) = delete;
        OverlayUi& operator=(const OverlayUi&) = delete;
        ~OverlayUi() override;

        void show() override;
        bool hides_for_other_windows() const override;
    private:
        std::unique_ptr<FrontPage> create_front_page() override;
        void recreate_pages() override;
        mgl::Color get_clear_color() const override;

        void on_hide() override;
        void handle_injected_events() override;
        bool on_event_before_pages(mgl::Event &event) override;
        void update() override;
        void wait_for_window_events(double timeout_seconds) override;
        void draw_background() override;
        void draw_foreground() override;

        void create_top_bar();
    private:
        struct TopBarButton {
            CustomRendererWidget widget{mgl::vec2f(0.0f, 0.0f)};
            bool pressed_inside = false;
        };

        struct TopBar {
            mgl::Rectangle background{mgl::vec2f(0.0f, 0.0f)};
            mgl::Text text;
            mgl::Sprite logo_sprite;
            TopBarButton close_button;
            TopBarButton switch_mode_button;
        };

        void setup_top_bar_button(TopBarButton &button, mgl::Texture *texture, std::function<void()> on_click);

        TopBar top_bar;
        mgl::vec2i window_pos = { 0, 0 };
    };
}
