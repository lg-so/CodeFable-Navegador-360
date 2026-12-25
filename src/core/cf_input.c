#include "cf_input.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t encode_utf8(uint32_t cp, char *out, size_t cap)
{
    if (cap < 5) return 0;
    if (cp <= 0x7Fu) {
        out[0] = (char)cp;
        out[1] = '\0';
        return 1;
    }
    if (cp <= 0x7FFu) {
        out[0] = (char)(0xC0u | (cp >> 6));
        out[1] = (char)(0x80u | (cp & 0x3Fu));
        out[2] = '\0';
        return 2;
    }
    if (cp <= 0xFFFFu) {
        out[0] = (char)(0xE0u | (cp >> 12));
        out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (char)(0x80u | (cp & 0x3Fu));
        out[3] = '\0';
        return 3;
    }
    if (cp <= 0x10FFFFu) {
        out[0] = (char)(0xF0u | (cp >> 18));
        out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[3] = (char)(0x80u | (cp & 0x3Fu));
        out[4] = '\0';
        return 4;
    }
    out[0] = '\0';
    return 0;
}

static bool is_dead_key_char(uint32_t cp)
{
    return cp == '\'' || cp == 0x00B4u || cp == '`' || cp == '~' || cp == '^' || cp == 0x00A8u;
}

static uint32_t normalize_dead_key(uint32_t cp)
{
    if (cp == 0x00B4u) return '\'';
    if (cp == 0x00A8u) return '"';
    return cp;
}

static uint32_t combine_dead_key(uint32_t dead, uint32_t base)
{
    switch (dead) {
        case '\'': /* agudo */
            switch (base) {
                case 'a': return 0x00E1u; case 'A': return 0x00C1u;
                case 'e': return 0x00E9u; case 'E': return 0x00C9u;
                case 'i': return 0x00EDu; case 'I': return 0x00CDu;
                case 'o': return 0x00F3u; case 'O': return 0x00D3u;
                case 'u': return 0x00FAu; case 'U': return 0x00DAu;
                case 'c': return 0x00E7u; case 'C': return 0x00C7u;
                default: return 0;
            }
        case '`': /* grave */
            switch (base) {
                case 'a': return 0x00E0u; case 'A': return 0x00C0u;
                case 'e': return 0x00E8u; case 'E': return 0x00C8u;
                case 'i': return 0x00ECu; case 'I': return 0x00CCu;
                case 'o': return 0x00F2u; case 'O': return 0x00D2u;
                case 'u': return 0x00F9u; case 'U': return 0x00D9u;
                default: return 0;
            }
        case '~': /* til */
            switch (base) {
                case 'a': return 0x00E3u; case 'A': return 0x00C3u;
                case 'o': return 0x00F5u; case 'O': return 0x00D5u;
                case 'n': return 0x00F1u; case 'N': return 0x00D1u;
                default: return 0;
            }
        case '^': /* circunflexo */
            switch (base) {
                case 'a': return 0x00E2u; case 'A': return 0x00C2u;
                case 'e': return 0x00EAu; case 'E': return 0x00CAu;
                case 'i': return 0x00EEu; case 'I': return 0x00CEu;
                case 'o': return 0x00F4u; case 'O': return 0x00D4u;
                case 'u': return 0x00FBu; case 'U': return 0x00DBu;
                default: return 0;
            }
        case '"': /* trema */
            switch (base) {
                case 'a': return 0x00E4u; case 'A': return 0x00C4u;
                case 'e': return 0x00EBu; case 'E': return 0x00CBu;
                case 'i': return 0x00EFu; case 'I': return 0x00CFu;
                case 'o': return 0x00F6u; case 'O': return 0x00D6u;
                case 'u': return 0x00FCu; case 'U': return 0x00DCu;
                default: return 0;
            }
        default:
            return 0;
    }
}

