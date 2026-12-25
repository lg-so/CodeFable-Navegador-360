#include "cf_image.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CF_ENABLE_STB_IMAGE
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_GIF
#define STBI_ONLY_BMP
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#endif

#ifdef CF_ENABLE_LIBWEBP
#include "webp/decode.h"
#endif

#ifdef CF_ENABLE_NANOSVG
#define NANOSVG_IMPLEMENTATION
#include "nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvgrast.h"
#endif

void cf_image_pool_init(CfImagePool *pool)
{
    if (!pool) return;
    memset(pool, 0, sizeof(*pool));
}

void cf_image_pool_clear(CfImagePool *pool)
{
    if (!pool) return;
    for (size_t i = 0; i < CF_IMG_MAX_COUNT; ++i) {
        for (uint16_t f = 0; f < pool->items[i].frame_count && f < CF_IMG_MAX_FRAMES; ++f) {
            free(pool->items[i].frames[f]);
        }
        memset(&pool->items[i], 0, sizeof(CfDecodedImage));
    }
    pool->count = 0;
    pool->total_bytes = 0;
}

static bool looks_like_svg(const uint8_t *data, size_t len)
{
    if (!data || len < 16) return false;
    size_t scan = len < 256 ? len : 256;
    char head[257];
    memcpy(head, data, scan);
    head[scan] = '\0';
    for (size_t i = 0; i < scan; ++i) head[i] = (char)tolower((unsigned char)head[i]);
    return strstr(head, "<svg") != NULL;
}

CfImageFormat cf_image_sniff_format(const uint8_t *data, size_t len)
{
    if (!data || len < 12) return CF_IMG_FMT_UNKNOWN;
    if (data[0] == 0x89u && data[1] == 'P' && data[2] == 'N' && data[3] == 'G') return CF_IMG_FMT_PNG;
    if (data[0] == 0xFFu && data[1] == 0xD8u && data[2] == 0xFFu) return CF_IMG_FMT_JPEG;
    if (data[0] == 'G' && data[1] == 'I' && data[2] == 'F' && data[3] == '8') return CF_IMG_FMT_GIF;
    if (memcmp(data, "RIFF", 4) == 0 && memcmp(data + 8, "WEBP", 4) == 0) return CF_IMG_FMT_WEBP;
    if (data[0] == 'B' && data[1] == 'M') return CF_IMG_FMT_BMP;
    if (looks_like_svg(data, len)) return CF_IMG_FMT_SVG;
    return CF_IMG_FMT_UNKNOWN;
}

static uint8_t *downscale_rgba_limit(const uint8_t *src, int src_w, int src_h,
                                     int max_w, int max_h, int *out_w, int *out_h)
{
    int dst_w = src_w;
    int dst_h = src_h;
    if (dst_w > max_w) {
        dst_h = (int)(((int64_t)dst_h * max_w) / dst_w);
        dst_w = max_w;
    }
    if (dst_h > max_h) {
        dst_w = (int)(((int64_t)dst_w * max_h) / dst_h);
        dst_h = max_h;
    }
    if (dst_w < 1) dst_w = 1;
    if (dst_h < 1) dst_h = 1;

    size_t nbytes = (size_t)dst_w * (size_t)dst_h * 4u;
    uint8_t *dst = (uint8_t *)malloc(nbytes);
    if (!dst) return NULL;

    if (dst_w == src_w && dst_h == src_h) {
        memcpy(dst, src, nbytes);
    } else {
        for (int y = 0; y < dst_h; ++y) {
            int sy = (int)(((int64_t)y * src_h) / dst_h);
            for (int x = 0; x < dst_w; ++x) {
                int sx = (int)(((int64_t)x * src_w) / dst_w);
                const uint8_t *sp = src + ((size_t)sy * (size_t)src_w + (size_t)sx) * 4u;
                uint8_t *dp = dst + ((size_t)y * (size_t)dst_w + (size_t)x) * 4u;
                dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = sp[3];
            }
        }
    }
    *out_w = dst_w;
    *out_h = dst_h;
    return dst;
}

static int32_t find_free_slot(const CfImagePool *pool)
{
    for (size_t i = 0; i < CF_IMG_MAX_COUNT; ++i) {
        if (!pool->items[i].in_use) return (int32_t)i;
    }
    return -1;
}

