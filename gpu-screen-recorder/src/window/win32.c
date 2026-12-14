#ifdef _WIN32

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dxgi1_6.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../include/window/win32.h"
#include "../../include/log.h"

#define GSR_WIN32_MAX_MONITORS 32

typedef struct {
    char name[64];
    char device_name[64]; /* e.g. \\.\DISPLAY1 */
    gsr_monitor monitor;
    bool hdr_valid;
    gsr_monitor_hdr_info hdr_info;
} gsr_win32_monitor_entry;

typedef struct {
    HWND hwnd;
    ATOM class_atom;
    gsr_win32_monitor_entry monitors[GSR_WIN32_MAX_MONITORS];
    int num_monitors;
} gsr_window_win32;

static LRESULT CALLBACK gsr_hidden_wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static gsr_monitor_rotation win32_orientation_to_rotation(DWORD orientation) {
    switch(orientation) {
        case DMDO_90:  return GSR_MONITOR_ROT_90;
        case DMDO_180: return GSR_MONITOR_ROT_180;
        case DMDO_270: return GSR_MONITOR_ROT_270;
        default:       return GSR_MONITOR_ROT_0;
    }
}

static float query_sdr_white_level_nits(const WCHAR *gdi_device_name) {
    UINT32 path_count = 0, mode_count = 0;
    if(GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS)
        return 203.0f;

    DISPLAYCONFIG_PATH_INFO *paths = calloc(path_count, sizeof(DISPLAYCONFIG_PATH_INFO));
    DISPLAYCONFIG_MODE_INFO *modes = calloc(mode_count, sizeof(DISPLAYCONFIG_MODE_INFO));
    float sdr_white_nits = 203.0f;

    if(paths && modes && QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths, &mode_count, modes, NULL) == ERROR_SUCCESS) {
        for(UINT32 i = 0; i < path_count; ++i) {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME src_name;
            memset(&src_name, 0, sizeof(src_name));
            src_name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
            src_name.header.size = sizeof(src_name);
            src_name.header.adapterId = paths[i].sourceInfo.adapterId;
            src_name.header.id = paths[i].sourceInfo.id;

            if(DisplayConfigGetDeviceInfo(&src_name.header) == ERROR_SUCCESS &&
               _wcsicmp(src_name.viewGdiDeviceName, gdi_device_name) == 0)
            {
                DISPLAYCONFIG_SDR_WHITE_LEVEL sdr_white;
                memset(&sdr_white, 0, sizeof(sdr_white));
                sdr_white.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL;
                sdr_white.header.size = sizeof(sdr_white);
                sdr_white.header.adapterId = paths[i].targetInfo.adapterId;
                sdr_white.header.id = paths[i].targetInfo.id;
                if(DisplayConfigGetDeviceInfo(&sdr_white.header) == ERROR_SUCCESS && sdr_white.SDRWhiteLevel > 0) {
                    /* SDRWhiteLevel is in units of 1/1000 of 80 nits (1000 = 80 nits) */
                    sdr_white_nits = ((float)sdr_white.SDRWhiteLevel / 1000.0f) * 80.0f;
                }
                break;
            }
        }
    }

    free(paths);
    free(modes);
    return sdr_white_nits;
}

static const GUID GSR_IID_IDXGIOutput6 = {
    0x068346e8, 0xaaec, 0x4b84, { 0xad, 0xd7, 0x13, 0x7f, 0x51, 0x3f, 0x77, 0xa1 }
};

