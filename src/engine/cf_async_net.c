#include "cf_async_net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CF_TARGET_XBOX360_XSDK
#include "xsdk/thread.h"
#endif

static void *async_net_worker(void *arg)
{
    CfAsyncNetQueue *q = (CfAsyncNetQueue *)arg;
#ifdef CF_TARGET_XBOX360_XSDK
    /* Executa fetch/XHR assincrono no hardware thread 3 para nao competir com UI (0) nem Loader (2) */
    xsdk_thread_move(3);
#endif
    while (true) {
        pthread_mutex_lock(&q->lock);
        int pick = -1;
        while (!q->stop) {
            for (int i = 0; i < CF_ASYNC_NET_MAX_JOBS; ++i) {
                if (q->jobs[i].state == CF_ANET_QUEUED) { pick = i; break; }
            }
            if (pick >= 0) break;
            pthread_cond_wait(&q->cond, &q->lock);
        }
        if (q->stop && pick < 0) {
            pthread_mutex_unlock(&q->lock);
            break;
        }

        CfAsyncNetJob *j = &q->jobs[pick];
        j->state = CF_ANET_RUNNING;

        char method[16], url[CF_URL_MAX], ct[160], hdrs[512], origin[128];
        snprintf(method, sizeof(method), "%s", j->method);
        snprintf(url, sizeof(url), "%s", j->url);
        snprintf(ct, sizeof(ct), "%s", j->content_type);
        snprintf(hdrs, sizeof(hdrs), "%s", j->extra_headers);
        snprintf(origin, sizeof(origin), "%s", j->page_origin);
        char *pbody = j->post_body;
        size_t plen = j->post_body_len;
        volatile bool *abort_ptr = &j->aborted;
        pthread_mutex_unlock(&q->lock);

        CfHttpRequest req;
        memset(&req, 0, sizeof(req));
        req.method = method;
        req.url = url;
        req.post_body = pbody;
        req.post_body_len = plen;
        req.content_type = ct[0] ? ct : NULL;
        req.extra_headers = hdrs[0] ? hdrs : NULL;
        req.is_subresource = true;
        req.cancel_flag = abort_ptr;

        CfHttpResponse resp;
        bool fetched = cf_net_fetch_ex(q->shell, &req, q->ca_bundle[0] ? q->ca_bundle : NULL, &resp);

        pthread_mutex_lock(&q->lock);
        if (j->aborted || resp.cancelled) {
            j->ok = false;
            j->http_status = 0;
            snprintf(j->error_msg, sizeof(j->error_msg), "Requisicao abortada");
            cf_http_response_free(&resp);
        } else if (fetched) {
            if (q->shell && !cf_security_cors_allows(&q->shell->security, origin, resp.final_url, resp.acao_header)) {
                j->ok = false;
                j->http_status = 0;
                snprintf(j->error_msg, sizeof(j->error_msg), "Bloqueado por politica CORS (cross-origin)");
                cf_http_response_free(&resp);
            } else {
                j->ok = (resp.http_status >= 200 && resp.http_status < 300);
                j->http_status = resp.http_status;
                snprintf(j->resp_content_type, sizeof(j->resp_content_type), "%s", resp.content_type);
                j->resp_body = resp.body;
                j->resp_body_len = resp.body_len;
                resp.body = NULL; /* propriedade transferida */
                cf_http_response_free(&resp);
            }
        } else {
            j->ok = false;
            j->http_status = 0;
            snprintf(j->error_msg, sizeof(j->error_msg), "%s",
                     resp.error_detail[0] ? resp.error_detail : "falha de rede");
            cf_http_response_free(&resp);
        }
        free(j->post_body);
        j->post_body = NULL;
        j->post_body_len = 0;
        j->state = CF_ANET_DONE;
        pthread_mutex_unlock(&q->lock);
    }
    return NULL;
}

void cf_async_net_init(CfAsyncNetQueue *q, CfBrowserShell *shell, const char *ca_bundle_path)
{
    if (!q) return;
    memset(q, 0, sizeof(*q));
    q->shell = shell;
    if (ca_bundle_path) snprintf(q->ca_bundle, sizeof(q->ca_bundle), "%s", ca_bundle_path);
    pthread_mutex_init(&q->lock, NULL);
    pthread_cond_init(&q->cond, NULL);

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 192u * 1024u);
    if (pthread_create(&q->worker, &attr, async_net_worker, q) == 0) {
        q->initialized = true;
    }
    pthread_attr_destroy(&attr);
}

