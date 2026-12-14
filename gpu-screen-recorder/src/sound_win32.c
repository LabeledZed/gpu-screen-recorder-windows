#ifdef _WIN32

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <functiondiscoverykeys_devpkey.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <propidl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "../include/sound.h"
#include "../include/app_audio_win32.h"
#include "../include/utils.h"
#include "../include/log.h"

#ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
#define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 0x80000000
#endif
#ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
#define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#endif

/* Windows 10 20348+ / Windows 11 Process Loopback definitions */
#define GSR_VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK L"VAD\\Process_Loopback"

typedef enum {
    GSR_AUDIOCLIENT_ACTIVATION_TYPE_DEFAULT = 0,
    GSR_AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK = 1
} GSR_AUDIOCLIENT_ACTIVATION_TYPE;

typedef enum {
    GSR_PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE = 0,
    GSR_PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE = 1
} GSR_PROCESS_LOOPBACK_MODE;

typedef struct {
    DWORD TargetProcessId;
    GSR_PROCESS_LOOPBACK_MODE ProcessLoopbackMode;
} GSR_AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS;

typedef struct {
    GSR_AUDIOCLIENT_ACTIVATION_TYPE ActivationType;
    union {
        GSR_AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS ProcessLoopbackParams;
    };
} GSR_AUDIOCLIENT_ACTIVATION_PARAMS;

typedef HRESULT (WINAPI *PFN_ActivateAudioInterfaceAsync)(
    LPCWSTR deviceInterfacePath,
    REFIID riid,
    PROPVARIANT *activationParams,
    IActivateAudioInterfaceCompletionHandler *completionHandler,
    IActivateAudioInterfaceAsyncOperation **activationOperation);

