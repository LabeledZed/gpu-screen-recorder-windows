#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../include/capture/win32_window.h"
#include "../../include/egl.h"
#include "../../include/utils.h"
#include "../../include/log.h"

#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 0x00000002
#endif
#ifndef GL_TEXTURE_SWIZZLE_A
#define GL_TEXTURE_SWIZZLE_A 0x8E45
#endif
#ifndef GL_ONE
#define GL_ONE 1
#endif

typedef struct {
    gsr_capture_win32_window_params params;

    HWND target_hwnd;
    vec2i tex_size;
    unsigned int gl_tex;

    HDC mem_dc;
    HBITMAP bitmap;
    void *bits;

    bool should_stop;
    bool stop_error;
} gsr_capture_win32_window;

static void win32_window_release_surface(gsr_capture_win32_window *self) {
    if(self->bitmap) {
        DeleteObject(self->bitmap);
        self->bitmap = NULL;
    }
    if(self->mem_dc) {
        DeleteDC(self->mem_dc);
        self->mem_dc = NULL;
    }
    self->bits = NULL;
    if(self->gl_tex && self->params.egl && self->params.egl->glDeleteTextures) {
        self->params.egl->glDeleteTextures(1, &self->gl_tex);
        self->gl_tex = 0;
    }
    self->tex_size = (vec2i){0, 0};
}

static bool win32_window_ensure_surface(gsr_capture_win32_window *self, int width, int height) {
    if(width <= 0 || height <= 0)
        return false;
    if(self->tex_size.x == width && self->tex_size.y == height && self->gl_tex != 0 && self->bits != NULL)
        return true;

    win32_window_release_surface(self);

    HDC screen_dc = GetDC(NULL);
    self->mem_dc = CreateCompatibleDC(screen_dc);
    ReleaseDC(NULL, screen_dc);
    if(!self->mem_dc)
        return false;

    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height; /* top-down */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    self->bitmap = CreateDIBSection(self->mem_dc, &bmi, DIB_RGB_COLORS, &self->bits, NULL, 0);
    if(!self->bitmap || !self->bits) {
        win32_window_release_surface(self);
        return false;
    }
    SelectObject(self->mem_dc, self->bitmap);

    gsr_egl *egl = self->params.egl;
    egl->glGenTextures(1, &self->gl_tex);
    egl->glBindTexture(GL_TEXTURE_2D, self->gl_tex);
    egl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ONE);
    egl->glBindTexture(GL_TEXTURE_2D, 0);

    self->tex_size = (vec2i){ width, height };
    return true;
}

static bool get_window_rect_bounds(HWND hwnd, RECT *rect) {
    if(!hwnd || !IsWindow(hwnd))
        return false;
    if(SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, rect, sizeof(*rect)))) {
        if(rect->right > rect->left && rect->bottom > rect->top)
            return true;
    }
    return GetWindowRect(hwnd, rect) != 0 && rect->right > rect->left && rect->bottom > rect->top;
}

static int gsr_capture_win32_window_start(gsr_capture *cap, gsr_capture_metadata *capture_metadata) {
    gsr_capture_win32_window *self = cap->priv;

    if(self->params.follow_focused) {
        self->target_hwnd = GetForegroundWindow();
        if(self->params.output_resolution.x <= 0 || self->params.output_resolution.y <= 0) {
            gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_capture_win32_window_start: -s WxH is required for focused window capture");
            return -1;
        }
        capture_metadata->video_size = self->params.output_resolution;
        capture_metadata->recording_size = self->params.output_resolution;
        return 0;
    }

    self->target_hwnd = (HWND)(uintptr_t)self->params.window;
    if(!self->target_hwnd || !IsWindow(self->target_hwnd)) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_capture_win32_window_start: invalid window handle %llu", (unsigned long long)self->params.window);
        return -1;
    }

    RECT r;
    if(!get_window_rect_bounds(self->target_hwnd, &r)) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_capture_win32_window_start: failed to query window bounds");
        return -1;
    }

    vec2i wsize = { r.right - r.left, r.bottom - r.top };
    if(self->params.output_resolution.x > 0 && self->params.output_resolution.y > 0)
        wsize = scale_keep_aspect_ratio(wsize, self->params.output_resolution);

    capture_metadata->video_size = wsize;
    capture_metadata->recording_size = wsize;
    return 0;
}

static void gsr_capture_win32_window_tick(gsr_capture *cap) {
    gsr_capture_win32_window *self = cap->priv;
    if(self->params.follow_focused) {
        HWND fg = GetForegroundWindow();
        if(fg && IsWindow(fg))
            self->target_hwnd = fg;
    } else {
        if(!self->target_hwnd || !IsWindow(self->target_hwnd)) {
            self->should_stop = true;
            self->stop_error = false;
        }
    }
}

static bool gsr_capture_win32_window_should_stop(gsr_capture *cap, bool *err) {
    gsr_capture_win32_window *self = cap->priv;
    if(err)
        *err = self->stop_error;
    return self->should_stop;
}

static uint64_t gsr_capture_win32_window_get_id(gsr_capture *cap) {
    gsr_capture_win32_window *self = cap->priv;
    return (uint64_t)(uintptr_t)self->target_hwnd;
}

