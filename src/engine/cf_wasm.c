#include "cf_wasm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CF_ENABLE_WASM3
#include "wasm3.h"

struct CfWasmInstance {
    IM3Environment env;
    IM3Runtime rt;
    IM3Module mod;
    uint8_t *owned_bytes;
};

CfWasmInstance *cf_wasm_instantiate(const uint8_t *wasm_bytes, size_t len, char *err_buf, size_t err_cap)
{
    if (!wasm_bytes || len < 8 || len > 2u * 1024u * 1024u) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "modulo WebAssembly invalido ou excede 2 MiB");
        return NULL;
    }
    CfWasmInstance *inst = (CfWasmInstance *)calloc(1, sizeof(*inst));
    if (!inst) return NULL;
    inst->owned_bytes = (uint8_t *)malloc(len);
    if (!inst->owned_bytes) { free(inst); return NULL; }
    memcpy(inst->owned_bytes, wasm_bytes, len);

    inst->env = m3_NewEnvironment();
    inst->rt = m3_NewRuntime(inst->env, 16u * 1024u, NULL);
    if (!inst->env || !inst->rt) {
        cf_wasm_destroy(inst);
        return NULL;
    }
    M3Result r = m3_ParseModule(inst->env, &inst->mod, inst->owned_bytes, (uint32_t)len);
    if (r) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "WASM parse: %s", r);
        cf_wasm_destroy(inst);
        return NULL;
    }
    r = m3_LoadModule(inst->rt, inst->mod);
    if (r) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "WASM load: %s", r);
        m3_FreeModule(inst->mod);
        inst->mod = NULL;
        cf_wasm_destroy(inst);
        return NULL;
    }
    return inst;
}

void cf_wasm_destroy(CfWasmInstance *inst)
{
    if (!inst) return;
    if (inst->rt) m3_FreeRuntime(inst->rt);
    if (inst->env) m3_FreeEnvironment(inst->env);
    free(inst->owned_bytes);
    free(inst);
}

bool cf_wasm_call_i32(CfWasmInstance *inst, const char *func_name,
                      const int32_t *args, int argc, int32_t *out_ret,
                      char *err_buf, size_t err_cap)
{
    if (!inst || !func_name || argc < 0 || argc > 4) return false;
    IM3Function fn = NULL;
    M3Result r = m3_FindFunction(&fn, inst->rt, func_name);
    if (r || !fn) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "WASM funcao nao encontrada: %s", func_name);
        return false;
    }
    const void *ptrs[4] = { NULL, NULL, NULL, NULL };
    int32_t vals[4] = { 0, 0, 0, 0 };
    for (int i = 0; i < argc; ++i) {
        vals[i] = args[i];
        ptrs[i] = &vals[i];
    }
    r = m3_Call(fn, (uint32_t)argc, ptrs);
    if (r) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "WASM exec: %s", r);
        return false;
    }
    if (out_ret && m3_GetRetCount(fn) > 0) {
        int32_t rv = 0;
        const void *rptr[1] = { &rv };
        r = m3_GetResults(fn, 1, rptr);
        if (!r) *out_ret = rv;
    }
    return true;
}
#else
struct CfWasmInstance { int dummy; };
CfWasmInstance *cf_wasm_instantiate(const uint8_t *w, size_t l, char *e, size_t c)
{ (void)w; (void)l; if (e && c) snprintf(e, c, "WebAssembly desativado neste build"); return NULL; }
void cf_wasm_destroy(CfWasmInstance *i) { (void)i; }
bool cf_wasm_call_i32(CfWasmInstance *i, const char *f, const int32_t *a, int n, int32_t *r, char *e, size_t c)
{ (void)i; (void)f; (void)a; (void)n; (void)r; (void)e; (void)c; return false; }
#endif
