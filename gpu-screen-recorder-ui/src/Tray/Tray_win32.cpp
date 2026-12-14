#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include <mglpp/graphics/Image.hpp>

#include "../../include/Tray/Tray.hpp"
#include "../../include/Win32Compat.hpp"

namespace gsr {

static constexpr UINT WM_GSR_TRAY_ICON = WM_APP + 101;

static HICON create_hicon_from_pixmap(const TrayPixmap *pm) {
    if(!pm || pm->width <= 0 || pm->height <= 0 || pm->argb_data.empty())
        return LoadIconW(nullptr, (LPCWSTR)IDI_APPLICATION);

    BITMAPV5HEADER bi;
    memset(&bi, 0, sizeof(bi));
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = pm->width;
    bi.bV5Height = -pm->height; /* top-down */
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask   = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask  = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void *bits = nullptr;
    HDC hdc = GetDC(nullptr);
    HBITMAP hcolor = CreateDIBSection(hdc, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, hdc);
    if(!hcolor || !bits)
        return LoadIconW(nullptr, (LPCWSTR)IDI_APPLICATION);

    uint8_t *dst = static_cast<uint8_t*>(bits);
    const size_t n = (size_t)pm->width * (size_t)pm->height;
    for(size_t i = 0; i < n; ++i) {
        const uint8_t a = pm->argb_data[i * 4 + 0];
        const uint8_t r = pm->argb_data[i * 4 + 1];
        const uint8_t g = pm->argb_data[i * 4 + 2];
        const uint8_t b = pm->argb_data[i * 4 + 3];
        dst[i * 4 + 0] = b;
        dst[i * 4 + 1] = g;
        dst[i * 4 + 2] = r;
        dst[i * 4 + 3] = a;
    }

    /* Pass zeroed 1bpp AND mask so 32-bit BGRA alpha controls transparency cleanly */
    const size_t mask_stride = (size_t)(((pm->width + 15) / 16) * 2);
    std::vector<uint8_t> mask_bits(mask_stride * (size_t)pm->height, 0);
    HBITMAP hmask = CreateBitmap(pm->width, pm->height, 1, 1, mask_bits.data());
    ICONINFO ii;
    memset(&ii, 0, sizeof(ii));
    ii.fIcon = TRUE;
    ii.hbmMask = hmask;
    ii.hbmColor = hcolor;
    HICON hicon = CreateIconIndirect(&ii);
    DeleteObject(hcolor);
    DeleteObject(hmask);
    return hicon ? hicon : LoadIconW(nullptr, (LPCWSTR)IDI_APPLICATION);
}

class TrayWin32 {
public:
    HWND hwnd = nullptr;
    ATOM cls_atom = 0;
    NOTIFYICONDATAW nid{};
    HICON hicon = nullptr;
    UINT wm_taskbar_created = 0;
    bool added = false;
    bool ui_visible = false;
    std::function<void(TrayAction)> on_action;

    ~TrayWin32() {
        deinit();
    }

    bool init(const TrayPixmap *pixmap) {
        wm_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = wndproc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"GSRTrayWindowClass";
        cls_atom = RegisterClassExW(&wc);

        /* Use a hidden top-level window (not HWND_MESSAGE) so we receive broadcast TaskbarCreated messages */
        hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"GSRTrayWindowClass", L"GSRTray", WS_POPUP, 0, 0, 0, 0,
                               nullptr, nullptr, GetModuleHandleW(nullptr), this);
        if(!hwnd)
            return false;

        hicon = create_hicon_from_pixmap(pixmap);
        memset(&nid, 0, sizeof(nid));
        nid.cbSize = sizeof(nid);
        nid.hWnd = hwnd;
        nid.uID = 1;
        nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid.uCallbackMessage = WM_GSR_TRAY_ICON;
        nid.hIcon = hicon;
        wcsncpy(nid.szTip, L"GPU Screen Recorder", sizeof(nid.szTip) / sizeof(nid.szTip[0]) - 1);

        added = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
        return added;
    }

