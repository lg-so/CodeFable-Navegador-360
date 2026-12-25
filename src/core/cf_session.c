#include "cf_session.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void clean_field(const char *src, char *dst, size_t cap)
{
    size_t w = 0;
    for (size_t i = 0; src && src[i] && w + 1 < cap; ++i) {
        char c = src[i];
        if (c == '\t' || c == '\r' || c == '\n') c = ' ';
        dst[w++] = c;
    }
    dst[w] = '\0';
}

bool cf_session_save(const CfTabManager *tabs, const char *file_path)
{
    if (!tabs || !file_path) return false;
    FILE *f = fopen(file_path, "wb");
    if (!f) return false;
    fprintf(f, "# CodeFable Navegador 360 - Sessao\n");
    fprintf(f, "ACTIVE\t%u\n", (unsigned)tabs->active_index);
    for (size_t i = 0; i < tabs->count; ++i) {
        const CfTab *t = &tabs->tabs[i];
        if (t->incognito) continue;
        char url[CF_URL_MAX], title[CF_TITLE_MAX], draft[CF_DRAFT_MAX];
        clean_field(t->url, url, sizeof(url));
        clean_field(t->title, title, sizeof(title));
        clean_field(t->form_draft, draft, sizeof(draft));
        fprintf(f, "TAB\t%d\t%s\t%s\t%s\n", (int)t->scroll_y, url, title, draft);
    }
    fclose(f);
    return true;
}

size_t cf_session_restore(CfTabManager *tabs, const char *file_path)
{
    if (!tabs || !file_path) return 0;
    FILE *f = fopen(file_path, "rb");
    if (!f) return 0;

    CfTabManager *tmp = (CfTabManager *)calloc(1, sizeof(CfTabManager));
    if (!tmp) { fclose(f); return 0; }
    tmp->next_id = 1;
    size_t wanted_active = 0;

    char line[1400];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\r' || line[0] == '\n') continue;
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "ACTIVE\t", 7) == 0) {
            wanted_active = (size_t)strtoul(line + 7, NULL, 10);
            continue;
        }
        if (strncmp(line, "TAB\t", 4) == 0 && tmp->count < CF_MAX_TABS) {
            char *p = line + 4;
            char *t1 = strchr(p, '\t');
            if (!t1) continue;
            *t1++ = '\0';
            char *t2 = strchr(t1, '\t');
            if (!t2) continue;
            *t2++ = '\0';
            char *t3 = strchr(t2, '\t');
            if (t3) *t3++ = '\0';

            int idx = cf_tabs_open(tmp, t1, false);
            if (idx >= 0) {
                CfTab *tab = &tmp->tabs[idx];
                tab->scroll_y = atoi(p);
                if (t2[0]) snprintf(tab->title, sizeof(tab->title), "%.127s", t2);
                if (t3 && t3[0]) {
                    snprintf(tab->form_draft, sizeof(tab->form_draft), "%.511s", t3);
                    tab->form_dirty = true;
                }
            }
        }
    }
    fclose(f);

    if (tmp->count == 0) { free(tmp); return 0; }
    if (wanted_active >= tmp->count) wanted_active = 0;
    cf_tabs_switch(tmp, wanted_active);
    *tabs = *tmp;
    free(tmp);
    return tabs->count;
}

bool cf_session_has_saved(const char *file_path)
{
    if (!file_path) return false;
    FILE *f = fopen(file_path, "rb");
    if (!f) return false;
    char line[256];
    bool has = false;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "TAB\t", 4) == 0) { has = true; break; }
    }
    fclose(f);
    return has;
}
