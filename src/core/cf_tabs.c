#include "cf_tabs.h"

#include <stdio.h>
#include <string.h>

static void suspend_inactive_tabs(CfTabManager *mgr)
{
    for (size_t i = 0; i < mgr->count; ++i) {
        mgr->tabs[i].suspended = (i != mgr->active_index);
    }
}

void cf_tabs_init(CfTabManager *mgr)
{
    if (!mgr) return;
    memset(mgr, 0, sizeof(*mgr));
    mgr->next_id = 1;
    cf_tabs_open(mgr, "about:home", false);
}

int cf_tabs_open(CfTabManager *mgr, const char *url, bool incognito)
{
    if (!mgr || mgr->count >= CF_MAX_TABS) return -1;

    CfTab *t = &mgr->tabs[mgr->count];
    memset(t, 0, sizeof(*t));
    t->id = mgr->next_id++;
    const char *u = (url && url[0]) ? url : "about:home";
    snprintf(t->url, sizeof(t->url), "%s", u);
    snprintf(t->title, sizeof(t->title), "%s", strcmp(t->url, "about:home") == 0 ? "Nova aba" : u);
    snprintf(t->history[0], sizeof(t->history[0]), "%s", u);
    t->history_count = 1;
    t->history_index = 0;
    t->incognito = incognito;

    mgr->active_index = mgr->count;
    mgr->count++;
    suspend_inactive_tabs(mgr);
    return (int)mgr->active_index;
}

bool cf_tabs_switch(CfTabManager *mgr, size_t index)
{
    if (!mgr || index >= mgr->count) return false;
    mgr->active_index = index;
    suspend_inactive_tabs(mgr);
    return true;
}

CfTabCloseResult cf_tabs_close(CfTabManager *mgr, size_t index, bool force_discard_dirty)
{
    if (!mgr || index >= mgr->count) return CF_TAB_CLOSE_INVALID;
    if (mgr->tabs[index].form_dirty && !force_discard_dirty) {
        return CF_TAB_CLOSE_NEEDS_CONFIRM_DIRTY_FORM;
    }

    for (size_t i = index; i + 1 < mgr->count; ++i) {
        mgr->tabs[i] = mgr->tabs[i + 1];
    }
    mgr->count--;
    memset(&mgr->tabs[mgr->count], 0, sizeof(CfTab));

    if (mgr->count == 0) {
        cf_tabs_open(mgr, "about:home", false);
        return CF_TAB_CLOSE_OK;
    }
    if (mgr->active_index >= mgr->count) {
        mgr->active_index = mgr->count - 1;
    }
    suspend_inactive_tabs(mgr);
    return CF_TAB_CLOSE_OK;
}

void cf_tabs_set_form_draft(CfTabManager *mgr, const char *draft_utf8, bool dirty)
{
    if (!mgr || mgr->count == 0) return;
    CfTab *t = &mgr->tabs[mgr->active_index];
    if (draft_utf8) {
        snprintf(t->form_draft, sizeof(t->form_draft), "%s", draft_utf8);
    } else {
        t->form_draft[0] = '\0';
    }
    t->form_dirty = dirty;
}

void cf_tabs_navigate_active(CfTabManager *mgr, const char *url, const char *title)
{
    if (!mgr || mgr->count == 0 || !url || !url[0]) return;
    CfTab *t = &mgr->tabs[mgr->active_index];
    bool same_as_current = (t->history_count > 0 && t->history_index >= 0 &&
                            strcmp(t->history[t->history_index], url) == 0);
    if (!same_as_current) {
        if (t->history_index + 1 < CF_MAX_TAB_HISTORY) {
            t->history_index++;
        } else {
            for (int32_t i = 0; i + 1 < CF_MAX_TAB_HISTORY; ++i) {
                memcpy(t->history[i], t->history[i + 1], CF_URL_MAX);
            }
            t->history_index = CF_MAX_TAB_HISTORY - 1;
        }
        snprintf(t->history[t->history_index], sizeof(t->history[0]), "%s", url);
        t->history_count = t->history_index + 1;
    }
    snprintf(t->url, sizeof(t->url), "%s", url);
    snprintf(t->title, sizeof(t->title), "%s", (title && title[0]) ? title : url);
    t->scroll_y = 0;
    t->form_dirty = false;
    t->form_draft[0] = '\0';
}

bool cf_tabs_can_go_back(const CfTabManager *mgr)
{
    if (!mgr || mgr->count == 0) return false;
    return mgr->tabs[mgr->active_index].history_index > 0;
}

bool cf_tabs_can_go_forward(const CfTabManager *mgr)
{
    if (!mgr || mgr->count == 0) return false;
    const CfTab *t = &mgr->tabs[mgr->active_index];
    return t->history_index + 1 < t->history_count;
}

const char *cf_tabs_go_back(CfTabManager *mgr)
{
    if (!cf_tabs_can_go_back(mgr)) return NULL;
    CfTab *t = &mgr->tabs[mgr->active_index];
    t->history_index--;
    memcpy(t->url, t->history[t->history_index], CF_URL_MAX);
    t->url[CF_URL_MAX - 1] = '\0';
    return t->url;
}

const char *cf_tabs_go_forward(CfTabManager *mgr)
{
    if (!cf_tabs_can_go_forward(mgr)) return NULL;
    CfTab *t = &mgr->tabs[mgr->active_index];
    t->history_index++;
    memcpy(t->url, t->history[t->history_index], CF_URL_MAX);
    t->url[CF_URL_MAX - 1] = '\0';
    return t->url;
}

void cf_tabs_handle_memory_pressure(CfTabManager *mgr, uint32_t free_ram_mb, bool critical_fallback_home)
{
    if (!mgr) return;
    if (free_ram_mb < 64u) {
        mgr->low_memory_warning = true;
        mgr->memory_pressure_trims++;
        suspend_inactive_tabs(mgr);
        if (critical_fallback_home && free_ram_mb < 32u && mgr->count > 0) {
            cf_tabs_navigate_active(mgr, "about:home", "Inicio");
        }
    } else {
        mgr->low_memory_warning = false;
    }
}

const CfTab *cf_tabs_active(const CfTabManager *mgr)
{
    if (!mgr || mgr->count == 0) return NULL;
    return &mgr->tabs[mgr->active_index];
}
