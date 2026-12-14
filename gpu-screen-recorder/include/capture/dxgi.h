#ifndef GSR_CAPTURE_DXGI_H
#define GSR_CAPTURE_DXGI_H

#ifdef _WIN32

#include "capture.h"
#include "../vec2.h"
#include <stdbool.h>

typedef struct {
    gsr_egl *egl;
    const char *display_to_capture; /* "screen", "focused_monitor", "DISPLAY1", etc. */
    bool follow_focused_monitor;
    bool record_cursor;
    bool hdr;
    int fps;
    vec2i output_resolution;
    vec2i region_size;
    vec2i region_position;
} gsr_capture_dxgi_params;

gsr_capture* gsr_capture_dxgi_create(const gsr_capture_dxgi_params *params);

#endif /* _WIN32 */

#endif /* GSR_CAPTURE_DXGI_H */
