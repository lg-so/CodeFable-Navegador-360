#include "../ui/cf_brand.h"
#include "cf_net.h"
#include "cf_pdf.h"

#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef CF_ENABLE_LIBCURL
#include <curl/curl.h>
#endif

#define CF_MAX_RESPONSE_BYTES (4u * 1024u * 1024u)

/* Protege acesso concorrente a cache/cookies/downloads entre Loader, AsyncNet e thread principal */
static pthread_mutex_t g_net_shell_lock = PTHREAD_MUTEX_INITIALIZER;

bool cf_net_global_init(void)
{
#ifdef CF_ENABLE_LIBCURL
    return curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
#else
    return true;
#endif
}

void cf_net_global_cleanup(void)
{
#ifdef CF_ENABLE_LIBCURL
    curl_global_cleanup();
#endif
}

void cf_http_response_free(CfHttpResponse *resp)
{
    if (!resp) return;
    free(resp->body);
    memset(resp, 0, sizeof(*resp));
}

static size_t append_html_esc(char *buf, size_t pos, size_t cap, const char *s)
{
    for (const char *p = s ? s : ""; *p && pos + 8 < cap; ++p) {
        if (*p == '<') { memcpy(buf + pos, "&lt;", 4); pos += 4; }
        else if (*p == '>') { memcpy(buf + pos, "&gt;", 4); pos += 4; }
        else if (*p == '&') { memcpy(buf + pos, "&amp;", 5); pos += 5; }
        else if (*p == '"') { memcpy(buf + pos, "&quot;", 6); pos += 6; }
        else buf[pos++] = *p;
    }
    buf[pos] = '\0';
    return pos;
}

static void url_decode_inplace(char *s)
{
    char *r = s, *w = s;
    while (*r) {
        if (*r == '+') { *w++ = ' '; r++; }
        else if (*r == '%' && isxdigit((unsigned char)r[1]) && isxdigit((unsigned char)r[2])) {
            char hx[3] = { r[1], r[2], '\0' };
            *w++ = (char)strtoul(hx, NULL, 16);
            r += 3;
        } else { *w++ = *r++; }
    }
    *w = '\0';
}

static bool extract_query_param(const char *url, const char *key, char *out, size_t cap)
{
    if (!url || !key || !out || cap == 0) return false;
    out[0] = '\0';
    const char *q = strchr(url, '?');
    if (!q) return false;
    ++q;
    size_t klen = strlen(key);
    while (*q) {
        if (strncmp(q, key, klen) == 0 && q[klen] == '=') {
            const char *v = q + klen + 1;
            const char *amp = strchr(v, '&');
            size_t vlen = amp ? (size_t)(amp - v) : strlen(v);
            if (vlen >= cap) vlen = cap - 1;
            memcpy(out, v, vlen);
            out[vlen] = '\0';
            url_decode_inplace(out);
            return true;
        }
        const char *amp = strchr(q, '&');
        if (!amp) break;
        q = amp + 1;
    }
    return false;
}

