#ifndef CF_SHORTCUTS_H
#define CF_SHORTCUTS_H

#include "cf_tabs.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CF_MAX_SHORTCUTS 12

typedef struct {
    char title[64];
    char url[CF_URL_MAX];
} CfShortcut;

typedef struct {
    CfShortcut items[CF_MAX_SHORTCUTS];
    size_t count;
} CfShortcutStore;

void cf_shortcuts_init_defaults(CfShortcutStore *st);
bool cf_shortcuts_add(CfShortcutStore *st, const char *title, const char *url);
bool cf_shortcuts_remove(CfShortcutStore *st, size_t index);
bool cf_shortcuts_save(const CfShortcutStore *st, const char *path);
bool cf_shortcuts_load(CfShortcutStore *st, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* CF_SHORTCUTS_H */