static const GUID GSR_KSDATAFORMAT_SUBTYPE_PCM =
    { 0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
static const GUID GSR_KSDATAFORMAT_SUBTYPE_IEEE_FLOAT =
    { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };

typedef struct {
    IActivateAudioInterfaceCompletionHandlerVtbl *lpVtbl;
    LONG ref_count;
    HANDLE event;
    HRESULT activate_hr;
    IAudioClient *audio_client;
} gsr_activation_handler;

static HRESULT STDMETHODCALLTYPE handler_qi(IActivateAudioInterfaceCompletionHandler *This, REFIID riid, void **ppv) {
    if(IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IActivateAudioInterfaceCompletionHandler) || IsEqualIID(riid, &IID_IAgileObject)) {
        *ppv = This;
        IActivateAudioInterfaceCompletionHandler_AddRef(This);
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE handler_addref(IActivateAudioInterfaceCompletionHandler *This) {
    gsr_activation_handler *self = (gsr_activation_handler*)This;
    return (ULONG)InterlockedIncrement(&self->ref_count);
}

static ULONG STDMETHODCALLTYPE handler_release(IActivateAudioInterfaceCompletionHandler *This) {
    gsr_activation_handler *self = (gsr_activation_handler*)This;
    ULONG c = (ULONG)InterlockedDecrement(&self->ref_count);
    if(c == 0) {
        if(self->audio_client)
            IAudioClient_Release(self->audio_client);
        if(self->event)
            CloseHandle(self->event);
        free(self);
    }
    return c;
}

static HRESULT STDMETHODCALLTYPE handler_completed(IActivateAudioInterfaceCompletionHandler *This, IActivateAudioInterfaceAsyncOperation *op) {
    gsr_activation_handler *self = (gsr_activation_handler*)This;
    HRESULT hr_res = E_FAIL;
    IUnknown *unk = NULL;
    if(SUCCEEDED(IActivateAudioInterfaceAsyncOperation_GetActivateResult(op, &hr_res, &unk)) && SUCCEEDED(hr_res) && unk) {
        self->activate_hr = IUnknown_QueryInterface(unk, &IID_IAudioClient, (void**)&self->audio_client);
        IUnknown_Release(unk);
    } else {
        self->activate_hr = hr_res;
    }
    SetEvent(self->event);
    return S_OK;
}

static IActivateAudioInterfaceCompletionHandlerVtbl g_handler_vtbl = {
    handler_qi,
    handler_addref,
    handler_release,
    handler_completed
};

typedef struct {
    bool is_app_audio;
    bool is_default_output;
    bool is_default_input;
    bool is_loopback;
    bool app_inverted;
    bool using_default_loopback_fallback;
    char device_name[256];
    char **app_names;
    size_t num_app_names;
    DWORD active_app_pid;

    unsigned int num_channels;
    unsigned int period_frames;
    unsigned int bytes_per_frame;
    gsr_audio_format audio_format;

    IMMDeviceEnumerator *enumerator;
    IMMDevice *mm_device;
    IAudioClient *audio_client;
    IAudioCaptureClient *capture_client;
    WCHAR active_device_id[256];
    bool com_initialized;

    /* Ring/linear accumulator to deliver exact period_frames chunks */
    uint8_t *ring_buf;
    size_t ring_capacity_frames;
    size_t ring_frames;
    uint8_t *out_chunk;

    double last_recheck_time;
} gsr_wasapi_device;

static void wasapi_ensure_com(bool *com_init) {
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if(SUCCEEDED(hr))
        *com_init = true;
}

static void wide_to_utf8(const WCHAR *wstr, char *out, size_t out_size) {
    if(!wstr || out_size == 0) {
        if(out_size > 0) out[0] = '\0';
        return;
    }
    int n = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out, (int)out_size, NULL, NULL);
    if(n <= 0)
        out[0] = '\0';
}

static void utf8_to_wide(const char *str, WCHAR *out, size_t out_count) {
    if(!str || out_count == 0) {
        if(out_count > 0) out[0] = L'\0';
        return;
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, str, -1, out, (int)out_count);
    if(n <= 0)
        out[0] = L'\0';
}

static void fill_waveformat(WAVEFORMATEXTENSIBLE *wf, unsigned int num_channels, gsr_audio_format fmt) {
    memset(wf, 0, sizeof(*wf));
    wf->Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wf->Format.nChannels = (WORD)num_channels;
    wf->Format.nSamplesPerSec = 48000;
    switch(fmt) {
        case GSR_AUDIO_FORMAT_S16:
            wf->Format.wBitsPerSample = 16;
            wf->SubFormat = GSR_KSDATAFORMAT_SUBTYPE_PCM;
            break;
        case GSR_AUDIO_FORMAT_S32:
            wf->Format.wBitsPerSample = 32;
            wf->SubFormat = GSR_KSDATAFORMAT_SUBTYPE_PCM;
            break;
        case GSR_AUDIO_FORMAT_F32:
            wf->Format.wBitsPerSample = 32;
            wf->SubFormat = GSR_KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
            break;
    }
    wf->Format.nBlockAlign = (WORD)((wf->Format.nChannels * wf->Format.wBitsPerSample) / 8);
    wf->Format.nAvgBytesPerSec = wf->Format.nSamplesPerSec * wf->Format.nBlockAlign;
    wf->Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    wf->Samples.wValidBitsPerSample = wf->Format.wBitsPerSample;
    wf->dwChannelMask = (num_channels == 1) ? SPEAKER_FRONT_CENTER : (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT);
}

static void wasapi_release_stream(gsr_wasapi_device *self) {
    if(self->audio_client)
        IAudioClient_Stop(self->audio_client);
    if(self->capture_client) {
        IAudioCaptureClient_Release(self->capture_client);
        self->capture_client = NULL;
    }
    if(self->audio_client) {
        IAudioClient_Release(self->audio_client);
        self->audio_client = NULL;
    }
    if(self->mm_device) {
        IMMDevice_Release(self->mm_device);
        self->mm_device = NULL;
    }
    self->ring_frames = 0;
}

static bool wasapi_open_mmdevice(gsr_wasapi_device *self, IMMDevice *mm_dev, bool loopback) {
    wasapi_release_stream(self);

    LPWSTR id_str = NULL;
    if(SUCCEEDED(IMMDevice_GetId(mm_dev, &id_str)) && id_str) {
        wcsncpy(self->active_device_id, id_str, 255);
        self->active_device_id[255] = L'\0';
        CoTaskMemFree(id_str);
    }

    IAudioClient *client = NULL;
    HRESULT hr = IMMDevice_Activate(mm_dev, &IID_IAudioClient, CLSCTX_ALL, NULL, (void**)&client);
    if(FAILED(hr) || !client)
        return false;

    WAVEFORMATEXTENSIBLE wf;
    fill_waveformat(&wf, self->num_channels, self->audio_format);

    DWORD stream_flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if(loopback)
        stream_flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;

    /* 100ms buffer duration in 100ns units */
    const REFERENCE_TIME buffer_duration = 1000000;
    hr = IAudioClient_Initialize(client, AUDCLNT_SHAREMODE_SHARED, stream_flags, buffer_duration, 0, &wf.Format, NULL);
    if(FAILED(hr)) {
        IAudioClient_Release(client);
        return false;
    }

    IAudioCaptureClient *cap_client = NULL;
    hr = IAudioClient_GetService(client, &IID_IAudioCaptureClient, (void**)&cap_client);
    if(FAILED(hr) || !cap_client) {
        IAudioClient_Release(client);
        return false;
    }

    hr = IAudioClient_Start(client);
    if(FAILED(hr)) {
        IAudioCaptureClient_Release(cap_client);
        IAudioClient_Release(client);
        return false;
    }

    IMMDevice_AddRef(mm_dev);
    self->mm_device = mm_dev;
    self->audio_client = client;
    self->capture_client = cap_client;
    self->is_loopback = loopback;
    return true;
}

static bool wasapi_open_device_by_name(gsr_wasapi_device *self) {
    if(!self->enumerator) {
        if(FAILED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void**)&self->enumerator)) || !self->enumerator)
            return false;
    }

    IMMDevice *mm_dev = NULL;
    bool loopback = false;

    if(self->is_default_output) {
        loopback = true;
        if(FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(self->enumerator, eRender, eConsole, &mm_dev)))
            return false;
    } else if(self->is_default_input) {
        loopback = false;
        if(FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(self->enumerator, eCapture, eConsole, &mm_dev)))
            return false;
    } else {
        /* Prefix "render:" or "capture:" or raw WASAPI endpoint ID */
        const char *id_utf8 = self->device_name;
        bool explicit_flow = false;
        if(strncmp(id_utf8, "render:", 7) == 0) {
            id_utf8 += 7;
            loopback = true;
            explicit_flow = true;
        } else if(strncmp(id_utf8, "capture:", 8) == 0) {
            id_utf8 += 8;
            loopback = false;
            explicit_flow = true;
        }

        WCHAR wid[256];
        utf8_to_wide(id_utf8, wid, 256);
        if(FAILED(IMMDeviceEnumerator_GetDevice(self->enumerator, wid, &mm_dev)) || !mm_dev)
            return false;

        if(!explicit_flow) {
            IMMEndpoint *ep = NULL;
            if(SUCCEEDED(IMMDevice_QueryInterface(mm_dev, &IID_IMMEndpoint, (void**)&ep)) && ep) {
                EDataFlow flow = eRender;
                if(SUCCEEDED(IMMEndpoint_GetDataFlow(ep, &flow)))
                    loopback = (flow == eRender);
                IMMEndpoint_Release(ep);
            }
        }
    }

    const bool ok = wasapi_open_mmdevice(self, mm_dev, loopback);
    IMMDevice_Release(mm_dev);
    return ok;
}

