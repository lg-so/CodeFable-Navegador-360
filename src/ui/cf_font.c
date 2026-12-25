#include "cf_font.h"
#include "cf_font_latin.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CF_ENABLE_STB_TRUETYPE
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#endif

static uint32_t next_utf8_cp(const char **p)
{
    const unsigned char *s = (const unsigned char *)(*p);
    if (!*s) return 0;
    if (s[0] < 0x80u) { *p += 1; return s[0]; }
    if ((s[0] & 0xE0u) == 0xC0u && (s[1] & 0xC0u) == 0x80u) {
        uint32_t cp = ((uint32_t)(s[0] & 0x1Fu) << 6) | (uint32_t)(s[1] & 0x3Fu);
        *p += 2;
        return cp;
    }
    if ((s[0] & 0xF0u) == 0xE0u && (s[1] & 0xC0u) == 0x80u && (s[2] & 0xC0u) == 0x80u) {
        uint32_t cp = ((uint32_t)(s[0] & 0x0Fu) << 12) |
                      ((uint32_t)(s[1] & 0x3Fu) << 6) |
                      (uint32_t)(s[2] & 0x3Fu);
        *p += 3;
        return cp;
    }
    if ((s[0] & 0xF8u) == 0xF0u && (s[1] & 0xC0u) == 0x80u &&
        (s[2] & 0xC0u) == 0x80u && (s[3] & 0xC0u) == 0x80u) {
        uint32_t cp = ((uint32_t)(s[0] & 0x07u) << 18) |
                      ((uint32_t)(s[1] & 0x3Fu) << 12) |
                      ((uint32_t)(s[2] & 0x3Fu) << 6) |
                      (uint32_t)(s[3] & 0x3Fu);
        *p += 4;
        return cp;
    }
    *p += 1;
    return '?';
}

static uint8_t *load_file_bytes(const char *path, size_t *out_size)
{
    if (!path || !path[0]) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 1024 || sz > 4 * 1024 * 1024) {
        fclose(f);
        return NULL;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { free(buf); return NULL; }
    if (out_size) *out_size = got;
    return buf;
}

static uint8_t *load_font_candidates(const char *primary, bool bold, size_t *out_size)
{
    const char *cands[5];
    int n = 0;
    if (primary && primary[0]) cands[n++] = primary;
    if (!bold) {
        cands[n++] = "game:\\font.ttf";
        cands[n++] = "font.ttf";
        cands[n++] = "assets/font.ttf";
        cands[n++] = "/home/builder/nav360-deps/fonts/NotoSans-Static.ttf";
    } else {
        cands[n++] = "game:\\font_b.ttf";
        cands[n++] = "font_b.ttf";
        cands[n++] = "assets/font_b.ttf";
        cands[n++] = "/home/builder/nav360-deps/fonts/NotoSans-Bold.ttf";
    }
    for (int i = 0; i < n; ++i) {
        uint8_t *b = load_file_bytes(cands[i], out_size);
        if (b) return b;
    }
    return NULL;
}

