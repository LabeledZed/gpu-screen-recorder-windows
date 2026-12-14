#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <algorithm>
#include <cstring>

#include "../../include/RegionSelector/RegionSelectorWin32.hpp"

namespace gsr {

struct RegionSelectorWin32::Impl {
    RegionSelectorWin32 *owner = nullptr;
    HWND hwnd = nullptr;
    ATOM cls_atom = 0;
    int vx = 0, vy = 0, vw = 0, vh = 0;
    mgl::Color border_color{ 100, 180, 255, 255 };
    bool dragging = false;
    POINT drag_start{ 0, 0 };
    POINT drag_cur{ 0, 0 };
    HWND hovered_hwnd = nullptr;
    RECT hovered_rect{ 0, 0, 0, 0 };

    /* Cached layered-window DIB resources to avoid allocating a full-desktop DIB on every WM_MOUSEMOVE */
    HDC screen_dc = nullptr;
    HDC mem_dc = nullptr;
    HBITMAP dib = nullptr;
    HGDIOBJ old_bmp = nullptr;
    void *dib_bits = nullptr;
    int dib_w = 0;
    int dib_h = 0;

    ~Impl() {
        release_dib();
    }

    void release_dib() {
        if(mem_dc && old_bmp) {
            SelectObject(mem_dc, old_bmp);
            old_bmp = nullptr;
        }
        if(dib) {
            DeleteObject(dib);
            dib = nullptr;
        }
        if(mem_dc) {
            DeleteDC(mem_dc);
            mem_dc = nullptr;
        }
        if(screen_dc) {
            ReleaseDC(nullptr, screen_dc);
            screen_dc = nullptr;
        }
        dib_bits = nullptr;
        dib_w = 0;
        dib_h = 0;
    }

    bool ensure_dib(int w, int h) {
        if(dib && dib_bits && mem_dc && screen_dc && dib_w == w && dib_h == h)
            return true;
        release_dib();
        screen_dc = GetDC(nullptr);
        if(!screen_dc)
            return false;
        mem_dc = CreateCompatibleDC(screen_dc);
        if(!mem_dc) {
            release_dib();
            return false;
        }
        BITMAPINFO bmi;
        memset(&bmi, 0, sizeof(bmi));
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        dib = CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &dib_bits, nullptr, 0);
        if(!dib || !dib_bits) {
            release_dib();
            return false;
        }
        old_bmp = SelectObject(mem_dc, dib);
        dib_w = w;
        dib_h = h;
        return true;
    }

    void update_layered() {
        if(!hwnd || vw <= 0 || vh <= 0)
            return;

        RECT sel = { 0, 0, 0, 0 };
        bool has_rect = false;
        if(owner->selection_type == SelectionType::REGION && dragging) {
            sel.left = std::min(drag_start.x, drag_cur.x);
            sel.top = std::min(drag_start.y, drag_cur.y);
            sel.right = std::max(drag_start.x, drag_cur.x);
            sel.bottom = std::max(drag_start.y, drag_cur.y);
            has_rect = (sel.right - sel.left > 2 && sel.bottom - sel.top > 2);
        } else if(owner->selection_type == SelectionType::WINDOW && hovered_hwnd) {
            sel.left = hovered_rect.left - vx;
            sel.top = hovered_rect.top - vy;
            sel.right = hovered_rect.right - vx;
            sel.bottom = hovered_rect.bottom - vy;
            has_rect = (sel.right - sel.left > 2 && sel.bottom - sel.top > 2);
        }

        if(!ensure_dib(vw, vh))
            return;

        uint32_t *px = static_cast<uint32_t*>(dib_bits);
        /* Subtle translucent dark veil across entire virtual screen (BGRA premultiplied: 0x4C000000 => alpha=76) */
        const uint32_t veil_px = 0x4C000000u;
        const size_t total = (size_t)vw * (size_t)vh;
        for(size_t i = 0; i < total; ++i)
            px[i] = veil_px;

        if(has_rect) {
            const int x1 = std::clamp((int)sel.left, 0, vw);
            const int y1 = std::clamp((int)sel.top, 0, vh);
            const int x2 = std::clamp((int)sel.right, 0, vw);
            const int y2 = std::clamp((int)sel.bottom, 0, vh);

            /* Nearly clear inside selection (alpha=1 keeps mouse hit-testing active while revealing exact pixels) */
            const uint32_t clear_px = 0x01000000u;
            for(int y = y1; y < y2; ++y) {
                uint32_t *row = px + (size_t)y * (size_t)vw;
                for(int x = x1; x < x2; ++x)
                    row[x] = clear_px;
            }

            /* Crisp opaque 3px selection border in border_color (BGRA premultiplied, alpha=255) */
            const uint32_t border_px = (0xFFu << 24) |
                                       ((uint32_t)border_color.r << 16) |
                                       ((uint32_t)border_color.g << 8) |
                                       ((uint32_t)border_color.b);
            const int thick = 3;
            for(int t = 0; t < thick; ++t) {
                int yt = y1 + t;
                int yb = y2 - 1 - t;
                if(yt >= 0 && yt < vh) {
                    uint32_t *row = px + (size_t)yt * (size_t)vw;
                    for(int x = x1; x < x2; ++x) row[x] = border_px;
                }
                if(yb >= 0 && yb < vh) {
                    uint32_t *row = px + (size_t)yb * (size_t)vw;
                    for(int x = x1; x < x2; ++x) row[x] = border_px;
                }
                int xl = x1 + t;
                int xr = x2 - 1 - t;
                if(xl >= 0 && xl < vw) {
                    for(int y = y1; y < y2; ++y) px[(size_t)y * (size_t)vw + (size_t)xl] = border_px;
                }
                if(xr >= 0 && xr < vw) {
                    for(int y = y1; y < y2; ++y) px[(size_t)y * (size_t)vw + (size_t)xr] = border_px;
                }
            }
        }

        POINT pt_src = { 0, 0 };
        POINT pt_dst = { vx, vy };
        SIZE sz = { vw, vh };
        BLENDFUNCTION bf;
        memset(&bf, 0, sizeof(bf));
        bf.BlendOp = AC_SRC_OVER;
        bf.SourceConstantAlpha = 255;
        bf.AlphaFormat = AC_SRC_ALPHA;
        UpdateLayeredWindow(hwnd, screen_dc, &pt_dst, &sz, mem_dc, &pt_src, 0, &bf, ULW_ALPHA);
    }

