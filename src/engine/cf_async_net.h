#ifndef CF_ASYNC_NET_H
#define CF_ASYNC_NET_H

#include "../core/cf_shell.h"
#include "cf_net.h"

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CF_ASYNC_NET_MAX_JOBS 8

typedef enum {
    CF_ANET_EMPTY = 0,
    CF_ANET_QUEUED = 1,
    CF_ANET_RUNNING = 2,
    CF_ANET_DONE = 3
} CfAsyncNetJobState;

typedef struct {
    int32_t id;
    CfAsyncNetJobState state;
    volatile bool aborted;

    char method[16];
    char url[CF_URL_MAX];
    char content_type[160];
    char extra_headers[512];
    char page_origin[128];
    char *post_body;
    size_t post_body_len;

    bool ok;
    int http_status;
    char resp_content_type[96];
    char error_msg[160];
    char *resp_body;
    size_t resp_body_len;
} CfAsyncNetJob;

typedef struct {
    CfBrowserShell *shell;
    char ca_bundle[256];
    CfAsyncNetJob jobs[CF_ASYNC_NET_MAX_JOBS];
    int32_t next_id;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    pthread_t worker;
    bool initialized;
    bool stop;
} CfAsyncNetQueue;

void cf_async_net_init(CfAsyncNetQueue *q, CfBrowserShell *shell, const char *ca_bundle_path);
void cf_async_net_destroy(CfAsyncNetQueue *q);

/* Enfileira requisicao HTTP/HTTPS verdadeiramente assincrona (para fetch() e XMLHttpRequest).
 * Retorna id > 0 imediatamente sem bloquear a thread principal/JS. */
int32_t cf_async_net_submit(CfAsyncNetQueue *q, const char *method, const char *url,
                            const char *post_body, size_t post_len,
                            const char *content_type, const char *extra_headers,
                            const char *page_origin);

void cf_async_net_abort(CfAsyncNetQueue *q, int32_t job_id);

/* Retira o proximo job concluido (nao-bloqueante). Chamador libera out_job->resp_body. */
bool cf_async_net_pop_done(CfAsyncNetQueue *q, CfAsyncNetJob *out_job);

size_t cf_async_net_pending_count(CfAsyncNetQueue *q);

#ifdef __cplusplus
}
#endif

#endif /* CF_ASYNC_NET_H */
