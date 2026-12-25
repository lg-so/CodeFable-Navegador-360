#include "cf_ws.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CF_ENABLE_LIBCURL
#include <curl/curl.h>
#endif

void cf_ws_manager_init(CfWsManager *mgr)
{
    if (!mgr) return;
    memset(mgr, 0, sizeof(*mgr));
}

static CfWsClient *find_slot(CfWsManager *mgr, int32_t id)
{
    if (!mgr || id <= 0) return NULL;
    for (size_t i = 0; i < CF_WS_MAX_SOCKETS; ++i) {
        if (mgr->slots[i].in_use && mgr->slots[i].id == id) return &mgr->slots[i];
    }
    return NULL;
}

void cf_ws_close(CfWsManager *mgr, int32_t id)
{
    CfWsClient *c = find_slot(mgr, id);
    if (!c) return;
#ifdef CF_ENABLE_LIBCURL
    if (c->curl_handle) {
        CURL *eh = (CURL *)c->curl_handle;
        size_t sent = 0;
        curl_ws_send(eh, "", 0, &sent, 0, CURLWS_CLOSE);
        curl_easy_cleanup(eh);
        c->curl_handle = NULL;
    }
#endif
    c->state = CF_WS_CLOSED;
    c->in_use = false;
    if (mgr->active_count > 0) mgr->active_count--;
}

void cf_ws_manager_close_all(CfWsManager *mgr)
{
    if (!mgr) return;
    for (size_t i = 0; i < CF_WS_MAX_SOCKETS; ++i) {
        if (mgr->slots[i].in_use) cf_ws_close(mgr, mgr->slots[i].id);
    }
}

int32_t cf_ws_open(CfWsManager *mgr, const char *url, const char *ca_bundle_path,
                   char *err_buf, size_t err_cap)
{
    if (!mgr || !url || (strncmp(url, "ws://", 5) != 0 && strncmp(url, "wss://", 6) != 0)) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "URL WebSocket invalida (use ws:// ou wss://)");
        return -1;
    }
    CfWsClient *slot = NULL;
    for (size_t i = 0; i < CF_WS_MAX_SOCKETS; ++i) {
        if (!mgr->slots[i].in_use) { slot = &mgr->slots[i]; break; }
    }
    if (!slot) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "limite de 4 WebSockets simultaneos atingido");
        return -1;
    }

    /* Permite mock.local em testes unitarios deterministas mesmo com libcurl habilitado */
    if (strncmp(url, "ws://mock.local", 15) == 0 || strncmp(url, "wss://mock.local", 16) == 0) {
        memset(slot, 0, sizeof(*slot));
        slot->in_use = true;
        slot->id = ++mgr->next_id;
        slot->state = CF_WS_OPEN;
        snprintf(slot->url, sizeof(slot->url), "%s", url);
        mgr->active_count++;
        return slot->id;
    }

