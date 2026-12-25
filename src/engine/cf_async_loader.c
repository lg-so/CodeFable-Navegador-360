#include "cf_async_loader.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CF_TARGET_XBOX360_XSDK
#include "xsdk/thread.h"
#endif

static void set_progress(CfAsyncLoader *ld, int32_t pct, const char *label)
{
    if (!ld) return;
    if (ld->lock_init) pthread_mutex_lock(&ld->lock);
    ld->status.progress_pct = pct;
    if (label) snprintf(ld->status.stage_label, sizeof(ld->status.stage_label), "%s", label);
    if (ld->lock_init) pthread_mutex_unlock(&ld->lock);
}

static void join_if_running(CfAsyncLoader *ld)
{
    if (!ld) return;
    if (ld->thread_spawned) {
        ld->cancel_requested = true;
        pthread_join(ld->thread, NULL);
        ld->thread_spawned = false;
    }
    if (ld->staged_doc) {
        cf_dom_destroy(ld->staged_doc);
        free(ld->staged_doc);
        ld->staged_doc = NULL;
    }
    if (ld->staged_media) {
        cf_media_pool_destroy(ld->staged_media);
        free(ld->staged_media);
        ld->staged_media = NULL;
    }
    free(ld->req_post_body);
    ld->req_post_body = NULL;
    ld->req_post_len = 0;
}

