/*
 * CodeFable Navegador 360 v0.4 — Aplicativo Nativo Independente para Xbox 360 (XSDK).
 *
 * Novidades da v0.4:
 *  - fetch() e XMLHttpRequest verdadeiramente assincronos em fila de thread (HW thread 3) + FormData/multipart + AbortController
 *  - DOM/Eventos ampliados (borbulhamento, innerHTML real, closest/matches/dataset) + Shadow DOM + IndexedDB persistente
 *  - CSS Variables com fallback + seletores avancados (>, atributos, :first-child/:not/:checked) com especificidade
 *  - WebSockets nao-bloqueantes (poll com timeout 0 em CURLINFO_ACTIVESOCKET)
 *  - Produtividade completa: MouseKeys (Alt+Shift+M), Tab/Shift+Tab, Selecionar/Copiar/Recortar/Colar,
 *    Historico pesquisavel (about:history), Gerenciador de Downloads (about:downloads),
 *    Restauracao automatica de sessao e Modo Leitura para artigos/estudo (Ctrl+Alt+R)
 */

#include "../../core/cf_shell.h"
#include "../../engine/cf_async_loader.h"
#include "../../engine/cf_dom.h"
#include "../../engine/cf_image.h"
#include "../../engine/cf_js.h"
#include "../../engine/cf_media.h"
#include "../../engine/cf_net.h"
#include "../../engine/cf_reader.h"
#include "../../ui/cf_font.h"
#include "../../ui/cf_render.h"
#include "../cf_platform.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef CF_TARGET_XBOX360_XSDK

#include "xsdk/audio.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/texture.h"
#include "xsdk/thread.h"
#include "xsdk/xam.h"

extern void cf_xsdk_get_platform_adapter(CfPlatformAdapter *out_adapter);

static uint32_t g_fb[CF_FB_WIDTH * CF_FB_HEIGHT];
static uint32_t g_fb_swap[CF_FB_WIDTH * CF_FB_HEIGHT];

static const char *kBookmarksPath = "game:\\bookmarks.tsv";
static const char *kShortcutsPath = "game:\\shortcuts.tsv";
static const char *kCookiesPath   = "game:\\cookies.tsv";
static const char *kStoragePath   = "game:\\storage.tsv";
static const char *kIdbPath       = "game:\\idb.tsv";
static const char *kHistoryPath   = "game:\\history.tsv";
static const char *kDownloadsPath = "game:\\downloads.tsv";
static const char *kSessionPath   = "game:\\session.tsv";
static const char *kCaBundlePath  = "game:\\cacert.pem";
static const char *kFontRegPath   = "game:\\font.ttf";
static const char *kFontBoldPath  = "game:\\font_b.ttf";