    void deinit() {
        if(added) {
            Shell_NotifyIconW(NIM_DELETE, &nid);
            added = false;
        }
        if(hicon) {
            DestroyIcon(hicon);
            hicon = nullptr;
        }
        if(hwnd) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }
        if(cls_atom) {
            UnregisterClassW(L"GSRTrayWindowClass", GetModuleHandleW(nullptr));
            cls_atom = 0;
        }
    }

    void set_pixmap(const TrayPixmap *pixmap) {
        if(!added) return;
        HICON next = create_hicon_from_pixmap(pixmap);
        nid.hIcon = next;
        Shell_NotifyIconW(NIM_MODIFY, &nid);
        if(hicon) DestroyIcon(hicon);
        hicon = next;
    }

    void poll() {
        if(!hwnd) return;
        MSG msg;
        while(PeekMessageW(&msg, hwnd, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    void show_context_menu() {
        HMENU menu = CreatePopupMenu();
        if(!menu) return;
        auto items = get_tray_menu_items(ui_visible);
        for(const auto &it : items) {
            std::wstring wlabel = win32_utf8_to_wide(it.label);
            AppendMenuW(menu, MF_STRING, (UINT_PTR)it.id, wlabel.c_str());
        }
        POINT pt;
        GetCursorPos(&pt);
        SetForegroundWindow(hwnd);
        int chosen = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                                         pt.x, pt.y, 0, hwnd, nullptr);
        PostMessageW(hwnd, WM_NULL, 0, 0);
        DestroyMenu(menu);

        for(const auto &it : items) {
            if(it.id == chosen && on_action) {
                on_action(it.action);
                break;
            }
        }
    }

    static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        TrayWin32 *self = reinterpret_cast<TrayWin32*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if(msg == WM_NCCREATE) {
            CREATESTRUCTW *cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = reinterpret_cast<TrayWin32*>(cs->lpCreateParams);
            SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
            return DefWindowProcW(h, msg, wp, lp);
        }
        if(self && self->wm_taskbar_created != 0 && msg == self->wm_taskbar_created) {
            self->added = Shell_NotifyIconW(NIM_ADD, &self->nid) != FALSE;
            return 0;
        }
        if(self && msg == WM_GSR_TRAY_ICON) {
            if(lp == WM_LBUTTONUP) {
                if(self->on_action)
                    self->on_action(self->ui_visible ? TrayAction::HIDE_UI : TrayAction::SHOW_UI);
                return 0;
            } else if(lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) {
                self->show_context_menu();
                return 0;
            }
        }
        return DefWindowProcW(h, msg, wp, lp);
    }
};

static bool load_pixmap(const std::string &filepath, TrayPixmap &pixmap) {
    mgl::Image image;
    if(!image.load_from_file(filepath.c_str()))
        return false;
    const int num_channels = image.get_num_channels();
    if(num_channels < 3)
        return false;
    const mgl::vec2i size = image.get_size();
    const size_t num_pixels = (size_t)size.x * (size_t)size.y;
    const unsigned char *image_data = image.data();
    pixmap.width = size.x;
    pixmap.height = size.y;
    pixmap.argb_data.resize(num_pixels * 4);
    for(size_t i = 0; i < num_pixels; ++i) {
        const unsigned char *src = image_data + i * num_channels;
        unsigned char *dst = pixmap.argb_data.data() + i * 4;
        dst[0] = num_channels == 4 ? src[3] : 255;
        dst[1] = src[0];
        dst[2] = src[1];
        dst[3] = src[2];
    }
    return true;
}

TrayMenuItems get_tray_menu_items(bool ui_visible) {
    return {{
        { 1, ui_visible ? "Hide the UI" : "Show the UI", ui_visible ? TrayAction::HIDE_UI : TrayAction::SHOW_UI },
        { 2, "Quit", TrayAction::QUIT },
    }};
}

Tray::Tray() = default;
Tray::~Tray() = default;

void Tray::init(const std::string &resources_path, bool enable) {
    const char *icon_filepaths[] = { "images/tray_idle.png", "images/tray_recording.png", "images/tray_paused.png" };
    for(size_t i = 0; i < 3; ++i)
        load_pixmap(resources_path + icon_filepaths[i], pixmaps[i]);
    set_enabled(enable);
}

void Tray::poll() {
    if(enabled && win32_tray)
        win32_tray->poll();
}

void Tray::set_icon(TrayIcon new_icon) {
    if(new_icon == icon) return;
    icon = new_icon;
    if(win32_tray)
        win32_tray->set_pixmap(get_current_pixmap());
}

void Tray::set_enabled(bool enable) {
    if(enable == this->enabled) return;
    this->enabled = enable;
    if(!enable) {
        win32_tray.reset();
        return;
    }
    win32_tray = std::make_unique<TrayWin32>();
    win32_tray->ui_visible = ui_visible;
    win32_tray->on_action = [this](TrayAction action) { run_action(action); };
    if(!win32_tray->init(get_current_pixmap()))
        win32_tray.reset();
}

void Tray::set_ui_visible(bool visible) {
    if(visible == ui_visible) return;
    ui_visible = visible;
    if(win32_tray)
        win32_tray->ui_visible = visible;
}

void Tray::update_backend() {}

void Tray::run_action(TrayAction action) {
    switch(action) {
        case TrayAction::SHOW_UI: if(on_show_ui) on_show_ui(); break;
        case TrayAction::HIDE_UI: if(on_hide_ui) on_hide_ui(); break;
        case TrayAction::QUIT:    if(on_quit) on_quit(); break;
    }
}

const TrayPixmap* Tray::get_current_pixmap() const {
    const size_t idx = (size_t)icon;
    return (idx < 3 && !pixmaps[idx].argb_data.empty()) ? &pixmaps[idx] : nullptr;
}

} // namespace gsr

#endif /* _WIN32 */