static void populate_hdr_info_from_dxgi(gsr_window_win32 *win32) {
    IDXGIFactory1 *factory = NULL;
    if(FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void**)&factory)) || !factory)
        return;

    IDXGIAdapter1 *adapter = NULL;
    for(UINT i = 0; IDXGIFactory1_EnumAdapters1(factory, i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        IDXGIOutput *output = NULL;
        for(UINT j = 0; IDXGIAdapter1_EnumOutputs(adapter, j, &output) != DXGI_ERROR_NOT_FOUND; ++j) {
            IDXGIOutput6 *output6 = NULL;
            if(SUCCEEDED(IDXGIOutput_QueryInterface(output, &GSR_IID_IDXGIOutput6, (void**)&output6)) && output6) {
                DXGI_OUTPUT_DESC1 desc1;
                if(SUCCEEDED(IDXGIOutput6_GetDesc1(output6, &desc1))) {
                    char dev_utf8[64];
                    WideCharToMultiByte(CP_UTF8, 0, desc1.DeviceName, -1, dev_utf8, (int)sizeof(dev_utf8), NULL, NULL);
                    for(int m = 0; m < win32->num_monitors; ++m) {
                        if(_stricmp(win32->monitors[m].device_name, dev_utf8) == 0) {
                            if(desc1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) {
                                win32->monitors[m].hdr_valid = true;
                                win32->monitors[m].hdr_info.sdr_white_luminance = query_sdr_white_level_nits(desc1.DeviceName);
                                win32->monitors[m].hdr_info.max_peak_luminance = desc1.MaxLuminance > 0.0f ? desc1.MaxLuminance : 1000.0f;
                                win32->monitors[m].hdr_info.primaries.red_x = desc1.RedPrimary[0];
                                win32->monitors[m].hdr_info.primaries.red_y = desc1.RedPrimary[1];
                                win32->monitors[m].hdr_info.primaries.green_x = desc1.GreenPrimary[0];
                                win32->monitors[m].hdr_info.primaries.green_y = desc1.GreenPrimary[1];
                                win32->monitors[m].hdr_info.primaries.blue_x = desc1.BluePrimary[0];
                                win32->monitors[m].hdr_info.primaries.blue_y = desc1.BluePrimary[1];
                                win32->monitors[m].hdr_info.primaries.white_x = desc1.WhitePoint[0];
                                win32->monitors[m].hdr_info.primaries.white_y = desc1.WhitePoint[1];
                                win32->monitors[m].hdr_info.primaries_valid = true;
                            }
                            break;
                        }
                    }
                }
                IDXGIOutput6_Release(output6);
            }
            IDXGIOutput_Release(output);
        }
        IDXGIAdapter1_Release(adapter);
    }

    IDXGIFactory1_Release(factory);
}

static BOOL CALLBACK enum_monitor_proc(HMONITOR hmon, HDC hdc, LPRECT rect, LPARAM lparam) {
    (void)hdc;
    (void)rect;
    gsr_window_win32 *win32 = (gsr_window_win32*)lparam;
    if(win32->num_monitors >= GSR_WIN32_MAX_MONITORS)
        return FALSE;

    MONITORINFOEXW mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if(!GetMonitorInfoW(hmon, (LPMONITORINFO)&mi))
        return TRUE;

    DEVMODEW dm;
    memset(&dm, 0, sizeof(dm));
    dm.dmSize = sizeof(dm);
    const bool has_dm = EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) != 0;

    gsr_win32_monitor_entry *entry = &win32->monitors[win32->num_monitors];
    memset(entry, 0, sizeof(*entry));

    WideCharToMultiByte(CP_UTF8, 0, mi.szDevice, -1, entry->device_name, (int)sizeof(entry->device_name), NULL, NULL);
    const char *short_name = entry->device_name;
    if(strncmp(short_name, "\\\\.\\", 4) == 0)
        short_name += 4;
    snprintf(entry->name, sizeof(entry->name), "%s", short_name);

    const int logical_x = mi.rcMonitor.left;
    const int logical_y = mi.rcMonitor.top;
    const int logical_w = mi.rcMonitor.right - mi.rcMonitor.left;
    const int logical_h = mi.rcMonitor.bottom - mi.rcMonitor.top;

    const int phys_x = has_dm ? dm.dmPosition.x : logical_x;
    const int phys_y = has_dm ? dm.dmPosition.y : logical_y;
    const int phys_w = has_dm ? (int)dm.dmPelsWidth : logical_w;
    const int phys_h = has_dm ? (int)dm.dmPelsHeight : logical_h;

    entry->monitor.name = entry->name;
    entry->monitor.name_len = (int)strlen(entry->name);
    entry->monitor.pos = (vec2i){ phys_x, phys_y };
    entry->monitor.size = (vec2i){ phys_w, phys_h };
    entry->monitor.logical_pos = (vec2i){ logical_x, logical_y };
    entry->monitor.logical_size = (vec2i){ logical_w, logical_h };
    entry->monitor.connector_id = (uint32_t)(win32->num_monitors + 1);
    entry->monitor.rotation = has_dm ? win32_orientation_to_rotation(dm.dmDisplayOrientation) : GSR_MONITOR_ROT_0;
    entry->monitor.monitor_identifier = (uint32_t)(win32->num_monitors + 1);

    /* Keep primary monitor first so "-w screen" captures the primary display */
    if((mi.dwFlags & MONITORINFOF_PRIMARY) && win32->num_monitors > 0) {
        gsr_win32_monitor_entry primary = *entry;
        memmove(&win32->monitors[1], &win32->monitors[0], (size_t)win32->num_monitors * sizeof(gsr_win32_monitor_entry));
        win32->monitors[0] = primary;
        for(int i = 0; i <= win32->num_monitors; ++i)
            win32->monitors[i].monitor.name = win32->monitors[i].name;
    }

    ++win32->num_monitors;
    return TRUE;
}

