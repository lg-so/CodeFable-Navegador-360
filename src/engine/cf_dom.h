#ifndef CF_DOM_H
#define CF_DOM_H

#include "cf_image.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CF_DOM_MAX_NODES 2560
#define CF_DOM_MAX_CSS_RULES 384
#define CF_DOM_MAX_CSS_VARS 96
#define CF_DOM_MAX_SCRIPTS 24
#define CF_DOM_MAX_EXT_CSS 8
#define CF_DOM_MAX_MUTATIONS 64
#define CF_DOM_MAX_GRID_COLS 6
#define CF_DOM_MAX_DATA_ATTRS 6
#define CF_DOM_MAX_INLINE_RUNS 4096
#define CF_DOM_MAX_SELECT_OPTIONS 12

typedef enum {
    CF_DISPLAY_BLOCK = 0,
    CF_DISPLAY_INLINE = 1,
    CF_DISPLAY_FLEX = 2,
    CF_DISPLAY_GRID = 3,
    CF_DISPLAY_NONE = 4
} CfDisplayMode;

typedef enum {
    CF_FLEX_ROW = 0,
    CF_FLEX_COLUMN = 1
} CfFlexDir;

typedef enum {
    CF_JUSTIFY_START = 0,
    CF_JUSTIFY_CENTER = 1,
    CF_JUSTIFY_END = 2,
    CF_JUSTIFY_SPACE_BETWEEN = 3,
    CF_JUSTIFY_SPACE_AROUND = 4
} CfJustifyContent;

typedef enum {
    CF_ALIGN_STRETCH = 0,
    CF_ALIGN_START = 1,
    CF_ALIGN_CENTER = 2,
    CF_ALIGN_END = 3
} CfAlignItems;

typedef enum {
    CF_POS_STATIC = 0,
    CF_POS_RELATIVE = 1,
    CF_POS_ABSOLUTE = 2,
    CF_POS_FIXED = 3,
    CF_POS_STICKY = 4
} CfPositionMode;

typedef enum {
    CF_MUT_CHILD_LIST = 0,
    CF_MUT_ATTRIBUTES = 1,
    CF_MUT_CHAR_DATA = 2
} CfMutationKind;

typedef struct {
    int32_t min_width;   /* 0 = sem limite minimo */
    int32_t max_width;   /* 0 = sem limite maximo */
    int8_t color_scheme; /* 0 = qualquer, 1 = dark, 2 = light */
} CfMediaQuery;

typedef struct {
    bool has_color;
    uint32_t color_rgb;
    bool has_bg;
    uint32_t bg_rgb;
    bool has_gradient;
    uint32_t bg_grad_rgb;
    bool has_border;
    uint32_t border_rgb;
    bool has_shadow;
    int32_t transform_dx;
    int32_t transform_dy;

    CfDisplayMode display;
    CfFlexDir flex_dir;
    bool flex_wrap;
    CfJustifyContent justify;
    CfAlignItems align_items;
    int32_t flex_grow;

    int32_t grid_cols;
    int32_t grid_min_col_w;
    int32_t grid_col_px[CF_DOM_MAX_GRID_COLS];

    CfPositionMode position;
    bool has_top;
    int32_t top;
    bool has_left;
    int32_t left;
    bool has_right;
    int32_t right;
    bool has_bottom;
    int32_t bottom;
    int32_t z_index;
    uint8_t opacity;

    int32_t gap;
    int32_t row_gap;
    int32_t font_scale;
    int32_t font_px;
    bool font_bold;
    int32_t padding;
    int32_t margin_top;
    int32_t margin_bottom;
    int32_t max_width;
    int32_t min_height;
    int32_t border_radius;
    bool margin_auto_x;
    bool text_center;
} CfComputedStyle;

typedef struct {
    bool is_external;
    bool is_module;
    char src[512];
    char *code;
} CfScriptEntry;

typedef struct {
    uint32_t seq;
    CfMutationKind kind;
    int32_t target_node;
    char attr_name[32];
} CfDomMutation;

typedef struct {
    char key[32];
    char value[96];
} CfDomDataAttr;

