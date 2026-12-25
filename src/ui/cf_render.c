#include "cf_brand.h"
#include "cf_render.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static void blend_pixel(uint32_t *dst, uint32_t rgb, uint32_t alpha)
{
    if (alpha >= 255u) {
        *dst = 0xFF000000u | (rgb & 0xFFFFFFu);
        return;
    }
    if (alpha == 0u) return;
    uint32_t bg = *dst;
    uint32_t sr = (rgb >> 16) & 0xFFu, sg = (rgb >> 8) & 0xFFu, sb = rgb & 0xFFu;
    uint32_t br = (bg >> 16) & 0xFFu, bgc = (bg >> 8) & 0xFFu, bb = bg & 0xFFu;
    uint32_t ia = 255u - alpha;
    uint32_t r = (sr * alpha + br * ia) / 255u;
    uint32_t g = (sg * alpha + bgc * ia) / 255u;
    uint32_t b = (sb * alpha + bb * ia) / 255u;
    *dst = 0xFF000000u | (r << 16) | (g << 8) | b;
}

static void fill_rect_alpha(uint32_t *fb, int32_t x, int32_t y, int32_t w, int32_t h,
                            uint32_t rgb, uint8_t alpha, int32_t clip_top, int32_t clip_bottom)
{
    if (w <= 0 || h <= 0 || alpha == 0) return;
    int32_t x0 = x < 0 ? 0 : x;
    int32_t y0 = y < clip_top ? clip_top : y;
    int32_t x1 = (x + w) > CF_FB_WIDTH ? CF_FB_WIDTH : (x + w);
    int32_t y1 = (y + h) > clip_bottom ? clip_bottom : (y + h);
    if (y0 < 0) y0 = 0;
    if (y1 > CF_FB_HEIGHT) y1 = CF_FB_HEIGHT;
    uint32_t px = 0xFF000000u | (rgb & 0xFFFFFFu);
    for (int32_t yy = y0; yy < y1; ++yy) {
        uint32_t *row = fb + (size_t)yy * CF_FB_WIDTH;
        if (alpha == 255) {
            for (int32_t xx = x0; xx < x1; ++xx) row[xx] = px;
        } else {
            for (int32_t xx = x0; xx < x1; ++xx) blend_pixel(&row[xx], rgb, alpha);
        }
    }
}

static void fill_rect(uint32_t *fb, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t rgb)
{
    fill_rect_alpha(fb, x, y, w, h, rgb, 255, 0, CF_FB_HEIGHT);
}

static void fill_rounded_rect_clipped(uint32_t *fb, int32_t x, int32_t y, int32_t w, int32_t h,
                                      int32_t r, uint32_t rgb, uint8_t alpha,
                                      int32_t clip_top, int32_t clip_bottom)
{
    if (w <= 0 || h <= 0 || alpha == 0) return;
    if (r <= 1) { fill_rect_alpha(fb, x, y, w, h, rgb, alpha, clip_top, clip_bottom); return; }
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    fill_rect_alpha(fb, x + r, y, w - 2 * r, h, rgb, alpha, clip_top, clip_bottom);
    fill_rect_alpha(fb, x, y + r, r, h - 2 * r, rgb, alpha, clip_top, clip_bottom);
    fill_rect_alpha(fb, x + w - r, y + r, r, h - 2 * r, rgb, alpha, clip_top, clip_bottom);
    int32_t r2 = r * r;
    for (int32_t dy = 0; dy < r; ++dy) {
        for (int32_t dx = 0; dx < r; ++dx) {
            int32_t rx = r - 1 - dx;
            int32_t ry = r - 1 - dy;
            if (rx * rx + ry * ry <= r2) {
                int32_t pts[4][2] = {
                    { x + dx, y + dy },
                    { x + w - 1 - dx, y + dy },
                    { x + dx, y + h - 1 - dy },
                    { x + w - 1 - dx, y + h - 1 - dy }
                };
                for (int k = 0; k < 4; ++k) {
                    int32_t pxx = pts[k][0], py = pts[k][1];
                    if (pxx >= 0 && pxx < CF_FB_WIDTH && py >= clip_top && py < clip_bottom &&
                        py >= 0 && py < CF_FB_HEIGHT) {
                        blend_pixel(&fb[(size_t)py * CF_FB_WIDTH + (size_t)pxx], rgb, alpha);
                    }
                }
            }
        }
    }
}

static void fill_gradient_rect_clipped(uint32_t *fb, int32_t x, int32_t y, int32_t w, int32_t h,
                                       uint32_t rgb0, uint32_t rgb1, uint8_t alpha,
                                       int32_t clip_top, int32_t clip_bottom)
{
    if (w <= 0 || h <= 0 || alpha == 0) return;
    int32_t x0 = x < 0 ? 0 : x;
    int32_t x1 = (x + w) > CF_FB_WIDTH ? CF_FB_WIDTH : (x + w);
    int32_t y0 = y < clip_top ? clip_top : y;
    int32_t y1 = (y + h) > clip_bottom ? clip_bottom : (y + h);
    if (y0 < 0) y0 = 0;
    if (y1 > CF_FB_HEIGHT) y1 = CF_FB_HEIGHT;
    int32_t r0 = (int32_t)((rgb0 >> 16) & 0xFFu), g0 = (int32_t)((rgb0 >> 8) & 0xFFu), b0 = (int32_t)(rgb0 & 0xFFu);
    int32_t r1 = (int32_t)((rgb1 >> 16) & 0xFFu), g1 = (int32_t)((rgb1 >> 8) & 0xFFu), b1 = (int32_t)(rgb1 & 0xFFu);
    for (int32_t yy = y0; yy < y1; ++yy) {
        int32_t t = h > 1 ? ((yy - y) * 255) / (h - 1) : 0;
        uint32_t r = (uint32_t)(r0 + ((r1 - r0) * t) / 255);
        uint32_t g = (uint32_t)(g0 + ((g1 - g0) * t) / 255);
        uint32_t b = (uint32_t)(b0 + ((b1 - b0) * t) / 255);
        uint32_t rgb = (r << 16) | (g << 8) | b;
        uint32_t *row = fb + (size_t)yy * CF_FB_WIDTH;
        if (alpha == 255) {
            uint32_t px = 0xFF000000u | rgb;
            for (int32_t xx = x0; xx < x1; ++xx) row[xx] = px;
        } else {
            for (int32_t xx = x0; xx < x1; ++xx) blend_pixel(&row[xx], rgb, alpha);
        }
    }
}

static void fill_rounded_rect(uint32_t *fb, int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t rgb)
{
    fill_rounded_rect_clipped(fb, x, y, w, h, r, rgb, 255, 0, CF_FB_HEIGHT);
}

static void stroke_rect_clipped(uint32_t *fb, int32_t x, int32_t y, int32_t w, int32_t h,
                                int32_t t, uint32_t rgb, int32_t clip_top, int32_t clip_bottom)
{
    fill_rect_alpha(fb, x, y, w, t, rgb, 255, clip_top, clip_bottom);
    fill_rect_alpha(fb, x, y + h - t, w, t, rgb, 255, clip_top, clip_bottom);
    fill_rect_alpha(fb, x, y, t, h, rgb, 255, clip_top, clip_bottom);
    fill_rect_alpha(fb, x + w - t, y, t, h, rgb, 255, clip_top, clip_bottom);
}

static void stroke_rect(uint32_t *fb, int32_t x, int32_t y, int32_t w, int32_t h, int32_t t, uint32_t rgb)
{
    stroke_rect_clipped(fb, x, y, w, h, t, rgb, 0, CF_FB_HEIGHT);
}