static uint64_t now_us_mono(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

#include <sys/times.h>
clock_t times(struct tms *buf)
{
    if (buf) memset(buf, 0, sizeof(*buf));
    return (clock_t)(now_us_mono() / 10000u);
}

static int32_t font_w_cb(void *u, const char *s, int32_t px, bool bold) { return cf_font_measure_width((CfFontEngine *)u, s, px, bold); }
static int32_t font_h_cb(void *u, const char *s, int32_t max_w, int32_t px, bool bold, int32_t *lines) { return cf_font_measure_height((CfFontEngine *)u, s, max_w, px, bold, lines); }

static void utf8_to_utf16(const char *src, uint16_t *dst, size_t max_chars)
{
    size_t w = 0;
    const unsigned char *p = (const unsigned char *)(src ? src : "");
    while (*p && w + 1 < max_chars) {
        if (p[0] < 0x80u) { dst[w++] = p[0]; p += 1; }
        else if ((p[0] & 0xE0u) == 0xC0u && (p[1] & 0xC0u) == 0x80u) {
            dst[w++] = (uint16_t)(((p[0] & 0x1Fu) << 6) | (p[1] & 0x3Fu)); p += 2;
        } else { dst[w++] = '?'; p += 1; }
    }
    dst[w] = 0;
}

static void utf16_to_utf8(const uint16_t *src, char *dst, size_t cap)
{
    size_t w = 0;
    for (size_t i = 0; src && src[i] && w + 4 < cap; ++i) {
        uint16_t ch = src[i];
        if (ch < 0x80u) dst[w++] = (char)ch;
        else if (ch < 0x800u) {
            dst[w++] = (char)(0xC0u | (ch >> 6));
            dst[w++] = (char)(0x80u | (ch & 0x3Fu));
        } else {
            dst[w++] = (char)(0xE0u | (ch >> 12));
            dst[w++] = (char)(0x80u | ((ch >> 6) & 0x3Fu));
            dst[w++] = (char)(0x80u | (ch & 0x3Fu));
        }
    }
    dst[w] = '\0';
}

typedef struct {
    CfMediaPool *media;
    volatile bool running;
    bool opened;
    pthread_t thread;
} CfAudioFeeder;

static void *audio_feeder_main(void *arg)
{
    CfAudioFeeder *af = (CfAudioFeeder *)arg;
    xsdk_thread_move(4);
    float stereo[XSDK_AUDIO_FRAME_SAMPLES * 2];
    while (af->running) {
        float *hw_frame = NULL;
        NTSTATUS st = xsdk_audio_next_frame(40, &hw_frame);
        if (!NT_SUCCESS(st) || !hw_frame) continue;
        memset(hw_frame, 0, XSDK_AUDIO_FRAME_FLOATS * sizeof(float));
        if (cf_media_pool_mix_audio_48k(af->media, stereo, XSDK_AUDIO_FRAME_SAMPLES) > 0) {
            float *ch_l = hw_frame + XSDK_AUDIO_FRONT_LEFT * XSDK_AUDIO_FRAME_SAMPLES;
            float *ch_r = hw_frame + XSDK_AUDIO_FRONT_RIGHT * XSDK_AUDIO_FRAME_SAMPLES;
            for (int i = 0; i < XSDK_AUDIO_FRAME_SAMPLES; ++i) {
                ch_l[i] = stereo[i * 2];
                ch_r[i] = stereo[i * 2 + 1];
            }
        }
        xsdk_audio_queue_frame();
    }
    return NULL;
}

static void start_async_request(CfAsyncLoader *loader, CfBrowserShell *shell, CfUiRuntimeState *ui,
                                const CfHttpRequest *req, bool record_history)
{
    shell->settings.reader_mode = false;
    shell->last_error = CF_ERR_NONE;
    shell->last_error_message[0] = '\0';
    ui->loading = true;
    ui->address_selected_all = false;
    ui->input_selected_all = false;
    ui->load_progress_pct = 5;
    snprintf(ui->load_stage, sizeof(ui->load_stage), "Iniciando navegacao...");
    cf_async_loader_start(loader, shell, kCaBundlePath, req, record_history,
                          CF_FB_WIDTH - 64, shell->settings.zoom_pct, shell->settings.dark_theme,
                          NULL, NULL, NULL);
}

static void start_async_url(CfAsyncLoader *loader, CfBrowserShell *shell, CfUiRuntimeState *ui,
                            const char *raw_input, bool record_history)
{
    char resolved[CF_URL_MAX];
    cf_shell_resolve_omnibox(shell, raw_input, resolved, sizeof(resolved));
    CfHttpRequest req;
    memset(&req, 0, sizeof(req));
    req.method = "GET";
    req.url = resolved;
    start_async_request(loader, shell, ui, &req, record_history);
}

static void toggle_reader_mode(CfAsyncLoader *loader, CfBrowserShell *shell, CfDomDocument *doc,
                               CfJsEngine **js_ptr, CfFontEngine *font, CfUiRuntimeState *ui)
{
    if (shell->settings.reader_mode) {
        shell->settings.reader_mode = false;
        const CfTab *a = cf_tabs_active(&shell->tabs);
        start_async_url(loader, shell, ui, a ? a->url : "about:home", false);
        return;
    }
    char *rhtml = cf_reader_build_html(doc, shell->settings.dark_theme);
    if (!rhtml) return;
    char orig_url[CF_URL_MAX];
    snprintf(orig_url, sizeof(orig_url), "%s", doc->base_url);
    if (*js_ptr) { cf_js_destroy(*js_ptr); *js_ptr = NULL; }
    cf_dom_parse_html(doc, orig_url, rhtml);
    free(rhtml);
    cf_dom_set_text_measurer(doc, font_w_cb, font_h_cb, font);
    cf_dom_recompute_styles_ex(doc, CF_FB_WIDTH - 64, shell->settings.dark_theme);
    cf_dom_layout(doc, CF_FB_WIDTH - 64, shell->settings.zoom_pct);
    if (shell->tabs.count > 0) shell->tabs.tabs[shell->tabs.active_index].scroll_y = 0;
    shell->settings.reader_mode = true;
    snprintf(ui->status_toast, sizeof(ui->status_toast), "Modo Leitura ativado (Ctrl+Alt+R para voltar).");
}

static void commit_async_result(CfAsyncLoader *loader, CfBrowserShell *shell, CfDomDocument *doc,
                                CfMediaPool *media, CfJsEngine **js_ptr, CfFontEngine *font,
                                CfUiRuntimeState *ui)
{
    CfAsyncStatus st;
    if (!cf_async_loader_take_result(loader, doc, media, &st)) return;

    ui->loading = false;
    ui->load_progress_pct = 0;
    ui->load_stage[0] = '\0';

    if (st.state == CF_LOAD_CANCELLED) {
        snprintf(ui->status_toast, sizeof(ui->status_toast), "Carregamento cancelado.");
        return;
    }
    if (st.state == CF_LOAD_FAILED) {
        cf_shell_set_error(shell, st.error_cat, st.error_detail);
        return;
    }
    if (st.saved_as_download) {
        cf_downloads_save_log(&shell->downloads, kDownloadsPath);
        snprintf(ui->status_toast, sizeof(ui->status_toast), "Download salvo em: %s", st.download_path);
        return;
    }

    if (*js_ptr) { cf_js_destroy(*js_ptr); *js_ptr = NULL; }

    cf_security_init(&shell->security);
    if (st.csp_header[0]) cf_security_parse_csp(&shell->security, st.csp_header);

    cf_dom_set_text_measurer(doc, font_w_cb, font_h_cb, font);
    cf_dom_recompute_styles_ex(doc, CF_FB_WIDTH - 64, shell->settings.dark_theme);
    cf_dom_layout(doc, CF_FB_WIDTH - 64, shell->settings.zoom_pct);

    const char *title = doc->title[0] ? doc->title : st.final_url;
    if (st.record_history) {
        cf_tabs_navigate_active(&shell->tabs, st.final_url, title);
    }
    const CfTab *act = cf_tabs_active(&shell->tabs);
    cf_history_add(&shell->history, st.final_url, title, (int64_t)time(NULL), act ? act->incognito : false);

    *js_ptr = cf_js_create(doc, shell, kCaBundlePath);
    if (*js_ptr) {
        char js_err[160];
        if (!cf_js_run_document_scripts(*js_ptr, js_err, sizeof(js_err))) {
            cf_shell_set_error(shell, CF_ERR_JAVASCRIPT, js_err);
        }
        cf_dom_layout(doc, CF_FB_WIDTH - 64, shell->settings.zoom_pct);
    }

    snprintf(ui->address_edit, sizeof(ui->address_edit), "%s", st.final_url);
    if (strncmp(st.final_url, "about:shortcuts", 15) == 0) {
        cf_shortcuts_save(&shell->shortcuts, kShortcutsPath);
    }
    snprintf(ui->status_toast, sizeof(ui->status_toast),
             st.from_cache ? "Carregado do cache seguro." : "Página carregada.");
}

static void submit_dom_form(CfAsyncLoader *loader, CfBrowserShell *shell, CfDomDocument *doc,
                            CfUiRuntimeState *ui, int32_t form_idx)
{
    if (form_idx < 0 || (size_t)form_idx >= doc->node_count) return;
    const CfDomNode *fn = &doc->nodes[form_idx];
    char target[CF_URL_MAX];
    cf_dom_resolve_url(doc->base_url, fn->action[0] ? fn->action : doc->base_url, target, sizeof(target));

    bool is_post = (fn->method[0] && (fn->method[0] == 'p' || fn->method[0] == 'P'));
    bool is_multipart = (strstr(fn->enctype, "multipart") != NULL);

    if (is_post) {
        char payload[4096];
        char ct[128];
        if (is_multipart) {
            const char *b = "----CodeFable360FormBoundary";
            cf_dom_serialize_form_multipart(doc, form_idx, b, payload, sizeof(payload));
            snprintf(ct, sizeof(ct), "multipart/form-data; boundary=%s", b);
        } else {
            cf_dom_serialize_form(doc, form_idx, payload, sizeof(payload));
            snprintf(ct, sizeof(ct), "application/x-www-form-urlencoded");
        }
        CfHttpRequest req;
        memset(&req, 0, sizeof(req));
        req.method = "POST";
        req.url = target;
        req.post_body = payload;
        req.post_body_len = strlen(payload);
        req.content_type = ct;
        start_async_request(loader, shell, ui, &req, true);
    } else {
        char payload[2048];
        cf_dom_serialize_form(doc, form_idx, payload, sizeof(payload));
        char get_url[CF_URL_MAX];
        snprintf(get_url, sizeof(get_url), "%s%s%s", target, strchr(target, '?') ? "&" : "?", payload);
        start_async_url(loader, shell, ui, get_url, true);
    }
}

static void scroll_node_into_view(CfBrowserShell *shell, const CfDomDocument *doc, int32_t node_idx)
{
    if (!shell || !doc || node_idx < 0 || (size_t)node_idx >= doc->node_count || shell->tabs.count == 0) return;
    CfTab *t = &shell->tabs.tabs[shell->tabs.active_index];
    int32_t ny = doc->nodes[node_idx].box_y;
    int32_t nh = doc->nodes[node_idx].box_h;
    if (ny < t->scroll_y) t->scroll_y = ny > 20 ? ny - 20 : 0;
    else if (ny + nh > t->scroll_y + 540) t->scroll_y = ny + nh - 500;
}

static void present_fb_to_screen(uint32_t fb_addr, uint32_t width, uint32_t height)
{
    XsdkTexture tex;
    if (!NT_SUCCESS(xsdk_texture_init(&tex, XSDK_FORMAT_A8R8G8B8, width, height, 1, true))) return;
    xsdk_texture_attach(&tex, xsdk_present_pixels(fb_addr));
    size_t total = (size_t)width * (size_t)height;
    for (size_t i = 0; i < total; ++i) g_fb_swap[i] = __builtin_bswap32(g_fb[i]);
    xsdk_texture_upload(&tex, 0, g_fb_swap, width * 4u);
    __asm__ __volatile__("sync" ::: "memory");
}

int main(void)
{
    xsdk_log_write("CodeFableNavegador360 v0.4: iniciando sobre XSDK");
    cf_net_global_init();

    CfPlatformAdapter plat;
    memset(&plat, 0, sizeof(plat));
    cf_xsdk_get_platform_adapter(&plat);
    static uint64_t plat_ctx[32];
    plat.init(plat_ctx);

    static CfBrowserShell shell;
    cf_shell_init(&shell, CF_CACHE_POLICY_OPTIMIZED);
    cf_shell_load_bookmarks(&shell, kBookmarksPath);
    cf_cookies_load(&shell.cookies, kCookiesPath);
    cf_storage_load(&shell.local_storage, kStoragePath);
    cf_idb_load(&shell.idb, kIdbPath);
    cf_history_load(&shell.history, kHistoryPath);
    cf_downloads_load_log(&shell.downloads, kDownloadsPath);
    cf_shortcuts_load(&shell.shortcuts, kShortcutsPath);

    static CfFontEngine font;
    cf_font_init(&font, kFontRegPath, kFontBoldPath);

    static CfDomDocument doc;
    cf_dom_init(&doc);
    cf_dom_set_text_measurer(&doc, font_w_cb, font_h_cb, &font);

    static CfMediaPool media;
    cf_media_pool_init(&media);

    static CfAsyncLoader loader;
    cf_async_loader_init(&loader);
    CfJsEngine *js = NULL;

    CfAudioFeeder audio_feeder;
    memset(&audio_feeder, 0, sizeof(audio_feeder));
    audio_feeder.media = &media;
    if (NT_SUCCESS(xsdk_audio_open(0))) {
        audio_feeder.opened = true;
        audio_feeder.running = true;
        media.hw_audio_active = true;
        if (pthread_create(&audio_feeder.thread, NULL, audio_feeder_main, &audio_feeder) != 0) {
            audio_feeder.running = false;
            media.hw_audio_active = false;
            xsdk_audio_close();
            audio_feeder.opened = false;
        }
    }

    CfUiRuntimeState ui;
    memset(&ui, 0, sizeof(ui));
    ui.font = &font;
    ui.media = &media;
    plat.query_input_caps(plat_ctx, &ui.caps);
    plat.query_memory(plat_ctx, &ui.mem);
    shell.input.diag.mouse_hw_api_available = ui.caps.usb_mouse_api_available;

    NTSTATUS st = xsdk_gpu_open();
    if (!NT_SUCCESS(st)) return 1;
    uint32_t width = 0, height = 0;
    st = xsdk_present_open(XSDK_DISPLAY_720P, 2, 1, &width, &height);
    if (!NT_SUCCESS(st)) { xsdk_gpu_close(); return 1; }

    /* Restaura sessao anterior automaticamente se houver abas salvas */
    const char *start_url = "about:home";
    if (cf_session_restore(&shell.tabs, kSessionPath) > 0) {
        const CfTab *a = cf_tabs_active(&shell.tabs);
        if (a && a->url[0]) start_url = a->url;
        snprintf(ui.status_toast, sizeof(ui.status_toast), "Sessao anterior restaurada (%u abas).", (unsigned)shell.tabs.count);
    }
    start_async_url(&loader, &shell, &ui, start_url, false);

    XAM_OVERLAPPED osk_ov;
    uint16_t osk_title[64], osk_desc[96], osk_def[256], osk_out[256];
    bool osk_active = false;
    int osk_target_node = -1;
    char clipboard[512] = { 0 };

    bool running = true;
    int dirty_buffers = 2;
    uint32_t frames = 0;

    while (running) {
        uint64_t now_ms = plat.now_ms(plat_ctx);

        if (ui.loading) {
            CfAsyncStatus ast;
            cf_async_loader_status(&loader, &ast);
            if (ast.state == CF_LOAD_RUNNING) {
                if (ast.progress_pct != ui.load_progress_pct || strcmp(ast.stage_label, ui.load_stage) != 0) {
                    ui.load_progress_pct = ast.progress_pct;
                    snprintf(ui.load_stage, sizeof(ui.load_stage), "%s", ast.stage_label);
                    dirty_buffers = 2;
                }
            } else if (ast.state != CF_LOAD_IDLE) {
                commit_async_result(&loader, &shell, &doc, &media, &js, &font, &ui);
                dirty_buffers = 2;
            }
        }

        if (cf_image_pool_tick(&doc.images, now_ms)) dirty_buffers = 2;
        if (cf_media_pool_tick(&media, now_ms)) dirty_buffers = 2;

        if ((frames % 60u) == 0u) {
            plat.query_memory(plat_ctx, &ui.mem);
            cf_tabs_handle_memory_pressure(&shell.tabs, ui.mem.free_ram_mb, false);
            if (ui.mem.free_ram_mb > 0 && ui.mem.free_ram_mb < 96u) cf_font_trim_cache(&font);
            if (ui.diag_mode) dirty_buffers = 2;
        }

        if (js) {
            char terr[160] = { 0 };
            if (cf_js_pump_timers(js, now_ms, terr, sizeof(terr)) > 0) {
                if (terr[0]) cf_shell_set_error(&shell, CF_ERR_JAVASCRIPT, terr);
                cf_dom_layout(&doc, CF_FB_WIDTH - 64, shell.settings.zoom_pct);
                dirty_buffers = 2;
            }
            ui.active_websockets = cf_js_active_websockets(js);
            ui.pending_async_net = cf_js_pending_async_net(js);
        } else {
            ui.active_websockets = 0;
            ui.pending_async_net = 0;
        }

        if (osk_active) {
            uint32_t len = 0;
            uint32_t r = xsdk_xam_wait(&osk_ov, 0, &len);
            if (r != ERROR_IO_INCOMPLETE) {
                osk_active = false;
                dirty_buffers = 2;
                if (r == ERROR_SUCCESS) {
                    char utf8[CF_URL_MAX];
                    utf16_to_utf8(osk_out, utf8, sizeof(utf8));
                    if (osk_target_node < 0) {
                        start_async_url(&loader, &shell, &ui, utf8, true);
                        shell.focus = CF_FOCUS_PAGE_CONTENT;
                    } else {
                        cf_dom_set_value(&doc, osk_target_node, utf8);
                        if (strcmp(doc.nodes[osk_target_node].type, "password") != 0) {
                            cf_tabs_set_form_draft(&shell.tabs, utf8, true);
                        }
                    }
                }
            }
        }

        CfInputEvent events[16];
        size_t n = osk_active ? 0 : plat.poll_input(plat_ctx, events, 16);
        if (n > 0) dirty_buffers = 2;

        for (size_t i = 0; i < n && running; ++i) {
            CfBrowserAction act = cf_input_route_event(&shell.input, &events[i], shell.focus);
            shell.settings.mousekeys_enabled = shell.input.mousekeys_enabled;

            if (act.kind == CF_ACTION_SCROLL_WHEEL) {
                if (shell.tabs.count > 0) {
                    CfTab *t = &shell.tabs.tabs[shell.tabs.active_index];
                    t->scroll_y += act.wheel_y;
                    if (t->scroll_y < 0) t->scroll_y = 0;
                    int32_t max_s = doc.content_height - 560;
                    if (max_s < 0) max_s = 0;
                    if (t->scroll_y > max_s) t->scroll_y = max_s;
                }
            } else if (act.kind == CF_ACTION_TOGGLE_MOUSEKEYS) {
                snprintf(ui.status_toast, sizeof(ui.status_toast),
                         shell.settings.mousekeys_enabled ? "MouseKeys ATIVADO (use o teclado numerico)." : "MouseKeys desativado.");
            } else if (act.kind == CF_ACTION_TOGGLE_READER_MODE) {
                toggle_reader_mode(&loader, &shell, &doc, &js, &font, &ui);
            } else if (act.kind == CF_ACTION_OPEN_HISTORY) {
                start_async_url(&loader, &shell, &ui, "about:history", true);
            } else if (act.kind == CF_ACTION_OPEN_DOWNLOADS) {
                start_async_url(&loader, &shell, &ui, "about:downloads", true);
            } else if (act.kind == CF_ACTION_FOCUS_NEXT || act.kind == CF_ACTION_FOCUS_PREV) {
                int32_t next = cf_dom_next_focusable(&doc, doc.focused_node, act.kind == CF_ACTION_FOCUS_PREV);
                if (next >= 0) {
                    doc.focused_node = next;
                    ui.input_selected_all = false;
                    CfDomNode *nd = &doc.nodes[next];
                    shell.focus = nd->focusable
                        ? ((strcmp(nd->type, "password") == 0) ? CF_FOCUS_PAGE_PASSWORD : CF_FOCUS_PAGE_TEXT_INPUT)
                        : CF_FOCUS_PAGE_CONTENT;
                    scroll_node_into_view(&shell, &doc, next);
                    if (js) { char jerr[128] = { 0 }; cf_js_dispatch_event(js, next, "focus", jerr, sizeof(jerr)); }
                }
            } else if (act.kind == CF_ACTION_HISTORY_BACK) {
                const char *u = cf_tabs_go_back(&shell.tabs);
                if (u) start_async_url(&loader, &shell, &ui, u, false);
            } else if (act.kind == CF_ACTION_HISTORY_FORWARD) {
                const char *u = cf_tabs_go_forward(&shell.tabs);
                if (u) start_async_url(&loader, &shell, &ui, u, false);
            } else if (act.kind == CF_ACTION_FOCUS_ADDRESS_BAR) {
                shell.focus = CF_FOCUS_ADDRESS_BAR;
                ui.address_selected_all = true;
                ui.menu_open = false;
            } else if (act.kind == CF_ACTION_NEW_TAB) {
                cf_tabs_open(&shell.tabs, "about:home", false);
                shell.focus = CF_FOCUS_ADDRESS_BAR;
                start_async_url(&loader, &shell, &ui, "about:home", false);
            } else if (act.kind == CF_ACTION_CLOSE_TAB) {
                CfTabCloseResult cr = cf_tabs_close(&shell.tabs, shell.tabs.active_index, false);
                if (cr == CF_TAB_CLOSE_NEEDS_CONFIRM_DIRTY_FORM) {
                    snprintf(ui.status_toast, sizeof(ui.status_toast), "Formulario alterado! Salve antes de fechar.");
                } else {
                    const CfTab *a = cf_tabs_active(&shell.tabs);
                    start_async_url(&loader, &shell, &ui, a ? a->url : "about:home", false);
                }
            } else if (act.kind == CF_ACTION_NEXT_TAB || act.kind == CF_ACTION_PREV_TAB) {
                if (shell.tabs.count > 1) {
                    size_t next = (act.kind == CF_ACTION_NEXT_TAB)
                        ? (shell.tabs.active_index + 1) % shell.tabs.count
                        : (shell.tabs.active_index + shell.tabs.count - 1) % shell.tabs.count;
                    cf_tabs_switch(&shell.tabs, next);
                    const CfTab *a = cf_tabs_active(&shell.tabs);
                    start_async_url(&loader, &shell, &ui, a ? a->url : "about:home", false);
                }
            } else if (act.kind == CF_ACTION_RELOAD) {
                const CfTab *a = cf_tabs_active(&shell.tabs);
                start_async_url(&loader, &shell, &ui, a ? a->url : "about:home", false);
            } else if (act.kind == CF_ACTION_ZOOM_IN) {
                if (shell.settings.zoom_pct < 200) shell.settings.zoom_pct += 25;
                cf_dom_layout(&doc, CF_FB_WIDTH - 64, shell.settings.zoom_pct);
            } else if (act.kind == CF_ACTION_ZOOM_OUT) {
                if (shell.settings.zoom_pct > 75) shell.settings.zoom_pct -= 25;
                cf_dom_layout(&doc, CF_FB_WIDTH - 64, shell.settings.zoom_pct);
            } else if (act.kind == CF_ACTION_ZOOM_RESET) {
                shell.settings.zoom_pct = 100;
                cf_dom_layout(&doc, CF_FB_WIDTH - 64, shell.settings.zoom_pct);
            } else if (act.kind == CF_ACTION_TOGGLE_FULLSCREEN) {
                shell.settings.fullscreen = !shell.settings.fullscreen;
            } else if (act.kind == CF_ACTION_SELECT_ALL) {
                if (shell.focus == CF_FOCUS_ADDRESS_BAR) ui.address_selected_all = true;
                else if (doc.focused_node >= 0 && doc.nodes[doc.focused_node].focusable) ui.input_selected_all = true;
                snprintf(ui.status_toast, sizeof(ui.status_toast), "Todo o texto selecionado.");
            } else if (act.kind == CF_ACTION_COPY || act.kind == CF_ACTION_CUT) {
                if (shell.focus == CF_FOCUS_ADDRESS_BAR) {
                    snprintf(clipboard, sizeof(clipboard), "%s", ui.address_edit);
                    if (act.kind == CF_ACTION_CUT) { ui.address_edit[0] = '\0'; ui.address_selected_all = false; }
                    snprintf(ui.status_toast, sizeof(ui.status_toast), act.kind == CF_ACTION_CUT ? "Endereco recortado." : "Endereco copiado.");
                } else if (doc.focused_node >= 0 && doc.nodes[doc.focused_node].value) {
                    snprintf(clipboard, sizeof(clipboard), "%s", doc.nodes[doc.focused_node].value);
                    if (act.kind == CF_ACTION_CUT) { cf_dom_set_value(&doc, doc.focused_node, ""); ui.input_selected_all = false; }
                    snprintf(ui.status_toast, sizeof(ui.status_toast), act.kind == CF_ACTION_CUT ? "Texto recortado." : "Texto copiado.");
                } else if (doc.focused_node >= 0 && doc.nodes[doc.focused_node].text) {
                    snprintf(clipboard, sizeof(clipboard), "%s", doc.nodes[doc.focused_node].text);
                    snprintf(ui.status_toast, sizeof(ui.status_toast), "Trecho copiado.");
                }
            } else if (act.kind == CF_ACTION_PASTE && clipboard[0]) {
                if (shell.focus == CF_FOCUS_ADDRESS_BAR) {
                    if (ui.address_selected_all) { ui.address_edit[0] = '\0'; ui.address_selected_all = false; }
                    strncat(ui.address_edit, clipboard, sizeof(ui.address_edit) - strlen(ui.address_edit) - 1);
                } else if (doc.focused_node >= 0 && doc.nodes[doc.focused_node].focusable) {
                    const char *cur = (!ui.input_selected_all && doc.nodes[doc.focused_node].value) ? doc.nodes[doc.focused_node].value : "";
                    ui.input_selected_all = false;
                    char joined[512];
                    snprintf(joined, sizeof(joined), "%s%s", cur, clipboard);
                    cf_dom_set_value(&doc, doc.focused_node, joined);
                }
            } else if (act.kind == CF_ACTION_FIND_IN_PAGE) {
                ui.find_open = !ui.find_open;
                if (ui.find_open) {
                    shell.focus = CF_FOCUS_FIND_BAR;
                    ui.find_query[0] = '\0';
                    ui.find_match_node = -1;
                    ui.find_match_total = 0;
                    ui.find_match_cur = 0;
                } else {
                    shell.focus = CF_FOCUS_PAGE_CONTENT;
                }
            } else if (act.kind == CF_ACTION_INSERT_TEXT) {
                if (shell.focus == CF_FOCUS_FIND_BAR && ui.find_open) {
                    strncat(ui.find_query, act.utf8, sizeof(ui.find_query) - strlen(ui.find_query) - 1);
                    int32_t hits[64];
                    ui.find_match_total = cf_dom_find_in_page(&doc, ui.find_query, hits, 64);
                    ui.find_match_cur = 0;
                    ui.find_match_node = ui.find_match_total > 0 ? hits[0] : -1;
                    if (ui.find_match_node >= 0 && shell.tabs.count > 0) {
                        int32_t ty = doc.nodes[ui.find_match_node].box_y - 120;
                        shell.tabs.tabs[shell.tabs.active_index].scroll_y = ty > 0 ? ty : 0;
                    }
                } else if (shell.focus == CF_FOCUS_ADDRESS_BAR) {
                    if (ui.address_selected_all) { ui.address_edit[0] = '\0'; ui.address_selected_all = false; }
                    strncat(ui.address_edit, act.utf8, sizeof(ui.address_edit) - strlen(ui.address_edit) - 1);
                } else if (doc.focused_node >= 0 && doc.nodes[doc.focused_node].focusable) {
                    const char *cur = (!ui.input_selected_all && doc.nodes[doc.focused_node].value) ? doc.nodes[doc.focused_node].value : "";
                    ui.input_selected_all = false;
                    char joined[512];
                    snprintf(joined, sizeof(joined), "%s%s", cur, act.utf8);
                    cf_dom_set_value(&doc, doc.focused_node, joined);
                    if (strcmp(doc.nodes[doc.focused_node].type, "password") != 0) {
                        cf_tabs_set_form_draft(&shell.tabs, joined, true);
                    }
                    if (js) { char jerr[128] = { 0 }; cf_js_dispatch_event(js, doc.focused_node, "input", jerr, sizeof(jerr)); }
                }
            } else if (act.kind == CF_ACTION_SUBMIT) {
                if (shell.focus == CF_FOCUS_FIND_BAR && ui.find_open && ui.find_query[0]) {
                    int32_t hits[64];
                    ui.find_match_total = cf_dom_find_in_page(&doc, ui.find_query, hits, 64);
                    if (ui.find_match_total > 0) {
                        ui.find_match_cur = (ui.find_match_cur + 1) % ui.find_match_total;
                        ui.find_match_node = hits[ui.find_match_cur];
                        if (shell.tabs.count > 0) {
                            int32_t ty = doc.nodes[ui.find_match_node].box_y - 120;
                            shell.tabs.tabs[shell.tabs.active_index].scroll_y = ty > 0 ? ty : 0;
                        }
                    }
                } else if (shell.focus == CF_FOCUS_ADDRESS_BAR) {
                    start_async_url(&loader, &shell, &ui, ui.address_edit, true);
                    shell.focus = CF_FOCUS_PAGE_CONTENT;
                }
            } else if (act.kind == CF_ACTION_FORWARD_KEY_TO_PAGE) {
                if (act.key_code == CF_KEY_BACKSPACE) {
                    if (shell.focus == CF_FOCUS_ADDRESS_BAR) {
                        if (ui.address_selected_all) { ui.address_edit[0] = '\0'; ui.address_selected_all = false; }
                        else { size_t l = strlen(ui.address_edit); if (l > 0) ui.address_edit[l - 1] = '\0'; }
                    } else if (doc.focused_node >= 0 && doc.nodes[doc.focused_node].value) {
                        if (ui.input_selected_all) { cf_dom_set_value(&doc, doc.focused_node, ""); ui.input_selected_all = false; }
                        else { size_t l = strlen(doc.nodes[doc.focused_node].value); if (l > 0) doc.nodes[doc.focused_node].value[l - 1] = '\0'; }
                    }
                } else if (act.key_code == CF_KEY_ENTER && doc.focused_node >= 0) {
                    CfDomNode *nd = &doc.nodes[doc.focused_node];
                    if (strcmp(nd->tag, "a") == 0 && nd->href[0]) {
                        char tgt[CF_URL_MAX];
                        cf_dom_resolve_url(doc.base_url, nd->href, tgt, sizeof(tgt));
                        start_async_url(&loader, &shell, &ui, tgt, true);
                    } else if (strcmp(nd->tag, "button") == 0) {
                        char jerr[160] = { 0 };
                        if (js) cf_js_dispatch_event(js, doc.focused_node, "click", jerr, sizeof(jerr));
                        int32_t fidx = cf_dom_find_form(&doc, doc.focused_node);
                        if (fidx >= 0 && (!nd->type[0] || strcmp(nd->type, "submit") == 0)) {
                            bool prev = js ? cf_js_dispatch_event(js, fidx, "submit", jerr, sizeof(jerr)) : false;
                            if (!prev) submit_dom_form(&loader, &shell, &doc, &ui, fidx);
                        }
                        cf_dom_layout(&doc, CF_FB_WIDTH - 64, shell.settings.zoom_pct);
                    } else {
                        int32_t fidx = cf_dom_find_form(&doc, doc.focused_node);
                        if (fidx >= 0) {
                            char jerr[160] = { 0 };
                            bool prev = js ? cf_js_dispatch_event(js, fidx, "submit", jerr, sizeof(jerr)) : false;
                            if (!prev) submit_dom_form(&loader, &shell, &doc, &ui, fidx);
                            else cf_dom_layout(&doc, CF_FB_WIDTH - 64, shell.settings.zoom_pct);
                        }
                    }
                } else if (act.key_code == CF_KEY_PAD_B) {
                    if (ui.menu_open) ui.menu_open = false;
                    else if (ui.diag_mode) ui.diag_mode = false;
                    else if (ui.loading) cf_async_loader_cancel(&loader);
                    else {
                        const char *u = cf_tabs_go_back(&shell.tabs);
                        if (u) start_async_url(&loader, &shell, &ui, u, false);
                    }
                } else if (act.key_code == CF_KEY_PAD_START) {
                    ui.menu_open = !ui.menu_open;
                } else if (act.key_code == CF_KEY_PAD_BACK) {
                    running = false;
                } else if (act.key_code == CF_KEY_PAD_Y) {
                    utf8_to_utf16("CodeFable Navegador 360", osk_title, 64);
                    utf8_to_utf16("Digite uma URL ou pesquisa:", osk_desc, 96);
                    utf8_to_utf16(ui.address_edit, osk_def, 256);
                    xsdk_xam_prepare(&osk_ov);
                    if (xsdk_xam_keyboard(0, osk_title, osk_desc, osk_def, osk_out, 256, &osk_ov) == ERROR_IO_PENDING) {
                        osk_active = true;
                        osk_target_node = -1;
                    }
                } else if (act.key_code == CF_KEY_PAD_LB || act.key_code == CF_KEY_PAD_RB) {
                    if (shell.tabs.count > 1) {
                        size_t next = (act.key_code == CF_KEY_PAD_RB)
                            ? (shell.tabs.active_index + 1) % shell.tabs.count
                            : (shell.tabs.active_index + shell.tabs.count - 1) % shell.tabs.count;
                        cf_tabs_switch(&shell.tabs, next);
                        const CfTab *a = cf_tabs_active(&shell.tabs);
                        start_async_url(&loader, &shell, &ui, a ? a->url : "about:home", false);
                    }
                }
            } else if (act.kind == CF_ACTION_POINTER_CLICK || act.kind == CF_ACTION_POINTER_DOUBLE_CLICK) {
                CfUiHitResult hit = cf_ui_hit_test(&shell, &ui, act.screen_x, act.screen_y);
                if (hit.kind == CF_UI_HIT_BACK) {
                    const char *u = cf_tabs_go_back(&shell.tabs);
                    if (u) start_async_url(&loader, &shell, &ui, u, false);
                } else if (hit.kind == CF_UI_HIT_FORWARD) {
                    const char *u = cf_tabs_go_forward(&shell.tabs);
                    if (u) start_async_url(&loader, &shell, &ui, u, false);
                } else if (hit.kind == CF_UI_HIT_HOME) {
                    start_async_url(&loader, &shell, &ui, "about:home", true);
                } else if (hit.kind == CF_UI_HIT_RELOAD) {
                    if (ui.loading) cf_async_loader_cancel(&loader);
                    else { const CfTab *a = cf_tabs_active(&shell.tabs); start_async_url(&loader, &shell, &ui, a ? a->url : "about:home", false); }
                } else if (hit.kind == CF_UI_HIT_READER_BTN || hit.kind == CF_UI_HIT_MENU_READER) {
                    ui.menu_open = false;
                    toggle_reader_mode(&loader, &shell, &doc, &js, &font, &ui);
                } else if (hit.kind == CF_UI_HIT_DOWNLOADS_BTN || hit.kind == CF_UI_HIT_MENU_DOWNLOADS) {
                    ui.menu_open = false;
                    start_async_url(&loader, &shell, &ui, "about:downloads", true);
                } else if (hit.kind == CF_UI_HIT_MENU_HISTORY) {
                    ui.menu_open = false;
                    start_async_url(&loader, &shell, &ui, "about:history", true);
                } else if (hit.kind == CF_UI_HIT_MENU_MOUSEKEYS) {
                    cf_input_set_mousekeys(&shell.input, !shell.input.mousekeys_enabled);
                    shell.settings.mousekeys_enabled = shell.input.mousekeys_enabled;
                    ui.menu_open = false;
                } else if (hit.kind == CF_UI_HIT_MENU_PRIVATE_TAB) {
                    ui.menu_open = false;
                    cf_tabs_open(&shell.tabs, "about:home", true);
                    start_async_url(&loader, &shell, &ui, "about:home", false);
                    snprintf(ui.status_toast, sizeof(ui.status_toast), "Nova aba privada aberta (sem histórico/cookies).");
                } else if (hit.kind == CF_UI_HIT_MENU_FIND) {
                    ui.menu_open = false;
                    ui.find_open = true;
                    shell.focus = CF_FOCUS_FIND_BAR;
                    utf8_to_utf16("Buscar na página", osk_title, 64);
                    utf8_to_utf16("Digite o termo a localizar:", osk_desc, 96);
                    utf8_to_utf16(ui.find_query, osk_def, 256);
                    xsdk_xam_prepare(&osk_ov);
                    if (xsdk_xam_keyboard(0, osk_title, osk_desc, osk_def, osk_out, 256, &osk_ov) == ERROR_IO_PENDING) {
                        osk_active = true;
                        osk_target_node = -2;
                    }
                } else if (hit.kind == CF_UI_HIT_MENU_SAVE_OFFLINE || hit.kind == CF_UI_HIT_MENU_PRINT_FILE) {
                    ui.menu_open = false;
                    char *saved_html = cf_reader_build_html(&doc, shell.settings.dark_theme);
                    if (saved_html) {
                        char fname[CF_DL_NAME_MAX], dpath[256];
                        snprintf(fname, sizeof(fname), hit.kind == CF_UI_HIT_MENU_SAVE_OFFLINE ? "offline_%u.html" : "impressao_%u.html", (unsigned)time(NULL));
                        if (cf_downloads_save_buffer(&shell.downloads, shell.settings.downloads_dir, fname,
                                                     (const uint8_t *)saved_html, strlen(saved_html), dpath, sizeof(dpath))) {
                            cf_downloads_save_log(&shell.downloads, kDownloadsPath);
                            snprintf(ui.status_toast, sizeof(ui.status_toast), "Página salva em: %s", dpath);
                        }
                        free(saved_html);
                    }
                } else if (hit.kind == CF_UI_HIT_MENU_RESTORE_SESSION) {
                    ui.menu_open = false;
                    if (cf_session_restore(&shell.tabs, kSessionPath) > 0) {
                        const CfTab *a = cf_tabs_active(&shell.tabs);
                        start_async_url(&loader, &shell, &ui, a ? a->url : "about:home", false);
                        snprintf(ui.status_toast, sizeof(ui.status_toast), "Sessao restaurada (%u abas).", (unsigned)shell.tabs.count);
                    } else {
                        snprintf(ui.status_toast, sizeof(ui.status_toast), "Nenhuma sessao salva encontrada.");
                    }
                } else if (hit.kind == CF_UI_HIT_ADDRESS_BAR) {
                    shell.focus = CF_FOCUS_ADDRESS_BAR;
                    ui.address_selected_all = true;
                    utf8_to_utf16("Endereco ou pesquisa", osk_title, 64);
                    utf8_to_utf16("Digite URL ou termos (ou use teclado USB):", osk_desc, 96);
                    utf8_to_utf16(ui.address_edit, osk_def, 256);
                    xsdk_xam_prepare(&osk_ov);
                    if (xsdk_xam_keyboard(0, osk_title, osk_desc, osk_def, osk_out, 256, &osk_ov) == ERROR_IO_PENDING) {
                        osk_active = true;
                        osk_target_node = -1;
                    }
                } else if (hit.kind == CF_UI_HIT_BOOKMARK) {
                    const CfTab *a = cf_tabs_active(&shell.tabs);
                    if (a && a->url[0]) {
                        if (cf_shell_is_bookmarked(&shell, a->url)) {
                            cf_shell_remove_bookmark(&shell, a->url);
                            cf_shell_save_bookmarks(&shell, kBookmarksPath);
                            snprintf(ui.status_toast, sizeof(ui.status_toast), "Removido dos favoritos.");
                        } else if (cf_shell_add_bookmark(&shell, a->title, a->url)) {
                            cf_shell_save_bookmarks(&shell, kBookmarksPath);
                            snprintf(ui.status_toast, sizeof(ui.status_toast), "Salvo nos favoritos.");
                        }
                    }
                } else if (hit.kind == CF_UI_HIT_NEW_TAB) {
                    cf_tabs_open(&shell.tabs, "about:home", false);
                    start_async_url(&loader, &shell, &ui, "about:home", false);
                } else if (hit.kind == CF_UI_HIT_TAB_ITEM) {
                    if (cf_tabs_switch(&shell.tabs, (size_t)hit.index)) {
                        const CfTab *a = cf_tabs_active(&shell.tabs);
                        start_async_url(&loader, &shell, &ui, a ? a->url : "about:home", false);
                    }
                } else if (hit.kind == CF_UI_HIT_TAB_CLOSE) {
                    if (cf_tabs_close(&shell.tabs, (size_t)hit.index, false) == CF_TAB_CLOSE_NEEDS_CONFIRM_DIRTY_FORM) {
                        snprintf(ui.status_toast, sizeof(ui.status_toast), "Formulario alterado! Confirme antes de fechar.");
                    } else {
                        const CfTab *a = cf_tabs_active(&shell.tabs);
                        start_async_url(&loader, &shell, &ui, a ? a->url : "about:home", false);
                    }
                } else if (hit.kind == CF_UI_HIT_MENU) {
                    ui.menu_open = !ui.menu_open;
                } else if (hit.kind == CF_UI_HIT_MENU_ZOOM) {
                    shell.settings.zoom_pct = (shell.settings.zoom_pct >= 200) ? 75 : (shell.settings.zoom_pct + 25);
                    cf_dom_layout(&doc, CF_FB_WIDTH - 64, shell.settings.zoom_pct);
                } else if (hit.kind == CF_UI_HIT_MENU_OVERSCAN) {
                    shell.settings.overscan_pct = (shell.settings.overscan_pct + 2) % 8;
                } else if (hit.kind == CF_UI_HIT_MENU_UA) {
                    shell.settings.default_ua = (shell.settings.default_ua == CF_UA_DESKTOP) ? CF_UA_MOBILE : CF_UA_DESKTOP;
                } else if (hit.kind == CF_UI_HIT_MENU_THEME) {
                    shell.settings.dark_theme = !shell.settings.dark_theme;
                    cf_dom_recompute_styles_ex(&doc, CF_FB_WIDTH - 64, shell.settings.dark_theme);
                    cf_dom_layout(&doc, CF_FB_WIDTH - 64, shell.settings.zoom_pct);
                } else if (hit.kind == CF_UI_HIT_MENU_FULLSCREEN) {
                    shell.settings.fullscreen = !shell.settings.fullscreen;
                    ui.menu_open = false;
                } else if (hit.kind == CF_UI_HIT_MENU_CLEAR_DATA) {
                    cf_async_loader_cancel(&loader);
                    cf_shell_clear_local_data(&shell);
                    cf_cookies_save(&shell.cookies, kCookiesPath);
                    cf_storage_save(&shell.local_storage, kStoragePath);
                    cf_idb_save(&shell.idb, kIdbPath);
                    cf_history_save(&shell.history, kHistoryPath);
                    snprintf(ui.status_toast, sizeof(ui.status_toast), "Cache, cookies, historico, storage e IndexedDB apagados.");
                    ui.menu_open = false;
                } else if (hit.kind == CF_UI_HIT_MENU_DIAG) {
                    ui.diag_mode = !ui.diag_mode;
                    ui.menu_open = false;
                } else if (hit.kind == CF_UI_HIT_MENU_EXIT) {
                    running = false;
                } else if (hit.kind == CF_UI_HIT_VIEWPORT && !ui.diag_mode) {
                    ui.menu_open = false;
                    int32_t fs_vid = cf_media_pool_fullscreen_index(&media);
                    if (fs_vid >= 0) {
                        if (act.screen_y >= CF_FB_HEIGHT - 44) {
                            if (act.screen_x >= CF_FB_WIDTH - 48) cf_media_toggle_fullscreen(&media, fs_vid);
                            else if (act.screen_x >= 165 && act.screen_x <= 192) cf_media_adjust_volume(&media, fs_vid, 0.15f);
                            else if (act.screen_x >= 134 && act.screen_x <= 162) cf_media_adjust_volume(&media, fs_vid, -0.15f);
                            else if (act.screen_x >= 80 && act.screen_x <= 132) cf_media_toggle_mute(&media, fs_vid);
                            else cf_media_toggle_play(&media, fs_vid);
                        } else {
                            cf_media_toggle_fullscreen(&media, fs_vid);
                        }
                        continue;
                    }
                    const CfTab *act_tab = cf_tabs_active(&shell.tabs);
                    int32_t scy = act_tab ? act_tab->scroll_y : 0;
                    int32_t node = cf_dom_hit_test_ex(&doc, hit.page_x, hit.page_y, scy);
                    if (node >= 0) {
                        CfDomNode *nd = &doc.nodes[node];
                        if ((strcmp(nd->tag, "audio") == 0 || strcmp(nd->tag, "video") == 0) && nd->media_index >= 0) {
                            int32_t rel_x = hit.page_x - nd->box_x;
                            if (strcmp(nd->tag, "video") == 0 && rel_x >= nd->box_w - 44) cf_media_toggle_fullscreen(&media, nd->media_index);
                            else if (rel_x >= 165 && rel_x <= 192) cf_media_adjust_volume(&media, nd->media_index, 0.15f);
                            else if (rel_x >= 134 && rel_x <= 162) cf_media_adjust_volume(&media, nd->media_index, -0.15f);
                            else if (rel_x >= 80 && rel_x <= 132) cf_media_toggle_mute(&media, nd->media_index);
                            else cf_media_toggle_play(&media, nd->media_index);
                        } else if (strcmp(nd->tag, "iframe") == 0 && nd->src[0]) {
                            char itgt[CF_URL_MAX];
                            cf_dom_resolve_url(doc.base_url, nd->src, itgt, sizeof(itgt));
                            start_async_url(&loader, &shell, &ui, itgt, true);
                        } else if (strcmp(nd->tag, "select") == 0) {
                            doc.focused_node = node;
                            if (cf_dom_cycle_select(&doc, node) && js) {
                                char jerr[160] = { 0 };
                                cf_js_dispatch_event(js, node, "change", jerr, sizeof(jerr));
                            }
                            cf_dom_layout(&doc, CF_FB_WIDTH - 64, shell.settings.zoom_pct);
                        } else if (strcmp(nd->tag, "input") == 0 &&
                                   (strcmp(nd->type, "checkbox") == 0 || strcmp(nd->type, "radio") == 0)) {
                            nd->checked = !nd->checked;
                            if (js) {
                                char jerr[160] = { 0 };
                                cf_js_dispatch_event(js, node, "click", jerr, sizeof(jerr));
                                cf_js_dispatch_event(js, node, "change", jerr, sizeof(jerr));
                            }
                        } else if (nd->focusable) {
                            doc.focused_node = node;
                            ui.input_selected_all = (act.kind == CF_ACTION_POINTER_DOUBLE_CLICK);
                            shell.focus = (strcmp(nd->type, "password") == 0)
                                ? CF_FOCUS_PAGE_PASSWORD : CF_FOCUS_PAGE_TEXT_INPUT;
                            utf8_to_utf16("Campo de formulario", osk_title, 64);
                            utf8_to_utf16("Digite o texto ou use teclado USB:", osk_desc, 96);
                            utf8_to_utf16(nd->value ? nd->value : "", osk_def, 256);
                            xsdk_xam_prepare(&osk_ov);
                            if (xsdk_xam_keyboard(0, osk_title, osk_desc, osk_def, osk_out, 256, &osk_ov) == ERROR_IO_PENDING) {
                                osk_active = true;
                                osk_target_node = node;
                            }
                        } else if (strcmp(nd->tag, "a") == 0 && nd->href[0]) {
                            char target[CF_URL_MAX];
                            cf_dom_resolve_url(doc.base_url, nd->href, target, sizeof(target));
                            start_async_url(&loader, &shell, &ui, target, true);
                        } else if (strcmp(nd->tag, "button") == 0 ||
                                   (strcmp(nd->tag, "input") == 0 && strcmp(nd->type, "submit") == 0)) {
                            char jerr[160] = { 0 };
                            if (js) cf_js_dispatch_event(js, node, "click", jerr, sizeof(jerr));
                            bool is_sub = (strcmp(nd->type, "submit") == 0) ||
                                          (strcmp(nd->tag, "button") == 0 && !nd->type[0]);
                            if (is_sub) {
                                int32_t form_idx = cf_dom_find_form(&doc, node);
                                if (form_idx >= 0) {
                                    bool prevented = js ? cf_js_dispatch_event(js, form_idx, "submit", jerr, sizeof(jerr)) : false;
                                    if (!prevented) submit_dom_form(&loader, &shell, &doc, &ui, form_idx);
                                }
                            }
                            cf_dom_layout(&doc, CF_FB_WIDTH - 64, shell.settings.zoom_pct);
                        } else if (nd->text && nd->text[0]) {
                            doc.focused_node = node;
                            snprintf(clipboard, sizeof(clipboard), "%s", nd->text);
                            snprintf(ui.status_toast, sizeof(ui.status_toast), "Trecho copiado para area de transferencia.");
                        }
                    }
                }
            }
        }

        if (dirty_buffers > 0) {
            uint64_t t0 = now_us_mono();
            uint32_t fb_addr = 0;
            st = xsdk_present_begin(&fb_addr, 5000);
            if (!NT_SUCCESS(st)) break;
            cf_render_frame(g_fb, &shell, &doc, &ui);
            present_fb_to_screen(fb_addr, width, height);
            xsdk_present_end();
            ui.last_frame_us = (uint32_t)(now_us_mono() - t0);
            dirty_buffers--;
        } else {
            struct timespec sl = { .tv_sec = 0, .tv_nsec = 16000000L };
            nanosleep(&sl, NULL);
        }
        frames++;
    }

    cf_async_loader_destroy(&loader);
    if (audio_feeder.opened) {
        audio_feeder.running = false;
        xsdk_audio_close();
        pthread_join(audio_feeder.thread, NULL);
    }

    cf_session_save(&shell.tabs, kSessionPath);
    cf_shell_save_bookmarks(&shell, kBookmarksPath);
    cf_shortcuts_save(&shell.shortcuts, kShortcutsPath);
    cf_cookies_save(&shell.cookies, kCookiesPath);
    cf_storage_save(&shell.local_storage, kStoragePath);
    cf_idb_save(&shell.idb, kIdbPath);
    cf_history_save(&shell.history, kHistoryPath);
    cf_downloads_save_log(&shell.downloads, kDownloadsPath);

    if (js) cf_js_destroy(js);
    cf_media_pool_destroy(&media);
    cf_dom_destroy(&doc);
    cf_font_destroy(&font);
    cf_shell_destroy(&shell);
    cf_net_global_cleanup();

    xsdk_present_close();
    xsdk_gpu_close();
    plat.shutdown(plat_ctx);
    xsdk_log_write("CodeFableNavegador360: saida segura concluida (frames=%u)", (unsigned)frames);
    return 0;
}

#else
int main(void)
{
    printf("CodeFableNavegador360: compile com -DCF_TARGET_XBOX360_XSDK e toolchain powerpc-xsdk-elf.\n");
    return 0;
}
#endif
