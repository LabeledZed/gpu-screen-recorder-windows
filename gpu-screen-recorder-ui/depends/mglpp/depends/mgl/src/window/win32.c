#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "../../include/mgl/window/win32.h"
#include "../../include/mgl/window/event.h"
#include "../../include/mgl/mgl.h"
#include "../../include/mgl/graphics/backend/graphics.h"

#define MGL_EVENT_QUEUE_CAP 256

typedef struct {
    mgl_window *parent;
    HWND hwnd;
    ATOM class_atom;
    bool owns_hwnd;
    mgl_graphics graphics;

    bool fullscreen;
    DWORD saved_style;
    DWORD saved_ex_style;
    RECT saved_rect;

    mgl_vec2i min_size;
    mgl_vec2i max_size;
    bool cursor_visible;
    bool no_activate;
    WCHAR high_surrogate;
    int wheel_accum;

    char monitor_names[MGL_MAX_MONITORS][64];

    mgl_event events[MGL_EVENT_QUEUE_CAP];
    int event_head;
    int event_tail;
    int event_count;
} mgl_window_win32;

static WCHAR* utf8_to_wide_alloc(const char *str) {
    if(!str) return NULL;
    int len = MultiByteToWideChar(CP_UTF8, 0, str, -1, NULL, 0);
    if(len <= 0) return NULL;
    WCHAR *w = (WCHAR*)malloc((size_t)len * sizeof(WCHAR));
    if(!w) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, str, -1, w, len);
    return w;
}

static void push_event(mgl_window_win32 *w, const mgl_event *ev) {
    if(w->event_count >= MGL_EVENT_QUEUE_CAP) {
        w->event_head = (w->event_head + 1) % MGL_EVENT_QUEUE_CAP;
        --w->event_count;
    }
    w->events[w->event_tail] = *ev;
    w->event_tail = (w->event_tail + 1) % MGL_EVENT_QUEUE_CAP;
    ++w->event_count;
}

static bool pop_event(mgl_window_win32 *w, mgl_event *ev) {
    if(w->event_count <= 0)
        return false;
    *ev = w->events[w->event_head];
    w->event_head = (w->event_head + 1) % MGL_EVENT_QUEUE_CAP;
    --w->event_count;
    return true;
}

static mgl_key_states query_key_states(void) {
    mgl_key_states s;
    s.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    s.control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    s.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    s.system = ((GetKeyState(VK_LWIN) & 0x8000) != 0) || ((GetKeyState(VK_RWIN) & 0x8000) != 0);
    return s;
}

static int codepoint_to_utf8(uint32_t cp, char out[5]) {
    if(cp < 0x80) {
        out[0] = (char)cp;
        out[1] = '\0';
        return 1;
    } else if(cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        out[2] = '\0';
        return 2;
    } else if(cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        out[3] = '\0';
        return 3;
    } else if(cp <= 0x10FFFF) {
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        out[4] = '\0';
        return 4;
    }
    out[0] = '\0';
    return 0;
}

static BOOL CALLBACK mgl_enum_mon_proc(HMONITOR hmon, HDC hdc, LPRECT rect, LPARAM lparam) {
    (void)hdc;
    (void)rect;
    mgl_window *self = (mgl_window*)lparam;
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    if(self->num_monitors >= MGL_MAX_MONITORS)
        return FALSE;

    MONITORINFOEXW mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if(!GetMonitorInfoW(hmon, (LPMONITORINFO)&mi))
        return TRUE;

    DEVMODEW dm;
    memset(&dm, 0, sizeof(dm));
    dm.dmSize = sizeof(dm);
    bool has_dm = EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) != 0;

    int idx = self->num_monitors;
    char dev[64];
    WideCharToMultiByte(CP_UTF8, 0, mi.szDevice, -1, dev, (int)sizeof(dev), NULL, NULL);
    const char *short_name = (strncmp(dev, "\\\\.\\", 4) == 0) ? dev + 4 : dev;
    snprintf(w->monitor_names[idx], sizeof(w->monitor_names[idx]), "%s", short_name);

    mgl_monitor *m = &self->monitors[idx];
    m->id = idx + 1;
    m->crtc_id = idx + 1;
    m->name = w->monitor_names[idx];
    m->pos = (mgl_vec2i){ has_dm ? dm.dmPosition.x : mi.rcMonitor.left, has_dm ? dm.dmPosition.y : mi.rcMonitor.top };
    m->size = (mgl_vec2i){
        has_dm ? (int)dm.dmPelsWidth : (mi.rcMonitor.right - mi.rcMonitor.left),
        has_dm ? (int)dm.dmPelsHeight : (mi.rcMonitor.bottom - mi.rcMonitor.top)
    };
    m->refresh_rate = (has_dm && dm.dmDisplayFrequency > 0) ? (int)dm.dmDisplayFrequency : 60;

    /* Put primary monitor first */
    if((mi.dwFlags & MONITORINFOF_PRIMARY) && idx > 0) {
        mgl_monitor tmp_m = self->monitors[idx];
        char tmp_n[64];
        memcpy(tmp_n, w->monitor_names[idx], sizeof(tmp_n));
        memmove(&self->monitors[1], &self->monitors[0], (size_t)idx * sizeof(mgl_monitor));
        memmove(&w->monitor_names[1], &w->monitor_names[0], (size_t)idx * sizeof(w->monitor_names[0]));
        self->monitors[0] = tmp_m;
        memcpy(w->monitor_names[0], tmp_n, sizeof(tmp_n));
        for(int i = 0; i <= idx; ++i)
            self->monitors[i].name = w->monitor_names[i];
    }

    ++self->num_monitors;
    return TRUE;
}

