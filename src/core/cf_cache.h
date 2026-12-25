#ifndef CF_CACHE_H
#define CF_CACHE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CF_CACHE_MAX_CAPACITY 128
#define CF_CACHE_URL_MAX 512
#define CF_CACHE_MIME_MAX 96
#define CF_CACHE_PROFILE_MAX 32

typedef enum {
    CF_CACHE_POLICY_REFERENCE = 0, /* 8 MiB / 96 itens (baseline Vela online) */
    CF_CACHE_POLICY_OPTIMIZED = 1  /* 4 MiB / 64 itens (hipotese de reducao 360) */
} CfCachePolicyMode;

typedef struct {
    size_t max_total_bytes;
    size_t max_item_bytes;
    size_t max_items;
} CfCacheBudget;

typedef struct {
    bool in_use;
    char profile_id[CF_CACHE_PROFILE_MAX];
    char url[CF_CACHE_URL_MAX];
    char mime[CF_CACHE_MIME_MAX];
    int status_code;
    uint8_t *body;
    size_t body_len;
    uint64_t inserted_seq;
} CfCacheEntry;

typedef struct {
    CfCacheBudget budget;
    CfCacheEntry entries[CF_CACHE_MAX_CAPACITY];
    size_t count;
    size_t total_bytes;
    uint64_t next_seq;
    uint32_t hits;
    uint32_t misses;
    uint32_t evictions;
    uint32_t deduplications;
    uint32_t rejected_private;
    uint32_t rejected_oversize;
} CfSubresCache;

typedef struct {
    const char *method;             /* Deve ser "GET" */
    int status_code;                /* Apenas 200 */
    const char *profile_id;         /* Separa perfis */
    bool is_incognito;              /* Nunca grava em cache compartilhado */
    bool request_has_authorization; /* Nunca grava resposta autenticada */
    const char *raw_response_headers;
    const char *url;
    const char *mime;
    const uint8_t *body;
    size_t body_len;
} CfCachePutRequest;

CfCacheBudget cf_cache_budget_for_mode(CfCachePolicyMode mode);
void cf_cache_init(CfSubresCache *cache, CfCacheBudget budget);
void cf_cache_clear(CfSubresCache *cache);
void cf_cache_destroy(CfSubresCache *cache);

/* Avalia headers HTTP (Cache-Control, Pragma, Set-Cookie, Vary) e privacidade. */
bool cf_cache_is_storable(const CfCachePutRequest *req);

/* Armazena item deduplicando por (profile_id, url) e respeitando o orcamento. */
bool cf_cache_put(CfSubresCache *cache, const CfCachePutRequest *req);

/* Consulta por (profile_id, url). Em modo incognito retorna sempre false. */
bool cf_cache_get(CfSubresCache *cache, const char *profile_id, bool is_incognito,
                  const char *url, const uint8_t **out_body, size_t *out_len,
                  int *out_status, const char **out_mime);

/* Remove todos os itens de um perfil especifico. */
size_t cf_cache_clear_profile(CfSubresCache *cache, const char *profile_id);

#ifdef __cplusplus
}
#endif

#endif /* CF_CACHE_H */
