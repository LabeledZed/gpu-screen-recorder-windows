#ifdef _WIN32

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dxgi1_6.h>
#include <bcrypt.h>
#include <direct.h>

#include "../include/utils.h"
#include "../include/log.h"
#include "../include/window/window.h"
#include "../include/capture/capture.h"

#include <time.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <assert.h>

double clock_get_monotonic_seconds(void) {
    static LARGE_INTEGER freq = {0};
    if(freq.QuadPart == 0)
        QueryPerformanceFrequency(&freq);

    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / (double)freq.QuadPart;
}

bool generate_random_characters(char *buffer, int buffer_size, const char *alphabet, size_t alphabet_size) {
    if(buffer_size <= 0 || alphabet_size == 0)
        return false;

    NTSTATUS status = BCryptGenRandom(NULL, (PUCHAR)buffer, (ULONG)buffer_size, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if(status != 0) {
        srand((unsigned int)GetTickCount() ^ (unsigned int)GetCurrentProcessId());
        for(int i = 0; i < buffer_size; ++i)
            buffer[i] = (char)(rand() & 0xFF);
    }

    for(int i = 0; i < buffer_size; ++i) {
        unsigned char c = (unsigned char)buffer[i];
        buffer[i] = alphabet[c % alphabet_size];
    }

    return true;
}

bool generate_random_characters_standard_alphabet(char *buffer, int buffer_size) {
    return generate_random_characters(buffer, buffer_size, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", 62);
}

void for_each_active_monitor_output_x11_not_cached(Display *display, active_monitor_callback callback, void *userdata) {
    (void)display;
    (void)callback;
    (void)userdata;
}

bool monitor_names_equal(const char *name1, const char *name2) {
    if(!name1 || !name2)
        return false;
    /* Strip optional \\.\ prefix for comparison */
    if(strncmp(name1, "\\\\.\\", 4) == 0)
        name1 += 4;
    if(strncmp(name2, "\\\\.\\", 4) == 0)
        name2 += 4;
    return _stricmp(name1, name2) == 0;
}

int get_connector_type_by_name(const char *name) {
    (void)name;
    return -1;
}

int get_connector_type_id_by_name(const char *name) {
    if(!name)
        return -1;
    int len = (int)strlen(name);
    int num_start = 0;
    for(int i = len - 1; i >= 0; --i) {
        if(name[i] < '0' || name[i] > '9') {
            num_start = i + 1;
            break;
        }
    }
    if(len - num_start <= 0)
        return -1;
    return atoi(name + num_start);
}

uint32_t monitor_identifier_from_type_and_count(int monitor_type_index, int monitor_type_count) {
    return ((uint32_t)monitor_type_index << 16) | ((uint32_t)monitor_type_count);
}

void for_each_active_monitor_output(const gsr_window *window, const char *card_path, gsr_connection_type connection_type, active_monitor_callback callback, void *userdata) {
    (void)card_path;
    (void)connection_type;
    if(window)
        gsr_window_for_each_active_monitor_output_cached(window, callback, userdata);
}

static void get_monitor_by_name_callback(const gsr_monitor *monitor, void *userdata) {
    get_monitor_by_name_userdata *data = (get_monitor_by_name_userdata*)userdata;
    if(!data->found_monitor && monitor_names_equal(data->name, monitor->name)) {
        data->monitor->name = monitor->name;
        data->monitor->name_len = monitor->name_len;
        data->monitor->pos = monitor->pos;
        data->monitor->size = monitor->size;
        data->monitor->logical_pos = monitor->logical_pos;
        data->monitor->logical_size = monitor->logical_size;
        data->monitor->connector_id = monitor->connector_id;
        data->monitor->rotation = monitor->rotation;
        data->monitor->monitor_identifier = monitor->monitor_identifier;
        data->found_monitor = true;
    }
}

bool get_monitor_by_name(const gsr_window *window, const char *card_path, gsr_connection_type connection_type, const char *name, gsr_monitor *monitor) {
    get_monitor_by_name_userdata userdata;
    userdata.name = name;
    userdata.name_len = (int)strlen(name);
    userdata.monitor = monitor;
    userdata.found_monitor = false;
    for_each_active_monitor_output(window, card_path, connection_type, get_monitor_by_name_callback, &userdata);
    return userdata.found_monitor;
}

bool drm_monitor_get_display_server_data(const gsr_window *window, const gsr_monitor *monitor, gsr_monitor_rotation *monitor_rotation, vec2i *monitor_position) {
    (void)window;
    *monitor_rotation = monitor ? monitor->rotation : GSR_MONITOR_ROT_0;
    *monitor_position = monitor ? monitor->pos : (vec2i){0, 0};
    return monitor != NULL;
}

vec2i gsr_monitor_drm_to_logical(const gsr_monitor *monitor, vec2i value) {
    if(!monitor || monitor->size.x <= 0 || monitor->size.y <= 0)
        return value;
    return (vec2i){
        (int)(value.x * ((double)monitor->logical_size.x / (double)monitor->size.x)),
        (int)(value.y * ((double)monitor->logical_size.y / (double)monitor->size.y))
    };
}

void gsr_dri_cards_get(gsr_dri_cards *self) {
    self->num_cards = 0;
    IDXGIFactory1 *factory = NULL;
    if(SUCCEEDED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void**)&factory)) && factory) {
        IDXGIAdapter1 *adapter = NULL;
        for(UINT i = 0; IDXGIFactory1_EnumAdapters1(factory, i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
            DXGI_ADAPTER_DESC1 desc;
            if(SUCCEEDED(IDXGIAdapter1_GetDesc1(adapter, &desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                if(self->num_cards < GSR_MAX_DRI_CARDS) {
                    snprintf(self->paths[self->num_cards], GSR_DRI_CARD_PATH_MAX_SIZE, "dxgi:%u", i);
                    ++self->num_cards;
                }
            }
            IDXGIAdapter1_Release(adapter);
        }
        IDXGIFactory1_Release(factory);
    }
    if(self->num_cards == 0) {
        self->num_cards = 1;
        snprintf(self->paths[0], GSR_DRI_CARD_PATH_MAX_SIZE, "dxgi:0");
    }
}

bool gsr_get_monitor_card_path(const gsr_window *window, const char *monitor_name, char *card_path) {
    (void)window;
    if(monitor_name && monitor_name[0] != '\0') {
        IDXGIFactory1 *factory = NULL;
        if(SUCCEEDED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void**)&factory)) && factory) {
            IDXGIAdapter1 *adapter = NULL;
            for(UINT i = 0; IDXGIFactory1_EnumAdapters1(factory, i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
                IDXGIOutput *out = NULL;
                for(UINT j = 0; IDXGIAdapter1_EnumOutputs(adapter, j, &out) != DXGI_ERROR_NOT_FOUND; ++j) {
                    DXGI_OUTPUT_DESC odesc;
                    if(SUCCEEDED(IDXGIOutput_GetDesc(out, &odesc))) {
                        char utf8_name[64];
                        WideCharToMultiByte(CP_UTF8, 0, odesc.DeviceName, -1, utf8_name, (int)sizeof(utf8_name), NULL, NULL);
                        if(monitor_names_equal(utf8_name, monitor_name)) {
                            snprintf(card_path, GSR_DRI_CARD_PATH_MAX_SIZE, "dxgi:%u", i);
                            IDXGIOutput_Release(out);
                            IDXGIAdapter1_Release(adapter);
                            IDXGIFactory1_Release(factory);
                            return true;
                        }
                    }
                    IDXGIOutput_Release(out);
                }
                IDXGIAdapter1_Release(adapter);
            }
            IDXGIFactory1_Release(factory);
        }
    }
    snprintf(card_path, GSR_DRI_CARD_PATH_MAX_SIZE, "dxgi:0");
    return true;
}

