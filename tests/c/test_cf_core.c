#include "../../src/core/cf_cache.h"
#include "../../src/core/cf_cookies.h"
#include "../../src/core/cf_downloads.h"
#include "../../src/core/cf_history.h"
#include "../../src/core/cf_idb.h"
#include "../../src/core/cf_input.h"
#include "../../src/core/cf_security.h"
#include "../../src/core/cf_session.h"
#include "../../src/core/cf_shell.h"
#include "../../src/core/cf_storage.h"
#include "../../src/core/cf_tabs.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void feed_abnt2_sequence(const uint32_t *cps, size_t n, char *out, size_t out_cap)
{
    CfAbnt2Composer comp;
    memset(&comp, 0, sizeof(comp));
    out[0] = '\0';
    size_t pos = 0;
    for (size_t i = 0; i < n; ++i) {
        char buf[16];
        size_t len = cf_abnt2_feed_codepoint(&comp, cps[i], buf);
        if (len > 0 && pos + len < out_cap) {
            memcpy(out + pos, buf, len);
            pos += len;
            out[pos] = '\0';
        }
    }
}

static void test_input_abnt2_mousekeys_and_tab(void)
{
    const uint32_t seq[] = {
        'a', 0x00E7u, '~', 'a', 'o', ',', ' ',
        'e', 'd', 'u', 'c', 'a', 0x00E7u, '~', 'a', 'o', ',', ' ',
        'J', 'o', '~', 'a', 'o', ',', ' ',
        '3', '6', '0', 0x00B0u
    };
    char result[128];
    feed_abnt2_sequence(seq, sizeof(seq) / sizeof(seq[0]), result, sizeof(result));
    assert(strcmp(result, "a\xC3\xA7\xC3\xA3o, educa\xC3\xA7\xC3\xA3o, Jo\xC3\xA3o, 360\xC2\xB0") == 0);

    CfInputRouter r;
    cf_input_router_init(&r, 1280, 720, 0, 56, 20, 100);

    /* Dedup + senha bloqueia copiar e recortar */
    CfInputEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = CF_INPUT_EVENT_TEXT; ev.origin = CF_INPUT_ORIGIN_USB_KEYBOARD;
    ev.timestamp_ms = 100; ev.key_code = 'A'; strcpy(ev.utf8, "a");
    assert(cf_input_route_event(&r, &ev, CF_FOCUS_PAGE_TEXT_INPUT).kind == CF_ACTION_INSERT_TEXT);
    ev.timestamp_ms = 103;
    assert(cf_input_route_event(&r, &ev, CF_FOCUS_PAGE_TEXT_INPUT).kind == CF_ACTION_NONE);
    assert(r.diag.dropped_duplicates == 1);

    memset(&ev, 0, sizeof(ev));
    ev.type = CF_INPUT_EVENT_KEY_DOWN; ev.origin = CF_INPUT_ORIGIN_USB_KEYBOARD;
    ev.key_code = 'x'; ev.modifiers = CF_MOD_CTRL;
    assert(cf_input_route_event(&r, &ev, CF_FOCUS_PAGE_PASSWORD).kind == CF_ACTION_NONE);
    assert(cf_input_route_event(&r, &ev, CF_FOCUS_PAGE_TEXT_INPUT).kind == CF_ACTION_CUT);

    /* Tab / Shift+Tab */
    ev.key_code = CF_KEY_TAB; ev.modifiers = 0;
    assert(cf_input_route_event(&r, &ev, CF_FOCUS_PAGE_CONTENT).kind == CF_ACTION_FOCUS_NEXT);
    ev.modifiers = CF_MOD_SHIFT;
    assert(cf_input_route_event(&r, &ev, CF_FOCUS_PAGE_CONTENT).kind == CF_ACTION_FOCUS_PREV);

    /* MouseKeys: Alt+Shift+M ativa, Numpad6 move cursor, Numpad5 clica */
    ev.key_code = 'M'; ev.modifiers = CF_MOD_ALT | CF_MOD_SHIFT;
    assert(cf_input_route_event(&r, &ev, CF_FOCUS_PAGE_CONTENT).kind == CF_ACTION_TOGGLE_MOUSEKEYS);
    assert(r.mousekeys_enabled);

    int32_t x0 = (int32_t)r.pointer_x;
    ev.key_code = CF_KEY_NUMPAD6; ev.modifiers = 0; ev.timestamp_ms = 500;
    CfBrowserAction mk = cf_input_route_event(&r, &ev, CF_FOCUS_PAGE_CONTENT);
    assert(mk.kind == CF_ACTION_POINTER_HOVER && mk.origin == CF_INPUT_ORIGIN_USB_KEYBOARD && mk.screen_x > x0);
    ev.key_code = CF_KEY_NUMPAD5; ev.timestamp_ms = 520;
    assert(cf_input_route_event(&r, &ev, CF_FOCUS_PAGE_CONTENT).kind == CF_ACTION_POINTER_CLICK);

    /* Atalho Modo Leitura (Ctrl+Alt+R) */
    ev.key_code = 'R'; ev.modifiers = CF_MOD_CTRL | CF_MOD_ALT;
    assert(cf_input_route_event(&r, &ev, CF_FOCUS_PAGE_CONTENT).kind == CF_ACTION_TOGGLE_READER_MODE);
}