static void *loader_worker(void *arg)
{
    CfAsyncLoader *ld = (CfAsyncLoader *)arg;
#ifdef CF_TARGET_XBOX360_XSDK
    /* Executa carregamento de rede no hardware thread 2 para manter UI/GPU livre no thread 0 */
    xsdk_thread_move(2);
#endif
    set_progress(ld, 12, "Conectando ao servidor...");

    CfHttpRequest req;
    memset(&req, 0, sizeof(req));
    req.method = ld->req_method;
    req.url = ld->req_url;
    req.post_body = ld->req_post_body;
    req.post_body_len = ld->req_post_len;
    req.content_type = ld->req_ct[0] ? ld->req_ct : NULL;
    req.is_subresource = false;
    req.cancel_flag = &ld->cancel_requested;

    CfHttpResponse resp;
    if (!cf_net_fetch_ex(ld->shell, &req, ld->ca_bundle[0] ? ld->ca_bundle : NULL, &resp)) {
        if (ld->lock_init) pthread_mutex_lock(&ld->lock);
        if (resp.cancelled || ld->cancel_requested) {
            ld->status.state = CF_LOAD_CANCELLED;
            snprintf(ld->status.stage_label, sizeof(ld->status.stage_label), "Carregamento cancelado.");
        } else {
            ld->status.state = CF_LOAD_FAILED;
            ld->status.error_cat = resp.error_cat;
            snprintf(ld->status.error_detail, sizeof(ld->status.error_detail), "%s", resp.error_detail);
        }
        ld->status.progress_pct = 0;
        if (ld->lock_init) pthread_mutex_unlock(&ld->lock);
        cf_http_response_free(&resp);
        return NULL;
    }

    if (resp.saved_as_download) {
        if (ld->lock_init) pthread_mutex_lock(&ld->lock);
        ld->status.saved_as_download = true;
        snprintf(ld->status.download_path, sizeof(ld->status.download_path), "%s", resp.download_path);
        snprintf(ld->status.final_url, sizeof(ld->status.final_url), "%s", resp.final_url);
        ld->status.progress_pct = 100;
        ld->status.state = CF_LOAD_DONE;
        if (ld->lock_init) pthread_mutex_unlock(&ld->lock);
        cf_http_response_free(&resp);
        return NULL;
    }

    set_progress(ld, 35, "Analisando HTML5 e estilos...");
    CfDomDocument *doc = (CfDomDocument *)calloc(1, sizeof(CfDomDocument));
    CfMediaPool *media = (CfMediaPool *)calloc(1, sizeof(CfMediaPool));
    if (!doc || !media) {
        free(doc);
        free(media);
        cf_http_response_free(&resp);
        if (ld->lock_init) pthread_mutex_lock(&ld->lock);
        ld->status.state = CF_LOAD_FAILED;
        ld->status.error_cat = CF_ERR_OUT_OF_MEMORY;
        snprintf(ld->status.error_detail, sizeof(ld->status.error_detail), "sem memoria para documento assincrono");
        if (ld->lock_init) pthread_mutex_unlock(&ld->lock);
        return NULL;
    }
    cf_dom_init(doc);
    cf_media_pool_init(media);
    doc->dark_mode = ld->dark_mode;
    doc->last_viewport_w = ld->viewport_w;
    cf_dom_set_text_measurer(doc, ld->text_w_fn, ld->text_h_fn, ld->text_user);

    /* Politica de seguranca da pagina (CSP + conteudo misto) */
    CfSecurityPolicy page_sec;
    cf_security_init(&page_sec);
    if (resp.csp_header[0]) cf_security_parse_csp(&page_sec, resp.csp_header);

    cf_dom_parse_html(doc, resp.final_url, resp.body ? resp.body : "");
    char final_url_copy[CF_URL_MAX];
    char csp_copy[512];
    bool from_cache = resp.from_cache;
    snprintf(final_url_copy, sizeof(final_url_copy), "%s", resp.final_url);
    snprintf(csp_copy, sizeof(csp_copy), "%s", resp.csp_header);
    cf_http_response_free(&resp);

    /* 1. CSS externo */
    if (!ld->cancel_requested && doc->external_css_count > 0) {
        set_progress(ld, 52, "Carregando folhas CSS externas...");
        for (size_t i = 0; i < doc->external_css_count && !ld->cancel_requested; ++i) {
            const char *u = doc->external_css_urls[i];
            if (cf_security_is_blocked_mixed_content(&page_sec, final_url_copy, u, CF_RES_STYLE)) continue;
            if (!cf_security_csp_allows(&page_sec, final_url_copy, u, CF_RES_STYLE, false)) continue;
            CfHttpRequest sr = { .method = "GET", .url = u, .is_subresource = true, .cancel_flag = &ld->cancel_requested };
            CfHttpResponse sresp;
            if (cf_net_fetch_ex(ld->shell, &sr, ld->ca_bundle[0] ? ld->ca_bundle : NULL, &sresp)) {
                if (sresp.http_status == 200 && sresp.body && sresp.body_len > 0 && sresp.body_len <= 512u * 1024u) {
                    cf_dom_apply_external_css(doc, sresp.body);
                }
                cf_http_response_free(&sresp);
            }
        }
    }

    /* 2. Imagens PNG, JPEG, GIF animado, WebP e SVG externo */
    if (!ld->cancel_requested) {
        set_progress(ld, 68, "Decodificando imagens, SVG e GIFs...");
        size_t fetched = 0;
        for (size_t i = 0; i < doc->node_count && fetched < CF_IMG_MAX_COUNT && !ld->cancel_requested; ++i) {
            CfDomNode *n = &doc->nodes[i];
            if (strcmp(n->tag, "img") != 0 || !n->src[0]) continue;
            char img_url[CF_URL_MAX];
            cf_dom_resolve_url(doc->base_url, n->src, img_url, sizeof(img_url));
            if (!cf_security_csp_allows(&page_sec, final_url_copy, img_url, CF_RES_IMAGE, false)) continue;
            CfHttpRequest sr = { .method = "GET", .url = img_url, .is_subresource = true, .cancel_flag = &ld->cancel_requested };
            CfHttpResponse sresp;
            if (cf_net_fetch_ex(ld->shell, &sr, ld->ca_bundle[0] ? ld->ca_bundle : NULL, &sresp)) {
                if (sresp.http_status == 200 && sresp.body && sresp.body_len > 0) {
                    n->image_index = cf_image_pool_decode(&doc->images, img_url,
                                                          (const uint8_t *)sresp.body, sresp.body_len);
                }
                cf_http_response_free(&sresp);
            }
            fetched++;
        }
    }

    /* 3. Midia experimental HTML5 (<audio> / <video>) ate CF_MEDIA_MAX_PLAYERS */
    if (!ld->cancel_requested) {
        set_progress(ld, 80, "Preparando midia HTML5...");
        for (size_t i = 0; i < doc->node_count && media->count < CF_MEDIA_MAX_PLAYERS && !ld->cancel_requested; ++i) {
            CfDomNode *n = &doc->nodes[i];
            bool is_vid = (strcmp(n->tag, "video") == 0);
            bool is_aud = (strcmp(n->tag, "audio") == 0);
            if ((!is_vid && !is_aud) || !n->src[0]) continue;
            char murl[CF_URL_MAX];
            cf_dom_resolve_url(doc->base_url, n->src, murl, sizeof(murl));
            CfHttpRequest sr = { .method = "GET", .url = murl, .is_subresource = true, .cancel_flag = &ld->cancel_requested };
            CfHttpResponse sresp;
            if (cf_net_fetch_ex(ld->shell, &sr, ld->ca_bundle[0] ? ld->ca_bundle : NULL, &sresp)) {
                if (sresp.http_status == 200 && sresp.body && sresp.body_len > 0) {
                    n->media_index = cf_media_pool_load(media, murl, is_vid,
                                                        (const uint8_t *)sresp.body, sresp.body_len,
                                                        n->media_autoplay, n->media_loop, n->media_muted);
                }
                cf_http_response_free(&sresp);
            } else {
                n->media_index = cf_media_pool_load(media, murl, is_vid, NULL, 0, false, false, false);
            }
        }
    }

    /* 4. Scripts externos (<script src="...">) */
    if (!ld->cancel_requested && doc->script_count > 0) {
        set_progress(ld, 90, "Baixando scripts externos...");
        for (size_t i = 0; i < doc->script_count && !ld->cancel_requested; ++i) {
            if (!doc->scripts[i].is_external || !doc->scripts[i].src[0] || doc->scripts[i].code) continue;
            const char *su = doc->scripts[i].src;
            if (cf_security_is_blocked_mixed_content(&page_sec, final_url_copy, su, CF_RES_SCRIPT)) continue;
            if (!cf_security_csp_allows(&page_sec, final_url_copy, su, CF_RES_SCRIPT, false)) continue;
            CfHttpRequest sr = { .method = "GET", .url = su, .is_subresource = true, .cancel_flag = &ld->cancel_requested };
            CfHttpResponse sresp;
            if (cf_net_fetch_ex(ld->shell, &sr, ld->ca_bundle[0] ? ld->ca_bundle : NULL, &sresp)) {
                if (sresp.http_status == 200 && sresp.body && sresp.body_len > 0 && sresp.body_len <= 512u * 1024u) {
                    doc->scripts[i].code = sresp.body;
                    sresp.body = NULL;
                }
                cf_http_response_free(&sresp);
            }
        }
    }

    if (ld->cancel_requested) {
        cf_dom_destroy(doc); free(doc);
        cf_media_pool_destroy(media); free(media);
        if (ld->lock_init) pthread_mutex_lock(&ld->lock);
        ld->status.state = CF_LOAD_CANCELLED;
        ld->status.progress_pct = 0;
        snprintf(ld->status.stage_label, sizeof(ld->status.stage_label), "Carregamento cancelado.");
        if (ld->lock_init) pthread_mutex_unlock(&ld->lock);
        return NULL;
    }

    cf_dom_recompute_styles_ex(doc, ld->viewport_w, ld->dark_mode);
    cf_dom_layout(doc, ld->viewport_w, ld->zoom_pct);

    if (ld->lock_init) pthread_mutex_lock(&ld->lock);
    ld->staged_doc = doc;
    ld->staged_media = media;
    ld->status.from_cache = from_cache;
    snprintf(ld->status.final_url, sizeof(ld->status.final_url), "%s", final_url_copy);
    snprintf(ld->status.csp_header, sizeof(ld->status.csp_header), "%s", csp_copy);
    ld->status.progress_pct = 100;
    snprintf(ld->status.stage_label, sizeof(ld->status.stage_label), "Pronto.");
    ld->status.state = CF_LOAD_DONE;
    if (ld->lock_init) pthread_mutex_unlock(&ld->lock);
    return NULL;
}