typedef struct {
    int32_t id_num;
    int32_t parent;
    int32_t first_child;
    int32_t next_sibling;

    /* Shadow DOM */
    int32_t shadow_root;
    int32_t shadow_host;
    bool is_shadow_root;
    bool shadow_closed;

    char tag[24];
    char id[64];
    char class_name[128];
    char href[512];
    char src[512];
    char alt[160];
    char action[512];
    char method[12];
    char enctype[48];
    char type[24];
    char name[64];
    char placeholder[128];
    char inline_style[256];
    bool checked;
    bool disabled;
    bool hidden_attr;
    int16_t tabindex;
    bool has_tabindex;
    bool media_controls;
    bool media_autoplay;
    bool media_loop;
    bool media_muted;
    int32_t attr_width;
    int32_t attr_height;
    int32_t image_index;
    int32_t media_index;

    CfDomDataAttr data_attrs[CF_DOM_MAX_DATA_ATTRS];
    uint8_t data_attr_count;

    char *text;
    size_t text_cap;
    char *value;
    size_t value_cap;

    CfComputedStyle style;

    int32_t box_x;
    int32_t box_y;
    int32_t box_w;
    int32_t box_h;
    int32_t z_index;
    bool is_fixed;
    bool is_sticky;
    int32_t sticky_top;
    bool visible;
    bool focusable;
    bool clickable;
    bool rendered_via_runs;

    /* Suporte nativo a <select>/<option> */
    char select_options[CF_DOM_MAX_SELECT_OPTIONS][64];
    char select_values[CF_DOM_MAX_SELECT_OPTIONS][64];
    uint8_t select_option_count;
    uint8_t select_selected;
} CfDomNode;

typedef struct {
    int32_t node_idx;
    int32_t click_node;
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
    uint32_t text_off;
    uint32_t text_len;
    int32_t font_px;
    int32_t z_index;
    uint32_t fg_rgb;
    bool bold;
    bool is_link;
    bool is_fixed;
    bool is_sticky;
    int32_t sticky_top;
    uint8_t opacity;
} CfInlineRun;

typedef struct {
    char selector[96];
    int32_t specificity;
    int32_t scope_root; /* -1 = documento global, >=0 = shadow root isolado */
    CfMediaQuery media;
    CfComputedStyle style;
} CfCssRule;

typedef struct {
    char name[48];
    char value[96];
} CfCssVar;

typedef int32_t (*CfTextWidthFn)(void *user, const char *utf8, int32_t px_size, bool bold);
typedef int32_t (*CfTextHeightFn)(void *user, const char *utf8, int32_t max_w, int32_t px_size, bool bold, int32_t *out_lines);

typedef struct {
    CfDomNode nodes[CF_DOM_MAX_NODES];
    size_t node_count;
    int32_t head_node;
    int32_t body_node;

    CfCssRule css_rules[CF_DOM_MAX_CSS_RULES];
    size_t css_rule_count;

    CfCssVar css_vars[CF_DOM_MAX_CSS_VARS];
    size_t css_var_count;

    char external_css_urls[CF_DOM_MAX_EXT_CSS][512];
    size_t external_css_count;

    CfScriptEntry scripts[CF_DOM_MAX_SCRIPTS];
    size_t script_count;

    CfImagePool images;

    CfDomMutation mutations[CF_DOM_MAX_MUTATIONS];
    size_t mutation_count;
    uint32_t mutation_seq;

    CfInlineRun inline_runs[CF_DOM_MAX_INLINE_RUNS];
    size_t inline_run_count;

    char title[128];
    char base_url[512];
    uint32_t page_bg_rgb;
    uint32_t page_fg_rgb;
    int32_t content_height;
    int32_t focused_node;
    int32_t last_viewport_w;
    bool dark_mode;

    CfTextWidthFn text_width_fn;
    CfTextHeightFn text_height_fn;
    void *text_measure_user;
} CfDomDocument;

void cf_dom_init(CfDomDocument *doc);
void cf_dom_reset(CfDomDocument *doc);
void cf_dom_destroy(CfDomDocument *doc);

void cf_dom_set_text_measurer(CfDomDocument *doc, CfTextWidthFn wfn, CfTextHeightFn hfn, void *user);
bool cf_dom_parse_html(CfDomDocument *doc, const char *base_url, const char *html);
void cf_dom_apply_external_css(CfDomDocument *doc, const char *css_text);

