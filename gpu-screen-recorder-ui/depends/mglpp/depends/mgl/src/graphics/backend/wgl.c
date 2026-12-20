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

static int wgl_choose_alpha_pixel_format(HDC hdc, bool want_depth, bool want_stencil, PIXELFORMATDESCRIPTOR *out_pfd) {
    PIXELFORMATDESCRIPTOR query;
    memset(&query, 0, sizeof(query));
    query.nSize = sizeof(query);
    int max_pf = DescribePixelFormat(hdc, 1, sizeof(query), &query);

    int best_pf = 0;
    int best_score = -1;
    PIXELFORMATDESCRIPTOR best_pfd;
    memset(&best_pfd, 0, sizeof(best_pfd));

    for(int i = 1; i <= max_pf; ++i) {
        PIXELFORMATDESCRIPTOR cand;
        memset(&cand, 0, sizeof(cand));
        if(DescribePixelFormat(hdc, i, sizeof(cand), &cand) <= 0)
            continue;

        const DWORD required_flags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        if((cand.dwFlags & required_flags) != required_flags)
            continue;
        if(cand.iPixelType != PFD_TYPE_RGBA)
            continue;
        if(cand.cRedBits < 8 || cand.cGreenBits < 8 || cand.cBlueBits < 8 || cand.cAlphaBits < 8)
            continue;
        if(want_depth && cand.cDepthBits < 16)
            continue;
        if(want_stencil && cand.cStencilBits < 8)
            continue;

        int score = 0;
        if(!(cand.dwFlags & PFD_GENERIC_FORMAT))
            score += 10000;
        if(cand.dwFlags & PFD_SUPPORT_COMPOSITION)
            score += 5000;
        /* Prefer PFD_SWAP_COPY over PFD_SWAP_EXCHANGE so drivers/DWM don't promote
           a monitor-sized borderless WS_POPUP window to an opaque flip plane. */
        if(cand.dwFlags & PFD_SWAP_COPY)
            score += 2000;
        else if(cand.dwFlags & PFD_SWAP_EXCHANGE)
            score -= 500;
        if(cand.cRedBits == 8 && cand.cGreenBits == 8 && cand.cBlueBits == 8 && cand.cAlphaBits == 8)
            score += 200;
        if(!want_depth && cand.cDepthBits == 0)
            score += 100;
        else if(want_depth && cand.cDepthBits == 24)
            score += 100;
        if(!want_stencil && cand.cStencilBits == 0)
            score += 50;
        else if(want_stencil && cand.cStencilBits == 8)
            score += 50;
        if(cand.cAuxBuffers == 0)
            score += 10;

        if(score > best_score) {
            best_score = score;
            best_pf = i;
            best_pfd = cand;
        }
    }

    if(best_pf > 0 && out_pfd)
        *out_pfd = best_pfd;
    return best_pf;
}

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

        int pf = 0;
        PIXELFORMATDESCRIPTOR chosen_pfd = pfd;
        if(wgl->alpha) {
            pf = wgl_choose_alpha_pixel_format(wgl->hdc, wgl->depth_buffer, wgl->stencil_buffer, &chosen_pfd);
        }
        if(!pf) {
            pf = ChoosePixelFormat(wgl->hdc, &pfd);
            if(pf)
                DescribePixelFormat(wgl->hdc, pf, sizeof(chosen_pfd), &chosen_pfd);
        }
        if(!pf || !SetPixelFormat(wgl->hdc, pf, &chosen_pfd)) {
            fprintf(stderr, "mgl error: mgl_graphics_wgl: ChoosePixelFormat/SetPixelFormat failed\n");
            ReleaseDC(hwnd, wgl->hdc);
            wgl->hdc = NULL;
            return false;
        }
        if(wgl->alpha && (!(chosen_pfd.dwFlags & PFD_SUPPORT_COMPOSITION) || chosen_pfd.cAlphaBits < 8)) {
            fprintf(stderr, "mgl warning: mgl_graphics_wgl: chosen pixel format %d lacks composition/alpha (flags=0x%08lX alpha=%d)\n",
                    pf, (unsigned long)chosen_pfd.dwFlags, (int)chosen_pfd.cAlphaBits);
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
        HRESULT hr = DwmEnableBlurBehindWindow(hwnd, &bb);
        if(FAILED(hr))
            fprintf(stderr, "mgl warning: mgl_graphics_wgl: DwmEnableBlurBehindWindow failed (0x%08lX)\n", (unsigned long)hr);
        if(rgn) DeleteObject(rgn);

        MARGINS margins = { -1, -1, -1, -1 };
        hr = DwmExtendFrameIntoClientArea(hwnd, &margins);
        if(FAILED(hr))
            fprintf(stderr, "mgl warning: mgl_graphics_wgl: DwmExtendFrameIntoClientArea failed (0x%08lX)\n", (unsigned long)hr);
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
