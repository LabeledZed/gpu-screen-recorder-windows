#include "../include/Utils.hpp"
#include "../include/Process.hpp"
#include "../include/Translation.hpp"
#include <errno.h> // errno
#include <stdlib.h>
#include <stdio.h>
#include <algorithm>
#include <optional>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#include "../include/Win32Compat.hpp"
#include <limits.h>
#include <string.h>
#include <time.h>
extern "C" {
#include <mgl/system/clock.h>
#include <mgl/system/utf8.h>
}

namespace gsr {

    void string_split_char(std::string_view str, char delimiter, StringSplitCallback callback_func) {
        size_t index = 0;
        while(index < str.size()) {
            size_t new_index = str.find(delimiter, index);
            if(new_index == std::string_view::npos)
                new_index = str.size();

            if(!callback_func(str.substr(index, new_index - index)))
                break;

            index = new_index + 1;
        }
    }

    bool starts_with(std::string_view str, const char *substr) {
        size_t len = strlen(substr);
        return str.size() >= len && memcmp(str.data(), substr, len) == 0;
    }

    bool starts_with(std::string_view str, std::string_view substr) {
        size_t len = substr.size();
        return str.size() >= len && memcmp(str.data(), substr.data(), len) == 0;
    }

    bool ends_with(std::string_view str, const char *substr) {
        size_t len = strlen(substr);
        return str.size() >= len && memcmp(str.data() + str.size() - len, substr, len) == 0;
    }

    std::string strip(const std::string &str) {
        int start_index = 0;
        int str_len = str.size();

        for(int i = 0; i < str_len; ++i) {
            if(str[i] != ' ') {
                start_index += i;
                str_len -= i;
                break;
            }
        }

        for(int i = str_len - 1; i >= 0; --i) {
            if(str[i] != ' ') {
                str_len = i + 1;
                break;
            }
        }

        return str.substr(start_index, str_len);
    }

    std::string truncate_utf8(const std::string &str, size_t max_characters) {
        const unsigned char *data = (const unsigned char*)str.data();
        if(mgl_utf8_get_character_count(data, str.size()) <= max_characters)
            return str;
        return str.substr(0, mgl_utf8_index_to_byte_index(data, str.size(), max_characters)) + "...";
    }

    static std::string win32_known_folder(REFKNOWNFOLDERID rfid, const std::string &fallback) {
        PWSTR p = nullptr;
        if(SUCCEEDED(SHGetKnownFolderPath(rfid, 0, nullptr, &p)) && p) {
            std::string res = win32_wide_to_utf8(p);
            CoTaskMemFree(p);
            for(char &c : res) if(c == '\\') c = '/';
            return res;
        }
        return fallback;
    }

