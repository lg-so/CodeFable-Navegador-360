#ifndef CF_READER_H
#define CF_READER_H

#include "cf_dom.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Extrai o artigo principal de doc (titulo, subtitulos, paragrafos, listas, citacoes e
 * imagens relevantes) e gera HTML limpo em Modo Leitura otimizado para estudo em TV 720p.
 * Retorna buffer alocado (liberar com free) ou NULL em erro. */
char *cf_reader_build_html(const CfDomDocument *doc, bool dark_theme);

/* Indica se o documento atual possui texto suficiente para se beneficiar do Modo Leitura. */
bool cf_reader_is_article_candidate(const CfDomDocument *doc);

#ifdef __cplusplus
}
#endif

#endif /* CF_READER_H */
