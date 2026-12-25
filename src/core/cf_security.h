#ifndef CF_SECURITY_H
#define CF_SECURITY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CF_RES_SCRIPT = 0,
    CF_RES_STYLE = 1,
    CF_RES_IMAGE = 2,
    CF_RES_CONNECT = 3, /* fetch / XHR / WebSocket */
    CF_RES_MEDIA = 4
} CfResourceKind;

typedef struct {
    bool has_csp;
    char default_src[256];
    char script_src[256];
    char style_src[256];
    char img_src[256];
    char connect_src[256];
    uint32_t blocked_csp_count;
    uint32_t blocked_mixed_count;
    uint32_t blocked_cors_count;
} CfSecurityPolicy;

void cf_security_init(CfSecurityPolicy *pol);

/* Analisa cabecalho HTTP Content-Security-Policy para o documento atual. */
void cf_security_parse_csp(CfSecurityPolicy *pol, const char *csp_header);

/* Verifica se duas URLs pertencem exatamente a mesma origem (esquema + host + porta). */
bool cf_security_same_origin(const char *url_a, const char *url_b);

/* Bloqueia conteudo misto ativo (script/XHR/WS http:// ou ws:// dentro de pagina https://). */
bool cf_security_is_blocked_mixed_content(CfSecurityPolicy *pol, const char *page_url,
                                          const char *target_url, CfResourceKind kind);

/* Avalia politica CSP (default-src, script-src, style-src, img-src, connect-src). */
bool cf_security_csp_allows(CfSecurityPolicy *pol, const char *page_url,
                            const char *target_url, CfResourceKind kind, bool is_inline);

/* Verifica se resposta cross-origin autoriza leitura via CORS (Access-Control-Allow-Origin). */
bool cf_security_cors_allows(CfSecurityPolicy *pol, const char *page_origin,
                             const char *target_url, const char *acao_header);

#ifdef __cplusplus
}
#endif

#endif /* CF_SECURITY_H */
