#include "../include/library_loader.h"
#include "../include/log.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdbool.h>

void* dlsym_print_fail(void *handle, const char *name, bool required) {
    void *sym = (void*)GetProcAddress((HMODULE)handle, name);
    if(!sym)
        gsr_log(required ? GSR_LOG_LEVEL_ERROR : GSR_LOG_LEVEL_WARNING, "GetProcAddress(handle, \"%s\") failed (%lu)", name, (unsigned long)GetLastError());
    return sym;
}

/* |dlsyms| should be null terminated */
bool dlsym_load_list(void *handle, const dlsym_assign *dlsyms) {
    bool success = true;
    for(int i = 0; dlsyms[i].func; ++i) {
        *dlsyms[i].func = dlsym_print_fail(handle, dlsyms[i].name, true);
        if(!*dlsyms[i].func)
            success = false;
    }
    return success;
}

/* |dlsyms| should be null terminated */
void dlsym_load_list_optional(void *handle, const dlsym_assign *dlsyms) {
    for(int i = 0; dlsyms[i].func; ++i) {
        *dlsyms[i].func = dlsym_print_fail(handle, dlsyms[i].name, false);
    }
}