void cf_font_init(CfFontEngine *fe, const char *regular_ttf_path, const char *bold_ttf_path)
{
    if (!fe) return;
    memset(fe, 0, sizeof(*fe));
    snprintf(fe->active_font_name, sizeof(fe->active_font_name), "Bitmap Latin-1 10x20 (fallback)");

#ifdef CF_ENABLE_STB_TRUETYPE
    fe->ttf_regular_data = load_font_candidates(regular_ttf_path, false, &fe->ttf_regular_size);
    if (fe->ttf_regular_data) {
        stbtt_fontinfo *info = (stbtt_fontinfo *)calloc(1, sizeof(stbtt_fontinfo));
        int off = stbtt_GetFontOffsetForIndex(fe->ttf_regular_data, 0);
        if (info && off >= 0 && stbtt_InitFont(info, fe->ttf_regular_data, off)) {
            fe->stb_regular = info;
            fe->ttf_loaded = true;
            snprintf(fe->active_font_name, sizeof(fe->active_font_name), "Noto Sans TrueType (PT-BR)");
        } else {
            free(info);
            free(fe->ttf_regular_data);
            fe->ttf_regular_data = NULL;
            fe->ttf_regular_size = 0;
        }
    }

    if (fe->ttf_loaded) {
        fe->ttf_bold_data = load_font_candidates(bold_ttf_path, true, &fe->ttf_bold_size);
        if (fe->ttf_bold_data) {
            stbtt_fontinfo *binfo = (stbtt_fontinfo *)calloc(1, sizeof(stbtt_fontinfo));
            int off = stbtt_GetFontOffsetForIndex(fe->ttf_bold_data, 0);
            if (binfo && off >= 0 && stbtt_InitFont(binfo, fe->ttf_bold_data, off)) {
                fe->stb_bold = binfo;
                fe->ttf_bold_loaded = true;
                snprintf(fe->active_font_name, sizeof(fe->active_font_name), "Noto Sans Regular+Bold TrueType");
            } else {
                free(binfo);
                free(fe->ttf_bold_data);
                fe->ttf_bold_data = NULL;
                fe->ttf_bold_size = 0;
            }
        }
    }
#else
    (void)regular_ttf_path;
    (void)bold_ttf_path;
#endif
}

void cf_font_trim_cache(CfFontEngine *fe)
{
    if (!fe) return;
    for (size_t i = 0; i < CF_FONT_CACHE_SLOTS; ++i) {
        free(fe->cache[i].alpha);
        memset(&fe->cache[i], 0, sizeof(CfGlyphEntry));
    }
    fe->cache_bytes = 0;
}

void cf_font_destroy(CfFontEngine *fe)
{
    if (!fe) return;
    cf_font_trim_cache(fe);
    free(fe->stb_regular);
    free(fe->stb_bold);
    free(fe->ttf_regular_data);
    free(fe->ttf_bold_data);
    memset(fe, 0, sizeof(*fe));
}

#ifdef CF_ENABLE_STB_TRUETYPE
static int clamp_px(int32_t px)
{
    if (px < 12) return 12;
    if (px > 42) return 42;
    /* Quantiza para pares para maximizar acertos no cache de glifos */
    return (int)((px + 1) & ~1);
}

static CfGlyphEntry *get_or_rasterize_glyph(CfFontEngine *fe, uint32_t cp, int32_t px_size, bool bold)
{
    int px = clamp_px(px_size);
    bool use_bold = bold && fe->ttf_bold_loaded;
    fe->tick++;

    int empty_slot = -1;
    int lru_slot = 0;
    uint32_t lru_tick = UINT32_MAX;

    for (int i = 0; i < CF_FONT_CACHE_SLOTS; ++i) {
        CfGlyphEntry *e = &fe->cache[i];
        if (e->in_use) {
            if (e->codepoint == cp && e->px_size == px && e->bold == use_bold) {
                e->last_used = fe->tick;
                return e;
            }
            if (e->last_used < lru_tick) {
                lru_tick = e->last_used;
                lru_slot = i;
            }
        } else if (empty_slot < 0) {
            empty_slot = i;
        }
    }

    if (fe->cache_bytes >= CF_FONT_CACHE_MAX_BYTES) {
        cf_font_trim_cache(fe);
        empty_slot = 0;
    }

    int slot = (empty_slot >= 0) ? empty_slot : lru_slot;
    CfGlyphEntry *e = &fe->cache[slot];
    if (e->in_use && e->alpha) {
        size_t old_b = (size_t)e->w * (size_t)e->h;
        if (fe->cache_bytes >= old_b) fe->cache_bytes -= old_b;
        free(e->alpha);
    }
    memset(e, 0, sizeof(*e));

    stbtt_fontinfo *fi = (stbtt_fontinfo *)(use_bold ? fe->stb_bold : fe->stb_regular);
    float scale = stbtt_ScaleForPixelHeight(fi, (float)px);

    int adv = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(fi, (int)cp, &adv, &lsb);
    int w = 0, h = 0, xoff = 0, yoff = 0;
    uint8_t *bmp = stbtt_GetCodepointBitmap(fi, 0.0f, scale, (int)cp, &w, &h, &xoff, &yoff);

    uint8_t *copy = NULL;
    if (bmp && w > 0 && h > 0) {
        size_t nb = (size_t)w * (size_t)h;
        copy = (uint8_t *)malloc(nb);
        if (copy) {
            memcpy(copy, bmp, nb);
            fe->cache_bytes += nb;
        }
        stbtt_FreeBitmap(bmp, NULL);
    } else if (bmp) {
        stbtt_FreeBitmap(bmp, NULL);
    }

    e->in_use = true;
    e->codepoint = cp;
    e->px_size = (int16_t)px;
    e->bold = use_bold;
    e->w = (int16_t)w;
    e->h = (int16_t)h;
    e->xoff = (int16_t)xoff;
    e->yoff = (int16_t)yoff;
    e->advance = (int16_t)((int)roundf((float)adv * scale));
    if (e->advance < 2 && cp == ' ') e->advance = (int16_t)(px / 3);
    e->last_used = fe->tick;
    e->alpha = copy;
    return e;
}
#endif