static void blit_rgba_clipped(uint32_t *fb, const uint8_t *rgba, int32_t src_w, int32_t src_h,
                              int32_t dst_x, int32_t dst_y, int32_t dst_w, int32_t dst_h,
                              int32_t clip_top, int32_t clip_bottom)
{
    if (!rgba || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) return;
    int32_t y0 = dst_y < clip_top ? clip_top : dst_y;
    int32_t y1 = (dst_y + dst_h) > clip_bottom ? clip_bottom : (dst_y + dst_h);
    if (y0 < 0) y0 = 0;
    if (y1 > CF_FB_HEIGHT) y1 = CF_FB_HEIGHT;
    int32_t x0 = dst_x < 0 ? 0 : dst_x;
    int32_t x1 = (dst_x + dst_w) > CF_FB_WIDTH ? CF_FB_WIDTH : (dst_x + dst_w);

    for (int32_t yy = y0; yy < y1; ++yy) {
        int32_t sy = (int32_t)(((int64_t)(yy - dst_y) * src_h) / dst_h);
        if (sy < 0) sy = 0;
        if (sy >= src_h) sy = src_h - 1;
        uint32_t *row = fb + (size_t)yy * CF_FB_WIDTH;
        const uint8_t *srow = rgba + (size_t)sy * (size_t)src_w * 4u;
        for (int32_t xx = x0; xx < x1; ++xx) {
            int32_t sx = (int32_t)(((int64_t)(xx - dst_x) * src_w) / dst_w);
            if (sx < 0) sx = 0;
            if (sx >= src_w) sx = src_w - 1;
            const uint8_t *sp = srow + (size_t)sx * 4u;
            uint32_t a = sp[3];
            if (a == 255u) {
                row[xx] = 0xFF000000u | ((uint32_t)sp[0] << 16) | ((uint32_t)sp[1] << 8) | sp[2];
            } else if (a > 0u) {
                uint32_t rgb = ((uint32_t)sp[0] << 16) | ((uint32_t)sp[1] << 8) | sp[2];
                blend_pixel(&row[xx], rgb, a);
            }
        }
    }
}

static void draw_codefable_mark(uint32_t *fb, int32_t x, int32_t y)
{
    /* Rasterize once on the UI thread, independent of page navigation. */
    static CfImagePool scratch;
    static uint8_t pixels[30 * 30 * 4];
    static bool ready;
    if (!ready) {
        cf_image_pool_init(&scratch);
        int32_t slot = cf_image_pool_decode_svg(&scratch, "codefable", CF_BRAND_SVG, 30, 30);
        const CfDecodedImage *icon = slot >= 0 ? cf_image_pool_get(&scratch, slot) : NULL;
        if (icon && icon->rgba && icon->width == 30 && icon->height == 30) {
            memcpy(pixels, icon->rgba, sizeof(pixels));
            ready = true;
        }
        cf_image_pool_clear(&scratch);
    }
    if (ready)
        blit_rgba_clipped(fb, pixels, 30, 30, x, y, 30, 30, 0, CF_FB_HEIGHT);
}

typedef enum {
    CF_ICO_BACK = 0,
    CF_ICO_FORWARD,
    CF_ICO_RELOAD,
    CF_ICO_STOP,
    CF_ICO_HOME,
    CF_ICO_LOCK,
    CF_ICO_GLOBE,
    CF_ICO_APP,
    CF_ICO_READER,
    CF_ICO_STAR_OUTLINE,
    CF_ICO_STAR_FILLED,
    CF_ICO_DOWNLOAD,
    CF_ICO_MENU,
    CF_ICO_PLUS,
    CF_ICO_CLOSE,
    CF_ICO_CHEVRON_DOWN,
    CF_ICO_COUNT
} CfVectorIconId;

static const char *kVectorIconSvg[CF_ICO_COUNT] = {
    /* BACK */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><path d=\"M15 4 L7 12 L15 20 L17 18 L11 12 L17 6 Z\" fill=\"#FFFFFF\"/></svg>",
    /* FORWARD */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><path d=\"M9 4 L17 12 L9 20 L7 18 L13 12 L7 6 Z\" fill=\"#FFFFFF\"/></svg>",
    /* RELOAD */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><path d=\"M17.65 6.35 A7.95 7.95 0 1 0 19.73 14 H17.65 A6 6 0 1 1 12 6 C13.66 6 15.14 6.69 16.22 7.78 L13 11 H20 V4 Z\" fill=\"#FFFFFF\"/></svg>",
    /* STOP / CLOSE BIG */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><path d=\"M18.3 5.7 L12 12 L5.7 5.7 L4.3 7.1 L10.6 13.4 L4.3 19.7 L5.7 21.1 L12 14.8 L18.3 21.1 L19.7 19.7 L13.4 13.4 L19.7 7.1 Z\" fill=\"#FFFFFF\"/></svg>",
    /* HOME */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><path d=\"M12 3 L3 11 H6 V20 H10 V14 H14 V20 H18 V11 H21 Z\" fill=\"#FFFFFF\"/></svg>",
    /* LOCK (HTTPS) */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><path d=\"M17 10 H16 V7 A4 4 0 0 0 8 7 V10 H7 A2 2 0 0 0 5 12 V20 A2 2 0 0 0 7 22 H17 A2 2 0 0 0 19 20 V12 A2 2 0 0 0 17 10 Z M10 7 A2 2 0 0 1 14 7 V10 H10 Z\" fill=\"#FFFFFF\"/></svg>",
    /* GLOBE (HTTP) */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><circle cx=\"12\" cy=\"12\" r=\"9\" fill=\"none\" stroke=\"#FFFFFF\" stroke-width=\"2\"/><path d=\"M3 12 H21 M12 3 C15 6 15 18 12 21 C9 18 9 6 12 3 Z\" fill=\"none\" stroke=\"#FFFFFF\" stroke-width=\"1.8\"/></svg>",
    /* APP / SHIELD */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><path d=\"M12 2 L4 5 V11 C4 16.5 7.4 21.4 12 23 C16.6 21.4 20 16.5 20 11 V5 Z M10 15.5 L7 12.5 L8.4 11.1 L10 12.7 L15.6 7.1 L17 8.5 Z\" fill=\"#FFFFFF\"/></svg>",
    /* READER (BOOK) */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><path d=\"M3 5 H10 C11.1 5 12 5.9 12 7 V19 C11.3 18.4 10.4 18 9.5 18 H3 Z M21 5 H14 C12.9 5 12 5.9 12 7 V19 C12.7 18.4 13.6 18 14.5 18 H21 Z\" fill=\"none\" stroke=\"#FFFFFF\" stroke-width=\"2\"/></svg>",
    /* STAR OUTLINE */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><path d=\"M12 2.5 L14.9 8.6 L21.6 9.5 L16.7 14.2 L17.9 20.8 L12 17.6 L6.1 20.8 L7.3 14.2 L2.4 9.5 L9.1 8.6 Z\" fill=\"none\" stroke=\"#FFFFFF\" stroke-width=\"2\"/></svg>",
    /* STAR FILLED */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><path d=\"M12 2.5 L14.9 8.6 L21.6 9.5 L16.7 14.2 L17.9 20.8 L12 17.6 L6.1 20.8 L7.3 14.2 L2.4 9.5 L9.1 8.6 Z\" fill=\"#FFFFFF\"/></svg>",
    /* DOWNLOAD */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><path d=\"M11 3 H13 V13 L16.5 9.5 L18 11 L12 17 L6 11 L7.5 9.5 L11 13 Z M4 19 H20 V21 H4 Z\" fill=\"#FFFFFF\"/></svg>",
    /* MENU (3 DOTS VERTICAL, CHROME STYLE) */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><circle cx=\"12\" cy=\"5\" r=\"2.2\" fill=\"#FFFFFF\"/><circle cx=\"12\" cy=\"12\" r=\"2.2\" fill=\"#FFFFFF\"/><circle cx=\"12\" cy=\"19\" r=\"2.2\" fill=\"#FFFFFF\"/></svg>",
    /* PLUS */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><path d=\"M11 4 H13 V11 H20 V13 H13 V20 H11 V13 H4 V11 H11 Z\" fill=\"#FFFFFF\"/></svg>",
    /* CLOSE SMALL */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><path d=\"M17 7 L12 12 L7 7 L5.6 8.4 L10.6 13.4 L5.6 18.4 L7 19.8 L12 14.8 L17 19.8 L18.4 18.4 L13.4 13.4 L18.4 8.4 Z\" fill=\"#FFFFFF\"/></svg>",
    /* CHEVRON DOWN */
    "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" xmlns=\"http://www.w3.org/2000/svg\"><path d=\"M6 9 L12 15 L18 9 L16.6 7.6 L12 12.2 L7.4 7.6 Z\" fill=\"#FFFFFF\"/></svg>"
};

