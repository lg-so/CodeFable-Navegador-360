#include "cf_js.h"
#include "cf_async_net.h"
#include "cf_net.h"
#include "cf_wasm.h"
#include "cf_ws.h"

#include "quickjs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CF_JS_MAX_LISTENERS 160
#define CF_JS_MAX_TIMERS 48
#define CF_JS_MAX_OBSERVERS 16
#define CF_JS_MAX_ASYNC_REQ 16
#define CF_JS_MEMORY_LIMIT (16u * 1024u * 1024u)
#define CF_JS_TIMEOUT_MS 3000u

typedef struct {
    bool active;
    int32_t node_idx; /* -2 = window, -3 = document */
    char event_name[28];
    JSValue callback;
} CfJsListener;

typedef struct {
    bool active;
    bool repeating;
    int32_t id;
    uint32_t interval_ms;
    uint64_t fire_at_ms;
    JSValue callback;
} CfJsTimer;

typedef struct {
    bool active;
    int32_t target_node;
    bool child_list;
    bool attributes;
    bool char_data;
    bool subtree;
    uint32_t last_seq;
    JSValue callback;
} CfJsObserver;

typedef struct {
    bool active;
    int32_t ws_id;
    JSValue js_obj;
} CfJsWsBinding;

typedef struct {
    bool active;
    int32_t job_id;
    JSValue on_done_cb;
} CfJsAsyncNetBinding;

struct CfJsEngine {
    JSRuntime *rt;
    JSContext *ctx;
    CfDomDocument *doc;
    CfBrowserShell *shell;
    char ca_bundle[256];
    char origin[CF_STORAGE_ORIGIN_MAX];
    char host[CF_HOST_MAX];
    bool is_https;
    bool incognito;
    uint64_t boot_ms;
    uint64_t exec_deadline_ms;

    CfJsListener listeners[CF_JS_MAX_LISTENERS];
    CfJsTimer timers[CF_JS_MAX_TIMERS];
    int32_t next_timer_id;
    CfJsObserver observers[CF_JS_MAX_OBSERVERS];

    CfWsManager ws_mgr;
    CfJsWsBinding ws_bindings[CF_WS_MAX_SOCKETS];

    CfAsyncNetQueue async_net;
    CfJsAsyncNetBinding async_bindings[CF_JS_MAX_ASYNC_REQ];

    CfWasmInstance *wasm_slots[4];

    bool last_prevent_default;
    bool last_stop_propagation;
};

static uint64_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static int js_interrupt_handler(JSRuntime *rt, void *opaque)
{
    (void)rt;
    CfJsEngine *eng = (CfJsEngine *)opaque;
    if (!eng || eng->exec_deadline_ms == 0) return 0;
    return monotonic_ms() > eng->exec_deadline_ms ? 1 : 0;
}

static int32_t read_node_idx(JSContext *ctx, JSValueConst obj)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, "__cfNodeIdx");
    int32_t idx = -1;
    JS_ToInt32(ctx, &idx, v);
    JS_FreeValue(ctx, v);
    return idx;
}

static JSValue make_dom_wrapper(JSContext *ctx, int32_t node_idx);

static JSValue js_el_get_text(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (!eng || !eng->doc || idx < 0 || (size_t)idx >= eng->doc->node_count) return JS_NewString(ctx, "");
    const CfDomNode *n = &eng->doc->nodes[idx];
    if (n->first_child >= 0 || n->shadow_root >= 0) {
        char buf[4096];
        cf_dom_collect_text_ordered(eng->doc, idx, buf, sizeof(buf));
        return JS_NewString(ctx, buf);
    }
    return JS_NewString(ctx, n->text ? n->text : "");
}

static JSValue js_el_set_text(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (eng && eng->doc && argc >= 1) {
        const char *s = JS_ToCString(ctx, argv[0]);
        if (s) { cf_dom_set_text(eng->doc, idx, s); JS_FreeCString(ctx, s); }
    }
    return JS_UNDEFINED;
}

static JSValue js_el_set_inner_html(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (eng && eng->doc && argc >= 1) {
        const char *s = JS_ToCString(ctx, argv[0]);
        if (s) { cf_dom_set_inner_html(eng->doc, idx, s); JS_FreeCString(ctx, s); }
    }
    return JS_UNDEFINED;
}

static JSValue js_el_get_value(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (!eng || !eng->doc || idx < 0 || (size_t)idx >= eng->doc->node_count) return JS_NewString(ctx, "");
    const char *v = eng->doc->nodes[idx].value;
    return JS_NewString(ctx, v ? v : "");
}

static JSValue js_el_set_value(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (eng && eng->doc && argc >= 1) {
        const char *s = JS_ToCString(ctx, argv[0]);
        if (s) { cf_dom_set_value(eng->doc, idx, s); JS_FreeCString(ctx, s); }
    }
    return JS_UNDEFINED;
}

static JSValue js_el_get_checked(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (!eng || !eng->doc || idx < 0 || (size_t)idx >= eng->doc->node_count) return JS_FALSE;
    return JS_NewBool(ctx, eng->doc->nodes[idx].checked);
}

static JSValue js_el_set_checked(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (eng && eng->doc && idx >= 0 && (size_t)idx < eng->doc->node_count && argc >= 1) {
        eng->doc->nodes[idx].checked = (JS_ToBool(ctx, argv[0]) != 0);
        cf_dom_record_mutation(eng->doc, CF_MUT_ATTRIBUTES, idx, "checked");
    }
    return JS_UNDEFINED;
}

static void add_listener_slot(CfJsEngine *eng, int32_t node_idx, const char *ev, JSValueConst fn)
{
    for (size_t i = 0; i < CF_JS_MAX_LISTENERS; ++i) {
        if (!eng->listeners[i].active) {
            eng->listeners[i].active = true;
            eng->listeners[i].node_idx = node_idx;
            snprintf(eng->listeners[i].event_name, sizeof(eng->listeners[i].event_name), "%.27s", ev);
            eng->listeners[i].callback = JS_DupValue(eng->ctx, fn);
            return;
        }
    }
}

static JSValue js_el_add_event_listener(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || argc < 2 || !JS_IsFunction(ctx, argv[1])) return JS_UNDEFINED;
    int32_t idx = read_node_idx(ctx, this_val);
    const char *ev = JS_ToCString(ctx, argv[0]);
    if (ev) { add_listener_slot(eng, idx, ev, argv[1]); JS_FreeCString(ctx, ev); }
    return JS_UNDEFINED;
}

static JSValue js_el_remove_event_listener(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || argc < 2) return JS_UNDEFINED;
    int32_t idx = read_node_idx(ctx, this_val);
    const char *ev = JS_ToCString(ctx, argv[0]);
    if (ev) {
        for (size_t i = 0; i < CF_JS_MAX_LISTENERS; ++i) {
            if (eng->listeners[i].active && eng->listeners[i].node_idx == idx &&
                strcmp(eng->listeners[i].event_name, ev) == 0 &&
                JS_VALUE_GET_PTR(eng->listeners[i].callback) == JS_VALUE_GET_PTR(argv[1])) {
                JS_FreeValue(ctx, eng->listeners[i].callback);
                eng->listeners[i].active = false;
                break;
            }
        }
        JS_FreeCString(ctx, ev);
    }
    return JS_UNDEFINED;
}

static JSValue js_el_dispatch_event(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || argc < 1) return JS_FALSE;
    int32_t idx = read_node_idx(ctx, this_val);
    JSValue tv = JS_GetPropertyStr(ctx, argv[0], "type");
    const char *t = JS_ToCString(ctx, tv);
    bool prevented = false;
    if (t) {
        char err[128] = { 0 };
        prevented = cf_js_dispatch_event(eng, idx, t, err, sizeof(err));
        JS_FreeCString(ctx, t);
    }
    JS_FreeValue(ctx, tv);
    return JS_NewBool(ctx, !prevented);
}

static JSValue js_el_set_style_prop(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (eng && eng->doc && argc >= 2) {
        const char *prop = JS_ToCString(ctx, argv[0]);
        const char *val = JS_ToCString(ctx, argv[1]);
        if (prop && val) cf_dom_apply_style_prop(eng->doc, idx, prop, val);
        if (prop) JS_FreeCString(ctx, prop);
        if (val) JS_FreeCString(ctx, val);
    }
    return JS_UNDEFINED;
}

static JSValue js_el_class_op(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (!eng || !eng->doc || idx < 0 || (size_t)idx >= eng->doc->node_count || argc < 2) return JS_FALSE;
    const char *op = JS_ToCString(ctx, argv[0]);
    const char *cls = JS_ToCString(ctx, argv[1]);
    bool res = false;
    if (op && cls) {
        if (strcmp(op, "contains") == 0) res = cf_dom_node_has_class(&eng->doc->nodes[idx], cls);
        else if (strcmp(op, "add") == 0) { cf_dom_node_add_class(eng->doc, idx, cls); res = true; }
        else if (strcmp(op, "remove") == 0) { cf_dom_node_remove_class(eng->doc, idx, cls); res = true; }
        else if (strcmp(op, "toggle") == 0) {
            if (cf_dom_node_has_class(&eng->doc->nodes[idx], cls)) {
                cf_dom_node_remove_class(eng->doc, idx, cls); res = false;
            } else {
                cf_dom_node_add_class(eng->doc, idx, cls); res = true;
            }
        }
    }
    if (op) JS_FreeCString(ctx, op);
    if (cls) JS_FreeCString(ctx, cls);
    return JS_NewBool(ctx, res);
}

static JSValue js_el_set_attr(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (!eng || !eng->doc || idx < 0 || (size_t)idx >= eng->doc->node_count || argc < 2) return JS_UNDEFINED;
    const char *k = JS_ToCString(ctx, argv[0]);
    const char *v = JS_ToCString(ctx, argv[1]);
    if (k && v) {
        CfDomNode *n = &eng->doc->nodes[idx];
        if (strcmp(k, "id") == 0) snprintf(n->id, sizeof(n->id), "%s", v);
        else if (strcmp(k, "class") == 0) { snprintf(n->class_name, sizeof(n->class_name), "%s", v); cf_dom_recompute_styles(eng->doc); }
        else if (strcmp(k, "href") == 0) snprintf(n->href, sizeof(n->href), "%s", v);
        else if (strcmp(k, "src") == 0) snprintf(n->src, sizeof(n->src), "%s", v);
        else if (strcmp(k, "value") == 0) cf_dom_set_value(eng->doc, idx, v);
        else if (strcmp(k, "disabled") == 0) n->disabled = true;
        else if (strncmp(k, "data-", 5) == 0) cf_dom_set_data_attr(eng->doc, idx, k + 5, v);
        cf_dom_record_mutation(eng->doc, CF_MUT_ATTRIBUTES, idx, k);
    }
    if (k) JS_FreeCString(ctx, k);
    if (v) JS_FreeCString(ctx, v);
    return JS_UNDEFINED;
}

static JSValue js_el_get_attr(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (!eng || !eng->doc || idx < 0 || (size_t)idx >= eng->doc->node_count || argc < 1) return JS_NULL;
    const char *k = JS_ToCString(ctx, argv[0]);
    JSValue ret = JS_NULL;
    if (k) {
        const CfDomNode *n = &eng->doc->nodes[idx];
        if (strcmp(k, "id") == 0 && n->id[0]) ret = JS_NewString(ctx, n->id);
        else if (strcmp(k, "class") == 0 && n->class_name[0]) ret = JS_NewString(ctx, n->class_name);
        else if (strcmp(k, "href") == 0 && n->href[0]) ret = JS_NewString(ctx, n->href);
        else if (strcmp(k, "src") == 0 && n->src[0]) ret = JS_NewString(ctx, n->src);
        else if (strcmp(k, "value") == 0 && n->value) ret = JS_NewString(ctx, n->value);
        else if (strncmp(k, "data-", 5) == 0) {
            const char *dv = cf_dom_get_data_attr(eng->doc, idx, k + 5);
            if (dv) ret = JS_NewString(ctx, dv);
        }
        JS_FreeCString(ctx, k);
    }
    return ret;
}

static JSValue js_el_append_child(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->doc || argc < 1) return JS_UNDEFINED;
    int32_t p_idx = read_node_idx(ctx, this_val);
    int32_t c_idx = read_node_idx(ctx, argv[0]);
    if (p_idx >= 0 && c_idx >= 0) cf_dom_append_child(eng->doc, p_idx, c_idx);
    return JS_DupValue(ctx, argv[0]);
}