static bool build_home_html(CfBrowserShell *shell, const char *url, CfHttpResponse *out)
{
    if (shell && url) {
        char eng[32];
        if (extract_query_param(url, "engine", eng, sizeof(eng))) {
            if (strcmp(eng, "duckduckgo") == 0 || strcmp(eng, "google") == 0 ||
                strcmp(eng, "bing") == 0 || strcmp(eng, "wikipedia") == 0) {
                snprintf(shell->settings.search_engine, sizeof(shell->settings.search_engine), "%s", eng);
            }
        }
    }
    const char *cur_eng = (shell && shell->settings.search_engine[0]) ? shell->settings.search_engine : "duckduckgo";
    size_t cap = 28672;
    char *buf = (char *)malloc(cap);
    if (!buf) {
        out->error_cat = CF_ERR_OUT_OF_MEMORY;
        snprintf(out->error_detail, sizeof(out->error_detail), "sem memória para página inicial");
        return false;
    }
    bool dark = (!shell || shell->settings.dark_theme);
    size_t pos = 0;
    pos += (size_t)snprintf(buf + pos, cap - pos,
        "<!DOCTYPE html><html><head><title>Nova aba — CodeFable Navegador 360</title>"
        "<style>"
        "body { background: %s; color: %s; }"
        "main { max-width: 960px; margin: 0 auto; padding: 12px; }"
        ".brand-head { display: flex; flex-direction: row; align-items: center; justify-content: center; gap: 16px; margin-top: 8px; margin-bottom: 12px; }"
        "h1 { color: %s; font-size: 28px; font-weight: bold; margin-top: 0; margin-bottom: 0; }"
        ".search-box { display: flex; flex-direction: row; align-items: center; gap: 10px; max-width: 760px; margin: 0 auto; background: %s; border-color: %s; border-radius: 14px; padding: 10px; box-shadow: 1; }"
        ".search-box input { flex-grow: 1; }"
        ".eng-row { display: flex; flex-direction: row; align-items: center; justify-content: center; gap: 10px; margin-top: 8px; }"
        ".eng-pill { background: %s; color: %s; border-color: %s; border-radius: 10px; padding: 6px; font-size: 13px; }"
        ".eng-active { background: #0048f7; color: #ffffff; border-radius: 10px; padding: 6px; font-size: 13px; font-weight: bold; }"
        ".sec-head { display: flex; flex-direction: row; align-items: center; justify-content: space-between; margin-top: 18px; margin-bottom: 8px; }"
        ".sec-title { font-size: 16px; font-weight: bold; color: %s; }"
        ".sec-act { font-size: 14px; color: %s; }"
        ".sc-grid { display: grid; grid-template-columns: repeat(4, 1fr); gap: 12px; }"
        ".sc-card { background: %s; border-color: %s; border-radius: 12px; padding: 12px; box-shadow: 1; }"
        ".sc-link { color: %s; font-size: 15px; font-weight: bold; }"
        ".sc-host { color: %s; font-size: 12px; margin-top: 4px; }"
        ".fav-grid { display: grid; grid-template-columns: repeat(4, 1fr); gap: 10px; }"
        ".fav-card { background: %s; border-color: %s; border-radius: 10px; padding: 10px; }"
        "</style></head><body><main>"
        "<div class=\"brand-head\">"
        CF_BRAND_SVG
        "<h1>CodeFable Navegador 360</h1>"
        "</div>"
        "<form class=\"search-box\" action=\"about:search\" method=\"GET\">"
        "<input name=\"q\" type=\"text\" placeholder=\"Pesquisar na web ou digitar endereço...\" />"
        "<button type=\"submit\">Pesquisar</button>"
        "</form>"
        "<div class=\"eng-row\">"
        "<a class=\"%s\" href=\"about:home?engine=duckduckgo\">DuckDuckGo</a>"
        "<a class=\"%s\" href=\"about:home?engine=google\">Google</a>"
        "<a class=\"%s\" href=\"about:home?engine=bing\">Bing</a>"
        "<a class=\"%s\" href=\"about:home?engine=wikipedia\">Wikipédia</a>"
        "</div>"
        "<div class=\"sec-head\">"
        "<div class=\"sec-title\">Atalhos rápidos</div>"
        "<a class=\"sec-act\" href=\"about:shortcuts\">Personalizar atalhos</a>"
        "</div>"
        "<div class=\"sc-grid\">",
        dark ? "#090f1e" : "#f1f5f9",
        dark ? "#f8fafc" : "#0f172a",
        dark ? "#f8fafc" : "#0f172a",
        dark ? "#111b30" : "#ffffff",
        dark ? "#283a61" : "#cbd5e1",
        dark ? "#111b30" : "#ffffff",
        dark ? "#cbd5e1" : "#334155",
        dark ? "#1e293b" : "#cbd5e1",
        dark ? "#cbd5e1" : "#334155",
        dark ? "#60a5fa" : "#0048f7",
        dark ? "#111b30" : "#ffffff",
        dark ? "#1e293b" : "#cbd5e1",
        dark ? "#f8fafc" : "#0f172a",
        dark ? "#94a3b8" : "#64748b",
        dark ? "#111b30" : "#ffffff",
        dark ? "#1e293b" : "#cbd5e1",
        strcmp(cur_eng, "duckduckgo") == 0 ? "eng-active" : "eng-pill",
        strcmp(cur_eng, "google") == 0 ? "eng-active" : "eng-pill",
        strcmp(cur_eng, "bing") == 0 ? "eng-active" : "eng-pill",
        strcmp(cur_eng, "wikipedia") == 0 ? "eng-active" : "eng-pill");

    size_t sc_n = shell ? shell->shortcuts.count : 0;
    for (size_t i = 0; i < sc_n && pos + 640 < cap; ++i) {
        const CfShortcut *sc = &shell->shortcuts.items[i];
        char host[CF_HOST_MAX];
        if (!cf_shell_extract_host(sc->url, host, sizeof(host))) {
            snprintf(host, sizeof(host), "%s", sc->url);
        }
        pos += (size_t)snprintf(buf + pos, cap - pos, "<div class=\"sc-card\"><a class=\"sc-link\" href=\"");
        pos = append_html_esc(buf, pos, cap, sc->url);
        pos += (size_t)snprintf(buf + pos, cap - pos, "\">");
        pos = append_html_esc(buf, pos, cap, sc->title);
        pos += (size_t)snprintf(buf + pos, cap - pos, "</a><div class=\"sc-host\">");
        pos = append_html_esc(buf, pos, cap, host);
        pos += (size_t)snprintf(buf + pos, cap - pos, "</div></div>");
    }
    pos += (size_t)snprintf(buf + pos, cap - pos, "</div>");

    if (shell && shell->bookmark_count > 0 && pos + 512 < cap) {
        pos += (size_t)snprintf(buf + pos, cap - pos,
            "<div class=\"sec-head\">"
            "<div class=\"sec-title\">Favoritos</div>"
            "<a class=\"sec-act\" href=\"about:bookmarks\">Ver todos (%u)</a>"
            "</div><div class=\"fav-grid\">",
            (unsigned)shell->bookmark_count);
        size_t max_fav = shell->bookmark_count > 4 ? 4 : shell->bookmark_count;
        for (size_t i = 0; i < max_fav && pos + 512 < cap; ++i) {
            pos += (size_t)snprintf(buf + pos, cap - pos, "<div class=\"fav-card\"><a class=\"sc-link\" href=\"");
            pos = append_html_esc(buf, pos, cap, shell->bookmarks[i].url);
            pos += (size_t)snprintf(buf + pos, cap - pos, "\">");
            pos = append_html_esc(buf, pos, cap, shell->bookmarks[i].title);
            pos += (size_t)snprintf(buf + pos, cap - pos, "</a></div>");
        }
        pos += (size_t)snprintf(buf + pos, cap - pos, "</div>");
    }

    if (shell && shell->history.count > 0 && pos + 512 < cap) {
        size_t shown_rec = 0;
        for (size_t i = shell->history.count; i > 0 && shown_rec < 4; --i) {
            const CfHistoryEntry *he = &shell->history.items[i - 1];
            if (strncmp(he->url, "about:", 6) == 0) continue;
            if (shown_rec == 0) {
                pos += (size_t)snprintf(buf + pos, cap - pos,
                    "<div class=\"sec-head\">"
                    "<div class=\"sec-title\">Sites recentes</div>"
                    "<a class=\"sec-act\" href=\"about:history\">Ver histórico</a>"
                    "</div><div class=\"fav-grid\">");
            }
            pos += (size_t)snprintf(buf + pos, cap - pos, "<div class=\"fav-card\"><a class=\"sc-link\" href=\"");
            pos = append_html_esc(buf, pos, cap, he->url);
            pos += (size_t)snprintf(buf + pos, cap - pos, "\">");
            pos = append_html_esc(buf, pos, cap, he->title[0] ? he->title : he->url);
            pos += (size_t)snprintf(buf + pos, cap - pos, "</a></div>");
            shown_rec++;
        }
        if (shown_rec > 0) pos += (size_t)snprintf(buf + pos, cap - pos, "</div>");
    }
    pos += (size_t)snprintf(buf + pos, cap - pos, "</main></body></html>");

    out->http_status = 200;
    snprintf(out->final_url, sizeof(out->final_url), "about:home");
    snprintf(out->content_type, sizeof(out->content_type), "text/html; charset=utf-8");
    out->body = buf;
    out->body_len = pos;
    return true;
}

