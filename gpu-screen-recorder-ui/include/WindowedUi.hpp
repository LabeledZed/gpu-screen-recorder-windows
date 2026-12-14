#pragma once

#include "Ui.hpp"

namespace gsr {
    class WindowedFrontPage;

    class WindowedUi : public Ui {
    public:
        WindowedUi(App &app);
        WindowedUi(const WindowedUi&) = delete;
        WindowedUi& operator=(const WindowedUi&) = delete;
        ~WindowedUi() override;

        void show() override;
        bool hides_for_other_windows() const override;
    private:
        std::unique_ptr<FrontPage> create_front_page() override;
        void recreate_pages() override;
        mgl::Color get_clear_color() const override;

        void on_hide() override;
        bool on_event_before_pages(mgl::Event &event) override;
        bool back_key_closes_ui() const override;
        void update() override;

        bool create_window(mgl::vec2i size);
        mgl::vec2i get_creation_window_size() const;
        void on_window_resized();
        void update_scale();
        void update_window_size();
        void update_window_fullscreen();

        mgl::vec2i get_front_page_window_size();
        mgl::vec2i get_other_pages_min_window_size() const;
        void update_front_page_window_size();
        void update_window_sizing();
        void resize_window(mgl::vec2i size);
        void remember_other_pages_window_size();
        void center_window_on_cursor_monitor();
    private:
        struct WindowSizing {
            mgl::vec2i front_page_size;
            bool showing_front_page = true;
            bool update_pending = false;
            bool other_pages_size_changed = false;
        };

        WindowedFrontPage *windowed_front_page = nullptr;
        float scale = 1.0f;
        bool fullscreen = false;
        WindowSizing sizing;
    };
}