static JSValue js_el_insert_before(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->doc || argc < 1) return JS_UNDEFINED;
    int32_t p_idx = read_node_idx(ctx, this_val);
    int32_t c_idx = read_node_idx(ctx, argv[0]);
    int32_t r_idx = (argc >= 2 && JS_IsObject(argv[1])) ? read_node_idx(ctx, argv[1]) : -1;
    if (p_idx >= 0 && c_idx >= 0) cf_dom_insert_before(eng->doc, p_idx, c_idx, r_idx);
    return JS_DupValue(ctx, argv[0]);
}

static JSValue js_el_remove_child(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->doc || argc < 1) return JS_UNDEFINED;
    int32_t c_idx = read_node_idx(ctx, argv[0]);
    if (c_idx > 0) cf_dom_remove_node(eng->doc, c_idx);
    return JS_DupValue(ctx, argv[0]);
}

static JSValue js_el_remove(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (eng && eng->doc && idx > 0) cf_dom_remove_node(eng->doc, idx);
    return JS_UNDEFINED;
}

static JSValue js_el_query_selector(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->doc || argc < 1) return JS_NULL;
    int32_t root = read_node_idx(ctx, this_val);
    const char *sel = JS_ToCString(ctx, argv[0]);
    if (!sel) return JS_NULL;
    int32_t idx = cf_dom_query_selector_in_root(eng->doc, root, sel);
    JS_FreeCString(ctx, sel);
    return make_dom_wrapper(ctx, idx);
}

static JSValue js_el_query_selector_all(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    JSValue arr = JS_NewArray(ctx);
    if (!eng || !eng->doc || argc < 1) return arr;
    int32_t root = read_node_idx(ctx, this_val);
    const char *sel = JS_ToCString(ctx, argv[0]);
    if (!sel) return arr;
    int32_t hits[64];
    size_t n = cf_dom_query_selector_all_in_root(eng->doc, root, sel, hits, 64);
    JS_FreeCString(ctx, sel);
    for (size_t i = 0; i < n; ++i) JS_SetPropertyUint32(ctx, arr, (uint32_t)i, make_dom_wrapper(ctx, hits[i]));
    return arr;
}

static JSValue js_el_get_by_id(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->doc || argc < 1) return JS_NULL;
    int32_t root = read_node_idx(ctx, this_val);
    const char *id = JS_ToCString(ctx, argv[0]);
    if (!id) return JS_NULL;
    int32_t idx = cf_dom_get_by_id_in_root(eng->doc, root, id);
    JS_FreeCString(ctx, id);
    return make_dom_wrapper(ctx, idx);
}

static JSValue js_el_matches(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->doc || argc < 1) return JS_FALSE;
    int32_t idx = read_node_idx(ctx, this_val);
    const char *sel = JS_ToCString(ctx, argv[0]);
    bool m = sel ? cf_dom_matches(eng->doc, idx, sel) : false;
    if (sel) JS_FreeCString(ctx, sel);
    return JS_NewBool(ctx, m);
}

static JSValue js_el_closest(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->doc || argc < 1) return JS_NULL;
    int32_t idx = read_node_idx(ctx, this_val);
    const char *sel = JS_ToCString(ctx, argv[0]);
    int32_t hit = sel ? cf_dom_closest(eng->doc, idx, sel) : -1;
    if (sel) JS_FreeCString(ctx, sel);
    return make_dom_wrapper(ctx, hit);
}

static JSValue js_el_get_rect(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    JSValue o = JS_NewObject(ctx);
    if (eng && eng->doc && idx >= 0 && (size_t)idx < eng->doc->node_count) {
        const CfDomNode *n = &eng->doc->nodes[idx];
        JS_SetPropertyStr(ctx, o, "x", JS_NewInt32(ctx, n->box_x));
        JS_SetPropertyStr(ctx, o, "y", JS_NewInt32(ctx, n->box_y));
        JS_SetPropertyStr(ctx, o, "left", JS_NewInt32(ctx, n->box_x));
        JS_SetPropertyStr(ctx, o, "top", JS_NewInt32(ctx, n->box_y));
        JS_SetPropertyStr(ctx, o, "width", JS_NewInt32(ctx, n->box_w));
        JS_SetPropertyStr(ctx, o, "height", JS_NewInt32(ctx, n->box_h));
        JS_SetPropertyStr(ctx, o, "right", JS_NewInt32(ctx, n->box_x + n->box_w));
        JS_SetPropertyStr(ctx, o, "bottom", JS_NewInt32(ctx, n->box_y + n->box_h));
    }
    return o;
}

static JSValue js_el_focus(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (eng && eng->doc && idx >= 0 && (size_t)idx < eng->doc->node_count) {
        eng->doc->focused_node = idx;
    }
    return JS_UNDEFINED;
}

static JSValue js_el_blur(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (eng && eng->doc && eng->doc->focused_node == idx) eng->doc->focused_node = -1;
    return JS_UNDEFINED;
}

static JSValue js_el_attach_shadow(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->doc) return JS_NULL;
    int32_t idx = read_node_idx(ctx, this_val);
    bool closed = false;
    if (argc >= 1 && JS_IsObject(argv[0])) {
        JSValue mv = JS_GetPropertyStr(ctx, argv[0], "mode");
        const char *ms = JS_ToCString(ctx, mv);
        if (ms && strcmp(ms, "closed") == 0) closed = true;
        if (ms) JS_FreeCString(ctx, ms);
        JS_FreeValue(ctx, mv);
    }
    int32_t sr = cf_dom_attach_shadow(eng->doc, idx, closed);
    return make_dom_wrapper(ctx, sr);
}

static JSValue js_el_get_shadow_root(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (!eng || !eng->doc || idx < 0 || (size_t)idx >= eng->doc->node_count) return JS_NULL;
    const CfDomNode *n = &eng->doc->nodes[idx];
    if (n->shadow_root < 0 || n->shadow_closed) return JS_NULL;
    return make_dom_wrapper(ctx, n->shadow_root);
}

static JSValue js_el_get_parent(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (!eng || !eng->doc || idx < 0 || (size_t)idx >= eng->doc->node_count) return JS_NULL;
    return make_dom_wrapper(ctx, eng->doc->nodes[idx].parent);
}

static JSValue js_el_get_children(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    JSValue arr = JS_NewArray(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (!eng || !eng->doc || idx < 0 || (size_t)idx >= eng->doc->node_count) return arr;
    uint32_t k = 0;
    int32_t c = eng->doc->nodes[idx].first_child;
    while (c >= 0 && k < 128) {
        JS_SetPropertyUint32(ctx, arr, k++, make_dom_wrapper(ctx, c));
        c = eng->doc->nodes[c].next_sibling;
    }
    return arr;
}

static JSValue js_el_get_first_child(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (!eng || !eng->doc || idx < 0 || (size_t)idx >= eng->doc->node_count) return JS_NULL;
    return make_dom_wrapper(ctx, eng->doc->nodes[idx].first_child);
}

static JSValue js_el_get_next_sibling(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    int32_t idx = read_node_idx(ctx, this_val);
    if (!eng || !eng->doc || idx < 0 || (size_t)idx >= eng->doc->node_count) return JS_NULL;
    return make_dom_wrapper(ctx, eng->doc->nodes[idx].next_sibling);
}

static JSValue make_dom_wrapper(JSContext *ctx, int32_t node_idx)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->doc || node_idx < 0 || (size_t)node_idx >= eng->doc->node_count) return JS_NULL;

    CfDomNode *n = &eng->doc->nodes[node_idx];
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "__cfNodeIdx", JS_NewInt32(ctx, node_idx));
    JS_SetPropertyStr(ctx, obj, "id", JS_NewString(ctx, n->id));
    JS_SetPropertyStr(ctx, obj, "tagName", JS_NewString(ctx, n->tag));
    JS_SetPropertyStr(ctx, obj, "href", JS_NewString(ctx, n->href));
    JS_SetPropertyStr(ctx, obj, "addEventListener", JS_NewCFunction(ctx, js_el_add_event_listener, "addEventListener", 2));
    JS_SetPropertyStr(ctx, obj, "removeEventListener", JS_NewCFunction(ctx, js_el_remove_event_listener, "removeEventListener", 2));
    JS_SetPropertyStr(ctx, obj, "dispatchEvent", JS_NewCFunction(ctx, js_el_dispatch_event, "dispatchEvent", 1));
    JS_SetPropertyStr(ctx, obj, "appendChild", JS_NewCFunction(ctx, js_el_append_child, "appendChild", 1));
    JS_SetPropertyStr(ctx, obj, "insertBefore", JS_NewCFunction(ctx, js_el_insert_before, "insertBefore", 2));
    JS_SetPropertyStr(ctx, obj, "removeChild", JS_NewCFunction(ctx, js_el_remove_child, "removeChild", 1));
    JS_SetPropertyStr(ctx, obj, "remove", JS_NewCFunction(ctx, js_el_remove, "remove", 0));
    JS_SetPropertyStr(ctx, obj, "setAttribute", JS_NewCFunction(ctx, js_el_set_attr, "setAttribute", 2));
    JS_SetPropertyStr(ctx, obj, "getAttribute", JS_NewCFunction(ctx, js_el_get_attr, "getAttribute", 1));
    JS_SetPropertyStr(ctx, obj, "querySelector", JS_NewCFunction(ctx, js_el_query_selector, "querySelector", 1));
    JS_SetPropertyStr(ctx, obj, "querySelectorAll", JS_NewCFunction(ctx, js_el_query_selector_all, "querySelectorAll", 1));
    JS_SetPropertyStr(ctx, obj, "getElementById", JS_NewCFunction(ctx, js_el_get_by_id, "getElementById", 1));
    JS_SetPropertyStr(ctx, obj, "matches", JS_NewCFunction(ctx, js_el_matches, "matches", 1));
    JS_SetPropertyStr(ctx, obj, "closest", JS_NewCFunction(ctx, js_el_closest, "closest", 1));
    JS_SetPropertyStr(ctx, obj, "getBoundingClientRect", JS_NewCFunction(ctx, js_el_get_rect, "getBoundingClientRect", 0));
    JS_SetPropertyStr(ctx, obj, "focus", JS_NewCFunction(ctx, js_el_focus, "focus", 0));
    JS_SetPropertyStr(ctx, obj, "blur", JS_NewCFunction(ctx, js_el_blur, "blur", 0));
    JS_SetPropertyStr(ctx, obj, "attachShadow", JS_NewCFunction(ctx, js_el_attach_shadow, "attachShadow", 1));
    JS_SetPropertyStr(ctx, obj, "__setStyle", JS_NewCFunction(ctx, js_el_set_style_prop, "__setStyle", 2));
    JS_SetPropertyStr(ctx, obj, "__classOp", JS_NewCFunction(ctx, js_el_class_op, "__classOp", 2));

    JSValue ds = JS_NewObject(ctx);
    for (uint8_t i = 0; i < n->data_attr_count; ++i) {
        JS_SetPropertyStr(ctx, ds, n->data_attrs[i].key, JS_NewString(ctx, n->data_attrs[i].value));
    }
    JS_SetPropertyStr(ctx, obj, "dataset", ds);

#define DEF_GS(name, gfn, sfn) do { \
    JSAtom a = JS_NewAtom(ctx, (name)); \
    JS_DefinePropertyGetSet(ctx, obj, a, (gfn), (sfn), JS_PROP_CONFIGURABLE); \
    JS_FreeAtom(ctx, a); \
} while (0)

    DEF_GS("textContent", JS_NewCFunction(ctx, js_el_get_text, "get", 0), JS_NewCFunction(ctx, js_el_set_text, "set", 1));
    DEF_GS("innerHTML", JS_NewCFunction(ctx, js_el_get_text, "get", 0), JS_NewCFunction(ctx, js_el_set_inner_html, "set", 1));
    DEF_GS("value", JS_NewCFunction(ctx, js_el_get_value, "get", 0), JS_NewCFunction(ctx, js_el_set_value, "set", 1));
    DEF_GS("checked", JS_NewCFunction(ctx, js_el_get_checked, "get", 0), JS_NewCFunction(ctx, js_el_set_checked, "set", 1));
    DEF_GS("shadowRoot", JS_NewCFunction(ctx, js_el_get_shadow_root, "get", 0), JS_UNDEFINED);
    DEF_GS("parentElement", JS_NewCFunction(ctx, js_el_get_parent, "get", 0), JS_UNDEFINED);
    DEF_GS("children", JS_NewCFunction(ctx, js_el_get_children, "get", 0), JS_UNDEFINED);
    DEF_GS("firstElementChild", JS_NewCFunction(ctx, js_el_get_first_child, "get", 0), JS_UNDEFINED);
    DEF_GS("nextElementSibling", JS_NewCFunction(ctx, js_el_get_next_sibling, "get", 0), JS_UNDEFINED);