static bool build_shortcuts_html(CfBrowserShell *shell, const char *url, CfHttpResponse *out)
{
    if (shell) {
        char add_url[CF_URL_MAX], add_title[64], del_s[16], rst_s[8];
        if (extract_query_param(url, "reset", rst_s, sizeof(rst_s)) && strcmp(rst_s, "1") == 0) {
            cf_shortcuts_init_defaults(&shell->shortcuts);
        } else if (extract_query_param(url, "del", del_s, sizeof(del_s))) {
            int idx = atoi(del_s);
            if (idx >= 0) cf_shortcuts_remove(&shell->shortcuts, (size_t)idx);
        } else if (extract_query_param(url, "url", add_url, sizeof(add_url)) && add_url[0]) {
            extract_query_param(url, "title", add_title, sizeof(add_title));
            cf_shortcuts_add(&shell->shortcuts, add_title[0] ? add_title : add_url, add_url);
        }
    }

    size_t cap = 20480;
    char *buf = (char *)malloc(cap);
    if (!buf) return false;
    bool dark = (!shell || shell->settings.dark_theme);
    size_t pos = 0;
    pos += (size_t)snprintf(buf + pos, cap - pos,
        "<!DOCTYPE html><html><head><title>Personalizar Atalhos — CodeFable Navegador 360</title><style>"
        "body { background: %s; color: %s; } main { max-width: 900px; margin: 0 auto; padding: 14px; }"
        ".card { background: %s; border-color: %s; border-radius: 12px; padding: 16px; margin-top: 12px; }"
        ".row { display: flex; flex-direction: row; gap: 10px; align-items: center; }"
        ".item { display: flex; flex-direction: row; justify-content: space-between; align-items: center; padding: 8px; border-color: %s; border-radius: 8px; margin-top: 8px; }"
        "a { color: #60a5fa; } .del { color: #f87171; }"
        "</style></head><body><main>"
        "<div class=\"row\"><a href=\"about:home\">Voltar ao Início</a><h1>Personalizar Atalhos</h1></div>"
        "<div class=\"card\"><h2>Adicionar atalho</h2>"
        "<form action=\"about:shortcuts\" method=\"GET\" class=\"row\">"
        "<input name=\"title\" type=\"text\" placeholder=\"Nome (ex.: Wikipédia)\" />"
        "<input name=\"url\" type=\"text\" placeholder=\"Endereço (ex.: pt.wikipedia.org)\" />"
        "<button type=\"submit\">Adicionar</button>"
        "</form></div>"
        "<div class=\"card\"><h2>Atalhos ativos (%u / %u)</h2>",
        dark ? "#090f1e" : "#f1f5f9", dark ? "#f8fafc" : "#0f172a",
        dark ? "#111b30" : "#ffffff", dark ? "#1e293b" : "#cbd5e1",
        dark ? "#1e293b" : "#e2e8f0",
        (unsigned)(shell ? shell->shortcuts.count : 0u), (unsigned)CF_MAX_SHORTCUTS);

    if (shell) {
        for (size_t i = 0; i < shell->shortcuts.count && pos + 512 < cap; ++i) {
            pos += (size_t)snprintf(buf + pos, cap - pos, "<div class=\"item\"><a href=\"");
            pos = append_html_esc(buf, pos, cap, shell->shortcuts.items[i].url);
            pos += (size_t)snprintf(buf + pos, cap - pos, "\">");
            pos = append_html_esc(buf, pos, cap, shell->shortcuts.items[i].title);
            pos += (size_t)snprintf(buf + pos, cap - pos, "</a><a class=\"del\" href=\"about:shortcuts?del=%u\">Remover</a></div>", (unsigned)i);
        }
    }
    pos += (size_t)snprintf(buf + pos, cap - pos,
        "<p style=\"margin-top: 14px;\"><a href=\"about:shortcuts?reset=1\">Restaurar atalhos padrão</a></p>"
        "</div></main></body></html>");

    out->http_status = 200;
    snprintf(out->final_url, sizeof(out->final_url), "about:shortcuts");
    snprintf(out->content_type, sizeof(out->content_type), "text/html; charset=utf-8");
    out->body = buf;
    out->body_len = pos;
    return true;
}

