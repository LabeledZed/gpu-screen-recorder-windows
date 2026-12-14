#ifdef _WIN32

#include "text_win32_internal.h"

extern "C" {
#include "../../include/mgl/graphics/text.h"
#include "../../include/mgl/mgl.h"
}

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <algorithm>
#include <unordered_map>
#include <vector>

#define ATLAS_W 1024
#define ATLAS_H 1024
#define ATLAS_PAD 2

static mgl_text_renderer g_renderer;
static bool g_text_renderer_initialized = false;
static bool g_font_atlas_initialized = false;
static IDWriteFactory *g_dwrite_factory = nullptr;
static uint8_t g_gamma_lut[256];
static bool g_gamma_built = false;

struct DWriteGlyphKey {
    IDWriteFontFace *face;
    uint32_t em_size_q8;
    uint16_t glyph_index;
    bool operator==(const DWriteGlyphKey &o) const {
        return face == o.face && em_size_q8 == o.em_size_q8 && glyph_index == o.glyph_index;
    }
};

struct DWriteGlyphKeyHash {
    size_t operator()(const DWriteGlyphKey &k) const {
        size_t h = std::hash<uintptr_t>{}((uintptr_t)k.face);
        h ^= (size_t)k.em_size_q8 * 2654435761u + 0x9e3779b9u + (h << 6) + (h >> 2);
        h ^= (size_t)k.glyph_index * 2246822519u + 0x9e3779b9u + (h << 6) + (h >> 2);
        return h;
    }
};

static std::unordered_map<DWriteGlyphKey, mgl_glyph_entry, DWriteGlyphKeyHash> g_glyph_cache;
static std::vector<IDWriteFontFace*> g_retained_faces;

static void retain_font_face(IDWriteFontFace *face) {
    for(auto *f : g_retained_faces) {
        if(f == face) return;
    }
    face->AddRef();
    g_retained_faces.push_back(face);
}

static void release_retained_faces(void) {
    for(auto *f : g_retained_faces) {
        f->Release();
    }
    g_retained_faces.clear();
}

static void build_gamma_lut(float gamma) {
    float inv_gamma = 1.0f / gamma;
    g_gamma_lut[0] = 0;
    g_gamma_lut[255] = 255;
    for(int i = 1; i < 255; ++i) {
        float c = powf((float)i / 255.0f, inv_gamma);
        int v = (int)(c * 255.0f + 0.5f);
        g_gamma_lut[i] = (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
    }
}

std::wstring mgl_utf8_to_utf16(const char *s, int len) {
    if(!s || len == 0)
        return L"";
    if(len < 0)
        len = (int)strlen(s);
    if(len == 0)
        return L"";
    int wlen = MultiByteToWideChar(CP_UTF8, 0, s, len, nullptr, 0);
    if(wlen <= 0)
        return L"";
    std::wstring out((size_t)wlen, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, len, &out[0], wlen);
    return out;
}

uint32_t mgl_utf8_byte_to_utf16_pos(const std::string &utf8, int byte_pos) {
    if(byte_pos <= 0) return 0;
    if(byte_pos > (int)utf8.size()) byte_pos = (int)utf8.size();
    uint32_t u16 = 0;
    int i = 0;
    while(i < byte_pos) {
        unsigned char c = (unsigned char)utf8[i];
        if(c < 0x80) { i += 1; u16 += 1; }
        else if((c & 0xE0) == 0xC0) { i += 2; u16 += 1; }
        else if((c & 0xF0) == 0xE0) { i += 3; u16 += 1; }
        else if((c & 0xF8) == 0xF0) { i += 4; u16 += 2; } /* surrogate pair */
        else { i += 1; u16 += 1; }
    }
    return u16;
}

int mgl_utf16_pos_to_utf8_byte(const std::string &utf8, uint32_t utf16_pos) {
    uint32_t u16 = 0;
    int i = 0;
    int n = (int)utf8.size();
    while(i < n && u16 < utf16_pos) {
        unsigned char c = (unsigned char)utf8[i];
        if(c < 0x80) { i += 1; u16 += 1; }
        else if((c & 0xE0) == 0xC0) { i += 2; u16 += 1; }
        else if((c & 0xF0) == 0xE0) { i += 3; u16 += 1; }
        else if((c & 0xF8) == 0xF0) { i += 4; u16 += 2; }
        else { i += 1; u16 += 1; }
    }
    return i > n ? n : i;
}

IDWriteFactory* mgl_win32_get_dwrite_factory(void) {
    if(!g_dwrite_factory) {
        static const GUID kIID_IDWriteFactory = {
            0xb859ee5a, 0xd838, 0x4b5b, { 0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48 }
        };
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, kIID_IDWriteFactory, (IUnknown**)&g_dwrite_factory);
    }
    return g_dwrite_factory;
}