static void refresh_monitors(mgl_window *self) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    self->num_monitors = 0;
    EnumDisplayMonitors(NULL, NULL, mgl_enum_mon_proc, (LPARAM)self);
    for(int i = 0; i < self->num_monitors; ++i)
        self->monitors[i].name = w->monitor_names[i];
}

static LRESULT CALLBACK mgl_win32_wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    mgl_window_win32 *w = (mgl_window_win32*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if(msg == WM_NCCREATE) {
        CREATESTRUCTW *cs = (CREATESTRUCTW*)lparam;
        w = (mgl_window_win32*)cs->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)w);
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    if(!w || !w->parent)
        return DefWindowProcW(hwnd, msg, wparam, lparam);

    mgl_window *self = w->parent;
    mgl_event ev;
    memset(&ev, 0, sizeof(ev));

    switch(msg) {
        case WM_CLOSE:
            ev.type = MGL_EVENT_CLOSED;
            push_event(w, &ev);
            return 0;

        case WM_SIZE: {
            int cw = LOWORD(lparam);
            int ch = HIWORD(lparam);
            if(cw > 0 && ch > 0 && (cw != self->size.x || ch != self->size.y)) {
                self->size.x = cw;
                self->size.y = ch;
                mgl_view view = { {0, 0}, {cw, ch} };
                mgl_scissor sc = { {0, 0}, {cw, ch} };
                mgl_window_set_view(self, &view);
                mgl_window_set_scissor(self, &sc);
                ev.type = MGL_EVENT_RESIZED;
                ev.size.width = cw;
                ev.size.height = ch;
                push_event(w, &ev);
            }
            return 0;
        }

        case WM_MOVE: {
            self->pos.x = (int)(short)LOWORD(lparam);
            self->pos.y = (int)(short)HIWORD(lparam);
            return 0;
        }

        case WM_SETFOCUS:
            self->focused = true;
            ev.type = MGL_EVENT_GAINED_FOCUS;
            push_event(w, &ev);
            return 0;

        case WM_KILLFOCUS:
            self->focused = false;
            ev.type = MGL_EVENT_LOST_FOCUS;
            push_event(w, &ev);
            return 0;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd, &ps);
            EndPaint(hwnd, &ps);
            ev.type = MGL_EVENT_EXPOSED;
            push_event(w, &ev);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_MOUSEACTIVATE:
            if(w->no_activate)
                return MA_NOACTIVATE;
            break;

        case WM_SETCURSOR:
            if(LOWORD(lparam) == HTCLIENT) {
                if(!w->cursor_visible) {
                    SetCursor(NULL);
                    return TRUE;
                }
                SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_GETMINMAXINFO: {
            MINMAXINFO *mmi = (MINMAXINFO*)lparam;
            DWORD style = (DWORD)GetWindowLongW(hwnd, GWL_STYLE);
            DWORD ex_style = (DWORD)GetWindowLongW(hwnd, GWL_EXSTYLE);
            if(w->min_size.x > 0 && w->min_size.y > 0) {
                RECT r = { 0, 0, w->min_size.x, w->min_size.y };
                AdjustWindowRectEx(&r, style, FALSE, ex_style);
                mmi->ptMinTrackSize.x = r.right - r.left;
                mmi->ptMinTrackSize.y = r.bottom - r.top;
            }
            if(w->max_size.x > 0 && w->max_size.y > 0) {
                RECT r = { 0, 0, w->max_size.x, w->max_size.y };
                AdjustWindowRectEx(&r, style, FALSE, ex_style);
                mmi->ptMaxTrackSize.x = r.right - r.left;
                mmi->ptMaxTrackSize.y = r.bottom - r.top;
            }
            return 0;
        }

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            const bool is_repeat = (lparam & (1 << 30)) != 0;
            if(is_repeat && !self->key_repeat_enabled)
                return 0;
            const uint32_t scancode = (uint32_t)((lparam >> 16) & 0xFF);
            const bool extended = (lparam & (1 << 24)) != 0;
            int evdev = 0;
            mgl_key key = mgl_key_from_win32_vk((uint32_t)wparam, scancode, extended, &evdev);
            ev.type = MGL_EVENT_KEY_PRESSED;
            ev.key.code = (int)key;
            ev.key.keycode = evdev;
            ev.key.key_states = query_key_states();
            push_event(w, &ev);
            /* Suppress Alt menu activation beep on overlay/normal windows */
            if(msg == WM_SYSKEYDOWN && wparam != VK_F4)
                return 0;
            break;
        }

        case WM_KEYUP:
        case WM_SYSKEYUP: {
            const uint32_t scancode = (uint32_t)((lparam >> 16) & 0xFF);
            const bool extended = (lparam & (1 << 24)) != 0;
            int evdev = 0;
            mgl_key key = mgl_key_from_win32_vk((uint32_t)wparam, scancode, extended, &evdev);
            ev.type = MGL_EVENT_KEY_RELEASED;
            ev.key.code = (int)key;
            ev.key.keycode = evdev;
            ev.key.key_states = query_key_states();
            push_event(w, &ev);
            if(msg == WM_SYSKEYUP)
                return 0;
            break;
        }

        case WM_CHAR: {
            WCHAR ch = (WCHAR)wparam;
            uint32_t cp = 0;
            if(ch >= 0xD800 && ch <= 0xDBFF) {
                w->high_surrogate = ch;
                return 0;
            } else if(ch >= 0xDC00 && ch <= 0xDFFF && w->high_surrogate) {
                cp = 0x10000 + (((uint32_t)(w->high_surrogate - 0xD800) << 10) | (uint32_t)(ch - 0xDC00));
                w->high_surrogate = 0;
            } else {
                w->high_surrogate = 0;
                cp = (uint32_t)ch;
            }
            /* Skip ASCII control chars except printable text (Backspace/Enter/Tab handled as KEY_PRESSED) */
            if(cp >= 0x20 && cp != 0x7F) {
                ev.type = MGL_EVENT_TEXT_ENTERED;
                ev.text.codepoint = cp;
                ev.text.size = codepoint_to_utf8(cp, ev.text.str);
                if(ev.text.size > 0)
                    push_event(w, &ev);
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            int mx = GET_X_LPARAM(lparam);
            int my = GET_Y_LPARAM(lparam);
            self->cursor_position.x = mx;
            self->cursor_position.y = my;
            ev.type = MGL_EVENT_MOUSE_MOVED;
            ev.mouse_move.x = mx;
            ev.mouse_move.y = my;
            ev.mouse_move.key_states = query_key_states();
            push_event(w, &ev);
            return 0;
        }

        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
        case WM_XBUTTONDOWN: {
            SetCapture(hwnd);
            int mx = GET_X_LPARAM(lparam);
            int my = GET_Y_LPARAM(lparam);
            self->cursor_position.x = mx;
            self->cursor_position.y = my;
            ev.type = MGL_EVENT_MOUSE_BUTTON_PRESSED;
            if(msg == WM_LBUTTONDOWN) ev.mouse_button.button = MGL_BUTTON_LEFT;
            else if(msg == WM_RBUTTONDOWN) ev.mouse_button.button = MGL_BUTTON_RIGHT;
            else if(msg == WM_MBUTTONDOWN) ev.mouse_button.button = MGL_BUTTON_MIDDLE;
            else ev.mouse_button.button = (GET_XBUTTON_WPARAM(wparam) == XBUTTON1) ? MGL_BUTTON_XBUTTON1 : MGL_BUTTON_XBUTTON2;
            ev.mouse_button.x = mx;
            ev.mouse_button.y = my;
            ev.mouse_button.key_states = query_key_states();
            push_event(w, &ev);
            return 0;
        }

        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP:
        case WM_XBUTTONUP: {
            if(GetCapture() == hwnd)
                ReleaseCapture();
            int mx = GET_X_LPARAM(lparam);
            int my = GET_Y_LPARAM(lparam);
            self->cursor_position.x = mx;
            self->cursor_position.y = my;
            ev.type = MGL_EVENT_MOUSE_BUTTON_RELEASED;
            if(msg == WM_LBUTTONUP) ev.mouse_button.button = MGL_BUTTON_LEFT;
            else if(msg == WM_RBUTTONUP) ev.mouse_button.button = MGL_BUTTON_RIGHT;
            else if(msg == WM_MBUTTONUP) ev.mouse_button.button = MGL_BUTTON_MIDDLE;
            else ev.mouse_button.button = (GET_XBUTTON_WPARAM(wparam) == XBUTTON1) ? MGL_BUTTON_XBUTTON1 : MGL_BUTTON_XBUTTON2;
            ev.mouse_button.x = mx;
            ev.mouse_button.y = my;
            ev.mouse_button.key_states = query_key_states();
            push_event(w, &ev);
            return 0;
        }

        case WM_MOUSEWHEEL: {
            POINT pt = { GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
            ScreenToClient(hwnd, &pt);
            w->wheel_accum += GET_WHEEL_DELTA_WPARAM(wparam);
            int steps = w->wheel_accum / WHEEL_DELTA;
            w->wheel_accum -= steps * WHEEL_DELTA;
            if(steps != 0) {
                ev.type = MGL_EVENT_MOUSE_WHEEL_SCROLLED;
                ev.mouse_wheel_scroll.delta = steps;
                ev.mouse_wheel_scroll.x = pt.x;
                ev.mouse_wheel_scroll.y = pt.y;
                ev.mouse_wheel_scroll.key_states = query_key_states();
                push_event(w, &ev);
            }
            return 0;
        }

        case WM_DISPLAYCHANGE: {
            refresh_monitors(self);
            return 0;
        }
    }

    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static mgl_window_handle win32_get_system_handle(const mgl_window *self) {
    const mgl_window_win32 *w = (const mgl_window_win32*)self->impl;
    return w ? (mgl_window_handle)w->hwnd : NULL;
}

static void win32_deinit(mgl_window *self) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    if(!w) return;

    mgl_context *ctx = mgl_get_context();
    if(ctx && ctx->current_window == self)
        ctx->current_window = NULL;

    mgl_graphics_deinit(&w->graphics);
    if(w->hwnd && w->owns_hwnd) {
        SetWindowLongPtrW(w->hwnd, GWLP_USERDATA, 0);
        DestroyWindow(w->hwnd);
    }
    if(w->class_atom) {
        UnregisterClassW((LPCWSTR)(uintptr_t)w->class_atom, GetModuleHandleW(NULL));
    }
    free(w);
    self->impl = NULL;
    self->open = false;
}

