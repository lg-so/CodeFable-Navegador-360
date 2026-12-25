#include "cf_shell.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

void cf_shell_init(CfBrowserShell *shell, CfCachePolicyMode cache_mode)
{
    if (!shell) return;
    memset(shell, 0, sizeof(*shell));
    shell->settings.overscan_pct = 3;
    shell->settings.zoom_pct = 100;
    shell->settings.fullscreen = false;
    shell->settings.dark_theme = true;
    shell->settings.warn_insecure_http = true;
    shell->settings.default_ua = CF_UA_DESKTOP;
    snprintf(shell->settings.search_engine, sizeof(shell->settings.search_engine), "duckduckgo");
    snprintf(shell->settings.downloads_dir, sizeof(shell->settings.downloads_dir), "game:\\Downloads");

    /* Primeira tela ja foca a barra de endereco para digitar uma URL imediatamente. */
    shell->focus = CF_FOCUS_ADDRESS_BAR;

    cf_tabs_init(&shell->tabs);
    cf_cache_init(&shell->cache, cf_cache_budget_for_mode(cache_mode));
    cf_cookies_init(&shell->cookies);
    cf_storage_init(&shell->local_storage);
    cf_storage_init(&shell->session_storage);
    cf_idb_init(&shell->idb);
    cf_history_init(&shell->history);
    cf_downloads_init(&shell->downloads);
    cf_shortcuts_init_defaults(&shell->shortcuts);
    cf_security_init(&shell->security);
    cf_input_router_init(&shell->input, 1280, 720, 0, 82,
                         (1280 * shell->settings.overscan_pct) / 200,
                         shell->settings.zoom_pct);
}

void cf_shell_destroy(CfBrowserShell *shell)
{
    if (!shell) return;
    cf_idb_destroy(&shell->idb);
    cf_cache_destroy(&shell->cache);
}

static bool looks_like_url(const char *s)
{
    if (!s || !*s) return false;
    if (strncmp(s, "https://", 8) == 0 || strncmp(s, "http://", 7) == 0 ||
        strncmp(s, "about:", 6) == 0 || strncmp(s, "file://", 7) == 0) {
        return true;
    }
    bool has_dot = false;
    for (const char *p = s; *p; ++p) {
        if (isspace((unsigned char)*p)) return false;
        if (*p == '.') has_dot = true;
    }
    return has_dot;
}

static void url_encode_query(const char *src, char *dst, size_t dst_size)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t w = 0;
    for (const unsigned char *p = (const unsigned char *)src; *p && w + 4 < dst_size; ++p) {
        unsigned char c = *p;
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            dst[w++] = (char)c;
        } else if (c == ' ') {
            dst[w++] = '+';
        } else {
            dst[w++] = '%';
            dst[w++] = hex[(c >> 4) & 0xF];
            dst[w++] = hex[c & 0xF];
        }
    }
    dst[w] = '\0';
}

void cf_shell_resolve_omnibox(const CfBrowserShell *shell, const char *input_utf8,
                              char *out_url, size_t out_size)
{
    if (!out_url || out_size == 0) return;
    out_url[0] = '\0';
    if (!input_utf8) return;

    while (*input_utf8 && isspace((unsigned char)*input_utf8)) ++input_utf8;
    if (!*input_utf8) {
        snprintf(out_url, out_size, "about:home");
        return;
    }

    if (looks_like_url(input_utf8)) {
        if (strstr(input_utf8, "://") != NULL || strncmp(input_utf8, "about:", 6) == 0) {
            snprintf(out_url, out_size, "%s", input_utf8);
        } else {
            snprintf(out_url, out_size, "https://%s", input_utf8);
        }
        return;
    }

    char encoded[CF_URL_MAX];
    url_encode_query(input_utf8, encoded, sizeof(encoded));
    const char *eng = shell ? shell->settings.search_engine : "duckduckgo";
    const char *base = "https://html.duckduckgo.com/html/?q=";
    if (strcmp(eng, "wikipedia") == 0) base = "https://pt.wikipedia.org/w/index.php?search=";
    else if (strcmp(eng, "bing") == 0) base = "https://www.bing.com/search?q=";
    else if (strcmp(eng, "google") == 0) base = "https://www.google.com/search?q=";
    snprintf(out_url, out_size, "%s%s", base, encoded);
}