#undef DEF_GS

    const char *helper_js =
        "(function(el){"
        "  el.style = {"
        "    set display(v){ el.__setStyle('display', String(v)); },"
        "    set color(v){ el.__setStyle('color', String(v)); },"
        "    set backgroundColor(v){ el.__setStyle('background-color', String(v)); },"
        "    set opacity(v){ el.__setStyle('opacity', String(v)); },"
        "    set position(v){ el.__setStyle('position', String(v)); },"
        "    setProperty: function(p,v){ el.__setStyle(String(p), String(v)); }"
        "  };"
        "  el.classList = {"
        "    add: function(c){ el.__classOp('add', String(c)); },"
        "    remove: function(c){ el.__classOp('remove', String(c)); },"
        "    toggle: function(c){ return el.__classOp('toggle', String(c)); },"
        "    contains: function(c){ return el.__classOp('contains', String(c)); }"
        "  };"
        "})";
    JSValue fn = JS_Eval(ctx, helper_js, strlen(helper_js), "<dom-helper>", JS_EVAL_TYPE_GLOBAL);
    if (!JS_IsException(fn)) {
        JSValue r = JS_Call(ctx, fn, JS_UNDEFINED, 1, &obj);
        JS_FreeValue(ctx, r);
        JS_FreeValue(ctx, fn);
    }
    return obj;
}

static JSValue js_doc_get_by_id(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->doc || argc < 1) return JS_NULL;
    const char *id = JS_ToCString(ctx, argv[0]);
    if (!id) return JS_NULL;
    int32_t idx = cf_dom_get_by_id(eng->doc, id);
    JS_FreeCString(ctx, id);
    return make_dom_wrapper(ctx, idx);
}

static JSValue js_doc_query_selector(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->doc || argc < 1) return JS_NULL;
    const char *sel = JS_ToCString(ctx, argv[0]);
    if (!sel) return JS_NULL;
    int32_t idx = cf_dom_query_selector(eng->doc, sel);
    JS_FreeCString(ctx, sel);
    return make_dom_wrapper(ctx, idx);
}

static JSValue js_doc_query_selector_all(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    JSValue arr = JS_NewArray(ctx);
    if (!eng || !eng->doc || argc < 1) return arr;
    const char *sel = JS_ToCString(ctx, argv[0]);
    if (!sel) return arr;
    int32_t hits[64];
    size_t n = cf_dom_query_selector_all(eng->doc, sel, hits, 64);
    JS_FreeCString(ctx, sel);
    for (size_t i = 0; i < n; ++i) JS_SetPropertyUint32(ctx, arr, (uint32_t)i, make_dom_wrapper(ctx, hits[i]));
    return arr;
}

static JSValue js_doc_create_element(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->doc || argc < 1) return JS_NULL;
    const char *tag = JS_ToCString(ctx, argv[0]);
    if (!tag) return JS_NULL;
    int32_t idx = cf_dom_create_element(eng->doc, tag, -1);
    JS_FreeCString(ctx, tag);
    return make_dom_wrapper(ctx, idx);
}

static JSValue js_doc_add_listener(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || argc < 2 || !JS_IsFunction(ctx, argv[1])) return JS_UNDEFINED;
    const char *ev = JS_ToCString(ctx, argv[0]);
    if (ev) { add_listener_slot(eng, -3, ev, argv[1]); JS_FreeCString(ctx, ev); }
    return JS_UNDEFINED;
}

static JSValue js_doc_get_title(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val; (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    return JS_NewString(ctx, (eng && eng->doc) ? eng->doc->title : "");
}

static JSValue js_doc_set_title(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (eng && eng->doc && argc >= 1) {
        const char *s = JS_ToCString(ctx, argv[0]);
        if (s) { snprintf(eng->doc->title, sizeof(eng->doc->title), "%s", s); JS_FreeCString(ctx, s); }
    }
    return JS_UNDEFINED;
}

static JSValue js_doc_get_cookie(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val; (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->shell || !eng->host[0]) return JS_NewString(ctx, "");
    char buf[1024];
    cf_cookies_build_header(&eng->shell->cookies, eng->host, "/", eng->is_https,
                            true, eng->incognito, (int64_t)time(NULL), buf, sizeof(buf));
    return JS_NewString(ctx, buf);
}

static JSValue js_doc_set_cookie(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (eng && eng->shell && eng->host[0] && argc >= 1) {
        const char *s = JS_ToCString(ctx, argv[0]);
        if (s) {
            cf_cookies_set(&eng->shell->cookies, eng->host, "/", eng->is_https,
                           true, eng->incognito, s, (int64_t)time(NULL));
            JS_FreeCString(ctx, s);
        }
    }
    return JS_UNDEFINED;
}

static CfStorage *pick_storage(CfJsEngine *eng, bool is_session)
{
    if (!eng || !eng->shell) return NULL;
    return (is_session || eng->incognito) ? &eng->shell->session_storage : &eng->shell->local_storage;
}

static JSValue js_storage_op(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || argc < 2) return JS_NULL;
    int32_t is_sess = 0;
    JS_ToInt32(ctx, &is_sess, argv[0]);
    const char *op = JS_ToCString(ctx, argv[1]);
    CfStorage *st = pick_storage(eng, is_sess != 0);
    JSValue ret = JS_NULL;
    if (st && op) {
        if (strcmp(op, "get") == 0 && argc >= 3) {
            const char *k = JS_ToCString(ctx, argv[2]);
            const char *v = k ? cf_storage_get(st, eng->origin, k) : NULL;
            ret = v ? JS_NewString(ctx, v) : JS_NULL;
            if (k) JS_FreeCString(ctx, k);
        } else if (strcmp(op, "set") == 0 && argc >= 4) {
            const char *k = JS_ToCString(ctx, argv[2]);
            const char *v = JS_ToCString(ctx, argv[3]);
            if (k && v) cf_storage_set(st, eng->origin, k, v);
            if (k) JS_FreeCString(ctx, k);
            if (v) JS_FreeCString(ctx, v);
            ret = JS_UNDEFINED;
        } else if (strcmp(op, "remove") == 0 && argc >= 3) {
            const char *k = JS_ToCString(ctx, argv[2]);
            if (k) { cf_storage_remove(st, eng->origin, k); JS_FreeCString(ctx, k); }
            ret = JS_UNDEFINED;
        } else if (strcmp(op, "clear") == 0) {
            cf_storage_clear_origin(st, eng->origin);
            ret = JS_UNDEFINED;
        } else if (strcmp(op, "len") == 0) {
            ret = JS_NewInt32(ctx, (int32_t)cf_storage_length(st, eng->origin));
        }
    }
    if (op) JS_FreeCString(ctx, op);
    return ret;
}

/* IndexedDB nativo persistente isolado por origem */
static JSValue js_idb_op(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->shell || argc < 3) return JS_NULL;
    const char *op = JS_ToCString(ctx, argv[0]);
    const char *db = JS_ToCString(ctx, argv[1]);
    const char *store = JS_ToCString(ctx, argv[2]);
    JSValue ret = JS_NULL;

    if (op && db && store) {
        if (strcmp(op, "put") == 0 && argc >= 5) {
            const char *k = JS_ToCString(ctx, argv[3]);
            const char *v = JS_ToCString(ctx, argv[4]);
            bool ok = (k && v && !eng->incognito) ? cf_idb_put(&eng->shell->idb, eng->origin, db, store, k, v) : false;
            ret = JS_NewBool(ctx, ok);
            if (k) JS_FreeCString(ctx, k);
            if (v) JS_FreeCString(ctx, v);
        } else if (strcmp(op, "get") == 0 && argc >= 4) {
            const char *k = JS_ToCString(ctx, argv[3]);
            const char *v = k ? cf_idb_get(&eng->shell->idb, eng->origin, db, store, k) : NULL;
            ret = v ? JS_NewString(ctx, v) : JS_UNDEFINED;
            if (k) JS_FreeCString(ctx, k);
        } else if (strcmp(op, "delete") == 0 && argc >= 4) {
            const char *k = JS_ToCString(ctx, argv[3]);
            ret = JS_NewBool(ctx, k ? cf_idb_delete(&eng->shell->idb, eng->origin, db, store, k) : false);
            if (k) JS_FreeCString(ctx, k);
        } else if (strcmp(op, "clear") == 0) {
            cf_idb_clear_store(&eng->shell->idb, eng->origin, db, store);
            ret = JS_UNDEFINED;
        } else if (strcmp(op, "getAll") == 0) {
            const char *vals[64];
            size_t n = cf_idb_get_all(&eng->shell->idb, eng->origin, db, store, vals, 64);
            ret = JS_NewArray(ctx);
            for (size_t i = 0; i < n; ++i) JS_SetPropertyUint32(ctx, ret, (uint32_t)i, JS_NewString(ctx, vals[i]));
        }
    }
    if (op) JS_FreeCString(ctx, op);
    if (db) JS_FreeCString(ctx, db);
    if (store) JS_FreeCString(ctx, store);
    return ret;
}

/* Requisicao sincrona (usada apenas quando XMLHttpRequest.open(m, u, false)) */
static JSValue js_native_fetch_sync(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    JSValue out = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, out, "ok", JS_FALSE);
    JS_SetPropertyStr(ctx, out, "status", JS_NewInt32(ctx, 0));
    JS_SetPropertyStr(ctx, out, "body", JS_NewString(ctx, ""));
    JS_SetPropertyStr(ctx, out, "contentType", JS_NewString(ctx, ""));
    JS_SetPropertyStr(ctx, out, "error", JS_NewString(ctx, ""));
    if (!eng || !eng->shell || argc < 1) return out;

    const char *raw_url = JS_ToCString(ctx, argv[0]);
    if (!raw_url) return out;
    char resolved[CF_URL_MAX];
    const char *page_url = (eng->doc && eng->doc->base_url[0]) ? eng->doc->base_url : "about:blank";
    cf_dom_resolve_url(page_url, raw_url, resolved, sizeof(resolved));
    JS_FreeCString(ctx, raw_url);

    if (cf_security_is_blocked_mixed_content(&eng->shell->security, page_url, resolved, CF_RES_CONNECT)) {
        JS_SetPropertyStr(ctx, out, "error", JS_NewString(ctx, "Bloqueado por politica de conteudo misto"));
        return out;
    }
    if (!cf_security_csp_allows(&eng->shell->security, page_url, resolved, CF_RES_CONNECT, false)) {
        JS_SetPropertyStr(ctx, out, "error", JS_NewString(ctx, "Bloqueado por Content-Security-Policy"));
        return out;
    }

    char m_buf[16] = "GET", ct_buf[160] = "", hdr_buf[512] = "";
    char *b_copy = NULL;
    if (argc >= 2 && JS_IsObject(argv[1])) {
        JSValue mv = JS_GetPropertyStr(ctx, argv[1], "method");
        if (JS_IsString(mv)) { const char *ms = JS_ToCString(ctx, mv); if (ms) { snprintf(m_buf, sizeof(m_buf), "%s", ms); JS_FreeCString(ctx, ms); } }
        JS_FreeValue(ctx, mv);
        JSValue bv = JS_GetPropertyStr(ctx, argv[1], "body");
        if (JS_IsString(bv)) { const char *bs = JS_ToCString(ctx, bv); if (bs) { b_copy = strdup(bs); JS_FreeCString(ctx, bs); } }
        JS_FreeValue(ctx, bv);
        JSValue ctv = JS_GetPropertyStr(ctx, argv[1], "contentType");
        if (JS_IsString(ctv)) { const char *cs = JS_ToCString(ctx, ctv); if (cs) { snprintf(ct_buf, sizeof(ct_buf), "%s", cs); JS_FreeCString(ctx, cs); } }
        JS_FreeValue(ctx, ctv);
        JSValue hv = JS_GetPropertyStr(ctx, argv[1], "rawHeaders");
        if (JS_IsString(hv)) { const char *hs = JS_ToCString(ctx, hv); if (hs) { snprintf(hdr_buf, sizeof(hdr_buf), "%s", hs); JS_FreeCString(ctx, hs); } }
        JS_FreeValue(ctx, hv);
    }

    CfHttpRequest req;
    memset(&req, 0, sizeof(req));
    req.method = m_buf; req.url = resolved; req.post_body = b_copy;
    req.post_body_len = b_copy ? strlen(b_copy) : 0;
    req.content_type = ct_buf[0] ? ct_buf : NULL;
    req.extra_headers = hdr_buf[0] ? hdr_buf : NULL;
    req.is_subresource = true;

    CfHttpResponse resp;
    if (cf_net_fetch_ex(eng->shell, &req, eng->ca_bundle[0] ? eng->ca_bundle : NULL, &resp)) {
        if (!cf_security_cors_allows(&eng->shell->security, eng->origin, resp.final_url, resp.acao_header)) {
            JS_SetPropertyStr(ctx, out, "error", JS_NewString(ctx, "Bloqueado por politica CORS"));
        } else {
            JS_SetPropertyStr(ctx, out, "ok", JS_NewBool(ctx, resp.http_status >= 200 && resp.http_status < 300));
            JS_SetPropertyStr(ctx, out, "status", JS_NewInt32(ctx, resp.http_status));
            JS_SetPropertyStr(ctx, out, "body", JS_NewString(ctx, resp.body ? resp.body : ""));
            JS_SetPropertyStr(ctx, out, "contentType", JS_NewString(ctx, resp.content_type));
        }
        cf_http_response_free(&resp);
    } else {
        JS_SetPropertyStr(ctx, out, "error", JS_NewString(ctx, resp.error_detail));
    }
    free(b_copy);
    return out;
}