int32_t cf_image_pool_decode_svg(CfImagePool *pool, const char *key, const char *svg_xml,
                                 int32_t target_w, int32_t target_h)
{
    if (!pool || !svg_xml || !svg_xml[0]) return -1;
    if (key && key[0]) {
        for (size_t i = 0; i < CF_IMG_MAX_COUNT; ++i) {
            if (pool->items[i].in_use && strcmp(pool->items[i].url, key) == 0) return (int32_t)i;
        }
    }
    int32_t slot = find_free_slot(pool);
    if (slot < 0) return -1;

#ifdef CF_ENABLE_NANOSVG
    char *copy = strdup(svg_xml);
    if (!copy) return -1;
    NSVGimage *svg = nsvgParse(copy, "px", 96.0f);
    free(copy);
    if (!svg) return -1;

    float sw = svg->width > 1.0f ? svg->width : (target_w > 0 ? (float)target_w : 128.0f);
    float sh = svg->height > 1.0f ? svg->height : (target_h > 0 ? (float)target_h : 128.0f);
    int w = target_w > 0 ? target_w : (int)ceilf(sw);
    int h = target_h > 0 ? target_h : (int)ceilf(sh);
    if (w > CF_IMG_MAX_W) { h = (int)(((int64_t)h * CF_IMG_MAX_W) / w); w = CF_IMG_MAX_W; }
    if (h > CF_IMG_MAX_H) { w = (int)(((int64_t)w * CF_IMG_MAX_H) / h); h = CF_IMG_MAX_H; }
    if (w < 8) w = 8;
    if (h < 8) h = 8;

    size_t nbytes = (size_t)w * (size_t)h * 4u;
    if (pool->total_bytes + nbytes > CF_IMG_POOL_MAX_BYTES) {
        nsvgDelete(svg);
        return -1;
    }

    uint8_t *rgba = (uint8_t *)calloc(1, nbytes);
    NSVGrasterizer *rast = nsvgCreateRasterizer();
    if (!rgba || !rast) {
        free(rgba);
        if (rast) nsvgDeleteRasterizer(rast);
        nsvgDelete(svg);
        return -1;
    }
    float sx = (float)w / sw;
    float sy = (float)h / sh;
    float scale = sx < sy ? sx : sy;
    nsvgRasterize(rast, svg, 0.0f, 0.0f, scale, rgba, w, h, w * 4);
    nsvgDeleteRasterizer(rast);
    nsvgDelete(svg);

    CfDecodedImage *img = &pool->items[slot];
    memset(img, 0, sizeof(*img));
    img->in_use = true;
    snprintf(img->url, sizeof(img->url), "%s", key ? key : "inline:svg");
    img->format = CF_IMG_FMT_SVG;
    img->width = w;
    img->height = h;
    img->frames[0] = rgba;
    img->rgba = rgba;
    img->frame_count = 1;
    img->byte_size = nbytes;
    pool->count++;
    pool->total_bytes += nbytes;
    return slot;
#else
    (void)target_w; (void)target_h;
    return -1;
#endif
}

