#pragma once

#include "gui/PageStack.hpp"

#include <mglpp/window/Window.hpp>
#include <mglpp/window/Event.hpp>
#include <mglpp/graphics/Color.hpp>

#include <memory>

namespace gsr {
    class App;
    class FrontPage;
    enum class FrontPageAction;

    class Ui {
    public:
        Ui(App &app);
        Ui(const Ui&) = delete;
        Ui& operator=(const Ui&) = delete;
        virtual ~Ui() = default;

        virtual void show() = 0;
        void hide();
        bool is_visible() const;
        void close_all_pages();

        void handle_events();
        bool draw();
        void wait_for_events();

        // True if the ui covers the screen and has to be hidden when something else needs to be visible, such as a portal dialog
        virtual bool hides_for_other_windows() const = 0;

        void open_replay_settings_page();
        void open_record_settings_page();
        void open_stream_settings_page();
        void open_screenshot_settings_page();
        void open_recorded_videos_page();
        void open_settings_page(int scroll_y = 0);
    protected:
        virtual std::unique_ptr<FrontPage> create_front_page() = 0;
        virtual void recreate_pages();
        virtual mgl::Color get_clear_color() const = 0;

        virtual void on_hide() {}
        virtual void handle_injected_events() {}
        virtual bool on_event_before_pages(mgl::Event &event);
        virtual bool back_key_closes_ui() const;
        virtual void update() {}
        virtual void wait_for_window_events(double timeout_seconds);
        virtual void draw_background() {}
        virtual void draw_foreground() {}

        void on_event(mgl::Event &event);
        void reload_pages_next_frame();
        bool set_window_system(bool wayland);
    private:
        void on_front_page_action(FrontPageAction action);
        void reload_pages();
        void render();
        void send_initial_mouse_position();
    protected:
        App &app;
        std::unique_ptr<mgl::Window> window;
        mgl::vec2i window_size = { 1280, 720 };
        PageStack page_stack;
        FrontPage *front_page = nullptr;
        bool visible = false;
    private:
        mgl::Event event;
        bool drawn_first_frame = false;
        bool drew_previous_iteration = false;
        bool reload_ui = false;
        bool reopen_settings_after_reload = false;
        int pending_settings_scroll_y = 0;
    };
}