static void win32_close(mgl_window *self) {
    self->open = false;
}

static void pump_win32_messages(mgl_window_win32 *w) {
    MSG msg;
    while(PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        if(msg.message == WM_QUIT) {
            mgl_event ev;
            memset(&ev, 0, sizeof(ev));
            ev.type = MGL_EVENT_CLOSED;
            push_event(w, &ev);
        } else {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}

static bool win32_poll_event(mgl_window *self, mgl_event *event) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    if(!w) return false;
    pump_win32_messages(w);
    return pop_event(w, event);
}

static int win32_begin_wait_for_events(mgl_window *self, double *timeout_seconds) {
    (void)self;
    (void)timeout_seconds;
    return -1;
}

static void win32_end_wait_for_events(mgl_window *self, bool readable) {
    (void)self;
    (void)readable;
}

void mgl_window_win32_wait_for_events(mgl_window *self, double timeout_seconds, const int *fds, int num_fds) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    if(!w) return;

    pump_win32_messages(w);
    if(w->event_count > 0)
        return;

    DWORD total_ms = (timeout_seconds < 0.0) ? INFINITE : (DWORD)ceil(fmin(timeout_seconds, 1000000.0) * 1000.0);
    if(total_ms == 0)
        return;

    if(!fds || num_fds <= 0) {
        MsgWaitForMultipleObjects(0, NULL, FALSE, total_ms, QS_ALLINPUT);
        pump_win32_messages(w);
        return;
    }

    /* Filter to only valid Winsock SOCKET handles so non-socket CRT fds do not cause select() to fail with WSAENOTSOCK */
    SOCKET valid_socks[MGL_WINDOW_MAX_WAIT_FDS];
    int num_valid_socks = 0;
    for(int i = 0; i < num_fds && i < MGL_WINDOW_MAX_WAIT_FDS; ++i) {
        if(fds[i] >= 0) {
            SOCKET s = (SOCKET)(intptr_t)fds[i];
            int sock_type = 0;
            int opt_len = (int)sizeof(sock_type);
            if(getsockopt(s, SOL_SOCKET, SO_TYPE, (char*)&sock_type, &opt_len) == 0) {
                valid_socks[num_valid_socks++] = s;
            }
        }
    }

    if(num_valid_socks == 0) {
        MsgWaitForMultipleObjects(0, NULL, FALSE, total_ms, QS_ALLINPUT);
        pump_win32_messages(w);
        return;
    }

    /* When valid socket fds are also waited on (e.g. RPC socket), interleave brief MsgWaitForMultipleObjects and select() */
    mgl_clock wait_clock;
    mgl_clock_init(&wait_clock);

    for(;;) {
        fd_set rfds;
        FD_ZERO(&rfds);
        for(int i = 0; i < num_valid_socks; ++i) {
            FD_SET(valid_socks[i], &rfds);
        }
        {
            struct timeval tv = { 0, 0 };
            if(select(0, &rfds, NULL, NULL, &tv) > 0)
                return;
        }

        DWORD slice_ms = 10;
        if(timeout_seconds >= 0.0) {
            double rem = timeout_seconds - mgl_clock_get_elapsed_time_seconds(&wait_clock);
            if(rem <= 0.0)
                return;
            DWORD rem_ms = (DWORD)ceil(rem * 1000.0);
            if(rem_ms < slice_ms)
                slice_ms = rem_ms;
        }

        DWORD wr = MsgWaitForMultipleObjects(0, NULL, FALSE, slice_ms, QS_ALLINPUT);
        if(wr == WAIT_OBJECT_0) {
            pump_win32_messages(w);
            return;
        }
        if(timeout_seconds >= 0.0 && mgl_clock_get_elapsed_time_seconds(&wait_clock) >= timeout_seconds)
            return;
    }
}

