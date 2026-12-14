#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <afunix.h>
#include <windows.h>
#include <tlhelp32.h>
#include <io.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include <unordered_map>

#include "../include/Process.hpp"
#include "../include/Win32Compat.hpp"

namespace gsr {

static std::mutex g_child_handles_mutex;
static std::unordered_map<pid_t, HANDLE> g_child_handles;

static void register_child_handle(pid_t pid, HANDLE h) {
    if(pid <= 0 || !h) return;
    std::lock_guard<std::mutex> lock(g_child_handles_mutex);
    auto it = g_child_handles.find(pid);
    if(it != g_child_handles.end()) {
        CloseHandle(it->second);
        it->second = h;
    } else {
        g_child_handles.emplace(pid, h);
    }
}

/* Returns a duplicated handle owned by caller (must CloseHandle), or nullptr if not tracked */
static HANDLE dup_child_handle(pid_t pid) {
    std::lock_guard<std::mutex> lock(g_child_handles_mutex);
    auto it = g_child_handles.find(pid);
    if(it == g_child_handles.end() || !it->second)
        return nullptr;
    HANDLE dup = nullptr;
    if(!DuplicateHandle(GetCurrentProcess(), it->second, GetCurrentProcess(), &dup, 0, FALSE, DUPLICATE_SAME_ACCESS))
        return nullptr;
    return dup;
}

/* Removes and closes the tracked handle for pid (if still present) */
static void release_child_handle(pid_t pid) {
    std::lock_guard<std::mutex> lock(g_child_handles_mutex);
    auto it = g_child_handles.find(pid);
    if(it != g_child_handles.end()) {
        if(it->second) CloseHandle(it->second);
        g_child_handles.erase(it);
    }
}

static void ensure_wsa() {
    static bool wsa_inited = false;
    if(!wsa_inited) {
        WSADATA wd;
        WSAStartup(MAKEWORD(2, 2), &wd);
        wsa_inited = true;
    }
}

std::wstring win32_utf8_to_wide(const std::string &str) {
    if(str.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, str.data(), (int)str.size(), nullptr, 0);
    if(len <= 0) return L"";
    std::wstring out((size_t)len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.data(), (int)str.size(), &out[0], len);
    return out;
}

std::string win32_wide_to_utf8(const std::wstring &wstr) {
    if(wstr.empty()) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, wstr.data(), (int)wstr.size(), nullptr, 0, nullptr, nullptr);
    if(len <= 0) return "";
    std::string out((size_t)len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr.data(), (int)wstr.size(), &out[0], len, nullptr, nullptr);
    return out;
}

std::string win32_get_exe_dir() {
    static std::string cached;
    if(!cached.empty()) return cached;
    WCHAR buf[MAX_PATH * 4];
    DWORD len = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    if(len == 0) return ".";
    std::string utf8 = win32_wide_to_utf8(std::wstring(buf, len));
    for(char &c : utf8) if(c == '\\') c = '/';
    size_t slash = utf8.rfind('/');
    if(slash != std::string::npos)
        utf8.resize(slash);
    cached = utf8;
    return cached;
}

std::string win32_resolve_tool_path(const char *program) {
    if(!program || !program[0]) return "";
    std::string p(program);
    /* If already an absolute or relative path with directory, check directly */
    if(p.find('/') != std::string::npos || p.find('\\') != std::string::npos || (p.size() > 1 && p[1] == ':')) {
        std::wstring wp = win32_utf8_to_wide(p);
        if(GetFileAttributesW(wp.c_str()) != INVALID_FILE_ATTRIBUTES)
            return p;
        if(p.size() < 4 || _stricmp(p.c_str() + p.size() - 4, ".exe") != 0) {
            std::string p_exe = p + ".exe";
            if(GetFileAttributesW(win32_utf8_to_wide(p_exe).c_str()) != INVALID_FILE_ATTRIBUTES)
                return p_exe;
        }
        return p;
    }

    /* Check next to our own executable first */
    std::string exe_dir = win32_get_exe_dir();
    std::string candidate = exe_dir + "/" + p;
    if(p.size() < 4 || _stricmp(p.c_str() + p.size() - 4, ".exe") != 0)
        candidate += ".exe";
    if(GetFileAttributesW(win32_utf8_to_wide(candidate).c_str()) != INVALID_FILE_ATTRIBUTES)
        return candidate;

    return p;
}

