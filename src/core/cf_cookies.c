#include "cf_cookies.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy_lower(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    size_t i = 0;
    for (; src && src[i] && i + 1 < cap; ++i) {
        dst[i] = (char)tolower((unsigned char)src[i]);
    }
    dst[i] = '\0';
}

static void trim_str(char *s)
{
    if (!s) return;
    char *p = s;
    while (*p && isspace((unsigned char)*p)) ++p;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) s[--len] = '\0';
}

static bool domain_matches(const char *cookie_domain, const char *req_host)
{
    if (!cookie_domain || !req_host || !cookie_domain[0] || !req_host[0]) return false;
    const char *cd = (cookie_domain[0] == '.') ? cookie_domain + 1 : cookie_domain;
    char h[CF_COOKIE_DOMAIN_MAX];
    copy_lower(h, sizeof(h), req_host);
    size_t clen = strlen(cd);
    size_t hlen = strlen(h);
    if (hlen == clen) return strcmp(h, cd) == 0;
    if (hlen > clen && h[hlen - clen - 1] == '.' && strcmp(h + hlen - clen, cd) == 0) return true;
    return false;
}

static bool path_matches(const char *cookie_path, const char *req_path)
{
    const char *cp = (cookie_path && cookie_path[0]) ? cookie_path : "/";
    const char *rp = (req_path && req_path[0]) ? req_path : "/";
    size_t clen = strlen(cp);
    if (strncmp(rp, cp, clen) != 0) return false;
    if (cp[clen - 1] == '/') return true;
    return rp[clen] == '\0' || rp[clen] == '/';
}

void cf_cookies_init(CfCookieJar *jar)
{
    if (!jar) return;
    memset(jar, 0, sizeof(*jar));
}

void cf_cookies_clear(CfCookieJar *jar)
{
    if (!jar) return;
    memset(jar, 0, sizeof(*jar));
}

bool cf_cookies_set(CfCookieJar *jar, const char *req_host, const char *req_path,
                    bool is_https, bool from_js, bool incognito,
                    const char *set_cookie_line, int64_t now_epoch)
{
    if (!jar || !req_host || !req_host[0] || !set_cookie_line || !set_cookie_line[0]) return false;
    if (incognito) return false;

    char line[512];
    snprintf(line, sizeof(line), "%s", set_cookie_line);

    char *semi = strchr(line, ';');
    char *attrs = NULL;
    if (semi) {
        *semi = '\0';
        attrs = semi + 1;
    }

    char *eq = strchr(line, '=');
    if (!eq) return false;
    *eq = '\0';
    char name[CF_COOKIE_NAME_MAX], val[CF_COOKIE_VAL_MAX];
    snprintf(name, sizeof(name), "%.63s", line);
    snprintf(val, sizeof(val), "%.255s", eq + 1);
    trim_str(name);
    trim_str(val);
    if (!name[0]) return false;

    char domain[CF_COOKIE_DOMAIN_MAX];
    copy_lower(domain, sizeof(domain), req_host);
    char path[CF_COOKIE_PATH_MAX];
    snprintf(path, sizeof(path), "%s", (req_path && req_path[0]) ? req_path : "/");
    bool secure = false;
    bool http_only = false;
    bool persistent = false;
    int64_t expires = 0;
    bool delete_now = false;

    while (attrs && *attrs) {
        char *next = strchr(attrs, ';');
        if (next) *next = '\0';
        trim_str(attrs);
        char *aeq = strchr(attrs, '=');
        if (aeq) {
            *aeq = '\0';
            char ak[48], av[160];
            copy_lower(ak, sizeof(ak), attrs);
            snprintf(av, sizeof(av), "%s", aeq + 1);
            trim_str(ak);
            trim_str(av);
            if (strcmp(ak, "domain") == 0 && av[0]) {
                char cand[CF_COOKIE_DOMAIN_MAX];
                copy_lower(cand, sizeof(cand), av[0] == '.' ? av + 1 : av);
                if (domain_matches(cand, req_host)) {
                    snprintf(domain, sizeof(domain), "%s", cand);
                }
            } else if (strcmp(ak, "path") == 0 && av[0]) {
                snprintf(path, sizeof(path), "%.127s", av);
            } else if (strcmp(ak, "max-age") == 0) {
                long long ma = strtoll(av, NULL, 10);
                if (ma <= 0) {
                    delete_now = true;
                } else {
                    persistent = true;
                    expires = (now_epoch > 0 ? now_epoch : 1700000000LL) + (int64_t)ma;
                }
            }
        } else {
            char ak[48];
            copy_lower(ak, sizeof(ak), attrs);
            if (strcmp(ak, "secure") == 0) secure = true;
            else if (strcmp(ak, "httponly") == 0) http_only = true;
        }
        attrs = next ? (next + 1) : NULL;
    }

    if (secure && !is_https) return false;
    if (from_js && http_only) http_only = false; /* JS nao pode criar HttpOnly */

    /* Procura existente para substituir ou remover */
    int free_idx = -1;
    for (size_t i = 0; i < CF_MAX_COOKIES; ++i) {
        if (!jar->items[i].in_use) {
            if (free_idx < 0) free_idx = (int)i;
            continue;
        }
        if (strcmp(jar->items[i].domain, domain) == 0 &&
            strcmp(jar->items[i].path, path) == 0 &&
            strcmp(jar->items[i].name, name) == 0) {
            if (from_js && jar->items[i].http_only) return false; /* JS nao sobrescreve HttpOnly */
            if (delete_now) {
                memset(&jar->items[i], 0, sizeof(CfCookie));
                if (jar->count > 0) jar->count--;
                return true;
            }
            free_idx = (int)i;
            break;
        }
    }

    if (delete_now) return true;
    if (free_idx < 0) free_idx = 0; /* substitui o slot 0 se cheio */

    bool was_used = jar->items[free_idx].in_use;
    CfCookie *c = &jar->items[free_idx];
    memset(c, 0, sizeof(*c));
    c->in_use = true;
    snprintf(c->domain, sizeof(c->domain), "%s", domain);
    snprintf(c->path, sizeof(c->path), "%s", path);
    snprintf(c->name, sizeof(c->name), "%s", name);
    snprintf(c->value, sizeof(c->value), "%s", val);
    c->secure = secure;
    c->http_only = http_only;
    c->persistent = persistent;
    c->expires_epoch = expires;
    if (!was_used) jar->count++;
    return true;
}

