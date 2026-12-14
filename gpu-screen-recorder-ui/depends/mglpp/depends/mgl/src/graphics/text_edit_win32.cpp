#ifdef _WIN32

#include "text_win32_internal.h"

extern "C" {
#include "../../include/mgl/graphics/text_edit.h"
#include "../../include/mgl/window/window.h"
#include "../../include/mgl/window/event.h"
#include "../../include/mgl/window/key.h"
#include "../../include/mgl/window/mouse_button.h"
#include "../../include/mgl/mgl.h"
}

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <string>
#include <vector>

struct _GArray {
    std::string str;
};

static const std::string& real_str(const mgl_text_edit *e) {
    return e->buffer->str;
}

static const std::string& disp_str(const mgl_text_edit *e) {
    return (e->masked && e->display_buffer) ? e->display_buffer->str : e->buffer->str;
}

static int utf8_codepoint_len(unsigned char c) {
    if(c < 0x80) return 1;
    if((c & 0xE0) == 0xC0) return 2;
    if((c & 0xF0) == 0xE0) return 3;
    if((c & 0xF8) == 0xF0) return 4;
    return 1;
}

static int utf8_next(const std::string &s, int pos) {
    int n = (int)s.size();
    if(pos >= n) return n;
    pos += utf8_codepoint_len((unsigned char)s[pos]);
    return pos > n ? n : pos;
}

static int utf8_prev(const std::string &s, int pos) {
    if(pos <= 0) return 0;
    --pos;
    while(pos > 0 && (((unsigned char)s[pos]) & 0xC0) == 0x80)
        --pos;
    return pos;
}

static int utf8_count_codepoints(const std::string &s, int byte_len) {
    if(byte_len > (int)s.size()) byte_len = (int)s.size();
    int count = 0;
    for(int i = 0; i < byte_len; ) {
        i += utf8_codepoint_len((unsigned char)s[i]);
        ++count;
    }
    return count;
}

static int utf8_offset_to_byte(const std::string &s, int cp_idx) {
    int i = 0, n = (int)s.size(), c = 0;
    while(i < n && c < cp_idx) {
        i += utf8_codepoint_len((unsigned char)s[i]);
        ++c;
    }
    return i > n ? n : i;
}