/* Windows CreateProcess command-line escaping per Microsoft CRT rules */
static std::wstring quote_arg(const std::wstring &arg) {
    if(arg.empty())
        return L"\"\"";
    bool need_quotes = false;
    for(wchar_t c : arg) {
        if(c == L' ' || c == L'\t' || c == L'\n' || c == L'\v' || c == L'"') {
            need_quotes = true;
            break;
        }
    }
    if(!need_quotes)
        return arg;

    std::wstring out;
    out.push_back(L'"');
    for(auto it = arg.begin(); ; ++it) {
        size_t backslashes = 0;
        while(it != arg.end() && *it == L'\\') {
            ++it;
            ++backslashes;
        }
        if(it == arg.end()) {
            out.append(backslashes * 2, L'\\');
            break;
        } else if(*it == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(*it);
        }
    }
    out.push_back(L'"');
    return out;
}

static bool is_cmd_exe_arg(const char *arg0) {
    if(!arg0) return false;
    const char *base = arg0;
    for(const char *p = arg0; *p; ++p) {
        if(*p == '\\' || *p == '/')
            base = p + 1;
    }
    return _stricmp(base, "cmd.exe") == 0 || _stricmp(base, "cmd") == 0;
}

static std::wstring build_cmdline(const char **args, std::wstring *out_app_path) {
    std::string resolved = win32_resolve_tool_path(args[0]);
    std::wstring app_w = win32_utf8_to_wide(resolved);
    if(out_app_path)
        *out_app_path = app_w;

    /* cmd.exe /C does not unescape CRT-style \"; pass the command wrapped in a single outer pair of quotes */
    if(is_cmd_exe_arg(args[0]) && args[1] && (_stricmp(args[1], "/C") == 0 || _stricmp(args[1], "/K") == 0) && args[2] && !args[3]) {
        std::wstring cmd = quote_arg(app_w);
        cmd.push_back(L' ');
        cmd += win32_utf8_to_wide(args[1]);
        cmd += L" \"";
        cmd += win32_utf8_to_wide(args[2]);
        cmd.push_back(L'"');
        return cmd;
    }

    std::wstring cmd = quote_arg(app_w);
    for(size_t i = 1; args[i] != nullptr; ++i) {
        cmd.push_back(L' ');
        cmd += quote_arg(win32_utf8_to_wide(args[i]));
    }
    return cmd;
}

static bool spawn_win32(const char **args, HANDLE stdout_write, HANDLE stderr_write, bool detach, PROCESS_INFORMATION *out_pi, bool debug) {
    if(!args || !args[0])
        return false;

    std::wstring app_path;
    std::wstring cmdline = build_cmdline(args, &app_path);
    std::vector<wchar_t> cmd_mut(cmdline.begin(), cmdline.end());
    cmd_mut.push_back(L'\0');

    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    BOOL inherit = FALSE;
    if(stdout_write || stderr_write) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = stdout_write ? stdout_write : GetStdHandle(STD_OUTPUT_HANDLE);
        si.hStdError = stderr_write ? stderr_write : GetStdHandle(STD_ERROR_HANDLE);
        inherit = TRUE;
    }

    DWORD flags = detach ? (DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP) : CREATE_NO_WINDOW;

    memset(out_pi, 0, sizeof(*out_pi));
    BOOL ok = CreateProcessW(
        nullptr,
        cmd_mut.data(),
        nullptr, nullptr,
        inherit,
        flags,
        nullptr, nullptr,
        &si, out_pi);

    if(!ok) {
        if(debug)
            fprintf(stderr, "Error: CreateProcessW failed for '%s' (err=%lu)\n", args[0], (unsigned long)GetLastError());
        return false;
    }
    return true;
}

