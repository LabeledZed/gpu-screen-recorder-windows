#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <cstring>
#include <vector>
#include <mglpp/graphics/Image.hpp>

#include "../../include/Clipboard/ClipboardWin32.hpp"
#include "../../include/Win32Compat.hpp"

namespace gsr {

void ClipboardWin32::set_current_file(const std::string &filepath, FileType file_type) {
    if(!OpenClipboard(nullptr))
        return;

    EmptyClipboard();
    if(filepath.empty()) {
        CloseClipboard();
        return;
    }

    /* Set CF_HDROP so Explorer, Discord, browsers, etc. can paste the file directly */
    std::wstring wpath = win32_utf8_to_wide(filepath);
    for(wchar_t &c : wpath) if(c == L'/') c = L'\\';
    size_t drop_bytes = sizeof(DROPFILES) + (wpath.size() + 2) * sizeof(wchar_t);
    HGLOBAL hdrop = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, drop_bytes);
    if(hdrop) {
        DROPFILES *df = (DROPFILES*)GlobalLock(hdrop);
        if(df) {
            df->pFiles = sizeof(DROPFILES);
            df->fWide = TRUE;
            memcpy((char*)df + sizeof(DROPFILES), wpath.c_str(), (wpath.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(hdrop);
            SetClipboardData(CF_HDROP, hdrop);
        } else {
            GlobalFree(hdrop);
        }
    }

    /* For images, also set CF_DIB so Ctrl+V works in Paint/chat apps that expect bitmap data */
    if(file_type == FileType::PNG || file_type == FileType::JPG) {
        mgl::Image img;
        if(img.load_from_file(filepath.c_str()) && img.data() && img.get_size().x > 0 && img.get_size().y > 0) {
            int w = img.get_size().x;
            int h = img.get_size().y;
            int ch = img.get_num_channels();
            const unsigned char *src = img.data();
            size_t dib_size = sizeof(BITMAPINFOHEADER) + (size_t)w * (size_t)h * 4;
            HGLOBAL hdib = GlobalAlloc(GMEM_MOVEABLE, dib_size);
            if(hdib) {
                BYTE *dst = (BYTE*)GlobalLock(hdib);
                if(dst) {
                    BITMAPINFOHEADER bih;
                    memset(&bih, 0, sizeof(bih));
                    bih.biSize = sizeof(bih);
                    bih.biWidth = w;
                    bih.biHeight = h; /* bottom-up DIB */
                    bih.biPlanes = 1;
                    bih.biBitCount = 32;
                    bih.biCompression = BI_RGB;
                    memcpy(dst, &bih, sizeof(bih));

                    BYTE *pixels = dst + sizeof(bih);
                    for(int y = 0; y < h; ++y) {
                        const unsigned char *srow = src + (size_t)(h - 1 - y) * (size_t)w * (size_t)ch;
                        BYTE *drow = pixels + (size_t)y * (size_t)w * 4;
                        for(int x = 0; x < w; ++x) {
                            unsigned char r = srow[x * ch + 0];
                            unsigned char g = (ch >= 3) ? srow[x * ch + 1] : r;
                            unsigned char b = (ch >= 3) ? srow[x * ch + 2] : r;
                            unsigned char a = (ch == 4) ? srow[x * ch + 3] : 255;
                            drow[x * 4 + 0] = b;
                            drow[x * 4 + 1] = g;
                            drow[x * 4 + 2] = r;
                            drow[x * 4 + 3] = a;
                        }
                    }
                    GlobalUnlock(hdib);
                    SetClipboardData(CF_DIB, hdib);
                } else {
                    GlobalFree(hdib);
                }
            }
        }
    }

    CloseClipboard();
}

} // namespace gsr

#endif /* _WIN32 */
