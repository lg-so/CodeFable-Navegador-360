#ifndef CF_SHELL_H
#define CF_SHELL_H

#include "cf_cache.h"
#include "cf_cookies.h"
#include "cf_downloads.h"
#include "cf_history.h"
#include "cf_idb.h"
#include "cf_input.h"
#include "cf_security.h"
#include "cf_session.h"
#include "cf_shortcuts.h"
#include "cf_storage.h"
#include "cf_tabs.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CF_MAX_BOOKMARKS 32
#define CF_MAX_SITE_PREFS 32
#define CF_HOST_MAX 128

typedef enum {
    CF_ERR_NONE = 0,
    CF_ERR_NETWORK = 1,
    CF_ERR_TLS_CERT = 2,
    CF_ERR_JAVASCRIPT = 3,
    CF_ERR_OUT_OF_MEMORY = 4
} CfErrorCategory;

typedef enum {
    CF_UA_DESKTOP = 0,
    CF_UA_MOBILE = 1
} CfUserAgentMode;

typedef struct {
    char title[CF_TITLE_MAX];
    char url[CF_URL_MAX];
} CfBookmark;

typedef struct {
    char host[CF_HOST_MAX];
    CfUserAgentMode ua_mode;
} CfSitePreference;

typedef struct {
    int32_t overscan_pct;    /* 0..8 */
    int32_t zoom_pct;        /* 75..200 */
    bool fullscreen;
    bool dark_theme;         /* true = Escuro (padrao CodeFable), false = Claro */
    bool reader_mode;        /* Modo leitura para artigos e estudo */
    bool mousekeys_enabled;  /* MouseKeys via teclado USB */
    bool warn_insecure_http;
    CfUserAgentMode default_ua;
    char search_engine[32];  /* "duckduckgo" ou "wikipedia" */
    char downloads_dir[128]; /* ex: "game:\\Downloads" */
} CfSettings;

typedef struct {
    CfSettings settings;
    CfFocusTarget focus;
    CfTabManager tabs;
    CfSubresCache cache;
    CfCookieJar cookies;
    CfStorage local_storage;
    CfStorage session_storage;
    CfIdbStore idb;
    CfHistoryStore history;
    CfDownloadManager downloads;
    CfShortcutStore shortcuts;
    CfSecurityPolicy security;
    CfInputRouter input;

    CfBookmark bookmarks[CF_MAX_BOOKMARKS];
    size_t bookmark_count;

    CfSitePreference site_prefs[CF_MAX_SITE_PREFS];
    size_t site_pref_count;

    CfErrorCategory last_error;
    char last_error_message[256];
} CfBrowserShell;

void cf_shell_init(CfBrowserShell *shell, CfCachePolicyMode cache_mode);
void cf_shell_destroy(CfBrowserShell *shell);

/* Normaliza entrada da barra de endereco (URL ou pesquisa PT-BR com encoding seguro). */
void cf_shell_resolve_omnibox(const CfBrowserShell *shell, const char *input_utf8,
                              char *out_url, size_t out_size);

/* Extrai dominio real (host) e origem ("https://host") de uma URL. */
bool cf_shell_extract_host(const char *url, char *out_host, size_t out_size);
bool cf_shell_extract_origin(const char *url, char *out_origin, size_t out_size);

/* Favoritos */
bool cf_shell_is_bookmarked(const CfBrowserShell *shell, const char *url);
bool cf_shell_add_bookmark(CfBrowserShell *shell, const char *title, const char *url);
bool cf_shell_remove_bookmark(CfBrowserShell *shell, const char *url);
bool cf_shell_save_bookmarks(const CfBrowserShell *shell, const char *file_path);
bool cf_shell_load_bookmarks(CfBrowserShell *shell, const char *file_path);

/* Escolha Computador/Celular por site */
void cf_shell_set_site_ua(CfBrowserShell *shell, const char *host, CfUserAgentMode mode);
CfUserAgentMode cf_shell_get_site_ua(const CfBrowserShell *shell, const char *host);

/* Limpeza simples de dados locais (cache, cookies, storage, rascunhos, estado de erro). */
void cf_shell_clear_local_data(CfBrowserShell *shell);

/* Mensagem clara em PT-BR separando Rede, Certificado TLS, JS e Memoria. */
void cf_shell_set_error(CfBrowserShell *shell, CfErrorCategory cat, const char *safe_detail);
const char *cf_shell_error_label_pt(CfErrorCategory cat);

/* Valida compatibilidade de nome de arquivo com FATX do Xbox 360 (<= 42 chars, ASCII seguro). */
bool cf_fatx_is_valid_filename(const char *name);

#ifdef __cplusplus
}
#endif

#endif /* CF_SHELL_H */
