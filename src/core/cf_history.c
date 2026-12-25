#include "cf_history.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool contains_ci(const char *hay, const char *needle)
{
    if (!needle || !needle[0]) return true;
    if (!hay || !hay[0]) return false;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) ++i;
        if (i == nlen) return true;
    }
    return false;
}

static void sanitize_tsv_field(const char *src, char *dst, size_t cap)
{
    size_t w = 0;
    for (size_t i = 0; src && src[i] && w + 1 < cap; ++i) {
        char c = src[i];
        if (c == '\t' || c == '\r' || c == '\n') c = ' ';
        dst[w++] = c;
    }
    dst[w] = '\0';
}

void cf_history_init(CfHistoryStore *h)
{
    if (!h) return;
    memset(h, 0, sizeof(*h));
}

void cf_history_clear(CfHistoryStore *h)
{
    cf_history_init(h);
}

void cf_history_add(CfHistoryStore *h, const char *url, const char *title, int64_t now_epoch, bool incognito)
{
    if (!h || !url || !url[0] || incognito) return;
    if (strncmp(url, "about:", 6) == 0) return;

    /* Se ja existe, atualiza e move para o final (mais recente) */
    for (size_t i = 0; i < h->count; ++i) {
        if (strcmp(h->items[i].url, url) == 0) {
            CfHistoryEntry updated = h->items[i];
            if (title && title[0]) sanitize_tsv_field(title, updated.title, sizeof(updated.title));
            updated.visited_at = now_epoch;
            updated.visit_count++;
            for (size_t j = i; j + 1 < h->count; ++j) h->items[j] = h->items[j + 1];
            h->items[h->count - 1] = updated;
            return;
        }
    }

    if (h->count >= CF_MAX_HISTORY) {
        memmove(&h->items[0], &h->items[1], (CF_MAX_HISTORY - 1) * sizeof(CfHistoryEntry));
        h->count = CF_MAX_HISTORY - 1;
    }
    CfHistoryEntry *e = &h->items[h->count++];
    memset(e, 0, sizeof(*e));
    sanitize_tsv_field(url, e->url, sizeof(e->url));
    sanitize_tsv_field((title && title[0]) ? title : url, e->title, sizeof(e->title));
    e->visited_at = now_epoch;
    e->visit_count = 1;
}

size_t cf_history_search(const CfHistoryStore *h, const char *query,
                         size_t *out_indices, size_t max_out)
{
    if (!h || !out_indices || max_out == 0) return 0;
    size_t found = 0;
    for (size_t rev = h->count; rev > 0 && found < max_out; --rev) {
        size_t i = rev - 1;
        if (!query || !query[0] ||
            contains_ci(h->items[i].url, query) ||
            contains_ci(h->items[i].title, query)) {
            out_indices[found++] = i;
        }
    }
    return found;
}

bool cf_history_save(const CfHistoryStore *h, const char *file_path)
{
    if (!h || !file_path) return false;
    FILE *f = fopen(file_path, "wb");
    if (!f) return false;
    fprintf(f, "# CodeFable Navegador 360 - Historico\n");
    for (size_t i = 0; i < h->count; ++i) {
        fprintf(f, "%lld\t%u\t%s\t%s\n",
                (long long)h->items[i].visited_at,
                (unsigned)h->items[i].visit_count,
                h->items[i].url,
                h->items[i].title);
    }
    fclose(f);
    return true;
}

bool cf_history_load(CfHistoryStore *h, const char *file_path)
{
    if (!h || !file_path) return false;
    FILE *f = fopen(file_path, "rb");
    if (!f) return false;
    cf_history_init(h);
    char line[768];
    while (fgets(line, sizeof(line), f) && h->count < CF_MAX_HISTORY) {
        if (line[0] == '#' || line[0] == '\r' || line[0] == '\n') continue;
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char *t1 = strchr(line, '\t');
        if (!t1) continue;
        *t1++ = '\0';
        char *t2 = strchr(t1, '\t');
        if (!t2) continue;
        *t2++ = '\0';
        char *t3 = strchr(t2, '\t');
        if (!t3) continue;
        *t3++ = '\0';
        CfHistoryEntry *e = &h->items[h->count++];
        e->visited_at = strtoll(line, NULL, 10);
        e->visit_count = (uint32_t)strtoul(t1, NULL, 10);
        snprintf(e->url, sizeof(e->url), "%.511s", t2);
        snprintf(e->title, sizeof(e->title), "%.127s", t3);
    }
    fclose(f);
    return true;
}
