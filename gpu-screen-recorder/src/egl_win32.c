#ifdef _WIN32

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../include/egl.h"
#include "../include/window/window.h"
#include "../include/utils.h"
#include "../include/log.h"

#define WGL_CONTEXT_MAJOR_VERSION_ARB             0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB             0x2092
#define WGL_CONTEXT_FLAGS_ARB                     0x2094
#define WGL_CONTEXT_DEBUG_BIT_ARB                 0x0001
#define WGL_CONTEXT_PROFILE_MASK_ARB              0x9126
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB          0x00000001
#define WGL_CONTEXT_COMPATIBILITY_PROFILE_BIT_ARB 0x00000002

typedef HGLRC (WINAPI *PFNWGLCREATECONTEXTATTRIBSARBPROC)(HDC hDC, HGLRC hShareContext, const int *attribList);
typedef BOOL  (WINAPI *PFNWGLSWAPINTERVALEXTPROC)(int interval);
typedef const char* (WINAPI *PFNWGLGETEXTENSIONSSTRINGARBPROC)(HDC hdc);

static void* gsr_wgl_get_proc(HMODULE opengl_lib, const char *name) {
    void *p = (void*)wglGetProcAddress(name);
    if(!p || p == (void*)0x1 || p == (void*)0x2 || p == (void*)0x3 || p == (void*)-1)
        p = (void*)GetProcAddress(opengl_lib, name);
    return p;
}