void gsr_window_win32_refresh_monitors(gsr_window *self) {
    if(!self || !self->priv)
        return;
    gsr_window_win32 *win32 = self->priv;
    win32->num_monitors = 0;
    EnumDisplayMonitors(NULL, NULL, enum_monitor_proc, (LPARAM)win32);
    for(int i = 0; i < win32->num_monitors; ++i)
        win32->monitors[i].monitor.name = win32->monitors[i].name;
    populate_hdr_info_from_dxgi(win32);
}

static void gsr_window_win32_destroy(gsr_window *self) {
    gsr_window_win32 *win32 = self->priv;
    if(win32) {
        if(win32->hwnd)
            DestroyWindow(win32->hwnd);
        if(win32->class_atom)
            UnregisterClassW((LPCWSTR)(uintptr_t)win32->class_atom, GetModuleHandleW(NULL));
        free(win32);
    }
    free(self);
}

static bool gsr_window_win32_process_event(gsr_window *self) {
    gsr_window_win32 *win32 = self->priv;
    MSG msg;
    if(PeekMessageW(&msg, win32->hwnd, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        return true;
    }
    return false;
}

static gsr_display_server gsr_window_win32_get_display_server(void) {
    return GSR_DISPLAY_SERVER_WIN32;
}

static void* gsr_window_win32_get_display(gsr_window *self) {
    (void)self;
    return NULL;
}

static void* gsr_window_win32_get_window(gsr_window *self) {
    gsr_window_win32 *win32 = self->priv;
    return (void*)win32->hwnd;
}

static void gsr_window_win32_for_each_monitor(const gsr_window *self, active_monitor_callback callback, void *userdata) {
    const gsr_window_win32 *win32 = self->priv;
    for(int i = 0; i < win32->num_monitors; ++i) {
        callback(&win32->monitors[i].monitor, userdata);
    }
}

static bool gsr_window_win32_get_monitor_hdr_info(const gsr_window *self, const char *monitor_name, gsr_monitor_hdr_info *hdr_info) {
    const gsr_window_win32 *win32 = self->priv;
    for(int i = 0; i < win32->num_monitors; ++i) {
        if(monitor_names_equal(win32->monitors[i].name, monitor_name)) {
            if(!win32->monitors[i].hdr_valid)
                return false;
            *hdr_info = win32->monitors[i].hdr_info;
            return true;
        }
    }
    return false;
}

gsr_window* gsr_window_win32_create(void) {
    /* Ensure per-monitor DPI awareness so monitor & window coordinates are true physical pixels */
    typedef BOOL (WINAPI *PFN_SetProcessDpiAwarenessContext)(DPI_AWARENESS_CONTEXT);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if(user32) {
        PFN_SetProcessDpiAwarenessContext set_dpi = (PFN_SetProcessDpiAwarenessContext)(void*)GetProcAddress(user32, "SetProcessDpiAwarenessContext");
        if(set_dpi)
            set_dpi(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        else
            SetProcessDPIAware();
    }

    gsr_window *window = calloc(1, sizeof(gsr_window));
    gsr_window_win32 *win32 = calloc(1, sizeof(gsr_window_win32));
    if(!window || !win32) {
        free(window);
        free(win32);
        return NULL;
    }

    WCHAR class_name[64];
    swprintf(class_name, 64, L"GsrHiddenWindow_%lu", (unsigned long)GetCurrentProcessId());

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = gsr_hidden_wndproc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = class_name;

    win32->class_atom = RegisterClassExW(&wc);
    if(!win32->class_atom) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_window_win32_create: RegisterClassExW failed (%lu)", (unsigned long)GetLastError());
        free(win32);
        free(window);
        return NULL;
    }

    win32->hwnd = CreateWindowExW(
        0, class_name, L"gsr-hidden",
        WS_POPUP, 0, 0, 16, 16,
        NULL, NULL, wc.hInstance, NULL);
    if(!win32->hwnd) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_window_win32_create: CreateWindowExW failed (%lu)", (unsigned long)GetLastError());
        UnregisterClassW((LPCWSTR)(uintptr_t)win32->class_atom, wc.hInstance);
        free(win32);
        free(window);
        return NULL;
    }

    window->destroy = gsr_window_win32_destroy;
    window->process_event = gsr_window_win32_process_event;
    window->get_event_data = NULL;
    window->get_display_server = gsr_window_win32_get_display_server;
    window->get_display = gsr_window_win32_get_display;
    window->get_window = gsr_window_win32_get_window;
    window->for_each_active_monitor_output_cached = gsr_window_win32_for_each_monitor;
    window->get_monitor_hdr_info = gsr_window_win32_get_monitor_hdr_info;
    window->priv = win32;

    gsr_window_win32_refresh_monitors(window);
    return window;
}

#endif /* _WIN32 */