static int find_bitmap_glyph(uint32_t cp)
{
    int lo = 0, hi = CF_FONT_GLYPHS - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (cf_font_cps[mid] == cp) return mid;
        if (cf_font_cps[mid] < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return 0;
}

int32_t cf_font_measure_width(CfFontEngine *fe, const char *utf8, int32_t px_size, bool bold)
{
    if (!utf8 || !*utf8) return 0;
    int32_t w = 0;
#ifdef CF_ENABLE_STB_TRUETYPE
    if (fe && fe->ttf_loaded) {
        const char *p = utf8;
        while (*p) {
            uint32_t cp = next_utf8_cp(&p);
            if (cp == '\n') break;
            CfGlyphEntry *g = get_or_rasterize_glyph(fe, cp, px_size, bold);
            if (g) w += g->advance;
        }
        return w;
    }
#else
    (void)fe; (void)bold;
#endif
    int32_t scale = px_size >= 24 ? 2 : 1;
    const char *p = utf8;
    while (*p) {
        uint32_t cp = next_utf8_cp(&p);
        if (cp == '\n') break;
        w += CF_FONT_W * scale;
    }
    return w;
}

static int32_t measure_word_px(CfFontEngine *fe, const char *start, const char *end, int32_t px_size, bool bold)
{
    int32_t w = 0;
    const char *p = start;
    while (p < end) {
        uint32_t cp = next_utf8_cp(&p);
#ifdef CF_ENABLE_STB_TRUETYPE
        if (fe && fe->ttf_loaded) {
            CfGlyphEntry *g = get_or_rasterize_glyph(fe, cp, px_size, bold);
            if (g) w += g->advance;
            continue;
        }
#else
        (void)fe; (void)bold;
#endif
        int32_t scale = px_size >= 24 ? 2 : 1;
        w += CF_FONT_W * scale;
    }
    return w;
}

int32_t cf_font_measure_height(CfFontEngine *fe, const char *utf8, int32_t max_w,
                               int32_t px_size, bool bold, int32_t *out_lines)
{
    if (!utf8 || !*utf8) {
        if (out_lines) *out_lines = 0;
        return 0;
    }
    int32_t line_h = (fe && fe->ttf_loaded) ? (int32_t)(px_size + px_size / 3 + 2)
                                            : ((px_size >= 24 ? 2 : 1) * CF_FONT_H + 4);
    int32_t lines = 1;
    int32_t cx = 0;
    const char *p = utf8;
    while (*p) {
        if (*p == '\n') { cx = 0; lines++; ++p; continue; }
        /* Mede proxima palavra (ou espaco) para quebra limpa */
        const char *w0 = p;
        if (*p == ' ') {
            ++p;
        } else {
            while (*p && *p != ' ' && *p != '\n') ++p;
        }
        int32_t ww = measure_word_px(fe, w0, p, px_size, bold);
        if (max_w > 0 && cx > 0 && cx + ww > max_w && *w0 != ' ') {
            cx = 0;
            lines++;
        }
        cx += ww;
    }
    if (out_lines) *out_lines = lines;
    return lines * line_h;
}

static void blend_glyph_alpha(uint32_t *fb, int32_t fb_w, int32_t fb_h,
                              int32_t gx, int32_t gy, const CfGlyphEntry *g,
                              uint32_t rgb, int32_t clip_top, int32_t clip_bottom)
{
    if (!g || !g->alpha || g->w <= 0 || g->h <= 0) return;
    uint32_t sr = (rgb >> 16) & 0xFFu;
    uint32_t sg = (rgb >> 8) & 0xFFu;
    uint32_t sb = rgb & 0xFFu;
    for (int32_t row = 0; row < g->h; ++row) {
        int32_t py = gy + row;
        if (py < clip_top || py >= clip_bottom || py < 0 || py >= fb_h) continue;
        uint32_t *dst = fb + (size_t)py * (size_t)fb_w;
        const uint8_t *src = g->alpha + (size_t)row * (size_t)g->w;
        for (int32_t col = 0; col < g->w; ++col) {
            uint32_t a = src[col];
            if (a == 0u) continue;
            int32_t px = gx + col;
            if (px < 0 || px >= fb_w) continue;
            if (a == 255u) {
                dst[px] = 0xFF000000u | (sr << 16) | (sg << 8) | sb;
            } else {
                uint32_t bg = dst[px];
                uint32_t br = (bg >> 16) & 0xFFu;
                uint32_t bgc = (bg >> 8) & 0xFFu;
                uint32_t bb = bg & 0xFFu;
                uint32_t ia = 255u - a;
                uint32_t r = (sr * a + br * ia) / 255u;
                uint32_t gr = (sg * a + bgc * ia) / 255u;
                uint32_t b = (sb * a + bb * ia) / 255u;
                dst[px] = 0xFF000000u | (r << 16) | (gr << 8) | b;
            }
        }
    }
}

static void draw_bitmap_cp(uint32_t *fb, int32_t fb_w, int32_t fb_h,
                           int32_t cx, int32_t cy, int32_t scale,
                           uint32_t cp, uint32_t rgb, int32_t clip_top, int32_t clip_bottom)
{
    uint32_t px = 0xFF000000u | (rgb & 0xFFFFFFu);
    int g = find_bitmap_glyph(cp);
    for (int row = 0; row < CF_FONT_H; ++row) {
        uint16_t bits = cf_font_rows[g][row];
        if (!bits) continue;
        for (int col = 0; col < CF_FONT_W; ++col) {
            if (bits & (0x8000u >> col)) {
                for (int sy = 0; sy < scale; ++sy) {
                    int32_t py = cy + row * scale + sy;
                    if (py < clip_top || py >= clip_bottom || py < 0 || py >= fb_h) continue;
                    for (int sx = 0; sx < scale; ++sx) {
                        int32_t pxx = cx + col * scale + sx;
                        if (pxx >= 0 && pxx < fb_w) fb[(size_t)py * (size_t)fb_w + (size_t)pxx] = px;
                    }
                }
            }
        }
    }
}

void cf_font_draw_text(CfFontEngine *fe, uint32_t *fb, int32_t fb_w, int32_t fb_h,
                       int32_t x, int32_t y, int32_t max_w, int32_t px_size, bool bold,
                       uint32_t rgb, const char *utf8, int32_t clip_top, int32_t clip_bottom)
{
    if (!fb || !utf8 || !*utf8) return;
    bool use_ttf = false;
    int32_t ascent_px = px_size;
    int32_t line_h = 24;
    int32_t scale = px_size >= 24 ? 2 : 1;

#ifdef CF_ENABLE_STB_TRUETYPE
    if (fe && fe->ttf_loaded) {
        use_ttf = true;
        int px = clamp_px(px_size);
        stbtt_fontinfo *fi = (stbtt_fontinfo *)((bold && fe->ttf_bold_loaded) ? fe->stb_bold : fe->stb_regular);
        float sc = stbtt_ScaleForPixelHeight(fi, (float)px);
        int asc = 0, desc = 0, lg = 0;
        stbtt_GetFontVMetrics(fi, &asc, &desc, &lg);
        ascent_px = (int32_t)roundf((float)asc * sc);
        line_h = (int32_t)(px + px / 3 + 2);
    } else {
        line_h = CF_FONT_H * scale + 4;
    }
#else
    (void)fe; (void)bold;
    line_h = CF_FONT_H * scale + 4;
#endif

    int32_t cx = x;
    int32_t cy = y;
    const char *p = utf8;

    while (*p) {
        if (*p == '\n') { cx = x; cy += line_h; ++p; continue; }

        /* Word-wrap por espacos */
        const char *w0 = p;
        if (*p == ' ') {
            ++p;
        } else {
            while (*p && *p != ' ' && *p != '\n') ++p;
        }
        int32_t ww = measure_word_px(fe, w0, p, px_size, bold);
        if (max_w > 0 && cx > x && (cx - x + ww) > max_w && *w0 != ' ') {
            cx = x;
            cy += line_h;
        }
        if (cy >= clip_bottom) break;
        if (cy + line_h < clip_top) {
            cx += ww;
            continue;
        }

        const char *q = w0;
        while (q < p) {
            uint32_t cp = next_utf8_cp(&q);
            if (use_ttf) {
#ifdef CF_ENABLE_STB_TRUETYPE
                CfGlyphEntry *g = get_or_rasterize_glyph(fe, cp, px_size, bold);
                if (g) {
                    if (max_w > 0 && cx > x && (cx - x + g->advance) > max_w) {
                        cx = x;
                        cy += line_h;
                        if (cy >= clip_bottom) return;
                    }
                    blend_glyph_alpha(fb, fb_w, fb_h, cx + g->xoff, cy + ascent_px + g->yoff,
                                      g, rgb, clip_top, clip_bottom);
                    cx += g->advance;
                }
#endif
            } else {
                int32_t cw = CF_FONT_W * scale;
                if (max_w > 0 && cx > x && (cx - x + cw) > max_w) {
                    cx = x;
                    cy += line_h;
                    if (cy >= clip_bottom) return;
                }
                draw_bitmap_cp(fb, fb_w, fb_h, cx, cy, scale, cp, rgb, clip_top, clip_bottom);
                cx += cw;
            }
        }
    }
}

void cf_font_draw_single_line(CfFontEngine *fe, uint32_t *fb, int32_t fb_w, int32_t fb_h,
                              int32_t x, int32_t y, int32_t max_w, int32_t px_size, bool bold,
                              uint32_t rgb, const char *utf8)
{
    if (!fb || !utf8 || !*utf8) return;
    if (max_w <= 0) {
        cf_font_draw_text(fe, fb, fb_w, fb_h, x, y, 0, px_size, bold, rgb, utf8, 0, fb_h);
        return;
    }

    int32_t full_w = cf_font_measure_width(fe, utf8, px_size, bold);
    if (full_w <= max_w) {
        cf_font_draw_text(fe, fb, fb_w, fb_h, x, y, 0, px_size, bold, rgb, utf8, 0, fb_h);
        return;
    }

    int32_t ell_w = cf_font_measure_width(fe, "...", px_size, bold);
    char out[256];
    size_t pos = 0;
    int32_t cur_w = 0;
    const char *p = utf8;
    while (*p && pos + 8 < sizeof(out)) {
        const char *prev = p;
        uint32_t cp = next_utf8_cp(&p);
        if (cp == '\n') break;
        int32_t cw = measure_word_px(fe, prev, p, px_size, bold);
        if (cur_w + cw + ell_w > max_w) break;
        size_t nbytes = (size_t)(p - prev);
        memcpy(out + pos, prev, nbytes);
        pos += nbytes;
        cur_w += cw;
    }
    memcpy(out + pos, "...", 4);
    cf_font_draw_text(fe, fb, fb_w, fb_h, x, y, 0, px_size, bold, rgb, out, 0, fb_h);
}