static void wasapi_check_default_device_change(gsr_wasapi_device *self) {
    if(!self->is_default_output && !self->is_default_input)
        return;
    if(!self->enumerator)
        return;

    IMMDevice *cur = NULL;
    const EDataFlow flow = self->is_default_output ? eRender : eCapture;
    if(FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(self->enumerator, flow, eConsole, &cur)) || !cur)
        return;

    LPWSTR id_str = NULL;
    if(SUCCEEDED(IMMDevice_GetId(cur, &id_str)) && id_str) {
        if(wcscmp(id_str, self->active_device_id) != 0) {
            wasapi_open_mmdevice(self, cur, self->is_default_output);
        }
        CoTaskMemFree(id_str);
    }
    IMMDevice_Release(cur);
}

static bool app_name_matches_exe(const char *exe_utf8, char **app_names, size_t num_app_names) {
    char exe_noext[MAX_PATH];
    snprintf(exe_noext, sizeof(exe_noext), "%s", exe_utf8);
    size_t len = strlen(exe_noext);
    if(len > 4 && _stricmp(exe_noext + len - 4, ".exe") == 0)
        exe_noext[len - 4] = '\0';

    for(size_t i = 0; i < num_app_names; ++i) {
        if(_stricmp(exe_utf8, app_names[i]) == 0 || _stricmp(exe_noext, app_names[i]) == 0)
            return true;
    }
    return false;
}