#ifdef CF_ENABLE_LIBCURL
    CURL *eh = curl_easy_init();
    if (!eh) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "falha ao alocar handle WebSocket");
        return -1;
    }
    curl_easy_setopt(eh, CURLOPT_URL, url);
    curl_easy_setopt(eh, CURLOPT_CONNECT_ONLY, 2L); /* WebSocket mode RFC 6455 */
    curl_easy_setopt(eh, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(eh, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(eh, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(eh, CURLOPT_SSL_VERIFYHOST, 2L);
    if (ca_bundle_path && ca_bundle_path[0]) {
        curl_easy_setopt(eh, CURLOPT_CAINFO, ca_bundle_path);
    }
    CURLcode rc = curl_easy_perform(eh);
    if (rc != CURLE_OK) {
        curl_easy_cleanup(eh);
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "falha ao conectar WebSocket (curl=%d)", (int)rc);
        return -1;
    }
    memset(slot, 0, sizeof(*slot));
    slot->in_use = true;
    slot->id = ++mgr->next_id;
    slot->state = CF_WS_OPEN;
    snprintf(slot->url, sizeof(slot->url), "%s", url);
    slot->curl_handle = eh;
    mgr->active_count++;
    return slot->id;
#else
    (void)ca_bundle_path;
    if (err_buf && err_cap) snprintf(err_buf, err_cap, "build sem libcurl WebSocket");
    return -1;
#endif
}

bool cf_ws_send_text(CfWsManager *mgr, int32_t id, const char *utf8, size_t len)
{
    CfWsClient *c = find_slot(mgr, id);
    if (!c || c->state != CF_WS_OPEN || !utf8 || len > CF_WS_MAX_FRAME_BYTES) return false;
#ifdef CF_ENABLE_LIBCURL
    if (c->curl_handle) {
        size_t sent = 0;
        CURLcode rc = curl_ws_send((CURL *)c->curl_handle, utf8, len, &sent, 0, CURLWS_TEXT);
        return rc == CURLE_OK;
    }
#endif
    snprintf(c->last_error, sizeof(c->last_error), "%.*s", (int)(len < 120 ? len : 120), utf8);
    return true;
}

bool cf_ws_send_binary(CfWsManager *mgr, int32_t id, const uint8_t *bytes, size_t len)
{
    CfWsClient *c = find_slot(mgr, id);
    if (!c || c->state != CF_WS_OPEN || !bytes || len > CF_WS_MAX_FRAME_BYTES) return false;
#ifdef CF_ENABLE_LIBCURL
    if (c->curl_handle) {
        size_t sent = 0;
        CURLcode rc = curl_ws_send((CURL *)c->curl_handle, bytes, len, &sent, 0, CURLWS_BINARY);
        return rc == CURLE_OK;
    }
#endif
    size_t n = len < 120 ? len : 120;
    memcpy(c->last_error, bytes, n);
    c->last_error[n] = '\0';
    return true;
}

int cf_ws_poll_recv(CfWsManager *mgr, int32_t id, char *out_buf, size_t cap, size_t *out_len)
{
    if (out_len) *out_len = 0;
    CfWsClient *c = find_slot(mgr, id);
    if (!c || c->state != CF_WS_OPEN || !out_buf || cap < 2) return -1;
#ifdef CF_ENABLE_LIBCURL
    if (c->curl_handle) {
        CURL *eh = (CURL *)c->curl_handle;
        /* Auditoria v0.4: usa poll(..., 0) no socket ativo para garantir 0 ms de bloqueio no loop 60 Hz */
        curl_socket_t sockfd = CURL_SOCKET_BAD;
        if (curl_easy_getinfo(eh, CURLINFO_ACTIVESOCKET, &sockfd) == CURLE_OK && sockfd != CURL_SOCKET_BAD) {
            struct pollfd pfd;
            pfd.fd = (int)sockfd;
            pfd.events = POLLIN;
            pfd.revents = 0;
            int pr = poll(&pfd, 1, 0);
            if (pr == 0) return 0; /* nenhum dado pronto -> nao bloqueia */
            if (pr < 0) return 0;
        }
        size_t rlen = 0;
        const struct curl_ws_frame *meta = NULL;
        CURLcode rc = curl_ws_recv(eh, out_buf, cap - 1, &rlen, &meta);
        if (rc == CURLE_AGAIN) return 0;
        if (rc != CURLE_OK) {
            c->state = CF_WS_CLOSED;
            return -1;
        }
        if (meta && (meta->flags & CURLWS_CLOSE)) {
            c->state = CF_WS_CLOSED;
            return -1;
        }
        out_buf[rlen] = '\0';
        if (out_len) *out_len = rlen;
        return (rlen > 0) ? 1 : 0;
    }
#endif
    if (c->last_error[0]) {
        size_t n = strlen(c->last_error);
        if (n >= cap) n = cap - 1;
        memcpy(out_buf, c->last_error, n);
        out_buf[n] = '\0';
        c->last_error[0] = '\0';
        if (out_len) *out_len = n;
        return 1;
    }
    return 0;
}

CfWsState cf_ws_state(const CfWsManager *mgr, int32_t id)
{
    if (!mgr || id <= 0) return CF_WS_CLOSED;
    for (size_t i = 0; i < CF_WS_MAX_SOCKETS; ++i) {
        if (mgr->slots[i].in_use && mgr->slots[i].id == id) return mgr->slots[i].state;
    }
    return CF_WS_CLOSED;
}
