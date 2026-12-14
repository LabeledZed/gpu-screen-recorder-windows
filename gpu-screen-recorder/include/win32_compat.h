#ifndef GSR_WIN32_COMPAT_H
#define GSR_WIN32_COMPAT_H

#ifdef _WIN32

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <limits.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

/* Opaque X11 compatibility placeholders for shared cross-platform headers */
typedef struct _XDisplay Display;
typedef uint64_t Window;
typedef uint64_t XID;
typedef int Bool;
typedef union _XEvent XEvent;

#ifndef DefaultRootWindow
#define DefaultRootWindow(dpy) ((Window)0)
#endif

#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif

#ifndef GL_UNSIGNED_SHORT
#define GL_UNSIGNED_SHORT 0x1403
#endif

#ifndef WGL_ACCESS_READ_ONLY_NV
#define WGL_ACCESS_READ_ONLY_NV         0x00000000
#define WGL_ACCESS_READ_WRITE_NV        0x00000001
#define WGL_ACCESS_WRITE_DISCARD_NV     0x00000002
#endif

/* Forward declarations for Win32/D3D11 handles stored in gsr_egl */
typedef void* GSR_WIN32_HANDLE;
typedef struct ID3D11Device ID3D11Device;
typedef struct ID3D11DeviceContext ID3D11DeviceContext;
typedef struct IDXGIAdapter1 IDXGIAdapter1;

#endif /* _WIN32 */

#endif /* GSR_WIN32_COMPAT_H */