/* Requisicao VERDADEIRAMENTE assincrona em thread de fundo (HW thread 3) para fetch() e XHR */
static JSValue js_native_fetch_async(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->shell || argc < 3 || !JS_IsFunction(ctx, argv[2])) return JS_NewInt32(ctx, -1);

    const char *raw_url = JS_ToCString(ctx, argv[0]);
    if (!raw_url) return JS_NewInt32(ctx, -1);
    char resolved[CF_URL_MAX];
    const char *page_url = (eng->doc && eng->doc->base_url[0]) ? eng->doc->base_url : "about:blank";
    cf_dom_resolve_url(page_url, raw_url, resolved, sizeof(resolved));
    JS_FreeCString(ctx, raw_url);

    if (cf_security_is_blocked_mixed_content(&eng->shell->security, page_url, resolved, CF_RES_CONNECT)) {
        return JS_NewInt32(ctx, -2);
    }
    if (!cf_security_csp_allows(&eng->shell->security, page_url, resolved, CF_RES_CONNECT, false)) {
        return JS_NewInt32(ctx, -3);
    }

    char m_buf[16] = "GET", ct_buf[160] = "", hdr_buf[512] = "";
    char *b_copy = NULL;
    if (JS_IsObject(argv[1])) {
        JSValue mv = JS_GetPropertyStr(ctx, argv[1], "method");
        if (JS_IsString(mv)) { const char *ms = JS_ToCString(ctx, mv); if (ms) { snprintf(m_buf, sizeof(m_buf), "%s", ms); JS_FreeCString(ctx, ms); } }
        JS_FreeValue(ctx, mv);
        JSValue bv = JS_GetPropertyStr(ctx, argv[1], "body");
        if (JS_IsString(bv)) { const char *bs = JS_ToCString(ctx, bv); if (bs) { b_copy = strdup(bs); JS_FreeCString(ctx, bs); } }
        JS_FreeValue(ctx, bv);
        JSValue ctv = JS_GetPropertyStr(ctx, argv[1], "contentType");
        if (JS_IsString(ctv)) { const char *cs = JS_ToCString(ctx, ctv); if (cs) { snprintf(ct_buf, sizeof(ct_buf), "%s", cs); JS_FreeCString(ctx, cs); } }
        JS_FreeValue(ctx, ctv);
        JSValue hv = JS_GetPropertyStr(ctx, argv[1], "rawHeaders");
        if (JS_IsString(hv)) { const char *hs = JS_ToCString(ctx, hv); if (hs) { snprintf(hdr_buf, sizeof(hdr_buf), "%s", hs); JS_FreeCString(ctx, hs); } }
        JS_FreeValue(ctx, hv);
    }

    int32_t jid = cf_async_net_submit(&eng->async_net, m_buf, resolved, b_copy, b_copy ? strlen(b_copy) : 0,
                                      ct_buf, hdr_buf, eng->origin);
    free(b_copy);
    if (jid > 0) {
        for (size_t i = 0; i < CF_JS_MAX_ASYNC_REQ; ++i) {
            if (!eng->async_bindings[i].active) {
                eng->async_bindings[i].active = true;
                eng->async_bindings[i].job_id = jid;
                eng->async_bindings[i].on_done_cb = JS_DupValue(ctx, argv[2]);
                return JS_NewInt32(ctx, jid);
            }
        }
        cf_async_net_abort(&eng->async_net, jid);
    }
    return JS_NewInt32(ctx, -1);
}

static JSValue js_native_fetch_abort(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || argc < 1) return JS_UNDEFINED;
    int32_t id = 0;
    JS_ToInt32(ctx, &id, argv[0]);
    if (id > 0) cf_async_net_abort(&eng->async_net, id);
    return JS_UNDEFINED;
}

static JSValue js_ws_open_native(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || argc < 2) return JS_NewInt32(ctx, -1);
    const char *url = JS_ToCString(ctx, argv[0]);
    if (!url) return JS_NewInt32(ctx, -1);

    const char *page_url = (eng->doc && eng->doc->base_url[0]) ? eng->doc->base_url : "about:blank";
    if (eng->shell && (cf_security_is_blocked_mixed_content(&eng->shell->security, page_url, url, CF_RES_CONNECT) ||
                       !cf_security_csp_allows(&eng->shell->security, page_url, url, CF_RES_CONNECT, false))) {
        JS_FreeCString(ctx, url);
        return JS_NewInt32(ctx, -2);
    }

    char err[128] = { 0 };
    int32_t id = cf_ws_open(&eng->ws_mgr, url, eng->ca_bundle[0] ? eng->ca_bundle : NULL, err, sizeof(err));
    JS_FreeCString(ctx, url);
    if (id > 0) {
        for (size_t i = 0; i < CF_WS_MAX_SOCKETS; ++i) {
            if (!eng->ws_bindings[i].active) {
                eng->ws_bindings[i].active = true;
                eng->ws_bindings[i].ws_id = id;
                eng->ws_bindings[i].js_obj = JS_DupValue(ctx, argv[1]);
                break;
            }
        }
    }
    return JS_NewInt32(ctx, id);
}

static JSValue js_ws_send_native(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || argc < 2) return JS_FALSE;
    int32_t id = 0;
    JS_ToInt32(ctx, &id, argv[0]);
    size_t blen = 0;
    uint8_t *raw = JS_GetArrayBuffer(ctx, &blen, argv[1]);
    if (raw) {
        return JS_NewBool(ctx, cf_ws_send_binary(&eng->ws_mgr, id, raw, blen));
    }
    size_t boff = 0, bsize = 0, bpe = 0;
    JSValue ab = JS_GetTypedArrayBuffer(ctx, argv[1], &boff, &bsize, &bpe);
    if (!JS_IsException(ab)) {
        uint8_t *buf = JS_GetArrayBuffer(ctx, &blen, ab);
        bool ok = (buf && boff + bsize <= blen) ? cf_ws_send_binary(&eng->ws_mgr, id, buf + boff, bsize) : false;
        JS_FreeValue(ctx, ab);
        return JS_NewBool(ctx, ok);
    }
    JS_FreeValue(ctx, JS_GetException(ctx));
    const char *msg = JS_ToCString(ctx, argv[1]);
    if (!msg) return JS_FALSE;
    bool ok = cf_ws_send_text(&eng->ws_mgr, id, msg, strlen(msg));
    JS_FreeCString(ctx, msg);
    return JS_NewBool(ctx, ok);
}

static JSValue js_ws_close_native(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || argc < 1) return JS_UNDEFINED;
    int32_t id = 0;
    JS_ToInt32(ctx, &id, argv[0]);
    cf_ws_close(&eng->ws_mgr, id);
    for (size_t i = 0; i < CF_WS_MAX_SOCKETS; ++i) {
        if (eng->ws_bindings[i].active && eng->ws_bindings[i].ws_id == id) {
            JS_FreeValue(ctx, eng->ws_bindings[i].js_obj);
            eng->ws_bindings[i].active = false;
            break;
        }
    }
    return JS_UNDEFINED;
}

static JSValue js_mo_register(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || !eng->doc || argc < 3 || !JS_IsFunction(ctx, argv[0])) return JS_NewInt32(ctx, -1);
    int32_t target_idx = read_node_idx(ctx, argv[1]);
    if (target_idx < 0) return JS_NewInt32(ctx, -1);

    for (int i = 0; i < CF_JS_MAX_OBSERVERS; ++i) {
        if (!eng->observers[i].active) {
            CfJsObserver *ob = &eng->observers[i];
            memset(ob, 0, sizeof(*ob));
            ob->active = true;
            ob->target_node = target_idx;
            ob->last_seq = eng->doc->mutation_seq;
            ob->callback = JS_DupValue(ctx, argv[0]);
            if (JS_IsObject(argv[2])) {
                JSValue v1 = JS_GetPropertyStr(ctx, argv[2], "childList");
                JSValue v2 = JS_GetPropertyStr(ctx, argv[2], "attributes");
                JSValue v3 = JS_GetPropertyStr(ctx, argv[2], "characterData");
                JSValue v4 = JS_GetPropertyStr(ctx, argv[2], "subtree");
                ob->child_list = JS_ToBool(ctx, v1) != 0;
                ob->attributes = JS_ToBool(ctx, v2) != 0;
                ob->char_data = JS_ToBool(ctx, v3) != 0;
                ob->subtree = JS_ToBool(ctx, v4) != 0;
                JS_FreeValue(ctx, v1); JS_FreeValue(ctx, v2);
                JS_FreeValue(ctx, v3); JS_FreeValue(ctx, v4);
            }
            if (!ob->child_list && !ob->attributes && !ob->char_data) {
                ob->child_list = ob->attributes = ob->char_data = true;
            }
            return JS_NewInt32(ctx, i);
        }
    }
    return JS_NewInt32(ctx, -1);
}

static JSValue js_mo_disconnect(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || argc < 1) return JS_UNDEFINED;
    int32_t id = -1;
    JS_ToInt32(ctx, &id, argv[0]);
    if (id >= 0 && id < CF_JS_MAX_OBSERVERS && eng->observers[id].active) {
        JS_FreeValue(ctx, eng->observers[id].callback);
        eng->observers[id].active = false;
    }
    return JS_UNDEFINED;
}

static JSValue add_timer_internal(JSContext *ctx, int argc, JSValueConst *argv, bool repeating, int32_t default_ms)
{
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || argc < 1 || !JS_IsFunction(ctx, argv[0])) return JS_NewInt32(ctx, 0);
    int32_t delay = default_ms;
    if (argc >= 2) JS_ToInt32(ctx, &delay, argv[1]);
    if (delay < (repeating ? 16 : 0)) delay = repeating ? 16 : 0;
    for (size_t i = 0; i < CF_JS_MAX_TIMERS; ++i) {
        if (!eng->timers[i].active) {
            eng->timers[i].active = true;
            eng->timers[i].repeating = repeating;
            eng->timers[i].id = ++eng->next_timer_id;
            eng->timers[i].interval_ms = (uint32_t)delay;
            eng->timers[i].fire_at_ms = monotonic_ms() + (uint64_t)delay;
            eng->timers[i].callback = JS_DupValue(ctx, argv[0]);
            return JS_NewInt32(ctx, eng->timers[i].id);
        }
    }
    return JS_NewInt32(ctx, 0);
}

static JSValue js_set_timeout(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) { (void)t; return add_timer_internal(ctx, argc, argv, false, 0); }
static JSValue js_set_interval(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) { (void)t; return add_timer_internal(ctx, argc, argv, true, 100); }
static JSValue js_raf(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) { (void)t; return add_timer_internal(ctx, argc, argv, false, 16); }

