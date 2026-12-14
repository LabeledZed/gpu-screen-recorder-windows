#include "../../include/mgl/system/clock.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static double clock_get_monotonic_seconds(void) {
    static LARGE_INTEGER freq = {0};
    if(freq.QuadPart == 0)
        QueryPerformanceFrequency(&freq);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart / (double)freq.QuadPart;
}

void mgl_clock_init(mgl_clock *self) {
    self->captured_seconds = clock_get_monotonic_seconds();
}

double mgl_clock_restart(mgl_clock *self) {
    const double new_time_seconds = clock_get_monotonic_seconds();
    const double elapsed_time_seconds = new_time_seconds - self->captured_seconds;
    self->captured_seconds = new_time_seconds;
    return elapsed_time_seconds;
}

double mgl_clock_get_elapsed_time_seconds(mgl_clock *self) {
    return clock_get_monotonic_seconds() - self->captured_seconds;
}
