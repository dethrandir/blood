// Colour emoji for the Linux host: HarfBuzz shapes a cluster, cairo paints it (COLRv1, CBDT and
// SVG faces alike) and one texture holds the results. Included once, by shell_linux.c. Without
// cairo's headers every call fails and the caller draws the monochrome glyph instead.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if UI_LINUX_HAS_SHELL && __has_include(<cairo/cairo-ft.h>)
#define UI_LINUX_HAS_EMOJI 1
#include <cairo/cairo-ft.h>
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb.h>
#include <hb-ft.h>
#include <math.h>
UI_LINUX_DEP_LIB("cairo");

#define EMOJI_DIM    1024u
#define EMOJI_CAP    1024u // open-addressed, a power of two
#define EMOJI_BYTES  63u
#define EMOJI_GLYPHS 16u
// The last persistent image id. Automatic ids count up from 1, so an app meets it only when full.
#define EMOJI_IMAGE  UI_MAX_IMAGES

typedef struct {
    uint8_t  text[EMOJI_BYTES];
    uint8_t  len;
    uint16_t px, x, y;
    bool     used, drawn;
} EmojiEntry;

typedef struct UiEmoji {
    FT_Library         ft;
    FT_Face            face;
    hb_font_t         *hb;
    hb_buffer_t       *buf;
    cairo_font_face_t *cr_face;
    uint8_t           *rgba;
    EmojiEntry         entries[EMOJI_CAP];
    uint32_t           count, shelf_x, shelf_y, shelf_h;
    bool               dirty, full;
} UiEmoji;

static void emoji_clear(UiEmoji *e) {
    memset(e->entries, 0, sizeof(e->entries));
    memset(e->rgba, 0, (size_t)EMOJI_DIM * EMOJI_DIM * 4u);
    e->count = 0u;
    e->shelf_x = e->shelf_y = 1u;
    e->shelf_h = 0u;
    e->full = false;
    e->dirty = true;
}

static void emoji_destroy(UiEmoji *e) {
    if (!e) return;
    if (e->cr_face) cairo_font_face_destroy(e->cr_face);
    if (e->hb) hb_font_destroy(e->hb);
    if (e->buf) hb_buffer_destroy(e->buf);
    if (e->face) FT_Done_Face(e->face);
    if (e->ft) FT_Done_FreeType(e->ft);
    free(e->rgba);
    free(e);
}

// The colour face Fontconfig prefers for "emoji", or NULL when the system has none.
static UiEmoji *emoji_create(void) {
    UiEmoji *e = calloc(1, sizeof(*e));
    if (!e) return NULL;
    e->rgba = malloc((size_t)EMOJI_DIM * EMOJI_DIM * 4u);
    e->buf = hb_buffer_create();
    FcPattern *pat = FcPatternBuild(NULL, FC_FAMILY, FcTypeString, (const FcChar8 *)"emoji",
                                    FC_COLOR, FcTypeBool, FcTrue, (char *)NULL);
    bool ok = e->rgba && hb_buffer_allocation_successful(e->buf) && pat && FT_Init_FreeType(&e->ft) == 0;
    FcPattern *m = NULL;
    if (ok) {
        FcResult res = FcResultNoMatch;
        FcConfigSubstitute(NULL, pat, FcMatchPattern);
        FcDefaultSubstitute(pat);
        m = FcFontMatch(NULL, pat, &res);
        FcBool color = FcFalse;
        char path[1024];
        int index = 0;
        ok = m && FcPatternGetBool(m, FC_COLOR, 0, &color) == FcResultMatch && color == FcTrue &&
             ui_fc_copy_file(m, path, sizeof(path), &index, NULL) &&
             FT_New_Face(e->ft, path, index, &e->face) == 0;
    }
    if (m) FcPatternDestroy(m);
    if (pat) FcPatternDestroy(pat);
    if (ok) {
        // A bitmap face has fixed sizes; glyph ids do not depend on which one is set.
        if (FT_IS_SCALABLE(e->face)) ok = FT_Set_Pixel_Sizes(e->face, 0, 64) == 0;
        else ok = e->face->num_fixed_sizes > 0 && FT_Select_Size(e->face, 0) == 0;
    }
    if (ok) {
        e->hb = hb_ft_font_create_referenced(e->face);
        e->cr_face = cairo_ft_font_face_create_for_ft_face(e->face, 0);
        ok = e->hb && cairo_font_face_status(e->cr_face) == CAIRO_STATUS_SUCCESS;
    }
    if (!ok) { emoji_destroy(e); return NULL; }
    emoji_clear(e);
    return e;
}

