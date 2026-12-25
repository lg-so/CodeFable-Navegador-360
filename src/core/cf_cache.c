#include "cf_cache.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

CfCacheBudget cf_cache_budget_for_mode(CfCachePolicyMode mode)
{
    CfCacheBudget b;
    if (mode == CF_CACHE_POLICY_OPTIMIZED) {
        b.max_total_bytes = 4u * 1024u * 1024u;
        b.max_item_bytes = 2u * 1024u * 1024u;
        b.max_items = 64u;
    } else {
        b.max_total_bytes = 8u * 1024u * 1024u;
        b.max_item_bytes = 2u * 1024u * 1024u;
        b.max_items = 96u;
    }
    return b;
}

void cf_cache_init(CfSubresCache *cache, CfCacheBudget budget)
{
    if (!cache) return;
    memset(cache, 0, sizeof(*cache));
    if (budget.max_items == 0 || budget.max_items > CF_CACHE_MAX_CAPACITY) {
        budget.max_items = 64u;
    }
    if (budget.max_total_bytes == 0) {
        budget.max_total_bytes = 4u * 1024u * 1024u;
    }
    if (budget.max_item_bytes == 0) {
        budget.max_item_bytes = 2u * 1024u * 1024u;
    }
    cache->budget = budget;
}

static void free_slot(CfSubresCache *cache, size_t idx)
{
    if (!cache->entries[idx].in_use) return;
    if (cache->total_bytes >= cache->entries[idx].body_len) {
        cache->total_bytes -= cache->entries[idx].body_len;
    } else {
        cache->total_bytes = 0;
    }
    free(cache->entries[idx].body);
    memset(&cache->entries[idx], 0, sizeof(cache->entries[idx]));
    if (cache->count > 0) cache->count--;
}

void cf_cache_clear(CfSubresCache *cache)
{
    if (!cache) return;
    for (size_t i = 0; i < CF_CACHE_MAX_CAPACITY; ++i) {
        free_slot(cache, i);
    }
    cache->count = 0;
    cache->total_bytes = 0;
}

void cf_cache_destroy(CfSubresCache *cache)
{
    cf_cache_clear(cache);
}

static bool contains_ci(const char *haystack, const char *needle)
{
    if (!haystack || !needle || !*needle) return false;
    size_t nlen = strlen(needle);
    for (const char *p = haystack; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            ++i;
        }
        if (i == nlen) return true;
    }
    return false;
}

bool cf_cache_is_storable(const CfCachePutRequest *req)
{
    if (!req || !req->url || !req->url[0] || !req->body || req->body_len == 0) return false;
    if (!req->method || strcmp(req->method, "GET") != 0) return false;
    if (req->status_code != 200) return false;
    if (req->is_incognito) return false;
    if (req->request_has_authorization) return false;

    if (req->raw_response_headers && req->raw_response_headers[0]) {
        const char *h = req->raw_response_headers;
        if (contains_ci(h, "no-store")) return false;
        if (contains_ci(h, "private")) return false;
        if (contains_ci(h, "no-cache")) return false;
        if (contains_ci(h, "max-age=0")) return false;
        if (contains_ci(h, "set-cookie:")) return false;
        if (contains_ci(h, "vary: *") || contains_ci(h, "vary:*")) return false;
    }
    return true;
}

static bool evict_oldest(CfSubresCache *cache)
{
    size_t oldest_idx = CF_CACHE_MAX_CAPACITY;
    uint64_t oldest_seq = UINT64_MAX;
    for (size_t i = 0; i < CF_CACHE_MAX_CAPACITY; ++i) {
        if (cache->entries[i].in_use && cache->entries[i].inserted_seq < oldest_seq) {
            oldest_seq = cache->entries[i].inserted_seq;
            oldest_idx = i;
        }
    }
    if (oldest_idx == CF_CACHE_MAX_CAPACITY) return false;
    free_slot(cache, oldest_idx);
    cache->evictions++;
    return true;
}

