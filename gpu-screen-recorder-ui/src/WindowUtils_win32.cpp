#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>
#include <cstring>

#include "../include/WindowUtils.hpp"
#include "../include/Win32Compat.hpp"

namespace gsr {

std::optional<std::string> get_window_title(Display*, Window window) {
    HWND hwnd = (HWND)window;
    if(!hwnd || !IsWindow(hwnd))
        return std::nullopt;
    int len = GetWindowTextLengthW(hwnd);
    if(len <= 0)
        return std::string("");
    std::wstring buf((size_t)len + 1, L'\0');
    int got = GetWindowTextW(hwnd, &buf[0], len + 1);
    buf.resize((size_t)(got > 0 ? got : 0));
    return win32_wide_to_utf8(buf);
}

Window get_focused_window(Display*, WindowCaptureType cap_type, bool fallback_cursor_focused) {
    if(cap_type == WindowCaptureType::CURSOR) {
        POINT pt;
        if(GetCursorPos(&pt)) {
            HWND h = WindowFromPoint(pt);
            if(h) {
                HWND root = GetAncestor(h, GA_ROOT);
                if(root) return (Window)root;
                return (Window)h;
            }
        }
        if(!fallback_cursor_focused)
            return None;
    }
    HWND fg = GetForegroundWindow();
    return fg ? (Window)fg : None;
}

std::string window_title_utf8_sanitize(const char *str, int size) {
    if(!str || size <= 0) return "";
    std::string out;
    out.reserve((size_t)size);
    for(int i = 0; i < size && str[i] != '\0'; ++i) {
        unsigned char c = (unsigned char)str[i];
        if(c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
            out.push_back('_');
        else if(c >= 0x20)
            out.push_back((char)c);
    }
    while(!out.empty() && (out.back() == ' ' || out.back() == '.'))
        out.pop_back();
    return out;
}

static bool hwnd_matches_ignore_class(HWND hwnd, std::string_view ignore_window_class) {
    if(ignore_window_class.empty())
        return false;
    WCHAR cls[128];
    int len = GetClassNameW(hwnd, cls, 128);
    if(len <= 0) return false;
    std::string s = win32_wide_to_utf8(std::wstring(cls, (size_t)len));
    return s == ignore_window_class;
}

std::string get_focused_window_name(Display *dpy, WindowCaptureType window_capture_type, bool fallback_cursor_focused, std::string_view ignore_window_class, Window *window_out) {
    Window w = get_focused_window(dpy, window_capture_type, fallback_cursor_focused);
    if(w == None) {
        if(window_out) *window_out = None;
        return "";
    }
    if(hwnd_matches_ignore_class((HWND)w, ignore_window_class)) {
        if(window_out) *window_out = None;
        return "";
    }
    if(window_out) *window_out = w;
    auto title = get_window_title(dpy, w);
    if(!title || title->empty()) return "";
    return window_title_utf8_sanitize(title->c_str(), (int)title->size());
}

std::string get_window_name_at_position(Display *dpy, mgl::vec2i position, std::string_view ignore_window_class, Window *window_out) {
    POINT pt = { position.x, position.y };
    HWND h = WindowFromPoint(pt);
    if(h) h = GetAncestor(h, GA_ROOT);
    if(!h || hwnd_matches_ignore_class(h, ignore_window_class)) {
        if(window_out) *window_out = None;
        return "";
    }
    if(window_out) *window_out = (Window)h;
    auto title = get_window_title(dpy, (Window)h);
    if(!title) return "";
    return window_title_utf8_sanitize(title->c_str(), (int)title->size());
}

std::string get_window_name_at_cursor_position(Display *dpy, std::string_view ignore_window_class, Window *window_out) {
    POINT pt;
    if(!GetCursorPos(&pt)) {
        if(window_out) *window_out = None;
        return "";
    }
    return get_window_name_at_position(dpy, { pt.x, pt.y }, ignore_window_class, window_out);
}

pid_t get_window_pid(Display*, Window window) {
    HWND hwnd = (HWND)window;
    if(!hwnd || !IsWindow(hwnd)) return -1;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    return pid ? (pid_t)pid : -1;
}

Window get_top_level_window_by_class(Display*, std::string_view class_name) {
    if(class_name.empty()) return None;
    std::wstring wcls = win32_utf8_to_wide(std::string(class_name));
    HWND h = FindWindowW(wcls.c_str(), nullptr);
    return h ? (Window)h : None;
}

void set_window_size_not_resizable(Display*, Window window, int width, int height) {
    HWND hwnd = (HWND)window;
    if(!hwnd || !IsWindow(hwnd)) return;
    LONG style = GetWindowLongW(hwnd, GWL_STYLE);
    style &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
    SetWindowLongW(hwnd, GWL_STYLE, style);
    RECT r = { 0, 0, width, height };
    AdjustWindowRectEx(&r, (DWORD)style, FALSE, (DWORD)GetWindowLongW(hwnd, GWL_EXSTYLE));
    SetWindowPos(hwnd, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_FRAMECHANGED);
}

Window window_get_target_window_child(Display*, Window window) {
    return window;
}

unsigned char* window_get_property(Display*, Window, Atom, const char*, unsigned int *property_size) {
    if(property_size) *property_size = 0;
    return nullptr;
}

mgl::vec2i get_cursor_position(Display*, Window *window) {
    POINT pt = { 0, 0 };
    GetCursorPos(&pt);
    if(window) {
        HWND h = WindowFromPoint(pt);
        *window = h ? (Window)GetAncestor(h, GA_ROOT) : None;
    }
    return { pt.x, pt.y };
}

mgl::vec2i create_window_get_center_position(Display*) {
    POINT pt = { 0, 0 };
    GetCursorPos(&pt);
    HMONITOR hmon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if(GetMonitorInfoW(hmon, &mi)) {
        return {
            (mi.rcMonitor.left + mi.rcMonitor.right) / 2,
            (mi.rcMonitor.top + mi.rcMonitor.bottom) / 2
        };
    }
    return { GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2 };
}

std::string get_window_manager_name(Display*) {
    return "DWM";
}

bool is_compositor_running(Display*, int) {
    BOOL enabled = TRUE;
    DwmIsCompositionEnabled(&enabled);
    return enabled != FALSE;
}

static BOOL CALLBACK enum_win32_monitors_proc(HMONITOR hmon, HDC, LPRECT, LPARAM lparam) {
    auto *vec = reinterpret_cast<std::vector<Monitor>*>(lparam);
    MONITORINFOEXW mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if(!GetMonitorInfoW(hmon, (LPMONITORINFO)&mi))
        return TRUE;

    DEVMODEW dm;
    memset(&dm, 0, sizeof(dm));
    dm.dmSize = sizeof(dm);
    bool has_dm = EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) != 0;

    std::string dev = win32_wide_to_utf8(mi.szDevice);
    if(dev.rfind("\\\\.\\", 0) == 0)
        dev = dev.substr(4);

    Monitor m;
    m.name = dev;
    m.position = { has_dm ? dm.dmPosition.x : mi.rcMonitor.left, has_dm ? dm.dmPosition.y : mi.rcMonitor.top };
    m.size = {
        has_dm ? (int)dm.dmPelsWidth : (mi.rcMonitor.right - mi.rcMonitor.left),
        has_dm ? (int)dm.dmPelsHeight : (mi.rcMonitor.bottom - mi.rcMonitor.top)
    };
    if((mi.dwFlags & MONITORINFOF_PRIMARY) && !vec->empty())
        vec->insert(vec->begin(), std::move(m));
    else
        vec->push_back(std::move(m));
    return TRUE;
}

std::vector<Monitor> get_monitors(Display*) {
    std::vector<Monitor> result;
    EnumDisplayMonitors(nullptr, nullptr, enum_win32_monitors_proc, (LPARAM)&result);
    return result;
}

bool monitor_names_equal(std::string_view name1, std::string_view name2) {
    if(name1.rfind("\\\\.\\", 0) == 0) name1.remove_prefix(4);
    if(name2.rfind("\\\\.\\", 0) == 0) name2.remove_prefix(4);
    if(name1.size() != name2.size()) return false;
    for(size_t i = 0; i < name1.size(); ++i) {
        if(tolower((unsigned char)name1[i]) != tolower((unsigned char)name2[i]))
            return false;
    }
    return true;
}

const Monitor* find_monitor_at_position(const std::vector<Monitor> &monitors, mgl::vec2i pos) {
    for(const auto &m : monitors) {
        if(pos.x >= m.position.x && pos.x < m.position.x + m.size.x &&
           pos.y >= m.position.y && pos.y < m.position.y + m.size.y)
            return &m;
    }
    return monitors.empty() ? nullptr : &monitors[0];
}

const Monitor* find_monitor_by_name(const std::vector<Monitor> &monitors, const std::string &name) {
    for(const auto &m : monitors) {
        if(monitor_names_equal(m.name, name))
            return &m;
    }
    return nullptr;
}

std::vector<Monitor> get_monitors_wayland(struct wl_display*) {
    return get_monitors(nullptr);
}

bool is_any_mouse_button_pressed(Display*) {
    return ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) ||
           ((GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0) ||
           ((GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0);
}

void xi_grab_all_mouse_devices(Display*) {}

void xi_ungrab_all_mouse_devices_and_warp_pointer(Display*, mgl::vec2i position) {
    SetCursorPos(position.x, position.y);
}

struct SavedFullscreenState {
    RECT rect;
    LONG style;
    LONG ex_style;
};
static std::unordered_map<HWND, SavedFullscreenState> g_saved_fullscreen_state;

void window_set_fullscreen(Display*, Window window, bool fullscreen) {
    HWND hwnd = (HWND)window;
    if(!hwnd || !IsWindow(hwnd)) return;
    for(auto it = g_saved_fullscreen_state.begin(); it != g_saved_fullscreen_state.end(); ) {
        if(!IsWindow(it->first))
            it = g_saved_fullscreen_state.erase(it);
        else
            ++it;
    }
    if(fullscreen) {
        if(g_saved_fullscreen_state.find(hwnd) == g_saved_fullscreen_state.end()) {
            SavedFullscreenState st{};
            GetWindowRect(hwnd, &st.rect);
            st.style = GetWindowLongW(hwnd, GWL_STYLE);
            st.ex_style = GetWindowLongW(hwnd, GWL_EXSTYLE);
            g_saved_fullscreen_state[hwnd] = st;
        }
        HMONITOR hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi;
        memset(&mi, 0, sizeof(mi));
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(hmon, &mi);
        SetWindowPos(hwnd, HWND_TOPMOST, mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_NOACTIVATE);
    } else {
        auto it = g_saved_fullscreen_state.find(hwnd);
        if(it != g_saved_fullscreen_state.end()) {
            const SavedFullscreenState st = it->second;
            g_saved_fullscreen_state.erase(it);
            SetWindowLongW(hwnd, GWL_STYLE, st.style);
            SetWindowLongW(hwnd, GWL_EXSTYLE, st.ex_style);
            SetWindowPos(hwnd, HWND_NOTOPMOST, st.rect.left, st.rect.top,
                         st.rect.right - st.rect.left, st.rect.bottom - st.rect.top,
                         SWP_NOACTIVATE | SWP_FRAMECHANGED);
        } else {
            HMONITOR hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi;
            memset(&mi, 0, sizeof(mi));
            mi.cbSize = sizeof(mi);
            if(GetMonitorInfoW(hmon, &mi)) {
                const int ww = (int)((mi.rcWork.right - mi.rcWork.left) * 0.8);
                const int wh = (int)((mi.rcWork.bottom - mi.rcWork.top) * 0.8);
                const int wx = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - ww) / 2;
                const int wy = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - wh) / 2;
                SetWindowPos(hwnd, HWND_NOTOPMOST, wx, wy, ww, wh, SWP_NOACTIVATE | SWP_FRAMECHANGED);
            } else {
                SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
        }
    }
}

bool window_is_fullscreen(Display*, Window window) {
    HWND hwnd = (HWND)window;
    if(!hwnd || !IsWindow(hwnd)) return false;
    RECT wr;
    if(!GetWindowRect(hwnd, &wr)) return false;
    HMONITOR hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if(!GetMonitorInfoW(hmon, &mi)) return false;
    return wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top &&
           wr.right >= mi.rcMonitor.right && wr.bottom >= mi.rcMonitor.bottom;
}

bool get_drawable_geometry(Display*, Drawable drawable, DrawableGeometry *geometry) {
    HWND hwnd = (HWND)drawable;
    if(!hwnd || !IsWindow(hwnd) || !geometry) return false;
    RECT r;
    if(FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) {
        if(!GetWindowRect(hwnd, &r))
            return false;
    }
    geometry->x = r.left;
    geometry->y = r.top;
    geometry->width = r.right - r.left;
    geometry->height = r.bottom - r.top;
    return true;
}

std::optional<Monitor> get_monitor_by_window_center(Display*, Window window) {
    DrawableGeometry g;
    if(!get_drawable_geometry(nullptr, window, &g))
        return std::nullopt;
    auto monitors = get_monitors(nullptr);
    const Monitor *m = find_monitor_at_position(monitors, { g.x + g.width / 2, g.y + g.height / 2 });
    if(!m) return std::nullopt;
    return *m;
}

bool set_window_wm_state(Display*, Window, Atom) {
    return true;
}

void make_window_click_through(Display*, Window window) {
    HWND hwnd = (HWND)window;
    if(!hwnd || !IsWindow(hwnd)) return;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT | WS_EX_LAYERED);
}

bool make_window_sticky(Display*, Window) {
    return true;
}

bool hide_window_from_taskbar(Display*, Window window) {
    HWND hwnd = (HWND)window;
    if(!hwnd || !IsWindow(hwnd)) return false;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, (ex | WS_EX_TOOLWINDOW) & ~WS_EX_APPWINDOW);
    return true;
}

} // namespace gsr

#endif /* _WIN32 */