static void win32_swap_buffers(mgl_window *self) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    if(w)
        mgl_graphics_swap_buffers(&w->graphics, (mgl_window_handle)w->hwnd);
}

static void win32_set_visible(mgl_window *self, bool visible) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    if(!w || !w->hwnd) return;
    if(visible) {
        if(w->no_activate) {
            ShowWindow(w->hwnd, SW_SHOWNOACTIVATE);
        } else {
            ShowWindow(w->hwnd, SW_SHOW);
            SetForegroundWindow(w->hwnd);
            SetFocus(w->hwnd);
        }
    } else {
        ShowWindow(w->hwnd, SW_HIDE);
    }
}

static bool win32_is_key_pressed(const mgl_window *self, mgl_key key) {
    (void)self;
    uint32_t vk = mgl_key_to_win32_vk(key);
    if(vk == 0) return false;
    return (GetAsyncKeyState((int)vk) & 0x8000) != 0;
}

static bool win32_is_mouse_button_pressed(const mgl_window *self, mgl_mouse_button button) {
    (void)self;
    int vk = 0;
    switch(button) {
        case MGL_BUTTON_LEFT:     vk = VK_LBUTTON; break;
        case MGL_BUTTON_RIGHT:    vk = VK_RBUTTON; break;
        case MGL_BUTTON_MIDDLE:   vk = VK_MBUTTON; break;
        case MGL_BUTTON_XBUTTON1: vk = VK_XBUTTON1; break;
        case MGL_BUTTON_XBUTTON2: vk = VK_XBUTTON2; break;
        default: return false;
    }
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

static void win32_set_title(mgl_window *self, const char *title) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    if(!w || !w->hwnd || !title) return;
    WCHAR *wt = utf8_to_wide_alloc(title);
    if(wt) {
        SetWindowTextW(w->hwnd, wt);
        free(wt);
    }
}