    HWND find_window_under_point(POINT screen_pt) {
        /* Hit-test visible top-level windows via EnumWindows, skipping our own gsr-ui process windows */
        struct Ctx { HWND self; DWORD self_pid; POINT pt; HWND found; RECT rect; };
        Ctx ctx = { hwnd, GetCurrentProcessId(), screen_pt, nullptr, {0,0,0,0} };
        EnumWindows([](HWND h, LPARAM lp) -> BOOL {
            Ctx *c = reinterpret_cast<Ctx*>(lp);
            if(h == c->self || !IsWindowVisible(h) || IsIconic(h))
                return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            if(pid == c->self_pid)
                return TRUE;
            LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
            if(ex & WS_EX_TOOLWINDOW)
                return TRUE;
            BOOL cloaked = FALSE;
            DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
            if(cloaked)
                return TRUE;
            RECT r;
            if(FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))))
                GetWindowRect(h, &r);
            if(r.right - r.left <= 10 || r.bottom - r.top <= 10)
                return TRUE;
            if(PtInRect(&r, c->pt)) {
                c->found = h;
                c->rect = r;
                return FALSE;
            }
            return TRUE;
        }, (LPARAM)&ctx);
        hovered_rect = ctx.rect;
        return ctx.found;
    }

    static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        Impl *self = reinterpret_cast<Impl*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if(msg == WM_NCCREATE) {
            CREATESTRUCTW *cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = reinterpret_cast<Impl*>(cs->lpCreateParams);
            SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
            return DefWindowProcW(h, msg, wp, lp);
        }
        if(!self || !self->owner)
            return DefWindowProcW(h, msg, wp, lp);

        switch(msg) {
            case WM_SETCURSOR:
                SetCursor(LoadCursorW(nullptr, (LPCWSTR)IDC_CROSS));
                return TRUE;

            case WM_PAINT: {
                PAINTSTRUCT ps;
                BeginPaint(h, &ps);
                EndPaint(h, &ps);
                return 0;
            }

            case WM_KEYDOWN:
                if(wp == VK_ESCAPE) {
                    self->owner->cancel();
                    return 0;
                }
                break;

            case WM_RBUTTONDOWN:
                self->owner->cancel();
                return 0;

            case WM_LBUTTONDOWN: {
                POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
                if(self->owner->selection_type == SelectionType::REGION) {
                    self->dragging = true;
                    self->drag_start = pt;
                    self->drag_cur = pt;
                    SetCapture(h);
                    self->update_layered();
                } else if(self->owner->selection_type == SelectionType::WINDOW) {
                    POINT spt = { pt.x + self->vx, pt.y + self->vy };
                    HWND target = self->find_window_under_point(spt);
                    if(target) {
                        self->owner->selected_window = (Window)target;
                        self->owner->selection_ready = true;
                        self->owner->stop();
                    }
                }
                return 0;
            }

            case WM_MOUSEMOVE: {
                POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
                if(self->owner->selection_type == SelectionType::REGION && self->dragging) {
                    self->drag_cur = pt;
                    self->update_layered();
                } else if(self->owner->selection_type == SelectionType::WINDOW) {
                    POINT spt = { pt.x + self->vx, pt.y + self->vy };
                    HWND target = self->find_window_under_point(spt);
                    if(target != self->hovered_hwnd) {
                        self->hovered_hwnd = target;
                        self->update_layered();
                    }
                }
                return 0;
            }

            case WM_LBUTTONUP: {
                if(self->owner->selection_type == SelectionType::REGION && self->dragging) {
                    if(GetCapture() == h) ReleaseCapture();
                    self->dragging = false;
                    POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
                    int x1 = std::min(self->drag_start.x, pt.x) + self->vx;
                    int y1 = std::min(self->drag_start.y, pt.y) + self->vy;
                    int x2 = std::max(self->drag_start.x, pt.x) + self->vx;
                    int y2 = std::max(self->drag_start.y, pt.y) + self->vy;
                    if(x2 - x1 >= 8 && y2 - y1 >= 8) {
                        self->owner->selected_region.pos = { x1, y1 };
                        self->owner->selected_region.size = { x2 - x1, y2 - y1 };
                        self->owner->selection_ready = true;
                        self->owner->stop();
                    } else {
                        self->owner->cancel();
                    }
                }
                return 0;
            }
        }
        return DefWindowProcW(h, msg, wp, lp);
    }
};

