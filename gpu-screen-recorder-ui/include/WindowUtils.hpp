#pragma once

#include <mglpp/system/vec.hpp>
#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include "Win32Compat.hpp"

struct wl_display;

namespace gsr {
    enum class WindowCaptureType {
        FOCUSED,
        CURSOR
    };

    struct Monitor {
        mgl::vec2i position; // Logical position on Wayland
        mgl::vec2i size;     // Logical size on Wayland
        std::string name;
    };

    struct DrawableGeometry {
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
    };

    std::optional<std::string> get_window_title(Display *dpy, Window window);
    Window get_focused_window(Display *dpy, WindowCaptureType cap_type, bool fallback_cursor_focused = true);
    std::string window_title_utf8_sanitize(const char *str, int size);
    std::string get_focused_window_name(Display *dpy, WindowCaptureType window_capture_type, bool fallback_cursor_focused = true, std::string_view ignore_window_class = "", Window *window_out = nullptr);
    std::string get_window_name_at_position(Display *dpy, mgl::vec2i position, std::string_view ignore_window_class, Window *window_out = nullptr);
    std::string get_window_name_at_cursor_position(Display *dpy, std::string_view ignore_window_class, Window *window_out = nullptr);
    // Returns -1 if the window doesn't have a process id
    pid_t get_window_pid(Display *dpy, Window window);
    // Returns None if no visible top-level window has the class. Returns the topmost window if there are multiple matches
    Window get_top_level_window_by_class(Display *dpy, std::string_view class_name);
    void set_window_size_not_resizable(Display *dpy, Window window, int width, int height);
    Window window_get_target_window_child(Display *display, Window window);
    unsigned char* window_get_property(Display *dpy, Window window, Atom property_type, const char *property_name, unsigned int *property_size);
    mgl::vec2i get_cursor_position(Display *dpy, Window *window);
    mgl::vec2i create_window_get_center_position(Display *display);
    std::string get_window_manager_name(Display *display);
    bool is_compositor_running(Display *dpy, int screen);
    std::vector<Monitor> get_monitors(Display *dpy);
    /* Returns true if the two monitor names refer to the same drm connector. The display server monitor
       names are not always the same as the drm monitor names (gnome names the HDMI-A-1 connector HDMI-1) */
    bool monitor_names_equal(std::string_view name1, std::string_view name2);
    const Monitor* find_monitor_at_position(const std::vector<Monitor> &monitors, mgl::vec2i pos);
    const Monitor* find_monitor_by_name(const std::vector<Monitor> &monitors, const std::string &name);
    std::vector<Monitor> get_monitors_wayland(struct wl_display *dpy);
    bool is_any_mouse_button_pressed(Display *dpy);
    void xi_grab_all_mouse_devices(Display *dpy);
    void xi_ungrab_all_mouse_devices_and_warp_pointer(Display *dpy, mgl::vec2i position);
    void window_set_fullscreen(Display *dpy, Window window, bool fullscreen);
    bool window_is_fullscreen(Display *display, Window window);
    bool get_drawable_geometry(Display *display, Drawable drawable, DrawableGeometry *geometry);
    std::optional<Monitor> get_monitor_by_window_center(Display *display, Window window);
    bool set_window_wm_state(Display *dpy, Window window, Atom atom);
    void make_window_click_through(Display *display, Window window);
    bool make_window_sticky(Display *dpy, Window window);
    bool hide_window_from_taskbar(Display *dpy, Window window);
}