bool cf_cache_put(CfSubresCache *cache, const CfCachePutRequest *req)
{
    if (!cache || !req) return false;
    if (!cf_cache_is_storable(req)) {
        if (req->is_incognito || req->request_has_authorization ||
            (req->raw_response_headers && req->raw_response_headers[0])) {
            cache->rejected_private++;
        }
        return false;
    }
    if (req->body_len > cache->budget.max_item_bytes || req->body_len > cache->budget.max_total_bytes) {
        cache->rejected_oversize++;
        return false;
    }

    const char *profile = (req->profile_id && req->profile_id[0]) ? req->profile_id : "default";

    /* Remove duplicatas exatas para o mesmo (profile_id, url). */
    for (size_t i = 0; i < CF_CACHE_MAX_CAPACITY; ++i) {
        if (cache->entries[i].in_use &&
            strcmp(cache->entries[i].profile_id, profile) == 0 &&
            strcmp(cache->entries[i].url, req->url) == 0) {
            free_slot(cache, i);
            cache->deduplications++;
        }
    }

    while (cache->count >= cache->budget.max_items ||
           (cache->total_bytes + req->body_len > cache->budget.max_total_bytes && cache->count > 0)) {
        if (!evict_oldest(cache)) break;
    }

    if (cache->count >= cache->budget.max_items ||
        cache->total_bytes + req->body_len > cache->budget.max_total_bytes) {
        return false;
    }

    size_t slot = CF_CACHE_MAX_CAPACITY;
    for (size_t i = 0; i < CF_CACHE_MAX_CAPACITY; ++i) {
        if (!cache->entries[i].in_use) {
            slot = i;
            break;
        }
    }
    if (slot == CF_CACHE_MAX_CAPACITY) return false;

    uint8_t *copy = (uint8_t *)malloc(req->body_len);
    if (!copy) return false;
    memcpy(copy, req->body, req->body_len);

    CfCacheEntry *e = &cache->entries[slot];
    e->in_use = true;
    strncpy(e->profile_id, profile, sizeof(e->profile_id) - 1);
    e->profile_id[sizeof(e->profile_id) - 1] = '\0';
    strncpy(e->url, req->url, sizeof(e->url) - 1);
    e->url[sizeof(e->url) - 1] = '\0';
    strncpy(e->mime, (req->mime && req->mime[0]) ? req->mime : "application/octet-stream", sizeof(e->mime) - 1);
    e->mime[sizeof(e->mime) - 1] = '\0';
    e->status_code = req->status_code;
    e->body = copy;
    e->body_len = req->body_len;
    e->inserted_seq = ++cache->next_seq;

    cache->count++;
    cache->total_bytes += req->body_len;
    return true;
}

bool cf_cache_get(CfSubresCache *cache, const char *profile_id, bool is_incognito,
                  const char *url, const uint8_t **out_body, size_t *out_len,
                  int *out_status, const char **out_mime)
{
    if (!cache || !url || !url[0] || is_incognito) {
        if (cache) cache->misses++;
        return false;
    }
    const char *profile = (profile_id && profile_id[0]) ? profile_id : "default";
    for (size_t i = 0; i < CF_CACHE_MAX_CAPACITY; ++i) {
        if (cache->entries[i].in_use &&
            strcmp(cache->entries[i].profile_id, profile) == 0 &&
            strcmp(cache->entries[i].url, url) == 0) {
            if (out_body) *out_body = cache->entries[i].body;
            if (out_len) *out_len = cache->entries[i].body_len;
            if (out_status) *out_status = cache->entries[i].status_code;
            if (out_mime) *out_mime = cache->entries[i].mime;
            cache->hits++;
            return true;
        }
    }
    cache->misses++;
    return false;
}

size_t cf_cache_clear_profile(CfSubresCache *cache, const char *profile_id)
{
    if (!cache || !profile_id || !profile_id[0]) return 0;
    size_t removed = 0;
    for (size_t i = 0; i < CF_CACHE_MAX_CAPACITY; ++i) {
        if (cache->entries[i].in_use && strcmp(cache->entries[i].profile_id, profile_id) == 0) {
            free_slot(cache, i);
            removed++;
        }
    }
    return removed;
}
