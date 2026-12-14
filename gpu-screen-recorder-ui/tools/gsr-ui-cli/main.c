#include <limits.h>
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <afunix.h>
#include <windows.h>
#include "win32_utf8_argv.h"
typedef SOCKET gsr_sock_t;
#define GSR_INVALID_SOCK INVALID_SOCKET
#define gsr_close_sock(s) closesocket(s)

static bool build_win32_address(const char *name, SOCKADDR_UN *addr, int *addrlen_out) {
    WCHAR wtmp[MAX_PATH];
    DWORD wlen = GetTempPathW(MAX_PATH, wtmp);
    if(wlen == 0 || wlen >= MAX_PATH)
        wcscpy(wtmp, L"C:\\Windows\\Temp\\");
    WCHAR wshort[MAX_PATH];
    DWORD slen = GetShortPathNameW(wtmp, wshort, MAX_PATH);
    const WCHAR *use_w = (slen > 0 && slen < MAX_PATH) ? wshort : wtmp;
    char tmp[MAX_PATH];
    if(WideCharToMultiByte(CP_UTF8, 0, use_w, -1, tmp, MAX_PATH, NULL, NULL) <= 0)
        snprintf(tmp, sizeof(tmp), "C:\\Windows\\Temp\\");

    char path[MAX_PATH];
    const int path_len = snprintf(path, sizeof(path), "%s%s.sock", tmp, name);
    if(path_len <= 0 || (size_t)path_len >= sizeof(addr->sun_path))
        return false;

    memset(addr, 0, sizeof(*addr));
    addr->sun_family = AF_UNIX;
    memcpy(addr->sun_path, path, (size_t)path_len + 1);
    *addrlen_out = (int)sizeof(*addr);
    return true;
}

static void file_write_all(gsr_sock_t sock, const char *str) {
    char command[256];
    const int command_size = snprintf(command, sizeof(command), "%s\n", str);
    if(command_size < 0 || command_size >= (int)sizeof(command)) {
        fprintf(stderr, "Error: command too long: %s\n", str);
        return;
    }

    int offset = 0;
    while(offset < command_size) {
        const int bytes_written = send(sock, command + offset, command_size - offset, 0);
        if(bytes_written <= 0)
            break;
        offset += bytes_written;
    }
}

static bool file_read_line(gsr_sock_t sock, char *buffer, size_t buffer_size) {
    DWORD tv = 3000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
    size_t offset = 0;
    while(offset < buffer_size - 1) {
        const int bytes_read = recv(sock, buffer + offset, (int)(buffer_size - 1 - offset), 0);
        if(bytes_read <= 0)
            return false;
        const char *newline_p = (const char*)memchr(buffer + offset, '\n', (size_t)bytes_read);
        offset += (size_t)bytes_read;
        if(newline_p) {
            buffer[newline_p - buffer + 1] = '\0';
            return true;
        }
    }
    return false;
}

static void usage(void) {
    printf("usage: gsr-ui-cli <command>\n");
    printf("Run commands on the running gsr-ui instance.\n");
    printf("\n");
    printf("COMMANDS:\n");
    printf("  toggle-show\n");
    printf("      Show/hide the UI.\n");
    printf("  toggle-record\n");
    printf("      Start/stop recording.\n");
    printf("  start-record\n");
    printf("      Start recording. Does nothing if recording is already running.\n");
    printf("  stop-record\n");
    printf("      Stop recording. Does nothing if recording is not running.\n");
    printf("  toggle-pause\n");
    printf("      Pause/unpause recording. Only applies to regular recording.\n");
    printf("  toggle-record-region\n");
    printf("      Start/stop recording a region.\n");
    printf("  toggle-record-window\n");
    printf("      Start/stop recording a window (or desktop portal on Wayland).\n");
    printf("  toggle-replay\n");
    printf("      Start/stop replay.\n");
    printf("  start-replay\n");
    printf("      Start replay. Does nothing if replay is already running.\n");
    printf("  stop-replay\n");
    printf("      Stop replay. Does nothing if replay is not running.\n");
    printf("  replay-save\n");
    printf("      Save replay.\n");
    printf("  replay-save-1-min\n");
    printf("      Save 1 minute replay.\n");
    printf("  replay-save-10-min\n");
    printf("      Save 10 minute replay.\n");
    printf("  take-screenshot\n");
    printf("      Take a screenshot.\n");
    printf("  take-screenshot-region\n");
    printf("      Take a screenshot of a region.\n");
    printf("  take-screenshot-window\n");
    printf("      Take a screenshot of a window (or desktop portal on Wayland).\n");
    printf("  reload-config\n");
    printf("      Reloads the config.\n");
    printf("  status\n");
    printf("      Prints \"running\" and exits with 0 if gsr-ui is running, otherwise prints \"not running\" and exits with 1.\n");
    printf("  recording-status\n");
    printf("      Prints the active recording types separated by a space, for example \"replay record\". The possible types are \"replay\" and \"record\".\n");
    printf("      Prints \"idle\" if nothing is running. Prints \"not running\" and exits with 1 if gsr-ui is not running.\n");
    printf("\n");
    printf("EXAMPLES:\n");
    printf("  gsr-ui-cli toggle-show\n");
    printf("  gsr-ui-cli toggle-record\n");
    exit(1);
}