static bool iequals(const std::string &a, const char *b) {
    size_t blen = strlen(b);
    if(a.size() != blen) return false;
    for(size_t i = 0; i < blen; ++i) {
        if(tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
            return false;
    }
    return true;
}

void mgl_win32_parse_font_desc(const char *font_desc, _PangoFontDescription *out) {
    out->font_desc_str = font_desc ? font_desc : "Segoe UI 10";
    out->weight = DWRITE_FONT_WEIGHT_NORMAL;
    out->style = DWRITE_FONT_STYLE_NORMAL;
    out->font_size_pt = 10.0f;
    bool is_px = false;

    std::vector<std::string> tokens;
    std::string cur;
    for(char c : out->font_desc_str) {
        if(c == ' ' || c == '\t' || c == ',') {
            if(!cur.empty()) { tokens.push_back(cur); cur.clear(); }
        } else {
            cur.push_back(c);
        }
    }
    if(!cur.empty()) tokens.push_back(cur);

    /* Parse trailing numeric size (e.g. "12", "11.000000", "14px") */
    if(!tokens.empty()) {
        std::string last = tokens.back();
        bool has_px = false;
        if(last.size() > 2 && tolower((unsigned char)last[last.size()-2]) == 'p' && tolower((unsigned char)last[last.size()-1]) == 'x') {
            has_px = true;
            last.resize(last.size() - 2);
        }
        char *endp = nullptr;
        float val = strtof(last.c_str(), &endp);
        if(endp != last.c_str() && *endp == '\0' && val > 0.0f) {
            out->font_size_pt = val;
            is_px = has_px;
            tokens.pop_back();
        }
    }

    /* Strip style/weight keywords from the end */
    while(!tokens.empty()) {
        const std::string &t = tokens.back();
        if(iequals(t, "bold")) { out->weight = DWRITE_FONT_WEIGHT_BOLD; tokens.pop_back(); }
        else if(iequals(t, "semibold") || iequals(t, "demibold")) { out->weight = DWRITE_FONT_WEIGHT_SEMI_BOLD; tokens.pop_back(); }
        else if(iequals(t, "medium")) { out->weight = DWRITE_FONT_WEIGHT_MEDIUM; tokens.pop_back(); }
        else if(iequals(t, "light")) { out->weight = DWRITE_FONT_WEIGHT_LIGHT; tokens.pop_back(); }
        else if(iequals(t, "extrabold") || iequals(t, "ultrabold") || iequals(t, "heavy") || iequals(t, "black")) { out->weight = DWRITE_FONT_WEIGHT_EXTRA_BOLD; tokens.pop_back(); }
        else if(iequals(t, "regular") || iequals(t, "normal") || iequals(t, "book")) { tokens.pop_back(); }
        else if(iequals(t, "italic")) { out->style = DWRITE_FONT_STYLE_ITALIC; tokens.pop_back(); }
        else if(iequals(t, "oblique")) { out->style = DWRITE_FONT_STYLE_OBLIQUE; tokens.pop_back(); }
        else break;
    }

    std::string family;
    for(size_t i = 0; i < tokens.size(); ++i) {
        if(i > 0) family += ' ';
        family += tokens[i];
    }

    if(family.empty() || iequals(family, "sans") || iequals(family, "sans-serif") ||
       iequals(family, "cantarell") || iequals(family, "adwaita sans") || iequals(family, "ubuntu") || iequals(family, "noto sans")) {
        family = "Segoe UI";
    } else if(iequals(family, "monospace") || iequals(family, "mono") || iequals(family, "dejavu sans mono")) {
        family = "Consolas";
    }

    out->font_family = mgl_utf8_to_utf16(family.c_str(), (int)family.size());
    out->font_size_dip = is_px ? out->font_size_pt : (out->font_size_pt * (96.0f / 72.0f));
    if(out->font_size_dip < 1.0f)
        out->font_size_dip = 12.0f;
}

/* Atlas helpers */
static void win32_font_atlas_init(mgl_font_atlas *atlas) {
    mgl_context *context = mgl_get_context();
    if(!g_gamma_built) {
        g_gamma_built = true;
        build_gamma_lut(1.6f);
    }

    atlas->width = ATLAS_W;
    atlas->height = ATLAS_H;
    atlas->pixels = (uint8_t*)calloc(1, (size_t)atlas->width * (size_t)atlas->height);
    atlas->dirty = false;
    atlas->shelf_x = ATLAS_PAD;
    atlas->shelf_y = ATLAS_PAD;
    atlas->shelf_h = 0;

    context->gl.glGenTextures(1, &atlas->texture);
    context->gl.glBindTexture(GL_TEXTURE_2D, atlas->texture);
    context->gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    context->gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    context->gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    context->gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    context->gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, atlas->width, atlas->height, 0, GL_ALPHA, GL_UNSIGNED_BYTE, nullptr);
    context->gl.glBindTexture(GL_TEXTURE_2D, 0);
}