static DWORD find_pid_by_app_names(char **app_names, size_t num_app_names) {
    /* First prefer the root-most process among matching executables so PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE
       captures multi-process apps (browsers, Electron, games with helper processes), falling back to active audio session PIDs. */
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if(snap == INVALID_HANDLE_VALUE)
        return 0;

    typedef struct { DWORD pid; DWORD ppid; } matching_proc;
    matching_proc matches[256];
    size_t num_matches = 0;

    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if(Process32FirstW(snap, &pe)) {
        do {
            char exe_utf8[MAX_PATH];
            wide_to_utf8(pe.szExeFile, exe_utf8, sizeof(exe_utf8));
            if(app_name_matches_exe(exe_utf8, app_names, num_app_names)) {
                if(num_matches < 256) {
                    matches[num_matches].pid = pe.th32ProcessID;
                    matches[num_matches].ppid = pe.th32ParentProcessID;
                    ++num_matches;
                }
            }
        } while(Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    if(num_matches == 0)
        return 0;

    /* Find a matching process whose parent is NOT also in matches (the root of the app's process tree) */
    for(size_t i = 0; i < num_matches; ++i) {
        bool parent_matches = false;
        for(size_t j = 0; j < num_matches; ++j) {
            if(matches[j].pid == matches[i].ppid) {
                parent_matches = true;
                break;
            }
        }
        if(!parent_matches)
            return matches[i].pid;
    }

    return matches[0].pid;
}

static bool wasapi_open_process_loopback(gsr_wasapi_device *self, DWORD target_pid) {
    wasapi_release_stream(self);
    if(target_pid == 0)
        return false;

    HMODULE mmdevapi = LoadLibraryW(L"mmdevapi.dll");
    if(!mmdevapi)
        return false;

    PFN_ActivateAudioInterfaceAsync activate_fn =
        (PFN_ActivateAudioInterfaceAsync)(void*)GetProcAddress(mmdevapi, "ActivateAudioInterfaceAsync");
    if(!activate_fn) {
        FreeLibrary(mmdevapi);
        return false;
    }

    GSR_AUDIOCLIENT_ACTIVATION_PARAMS params;
    memset(&params, 0, sizeof(params));
    params.ActivationType = GSR_AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.TargetProcessId = target_pid;
    params.ProcessLoopbackParams.ProcessLoopbackMode = self->app_inverted
        ? GSR_PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE
        : GSR_PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;

    PROPVARIANT pv;
    memset(&pv, 0, sizeof(pv));
    pv.vt = VT_BLOB;
    pv.blob.cbSize = sizeof(params);
    pv.blob.pBlobData = (BYTE*)&params;

    gsr_activation_handler *handler = calloc(1, sizeof(gsr_activation_handler));
    if(!handler) {
        FreeLibrary(mmdevapi);
        return false;
    }
    handler->lpVtbl = &g_handler_vtbl;
    handler->ref_count = 1;
    handler->event = CreateEventW(NULL, FALSE, FALSE, NULL);
    handler->activate_hr = E_FAIL;

    IActivateAudioInterfaceAsyncOperation *op = NULL;
    HRESULT hr = activate_fn(GSR_VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, &IID_IAudioClient, &pv,
                             (IActivateAudioInterfaceCompletionHandler*)handler, &op);
    bool ok = false;
    if(SUCCEEDED(hr) && op) {
        if(WaitForSingleObject(handler->event, 2000) == WAIT_OBJECT_0 && SUCCEEDED(handler->activate_hr) && handler->audio_client) {
            WAVEFORMATEXTENSIBLE wf;
            fill_waveformat(&wf, self->num_channels, self->audio_format);
            const DWORD flags = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
            if(SUCCEEDED(IAudioClient_Initialize(handler->audio_client, AUDCLNT_SHAREMODE_SHARED, flags, 1000000, 0, &wf.Format, NULL))) {
                IAudioCaptureClient *cap = NULL;
                if(SUCCEEDED(IAudioClient_GetService(handler->audio_client, &IID_IAudioCaptureClient, (void**)&cap)) && cap) {
                    if(SUCCEEDED(IAudioClient_Start(handler->audio_client))) {
                        IAudioClient_AddRef(handler->audio_client);
                        self->audio_client = handler->audio_client;
                        self->capture_client = cap;
                        self->active_app_pid = target_pid;
                        self->is_loopback = true;
                        ok = true;
                    } else {
                        IAudioCaptureClient_Release(cap);
                    }
                }
            }
        }
        IActivateAudioInterfaceAsyncOperation_Release(op);
    }

    handler_release((IActivateAudioInterfaceCompletionHandler*)handler);
    FreeLibrary(mmdevapi);
    return ok;
}

static gsr_wasapi_device* wasapi_alloc_common(unsigned int num_channels, unsigned int period_frame_size, gsr_audio_format audio_format) {
    gsr_wasapi_device *self = calloc(1, sizeof(gsr_wasapi_device));
    if(!self)
        return NULL;

    wasapi_ensure_com(&self->com_initialized);
    self->num_channels = num_channels;
    self->period_frames = period_frame_size;
    self->audio_format = audio_format;
    self->bytes_per_frame = num_channels * (audio_format == GSR_AUDIO_FORMAT_S16 ? 2 : 4);
    self->ring_capacity_frames = (size_t)period_frame_size * 16;
    self->ring_buf = calloc(self->ring_capacity_frames, self->bytes_per_frame);
    self->out_chunk = calloc(period_frame_size, self->bytes_per_frame);
    if(!self->ring_buf || !self->out_chunk) {
        free(self->ring_buf);
        free(self->out_chunk);
        if(self->com_initialized)
            CoUninitialize();
        free(self);
        return NULL;
    }
    return self;
}

int sound_device_get_by_name(SoundDevice *device, const char *node_name, const char *device_name, const char *description, unsigned int num_channels, unsigned int period_frame_size, gsr_audio_format audio_format) {
    (void)node_name;
    (void)description;
    memset(device, 0, sizeof(*device));

    if(!device_name || device_name[0] == '\0')
        return -1;

    gsr_wasapi_device *self = wasapi_alloc_common(num_channels, period_frame_size, audio_format);
    if(!self)
        return -1;

    snprintf(self->device_name, sizeof(self->device_name), "%s", device_name);
    self->is_default_output = strcmp(device_name, "default_output") == 0;
    self->is_default_input = strcmp(device_name, "default_input") == 0;

    if(!wasapi_open_device_by_name(self)) {
        sound_device_close(&(SoundDevice){ .handle = self, .frames = period_frame_size });
        return -1;
    }

    device->handle = self;
    device->frames = period_frame_size;
    return 0;
}

int sound_device_open_win32_app_audio(SoundDevice *device, const char **app_names, size_t num_app_names, bool inverted, unsigned int num_channels, unsigned int period_frame_size, gsr_audio_format audio_format) {
    memset(device, 0, sizeof(*device));
    gsr_wasapi_device *self = wasapi_alloc_common(num_channels, period_frame_size, audio_format);
    if(!self)
        return -1;

    self->is_app_audio = true;
    self->app_inverted = inverted;
    self->num_app_names = num_app_names;
    self->app_names = calloc(num_app_names, sizeof(char*));
    if(!self->app_names) {
        sound_device_close(&(SoundDevice){ .handle = self, .frames = period_frame_size });
        return -1;
    }
    for(size_t i = 0; i < num_app_names; ++i)
        self->app_names[i] = _strdup(app_names[i]);

    DWORD pid = find_pid_by_app_names(self->app_names, self->num_app_names);
    if(pid != 0) {
        if(!wasapi_open_process_loopback(self, pid) && self->app_inverted) {
            self->is_default_output = true;
            if(wasapi_open_device_by_name(self))
                self->using_default_loopback_fallback = true;
        }
    } else if(self->app_inverted) {
        /* Excluded app is not running: record all desktop audio via default render loopback */
        self->is_default_output = true;
        if(wasapi_open_device_by_name(self))
            self->using_default_loopback_fallback = true;
    }

    device->handle = self;
    device->frames = period_frame_size;
    return 0;
}

void sound_device_close(SoundDevice *device) {
    if(!device || !device->handle)
        return;

    gsr_wasapi_device *self = device->handle;
    wasapi_release_stream(self);
    if(self->enumerator) {
        IMMDeviceEnumerator_Release(self->enumerator);
        self->enumerator = NULL;
    }
    if(self->app_names) {
        for(size_t i = 0; i < self->num_app_names; ++i)
            free(self->app_names[i]);
        free(self->app_names);
    }
    free(self->ring_buf);
    free(self->out_chunk);
    if(self->com_initialized)
        CoUninitialize();
    free(self);
    device->handle = NULL;
    device->frames = 0;
}

void sound_device_flush(SoundDevice *device) {
    if(!device || !device->handle)
        return;

    gsr_wasapi_device *self = device->handle;
    self->ring_frames = 0;
    if(!self->capture_client)
        return;

    UINT32 packet_len = 0;
    while(SUCCEEDED(IAudioCaptureClient_GetNextPacketSize(self->capture_client, &packet_len)) && packet_len > 0) {
        BYTE *data = NULL;
        UINT32 num_frames = 0;
        DWORD flags = 0;
        if(FAILED(IAudioCaptureClient_GetBuffer(self->capture_client, &data, &num_frames, &flags, NULL, NULL)))
            break;
        IAudioCaptureClient_ReleaseBuffer(self->capture_client, num_frames);
    }
}

int sound_device_read_next_chunk(SoundDevice *device, void **buffer, double timeout_sec, double *latency_seconds) {
    if(latency_seconds)
        *latency_seconds = 0.0;
    if(!device || !device->handle)
        return -1;

    gsr_wasapi_device *self = device->handle;
    const double start_time = clock_get_monotonic_seconds();

    /* Periodically check default device changes or newly launched target app */
    if(start_time - self->last_recheck_time >= 1.0) {
        self->last_recheck_time = start_time;
        if(self->is_app_audio) {
            if(self->app_inverted) {
                if(self->using_default_loopback_fallback) {
                    DWORD pid = find_pid_by_app_names(self->app_names, self->num_app_names);
                    if(pid != 0) {
                        if(wasapi_open_process_loopback(self, pid)) {
                            self->using_default_loopback_fallback = false;
                            self->is_default_output = false;
                        }
                    } else if(!self->capture_client) {
                        self->is_default_output = true;
                        wasapi_open_device_by_name(self);
                    } else {
                        wasapi_check_default_device_change(self);
                    }
                } else {
                    bool alive = false;
                    if(self->active_app_pid != 0) {
                        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, self->active_app_pid);
                        if(h) {
                            DWORD code = 0;
                            alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
                            CloseHandle(h);
                        }
                    }
                    if(!alive || !self->capture_client) {
                        self->active_app_pid = 0;
                        DWORD pid = find_pid_by_app_names(self->app_names, self->num_app_names);
                        if(pid != 0 && wasapi_open_process_loopback(self, pid)) {
                            self->using_default_loopback_fallback = false;
                        } else {
                            self->is_default_output = true;
                            if(wasapi_open_device_by_name(self))
                                self->using_default_loopback_fallback = true;
                            else if(self->capture_client)
                                wasapi_release_stream(self);
                        }
                    }
                }
            } else {
                bool alive = false;
                if(self->active_app_pid != 0) {
                    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, self->active_app_pid);
                    if(h) {
                        DWORD code = 0;
                        alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
                        CloseHandle(h);
                    }
                }
                if(!alive || !self->capture_client) {
                    self->active_app_pid = 0;
                    DWORD pid = find_pid_by_app_names(self->app_names, self->num_app_names);
                    if(pid != 0)
                        wasapi_open_process_loopback(self, pid);
                    else if(self->capture_client)
                        wasapi_release_stream(self);
                }
            }
        } else {
            wasapi_check_default_device_change(self);
        }
    }

    if(!self->capture_client) {
        Sleep(5);
        return -1;
    }

    for(;;) {
        UINT32 packet_len = 0;
        HRESULT hr = IAudioCaptureClient_GetNextPacketSize(self->capture_client, &packet_len);
        if(hr == AUDCLNT_E_DEVICE_INVALIDATED) {
            if(!self->is_app_audio || self->using_default_loopback_fallback)
                wasapi_open_device_by_name(self);
            else
                wasapi_release_stream(self);
            return -1;
        }

        while(SUCCEEDED(hr) && packet_len > 0) {
            BYTE *data = NULL;
            UINT32 num_frames = 0;
            DWORD flags = 0;
            hr = IAudioCaptureClient_GetBuffer(self->capture_client, &data, &num_frames, &flags, NULL, NULL);
            if(FAILED(hr))
                break;

            if(num_frames > 0) {
                if(self->ring_frames + num_frames > self->ring_capacity_frames) {
                    const size_t drop = (self->ring_frames + num_frames) - self->ring_capacity_frames;
                    if(drop >= self->ring_frames) {
                        self->ring_frames = 0;
                    } else {
                        memmove(self->ring_buf, self->ring_buf + drop * self->bytes_per_frame, (self->ring_frames - drop) * self->bytes_per_frame);
                        self->ring_frames -= drop;
                    }
                }
                const size_t to_copy = num_frames <= self->ring_capacity_frames - self->ring_frames ? num_frames : self->ring_capacity_frames - self->ring_frames;
                uint8_t *dst = self->ring_buf + self->ring_frames * self->bytes_per_frame;
                if((flags & AUDCLNT_BUFFERFLAGS_SILENT) || !data)
                    memset(dst, 0, to_copy * self->bytes_per_frame);
                else
                    memcpy(dst, data, to_copy * self->bytes_per_frame);
                self->ring_frames += to_copy;
            }

            IAudioCaptureClient_ReleaseBuffer(self->capture_client, num_frames);
            if(self->ring_frames >= self->period_frames)
                break;
            hr = IAudioCaptureClient_GetNextPacketSize(self->capture_client, &packet_len);
        }

        if(self->ring_frames >= self->period_frames) {
            const size_t chunk_bytes = (size_t)self->period_frames * self->bytes_per_frame;
            memcpy(self->out_chunk, self->ring_buf, chunk_bytes);
            self->ring_frames -= self->period_frames;
            if(self->ring_frames > 0)
                memmove(self->ring_buf, self->ring_buf + chunk_bytes, self->ring_frames * self->bytes_per_frame);

            *buffer = self->out_chunk;
            if(latency_seconds)
                *latency_seconds = (double)self->ring_frames / 48000.0;
            return (int)self->period_frames;
        }

        if(clock_get_monotonic_seconds() - start_time >= timeout_sec)
            return -1;

        Sleep(2);
    }
}

