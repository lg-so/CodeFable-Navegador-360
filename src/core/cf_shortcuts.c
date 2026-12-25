#include "cf_shortcuts.h"

#include <stdio.h>
#include <string.h>

static void sanitize_tsv(char *dst, size_t cap, const char *src)
{
    size_t w = 0;
    for (const char *p = src ? src : ""; *p && w + 1 < cap; ++p) {
        char c = *p;
        if (c == '\t' || c == '\r' || c == '\n') c = ' ';
        dst[w++] = c;
    }
    dst[w] = '\0';
}

void cf_shortcuts_init_defaults(CfShortcutStore *st)
{
    if (!st) return;
    memset(st, 0, sizeof(*st));
    cf_shortcuts_add(st, "Wikipédia", "https://pt.wikipedia.org/wiki/Wikip%C3%A9dia:P%C3%A1gina_principal");
    cf_shortcuts_add(st, "DuckDuckGo", "https://html.duckduckgo.com/html/");
    cf_shortcuts_add(st, "Wikilivros", "https://pt.wikibooks.org/");
    cf_shortcuts_add(st, "Wikinotícias", "https://pt.wikinews.org/");
    cf_shortcuts_add(st, "Gutenberg", "https://www.gutenberg.org/");
    cf_shortcuts_add(st, "Internet Archive", "https://archive.org/");
    cf_shortcuts_add(st, "Histórico", "about:history");
    cf_shortcuts_add(st, "Downloads", "about:downloads");
}

bool cf_shortcuts_add(CfShortcutStore *st, const char *title, const char *url)
{
    if (!st || !url || !url[0]) return false;
    char norm_url[CF_URL_MAX];
    if (strstr(url, "://") != NULL || strncmp(url, "about:", 6) == 0) {
        sanitize_tsv(norm_url, sizeof(norm_url), url);
    } else {
        char tmp[CF_URL_MAX - 16];
        sanitize_tsv(tmp, sizeof(tmp), url);
        snprintf(norm_url, sizeof(norm_url), "https://%s", tmp);
    }

    for (size_t i = 0; i < st->count; ++i) {
        if (strcmp(st->items[i].url, norm_url) == 0) {
            if (title && title[0]) sanitize_tsv(st->items[i].title, sizeof(st->items[i].title), title);
            return true;
        }
    }
    if (st->count >= CF_MAX_SHORTCUTS) return false;
    CfShortcut *sc = &st->items[st->count++];
    sanitize_tsv(sc->title, sizeof(sc->title), (title && title[0]) ? title : norm_url);
    snprintf(sc->url, sizeof(sc->url), "%s", norm_url);
    return true;
}

bool cf_shortcuts_remove(CfShortcutStore *st, size_t index)
{
    if (!st || index >= st->count) return false;
    for (size_t i = index; i + 1 < st->count; ++i) {
        st->items[i] = st->items[i + 1];
    }
    st->count--;
    return true;
}

bool cf_shortcuts_save(const CfShortcutStore *st, const char *path)
{
    if (!st || !path || !path[0]) return false;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    for (size_t i = 0; i < st->count; ++i) {
        fprintf(f, "%s\t%s\n", st->items[i].title, st->items[i].url);
    }
    fclose(f);
    return true;
}

bool cf_shortcuts_load(CfShortcutStore *st, const char *path)
{
    if (!st || !path || !path[0]) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    CfShortcutStore loaded;
    memset(&loaded, 0, sizeof(loaded));
    char line[CF_URL_MAX + 96];
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = '\0';
        cf_shortcuts_add(&loaded, line, tab + 1);
    }
    fclose(f);
    if (loaded.count > 0) {
        *st = loaded;
        return true;
    }
    return false;
}