bool gsr_drm_device_paths_equal(const char *path1, const char *path2) {
    if(!path1 || !path2)
        return false;
    return _stricmp(path1, path2) == 0;
}

bool gsr_card_path_get_pci_bus_id(const char *card_path, char *pci_bus_id) {
    (void)card_path;
    pci_bus_id[0] = '\0';
    return false;
}

bool gsr_card_path_get_render_path(const char *card_path, char *render_path) {
    if(!card_path || card_path[0] == '\0')
        return false;
    snprintf(render_path, 128, "%s", card_path);
    return true;
}

bool gl_get_gpu_info(gsr_egl *egl, gsr_gpu_info *info) {
    const char *gl_vendor = egl && egl->glGetString ? (const char*)egl->glGetString(GL_VENDOR) : NULL;
    const char *gl_renderer = egl && egl->glGetString ? (const char*)egl->glGetString(GL_RENDERER) : NULL;

    info->gpu_version = 0;
    info->is_steam_deck = false;

    if(!gl_vendor) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "failed to get gpu vendor");
        return false;
    }

    if(strstr(gl_vendor, "AMD") || strstr(gl_vendor, "ATI") || (gl_renderer && (strstr(gl_renderer, "AMD") || strstr(gl_renderer, "Radeon"))))
        info->vendor = GSR_GPU_VENDOR_AMD;
    else if(strstr(gl_vendor, "Intel") || (gl_renderer && strstr(gl_renderer, "Intel")))
        info->vendor = GSR_GPU_VENDOR_INTEL;
    else if(strstr(gl_vendor, "NVIDIA") || (gl_renderer && strstr(gl_renderer, "NVIDIA")))
        info->vendor = GSR_GPU_VENDOR_NVIDIA;
    else if(strstr(gl_vendor, "Broadcom"))
        info->vendor = GSR_GPU_VENDOR_BROADCOM;
    else if(strstr(gl_vendor, "Apple"))
        info->vendor = GSR_GPU_VENDOR_APPLE;
    else {
        gsr_log(GSR_LOG_LEVEL_WARNING, "unknown gpu vendor: %s, renderer: %s, continuing", gl_vendor, gl_renderer ? gl_renderer : "Unknown");
        info->vendor = GSR_GPU_VENDOR_UNKNOWN;
    }

    if(gl_renderer) {
        if(info->vendor == GSR_GPU_VENDOR_NVIDIA)
            sscanf(gl_renderer, "%*s %*s %*s %d", &info->gpu_version);
        info->is_steam_deck = strstr(gl_renderer, "vangogh") != NULL;
    }

    return true;
}

