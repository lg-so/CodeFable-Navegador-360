#include "../../src/core/cf_shell.h"
#include "../../src/engine/cf_async_loader.h"
#include "../../src/engine/cf_dom.h"
#include "../../src/engine/cf_image.h"
#include "../../src/engine/cf_js.h"
#include "../../src/engine/cf_media.h"
#include "../../src/engine/cf_net.h"
#include "../../src/engine/cf_pdf.h"
#include "../../src/engine/cf_reader.h"
#include "../../src/ui/cf_font.h"
#include "../../src/ui/cf_render.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint32_t g_test_fb[CF_FB_WIDTH * CF_FB_HEIGHT];

static uint64_t now_us_mono(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static int32_t test_font_w(void *u, const char *s, int32_t px, bool bold) { return cf_font_measure_width((CfFontEngine *)u, s, px, bold); }
static int32_t test_font_h(void *u, const char *s, int32_t max_w, int32_t px, bool bold, int32_t *lines) { return cf_font_measure_height((CfFontEngine *)u, s, max_w, px, bold, lines); }

static void pump_until(CfJsEngine *js, CfDomDocument *doc, int32_t node_idx, const char *expect)
{
    char jerr[160] = { 0 };
    for (int i = 0; i < 120; ++i) {
        cf_js_pump_timers(js, (uint64_t)(now_us_mono() / 1000u) + 50u, jerr, sizeof(jerr));
        if (doc->nodes[node_idx].text && strstr(doc->nodes[node_idx].text, expect) != NULL) return;
        struct timespec ts = { .tv_sec = 0, .tv_nsec = 5000000L };
        nanosleep(&ts, NULL);
    }
}

static void test_v04_web_compat_shadow_idb_async_fetch_and_selectors(CfBrowserShell *shell, CfFontEngine *font)
{
    CfDomDocument *doc_ptr = (CfDomDocument *)calloc(1, sizeof(CfDomDocument));
    assert(doc_ptr != NULL);
    #define doc (*doc_ptr)
    cf_dom_init(&doc);
    cf_dom_set_text_measurer(&doc, test_font_w, test_font_h, font);

    const char *html =
        "<!DOCTYPE html><html><head><title>Compat v0.4</title><style>"
        ":root { --cor-ok: #10b981; }"
        "p { color: #94a3b8; }"
        ".wrap > p.alvo[data-tipo^=\"est\"] { color: var(--inexistente, #f59e0b); }"
        "#esp { color: var(--cor-ok); }"
        "li:first-child { background: #1e293b; }"
        "</style></head><body>"
        "<div id=\"wrap\" class=\"wrap\">"
        "  <p id=\"esp\" class=\"alvo\" data-tipo=\"estudo\">Texto inicial</p>"
        "  <p id=\"attr-p\" class=\"alvo\" data-tipo=\"estudo\">Fallback Var</p>"
        "</div>"
        "<ul><li id=\"li1\">Primeiro</li><li id=\"li2\">Segundo</li></ul>"
        "<div id=\"host-open\"></div>"
        "<div id=\"host-closed\"></div>"
        "<div id=\"dyn-box\"></div>"
        "<div id=\"bubble-parent\"><button id=\"bubble-btn\">Clique</button></div>"
        "<form id=\"mp-form\" method=\"POST\" enctype=\"multipart/form-data\">"
        "  <input name=\"autor\" value=\"Joao\" />"
        "</form>"
        "<p id=\"res-async\"></p>"
        "<p id=\"res-idb\"></p>"
        "<p id=\"res-shadow\"></p>"
        "<p id=\"res-bubble\"></p>"
        "<script>"
        "/* 1. Shadow DOM open + closed com CSS isolado */"
        "var hOpen = document.getElementById('host-open');"
        "var sr = hOpen.attachShadow({ mode: 'open' });"
        "sr.innerHTML = '<style>span { color: #38bdf8; }</style><span id=\"in-sh\">Dentro do Shadow</span>';"
        "var hClosed = document.getElementById('host-closed');"
        "var srC = hClosed.attachShadow({ mode: 'closed' });"
        "document.getElementById('res-shadow').textContent ="
        "  (hOpen.shadowRoot !== null) + ':' + (hClosed.shadowRoot === null) + ':' +"
        "  (document.getElementById('in-sh') === null) + ':' + sr.getElementById('in-sh').textContent;"
        "/* 2. innerHTML real + closest + matches + dataset */"
        "var dyn = document.getElementById('dyn-box');"
        "dyn.innerHTML = '<div class=\"box\"><span id=\"inner-sp\">HTML Real</span></div>';"
        "var sp = document.getElementById('inner-sp');"
        "if (!sp || !sp.closest('.box') || document.getElementById('esp').dataset.tipo !== 'estudo') throw new Error('DOM v0.4 falhou');"
        "/* 3. Event bubbling + stopPropagation */"
        "var trace = '';"
        "document.getElementById('bubble-btn').addEventListener('click', function(ev){ trace += 'btn>'; });"
        "document.getElementById('bubble-parent').addEventListener('click', function(ev){ trace += 'parent'; ev.stopPropagation(); });"
        "window.addEventListener('click', function(){ trace += '>win'; });"
        "document.getElementById('bubble-btn').dispatchEvent(new CustomEvent('click'));"
        "document.getElementById('res-bubble').textContent = trace;"
        "/* 4. IndexedDB persistente */"
        "var req = indexedDB.open('cf_estudos', 1);"
        "req.onupgradeneeded = function(e){ e.target.result.createObjectStore('artigos'); };"
        "req.onsuccess = function(e){"
        "  var db = e.target.result;"
        "  var st = db.transaction('artigos', 'readwrite').objectStore('artigos');"
        "  st.put({ id: 'a1', nome: 'Fisica 360' }, 'a1');"
        "  st.get('a1').onsuccess = function(g){ document.getElementById('res-idb').textContent = 'idb:' + g.target.result.nome; };"
        "};"
        "/* 5. fetch() + XMLHttpRequest verdadeiramente assincronos + FormData */"
        "var fStatus = 0, xStatus = 0;"
        "var fd = new FormData(); fd.append('campo', 'valor');"
        "fetch('file://local_test_page.html').then(function(r){ fStatus = r.status; return r.text(); }).then(function(t){"
        "  var xhr = new XMLHttpRequest();"
        "  xhr.open('GET', 'file://local_test_page.html', true);"
        "  xhr.onload = function(){ xStatus = xhr.status; document.getElementById('res-async').textContent = 'async:' + fStatus + ':' + xStatus + ':' + (t.length > 100); };"
        "  xhr.send();"
        "});"
        "</script></body></html>";

    assert(cf_dom_parse_html(&doc, "https://example.com/v04", html));
    cf_dom_recompute_styles_ex(&doc, 1200, true);
    cf_dom_layout(&doc, 1200, 100);

    /* Especificidade (#esp vence .wrap > p.alvo[...]) + fallback var() + :first-child */
    int32_t esp = cf_dom_get_by_id(&doc, "esp");
    int32_t attr_p = cf_dom_get_by_id(&doc, "attr-p");
    int32_t li1 = cf_dom_get_by_id(&doc, "li1");
    int32_t li2 = cf_dom_get_by_id(&doc, "li2");
    assert(doc.nodes[esp].style.color_rgb == 0x10B981u);
    assert(doc.nodes[attr_p].style.color_rgb == 0xF59E0Bu);
    assert(doc.nodes[li1].style.has_bg && !doc.nodes[li2].style.has_bg);

    /* Serializacao multipart/form-data */
    int32_t mp = cf_dom_get_by_id(&doc, "mp-form");
    char mp_out[512];
    assert(cf_dom_serialize_form_multipart(&doc, mp, "BND360", mp_out, sizeof(mp_out)) > 0);
    assert(strstr(mp_out, "--BND360\r\nContent-Disposition: form-data; name=\"autor\"\r\n\r\nJoao\r\n--BND360--") != NULL);

    /* Navegacao Tab / Shift+Tab */
    int32_t f1 = cf_dom_next_focusable(&doc, -1, false);
    int32_t f2 = cf_dom_next_focusable(&doc, f1, false);
    assert(f1 >= 0 && f2 >= 0 && f1 != f2);
    assert(cf_dom_next_focusable(&doc, f2, true) == f1);

    CfJsEngine *js = cf_js_create(&doc, shell, NULL);
    char jerr[160] = { 0 };
    assert(cf_js_run_document_scripts(js, jerr, sizeof(jerr)));

    int32_t r_sh = cf_dom_get_by_id(&doc, "res-shadow");
    int32_t r_bb = cf_dom_get_by_id(&doc, "res-bubble");
    int32_t r_idb = cf_dom_get_by_id(&doc, "res-idb");
    int32_t r_as = cf_dom_get_by_id(&doc, "res-async");

    assert(strcmp(doc.nodes[r_sh].text, "true:true:true:Dentro do Shadow") == 0);
    assert(strcmp(doc.nodes[r_bb].text, "btn>parent") == 0); /* stopPropagation impediu >win */

    pump_until(js, &doc, r_idb, "idb:Fisica 360");
    assert(doc.nodes[r_idb].text && strstr(doc.nodes[r_idb].text, "idb:Fisica 360") != NULL);

    pump_until(js, &doc, r_as, "async:200:200:true");
    assert(doc.nodes[r_as].text && strstr(doc.nodes[r_as].text, "async:200:200:true") != NULL);

    cf_js_destroy(js);
    cf_dom_destroy(&doc);
    #undef doc
    free(doc_ptr);
}

static void test_reader_mode_and_render(CfBrowserShell *shell, CfFontEngine *font)
{
    CfDomDocument *doc_p = (CfDomDocument *)calloc(1, sizeof(CfDomDocument));
    CfDomDocument *rdoc_p = (CfDomDocument *)calloc(1, sizeof(CfDomDocument));
    assert(doc_p && rdoc_p);
    #define doc (*doc_p)
    #define rdoc (*rdoc_p)
    cf_dom_init(&doc);
    const char *article =
        "<html><head><title>Arquitetura PowerPC do Xbox 360</title></head><body>"
        "<nav><a href=\"/\">Menu Lateral Inutil</a></nav>"
        "<article><h1>Arquitetura PowerPC do Xbox 360</h1>"
        "<p>O processador Xenon possui tres nucleos PowerPC simetricos operando a 3,2 GHz com seis threads de hardware.</p>"
        "<p>Cada nucleo conta com extensoes vetoriais VMX128 e 512 MiB de memoria unificada GDDR3 compartilhada com a GPU Xenos.</p>"
        "<p>O modo leitura do CodeFable Navegador 360 remove menus e barras laterais para facilitar o estudo em telas de TV 720p.</p>"
        "</article><footer>Rodape do site</footer></body></html>";
    assert(cf_dom_parse_html(&doc, "https://estudo.example/xbox360", article));
    assert(cf_reader_is_article_candidate(&doc));

    char *rhtml = cf_reader_build_html(&doc, true);
    assert(rhtml != NULL);
    assert(strstr(rhtml, "Modo Leitura CodeFable") != NULL);
    assert(strstr(rhtml, "processador Xenon") != NULL);
    assert(strstr(rhtml, "Menu Lateral Inutil") == NULL);

    cf_dom_init(&rdoc);
    cf_dom_set_text_measurer(&rdoc, test_font_w, test_font_h, font);
    assert(cf_dom_parse_html(&rdoc, "https://estudo.example/xbox360", rhtml));
    free(rhtml);

    CfUiRuntimeState ui;
    memset(&ui, 0, sizeof(ui));
    ui.font = font;
    ui.menu_open = true;
    uint64_t t0 = now_us_mono();
    for (int i = 0; i < 10; ++i) {
        cf_dom_layout(&rdoc, CF_FB_WIDTH - 64, 100);
        cf_render_frame(g_test_fb, shell, &rdoc, &ui);
    }
    uint64_t avg_us = (now_us_mono() - t0) / 10u;

    cf_dom_destroy(&rdoc);
    cf_dom_destroy(&doc);
    #undef rdoc
    #undef doc
    free(rdoc_p);
    free(doc_p);
    printf("PASS: test_cf_engine 1.0 (InlineFlow + Select/Table + PDF + Shortcuts + AsyncFetch/XHR + ShadowDOM + IndexedDB + Selectors/Var + Bubbling + Multipart + Tab + ReaderMode + Render 720p avg=%llu us)\n",
           (unsigned long long)avg_us);
}

static void test_inline_order_select_tables_and_pdf(CfBrowserShell *shell, CfFontEngine *font)
{
    CfDomDocument *doc_p = (CfDomDocument *)calloc(1, sizeof(CfDomDocument));
    assert(doc_p != NULL);
    #define doc (*doc_p)
    cf_dom_init(&doc);
    cf_dom_set_text_measurer(&doc, test_font_w, test_font_h, font);

    const char *html =
        "<!DOCTYPE html><html><head><title>Ordem Inline</title></head><body>"
        "<p id=\"frase\">O <a id=\"lnk\" href=\"https://pt.wikipedia.org/wiki/Xbox_360\">Xbox 360</a> é um <a href=\"https://example.com\">console</a> da <b>Microsoft</b>.</p>"
        "<table><tr><td>CPU</td><td>IBM Xenon 3.2 GHz</td></tr></table>"
        "<select id=\"sel\" name=\"idioma\"><option value=\"pt\">Português</option><option value=\"en\">Inglês</option></select>"
        "</body></html>";
    assert(cf_dom_parse_html(&doc, "https://estudo.local/", html));
    cf_dom_layout(&doc, CF_FB_WIDTH - 64, 100);

    int32_t frase = cf_dom_get_by_id(&doc, "frase");
    char ordered[256];
    cf_dom_collect_text_ordered(&doc, frase, ordered, sizeof(ordered));
    assert(strcmp(ordered, "O Xbox 360 é um console da Microsoft.") == 0);
    assert(doc.inline_run_count >= 5);

    /* Hit-test preciso no link intercalado */
    int32_t lnk = cf_dom_get_by_id(&doc, "lnk");
    assert(lnk >= 0 && doc.nodes[lnk].box_w > 0);
    int32_t hit = cf_dom_hit_test(&doc, doc.nodes[lnk].box_x + 4, doc.nodes[lnk].box_y + 4);
    assert(hit == lnk);

    /* Select clicavel */
    int32_t sel = cf_dom_get_by_id(&doc, "sel");
    assert(sel >= 0 && strcmp(doc.nodes[sel].value, "pt") == 0);
    assert(cf_dom_cycle_select(&doc, sel));
    assert(strcmp(doc.nodes[sel].value, "en") == 0);

    /* Leitor nativo de PDF */
    const char *mini_pdf =
        "%PDF-1.4\n"
        "1 0 obj << /Length 64 >> stream\n"
        "BT /F1 12 Tf (Estudo Xbox 360 PowerPC) Tj T* (CodeFable PDF OK) Tj ET\n"
        "endstream endobj\n%%EOF\n";
    assert(cf_pdf_is_document("application/pdf", "https://ex/doc.pdf", (const uint8_t *)mini_pdf, strlen(mini_pdf)));
    size_t pages = 0;
    char *phtml = cf_pdf_render_to_html((const uint8_t *)mini_pdf, strlen(mini_pdf), "https://ex/doc.pdf", true, &pages);
    assert(phtml != NULL && pages == 1);
    assert(strstr(phtml, "Estudo Xbox 360 PowerPC") != NULL);
    assert(strstr(phtml, "CodeFable PDF OK") != NULL);
    free(phtml);

    /* Atalhos personalizaveis */
    size_t before = shell->shortcuts.count;
    assert(cf_shortcuts_add(&shell->shortcuts, "MDN", "https://developer.mozilla.org"));
    assert(shell->shortcuts.count == before + 1);
    assert(cf_shortcuts_remove(&shell->shortcuts, shell->shortcuts.count - 1));
    assert(shell->shortcuts.count == before);

    cf_dom_destroy(&doc);
    #undef doc
    free(doc_p);
}

int main(void)
{
    static CfFontEngine font;
    cf_font_init(&font, NULL, NULL);
    assert(font.ttf_loaded);

    static CfBrowserShell shell;
    cf_shell_init(&shell, CF_CACHE_POLICY_OPTIMIZED);
    test_inline_order_select_tables_and_pdf(&shell, &font);
    test_v04_web_compat_shadow_idb_async_fetch_and_selectors(&shell, &font);
    test_reader_mode_and_render(&shell, &font);
    cf_shell_destroy(&shell);
    cf_font_destroy(&font);
    return 0;
}
