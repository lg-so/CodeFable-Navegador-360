/*
 * Adaptador de entrada Xbox 360 sobre o xenosworks/xsdk.
 *
 * Politica de honestidade:
 * - Controle XInput: disponivel via XamInputGetState (xam.xex ordinal 0x191).
 * - Teclado USB fisico: disponivel via XamInputGetKeystrokeEx (xam.xex ordinal
 *   0x198) quando o XSDK e compilado com o patch
 *   tools/xsdk_patches/0001-xam-keystroke-usb-keyboard.patch.
 *   Inclui rastreamento de modificadores (Ctrl/Shift/Alt/AltGr/CapsLock),
 *   composicao ABNT2 (teclas mortas + cedilha + grau) e fallback via hid_code.
 * - Mouse USB fisico: NAO ha API publica de mouse HID no XAM/kernel retail para
 *   titulos .xex sem modificar o kernel ou carregar plugin DashLaunch. Este
 *   adaptador declara usb_mouse_api_available = false e jamais mascara o
 *   analogico do controle como mouse fisico.
 */

#include "../cf_platform.h"

#include <string.h>

#ifdef CF_TARGET_XBOX360_XSDK
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include <time.h>

#ifndef CF_XSDK_HAS_KEYSTROKE_EX
#define CF_XSDK_HAS_KEYSTROKE_EX 0
#endif

/* Flags de consulta XAM para teclado sem depender de controle conectado */
enum {
    CF_XAM_FLAG_KEYBOARD = 0x00000002u,
    CF_XAM_FLAG_ANY_USER = 0x40000000u,
    CF_XAM_VK_SHIFT = 0x10u,
    CF_XAM_VK_CONTROL = 0x11u,
    CF_XAM_VK_MENU = 0x12u,
    CF_XAM_VK_CAPITAL = 0x14u,
    CF_XAM_VK_LSHIFT = 0xA0u,
    CF_XAM_VK_RSHIFT = 0xA1u,
    CF_XAM_VK_LCONTROL = 0xA2u,
    CF_XAM_VK_RCONTROL = 0xA3u,
    CF_XAM_VK_LMENU = 0xA4u,
    CF_XAM_VK_RMENU = 0xA5u
};

typedef struct {
    uint16_t prev_pad_buttons;
    bool pad_was_connected;
    bool kb_was_connected;
    uint32_t kb_modifiers;
    CfAbnt2Composer abnt2;
} CfXsdkInputCtx;

