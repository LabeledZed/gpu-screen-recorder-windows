#pragma once

#include "RegionSelector.hpp"

namespace gsr {
    class RegionSelectorWin32 : public RegionSelector {
    public:
        RegionSelectorWin32();
        ~RegionSelectorWin32() override;

        bool start(SelectionType selection_type, mgl::Color border_color) override;
        void stop() override;
        void cancel() override;
        bool is_started() const override { return started; }

        bool failed() const override { return has_failed; }
        void handle_event(void *native_event) override;
        bool take_selection() override;
        bool take_canceled() override;
        Region get_region_selection(Display *x11_dpy, struct wl_display *wayland_dpy) const override;
        Window get_window_selection() const override;
        SelectionType get_selection_type() const override { return selection_type; }
    private:
        struct Impl;
        Impl *impl = nullptr;
        bool started = false;
        bool has_failed = false;
        bool selection_ready = false;
        bool canceled = false;
        SelectionType selection_type = SelectionType::NONE;
        Region selected_region{};
        Window selected_window = None;
    };
}