static bool build_history_html(const CfBrowserShell *shell, const char *url, CfHttpResponse *out)
{
    size_t cap = 24576;
    char *buf = (char *)malloc(cap);
    if (!buf) return false;

    char query[128] = { 0 };
    const char *q = strstr(url, "q=");
    if (q) {
        snprintf(query, sizeof(query), "%.127s", q + 2);
        char *amp = strchr(query, '&');
        if (amp) *amp = '\0';
        url_decode_inplace(query);
    }

    bool dark = (!shell || shell->settings.dark_theme);
    size_t pos = 0;
    pos += (size_t)snprintf(buf + pos, cap - pos,
        "<!DOCTYPE html><html><head><title>Histórico — CodeFable Navegador 360</title><style>"
        "body { background: %s; color: %s; } main { max-width: 960px; margin: 0 auto; }"
        ".card { background: %s; padding: 14px; border-color: %s; border-radius: 12px; margin-top: 12px; }"
        ".row { display: flex; flex-direction: row; gap: 10px; align-items: center; }"
        "a { color: #60a5fa; } .meta { color: #94a3b8; font-size: 13px; }"
        "</style></head><body><main><h1>Histórico de Navegação</h1>"
        "<form method=\"GET\" action=\"about:history\" class=\"row\">"
        "<input name=\"q\" type=\"text\" value=\"%s\" placeholder=\"Pesquisar por título ou endereço...\" />"
        "<button type=\"submit\">Buscar</button>"
        "</form>",
        dark ? "#090f1e" : "#f1f5f9", dark ? "#f8fafc" : "#0f172a",
        dark ? "#111b30" : "#ffffff", dark ? "#1e293b" : "#cbd5e1", query);

    size_t hits[48];
    size_t n = shell ? cf_history_search(&shell->history, query, hits, 48) : 0;
    pos += (size_t)snprintf(buf + pos, cap - pos, "<div class=\"card\"><p class=\"meta\">%u resultado(s) encontrado(s)%s%s</p>",
                            (unsigned)n, query[0] ? " para: " : "", query);
    if (n == 0) {
        pos += (size_t)snprintf(buf + pos, cap - pos, "<p>Nenhuma pagina registrada ainda no historico.</p>");
    } else {
        for (size_t i = 0; i < n && pos + 640 < cap; ++i) {
            const CfHistoryEntry *e = &shell->history.items[hits[i]];
            pos += (size_t)snprintf(buf + pos, cap - pos, "<a href=\"");
            pos = append_html_esc(buf, pos, cap, e->url);
            pos += (size_t)snprintf(buf + pos, cap - pos, "\">");
            pos = append_html_esc(buf, pos, cap, e->title);
            pos += (size_t)snprintf(buf + pos, cap - pos, " (%ux)</a>", (unsigned)e->visit_count);
        }
    }
    pos += (size_t)snprintf(buf + pos, cap - pos, "</div></main></body></html>");

    out->http_status = 200;
    snprintf(out->final_url, sizeof(out->final_url), "%s", url);
    snprintf(out->content_type, sizeof(out->content_type), "text/html; charset=utf-8");
    out->body = buf;
    out->body_len = pos;
    return true;
}

static bool build_downloads_html(const CfBrowserShell *shell, CfHttpResponse *out)
{
    size_t cap = 16384;
    char *buf = (char *)malloc(cap);
    if (!buf) return false;
    bool dark = (!shell || shell->settings.dark_theme);
    size_t pos = 0;
    pos += (size_t)snprintf(buf + pos, cap - pos,
        "<!DOCTYPE html><html><head><title>Downloads - CodeFable 360</title><style>"
        "body { background: %s; color: %s; } main { max-width: 960px; margin: 0 auto; }"
        ".card { background: %s; padding: 14px; border-color: %s; border-radius: 12px; margin-top: 12px; }"
        ".meta { color: #94a3b8; font-size: 13px; }"
        "</style></head><body><main><h1>Gerenciador de Downloads</h1>"
        "<p class=\"meta\">Pasta destino (FATX seguro): %s</p>",
        dark ? "#090f1e" : "#f1f5f9", dark ? "#f8fafc" : "#0f172a",
        dark ? "#111b30" : "#ffffff", dark ? "#1e293b" : "#cbd5e1",
        shell ? shell->settings.downloads_dir : "game:\\Downloads");

    if (!shell || shell->downloads.count == 0) {
        pos += (size_t)snprintf(buf + pos, cap - pos, "<div class=\"card\"><p>Nenhum arquivo baixado ainda.</p></div>");
    } else {
        for (size_t i = shell->downloads.count; i > 0 && pos + 512 < cap; --i) {
            const CfDownloadEntry *e = &shell->downloads.items[i - 1];
            pos += (size_t)snprintf(buf + pos, cap - pos, "<div class=\"card\"><h3>");
            pos = append_html_esc(buf, pos, cap, e->filename);
            pos += (size_t)snprintf(buf + pos, cap - pos, "</h3><p class=\"meta\">Status: %s | Tamanho: %u bytes | Caminho: ",
                                    e->status == CF_DL_DONE ? "Concluido" : "Falhou",
                                    (unsigned)e->bytes_written);
            pos = append_html_esc(buf, pos, cap, e->dest_path);
            pos += (size_t)snprintf(buf + pos, cap - pos, "</p></div>");
        }
    }
    pos += (size_t)snprintf(buf + pos, cap - pos, "</main></body></html>");

    out->http_status = 200;
    snprintf(out->final_url, sizeof(out->final_url), "about:downloads");
    snprintf(out->content_type, sizeof(out->content_type), "text/html; charset=utf-8");
    out->body = buf;
    out->body_len = pos;
    return true;
}

