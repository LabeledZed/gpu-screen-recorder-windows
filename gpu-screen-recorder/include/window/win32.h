#ifndef GSR_WINDOW_WIN32_H
#define GSR_WINDOW_WIN32_H

#ifdef _WIN32

#include "window.h"

gsr_window* gsr_window_win32_create(void);
void gsr_window_win32_refresh_monitors(gsr_window *self);

#endif /* _WIN32 */

#endif /* GSR_WINDOW_WIN32_H */