#define LOAD_GL_REQ(field) do { \
    self->field = gsr_wgl_get_proc(opengl_lib, #field); \
    if(!self->field) { \
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_egl_load: failed to load required GL function %s", #field); \
        return false; \
    } \
} while(0)

#define LOAD_GL_OPT(field) do { \
    self->field = gsr_wgl_get_proc(opengl_lib, #field); \
} while(0)

static bool load_gl_functions(gsr_egl *self, HMODULE opengl_lib) {
    LOAD_GL_REQ(glGetError);
    LOAD_GL_REQ(glGetString);
    LOAD_GL_REQ(glFlush);
    LOAD_GL_REQ(glFinish);
    LOAD_GL_REQ(glClear);
    LOAD_GL_REQ(glClearColor);
    LOAD_GL_REQ(glGenTextures);
    LOAD_GL_REQ(glDeleteTextures);
    LOAD_GL_REQ(glActiveTexture);
    LOAD_GL_REQ(glBindTexture);
    LOAD_GL_OPT(glBindImageTexture);
    LOAD_GL_REQ(glTexParameteri);
    LOAD_GL_REQ(glTexParameteriv);
    LOAD_GL_OPT(glTexParameterfv);
    LOAD_GL_REQ(glTexImage2D);
    LOAD_GL_REQ(glTexSubImage2D);
    LOAD_GL_OPT(glTexStorage2D);
    LOAD_GL_REQ(glGetTexImage);
    LOAD_GL_REQ(glGenFramebuffers);
    LOAD_GL_REQ(glBindFramebuffer);
    LOAD_GL_REQ(glDeleteFramebuffers);
    LOAD_GL_OPT(glMemoryBarrier);
    LOAD_GL_REQ(glViewport);
    LOAD_GL_REQ(glFramebufferTexture2D);
    LOAD_GL_REQ(glDrawBuffers);
    LOAD_GL_REQ(glCheckFramebufferStatus);
    LOAD_GL_REQ(glBindBuffer);
    LOAD_GL_REQ(glGenBuffers);
    LOAD_GL_REQ(glBufferData);
    LOAD_GL_REQ(glBufferSubData);
    LOAD_GL_REQ(glDeleteBuffers);
    LOAD_GL_REQ(glGenVertexArrays);
    LOAD_GL_REQ(glBindVertexArray);
    LOAD_GL_REQ(glDeleteVertexArrays);
    LOAD_GL_REQ(glCreateProgram);
    LOAD_GL_REQ(glCreateShader);
    LOAD_GL_REQ(glAttachShader);
    LOAD_GL_REQ(glBindAttribLocation);
    LOAD_GL_REQ(glCompileShader);
    LOAD_GL_REQ(glLinkProgram);
    LOAD_GL_REQ(glShaderSource);
    LOAD_GL_REQ(glUseProgram);
    LOAD_GL_REQ(glGetProgramInfoLog);
    LOAD_GL_REQ(glGetShaderiv);
    LOAD_GL_REQ(glGetShaderInfoLog);
    LOAD_GL_REQ(glDeleteProgram);
    LOAD_GL_REQ(glDeleteShader);
    LOAD_GL_REQ(glGetProgramiv);
    LOAD_GL_REQ(glVertexAttribPointer);
    LOAD_GL_REQ(glEnableVertexAttribArray);
    LOAD_GL_REQ(glDrawArrays);
    LOAD_GL_REQ(glEnable);
    LOAD_GL_REQ(glDisable);
    LOAD_GL_REQ(glBlendFunc);
    LOAD_GL_REQ(glPixelStorei);
    LOAD_GL_REQ(glGetUniformLocation);
    LOAD_GL_REQ(glUniform1f);
    LOAD_GL_REQ(glUniform2f);
    LOAD_GL_REQ(glUniform1i);
    LOAD_GL_REQ(glUniform2i);
    LOAD_GL_REQ(glUniformMatrix2fv);
    LOAD_GL_REQ(glUniformMatrix3fv);
    LOAD_GL_OPT(glDebugMessageCallback);
    LOAD_GL_REQ(glScissor);
    LOAD_GL_OPT(glCreateBuffers);
    LOAD_GL_REQ(glReadPixels);
    LOAD_GL_REQ(glReadBuffer);
    LOAD_GL_OPT(glFenceSync);
    LOAD_GL_OPT(glClientWaitSync);
    LOAD_GL_OPT(glDeleteSync);
    LOAD_GL_OPT(glMapBufferRange);
    LOAD_GL_OPT(glUnmapBuffer);
    LOAD_GL_REQ(glGetIntegerv);
    return true;
}

static gsr_gpu_vendor dxgi_vendor_id_to_gsr(UINT vendor_id) {
    switch(vendor_id) {
        case 0x1002:
        case 0x1022:
            return GSR_GPU_VENDOR_AMD;
        case 0x10DE:
            return GSR_GPU_VENDOR_NVIDIA;
        case 0x8086:
            return GSR_GPU_VENDOR_INTEL;
        default:
            return GSR_GPU_VENDOR_UNKNOWN;
    }
}

static bool init_d3d11_device(gsr_egl *self, const char *card_path) {
    IDXGIFactory1 *factory = NULL;
    HRESULT hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void**)&factory);
    if(FAILED(hr) || !factory) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_egl_load: CreateDXGIFactory1 failed (0x%08lx)", (unsigned long)hr);
        return false;
    }

    bool has_requested_index = false;
    UINT requested_index = 0;
    if(card_path && strncmp(card_path, "dxgi:", 5) == 0 && card_path[5] >= '0' && card_path[5] <= '9') {
        has_requested_index = true;
        requested_index = (UINT)strtoul(card_path + 5, NULL, 10);
    }

    /* Prefer the explicitly requested dxgi:<N> adapter if valid; otherwise first hardware adapter with an output */
    IDXGIAdapter1 *chosen_adapter = NULL;
    UINT chosen_index = 0;
    DXGI_ADAPTER_DESC1 chosen_desc;
    memset(&chosen_desc, 0, sizeof(chosen_desc));

    if(has_requested_index) {
        IDXGIAdapter1 *req_adapter = NULL;
        if(SUCCEEDED(IDXGIFactory1_EnumAdapters1(factory, requested_index, &req_adapter)) && req_adapter) {
            DXGI_ADAPTER_DESC1 desc;
            if(SUCCEEDED(IDXGIAdapter1_GetDesc1(req_adapter, &desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                chosen_adapter = req_adapter;
                chosen_index = requested_index;
                chosen_desc = desc;
            } else {
                IDXGIAdapter1_Release(req_adapter);
            }
        }
    }

    if(!chosen_adapter) {
        IDXGIAdapter1 *adapter = NULL;
        for(UINT i = 0; IDXGIFactory1_EnumAdapters1(factory, i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
            DXGI_ADAPTER_DESC1 desc;
            if(FAILED(IDXGIAdapter1_GetDesc1(adapter, &desc))) {
                IDXGIAdapter1_Release(adapter);
                continue;
            }
            if(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
                IDXGIAdapter1_Release(adapter);
                continue;
            }

            IDXGIOutput *out = NULL;
            const bool has_output = SUCCEEDED(IDXGIAdapter1_EnumOutputs(adapter, 0, &out)) && out != NULL;
            if(out)
                IDXGIOutput_Release(out);

            if(!chosen_adapter || has_output) {
                if(chosen_adapter)
                    IDXGIAdapter1_Release(chosen_adapter);
                chosen_adapter = adapter;
                chosen_index = i;
                chosen_desc = desc;
                if(has_output)
                    break;
            } else {
                IDXGIAdapter1_Release(adapter);
            }
        }
    }
    IDXGIFactory1_Release(factory);

    static const D3D_FEATURE_LEVEL feature_levels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };

    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
    D3D_FEATURE_LEVEL fl;
    hr = D3D11CreateDevice(
        (IDXGIAdapter*)chosen_adapter,
        chosen_adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
        NULL, flags, feature_levels, 4, D3D11_SDK_VERSION,
        &self->d3d11_device, &fl, &self->d3d11_context);
    if(FAILED(hr)) {
        /* Retry without D3D11_CREATE_DEVICE_VIDEO_SUPPORT if driver rejects it */
        flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        hr = D3D11CreateDevice(
            (IDXGIAdapter*)chosen_adapter,
            chosen_adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
            NULL, flags, feature_levels, 4, D3D11_SDK_VERSION,
            &self->d3d11_device, &fl, &self->d3d11_context);
    }

    if(FAILED(hr) || !self->d3d11_device || !self->d3d11_context) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_egl_load: D3D11CreateDevice failed (0x%08lx)", (unsigned long)hr);
        if(chosen_adapter)
            IDXGIAdapter1_Release(chosen_adapter);
        return false;
    }

    /* Enable multithread protection because FFmpeg AMF/NVENC/QSV and capture access D3D11 */
    ID3D10Multithread *mt = NULL;
    if(SUCCEEDED(ID3D11Device_QueryInterface(self->d3d11_device, &IID_ID3D10Multithread, (void**)&mt)) && mt) {
        ID3D10Multithread_SetMultithreadProtected(mt, TRUE);
        ID3D10Multithread_Release(mt);
    }

    self->dxgi_adapter = chosen_adapter;
    self->dxgi_adapter_index = chosen_index;
    snprintf(self->card_path, sizeof(self->card_path), "dxgi:%u", chosen_index);
    snprintf(self->kms_card_path, sizeof(self->kms_card_path), "dxgi:%u", chosen_index);

    const gsr_gpu_vendor dxgi_vendor = dxgi_vendor_id_to_gsr(chosen_desc.VendorId);
    if(dxgi_vendor != GSR_GPU_VENDOR_UNKNOWN)
        self->gpu_info.vendor = dxgi_vendor;

    return true;
}