static bool build_bookmarks_html(const CfBrowserShell *shell, CfHttpResponse *out)
{
    size_t cap = 16384;
    char *buf = (char *)malloc(cap);
    if (!buf) return false;
    bool dark = (!shell || shell->settings.dark_theme);
    size_t pos = 0;
    pos += (size_t)snprintf(buf + pos, cap - pos,
        "<!DOCTYPE html><html><head><title>Favoritos - CodeFable 360</title><style>"
        "body { background: %s; color: %s; } main { max-width: 960px; margin: 0 auto; }"
        ".card { background: %s; padding: 14px; border-color: %s; border-radius: 12px; margin-top: 12px; }"
        "a { color: #60a5fa; }"
        "</style></head><body><main><h1>Seus Favoritos</h1><div class=\"card\">",
        dark ? "#090f1e" : "#f1f5f9", dark ? "#f8fafc" : "#0f172a",
        dark ? "#111b30" : "#ffffff", dark ? "#1e293b" : "#cbd5e1");

    if (!shell || shell->bookmark_count == 0) {
        pos += (size_t)snprintf(buf + pos, cap - pos, "<p>Nenhum favorito salvo. Clique na estrela (*) na barra superior para salvar qualquer site.</p>");
    } else {
        for (size_t i = 0; i < shell->bookmark_count && pos + 640 < cap; ++i) {
            pos += (size_t)snprintf(buf + pos, cap - pos, "<a href=\"");
            pos = append_html_esc(buf, pos, cap, shell->bookmarks[i].url);
            pos += (size_t)snprintf(buf + pos, cap - pos, "\">");
            pos = append_html_esc(buf, pos, cap, shell->bookmarks[i].title);
            pos += (size_t)snprintf(buf + pos, cap - pos, "</a>");
        }
    }
    pos += (size_t)snprintf(buf + pos, cap - pos, "</div></main></body></html>");

    out->http_status = 200;
    snprintf(out->final_url, sizeof(out->final_url), "about:bookmarks");
    snprintf(out->content_type, sizeof(out->content_type), "text/html; charset=utf-8");
    out->body = buf;
    out->body_len = pos;
    return true;
}

static bool load_local_file(const char *url, CfHttpResponse *out)
{
    const char *rel = url + 7;
    while (*rel == '/') ++rel;

    char candidates[5][512];
    snprintf(candidates[0], sizeof(candidates[0]), "%s", rel);
    snprintf(candidates[1], sizeof(candidates[1]), "game:\\%s", rel);
    snprintf(candidates[2], sizeof(candidates[2]), "tests/fixtures/%s", rel);
    snprintf(candidates[3], sizeof(candidates[3]), "assets/%s", rel);
    snprintf(candidates[4], sizeof(candidates[4]), "/%s", rel);

    FILE *f = NULL;
    for (int i = 0; i < 5; ++i) {
        f = fopen(candidates[i], "rb");
        if (f) break;
    }
    if (!f) {
        out->error_cat = CF_ERR_NETWORK;
        snprintf(out->error_detail, sizeof(out->error_detail), "arquivo local nao encontrado");
        return false;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0 || (size_t)sz > CF_MAX_RESPONSE_BYTES) {
        fclose(f);
        out->error_cat = CF_ERR_OUT_OF_MEMORY;
        snprintf(out->error_detail, sizeof(out->error_detail), "arquivo excede limite seguro de 4 MiB");
        return false;
    }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        out->error_cat = CF_ERR_OUT_OF_MEMORY;
        snprintf(out->error_detail, sizeof(out->error_detail), "falha ao alocar memoria para arquivo local");
        return false;
    }
    size_t got = (sz > 0) ? fread(buf, 1, (size_t)sz, f) : 0;
    fclose(f);
    buf[got] = '\0';

    out->http_status = 200;
    snprintf(out->final_url, sizeof(out->final_url), "%s", url);
    snprintf(out->content_type, sizeof(out->content_type), "application/octet-stream");
    if (strstr(rel, ".html") || strstr(rel, ".htm")) snprintf(out->content_type, sizeof(out->content_type), "text/html; charset=utf-8");
    else if (strstr(rel, ".css")) snprintf(out->content_type, sizeof(out->content_type), "text/css; charset=utf-8");
    else if (strstr(rel, ".js")) snprintf(out->content_type, sizeof(out->content_type), "application/javascript; charset=utf-8");
    else if (strstr(rel, ".json")) snprintf(out->content_type, sizeof(out->content_type), "application/json; charset=utf-8");
    else if (strstr(rel, ".svg")) snprintf(out->content_type, sizeof(out->content_type), "image/svg+xml");
    else if (strstr(rel, ".wav")) snprintf(out->content_type, sizeof(out->content_type), "audio/wav");
    else if (strstr(rel, ".mp3")) snprintf(out->content_type, sizeof(out->content_type), "audio/mpeg");
    else if (strstr(rel, ".mpg") || strstr(rel, ".mpeg")) snprintf(out->content_type, sizeof(out->content_type), "video/mpeg");
    out->body = buf;
    out->body_len = got;
    return true;
}

#ifdef CF_ENABLE_LIBCURL
typedef struct {
    char *data;
    size_t len;
    size_t cap;
    bool overflow;
    const volatile bool *cancel_flag;
} CurlBuf;

static size_t curl_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata)
{
    CurlBuf *b = (CurlBuf *)userdata;
    if (b->cancel_flag && *b->cancel_flag) return 0;
    size_t add = size * nmemb;
    if (b->len + add > CF_MAX_RESPONSE_BYTES) {
        b->overflow = true;
        return 0;
    }
    if (b->len + add + 1 > b->cap) {
        size_t new_cap = b->cap ? b->cap * 2 : 16384;
        while (new_cap < b->len + add + 1) new_cap *= 2;
        if (new_cap > CF_MAX_RESPONSE_BYTES + 1) new_cap = CF_MAX_RESPONSE_BYTES + 1;
        char *nb = (char *)realloc(b->data, new_cap);
        if (!nb) {
            b->overflow = true;
            return 0;
        }
        b->data = nb;
        b->cap = new_cap;
    }
    memcpy(b->data + b->len, ptr, add);
    b->len += add;
    b->data[b->len] = '\0';
    return add;
}

