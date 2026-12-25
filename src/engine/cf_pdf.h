#ifndef CF_PDF_H
#define CF_PDF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Detecta se o buffer ou MIME corresponde a um documento PDF (%PDF-). */
bool cf_pdf_is_document(const char *content_type, const char *url,
                        const uint8_t *data, size_t len);

/*
 * Converte um documento PDF (texto direto ou streams /FlateDecode) em HTML
 * limpo de leitura paginada para visualizacao nativa no CodeFable Navegador 360.
 * Retorna buffer alocado via malloc() que deve ser liberado com free().
 */
char *cf_pdf_render_to_html(const uint8_t *data, size_t len, const char *url,
                            bool dark_theme, size_t *out_page_count);

#ifdef __cplusplus
}
#endif

#endif /* CF_PDF_H */