static void draw_vector_icon(uint32_t *fb, CfVectorIconId id, int32_t dst_x, int32_t dst_y,
                             int32_t size, uint32_t tint_rgb, int32_t clip_top, int32_t clip_bottom)
{
    static uint8_t alpha_atlas[CF_ICO_COUNT][18 * 18];
    static bool atlas_ready = false;
    if (!atlas_ready) {
        static CfImagePool scratch;
        cf_image_pool_init(&scratch);
        for (int i = 0; i < CF_ICO_COUNT; ++i) {
            char key[24];
            snprintf(key, sizeof(key), "ico_%d", i);
            int32_t slot = cf_image_pool_decode_svg(&scratch, key, kVectorIconSvg[i], 18, 18);
            const CfDecodedImage *img = slot >= 0 ? cf_image_pool_get(&scratch, slot) : NULL;
            if (img && img->rgba && img->width == 18 && img->height == 18) {
                for (int p = 0; p < 18 * 18; ++p) {
                    alpha_atlas[i][p] = img->rgba[p * 4 + 3];
                }
            }
            cf_image_pool_clear(&scratch);
        }
        atlas_ready = true;
    }
    if (id < 0 || id >= CF_ICO_COUNT || size <= 0) return;

    int32_t y0 = dst_y < clip_top ? clip_top : dst_y;
    int32_t y1 = (dst_y + size) > clip_bottom ? clip_bottom : (dst_y + size);
    if (y0 < 0) y0 = 0;
    if (y1 > CF_FB_HEIGHT) y1 = CF_FB_HEIGHT;
    int32_t x0 = dst_x < 0 ? 0 : dst_x;
    int32_t x1 = (dst_x + size) > CF_FB_WIDTH ? CF_FB_WIDTH : (dst_x + size);

    const uint8_t *mask = alpha_atlas[id];
    for (int32_t yy = y0; yy < y1; ++yy) {
        int32_t sy = ((yy - dst_y) * 18) / size;
        if (sy < 0) sy = 0;
        if (sy >= 18) sy = 17;
        uint32_t *row = fb + (size_t)yy * CF_FB_WIDTH;
        const uint8_t *mrow = mask + sy * 18;
        for (int32_t xx = x0; xx < x1; ++xx) {
            int32_t sx = ((xx - dst_x) * 18) / size;
            if (sx < 0) sx = 0;
            if (sx >= 18) sx = 17;
            uint8_t a = mrow[sx];
            if (a > 0) blend_pixel(&row[xx], tint_rgb, a);
        }
    }
}

static int32_t overscan_margin(const CfBrowserShell *shell)
{
    int32_t pct = shell ? shell->settings.overscan_pct : 3;
    if (pct < 0) pct = 0;
    if (pct > 8) pct = 8;
    return (CF_FB_WIDTH * pct) / 200;
}

static void draw_cursor(uint32_t *fb, int32_t cx, int32_t cy, bool mousekeys)
{
    for (int i = 0; i < 18; ++i) {
        int w = (i < 12) ? (i + 1) : (18 - i) / 2 + 2;
        fill_rect(fb, cx - 1, cy + i - 1, w + 2, 2, 0x000000u);
        fill_rect(fb, cx, cy + i, w, 1, mousekeys ? 0x38BDF8u : ((i < 14) ? 0xFFFFFFu : 0x0048F7u));
    }
}

static void draw_media_widget(uint32_t *fb, CfFontEngine *font, const CfMediaPlayer *mp,
                              bool is_video, int32_t sx, int32_t sy, int32_t w, int32_t h,
                              int32_t clip_top, int32_t clip_bottom)
{
    fill_rounded_rect_clipped(fb, sx, sy, w, h, 10, 0x090E1Cu, 255, clip_top, clip_bottom);
    stroke_rect_clipped(fb, sx, sy, w, h, 1, 0x0048F7u, clip_top, clip_bottom);

    int32_t ctrl_y = sy + h - 42;
    if (is_video) {
        int32_t vh = h - 44;
        if (mp && mp->video_rgba && mp->video_w > 0 && mp->video_h > 0) {
            blit_rgba_clipped(fb, mp->video_rgba, mp->video_w, mp->video_h,
                              sx + 2, sy + 2, w - 4, vh - 2, clip_top, clip_bottom);
        } else {
            fill_rect_alpha(fb, sx + 2, sy + 2, w - 4, vh - 2, 0x0F172Au, 255, clip_top, clip_bottom);
            const char *msg = (mp && mp->status_text[0]) ? mp->status_text : "Player Video HTML5 (experimental)";
            cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, sx + 16, sy + vh / 2 - 12,
                              w - 32, 15, false, 0x94A3B8u, msg, clip_top, clip_bottom);
        }
    }

    fill_rect_alpha(fb, sx + 2, ctrl_y, w - 4, 40, 0x111827u, 245, clip_top, clip_bottom);
    fill_rounded_rect_clipped(fb, sx + 8, ctrl_y + 6, 68, 28, 6, 0x0048F7u, 255, clip_top, clip_bottom);
    cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, sx + 15, ctrl_y + 11, 58, 13, true, 0xFFFFFFu,
                      (mp && mp->playing) ? "Pausar" : "Tocar", clip_top, clip_bottom);

    fill_rounded_rect_clipped(fb, sx + 82, ctrl_y + 6, 50, 28, 6,
                              (mp && mp->muted) ? 0x7F1D1Du : 0x1E293Bu, 255, clip_top, clip_bottom);
    cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, sx + 88, ctrl_y + 11, 42, 12, false, 0xE2E8F0u,
                      (mp && mp->muted) ? "Mudo" : "Som", clip_top, clip_bottom);

    /* Controles de volume (- / +) e tela cheia para video */
    fill_rounded_rect_clipped(fb, sx + 136, ctrl_y + 6, 26, 28, 6, 0x1E293Bu, 255, clip_top, clip_bottom);
    cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, sx + 145, ctrl_y + 10, 14, 14, true, 0xE2E8F0u, "-", clip_top, clip_bottom);
    fill_rounded_rect_clipped(fb, sx + 165, ctrl_y + 6, 26, 28, 6, 0x1E293Bu, 255, clip_top, clip_bottom);
    cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, sx + 173, ctrl_y + 10, 14, 14, true, 0xE2E8F0u, "+", clip_top, clip_bottom);

    int32_t fs_extra = is_video ? 44 : 0;
    if (is_video) {
        fill_rounded_rect_clipped(fb, sx + w - 42, ctrl_y + 6, 34, 28, 6, 0x1E293Bu, 255, clip_top, clip_bottom);
        cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, sx + w - 35, ctrl_y + 11, 26, 12, true, 0x38BDF8u, "FS", clip_top, clip_bottom);
    }

    int32_t bar_x = sx + 198;
    int32_t bar_w = w - 294 - fs_extra;
    if (bar_w > 36) {
        fill_rounded_rect_clipped(fb, bar_x, ctrl_y + 16, bar_w, 8, 4, 0x334155u, 255, clip_top, clip_bottom);
        double pct = (mp && mp->duration_sec > 0.1) ? (mp->current_sec / mp->duration_sec) : 0.0;
        if (pct < 0.0) pct = 0.0;
        if (pct > 1.0) pct = 1.0;
        int32_t fw = (int32_t)(pct * bar_w);
        if (fw > 2) fill_rounded_rect_clipped(fb, bar_x, ctrl_y + 16, fw, 8, 4, 0x38BDF8u, 255, clip_top, clip_bottom);
    }

    char tbuf[48];
    int cur_s = mp ? (int)mp->current_sec : 0;
    int dur_s = mp ? (int)mp->duration_sec : 0;
    snprintf(tbuf, sizeof(tbuf), "%02d:%02d/%02d:%02d", cur_s / 60, cur_s % 60, dur_s / 60, dur_s % 60);
    cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, sx + w - 88 - fs_extra, ctrl_y + 12, 84, 12, false,
                      0xCBD5E1u, tbuf, clip_top, clip_bottom);
    if (!is_video && mp && mp->status_text[0]) {
        cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, sx + 10, sy + 2, w - 20, 12, false,
                          0x94A3B8u, mp->status_text, clip_top, clip_bottom);
    }
}

