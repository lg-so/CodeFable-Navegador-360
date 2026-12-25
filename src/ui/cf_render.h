#ifndef CF_RENDER_H
#define CF_RENDER_H

#include "../core/cf_shell.h"
#include "../engine/cf_dom.h"
#include "../engine/cf_media.h"
#include "../platform/cf_platform.h"
#include "cf_font.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    CF_FB_WIDTH = 1280,
    CF_FB_HEIGHT = 720,
    CF_CHROME_HEIGHT = 90
};

typedef enum {
    CF_UI_HIT_NONE = 0,
    CF_UI_HIT_BACK,
    CF_UI_HIT_FORWARD,
    CF_UI_HIT_RELOAD,
    CF_UI_HIT_HOME,
    CF_UI_HIT_ADDRESS_BAR,
    CF_UI_HIT_READER_BTN,
    CF_UI_HIT_BOOKMARK,
    CF_UI_HIT_DOWNLOADS_BTN,
    CF_UI_HIT_NEW_TAB,
    CF_UI_HIT_MENU,
    CF_UI_HIT_TAB_ITEM,
    CF_UI_HIT_TAB_CLOSE,
    CF_UI_HIT_MENU_ZOOM,
    CF_UI_HIT_MENU_OVERSCAN,
    CF_UI_HIT_MENU_UA,
    CF_UI_HIT_MENU_THEME,
    CF_UI_HIT_MENU_READER,
    CF_UI_HIT_MENU_MOUSEKEYS,
    CF_UI_HIT_MENU_HISTORY,
    CF_UI_HIT_MENU_DOWNLOADS,
    CF_UI_HIT_MENU_PRIVATE_TAB,
    CF_UI_HIT_MENU_FIND,
    CF_UI_HIT_MENU_SAVE_OFFLINE,
    CF_UI_HIT_MENU_PRINT_FILE,
    CF_UI_HIT_MENU_RESTORE_SESSION,
    CF_UI_HIT_MENU_FULLSCREEN,
    CF_UI_HIT_MENU_CLEAR_DATA,
    CF_UI_HIT_MENU_DIAG,
    CF_UI_HIT_MENU_EXIT,
    CF_UI_HIT_VIEWPORT
} CfUiHitKind;

typedef struct {
    CfUiHitKind kind;
    int32_t index;
    int32_t page_x;
    int32_t page_y;
} CfUiHitResult;

typedef struct {
    bool menu_open;
    bool diag_mode;
    bool loading;
    bool find_open;
    bool address_selected_all;
    bool input_selected_all;
    int32_t load_progress_pct;
    char load_stage[96];
    char find_query[96];
    int32_t find_match_node;
    size_t find_match_cur;
    size_t find_match_total;
    uint32_t last_frame_us;
    size_t active_websockets;
    size_t pending_async_net;
    char address_edit[CF_URL_MAX];
    char status_toast[160];
    CfMemorySnapshot mem;
    CfInputHardwareCaps caps;
    CfFontEngine *font;
    const CfMediaPool *media;
} CfUiRuntimeState;

/* Desenha o navegador CodeFable 360 v0.4 completo no framebuffer 1280x720 (0xFFRRGGBB). */
void cf_render_frame(uint32_t *fb, const CfBrowserShell *shell, const CfDomDocument *doc,
                     const CfUiRuntimeState *ui);

/* Hit-test completo da barra moderna, abas, menu 2-colunas e viewport. */
CfUiHitResult cf_ui_hit_test(const CfBrowserShell *shell, const CfUiRuntimeState *ui,
                             int32_t screen_x, int32_t screen_y);

#ifdef __cplusplus
}
#endif

#endif /* CF_RENDER_H */