static void test_security_csp_mixed_cors(void)
{
    CfSecurityPolicy pol;
    cf_security_init(&pol);
    cf_security_parse_csp(&pol, "default-src 'self'; script-src 'self' https://cdn.example.com; img-src https: data:");
    assert(cf_security_same_origin("https://example.com/a", "https://example.com/b"));
    assert(!cf_security_same_origin("https://example.com/a", "https://evil.test/b"));
    assert(cf_security_csp_allows(&pol, "https://example.com/app", "https://cdn.example.com/lib.js", CF_RES_SCRIPT, false));
    assert(!cf_security_csp_allows(&pol, "https://example.com/app", "https://evil.test/x.js", CF_RES_SCRIPT, false));
    assert(cf_security_is_blocked_mixed_content(&pol, "https://example.com/", "ws://insecure.test/ws", CF_RES_CONNECT));
    assert(!cf_security_cors_allows(&pol, "https://example.com", "https://api.other.test/v1", "https://another.test"));
}

static void test_productivity_history_session_idb_downloads(void)
{
    /* 1. Historico pesquisavel + persistencia */
    CfHistoryStore hist;
    cf_history_init(&hist);
    cf_history_add(&hist, "https://pt.wikipedia.org/wiki/Xbox_360", "Xbox 360 - Wikipedia", 1700000001LL, false);
    cf_history_add(&hist, "https://example.com", "Example Domain", 1700000002LL, false);
    cf_history_add(&hist, "https://secret.test", "Privado", 1700000003LL, true); /* incognito ignorado */
    assert(hist.count == 2);

    size_t hits[8];
    assert(cf_history_search(&hist, "xbox", hits, 8) == 1);
    assert(strcmp(hist.items[hits[0]].title, "Xbox 360 - Wikipedia") == 0);
    assert(cf_history_save(&hist, "cf_test_history.tsv"));
    CfHistoryStore hist2;
    assert(cf_history_load(&hist2, "cf_test_history.tsv"));
    assert(hist2.count == 2);
    remove("cf_test_history.tsv");

    /* 2. Restauracao de sessao (ignora abas incognito) */
    CfTabManager tm;
    cf_tabs_init(&tm);
    cf_tabs_navigate_active(&tm, "https://example.com", "Example");
    cf_tabs_open(&tm, "https://pt.wikipedia.org/wiki/Xbox_360", false);
    cf_tabs_open(&tm, "https://incognito.test", true);
    assert(cf_session_save(&tm, "cf_test_session.tsv"));
    assert(cf_session_has_saved("cf_test_session.tsv"));
    CfTabManager tm2;
    cf_tabs_init(&tm2);
    assert(cf_session_restore(&tm2, "cf_test_session.tsv") == 2);
    assert(strcmp(tm2.tabs[0].url, "https://example.com") == 0);
    assert(strcmp(tm2.tabs[1].url, "https://pt.wikipedia.org/wiki/Xbox_360") == 0);
    remove("cf_test_session.tsv");

    /* 3. IndexedDB persistente isolado por origem */
    CfIdbStore idb;
    cf_idb_init(&idb);
    assert(cf_idb_put(&idb, "https://example.com", "estudos", "notas", "n1", "{\"titulo\":\"Historia\"}"));
    assert(cf_idb_get(&idb, "https://other.test", "estudos", "notas", "n1") == NULL);
    assert(strstr(cf_idb_get(&idb, "https://example.com", "estudos", "notas", "n1"), "Historia") != NULL);
    assert(cf_idb_save(&idb, "cf_test_idb.tsv"));
    CfIdbStore idb2;
    cf_idb_init(&idb2);
    assert(cf_idb_load(&idb2, "cf_test_idb.tsv"));
    assert(idb2.count == 1);
    cf_idb_destroy(&idb);
    cf_idb_destroy(&idb2);
    remove("cf_test_idb.tsv");

    /* 4. Downloads persistentes + FATX */
    CfDownloadManager dlm;
    cf_downloads_init(&dlm);
    const uint8_t pdf[] = "%PDF-1.4 demo";
    char saved[CF_DL_PATH_MAX];
    assert(cf_downloads_save_buffer(&dlm, "cf_test_dl_dir", "artigo_muito_grande_para_fatx_xbox_360_teste.pdf",
                                    pdf, sizeof(pdf) - 1, saved, sizeof(saved)));
    assert(cf_fatx_is_valid_filename(dlm.items[0].filename));
    assert(cf_downloads_save_log(&dlm, "cf_test_dl.tsv"));
    CfDownloadManager dlm2;
    assert(cf_downloads_load_log(&dlm2, "cf_test_dl.tsv"));
    assert(dlm2.count == 1 && dlm2.items[0].bytes_written == sizeof(pdf) - 1);
    remove(saved);
    remove("cf_test_dl.tsv");
}

int main(void)
{
    test_input_abnt2_mousekeys_and_tab();
    test_security_csp_mixed_cors();
    test_productivity_history_session_idb_downloads();
    printf("PASS: test_cf_core v0.4 (MouseKeys + Tab + History + Session + IndexedDB + Downloads + Security)\n");
    return 0;
}