size_t cf_abnt2_feed_codepoint(CfAbnt2Composer *comp, uint32_t codepoint, char out_utf8[16])
{
    if (!comp || !out_utf8) return 0;
    out_utf8[0] = '\0';

    if (comp->pending_dead_key == 0) {
        if (is_dead_key_char(codepoint)) {
            comp->pending_dead_key = normalize_dead_key(codepoint);
            return 0;
        }
        return encode_utf8(codepoint, out_utf8, 16);
    }

    uint32_t dead = comp->pending_dead_key;
    comp->pending_dead_key = 0;

    if (codepoint == ' ') {
        return encode_utf8(dead, out_utf8, 16);
    }

    uint32_t combined = combine_dead_key(dead, codepoint);
    if (combined != 0) {
        return encode_utf8(combined, out_utf8, 16);
    }

    /* Nao combina: emite o acento pendente seguido do caractere atual. */
    size_t n1 = encode_utf8(dead, out_utf8, 16);
    size_t n2 = encode_utf8(codepoint, out_utf8 + n1, 16 - n1);
    return n1 + n2;
}

void cf_input_router_init(CfInputRouter *router, int32_t screen_w, int32_t screen_h,
                          int32_t viewport_x, int32_t viewport_y, int32_t overscan_px,
                          int32_t zoom_pct)
{
    if (!router) return;
    memset(router, 0, sizeof(*router));
    router->screen_w = screen_w > 0 ? screen_w : 1280;
    router->screen_h = screen_h > 0 ? screen_h : 720;
    router->overscan_px = overscan_px >= 0 ? overscan_px : 0;
    router->viewport_x = viewport_x;
    router->viewport_y = viewport_y;
    router->zoom_pct = (zoom_pct >= 75 && zoom_pct <= 200) ? zoom_pct : 100;
    router->pointer_x = (float)router->screen_w * 0.5f;
    router->pointer_y = (float)router->screen_h * 0.5f;
    router->mousekeys_step = 16;
    router->diag.pointer_x = (int32_t)router->pointer_x;
    router->diag.pointer_y = (int32_t)router->pointer_y;
}

void cf_input_set_mousekeys(CfInputRouter *router, bool enabled)
{
    if (!router) return;
    router->mousekeys_enabled = enabled;
    router->mousekeys_step = 16;
}

void cf_input_router_set_viewport(CfInputRouter *router, int32_t viewport_x, int32_t viewport_y,
                                  int32_t overscan_px, int32_t zoom_pct)
{
    if (!router) return;
    router->viewport_x = viewport_x;
    router->viewport_y = viewport_y;
    router->overscan_px = overscan_px >= 0 ? overscan_px : 0;
    if (zoom_pct >= 75 && zoom_pct <= 200) {
        router->zoom_pct = zoom_pct;
    }
}

static void compute_page_coords(const CfInputRouter *r, int32_t sx, int32_t sy, int32_t *px, int32_t *py)
{
    int32_t local_x = sx - r->viewport_x;
    int32_t local_y = sy - r->viewport_y;
    /* Converte coordenada fisica de tela para coordenada CSS da pagina com zoom. */
    *px = (local_x * 100) / (r->zoom_pct > 0 ? r->zoom_pct : 100);
    *py = (local_y * 100) / (r->zoom_pct > 0 ? r->zoom_pct : 100);
}

static uint32_t upper_ascii(uint32_t k)
{
    if (k >= 'a' && k <= 'z') return k - ('a' - 'A');
    return k;
}

