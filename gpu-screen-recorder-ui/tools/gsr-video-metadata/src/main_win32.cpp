#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "win32_utf8_argv.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <stdint.h>
#include <stdio.h>
#include <string>

static std::wstring utf8_to_wide(const char *s) {
    if (!s || !*s) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring w((size_t)n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
    return w;
}

int main(int argc, char **argv) {
    gsr_win32_utf8_argv utf8_argv_state;
    gsr_win32_get_utf8_argv(&argc, &argv, &utf8_argv_state);

    if (argc != 2) {
        fprintf(stderr, "usage: %s <video-filepath>\n", argv[0]);
        return 1;
    }

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool co_inited = SUCCEEDED(hr);
    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
        if (co_inited) CoUninitialize();
        return 1;
    }

    std::wstring wpath = utf8_to_wide(argv[1]);
    IMFSourceReader *reader = nullptr;
    hr = MFCreateSourceReaderFromURL(wpath.c_str(), nullptr, &reader);
    if (FAILED(hr) || !reader) {
        fprintf(stderr, "gsr-video-metadata: failed to open %s (hr=0x%08lx)\n", argv[1], (unsigned long)hr);
        MFShutdown();
        if (co_inited) CoUninitialize();
        return 1;
    }

    PROPVARIANT var;
    PropVariantInit(&var);
    hr = reader->GetPresentationAttribute((DWORD)MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &var);
    if (SUCCEEDED(hr) && (var.vt == VT_UI8 || var.vt == VT_I8)) {
        uint64_t duration_100ns = (var.vt == VT_UI8) ? var.uhVal.QuadPart : (uint64_t)var.hVal.QuadPart;
        double duration_sec = (double)duration_100ns / 10000000.0;
        printf("duration=%.3f\n", duration_sec);
        fflush(stdout);
    }
    PropVariantClear(&var);

    reader->Release();
    MFShutdown();
    if (co_inited) CoUninitialize();
    return 0;
}

#endif /* _WIN32 */