static void add_audio_device(gsr_audio_devices *audio_devices, const char *name, const char *desc) {
    if(!gsr_array_ensure_capacity((void**)&audio_devices->items, audio_devices->num_items, &audio_devices->capacity_items, sizeof(gsr_audio_device)))
        return;
    gsr_audio_device *item = &audio_devices->items[audio_devices->num_items];
    snprintf(item->name, sizeof(item->name), "%s", name);
    snprintf(item->description, sizeof(item->description), "%s", desc);
    ++audio_devices->num_items;
}

static void enumerate_flow_devices(IMMDeviceEnumerator *enumerator, EDataFlow flow, const char *prefix, gsr_audio_devices *audio_devices) {
    IMMDeviceCollection *coll = NULL;
    if(FAILED(IMMDeviceEnumerator_EnumAudioEndpoints(enumerator, flow, DEVICE_STATE_ACTIVE, &coll)) || !coll)
        return;

    UINT count = 0;
    IMMDeviceCollection_GetCount(coll, &count);
    for(UINT i = 0; i < count; ++i) {
        IMMDevice *dev = NULL;
        if(FAILED(IMMDeviceCollection_Item(coll, i, &dev)) || !dev)
            continue;

        LPWSTR wid = NULL;
        char id_utf8[220] = {0};
        if(SUCCEEDED(IMMDevice_GetId(dev, &wid)) && wid) {
            wide_to_utf8(wid, id_utf8, sizeof(id_utf8));
            CoTaskMemFree(wid);
        }

        char desc_utf8[256] = {0};
        IPropertyStore *props = NULL;
        if(SUCCEEDED(IMMDevice_OpenPropertyStore(dev, STGM_READ, &props)) && props) {
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if(SUCCEEDED(IPropertyStore_GetValue(props, &PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) {
                wide_to_utf8(pv.pwszVal, desc_utf8, sizeof(desc_utf8));
            }
            PropVariantClear(&pv);
            IPropertyStore_Release(props);
        }

        if(id_utf8[0] != '\0') {
            char full_name[256];
            snprintf(full_name, sizeof(full_name), "%s:%s", prefix, id_utf8);
            add_audio_device(audio_devices, full_name, desc_utf8[0] ? desc_utf8 : full_name);
        }

        IMMDevice_Release(dev);
    }

    IMMDeviceCollection_Release(coll);
}

void get_pulseaudio_inputs(gsr_audio_devices *audio_devices) {
    memset(audio_devices, 0, sizeof(*audio_devices));

    bool com_init = false;
    wasapi_ensure_com(&com_init);

    IMMDeviceEnumerator *enumerator = NULL;
    if(SUCCEEDED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void**)&enumerator)) && enumerator) {
        IMMDevice *def = NULL;
        if(SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(enumerator, eRender, eConsole, &def)) && def) {
            LPWSTR wid = NULL;
            if(SUCCEEDED(IMMDevice_GetId(def, &wid)) && wid) {
                char tmp[220];
                wide_to_utf8(wid, tmp, sizeof(tmp));
                snprintf(audio_devices->default_output, sizeof(audio_devices->default_output), "render:%s", tmp);
                CoTaskMemFree(wid);
            }
            IMMDevice_Release(def);
        }

        def = NULL;
        if(SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(enumerator, eCapture, eConsole, &def)) && def) {
            LPWSTR wid = NULL;
            if(SUCCEEDED(IMMDevice_GetId(def, &wid)) && wid) {
                char tmp[220];
                wide_to_utf8(wid, tmp, sizeof(tmp));
                snprintf(audio_devices->default_input, sizeof(audio_devices->default_input), "capture:%s", tmp);
                CoTaskMemFree(wid);
            }
            IMMDevice_Release(def);
        }

        enumerate_flow_devices(enumerator, eRender, "render", audio_devices);
        enumerate_flow_devices(enumerator, eCapture, "capture", audio_devices);
        IMMDeviceEnumerator_Release(enumerator);
    }

    if(com_init)
        CoUninitialize();
}