static bool is_valid_command(const char *command) {
    const char *commands[] = {
        "toggle-show",
        "toggle-record",
        "start-record",
        "stop-record",
        "toggle-pause",
        "toggle-record-region",
        "toggle-record-window",
        "toggle-replay",
        "start-replay",
        "stop-replay",
        "replay-save",
        "replay-save-1-min",
        "replay-save-10-min",
        "take-screenshot",
        "take-screenshot-region",
        "take-screenshot-window",
        "reload-config",
        "status",
        "recording-status",
        NULL
    };

    for(int i = 0; commands[i]; ++i) {
        if(strcmp(command, commands[i]) == 0)
            return true;
    }

    return false;
}

/* Returns GSR_INVALID_SOCK on failure */
static gsr_sock_t connect_to_gsr_ui(void) {
    SOCKADDR_UN addr;
    int addrlen = 0;
    if(!build_win32_address("gsr-ui", &addr, &addrlen)) {
        fprintf(stderr, "Error: socket name too long\n");
        exit(2);
    }

    WCHAR wpath[MAX_PATH];
    wpath[0] = L'\0';
    MultiByteToWideChar(CP_UTF8, 0, addr.sun_path, -1, wpath, MAX_PATH);
    if(wpath[0] == L'\0' || GetFileAttributesW(wpath) == INVALID_FILE_ATTRIBUTES)
        return GSR_INVALID_SOCK;

    const gsr_sock_t sock = socket(AF_UNIX, SOCK_STREAM, 0);
    if(sock == INVALID_SOCKET) {
        fprintf(stderr, "Error: failed to create socket\n");
        exit(2);
    }

    DWORD tv = 2000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));

    if(connect(sock, (struct sockaddr*)&addr, addrlen) == 0)
        return sock;

    closesocket(sock);
    return GSR_INVALID_SOCK;
}

int main(int argc, char **argv) {
    gsr_win32_utf8_argv utf8_argv_state;
    gsr_win32_get_utf8_argv(&argc, &argv, &utf8_argv_state);
    WSADATA wd;
    WSAStartup(MAKEWORD(2, 2), &wd);

    if(argc != 2) {
        printf("Error: expected 1 argument, %d provided\n", argc - 1);
        usage();
    }

    const char *command = argv[1];
    if(strcmp(command, "-h") == 0 || strcmp(command, "--help") == 0)
        usage();

    if(!is_valid_command(command)) {
        fprintf(stderr, "Error: invalid command: \"%s\"\n", command);
        usage();
    }

    const gsr_sock_t socket_fd = connect_to_gsr_ui();

    if(strcmp(command, "status") == 0) {
        if(socket_fd == GSR_INVALID_SOCK) {
            printf("not running\n");
            return 1;
        }

        gsr_close_sock(socket_fd);
        printf("running\n");
        return 0;
    }

    if(strcmp(command, "recording-status") == 0) {
        if(socket_fd == GSR_INVALID_SOCK) {
            printf("not running\n");
            return 1;
        }

        file_write_all(socket_fd, command);
        char response[256];
        if(!file_read_line(socket_fd, response, sizeof(response))) {
            fprintf(stderr, "Error: failed to get recording status from gsr-ui\n");
            gsr_close_sock(socket_fd);
            return 2;
        }

        gsr_close_sock(socket_fd);
        fputs(response, stdout);
        return 0;
    }

    if(socket_fd == GSR_INVALID_SOCK) {
        fprintf(stderr, "Error: failed to connect. Maybe gsr-ui is not running?\n");
        exit(2);
    }

    file_write_all(socket_fd, command);
    gsr_close_sock(socket_fd);
    return 0;
}
