#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>

#include "../include/mgl/mgl.h"

static mgl_context context;
static int init_count = 0;
static bool connected_to_display_server = false;

static void mgl_win32_enable_dpi_awareness(void) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if(user32) {
        typedef BOOL (WINAPI *PFN_SetProcessDpiAwarenessContext)(DPI_AWARENESS_CONTEXT);
        PFN_SetProcessDpiAwarenessContext fn =
            (PFN_SetProcessDpiAwarenessContext)(void*)GetProcAddress(user32, "SetProcessDpiAwarenessContext");
        if(fn && fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
            return;
    }
    SetProcessDPIAware();
}

int mgl_init(mgl_window_system window_system) {
    (void)window_system;
    if(init_count == 0) {
        memset(&context, 0, sizeof(context));
        mgl_win32_enable_dpi_awareness();
        context.display_server_is_wayland = false;
        context.window_system = MGL_WINDOW_SYSTEM_X11;
        context.connection = (mgl_connection)GetModuleHandleW(NULL);

        if(mgl_gl_load(&context.gl) != 0) {
            fprintf(stderr, "mgl error: mgl_init: failed to load opengl\n");
            return -1;
        }
        connected_to_display_server = true;
    }
    ++init_count;
    return 0;
}

int mgl_init_with_wayland_display(struct wl_display *dpy) {
    (void)dpy;
    return mgl_init(MGL_WINDOW_SYSTEM_NATIVE);
}

void mgl_deinit(void) {
    if(init_count <= 0)
        return;
    --init_count;
    if(init_count == 0) {
        mgl_gl_unload(&context.gl);
        context.connection = NULL;
        connected_to_display_server = false;
    }
}

int mgl_set_window_system(mgl_window_system window_system, struct wl_display *wayland_display) {
    (void)window_system;
    (void)wayland_display;
    return 0;
}

mgl_context* mgl_get_context(void) {
    return &context;
}

bool mgl_is_connected_to_display_server(void) {
    return connected_to_display_server;
}

void mgl_ping_display_server(void) {
    /* Win32 desktop session doesn't disconnect like X11/Wayland sockets */
}

#endif /* _WIN32 */