static size_t curl_header_cb(char *ptr, size_t size, size_t nmemb, void *userdata)
{
    CurlBuf *b = (CurlBuf *)userdata;
    size_t add = size * nmemb;
    if (b->len + add + 1 <= b->cap) {
        memcpy(b->data + b->len, ptr, add);
        b->len += add;
        b->data[b->len] = '\0';
    }
    return add;
}

static int curl_xfer_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow,
                        curl_off_t ultotal, curl_off_t ulnow)
{
    (void)dltotal; (void)dlnow; (void)ultotal; (void)ulnow;
    const volatile bool *cancel = (const volatile bool *)clientp;
    return (cancel && *cancel) ? 1 : 0;
}

static void extract_header_value(const char *raw_hdrs, const char *name, char *out, size_t cap)
{
    if (!raw_hdrs || !name || !out || cap == 0) return;
    out[0] = '\0';
    size_t nlen = strlen(name);
    const char *p = raw_hdrs;
    while (*p) {
        const char *eol = strpbrk(p, "\r\n");
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        if (len > nlen + 1) {
            bool match = true;
            for (size_t i = 0; i < nlen; ++i) {
                if (tolower((unsigned char)p[i]) != tolower((unsigned char)name[i])) { match = false; break; }
            }
            if (match && p[nlen] == ':') {
                const char *v = p + nlen + 1;
                while (v < p + len && isspace((unsigned char)*v)) ++v;
                size_t vl = (size_t)((p + len) - v);
                if (vl >= cap) vl = cap - 1;
                memcpy(out, v, vl);
                out[vl] = '\0';
            }
        }
        if (!eol) break;
        p = eol;
        while (*p == '\r' || *p == '\n') ++p;
    }
}

static void ingest_set_cookies(CfBrowserShell *shell, const char *url, bool incognito, const char *raw_hdrs)
{
    if (!shell || !url || !raw_hdrs || incognito) return;
    char host[CF_HOST_MAX];
    if (!cf_shell_extract_host(url, host, sizeof(host))) return;
    bool is_https = (strncmp(url, "https://", 8) == 0);
    int64_t now = (int64_t)time(NULL);

    const char *p = raw_hdrs;
    while (*p) {
        const char *eol = strpbrk(p, "\r\n");
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        if (len > 11 &&
            tolower((unsigned char)p[0]) == 's' && tolower((unsigned char)p[1]) == 'e' &&
            tolower((unsigned char)p[2]) == 't' && p[3] == '-' &&
            tolower((unsigned char)p[4]) == 'c' && tolower((unsigned char)p[5]) == 'o' &&
            tolower((unsigned char)p[6]) == 'o' && tolower((unsigned char)p[7]) == 'k' &&
            tolower((unsigned char)p[8]) == 'i' && tolower((unsigned char)p[9]) == 'e' &&
            p[10] == ':') {
            char val[512];
            size_t vlen = len - 11;
            if (vlen >= sizeof(val)) vlen = sizeof(val) - 1;
            memcpy(val, p + 11, vlen);
            val[vlen] = '\0';
            cf_cookies_set(&shell->cookies, host, "/", is_https, false, incognito, val, now);
        }
        if (!eol) break;
        p = eol;
        while (*p == '\r' || *p == '\n') ++p;
    }
}
#endif

