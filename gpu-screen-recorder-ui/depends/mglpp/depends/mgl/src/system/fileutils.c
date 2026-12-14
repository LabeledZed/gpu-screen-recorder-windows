#include "../../include/mgl/system/fileutils.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static WCHAR* mgl_utf8_to_wide(const char *str) {
    if(!str) return NULL;
    int len = MultiByteToWideChar(CP_UTF8, 0, str, -1, NULL, 0);
    if(len <= 0) return NULL;
    WCHAR *w = (WCHAR*)malloc((size_t)len * sizeof(WCHAR));
    if(!w) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, str, -1, w, len);
    return w;
}

int mgl_load_file(const char *filepath, mgl_filedata *filedata, const mgl_file_load_options *load_options) {
    const bool null_terminated = load_options ? load_options->null_terminated : false;
    WCHAR *wpath = mgl_utf8_to_wide(filepath);
    if(!wpath) return -1;

    HANDLE h = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    free(wpath);
    if(h == INVALID_HANDLE_VALUE)
        return -1;

    LARGE_INTEGER fsize;
    if(!GetFileSizeEx(h, &fsize) || fsize.QuadPart < 0) {
        CloseHandle(h);
        return -1;
    }

    const size_t sz = (size_t)fsize.QuadPart;
    unsigned char *data = (unsigned char*)malloc(sz + (null_terminated ? 1 : 0));
    if(!data) {
        CloseHandle(h);
        return -1;
    }

    size_t total_read = 0;
    while(total_read < sz) {
        DWORD chunk = (DWORD)((sz - total_read) > 0x40000000 ? 0x40000000 : (sz - total_read));
        DWORD got = 0;
        if(!ReadFile(h, data + total_read, chunk, &got, NULL) || got == 0) {
            free(data);
            CloseHandle(h);
            return -1;
        }
        total_read += got;
    }

    if(null_terminated)
        data[sz] = '\0';

    filedata->data = data;
    filedata->size = sz;
    CloseHandle(h);
    return 0;
}

void mgl_filedata_free(mgl_filedata *self) {
    free(self->data);
    self->data = NULL;
    self->size = 0;
}

int mgl_mapped_file_load(const char *filepath, mgl_memory_mapped_file *mf, const mgl_memory_mapped_file_load_options *load_options) {
    mf->data = NULL;
    mf->size = 0;
    mf->fd = -1;
    mf->file_handle = NULL;
    mf->mapping_handle = NULL;

    const bool readable = load_options ? load_options->readable : true;
    const bool writable = load_options ? load_options->writable : true;

    WCHAR *wpath = mgl_utf8_to_wide(filepath);
    if(!wpath) return -1;

    DWORD access = 0;
    if(readable) access |= GENERIC_READ;
    if(writable) access |= GENERIC_WRITE;
    HANDLE hfile = CreateFileW(wpath, access, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    free(wpath);
    if(hfile == INVALID_HANDLE_VALUE)
        return -1;

    LARGE_INTEGER fsize;
    if(!GetFileSizeEx(hfile, &fsize) || fsize.QuadPart <= 0) {
        CloseHandle(hfile);
        return -1;
    }

    DWORD flProtect = writable ? PAGE_READWRITE : PAGE_READONLY;
    HANDLE hmap = CreateFileMappingW(hfile, NULL, flProtect, 0, 0, NULL);
    if(!hmap) {
        CloseHandle(hfile);
        return -1;
    }

    DWORD mapAccess = writable ? FILE_MAP_ALL_ACCESS : FILE_MAP_READ;
    void *mapped = MapViewOfFile(hmap, mapAccess, 0, 0, 0);
    if(!mapped) {
        CloseHandle(hmap);
        CloseHandle(hfile);
        return -1;
    }

    mf->data = mapped;
    mf->size = (size_t)fsize.QuadPart;
    mf->fd = 1;
    mf->file_handle = hfile;
    mf->mapping_handle = hmap;
    return 0;
}

void mgl_mapped_file_unload(mgl_memory_mapped_file *mf) {
    if(mf->data) {
        UnmapViewOfFile(mf->data);
        mf->data = NULL;
    }
    if(mf->mapping_handle) {
        CloseHandle((HANDLE)mf->mapping_handle);
        mf->mapping_handle = NULL;
    }
    if(mf->file_handle) {
        CloseHandle((HANDLE)mf->file_handle);
        mf->file_handle = NULL;
    }
    mf->size = 0;
    mf->fd = -1;
}