static int gsr_capture_win32_window_capture(gsr_capture *cap, gsr_capture_metadata *capture_metadata, gsr_color_conversion *color_conversion) {
    gsr_capture_win32_window *self = cap->priv;
    if(!self->target_hwnd || !IsWindow(self->target_hwnd) || IsIconic(self->target_hwnd))
        return 0;

    RECT r;
    if(!GetWindowRect(self->target_hwnd, &r))
        return -1;

    const int w = r.right - r.left;
    const int h = r.bottom - r.top;
    if(w <= 0 || h <= 0)
        return 0;

    if(self->tex_size.x != w || self->tex_size.y != h) {
        color_conversion->schedule_clear = true;
        if(!win32_window_ensure_surface(self, w, h))
            return -1;
    }

    /* Capture hardware-accelerated windows (D3D/OpenGL/Chromium/Electron) with PW_RENDERFULLCONTENT */
    BOOL captured = PrintWindow(self->target_hwnd, self->mem_dc, PW_RENDERFULLCONTENT);
    if(!captured)
        captured = PrintWindow(self->target_hwnd, self->mem_dc, 0);
    if(!captured) {
        HDC wdc = GetWindowDC(self->target_hwnd);
        if(wdc) {
            captured = BitBlt(self->mem_dc, 0, 0, w, h, wdc, 0, 0, SRCCOPY);
            ReleaseDC(self->target_hwnd, wdc);
        }
    }
    if(!captured)
        return -1;

    if(self->params.record_cursor) {
        CURSORINFO ci;
        memset(&ci, 0, sizeof(ci));
        ci.cbSize = sizeof(ci);
        if(GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && ci.hCursor) {
            if(ci.ptScreenPos.x >= r.left && ci.ptScreenPos.x < r.right &&
               ci.ptScreenPos.y >= r.top && ci.ptScreenPos.y < r.bottom)
            {
                ICONINFO ii;
                if(GetIconInfo(ci.hCursor, &ii)) {
                    const int cx = ci.ptScreenPos.x - r.left - (int)ii.xHotspot;
                    const int cy = ci.ptScreenPos.y - r.top - (int)ii.yHotspot;
                    DrawIconEx(self->mem_dc, cx, cy, ci.hCursor, 0, 0, 0, NULL, DI_NORMAL);
                    if(ii.hbmMask) DeleteObject(ii.hbmMask);
                    if(ii.hbmColor) DeleteObject(ii.hbmColor);
                }
            }
        }
    }

    gsr_egl *egl = self->params.egl;
    egl->glBindTexture(GL_TEXTURE_2D, self->gl_tex);
    egl->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, self->bits);
    egl->glBindTexture(GL_TEXTURE_2D, 0);

    vec2i src_pos = { 0, 0 };
    vec2i src_size = self->tex_size;
    RECT ext_r;
    if(SUCCEEDED(DwmGetWindowAttribute(self->target_hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &ext_r, sizeof(ext_r))) &&
       ext_r.right > ext_r.left && ext_r.bottom > ext_r.top)
    {
        int cx = (int)(ext_r.left - r.left);
        int cy = (int)(ext_r.top - r.top);
        int cw = (int)(ext_r.right - ext_r.left);
        int ch = (int)(ext_r.bottom - ext_r.top);
        if(cx < 0) { cw += cx; cx = 0; }
        if(cy < 0) { ch += cy; cy = 0; }
        if(cx + cw > w) cw = w - cx;
        if(cy + ch > h) ch = h - cy;
        if(cw > 0 && ch > 0) {
            src_pos = (vec2i){ cx, cy };
            src_size = (vec2i){ cw, ch };
        }
    }

    const vec2i output_size = scale_keep_aspect_ratio(src_size, capture_metadata->recording_size);
    const vec2i target_pos = gsr_capture_get_target_position(output_size, capture_metadata);

    gsr_color_conversion_draw(
        color_conversion, self->gl_tex,
        target_pos, output_size,
        src_pos, src_size, self->tex_size,
        GSR_ROT_0, capture_metadata->flip, GSR_SOURCE_COLOR_RGB, false);

    return 0;
}

static void gsr_capture_win32_window_destroy(gsr_capture *cap) {
    if(cap->priv) {
        gsr_capture_win32_window *self = cap->priv;
        win32_window_release_surface(self);
        free(self);
        cap->priv = NULL;
    }
    free(cap);
}

gsr_capture* gsr_capture_win32_window_create(const gsr_capture_win32_window_params *params) {
    if(!params || !params->egl)
        return NULL;

    gsr_capture *cap = calloc(1, sizeof(gsr_capture));
    gsr_capture_win32_window *self = calloc(1, sizeof(gsr_capture_win32_window));
    if(!cap || !self) {
        free(cap);
        free(self);
        return NULL;
    }

    self->params = *params;
    *cap = (gsr_capture){
        .start = gsr_capture_win32_window_start,
        .tick = gsr_capture_win32_window_tick,
        .should_stop = gsr_capture_win32_window_should_stop,
        .capture = gsr_capture_win32_window_capture,
        .get_window_id = gsr_capture_win32_window_get_id,
        .destroy = gsr_capture_win32_window_destroy,
        .priv = self
    };
    return cap;
}

#endif /* _WIN32 */
