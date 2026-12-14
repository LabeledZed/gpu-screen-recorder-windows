#ifndef GSR_APP_AUDIO_WIN32_H
#define GSR_APP_AUDIO_WIN32_H

#ifdef _WIN32

#include "sound.h"
#include <stdbool.h>
#include <stddef.h>

typedef bool (*gsr_win32_app_audio_callback)(const char *app_name, void *userdata);

bool gsr_win32_app_audio_is_supported(void);
void gsr_win32_app_audio_for_each_app(gsr_win32_app_audio_callback callback, void *userdata);

/*
 * Opens a WASAPI Process Loopback capture device for the specified process name(s).
 * If |inverted| is true, captures all system audio EXCEPT the specified process(es).
 * If no matching process is running yet, the device still succeeds and polls periodically
 * until a matching process appears, returning silence in the meantime.
 */
int sound_device_open_win32_app_audio(SoundDevice *device, const char **app_names, size_t num_app_names, bool inverted, unsigned int num_channels, unsigned int period_frame_size, gsr_audio_format audio_format);

#endif /* _WIN32 */

#endif /* GSR_APP_AUDIO_WIN32_H */