CfBrowserAction cf_input_route_event(CfInputRouter *router, const CfInputEvent *ev, CfFocusTarget focus)
{
    CfBrowserAction act;
    memset(&act, 0, sizeof(act));
    if (!router || !ev) return act;

    act.origin = ev->origin;
    act.key_code = ev->key_code;
    act.modifiers = ev->modifiers;

    router->diag.last_origin = ev->origin;
    router->diag.last_type = ev->type;
    router->diag.last_modifiers = ev->modifiers;
    router->diag.total_events++;

    if (ev->type == CF_INPUT_EVENT_DEVICE_ATTACH) {
        if (ev->origin == CF_INPUT_ORIGIN_USB_KEYBOARD) router->diag.keyboard_connected = true;
        if (ev->origin == CF_INPUT_ORIGIN_USB_MOUSE) router->diag.mouse_connected = true;
        if (ev->origin == CF_INPUT_ORIGIN_GAMEPAD) router->diag.gamepad_connected = true;
        router->diag.reconnect_count++;
        return act;
    }

    if (ev->type == CF_INPUT_EVENT_DEVICE_DETACH) {
        if (ev->origin == CF_INPUT_ORIGIN_USB_KEYBOARD) router->diag.keyboard_connected = false;
        if (ev->origin == CF_INPUT_ORIGIN_USB_MOUSE) {
            router->diag.mouse_connected = false;
            router->left_button_down = false;
            router->dragging = false;
        }
        if (ev->origin == CF_INPUT_ORIGIN_GAMEPAD) router->diag.gamepad_connected = false;
        return act;
    }

    if (ev->origin == CF_INPUT_ORIGIN_USB_KEYBOARD) router->diag.keyboard_connected = true;
    if (ev->origin == CF_INPUT_ORIGIN_USB_MOUSE) router->diag.mouse_connected = true;
    if (ev->origin == CF_INPUT_ORIGIN_GAMEPAD) router->diag.gamepad_connected = true;

    if (ev->type == CF_INPUT_EVENT_POINTER_MOVE) {
        if (ev->rel_x != 0 || ev->rel_y != 0) {
            router->pointer_x += (float)ev->rel_x;
            router->pointer_y += (float)ev->rel_y;
        } else {
            router->pointer_x = (float)ev->abs_x;
            router->pointer_y = (float)ev->abs_y;
        }
        float min_x = (float)router->overscan_px;
        float min_y = (float)router->overscan_px;
        float max_x = (float)(router->screen_w - 1 - router->overscan_px);
        float max_y = (float)(router->screen_h - 1 - router->overscan_px);
        if (router->pointer_x < min_x) router->pointer_x = min_x;
        if (router->pointer_x > max_x) router->pointer_x = max_x;
        if (router->pointer_y < min_y) router->pointer_y = min_y;
        if (router->pointer_y > max_y) router->pointer_y = max_y;

        act.screen_x = (int32_t)router->pointer_x;
        act.screen_y = (int32_t)router->pointer_y;
        router->diag.pointer_x = act.screen_x;
        router->diag.pointer_y = act.screen_y;
        compute_page_coords(router, act.screen_x, act.screen_y, &act.page_x, &act.page_y);

        if (router->left_button_down) {
            int32_t dx = act.screen_x - router->drag_start_x;
            int32_t dy = act.screen_y - router->drag_start_y;
            if (!router->dragging && (dx * dx + dy * dy >= 16)) {
                router->dragging = true;
                act.kind = CF_ACTION_POINTER_DRAG_START;
            } else if (router->dragging) {
                act.kind = CF_ACTION_POINTER_DRAG_MOVE;
            } else {
                act.kind = CF_ACTION_POINTER_HOVER;
            }
        } else {
            act.kind = CF_ACTION_POINTER_HOVER;
        }
        return act;
    }

    if (ev->type == CF_INPUT_EVENT_POINTER_DOWN) {
        act.screen_x = (int32_t)router->pointer_x;
        act.screen_y = (int32_t)router->pointer_y;
        compute_page_coords(router, act.screen_x, act.screen_y, &act.page_x, &act.page_y);
        act.button = ev->button;
        if (ev->button == CF_MOUSE_BUTTON_RIGHT) {
            act.kind = CF_ACTION_POINTER_CONTEXT_MENU;
            return act;
        }
        if (ev->button == CF_MOUSE_BUTTON_LEFT) {
            router->left_button_down = true;
            router->dragging = false;
            router->drag_start_x = act.screen_x;
            router->drag_start_y = act.screen_y;
            int32_t dx = act.screen_x - router->last_click_x;
            int32_t dy = act.screen_y - router->last_click_y;
            bool dbl = (router->last_click_ms != 0 &&
                        ev->timestamp_ms >= router->last_click_ms &&
                        (ev->timestamp_ms - router->last_click_ms) <= 400u &&
                        (dx * dx + dy * dy) <= 36);
            router->last_click_ms = ev->timestamp_ms;
            router->last_click_x = act.screen_x;
            router->last_click_y = act.screen_y;
            act.kind = dbl ? CF_ACTION_POINTER_DOUBLE_CLICK : CF_ACTION_POINTER_CLICK;
        }
        return act;
    }

    if (ev->type == CF_INPUT_EVENT_POINTER_UP) {
        act.screen_x = (int32_t)router->pointer_x;
        act.screen_y = (int32_t)router->pointer_y;
        compute_page_coords(router, act.screen_x, act.screen_y, &act.page_x, &act.page_y);
        act.button = ev->button;
        if (ev->button == CF_MOUSE_BUTTON_LEFT) {
            bool was_dragging = router->dragging;
            router->left_button_down = false;
            router->dragging = false;
            if (was_dragging) {
                act.kind = CF_ACTION_POINTER_DRAG_END;
            }
        }
        return act;
    }

    if (ev->type == CF_INPUT_EVENT_POINTER_WHEEL) {
        act.kind = CF_ACTION_SCROLL_WHEEL;
        act.wheel_x = ev->wheel_x;
        act.wheel_y = ev->wheel_y;
        act.screen_x = (int32_t)router->pointer_x;
        act.screen_y = (int32_t)router->pointer_y;
        compute_page_coords(router, act.screen_x, act.screen_y, &act.page_x, &act.page_y);
        return act;
    }

    if (ev->type == CF_INPUT_EVENT_TEXT) {
        if (ev->utf8[0] == '\0') return act;
        /* Impede duplicacao quando hardware/SO emite KEY_DOWN + TEXT para o mesmo caractere */
        if (router->last_text_ms != 0 &&
            ev->timestamp_ms >= router->last_text_ms &&
            (ev->timestamp_ms - router->last_text_ms) <= 8u &&
            ev->key_code != 0 &&
            ev->key_code == router->last_text_key_code &&
            strcmp(router->last_text_utf8, ev->utf8) == 0 &&
            !ev->is_repeat) {
            router->diag.dropped_duplicates++;
            return act;
        }
        router->last_text_ms = ev->timestamp_ms;
        router->last_text_key_code = ev->key_code;
        memcpy(router->last_text_utf8, ev->utf8, sizeof(router->last_text_utf8));
        router->last_text_utf8[sizeof(router->last_text_utf8) - 1] = '\0';

        act.kind = CF_ACTION_INSERT_TEXT;
        memcpy(act.utf8, ev->utf8, sizeof(act.utf8));
        act.utf8[sizeof(act.utf8) - 1] = '\0';
        act.consumed_by_chrome = (focus == CF_FOCUS_ADDRESS_BAR || focus == CF_FOCUS_FIND_BAR);
        return act;
    }

    if (ev->type == CF_INPUT_EVENT_KEY_DOWN) {
        uint32_t k = upper_ascii(ev->key_code);
        bool ctrl = (ev->modifiers & CF_MOD_CTRL) != 0;
        bool alt = (ev->modifiers & CF_MOD_ALT) != 0 && (ev->modifiers & CF_MOD_ALTGR) == 0;
        bool shift = (ev->modifiers & CF_MOD_SHIFT) != 0;

        if (ctrl && alt) {
            if (k == 'R') { act.kind = CF_ACTION_TOGGLE_READER_MODE; act.consumed_by_chrome = true; return act; }
        }

        if (alt && shift && !ctrl && k == 'M') {
            router->mousekeys_enabled = !router->mousekeys_enabled;
            router->mousekeys_step = 16;
            act.kind = CF_ACTION_TOGGLE_MOUSEKEYS;
            act.consumed_by_chrome = true;
            return act;
        }

        if (ctrl && !alt) {
            switch (k) {
                case 'L': act.kind = CF_ACTION_FOCUS_ADDRESS_BAR; act.consumed_by_chrome = true; return act;
                case 'T': act.kind = CF_ACTION_NEW_TAB; act.consumed_by_chrome = true; return act;
                case 'W': act.kind = CF_ACTION_CLOSE_TAB; act.consumed_by_chrome = true; return act;
                case 'H': act.kind = CF_ACTION_OPEN_HISTORY; act.consumed_by_chrome = true; return act;
                case 'J': act.kind = CF_ACTION_OPEN_DOWNLOADS; act.consumed_by_chrome = true; return act;
                case CF_KEY_TAB:
                    act.kind = shift ? CF_ACTION_PREV_TAB : CF_ACTION_NEXT_TAB;
                    act.consumed_by_chrome = true;
                    return act;
                case 'R': act.kind = CF_ACTION_RELOAD; act.consumed_by_chrome = true; return act;
                case 'F': act.kind = CF_ACTION_FIND_IN_PAGE; act.consumed_by_chrome = true; return act;
                case 'C':
                    /* Bloqueia copia de campo de senha */
                    if (focus == CF_FOCUS_PAGE_PASSWORD) {
                        act.kind = CF_ACTION_NONE;
                        act.consumed_by_chrome = true;
                        return act;
                    }
                    act.kind = CF_ACTION_COPY;
                    return act;
                case 'X':
                    if (focus == CF_FOCUS_PAGE_PASSWORD) {
                        act.kind = CF_ACTION_NONE;
                        act.consumed_by_chrome = true;
                        return act;
                    }
                    act.kind = CF_ACTION_CUT;
                    return act;
                case 'V': act.kind = CF_ACTION_PASTE; return act;
                case 'A': act.kind = CF_ACTION_SELECT_ALL; return act;
                case CF_KEY_PLUS: case '+': case '=':
                    act.kind = CF_ACTION_ZOOM_IN; act.consumed_by_chrome = true; return act;
                case CF_KEY_MINUS: case '-':
                    act.kind = CF_ACTION_ZOOM_OUT; act.consumed_by_chrome = true; return act;
                case CF_KEY_ZERO:
                    act.kind = CF_ACTION_ZOOM_RESET; act.consumed_by_chrome = true; return act;
                default:
                    break;
            }
        }

        /* MouseKeys: controla cursor e cliques integralmente pelo teclado USB */
        if (router->mousekeys_enabled && !ctrl) {
            int32_t dx = 0, dy = 0;
            bool mk_move = false;
            if (k == CF_KEY_NUMPAD8 || (alt && shift && k == CF_KEY_UP))    { dy = -1; mk_move = true; }
            if (k == CF_KEY_NUMPAD2 || (alt && shift && k == CF_KEY_DOWN))  { dy =  1; mk_move = true; }
            if (k == CF_KEY_NUMPAD4 || (alt && shift && k == CF_KEY_LEFT))  { dx = -1; mk_move = true; }
            if (k == CF_KEY_NUMPAD6 || (alt && shift && k == CF_KEY_RIGHT)) { dx =  1; mk_move = true; }
            if (k == CF_KEY_NUMPAD7) { dx = -1; dy = -1; mk_move = true; }
            if (k == CF_KEY_NUMPAD9) { dx =  1; dy = -1; mk_move = true; }
            if (k == CF_KEY_NUMPAD1) { dx = -1; dy =  1; mk_move = true; }
            if (k == CF_KEY_NUMPAD3) { dx =  1; dy =  1; mk_move = true; }
            if (mk_move) {
                if (ev->timestamp_ms >= router->last_mousekey_ms &&
                    (ev->timestamp_ms - router->last_mousekey_ms) <= 220u) {
                    if (router->mousekeys_step < 44) router->mousekeys_step += 4;
                } else {
                    router->mousekeys_step = 16;
                }
                router->last_mousekey_ms = ev->timestamp_ms;
                router->pointer_x += (float)(dx * router->mousekeys_step);
                router->pointer_y += (float)(dy * router->mousekeys_step);
                float min_x = (float)router->overscan_px;
                float min_y = (float)router->overscan_px;
                float max_x = (float)(router->screen_w - 1 - router->overscan_px);
                float max_y = (float)(router->screen_h - 1 - router->overscan_px);
                if (router->pointer_x < min_x) router->pointer_x = min_x;
                if (router->pointer_x > max_x) router->pointer_x = max_x;
                if (router->pointer_y < min_y) router->pointer_y = min_y;
                if (router->pointer_y > max_y) router->pointer_y = max_y;
                act.kind = CF_ACTION_POINTER_HOVER;
                act.screen_x = (int32_t)router->pointer_x;
                act.screen_y = (int32_t)router->pointer_y;
                router->diag.pointer_x = act.screen_x;
                router->diag.pointer_y = act.screen_y;
                compute_page_coords(router, act.screen_x, act.screen_y, &act.page_x, &act.page_y);
                act.consumed_by_chrome = true;
                return act;
            }
            if (k == CF_KEY_NUMPAD5 || k == CF_KEY_NUMPAD0) {
                act.kind = CF_ACTION_POINTER_CLICK;
                act.button = CF_MOUSE_BUTTON_LEFT;
                act.screen_x = (int32_t)router->pointer_x;
                act.screen_y = (int32_t)router->pointer_y;
                compute_page_coords(router, act.screen_x, act.screen_y, &act.page_x, &act.page_y);
                act.consumed_by_chrome = true;
                return act;
            }
            if (k == CF_KEY_NUMPAD_ADD) {
                act.kind = CF_ACTION_POINTER_DOUBLE_CLICK;
                act.button = CF_MOUSE_BUTTON_LEFT;
                act.screen_x = (int32_t)router->pointer_x;
                act.screen_y = (int32_t)router->pointer_y;
                compute_page_coords(router, act.screen_x, act.screen_y, &act.page_x, &act.page_y);
                act.consumed_by_chrome = true;
                return act;
            }
            if (k == CF_KEY_NUMPAD_SUB) {
                act.kind = CF_ACTION_SCROLL_WHEEL;
                act.wheel_y = 80;
                act.consumed_by_chrome = true;
                return act;
            }
        }

        if (alt && !ctrl && !shift) {
            if (k == CF_KEY_LEFT) { act.kind = CF_ACTION_HISTORY_BACK; act.consumed_by_chrome = true; return act; }
            if (k == CF_KEY_RIGHT) { act.kind = CF_ACTION_HISTORY_FORWARD; act.consumed_by_chrome = true; return act; }
        }

        if (!ctrl && !alt && k == CF_KEY_TAB) {
            act.kind = shift ? CF_ACTION_FOCUS_PREV : CF_ACTION_FOCUS_NEXT;
            act.consumed_by_chrome = true;
            return act;
        }
        if (!ctrl && !alt && (k == CF_KEY_PAGE_UP || k == CF_KEY_PAGE_DOWN)) {
            act.kind = CF_ACTION_SCROLL_WHEEL;
            act.wheel_y = (k == CF_KEY_PAGE_UP) ? -220 : 220;
            return act;
        }

        if (k == CF_KEY_F5) { act.kind = CF_ACTION_RELOAD; act.consumed_by_chrome = true; return act; }
        if (k == CF_KEY_F11) { act.kind = CF_ACTION_TOGGLE_FULLSCREEN; act.consumed_by_chrome = true; return act; }
        if (k == CF_KEY_ESCAPE) { act.kind = CF_ACTION_CANCEL_OR_BLUR; act.consumed_by_chrome = true; return act; }
        if (k == CF_KEY_ENTER && (focus == CF_FOCUS_ADDRESS_BAR || focus == CF_FOCUS_FIND_BAR)) {
            act.kind = CF_ACTION_SUBMIT;
            act.consumed_by_chrome = true;
            return act;
        }
        if (k == CF_KEY_PAD_BACK && focus == CF_FOCUS_MENU) {
            act.kind = CF_ACTION_SAFE_EXIT;
            act.consumed_by_chrome = true;
            return act;
        }

        /* Teclas de navegacao/edicao vao para o elemento focado (pagina ou barra). */
        act.kind = CF_ACTION_FORWARD_KEY_TO_PAGE;
        act.consumed_by_chrome = (focus == CF_FOCUS_ADDRESS_BAR || focus == CF_FOCUS_FIND_BAR || focus == CF_FOCUS_MENU);
        return act;
    }

    return act;
}