void gsr_audio_devices_deinit(gsr_audio_devices *self) {
    if(self->items) {
        free(self->items);
        self->items = NULL;
    }
    self->num_items = 0;
    self->capacity_items = 0;
}

bool pulseaudio_server_is_pipewire(void) {
    return gsr_win32_app_audio_is_supported();
}

bool gsr_win32_app_audio_is_supported(void) {
    HMODULE mmdevapi = LoadLibraryW(L"mmdevapi.dll");
    if(!mmdevapi)
        return false;
    bool ok = GetProcAddress(mmdevapi, "ActivateAudioInterfaceAsync") != NULL;
    FreeLibrary(mmdevapi);
    return ok;
}

void gsr_win32_app_audio_for_each_app(gsr_win32_app_audio_callback callback, void *userdata) {
    if(!callback)
        return;

    bool com_init = false;
    wasapi_ensure_com(&com_init);

    IMMDeviceEnumerator *enumerator = NULL;
    if(SUCCEEDED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void**)&enumerator)) && enumerator) {
        IMMDevice *def_out = NULL;
        if(SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(enumerator, eRender, eConsole, &def_out)) && def_out) {
            IAudioSessionManager2 *mgr = NULL;
            if(SUCCEEDED(IMMDevice_Activate(def_out, &IID_IAudioSessionManager2, CLSCTX_ALL, NULL, (void**)&mgr)) && mgr) {
                IAudioSessionEnumerator *senum = NULL;
                if(SUCCEEDED(IAudioSessionManager2_GetSessionEnumerator(mgr, &senum)) && senum) {
                    int count = 0;
                    IAudioSessionEnumerator_GetCount(senum, &count);

                    char seen[64][128];
                    int num_seen = 0;

                    for(int i = 0; i < count; ++i) {
                        IAudioSessionControl *ctrl = NULL;
                        if(FAILED(IAudioSessionEnumerator_GetSession(senum, i, &ctrl)) || !ctrl)
                            continue;
                        IAudioSessionControl2 *ctrl2 = NULL;
                        AudioSessionState state = AudioSessionStateInactive;
                        IAudioSessionControl_GetState(ctrl, &state);
                        if(state != AudioSessionStateExpired && SUCCEEDED(IAudioSessionControl_QueryInterface(ctrl, &IID_IAudioSessionControl2, (void**)&ctrl2)) && ctrl2) {
                            DWORD pid = 0;
                            if(SUCCEEDED(IAudioSessionControl2_GetProcessId(ctrl2, &pid)) && pid != 0 && pid != GetCurrentProcessId()) {
                                HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                                if(h) {
                                    WCHAR path[MAX_PATH];
                                    DWORD plen = MAX_PATH;
                                    if(QueryFullProcessImageNameW(h, 0, path, &plen)) {
                                        const WCHAR *base = wcsrchr(path, L'\\');
                                        base = base ? base + 1 : path;
                                        char name[128];
                                        wide_to_utf8(base, name, sizeof(name));
                                        size_t nlen = strlen(name);
                                        if(nlen > 4 && _stricmp(name + nlen - 4, ".exe") == 0)
                                            name[nlen - 4] = '\0';

                                        bool dup = false;
                                        for(int s = 0; s < num_seen; ++s) {
                                            if(_stricmp(seen[s], name) == 0) { dup = true; break; }
                                        }
                                        if(!dup && name[0] != '\0') {
                                            if(num_seen < 64)
                                                snprintf(seen[num_seen++], 128, "%s", name);
                                            if(!callback(name, userdata)) {
                                                CloseHandle(h);
                                                IAudioSessionControl2_Release(ctrl2);
                                                IAudioSessionControl_Release(ctrl);
                                                break;
                                            }
                                        }
                                    }
                                    CloseHandle(h);
                                }
                            }
                            IAudioSessionControl2_Release(ctrl2);
                        }
                        IAudioSessionControl_Release(ctrl);
                    }
                    IAudioSessionEnumerator_Release(senum);
                }
                IAudioSessionManager2_Release(mgr);
            }
            IMMDevice_Release(def_out);
        }
        IMMDeviceEnumerator_Release(enumerator);
    }

    if(com_init)
        CoUninitialize();
}

#endif /* _WIN32 */
