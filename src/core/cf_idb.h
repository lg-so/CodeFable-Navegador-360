#ifndef CF_IDB_H
#define CF_IDB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CF_IDB_MAX_RECORDS 256
#define CF_IDB_MAX_BYTES (1024u * 1024u) /* 1 MiB teto para proteger RAM do Xbox 360 */

typedef struct {
    bool in_use;
    char origin[128];
    char db_name[64];
    char store_name[64];
    char key[96];
    char *value_json;
    size_t value_len;
} CfIdbRecord;

typedef struct {
    CfIdbRecord items[CF_IDB_MAX_RECORDS];
    size_t count;
    size_t total_bytes;
} CfIdbStore;

void cf_idb_init(CfIdbStore *idb);
void cf_idb_destroy(CfIdbStore *idb);
void cf_idb_clear_all(CfIdbStore *idb);

bool cf_idb_put(CfIdbStore *idb, const char *origin, const char *db_name,
                const char *store_name, const char *key, const char *value_json);
const char *cf_idb_get(const CfIdbStore *idb, const char *origin, const char *db_name,
                       const char *store_name, const char *key);
bool cf_idb_delete(CfIdbStore *idb, const char *origin, const char *db_name,
                   const char *store_name, const char *key);
void cf_idb_clear_store(CfIdbStore *idb, const char *origin, const char *db_name,
                        const char *store_name);
size_t cf_idb_get_all(const CfIdbStore *idb, const char *origin, const char *db_name,
                      const char *store_name, const char **out_vals, size_t max_out);

bool cf_idb_save(const CfIdbStore *idb, const char *file_path);
bool cf_idb_load(CfIdbStore *idb, const char *file_path);

#ifdef __cplusplus
}
#endif

#endif /* CF_IDB_H */