RegionSelectorWin32::RegionSelectorWin32() : impl(new Impl()) {
    impl->owner = this;
}

RegionSelectorWin32::~RegionSelectorWin32() {
    stop();
    delete impl;
}

bool RegionSelectorWin32::start(SelectionType type, mgl::Color border_color) {
    stop();
    selection_type = type;
    selection_ready = false;
    canceled = false;
    has_failed = false;
    selected_window = None;
    selected_region = {};
    impl->border_color = border_color;
    impl->dragging = false;
    impl->hovered_hwnd = nullptr;

    impl->vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    impl->vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    impl->vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    impl->vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = Impl::wndproc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_CROSS);
    wc.lpszClassName = L"GSRRegionSelectorWin32";
    impl->cls_atom = RegisterClassExW(&wc);

    impl->hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW,
        L"GSRRegionSelectorWin32",
        L"",
        WS_POPUP,
        impl->vx, impl->vy, impl->vw, impl->vh,
        nullptr, nullptr, GetModuleHandleW(nullptr), impl);

    if(!impl->hwnd) {
        has_failed = true;
        return false;
    }

    impl->update_layered();
    ShowWindow(impl->hwnd, SW_SHOW);
    SetForegroundWindow(impl->hwnd);
    SetFocus(impl->hwnd);
    started = true;
    return true;
}

void RegionSelectorWin32::stop() {
    if(impl)
        impl->release_dib();
    if(impl && impl->hwnd) {
        SetWindowLongPtrW(impl->hwnd, GWLP_USERDATA, 0);
        DestroyWindow(impl->hwnd);
        impl->hwnd = nullptr;
    }
    if(impl && impl->cls_atom) {
        UnregisterClassW(L"GSRRegionSelectorWin32", GetModuleHandleW(nullptr));
        impl->cls_atom = 0;
    }
    started = false;
}

void RegionSelectorWin32::cancel() {
    canceled = true;
    stop();
}

void RegionSelectorWin32::handle_event(void*) {
    if(!started || !impl || !impl->hwnd) return;
    MSG msg;
    while(started && impl && impl->hwnd && PeekMessageW(&msg, impl->hwnd, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

bool RegionSelectorWin32::take_selection() {
    bool r = selection_ready;
    selection_ready = false;
    return r;
}

bool RegionSelectorWin32::take_canceled() {
    bool r = canceled;
    canceled = false;
    return r;
}

Region RegionSelectorWin32::get_region_selection(Display*, struct wl_display*) const {
    return selected_region;
}

Window RegionSelectorWin32::get_window_selection() const {
    return selected_window;
}

} // namespace gsr

#endif /* _WIN32 */