/* Manipulacao DOM + Shadow DOM + innerHTML real */
int32_t cf_dom_create_element(CfDomDocument *doc, const char *tag, int32_t parent);
void cf_dom_append_child(CfDomDocument *doc, int32_t parent_idx, int32_t child_idx);
void cf_dom_insert_before(CfDomDocument *doc, int32_t parent_idx, int32_t new_child, int32_t ref_child);
void cf_dom_remove_node(CfDomDocument *doc, int32_t node_idx);
void cf_dom_set_inner_html(CfDomDocument *doc, int32_t node_idx, const char *html_fragment);
int32_t cf_dom_attach_shadow(CfDomDocument *doc, int32_t host_idx, bool closed);

/* Atributos genericos e data-* */
void cf_dom_set_data_attr(CfDomDocument *doc, int32_t node_idx, const char *key, const char *val);
const char *cf_dom_get_data_attr(const CfDomDocument *doc, int32_t node_idx, const char *key);

/* Seletores avancados (globais e com escopo de Shadow DOM) */
int32_t cf_dom_get_by_id(const CfDomDocument *doc, const char *id);
int32_t cf_dom_get_by_id_in_root(const CfDomDocument *doc, int32_t root_idx, const char *id);
bool cf_dom_matches(const CfDomDocument *doc, int32_t node_idx, const char *selector);
int32_t cf_dom_closest(const CfDomDocument *doc, int32_t node_idx, const char *selector);
int32_t cf_dom_query_selector(const CfDomDocument *doc, const char *selector);
int32_t cf_dom_query_selector_in_root(const CfDomDocument *doc, int32_t root_idx, const char *selector);
size_t cf_dom_query_selector_all(const CfDomDocument *doc, const char *selector,
                                 int32_t *out_indices, size_t max_out);
size_t cf_dom_query_selector_all_in_root(const CfDomDocument *doc, int32_t root_idx, const char *selector,
                                         int32_t *out_indices, size_t max_out);

void cf_dom_set_text(CfDomDocument *doc, int32_t node_idx, const char *text);
void cf_dom_set_value(CfDomDocument *doc, int32_t node_idx, const char *val);
size_t cf_dom_collect_text_ordered(const CfDomDocument *doc, int32_t node_idx, char *out, size_t cap);
bool cf_dom_cycle_select(CfDomDocument *doc, int32_t node_idx);
void cf_dom_apply_style_prop(CfDomDocument *doc, int32_t node_idx, const char *prop, const char *val);
bool cf_dom_node_has_class(const CfDomNode *n, const char *cls);
void cf_dom_node_add_class(CfDomDocument *doc, int32_t node_idx, const char *cls);
void cf_dom_node_remove_class(CfDomDocument *doc, int32_t node_idx, const char *cls);
void cf_dom_record_mutation(CfDomDocument *doc, CfMutationKind kind, int32_t target_node, const char *attr_name);

/* Navegacao de foco por Tab / Shift+Tab e busca dentro da pagina (Ctrl+F) */
int32_t cf_dom_next_focusable(const CfDomDocument *doc, int32_t current_idx, bool backwards);
size_t cf_dom_find_in_page(const CfDomDocument *doc, const char *query,
                           int32_t *out_nodes, size_t max_out);

bool cf_dom_media_matches(const CfMediaQuery *mq, int32_t viewport_w, bool dark_mode);
void cf_dom_recompute_styles(CfDomDocument *doc);
void cf_dom_recompute_styles_ex(CfDomDocument *doc, int32_t viewport_w, bool dark_mode);
void cf_dom_layout(CfDomDocument *doc, int32_t viewport_w, int32_t zoom_pct);

int32_t cf_dom_hit_test(const CfDomDocument *doc, int32_t page_x, int32_t page_y);
int32_t cf_dom_hit_test_ex(const CfDomDocument *doc, int32_t page_x, int32_t page_y, int32_t scroll_y);

int32_t cf_dom_find_form(const CfDomDocument *doc, int32_t node_idx);
size_t cf_dom_serialize_form(const CfDomDocument *doc, int32_t form_idx, char *out_buf, size_t cap);
size_t cf_dom_serialize_form_multipart(const CfDomDocument *doc, int32_t form_idx,
                                       const char *boundary, char *out_buf, size_t cap);
void cf_dom_resolve_url(const char *base_url, const char *href, char *out, size_t out_size);

#ifdef __cplusplus
}
#endif

#endif /* CF_DOM_H */
