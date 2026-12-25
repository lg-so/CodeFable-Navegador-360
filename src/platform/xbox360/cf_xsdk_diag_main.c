/*
 * CodeFable Navegador 360 — Modo de Diagnostico Nativo (Xbox 360 / XSDK).
 *
 * IMPORTANTE: Este executavel e um PROGRAMA DE DIAGNOSTICO (nao e o navegador
 * web completo). Ele comprova a menor compilacao possivel sobre o XSDK aberto:
 *   1. Desenha texto em 720p na TV (xsdk_present + xsdk_text);
 *   2. Mede e exibe RAM fisica disponivel (MmQueryStatistics);
 *   3. Exibe eventos de entrada e sua origem (controle, teclado USB se patchado,
 *      e status honesto de mouse USB), SEM registrar texto digitado;
 *   4. Permite sair com seguranca para o Aurora/dashboard pressionando BACK ou ESC.
 */

#include "../../core/cf_input.h"
#include "../cf_platform.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef CF_TARGET_XBOX360_XSDK

#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/text.h"

extern void cf_xsdk_get_platform_adapter(CfPlatformAdapter *out_adapter);

enum {
    DIAG_BUFFERS = 2,
    DIAG_SWAP_INTERVAL = 1,
    DIAG_BEGIN_TIMEOUT_MS = 5000,
    DIAG_BG_ARGB = 0xFF0B1120u,
    DIAG_TITLE_ARGB = 0xFF38BDF8u,
    DIAG_TEXT_ARGB = 0xFFE2E8F0u,
    DIAG_WARN_ARGB = 0xFFFBBF24u,
    DIAG_OK_ARGB = 0xFF34D399u
};

int main(void)
{
    xsdk_log_write("CodeFableDiag360: iniciando modo de diagnostico nativo XSDK");

    CfPlatformAdapter plat;
    memset(&plat, 0, sizeof(plat));
    cf_xsdk_get_platform_adapter(&plat);

    /* Contexto opaco alocado estaticamente (suficiente para CfXsdkInputCtx). */
    static uint64_t plat_ctx_storage[32];
    plat.init(plat_ctx_storage);

    CfInputHardwareCaps caps;
    memset(&caps, 0, sizeof(caps));
    plat.query_input_caps(plat_ctx_storage, &caps);
    xsdk_log_write("CodeFableDiag360: teclado_usb=%s", caps.usb_keyboard_status);
    xsdk_log_write("CodeFableDiag360: mouse_usb=%s", caps.usb_mouse_status);

    NTSTATUS st = xsdk_gpu_open();
    if (!NT_SUCCESS(st)) {
        xsdk_log_write("CodeFableDiag360: xsdk_gpu_open falhou: 0x%08X", (unsigned)st);
        return 1;
    }

    uint32_t width = 0, height = 0;
    st = xsdk_present_open(XSDK_DISPLAY_720P, DIAG_BUFFERS, DIAG_SWAP_INTERVAL, &width, &height);
    if (!NT_SUCCESS(st)) {
        xsdk_log_write("CodeFableDiag360: xsdk_present_open falhou: 0x%08X", (unsigned)st);
        xsdk_gpu_close();
        return 1;
    }

    st = xsdk_text_open();
    if (!NT_SUCCESS(st)) {
        xsdk_log_write("CodeFableDiag360: xsdk_text_open falhou: 0x%08X", (unsigned)st);
        xsdk_present_close();
        xsdk_gpu_close();
        return 1;
    }

    CfInputRouter router;
    cf_input_router_init(&router, (int32_t)width, (int32_t)height, 0, 0, 32, 100);
    router.diag.mouse_hw_api_available = caps.usb_mouse_api_available;

    bool running = true;
    uint32_t frames = 0;
    CfMemorySnapshot mem;
    memset(&mem, 0, sizeof(mem));

    while (running) {
        if ((frames % 30u) == 0u) {
            plat.query_memory(plat_ctx_storage, &mem);
        }

        CfInputEvent events[16];
        size_t n = plat.poll_input(plat_ctx_storage, events, 16);
        for (size_t i = 0; i < n; ++i) {
            CfBrowserAction act = cf_input_route_event(&router, &events[i], CF_FOCUS_MENU);
            if (act.kind == CF_ACTION_SAFE_EXIT || act.kind == CF_ACTION_CANCEL_OR_BLUR) {
                running = false;
                break;
            }
        }

        uint32_t fb_addr = 0;
        st = xsdk_present_begin(&fb_addr, DIAG_BEGIN_TIMEOUT_MS);
        if (!NT_SUCCESS(st)) {
            xsdk_log_write("CodeFableDiag360: xsdk_present_begin falhou: 0x%08X", (unsigned)st);
            break;
        }

        xsdk_gpu_set_target(width, height);

        char line_ram[160];
        snprintf(line_ram, sizeof(line_ram),
                 "RAM fisica: %u MiB livres / %u MiB totais (paginas 4K livres: %u)",
                 (unsigned)mem.free_ram_mb, (unsigned)mem.total_ram_mb, (unsigned)mem.available_pages_4k);

        char line_diag[200];
        cf_input_format_diag_line(&router.diag, line_diag, sizeof(line_diag));

        if (frames > 0u) {
            xsdk_text_draw(64, 48, 2, DIAG_TITLE_ARGB, "CodeFable Navegador 360 - MODO DIAGNOSTICO (XSDK)");
            xsdk_text_draw(64, 108, 1, DIAG_TEXT_ARGB, "Este executavel testa video 720p, RAM e entrada fisica. Nao e o navegador completo.");
            xsdk_text_draw(64, 152, 1, DIAG_OK_ARGB, line_ram);
            xsdk_text_draw(64, 196, 1, DIAG_TEXT_ARGB, "Teclado USB:");
            xsdk_text_draw(200, 196, 1, caps.usb_keyboard_api_available ? DIAG_OK_ARGB : DIAG_WARN_ARGB, caps.usb_keyboard_status);
            xsdk_text_draw(64, 232, 1, DIAG_TEXT_ARGB, "Mouse USB:");
            xsdk_text_draw(200, 232, 1, DIAG_WARN_ARGB, caps.usb_mouse_status);
            xsdk_text_draw(64, 280, 1, DIAG_TEXT_ARGB, "Ultimo evento (sem registrar texto digitado):");
            xsdk_text_draw(64, 312, 1, DIAG_TITLE_ARGB, line_diag);
            xsdk_text_draw(64, 620, 1, DIAG_OK_ARGB, "Pressione BACK (controle) ou ESC (teclado USB) para sair com seguranca.");
        }

        xsdk_gpu_resolve(fb_addr, width, height, DIAG_BG_ARGB);
        xsdk_present_end();
        frames++;
    }

    xsdk_text_close();
    xsdk_present_close();
    xsdk_gpu_close();
    plat.shutdown(plat_ctx_storage);
    xsdk_log_write("CodeFableDiag360: saida segura concluida (frames=%u, eventos=%u)",
                   (unsigned)frames, (unsigned)router.diag.total_events);
    return 0;
}

#else
int main(void)
{
    printf("CodeFableDiag360: compile com -DCF_TARGET_XBOX360_XSDK e toolchain powerpc-xsdk-elf.\n");
    return 0;
}
#endif
