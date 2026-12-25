#ifndef CF_INPUT_H
#define CF_INPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Origem real do evento de entrada — nunca mascarar controle como mouse fisico. */
typedef enum {
    CF_INPUT_ORIGIN_UNKNOWN = 0,
    CF_INPUT_ORIGIN_USB_KEYBOARD = 1,
    CF_INPUT_ORIGIN_USB_MOUSE = 2,
    CF_INPUT_ORIGIN_GAMEPAD = 3,
    CF_INPUT_ORIGIN_OSK = 4,
    CF_INPUT_ORIGIN_SIMULATED = 5
} CfInputOrigin;

typedef enum {
    CF_INPUT_EVENT_NONE = 0,
    CF_INPUT_EVENT_KEY_DOWN = 1,
    CF_INPUT_EVENT_KEY_UP = 2,
    CF_INPUT_EVENT_TEXT = 3,
    CF_INPUT_EVENT_POINTER_MOVE = 4,
    CF_INPUT_EVENT_POINTER_DOWN = 5,
    CF_INPUT_EVENT_POINTER_UP = 6,
    CF_INPUT_EVENT_POINTER_WHEEL = 7,
    CF_INPUT_EVENT_DEVICE_ATTACH = 8,
    CF_INPUT_EVENT_DEVICE_DETACH = 9
} CfInputEventType;

typedef enum {
    CF_MOD_NONE = 0,
    CF_MOD_SHIFT = 1 << 0,
    CF_MOD_CTRL = 1 << 1,
    CF_MOD_ALT = 1 << 2,
    CF_MOD_ALTGR = 1 << 3,
    CF_MOD_CAPSLOCK = 1 << 4
} CfModifiers;

typedef enum {
    CF_KEY_NONE = 0,
    CF_KEY_BACKSPACE = 0x08,
    CF_KEY_TAB = 0x09,
    CF_KEY_ENTER = 0x0D,
    CF_KEY_ESCAPE = 0x1B,
    CF_KEY_SPACE = 0x20,
    CF_KEY_LEFT = 0x25,
    CF_KEY_UP = 0x26,
    CF_KEY_RIGHT = 0x27,
    CF_KEY_DOWN = 0x28,
    CF_KEY_DELETE = 0x2E,
    CF_KEY_HOME = 0x24,
    CF_KEY_END = 0x23,
    CF_KEY_PAGE_UP = 0x21,
    CF_KEY_PAGE_DOWN = 0x22,
    CF_KEY_F5 = 0x74,
    CF_KEY_F11 = 0x7A,
    CF_KEY_PLUS = 0xBB,
    CF_KEY_MINUS = 0xBD,
    CF_KEY_ZERO = 0x30,
    /* Teclas virtuais de controle */
    CF_KEY_PAD_A = 0x5800,
    CF_KEY_PAD_B = 0x5801,
    CF_KEY_PAD_X = 0x5802,
    CF_KEY_PAD_Y = 0x5803,
    CF_KEY_PAD_LB = 0x5804,
    CF_KEY_PAD_RB = 0x5805,
    CF_KEY_PAD_START = 0x5806,
    CF_KEY_PAD_BACK = 0x5807,
    /* Teclado numerico (faixa isolada sem colisao com ASCII 'a'..'i') */
    CF_KEY_NUMPAD0 = 0x5900,
    CF_KEY_NUMPAD1 = 0x5901,
    CF_KEY_NUMPAD2 = 0x5902,
    CF_KEY_NUMPAD3 = 0x5903,
    CF_KEY_NUMPAD4 = 0x5904,
    CF_KEY_NUMPAD5 = 0x5905,
    CF_KEY_NUMPAD6 = 0x5906,
    CF_KEY_NUMPAD7 = 0x5907,
    CF_KEY_NUMPAD8 = 0x5908,
    CF_KEY_NUMPAD9 = 0x5909,
    CF_KEY_NUMPAD_ADD = 0x590A,
    CF_KEY_NUMPAD_SUB = 0x590B
} CfKeyCode;

typedef enum {
    CF_MOUSE_BUTTON_NONE = 0,
    CF_MOUSE_BUTTON_LEFT = 1,
    CF_MOUSE_BUTTON_RIGHT = 2,
    CF_MOUSE_BUTTON_MIDDLE = 3
} CfMouseButton;

typedef enum {
    CF_FOCUS_ADDRESS_BAR = 0,
    CF_FOCUS_PAGE_CONTENT = 1,
    CF_FOCUS_PAGE_TEXT_INPUT = 2,
    CF_FOCUS_PAGE_PASSWORD = 3,
    CF_FOCUS_FIND_BAR = 4,
    CF_FOCUS_MENU = 5
} CfFocusTarget;