void cf_render_frame(uint32_t *fb, const CfBrowserShell *shell, const CfDomDocument *doc,
                     const CfUiRuntimeState *ui)
{
    if (!fb || !shell || !ui) return;

    bool dark = shell->settings.dark_theme;
    CfFontEngine *font = ui->font;

    uint32_t c_chrome_bg   = dark ? 0x0B1222u : 0xE2E8F0u;
    uint32_t c_tab_idle    = dark ? 0x090F1Du : 0xCBD5E1u;
    uint32_t c_tab_active  = dark ? 0x16223Du : 0xFFFFFFu;
    uint32_t c_btn_bg      = dark ? 0x16213Au : 0xFFFFFFu;
    uint32_t c_omnibox_bg  = dark ? 0x070C18u : 0xFFFFFFu;
    uint32_t c_omnibox_bd  = dark ? 0x283A61u : 0x94A3B8u;
    uint32_t c_text_main   = dark ? 0xF8FAFCu : 0x0F172Au;
    uint32_t c_text_muted  = dark ? 0x94A3B8u : 0x475569u;
    uint32_t c_footer_bg   = dark ? 0x070B16u : 0xCBD5E1u;

    int32_t m = overscan_margin(shell);
    int32_t left = m;
    int32_t right = CF_FB_WIDTH - m;
    int32_t top = m / 2;
    int32_t usable_w = right - left;
    int32_t chrome_h = shell->settings.fullscreen ? 0 : CF_CHROME_HEIGHT;
    int32_t vp_top = top + chrome_h;
    int32_t vp_bottom = CF_FB_HEIGHT - (m / 2) - 26;

    uint32_t page_bg = doc ? doc->page_bg_rgb : (dark ? 0x090F1Eu : 0xF1F5F9u);
    fill_rect(fb, 0, 0, CF_FB_WIDTH, CF_FB_HEIGHT, page_bg);

    /* 1. Chrome moderno estilo navegador desktop preservando identidade CodeFable (#0048F7) */
    if (!shell->settings.fullscreen) {
        fill_rect(fb, 0, 0, CF_FB_WIDTH, vp_top, c_chrome_bg);
        fill_rect(fb, 0, vp_top - 1, CF_FB_WIDTH, 1, dark ? 0x1E293Bu : 0x94A3B8u);

        if (ui->loading || ui->pending_async_net > 0) {
            int32_t pct = ui->loading ? ui->load_progress_pct : 65;
            if (pct < 10) pct = 10;
            if (pct > 100) pct = 100;
            int32_t pw = (CF_FB_WIDTH * pct) / 100;
            fill_rect(fb, 0, vp_top - 3, pw, 3, 0x0048F7u);
            if (pw > 40) fill_rect(fb, pw - 40, vp_top - 3, 40, 3, 0x38BDF8u);
        }

        /* Faixa de abas estilo Chrome / Brave */
        int32_t tab_y = top + 4;
        int32_t tab_x = left;
        draw_codefable_mark(fb, tab_x, tab_y);
        tab_x += 38;
        for (size_t i = 0; i < shell->tabs.count && tab_x + 196 < right - 44; ++i) {
            bool act = (i == shell->tabs.active_index);
            fill_rounded_rect(fb, tab_x, tab_y, 190, 31, 10, act ? c_tab_active : c_tab_idle);
            if (act) fill_rect(fb, tab_x + 12, tab_y, 166, 3, 0x0048F7u);
            cf_font_draw_single_line(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT,
                                     tab_x + 12, tab_y + 7, 148, 14, act,
                                     act ? c_text_main : c_text_muted,
                                     shell->tabs.tabs[i].title);
            draw_vector_icon(fb, CF_ICO_CLOSE, tab_x + 166, tab_y + 9, 13,
                             act ? c_text_muted : 0x64748Bu, 0, CF_FB_HEIGHT);
            tab_x += 196;
        }
        fill_rounded_rect(fb, tab_x, tab_y, 32, 31, 10, c_btn_bg);
        draw_vector_icon(fb, CF_ICO_PLUS, tab_x + 8, tab_y + 8, 16, 0x38BDF8u, 0, CF_FB_HEIGHT);

        /* Barra de ferramentas com icones vetoriais */
        int32_t bar_y = top + 42;
        int32_t bx = left;
        bool can_back = cf_tabs_can_go_back(&shell->tabs);
        bool can_fwd = cf_tabs_can_go_forward(&shell->tabs);
        const CfVectorIconId nav_icons[4] = {
            CF_ICO_BACK, CF_ICO_FORWARD, ui->loading ? CF_ICO_STOP : CF_ICO_RELOAD, CF_ICO_HOME
        };
        uint32_t nav_cols[4] = {
            can_back ? c_text_main : 0x475569u,
            can_fwd ? c_text_main : 0x475569u,
            ui->loading ? 0xF87171u : c_text_main,
            c_text_main
        };
        for (int i = 0; i < 4; ++i) {
            fill_rounded_rect(fb, bx, bar_y, 36, 36, 10, c_btn_bg);
            draw_vector_icon(fb, nav_icons[i], bx + 9, bar_y + 9, 18, nav_cols[i], 0, CF_FB_HEIGHT);
            bx += 42;
        }

        /* Omnibox em pilula estilo Chrome/Brave com cadeado + Modo Leitura + Estrela */
        int32_t right_tools_w = 86; /* Downloads (36) + gap (6) + Menu (36) + margem (8) */
        int32_t addr_x = bx;
        int32_t addr_w = usable_w - (bx - left) - right_tools_w;
        if (addr_w < 260) addr_w = 260;
        bool addr_focus = (shell->focus == CF_FOCUS_ADDRESS_BAR);
        fill_rounded_rect(fb, addr_x, bar_y, addr_w, 36, 18, c_omnibox_bg);
        stroke_rect(fb, addr_x, bar_y, addr_w, 36, addr_focus ? 2 : 1, addr_focus ? 0x0048F7u : c_omnibox_bd);

        const CfTab *active = cf_tabs_active(&shell->tabs);
        const char *shown = addr_focus && ui->address_edit[0] ? ui->address_edit
                          : (active ? active->url : "about:home");
        bool is_https = strncmp(shown, "https://", 8) == 0;
        bool is_http = strncmp(shown, "http://", 7) == 0;
        CfVectorIconId sec_ico = is_https ? CF_ICO_LOCK : (is_http ? CF_ICO_GLOBE : CF_ICO_APP);
        uint32_t sec_col = is_https ? 0x34D399u : (is_http ? 0xFBBF24u : 0x60A5FAu);
        draw_vector_icon(fb, sec_ico, addr_x + 12, bar_y + 9, 18, sec_col, 0, CF_FB_HEIGHT);

        if (addr_focus && ui->address_selected_all) {
            fill_rounded_rect(fb, addr_x + 36, bar_y + 6, addr_w - 114, 24, 6, 0x0048F7u);
        }
        cf_font_draw_single_line(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT,
                                 addr_x + 38, bar_y + 9, addr_w - 118, 15, false,
                                 (addr_focus && ui->address_selected_all) ? 0xFFFFFFu : c_text_main, shown);

        /* Icone vetorial Modo Leitura dentro da omnibox */
        int32_t rdr_x = addr_x + addr_w - 72;
        fill_rounded_rect(fb, rdr_x, bar_y + 5, 32, 26, 10,
                          shell->settings.reader_mode ? 0x0048F7u : (dark ? 0x111C33u : 0xE2E8F0u));
        draw_vector_icon(fb, CF_ICO_READER, rdr_x + 7, bar_y + 9, 18,
                         shell->settings.reader_mode ? 0xFFFFFFu : c_text_muted, 0, CF_FB_HEIGHT);

        /* Icone vetorial Estrela de Favoritos dentro da omnibox */
        int32_t star_x = addr_x + addr_w - 36;
        bool is_fav = active && cf_shell_is_bookmarked(shell, active->url);
        draw_vector_icon(fb, is_fav ? CF_ICO_STAR_FILLED : CF_ICO_STAR_OUTLINE,
                         star_x + 6, bar_y + 9, 18, is_fav ? 0xFBBF24u : c_text_muted, 0, CF_FB_HEIGHT);

        /* Downloads + Menu (3 pontos verticais) */
        int32_t dl_x = addr_x + addr_w + 8;
        fill_rounded_rect(fb, dl_x, bar_y, 36, 36, 10, c_btn_bg);
        draw_vector_icon(fb, CF_ICO_DOWNLOAD, dl_x + 9, bar_y + 9, 18, 0x38BDF8u, 0, CF_FB_HEIGHT);

        int32_t menu_x = dl_x + 42;
        fill_rounded_rect(fb, menu_x, bar_y, 36, 36, 10, ui->menu_open ? 0x0048F7u : c_btn_bg);
        draw_vector_icon(fb, CF_ICO_MENU, menu_x + 9, bar_y + 9, 18,
                         ui->menu_open ? 0xFFFFFFu : c_text_main, 0, CF_FB_HEIGHT);
    }

    /* 2. Conteudo da pagina ou Modo Diagnostico */
    if (ui->diag_mode) {
        fill_rounded_rect(fb, left, vp_top + 10, usable_w, vp_bottom - vp_top - 20, 12, 0x0F172Au);
        stroke_rect(fb, left, vp_top + 10, usable_w, vp_bottom - vp_top - 20, 2, 0x0048F7u);
        int32_t dy = vp_top + 24;
        cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, left + 22, dy, usable_w - 44, 24, true,
                          0x38BDF8u, "CodeFable Navegador 360 — Diagnóstico de Hardware e Sistema", vp_top, vp_bottom);
        dy += 38;
        char l1[240], l2[240], l3[240], l4[240], l5[240], ldiag[200];
        snprintf(l1, sizeof(l1), "RAM física: %u / %u MiB livres | Quadro: %u µs | Cache HTTP: %u KiB (%u itens)",
                 (unsigned)ui->mem.free_ram_mb, (unsigned)ui->mem.total_ram_mb,
                 (unsigned)ui->last_frame_us,
                 (unsigned)(shell->cache.total_bytes / 1024u), (unsigned)shell->cache.count);
        snprintf(l2, sizeof(l2), "Fonte: %s | Cache glifos: %u KiB | Imagens/SVG/GIF: %u KiB (%u)",
                 (font && font->active_font_name[0]) ? font->active_font_name : "Bitmap",
                 (unsigned)(font ? font->cache_bytes / 1024u : 0u),
                 (unsigned)(doc ? doc->images.total_bytes / 1024u : 0u),
                 (unsigned)(doc ? doc->images.count : 0u));
        snprintf(l3, sizeof(l3), "Mídia HTML5: %u KiB (%u players, XAudio: %s) | WebSockets: %u | Fila Fetch/XHR: %u",
                 (unsigned)(ui->media ? ui->media->total_bytes / 1024u : 0u),
                 (unsigned)(ui->media ? ui->media->count : 0u),
                 (ui->media && ui->media->hw_audio_active) ? "48 kHz Ativo" : "Inativo",
                 (unsigned)ui->active_websockets, (unsigned)ui->pending_async_net);
        snprintf(l4, sizeof(l4), "Segurança → CSP blq: %u | Misto blq: %u | CORS blq: %u | Cookies: %u | Storage: %u | IDB: %u",
                 (unsigned)shell->security.blocked_csp_count,
                 (unsigned)shell->security.blocked_mixed_count,
                 (unsigned)shell->security.blocked_cors_count,
                 (unsigned)shell->cookies.count, (unsigned)shell->local_storage.count,
                 (unsigned)shell->idb.count);
        snprintf(l5, sizeof(l5), "Produtividade → Histórico: %u | Favoritos: %u | Downloads: %u | Atalhos: %u | MouseKeys: %s",
                 (unsigned)shell->history.count, (unsigned)shell->bookmark_count, (unsigned)shell->downloads.count,
                 (unsigned)shell->shortcuts.count,
                 shell->settings.mousekeys_enabled ? "ATIVO" : "Desligado");

        cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, left + 22, dy, usable_w - 44, 15, false, 0x34D399u, l1, vp_top, vp_bottom); dy += 26;
        cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, left + 22, dy, usable_w - 44, 15, false, 0xA7F3D0u, l2, vp_top, vp_bottom); dy += 26;
        cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, left + 22, dy, usable_w - 44, 15, false, 0x93C5FDu, l3, vp_top, vp_bottom); dy += 26;
        cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, left + 22, dy, usable_w - 44, 15, false, 0xC4B5FDu, l4, vp_top, vp_bottom); dy += 26;
        cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, left + 22, dy, usable_w - 44, 15, false, 0xFDE68Au, l5, vp_top, vp_bottom); dy += 32;

        cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, left + 22, dy, usable_w - 44, 14, false, 0xE2E8F0u,
                          ui->caps.usb_keyboard_status ? ui->caps.usb_keyboard_status : "Teclado USB: pronto (ABNT2)", vp_top, vp_bottom); dy += 24;
        cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, left + 22, dy, usable_w - 44, 14, false, 0x93C5FDu,
                          "Entrada suportada: Controle Xbox 360 + Teclado USB (ABNT2) + MouseKeys (Alt+Shift+M)", vp_top, vp_bottom); dy += 28;

        cf_input_format_diag_line(&shell->input.diag, ldiag, sizeof(ldiag));
        cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, left + 22, dy, usable_w - 44, 14, true, 0x60A5FAu,
                          "Último evento de entrada (sem texto digitado):", vp_top, vp_bottom); dy += 20;
        cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, left + 22, dy, usable_w - 44, 14, false, 0xF8FAFCu, ldiag, vp_top, vp_bottom);
    } else if (doc) {
        const CfTab *active = cf_tabs_active(&shell->tabs);
        int32_t scroll_y = active ? active->scroll_y : 0;

        int32_t order[CF_DOM_MAX_NODES];
        size_t ocount = 0;
        for (size_t i = 0; i < doc->node_count; ++i) {
            if (doc->nodes[i].visible && doc->nodes[i].box_w > 0 && doc->nodes[i].box_h > 0) {
                order[ocount++] = (int32_t)i;
            }
        }
        for (size_t i = 1; i < ocount; ++i) {
            int32_t key = order[i];
            int32_t kz = doc->nodes[key].z_index;
            size_t j = i;
            while (j > 0 && doc->nodes[order[j - 1]].z_index > kz) {
                order[j] = order[j - 1];
                --j;
            }
            order[j] = key;
        }

        for (size_t k = 0; k < ocount; ++k) {
            int32_t idx = order[k];
            const CfDomNode *n = &doc->nodes[idx];
            int32_t sx = left + n->box_x;
            int32_t sy = n->is_fixed ? (vp_top + n->box_y) : (vp_top + n->box_y - scroll_y);
            if (n->is_sticky) {
                int32_t min_sy = vp_top + n->sticky_top;
                if (sy < min_sy) sy = min_sy;
            }
            if (sy + n->box_h < vp_top || sy >= vp_bottom) continue;

            uint8_t op = n->style.opacity;
            if (op == 0) continue;

            bool focused = (idx == doc->focused_node);

            if (strcmp(n->tag, "img") == 0 || strcmp(n->tag, "svg") == 0) {
                const CfDecodedImage *img = cf_image_pool_get(&doc->images, n->image_index);
                if (img && img->rgba) {
                    blit_rgba_clipped(fb, img->rgba, img->width, img->height,
                                      sx, sy, n->box_w, n->box_h, vp_top, vp_bottom);
                } else {
                    fill_rounded_rect_clipped(fb, sx, sy, n->box_w, n->box_h, 8, 0x1E293Bu, op, vp_top, vp_bottom);
                    stroke_rect_clipped(fb, sx, sy, n->box_w, n->box_h, 1, 0x475569u, vp_top, vp_bottom);
                    cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, sx + 8, sy + 8, n->box_w - 16,
                                      14, false, 0x94A3B8u, n->alt[0] ? n->alt : "[Imagem]", vp_top, vp_bottom);
                }
                continue;
            }

            if (strcmp(n->tag, "video") == 0 || strcmp(n->tag, "audio") == 0) {
                const CfMediaPlayer *mp = ui->media ? cf_media_pool_get(ui->media, n->media_index) : NULL;
                draw_media_widget(fb, font, mp, strcmp(n->tag, "video") == 0,
                                  sx, sy, n->box_w, n->box_h, vp_top, vp_bottom);
                if (focused) stroke_rect_clipped(fb, sx - 2, sy - 2, n->box_w + 4, n->box_h + 4, 2, 0x38BDF8u, vp_top, vp_bottom);
                continue;
            }

            if (strcmp(n->tag, "iframe") == 0) {
                fill_rounded_rect_clipped(fb, sx, sy, n->box_w, n->box_h, 10, dark ? 0x111B30u : 0xE2E8F0u, op, vp_top, vp_bottom);
                stroke_rect_clipped(fb, sx, sy, n->box_w, n->box_h, 1, 0x0048F7u, vp_top, vp_bottom);
                char ilbl[256];
                snprintf(ilbl, sizeof(ilbl), "Quadro incorporado (clique para abrir): %s", n->src[0] ? n->src : "conteudo externo");
                cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, sx + 12, sy + 14, n->box_w - 24,
                                  14, false, dark ? 0x93C5FDu : 0x0048F7u, ilbl, vp_top, vp_bottom);
                continue;
            }

            if (strcmp(n->tag, "hr") == 0) {
                fill_rect_alpha(fb, sx, sy + 2, n->box_w, 2, 0x334155u, op, vp_top, vp_bottom);
                continue;
            }

            bool is_chk = (strcmp(n->tag, "input") == 0 &&
                          (strcmp(n->type, "checkbox") == 0 || strcmp(n->type, "radio") == 0));
            bool is_submit_in = (strcmp(n->tag, "input") == 0 && strcmp(n->type, "submit") == 0);
            bool is_select = (strcmp(n->tag, "select") == 0);
            bool is_input = !is_chk && !is_submit_in && !is_select && (strcmp(n->tag, "input") == 0 || strcmp(n->tag, "textarea") == 0);
            bool is_btn = (strcmp(n->tag, "button") == 0) || is_submit_in;
            bool is_link = (strcmp(n->tag, "a") == 0);

            if (is_chk) {
                fill_rounded_rect_clipped(fb, sx, sy, n->box_w, n->box_h, 5, n->checked ? 0x0048F7u : 0x0F172Au, op, vp_top, vp_bottom);
                stroke_rect_clipped(fb, sx, sy, n->box_w, n->box_h, 2, focused ? 0x38BDF8u : 0x64748Bu, vp_top, vp_bottom);
                if (n->checked) {
                    cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, sx + 7, sy + 3, 18, 16, true, 0xFFFFFFu, "✓", vp_top, vp_bottom);
                }
                continue;
            }

            int32_t rad = n->style.border_radius > 0 ? n->style.border_radius : (is_btn || is_input || is_select ? 8 : 0);
            if (n->style.has_shadow && (n->style.has_bg || is_btn)) {
                fill_rounded_rect_clipped(fb, sx + 3, sy + 4, n->box_w, n->box_h, rad, 0x000000u, 70, vp_top, vp_bottom);
            }
            if (n->style.has_bg || is_input || is_select || is_btn) {
                uint32_t bg = n->style.has_bg ? n->style.bg_rgb : (is_btn ? 0x0048F7u : (dark ? 0x0F172Au : 0xFFFFFFu));
                if (n->style.has_gradient) {
                    fill_gradient_rect_clipped(fb, sx, sy, n->box_w, n->box_h, bg, n->style.bg_grad_rgb, op, vp_top, vp_bottom);
                } else {
                    fill_rounded_rect_clipped(fb, sx, sy, n->box_w, n->box_h, rad, bg, op, vp_top, vp_bottom);
                }
            }
            if (ui->find_open && ui->find_match_node == idx) {
                fill_rounded_rect_clipped(fb, sx - 2, sy - 2, n->box_w + 4, n->box_h + 4, 6, 0xCA8A04u, 110, vp_top, vp_bottom);
            }
            if (n->style.has_border || is_input || is_select || focused) {
                uint32_t bc = focused ? 0x38BDF8u : (n->style.has_border ? n->style.border_rgb : 0x334155u);
                stroke_rect_clipped(fb, sx, sy, n->box_w, n->box_h, focused ? 2 : 1, bc, vp_top, vp_bottom);
            }

            int32_t px_sz = (n->style.font_px > 0 ? n->style.font_px : 16) * shell->settings.zoom_pct / 100;
            if (px_sz < 12) px_sz = 12;
            if (px_sz > 42) px_sz = 42;

            if (is_select) {
                const char *lbl = (n->text && n->text[0]) ? n->text : "(selecionar)";
                cf_font_draw_single_line(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, sx + 10, sy + 7, n->box_w - 34,
                                         px_sz, false, dark ? 0xF8FAFCu : 0x0F172Au, lbl);
                draw_vector_icon(fb, CF_ICO_CHEVRON_DOWN, sx + n->box_w - 24, sy + (n->box_h - 16) / 2, 16,
                                 c_text_muted, vp_top, vp_bottom);
            } else if (is_input) {
                bool is_pwd = (strcmp(n->type, "password") == 0);
                char masked[128];
                const char *txt = (n->value && n->value[0]) ? n->value : n->placeholder;
                uint32_t col = (n->value && n->value[0]) ? (dark ? 0xF8FAFCu : 0x0F172Au) : 0x64748Bu;
                if (is_pwd && n->value && n->value[0]) {
                    size_t ln = strlen(n->value);
                    if (ln >= sizeof(masked)) ln = sizeof(masked) - 1;
                    memset(masked, '*', ln);
                    masked[ln] = '\0';
                    txt = masked;
                }
                if (focused && ui->input_selected_all && n->value && n->value[0]) {
                    fill_rounded_rect_clipped(fb, sx + 6, sy + 5, n->box_w - 12, n->box_h - 10, 5, 0x0048F7u, 180, vp_top, vp_bottom);
                    col = 0xFFFFFFu;
                }
                cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, sx + 10, sy + 7, n->box_w - 20,
                                  px_sz, false, col, txt ? txt : "", vp_top, vp_bottom);
            } else if (!n->rendered_via_runs && n->text && n->text[0]) {
                uint32_t fg = n->style.has_color ? n->style.color_rgb
                            : (is_btn ? 0xFFFFFFu : (is_link ? (dark ? 0x60A5FAu : 0x0048F7u) : doc->page_fg_rgb));
                int32_t pad = n->style.padding > 0 ? 12 : (is_btn ? 14 : 4);
                int32_t tx = sx + pad;
                if (n->style.text_center || is_btn) {
                    int32_t tw = cf_font_measure_width(font, n->text, px_sz, n->style.font_bold);
                    if (tw < n->box_w - pad * 2) tx = sx + (n->box_w - tw) / 2;
                }
                cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, tx, sy + (is_btn ? 7 : 3),
                                  n->box_w - pad * 2, px_sz, n->style.font_bold, fg, n->text, vp_top, vp_bottom);
                if (is_link && !n->style.has_bg) {
                    int32_t uw = cf_font_measure_width(font, n->text, px_sz, n->style.font_bold);
                    if (uw > n->box_w - pad * 2) uw = n->box_w - pad * 2;
                    fill_rect_alpha(fb, tx, sy + n->box_h - 4, uw, 1, focused ? 0xFBBF24u : 0x38BDF8u, 200, vp_top, vp_bottom);
                }
            }
        }

        /* Desenho dos inline runs (textos, links e negritos intercalados na ordem exata) */
        for (size_t r = 0; r < doc->inline_run_count; ++r) {
            const CfInlineRun *run = &doc->inline_runs[r];
            if (run->node_idx < 0 || (size_t)run->node_idx >= doc->node_count || run->opacity == 0) continue;
            const CfDomNode *rn = &doc->nodes[run->node_idx];
            if (!rn->text) continue;
            int32_t rx = left + run->x;
            int32_t ry = run->is_fixed ? (vp_top + run->y) : (vp_top + run->y - scroll_y);
            if (run->is_sticky && ry < vp_top + run->sticky_top) ry = vp_top + run->sticky_top;
            if (ry + run->h < vp_top || ry >= vp_bottom) continue;

            char seg[512];
            size_t slen = run->text_len < sizeof(seg) - 1 ? run->text_len : sizeof(seg) - 1;
            memcpy(seg, rn->text + run->text_off, slen);
            seg[slen] = '\0';

            bool rfocus = (run->click_node >= 0 && run->click_node == doc->focused_node);
            cf_font_draw_text(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, rx, ry,
                              run->w + 16, run->font_px, run->bold, run->fg_rgb, seg, vp_top, vp_bottom);
            if (run->is_link) {
                fill_rect_alpha(fb, rx, ry + run->h - 4, run->w, rfocus ? 2 : 1,
                                rfocus ? 0xFBBF24u : run->fg_rgb, 210, vp_top, vp_bottom);
            }
        }

        int32_t vp_h = vp_bottom - vp_top;
        if (doc->content_height > vp_h + 20) {
            int32_t sb_x = right - 6;
            int32_t thumb_h = (vp_h * vp_h) / doc->content_height;
            if (thumb_h < 32) thumb_h = 32;
            int32_t max_s = doc->content_height - vp_h;
            int32_t thumb_y = vp_top + (int32_t)(((int64_t)scroll_y * (vp_h - thumb_h)) / (max_s > 0 ? max_s : 1));
            fill_rounded_rect_clipped(fb, sb_x, vp_top + 4, 5, vp_h - 8, 2, 0x1E293Bu, 140, vp_top, vp_bottom);
            fill_rounded_rect_clipped(fb, sb_x, thumb_y, 5, thumb_h, 2, 0x0048F7u, 220, vp_top, vp_bottom);
        }
    }

    /* 3. Faixa de erro categorizada */
    if (shell->last_error != CF_ERR_NONE && shell->last_error_message[0]) {
        int32_t ey = vp_bottom - 44;
        fill_rounded_rect(fb, left, ey, usable_w, 38, 8, 0x450A0Au);
        stroke_rect(fb, left, ey, usable_w, 38, 2, 0xEF4444u);
        cf_font_draw_single_line(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, left + 12, ey + 9,
                                 usable_w - 24, 15, true, 0xFECACAu, shell->last_error_message);
    }

    /* 4. Barra flutuante de Pesquisa na Pagina (Ctrl+F) */
    if (ui->find_open && !shell->settings.fullscreen) {
        int32_t fw = 360, fh = 42;
        int32_t fx = right - fw - 12;
        int32_t fy = vp_top + 8;
        fill_rounded_rect(fb, fx, fy, fw, fh, 10, dark ? 0x0F172Au : 0xFFFFFFu);
        stroke_rect(fb, fx, fy, fw, fh, 2, 0x0048F7u);
        char fbuf[160];
        snprintf(fbuf, sizeof(fbuf), "Buscar: %s  (%u/%u)",
                 ui->find_query[0] ? ui->find_query : "...",
                 (unsigned)(ui->find_match_total > 0 ? ui->find_match_cur + 1 : 0),
                 (unsigned)ui->find_match_total);
        cf_font_draw_single_line(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, fx + 12, fy + 11, fw - 24, 14,
                                 false, c_text_main, fbuf);
    }

    /* 4b. Video em tela cheia (se ativo) */
    int32_t fs_vid = cf_media_pool_fullscreen_index(ui->media);
    if (fs_vid >= 0) {
        const CfMediaPlayer *mp = cf_media_pool_get(ui->media, fs_vid);
        if (mp && mp->video_rgba) {
            fill_rect(fb, 0, 0, CF_FB_WIDTH, CF_FB_HEIGHT, 0x000000u);
            draw_media_widget(fb, font, mp, true, 0, 0, CF_FB_WIDTH, CF_FB_HEIGHT, 0, CF_FB_HEIGHT);
            draw_cursor(fb, (int32_t)shell->input.pointer_x, (int32_t)shell->input.pointer_y, shell->settings.mousekeys_enabled);
            return;
        }
    }

    /* 4c. Menu moderno em 2 colunas (16 opcoes + Sair em barra completa) */
    if (ui->menu_open && !shell->settings.fullscreen) {
        int32_t mw = 468, mh = 348;
        int32_t mx = right - mw - 4;
        int32_t my = vp_top + 6;
        fill_rounded_rect_clipped(fb, mx + 4, my + 5, mw, mh, 12, 0x000000u, 115, 0, CF_FB_HEIGHT);
        fill_rounded_rect(fb, mx, my, mw, mh, 12, dark ? 0x0F172Au : 0xFFFFFFu);
        stroke_rect(fb, mx, my, mw, mh, 2, 0x0048F7u);

        char items[16][48];
        snprintf(items[0], sizeof(items[0]), "Zoom: %d%%", (int)shell->settings.zoom_pct);
        snprintf(items[1], sizeof(items[1]), "Margem TV: %d%%", (int)shell->settings.overscan_pct);
        snprintf(items[2], sizeof(items[2]), "Versão: %s", shell->settings.default_ua == CF_UA_MOBILE ? "Celular" : "Computador");
        snprintf(items[3], sizeof(items[3]), "Tema: %s", dark ? "Escuro" : "Claro");
        snprintf(items[4], sizeof(items[4]), "Modo Leitura: %s", shell->settings.reader_mode ? "Ativo" : "Desligado");
        snprintf(items[5], sizeof(items[5]), "MouseKeys: %s", shell->settings.mousekeys_enabled ? "Ativo" : "Desligado");
        snprintf(items[6], sizeof(items[6]), "Histórico (Ctrl+H)");
        snprintf(items[7], sizeof(items[7]), "Downloads (Ctrl+J)");
        snprintf(items[8], sizeof(items[8]), "Nova Aba Privada");
        snprintf(items[9], sizeof(items[9]), "Buscar na Página (Ctrl+F)");
        snprintf(items[10], sizeof(items[10]), "Salvar Página Offline");
        snprintf(items[11], sizeof(items[11]), "Exportar / Imprimir");
        snprintf(items[12], sizeof(items[12]), "Restaurar Sessão");
        snprintf(items[13], sizeof(items[13]), "Tela Cheia (F11)");
        snprintf(items[14], sizeof(items[14]), "Apagar Dados Locais");
        snprintf(items[15], sizeof(items[15]), ui->diag_mode ? "Fechar Diagnóstico" : "Diagnóstico");

        for (int i = 0; i < 16; ++i) {
            int col = i % 2;
            int row = i / 2;
            int32_t ix = mx + 10 + col * 228;
            int32_t iy = my + 10 + row * 36;
            bool hl = (i == 4 && shell->settings.reader_mode) || (i == 5 && shell->settings.mousekeys_enabled);
            fill_rounded_rect(fb, ix, iy, 220, 30, 7, hl ? 0x0048F7u : (dark ? 0x1E293Bu : 0xF1F5F9u));
            cf_font_draw_single_line(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, ix + 10, iy + 6, 200, 13, hl,
                                     hl ? 0xFFFFFFu : c_text_main, items[i]);
        }
        /* Botao Sair com Seguranca */
        fill_rounded_rect(fb, mx + 10, my + 302, mw - 20, 34, 8, 0x7F1D1Du);
        cf_font_draw_single_line(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, mx + 148, my + 310, 200, 14, true,
                                 0xFEE2E2u, "Sair com Segurança");
    }

    /* 5. Rodape com status assincrono e MouseKeys */
    fill_rect(fb, 0, vp_bottom, CF_FB_WIDTH, CF_FB_HEIGHT - vp_bottom, c_footer_bg);
    char footer_txt[220];
    if (ui->loading && ui->load_stage[0]) {
        snprintf(footer_txt, sizeof(footer_txt), "Carregando (%d%%): %s  [Pressione B para cancelar]",
                 (int)ui->load_progress_pct, ui->load_stage);
    } else if (shell->settings.mousekeys_enabled) {
        snprintf(footer_txt, sizeof(footer_txt),
                 "[MouseKeys ATIVO] Num 8/2/4/6: mover | 5/0: clicar | +: duplo clique | Tab: foco | Alt+Shift+M: desligar");
    } else if (ui->status_toast[0]) {
        snprintf(footer_txt, sizeof(footer_txt), "%s", ui->status_toast);
    } else {
        snprintf(footer_txt, sizeof(footer_txt),
                 "A: Clicar | B: Voltar | Y / Ctrl+L: Endereço | Tab: Foco | Alt+Shift+M: MouseKeys | Ctrl+Alt+R: Leitura | START: Menu");
    }
    cf_font_draw_single_line(font, fb, CF_FB_WIDTH, CF_FB_HEIGHT, left, vp_bottom + 4,
                             usable_w, 13, false,
                             (ui->loading || shell->settings.mousekeys_enabled) ? 0x38BDF8u : c_text_muted,
                             footer_txt);

    draw_cursor(fb, (int32_t)shell->input.pointer_x, (int32_t)shell->input.pointer_y, shell->settings.mousekeys_enabled);
}

