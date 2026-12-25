#ifndef CF_WASM_H
#define CF_WASM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CfWasmInstance CfWasmInstance;

/* Carrega modulo WebAssembly 1.0 interpretado (wasm3, MIT) com teto de 4 MiB de memoria linear. */
CfWasmInstance *cf_wasm_instantiate(const uint8_t *wasm_bytes, size_t len, char *err_buf, size_t err_cap);
void cf_wasm_destroy(CfWasmInstance *inst);

/* Chama funcao exportada (ate 4 argumentos int32/int64) retornando resultado int64. */
bool cf_wasm_call_i32(CfWasmInstance *inst, const char *func_name,
                      const int32_t *args, int argc, int32_t *out_ret,
                      char *err_buf, size_t err_cap);

#ifdef __cplusplus
}
#endif

#endif /* CF_WASM_H */