bool exec_program_daemonized(const char **args, bool debug) {
    PROCESS_INFORMATION pi;
    if(!spawn_win32(args, nullptr, nullptr, true, &pi, debug))
        return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool exec_program_on_host_daemonized(const char **args, bool debug) {
    return exec_program_daemonized(args, debug);
}

pid_t exec_program(const char **args, int *read_fd, bool debug) {
    HANDLE pipe_r = nullptr, pipe_w = nullptr;
    if(read_fd) {
        SECURITY_ATTRIBUTES sa;
        memset(&sa, 0, sizeof(sa));
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        if(!CreatePipe(&pipe_r, &pipe_w, &sa, 0)) {
            if(debug) fprintf(stderr, "Error: CreatePipe failed\n");
            return -1;
        }
        SetHandleInformation(pipe_r, HANDLE_FLAG_INHERIT, 0);
    }

    PROCESS_INFORMATION pi;
    bool ok = spawn_win32(args, pipe_w, nullptr, false, &pi, debug);
    if(pipe_w)
        CloseHandle(pipe_w);

    if(!ok) {
        if(pipe_r) CloseHandle(pipe_r);
        return -1;
    }

    pid_t pid = (pid_t)pi.dwProcessId;
    CloseHandle(pi.hThread);
    /* Keep process handle open until reaped so fast-exiting children never lose their exit code or suffer PID reuse */
    register_child_handle(pid, pi.hProcess);

    if(read_fd) {
        int fd = _open_osfhandle((intptr_t)pipe_r, _O_RDONLY | _O_BINARY);
        if(fd == -1) {
            CloseHandle(pipe_r);
            return -1;
        }
        *read_fd = fd;
    }
    return pid;
}

pid_t exec_program_with_inherited_fd(const char **args, int inherited_fd, bool debug) {
    (void)inherited_fd;
    return exec_program(args, nullptr, debug);
}

int exec_program_get_stdout(const char **args, std::string &result, bool debug) {
    result.clear();
    HANDLE pipe_r = nullptr, pipe_w = nullptr;
    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    if(!CreatePipe(&pipe_r, &pipe_w, &sa, 0))
        return -1;
    SetHandleInformation(pipe_r, HANDLE_FLAG_INHERIT, 0);

    PROCESS_INFORMATION pi;
    bool ok = spawn_win32(args, pipe_w, nullptr, false, &pi, debug);
    CloseHandle(pipe_w);
    if(!ok) {
        CloseHandle(pipe_r);
        return -1;
    }
    CloseHandle(pi.hThread);

    char buf[4096];
    DWORD bytes_read = 0;
    while(ReadFile(pipe_r, buf, sizeof(buf), &bytes_read, nullptr) && bytes_read > 0) {
        for(DWORD i = 0; i < bytes_read; ++i) {
            if(buf[i] != '\r')
                result.push_back(buf[i]);
        }
    }
    CloseHandle(pipe_r);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);
    return (int)exit_code;
}

int exec_program_on_host_get_stdout(const char **args, std::string &result, bool debug) {
    return exec_program_get_stdout(args, result, debug);
}