CfUiHitResult cf_ui_hit_test(const CfBrowserShell *shell, const CfUiRuntimeState *ui,
                             int32_t screen_x, int32_t screen_y)
{
    CfUiHitResult res;
    memset(&res, 0, sizeof(res));
    if (!shell || !ui) return res;

    int32_t m = overscan_margin(shell);
    int32_t left = m;
    int32_t right = CF_FB_WIDTH - m;
    int32_t top = m / 2;
    int32_t usable_w = right - left;
    int32_t chrome_h = shell->settings.fullscreen ? 0 : CF_CHROME_HEIGHT;
    int32_t vp_top = top + chrome_h;

    if (ui->menu_open && !shell->settings.fullscreen) {
        int32_t mw = 468, mh = 348;
        int32_t mx = right - mw - 4;
        int32_t my = vp_top + 6;
        if (screen_x >= mx && screen_x < mx + mw && screen_y >= my && screen_y < my + mh) {
            if (screen_y >= my + 300) { res.kind = CF_UI_HIT_MENU_EXIT; return res; }
            int row = (screen_y - (my + 10)) / 36;
            int col = (screen_x >= mx + 234) ? 1 : 0;
            int idx = row * 2 + col;
            const CfUiHitKind map[16] = {
                CF_UI_HIT_MENU_ZOOM, CF_UI_HIT_MENU_OVERSCAN,
                CF_UI_HIT_MENU_UA, CF_UI_HIT_MENU_THEME,
                CF_UI_HIT_MENU_READER, CF_UI_HIT_MENU_MOUSEKEYS,
                CF_UI_HIT_MENU_HISTORY, CF_UI_HIT_MENU_DOWNLOADS,
                CF_UI_HIT_MENU_PRIVATE_TAB, CF_UI_HIT_MENU_FIND,
                CF_UI_HIT_MENU_SAVE_OFFLINE, CF_UI_HIT_MENU_PRINT_FILE,
                CF_UI_HIT_MENU_RESTORE_SESSION, CF_UI_HIT_MENU_FULLSCREEN,
                CF_UI_HIT_MENU_CLEAR_DATA, CF_UI_HIT_MENU_DIAG
            };
            if (idx >= 0 && idx < 16) { res.kind = map[idx]; return res; }
        }
    }

    if (!shell->settings.fullscreen && screen_y < vp_top) {
        int32_t tab_y = top + 4;
        if (screen_y >= tab_y && screen_y < tab_y + 31) {
            int32_t tx = left + 38;
            for (size_t i = 0; i < shell->tabs.count && tx + 196 < right - 44; ++i) {
                if (screen_x >= tx && screen_x < tx + 190) {
                    res.kind = (screen_x >= tx + 162) ? CF_UI_HIT_TAB_CLOSE : CF_UI_HIT_TAB_ITEM;
                    res.index = (int32_t)i;
                    return res;
                }
                tx += 196;
            }
            if (screen_x >= tx && screen_x < tx + 32) { res.kind = CF_UI_HIT_NEW_TAB; return res; }
        }
        int32_t bar_y = top + 42;
        if (screen_y >= bar_y && screen_y < bar_y + 36) {
            int32_t bx = left;
            const CfUiHitKind nav[4] = { CF_UI_HIT_BACK, CF_UI_HIT_FORWARD, CF_UI_HIT_RELOAD, CF_UI_HIT_HOME };
            for (int i = 0; i < 4; ++i) {
                if (screen_x >= bx && screen_x < bx + 36) { res.kind = nav[i]; return res; }
                bx += 42;
            }
            int32_t addr_x = bx;
            int32_t addr_w = usable_w - (bx - left) - 86;
            if (addr_w < 260) addr_w = 260;
            if (screen_x >= addr_x && screen_x < addr_x + addr_w) {
                if (screen_x >= addr_x + addr_w - 38) { res.kind = CF_UI_HIT_BOOKMARK; return res; }
                if (screen_x >= addr_x + addr_w - 74) { res.kind = CF_UI_HIT_READER_BTN; return res; }
                res.kind = CF_UI_HIT_ADDRESS_BAR;
                return res;
            }
            int32_t dl_x = addr_x + addr_w + 8;
            if (screen_x >= dl_x && screen_x < dl_x + 36) { res.kind = CF_UI_HIT_DOWNLOADS_BTN; return res; }
            int32_t menu_x = dl_x + 42;
            if (screen_x >= menu_x && screen_x < menu_x + 36) { res.kind = CF_UI_HIT_MENU; return res; }
        }
        return res;
    }

    const CfTab *active = cf_tabs_active(&shell->tabs);
    res.kind = CF_UI_HIT_VIEWPORT;
    res.page_x = screen_x - left;
    res.page_y = (screen_y - vp_top) + (active ? active->scroll_y : 0);
    return res;
}
