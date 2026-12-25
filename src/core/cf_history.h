#ifndef CF_HISTORY_H
#define CF_HISTORY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CF_MAX_HISTORY 256

typedef struct {
    char url[512];
    char title[128];
    int64_t visited_at;
    uint32_t visit_count;
} CfHistoryEntry;

typedef struct {
    CfHistoryEntry items[CF_MAX_HISTORY];
    size_t count;
} CfHistoryStore;

void cf_history_init(CfHistoryStore *h);
void cf_history_clear(CfHistoryStore *h);

/* Registra visita (ignora incognito e URLs internas about:*). */
void cf_history_add(CfHistoryStore *h, const char *url, const char *title, int64_t now_epoch, bool incognito);

/* Pesquisa case-insensitive por URL ou titulo (mais recentes primeiro). */
size_t cf_history_search(const CfHistoryStore *h, const char *query,
                         size_t *out_indices, size_t max_out);

bool cf_history_save(const CfHistoryStore *h, const char *file_path);
bool cf_history_load(CfHistoryStore *h, const char *file_path);

#ifdef __cplusplus
}
#endif

#endif /* CF_HISTORY_H */