    std::string get_home_dir() {
        WCHAR buf[MAX_PATH];
        if(GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH) > 0) {
            std::string res = win32_wide_to_utf8(buf);
            for(char &c : res) if(c == '\\') c = '/';
            return res;
        }
        return "C:/Users/Public";
    }

    std::string get_config_dir() {
        std::string base = win32_known_folder(FOLDERID_RoamingAppData, get_home_dir() + "/AppData/Roaming");
        return base + "/gpu-screen-recorder";
    }

    std::string get_state_dir() {
        std::string base = win32_known_folder(FOLDERID_LocalAppData, get_home_dir() + "/AppData/Local");
        return base + "/gpu-screen-recorder/state";
    }

    std::string get_cache_dir() {
        std::string base = win32_known_folder(FOLDERID_LocalAppData, get_home_dir() + "/AppData/Local");
        return base + "/gpu-screen-recorder/cache";
    }

    void remove_portal_restore_token() {}

    std::map<std::string, std::string> get_xdg_variables() { return {}; }

    std::string get_videos_dir() {
        return win32_known_folder(FOLDERID_Videos, get_home_dir() + "/Videos");
    }

    std::string get_pictures_dir() {
        return win32_known_folder(FOLDERID_Pictures, get_home_dir() + "/Pictures");
    }

    int create_directory_recursive(char *path) {
        if(!path || !path[0]) return 0;
        std::string s(path);
        for(char &c : s) if(c == '\\') c = '/';
        size_t pos = 0;
        if(s.size() >= 2 && s[1] == ':')
            pos = 2;
        while(pos < s.size()) {
            size_t slash = s.find('/', pos);
            if(slash == pos) { ++pos; continue; }
            std::string sub = (slash == std::string::npos) ? s : s.substr(0, slash);
            if(!sub.empty() && !(sub.size() == 2 && sub[1] == ':')) {
                std::wstring wsub = win32_utf8_to_wide(sub);
                if(!CreateDirectoryW(wsub.c_str(), nullptr)) {
                    DWORD err = GetLastError();
                    if(err != ERROR_ALREADY_EXISTS)
                        return -1;
                }
            }
            if(slash == std::string::npos) break;
            pos = slash + 1;
        }
        return 0;
    }

    bool file_get_content(const char *filepath, std::string &file_content) {
        file_content.clear();
        FILE *file = _wfopen(win32_utf8_to_wide(filepath ? filepath : "").c_str(), L"rb");
        if(!file) return false;
        fseek(file, 0, SEEK_END);
        long sz = ftell(file);
        bool ok = false;
        if(sz >= 0) {
            file_content.resize((size_t)sz);
            fseek(file, 0, SEEK_SET);
            if(sz == 0 || (long)fread(&file_content[0], 1, (size_t)sz, file) == sz)
                ok = true;
        }
        fclose(file);
        return ok;
    }

    bool file_overwrite(const char *filepath, const std::string &data) {
        FILE *file = _wfopen(win32_utf8_to_wide(filepath ? filepath : "").c_str(), L"wb");
        if(!file) return false;
        bool ok = data.empty() || fwrite(data.data(), 1, data.size(), file) == data.size();
        fclose(file);
        return ok;
    }

    std::string format_duration(double duration_seconds) {
        const long long total_seconds = (long long)duration_seconds;
        char duration[64];
        snprintf(duration, sizeof(duration), "%02lld:%02lld:%02lld", total_seconds / 3600, (total_seconds / 60) % 60, total_seconds % 60);
        return duration;
    }

    std::string format_minutes_seconds(double duration_seconds) {
        const long long total_seconds = std::max(0LL, (long long)duration_seconds);
        char duration[64];
        snprintf(duration, sizeof(duration), "%02lld:%02lld", total_seconds / 60, total_seconds % 60);
        return duration;
    }

    std::string format_decimal_number(double value, int max_decimals) {
        char str[64];
        int length = snprintf(str, sizeof(str), "%.*f", max_decimals, value);
        if(length < 0 || length >= (int)sizeof(str))
            return "";

        if(max_decimals > 0) {
            while(length > 0 && str[length - 1] == '0')
                --length;
            if(length > 0 && str[length - 1] == '.')
                --length;
        }
        return std::string(str, length);
    }

    double bytes_to_mebibytes(double bytes) {
        return bytes / (1024.0 * 1024.0);
    }

    std::string format_mebibytes(double mebibytes, int max_decimals) {
        return TRF("%sMiB", format_decimal_number(mebibytes, max_decimals).c_str());
    }

    bool open_directory_in_file_manager(const std::string &directory) {
        std::wstring wdir = win32_utf8_to_wide(directory);
        for(wchar_t &c : wdir) if(c == L'/') c = L'\\';
        return (intptr_t)ShellExecuteW(nullptr, L"open", wdir.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
    }

    int64_t get_regular_file_size(const char *filepath) {
        WIN32_FILE_ATTRIBUTE_DATA fad;
        if(!GetFileAttributesExW(win32_utf8_to_wide(filepath ? filepath : "").c_str(), GetFileExInfoStandard, &fad))
            return -1;
        if(fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            return -1;
        LARGE_INTEGER sz;
        sz.HighPart = (LONG)fad.nFileSizeHigh;
        sz.LowPart = fad.nFileSizeLow;
        return (int64_t)sz.QuadPart;
    }

    std::string get_parent_directory(std::string_view directory) {
        std::string result;

        while(directory.size() > 1 && (directory.back() == '/' || directory.back() == '\\')) {
            if(directory.size() == 3 && directory[1] == ':')
                break;
            directory.remove_suffix(1);
        }

        const size_t prev_slash_index = directory.find_last_of("/\\");
        if(prev_slash_index == 0) {
            result = "/";
        } else if(prev_slash_index == std::string_view::npos) {
            result = ".";
        } else {
            result = std::string(directory.substr(0, prev_slash_index));
            if(result.size() == 2 && result[1] == ':')
                result.push_back('/');
        }
        return result;
    }

    std::string filepath_get_directory(const char *filepath) {
        std::string result = filepath;
        const size_t last_slash_index = result.find_last_of("/\\");
        if(last_slash_index == std::string::npos)
            result = ".";
        else if(last_slash_index == 0)
            result = "/";
        else if(last_slash_index == 2 && result[1] == ':')
            result.erase(3);
        else
            result.erase(last_slash_index);
        return result;
    }

    std::string filepath_get_file_extension(const std::string_view filepath) {
        std::string result;
        const size_t pos = filepath.rfind(".");
        if(pos != std::string_view::npos)
            result = filepath.substr(pos);
        return result;
    }

    std::string get_date_str(bool with_spaces) {
        char str[128];
        time_t now = time(NULL);
        struct tm *t = localtime(&now);
        if(with_spaces)
            strftime(str, sizeof(str)-1, "%Y-%m-%d %H-%M-%S", t);
        else
            strftime(str, sizeof(str)-1, "%Y-%m-%d_%H-%M-%S", t);
        return str;
    }

    std::string filepath_get_filename(const char *filepath) {
        std::string result = filepath;
        const size_t last_slash_index = result.find_last_of("/\\");
        if(last_slash_index != std::string::npos)
            result.erase(0, last_slash_index + 1);
        return result;
    }

    static const wchar_t *kRunKeyPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    static const wchar_t *kRunValueName = L"GPUScreenRecorderUI";
    static const char *kStartupTaskName = "GPU Screen Recorder";

    bool is_running_as_admin() {
        HANDLE token = nullptr;
        if(!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
            return false;
        TOKEN_ELEVATION elev{};
        DWORD ret_len = 0;
        bool elevated = false;
        if(GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &ret_len))
            elevated = (elev.TokenIsElevated != 0);
        CloseHandle(token);
        return elevated;
    }

    static void remove_legacy_run_key() {
        HKEY hkey = nullptr;
        if(RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_WRITE, &hkey) == ERROR_SUCCESS) {
            RegDeleteValueW(hkey, kRunValueName);
            RegCloseKey(hkey);
        }
    }

    static std::wstring xml_escape_wide(const std::wstring &s) {
        std::wstring out;
        out.reserve(s.size() + 16);
        for(wchar_t c : s) {
            switch(c) {
                case L'&':  out += L"&amp;"; break;
                case L'<':  out += L"&lt;"; break;
                case L'>':  out += L"&gt;"; break;
                case L'"':  out += L"&quot;"; break;
                case L'\'': out += L"&apos;"; break;
                default:    out.push_back(c); break;
            }
        }
        return out;
    }

    static bool query_startup_task_xml(std::string &out_xml) {
        const char *args[] = { "schtasks.exe", "/Query", "/TN", kStartupTaskName, "/XML", nullptr };
        return exec_program_get_stdout(args, out_xml, false) == 0;
    }

    bool is_xdg_autostart_enabled() {
        std::string xml;
        if(!query_startup_task_xml(xml))
            return false;
        const size_t settings_start = xml.find("<Settings>");
        const size_t settings_end = xml.find("</Settings>");
        if(settings_start != std::string::npos && settings_end != std::string::npos && settings_end > settings_start) {
            const std::string_view settings_block(xml.data() + settings_start, settings_end - settings_start);
            if(settings_block.find("<Enabled>false</Enabled>") != std::string_view::npos)
                return false;
        }
        return true;
    }

    static int create_elevated_startup_task() {
        WCHAR exe_path_buf[MAX_PATH * 4];
        DWORD exe_len = GetModuleFileNameW(nullptr, exe_path_buf, (DWORD)(sizeof(exe_path_buf) / sizeof(exe_path_buf[0])));
        if(exe_len == 0)
            return 1;
        std::wstring exe_path(exe_path_buf, exe_len);
        std::wstring work_dir = exe_path;
        size_t slash = work_dir.find_last_of(L"\\/");
        if(slash != std::wstring::npos)
            work_dir.resize(slash);

        std::wstring user_id;
        WCHAR dom_buf[256] = {}, user_buf[256] = {};
        DWORD dom_len = GetEnvironmentVariableW(L"USERDOMAIN", dom_buf, 256);
        DWORD user_len = 256;
        if(GetUserNameW(user_buf, &user_len) && user_len > 1) {
            if(dom_len > 0 && dom_len < 256)
                user_id = std::wstring(dom_buf, dom_len) + L"\\" + std::wstring(user_buf, user_len - 1);
            else
                user_id = std::wstring(user_buf, user_len - 1);
        }

        std::wstring xml =
            L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
            L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
            L"  <RegistrationInfo>\r\n"
            L"    <Description>Starts GPU Screen Recorder UI at user logon with elevated privileges so elevated games and applications can be recorded at all times.</Description>\r\n"
            L"  </RegistrationInfo>\r\n"
            L"  <Triggers>\r\n"
            L"    <LogonTrigger>\r\n"
            L"      <Enabled>true</Enabled>\r\n";
        if(!user_id.empty())
            xml += L"      <UserId>" + xml_escape_wide(user_id) + L"</UserId>\r\n";
        xml +=
            L"    </LogonTrigger>\r\n"
            L"  </Triggers>\r\n"
            L"  <Principals>\r\n"
            L"    <Principal id=\"Author\">\r\n";
        if(!user_id.empty())
            xml += L"      <UserId>" + xml_escape_wide(user_id) + L"</UserId>\r\n";
        xml +=
            L"      <LogonType>InteractiveToken</LogonType>\r\n"
            L"      <RunLevel>HighestAvailable</RunLevel>\r\n"
            L"    </Principal>\r\n"
            L"  </Principals>\r\n"
            L"  <Settings>\r\n"
            L"    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\r\n"
            L"    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\r\n"
            L"    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\r\n"
            L"    <AllowHardTerminate>false</AllowHardTerminate>\r\n"
            L"    <StartWhenAvailable>true</StartWhenAvailable>\r\n"
            L"    <RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>\r\n"
            L"    <IdleSettings>\r\n"
            L"      <StopOnIdleEnd>false</StopOnIdleEnd>\r\n"
            L"      <RestartOnIdle>false</RestartOnIdle>\r\n"
            L"    </IdleSettings>\r\n"
            L"    <AllowStartOnDemand>true</AllowStartOnDemand>\r\n"
            L"    <Enabled>true</Enabled>\r\n"
            L"    <Hidden>false</Hidden>\r\n"
            L"    <RunOnlyIfIdle>false</RunOnlyIfIdle>\r\n"
            L"    <WakeToRun>false</WakeToRun>\r\n"
            L"    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>\r\n"
            L"    <Priority>5</Priority>\r\n"
            L"    <RestartOnFailure>\r\n"
            L"      <Interval>PT1M</Interval>\r\n"
            L"      <Count>3</Count>\r\n"
            L"    </RestartOnFailure>\r\n"
            L"  </Settings>\r\n"
            L"  <Actions Context=\"Author\">\r\n"
            L"    <Exec>\r\n"
            L"      <Command>" + xml_escape_wide(exe_path) + L"</Command>\r\n"
            L"      <Arguments>launch-daemon</Arguments>\r\n"
            L"      <WorkingDirectory>" + xml_escape_wide(work_dir) + L"</WorkingDirectory>\r\n"
            L"    </Exec>\r\n"
            L"  </Actions>\r\n"
            L"</Task>\r\n";

        WCHAR tmp_dir[MAX_PATH];
        DWORD tmp_len = GetTempPathW(MAX_PATH, tmp_dir);
        if(tmp_len == 0 || tmp_len >= MAX_PATH)
            return 1;
        WCHAR xml_path_w[MAX_PATH];
        if(!GetTempFileNameW(tmp_dir, L"gsr", 0, xml_path_w))
            return 1;

        HANDLE fh = CreateFileW(xml_path_w, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if(fh == INVALID_HANDLE_VALUE) {
            DeleteFileW(xml_path_w);
            return 1;
        }
        const uint16_t bom = 0xFEFF;
        DWORD written = 0;
        BOOL ok = WriteFile(fh, &bom, sizeof(bom), &written, nullptr) &&
                  WriteFile(fh, xml.data(), (DWORD)(xml.size() * sizeof(wchar_t)), &written, nullptr);
        CloseHandle(fh);
        if(!ok) {
            DeleteFileW(xml_path_w);
            return 1;
        }

        std::string xml_path_utf8 = win32_wide_to_utf8(xml_path_w);
        const char *args[] = { "schtasks.exe", "/Create", "/TN", kStartupTaskName, "/XML", xml_path_utf8.c_str(), "/F", nullptr };
        std::string dummy;
        int rc = exec_program_get_stdout(args, dummy, false);
        DeleteFileW(xml_path_w);
        return rc == 0 ? 0 : 1;
    }

    int set_xdg_autostart(bool enable) {
        remove_legacy_run_key();
        if(!is_running_as_admin())
            return 1;

        std::string existing_xml;
        const bool task_exists = query_startup_task_xml(existing_xml);
        if(enable) {
            if(task_exists) {
                const char *args[] = { "schtasks.exe", "/Change", "/TN", kStartupTaskName, "/ENABLE", nullptr };
                std::string dummy;
                if(exec_program_get_stdout(args, dummy, false) == 0)
                    return 0;
            }
            return create_elevated_startup_task();
        } else {
            if(!task_exists)
                return 0;
            const char *args[] = { "schtasks.exe", "/Change", "/TN", kStartupTaskName, "/DISABLE", nullptr };
            std::string dummy;
            return exec_program_get_stdout(args, dummy, false) == 0 ? 0 : 1;
        }
    }
}