const char *cf_input_origin_name(CfInputOrigin origin)
{
    switch (origin) {
        case CF_INPUT_ORIGIN_USB_KEYBOARD: return "TECLADO_USB";
        case CF_INPUT_ORIGIN_USB_MOUSE: return "MOUSE_USB";
        case CF_INPUT_ORIGIN_GAMEPAD: return "CONTROLE_XINPUT";
        case CF_INPUT_ORIGIN_OSK: return "TECLADO_VIRTUAL_XAM";
        case CF_INPUT_ORIGIN_SIMULATED: return "SIMULADO";
        default: return "DESCONHECIDO";
    }
}

void cf_input_format_diag_line(const CfInputDiagSnapshot *snap, char *out, size_t out_size)
{
    if (!snap || !out || out_size == 0) return;
    snprintf(out, out_size,
             "origem=%s tipo=%d mod=0x%X ptr=(%d,%d) kb=%d mouse=%d(api=%d) pad=%d ev=%u dup=%u recon=%u",
             cf_input_origin_name(snap->last_origin),
             (int)snap->last_type,
             (unsigned)snap->last_modifiers,
             (int)snap->pointer_x,
             (int)snap->pointer_y,
             snap->keyboard_connected ? 1 : 0,
             snap->mouse_connected ? 1 : 0,
             snap->mouse_hw_api_available ? 1 : 0,
             snap->gamepad_connected ? 1 : 0,
             (unsigned)snap->total_events,
             (unsigned)snap->dropped_duplicates,
             (unsigned)snap->reconnect_count);
    out[out_size - 1] = '\0';
}