static JSValue js_clear_timer(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || argc < 1) return JS_UNDEFINED;
    int32_t id = 0;
    JS_ToInt32(ctx, &id, argv[0]);
    for (size_t i = 0; i < CF_JS_MAX_TIMERS; ++i) {
        if (eng->timers[i].active && eng->timers[i].id == id) {
            JS_FreeValue(ctx, eng->timers[i].callback);
            eng->timers[i].active = false;
            break;
        }
    }
    return JS_UNDEFINED;
}

static JSValue js_perf_now(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv)
{
    (void)t; (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    return JS_NewFloat64(ctx, (double)(eng ? (monotonic_ms() - eng->boot_ms) : 0));
}

static JSValue js_match_media(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    const char *q = (argc >= 1) ? JS_ToCString(ctx, argv[0]) : NULL;
    bool matches = false;
    if (eng && eng->doc && q) {
        CfMediaQuery mq;
        memset(&mq, 0, sizeof(mq));
        if (strstr(q, "min-width")) { const char *c = strchr(strstr(q, "min-width"), ':'); if (c) mq.min_width = atoi(c + 1); }
        if (strstr(q, "max-width")) { const char *c = strchr(strstr(q, "max-width"), ':'); if (c) mq.max_width = atoi(c + 1); }
        if (strstr(q, "prefers-color-scheme")) {
            if (strstr(q, "dark")) mq.color_scheme = 1;
            else if (strstr(q, "light")) mq.color_scheme = 2;
        }
        matches = cf_dom_media_matches(&mq, eng->doc->last_viewport_w, eng->doc->dark_mode);
    }
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "matches", JS_NewBool(ctx, matches));
    JS_SetPropertyStr(ctx, o, "media", JS_NewString(ctx, q ? q : ""));
    if (q) JS_FreeCString(ctx, q);
    return o;
}

static JSValue js_win_add_event_listener(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || argc < 2 || !JS_IsFunction(ctx, argv[1])) return JS_UNDEFINED;
    const char *ev = JS_ToCString(ctx, argv[0]);
    if (ev) { add_listener_slot(eng, -2, ev, argv[1]); JS_FreeCString(ctx, ev); }
    return JS_UNDEFINED;
}

static JSValue js_ev_prevent_default(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv)
{
    (void)t; (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (eng) eng->last_prevent_default = true;
    return JS_UNDEFINED;
}

static JSValue js_ev_stop_propagation(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv)
{
    (void)t; (void)argc; (void)argv;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (eng) eng->last_stop_propagation = true;
    return JS_UNDEFINED;
}

static JSValue js_wasm_load_native(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || argc < 1) return JS_NewInt32(ctx, -1);
    size_t boff = 0, bsize = 0, bpe = 0, blen = 0;
    uint8_t *ptr = NULL;
    JSValue ab = JS_GetTypedArrayBuffer(ctx, argv[0], &boff, &bsize, &bpe);
    if (!JS_IsException(ab)) {
        uint8_t *raw = JS_GetArrayBuffer(ctx, &blen, ab);
        if (raw && boff + bsize <= blen) ptr = raw + boff;
    } else {
        JS_FreeValue(ctx, JS_GetException(ctx));
        ab = JS_UNDEFINED;
        ptr = JS_GetArrayBuffer(ctx, &bsize, argv[0]);
    }
    int slot = -1;
    if (ptr && bsize >= 8) {
        for (int i = 0; i < 4; ++i) {
            if (!eng->wasm_slots[i]) {
                char err[128] = { 0 };
                eng->wasm_slots[i] = cf_wasm_instantiate(ptr, bsize, err, sizeof(err));
                if (eng->wasm_slots[i]) slot = i;
                break;
            }
        }
    }
    if (!JS_IsUndefined(ab)) JS_FreeValue(ctx, ab);
    return JS_NewInt32(ctx, slot);
}

static JSValue js_wasm_call_native(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    CfJsEngine *eng = (CfJsEngine *)JS_GetContextOpaque(ctx);
    if (!eng || argc < 5) return JS_NewInt32(ctx, 0);
    int32_t id = -1, a0 = 0, a1 = 0, nargs = 0;
    JS_ToInt32(ctx, &id, argv[0]);
    const char *fname = JS_ToCString(ctx, argv[1]);
    JS_ToInt32(ctx, &a0, argv[2]);
    JS_ToInt32(ctx, &a1, argv[3]);
    JS_ToInt32(ctx, &nargs, argv[4]);
    int32_t ret = 0;
    if (fname && id >= 0 && id < 4 && eng->wasm_slots[id]) {
        int32_t args[2] = { a0, a1 };
        char err[128] = { 0 };
        cf_wasm_call_i32(eng->wasm_slots[id], fname, args, nargs > 2 ? 2 : (nargs < 0 ? 0 : nargs), &ret, err, sizeof(err));
    }
    if (fname) JS_FreeCString(ctx, fname);
    return JS_NewInt32(ctx, ret);
}

static JSValue js_console_noop(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv)
{
    (void)ctx; (void)t; (void)argc; (void)argv;
    return JS_UNDEFINED;
}

static void extract_exception_msg(JSContext *ctx, char *err_buf, size_t err_cap)
{
    JSValue ex = JS_GetException(ctx);
    const char *s = JS_ToCString(ctx, ex);
    if (err_buf && err_cap > 0) snprintf(err_buf, err_cap, "%s", s ? s : "erro de execucao JavaScript");
    if (s) JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, ex);
}

static bool is_descendant_or_self(const CfDomDocument *doc, int32_t node_idx, int32_t root_idx)
{
    int32_t cur = node_idx;
    while (cur >= 0 && (size_t)cur < doc->node_count) {
        if (cur == root_idx) return true;
        cur = doc->nodes[cur].parent;
    }
    return false;
}

static int flush_mutation_observers(CfJsEngine *eng, char *err_buf, size_t err_cap)
{
    if (!eng || !eng->doc) return 0;
    int fired = 0;
    for (int i = 0; i < CF_JS_MAX_OBSERVERS; ++i) {
        CfJsObserver *ob = &eng->observers[i];
        if (!ob->active || ob->last_seq >= eng->doc->mutation_seq) continue;

        JSValue records = JS_NewArray(eng->ctx);
        uint32_t rcount = 0;
        for (size_t m = 0; m < eng->doc->mutation_count; ++m) {
            const CfDomMutation *mut = &eng->doc->mutations[m];
            if (mut->seq <= ob->last_seq) continue;
            bool kind_ok = (mut->kind == CF_MUT_CHILD_LIST && ob->child_list) ||
                           (mut->kind == CF_MUT_ATTRIBUTES && ob->attributes) ||
                           (mut->kind == CF_MUT_CHAR_DATA && ob->char_data);
            if (!kind_ok) continue;
            bool node_ok = (mut->target_node == ob->target_node) ||
                           (ob->subtree && is_descendant_or_self(eng->doc, mut->target_node, ob->target_node));
            if (!node_ok) continue;

            JSValue rec = JS_NewObject(eng->ctx);
            const char *tname = (mut->kind == CF_MUT_CHILD_LIST) ? "childList"
                              : (mut->kind == CF_MUT_ATTRIBUTES ? "attributes" : "characterData");
            JS_SetPropertyStr(eng->ctx, rec, "type", JS_NewString(eng->ctx, tname));
            JS_SetPropertyStr(eng->ctx, rec, "target", make_dom_wrapper(eng->ctx, mut->target_node));
            if (mut->attr_name[0]) JS_SetPropertyStr(eng->ctx, rec, "attributeName", JS_NewString(eng->ctx, mut->attr_name));
            JS_SetPropertyUint32(eng->ctx, records, rcount++, rec);
        }
        ob->last_seq = eng->doc->mutation_seq;

        if (rcount > 0) {
            eng->exec_deadline_ms = monotonic_ms() + CF_JS_TIMEOUT_MS;
            JSValue res = JS_Call(eng->ctx, ob->callback, JS_UNDEFINED, 1, &records);
            eng->exec_deadline_ms = 0;
            if (JS_IsException(res)) extract_exception_msg(eng->ctx, err_buf, err_cap);
            JS_FreeValue(eng->ctx, res);
            fired++;
        }
        JS_FreeValue(eng->ctx, records);
    }
    return fired;
}