static void win32_font_atlas_deinit(mgl_font_atlas *atlas) {
    mgl_context *context = mgl_get_context();
    if(atlas->texture && context && context->gl.glDeleteTextures) {
        context->gl.glDeleteTextures(1, &atlas->texture);
        atlas->texture = 0;
    }
    free(atlas->pixels);
    atlas->pixels = nullptr;
    g_glyph_cache.clear();
    release_retained_faces();
}

static bool win32_font_atlas_grow(mgl_font_atlas *atlas, mgl_quad_batch *batch) {
    mgl_context *context = mgl_get_context();
    int new_height = atlas->height * 2;
    if(new_height > 8192)
        return false;

    uint8_t *new_pixels = (uint8_t*)calloc(1, (size_t)atlas->width * (size_t)new_height);
    if(!new_pixels)
        return false;

    memcpy(new_pixels, atlas->pixels, (size_t)atlas->width * (size_t)atlas->height);
    free(atlas->pixels);
    atlas->pixels = new_pixels;

    float v_scale = (float)atlas->height / (float)new_height;
    for(auto &kv : g_glyph_cache) {
        kv.second.v0 *= v_scale;
        kv.second.v1 *= v_scale;
    }
    if(batch && batch->verts) {
        for(uint32_t i = 0; i < batch->vert_count; ++i)
            batch->verts[i].v *= v_scale;
    }

    atlas->height = new_height;
    context->gl.glBindTexture(GL_TEXTURE_2D, atlas->texture);
    context->gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, atlas->width, atlas->height, 0, GL_ALPHA, GL_UNSIGNED_BYTE, nullptr);
    context->gl.glBindTexture(GL_TEXTURE_2D, 0);
    atlas->dirty = true;
    return true;
}

static bool win32_font_atlas_insert(mgl_font_atlas *atlas, mgl_quad_batch *batch, const uint8_t *cov, int w, int h, int *out_x, int *out_y) {
    if(atlas->shelf_x + w + ATLAS_PAD > atlas->width) {
        atlas->shelf_y += atlas->shelf_h + ATLAS_PAD;
        atlas->shelf_x = ATLAS_PAD;
        atlas->shelf_h = 0;
    }
    if(atlas->shelf_y + h + ATLAS_PAD > atlas->height) {
        if(!win32_font_atlas_grow(atlas, batch))
            return false;
    }

    int ax = atlas->shelf_x;
    int ay = atlas->shelf_y;
    for(int row = 0; row < h; ++row) {
        memcpy(atlas->pixels + (size_t)(ay + row) * (size_t)atlas->width + (size_t)ax,
               cov + (size_t)row * (size_t)w, (size_t)w);
    }

    atlas->shelf_x += w + ATLAS_PAD;
    if(h > atlas->shelf_h)
        atlas->shelf_h = h;
    atlas->dirty = true;
    *out_x = ax;
    *out_y = ay;
    return true;
}

