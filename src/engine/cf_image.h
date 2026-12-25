#ifndef CF_IMAGE_H
#define CF_IMAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CF_IMG_MAX_COUNT 24
#define CF_IMG_MAX_W 600
#define CF_IMG_MAX_H 420
#define CF_IMG_ANIM_MAX_W 420
#define CF_IMG_ANIM_MAX_H 280
#define CF_IMG_MAX_FRAMES 16
#define CF_IMG_POOL_MAX_BYTES (8u * 1024u * 1024u)

typedef enum {
    CF_IMG_FMT_UNKNOWN = 0,
    CF_IMG_FMT_PNG = 1,
    CF_IMG_FMT_JPEG = 2,
    CF_IMG_FMT_GIF = 3,
    CF_IMG_FMT_WEBP = 4,
    CF_IMG_FMT_BMP = 5,
    CF_IMG_FMT_SVG = 6
} CfImageFormat;

typedef struct {
    bool in_use;
    char url[512];
    CfImageFormat format;
    int32_t width;
    int32_t height;
    /* Quadro atual em RGBA8888 (aponta para frames[current_frame]). */
    uint8_t *rgba;
    /* Suporte a GIF animado (1..CF_IMG_MAX_FRAMES quadros). */
    uint8_t *frames[CF_IMG_MAX_FRAMES];
    uint16_t delays_ms[CF_IMG_MAX_FRAMES];
    uint16_t frame_count;
    uint16_t current_frame;
    uint64_t next_frame_ms;
    size_t byte_size;
} CfDecodedImage;

typedef struct {
    CfDecodedImage items[CF_IMG_MAX_COUNT];
    size_t count;
    size_t total_bytes;
} CfImagePool;

void cf_image_pool_init(CfImagePool *pool);
void cf_image_pool_clear(CfImagePool *pool);

/* Detecta formato pelo cabecalho (PNG, JPEG, GIF, WebP, BMP, SVG). */
CfImageFormat cf_image_sniff_format(const uint8_t *data, size_t len);

/* Decodifica PNG, JPEG, GIF (estatico e animado), BMP (stb_image), WebP (libwebp)
 * e SVG (nanosvg + nanosvgrast), respeitando downscale e teto CF_IMG_POOL_MAX_BYTES. */
int32_t cf_image_pool_decode(CfImagePool *pool, const char *url, const uint8_t *data, size_t len);

/* Rasteriza SVG inline (<svg>...</svg>) diretamente para o pool com dimensao alvo opcional. */
int32_t cf_image_pool_decode_svg(CfImagePool *pool, const char *key, const char *svg_xml,
                                 int32_t target_w, int32_t target_h);

/* Avanca quadros de GIFs animados no pool. Retorna true se algum quadro mudou. */
bool cf_image_pool_tick(CfImagePool *pool, uint64_t now_ms);

const CfDecodedImage *cf_image_pool_get(const CfImagePool *pool, int32_t index);

#ifdef __cplusplus
}
#endif

#endif /* CF_IMAGE_H */