void cf_async_net_destroy(CfAsyncNetQueue *q)
{
    if (!q || !q->initialized) return;
    pthread_mutex_lock(&q->lock);
    q->stop = true;
    for (int i = 0; i < CF_ASYNC_NET_MAX_JOBS; ++i) {
        q->jobs[i].aborted = true;
    }
    pthread_cond_broadcast(&q->cond);
    pthread_mutex_unlock(&q->lock);

    pthread_join(q->worker, NULL);

    for (int i = 0; i < CF_ASYNC_NET_MAX_JOBS; ++i) {
        free(q->jobs[i].post_body);
        free(q->jobs[i].resp_body);
    }
    pthread_cond_destroy(&q->cond);
    pthread_mutex_destroy(&q->lock);
    memset(q, 0, sizeof(*q));
}

int32_t cf_async_net_submit(CfAsyncNetQueue *q, const char *method, const char *url,
                            const char *post_body, size_t post_len,
                            const char *content_type, const char *extra_headers,
                            const char *page_origin)
{
    if (!q || !q->initialized || !url || !url[0]) return -1;
    pthread_mutex_lock(&q->lock);
    int slot = -1;
    for (int i = 0; i < CF_ASYNC_NET_MAX_JOBS; ++i) {
        if (q->jobs[i].state == CF_ANET_EMPTY) { slot = i; break; }
    }
    if (slot < 0) {
        pthread_mutex_unlock(&q->lock);
        return -1;
    }
    CfAsyncNetJob *j = &q->jobs[slot];
    memset(j, 0, sizeof(*j));
    j->id = ++q->next_id;
    j->state = CF_ANET_QUEUED;
    snprintf(j->method, sizeof(j->method), "%s", (method && method[0]) ? method : "GET");
    snprintf(j->url, sizeof(j->url), "%s", url);
    if (content_type) snprintf(j->content_type, sizeof(j->content_type), "%s", content_type);
    if (extra_headers) snprintf(j->extra_headers, sizeof(j->extra_headers), "%s", extra_headers);
    if (page_origin) snprintf(j->page_origin, sizeof(j->page_origin), "%s", page_origin);
    if (post_body && post_len > 0) {
        j->post_body = (char *)malloc(post_len + 1);
        if (j->post_body) {
            memcpy(j->post_body, post_body, post_len);
            j->post_body[post_len] = '\0';
            j->post_body_len = post_len;
        }
    }
    int32_t id = j->id;
    pthread_cond_signal(&q->cond);
    pthread_mutex_unlock(&q->lock);
    return id;
}

void cf_async_net_abort(CfAsyncNetQueue *q, int32_t job_id)
{
    if (!q || !q->initialized || job_id <= 0) return;
    pthread_mutex_lock(&q->lock);
    for (int i = 0; i < CF_ASYNC_NET_MAX_JOBS; ++i) {
        if (q->jobs[i].id == job_id && q->jobs[i].state != CF_ANET_EMPTY) {
            q->jobs[i].aborted = true;
            break;
        }
    }
    pthread_mutex_unlock(&q->lock);
}

bool cf_async_net_pop_done(CfAsyncNetQueue *q, CfAsyncNetJob *out_job)
{
    if (!q || !q->initialized || !out_job) return false;
    pthread_mutex_lock(&q->lock);
    for (int i = 0; i < CF_ASYNC_NET_MAX_JOBS; ++i) {
        if (q->jobs[i].state == CF_ANET_DONE) {
            *out_job = q->jobs[i];
            memset(&q->jobs[i], 0, sizeof(CfAsyncNetJob));
            pthread_mutex_unlock(&q->lock);
            return true;
        }
    }
    pthread_mutex_unlock(&q->lock);
    return false;
}

size_t cf_async_net_pending_count(CfAsyncNetQueue *q)
{
    if (!q || !q->initialized) return 0;
    size_t n = 0;
    pthread_mutex_lock(&q->lock);
    for (int i = 0; i < CF_ASYNC_NET_MAX_JOBS; ++i) {
        if (q->jobs[i].state == CF_ANET_QUEUED || q->jobs[i].state == CF_ANET_RUNNING) n++;
    }
    pthread_mutex_unlock(&q->lock);
    return n;
}