// Paints one cluster into the px * px square at (x, y). False when the face lacks a part of it.
static bool emoji_paint(UiEmoji *e, const uint8_t *s, uint32_t len, uint32_t px, uint32_t x, uint32_t y) {
    hb_buffer_clear_contents(e->buf);
    hb_buffer_add_utf8(e->buf, (const char *)s, (int)len, 0, (int)len);
    hb_buffer_guess_segment_properties(e->buf);
    hb_shape(e->hb, e->buf, NULL, 0);
    unsigned int n = 0;
    const hb_glyph_info_t *info = hb_buffer_get_glyph_infos(e->buf, &n);
    const hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(e->buf, &n);
    if (n == 0u || n > EMOJI_GLYPHS) return false;
    float upx = (float)e->face->size->metrics.y_ppem;
    if (!(upx > 0.0f)) return false;
    cairo_glyph_t glyphs[EMOJI_GLYPHS];
    double pen = 0.0;
    for (unsigned int i = 0; i < n; i++) {
        if (info[i].codepoint == 0u) return false;
        glyphs[i] = (cairo_glyph_t){ .index = info[i].codepoint, .x = pen + pos[i].x_offset / 64.0 / upx * px, .y = 0.0 };
        pen += pos[i].x_advance / 64.0 / upx * px;
    }
    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (int)px, (int)px);
    cairo_t *cr = cairo_create(surf);
    cairo_set_font_face(cr, e->cr_face);
    cairo_set_font_size(cr, px);
    cairo_text_extents_t ext;
    cairo_glyph_extents(cr, glyphs, (int)n, &ext);
    bool ok = cairo_status(cr) == CAIRO_STATUS_SUCCESS && ext.width > 0.0 && ext.height > 0.0;
    if (ok) {
        double fit = px * 0.98 / fmax(ext.width, ext.height);
        cairo_translate(cr, px / 2.0, px / 2.0);
        cairo_scale(cr, fit, fit);
        cairo_translate(cr, -(ext.x_bearing + ext.width / 2.0), -(ext.y_bearing + ext.height / 2.0));
        cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
        cairo_show_glyphs(cr, glyphs, (int)n);
        cairo_surface_flush(surf);
        ok = cairo_status(cr) == CAIRO_STATUS_SUCCESS;
    }
    if (ok) {
        const uint8_t *src = cairo_image_surface_get_data(surf);
        size_t stride = (size_t)cairo_image_surface_get_stride(surf);
        for (uint32_t r = 0; r < px; r++) {
            uint8_t *dst = e->rgba + ((size_t)(y + r) * EMOJI_DIM + x) * 4u;
            for (uint32_t c = 0; c < px; c++, dst += 4) {
                // cairo premultiplies; the image shader wants straight alpha.
                uint32_t p;
                memcpy(&p, src + r * stride + c * 4u, 4u);
                uint32_t a = p >> 24;
                for (uint32_t k = 0; k < 3u; k++) {
                    uint32_t v = (p >> (16u - 8u * k)) & 255u;
                    uint32_t straight = a ? (v * 255u + a / 2u) / a : 0u;
                    dst[k] = (uint8_t)(straight > 255u ? 255u : straight);
                }
                dst[3] = (uint8_t)a;
            }
        }
    }
    cairo_destroy(cr);
    cairo_surface_destroy(surf);
    return ok;
}

// The texture square of a cluster at px pixels, painted on first use. False: draw it another way.
static bool emoji_find(UiEmoji *e, const uint8_t *s, uint32_t len, uint32_t px, float uv[4]) {
    if (!e || len == 0u || len > EMOJI_BYTES || px < 4u || px > 256u) return false;
    uint32_t h = 2166136261u ^ px;
    for (uint32_t i = 0; i < len; i++) h = (h ^ s[i]) * 16777619u;
    EmojiEntry *en = NULL;
    for (uint32_t i = 0; i < EMOJI_CAP; i++) {
        en = &e->entries[(h + i) & (EMOJI_CAP - 1u)];
        if (!en->used || (en->px == px && en->len == len && memcmp(en->text, s, len) == 0)) break;
    }
    if (!en->used) {
        uint32_t x = e->shelf_x, y = e->shelf_y, sh = e->shelf_h;
        if (x + px + 1u > EMOJI_DIM) { x = 1u; y += sh + 1u; sh = 0u; }
        // Squares already handed out this frame must stay, so the next frame starts over.
        if (y + px + 1u > EMOJI_DIM || e->count >= EMOJI_CAP * 3u / 4u) { e->full = true; return false; }
        *en = (EmojiEntry){ .len = (uint8_t)len, .px = (uint16_t)px, .x = (uint16_t)x, .y = (uint16_t)y, .used = true };
        memcpy(en->text, s, len);
        e->count++;
        en->drawn = emoji_paint(e, s, len, px, x, y);
        if (en->drawn) {
            e->shelf_x = x + px + 1u;
            e->shelf_y = y;
            e->shelf_h = px > sh ? px : sh;
            e->dirty = true;
        }
    }
    if (!en->drawn) return false;
    uv[0] = (float)en->x / EMOJI_DIM;
    uv[1] = (float)en->y / EMOJI_DIM;
    uv[2] = (float)(en->x + px) / EMOJI_DIM;
    uv[3] = (float)(en->y + px) / EMOJI_DIM;
    return true;
}

// Sends new squares to the GPU before the frame that shows them.
static bool emoji_upload(UiEmoji *e, UiGpu *g) {
    if (!e->dirty) return true;
    if (!ui_gpu_upload_image(g, EMOJI_IMAGE, e->rgba, (uint64_t)EMOJI_DIM * EMOJI_DIM * 4u, EMOJI_DIM, EMOJI_DIM)) return false;
    e->dirty = false;
    return true;
}
#endif
