#ifdef _WIN32

#include "../include/RectangleRenderer.hpp"
#include <mglpp/mglpp.hpp>
#include <mglpp/window/Window.hpp>
#include <mglpp/window/Event.hpp>
#include <mglpp/system/Clock.hpp>
#include <mglpp/graphics/Text.hpp>
#include <mglpp/graphics/Texture.hpp>
#include <mglpp/graphics/Sprite.hpp>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include <mmsystem.h>
#include <GL/gl.h>

#include "win32_utf8_argv.h"

#include <algorithm>
#include <array>
#include <assert.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <locale.h>
#include <map>
#include <signal.h>
#include <string>
#include <string_view>

extern "C" {
#include <mgl/mgl.h>
}

#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_RENDERBUFFER
#define GL_RENDERBUFFER 0x8D41
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif

namespace {

enum class State {
    SLIDE_IN_WINDOW,
    SLIDE_IN_CONTENT,
    FADE_IN_CONTENT,
    FADE_OUT_CONTENT,
    SLIDE_OUT_CONTENT,
    SLIDE_OUT_WINDOW,
    PAUSE
};

struct StateWithPayload {
    State state;
    double time_in_state_sec;
};

static double interpolate(double a, double b, double t) {
    return a + (b - a) * t;
}

static std::atomic<bool> g_running{true};

static void signal_handler(int) {
    g_running.store(false);
}

static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    if(ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT || ctrl_type == CTRL_CLOSE_EVENT) {
        g_running.store(false);
        return TRUE;
    }
    return FALSE;
}

static std::string wide_to_utf8(const std::wstring &w) {
    if(w.empty())
        return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if(needed <= 0)
        return {};
    std::string out((size_t)needed, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &out[0], needed, nullptr, nullptr);
    return out;
}

static std::wstring utf8_to_wide(const std::string &s) {
    if(s.empty())
        return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if(needed <= 0)
        return {};
    std::wstring out((size_t)needed, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], needed);
    return out;
}

