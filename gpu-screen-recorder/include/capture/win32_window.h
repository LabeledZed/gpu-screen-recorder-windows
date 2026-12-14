#ifndef GSR_CAPTURE_WIN32_WINDOW_H
#define GSR_CAPTURE_WIN32_WINDOW_H

#ifdef _WIN32

#include "capture.h"
#include "../vec2.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    gsr_egl *egl;
    uint64_t window; /* HWND cast to uint64_t, or 0 if follow_focused */
    bool follow_focused;
    bool record_cursor;
    vec2i output_resolution;
} gsr_capture_win32_window_params;

gsr_capture* gsr_capture_win32_window_create(const gsr_capture_win32_window_params *params);

#endif /* _WIN32 */

#endif /* GSR_CAPTURE_WIN32_WINDOW_H */