bool cf_shell_extract_host(const char *url, char *out_host, size_t out_size)
{
    if (!url || !out_host || out_size == 0) return false;
    out_host[0] = '\0';
    const char *scheme = strstr(url, "://");
    if (!scheme) return false;
    const char *start = scheme + 3;
    const char *end = start;
    while (*end && *end != '/' && *end != '?' && *end != '#' && *end != ':') ++end;
    size_t len = (size_t)(end - start);
    if (len == 0 || len >= out_size) return false;
    for (size_t i = 0; i < len; ++i) {
        out_host[i] = (char)tolower((unsigned char)start[i]);
    }
    out_host[len] = '\0';
    return true;
}

bool cf_shell_extract_origin(const char *url, char *out_origin, size_t out_size)
{
    if (!url || !out_origin || out_size == 0) return false;
    out_origin[0] = '\0';
    if (strncmp(url, "file://", 7) == 0) {
        snprintf(out_origin, out_size, "file://local");
        return true;
    }
    if (strncmp(url, "about:", 6) == 0) {
        snprintf(out_origin, out_size, "about:home");
        return true;
    }
    const char *scheme = strstr(url, "://");
    if (!scheme) return false;
    char host[CF_HOST_MAX];
    if (!cf_shell_extract_host(url, host, sizeof(host))) return false;
    size_t slen = (size_t)(scheme - url);
    if (slen >= 16) return false;
    char sc[16];
    for (size_t i = 0; i < slen; ++i) sc[i] = (char)tolower((unsigned char)url[i]);
    sc[slen] = '\0';
    snprintf(out_origin, out_size, "%s://%s", sc, host);
    return true;
}

bool cf_shell_is_bookmarked(const CfBrowserShell *shell, const char *url)
{
    if (!shell || !url || !url[0]) return false;
    for (size_t i = 0; i < shell->bookmark_count; ++i) {
        if (strcmp(shell->bookmarks[i].url, url) == 0) return true;
    }
    return false;
}

bool cf_shell_add_bookmark(CfBrowserShell *shell, const char *title, const char *url)
{
    if (!shell || !url || !url[0]) return false;
    for (size_t i = 0; i < shell->bookmark_count; ++i) {
        if (strcmp(shell->bookmarks[i].url, url) == 0) {
            if (title && title[0]) {
                snprintf(shell->bookmarks[i].title, sizeof(shell->bookmarks[i].title), "%s", title);
            }
            return true;
        }
    }
    if (shell->bookmark_count >= CF_MAX_BOOKMARKS) return false;
    CfBookmark *b = &shell->bookmarks[shell->bookmark_count++];
    snprintf(b->url, sizeof(b->url), "%s", url);
    snprintf(b->title, sizeof(b->title), "%s", (title && title[0]) ? title : url);
    return true;
}

bool cf_shell_remove_bookmark(CfBrowserShell *shell, const char *url)
{
    if (!shell || !url) return false;
    for (size_t i = 0; i < shell->bookmark_count; ++i) {
        if (strcmp(shell->bookmarks[i].url, url) == 0) {
            for (size_t j = i; j + 1 < shell->bookmark_count; ++j) {
                shell->bookmarks[j] = shell->bookmarks[j + 1];
            }
            shell->bookmark_count--;
            return true;
        }
    }
    return false;
}

bool cf_shell_save_bookmarks(const CfBrowserShell *shell, const char *file_path)
{
    if (!shell || !file_path) return false;
    FILE *f = fopen(file_path, "wb");
    if (!f) return false;
    fprintf(f, "# CodeFable Navegador 360 - Favoritos\n");
    for (size_t i = 0; i < shell->bookmark_count; ++i) {
        fprintf(f, "%s\t%s\n", shell->bookmarks[i].url, shell->bookmarks[i].title);
    }
    fclose(f);
    return true;
}

