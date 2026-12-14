#ifndef MGL_TEXT_WIN32_INTERNAL_H
#define MGL_TEXT_WIN32_INTERNAL_H

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwrite.h>
#include <cstdint>
#include <string>
#include <vector>

struct _PangoLayout {
    std::string utf8_text;
    std::wstring utf16_text;
    std::string font_desc_str;
    std::wstring font_family;
    float font_size_pt;     /* logical size reported by mgl_text_get_font_size */
    float font_size_dip;    /* DIP size passed to DirectWrite */
    DWRITE_FONT_WEIGHT weight;
    DWRITE_FONT_STYLE style;
    int wrap_width;         /* 0 = no wrap */
    int max_rows;           /* 0 = unlimited */
    IDWriteTextFormat *format;
    IDWriteTextLayout *dwrite_layout;
    bool dirty;
};

struct _PangoFontDescription {
    std::string font_desc_str;
    std::wstring font_family;
    float font_size_pt;
    float font_size_dip;
    DWRITE_FONT_WEIGHT weight;
    DWRITE_FONT_STYLE style;
};

/* Helpers shared between text_win32.cpp and text_edit_win32.cpp */
IDWriteFactory* mgl_win32_get_dwrite_factory(void);
void mgl_win32_parse_font_desc(const char *font_desc, _PangoFontDescription *out);
_PangoLayout* mgl_win32_layout_create(const char *font_desc);
void mgl_win32_layout_destroy(_PangoLayout *l);
void mgl_win32_layout_ensure_synced(_PangoLayout *l);
void mgl_win32_layout_set_text(_PangoLayout *l, const char *text, int len);
void mgl_win32_layout_set_wrap_width(_PangoLayout *l, int wrap_width);
void mgl_win32_layout_set_max_rows(_PangoLayout *l, int max_rows);
void mgl_win32_layout_get_pixel_size(_PangoLayout *l, int *out_w, int *out_h);

std::wstring mgl_utf8_to_utf16(const char *s, int len);
uint32_t mgl_utf8_byte_to_utf16_pos(const std::string &utf8, int byte_pos);
int mgl_utf16_pos_to_utf8_byte(const std::string &utf8, uint32_t utf16_pos);

#endif /* _WIN32 */
#endif /* MGL_TEXT_WIN32_INTERNAL_H */