static uint64_t xsdk_now_ms(void *ctx)
{
    (void)ctx;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static bool xsdk_query_memory(void *ctx, CfMemorySnapshot *out)
{
    (void)ctx;
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    MM_QUERY_STATISTICS_RESULT stats;
    memset(&stats, 0, sizeof(stats));
    stats.size = sizeof(stats);
    if (!NT_SUCCESS(MmQueryStatistics(&stats))) {
        return false;
    }
    out->total_ram_mb = (uint32_t)((stats.total_physical_pages * 4u) / 1024u);
    out->available_pages_4k = stats.title.available_pages;
    out->free_ram_mb = (uint32_t)((stats.title.available_pages * 4u) / 1024u);
    out->measured_on_hardware = true;
    return true;
}

static void xsdk_query_input_caps(void *ctx, CfInputHardwareCaps *out)
{
    (void)ctx;
    if (!out) return;
    out->gamepad_api_ok = true;
#if CF_XSDK_HAS_KEYSTROKE_EX
    out->usb_keyboard_api_available = true;
    out->usb_keyboard_status = "XamInputGetKeystrokeEx (xam 0x198) ativo (ABNT2 + modificadores)";
#else
    out->usb_keyboard_api_available = false;
    out->usb_keyboard_status = "XSDK padrao nao importa XamInputGetKeystrokeEx (0x198); aplicar patch";
#endif
    out->usb_mouse_api_available = false;
    out->usb_mouse_status = "BLOQUEADO: XAM/kernel retail nao expoe API publica de mouse USB HID para XEX";
}

#if CF_XSDK_HAS_KEYSTROKE_EX
static void update_kb_modifiers(CfXsdkInputCtx *st, uint16_t vk, uint8_t hid, bool down, bool up)
{
    uint32_t bit = 0;
    if (vk == CF_XAM_VK_SHIFT || vk == CF_XAM_VK_LSHIFT || vk == CF_XAM_VK_RSHIFT || hid == 0xE1u || hid == 0xE5u) {
        bit = CF_MOD_SHIFT;
    } else if (vk == CF_XAM_VK_CONTROL || vk == CF_XAM_VK_LCONTROL || vk == CF_XAM_VK_RCONTROL || hid == 0xE0u || hid == 0xE4u) {
        bit = CF_MOD_CTRL;
    } else if (vk == CF_XAM_VK_RMENU || hid == 0xE6u) {
        bit = CF_MOD_ALTGR;
    } else if (vk == CF_XAM_VK_MENU || vk == CF_XAM_VK_LMENU || hid == 0xE2u) {
        bit = CF_MOD_ALT;
    } else if ((vk == CF_XAM_VK_CAPITAL || hid == 0x39u) && down) {
        st->kb_modifiers ^= CF_MOD_CAPSLOCK;
        return;
    }
    if (bit != 0) {
        if (down) st->kb_modifiers |= bit;
        if (up) st->kb_modifiers &= ~bit;
    }
}

/* Fallback ABNT2 quando o XAM entrega hid_code sem unicode ou em layout US. */
static uint32_t abnt2_codepoint_from_hid(uint8_t hid, uint32_t mods)
{
    bool shift = (mods & CF_MOD_SHIFT) != 0;
    bool caps = (mods & CF_MOD_CAPSLOCK) != 0;
    bool altgr = (mods & CF_MOD_ALTGR) != 0;
    bool upper = shift ^ caps;

    if (hid >= 0x04u && hid <= 0x1Du) {
        char base = (char)('a' + (hid - 0x04u));
        if (altgr && base == 'q') return '/';
        if (altgr && base == 'w') return '?';
        if (altgr && base == 'e') return 0x00B0u; /* grau */
        return (uint32_t)(upper ? (base - 'a' + 'A') : base);
    }
    if (hid >= 0x1Eu && hid <= 0x27u) {
        static const char digits[] = "1234567890";
        static const char shifted[] = "!@#$%^&*()";
        uint8_t idx = (uint8_t)(hid - 0x1Eu);
        if (altgr && idx == 0) return 0x00B9u;
        if (altgr && idx == 1) return 0x00B2u;
        if (altgr && idx == 2) return 0x00B3u;
        return (uint32_t)(shift ? shifted[idx] : digits[idx]);
    }
    switch (hid) {
        case 0x2Cu: return ' ';
        case 0x2Du: return shift ? '_' : '-';
        case 0x2Eu: return shift ? '+' : '=';
        case 0x2Fu: return shift ? '`' : '\'';   /* ABNT2 tecla morta agudo/grave */
        case 0x30u: return altgr ? 0x00AAu : (shift ? '{' : '[');
        case 0x31u: return altgr ? 0x00BAu : (shift ? '}' : ']');
        case 0x32u: return altgr ? 0x00B0u : (shift ? '}' : ']');
        case 0x33u: return upper ? 0x00C7u : 0x00E7u; /* cedilha ABNT2 */
        case 0x34u: return shift ? '^' : '~';    /* ABNT2 tecla morta til/circunflexo */
        case 0x35u: return shift ? '"' : '\'';
        case 0x36u: return shift ? '<' : ',';
        case 0x37u: return shift ? '>' : '.';
        case 0x38u: return shift ? ':' : ';';
        case 0x64u: return shift ? '|' : '\\';
        case 0x87u: return altgr ? 0x00B0u : (shift ? '?' : '/'); /* tecla extra ABNT2 */
        default: return 0;
    }
}
#endif

static void push_pad_key(CfInputEvent *out, size_t *count, size_t max, uint64_t now, uint32_t key_code, uint8_t slot)
{
    if (*count >= max) return;
    CfInputEvent *ev = &out[(*count)++];
    memset(ev, 0, sizeof(*ev));
    ev->type = CF_INPUT_EVENT_KEY_DOWN;
    ev->origin = CF_INPUT_ORIGIN_GAMEPAD;
    ev->timestamp_ms = now;
    ev->key_code = key_code;
    ev->device_slot = slot;
}

static size_t xsdk_poll_input(void *ctx, CfInputEvent *out_events, size_t max_events)
{
    CfXsdkInputCtx *st = (CfXsdkInputCtx *)ctx;
    if (!st || !out_events || max_events == 0) return 0;

    size_t count = 0;
    uint64_t now = xsdk_now_ms(ctx);

    /* 1. Controle XInput (portas 0..3) */
    INPUT_STATE pad_state;
    memset(&pad_state, 0, sizeof(pad_state));
    bool pad_ok = false;
    uint8_t active_slot = 0;
    for (uint32_t i = 0; i < 4; ++i) {
        if (XamInputGetState(i, 0, &pad_state) == ERROR_SUCCESS) {
            pad_ok = true;
            active_slot = (uint8_t)i;
            break;
        }
    }

    if (pad_ok != st->pad_was_connected && count < max_events) {
        CfInputEvent *ev = &out_events[count++];
        memset(ev, 0, sizeof(*ev));
        ev->type = pad_ok ? CF_INPUT_EVENT_DEVICE_ATTACH : CF_INPUT_EVENT_DEVICE_DETACH;
        ev->origin = CF_INPUT_ORIGIN_GAMEPAD;
        ev->timestamp_ms = now;
        ev->device_slot = active_slot;
        st->pad_was_connected = pad_ok;
    }

    if (pad_ok) {
        int32_t lx = pad_state.gamepad.thumb_lx;
        int32_t ly = pad_state.gamepad.thumb_ly;
        if ((lx < -7000 || lx > 7000 || ly < -7000 || ly > 7000) && count < max_events) {
            CfInputEvent *ev = &out_events[count++];
            memset(ev, 0, sizeof(*ev));
            ev->type = CF_INPUT_EVENT_POINTER_MOVE;
            ev->origin = CF_INPUT_ORIGIN_GAMEPAD; /* Origem explicita: controle, nao mouse */
            ev->timestamp_ms = now;
            ev->rel_x = (lx * 13) / 32768;
            ev->rel_y = -(ly * 13) / 32768;
            ev->device_slot = active_slot;
        }

        int32_t ry = pad_state.gamepad.thumb_ry;
        if ((ry < -7000 || ry > 7000) && count < max_events) {
            CfInputEvent *ev = &out_events[count++];
            memset(ev, 0, sizeof(*ev));
            ev->type = CF_INPUT_EVENT_POINTER_WHEEL;
            ev->origin = CF_INPUT_ORIGIN_GAMEPAD;
            ev->timestamp_ms = now;
            ev->wheel_y = -(ry * 64) / 32768;
            ev->device_slot = active_slot;
        }

        uint16_t btns = pad_state.gamepad.buttons;
        uint16_t pressed = (uint16_t)(btns & ~st->prev_pad_buttons);
        st->prev_pad_buttons = btns;

        if ((pressed & INPUT_GAMEPAD_A) && count < max_events) {
            CfInputEvent *ev = &out_events[count++];
            memset(ev, 0, sizeof(*ev));
            ev->type = CF_INPUT_EVENT_POINTER_DOWN;
            ev->origin = CF_INPUT_ORIGIN_GAMEPAD;
            ev->timestamp_ms = now;
            ev->button = CF_MOUSE_BUTTON_LEFT;
            ev->device_slot = active_slot;
        }
        if (pressed & INPUT_GAMEPAD_B) push_pad_key(out_events, &count, max_events, now, CF_KEY_PAD_B, active_slot);
        if (pressed & INPUT_GAMEPAD_X) push_pad_key(out_events, &count, max_events, now, CF_KEY_PAD_X, active_slot);
        if (pressed & INPUT_GAMEPAD_Y) push_pad_key(out_events, &count, max_events, now, CF_KEY_PAD_Y, active_slot);
        if (pressed & INPUT_GAMEPAD_LEFT_SHOULDER) push_pad_key(out_events, &count, max_events, now, CF_KEY_PAD_LB, active_slot);
        if (pressed & INPUT_GAMEPAD_RIGHT_SHOULDER) push_pad_key(out_events, &count, max_events, now, CF_KEY_PAD_RB, active_slot);
        if (pressed & INPUT_GAMEPAD_START) push_pad_key(out_events, &count, max_events, now, CF_KEY_PAD_START, active_slot);
        if (pressed & INPUT_GAMEPAD_BACK) push_pad_key(out_events, &count, max_events, now, CF_KEY_PAD_BACK, active_slot);
        if (pressed & INPUT_GAMEPAD_DPAD_UP) push_pad_key(out_events, &count, max_events, now, CF_KEY_UP, active_slot);
        if (pressed & INPUT_GAMEPAD_DPAD_DOWN) push_pad_key(out_events, &count, max_events, now, CF_KEY_DOWN, active_slot);
        if (pressed & INPUT_GAMEPAD_DPAD_LEFT) push_pad_key(out_events, &count, max_events, now, CF_KEY_LEFT, active_slot);
        if (pressed & INPUT_GAMEPAD_DPAD_RIGHT) push_pad_key(out_events, &count, max_events, now, CF_KEY_RIGHT, active_slot);
    }

    /* 2. Teclado USB fisico via XamInputGetKeystrokeEx (sem exigir controle conectado) */
#if CF_XSDK_HAS_KEYSTROKE_EX
    while (count + 1 < max_events) {
        uint32_t user_idx = 0xFFu;
        INPUT_KEYSTROKE ks;
        memset(&ks, 0, sizeof(ks));
        uint32_t rc = XamInputGetKeystrokeEx(&user_idx, CF_XAM_FLAG_KEYBOARD | CF_XAM_FLAG_ANY_USER, &ks);
        if (rc != ERROR_SUCCESS) {
            user_idx = 0xFFu;
            rc = XamInputGetKeystrokeEx(&user_idx, CF_XAM_FLAG_KEYBOARD, &ks);
        }
        if (rc != ERROR_SUCCESS) {
            break;
        }
        if (!st->kb_was_connected && count < max_events) {
            st->kb_was_connected = true;
            CfInputEvent *att = &out_events[count++];
            memset(att, 0, sizeof(*att));
            att->type = CF_INPUT_EVENT_DEVICE_ATTACH;
            att->origin = CF_INPUT_ORIGIN_USB_KEYBOARD;
            att->timestamp_ms = now;
            att->device_slot = ks.user_index;
            if (count + 1 >= max_events) break;
        }

        bool is_down = (ks.flags & INPUT_KEYSTROKE_KEYDOWN) != 0;
        bool is_up = (ks.flags & INPUT_KEYSTROKE_KEYUP) != 0;
        bool is_repeat = (ks.flags & INPUT_KEYSTROKE_REPEAT) != 0;

        update_kb_modifiers(st, ks.virtual_key, ks.hid_code, is_down, is_up);

        uint32_t mapped_vk = ks.virtual_key;
        if (ks.virtual_key >= 0x60u && ks.virtual_key <= 0x69u) mapped_vk = CF_KEY_NUMPAD0 + (ks.virtual_key - 0x60u);
        else if (ks.virtual_key == 0x6Bu) mapped_vk = CF_KEY_NUMPAD_ADD;
        else if (ks.virtual_key == 0x6Du) mapped_vk = CF_KEY_NUMPAD_SUB;

        CfInputEvent *ev = &out_events[count++];
        memset(ev, 0, sizeof(*ev));
        ev->type = is_up ? CF_INPUT_EVENT_KEY_UP : CF_INPUT_EVENT_KEY_DOWN;
        ev->origin = CF_INPUT_ORIGIN_USB_KEYBOARD;
        ev->timestamp_ms = now;
        ev->key_code = mapped_vk;
        ev->modifiers = st->kb_modifiers;
        ev->is_repeat = is_repeat;
        ev->device_slot = ks.user_index;

        bool has_ctrl_or_alt = ((st->kb_modifiers & (CF_MOD_CTRL | CF_MOD_ALT)) != 0) &&
                               ((st->kb_modifiers & CF_MOD_ALTGR) == 0);
        if (is_down && !has_ctrl_or_alt && count < max_events) {
            uint32_t cp = (ks.unicode >= 0x20u) ? (uint32_t)ks.unicode : abnt2_codepoint_from_hid(ks.hid_code, st->kb_modifiers);
            if (cp >= 0x20u) {
                char composed[16];
                if (cf_abnt2_feed_codepoint(&st->abnt2, cp, composed) > 0) {
                    CfInputEvent *tev = &out_events[count++];
                    memset(tev, 0, sizeof(*tev));
                    tev->type = CF_INPUT_EVENT_TEXT;
                    tev->origin = CF_INPUT_ORIGIN_USB_KEYBOARD;
                    tev->timestamp_ms = now;
                    tev->key_code = ks.virtual_key;
                    tev->modifiers = st->kb_modifiers;
                    tev->is_repeat = is_repeat;
                    memcpy(tev->utf8, composed, sizeof(tev->utf8));
                    tev->utf8[sizeof(tev->utf8) - 1] = '\0';
                }
            }
        }
    }
#endif

    return count;
}

static bool xsdk_input_init(void *ctx)
{
    if (!ctx) return false;
    memset(ctx, 0, sizeof(CfXsdkInputCtx));
    return true;
}

static void xsdk_input_shutdown(void *ctx)
{
    (void)ctx;
}

void cf_xsdk_get_platform_adapter(CfPlatformAdapter *out_adapter)
{
    if (!out_adapter) return;
    out_adapter->init = xsdk_input_init;
    out_adapter->shutdown = xsdk_input_shutdown;
    out_adapter->now_ms = xsdk_now_ms;
    out_adapter->query_memory = xsdk_query_memory;
    out_adapter->query_input_caps = xsdk_query_input_caps;
    out_adapter->poll_input = xsdk_poll_input;
}

#endif /* CF_TARGET_XBOX360_XSDK */
