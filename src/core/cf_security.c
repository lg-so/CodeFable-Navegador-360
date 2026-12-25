#include "cf_security.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static void trim_ws(char *s)
{
    if (!s) return;
    char *p = s;
    while (*p && isspace((unsigned char)*p)) ++p;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t l = strlen(s);
    while (l > 0 && isspace((unsigned char)s[l - 1])) s[--l] = '\0';
}

static bool extract_origin_local(const char *url, char *out, size_t cap)
{
    if (!url || !out || cap == 0) return false;
    out[0] = '\0';
    const char *sep = strstr(url, "://");
    if (!sep) return false;
    const char *host = sep + 3;
    const char *slash = strchr(host, '/');
    size_t len = slash ? (size_t)(slash - url) : strlen(url);
    if (len >= cap) len = cap - 1;
    for (size_t i = 0; i < len; ++i) out[i] = (char)tolower((unsigned char)url[i]);
    out[len] = '\0';
    return len > 0;
}

static bool extract_host_local(const char *url, char *out, size_t cap)
{
    if (!url || !out || cap == 0) return false;
    out[0] = '\0';
    const char *sep = strstr(url, "://");
    if (!sep) return false;
    const char *h = sep + 3;
    size_t i = 0;
    while (h[i] && h[i] != '/' && h[i] != ':' && h[i] != '?' && i + 1 < cap) {
        out[i] = (char)tolower((unsigned char)h[i]);
        ++i;
    }
    out[i] = '\0';
    return i > 0;
}

void cf_security_init(CfSecurityPolicy *pol)
{
    if (!pol) return;
    memset(pol, 0, sizeof(*pol));
}

void cf_security_parse_csp(CfSecurityPolicy *pol, const char *csp_header)
{
    if (!pol || !csp_header || !csp_header[0]) return;
    pol->has_csp = true;
    const char *p = csp_header;
    while (*p) {
        const char *semi = strchr(p, ';');
        size_t len = semi ? (size_t)(semi - p) : strlen(p);
        char dir[320];
        if (len >= sizeof(dir)) len = sizeof(dir) - 1;
        memcpy(dir, p, len);
        dir[len] = '\0';
        trim_ws(dir);

        char *sp = dir;
        while (*sp && !isspace((unsigned char)*sp)) ++sp;
        if (*sp) {
            *sp++ = '\0';
            trim_ws(sp);
            for (char *c = dir; *c; ++c) *c = (char)tolower((unsigned char)*c);
            if (strcmp(dir, "default-src") == 0) snprintf(pol->default_src, sizeof(pol->default_src), "%.255s", sp);
            else if (strcmp(dir, "script-src") == 0) snprintf(pol->script_src, sizeof(pol->script_src), "%.255s", sp);
            else if (strcmp(dir, "style-src") == 0) snprintf(pol->style_src, sizeof(pol->style_src), "%.255s", sp);
            else if (strcmp(dir, "img-src") == 0) snprintf(pol->img_src, sizeof(pol->img_src), "%.255s", sp);
            else if (strcmp(dir, "connect-src") == 0) snprintf(pol->connect_src, sizeof(pol->connect_src), "%.255s", sp);
        }
        if (!semi) break;
        p = semi + 1;
    }
}

bool cf_security_same_origin(const char *url_a, const char *url_b)
{
    char oa[256], ob[256];
    if (!extract_origin_local(url_a, oa, sizeof(oa))) return false;
    if (!extract_origin_local(url_b, ob, sizeof(ob))) return false;
    return strcmp(oa, ob) == 0;
}

bool cf_security_is_blocked_mixed_content(CfSecurityPolicy *pol, const char *page_url,
                                          const char *target_url, CfResourceKind kind)
{
    if (!page_url || !target_url) return false;
    if (strncmp(page_url, "https://", 8) != 0) return false;
    bool insecure = (strncmp(target_url, "http://", 7) == 0 || strncmp(target_url, "ws://", 5) == 0);
    if (!insecure) return false;
    /* Conteudo misto ativo (scripts, folhas de estilo, fetch/XHR/WebSocket) e bloqueado. */
    if (kind == CF_RES_SCRIPT || kind == CF_RES_STYLE || kind == CF_RES_CONNECT) {
        if (pol) pol->blocked_mixed_count++;
        return true;
    }
    return false;
}

