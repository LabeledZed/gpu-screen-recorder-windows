#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "../../../include/mgl/graphics/backend/wgl.h"
#include "../../../include/mgl/mgl.h"

typedef struct {
    HWND hwnd;
    HDC hdc;
    HGLRC hglrc;
    bool alpha;
    bool depth_buffer;
    bool stencil_buffer;
    bool pixel_format_set;
} mgl_graphics_wgl;

static bool wgl_setup_for_window(mgl_graphics_wgl *wgl, HWND hwnd) {
    if(wgl->hglrc && wgl->hwnd == hwnd)
        return true;

    if(wgl->hglrc) {
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(wgl->hglrc);
        wgl->hglrc = NULL;
    }
    if(wgl->hdc && wgl->hwnd) {
        ReleaseDC(wgl->hwnd, wgl->hdc);
        wgl->hdc = NULL;
    }

    wgl->hwnd = hwnd;
    wgl->hdc = GetDC(hwnd);
    if(!wgl->hdc) {
        fprintf(stderr, "mgl error: mgl_graphics_wgl: GetDC failed\n");
        return false;
    }

    if(!wgl->pixel_format_set) {
        PIXELFORMATDESCRIPTOR pfd;
        memset(&pfd, 0, sizeof(pfd));
        pfd.nSize = sizeof(pfd);
        pfd.nVersion = 1;
        pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        if(wgl->alpha)
            pfd.dwFlags |= PFD_SUPPORT_COMPOSITION;
        pfd.iPixelType = PFD_TYPE_RGBA;
        pfd.cColorBits = 32;
        pfd.cRedBits = 8;
        pfd.cGreenBits = 8;
        pfd.cBlueBits = 8;
        pfd.cAlphaBits = wgl->alpha ? 8 : 0;
        pfd.cDepthBits = wgl->depth_buffer ? 24 : 0;
        pfd.cStencilBits = wgl->stencil_buffer ? 8 : 0;
        pfd.iLayerType = PFD_MAIN_PLANE;

        int pf = ChoosePixelFormat(wgl->hdc, &pfd);
        if(!pf || !SetPixelFormat(wgl->hdc, pf, &pfd)) {
            fprintf(stderr, "mgl error: mgl_graphics_wgl: ChoosePixelFormat/SetPixelFormat failed\n");
            ReleaseDC(hwnd, wgl->hdc);
            wgl->hdc = NULL;
            return false;
        }
        wgl->pixel_format_set = true;
    }

    wgl->hglrc = wglCreateContext(wgl->hdc);
    if(!wgl->hglrc) {
        fprintf(stderr, "mgl error: mgl_graphics_wgl: wglCreateContext failed\n");
        ReleaseDC(hwnd, wgl->hdc);
        wgl->hdc = NULL;
        return false;
    }

    if(wgl->alpha) {
        /* Enable DWM per-pixel alpha compositing for OpenGL overlay windows without blur */
        HRGN rgn = CreateRectRgn(0, 0, -1, -1);
        DWM_BLURBEHIND bb;
        memset(&bb, 0, sizeof(bb));
        bb.dwFlags = DWM_BB_ENABLE | DWM_BB_BLURREGION;
        bb.fEnable = TRUE;
        bb.hRgnBlur = rgn;
        DwmEnableBlurBehindWindow(hwnd, &bb);
        if(rgn) DeleteObject(rgn);
    }

    return true;
}

static void mgl_graphics_wgl_deinit(mgl_graphics *self) {
    mgl_graphics_wgl *wgl = (mgl_graphics_wgl*)self->impl;
    if(!wgl) return;

    if(wgl->hglrc) {
        if(wglGetCurrentContext() == wgl->hglrc)
            wglMakeCurrent(NULL, NULL);
        wglDeleteContext(wgl->hglrc);
        wgl->hglrc = NULL;
    }
    if(wgl->hdc && wgl->hwnd) {
        ReleaseDC(wgl->hwnd, wgl->hdc);
        wgl->hdc = NULL;
    }
    free(wgl);
    self->impl = NULL;
}

static bool mgl_graphics_wgl_make_context_current(mgl_graphics *self, mgl_window_handle window) {
    mgl_graphics_wgl *wgl = (mgl_graphics_wgl*)self->impl;
    if(!wgl || !window)
        return false;

    HWND hwnd = (HWND)window;
    if(!wgl_setup_for_window(wgl, hwnd))
        return false;

    return wglMakeCurrent(wgl->hdc, wgl->hglrc) == TRUE;
}

static void mgl_graphics_wgl_swap_buffers(mgl_graphics *self, mgl_window_handle window) {
    (void)window;
    mgl_graphics_wgl *wgl = (mgl_graphics_wgl*)self->impl;
    if(wgl && wgl->hdc)
        SwapBuffers(wgl->hdc);
}

static bool mgl_graphics_wgl_set_swap_interval(mgl_graphics *self, mgl_window_handle window, bool enabled) {
    (void)self;
    (void)window;
    mgl_context *ctx = mgl_get_context();
    if(ctx && ctx->gl.wglSwapIntervalEXT) {
        return ctx->gl.wglSwapIntervalEXT(enabled ? 1 : 0) != 0;
    }
    return false;
}

static void* mgl_graphics_wgl_get_xvisual_info(mgl_graphics *self) {
    (void)self;
    return NULL;
}

static void* mgl_graphics_wgl_get_display(mgl_graphics *self) {
    mgl_graphics_wgl *wgl = (mgl_graphics_wgl*)self->impl;
    return wgl ? (void*)wgl->hdc : NULL;
}

static void* mgl_graphics_wgl_get_context(mgl_graphics *self) {
    mgl_graphics_wgl *wgl = (mgl_graphics_wgl*)self->impl;
    return wgl ? (void*)wgl->hglrc : NULL;
}

bool mgl_graphics_wgl_init(mgl_graphics *self, const mgl_graphics_create_params *params) {
    mgl_graphics_wgl *wgl = (mgl_graphics_wgl*)calloc(1, sizeof(mgl_graphics_wgl));
    if(!wgl)
        return false;

    wgl->alpha = params && params->alpha;
    wgl->depth_buffer = params && params->request_depth_buffer;
    wgl->stencil_buffer = params && params->request_stencil_buffer;

    self->impl = wgl;
    self->deinit = mgl_graphics_wgl_deinit;
    self->make_context_current = mgl_graphics_wgl_make_context_current;
    self->swap_buffers = mgl_graphics_wgl_swap_buffers;
    self->set_swap_interval = mgl_graphics_wgl_set_swap_interval;
    self->get_xvisual_info = mgl_graphics_wgl_get_xvisual_info;
    self->get_display = mgl_graphics_wgl_get_display;
    self->get_context = mgl_graphics_wgl_get_context;
    return true;
}

#endif /* _WIN32 */