typedef enum {
    CF_ACTION_NONE = 0,
    CF_ACTION_FOCUS_ADDRESS_BAR,
    CF_ACTION_NEW_TAB,
    CF_ACTION_CLOSE_TAB,
    CF_ACTION_NEXT_TAB,
    CF_ACTION_PREV_TAB,
    CF_ACTION_RELOAD,
    CF_ACTION_FIND_IN_PAGE,
    CF_ACTION_COPY,
    CF_ACTION_PASTE,
    CF_ACTION_CUT,
    CF_ACTION_SELECT_ALL,
    CF_ACTION_ZOOM_IN,
    CF_ACTION_ZOOM_OUT,
    CF_ACTION_ZOOM_RESET,
    CF_ACTION_HISTORY_BACK,
    CF_ACTION_HISTORY_FORWARD,
    CF_ACTION_TOGGLE_FULLSCREEN,
    CF_ACTION_TOGGLE_MOUSEKEYS,
    CF_ACTION_TOGGLE_READER_MODE,
    CF_ACTION_OPEN_HISTORY,
    CF_ACTION_OPEN_DOWNLOADS,
    CF_ACTION_FOCUS_NEXT,
    CF_ACTION_FOCUS_PREV,
    CF_ACTION_CANCEL_OR_BLUR,
    CF_ACTION_SUBMIT,
    CF_ACTION_INSERT_TEXT,
    CF_ACTION_FORWARD_KEY_TO_PAGE,
    CF_ACTION_POINTER_CLICK,
    CF_ACTION_POINTER_DOUBLE_CLICK,
    CF_ACTION_POINTER_CONTEXT_MENU,
    CF_ACTION_POINTER_DRAG_START,
    CF_ACTION_POINTER_DRAG_MOVE,
    CF_ACTION_POINTER_DRAG_END,
    CF_ACTION_POINTER_HOVER,
    CF_ACTION_SCROLL_WHEEL,
    CF_ACTION_SAFE_EXIT
} CfBrowserActionKind;

typedef struct {
    CfInputEventType type;
    CfInputOrigin origin;
    uint64_t timestamp_ms;
    uint32_t key_code;
    uint32_t modifiers;
    bool is_repeat;
    /* Texto UTF-8 ja resolvido (ate 15 bytes + NUL). */
    char utf8[16];
    /* Ponteiro / mouse / roda */
    int32_t rel_x;
    int32_t rel_y;
    int32_t abs_x;
    int32_t abs_y;
    CfMouseButton button;
    int32_t wheel_x;
    int32_t wheel_y;
    uint8_t device_slot;
} CfInputEvent;

typedef struct {
    CfBrowserActionKind kind;
    CfInputOrigin origin;
    uint32_t key_code;
    uint32_t modifiers;
    char utf8[16];
    /* Coordenadas em tela e em pagina (compensando overscan e zoom). */
    int32_t screen_x;
    int32_t screen_y;
    int32_t page_x;
    int32_t page_y;
    int32_t wheel_x;
    int32_t wheel_y;
    CfMouseButton button;
    bool consumed_by_chrome;
} CfBrowserAction;

/* Estado da maquina de composicao ABNT2 (teclas mortas e acentuacao). */
typedef struct {
    uint32_t pending_dead_key; /* 0, '\'', '`', '~', '^', '"' */
} CfAbnt2Composer;

/* Snapshot seguro de diagnostico: NUNCA contem texto digitado. */
typedef struct {
    CfInputOrigin last_origin;
    CfInputEventType last_type;
    uint32_t last_modifiers;
    bool keyboard_connected;
    bool mouse_connected;
    bool gamepad_connected;
    bool mouse_hw_api_available;
    int32_t pointer_x;
    int32_t pointer_y;
    uint32_t total_events;
    uint32_t dropped_duplicates;
    uint32_t reconnect_count;
} CfInputDiagSnapshot;

typedef struct {
    int32_t screen_w;
    int32_t screen_h;
    int32_t overscan_px;
    int32_t viewport_x;
    int32_t viewport_y;
    int32_t zoom_pct; /* 75..200 */

    float pointer_x;
    float pointer_y;
    bool left_button_down;
    bool dragging;
    int32_t drag_start_x;
    int32_t drag_start_y;
    uint64_t last_click_ms;
    int32_t last_click_x;
    int32_t last_click_y;

    /* MouseKeys (controle do ponteiro pelo teclado USB sem mouse fisico) */
    bool mousekeys_enabled;
    uint64_t last_mousekey_ms;
    int32_t mousekeys_step;

    /* Protecao contra duplicacao de caractere entre KEY_DOWN e TEXT no mesmo instante */
    uint64_t last_text_ms;
    char last_text_utf8[16];
    uint32_t last_text_key_code;

    CfAbnt2Composer abnt2;
    CfInputDiagSnapshot diag;
} CfInputRouter;

void cf_input_router_init(CfInputRouter *router, int32_t screen_w, int32_t screen_h,
                          int32_t viewport_x, int32_t viewport_y, int32_t overscan_px,
                          int32_t zoom_pct);

void cf_input_router_set_viewport(CfInputRouter *router, int32_t viewport_x, int32_t viewport_y,
                                  int32_t overscan_px, int32_t zoom_pct);

/* Ativa ou desativa MouseKeys (controle do cursor pelo teclado numerico / Alt+Shift+Setas). */
void cf_input_set_mousekeys(CfInputRouter *router, bool enabled);

/* Compoe um caractere Unicode com suporte a teclas mortas ABNT2.
 * Retorna o numero de bytes UTF-8 escritos em out_utf8 (0 se armazenou tecla morta). */
size_t cf_abnt2_feed_codepoint(CfAbnt2Composer *comp, uint32_t codepoint, char out_utf8[16]);

/* Converte um evento da camada comum em acao de navegador/pagina respeitando o foco. */
CfBrowserAction cf_input_route_event(CfInputRouter *router, const CfInputEvent *ev, CfFocusTarget focus);

/* Nome legivel da origem do dispositivo para diagnostico. */
const char *cf_input_origin_name(CfInputOrigin origin);

/* Formata linha segura de diagnostico (sem qualquer texto digitado). */
void cf_input_format_diag_line(const CfInputDiagSnapshot *snap, char *out, size_t out_size);

#ifdef __cplusplus
}
#endif

#endif /* CF_INPUT_H */