int32_t cf_image_pool_decode(CfImagePool *pool, const char *url, const uint8_t *data, size_t len)
{
    if (!pool || !data || len < 12) return -1;

    if (url && url[0]) {
        for (size_t i = 0; i < CF_IMG_MAX_COUNT; ++i) {
            if (pool->items[i].in_use && strcmp(pool->items[i].url, url) == 0) {
                return (int32_t)i;
            }
        }
    }
    if (pool->count >= CF_IMG_MAX_COUNT) return -1;

    CfImageFormat fmt = cf_image_sniff_format(data, len);
    if (fmt == CF_IMG_FMT_UNKNOWN) return -1;

    if (fmt == CF_IMG_FMT_SVG) {
        char *xml = (char *)malloc(len + 1);
        if (!xml) return -1;
        memcpy(xml, data, len);
        xml[len] = '\0';
        int32_t idx = cf_image_pool_decode_svg(pool, url, xml, 0, 0);
        free(xml);
        return idx;
    }

    int32_t slot = find_free_slot(pool);
    if (slot < 0) return -1;

    /* GIF animado via stbi_load_gif_from_memory */
#ifdef CF_ENABLE_STB_IMAGE
    if (fmt == CF_IMG_FMT_GIF) {
        int *delays = NULL;
        int w = 0, h = 0, z = 0, comp = 0;
        stbi_uc *gif_raw = stbi_load_gif_from_memory(data, (int)len, &delays, &w, &h, &z, &comp, 4);
        if (gif_raw && w > 0 && h > 0 && z > 1) {
            int max_frames = z > CF_IMG_MAX_FRAMES ? CF_IMG_MAX_FRAMES : z;
            CfDecodedImage *img = &pool->items[slot];
            memset(img, 0, sizeof(*img));
            size_t frame_stride = (size_t)w * (size_t)h * 4u;
            int dw = 0, dh = 0;
            size_t added_bytes = 0;
            int stored = 0;

            for (int f = 0; f < max_frames; ++f) {
                const uint8_t *src_f = gif_raw + (size_t)f * frame_stride;
                uint8_t *scaled = downscale_rgba_limit(src_f, w, h, CF_IMG_ANIM_MAX_W, CF_IMG_ANIM_MAX_H, &dw, &dh);
                if (!scaled) break;
                size_t fb = (size_t)dw * (size_t)dh * 4u;
                if (pool->total_bytes + added_bytes + fb > CF_IMG_POOL_MAX_BYTES) {
                    free(scaled);
                    break;
                }
                img->frames[stored] = scaled;
                int dms = (delays && delays[f] > 0) ? delays[f] : 100;
                if (dms < 40) dms = 40;
                if (dms > 5000) dms = 5000;
                img->delays_ms[stored] = (uint16_t)dms;
                added_bytes += fb;
                stored++;
            }
            stbi_image_free(gif_raw);
            free(delays);

            if (stored > 0) {
                img->in_use = true;
                snprintf(img->url, sizeof(img->url), "%s", url ? url : "");
                img->format = CF_IMG_FMT_GIF;
                img->width = dw;
                img->height = dh;
                img->frame_count = (uint16_t)stored;
                img->current_frame = 0;
                img->rgba = img->frames[0];
                img->byte_size = added_bytes;
                pool->count++;
                pool->total_bytes += added_bytes;
                return slot;
            }
            return -1;
        }
        if (gif_raw) stbi_image_free(gif_raw);
        free(delays);
        /* Se z == 1 ou falhou multi-frame, segue para decodificacao estatica padrao */
    }
#endif

    uint8_t *raw_rgba = NULL;
    bool free_with_webp = false;
    bool free_with_stbi = false;
    int w = 0, h = 0;

    if (fmt == CF_IMG_FMT_WEBP) {
#ifdef CF_ENABLE_LIBWEBP
        raw_rgba = WebPDecodeRGBA(data, len, &w, &h);
        free_with_webp = (raw_rgba != NULL);
#else
        return -1;
#endif
    } else {
#ifdef CF_ENABLE_STB_IMAGE
        int comp = 0;
        raw_rgba = stbi_load_from_memory(data, (int)len, &w, &h, &comp, 4);
        free_with_stbi = (raw_rgba != NULL);
#else
        return -1;
#endif
    }

    if (!raw_rgba || w <= 0 || h <= 0) return -1;

    int dw = 0, dh = 0;
    uint8_t *final_rgba = downscale_rgba_limit(raw_rgba, w, h, CF_IMG_MAX_W, CF_IMG_MAX_H, &dw, &dh);

#ifdef CF_ENABLE_LIBWEBP
    if (free_with_webp) WebPFree(raw_rgba);
#endif
#ifdef CF_ENABLE_STB_IMAGE
    if (free_with_stbi) stbi_image_free(raw_rgba);
#endif

    if (!final_rgba) return -1;

    size_t final_bytes = (size_t)dw * (size_t)dh * 4u;
    if (pool->total_bytes + final_bytes > CF_IMG_POOL_MAX_BYTES) {
        free(final_rgba);
        return -1;
    }

    CfDecodedImage *img = &pool->items[slot];
    memset(img, 0, sizeof(*img));
    img->in_use = true;
    snprintf(img->url, sizeof(img->url), "%s", url ? url : "");
    img->format = fmt;
    img->width = dw;
    img->height = dh;
    img->frames[0] = final_rgba;
    img->rgba = final_rgba;
    img->frame_count = 1;
    img->byte_size = final_bytes;
    pool->count++;
    pool->total_bytes += final_bytes;
    return slot;
}

bool cf_image_pool_tick(CfImagePool *pool, uint64_t now_ms)
{
    if (!pool) return false;
    bool changed = false;
    for (size_t i = 0; i < CF_IMG_MAX_COUNT; ++i) {
        CfDecodedImage *img = &pool->items[i];
        if (!img->in_use || img->frame_count <= 1) continue;
        if (img->next_frame_ms == 0) {
            img->next_frame_ms = now_ms + img->delays_ms[img->current_frame];
            continue;
        }
        if (now_ms >= img->next_frame_ms) {
            img->current_frame = (uint16_t)((img->current_frame + 1u) % img->frame_count);
            img->rgba = img->frames[img->current_frame];
            img->next_frame_ms = now_ms + img->delays_ms[img->current_frame];
            changed = true;
        }
    }
    return changed;
}

const CfDecodedImage *cf_image_pool_get(const CfImagePool *pool, int32_t index)
{
    if (!pool || index < 0 || (size_t)index >= CF_IMG_MAX_COUNT) return NULL;
    if (!pool->items[index].in_use) return NULL;
    return &pool->items[index];
}
