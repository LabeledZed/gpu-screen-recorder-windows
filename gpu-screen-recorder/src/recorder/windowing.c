#include "../../include/recorder/windowing.h"
#include "../../include/recorder/error.h"
#include "../../include/window/win32.h"
#include "../../include/utils.h"
#include "../../include/log.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>


bool monitor_capture_use_drm(const gsr_window *window, gsr_gpu_vendor vendor) {
    (void)window;
    (void)vendor;
    return false;
}

int gsr_windowing_init(gsr_windowing *self, const gsr_windowing_params *params) {
    (void)params;
    memset(self, 0, sizeof(*self));
    self->card_path_found = true;

    self->window = gsr_window_win32_create();
    if(!self->window) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "failed to create win32 window");
        return GSR_ERROR_GENERIC;
    }

    return GSR_ERROR_OK;
}

int gsr_windowing_load_egl(gsr_windowing *self, const gsr_windowing_params *params) {
    if(!gsr_egl_load(&self->egl, self->window, params->monitor_capture, params->gl_debug, NULL)) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "failed to load opengl / d3d11");
        return GSR_ERROR_OPENGL_LOAD_FAILED;
    }
    self->egl_loaded = true;
    self->card_path_found = true;
    return GSR_ERROR_OK;
}

void gsr_windowing_deinit(gsr_windowing *self) {
    if(self->egl_loaded) {
        gsr_egl_unload(&self->egl);
        self->egl_loaded = false;
    }
    if(self->window) {
        gsr_window_destroy(self->window);
        self->window = NULL;
    }
}

bool gsr_windowing_is_wayland(const gsr_windowing *self) {
    (void)self;
    return false;
}