void cf_async_loader_init(CfAsyncLoader *ld)
{
    if (!ld) return;
    memset(ld, 0, sizeof(*ld));
    if (pthread_mutex_init(&ld->lock, NULL) == 0) ld->lock_init = true;
}

void cf_async_loader_destroy(CfAsyncLoader *ld)
{
    if (!ld) return;
    join_if_running(ld);
    if (ld->lock_init) {
        pthread_mutex_destroy(&ld->lock);
        ld->lock_init = false;
    }
}

void cf_async_loader_cancel(CfAsyncLoader *ld)
{
    if (!ld) return;
    ld->cancel_requested = true;
}

bool cf_async_loader_start(CfAsyncLoader *ld, CfBrowserShell *shell, const char *ca_bundle,
                           const CfHttpRequest *req, bool record_history,
                           int32_t viewport_w, int32_t zoom_pct, bool dark_mode,
                           CfTextWidthFn wfn, CfTextHeightFn hfn, void *tuser)
{
    if (!ld || !shell || !req || !req->url) return false;
    join_if_running(ld);

    ld->cancel_requested = false;
    ld->shell = shell;
    snprintf(ld->ca_bundle, sizeof(ld->ca_bundle), "%s", ca_bundle ? ca_bundle : "");
    snprintf(ld->req_method, sizeof(ld->req_method), "%s", (req->method && req->method[0]) ? req->method : "GET");
    snprintf(ld->req_url, sizeof(ld->req_url), "%s", req->url);
    snprintf(ld->req_ct, sizeof(ld->req_ct), "%s", req->content_type ? req->content_type : "");
    if (req->post_body && req->post_body_len > 0) {
        ld->req_post_body = (char *)malloc(req->post_body_len + 1);
        if (ld->req_post_body) {
            memcpy(ld->req_post_body, req->post_body, req->post_body_len);
            ld->req_post_body[req->post_body_len] = '\0';
            ld->req_post_len = req->post_body_len;
        }
    }
    ld->viewport_w = viewport_w;
    ld->zoom_pct = zoom_pct;
    ld->dark_mode = dark_mode;
    ld->text_w_fn = wfn;
    ld->text_h_fn = hfn;
    ld->text_user = tuser;

    memset(&ld->status, 0, sizeof(ld->status));
    ld->status.state = CF_LOAD_RUNNING;
    ld->status.progress_pct = 5;
    ld->status.record_history = record_history;
    snprintf(ld->status.stage_label, sizeof(ld->status.stage_label), "Iniciando navegacao...");

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 256u * 1024u);
    int rc = pthread_create(&ld->thread, &attr, loader_worker, ld);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        ld->status.state = CF_LOAD_FAILED;
        ld->status.error_cat = CF_ERR_OUT_OF_MEMORY;
        snprintf(ld->status.error_detail, sizeof(ld->status.error_detail), "falha ao criar thread de carregamento");
        return false;
    }
    ld->thread_spawned = true;
    return true;
}