static void init_wgl_dx_interop(gsr_egl *self, HDC hdc) {
    self->wgl_dx_interop_supported = false;
    if(!self->d3d11_device)
        return;

    PFNWGLGETEXTENSIONSSTRINGARBPROC get_exts = (PFNWGLGETEXTENSIONSSTRINGARBPROC)(void*)wglGetProcAddress("wglGetExtensionsStringARB");
    if(!get_exts)
        return;

    const char *exts = get_exts(hdc);
    if(!exts || !strstr(exts, "WGL_NV_DX_interop2"))
        return;

    self->wglDXOpenDeviceNV = (void*)wglGetProcAddress("wglDXOpenDeviceNV");
    self->wglDXCloseDeviceNV = (void*)wglGetProcAddress("wglDXCloseDeviceNV");
    self->wglDXRegisterObjectNV = (void*)wglGetProcAddress("wglDXRegisterObjectNV");
    self->wglDXUnregisterObjectNV = (void*)wglGetProcAddress("wglDXUnregisterObjectNV");
    self->wglDXLockObjectsNV = (void*)wglGetProcAddress("wglDXLockObjectsNV");
    self->wglDXUnlockObjectsNV = (void*)wglGetProcAddress("wglDXUnlockObjectsNV");

    if(!self->wglDXOpenDeviceNV || !self->wglDXCloseDeviceNV ||
       !self->wglDXRegisterObjectNV || !self->wglDXUnregisterObjectNV ||
       !self->wglDXLockObjectsNV || !self->wglDXUnlockObjectsNV)
        return;

    self->wgl_dx_device = self->wglDXOpenDeviceNV(self->d3d11_device);
    if(self->wgl_dx_device)
        self->wgl_dx_interop_supported = true;
}

