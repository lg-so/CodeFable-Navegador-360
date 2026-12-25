#ifndef CF_TABS_H
#define CF_TABS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CF_MAX_TABS 8
#define CF_MAX_TAB_HISTORY 16
#define CF_URL_MAX 512
#define CF_TITLE_MAX 128
#define CF_DRAFT_MAX 512

typedef enum {
    CF_TAB_CLOSE_OK = 0,
    CF_TAB_CLOSE_NEEDS_CONFIRM_DIRTY_FORM = 1,
    CF_TAB_CLOSE_INVALID = 2
} CfTabCloseResult;

typedef struct {
    uint32_t id;
    char url[CF_URL_MAX];
    char title[CF_TITLE_MAX];
    char history[CF_MAX_TAB_HISTORY][CF_URL_MAX];
    int32_t history_count;
    int32_t history_index;
    int32_t scroll_y;
    bool suspended;
    bool incognito;
    /* Preserva texto de formulario nao-senha ao alternar abas e suspender. */
    bool form_dirty;
    char form_draft[CF_DRAFT_MAX];
} CfTab;

typedef struct {
    CfTab tabs[CF_MAX_TABS];
    size_t count;
    size_t active_index;
    uint32_t next_id;
    uint32_t memory_pressure_trims;
    bool low_memory_warning;
} CfTabManager;

void cf_tabs_init(CfTabManager *mgr);
int cf_tabs_open(CfTabManager *mgr, const char *url, bool incognito);
bool cf_tabs_switch(CfTabManager *mgr, size_t index);
CfTabCloseResult cf_tabs_close(CfTabManager *mgr, size_t index, bool force_discard_dirty);

/* Atualiza rascunho de formulario da aba ativa (nunca chamar com campo de senha). */
void cf_tabs_set_form_draft(CfTabManager *mgr, const char *draft_utf8, bool dirty);

/* Navega a aba ativa para nova URL registrando no historico da aba. */
void cf_tabs_navigate_active(CfTabManager *mgr, const char *url, const char *title);

/* Historico Voltar / Avancar real por aba. */
bool cf_tabs_can_go_back(const CfTabManager *mgr);
bool cf_tabs_can_go_forward(const CfTabManager *mgr);
const char *cf_tabs_go_back(CfTabManager *mgr);
const char *cf_tabs_go_forward(CfTabManager *mgr);

/* Responde a pressao de memoria: suspende abas inativas e, em nivel critico, retorna ao inicio. */
void cf_tabs_handle_memory_pressure(CfTabManager *mgr, uint32_t free_ram_mb, bool critical_fallback_home);

const CfTab *cf_tabs_active(const CfTabManager *mgr);

#ifdef __cplusplus
}
#endif

#endif /* CF_TABS_H */
