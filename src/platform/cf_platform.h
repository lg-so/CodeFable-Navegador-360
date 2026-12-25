#ifndef CF_PLATFORM_H
#define CF_PLATFORM_H

#include "../core/cf_input.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t total_ram_mb;
    uint32_t free_ram_mb;
    uint32_t available_pages_4k;
    bool measured_on_hardware;
} CfMemorySnapshot;

typedef struct {
    bool gamepad_api_ok;
    bool usb_keyboard_api_available;
    bool usb_mouse_api_available;
    const char *usb_keyboard_status;
    const char *usb_mouse_status;
} CfInputHardwareCaps;

/* Contrato de adaptador de plataforma: separa leitura de hardware do roteamento. */
typedef struct {
    bool (*init)(void *ctx);
    void (*shutdown)(void *ctx);
    uint64_t (*now_ms)(void *ctx);
    bool (*query_memory)(void *ctx, CfMemorySnapshot *out);
    void (*query_input_caps)(void *ctx, CfInputHardwareCaps *out);
    /* Coleta ate max_events eventos pendentes de controle, teclado USB e mouse (se houver API). */
    size_t (*poll_input)(void *ctx, CfInputEvent *out_events, size_t max_events);
} CfPlatformAdapter;

#ifdef __cplusplus
}
#endif

#endif /* CF_PLATFORM_H */
