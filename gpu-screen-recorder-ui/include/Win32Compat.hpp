#pragma once

#ifdef _WIN32

#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>
#include <string>

/* Portable X11-compatible opaque handle typedefs for Windows builds */
#ifndef _GSR_WIN32_X11_TYPEDEFS_
#define _GSR_WIN32_X11_TYPEDEFS_
struct _XDisplay;
typedef struct _XDisplay Display;
typedef uintptr_t Window;
typedef uintptr_t Drawable;
typedef unsigned long Atom;
#ifndef None
#define None 0
#endif
#endif

namespace gsr {
    /* UTF-8 <-> UTF-16 helpers */
    std::wstring win32_utf8_to_wide(const std::string &str);
    std::string win32_wide_to_utf8(const std::wstring &wstr);

    /* Directory containing the running executable (forward-slash normalized, no trailing slash) */
    std::string win32_get_exe_dir();

    /* Resolve a bundled tool name (e.g. "gpu-screen-recorder", "gsr-notify") to its full .exe path next to gsr-ui.exe */
    std::string win32_resolve_tool_path(const char *program);

    /* Check bytes available on a CRT fd backed by a Windows anonymous pipe (PeekNamedPipe). Returns -1 on EOF/error. */
    int win32_pipe_bytes_available(int fd);

    /* Non-blocking check whether a child process (by Windows PID) has exited. Returns true if exited (and fills exit_code). */
    bool win32_process_try_wait(pid_t pid, int *exit_code);

    /* Blocking wait for a child process (by Windows PID) to exit and reap its exit code. */
    bool win32_process_wait(pid_t pid, int *exit_code);

    /* Check if a Windows PID is still running */
    bool win32_process_is_alive(pid_t pid);

    /* Send a JSON-line IPC command to gpu-screen-recorder.exe's AF_UNIX socket.
       data_json may be nullptr (sends no "data" field) or a raw JSON value like "true" / "{\"seconds\":30}". */
    bool win32_gsr_ipc_send(const std::string &socket_path, const char *command_name,
                            const char *data_json = nullptr, std::string *out_data = nullptr,
                            std::string *out_error = nullptr, int timeout_ms = 5000);
}

#endif /* _WIN32 */