int create_directory_recursive(char *path) {
    if(!path || path[0] == '\0')
        return 0;

    char *p = path;
    /* Skip drive prefix like "C:\" or "C:/" */
    if(((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':') {
        p += 2;
        if(*p == '/' || *p == '\\')
            ++p;
    } else if((p[0] == '\\' && p[1] == '\\') || (p[0] == '/' && p[1] == '/')) {
        /* UNC path \\server\share\... */
        p += 2;
        while(*p && *p != '/' && *p != '\\') ++p;
        if(*p) ++p;
        while(*p && *p != '/' && *p != '\\') ++p;
        if(*p) ++p;
    } else if(*p == '/' || *p == '\\') {
        ++p;
    }

    for(;;) {
        char *slash_p = p;
        while(*slash_p && *slash_p != '/' && *slash_p != '\\')
            ++slash_p;

        char prev_char = *slash_p;
        *slash_p = '\0';

        if(path[0] != '\0') {
            int wlen = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
            if(wlen <= 0) {
                *slash_p = prev_char;
                return -1;
            }
            WCHAR *wpath = (WCHAR*)malloc((size_t)wlen * sizeof(WCHAR));
            if(!wpath) {
                *slash_p = prev_char;
                return -1;
            }
            MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, wlen);
            BOOL ok = CreateDirectoryW(wpath, NULL);
            DWORD gle = ok ? ERROR_SUCCESS : GetLastError();
            free(wpath);
            if(!ok && gle != ERROR_ALREADY_EXISTS) {
                *slash_p = prev_char;
                return -1;
            }
        }

        *slash_p = prev_char;
        if(prev_char == '\0')
            break;
        p = slash_p + 1;
        while(*p == '/' || *p == '\\')
            ++p;
        if(*p == '\0')
            break;
    }
    return 0;
}

void setup_dma_buf_attrs(intptr_t *img_attr, uint32_t format, uint32_t width, uint32_t height, const int *fds, const uint32_t *offsets, const uint32_t *pitches, const uint64_t *modifiers, int num_planes, bool use_modifier) {
    (void)img_attr; (void)format; (void)width; (void)height; (void)fds; (void)offsets; (void)pitches; (void)modifiers; (void)num_planes; (void)use_modifier;
}

vec2i scale_keep_aspect_ratio(vec2i from, vec2i to) {
    if(from.x == 0 || from.y == 0)
        return (vec2i){0, 0};

    const double height_to_width_ratio = (double)from.y / (double)from.x;
    from.x = to.x;
    from.y = (int)(from.x * height_to_width_ratio);

    if(from.y > to.y) {
        const double width_height_ratio = (double)from.x / (double)from.y;
        from.y = to.y;
        from.x = (int)(from.y * width_height_ratio);
    }

    if(from.x < 1)
        from.x = 1;
    if(from.y < 1)
        from.y = 1;

    return from;
}

vec2i gsr_capture_get_target_position(vec2i output_size, gsr_capture_metadata *capture_metadata) {
    vec2i target_pos = {0, 0};

    switch(capture_metadata->halign) {
        case GSR_CAPTURE_ALIGN_START:
            break;
        case GSR_CAPTURE_ALIGN_CENTER:
            target_pos.x = capture_metadata->video_size.x / 2 - output_size.x / 2;
            break;
        case GSR_CAPTURE_ALIGN_END:
            target_pos.x = capture_metadata->video_size.x - output_size.x;
            break;
    }

    switch(capture_metadata->valign) {
        case GSR_CAPTURE_ALIGN_START:
            break;
        case GSR_CAPTURE_ALIGN_CENTER:
            target_pos.y = capture_metadata->video_size.y / 2 - output_size.y / 2;
            break;
        case GSR_CAPTURE_ALIGN_END:
            target_pos.y = capture_metadata->video_size.y - output_size.y;
            break;
    }

    target_pos.x += capture_metadata->position.x;
    target_pos.y += capture_metadata->position.y;
    return target_pos;
}

unsigned int gl_create_texture(gsr_egl *egl, int width, int height, int internal_format, unsigned int format, int filter) {
    (void)format;
    unsigned int texture_id = 0;
    egl->glGenTextures(1, &texture_id);
    egl->glBindTexture(GL_TEXTURE_2D, texture_id);
    if(egl->glTexStorage2D)
        egl->glTexStorage2D(GL_TEXTURE_2D, 1, internal_format, width, height);
    else
        egl->glTexImage2D(GL_TEXTURE_2D, 0, internal_format, width, height, 0, format, GL_UNSIGNED_BYTE, NULL);

    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    egl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    egl->glBindTexture(GL_TEXTURE_2D, 0);
    return texture_id;
}

bool get_nvidia_driver_version(int *major, int *minor) {
    *major = 0;
    *minor = 0;
    return false;
}

void gsr_string_split(const char *str, char delimiter, gsr_string_split_callback callback, void *userdata) {
    const size_t str_len = strlen(str);
    size_t index = 0;
    while(index < str_len) {
        const char *end = strchr(str + index, delimiter);
        const size_t end_index = end ? (size_t)(end - str) : str_len;

        if(!callback(str + index, end_index - index, userdata))
            break;

        index = end_index + 1;
    }
}

bool gsr_string_starts_with(const char *str, size_t str_size, const char *substr) {
    const size_t substr_len = strlen(substr);
    return str_size >= substr_len && memcmp(str, substr, substr_len) == 0;
}

bool gsr_string_ends_with(const char *str, const char *substr) {
    const size_t str_len = strlen(str);
    const size_t substr_len = strlen(substr);
    return str_len >= substr_len && _strnicmp(str + str_len - substr_len, substr, substr_len) == 0;
}

static bool string_to_llong(const char *str, size_t size, long long *number) {
    char number_str[64];
    snprintf(number_str, sizeof(number_str), "%.*s", (int)size, str);

    errno = 0;
    char *endptr = NULL;
    *number = strtoll(number_str, &endptr, 0);
    return errno == 0 && endptr != number_str;
}

bool gsr_string_to_int(const char *str, size_t size, int *number) {
    long long value = 0;
    if(!string_to_llong(str, size, &value))
        return false;
    *number = (int)value;
    return true;
}

bool gsr_string_to_int64(const char *str, size_t size, int64_t *number) {
    long long value = 0;
    if(!string_to_llong(str, size, &value))
        return false;
    *number = (int64_t)value;
    return true;
}

bool gsr_array_ensure_capacity(void **array, size_t num_items, size_t *capacity_items, size_t item_size) {
    if(num_items + 1 >= *capacity_items) {
        size_t new_capacity_items = *capacity_items * 2;
        if(new_capacity_items == 0)
            new_capacity_items = 32;

        void *new_data = realloc(*array, new_capacity_items * item_size);
        if(!new_data) {
            gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_array_ensure_capacity: failed to reallocate memory");
            return false;
        }

        *array = new_data;
        *capacity_items = new_capacity_items;
    }
    return true;
}

void gsr_get_date_str(char *str, size_t size) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    strftime(str, size - 1, "%Y-%m-%d_%H-%M-%S", t);
}

void gsr_get_date_only_str(char *str, size_t size) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    strftime(str, size - 1, "%Y-%m-%d", t);
}

void gsr_get_time_only_str(char *str, size_t size) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    strftime(str, size - 1, "%H-%M-%S", t);
}

#endif /* _WIN32 */