CfJsEngine *cf_js_create(CfDomDocument *doc, CfBrowserShell *shell, const char *ca_bundle_path)
{
    CfJsEngine *eng = (CfJsEngine *)calloc(1, sizeof(*eng));
    if (!eng) return NULL;
    eng->doc = doc;
    eng->shell = shell;
    eng->boot_ms = monotonic_ms();
    cf_ws_manager_init(&eng->ws_mgr);
    if (ca_bundle_path) snprintf(eng->ca_bundle, sizeof(eng->ca_bundle), "%s", ca_bundle_path);
    cf_async_net_init(&eng->async_net, shell, eng->ca_bundle);

    const char *url = (doc && doc->base_url[0]) ? doc->base_url : "about:blank";
    if (!cf_shell_extract_origin(url, eng->origin, sizeof(eng->origin))) snprintf(eng->origin, sizeof(eng->origin), "about:blank");
    if (!cf_shell_extract_host(url, eng->host, sizeof(eng->host))) snprintf(eng->host, sizeof(eng->host), "local");
    eng->is_https = (strncmp(url, "https://", 8) == 0);
    const CfTab *tab = shell ? cf_tabs_active(&shell->tabs) : NULL;
    eng->incognito = tab ? tab->incognito : false;

    eng->rt = JS_NewRuntime();
    if (!eng->rt) { cf_async_net_destroy(&eng->async_net); free(eng); return NULL; }
    JS_SetMemoryLimit(eng->rt, CF_JS_MEMORY_LIMIT);
    JS_SetMaxStackSize(eng->rt, 256u * 1024u);
    JS_SetInterruptHandler(eng->rt, js_interrupt_handler, eng);

    eng->ctx = JS_NewContext(eng->rt);
    if (!eng->ctx) { JS_FreeRuntime(eng->rt); cf_async_net_destroy(&eng->async_net); free(eng); return NULL; }
    JS_SetContextOpaque(eng->ctx, eng);

    JSValue global = JS_GetGlobalObject(eng->ctx);
    JS_SetPropertyStr(eng->ctx, global, "window", JS_DupValue(eng->ctx, global));
    JS_SetPropertyStr(eng->ctx, global, "innerWidth", JS_NewInt32(eng->ctx, doc ? doc->last_viewport_w : 1200));
    JS_SetPropertyStr(eng->ctx, global, "innerHeight", JS_NewInt32(eng->ctx, 610));
    JS_SetPropertyStr(eng->ctx, global, "addEventListener", JS_NewCFunction(eng->ctx, js_win_add_event_listener, "addEventListener", 2));
    JS_SetPropertyStr(eng->ctx, global, "setTimeout", JS_NewCFunction(eng->ctx, js_set_timeout, "setTimeout", 2));
    JS_SetPropertyStr(eng->ctx, global, "clearTimeout", JS_NewCFunction(eng->ctx, js_clear_timer, "clearTimeout", 1));
    JS_SetPropertyStr(eng->ctx, global, "setInterval", JS_NewCFunction(eng->ctx, js_set_interval, "setInterval", 2));
    JS_SetPropertyStr(eng->ctx, global, "clearInterval", JS_NewCFunction(eng->ctx, js_clear_timer, "clearInterval", 1));
    JS_SetPropertyStr(eng->ctx, global, "requestAnimationFrame", JS_NewCFunction(eng->ctx, js_raf, "requestAnimationFrame", 1));
    JS_SetPropertyStr(eng->ctx, global, "cancelAnimationFrame", JS_NewCFunction(eng->ctx, js_clear_timer, "cancelAnimationFrame", 1));
    JS_SetPropertyStr(eng->ctx, global, "matchMedia", JS_NewCFunction(eng->ctx, js_match_media, "matchMedia", 1));
    JS_SetPropertyStr(eng->ctx, global, "__cfStorageOp", JS_NewCFunction(eng->ctx, js_storage_op, "__cfStorageOp", 4));
    JS_SetPropertyStr(eng->ctx, global, "__cfIdbOp", JS_NewCFunction(eng->ctx, js_idb_op, "__cfIdbOp", 5));
    JS_SetPropertyStr(eng->ctx, global, "__cfFetchSync", JS_NewCFunction(eng->ctx, js_native_fetch_sync, "__cfFetchSync", 2));
    JS_SetPropertyStr(eng->ctx, global, "__cfFetchAsync", JS_NewCFunction(eng->ctx, js_native_fetch_async, "__cfFetchAsync", 3));
    JS_SetPropertyStr(eng->ctx, global, "__cfFetchAbort", JS_NewCFunction(eng->ctx, js_native_fetch_abort, "__cfFetchAbort", 1));
    JS_SetPropertyStr(eng->ctx, global, "__cfWsOpen", JS_NewCFunction(eng->ctx, js_ws_open_native, "__cfWsOpen", 2));
    JS_SetPropertyStr(eng->ctx, global, "__cfWsSend", JS_NewCFunction(eng->ctx, js_ws_send_native, "__cfWsSend", 2));
    JS_SetPropertyStr(eng->ctx, global, "__cfWsClose", JS_NewCFunction(eng->ctx, js_ws_close_native, "__cfWsClose", 1));
    JS_SetPropertyStr(eng->ctx, global, "__cfMoReg", JS_NewCFunction(eng->ctx, js_mo_register, "__cfMoReg", 3));
    JS_SetPropertyStr(eng->ctx, global, "__cfMoDisc", JS_NewCFunction(eng->ctx, js_mo_disconnect, "__cfMoDisc", 1));
    JS_SetPropertyStr(eng->ctx, global, "__cfWasmLoad", JS_NewCFunction(eng->ctx, js_wasm_load_native, "__cfWasmLoad", 1));
    JS_SetPropertyStr(eng->ctx, global, "__cfWasmCall", JS_NewCFunction(eng->ctx, js_wasm_call_native, "__cfWasmCall", 5));

    JSValue perf = JS_NewObject(eng->ctx);
    JS_SetPropertyStr(eng->ctx, perf, "now", JS_NewCFunction(eng->ctx, js_perf_now, "now", 0));
    JS_SetPropertyStr(eng->ctx, global, "performance", perf);

    JSValue console = JS_NewObject(eng->ctx);
    JS_SetPropertyStr(eng->ctx, console, "log", JS_NewCFunction(eng->ctx, js_console_noop, "log", 1));
    JS_SetPropertyStr(eng->ctx, console, "warn", JS_NewCFunction(eng->ctx, js_console_noop, "warn", 1));
    JS_SetPropertyStr(eng->ctx, console, "error", JS_NewCFunction(eng->ctx, js_console_noop, "error", 1));
    JS_SetPropertyStr(eng->ctx, global, "console", console);

    JSValue loc = JS_NewObject(eng->ctx);
    JS_SetPropertyStr(eng->ctx, loc, "href", JS_NewString(eng->ctx, url));
    JS_SetPropertyStr(eng->ctx, loc, "hostname", JS_NewString(eng->ctx, eng->host));
    JS_SetPropertyStr(eng->ctx, loc, "origin", JS_NewString(eng->ctx, eng->origin));
    JS_SetPropertyStr(eng->ctx, global, "location", loc);

    JSValue nav = JS_NewObject(eng->ctx);
    JS_SetPropertyStr(eng->ctx, nav, "language", JS_NewString(eng->ctx, "pt-BR"));
    JS_SetPropertyStr(eng->ctx, nav, "userAgent", JS_NewString(eng->ctx, "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) CodeFableNavegador360/1.0"));
    JS_SetPropertyStr(eng->ctx, nav, "onLine", JS_NewBool(eng->ctx, true));
    JS_SetPropertyStr(eng->ctx, nav, "cookieEnabled", JS_NewBool(eng->ctx, true));
    JS_SetPropertyStr(eng->ctx, global, "navigator", nav);

    JSValue document = JS_NewObject(eng->ctx);
    JS_SetPropertyStr(eng->ctx, document, "readyState", JS_NewString(eng->ctx, "interactive"));
    JS_SetPropertyStr(eng->ctx, document, "getElementById", JS_NewCFunction(eng->ctx, js_doc_get_by_id, "getElementById", 1));
    JS_SetPropertyStr(eng->ctx, document, "querySelector", JS_NewCFunction(eng->ctx, js_doc_query_selector, "querySelector", 1));
    JS_SetPropertyStr(eng->ctx, document, "querySelectorAll", JS_NewCFunction(eng->ctx, js_doc_query_selector_all, "querySelectorAll", 1));
    JS_SetPropertyStr(eng->ctx, document, "getElementsByTagName", JS_NewCFunction(eng->ctx, js_doc_query_selector_all, "getElementsByTagName", 1));
    JS_SetPropertyStr(eng->ctx, document, "createElement", JS_NewCFunction(eng->ctx, js_doc_create_element, "createElement", 1));
    JS_SetPropertyStr(eng->ctx, document, "addEventListener", JS_NewCFunction(eng->ctx, js_doc_add_listener, "addEventListener", 2));

    JSAtom a_title = JS_NewAtom(eng->ctx, "title");
    JS_DefinePropertyGetSet(eng->ctx, document, a_title, JS_NewCFunction(eng->ctx, js_doc_get_title, "get", 0),
                            JS_NewCFunction(eng->ctx, js_doc_set_title, "set", 1), JS_PROP_CONFIGURABLE);
    JS_FreeAtom(eng->ctx, a_title);

    JSAtom a_cookie = JS_NewAtom(eng->ctx, "cookie");
    JS_DefinePropertyGetSet(eng->ctx, document, a_cookie, JS_NewCFunction(eng->ctx, js_doc_get_cookie, "get", 0),
                            JS_NewCFunction(eng->ctx, js_doc_set_cookie, "set", 1), JS_PROP_CONFIGURABLE);
    JS_FreeAtom(eng->ctx, a_cookie);

    if (doc && doc->head_node >= 0) JS_SetPropertyStr(eng->ctx, document, "head", make_dom_wrapper(eng->ctx, doc->head_node));
    if (doc && doc->body_node >= 0) JS_SetPropertyStr(eng->ctx, document, "body", make_dom_wrapper(eng->ctx, doc->body_node));
    if (doc && doc->node_count > 0) JS_SetPropertyStr(eng->ctx, document, "documentElement", make_dom_wrapper(eng->ctx, 0));
    JS_SetPropertyStr(eng->ctx, global, "document", document);
    JS_FreeValue(eng->ctx, global);

    /* Web APIs v0.4: Fetch & XHR verdadeiramente assincronos, FormData (multipart),
     * AbortController, WebSocket, MutationObserver, IndexedDB, CustomEvent, URLSearchParams */
    const char *boot_js =
        "function __mkStorage(s){ return {"
        "  getItem: function(k){ return __cfStorageOp(s, 'get', String(k)); },"
        "  setItem: function(k,v){ __cfStorageOp(s, 'set', String(k), String(v)); },"
        "  removeItem: function(k){ __cfStorageOp(s, 'remove', String(k)); },"
        "  clear: function(){ __cfStorageOp(s, 'clear'); },"
        "  get length(){ return __cfStorageOp(s, 'len'); }"
        "}; }"
        "globalThis.localStorage = __mkStorage(0);"
        "globalThis.sessionStorage = __mkStorage(1);"
        "globalThis.CustomEvent = function(type, init){ this.type = String(type); this.detail = init ? init.detail : null; };"
        "globalThis.Event = function(type){ this.type = String(type); };"
        "globalThis.FormData = function(){ this._entries = []; };"
        "FormData.prototype.append = function(k, v, fn){ this._entries.push([String(k), String(v), fn ? String(fn) : null]); };"
        "FormData.prototype._toMultipart = function(b){"
        "  var s = '';"
        "  for (var i=0;i<this._entries.length;i++){"
        "    var e = this._entries[i];"
        "    s += '--' + b + '\\r\\nContent-Disposition: form-data; name=\"' + e[0] + '\"';"
        "    if (e[2]) s += '; filename=\"' + e[2] + '\"';"
        "    s += '\\r\\n\\r\\n' + e[1] + '\\r\\n';"
        "  }"
        "  return s + '--' + b + '--\\r\\n';"
        "};"
        "globalThis.AbortController = function(){ this.signal = { aborted: false, _cbs: [] }; };"
        "AbortController.prototype.abort = function(){"
        "  this.signal.aborted = true;"
        "  for (var i=0;i<this.signal._cbs.length;i++) this.signal._cbs[i]();"
        "};"
        "globalThis.fetch = function(url, opts){"
        "  var o = opts || {};"
        "  var rawH = '', ct = '', bodyStr = '';"
        "  if (o.body instanceof FormData) {"
        "    var b = '----CodeFable360Boundary';"
        "    bodyStr = o.body._toMultipart(b);"
        "    ct = 'multipart/form-data; boundary=' + b;"
        "  } else if (o.body !== undefined && o.body !== null) { bodyStr = String(o.body); }"
        "  if (o.headers && typeof o.headers === 'object') {"
        "    for (var k in o.headers) {"
        "      if (k.toLowerCase() === 'content-type') ct = String(o.headers[k]);"
        "      else rawH += k + ': ' + o.headers[k] + '\\n';"
        "    }"
        "  }"
        "  return new Promise(function(resolve, reject){"
        "    if (o.signal && o.signal.aborted) { reject(new Error('AbortError')); return; }"
        "    var jid = __cfFetchAsync(String(url), { method: o.method || 'GET', body: bodyStr, contentType: ct, rawHeaders: rawH }, function(r){"
        "      if (r.error && !r.status) { reject(new Error(r.error)); return; }"
        "      resolve({"
        "        ok: !!r.ok, status: r.status,"
        "        headers: { get: function(n){ return String(n).toLowerCase() === 'content-type' ? r.contentType : null; } },"
        "        text: function(){ return Promise.resolve(String(r.body)); },"
        "        json: function(){ return Promise.resolve(JSON.parse(String(r.body))); }"
        "      });"
        "    });"
        "    if (jid < 0) reject(new Error(jid === -2 ? 'Conteudo misto bloqueado' : (jid === -3 ? 'Bloqueado por CSP' : 'Fila HTTP ocupada')));"
        "    else if (o.signal && o.signal._cbs) o.signal._cbs.push(function(){ __cfFetchAbort(jid); });"
        "  });"
        "};"
        "globalThis.XMLHttpRequest = function(){"
        "  this.readyState = 0; this.status = 0; this.responseText = ''; this._hdrs = {}; this._ls = {};"
        "  this._method = 'GET'; this._url = ''; this._async = true; this._ct = ''; this._jid = 0;"
        "};"
        "XMLHttpRequest.prototype.open = function(m, u, asyncFlag){"
        "  this._method = String(m || 'GET'); this._url = String(u || '');"
        "  this._async = (asyncFlag === undefined) ? true : !!asyncFlag; this.readyState = 1;"
        "};"
        "XMLHttpRequest.prototype.setRequestHeader = function(k, v){ this._hdrs[String(k)] = String(v); };"
        "XMLHttpRequest.prototype.getResponseHeader = function(k){ return String(k).toLowerCase() === 'content-type' ? this._ct : null; };"
        "XMLHttpRequest.prototype.addEventListener = function(ev, fn){ (this._ls[ev] = this._ls[ev] || []).push(fn); };"
        "XMLHttpRequest.prototype.abort = function(){ if (this._jid > 0) __cfFetchAbort(this._jid); };"
        "XMLHttpRequest.prototype._finish = function(r){"
        "  this.readyState = 4; this.status = r.status; this.responseText = String(r.body || ''); this._ct = String(r.contentType || '');"
        "  if (this.onreadystatechange) this.onreadystatechange();"
        "  var evName = (r.error && !r.status) ? 'error' : 'load';"
        "  if (evName === 'load' && this.onload) this.onload({ target: this });"
        "  if (evName === 'error' && this.onerror) this.onerror({ target: this, message: r.error });"
        "  var arr = this._ls[evName] || []; for (var i=0;i<arr.length;i++) arr[i]({ target: this });"
        "};"
        "XMLHttpRequest.prototype.send = function(body){"
        "  var rawH = '', ct = '', bodyStr = '';"
        "  if (body instanceof FormData) { var b = '----CodeFable360Boundary'; bodyStr = body._toMultipart(b); ct = 'multipart/form-data; boundary=' + b; }"
        "  else if (body !== undefined && body !== null) { bodyStr = String(body); }"
        "  for (var k in this._hdrs) { if (k.toLowerCase() === 'content-type') ct = this._hdrs[k]; else rawH += k + ': ' + this._hdrs[k] + '\\n'; }"
        "  var opts = { method: this._method, body: bodyStr, contentType: ct, rawHeaders: rawH };"
        "  if (!this._async) { this._finish(__cfFetchSync(this._url, opts)); return; }"
        "  var self = this;"
        "  this._jid = __cfFetchAsync(this._url, opts, function(r){ self._finish(r); });"
        "  if (this._jid < 0) setTimeout(function(){ self._finish({ status: 0, body: '', error: 'Requisicao bloqueada' }); }, 0);"
        "};"
        "globalThis.WebSocket = function(url){"
        "  this.url = String(url); this.readyState = 0; this._ls = {};"
        "  this._id = __cfWsOpen(this.url, this);"
        "  var self = this;"
        "  if (this._id > 0) { this.readyState = 1; setTimeout(function(){ self._emit('open', {}); }, 0); }"
        "  else { this.readyState = 3; setTimeout(function(){ self._emit('error', { message: 'WebSocket recusado' }); self._emit('close', { code: 1006 }); }, 0); }"
        "};"
        "WebSocket.CONNECTING = 0; WebSocket.OPEN = 1; WebSocket.CLOSING = 2; WebSocket.CLOSED = 3;"
        "WebSocket.prototype._emit = function(t, ev){"
        "  var h = this['on' + t]; if (typeof h === 'function') h(ev);"
        "  var a = this._ls[t] || []; for (var i=0;i<a.length;i++) a[i](ev);"
        "};"
        "WebSocket.prototype.addEventListener = function(t, fn){ (this._ls[t] = this._ls[t] || []).push(fn); };"
        "WebSocket.prototype.send = function(data){ if (this.readyState === 1 && this._id > 0) return __cfWsSend(this._id, (data instanceof ArrayBuffer || ArrayBuffer.isView(data)) ? data : String(data)); return false; };"
        "WebSocket.prototype.close = function(){ if (this._id > 0) __cfWsClose(this._id); this.readyState = 3; this._emit('close', { code: 1000 }); };"
        "globalThis.MutationObserver = function(cb){ this._cb = cb; this._ids = []; };"
        "MutationObserver.prototype.observe = function(target, opts){"
        "  var id = __cfMoReg(this._cb, target, opts || { childList: true, attributes: true, characterData: true, subtree: true });"
        "  if (id >= 0) this._ids.push(id);"
        "};"
        "MutationObserver.prototype.disconnect = function(){ for (var i=0;i<this._ids.length;i++) __cfMoDisc(this._ids[i]); this._ids = []; };"
        "globalThis.indexedDB = {"
        "  open: function(name, version){"
        "    var req = { result: null, onupgradeneeded: null, onsuccess: null, onerror: null };"
        "    var dbName = String(name || 'default');"
        "    var db = {"
        "      name: dbName, version: version || 1,"
        "      createObjectStore: function(st){ return { name: String(st) }; },"
        "      transaction: function(stores, mode){"
        "        var sname = Array.isArray(stores) ? String(stores[0]) : String(stores);"
        "        return {"
        "          mode: mode || 'readonly',"
        "          objectStore: function(n){"
        "            var st = String(n || sname);"
        "            function mkReq(res){ var r={ result: res, onsuccess: null }; setTimeout(function(){ if (r.onsuccess) r.onsuccess({ target: r }); }, 0); return r; }"
        "            return {"
        "              put: function(val, key){ var k = key !== undefined ? String(key) : String((val && val.id) || Date.now()); __cfIdbOp('put', dbName, st, k, JSON.stringify(val)); return mkReq(k); },"
        "              get: function(key){ var raw = __cfIdbOp('get', dbName, st, String(key)); return mkReq(raw !== undefined ? JSON.parse(raw) : undefined); },"
        "              delete: function(key){ return mkReq(__cfIdbOp('delete', dbName, st, String(key))); },"
        "              clear: function(){ __cfIdbOp('clear', dbName, st); return mkReq(undefined); },"
        "              getAll: function(){ var a = __cfIdbOp('getAll', dbName, st) || []; return mkReq(a.map(function(x){ return JSON.parse(x); })); }"
        "            };"
        "          }"
        "        };"
        "      }"
        "    };"
        "    req.result = db;"
        "    setTimeout(function(){"
        "      if (req.onupgradeneeded) req.onupgradeneeded({ target: req });"
        "      if (req.onsuccess) req.onsuccess({ target: req });"
        "    }, 0);"
        "    return req;"
        "  }"
        "};"
        "globalThis.URLSearchParams = function(s){"
        "  this._m = {}; var raw = String(s || '').replace(/^\\?/, '');"
        "  if (raw) { var parts = raw.split('&'); for (var i=0;i<parts.length;i++){ var kv = parts[i].split('='); this._m[decodeURIComponent(kv[0])] = decodeURIComponent(kv[1] || ''); } }"
        "};"
        "URLSearchParams.prototype.get = function(k){ return (k in this._m) ? this._m[k] : null; };"
        "URLSearchParams.prototype.set = function(k, v){ this._m[String(k)] = String(v); };"
        "URLSearchParams.prototype.toString = function(){ var a=[]; for (var k in this._m) a.push(encodeURIComponent(k)+'='+encodeURIComponent(this._m[k])); return a.join('&'); };"
        "globalThis.URL = function(u, base){"
        "  var s = String(u || ''); if (base && s.indexOf('://') < 0) s = String(base).replace(/\\/[^\\/]*$/, '/') + s.replace(/^\\//, '');"
        "  var m = s.match(/^([a-z]+:)\\/\\/([^\\/?#]+)([^?#]*)(\\?[^#]*)?(#.*)?$/i);"
        "  this.href = s; this.protocol = m ? m[1] : 'https:'; this.host = m ? m[2] : ''; this.hostname = this.host.split(':')[0];"
        "  this.pathname = m ? (m[3] || '/') : '/'; this.search = m ? (m[4] || '') : ''; this.hash = m ? (m[5] || '') : '';"
        "  this.origin = m ? (this.protocol + '//' + this.host) : ''; this.searchParams = new URLSearchParams(this.search);"
        "};"
        "URL.prototype.toString = function(){ return this.href; };"
        "(function(){ var u = new URL(location.href); location.protocol = u.protocol; location.host = u.host; location.pathname = u.pathname; location.search = u.search; location.hash = u.hash; location.assign = function(){}; location.replace = function(){}; location.reload = function(){}; })();"
        "globalThis.history = { length: 1, state: null, pushState: function(st, t, u){ this.state = st; if (u) location.pathname = String(u); }, replaceState: function(st, t, u){ this.state = st; if (u) location.pathname = String(u); }, back: function(){}, forward: function(){} };"
        "globalThis.Headers = function(init){ this._h = {}; if (init && typeof init === 'object') { for (var k in init) this._h[k.toLowerCase()] = String(init[k]); } };"
        "Headers.prototype.get = function(k){ return this._h[String(k).toLowerCase()] || null; };"
        "Headers.prototype.set = function(k, v){ this._h[String(k).toLowerCase()] = String(v); };"
        "Headers.prototype.has = function(k){ return String(k).toLowerCase() in this._h; };"
        "globalThis.btoa = function(str){ var c='ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=', o='', i=0, s=String(str);"
        "  while(i<s.length){ var a=s.charCodeAt(i++), b=i<s.length?s.charCodeAt(i++):NaN, d=i<s.length?s.charCodeAt(i++):NaN;"
        "    o+=c.charAt(a>>2)+c.charAt(((a&3)<<4)|(b>>4))+(isNaN(b)?'=':c.charAt(((b&15)<<2)|(d>>6)))+(isNaN(d)?'=':c.charAt(d&63)); } return o; };"
        "globalThis.atob = function(str){ var c='ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=', s=String(str).replace(/[^A-Za-z0-9+/=]/g,''), o='', i=0;"
        "  while(i<s.length){ var e1=c.indexOf(s.charAt(i++)), e2=c.indexOf(s.charAt(i++)), e3=c.indexOf(s.charAt(i++)), e4=c.indexOf(s.charAt(i++));"
        "    o+=String.fromCharCode((e1<<2)|(e2>>4)); if(e3!==64&&e3>=0) o+=String.fromCharCode(((e2&15)<<4)|(e3>>2)); if(e4!==64&&e4>=0) o+=String.fromCharCode(((e3&3)<<6)|e4); } return o; };"
        "globalThis.TextEncoder = function(){}; TextEncoder.prototype.encode = function(s){ var a=unescape(encodeURIComponent(String(s||''))), u=new Uint8Array(a.length); for(var i=0;i<a.length;i++) u[i]=a.charCodeAt(i); return u; };"
        "globalThis.TextDecoder = function(){}; TextDecoder.prototype.decode = function(u){ var a=''; var v = u instanceof Uint8Array ? u : new Uint8Array(u || []); for(var i=0;i<v.length;i++) a+=String.fromCharCode(v[i]); try{ return decodeURIComponent(escape(a)); }catch(e){ return a; } };"
        "globalThis.scrollTo = function(){}; globalThis.scrollBy = function(){};"
        "globalThis.IntersectionObserver = function(cb){ this._cb = cb; };"
        "IntersectionObserver.prototype.observe = function(el){"
        "  var self = this; setTimeout(function(){"
        "    if (self._cb && el) {"
        "      var r = el.getBoundingClientRect ? el.getBoundingClientRect() : { top: 0, bottom: 100, left: 0, right: 100, width: 100, height: 100 };"
        "      self._cb([{ target: el, isIntersecting: (r.bottom >= 0 && r.top <= 720), intersectionRatio: 1.0, boundingClientRect: r }]);"
        "    }"
        "  }, 0);"
        "};"
        "IntersectionObserver.prototype.unobserve = function(){};"
        "IntersectionObserver.prototype.disconnect = function(){};"
        "globalThis.WebAssembly = {"
        "  validate: function(bytes){ var u = (bytes instanceof Uint8Array) ? bytes : new Uint8Array(bytes || 0); return u.length >= 8 && u[0]===0 && u[1]===97 && u[2]===115 && u[3]===109; },"
        "  instantiate: function(bytes){"
        "    var u = (bytes instanceof Uint8Array) ? bytes : new Uint8Array(bytes || 0);"
        "    var id = __cfWasmLoad(u);"
        "    if (id < 0) return Promise.reject(new Error('Falha ao carregar modulo WebAssembly'));"
        "    var exp = new Proxy({}, { get: function(t, name){ return function(){ return __cfWasmCall(id, String(name), arguments.length>0?arguments[0]|0:0, arguments.length>1?arguments[1]|0:0, arguments.length); }; } });"
        "    return Promise.resolve({ instance: { exports: exp }, module: { _id: id } });"
        "  }"
        "};";
    JSValue br = JS_Eval(eng->ctx, boot_js, strlen(boot_js), "<cf-web-apis>", JS_EVAL_TYPE_GLOBAL);
    JS_FreeValue(eng->ctx, br);
    return eng;
}

