#ifndef CF_ASYNC_LOADER_H
#define CF_ASYNC_LOADER_H

#include "../core/cf_shell.h"
#include "cf_dom.h"
#include "cf_media.h"
#include "cf_net.h"

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CF_LOAD_IDLE = 0,
    CF_LOAD_RUNNING = 1,
    CF_LOAD_DONE = 2,
    CF_LOAD_FAILED = 3,
    CF_LOAD_CANCELLED = 4
} CfLoadState;

typedef struct {
    CfLoadState state;
    int32_t progress_pct;
    char stage_label[96];
    bool record_history;
    bool saved_as_download;
    bool from_cache;
    char final_url[CF_URL_MAX];
    char download_path[CF_DL_PATH_MAX];
    char csp_header[512];
    CfErrorCategory error_cat;
    char error_detail[160];
} CfAsyncStatus;

typedef struct {
    pthread_t thread;
    pthread_mutex_t lock;
    bool lock_init;
    bool thread_spawned;
    volatile bool cancel_requested;

    /* Parametros do job atual */
    CfBrowserShell *shell;
    char ca_bundle[256];
    char req_method[16];
    char req_url[CF_URL_MAX];
    char req_ct[128];
    char *req_post_body;
    size_t req_post_len;
    int32_t viewport_w;
    int32_t zoom_pct;
    bool dark_mode;
    CfTextWidthFn text_w_fn;
    CfTextHeightFn text_h_fn;
    void *text_user;

    /* Resultado pronto para commit atomico na thread principal */
    CfDomDocument *staged_doc;
    CfMediaPool *staged_media;
    CfAsyncStatus status;
} CfAsyncLoader;

void cf_async_loader_init(CfAsyncLoader *ld);
void cf_async_loader_destroy(CfAsyncLoader *ld);

/* Inicia carregamento assincrono em thread dedicada (HTML + CSS + Imagens/SVG/GIF + Scripts + Midia). */
bool cf_async_loader_start(CfAsyncLoader *ld, CfBrowserShell *shell, const char *ca_bundle,
                           const CfHttpRequest *req, bool record_history,
                           int32_t viewport_w, int32_t zoom_pct, bool dark_mode,
                           CfTextWidthFn wfn, CfTextHeightFn hfn, void *tuser);

/* Solicita cancelamento imediato sem travar a interface. */
void cf_async_loader_cancel(CfAsyncLoader *ld);

/* Consulta progresso/estado atual (thread-safe). */
void cf_async_loader_status(CfAsyncLoader *ld, CfAsyncStatus *out_status);

/* Quando CF_LOAD_DONE, transfere o CfDomDocument e CfMediaPool prontos para a thread principal. */
bool cf_async_loader_take_result(CfAsyncLoader *ld, CfDomDocument *dst_doc, CfMediaPool *dst_media,
                                 CfAsyncStatus *out_status);

#ifdef __cplusplus
}
#endif

#endif /* CF_ASYNC_LOADER_H */
