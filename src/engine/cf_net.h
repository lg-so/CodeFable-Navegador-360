#ifndef CF_NET_H
#define CF_NET_H

#include "../core/cf_cache.h"
#include "../core/cf_shell.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *method;         /* NULL ou "GET", "POST", "PUT", "DELETE" */
    const char *url;
    const char *post_body;
    size_t post_body_len;
    const char *content_type;   /* ex: "application/x-www-form-urlencoded" */
    const char *extra_headers;  /* linhas "Header: valor\n" opcionais */
    bool is_subresource;        /* true para CSS/JS/imagens/midia (nao gera download) */
    const volatile bool *cancel_flag; /* se virar true, aborta transferencia em curso */
} CfHttpRequest;

typedef struct {
    int http_status;
    CfErrorCategory error_cat;
    char error_detail[160];
    char final_url[CF_URL_MAX];
    char content_type[96];
    char csp_header[512];
    char acao_header[256];
    char *body;
    size_t body_len;
    bool from_cache;
    bool saved_as_download;
    bool cancelled;
    char download_path[CF_DL_PATH_MAX];
} CfHttpResponse;

bool cf_net_global_init(void);
void cf_net_global_cleanup(void);

void cf_http_response_free(CfHttpResponse *resp);

/* Requisicao completa (GET/POST/PUT/DELETE, cookies, cache HTTP seguro, CSP/CORS,
 * deteccao de downloads, cancelamento assincrono e TLS estrito). */
bool cf_net_fetch_ex(CfBrowserShell *shell, const CfHttpRequest *req, const char *ca_bundle_path,
                     CfHttpResponse *out_resp);

bool cf_net_fetch(CfBrowserShell *shell, const char *url, const char *ca_bundle_path,
                  CfHttpResponse *out_resp);

#ifdef __cplusplus
}
#endif

#endif /* CF_NET_H */
