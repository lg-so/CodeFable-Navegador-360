#ifndef CF_WS_H
#define CF_WS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CF_WS_MAX_SOCKETS 4
#define CF_WS_MAX_FRAME_BYTES 65536u

typedef enum {
    CF_WS_CONNECTING = 0,
    CF_WS_OPEN = 1,
    CF_WS_CLOSING = 2,
    CF_WS_CLOSED = 3
} CfWsState;

typedef struct {
    bool in_use;
    int32_t id;
    CfWsState state;
    char url[512];
    void *curl_handle;
    char last_error[128];
} CfWsClient;

typedef struct {
    CfWsClient slots[CF_WS_MAX_SOCKETS];
    int32_t next_id;
    size_t active_count;
} CfWsManager;

void cf_ws_manager_init(CfWsManager *mgr);
void cf_ws_manager_close_all(CfWsManager *mgr);

/* Abre WebSocket RFC 6455 (ws:// ou wss:// com validacao TLS via curl-xenon).
 * Retorna id > 0 em sucesso ou -1 em erro/limite excedido. */
int32_t cf_ws_open(CfWsManager *mgr, const char *url, const char *ca_bundle_path,
                   char *err_buf, size_t err_cap);

/* Envia quadro de texto UTF-8 ou binario (ArrayBuffer/Uint8Array). */
bool cf_ws_send_text(CfWsManager *mgr, int32_t id, const char *utf8, size_t len);
bool cf_ws_send_binary(CfWsManager *mgr, int32_t id, const uint8_t *bytes, size_t len);

/* Poll nao-bloqueante: retorna >0 se leu quadro de texto/binario, 0 se nada disponivel, -1 se fechou. */
int cf_ws_poll_recv(CfWsManager *mgr, int32_t id, char *out_buf, size_t cap, size_t *out_len);

void cf_ws_close(CfWsManager *mgr, int32_t id);
CfWsState cf_ws_state(const CfWsManager *mgr, int32_t id);

#ifdef __cplusplus
}
#endif

#endif /* CF_WS_H */
