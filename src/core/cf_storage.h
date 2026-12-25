#ifndef CF_STORAGE_H
#define CF_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CF_STORAGE_MAX_ITEMS 192
#define CF_STORAGE_ORIGIN_MAX 128
#define CF_STORAGE_KEY_MAX 96
#define CF_STORAGE_VAL_MAX 512

typedef struct {
    bool in_use;
    char origin[CF_STORAGE_ORIGIN_MAX];
    char key[CF_STORAGE_KEY_MAX];
    char value[CF_STORAGE_VAL_MAX];
} CfStorageEntry;

typedef struct {
    CfStorageEntry items[CF_STORAGE_MAX_ITEMS];
    size_t count;
} CfStorage;

void cf_storage_init(CfStorage *st);
void cf_storage_clear_all(CfStorage *st);
void cf_storage_clear_origin(CfStorage *st, const char *origin);

bool cf_storage_set(CfStorage *st, const char *origin, const char *key, const char *value);
const char *cf_storage_get(const CfStorage *st, const char *origin, const char *key);
bool cf_storage_remove(CfStorage *st, const char *origin, const char *key);
size_t cf_storage_length(const CfStorage *st, const char *origin);
const char *cf_storage_key_at(const CfStorage *st, const char *origin, size_t index);

bool cf_storage_save(const CfStorage *st, const char *file_path);
bool cf_storage_load(CfStorage *st, const char *file_path);

#ifdef __cplusplus
}
#endif

#endif /* CF_STORAGE_H */