bool gsr_egl_load(gsr_egl *self, gsr_window *window, bool is_monitor_capture, bool enable_debug, const char *card_path) {
    (void)is_monitor_capture;
    memset(self, 0, sizeof(*self));
    self->window = window;
    self->context_type = GSR_GL_CONTEXT_TYPE_WGL;

    HWND hwnd = (HWND)gsr_window_get_window(window);
    if(!hwnd) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_egl_load: invalid Win32 window handle");
        return false;
    }

    HDC hdc = GetDC(hwnd);
    if(!hdc) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_egl_load: GetDC failed");
        return false;
    }

    PIXELFORMATDESCRIPTOR pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;

    int pf = ChoosePixelFormat(hdc, &pfd);
    if(pf == 0 || !SetPixelFormat(hdc, pf, &pfd)) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_egl_load: SetPixelFormat failed (%lu)", (unsigned long)GetLastError());
        ReleaseDC(hwnd, hdc);
        return false;
    }

    HGLRC legacy_ctx = wglCreateContext(hdc);
    if(!legacy_ctx || !wglMakeCurrent(hdc, legacy_ctx)) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_egl_load: wglCreateContext/wglMakeCurrent failed");
        if(legacy_ctx)
            wglDeleteContext(legacy_ctx);
        ReleaseDC(hwnd, hdc);
        return false;
    }

    HGLRC final_ctx = legacy_ctx;
    PFNWGLCREATECONTEXTATTRIBSARBPROC wglCreateContextAttribsARB =
        (PFNWGLCREATECONTEXTATTRIBSARBPROC)(void*)wglGetProcAddress("wglCreateContextAttribsARB");
    if(wglCreateContextAttribsARB) {
        const int attribs[] = {
            WGL_CONTEXT_MAJOR_VERSION_ARB, 3,
            WGL_CONTEXT_MINOR_VERSION_ARB, 3,
            WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_COMPATIBILITY_PROFILE_BIT_ARB,
            WGL_CONTEXT_FLAGS_ARB, enable_debug ? WGL_CONTEXT_DEBUG_BIT_ARB : 0,
            0
        };
        HGLRC modern_ctx = wglCreateContextAttribsARB(hdc, NULL, attribs);
        if(modern_ctx) {
            wglMakeCurrent(NULL, NULL);
            wglDeleteContext(legacy_ctx);
            if(!wglMakeCurrent(hdc, modern_ctx)) {
                wglDeleteContext(modern_ctx);
                ReleaseDC(hwnd, hdc);
                return false;
            }
            final_ctx = modern_ctx;
        }
    }

    PFNWGLSWAPINTERVALEXTPROC wglSwapIntervalEXT = (PFNWGLSWAPINTERVALEXTPROC)(void*)wglGetProcAddress("wglSwapIntervalEXT");
    if(wglSwapIntervalEXT)
        wglSwapIntervalEXT(0);

    HMODULE opengl_lib = LoadLibraryA("opengl32.dll");
    if(!opengl_lib) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_egl_load: failed to load opengl32.dll");
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(final_ctx);
        ReleaseDC(hwnd, hdc);
        return false;
    }

    self->gl_library = opengl_lib;
    self->wgl_dc = hdc;
    self->wgl_context = final_ctx;

    if(!load_gl_functions(self, opengl_lib)) {
        gsr_egl_unload(self);
        return false;
    }

    self->glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    self->glPixelStorei(GL_PACK_ALIGNMENT, 1);
    self->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    if(!gl_get_gpu_info(self, &self->gpu_info)) {
        gsr_egl_unload(self);
        return false;
    }

    if(!init_d3d11_device(self, card_path)) {
        gsr_egl_unload(self);
        return false;
    }

    init_wgl_dx_interop(self, hdc);
    return true;
}

void gsr_egl_unload(gsr_egl *self) {
    if(!self)
        return;

    if(self->wgl_dx_device && self->wglDXCloseDeviceNV) {
        self->wglDXCloseDeviceNV(self->wgl_dx_device);
        self->wgl_dx_device = NULL;
    }
    self->wgl_dx_interop_supported = false;

    if(self->d3d11_context) {
        ID3D11DeviceContext_Release(self->d3d11_context);
        self->d3d11_context = NULL;
    }

    if(self->d3d11_device) {
        ID3D11Device_Release(self->d3d11_device);
        self->d3d11_device = NULL;
    }

    if(self->dxgi_adapter) {
        IDXGIAdapter1_Release(self->dxgi_adapter);
        self->dxgi_adapter = NULL;
    }

    if(self->wgl_context) {
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext((HGLRC)self->wgl_context);
        self->wgl_context = NULL;
    }

    if(self->wgl_dc && self->window) {
        HWND hwnd = (HWND)gsr_window_get_window(self->window);
        if(hwnd)
            ReleaseDC(hwnd, (HDC)self->wgl_dc);
        self->wgl_dc = NULL;
    }

    if(self->gl_library) {
        FreeLibrary((HMODULE)self->gl_library);
        self->gl_library = NULL;
    }
}

bool gsr_egl_uses_card(const gsr_egl *self, const char *card_path) {
    if(!self || !card_path)
        return false;
    return _stricmp(self->card_path, card_path) == 0;
}

void gsr_egl_swap_buffers(gsr_egl *self) {
    if(self && self->glFlush)
        self->glFlush();
}

#endif /* _WIN32 */
