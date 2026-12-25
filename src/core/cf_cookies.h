#ifndef CF_COOKIES_H
#define CF_COOKIES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CF_MAX_COOKIES 128
#define CF_COOKIE_DOMAIN_MAX 128
#define CF_COOKIE_PATH_MAX 128
#define CF_COOKIE_NAME_MAX 64
#define CF_COOKIE_VAL_MAX 256

typedef struct {
    bool in_use;
    char domain[CF_COOKIE_DOMAIN_MAX];
    char path[CF_COOKIE_PATH_MAX];
    char name[CF_COOKIE_NAME_MAX];
    char value[CF_COOKIE_VAL_MAX];
    bool secure;
    bool http_only;
    bool persistent;
    int64_t expires_epoch; /* 0 = sessao */
} CfCookie;

typedef struct {
    CfCookie items[CF_MAX_COOKIES];
    size_t count;
} CfCookieJar;

void cf_cookies_init(CfCookieJar *jar);
void cf_cookies_clear(CfCookieJar *jar);

/* Analisa cabecalho Set-Cookie HTTP (ou atribuicao document.cookie) para um host/path. */
bool cf_cookies_set(CfCookieJar *jar, const char *req_host, const char *req_path,
                    bool is_https, bool from_js, bool incognito,
                    const char *set_cookie_line, int64_t now_epoch);

/* Monta cabecalho "name1=val1; name2=val2". Quando for_js=true, oculta HttpOnly. */
size_t cf_cookies_build_header(const CfCookieJar *jar, const char *req_host, const char *req_path,
                               bool is_https, bool for_js, bool incognito,
                               int64_t now_epoch, char *out, size_t out_cap);

/* Persiste e carrega apenas cookies persistentes (nao grava cookies de sessao). */
bool cf_cookies_save(const CfCookieJar *jar, const char *file_path);
bool cf_cookies_load(CfCookieJar *jar, const char *file_path);

#ifdef __cplusplus
}
#endif

#endif /* CF_COOKIES_H */
