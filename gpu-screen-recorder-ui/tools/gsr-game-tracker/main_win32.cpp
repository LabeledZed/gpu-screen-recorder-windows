#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "win32_utf8_argv.h"
#include <tlhelp32.h>
#include <psapi.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>

static std::string wide_to_utf8(const std::wstring &ws) {
    if (ws.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, ws.data(), (int)ws.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), (int)ws.size(), &out[0], n, nullptr, nullptr);
    return out;
}

static std::string to_lower_ascii(std::string s) {
    for (char &c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

static std::string get_process_exe_path(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return "";
    WCHAR buf[1024];
    DWORD len = (DWORD)(sizeof(buf) / sizeof(buf[0]));
    std::string result;
    if (QueryFullProcessImageNameW(h, 0, buf, &len))
        result = wide_to_utf8(std::wstring(buf, len));
    CloseHandle(h);
    return result;
}

static bool is_known_game_path(const std::string &path, std::string *out_game_name) {
    if (path.empty()) return false;
    std::string low = to_lower_ascii(path);
    for (char &c : low) if (c == '/') c = '\\';

    /* Ignore launcher/runtime helpers inside game libraries */
    const char *ignored_exes[] = {
        "steam.exe", "steamwebhelper.exe", "steamservice.exe", "gameoverlayui.exe",
        "epicgameslauncher.exe", "epicwebhelper.exe", "crashreportclient.exe",
        "unitycrashhandler64.exe", "unitycrashhandler32.exe", "easyanticheat",
        "beservice.exe", "battleye", "vcredist", "dxsetup.exe", "dotnet",
        "redist", "launcher.exe", "updater.exe"
    };
    size_t last_slash = low.rfind('\\');
    std::string exe_name = (last_slash != std::string::npos) ? low.substr(last_slash + 1) : low;
    for (const char *ign : ignored_exes) {
        if (exe_name.find(ign) != std::string::npos)
            return false;
    }

    const char *game_roots[] = {
        "\\steamapps\\common\\",
        "\\epic games\\",
        "\\gog games\\",
        "\\xboxgames\\",
        "\\riot games\\",
        "\\ubisoft game launcher\\games\\",
        "\\ea games\\",
        "\\origin games\\",
        "\\battle.net\\",
    };

    for (const char *root : game_roots) {
        size_t pos = low.find(root);
        if (pos != std::string::npos) {
            if (out_game_name) {
                size_t name_start = pos + strlen(root);
                size_t name_end = path.find_first_of("\\/", name_start);
                if (name_end != std::string::npos && name_end > name_start)
                    *out_game_name = path.substr(name_start, name_end - name_start);
            }
            return true;
        }
    }
    return false;
}

static bool check_pid_is_game(DWORD pid, std::string *out_game_name = nullptr) {
    std::string path = get_process_exe_path(pid);
    if (is_known_game_path(path, out_game_name))
        return true;

    /* Also check immediate parent process */
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return false;

    std::unordered_map<DWORD, DWORD> parent_map;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            parent_map[pe.th32ProcessID] = pe.th32ParentProcessID;
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    DWORD cur = pid;
    for (int depth = 0; depth < 6; ++depth) {
        auto it = parent_map.find(cur);
        if (it == parent_map.end() || it->second == 0 || it->second == cur)
            break;
        cur = it->second;
        if (is_known_game_path(get_process_exe_path(cur), out_game_name))
            return true;
    }
    return false;
}

int main(int argc, char **argv) {
    gsr_win32_utf8_argv utf8_argv_state;
    gsr_win32_get_utf8_argv(&argc, &argv, &utf8_argv_state);

    if (argc == 3 && strcmp(argv[1], "--check-pid") == 0) {
        DWORD pid = (DWORD)strtoul(argv[2], nullptr, 10);
        if (pid == 0) return 1;
        return check_pid_is_game(pid) ? 0 : 1;
    }

    DWORD active_game_pid = 0;
    std::string active_game_name;

    for (;;) {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        DWORD found_pid = 0;
        std::string found_name;

        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W pe{};
            pe.dwSize = sizeof(pe);
            if (Process32FirstW(snap, &pe)) {
                do {
                    std::string gname;
                    if (is_known_game_path(get_process_exe_path(pe.th32ProcessID), &gname)) {
                        found_pid = pe.th32ProcessID;
                        found_name = gname;
                        break;
                    }
                } while (Process32NextW(snap, &pe));
            }
            CloseHandle(snap);
        }

        if (active_game_pid == 0 && found_pid != 0) {
            active_game_pid = found_pid;
            active_game_name = found_name;
            if (!active_game_name.empty())
                printf("Game launched %lu %s\n", (unsigned long)active_game_pid, active_game_name.c_str());
            else
                printf("Game launched %lu\n", (unsigned long)active_game_pid);
            if (fflush(stdout) != 0)
                break;
        } else if (active_game_pid != 0 && found_pid == 0) {
            active_game_pid = 0;
            active_game_name.clear();
            printf("Game exited\n");
            if (fflush(stdout) != 0)
                break;
        }

        /* Exit cleanly if stdout pipe is broken (parent exited) */
        HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);
        if (h_out && GetFileType(h_out) == FILE_TYPE_PIPE) {
            DWORD dummy = 0;
            if (!WriteFile(h_out, "", 0, &dummy, nullptr)) {
                DWORD err = GetLastError();
                if (err == ERROR_BROKEN_PIPE || err == ERROR_NO_DATA)
                    break;
            }
        }

        Sleep(1000);
    }

    return 0;
}

#endif /* _WIN32 */