static const mgl_glyph_entry* get_or_rasterize_glyph(mgl_font_atlas *atlas, mgl_quad_batch *batch, IDWriteFontFace *face, float em_size, uint16_t glyph_index) {
    uint32_t em_q8 = (uint32_t)(em_size * 64.0f + 0.5f);
    DWriteGlyphKey key = { face, em_q8, glyph_index };
    auto it = g_glyph_cache.find(key);
    if(it != g_glyph_cache.end())
        return &it->second;

    retain_font_face(face);
    mgl_glyph_entry entry;
    memset(&entry, 0, sizeof(entry));

    IDWriteFactory *factory = mgl_win32_get_dwrite_factory();
    if(factory) {
        FLOAT adv = 0.0f;
        DWRITE_GLYPH_OFFSET off = { 0.0f, 0.0f };
        DWRITE_GLYPH_RUN run;
        memset(&run, 0, sizeof(run));
        run.fontFace = face;
        run.fontEmSize = em_size;
        run.glyphCount = 1;
        run.glyphIndices = &glyph_index;
        run.glyphAdvances = &adv;
        run.glyphOffsets = &off;
        run.isSideways = FALSE;
        run.bidiLevel = 0;

        IDWriteGlyphRunAnalysis *analysis = nullptr;
        HRESULT hr = factory->CreateGlyphRunAnalysis(
            &run, 1.0f, nullptr,
            DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
            DWRITE_MEASURING_MODE_NATURAL,
            0.0f, 0.0f, &analysis);
        if(SUCCEEDED(hr) && analysis) {
            RECT bounds = { 0, 0, 0, 0 };
            DWRITE_TEXTURE_TYPE tex_type = DWRITE_TEXTURE_CLEARTYPE_3x1;
            hr = analysis->GetAlphaTextureBounds(tex_type, &bounds);
            if(FAILED(hr) || bounds.right <= bounds.left || bounds.bottom <= bounds.top) {
                tex_type = DWRITE_TEXTURE_ALIASED_1x1;
                hr = analysis->GetAlphaTextureBounds(tex_type, &bounds);
            }

            int bw = bounds.right - bounds.left;
            int bh = bounds.bottom - bounds.top;
            if(SUCCEEDED(hr) && bw > 0 && bh > 0 && bw <= 512 && bh <= 512) {
                const int bpp = (tex_type == DWRITE_TEXTURE_CLEARTYPE_3x1) ? 3 : 1;
                std::vector<uint8_t> raw((size_t)bw * (size_t)bh * (size_t)bpp, 0);
                if(SUCCEEDED(analysis->CreateAlphaTexture(tex_type, &bounds, raw.data(), (UINT32)raw.size()))) {
                    std::vector<uint8_t> cov((size_t)bw * (size_t)bh, 0);
                    if(bpp == 3) {
                        for(int i = 0; i < bw * bh; ++i) {
                            int avg = ((int)raw[i * 3 + 0] + (int)raw[i * 3 + 1] + (int)raw[i * 3 + 2] + 1) / 3;
                            cov[(size_t)i] = g_gamma_lut[avg > 255 ? 255 : avg];
                        }
                    } else {
                        for(int i = 0; i < bw * bh; ++i)
                            cov[(size_t)i] = g_gamma_lut[raw[(size_t)i]];
                    }

                    int ax = 0, ay = 0;
                    if(win32_font_atlas_insert(atlas, batch, cov.data(), bw, bh, &ax, &ay)) {
                        entry.u0 = (float)ax / (float)atlas->width;
                        entry.v0 = (float)ay / (float)atlas->height;
                        entry.u1 = (float)(ax + bw) / (float)atlas->width;
                        entry.v1 = (float)(ay + bh) / (float)atlas->height;
                        entry.width = bw;
                        entry.height = bh;
                        entry.bearing_x = bounds.left;
                        entry.bearing_y = -bounds.top;
                    }
                }
            }
            analysis->Release();
        }
    }

    auto inserted = g_glyph_cache.emplace(key, entry);
    return &inserted.first->second;
}

/* Custom IDWriteTextRenderer pushing glyph quads into mgl_quad_batch */
class MglDWriteRenderer : public IDWriteTextRenderer {
public:
    mgl_text_renderer *renderer;