size_t cf_cookies_build_header(const CfCookieJar *jar, const char *req_host, const char *req_path,
                               bool is_https, bool for_js, bool incognito,
                               int64_t now_epoch, char *out, size_t out_cap)
{
    if (!out || out_cap == 0) return 0;
    out[0] = '\0';
    if (!jar || !req_host || !req_host[0] || incognito) return 0;

    size_t pos = 0;
    for (size_t i = 0; i < CF_MAX_COOKIES; ++i) {
        const CfCookie *c = &jar->items[i];
        if (!c->in_use) continue;
        if (c->secure && !is_https) continue;
        if (for_js && c->http_only) continue;
        if (c->persistent && c->expires_epoch > 0 && now_epoch > 0 && now_epoch > c->expires_epoch) continue;
        if (!domain_matches(c->domain, req_host)) continue;
        if (!path_matches(c->path, req_path)) continue;

        int n = snprintf(out + pos, out_cap - pos, "%s%s=%s",
                         pos > 0 ? "; " : "", c->name, c->value);
        if (n < 0 || (size_t)n >= out_cap - pos) break;
        pos += (size_t)n;
    }
    return pos;
}

bool cf_cookies_save(const CfCookieJar *jar, const char *file_path)
{
    if (!jar || !file_path) return false;
    FILE *f = fopen(file_path, "wb");
    if (!f) return false;
    fprintf(f, "# CodeFable Navegador 360 - Cookies\n");
    for (size_t i = 0; i < CF_MAX_COOKIES; ++i) {
        const CfCookie *c = &jar->items[i];
        if (!c->in_use || !c->persistent) continue;
        fprintf(f, "%s\t%s\t%s\t%s\t%d\t%d\t%lld\n",
                c->domain, c->path, c->name, c->value,
                c->secure ? 1 : 0, c->http_only ? 1 : 0, (long long)c->expires_epoch);
    }
    fclose(f);
    return true;
}

bool cf_cookies_load(CfCookieJar *jar, const char *file_path)
{
    if (!jar || !file_path) return false;
    FILE *f = fopen(file_path, "rb");
    if (!f) return false;
    cf_cookies_clear(jar);
    char line[768];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\r' || line[0] == '\n') continue;
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char *p1 = strchr(line, '\t'); if (!p1) continue; *p1++ = '\0';
        char *p2 = strchr(p1, '\t');   if (!p2) continue; *p2++ = '\0';
        char *p3 = strchr(p2, '\t');   if (!p3) continue; *p3++ = '\0';
        char *p4 = strchr(p3, '\t');   if (!p4) continue; *p4++ = '\0';
        char *p5 = strchr(p4, '\t');   if (!p5) continue; *p5++ = '\0';
        char *p6 = strchr(p5, '\t');   if (!p6) continue; *p6++ = '\0';

        if (jar->count >= CF_MAX_COOKIES) break;
        CfCookie *c = &jar->items[jar->count++];
        memset(c, 0, sizeof(*c));
        c->in_use = true;
        c->persistent = true;
        snprintf(c->domain, sizeof(c->domain), "%.127s", line);
        snprintf(c->path, sizeof(c->path), "%.127s", p1);
        snprintf(c->name, sizeof(c->name), "%.63s", p2);
        snprintf(c->value, sizeof(c->value), "%.255s", p3);
        c->secure = (atoi(p4) != 0);
        c->http_only = (atoi(p5) != 0);
        c->expires_epoch = (int64_t)strtoll(p6, NULL, 10);
    }
    fclose(f);
    return true;
}