void cf_async_loader_status(CfAsyncLoader *ld, CfAsyncStatus *out_status)
{
    if (!ld || !out_status) return;
    if (ld->lock_init) pthread_mutex_lock(&ld->lock);
    *out_status = ld->status;
    if (ld->lock_init) pthread_mutex_unlock(&ld->lock);
}

bool cf_async_loader_take_result(CfAsyncLoader *ld, CfDomDocument *dst_doc, CfMediaPool *dst_media,
                                 CfAsyncStatus *out_status)
{
    if (!ld) return false;
    CfAsyncStatus st;
    cf_async_loader_status(ld, &st);
    if (st.state == CF_LOAD_RUNNING || st.state == CF_LOAD_IDLE) return false;

    if (ld->thread_spawned) {
        pthread_join(ld->thread, NULL);
        ld->thread_spawned = false;
    }
    if (out_status) *out_status = st;

    if (st.state == CF_LOAD_DONE && !st.saved_as_download) {
        if (dst_doc && ld->staged_doc) {
            cf_dom_destroy(dst_doc);
            *dst_doc = *ld->staged_doc;
            free(ld->staged_doc);
            ld->staged_doc = NULL;
        }
        if (dst_media && ld->staged_media) {
            cf_media_pool_move(dst_media, ld->staged_media);
            cf_media_pool_destroy(ld->staged_media);
            free(ld->staged_media);
            ld->staged_media = NULL;
        }
    } else {
        if (ld->staged_doc) { cf_dom_destroy(ld->staged_doc); free(ld->staged_doc); ld->staged_doc = NULL; }
        if (ld->staged_media) { cf_media_pool_destroy(ld->staged_media); free(ld->staged_media); ld->staged_media = NULL; }
    }

    free(ld->req_post_body);
    ld->req_post_body = NULL;
    ld->req_post_len = 0;
    ld->status.state = CF_LOAD_IDLE;
    return true;
}