static int encode_utf8(uint32_t cp, char out[5]) {
    if(cp < 0x80) { out[0] = (char)cp; out[1] = 0; return 1; }
    if(cp < 0x800) { out[0] = (char)(0xC0 | (cp >> 6)); out[1] = (char)(0x80 | (cp & 0x3F)); out[2] = 0; return 2; }
    if(cp < 0x10000) { out[0] = (char)(0xE0 | (cp >> 12)); out[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[2] = (char)(0x80 | (cp & 0x3F)); out[3] = 0; return 3; }
    if(cp <= 0x10FFFF) { out[0] = (char)(0xF0 | (cp >> 18)); out[1] = (char)(0x80 | ((cp >> 12) & 0x3F)); out[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[3] = (char)(0x80 | (cp & 0x3F)); out[4] = 0; return 4; }
    out[0] = '*'; out[1] = 0; return 1;
}

static int mask_byte_len(const mgl_text_edit *e) {
    char buf[5];
    return encode_utf8(e->mask_char ? e->mask_char : '*', buf);
}

static int real_to_layout_byte(const mgl_text_edit *e, int real_byte) {
    if(!e->masked) return real_byte;
    return utf8_count_codepoints(e->buffer->str, real_byte) * mask_byte_len(e);
}

static int layout_to_real_byte(const mgl_text_edit *e, int layout_byte) {
    if(!e->masked) return layout_byte;
    int cp = layout_byte / mask_byte_len(e);
    return utf8_offset_to_byte(e->buffer->str, cp);
}

static void rebuild_display_buffer(mgl_text_edit *e) {
    if(!e->display_buffer)
        e->display_buffer = new _GArray();
    char mbuf[5];
    int mlen = encode_utf8(e->mask_char ? e->mask_char : '*', mbuf);
    int cps = utf8_count_codepoints(e->buffer->str, (int)e->buffer->str.size());
    e->display_buffer->str.clear();
    e->display_buffer->str.reserve((size_t)cps * (size_t)mlen);
    for(int i = 0; i < cps; ++i)
        e->display_buffer->str.append(mbuf, (size_t)mlen);
}

static bool get_ordered_sel(const mgl_text_edit *e, int *lo, int *hi) {
    if(e->sel_byte < 0 || e->sel_byte == e->caret_byte) return false;
    *lo = std::min(e->caret_byte, e->sel_byte);
    *hi = std::max(e->caret_byte, e->sel_byte);
    return true;
}

static void begin_sel_move(mgl_text_edit *e, bool extend) {
    if(!extend) e->sel_byte = -1;
    else if(e->sel_byte < 0) e->sel_byte = e->caret_byte;
}

static void commit_edit(mgl_text_edit *e, int real_pos) {
    if(e->masked) rebuild_display_buffer(e);
    e->caret_byte = real_to_layout_byte(e, real_pos);
    e->prefer_prev_line = false;
    e->sel_byte = -1;
    e->goal_x_pu = -1;
    e->dirty = true;
    e->caret_blink_time_seconds = mgl_clock_get_elapsed_time_seconds(&e->caret_timer);
}

static int consume_selection(mgl_text_edit *e) {
    int lo, hi;
    if(get_ordered_sel(e, &lo, &hi)) {
        int rlo = layout_to_real_byte(e, lo);
        int rhi = layout_to_real_byte(e, hi);
        e->buffer->str.erase((size_t)rlo, (size_t)(rhi - rlo));
        e->sel_byte = -1;
        return rlo;
    }
    return layout_to_real_byte(e, e->caret_byte);
}

static bool is_word_char(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c >= 0x80;
}

static int format_number(double value, int max_decimals, char out_buf[32]) {
    int len = snprintf(out_buf, 32, "%.*f", max_decimals, value);
    if(len < 0 || len >= 32) { out_buf[0] = '\0'; return 0; }
    if(max_decimals > 0) {
        while(len > 0 && out_buf[len - 1] == '0') out_buf[--len] = '\0';
        if(len > 0 && out_buf[len - 1] == '.') out_buf[--len] = '\0';
    }
    if(strcmp(out_buf, "-0") == 0)
        len = snprintf(out_buf, 32, "0");
    return len;
}

struct CaretRect { int x, y, width, height; };

static CaretRect get_caret_rect(mgl_text_edit *e) {
    mgl_text_edit_sync(e);
    CaretRect r = { 0, 0, 2, (int)ceilf(e->layout ? e->layout->font_size_dip * 1.25f : 16.0f) };
    if(!e->layout || !e->layout->dwrite_layout) return r;

    uint32_t u16 = mgl_utf8_byte_to_utf16_pos(disp_str(e), e->caret_byte);
    FLOAT px = 0.0f, py = 0.0f;
    DWRITE_HIT_TEST_METRICS htm;
    if(SUCCEEDED(e->layout->dwrite_layout->HitTestTextPosition(u16, FALSE, &px, &py, &htm))) {
        r.x = (int)lroundf(px);
        r.y = (int)lroundf(htm.top);
        if(htm.height > 1.0f)
            r.height = (int)ceilf(htm.height);
    }
    return r;
}

static mgl_scissor scissor_sub(const mgl_scissor *parent, const mgl_scissor *child) {
    int x1 = std::max(child->position.x, parent->position.x);
    int y1 = std::max(child->position.y, parent->position.y);
    int x2 = std::min(child->position.x + child->size.x, parent->position.x + parent->size.x);
    int y2 = std::min(child->position.y + child->size.y, parent->position.y + parent->size.y);
    return { { x1, y1 }, { std::max(0, x2 - x1), std::max(0, y2 - y1) } };
}

extern "C" {

void mgl_text_edit_init(mgl_text_edit *editor, const char *font_str, int wrap_width) {
    memset(editor, 0, sizeof(*editor));
    mgl_text_renderer_init();

    editor->buffer = new _GArray();
    editor->display_buffer = nullptr;
    editor->layout = mgl_win32_layout_create(font_str);
    editor->font_desc = new _PangoFontDescription();
    mgl_win32_parse_font_desc(font_str, editor->font_desc);
    editor->wrap_width = wrap_width;
    editor->sel_byte = -1;
    editor->goal_x_pu = -1;
    editor->dirty = true;
    editor->mask_char = '*';
    mgl_clock_init(&editor->caret_timer);

    if(wrap_width > 0)
        mgl_win32_layout_set_wrap_width(editor->layout, wrap_width);
}

void mgl_text_edit_deinit(mgl_text_edit *editor) {
    if(editor->layout) { mgl_win32_layout_destroy(editor->layout); editor->layout = nullptr; }
    if(editor->font_desc) { delete editor->font_desc; editor->font_desc = nullptr; }
    if(editor->display_buffer) { delete editor->display_buffer; editor->display_buffer = nullptr; }
    if(editor->buffer) { delete editor->buffer; editor->buffer = nullptr; }
}

int mgl_text_edit_len(const mgl_text_edit *editor) {
    return editor->buffer ? (int)editor->buffer->str.size() : 0;
}

const char* mgl_text_edit_text(const mgl_text_edit *editor) {
    return editor->buffer ? editor->buffer->str.c_str() : "";
}

void mgl_text_edit_sync(mgl_text_edit *editor) {
    if(!editor->layout) return;
    if(editor->dirty) {
        const std::string &s = disp_str(editor);
        mgl_win32_layout_set_text(editor->layout, s.c_str(), (int)s.size());
        if(editor->single_paragraph_mode) {
            mgl_win32_layout_set_wrap_width(editor->layout, 0);
        } else if(editor->wrap_width > 0) {
            int inner = std::max(1, editor->wrap_width - editor->margin_left - editor->margin_right);
            mgl_win32_layout_set_wrap_width(editor->layout, inner);
        } else {
            mgl_win32_layout_set_wrap_width(editor->layout, 0);
        }
        editor->dirty = false;
    }
    mgl_win32_layout_ensure_synced(editor->layout);
}

void mgl_text_edit_set_single_paragraph_mode(mgl_text_edit *editor, bool setting) {
    editor->single_paragraph_mode = setting;
    editor->dirty = true;
}

void mgl_text_edit_set_number_mode(mgl_text_edit *editor, bool enabled, double min_val, double max_val) {
    editor->number_mode = enabled;
    editor->num_min = min_val;
    editor->num_max = max_val;
}

void mgl_text_edit_set_number_max_decimals(mgl_text_edit *editor, int max_decimals) {
    editor->num_max_decimals = max_decimals < 0 ? 0 : max_decimals;
}

void mgl_text_edit_clamp_number(mgl_text_edit *editor) {
    if(!editor->number_mode || !editor->buffer) return;
    char *endp = nullptr;
    double val = strtod(editor->buffer->str.c_str(), &endp);
    if(endp == editor->buffer->str.c_str())
        val = editor->num_min;
    val = std::max(editor->num_min, std::min(editor->num_max, val));
    char buf[32];
    format_number(val, editor->num_max_decimals, buf);
    mgl_text_edit_set_text(editor, buf);
}

void mgl_text_edit_set_mask_char(mgl_text_edit *editor, uint32_t mask_char) {
    editor->mask_char = mask_char ? mask_char : '*';
    if(editor->masked) {
        int real_caret = layout_to_real_byte(editor, editor->caret_byte);
        rebuild_display_buffer(editor);
        editor->caret_byte = real_to_layout_byte(editor, real_caret);
        editor->sel_byte = -1;
        editor->dirty = true;
    }
}

void mgl_text_edit_set_masked(mgl_text_edit *editor, bool masked) {
    if(editor->masked == masked) return;
    int real_caret = layout_to_real_byte(editor, editor->caret_byte);
    editor->masked = masked;
    if(masked) rebuild_display_buffer(editor);
    editor->caret_byte = real_to_layout_byte(editor, real_caret);
    editor->sel_byte = -1;
    editor->dirty = true;
}

bool mgl_text_edit_is_masked(const mgl_text_edit *editor) {
    return editor->masked;
}

void mgl_text_edit_set_text(mgl_text_edit *editor, const char *text) {
    if(!editor->buffer) return;
    editor->buffer->str = text ? text : "";
    commit_edit(editor, (int)editor->buffer->str.size());
}

void mgl_text_edit_insert(mgl_text_edit *editor, const char *str, int len) {
    if(!editor->buffer || !str) return;
    if(len < 0) len = (int)strlen(str);
    if(len <= 0) return;

    std::string to_insert(str, (size_t)len);
    if(editor->single_paragraph_mode) {
        to_insert.erase(std::remove(to_insert.begin(), to_insert.end(), '\n'), to_insert.end());
        to_insert.erase(std::remove(to_insert.begin(), to_insert.end(), '\r'), to_insert.end());
    }
    if(editor->number_mode) {
        std::string filtered;
        bool allow_neg = editor->num_min < 0.0;
        bool allow_dec = editor->num_max_decimals > 0;
        for(char c : to_insert) {
            if((c >= '0' && c <= '9') || (c == '-' && allow_neg) || (c == '.' && allow_dec))
                filtered.push_back(c);
        }
        to_insert = filtered;
    }
    if(to_insert.empty()) return;

    int pos = consume_selection(editor);
    editor->buffer->str.insert((size_t)pos, to_insert);
    commit_edit(editor, pos + (int)to_insert.size());
}

void mgl_text_edit_delete(mgl_text_edit *editor, int direction, int count) {
    if(!editor->buffer) return;
    int lo, hi;
    if(get_ordered_sel(editor, &lo, &hi)) {
        int pos = consume_selection(editor);
        commit_edit(editor, pos);
        return;
    }

    int real_pos = layout_to_real_byte(editor, editor->caret_byte);
    int target = real_pos;
    for(int i = 0; i < count; ++i) {
        target = (direction < 0) ? utf8_prev(editor->buffer->str, target) : utf8_next(editor->buffer->str, target);
    }
    int rlo = std::min(real_pos, target);
    int rhi = std::max(real_pos, target);
    if(rhi > rlo) {
        editor->buffer->str.erase((size_t)rlo, (size_t)(rhi - rlo));
        commit_edit(editor, rlo);
    }
}

mgl_range mgl_text_edit_get_selection(const mgl_text_edit *editor) {
    int lo, hi;
    if(!get_ordered_sel(editor, &lo, &hi))
        return { 0, 0 };
    int rlo = layout_to_real_byte(editor, lo);
    int rhi = layout_to_real_byte(editor, hi);
    return { rlo, rhi - rlo };
}

void mgl_text_edit_move_left(mgl_text_edit *editor, bool extend_selection) {
    int lo, hi;
    if(!extend_selection && get_ordered_sel(editor, &lo, &hi)) {
        editor->caret_byte = lo;
        editor->sel_byte = -1;
        return;
    }
    begin_sel_move(editor, extend_selection);
    editor->caret_byte = utf8_prev(disp_str(editor), editor->caret_byte);
    editor->goal_x_pu = -1;
    editor->caret_blink_time_seconds = mgl_clock_get_elapsed_time_seconds(&editor->caret_timer);
}

void mgl_text_edit_move_right(mgl_text_edit *editor, bool extend_selection) {
    int lo, hi;
    if(!extend_selection && get_ordered_sel(editor, &lo, &hi)) {
        editor->caret_byte = hi;
        editor->sel_byte = -1;
        return;
    }
    begin_sel_move(editor, extend_selection);
    editor->caret_byte = utf8_next(disp_str(editor), editor->caret_byte);
    editor->goal_x_pu = -1;
    editor->caret_blink_time_seconds = mgl_clock_get_elapsed_time_seconds(&editor->caret_timer);
}

void mgl_text_edit_move_word_left(mgl_text_edit *editor, bool extend_selection) {
    begin_sel_move(editor, extend_selection);
    const std::string &s = disp_str(editor);
    int p = editor->caret_byte;
    while(p > 0 && !is_word_char((unsigned char)s[utf8_prev(s, p)]))
        p = utf8_prev(s, p);
    while(p > 0 && is_word_char((unsigned char)s[utf8_prev(s, p)]))
        p = utf8_prev(s, p);
    editor->caret_byte = p;
    editor->goal_x_pu = -1;
}

void mgl_text_edit_move_word_right(mgl_text_edit *editor, bool extend_selection) {
    begin_sel_move(editor, extend_selection);
    const std::string &s = disp_str(editor);
    int n = (int)s.size();
    int p = editor->caret_byte;
    while(p < n && is_word_char((unsigned char)s[p]))
        p = utf8_next(s, p);
    while(p < n && !is_word_char((unsigned char)s[p]))
        p = utf8_next(s, p);
    editor->caret_byte = p;
    editor->goal_x_pu = -1;
}

void mgl_text_edit_delete_word(mgl_text_edit *editor, int direction) {
    int lo, hi;
    if(get_ordered_sel(editor, &lo, &hi)) {
        mgl_text_edit_delete(editor, direction, 1);
        return;
    }
    int start = editor->caret_byte;
    if(direction < 0) mgl_text_edit_move_word_left(editor, false);
    else mgl_text_edit_move_word_right(editor, false);
    int end = editor->caret_byte;
    int rlo = layout_to_real_byte(editor, std::min(start, end));
    int rhi = layout_to_real_byte(editor, std::max(start, end));
    if(rhi > rlo) {
        editor->buffer->str.erase((size_t)rlo, (size_t)(rhi - rlo));
        commit_edit(editor, rlo);
    }
}

void mgl_text_edit_move_vertical(mgl_text_edit *editor, int direction, bool extend_selection) {
    mgl_text_edit_sync(editor);
    begin_sel_move(editor, extend_selection);
    CaretRect c = get_caret_rect(editor);
    if(editor->goal_x_pu < 0) editor->goal_x_pu = c.x;
    int target_y = c.y + direction * std::max(1, c.height) + c.height / 2;
    if(target_y < 0) {
        editor->caret_byte = 0;
        return;
    }
    BOOL isTrailing = FALSE, isInside = FALSE;
    DWRITE_HIT_TEST_METRICS htm;
    if(editor->layout && editor->layout->dwrite_layout &&
       SUCCEEDED(editor->layout->dwrite_layout->HitTestPoint((FLOAT)editor->goal_x_pu, (FLOAT)target_y, &isTrailing, &isInside, &htm))) {
        uint32_t u16 = htm.textPosition + (isTrailing ? htm.length : 0);
        editor->caret_byte = mgl_utf16_pos_to_utf8_byte(disp_str(editor), u16);
    }
}

void mgl_text_edit_move_home(mgl_text_edit *editor, bool extend_selection) {
    begin_sel_move(editor, extend_selection);
    const std::string &s = disp_str(editor);
    int p = editor->caret_byte;
    while(p > 0 && s[p - 1] != '\n') --p;
    editor->caret_byte = p;
    editor->goal_x_pu = -1;
}

void mgl_text_edit_move_end(mgl_text_edit *editor, bool extend_selection) {
    begin_sel_move(editor, extend_selection);
    const std::string &s = disp_str(editor);
    int n = (int)s.size();
    int p = editor->caret_byte;
    while(p < n && s[p] != '\n') ++p;
    editor->caret_byte = p;
    editor->goal_x_pu = -1;
}

void mgl_text_edit_set_caret_from_mouse(mgl_text_edit *editor, int mouse_x, int mouse_y, bool extend_selection) {
    mgl_text_edit_sync(editor);
    begin_sel_move(editor, extend_selection);
    int scroll_off = (editor->single_paragraph_mode && editor->wrap_width > 0) ? editor->scroll_x : 0;
    float lx = (float)std::max(0, mouse_x - editor->margin_left + scroll_off);
    float ly = (float)std::max(0, mouse_y - editor->margin_top);

    BOOL isTrailing = FALSE, isInside = FALSE;
    DWRITE_HIT_TEST_METRICS htm;
    if(editor->layout && editor->layout->dwrite_layout &&
       SUCCEEDED(editor->layout->dwrite_layout->HitTestPoint(lx, ly, &isTrailing, &isInside, &htm))) {
        uint32_t u16 = htm.textPosition + (isTrailing ? htm.length : 0);
        editor->caret_byte = mgl_utf16_pos_to_utf8_byte(disp_str(editor), u16);
    }
    editor->goal_x_pu = -1;
    editor->caret_blink_time_seconds = mgl_clock_get_elapsed_time_seconds(&editor->caret_timer);
}

bool mgl_text_edit_handle_event(mgl_text_edit *editor, const mgl_event *event) {
    if(!event) return false;
    mgl_window *window = mgl_get_context()->current_window;

    switch(event->type) {
        case MGL_EVENT_MOUSE_BUTTON_PRESSED: {
            if(event->mouse_button.button == MGL_BUTTON_LEFT) {
                mgl_vec2i sz = mgl_text_edit_get_size(editor, true);
                int mx = event->mouse_button.x;
                int my = event->mouse_button.y;
                bool inside = mx >= (int)editor->position.x && mx <= (int)editor->position.x + sz.x &&
                              my >= (int)editor->position.y && my <= (int)editor->position.y + sz.y;
                if(inside) {
                    mgl_text_edit_set_focused(editor, true);
                    editor->mouse_dragging = true;
                    mgl_text_edit_set_caret_from_mouse(editor, mx - (int)editor->position.x, my - (int)editor->position.y, event->mouse_button.key_states.shift);
                    return true;
                } else if(editor->focused) {
                    mgl_text_edit_set_focused(editor, false);
                }
            }
            return false;
        }
        case MGL_EVENT_MOUSE_BUTTON_RELEASED: {
            if(event->mouse_button.button == MGL_BUTTON_LEFT && editor->mouse_dragging) {
                editor->mouse_dragging = false;
                return true;
            }
            return false;
        }
        case MGL_EVENT_MOUSE_MOVED: {
            if(editor->mouse_dragging) {
                mgl_text_edit_set_caret_from_mouse(editor, event->mouse_move.x - (int)editor->position.x, event->mouse_move.y - (int)editor->position.y, true);
                return true;
            }
            return false;
        }
        case MGL_EVENT_TEXT_ENTERED: {
            if(!editor->focused) return false;
            if(event->text.size > 0) {
                mgl_text_edit_insert(editor, event->text.str, event->text.size);
                return true;
            }
            return false;
        }
        case MGL_EVENT_KEY_PRESSED: {
            if(!editor->focused) return false;
            bool ctrl = event->key.key_states.control;
            bool shift = event->key.key_states.shift;
            switch(event->key.code) {
                case MGL_KEY_BACKSPACE:
                    if(ctrl) mgl_text_edit_delete_word(editor, -1);
                    else mgl_text_edit_delete(editor, -1, 1);
                    return true;
                case MGL_KEY_DELETE:
                    if(ctrl) mgl_text_edit_delete_word(editor, 1);
                    else mgl_text_edit_delete(editor, 1, 1);
                    return true;
                case MGL_KEY_LEFT:
                    if(ctrl) mgl_text_edit_move_word_left(editor, shift);
                    else mgl_text_edit_move_left(editor, shift);
                    return true;
                case MGL_KEY_RIGHT:
                    if(ctrl) mgl_text_edit_move_word_right(editor, shift);
                    else mgl_text_edit_move_right(editor, shift);
                    return true;
                case MGL_KEY_UP:
                    if(!editor->single_paragraph_mode) { mgl_text_edit_move_vertical(editor, -1, shift); return true; }
                    return false;
                case MGL_KEY_DOWN:
                    if(!editor->single_paragraph_mode) { mgl_text_edit_move_vertical(editor, 1, shift); return true; }
                    return false;
                case MGL_KEY_HOME:
                    mgl_text_edit_move_home(editor, shift);
                    return true;
                case MGL_KEY_END:
                    mgl_text_edit_move_end(editor, shift);
                    return true;
                case MGL_KEY_ENTER:
                case MGL_KEY_NUMPAD_ENTER:
                    if(!editor->single_paragraph_mode) {
                        mgl_text_edit_insert(editor, "\n", 1);
                        return true;
                    }
                    return false;
                case MGL_KEY_A:
                    if(ctrl) {
                        editor->sel_byte = 0;
                        editor->caret_byte = (int)disp_str(editor).size();
                        return true;
                    }
                    return false;
                case MGL_KEY_C:
                    if(ctrl && window) {
                        mgl_range r = mgl_text_edit_get_selection(editor);
                        if(r.length > 0)
                            mgl_window_set_clipboard(window, real_str(editor).c_str() + r.start, (size_t)r.length);
                        return true;
                    }
                    return false;
                case MGL_KEY_X:
                    if(ctrl && window) {
                        mgl_range r = mgl_text_edit_get_selection(editor);
                        if(r.length > 0) {
                            mgl_window_set_clipboard(window, real_str(editor).c_str() + r.start, (size_t)r.length);
                            mgl_text_edit_delete(editor, -1, 1);
                        }
                        return true;
                    }
                    return false;
                case MGL_KEY_V:
                    if(ctrl && window) {
                        char *clip = nullptr;
                        size_t clip_len = 0;
                        if(mgl_window_get_clipboard_string(window, &clip, &clip_len) && clip && clip_len > 0) {
                            mgl_text_edit_insert(editor, clip, (int)clip_len);
                            free(clip);
                        }
                        return true;
                    }
                    return false;
                default:
                    return false;
            }
        }
        default:
            return false;
    }
}

bool mgl_text_edit_is_focused(const mgl_text_edit *editor) {
    return editor->focused;
}

void mgl_text_edit_set_focused(mgl_text_edit *editor, bool focused) {
    editor->focused = focused;
    if(focused) {
        editor->caret_blink_time_seconds = mgl_clock_get_elapsed_time_seconds(&editor->caret_timer);
        return;
    }
    editor->sel_byte = -1;
    editor->mouse_dragging = false;
    mgl_text_edit_clamp_number(editor);
    if(editor->single_paragraph_mode && editor->wrap_width > 0) {
        mgl_vec2i ts = mgl_text_edit_get_size(editor, false);
        if(ts.x <= editor->wrap_width)
            editor->scroll_x = 0;
    }
}

static void update_scroll(mgl_text_edit *editor) {
    if(!editor->single_paragraph_mode || editor->wrap_width <= 0)
        return;
    int vis_w = editor->wrap_width - editor->margin_left - editor->margin_right;
    CaretRect c = get_caret_rect(editor);
    if(c.x < editor->scroll_x) editor->scroll_x = c.x;
    else if(c.x + c.width > editor->scroll_x + vis_w) editor->scroll_x = c.x + c.width - vis_w;
    if(editor->scroll_x < 0) editor->scroll_x = 0;
}

void mgl_text_edit_draw(mgl_text_edit *editor, mgl_color color) {
    mgl_text_edit_sync(editor);
    update_scroll(editor);
    mgl_text_renderer *tr = mgl_get_text_renderer();
    mgl_context *ctx = mgl_get_context();

    bool scrollable = editor->single_paragraph_mode && editor->wrap_width > 0;
    float origin_x = editor->position.x + (float)editor->margin_left - (scrollable ? (float)editor->scroll_x : 0.0f);
    float origin_y = editor->position.y + (float)editor->margin_top;

    mgl_window *window = ctx->current_window;
    mgl_scissor saved_scissor;
    if(scrollable && window) {
        mgl_window_get_scissor(window, &saved_scissor);
        int lw = 0, lh = 0;
        mgl_win32_layout_get_pixel_size(editor->layout, &lw, &lh);
        int inner_w = std::max(0, editor->wrap_width - editor->margin_left - editor->margin_right);
        mgl_scissor child = { { (int)editor->position.x + editor->margin_left, (int)editor->position.y + editor->margin_top }, { inner_w, std::max(lh, (int)ceilf(editor->layout->font_size_dip * 1.5f)) } };
        mgl_scissor clipped = scissor_sub(&saved_scissor, &child);
        mgl_window_set_scissor(window, &clipped);
    }

    /* Render selection highlight */
    int lo, hi;
    if(get_ordered_sel(editor, &lo, &hi) && editor->layout && editor->layout->dwrite_layout) {
        uint32_t u16_lo = mgl_utf8_byte_to_utf16_pos(disp_str(editor), lo);
        uint32_t u16_hi = mgl_utf8_byte_to_utf16_pos(disp_str(editor), hi);
        if(u16_hi > u16_lo) {
            UINT32 count = 0;
            editor->layout->dwrite_layout->HitTestTextRange(u16_lo, u16_hi - u16_lo, 0.0f, 0.0f, nullptr, 0, &count);
            if(count > 0) {
                std::vector<DWRITE_HIT_TEST_METRICS> hts(count);
                if(SUCCEEDED(editor->layout->dwrite_layout->HitTestTextRange(u16_lo, u16_hi - u16_lo, 0.0f, 0.0f, hts.data(), count, &count))) {
                    ctx->gl.glDisable(GL_TEXTURE_2D);
                    ctx->gl.glColor4ub(63, 89, 153, (uint8_t)(178 * ((int)color.a) / 255));
                    for(UINT32 i = 0; i < count; ++i) {
                        float sx = origin_x + hts[i].left;
                        float sy = origin_y + hts[i].top;
                        float sx2 = sx + hts[i].width;
                        float sy2 = sy + hts[i].height;
                        ctx->gl.glBegin(GL_QUADS);
                        ctx->gl.glVertex3f(sx, sy, 0.0f);
                        ctx->gl.glVertex3f(sx2, sy, 0.0f);
                        ctx->gl.glVertex3f(sx2, sy2, 0.0f);
                        ctx->gl.glVertex3f(sx, sy2, 0.0f);
                        ctx->gl.glEnd();
                    }
                    ctx->gl.glEnable(GL_TEXTURE_2D);
                }
            }
        }
    }

    mgl_text_renderer_render_layout(tr, editor->layout, origin_x, origin_y);
    mgl_text_renderer_flush_and_draw(tr, color);

    if(editor->focused) {
        int64_t ms = (int64_t)((mgl_clock_get_elapsed_time_seconds(&editor->caret_timer) - editor->caret_blink_time_seconds) * 1000.0);
        if((ms % 1000) < 500) {
            CaretRect caret = get_caret_rect(editor);
            ctx->gl.glDisable(GL_TEXTURE_2D);
            ctx->gl.glColor4ub(229, 229, 255, color.a);
            ctx->gl.glBegin(GL_QUADS);
            ctx->gl.glVertex3f(origin_x + caret.x, origin_y + caret.y, 0.0f);
            ctx->gl.glVertex3f(origin_x + caret.x + caret.width, origin_y + caret.y, 0.0f);
            ctx->gl.glVertex3f(origin_x + caret.x + caret.width, origin_y + caret.y + caret.height, 0.0f);
            ctx->gl.glVertex3f(origin_x + caret.x, origin_y + caret.y + caret.height, 0.0f);
            ctx->gl.glEnd();
            ctx->gl.glEnable(GL_TEXTURE_2D);
        }
    }

    if(scrollable && window)
        mgl_window_set_scissor(window, &saved_scissor);
}

mgl_vec2i mgl_text_edit_get_size(mgl_text_edit *editor, bool use_wrap_width) {
    mgl_text_edit_sync(editor);
    int lw = 0, lh = 0;
    mgl_win32_layout_get_pixel_size(editor->layout, &lw, &lh);
    int min_h = editor->layout ? (int)ceilf(editor->layout->font_size_dip * 1.35f) : 16;
    if(lh < min_h) lh = min_h;
    int width = (use_wrap_width && editor->wrap_width > 0) ? editor->wrap_width : (lw + editor->margin_left + editor->margin_right);
    return { width, lh + editor->margin_top + editor->margin_bottom };
}

void mgl_text_edit_set_position(mgl_text_edit *editor, mgl_vec2f position) {
    editor->position = position;
}

mgl_vec2f mgl_text_edit_get_position(mgl_text_edit *editor) {
    return editor->position;
}

void mgl_text_edit_set_margins(mgl_text_edit *editor, int left, int top, int right, int bottom) {
    editor->margin_left = left;
    editor->margin_top = top;
    editor->margin_right = right;
    editor->margin_bottom = bottom;
    editor->dirty = true;
}

} /* extern "C" */

#endif /* _WIN32 */
