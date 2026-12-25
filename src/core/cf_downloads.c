#include "cf_downloads.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#define cf_mkdir_p(p) _mkdir(p)
#else
#define cf_mkdir_p(p) mkdir((p), 0755)
#endif

static bool contains_ci(const char *hay, const char *needle)
{
    if (!hay || !needle || !*needle) return false;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) ++i;
        if (i == nlen) return true;
    }
    return false;
}

void cf_downloads_init(CfDownloadManager *mgr)
{
    if (!mgr) return;
    memset(mgr, 0, sizeof(*mgr));
}

void cf_downloads_sanitize_fatx_name(const char *raw_name, char out_name[CF_DL_NAME_MAX])
{
    if (!out_name) return;
    const char *src = (raw_name && raw_name[0]) ? raw_name : "download.bin";

    /* Pega apenas o basename (apos / ou \) */
    const char *slash = strrchr(src, '/');
    const char *bslash = strrchr(src, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
    if (slash && slash[1]) src = slash + 1;

    /* Remove query string */
    char clean[128];
    size_t w = 0;
    for (size_t i = 0; src[i] && src[i] != '?' && src[i] != '#' && w + 1 < sizeof(clean); ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c < 0x20u || c > 0x7Eu || c == '<' || c == '>' || c == ':' || c == '"' ||
            c == '/' || c == '\\' || c == '|' || c == '?' || c == '*') {
            clean[w++] = '_';
        } else {
            clean[w++] = (char)c;
        }
    }
    clean[w] = '\0';
    if (w == 0 || strcmp(clean, ".") == 0 || strcmp(clean, "..") == 0) {
        snprintf(out_name, CF_DL_NAME_MAX, "download.bin");
        return;
    }

    if (w <= 42u) {
        memcpy(out_name, clean, w);
        out_name[w] = '\0';
        return;
    }

    /* Preserva extensao (ate 8 chars) dentro do limite FATX de 42 caracteres */
    const char *dot = strrchr(clean, '.');
    if (dot && dot != clean && strlen(dot) <= 8u) {
        size_t ext_len = strlen(dot);
        size_t base_keep = 42u - ext_len;
        memcpy(out_name, clean, base_keep);
        memcpy(out_name + base_keep, dot, ext_len + 1);
    } else {
        memcpy(out_name, clean, 42u);
        out_name[42] = '\0';
    }
}

bool cf_downloads_should_save_as_file(const char *content_type, const char *raw_headers,
                                      const char *url, char out_filename[CF_DL_NAME_MAX])
{
    bool is_dl = false;
    char suggested[128];
    suggested[0] = '\0';

    if (raw_headers && contains_ci(raw_headers, "content-disposition:") &&
        contains_ci(raw_headers, "attachment")) {
        is_dl = true;
        const char *fn = strstr(raw_headers, "filename=");
        if (!fn) fn = strstr(raw_headers, "FILENAME=");
        if (fn) {
            fn += 9;
            if (*fn == '"') ++fn;
            size_t i = 0;
            while (fn[i] && fn[i] != '"' && fn[i] != ';' && fn[i] != '\r' && fn[i] != '\n' && i + 1 < sizeof(suggested)) {
                suggested[i] = fn[i];
                ++i;
            }
            suggested[i] = '\0';
        }
    }

    if (!is_dl && content_type && content_type[0]) {
        if (contains_ci(content_type, "application/octet-stream") ||
            contains_ci(content_type, "application/zip") ||
            contains_ci(content_type, "application/x-7z") ||
            contains_ci(content_type, "application/gzip")) {
            is_dl = true;
        }
    }

    if (!is_dl) return false;
    if (!suggested[0] && url && url[0]) {
        snprintf(suggested, sizeof(suggested), "%s", url);
    }
    cf_downloads_sanitize_fatx_name(suggested[0] ? suggested : "download.bin", out_filename);
    return true;
}

