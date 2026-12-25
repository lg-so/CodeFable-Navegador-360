#ifndef CF_JS_H
#define CF_JS_H

#include "../core/cf_shell.h"
#include "cf_dom.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CfJsEngine CfJsEngine;

/* Cria runtime QuickJS-NG isolado (limite 16 MiB + watchdog 3s), com:
 * DOM completo + borbulhamento de eventos + Shadow DOM (open/closed) +
 * fetch() e XMLHttpRequest verdadeiramente assincronos (com FormData/multipart e AbortController) +
 * WebSocket (ws/wss nao-bloqueante) + MutationObserver + IndexedDB persistente +
 * localStorage/sessionStorage + document.cookie + setTimeout/setInterval/rAF + matchMedia. */
CfJsEngine *cf_js_create(CfDomDocument *doc, CfBrowserShell *shell, const char *ca_bundle_path);
void cf_js_destroy(CfJsEngine *eng);

/* Executa todos os <script> (inline e externos, respeitando CSP) e dispara DOMContentLoaded. */
bool cf_js_run_document_scripts(CfJsEngine *eng, char *err_buf, size_t err_cap);

/* Dispara evento DOM com propagacao/bubbling ("click", "submit", "input", "change", "focus", "blur").
 * Retorna true se o script chamou ev.preventDefault(). */
bool cf_js_dispatch_event(CfJsEngine *eng, int32_t node_idx, const char *event_name,
                          char *err_buf, size_t err_cap);

/* Executa timers, conclui requisicoes fetch/XHR assincronas, entrega MutationObservers
 * e faz poll nao-bloqueante de WebSockets abertos. Retorna total de eventos processados. */
int cf_js_pump_timers(CfJsEngine *eng, uint64_t now_ms, char *err_buf, size_t err_cap);

size_t cf_js_active_websockets(const CfJsEngine *eng);
size_t cf_js_pending_async_net(const CfJsEngine *eng);

#ifdef __cplusplus
}
#endif

#endif /* CF_JS_H */