    explicit MglDWriteRenderer(mgl_text_renderer *r) : renderer(r) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppvObject) override {
        if(!ppvObject) return E_POINTER;
        static const GUID kIID_IUnknown = {
            0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 }
        };
        static const GUID kIID_IDWritePixelSnapping = {
            0xeaf3a2da, 0xecf4, 0x4d24, { 0xb6, 0x44, 0xb3, 0x4f, 0x68, 0x42, 0x02, 0x4b }
        };
        static const GUID kIID_IDWriteTextRenderer = {
            0xef8a8135, 0x5cc6, 0x45fe, { 0x88, 0x25, 0xc5, 0xa0, 0x72, 0x4e, 0xb8, 0x19 }
        };
        if(IsEqualGUID(riid, kIID_IUnknown) ||
           IsEqualGUID(riid, kIID_IDWritePixelSnapping) ||
           IsEqualGUID(riid, kIID_IDWriteTextRenderer)) {
            *ppvObject = static_cast<IDWriteTextRenderer*>(this);
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL *isDisabled) override {
        *isDisabled = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX *transform) override {
        transform->m11 = 1.0f; transform->m12 = 0.0f;
        transform->m21 = 0.0f; transform->m22 = 1.0f;
        transform->dx = 0.0f;  transform->dy = 0.0f;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT *pixelsPerDip) override {
        *pixelsPerDip = 1.0f;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawGlyphRun(
        void*,
        FLOAT baselineOriginX,
        FLOAT baselineOriginY,
        DWRITE_MEASURING_MODE,
        DWRITE_GLYPH_RUN const *glyphRun,
        DWRITE_GLYPH_RUN_DESCRIPTION const*,
        IUnknown*) override
    {
        if(!glyphRun || !glyphRun->fontFace || glyphRun->glyphCount == 0)
            return S_OK;

        float pen_x = 0.0f;
        for(UINT32 i = 0; i < glyphRun->glyphCount; ++i) {
            uint16_t gi = glyphRun->glyphIndices[i];
            float adv = glyphRun->glyphAdvances ? glyphRun->glyphAdvances[i] : 0.0f;
            float off_x = glyphRun->glyphOffsets ? glyphRun->glyphOffsets[i].advanceOffset : 0.0f;
            float off_y = glyphRun->glyphOffsets ? glyphRun->glyphOffsets[i].ascenderOffset : 0.0f;

            const mgl_glyph_entry *entry = get_or_rasterize_glyph(&renderer->atlas, &renderer->batch, glyphRun->fontFace, glyphRun->fontEmSize, gi);
            if(entry && entry->width > 0 && entry->height > 0) {
                float gx = baselineOriginX + pen_x + off_x + (float)entry->bearing_x;
                float gy = baselineOriginY - off_y - (float)entry->bearing_y;
                mgl_batch_push_quad(&renderer->batch,
                                    floorf(gx + 0.5f), floorf(gy + 0.5f),
                                    (float)entry->width, (float)entry->height,
                                    entry->u0, entry->v0, entry->u1, entry->v1);
            }
            pen_x += adv;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, DWRITE_UNDERLINE const*, IUnknown*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, DWRITE_STRIKETHROUGH const*, IUnknown*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void *clientDrawingContext, FLOAT originX, FLOAT originY, IDWriteInlineObject *inlineObject, BOOL isSideways, BOOL isRightToLeft, IUnknown *clientDrawingEffect) override {
        if(inlineObject)
            return inlineObject->Draw(clientDrawingContext, this, originX, originY, isSideways, isRightToLeft, clientDrawingEffect);
        return S_OK;
    }
};

/* Layout management helpers */
_PangoLayout* mgl_win32_layout_create(const char *font_desc) {
    _PangoLayout *l = new _PangoLayout();
    _PangoFontDescription desc;
    mgl_win32_parse_font_desc(font_desc, &desc);
    l->font_desc_str = desc.font_desc_str;
    l->font_family = desc.font_family;
    l->font_size_pt = desc.font_size_pt;
    l->font_size_dip = desc.font_size_dip;
    l->weight = desc.weight;
    l->style = desc.style;
    l->wrap_width = 0;
    l->max_rows = 0;
    l->format = nullptr;
    l->dwrite_layout = nullptr;
    l->dirty = true;
    return l;
}

void mgl_win32_layout_destroy(_PangoLayout *l) {
    if(!l) return;
    if(l->dwrite_layout) { l->dwrite_layout->Release(); l->dwrite_layout = nullptr; }
    if(l->format) { l->format->Release(); l->format = nullptr; }
    delete l;
}

void mgl_win32_layout_ensure_synced(_PangoLayout *l) {
    if(!l || (!l->dirty && l->dwrite_layout))
        return;

    if(l->dwrite_layout) { l->dwrite_layout->Release(); l->dwrite_layout = nullptr; }

    IDWriteFactory *factory = mgl_win32_get_dwrite_factory();
    if(!factory) {
        l->dirty = false;
        return;
    }

    if(!l->format) {
        factory->CreateTextFormat(
            l->font_family.c_str(),
            nullptr,
            l->weight,
            l->style,
            DWRITE_FONT_STRETCH_NORMAL,
            l->font_size_dip,
            L"en-us",
            &l->format);
    }

    if(!l->format) {
        l->dirty = false;
        return;
    }

    l->format->SetWordWrapping(l->wrap_width > 0 ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);

    const float max_w = l->wrap_width > 0 ? (float)l->wrap_width : 100000.0f;
    float max_h = 100000.0f;

    factory->CreateTextLayout(
        l->utf16_text.c_str(),
        (UINT32)l->utf16_text.size(),
        l->format,
        max_w,
        max_h,
        &l->dwrite_layout);

    if(l->dwrite_layout && l->max_rows > 0) {
        /* Measure line height from line 0 (or font size fallback) and set max height + ellipsis trimming */
        DWRITE_LINE_METRICS lm[16];
        UINT32 line_count = 0;
        float line_h = l->font_size_dip * 1.35f;
        if(SUCCEEDED(l->dwrite_layout->GetLineMetrics(lm, 16, &line_count)) && line_count > 0) {
            line_h = lm[0].height;
        }
        l->dwrite_layout->SetMaxHeight(line_h * (float)l->max_rows + 1.0f);

        DWRITE_TRIMMING trimming;
        memset(&trimming, 0, sizeof(trimming));
        trimming.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
        IDWriteInlineObject *ellipsis = nullptr;
        factory->CreateEllipsisTrimmingSign(l->format, &ellipsis);
        l->dwrite_layout->SetTrimming(&trimming, ellipsis);
        if(ellipsis) ellipsis->Release();
    }

    l->dirty = false;
}

void mgl_win32_layout_set_text(_PangoLayout *l, const char *text, int len) {
    if(!l) return;
    if(!text) {
        l->utf8_text.clear();
        l->utf16_text.clear();
    } else {
        if(len < 0) len = (int)strlen(text);
        l->utf8_text.assign(text, (size_t)len);
        l->utf16_text = mgl_utf8_to_utf16(text, len);
    }
    l->dirty = true;
}

void mgl_win32_layout_set_wrap_width(_PangoLayout *l, int wrap_width) {
    if(!l) return;
    if(l->wrap_width != wrap_width) {
        l->wrap_width = wrap_width;
        l->dirty = true;
    }
}

void mgl_win32_layout_set_max_rows(_PangoLayout *l, int max_rows) {
    if(!l) return;
    if(l->max_rows != max_rows) {
        l->max_rows = max_rows;
        l->dirty = true;
    }
}

void mgl_win32_layout_get_pixel_size(_PangoLayout *l, int *out_w, int *out_h) {
    if(out_w) *out_w = 0;
    if(out_h) *out_h = 0;
    if(!l) return;
    mgl_win32_layout_ensure_synced(l);
    if(!l->dwrite_layout) return;
    DWRITE_TEXT_METRICS tm;
    if(SUCCEEDED(l->dwrite_layout->GetMetrics(&tm))) {
        if(out_w) *out_w = (int)ceilf(tm.widthIncludingTrailingWhitespace);
        if(out_h) *out_h = (int)ceilf(tm.height);
    }
}

/* Public C API */
extern "C" {

void mgl_font_atlas_init(mgl_font_atlas *atlas) {
    win32_font_atlas_init(atlas);
}

void mgl_font_atlas_deinit(mgl_font_atlas *atlas) {
    win32_font_atlas_deinit(atlas);
}

void mgl_font_atlas_flush(mgl_font_atlas *atlas) {
    if(!atlas->dirty || !atlas->pixels || !atlas->texture)
        return;
    mgl_context *context = mgl_get_context();
    context->gl.glBindTexture(GL_TEXTURE_2D, atlas->texture);
    context->gl.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, atlas->width, atlas->height, GL_ALPHA, GL_UNSIGNED_BYTE, atlas->pixels);
    context->gl.glBindTexture(GL_TEXTURE_2D, 0);
    atlas->dirty = false;
}

const mgl_glyph_entry* mgl_font_atlas_get(mgl_font_atlas *atlas, PangoFont *font, PangoGlyph glyph_id) {
    (void)atlas; (void)font; (void)glyph_id;
    return nullptr;
}

void mgl_text_renderer_init(void) {
    if(g_text_renderer_initialized)
        return;
    g_text_renderer_initialized = true;
    memset(&g_renderer, 0, sizeof(g_renderer));
    mgl_win32_get_dwrite_factory();
    mgl_batch_init(&g_renderer.batch);
}

void mgl_text_renderer_deinit(void) {
    if(!g_text_renderer_initialized)
        return;
    g_text_renderer_initialized = false;
    if(g_font_atlas_initialized) {
        g_font_atlas_initialized = false;
        win32_font_atlas_deinit(&g_renderer.atlas);
    }
    mgl_batch_deinit(&g_renderer.batch);
}

static void font_atlas_init_once(void) {
    mgl_text_renderer_init();
    if(!g_font_atlas_initialized) {
        g_font_atlas_initialized = true;
        win32_font_atlas_init(&g_renderer.atlas);
    }
}

mgl_text_renderer* mgl_get_text_renderer(void) {
    mgl_text_renderer_init();
    return &g_renderer;
}

const mgl_font_atlas* mgl_text_renderer_get_atlas(mgl_text_renderer *self) {
    return &self->atlas;
}

void mgl_text_renderer_flush_and_draw(mgl_text_renderer *self, mgl_color color) {
    mgl_context *context = mgl_get_context();
    mgl_font_atlas_flush(&self->atlas);
    context->gl.glColor4ub(color.r, color.g, color.b, color.a);
    context->gl.glBindTexture(GL_TEXTURE_2D, self->atlas.texture);
    context->gl.glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    mgl_batch_draw(&self->batch);
    context->gl.glBindTexture(GL_TEXTURE_2D, 0);
    mgl_batch_clear(&self->batch);
}

void mgl_text_renderer_render_layout(mgl_text_renderer *self, PangoLayout *layout, float origin_x, float origin_y) {
    if(!layout) return;
    font_atlas_init_once();
    mgl_win32_layout_ensure_synced(layout);
    if(!layout->dwrite_layout) return;

    MglDWriteRenderer cb(self);
    layout->dwrite_layout->Draw(nullptr, &cb, origin_x, origin_y);
}

void mgl_text_init(mgl_text *self, const char *text, int text_len, const char *font_desc) {
    mgl_text_renderer_init();
    self->layout = mgl_win32_layout_create(font_desc);
    mgl_win32_layout_set_text(self->layout, text, text_len);
    self->text_len = (int)self->layout->utf8_text.size();
    self->position = { 0.0f, 0.0f };
    self->color = { 255, 255, 255, 255 };
}

void mgl_text_deinit(mgl_text *self) {
    if(self->layout) {
        mgl_win32_layout_destroy(self->layout);
        self->layout = nullptr;
    }
}

void mgl_text_copy(const mgl_text *self, mgl_text *destination) {
    destination->layout = mgl_win32_layout_create(self->layout ? self->layout->font_desc_str.c_str() : "Segoe UI 10");
    if(self->layout) {
        destination->layout->wrap_width = self->layout->wrap_width;
        destination->layout->max_rows = self->layout->max_rows;
        mgl_win32_layout_set_text(destination->layout, self->layout->utf8_text.c_str(), (int)self->layout->utf8_text.size());
    }
    destination->text_len = self->text_len;
    destination->position = self->position;
    destination->color = self->color;
}

int mgl_text_get_font_size_from_font_description(const char *font_desc) {
    _PangoFontDescription d;
    mgl_win32_parse_font_desc(font_desc, &d);
    return (int)lroundf(d.font_size_pt);
}

bool mgl_text_get_default_font_name(char *font_name_buffer, size_t len) {
    if(len == 0) return false;
    NONCLIENTMETRICSW ncm;
    memset(&ncm, 0, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    if(SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0) && ncm.lfMessageFont.lfFaceName[0]) {
        WideCharToMultiByte(CP_UTF8, 0, ncm.lfMessageFont.lfFaceName, -1, font_name_buffer, (int)len, nullptr, nullptr);
        if(font_name_buffer[0] != '\0')
            return true;
    }
    snprintf(font_name_buffer, len, "Segoe UI");
    return true;
}

void mgl_text_set_string(mgl_text *self, const char *text, int text_len) {
    if(!self->layout) return;
    mgl_win32_layout_set_text(self->layout, text, text_len);
    self->text_len = (int)self->layout->utf8_text.size();
}

const char* mgl_text_get_string(const mgl_text *self, int *length) {
    if(length) *length = self->text_len;
    return self->layout ? self->layout->utf8_text.c_str() : "";
}

int mgl_text_get_font_size(const mgl_text *self) {
    return self->layout ? (int)lroundf(self->layout->font_size_pt) : 0;
}

void mgl_text_set_wrap_width(mgl_text *self, int wrap_width) {
    if(self->layout)
        mgl_win32_layout_set_wrap_width(self->layout, wrap_width);
}

void mgl_text_set_max_rows(mgl_text *self, int max_rows) {
    if(self->layout)
        mgl_win32_layout_set_max_rows(self->layout, max_rows);
}

void mgl_text_set_position(mgl_text *self, mgl_vec2f position) {
    self->position = position;
}

mgl_vec2f mgl_text_get_position(const mgl_text *self) {
    return self->position;
}

void mgl_text_set_color(mgl_text *self, mgl_color color) {
    self->color = color;
}

mgl_color mgl_text_get_color(const mgl_text *self) {
    return self->color;
}

mgl_vec2i mgl_text_get_size(const mgl_text *self) {
    int w = 0, h = 0;
    mgl_win32_layout_get_pixel_size(self->layout, &w, &h);
    return { w, h };
}

mgl_vec2f mgl_text_find_character_pos(const mgl_text *self, int index) {
    if(!self->layout) return self->position;
    mgl_win32_layout_ensure_synced(self->layout);
    if(!self->layout->dwrite_layout) return self->position;
    uint32_t u16 = mgl_utf8_byte_to_utf16_pos(self->layout->utf8_text, index);
    FLOAT px = 0.0f, py = 0.0f;
    DWRITE_HIT_TEST_METRICS htm;
    if(SUCCEEDED(self->layout->dwrite_layout->HitTestTextPosition(u16, FALSE, &px, &py, &htm))) {
        return { self->position.x + px, self->position.y + py };
    }
    return self->position;
}

mgl_index_codepoint_pair mgl_text_find_closest_caret_index_by_position(const mgl_text *self, mgl_vec2f position) {
    mgl_index_codepoint_pair res = { 0, 0, self->position };
    if(!self->layout) return res;
    mgl_win32_layout_ensure_synced(self->layout);
    if(!self->layout->dwrite_layout) return res;

    BOOL isTrailing = FALSE, isInside = FALSE;
    DWRITE_HIT_TEST_METRICS htm;
    if(SUCCEEDED(self->layout->dwrite_layout->HitTestPoint(position.x - self->position.x, position.y - self->position.y, &isTrailing, &isInside, &htm))) {
        uint32_t u16 = htm.textPosition + (isTrailing ? htm.length : 0);
        res.byte_index = mgl_utf16_pos_to_utf8_byte(self->layout->utf8_text, u16);
        res.codepoint_index = (int)u16;
        res.pos = mgl_text_find_character_pos(self, res.byte_index);
    }
    return res;
}

void mgl_text_draw(mgl_text *self) {
    mgl_text_renderer *r = mgl_get_text_renderer();
    mgl_text_renderer_render_layout(r, self->layout, self->position.x, self->position.y);
    mgl_text_renderer_flush_and_draw(r, self->color);
}

} /* extern "C" */

#endif /* _WIN32 */
