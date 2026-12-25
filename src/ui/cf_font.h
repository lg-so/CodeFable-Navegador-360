#ifndef CF_FONT_ENGINE_H
#define CF_FONT_ENGINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CF_FONT_CACHE_SLOTS 512
#define CF_FONT_CACHE_MAX_BYTES (1024u * 1024u) /* 1 MiB teto estrito de cache de glifos */

typedef struct {
    bool in_use;
    uint32_t codepoint;
    int16_t px_size;
    bool bold;
    int16_t w;
    int16_t h;
    int16_t xoff;
    int16_t yoff;
    int16_t advance;
    uint32_t last_used;
    uint8_t *alpha; /* bitmap 8-bit anti-aliased */
} CfGlyphEntry;

typedef struct CfFontEngine {
    bool ttf_loaded;
    bool ttf_bold_loaded;
    uint8_t *ttf_regular_data;
    size_t ttf_regular_size;
    uint8_t *ttf_bold_data;
    size_t ttf_bold_size;
    void *stb_regular; /* stbtt_fontinfo* */
    void *stb_bold;    /* stbtt_fontinfo* */

    CfGlyphEntry cache[CF_FONT_CACHE_SLOTS];
    size_t cache_bytes;
    uint32_t tick;
    char active_font_name[64];
} CfFontEngine;

/* Inicializa motor tipografico tentando carregar fontes TrueType (Regular + Bold).
 * Se nao encontrar TTF, cai automaticamente para a fonte bitmap Latin-1 sem falhar. */
void cf_font_init(CfFontEngine *fe, const char *regular_ttf_path, const char *bold_ttf_path);
void cf_font_destroy(CfFontEngine *fe);

/* Limpa cache de glifos sob pressao de memoria mantendo o arquivo TTF pronto. */
void cf_font_trim_cache(CfFontEngine *fe);

/* Mede largura em pixels de uma linha UTF-8 com fonte proporcional TrueType (ou fallback). */
int32_t cf_font_measure_width(CfFontEngine *fe, const char *utf8, int32_t px_size, bool bold);

/* Calcula numero de linhas e altura total de um texto com quebra por palavra. */
int32_t cf_font_measure_height(CfFontEngine *fe, const char *utf8, int32_t max_w,
                               int32_t px_size, bool bold, int32_t *out_lines);

/* Desenha texto UTF-8 proporcional com anti-aliasing e quebra de linha por palavras. */
void cf_font_draw_text(CfFontEngine *fe, uint32_t *fb, int32_t fb_w, int32_t fb_h,
                       int32_t x, int32_t y, int32_t max_w, int32_t px_size, bool bold,
                       uint32_t rgb, const char *utf8, int32_t clip_top, int32_t clip_bottom);

/* Desenha linha unica truncada com reticencias "..." se exceder max_w pixels. */
void cf_font_draw_single_line(CfFontEngine *fe, uint32_t *fb, int32_t fb_w, int32_t fb_h,
                              int32_t x, int32_t y, int32_t max_w, int32_t px_size, bool bold,
                              uint32_t rgb, const char *utf8);

#ifdef __cplusplus
}
#endif

#endif /* CF_FONT_H */
