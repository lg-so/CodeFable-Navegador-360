#include "cf_idb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void cf_idb_init(CfIdbStore *idb)
{
    if (!idb) return;
    memset(idb, 0, sizeof(*idb));
}

void cf_idb_clear_all(CfIdbStore *idb)
{
    if (!idb) return;
    for (size_t i = 0; i < CF_IDB_MAX_RECORDS; ++i) {
        free(idb->items[i].value_json);
        memset(&idb->items[i], 0, sizeof(CfIdbRecord));
    }
    idb->count = 0;
    idb->total_bytes = 0;
}

void cf_idb_destroy(CfIdbStore *idb)
{
    cf_idb_clear_all(idb);
}

static bool match_rec(const CfIdbRecord *r, const char *origin, const char *db, const char *store, const char *key)
{
    return r->in_use &&
           strcmp(r->origin, origin) == 0 &&
           strcmp(r->db_name, db) == 0 &&
           strcmp(r->store_name, store) == 0 &&
           (!key || strcmp(r->key, key) == 0);
}

bool cf_idb_put(CfIdbStore *idb, const char *origin, const char *db_name,
                const char *store_name, const char *key, const char *value_json)
{
    if (!idb || !origin || !db_name || !store_name || !key || !value_json) return false;
    size_t vlen = strlen(value_json);
    if (vlen > 65536u) return false;

    int free_slot = -1;
    for (size_t i = 0; i < CF_IDB_MAX_RECORDS; ++i) {
        CfIdbRecord *r = &idb->items[i];
        if (match_rec(r, origin, db_name, store_name, key)) {
            if (idb->total_bytes - r->value_len + vlen > CF_IDB_MAX_BYTES) return false;
            char *copy = (char *)malloc(vlen + 1);
            if (!copy) return false;
            memcpy(copy, value_json, vlen + 1);
            idb->total_bytes = idb->total_bytes - r->value_len + vlen;
            free(r->value_json);
            r->value_json = copy;
            r->value_len = vlen;
            return true;
        }
        if (!r->in_use && free_slot < 0) free_slot = (int)i;
    }

    if (free_slot < 0 || idb->total_bytes + vlen > CF_IDB_MAX_BYTES) return false;
    char *copy = (char *)malloc(vlen + 1);
    if (!copy) return false;
    memcpy(copy, value_json, vlen + 1);

    CfIdbRecord *r = &idb->items[free_slot];
    memset(r, 0, sizeof(*r));
    r->in_use = true;
    snprintf(r->origin, sizeof(r->origin), "%.127s", origin);
    snprintf(r->db_name, sizeof(r->db_name), "%.63s", db_name);
    snprintf(r->store_name, sizeof(r->store_name), "%.63s", store_name);
    snprintf(r->key, sizeof(r->key), "%.95s", key);
    r->value_json = copy;
    r->value_len = vlen;
    idb->count++;
    idb->total_bytes += vlen;
    return true;
}

const char *cf_idb_get(const CfIdbStore *idb, const char *origin, const char *db_name,
                       const char *store_name, const char *key)
{
    if (!idb || !origin || !db_name || !store_name || !key) return NULL;
    for (size_t i = 0; i < CF_IDB_MAX_RECORDS; ++i) {
        if (match_rec(&idb->items[i], origin, db_name, store_name, key)) {
            return idb->items[i].value_json;
        }
    }
    return NULL;
}

bool cf_idb_delete(CfIdbStore *idb, const char *origin, const char *db_name,
                   const char *store_name, const char *key)
{
    if (!idb || !origin || !db_name || !store_name || !key) return false;
    for (size_t i = 0; i < CF_IDB_MAX_RECORDS; ++i) {
        CfIdbRecord *r = &idb->items[i];
        if (match_rec(r, origin, db_name, store_name, key)) {
            if (idb->total_bytes >= r->value_len) idb->total_bytes -= r->value_len;
            free(r->value_json);
            memset(r, 0, sizeof(*r));
            if (idb->count > 0) idb->count--;
            return true;
        }
    }
    return false;
}

void cf_idb_clear_store(CfIdbStore *idb, const char *origin, const char *db_name,
                        const char *store_name)
{
    if (!idb || !origin || !db_name || !store_name) return;
    for (size_t i = 0; i < CF_IDB_MAX_RECORDS; ++i) {
        CfIdbRecord *r = &idb->items[i];
        if (match_rec(r, origin, db_name, store_name, NULL)) {
            if (idb->total_bytes >= r->value_len) idb->total_bytes -= r->value_len;
            free(r->value_json);
            memset(r, 0, sizeof(*r));
            if (idb->count > 0) idb->count--;
        }
    }
}

size_t cf_idb_get_all(const CfIdbStore *idb, const char *origin, const char *db_name,
                      const char *store_name, const char **out_vals, size_t max_out)
{
    if (!idb || !origin || !db_name || !store_name || !out_vals || max_out == 0) return 0;
    size_t n = 0;
    for (size_t i = 0; i < CF_IDB_MAX_RECORDS && n < max_out; ++i) {
        if (match_rec(&idb->items[i], origin, db_name, store_name, NULL)) {
            out_vals[n++] = idb->items[i].value_json;
        }
    }
    return n;
}

bool cf_idb_save(const CfIdbStore *idb, const char *file_path)
{
    if (!idb || !file_path) return false;
    FILE *f = fopen(file_path, "wb");
    if (!f) return false;
    fprintf(f, "# CodeFable Navegador 360 - IndexedDB\n");
    for (size_t i = 0; i < CF_IDB_MAX_RECORDS; ++i) {
        const CfIdbRecord *r = &idb->items[i];
        if (!r->in_use || !r->value_json) continue;
        fprintf(f, "%s\t%s\t%s\t%s\t%s\n", r->origin, r->db_name, r->store_name, r->key, r->value_json);
    }
    fclose(f);
    return true;
}

bool cf_idb_load(CfIdbStore *idb, const char *file_path)
{
    if (!idb || !file_path) return false;
    FILE *f = fopen(file_path, "rb");
    if (!f) return false;
    cf_idb_clear_all(idb);
    char *line = (char *)malloc(70000);
    if (!line) { fclose(f); return false; }
    while (fgets(line, 70000, f)) {
        if (line[0] == '#' || line[0] == '\r' || line[0] == '\n') continue;
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char *t1 = strchr(line, '\t'); if (!t1) continue; *t1++ = '\0';
        char *t2 = strchr(t1, '\t');   if (!t2) continue; *t2++ = '\0';
        char *t3 = strchr(t2, '\t');   if (!t3) continue; *t3++ = '\0';
        char *t4 = strchr(t3, '\t');   if (!t4) continue; *t4++ = '\0';
        cf_idb_put(idb, line, t1, t2, t3, t4);
    }
    free(line);
    fclose(f);
    return true;
}