static bool token_matches_target(const char *tok, const char *page_url, const char *target_url, bool is_inline)
{
    if (!tok || !tok[0]) return false;
    if (strcmp(tok, "*") == 0) return !is_inline;
    if (strcmp(tok, "'none'") == 0) return false;
    if (strcmp(tok, "'unsafe-inline'") == 0) return is_inline;
    if (is_inline) return false;
    if (strcmp(tok, "'self'") == 0) return cf_security_same_origin(page_url, target_url);
    if (strcmp(tok, "https:") == 0) return strncmp(target_url, "https://", 8) == 0 || strncmp(target_url, "wss://", 6) == 0;
    if (strcmp(tok, "data:") == 0) return strncmp(target_url, "data:", 5) == 0;

    char thost[128];
    if (!extract_host_local(target_url, thost, sizeof(thost))) return false;
    if (strncmp(tok, "*.", 2) == 0) {
        const char *suf = tok + 2;
        size_t tl = strlen(thost), sl = strlen(suf);
        if (tl == sl && strcmp(thost, suf) == 0) return true;
        if (tl > sl && thost[tl - sl - 1] == '.' && strcmp(thost + tl - sl, suf) == 0) return true;
        return false;
    }
    if (strstr(tok, "://") != NULL) {
        return strncmp(target_url, tok, strlen(tok)) == 0;
    }
    return strcmp(thost, tok) == 0;
}

bool cf_security_csp_allows(CfSecurityPolicy *pol, const char *page_url,
                            const char *target_url, CfResourceKind kind, bool is_inline)
{
    if (!pol || !pol->has_csp) return true;
    const char *rule = NULL;
    if (kind == CF_RES_SCRIPT && pol->script_src[0]) rule = pol->script_src;
    else if (kind == CF_RES_STYLE && pol->style_src[0]) rule = pol->style_src;
    else if (kind == CF_RES_IMAGE && pol->img_src[0]) rule = pol->img_src;
    else if (kind == CF_RES_CONNECT && pol->connect_src[0]) rule = pol->connect_src;
    else if (pol->default_src[0]) rule = pol->default_src;

    if (!rule || !rule[0]) return true;

    char copy[256];
    snprintf(copy, sizeof(copy), "%s", rule);
    char *p = copy;
    while (*p) {
        while (*p && isspace((unsigned char)*p)) ++p;
        if (!*p) break;
        char *t0 = p;
        while (*p && !isspace((unsigned char)*p)) ++p;
        char saved = *p;
        *p = '\0';
        if (token_matches_target(t0, page_url, target_url ? target_url : "", is_inline)) {
            return true;
        }
        *p = saved;
    }
    pol->blocked_csp_count++;
    return false;
}

bool cf_security_cors_allows(CfSecurityPolicy *pol, const char *page_origin,
                             const char *target_url, const char *acao_header)
{
    if (!target_url || strncmp(target_url, "file://", 7) == 0 || strncmp(target_url, "about:", 6) == 0) {
        return true;
    }
    if (page_origin && cf_security_same_origin(page_origin, target_url)) {
        return true;
    }
    if (acao_header && acao_header[0]) {
        char val[256];
        snprintf(val, sizeof(val), "%s", acao_header);
        trim_ws(val);
        if (strcmp(val, "*") == 0) return true;
        if (page_origin) {
            const char *a = val, *b = page_origin;
            bool match = true;
            while (*a && *b) {
                if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) { match = false; break; }
                ++a; ++b;
            }
            if (match && *a == '\0' && *b == '\0') return true;
        }
    }
    if (pol) pol->blocked_cors_count++;
    return false;
}