bool cf_net_fetch_ex(CfBrowserShell *shell, const CfHttpRequest *req, const char *ca_bundle_path,
                     CfHttpResponse *out_resp)
{
    if (!out_resp) return false;
    memset(out_resp, 0, sizeof(*out_resp));
    const char *url = (req && req->url) ? req->url : NULL;
    const char *method = (req && req->method && req->method[0]) ? req->method : "GET";
    bool is_get = (strcmp(method, "GET") == 0);

    if (req && req->cancel_flag && *req->cancel_flag) {
        out_resp->cancelled = true;
        return false;
    }

    if (!url || !url[0] || strncmp(url, "about:home", 10) == 0) {
        pthread_mutex_lock(&g_net_shell_lock);
        bool ok = build_home_html(shell, url, out_resp);
        pthread_mutex_unlock(&g_net_shell_lock);
        return ok;
    }
    if (strncmp(url, "about:search", 12) == 0) {
        char q[CF_URL_MAX];
        if (extract_query_param(url, "q", q, sizeof(q)) && q[0]) {
            char resolved[CF_URL_MAX];
            cf_shell_resolve_omnibox(shell, q, resolved, sizeof(resolved));
            CfHttpRequest fwd;
            memset(&fwd, 0, sizeof(fwd));
            fwd.method = "GET";
            fwd.url = resolved;
            fwd.cancel_flag = req ? req->cancel_flag : NULL;
            return cf_net_fetch_ex(shell, &fwd, ca_bundle_path, out_resp);
        }
        pthread_mutex_lock(&g_net_shell_lock);
        bool ok = build_home_html(shell, "about:home", out_resp);
        pthread_mutex_unlock(&g_net_shell_lock);
        return ok;
    }
    if (strncmp(url, "about:shortcuts", 15) == 0) {
        pthread_mutex_lock(&g_net_shell_lock);
        bool ok = build_shortcuts_html(shell, url, out_resp);
        pthread_mutex_unlock(&g_net_shell_lock);
        return ok;
    }
    if (strncmp(url, "about:history", 13) == 0) {
        pthread_mutex_lock(&g_net_shell_lock);
        bool ok = build_history_html(shell, url, out_resp);
        pthread_mutex_unlock(&g_net_shell_lock);
        return ok;
    }
    if (strcmp(url, "about:downloads") == 0) {
        pthread_mutex_lock(&g_net_shell_lock);
        bool ok = build_downloads_html(shell, out_resp);
        pthread_mutex_unlock(&g_net_shell_lock);
        return ok;
    }
    if (strcmp(url, "about:bookmarks") == 0) {
        pthread_mutex_lock(&g_net_shell_lock);
        bool ok = build_bookmarks_html(shell, out_resp);
        pthread_mutex_unlock(&g_net_shell_lock);
        return ok;
    }
    if (strncmp(url, "file://", 7) == 0) {
        bool ok = load_local_file(url, out_resp);
        if (ok && !(req && req->is_subresource) &&
            cf_pdf_is_document(out_resp->content_type, out_resp->final_url,
                               (const uint8_t *)out_resp->body, out_resp->body_len)) {
            bool dark = (!shell || shell->settings.dark_theme);
            char *phtml = cf_pdf_render_to_html((const uint8_t *)out_resp->body, out_resp->body_len,
                                                out_resp->final_url, dark, NULL);
            if (phtml) {
                free(out_resp->body);
                out_resp->body = phtml;
                out_resp->body_len = strlen(phtml);
                snprintf(out_resp->content_type, sizeof(out_resp->content_type), "text/html; charset=utf-8");
            }
        }
        return ok;
    }

    bool incognito = false;
    if (shell) {
        pthread_mutex_lock(&g_net_shell_lock);
        const CfTab *tab = cf_tabs_active(&shell->tabs);
        incognito = tab ? tab->incognito : false;
        if (is_get && !(req && req->extra_headers && req->extra_headers[0])) {
            const uint8_t *cached = NULL;
            size_t cached_len = 0;
            int cached_status = 0;
            const char *cached_mime = NULL;
            if (cf_cache_get(&shell->cache, "default", incognito, url,
                             &cached, &cached_len, &cached_status, &cached_mime)) {
                char *copy = (char *)malloc(cached_len + 1);
                if (copy) {
                    memcpy(copy, cached, cached_len);
                    copy[cached_len] = '\0';
                    out_resp->http_status = cached_status;
                    out_resp->body = copy;
                    out_resp->body_len = cached_len;
                    out_resp->from_cache = true;
                    snprintf(out_resp->final_url, sizeof(out_resp->final_url), "%s", url);
                    snprintf(out_resp->content_type, sizeof(out_resp->content_type), "%s",
                             cached_mime ? cached_mime : "text/html");
                    pthread_mutex_unlock(&g_net_shell_lock);
                    return true;
                }
            }
        }
        pthread_mutex_unlock(&g_net_shell_lock);
    }

#ifdef CF_ENABLE_LIBCURL
    CURL *curl = curl_easy_init();
    if (!curl) {
        out_resp->error_cat = CF_ERR_OUT_OF_MEMORY;
        snprintf(out_resp->error_detail, sizeof(out_resp->error_detail), "falha ao iniciar cliente HTTP");
        return false;
    }

    CurlBuf body_buf = { .data = NULL, .len = 0, .cap = 0, .overflow = false,
                         .cancel_flag = req ? req->cancel_flag : NULL };
    char raw_hdrs[8192];
    raw_hdrs[0] = '\0';
    CurlBuf hdr_buf = { .data = raw_hdrs, .len = 0, .cap = sizeof(raw_hdrs), .overflow = false, .cancel_flag = NULL };

    char host[CF_HOST_MAX];
    CfUserAgentMode ua_mode = CF_UA_DESKTOP;
    char cookie_hdr[2048];
    cookie_hdr[0] = '\0';

    if (shell) {
        pthread_mutex_lock(&g_net_shell_lock);
        if (cf_shell_extract_host(url, host, sizeof(host))) {
            ua_mode = cf_shell_get_site_ua(shell, host);
            cf_cookies_build_header(&shell->cookies, host, "/",
                                    strncmp(url, "https://", 8) == 0,
                                    false, incognito, (int64_t)time(NULL),
                                    cookie_hdr, sizeof(cookie_hdr));
        }
        pthread_mutex_unlock(&g_net_shell_lock);
    }

    const char *ua = (ua_mode == CF_UA_MOBILE)
        ? "Mozilla/5.0 (Linux; Android 13) AppleWebKit/537.36 (KHTML, like Gecko) CodeFableNavegador360/1.0 Mobile"
        : "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) CodeFableNavegador360/1.0";

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, ua);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 12L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 25L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    if (ca_bundle_path && ca_bundle_path[0]) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, ca_bundle_path);
    }
    if (req && req->cancel_flag) {
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curl_xfer_cb);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, (void *)req->cancel_flag);
    }
    if (cookie_hdr[0]) curl_easy_setopt(curl, CURLOPT_COOKIE, cookie_hdr);

    struct curl_slist *req_hdrs = NULL;
    if (!is_get) {
        if (strcmp(method, "POST") == 0) curl_easy_setopt(curl, CURLOPT_POST, 1L);
        else curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
        if (req->post_body) {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req->post_body);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)req->post_body_len);
        }
        if (req->content_type && req->content_type[0]) {
            char cth[192];
            snprintf(cth, sizeof(cth), "Content-Type: %s", req->content_type);
            req_hdrs = curl_slist_append(req_hdrs, cth);
        }
    }
    if (req && req->extra_headers && req->extra_headers[0]) {
        const char *hp = req->extra_headers;
        while (*hp) {
            const char *nl = strchr(hp, '\n');
            size_t hl = nl ? (size_t)(nl - hp) : strlen(hp);
            if (hl > 2 && hl < 256) {
                char line[256];
                memcpy(line, hp, hl);
                line[hl] = '\0';
                req_hdrs = curl_slist_append(req_hdrs, line);
            }
            if (!nl) break;
            hp = nl + 1;
        }
    }
    if (req_hdrs) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, req_hdrs);

    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body_buf);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, curl_header_cb);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &hdr_buf);

    CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    const char *eff_url = NULL;
    const char *ctype = NULL;
    char eff_url_buf[CF_URL_MAX];
    char ctype_buf[128];
    eff_url_buf[0] = '\0';
    ctype_buf[0] = '\0';
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &eff_url);
    curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &ctype);
    if (eff_url && eff_url[0]) {
        snprintf(eff_url_buf, sizeof(eff_url_buf), "%s", eff_url);
    }
    if (ctype && ctype[0]) {
        snprintf(ctype_buf, sizeof(ctype_buf), "%s", ctype);
    }
    if (req_hdrs) curl_slist_free_all(req_hdrs);
    curl_easy_cleanup(curl);

    if (rc != CURLE_OK) {
        free(body_buf.data);
        if ((req && req->cancel_flag && *req->cancel_flag) || rc == CURLE_ABORTED_BY_CALLBACK) {
            out_resp->cancelled = true;
            return false;
        }
        if (body_buf.overflow) {
            out_resp->error_cat = CF_ERR_OUT_OF_MEMORY;
            snprintf(out_resp->error_detail, sizeof(out_resp->error_detail), "recurso excede limite seguro de 4 MiB");
        } else if (rc == CURLE_PEER_FAILED_VERIFICATION || rc == CURLE_SSL_CACERT_BADFILE ||
                   rc == CURLE_SSL_CERTPROBLEM || rc == CURLE_SSL_CONNECT_ERROR) {
            out_resp->error_cat = CF_ERR_TLS_CERT;
            snprintf(out_resp->error_detail, sizeof(out_resp->error_detail),
                     "certificado HTTPS rejeitado ou relogio do console incorreto (curl=%d)", (int)rc);
        } else {
            out_resp->error_cat = CF_ERR_NETWORK;
            snprintf(out_resp->error_detail, sizeof(out_resp->error_detail),
                     "falha de conexao ou DNS (curl=%d)", (int)rc);
        }
        return false;
    }

    out_resp->http_status = (int)status;
    out_resp->body = body_buf.data ? body_buf.data : strdup("");
    out_resp->body_len = body_buf.len;
    snprintf(out_resp->final_url, sizeof(out_resp->final_url), "%s", eff_url_buf[0] ? eff_url_buf : url);
    snprintf(out_resp->content_type, sizeof(out_resp->content_type), "%s", ctype_buf[0] ? ctype_buf : "text/html");
    extract_header_value(raw_hdrs, "Content-Security-Policy", out_resp->csp_header, sizeof(out_resp->csp_header));
    extract_header_value(raw_hdrs, "Access-Control-Allow-Origin", out_resp->acao_header, sizeof(out_resp->acao_header));

    if (!(req && req->is_subresource) && status == 200 && out_resp->body && out_resp->body_len > 0 &&
        cf_pdf_is_document(out_resp->content_type, out_resp->final_url,
                           (const uint8_t *)out_resp->body, out_resp->body_len)) {
        bool dark = (!shell || shell->settings.dark_theme);
        char *phtml = cf_pdf_render_to_html((const uint8_t *)out_resp->body, out_resp->body_len,
                                            out_resp->final_url, dark, NULL);
        if (phtml) {
            free(out_resp->body);
            out_resp->body = phtml;
            out_resp->body_len = strlen(phtml);
            snprintf(out_resp->content_type, sizeof(out_resp->content_type), "text/html; charset=utf-8");
        }
    }

    if (shell) {
        pthread_mutex_lock(&g_net_shell_lock);
        ingest_set_cookies(shell, out_resp->final_url, incognito, raw_hdrs);

        if (!(req && req->is_subresource) && status == 200 && out_resp->body && out_resp->body_len > 0) {
            char dl_name[CF_DL_NAME_MAX];
            if (cf_downloads_should_save_as_file(out_resp->content_type, raw_hdrs, out_resp->final_url, dl_name)) {
                if (cf_downloads_save_buffer(&shell->downloads, shell->settings.downloads_dir, dl_name,
                                             (const uint8_t *)out_resp->body, out_resp->body_len,
                                             out_resp->download_path, sizeof(out_resp->download_path))) {
                    out_resp->saved_as_download = true;
                }
            }
        }

        if (is_get && status == 200 && out_resp->body && out_resp->body_len > 0 && !out_resp->saved_as_download) {
            CfCachePutRequest put = {
                .method = "GET",
                .status_code = (int)status,
                .profile_id = "default",
                .is_incognito = incognito,
                .request_has_authorization = false,
                .raw_response_headers = raw_hdrs,
                .url = out_resp->final_url,
                .mime = out_resp->content_type,
                .body = (const uint8_t *)out_resp->body,
                .body_len = out_resp->body_len
            };
            cf_cache_put(&shell->cache, &put);
        }
        pthread_mutex_unlock(&g_net_shell_lock);
    }
    return true;
#else
    (void)ca_bundle_path;
    out_resp->error_cat = CF_ERR_NETWORK;
    snprintf(out_resp->error_detail, sizeof(out_resp->error_detail), "build sem libcurl habilitado");
    return false;
#endif
}

bool cf_net_fetch(CfBrowserShell *shell, const char *url, const char *ca_bundle_path,
                  CfHttpResponse *out_resp)
{
    CfHttpRequest req;
    memset(&req, 0, sizeof(req));
    req.method = "GET";
    req.url = url;
    return cf_net_fetch_ex(shell, &req, ca_bundle_path, out_resp);
}