pid_t pidof(const char *process_name, pid_t ignore_pid) {
    if(!process_name || !process_name[0])
        return -1;

    std::string target(process_name);
    if(target.size() < 4 || _stricmp(target.c_str() + target.size() - 4, ".exe") != 0)
        target += ".exe";
    std::wstring wtarget = win32_utf8_to_wide(target);

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if(snap == INVALID_HANDLE_VALUE)
        return -1;

    PROCESSENTRY32W pe;
    memset(&pe, 0, sizeof(pe));
    pe.dwSize = sizeof(pe);
    pid_t found = -1;
    if(Process32FirstW(snap, &pe)) {
        do {
            if((pid_t)pe.th32ProcessID == ignore_pid)
                continue;
            if(_wcsicmp(pe.szExeFile, wtarget.c_str()) == 0) {
                found = (pid_t)pe.th32ProcessID;
                break;
            }
        } while(Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

bool wait_for_process_exit(pid_t pid, int timeout_ms) {
    if(pid <= 0) return true;
    HANDLE h = dup_child_handle(pid);
    if(!h)
        h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
    if(!h) return true;
    DWORD wr = WaitForSingleObject(h, timeout_ms < 0 ? INFINITE : (DWORD)timeout_ms);
    CloseHandle(h);
    if(wr == WAIT_OBJECT_0) {
        release_child_handle(pid);
        return true;
    }
    return false;
}

void kill_process_after_timeout(pid_t pid, int timeout_ms) {
    if(pid <= 0) return;
    if(wait_for_process_exit(pid, timeout_ms))
        return;
    HANDLE h = dup_child_handle(pid);
    if(!h)
        h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, (DWORD)pid);
    if(h) {
        TerminateProcess(h, 1);
        WaitForSingleObject(h, 2000);
        CloseHandle(h);
    }
    release_child_handle(pid);
}

int win32_pipe_bytes_available(int fd) {
    if(fd < 0) return -1;
    HANDLE h = (HANDLE)_get_osfhandle(fd);
    if(!h || h == INVALID_HANDLE_VALUE) return -1;
    DWORD avail = 0;
    if(!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) {
        DWORD err = GetLastError();
        if(err == ERROR_BROKEN_PIPE || err == ERROR_PIPE_NOT_CONNECTED)
            return -1;
        return 0;
    }
    return (int)avail;
}

bool win32_process_try_wait(pid_t pid, int *exit_code) {
    if(pid <= 0) {
        if(exit_code) *exit_code = -1;
        return true;
    }
    HANDLE h = dup_child_handle(pid);
    if(!h)
        h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
    if(!h) {
        /* Handle already closed/gone: do NOT falsely report success (0) */
        if(exit_code) *exit_code = -1;
        return true;
    }
    DWORD wr = WaitForSingleObject(h, 0);
    if(wr == WAIT_OBJECT_0) {
        DWORD ec = 1;
        GetExitCodeProcess(h, &ec);
        if(exit_code) *exit_code = (int)ec;
        CloseHandle(h);
        release_child_handle(pid);
        return true;
    }
    CloseHandle(h);
    return false;
}

bool win32_process_wait(pid_t pid, int *exit_code) {
    if(pid <= 0) {
        if(exit_code) *exit_code = -1;
        return false;
    }
    HANDLE h = dup_child_handle(pid);
    if(!h)
        h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
    if(!h) {
        if(exit_code) *exit_code = -1;
        return false;
    }
    WaitForSingleObject(h, INFINITE);
    DWORD ec = 1;
    BOOL ok = GetExitCodeProcess(h, &ec);
    if(exit_code) *exit_code = ok ? (int)ec : -1;
    CloseHandle(h);
    release_child_handle(pid);
    return ok != FALSE;
}

bool win32_process_is_alive(pid_t pid) {
    if(pid <= 0) return false;
    HANDLE h = dup_child_handle(pid);
    if(!h)
        h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
    if(!h) return false;
    DWORD wr = WaitForSingleObject(h, 0);
    CloseHandle(h);
    return wr == WAIT_TIMEOUT;
}

bool win32_gsr_ipc_send(const std::string &socket_path, const char *command_name,
                        const char *data_json, std::string *out_data,
                        std::string *out_error, int timeout_ms) {
    if(socket_path.empty() || !command_name)
        return false;
    ensure_wsa();

    SOCKET sock = socket(AF_UNIX, SOCK_STREAM, 0);
    if(sock == INVALID_SOCKET)
        return false;

    SOCKADDR_UN addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if(socket_path.size() >= sizeof(addr.sun_path)) {
        closesocket(sock);
        return false;
    }
    memcpy(addr.sun_path, socket_path.c_str(), socket_path.size() + 1);

    DWORD tv = (DWORD)(timeout_ms > 0 ? timeout_ms : 5000);
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));

    if(connect(sock, (struct sockaddr*)&addr, (int)sizeof(addr)) == SOCKET_ERROR) {
        closesocket(sock);
        return false;
    }

    static std::atomic<int64_t> req_counter{1};
    int64_t req_id = req_counter.fetch_add(1);
    std::string req;
    if(data_json && data_json[0])
        req = "{\"id\":" + std::to_string(req_id) + ",\"name\":\"" + command_name + "\",\"data\":" + data_json + "}\n";
    else
        req = "{\"id\":" + std::to_string(req_id) + ",\"name\":\"" + command_name + "\"}\n";

    size_t sent = 0;
    while(sent < req.size()) {
        int n = send(sock, req.data() + sent, (int)(req.size() - sent), 0);
        if(n <= 0) {
            closesocket(sock);
            return false;
        }
        sent += (size_t)n;
    }

    std::string line;
    char ch = 0;
    while(line.size() < 4096) {
        int n = recv(sock, &ch, 1, 0);
        if(n <= 0)
            break;
        if(ch == '\n')
            break;
        line.push_back(ch);
    }
    closesocket(sock);

    if(line.empty())
        return false;

    bool is_ok = line.find("\"result\":\"ok\"") != std::string::npos || line.find("\"status\":\"ok\"") != std::string::npos;
    if(out_data) {
        size_t pos = line.find("\"data\":\"");
        if(pos != std::string::npos) {
            pos += 8;
            std::string val;
            for(size_t i = pos; i < line.size(); ++i) {
                if(line[i] == '\\' && i + 1 < line.size()) {
                    ++i;
                    if(line[i] == 'n') val.push_back('\n');
                    else if(line[i] == 'r') val.push_back('\r');
                    else if(line[i] == 't') val.push_back('\t');
                    else val.push_back(line[i]);
                } else if(line[i] == '"') {
                    break;
                } else {
                    val.push_back(line[i]);
                }
            }
            *out_data = val;
        }
    }
    if(!is_ok && out_error) {
        *out_error = line;
    }
    return is_ok;
}

} // namespace gsr

#endif /* _WIN32 */
