#pragma once

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <stdlib.h>

typedef struct {
    int argc;
    char **argv;
} gsr_win32_utf8_argv;

static inline void gsr_win32_get_utf8_argv(int *argc_inout, char ***argv_inout, gsr_win32_utf8_argv *state) {
    state->argc = 0;
    state->argv = NULL;

    int wargc = 0;
    LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if(!wargv || wargc <= 0) {
        if(wargv) LocalFree(wargv);
        return;
    }

    char **utf8_argv = (char**)calloc((size_t)wargc + 1, sizeof(char*));
    if(!utf8_argv) {
        LocalFree(wargv);
        return;
    }

    for(int i = 0; i < wargc; ++i) {
        int needed = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, NULL, 0, NULL, NULL);
        if(needed <= 0) needed = 1;
        utf8_argv[i] = (char*)calloc((size_t)needed, 1);
        if(!utf8_argv[i]) {
            for(int j = 0; j < i; ++j) free(utf8_argv[j]);
            free(utf8_argv);
            LocalFree(wargv);
            return;
        }
        WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, utf8_argv[i], needed, NULL, NULL);
    }

    LocalFree(wargv);
    state->argc = wargc;
    state->argv = utf8_argv;
    *argc_inout = wargc;
    *argv_inout = utf8_argv;
}

static inline void gsr_win32_free_utf8_argv(gsr_win32_utf8_argv *state) {
    if(state && state->argv) {
        for(int i = 0; i < state->argc; ++i)
            free(state->argv[i]);
        free(state->argv);
        state->argv = NULL;
        state->argc = 0;
    }
}

#endif /* _WIN32 */