static void win32_set_cursor_visible(mgl_window *self, bool visible) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    if(!w) return;
    w->cursor_visible = visible;
    SetCursor(visible ? LoadCursorW(NULL, (LPCWSTR)IDC_ARROW) : NULL);
}

static void win32_set_vsync_enabled(mgl_window *self, bool enabled) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    self->vsync_enabled = enabled;
    if(w)
        mgl_graphics_set_swap_interval(&w->graphics, (mgl_window_handle)w->hwnd, enabled);
}

static bool win32_is_vsync_enabled(const mgl_window *self) {
    return self->vsync_enabled;
}

static void win32_set_fullscreen(mgl_window *self, bool fullscreen) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    if(!w || !w->hwnd || w->fullscreen == fullscreen)
        return;

    if(fullscreen) {
        w->saved_style = (DWORD)GetWindowLongW(w->hwnd, GWL_STYLE);
        w->saved_ex_style = (DWORD)GetWindowLongW(w->hwnd, GWL_EXSTYLE);
        GetWindowRect(w->hwnd, &w->saved_rect);

        HMONITOR hmon = MonitorFromWindow(w->hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi;
        memset(&mi, 0, sizeof(mi));
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(hmon, &mi);

        SetWindowLongW(w->hwnd, GWL_STYLE, (LONG)((w->saved_style & ~(WS_CAPTION | WS_THICKFRAME)) | WS_POPUP));
        SetWindowPos(w->hwnd, HWND_TOP,
                     mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        w->fullscreen = true;
    } else {
        SetWindowLongW(w->hwnd, GWL_STYLE, (LONG)w->saved_style);
        SetWindowLongW(w->hwnd, GWL_EXSTYLE, (LONG)w->saved_ex_style);
        SetWindowPos(w->hwnd, NULL,
                     w->saved_rect.left, w->saved_rect.top,
                     w->saved_rect.right - w->saved_rect.left,
                     w->saved_rect.bottom - w->saved_rect.top,
                     SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        w->fullscreen = false;
    }
}

static bool win32_is_fullscreen(const mgl_window *self) {
    const mgl_window_win32 *w = (const mgl_window_win32*)self->impl;
    return w ? w->fullscreen : false;
}

static void win32_set_position(mgl_window *self, mgl_vec2i position) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    if(!w || !w->hwnd) return;
    self->pos = position;
    SetWindowPos(w->hwnd, NULL, position.x, position.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void win32_set_size(mgl_window *self, mgl_vec2i size) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    if(!w || !w->hwnd) return;
    DWORD style = (DWORD)GetWindowLongW(w->hwnd, GWL_STYLE);
    DWORD ex_style = (DWORD)GetWindowLongW(w->hwnd, GWL_EXSTYLE);
    RECT r = { 0, 0, size.x, size.y };
    AdjustWindowRectEx(&r, style, FALSE, ex_style);
    SetWindowPos(w->hwnd, NULL, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void win32_set_size_limits(mgl_window *self, mgl_vec2i minimum, mgl_vec2i maximum) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    if(!w) return;
    w->min_size = minimum;
    w->max_size = maximum;
}

static void win32_set_clipboard(mgl_window *self, const char *str, size_t size) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    if(!w || !str) return;
    if(!OpenClipboard(w->hwnd))
        return;
    EmptyClipboard();
    int wlen = MultiByteToWideChar(CP_UTF8, 0, str, (int)size, NULL, 0);
    if(wlen >= 0) {
        HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, (size_t)(wlen + 1) * sizeof(WCHAR));
        if(hmem) {
            WCHAR *dst = (WCHAR*)GlobalLock(hmem);
            if(dst) {
                if(wlen > 0)
                    MultiByteToWideChar(CP_UTF8, 0, str, (int)size, dst, wlen);
                dst[wlen] = L'\0';
                GlobalUnlock(hmem);
                SetClipboardData(CF_UNICODETEXT, hmem);
            } else {
                GlobalFree(hmem);
            }
        }
    }
    CloseClipboard();
}

static bool win32_get_clipboard(mgl_window *self, mgl_clipboard_callback callback, void *userdata, uint32_t clipboard_types) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    if(!w || !callback) return false;
    if(!(clipboard_types & MGL_CLIPBOARD_TYPE_STRING))
        return false;
    if(!OpenClipboard(w->hwnd))
        return false;

    bool ok = false;
    HANDLE hdata = GetClipboardData(CF_UNICODETEXT);
    if(hdata) {
        const WCHAR *wstr = (const WCHAR*)GlobalLock(hdata);
        if(wstr) {
            int ulen = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, NULL, 0, NULL, NULL);
            if(ulen > 1) {
                char *utf8 = (char*)malloc((size_t)ulen);
                if(utf8) {
                    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, utf8, ulen, NULL, NULL);
                    ok = callback((const unsigned char*)utf8, (size_t)(ulen - 1), MGL_CLIPBOARD_TYPE_STRING, userdata);
                    free(utf8);
                }
            }
            GlobalUnlock(hdata);
        }
    }
    CloseClipboard();
    return ok;
}

