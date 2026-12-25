#include "cf_storage.h"

#include <stdio.h>
#include <string.h>

void cf_storage_init(CfStorage *st)
{
    if (!st) return;
    memset(st, 0, sizeof(*st));
}

void cf_storage_clear_all(CfStorage *st)
{
    if (!st) return;
    memset(st, 0, sizeof(*st));
}

void cf_storage_clear_origin(CfStorage *st, const char *origin)
{
    if (!st || !origin || !origin[0]) return;
    for (size_t i = 0; i < CF_STORAGE_MAX_ITEMS; ++i) {
        if (st->items[i].in_use && strcmp(st->items[i].origin, origin) == 0) {
            memset(&st->items[i], 0, sizeof(CfStorageEntry));
            if (st->count > 0) st->count--;
        }
    }
}

bool cf_storage_set(CfStorage *st, const char *origin, const char *key, const char *value)
{
    if (!st || !origin || !origin[0] || !key || !key[0]) return false;
    int free_idx = -1;
    for (size_t i = 0; i < CF_STORAGE_MAX_ITEMS; ++i) {
        if (!st->items[i].in_use) {
            if (free_idx < 0) free_idx = (int)i;
            continue;
        }
        if (strcmp(st->items[i].origin, origin) == 0 && strcmp(st->items[i].key, key) == 0) {
            snprintf(st->items[i].value, sizeof(st->items[i].value), "%s", value ? value : "");
            return true;
        }
    }
    if (free_idx < 0) return false;
    CfStorageEntry *e = &st->items[free_idx];
    e->in_use = true;
    snprintf(e->origin, sizeof(e->origin), "%s", origin);
    snprintf(e->key, sizeof(e->key), "%s", key);
    snprintf(e->value, sizeof(e->value), "%s", value ? value : "");
    st->count++;
    return true;
}

const char *cf_storage_get(const CfStorage *st, const char *origin, const char *key)
{
    if (!st || !origin || !key) return NULL;
    for (size_t i = 0; i < CF_STORAGE_MAX_ITEMS; ++i) {
        if (st->items[i].in_use &&
            strcmp(st->items[i].origin, origin) == 0 &&
            strcmp(st->items[i].key, key) == 0) {
            return st->items[i].value;
        }
    }
    return NULL;
}

bool cf_storage_remove(CfStorage *st, const char *origin, const char *key)
{
    if (!st || !origin || !key) return false;
    for (size_t i = 0; i < CF_STORAGE_MAX_ITEMS; ++i) {
        if (st->items[i].in_use &&
            strcmp(st->items[i].origin, origin) == 0 &&
            strcmp(st->items[i].key, key) == 0) {
            memset(&st->items[i], 0, sizeof(CfStorageEntry));
            if (st->count > 0) st->count--;
            return true;
        }
    }
    return false;
}

size_t cf_storage_length(const CfStorage *st, const char *origin)
{
    if (!st || !origin) return 0;
    size_t n = 0;
    for (size_t i = 0; i < CF_STORAGE_MAX_ITEMS; ++i) {
        if (st->items[i].in_use && strcmp(st->items[i].origin, origin) == 0) n++;
    }
    return n;
}

const char *cf_storage_key_at(const CfStorage *st, const char *origin, size_t index)
{
    if (!st || !origin) return NULL;
    size_t cur = 0;
    for (size_t i = 0; i < CF_STORAGE_MAX_ITEMS; ++i) {
        if (st->items[i].in_use && strcmp(st->items[i].origin, origin) == 0) {
            if (cur == index) return st->items[i].key;
            cur++;
        }
    }
    return NULL;
}

bool cf_storage_save(const CfStorage *st, const char *file_path)
{
    if (!st || !file_path) return false;
    FILE *f = fopen(file_path, "wb");
    if (!f) return false;
    fprintf(f, "# CodeFable Navegador 360 - LocalStorage\n");
    for (size_t i = 0; i < CF_STORAGE_MAX_ITEMS; ++i) {
        const CfStorageEntry *e = &st->items[i];
        if (!e->in_use) continue;
        fprintf(f, "%s\t%s\t%s\n", e->origin, e->key, e->value);
    }
    fclose(f);
    return true;
}

bool cf_storage_load(CfStorage *st, const char *file_path)
{
    if (!st || !file_path) return false;
    FILE *f = fopen(file_path, "rb");
    if (!f) return false;
    cf_storage_clear_all(st);
    char line[800];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\r' || line[0] == '\n') continue;
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char *t1 = strchr(line, '\t'); if (!t1) continue; *t1++ = '\0';
        char *t2 = strchr(t1, '\t');   if (!t2) continue; *t2++ = '\0';
        cf_storage_set(st, line, t1, t2);
    }
    fclose(f);
    return true;
}