void cf_js_destroy(CfJsEngine *eng)
{
    if (!eng) return;
    cf_async_net_destroy(&eng->async_net);
    for (size_t i = 0; i < CF_JS_MAX_ASYNC_REQ; ++i) {
        if (eng->async_bindings[i].active) {
            JS_FreeValue(eng->ctx, eng->async_bindings[i].on_done_cb);
            eng->async_bindings[i].active = false;
        }
    }
    for (size_t i = 0; i < CF_WS_MAX_SOCKETS; ++i) {
        if (eng->ws_bindings[i].active) {
            JS_FreeValue(eng->ctx, eng->ws_bindings[i].js_obj);
            eng->ws_bindings[i].active = false;
        }
    }
    cf_ws_manager_close_all(&eng->ws_mgr);
    for (size_t i = 0; i < CF_JS_MAX_LISTENERS; ++i) {
        if (eng->listeners[i].active) JS_FreeValue(eng->ctx, eng->listeners[i].callback);
    }
    for (size_t i = 0; i < CF_JS_MAX_TIMERS; ++i) {
        if (eng->timers[i].active) JS_FreeValue(eng->ctx, eng->timers[i].callback);
    }
    for (size_t i = 0; i < CF_JS_MAX_OBSERVERS; ++i) {
        if (eng->observers[i].active) JS_FreeValue(eng->ctx, eng->observers[i].callback);
    }
    for (int i = 0; i < 4; ++i) {
        if (eng->wasm_slots[i]) {
            cf_wasm_destroy(eng->wasm_slots[i]);
            eng->wasm_slots[i] = NULL;
        }
    }
    if (eng->ctx) JS_FreeContext(eng->ctx);
    if (eng->rt) JS_FreeRuntime(eng->rt);
    free(eng);
}