static void win32_set_key_repeat_enabled(mgl_window *self, bool enabled) {
    self->key_repeat_enabled = enabled;
}

static void win32_flush(mgl_window *self) {
    (void)self;
    GdiFlush();
}

static void* win32_get_egl_display(mgl_window *self) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    return w ? mgl_graphics_get_display(&w->graphics) : NULL;
}

static void* win32_get_egl_context(mgl_window *self) {
    mgl_window_win32 *w = (mgl_window_win32*)self->impl;
    return w ? mgl_graphics_get_context(&w->graphics) : NULL;
}

static void win32_for_each_active_monitor_output(mgl_window *self, mgl_active_monitor_callback callback, void *userdata) {
    refresh_monitors(self);
    for(int i = 0; i < self->num_monitors; ++i)
        callback(&self->monitors[i], userdata);
}

static float win32_get_scale(const mgl_window *self) {
    const mgl_window_win32 *w = (const mgl_window_win32*)self->impl;
    if(w && w->hwnd) {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        if(user32) {
            typedef UINT (WINAPI *PFN_GetDpiForWindow)(HWND);
            PFN_GetDpiForWindow fn = (PFN_GetDpiForWindow)(void*)GetProcAddress(user32, "GetDpiForWindow");
            if(fn) {
                UINT dpi = fn(w->hwnd);
                if(dpi > 0)
                    return (float)dpi / 96.0f;
            }
        }
    }
    return 1.0f;
}