bool cf_shell_load_bookmarks(CfBrowserShell *shell, const char *file_path)
{
    if (!shell || !file_path) return false;
    FILE *f = fopen(file_path, "rb");
    if (!f) return false;
    shell->bookmark_count = 0;
    char line[CF_URL_MAX + CF_TITLE_MAX + 8];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\r' || line[0] == '\n') continue;
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = '\0';
        cf_shell_add_bookmark(shell, tab + 1, line);
    }
    fclose(f);
    return true;
}

void cf_shell_set_site_ua(CfBrowserShell *shell, const char *host, CfUserAgentMode mode)
{
    if (!shell || !host || !host[0]) return;
    for (size_t i = 0; i < shell->site_pref_count; ++i) {
        if (strcmp(shell->site_prefs[i].host, host) == 0) {
            shell->site_prefs[i].ua_mode = mode;
            return;
        }
    }
    if (shell->site_pref_count >= CF_MAX_SITE_PREFS) return;
    CfSitePreference *p = &shell->site_prefs[shell->site_pref_count++];
    snprintf(p->host, sizeof(p->host), "%s", host);
    p->ua_mode = mode;
}

CfUserAgentMode cf_shell_get_site_ua(const CfBrowserShell *shell, const char *host)
{
    if (!shell) return CF_UA_DESKTOP;
    if (host && host[0]) {
        for (size_t i = 0; i < shell->site_pref_count; ++i) {
            if (strcmp(shell->site_prefs[i].host, host) == 0) {
                return shell->site_prefs[i].ua_mode;
            }
        }
    }
    return shell->settings.default_ua;
}

void cf_shell_clear_local_data(CfBrowserShell *shell)
{
    if (!shell) return;
    cf_cache_clear(&shell->cache);
    cf_cookies_clear(&shell->cookies);
    cf_storage_clear_all(&shell->local_storage);
    cf_storage_clear_all(&shell->session_storage);
    cf_idb_clear_all(&shell->idb);
    cf_history_clear(&shell->history);
    for (size_t i = 0; i < shell->tabs.count; ++i) {
        shell->tabs.tabs[i].form_dirty = false;
        shell->tabs.tabs[i].form_draft[0] = '\0';
    }
    shell->last_error = CF_ERR_NONE;
    shell->last_error_message[0] = '\0';
}

const char *cf_shell_error_label_pt(CfErrorCategory cat)
{
    switch (cat) {
        case CF_ERR_NETWORK: return "Erro de rede";
        case CF_ERR_TLS_CERT: return "Erro de certificado HTTPS (TLS)";
        case CF_ERR_JAVASCRIPT: return "Erro de execucao JavaScript";
        case CF_ERR_OUT_OF_MEMORY: return "Memoria insuficiente no console";
        default: return "Sem erros";
    }
}

void cf_shell_set_error(CfBrowserShell *shell, CfErrorCategory cat, const char *safe_detail)
{
    if (!shell) return;
    shell->last_error = cat;
    snprintf(shell->last_error_message, sizeof(shell->last_error_message), "%s: %s",
             cf_shell_error_label_pt(cat),
             (safe_detail && safe_detail[0]) ? safe_detail : "tente novamente ou volte ao inicio.");
}

bool cf_fatx_is_valid_filename(const char *name)
{
    if (!name || !name[0]) return false;
    size_t len = strlen(name);
    if (len == 0 || len > 42u) return false;
    if (name[0] == '.' && (len == 1 || (len == 2 && name[1] == '.'))) return false;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20u || c > 0x7Eu) return false;
        if (c == '<' || c == '>' || c == ':' || c == '"' ||
            c == '/' || c == '\\' || c == '|' || c == '?' || c == '*') {
            return false;
        }
    }
    return true;
}
