#ifndef MGL_WINDOW_WIN32_H
#define MGL_WINDOW_WIN32_H

#include "window.h"
#include <stdbool.h>
#include <stdint.h>

bool mgl_window_win32_init(mgl_window *self, const char *title, const mgl_window_create_params *params, mgl_window_handle existing_window);
void mgl_window_win32_wait_for_events(mgl_window *self, double timeout_seconds, const int *fds, int num_fds);

/* Helper shared between win32.c and key_win32.c */
mgl_key mgl_key_from_win32_vk(uint32_t vk, uint32_t scancode, bool extended, int *out_evdev);
uint32_t mgl_key_to_win32_vk(mgl_key key);

#endif /* MGL_WINDOW_WIN32_H */