bool mgl_window_win32_init(mgl_window *self, const char *title, const mgl_window_create_params *params, mgl_window_handle existing_window) {
    mgl_window_win32 *w = (mgl_window_win32*)calloc(1, sizeof(mgl_window_win32));
    if(!w)
        return false;

    w->parent = self;
    w->cursor_visible = true;
    self->impl = w;

    self->get_system_handle = win32_get_system_handle;
    self->deinit = win32_deinit;
    self->close = win32_close;
    self->poll_event = win32_poll_event;
    self->begin_wait_for_events = win32_begin_wait_for_events;
    self->end_wait_for_events = win32_end_wait_for_events;
    self->swap_buffers = win32_swap_buffers;
    self->set_visible = win32_set_visible;
    self->is_key_pressed = win32_is_key_pressed;
    self->is_mouse_button_pressed = win32_is_mouse_button_pressed;
    self->set_title = win32_set_title;
    self->set_cursor_visible = win32_set_cursor_visible;
    self->set_vsync_enabled = win32_set_vsync_enabled;
    self->is_vsync_enabled = win32_is_vsync_enabled;
    self->set_fullscreen = win32_set_fullscreen;
    self->is_fullscreen = win32_is_fullscreen;
    self->set_position = win32_set_position;
    self->set_size = win32_set_size;
    self->set_size_limits = win32_set_size_limits;
    self->set_clipboard = win32_set_clipboard;
    self->get_clipboard = win32_get_clipboard;
    self->set_key_repeat_enabled = win32_set_key_repeat_enabled;
    self->flush = win32_flush;
    self->get_egl_display = win32_get_egl_display;
    self->get_egl_context = win32_get_egl_context;
    self->for_each_active_monitor_output = win32_for_each_active_monitor_output;
    self->get_scale = win32_get_scale;

    refresh_monitors(self);

    mgl_window_create_params default_params;
    memset(&default_params, 0, sizeof(default_params));
    default_params.size = (mgl_vec2i){ 800, 600 };
    if(!params)
        params = &default_params;

    w->min_size = params->min_size;
    w->max_size = params->max_size;

    if(existing_window) {
        w->hwnd = (HWND)existing_window;
        w->owns_hwnd = false;
        RECT cr;
        GetClientRect(w->hwnd, &cr);
        self->size = (mgl_vec2i){ cr.right - cr.left, cr.bottom - cr.top };
    } else {
        HINSTANCE hinst = GetModuleHandleW(NULL);
        static int class_counter = 0;
        WCHAR class_name[64];
        swprintf(class_name, 64, L"MGLWin32Window_%d", ++class_counter);

        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
        wc.lpfnWndProc = mgl_win32_wndproc;
        wc.hInstance = hinst;
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        wc.lpszClassName = class_name;
        w->class_atom = RegisterClassExW(&wc);
        if(!w->class_atom) {
            win32_deinit(self);
            return false;
        }

        const bool is_overlay = (params->window_type == MGL_WINDOW_TYPE_OVERLAY || params->override_redirect);
        const bool is_notification = (params->window_type == MGL_WINDOW_TYPE_NOTIFICATION);
        const bool is_dialog = (params->window_type == MGL_WINDOW_TYPE_DIALOG);
        const bool borderless = is_overlay || is_notification || params->hide_decorations;

        DWORD style = borderless ? WS_POPUP : WS_OVERLAPPEDWINDOW;
        DWORD ex_style = WS_EX_APPWINDOW;
        if(is_overlay || is_notification || is_dialog) {
            ex_style = WS_EX_TOPMOST;
            if(is_overlay || is_notification)
                ex_style |= WS_EX_TOOLWINDOW;
            if(is_notification) {
                ex_style |= WS_EX_NOACTIVATE;
                w->no_activate = true;
            }
        }

        int width = params->size.x > 0 ? params->size.x : 800;
        int height = params->size.y > 0 ? params->size.y : 600;
        int pos_x = params->position.x;
        int pos_y = params->position.y;

        if(!borderless && pos_x == 0 && pos_y == 0) {
            pos_x = CW_USEDEFAULT;
            pos_y = CW_USEDEFAULT;
        }

        RECT rect = { 0, 0, width, height };
        AdjustWindowRectEx(&rect, style, FALSE, ex_style);

        WCHAR *wtitle = utf8_to_wide_alloc(title ? title : "GPU Screen Recorder");
        w->hwnd = CreateWindowExW(
            ex_style,
            class_name,
            wtitle ? wtitle : L"GPU Screen Recorder",
            style,
            pos_x, pos_y,
            rect.right - rect.left,
            rect.bottom - rect.top,
            (HWND)params->parent_window,
            NULL, hinst, w);
        free(wtitle);

        if(!w->hwnd) {
            fprintf(stderr, "mgl error: mgl_window_win32_init: CreateWindowExW failed (%lu)\n", GetLastError());
            win32_deinit(self);
            return false;
        }
        w->owns_hwnd = true;

        /* Dark titlebar on Windows 10/11 for normal windows */
        if(!borderless) {
            BOOL dark = TRUE;
            DwmSetWindowAttribute(w->hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
        }

        RECT cr;
        GetClientRect(w->hwnd, &cr);
        self->size = (mgl_vec2i){ cr.right - cr.left, cr.bottom - cr.top };
        RECT wr;
        GetWindowRect(w->hwnd, &wr);
        self->pos = (mgl_vec2i){ wr.left, wr.top };
    }

    mgl_graphics_create_params gparams;
    memset(&gparams, 0, sizeof(gparams));
    gparams.graphics_api = params->graphics_api;
    gparams.alpha = params->support_alpha;
    gparams.request_depth_buffer = params->request_depth_buffer;
    gparams.request_stencil_buffer = params->request_stencil_buffer;

    if(!mgl_graphics_init(&w->graphics, &gparams) ||
       !mgl_graphics_make_context_current(&w->graphics, (mgl_window_handle)w->hwnd)) {
        fprintf(stderr, "mgl error: mgl_window_win32_init: failed to initialize WGL graphics\n");
        win32_deinit(self);
        return false;
    }

    mgl_context *ctx = mgl_get_context();
    ctx->current_window = self;

    mgl_graphics_set_swap_interval(&w->graphics, (mgl_window_handle)w->hwnd, self->vsync_enabled);

    mgl_view view = { {0, 0}, self->size };
    mgl_scissor sc = { {0, 0}, self->size };
    mgl_window_set_view(self, &view);
    mgl_window_set_scissor(self, &sc);

    self->open = true;
    if(!params->hidden && w->owns_hwnd) {
        ShowWindow(w->hwnd, SW_SHOW);
        UpdateWindow(w->hwnd);
    }

    return true;
}

#endif /* _WIN32 */