static bool file_exists_utf8(const std::string &path) {
    std::wstring wpath = utf8_to_wide(path);
    if(wpath.empty())
        return false;
    DWORD attr = GetFileAttributesW(wpath.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static std::string get_exe_dir() {
    wchar_t buf[MAX_PATH * 4];
    DWORD len = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    if(len == 0 || len >= sizeof(buf) / sizeof(buf[0]))
        return ".";
    std::wstring wpath(buf, len);
    size_t slash = wpath.find_last_of(L"\\/");
    if(slash == std::wstring::npos)
        return ".";
    std::string dir = wide_to_utf8(wpath.substr(0, slash));
    for(char &c : dir) {
        if(c == '\\')
            c = '/';
    }
    return dir;
}

static std::string resolve_resources_path(const std::string &exe_dir) {
    const std::string bundled = exe_dir + "/gsr-notify/";
    if(file_exists_utf8(bundled + "shaders/squircle.frag") || file_exists_utf8(bundled + "images/record.png"))
        return bundled;
#ifdef GSR_NOTIFY_RESOURCES_PATH
    const std::string configured = std::string(GSR_NOTIFY_RESOURCES_PATH) + "/";
    if(file_exists_utf8(configured + "shaders/squircle.frag") || file_exists_utf8(configured + "images/record.png"))
        return configured;
#endif
    return exe_dir + "/";
}

static void usage() {
    fprintf(stderr, "Usage: gsr-notify --text text --timeout timeout [--icon filepath] [--icon-color color] [--bg-color color] [--content-bg-color color] [--text-color color] [--monitor monitor] [--rounded-corners yes|no]\n");
    fprintf(stderr, "\n");
    fprintf(stderr, "Options:\n");
    fprintf(stderr, "  --text              The text to display in the notification. Required.\n");
    fprintf(stderr, "  --timeout           The time to display the notification in seconds (excluding animation time). Required.\n");
    fprintf(stderr, "  --icon              Path to an image file, or \"record\", \"replay\", \"stream\", \"screenshot\". Optional.\n");
    fprintf(stderr, "  --icon-color        Icon color in hex (RRGGBB), default FFFFFF.\n");
    fprintf(stderr, "  --bg-color          Accent/sidebar color in hex (RRGGBB), default 76b900.\n");
    fprintf(stderr, "  --content-bg-color  Content background color in hex (RRGGBB or RRGGBBAA), default 000000DC.\n");
    fprintf(stderr, "  --text-color        Text color in hex (RRGGBB or RRGGBBAA), default FFFFFF.\n");
    fprintf(stderr, "  --monitor           Monitor name (e.g. DISPLAY1) or \"auto\". Optional, default \"auto\".\n");
    fprintf(stderr, "  --rounded-corners   Draw rounded left corners, \"yes\" or \"no\". Optional, default \"no\".\n");
    exit(1);
}

static int hex_character_to_number(char c) {
    if(c >= '0' && c <= '9')
        return c - '0';
    if(c >= 'a' && c <= 'f')
        return 10 + c - 'a';
    if(c >= 'A' && c <= 'F')
        return 10 + c - 'A';
    return -1;
}

static mgl::Color parse_hex_color(const char *str, const char *option_name, uint8_t default_alpha = 255) {
    if(!str)
        return mgl::Color(255, 255, 255, default_alpha);
    if(*str == '#')
        ++str;

    const int len = (int)strlen(str);
    if(len != 6 && len != 8) {
        fprintf(stderr, "error: expected %s to be 6 or 8 hex characters long, was: %d\n", option_name, len);
        usage();
    }

    mgl::Color color(255, 255, 255, default_alpha);
    uint8_t *comp = &color.r;
    for(int i = 0; i < len; i += 2) {
        const int val1 = hex_character_to_number(str[i + 0]);
        const int val2 = hex_character_to_number(str[i + 1]);
        if(val1 == -1 || val2 == -1) {
            fprintf(stderr, "error: %s is an invalid hex color: '%s'\n", option_name, str);
            usage();
        }
        comp[i / 2] = (uint8_t)((val1 << 4) | val2);
    }
    return color;
}

static bool monitor_names_equal_win32(std::string_view a, std::string_view b) {
    if(a.size() >= 4 && a.substr(0, 4) == "\\\\.\\")
        a.remove_prefix(4);
    if(b.size() >= 4 && b.substr(0, 4) == "\\\\.\\")
        b.remove_prefix(4);
    if(a.size() != b.size())
        return false;
    for(size_t i = 0; i < a.size(); ++i) {
        char ca = a[i];
        char cb = b[i];
        if(ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if(cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if(ca != cb)
            return false;
    }
    return true;
}

static const mgl_monitor* find_monitor_at_position(mgl::Window &window, mgl::vec2i pos) {
    const mgl_window *win = window.internal_window();
    assert(win->num_monitors > 0);
    for(int i = 0; i < win->num_monitors; ++i) {
        const mgl_monitor *mon = &win->monitors[i];
        if(mgl::IntRect({ mon->pos.x, mon->pos.y }, { mon->size.x, mon->size.y }).contains(pos))
            return mon;
    }
    return &win->monitors[0];
}

static const mgl_monitor* get_monitor_by_name(mgl::Window &window, const char *name) {
    const mgl_window *win = window.internal_window();
    for(int i = 0; i < win->num_monitors; ++i) {
        const mgl_monitor *mon = &win->monitors[i];
        if(mon->name && monitor_names_equal_win32(mon->name, name))
            return mon;
    }
    return nullptr;
}

static void print_monitor_names(mgl::Window &window) {
    const mgl_window *win = window.internal_window();
    for(int i = 0; i < win->num_monitors; ++i) {
        const mgl_monitor *mon = &win->monitors[i];
        fprintf(stderr, "  %s\n", mon->name ? mon->name : "(unnamed)");
    }
}

/* OpenGL FBO helpers so offscreen rendering never depends on backbuffer pixel ownership */
typedef void (APIENTRY *PFN_glGenFramebuffers)(GLsizei, GLuint*);
typedef void (APIENTRY *PFN_glDeleteFramebuffers)(GLsizei, const GLuint*);
typedef void (APIENTRY *PFN_glBindFramebuffer)(GLenum, GLuint);
typedef void (APIENTRY *PFN_glGenRenderbuffers)(GLsizei, GLuint*);
typedef void (APIENTRY *PFN_glDeleteRenderbuffers)(GLsizei, const GLuint*);
typedef void (APIENTRY *PFN_glBindRenderbuffer)(GLenum, GLuint);
typedef void (APIENTRY *PFN_glRenderbufferStorage)(GLenum, GLenum, GLsizei, GLsizei);
typedef void (APIENTRY *PFN_glFramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint);
typedef GLenum (APIENTRY *PFN_glCheckFramebufferStatus)(GLenum);

struct OffscreenFbo {
    PFN_glGenFramebuffers glGenFramebuffers = nullptr;
    PFN_glDeleteFramebuffers glDeleteFramebuffers = nullptr;
    PFN_glBindFramebuffer glBindFramebuffer = nullptr;
    PFN_glGenRenderbuffers glGenRenderbuffers = nullptr;
    PFN_glDeleteRenderbuffers glDeleteRenderbuffers = nullptr;
    PFN_glBindRenderbuffer glBindRenderbuffer = nullptr;
    PFN_glRenderbufferStorage glRenderbufferStorage = nullptr;
    PFN_glFramebufferRenderbuffer glFramebufferRenderbuffer = nullptr;
    PFN_glCheckFramebufferStatus glCheckFramebufferStatus = nullptr;

    GLuint fbo = 0;
    GLuint rbo = 0;
    bool valid = false;

    static void* load_proc(const char *core_name, const char *ext_name) {
        void *p = (void*)wglGetProcAddress(core_name);
        if(p && p != (void*)1 && p != (void*)2 && p != (void*)3 && p != (void*)-1)
            return p;
        p = (void*)wglGetProcAddress(ext_name);
        if(p && p != (void*)1 && p != (void*)2 && p != (void*)3 && p != (void*)-1)
            return p;
        return nullptr;
    }

    bool init(int width, int height) {
        glGenFramebuffers = (PFN_glGenFramebuffers)load_proc("glGenFramebuffers", "glGenFramebuffersEXT");
        glDeleteFramebuffers = (PFN_glDeleteFramebuffers)load_proc("glDeleteFramebuffers", "glDeleteFramebuffersEXT");
        glBindFramebuffer = (PFN_glBindFramebuffer)load_proc("glBindFramebuffer", "glBindFramebufferEXT");
        glGenRenderbuffers = (PFN_glGenRenderbuffers)load_proc("glGenRenderbuffers", "glGenRenderbuffersEXT");
        glDeleteRenderbuffers = (PFN_glDeleteRenderbuffers)load_proc("glDeleteRenderbuffers", "glDeleteRenderbuffersEXT");
        glBindRenderbuffer = (PFN_glBindRenderbuffer)load_proc("glBindRenderbuffer", "glBindRenderbufferEXT");
        glRenderbufferStorage = (PFN_glRenderbufferStorage)load_proc("glRenderbufferStorage", "glRenderbufferStorageEXT");
        glFramebufferRenderbuffer = (PFN_glFramebufferRenderbuffer)load_proc("glFramebufferRenderbuffer", "glFramebufferRenderbufferEXT");
        glCheckFramebufferStatus = (PFN_glCheckFramebufferStatus)load_proc("glCheckFramebufferStatus", "glCheckFramebufferStatusEXT");

        if(!glGenFramebuffers || !glDeleteFramebuffers || !glBindFramebuffer ||
           !glGenRenderbuffers || !glDeleteRenderbuffers || !glBindRenderbuffer ||
           !glRenderbufferStorage || !glFramebufferRenderbuffer || !glCheckFramebufferStatus)
            return false;

        glGenFramebuffers(1, &fbo);
        glGenRenderbuffers(1, &rbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glBindRenderbuffer(GL_RENDERBUFFER, rbo);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rbo);

        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if(status != GL_FRAMEBUFFER_COMPLETE) {
            deinit();
            return false;
        }

        valid = true;
        return true;
    }

    void bind() const {
        if(valid)
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    }

    void deinit() {
        if(glBindFramebuffer)
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if(rbo && glDeleteRenderbuffers) {
            glDeleteRenderbuffers(1, &rbo);
            rbo = 0;
        }
        if(fbo && glDeleteFramebuffers) {
            glDeleteFramebuffers(1, &fbo);
            fbo = 0;
        }
        valid = false;
    }

    ~OffscreenFbo() {
        deinit();
    }
};

struct LayeredPresenter {
    HWND hwnd = nullptr;
    ATOM cls_atom = 0;
    HDC screen_dc = nullptr;
    HDC mem_dc = nullptr;
    HBITMAP dib = nullptr;
    HGDIOBJ old_bmp = nullptr;
    uint8_t *dib_bits = nullptr;
    int width = 0;
    int height = 0;
    int pos_x = 0;
    int pos_y = 0;

    static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        switch(msg) {
            case WM_NCHITTEST:
                return HTTRANSPARENT;
            case WM_MOUSEACTIVATE:
                return MA_NOACTIVATE;
            case WM_CLOSE:
            case WM_DESTROY:
                g_running.store(false);
                return 0;
            default:
                return DefWindowProcW(h, msg, wp, lp);
        }
    }

    bool init(int x, int y, int w, int h) {
        pos_x = x;
        pos_y = y;
        width = w;
        height = h;

        HINSTANCE hinst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = wndproc;
        wc.hInstance = hinst;
        wc.lpszClassName = L"GSRNotifyLayeredWin32";
        cls_atom = RegisterClassExW(&wc);

        hwnd = CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            L"GSRNotifyLayeredWin32",
            L"gsr notify",
            WS_POPUP,
            x, y, w, h,
            nullptr, nullptr, hinst, nullptr);
        if(!hwnd)
            return false;

        /* Prevent Windows 11 DWM from adding system corner rounding or drop shadow */
        const DWORD corner_pref = 1; /* DWMWCP_DONOTROUND */
        DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner_pref, sizeof(corner_pref));

        screen_dc = GetDC(nullptr);
        mem_dc = CreateCompatibleDC(screen_dc);

        /* Positive biHeight creates a bottom-up DIB matching OpenGL glReadPixels row order */
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = h;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void *bits = nullptr;
        dib = CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if(!dib || !bits)
            return false;

        dib_bits = static_cast<uint8_t*>(bits);
        memset(dib_bits, 0, (size_t)w * (size_t)h * 4);
        old_bmp = SelectObject(mem_dc, dib);

        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        SetWindowPos(hwnd, HWND_TOPMOST, pos_x, pos_y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        return true;
    }

    void present_from_gl() {
        if(!hwnd || !dib_bits)
            return;

        glFinish();
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, width, height, GL_BGRA, GL_UNSIGNED_BYTE, dib_bits);

        /* Ensure valid premultiplied BGRA (B, G, R <= A) as required by UpdateLayeredWindow */
        const size_t num_pixels = (size_t)width * (size_t)height;
        uint8_t *p = dib_bits;
        for(size_t i = 0; i < num_pixels; ++i, p += 4) {
            const uint8_t a = p[3];
            if(p[0] > a) p[0] = a;
            if(p[1] > a) p[1] = a;
            if(p[2] > a) p[2] = a;
        }

        POINT dst_pt = { pos_x, pos_y };
        SIZE sz = { width, height };
        POINT src_pt = { 0, 0 };
        BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        UpdateLayeredWindow(hwnd, screen_dc, &dst_pt, &sz, mem_dc, &src_pt, 0, &bf, ULW_ALPHA);
    }

    void pump_messages() {
        MSG msg;
        while(PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if(msg.message == WM_QUIT) {
                g_running.store(false);
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    void deinit() {
        if(mem_dc && old_bmp) {
            SelectObject(mem_dc, old_bmp);
            old_bmp = nullptr;
        }
        if(dib) {
            DeleteObject(dib);
            dib = nullptr;
            dib_bits = nullptr;
        }
        if(mem_dc) {
            DeleteDC(mem_dc);
            mem_dc = nullptr;
        }
        if(screen_dc) {
            ReleaseDC(nullptr, screen_dc);
            screen_dc = nullptr;
        }
        if(hwnd) {
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }
        if(cls_atom) {
            UnregisterClassW(L"GSRNotifyLayeredWin32", GetModuleHandleW(nullptr));
            cls_atom = 0;
        }
    }

    ~LayeredPresenter() {
        deinit();
    }
};

} // namespace

int main(int argc, char **argv) {
    gsr_win32_utf8_argv utf8_argv_state;
    gsr_win32_get_utf8_argv(&argc, &argv, &utf8_argv_state);

    setlocale(LC_ALL, "C");
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);

    const std::string exe_dir = get_exe_dir();
    const std::string resources_path = resolve_resources_path(exe_dir);

    if(argc == 1)
        usage();

    if(argc == 2 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0))
        usage();

    std::map<std::string, const char*> args = {
        {"--text", nullptr},
        {"--timeout", nullptr},
        {"--icon", nullptr},
        {"--icon-color", nullptr},
        {"--bg-color", nullptr},
        {"--content-bg-color", nullptr},
        {"--text-color", nullptr},
        {"--monitor", nullptr},
        {"--rounded-corners", nullptr},
    };

    for(int i = 1; i < argc; i += 2) {
        auto it = args.find(argv[i]);
        if(it == args.end()) {
            fprintf(stderr, "error: invalid option '%s'\n", argv[i]);
            usage();
        }
        if(i + 1 >= argc) {
            fprintf(stderr, "error: missing value after option '%s'\n", argv[i]);
            usage();
        }
        it->second = argv[i + 1];
    }

    const char *notification_text = args["--text"];
    const char *timeout_str = args["--timeout"];
    const char *icon_filepath = args["--icon"];
    const char *icon_color_str = args["--icon-color"];
    const char *bg_color_str = args["--bg-color"];
    const char *content_bg_color_str = args["--content-bg-color"];
    const char *text_color_str = args["--text-color"];
    const char *monitor_str = args["--monitor"];
    const char *rounded_corners_str = args["--rounded-corners"];

    if(!notification_text) {
        fprintf(stderr, "error: missing required option '--text'\n");
        usage();
    }
    if(!timeout_str) {
        fprintf(stderr, "error: missing required option '--timeout'\n");
        usage();
    }

    float notification_timeout_sec = 0.0f;
    if(sscanf(timeout_str, "%f", &notification_timeout_sec) != 1) {
        fprintf(stderr, "error: expected timeout to be a floating point number, was: '%s'\n", timeout_str);
        usage();
    }
    notification_timeout_sec = std::clamp(notification_timeout_sec, 0.1f, 30.0f);

    if(!monitor_str)
        monitor_str = "auto";
    if(!rounded_corners_str)
        rounded_corners_str = "no";

    if(strcmp(rounded_corners_str, "yes") != 0 && strcmp(rounded_corners_str, "no") != 0) {
        fprintf(stderr, "error: expected rounded-corners to be either \"yes\" or \"no\", was: '%s'\n", rounded_corners_str);
        usage();
    }
    const bool use_rounded_corners = strcmp(rounded_corners_str, "yes") == 0;

    const mgl::Color icon_color = parse_hex_color(icon_color_str ? icon_color_str : "FFFFFF", "icon-color");
    const mgl::Color bg_color = parse_hex_color(bg_color_str ? bg_color_str : "76b900", "bg-color");
    const mgl::Color content_bg_color = parse_hex_color(content_bg_color_str ? content_bg_color_str : "000000DC", "content-bg-color", 220);
    const mgl::Color text_color = parse_hex_color(text_color_str ? text_color_str : "FFFFFF", "text-color");

    if(mgl_init(MGL_WINDOW_SYSTEM_NATIVE) != 0) {
        fprintf(stderr, "Error: failed to initialize mgl\n");
        gsr_win32_free_utf8_argv(&utf8_argv_state);
        return 1;
    }

    /* Hidden OpenGL context window for mglpp rendering (squircle shader, DirectWrite text, icons) */
    mgl::Window::CreateParams window_create_params;
    window_create_params.size = { 32, 32 };
    window_create_params.min_size = window_create_params.size;
    window_create_params.max_size = window_create_params.size;
    window_create_params.hidden = true;
    window_create_params.override_redirect = true;
    window_create_params.support_alpha = true;
    window_create_params.background_color = mgl::Color(0, 0, 0, 0);
    window_create_params.hide_decorations = true;
    window_create_params.window_type = MGL_WINDOW_TYPE_NOTIFICATION;
    window_create_params.class_name = "gsr-notify";
    window_create_params.graphics_api = MGL_GRAPHICS_API_EGL;

    mgl::Window window;
    if(!window.create("gsr notify", window_create_params)) {
        mgl_deinit();
        gsr_win32_free_utf8_argv(&utf8_argv_state);
        return 1;
    }

    const mgl_window *win = window.internal_window();
    if(win->num_monitors == 0) {
        fprintf(stderr, "Error: no monitors found\n");
        mgl_deinit();
        gsr_win32_free_utf8_argv(&utf8_argv_state);
        return 1;
    }

    const mgl_monitor *focused_monitor = nullptr;
    if(strcmp(monitor_str, "auto") == 0) {
        POINT pt{0, 0};
        GetCursorPos(&pt);
        focused_monitor = find_monitor_at_position(window, { pt.x, pt.y });
    } else {
        focused_monitor = get_monitor_by_name(window, monitor_str);
        if(!focused_monitor) {
            fprintf(stderr, "Warning: no monitor with the name \"%s\" was found, falling back to primary monitor. Available:\n", monitor_str);
            print_monitor_names(window);
            focused_monitor = &win->monitors[0];
        }
    }

    const mgl::vec2i monitor_size{ focused_monitor->size.x, focused_monitor->size.y };
    const mgl::vec2i monitor_pos{ focused_monitor->pos.x, focused_monitor->pos.y };
    const int refresh_rate = std::clamp(focused_monitor->refresh_rate > 0 ? focused_monitor->refresh_rate : 60, 60, 240);

    gsr::RectangleRenderer rectangle_renderer;
    if(use_rounded_corners)
        rectangle_renderer.enable_rounded_left_corners((resources_path + "shaders/squircle.frag").c_str(), (float)(int)(monitor_size.y * 0.02f));

    mgl::Texture logo_texture;
    if(icon_filepath && icon_filepath[0] != '\0') {
        std::string icon_filepath_str = icon_filepath;
        if(icon_filepath_str == "record")
            icon_filepath_str = resources_path + "images/record.png";
        else if(icon_filepath_str == "replay")
            icon_filepath_str = resources_path + "images/replay.png";
        else if(icon_filepath_str == "stream")
            icon_filepath_str = resources_path + "images/stream.png";
        else if(icon_filepath_str == "screenshot")
            icon_filepath_str = resources_path + "images/screenshot.png";

        bool loaded = logo_texture.load_from_file(icon_filepath_str.c_str(), {false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP});
        if(!loaded && !file_exists_utf8(icon_filepath_str)) {
            const std::string fallback = exe_dir + "/" + icon_filepath_str;
            loaded = logo_texture.load_from_file(fallback.c_str(), {false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP});
        }
        if(!loaded)
            fprintf(stderr, "Warning: failed to load icon '%s'\n", icon_filepath_str.c_str());
    }

    std::string default_font_name = mgl::Text::get_default_font_name();
    if(default_font_name.empty())
        default_font_name = "Segoe UI";

    char font_desc[128];
    snprintf(font_desc, sizeof(font_desc), "%s Bold %d", default_font_name.c_str(), std::max(8, (int)(monitor_size.y / 60.0 / 1.8)));

    mgl::Text text(notification_text, font_desc);
    text.set_color(mgl::Color(text_color.r, text_color.g, text_color.b, 0));
    text.set_wrap_width((float)(monitor_size.x / 5));

    const int text_padding_vertical = (int)text.get_font_size();
    const int window_height = std::max(40, monitor_size.y / 13);
    float content_padding_left = (float)(int)(window_height * 0.05f);
    if(content_padding_left < 2.0f)
        content_padding_left = 2.0f;

    mgl::Sprite logo_sprite;
    float logo_sprite_padding_x = (float)(int)(window_height * 0.4f);
    float padding_between_icon_and_text_x = 0.0f;
    const float padding_right_side = (float)(int)(window_height * 0.4f);
    if(logo_texture.is_valid()) {
        logo_sprite.set_texture(&logo_texture);
        logo_sprite.set_color(mgl::Color(icon_color.r, icon_color.g, icon_color.b, 0));
        logo_sprite.set_height((float)(int)(window_height * 0.4f));
        logo_sprite_padding_x = (float)(int)((window_height - logo_sprite.get_size().y) * 0.4f);
        padding_between_icon_and_text_x = (float)(int)(logo_sprite_padding_x * 0.7f);
    }

    const int window_width = (int)(content_padding_left + logo_sprite_padding_x + logo_sprite.get_size().x + padding_between_icon_and_text_x + text.get_bounds().size.x + padding_right_side);
    const mgl::vec2i window_size{
        std::max(64, window_width),
        std::max(window_height, text_padding_vertical + (int)text.get_bounds().size.y + text_padding_vertical)
    };
    const mgl::vec2i window_start_position{
        monitor_pos.x + monitor_size.x - window_size.x,
        monitor_pos.y + monitor_size.y / 13
    };

    window.set_size_limits(window_size, window_size);
    window.set_size(window_size);
    {
        mgl::Event ev;
        while(window.poll_event(ev)) {}
    }
    window.set_view(mgl::View{ {0, 0}, window_size });
    window.set_scissor(mgl::Scissor{ {0, 0}, window_size });

    OffscreenFbo fbo;
    if(!fbo.init(window_size.x, window_size.y))
        fprintf(stderr, "Warning: failed to initialize offscreen FBO, falling back to default framebuffer\n");

    LayeredPresenter presenter;
    if(!presenter.init(window_start_position.x, window_start_position.y, window_size.x, window_size.y)) {
        fprintf(stderr, "Error: failed to create layered notification window\n");
        fbo.deinit();
        mgl_deinit();
        gsr_win32_free_utf8_argv(&utf8_argv_state);
        return 1;
    }

    const int slide_window_start_x = monitor_pos.x + monitor_size.x;
    const int slide_window_end_x = monitor_pos.x + monitor_size.x - window_size.x;

    const std::array<StateWithPayload, 9> states_to_execute_in_order = {
        StateWithPayload{State::SLIDE_IN_WINDOW,   0.15},
        StateWithPayload{State::PAUSE,             0.03},
        StateWithPayload{State::SLIDE_IN_CONTENT,  0.10},
        StateWithPayload{State::FADE_IN_CONTENT,   0.20},
        StateWithPayload{State::PAUSE,             notification_timeout_sec},
        StateWithPayload{State::FADE_OUT_CONTENT,  0.001},
        StateWithPayload{State::SLIDE_OUT_CONTENT, 0.10},
        StateWithPayload{State::PAUSE,             0.10},
        StateWithPayload{State::SLIDE_OUT_WINDOW,  0.10},
    };
    int current_state_index = 0;

    mgl::Clock state_timer;
    mgl::Clock frame_timer;
    const double target_frame_sec = 1.0 / (double)refresh_rate;

    mgl::FloatRect transparency_bg({(float)window_size.x, 0.0f}, {0.0f, (float)window_size.y});

    const float slide_content_start_x = (float)window_size.x + content_padding_left;
    const float slide_content_end_x = content_padding_left;

    const mgl::vec2f content_bg_start_position{slide_content_start_x, 0.0f};
    mgl::FloatRect content_bg(content_bg_start_position, window_size.to_vec2f() - mgl::vec2f(content_padding_left, 0.0f));

    const float content_start_alpha = 0.0f;
    const float content_end_alpha = 1.0f;

    const auto slide_content_handler = [&](double interpolate_start, double interpolate_end, double t) {
        const double new_slide_x = interpolate(interpolate_start, interpolate_end, t);
        content_bg.position = mgl::vec2f((float)new_slide_x, content_bg_start_position.y).floor();
        logo_sprite.set_position((content_bg.position + mgl::vec2f(content_padding_left + logo_sprite_padding_x, content_bg.size.y * 0.5f - logo_sprite.get_size().y * 0.5f)).floor());
        const float content_space_left_pos_x = logo_sprite.get_position().x + logo_sprite.get_size().x + padding_between_icon_and_text_x;
        text.set_position((mgl::vec2f(content_space_left_pos_x, content_bg.position.y) + mgl::vec2f(0.0f, content_bg.size.y) * 0.5f - mgl::vec2f(0.0f, text.get_bounds().size.y) * 0.5f).floor());
    };

    timeBeginPeriod(1);

    mgl::Event event;
    while(window.is_open() && g_running.load()) {
        while(window.poll_event(event)) {}
        presenter.pump_messages();
        if(!g_running.load())
            break;

        const StateWithPayload current_state = states_to_execute_in_order[current_state_index];
        const double state_elapsed_time_sec = state_timer.get_elapsed_time_seconds();
        const double state_interpolation = std::min(1.0, state_elapsed_time_sec / current_state.time_in_state_sec);

        switch(current_state.state) {
            case State::SLIDE_IN_WINDOW: {
                const double new_slide_x = interpolate(slide_window_start_x, slide_window_end_x, state_interpolation);
                const mgl::vec2i window_clip((int)std::max(0.0, slide_window_start_x - new_slide_x), window_size.y);
                transparency_bg.size = window_clip.to_vec2f();
                break;
            }
            case State::SLIDE_IN_CONTENT: {
                slide_content_handler(slide_content_start_x, slide_content_end_x, state_interpolation);
                break;
            }
            case State::FADE_IN_CONTENT: {
                const double new_alpha = interpolate(content_start_alpha, content_end_alpha, state_interpolation);
                text.set_color(mgl::Color(text_color.r, text_color.g, text_color.b, (uint8_t)(new_alpha * (double)text_color.a)));
                logo_sprite.set_color(mgl::Color(icon_color.r, icon_color.g, icon_color.b, (uint8_t)(new_alpha * 255.0)));
                break;
            }
            case State::FADE_OUT_CONTENT: {
                const double new_alpha = interpolate(content_end_alpha, content_start_alpha, state_interpolation);
                text.set_color(mgl::Color(text_color.r, text_color.g, text_color.b, (uint8_t)(new_alpha * (double)text_color.a)));
                logo_sprite.set_color(mgl::Color(icon_color.r, icon_color.g, icon_color.b, (uint8_t)(new_alpha * 255.0)));
                break;
            }
            case State::SLIDE_OUT_CONTENT: {
                slide_content_handler(slide_content_end_x, slide_content_start_x, state_interpolation);
                break;
            }
            case State::SLIDE_OUT_WINDOW: {
                const double new_slide_x = interpolate(slide_window_end_x, slide_window_start_x, state_interpolation);
                const mgl::vec2i window_clip((int)std::max(0.0, slide_window_start_x - new_slide_x), window_size.y);
                transparency_bg.size = window_clip.to_vec2f();
                break;
            }
            case State::PAUSE: {
                break;
            }
        }

        if(current_state.state == State::PAUSE && state_interpolation < 1.0) {
            Sleep(30);
            continue;
        }

        fbo.bind();
        window.clear(mgl::Color(0, 0, 0, 0));
        transparency_bg.position = mgl::vec2f((float)window_size.x - transparency_bg.size.x, 0.0f);
        const float content_start_x = std::clamp(content_bg.position.x, transparency_bg.position.x, (float)window_size.x);
        rectangle_renderer.draw_horizontal_slice(window, transparency_bg, transparency_bg.position.x, content_start_x, bg_color);
        rectangle_renderer.draw_horizontal_slice(window, transparency_bg, content_start_x, (float)window_size.x, content_bg_color);
        if(logo_texture.is_valid())
            window.draw(logo_sprite);
        window.draw(text);
        presenter.present_from_gl();

        if(state_interpolation >= 1.0) {
            state_timer.restart();
            ++current_state_index;
            if(current_state_index >= (int)states_to_execute_in_order.size()) {
                window.close();
                break;
            }
        } else {
            const double frame_elapsed = frame_timer.get_elapsed_time_seconds();
            if(frame_elapsed < target_frame_sec) {
                const DWORD sleep_ms = (DWORD)((target_frame_sec - frame_elapsed) * 1000.0);
                if(sleep_ms > 0)
                    Sleep(sleep_ms);
            }
            frame_timer.restart();
        }
    }

    timeEndPeriod(1);
    presenter.deinit();
    fbo.deinit();
    gsr_win32_free_utf8_argv(&utf8_argv_state);
    return 0;
}

#endif /* _WIN32 */