bool cf_downloads_save_buffer(CfDownloadManager *mgr, const char *dir_path,
                              const char *raw_filename, const uint8_t *data, size_t len,
                              char *out_saved_path, size_t out_path_cap)
{
    if (!dir_path || !dir_path[0] || !data) return false;
    cf_mkdir_p(dir_path);

    char safe_name[CF_DL_NAME_MAX];
    cf_downloads_sanitize_fatx_name(raw_filename, safe_name);

    char full[CF_DL_PATH_MAX];
    size_t dlen = strlen(dir_path);
    bool has_sep = (dlen > 0 && (dir_path[dlen - 1] == '/' || dir_path[dlen - 1] == '\\'));
    snprintf(full, sizeof(full), "%s%s%s", dir_path, has_sep ? "" : "/", safe_name);

    FILE *f = fopen(full, "wb");
    bool ok = false;
    if (f) {
        size_t wr = (len > 0) ? fwrite(data, 1, len, f) : 0;
        fclose(f);
        ok = (wr == len);
    }

    if (out_saved_path && out_path_cap > 0) {
        snprintf(out_saved_path, out_path_cap, "%s", full);
    }

    if (mgr) {
        size_t idx = (mgr->count < CF_MAX_DOWNLOADS) ? mgr->count++ : (CF_MAX_DOWNLOADS - 1);
        CfDownloadEntry *e = &mgr->items[idx];
        snprintf(e->filename, sizeof(e->filename), "%s", safe_name);
        snprintf(e->dest_path, sizeof(e->dest_path), "%s", full);
        e->bytes_written = ok ? len : 0;
        e->status = ok ? CF_DL_DONE : CF_DL_FAILED;
    }
    return ok;
}

bool cf_downloads_remove(CfDownloadManager *mgr, size_t index)
{
    if (!mgr || index >= mgr->count) return false;
    for (size_t i = index; i + 1 < mgr->count; ++i) mgr->items[i] = mgr->items[i + 1];
    mgr->count--;
    return true;
}

void cf_downloads_clear(CfDownloadManager *mgr)
{
    cf_downloads_init(mgr);
}

bool cf_downloads_save_log(const CfDownloadManager *mgr, const char *file_path)
{
    if (!mgr || !file_path) return false;
    FILE *f = fopen(file_path, "wb");
    if (!f) return false;
    fprintf(f, "# CodeFable Navegador 360 - Downloads\n");
    for (size_t i = 0; i < mgr->count; ++i) {
        fprintf(f, "%d\t%u\t%s\t%s\n", (int)mgr->items[i].status,
                (unsigned)mgr->items[i].bytes_written,
                mgr->items[i].filename, mgr->items[i].dest_path);
    }
    fclose(f);
    return true;
}

bool cf_downloads_load_log(CfDownloadManager *mgr, const char *file_path)
{
    if (!mgr || !file_path) return false;
    FILE *f = fopen(file_path, "rb");
    if (!f) return false;
    cf_downloads_init(mgr);
    char line[512];
    while (fgets(line, sizeof(line), f) && mgr->count < CF_MAX_DOWNLOADS) {
        if (line[0] == '#' || line[0] == '\r' || line[0] == '\n') continue;
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char *t1 = strchr(line, '\t'); if (!t1) continue; *t1++ = '\0';
        char *t2 = strchr(t1, '\t');   if (!t2) continue; *t2++ = '\0';
        char *t3 = strchr(t2, '\t');   if (!t3) continue; *t3++ = '\0';
        CfDownloadEntry *e = &mgr->items[mgr->count++];
        e->status = (atoi(line) == CF_DL_DONE) ? CF_DL_DONE : CF_DL_FAILED;
        e->bytes_written = (size_t)strtoul(t1, NULL, 10);
        snprintf(e->filename, sizeof(e->filename), "%.42s", t2);
        snprintf(e->dest_path, sizeof(e->dest_path), "%.255s", t3);
    }
    fclose(f);
    return true;
}