static void drain_jobs(CfJsEngine *eng)
{
    JSContext *pctx = NULL;
    int budget = 64;
    while (budget-- > 0 && JS_ExecutePendingJob(eng->rt, &pctx) > 0) {}
}

bool cf_js_run_document_scripts(CfJsEngine *eng, char *err_buf, size_t err_cap)
{
    if (!eng || !eng->doc) return true;
    if (err_buf && err_cap > 0) err_buf[0] = '\0';
    bool all_ok = true;
    const char *page_url = eng->doc->base_url[0] ? eng->doc->base_url : "about:blank";

    for (size_t i = 0; i < eng->doc->script_count; ++i) {
        const char *code = eng->doc->scripts[i].code;
        if (!code || !code[0]) continue;
        bool is_ext = eng->doc->scripts[i].is_external;
        if (eng->shell && !cf_security_csp_allows(&eng->shell->security, page_url,
                                                  is_ext ? eng->doc->scripts[i].src : "",
                                                  CF_RES_SCRIPT, !is_ext)) {
            continue;
        }
        eng->exec_deadline_ms = monotonic_ms() + CF_JS_TIMEOUT_MS;
        const char *fname = is_ext ? eng->doc->scripts[i].src : "<inline-script>";
        JSValue res = JS_Eval(eng->ctx, code, strlen(code), fname, JS_EVAL_TYPE_GLOBAL);
        eng->exec_deadline_ms = 0;
        if (JS_IsException(res)) {
            extract_exception_msg(eng->ctx, err_buf, err_cap);
            all_ok = false;
        }
        JS_FreeValue(eng->ctx, res);
        drain_jobs(eng);
        flush_mutation_observers(eng, err_buf, err_cap);
    }

    /* Atualiza document.readyState = 'complete' e dispara DOMContentLoaded / load */
    JSValue g = JS_GetGlobalObject(eng->ctx);
    JSValue d = JS_GetPropertyStr(eng->ctx, g, "document");
    JS_SetPropertyStr(eng->ctx, d, "readyState", JS_NewString(eng->ctx, "complete"));
    JS_FreeValue(eng->ctx, d);
    JS_FreeValue(eng->ctx, g);
    cf_js_dispatch_event(eng, -3, "DOMContentLoaded", err_buf, err_cap);
    cf_js_dispatch_event(eng, -2, "load", err_buf, err_cap);
    return all_ok;
}

bool cf_js_dispatch_event(CfJsEngine *eng, int32_t node_idx, const char *event_name,
                          char *err_buf, size_t err_cap)
{
    if (!eng || !event_name) return false;
    if (err_buf && err_cap > 0) err_buf[0] = '\0';
    eng->last_prevent_default = false;
    eng->last_stop_propagation = false;

    /* Monta cadeia de propagacao (borbulhamento: alvo -> pais -> document -> window) */
    int32_t path[64];
    int path_len = 0;
    if (node_idx >= 0 && eng->doc && (size_t)node_idx < eng->doc->node_count) {
        int32_t cur = node_idx;
        while (cur >= 0 && path_len < 60) {
            path[path_len++] = cur;
            int32_t par = eng->doc->nodes[cur].parent;
            if (par < 0 && eng->doc->nodes[cur].is_shadow_root) par = eng->doc->nodes[cur].shadow_host;
            cur = par;
        }
        path[path_len++] = -3; /* document */
        path[path_len++] = -2; /* window */
    } else {
        path[path_len++] = node_idx;
    }

    for (int p = 0; p < path_len && !eng->last_stop_propagation; ++p) {
        int32_t cur_target = path[p];
        for (size_t i = 0; i < CF_JS_MAX_LISTENERS && !eng->last_stop_propagation; ++i) {
            if (!eng->listeners[i].active) continue;
            if (eng->listeners[i].node_idx == cur_target &&
                strcmp(eng->listeners[i].event_name, event_name) == 0) {
                JSValue ev = JS_NewObject(eng->ctx);
                JS_SetPropertyStr(eng->ctx, ev, "type", JS_NewString(eng->ctx, event_name));
                if (node_idx >= 0) JS_SetPropertyStr(eng->ctx, ev, "target", make_dom_wrapper(eng->ctx, node_idx));
                if (cur_target >= 0) JS_SetPropertyStr(eng->ctx, ev, "currentTarget", make_dom_wrapper(eng->ctx, cur_target));
                JS_SetPropertyStr(eng->ctx, ev, "preventDefault", JS_NewCFunction(eng->ctx, js_ev_prevent_default, "preventDefault", 0));
                JS_SetPropertyStr(eng->ctx, ev, "stopPropagation", JS_NewCFunction(eng->ctx, js_ev_stop_propagation, "stopPropagation", 0));

                JSValue this_obj = (cur_target >= 0) ? make_dom_wrapper(eng->ctx, cur_target) : JS_UNDEFINED;
                eng->exec_deadline_ms = monotonic_ms() + CF_JS_TIMEOUT_MS;
                JSValue res = JS_Call(eng->ctx, eng->listeners[i].callback, this_obj, 1, &ev);
                eng->exec_deadline_ms = 0;
                JS_FreeValue(eng->ctx, this_obj);
                if (JS_IsException(res)) extract_exception_msg(eng->ctx, err_buf, err_cap);
                JS_FreeValue(eng->ctx, res);
                JS_FreeValue(eng->ctx, ev);
                drain_jobs(eng);
                flush_mutation_observers(eng, err_buf, err_cap);
            }
        }
    }
    return eng->last_prevent_default;
}

int cf_js_pump_timers(CfJsEngine *eng, uint64_t now_ms, char *err_buf, size_t err_cap)
{
    if (!eng) return 0;
    int ran = 0;

    /* 1. Entrega respostas de fetch() e XMLHttpRequest verdadeiramente assincronos */
    CfAsyncNetJob done_job;
    while (cf_async_net_pop_done(&eng->async_net, &done_job)) {
        for (size_t i = 0; i < CF_JS_MAX_ASYNC_REQ; ++i) {
            if (eng->async_bindings[i].active && eng->async_bindings[i].job_id == done_job.id) {
                JSValue cb = eng->async_bindings[i].on_done_cb;
                eng->async_bindings[i].active = false;

                JSValue arg = JS_NewObject(eng->ctx);
                JS_SetPropertyStr(eng->ctx, arg, "ok", JS_NewBool(eng->ctx, done_job.ok));
                JS_SetPropertyStr(eng->ctx, arg, "status", JS_NewInt32(eng->ctx, done_job.http_status));
                JS_SetPropertyStr(eng->ctx, arg, "body", JS_NewStringLen(eng->ctx, done_job.resp_body ? done_job.resp_body : "", done_job.resp_body ? done_job.resp_body_len : 0));
                JS_SetPropertyStr(eng->ctx, arg, "contentType", JS_NewString(eng->ctx, done_job.resp_content_type));
                JS_SetPropertyStr(eng->ctx, arg, "error", JS_NewString(eng->ctx, done_job.error_msg));

                eng->exec_deadline_ms = monotonic_ms() + CF_JS_TIMEOUT_MS;
                JSValue res = JS_Call(eng->ctx, cb, JS_UNDEFINED, 1, &arg);
                eng->exec_deadline_ms = 0;
                if (JS_IsException(res)) extract_exception_msg(eng->ctx, err_buf, err_cap);
                JS_FreeValue(eng->ctx, res);
                JS_FreeValue(eng->ctx, arg);
                JS_FreeValue(eng->ctx, cb);
                drain_jobs(eng);
                ran++;
                break;
            }
        }
        free(done_job.resp_body);
    }

    /* 2. Timers (setTimeout, setInterval, requestAnimationFrame) */
    for (size_t i = 0; i < CF_JS_MAX_TIMERS; ++i) {
        if (eng->timers[i].active && now_ms >= eng->timers[i].fire_at_ms) {
            JSValue fn = JS_DupValue(eng->ctx, eng->timers[i].callback);
            if (eng->timers[i].repeating) {
                eng->timers[i].fire_at_ms = now_ms + eng->timers[i].interval_ms;
            } else {
                JS_FreeValue(eng->ctx, eng->timers[i].callback);
                eng->timers[i].active = false;
            }
            eng->exec_deadline_ms = monotonic_ms() + CF_JS_TIMEOUT_MS;
            JSValue ts_arg = JS_NewFloat64(eng->ctx, (double)(now_ms - eng->boot_ms));
            JSValue res = JS_Call(eng->ctx, fn, JS_UNDEFINED, 1, &ts_arg);
            eng->exec_deadline_ms = 0;
            if (JS_IsException(res)) extract_exception_msg(eng->ctx, err_buf, err_cap);
            JS_FreeValue(eng->ctx, ts_arg);
            JS_FreeValue(eng->ctx, res);
            JS_FreeValue(eng->ctx, fn);
            drain_jobs(eng);
            ran++;
        }
    }

    /* 3. Poll nao-bloqueante de WebSockets abertos */
    char ws_buf[2048];
    for (size_t i = 0; i < CF_WS_MAX_SOCKETS; ++i) {
        if (!eng->ws_bindings[i].active) continue;
        size_t rlen = 0;
        int st = cf_ws_poll_recv(&eng->ws_mgr, eng->ws_bindings[i].ws_id, ws_buf, sizeof(ws_buf), &rlen);
        if (st > 0) {
            JSValue ev = JS_NewObject(eng->ctx);
            JS_SetPropertyStr(eng->ctx, ev, "data", JS_NewStringLen(eng->ctx, ws_buf, rlen));
            JSValue emit = JS_GetPropertyStr(eng->ctx, eng->ws_bindings[i].js_obj, "_emit");
            if (JS_IsFunction(eng->ctx, emit)) {
                JSValue args[2] = { JS_NewString(eng->ctx, "message"), ev };
                JSValue r = JS_Call(eng->ctx, emit, eng->ws_bindings[i].js_obj, 2, args);
                JS_FreeValue(eng->ctx, r);
                JS_FreeValue(eng->ctx, args[0]);
            }
            JS_FreeValue(eng->ctx, emit);
            JS_FreeValue(eng->ctx, ev);
            drain_jobs(eng);
            ran++;
        } else if (st < 0) {
            JS_SetPropertyStr(eng->ctx, eng->ws_bindings[i].js_obj, "readyState", JS_NewInt32(eng->ctx, 3));
            JSValue emit = JS_GetPropertyStr(eng->ctx, eng->ws_bindings[i].js_obj, "_emit");
            if (JS_IsFunction(eng->ctx, emit)) {
                JSValue ev = JS_NewObject(eng->ctx);
                JS_SetPropertyStr(eng->ctx, ev, "code", JS_NewInt32(eng->ctx, 1006));
                JSValue args[2] = { JS_NewString(eng->ctx, "close"), ev };
                JSValue r = JS_Call(eng->ctx, emit, eng->ws_bindings[i].js_obj, 2, args);
                JS_FreeValue(eng->ctx, r);
                JS_FreeValue(eng->ctx, args[0]);
                JS_FreeValue(eng->ctx, ev);
            }
            JS_FreeValue(eng->ctx, emit);
            cf_ws_close(&eng->ws_mgr, eng->ws_bindings[i].ws_id);
            JS_FreeValue(eng->ctx, eng->ws_bindings[i].js_obj);
            eng->ws_bindings[i].active = false;
            ran++;
        }
    }

    /* 4. Entrega de mutacoes pendentes para MutationObservers */
    ran += flush_mutation_observers(eng, err_buf, err_cap);
    return ran;
}

size_t cf_js_active_websockets(const CfJsEngine *eng)
{
    return eng ? eng->ws_mgr.active_count : 0u;
}

size_t cf_js_pending_async_net(const CfJsEngine *eng)
{
    return eng ? cf_async_net_pending_count((CfAsyncNetQueue *)&eng->async_net) : 0u;
}
