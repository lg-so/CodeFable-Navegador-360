#include "cf_dom.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    snprintf(dst, cap, "%s", src);
}

static bool eq_ci(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        ++a; ++b;
    }
    return *a == '\0' && *b == '\0';
}

static bool starts_ci(const char *s, const char *pref)
{
    if (!s || !pref) return false;
    while (*pref) {
        if (tolower((unsigned char)*s) != tolower((unsigned char)*pref)) return false;
        ++s; ++pref;
    }
    return true;
}

static const char *find_ci(const char *hay, const char *needle)
{
    if (!hay || !needle || !*needle) return NULL;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) ++i;
        if (i == nlen) return p;
    }
    return NULL;
}

static void trim_inplace(char *s)
{
    if (!s) return;
    char *p = s;
    while (*p && isspace((unsigned char)*p)) ++p;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) s[--len] = '\0';
}

void cf_dom_record_mutation(CfDomDocument *doc, CfMutationKind kind, int32_t target_node, const char *attr_name)
{
    if (!doc) return;
    doc->mutation_seq++;
    if (doc->mutation_count >= CF_DOM_MAX_MUTATIONS) {
        memmove(&doc->mutations[0], &doc->mutations[1],
                (CF_DOM_MAX_MUTATIONS - 1) * sizeof(CfDomMutation));
        doc->mutation_count = CF_DOM_MAX_MUTATIONS - 1;
    }
    CfDomMutation *m = &doc->mutations[doc->mutation_count++];
    m->seq = doc->mutation_seq;
    m->kind = kind;
    m->target_node = target_node;
    copy_str(m->attr_name, sizeof(m->attr_name), attr_name ? attr_name : "");
}

static void decode_html_entities(const char *src, char *dst, size_t cap)
{
    size_t w = 0;
    for (size_t i = 0; src[i] && w + 4 < cap; ) {
        if (src[i] == '&') {
            if (strncmp(src + i, "&amp;", 5) == 0) { dst[w++] = '&'; i += 5; continue; }
            if (strncmp(src + i, "&lt;", 4) == 0) { dst[w++] = '<'; i += 4; continue; }
            if (strncmp(src + i, "&gt;", 4) == 0) { dst[w++] = '>'; i += 4; continue; }
            if (strncmp(src + i, "&quot;", 6) == 0) { dst[w++] = '"'; i += 6; continue; }
            if (strncmp(src + i, "&#39;", 5) == 0 || strncmp(src + i, "&apos;", 6) == 0) {
                dst[w++] = '\''; i += (src[i + 1] == '#' ? 5 : 6); continue;
            }
            if (strncmp(src + i, "&nbsp;", 6) == 0) { dst[w++] = ' '; i += 6; continue; }
            if (strncmp(src + i, "&copy;", 6) == 0) { dst[w++] = (char)0xC2; dst[w++] = (char)0xA9; i += 6; continue; }
            if (strncmp(src + i, "&deg;", 5) == 0) { dst[w++] = (char)0xC2; dst[w++] = (char)0xB0; i += 5; continue; }
            if (strncmp(src + i, "&mdash;", 7) == 0) { dst[w++] = '-'; i += 7; continue; }
            if (strncmp(src + i, "&ndash;", 7) == 0) { dst[w++] = '-'; i += 7; continue; }
            if (src[i + 1] == '#') {
                char *end = NULL;
                unsigned long cp = (src[i + 2] == 'x' || src[i + 2] == 'X')
                    ? strtoul(src + i + 3, &end, 16)
                    : strtoul(src + i + 2, &end, 10);
                if (end && *end == ';' && cp > 0 && cp <= 0xFFFFu) {
                    if (cp <= 0x7Fu) {
                        dst[w++] = (char)cp;
                    } else if (cp <= 0x7FFu) {
                        dst[w++] = (char)(0xC0u | (cp >> 6));
                        dst[w++] = (char)(0x80u | (cp & 0x3Fu));
                    } else {
                        dst[w++] = (char)(0xE0u | (cp >> 12));
                        dst[w++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
                        dst[w++] = (char)(0x80u | (cp & 0x3Fu));
                    }
                    i = (size_t)(end - src) + 1;
                    continue;
                }
            }
        }
        dst[w++] = src[i++];
    }
    dst[w] = '\0';
}

/* Expande var(--nome) ou var(--nome, fallback) para qualquer propriedade CSS */
static void expand_css_vars(const CfDomDocument *doc, const char *raw, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (!raw || !doc) { out[0] = '\0'; return; }
    const char *vp = strstr(raw, "var(");
    if (!vp) { copy_str(out, cap, raw); return; }
    const char *close = strchr(vp, ')');
    if (!close) { copy_str(out, cap, raw); return; }

    char inner[128];
    size_t ilen = (size_t)(close - (vp + 4));
    if (ilen >= sizeof(inner)) ilen = sizeof(inner) - 1;
    memcpy(inner, vp + 4, ilen);
    inner[ilen] = '\0';

    char *comma = strchr(inner, ',');
    const char *fallback = NULL;
    if (comma) {
        *comma = '\0';
        fallback = comma + 1;
    }
    trim_inplace(inner);

    const char *resolved = NULL;
    for (size_t i = 0; i < doc->css_var_count; ++i) {
        if (strcmp(doc->css_vars[i].name, inner) == 0) {
            resolved = doc->css_vars[i].value;
            break;
        }
    }
    if (!resolved && fallback) resolved = fallback;

    size_t pre = (size_t)(vp - raw);
    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%.*s%s%s", (int)(pre < 48 ? pre : 48), raw, resolved ? resolved : "", close + 1);
    trim_inplace(tmp);
    size_t tl = strlen(tmp);
    if (tl >= cap) tl = cap - 1;
    memcpy(out, tmp, tl);
    out[tl] = '\0';
}

static bool parse_css_color(const CfDomDocument *doc, const char *raw, uint32_t *out_rgb)
{
    if (!raw || !out_rgb) return false;
    char buf[128];
    expand_css_vars(doc, raw, buf, sizeof(buf));
    trim_inplace(buf);

    if (starts_ci(buf, "rgb(") || starts_ci(buf, "rgba(")) {
        const char *par = strchr(buf, '(');
        int r = 0, g = 0, b = 0;
        if (par && sscanf(par + 1, "%d , %d , %d", &r, &g, &b) == 3) {
            if (r < 0) r = 0;
            if (r > 255) r = 255;
            if (g < 0) g = 0;
            if (g > 255) g = 255;
            if (b < 0) b = 0;
            if (b > 255) b = 255;
            *out_rgb = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
            return true;
        }
    }

    if (buf[0] == '#') {
        size_t len = strlen(buf + 1);
        if (len >= 6) {
            char hex6[7];
            memcpy(hex6, buf + 1, 6);
            hex6[6] = '\0';
            *out_rgb = (uint32_t)strtoul(hex6, NULL, 16) & 0xFFFFFFu;
            return true;
        }
        if (len == 3) {
            unsigned r = (unsigned)strtoul((char[]){buf[1], '\0'}, NULL, 16);
            unsigned g = (unsigned)strtoul((char[]){buf[2], '\0'}, NULL, 16);
            unsigned b = (unsigned)strtoul((char[]){buf[3], '\0'}, NULL, 16);
            *out_rgb = ((r * 17u) << 16) | ((g * 17u) << 8) | (b * 17u);
            return true;
        }
    }
    if (eq_ci(buf, "white")) { *out_rgb = 0xFFFFFFu; return true; }
    if (eq_ci(buf, "black")) { *out_rgb = 0x000000u; return true; }
    if (eq_ci(buf, "red")) { *out_rgb = 0xEF4444u; return true; }
    if (eq_ci(buf, "green")) { *out_rgb = 0x10B981u; return true; }
    if (eq_ci(buf, "blue")) { *out_rgb = 0x3B82F6u; return true; }
    if (eq_ci(buf, "gray") || eq_ci(buf, "grey")) { *out_rgb = 0x94A3B8u; return true; }
    if (eq_ci(buf, "yellow")) { *out_rgb = 0xFBBF24u; return true; }
    if (eq_ci(buf, "cyan")) { *out_rgb = 0x38BDF8u; return true; }
    if (eq_ci(buf, "orange")) { *out_rgb = 0xF97316u; return true; }
    if (eq_ci(buf, "purple")) { *out_rgb = 0xA855F7u; return true; }
    return false;
}

static void parse_grid_template_columns(CfComputedStyle *st, const char *val)
{
    if (!st || !val) return;
    st->grid_cols = 0;
    st->grid_min_col_w = 0;
    memset(st->grid_col_px, 0, sizeof(st->grid_col_px));

    const char *mm = find_ci(val, "minmax(");
    if (mm && (find_ci(val, "auto-fit") || find_ci(val, "auto-fill"))) {
        int minw = atoi(mm + 7);
        if (minw >= 80 && minw <= 900) {
            st->grid_min_col_w = minw;
            return;
        }
    }
    const char *rep = find_ci(val, "repeat(");
    if (rep) {
        int n = atoi(rep + 7);
        if (n >= 1 && n <= CF_DOM_MAX_GRID_COLS) {
            st->grid_cols = n;
            const char *comma = strchr(rep, ',');
            if (comma) {
                int px = atoi(comma + 1);
                if (strstr(comma + 1, "px") && !strstr(comma + 1, "fr") && px >= 40) {
                    for (int i = 0; i < n; ++i) st->grid_col_px[i] = px;
                }
            }
            return;
        }
    }
    char copy[128];
    copy_str(copy, sizeof(copy), val);
    char *p = copy;
    int c = 0;
    while (*p && c < CF_DOM_MAX_GRID_COLS) {
        while (*p && isspace((unsigned char)*p)) ++p;
        if (!*p) break;
        char *t0 = p;
        while (*p && !isspace((unsigned char)*p)) ++p;
        char saved = *p;
        *p = '\0';
        if (strstr(t0, "px") && atoi(t0) >= 40) st->grid_col_px[c] = atoi(t0);
        else st->grid_col_px[c] = 0;
        c++;
        *p = saved;
    }
    if (c > 0) st->grid_cols = c;
}

static int parse_css_len_px(const char *v)
{
    if (!v || !*v || strchr(v, '%')) return 0;
    double num = atof(v);
    if (num <= 0.0) return 0;
    if (find_ci(v, "rem") || find_ci(v, "em")) return (int)(num * 16.0);
    if (find_ci(v, "vw")) return (int)(num * 12.0);
    if (find_ci(v, "ch")) return (int)(num * 9.0);
    return (int)num;
}

static void apply_decl_to_style(CfDomDocument *doc, CfComputedStyle *st, const char *prop, const char *val)
{
    char p[48], vraw[128], v[128];
    copy_str(p, sizeof(p), prop);
    copy_str(vraw, sizeof(vraw), val);
    trim_inplace(p);
    trim_inplace(vraw);

    if (strncmp(p, "--", 2) == 0) {
        for (size_t i = 0; i < doc->css_var_count; ++i) {
            if (strcmp(doc->css_vars[i].name, p) == 0) {
                copy_str(doc->css_vars[i].value, sizeof(doc->css_vars[0].value), vraw);
                return;
            }
        }
        if (doc->css_var_count < CF_DOM_MAX_CSS_VARS) {
            copy_str(doc->css_vars[doc->css_var_count].name, sizeof(doc->css_vars[0].name), p);
            copy_str(doc->css_vars[doc->css_var_count].value, sizeof(doc->css_vars[0].value), vraw);
            doc->css_var_count++;
        }
        return;
    }

    expand_css_vars(doc, vraw, v, sizeof(v));

    uint32_t rgb = 0;
    if (eq_ci(p, "color") && parse_css_color(doc, v, &rgb)) {
        st->has_color = true;
        st->color_rgb = rgb;
    } else if (eq_ci(p, "background") || eq_ci(p, "background-color")) {
        const char *lg = find_ci(v, "linear-gradient(");
        if (lg) {
            const char *h1 = strchr(lg, '#');
            uint32_t c1 = 0, c2 = 0;
            if (h1 && parse_css_color(doc, h1, &c1)) {
                st->has_bg = true; st->bg_rgb = c1;
                const char *h2 = strchr(h1 + 1, '#');
                if (h2 && parse_css_color(doc, h2, &c2)) {
                    st->has_gradient = true; st->bg_grad_rgb = c2;
                }
            }
        } else if (parse_css_color(doc, v, &rgb)) {
            st->has_bg = true;
            st->bg_rgb = rgb;
        }
    } else if (eq_ci(p, "transform")) {
        const char *tx = find_ci(v, "translatex(");
        const char *ty = find_ci(v, "translatey(");
        const char *tr = find_ci(v, "translate(");
        if (tx) st->transform_dx = parse_css_len_px(tx + 11);
        else if (ty) st->transform_dy = parse_css_len_px(ty + 11);
        else if (tr) {
            st->transform_dx = parse_css_len_px(tr + 10);
            const char *cm = strchr(tr + 10, ',');
            if (cm) st->transform_dy = parse_css_len_px(cm + 1);
        }
    } else if (eq_ci(p, "border-color") || eq_ci(p, "border-left") || eq_ci(p, "border")) {
        const char *hash = strchr(v, '#');
        if (hash && parse_css_color(doc, hash, &rgb)) {
            st->has_border = true;
            st->border_rgb = rgb;
        } else if (parse_css_color(doc, v, &rgb)) {
            st->has_border = true;
            st->border_rgb = rgb;
        }
    } else if (eq_ci(p, "box-shadow")) {
        st->has_shadow = !eq_ci(v, "none");
    } else if (eq_ci(p, "display")) {
        if (eq_ci(v, "none")) st->display = CF_DISPLAY_NONE;
        else if (eq_ci(v, "grid") || eq_ci(v, "inline-grid")) st->display = CF_DISPLAY_GRID;
        else if (eq_ci(v, "flex") || eq_ci(v, "inline-flex")) st->display = CF_DISPLAY_FLEX;
        else if (eq_ci(v, "inline") || eq_ci(v, "inline-block")) st->display = CF_DISPLAY_INLINE;
        else st->display = CF_DISPLAY_BLOCK;
    } else if (eq_ci(p, "grid-template-columns")) {
        parse_grid_template_columns(st, v);
    } else if (eq_ci(p, "flex-direction")) {
        st->flex_dir = (find_ci(v, "column") != NULL) ? CF_FLEX_COLUMN : CF_FLEX_ROW;
    } else if (eq_ci(p, "flex-wrap")) {
        st->flex_wrap = (find_ci(v, "wrap") != NULL && find_ci(v, "nowrap") == NULL);
    } else if (eq_ci(p, "flex-grow") || eq_ci(p, "flex")) {
        int g = atoi(v);
        if (g >= 0 && g <= 12) st->flex_grow = g;
    } else if (eq_ci(p, "justify-content")) {
        if (find_ci(v, "space-between")) st->justify = CF_JUSTIFY_SPACE_BETWEEN;
        else if (find_ci(v, "space-around") || find_ci(v, "space-evenly")) st->justify = CF_JUSTIFY_SPACE_AROUND;
        else if (find_ci(v, "center")) st->justify = CF_JUSTIFY_CENTER;
        else if (find_ci(v, "end")) st->justify = CF_JUSTIFY_END;
        else st->justify = CF_JUSTIFY_START;
    } else if (eq_ci(p, "align-items")) {
        if (find_ci(v, "center")) st->align_items = CF_ALIGN_CENTER;
        else if (find_ci(v, "end")) st->align_items = CF_ALIGN_END;
        else if (find_ci(v, "start")) st->align_items = CF_ALIGN_START;
        else st->align_items = CF_ALIGN_STRETCH;
    } else if (eq_ci(p, "position")) {
        if (eq_ci(v, "relative")) st->position = CF_POS_RELATIVE;
        else if (eq_ci(v, "absolute")) st->position = CF_POS_ABSOLUTE;
        else if (eq_ci(v, "fixed")) st->position = CF_POS_FIXED;
        else if (eq_ci(v, "sticky")) st->position = CF_POS_STICKY;
        else st->position = CF_POS_STATIC;
    } else if (eq_ci(p, "top")) {
        st->has_top = true; st->top = atoi(v);
    } else if (eq_ci(p, "left")) {
        st->has_left = true; st->left = atoi(v);
    } else if (eq_ci(p, "right")) {
        st->has_right = true; st->right = atoi(v);
    } else if (eq_ci(p, "bottom")) {
        st->has_bottom = true; st->bottom = atoi(v);
    } else if (eq_ci(p, "z-index")) {
        st->z_index = atoi(v);
    } else if (eq_ci(p, "opacity")) {
        double op = atof(v);
        if (op < 0.0) op = 0.0;
        if (op > 1.0) op = 1.0;
        st->opacity = (uint8_t)(op * 255.0 + 0.5);
    } else if (eq_ci(p, "gap") || eq_ci(p, "grid-gap") || eq_ci(p, "column-gap")) {
        int px = atoi(v);
        if (px >= 0 && px <= 64) {
            st->gap = px;
            if (eq_ci(p, "gap") || eq_ci(p, "grid-gap")) st->row_gap = px;
        }
    } else if (eq_ci(p, "row-gap")) {
        int px = atoi(v);
        if (px >= 0 && px <= 64) st->row_gap = px;
    } else if (eq_ci(p, "font-size")) {
        int px = atoi(v);
        if (find_ci(v, "rem") || find_ci(v, "em")) px = (int)(atof(v) * 16.0);
        if (px >= 10 && px <= 48) {
            st->font_px = px;
            st->font_scale = px >= 24 ? 2 : 1;
        }
    } else if (eq_ci(p, "font-weight")) {
        if (find_ci(v, "bold") || atoi(v) >= 600) st->font_bold = true;
    } else if (eq_ci(p, "padding")) {
        int px = atoi(v);
        if (px >= 0 && px <= 48) st->padding = px;
    } else if (eq_ci(p, "margin-top") || eq_ci(p, "margin")) {
        if (find_ci(v, "auto") != NULL) st->margin_auto_x = true;
        int px = atoi(v);
        if (px >= 0 && px <= 48) st->margin_top = px;
    } else if (eq_ci(p, "margin-bottom")) {
        int px = atoi(v);
        if (px >= 0 && px <= 48) st->margin_bottom = px;
    } else if (eq_ci(p, "max-width") || eq_ci(p, "width")) {
        int px = parse_css_len_px(v);
        if (px >= 120 && px <= 1240) st->max_width = px;
    } else if (eq_ci(p, "min-height") || eq_ci(p, "height")) {
        int px = parse_css_len_px(v);
        if (px >= 20 && px <= 600) st->min_height = px;
    } else if (eq_ci(p, "border-radius")) {
        int px = atoi(v);
        if (px >= 0 && px <= 24) st->border_radius = px;
    } else if (eq_ci(p, "text-align")) {
        st->text_center = eq_ci(v, "center");
    }
}

static void parse_decl_block(CfDomDocument *doc, CfComputedStyle *st, const char *decls)
{
    const char *p = decls;
    while (*p) {
        const char *semi = strchr(p, ';');
        size_t len = semi ? (size_t)(semi - p) : strlen(p);
        char item[192];
        if (len >= sizeof(item)) len = sizeof(item) - 1;
        memcpy(item, p, len);
        item[len] = '\0';
        char *colon = strchr(item, ':');
        if (colon) {
            *colon = '\0';
            apply_decl_to_style(doc, st, item, colon + 1);
        }
        if (!semi) break;
        p = semi + 1;
    }
}

static void parse_media_condition(const char *cond, CfMediaQuery *out)
{
    memset(out, 0, sizeof(*out));
    if (!cond) return;
    const char *minw = find_ci(cond, "min-width");
    if (minw) {
        const char *c = strchr(minw, ':');
        if (c) out->min_width = atoi(c + 1);
    }
    const char *maxw = find_ci(cond, "max-width");
    if (maxw) {
        const char *c = strchr(maxw, ':');
        if (c) out->max_width = atoi(c + 1);
    }
    const char *pcs = find_ci(cond, "prefers-color-scheme");
    if (pcs) {
        if (find_ci(pcs, "dark")) out->color_scheme = 1;
        else if (find_ci(pcs, "light")) out->color_scheme = 2;
    }
}

bool cf_dom_media_matches(const CfMediaQuery *mq, int32_t viewport_w, bool dark_mode)
{
    if (!mq) return true;
    if (mq->min_width > 0 && viewport_w < mq->min_width) return false;
    if (mq->max_width > 0 && viewport_w > mq->max_width) return false;
    if (mq->color_scheme == 1 && !dark_mode) return false;
    if (mq->color_scheme == 2 && dark_mode) return false;
    return true;
}

static int32_t compute_selector_specificity(const char *sel)
{
    int32_t spec = 0;
    const char *p = sel;
    while (*p) {
        if (*p == '#') { spec += 100; ++p; while (*p && (isalnum((unsigned char)*p) || *p == '-' || *p == '_')) ++p; }
        else if (*p == '.' || *p == '[' || *p == ':') {
            spec += 10;
            if (*p == '[') { while (*p && *p != ']') ++p; if (*p == ']') ++p; }
            else { ++p; while (*p && (isalnum((unsigned char)*p) || *p == '-' || *p == '_')) ++p; }
        } else if (isalpha((unsigned char)*p)) {
            spec += 1;
            while (*p && (isalnum((unsigned char)*p) || *p == '-' || *p == '_')) ++p;
        } else {
            ++p;
        }
    }
    return spec;
}

static void parse_css_rules_with_media(CfDomDocument *doc, const char *css, const CfMediaQuery *active_mq, int32_t scope_root)
{
    if (!doc || !css) return;
    const char *p = css;
    while (*p) {
        while (*p && isspace((unsigned char)*p)) ++p;
        if (!*p) break;
        if (p[0] == '/' && p[1] == '*') {
            const char *endc = strstr(p + 2, "*/");
            if (!endc) break;
            p = endc + 2;
            continue;
        }
        if (*p == '@') {
            const char *br = strchr(p, '{');
            const char *sc = strchr(p, ';');
            if (sc && (!br || sc < br)) { p = sc + 1; continue; }
            if (br) {
                int depth = 1;
                const char *q = br + 1;
                while (*q && depth > 0) {
                    if (*q == '{') depth++;
                    else if (*q == '}') depth--;
                    ++q;
                }
                if (starts_ci(p, "@media")) {
                    char cond[160];
                    size_t clen = (size_t)(br - (p + 6));
                    if (clen >= sizeof(cond)) clen = sizeof(cond) - 1;
                    memcpy(cond, p + 6, clen);
                    cond[clen] = '\0';
                    CfMediaQuery mq;
                    parse_media_condition(cond, &mq);

                    size_t inner_len = (q > br + 1) ? (size_t)((q - 1) - (br + 1)) : 0;
                    char *inner = (char *)malloc(inner_len + 1);
                    if (inner) {
                        memcpy(inner, br + 1, inner_len);
                        inner[inner_len] = '\0';
                        parse_css_rules_with_media(doc, inner, &mq, scope_root);
                        free(inner);
                    }
                }
                p = q;
                continue;
            }
            break;
        }
        const char *brace = strchr(p, '{');
        if (!brace) break;
        const char *close = strchr(brace + 1, '}');
        if (!close) break;

        char sel_group[256];
        size_t slen = (size_t)(brace - p);
        if (slen >= sizeof(sel_group)) slen = sizeof(sel_group) - 1;
        memcpy(sel_group, p, slen);
        sel_group[slen] = '\0';

        char body[1024];
        size_t blen = (size_t)(close - (brace + 1));
        if (blen >= sizeof(body)) blen = sizeof(body) - 1;
        memcpy(body, brace + 1, blen);
        body[blen] = '\0';

        char *sp = sel_group;
        while (*sp) {
            char *comma = strchr(sp, ',');
            if (comma) *comma = '\0';
            trim_inplace(sp);
            if (*sp) {
                CfComputedStyle st;
                memset(&st, 0, sizeof(st));
                st.opacity = 255;
                parse_decl_block(doc, &st, body);
                if (strcmp(sp, ":root") != 0 && doc->css_rule_count < CF_DOM_MAX_CSS_RULES) {
                    CfCssRule *rule = &doc->css_rules[doc->css_rule_count++];
                    snprintf(rule->selector, sizeof(rule->selector), "%.95s", sp);
                    rule->specificity = compute_selector_specificity(sp);
                    rule->scope_root = scope_root;
                    if (active_mq) rule->media = *active_mq;
                    else memset(&rule->media, 0, sizeof(rule->media));
                    rule->style = st;
                }
            }
            if (!comma) break;
            sp = comma + 1;
        }
        p = close + 1;
    }
}

void cf_dom_init(CfDomDocument *doc)
{
    if (!doc) return;
    CfTextWidthFn wfn = doc->text_width_fn;
    CfTextHeightFn hfn = doc->text_height_fn;
    void *user = doc->text_measure_user;
    memset(doc, 0, sizeof(*doc));
    doc->head_node = -1;
    doc->body_node = -1;
    doc->focused_node = -1;
    doc->page_bg_rgb = 0x0B1120u;
    doc->page_fg_rgb = 0xF8FAFCu;
    doc->last_viewport_w = 1200;
    doc->dark_mode = true;
    doc->text_width_fn = wfn;
    doc->text_height_fn = hfn;
    doc->text_measure_user = user;
    cf_image_pool_init(&doc->images);
}

void cf_dom_set_text_measurer(CfDomDocument *doc, CfTextWidthFn wfn, CfTextHeightFn hfn, void *user)
{
    if (!doc) return;
    doc->text_width_fn = wfn;
    doc->text_height_fn = hfn;
    doc->text_measure_user = user;
}

void cf_dom_reset(CfDomDocument *doc)
{
    if (!doc) return;
    for (size_t i = 0; i < doc->node_count; ++i) {
        free(doc->nodes[i].text);
        free(doc->nodes[i].value);
    }
    for (size_t i = 0; i < doc->script_count; ++i) {
        free(doc->scripts[i].code);
    }
    cf_image_pool_clear(&doc->images);
    cf_dom_init(doc);
}

void cf_dom_destroy(CfDomDocument *doc)
{
    if (!doc) return;
    doc->text_width_fn = NULL;
    doc->text_height_fn = NULL;
    doc->text_measure_user = NULL;
    cf_dom_reset(doc);
}

void cf_dom_set_data_attr(CfDomDocument *doc, int32_t node_idx, const char *key, const char *val)
{
    if (!doc || node_idx < 0 || (size_t)node_idx >= doc->node_count || !key || !key[0]) return;
    CfDomNode *n = &doc->nodes[node_idx];
    for (uint8_t i = 0; i < n->data_attr_count; ++i) {
        if (eq_ci(n->data_attrs[i].key, key)) {
            copy_str(n->data_attrs[i].value, sizeof(n->data_attrs[i].value), val ? val : "");
            return;
        }
    }
    if (n->data_attr_count < CF_DOM_MAX_DATA_ATTRS) {
        CfDomDataAttr *a = &n->data_attrs[n->data_attr_count++];
        copy_str(a->key, sizeof(a->key), key);
        copy_str(a->value, sizeof(a->value), val ? val : "");
    }
}

const char *cf_dom_get_data_attr(const CfDomDocument *doc, int32_t node_idx, const char *key)
{
    if (!doc || node_idx < 0 || (size_t)node_idx >= doc->node_count || !key || !key[0]) return NULL;
    const CfDomNode *n = &doc->nodes[node_idx];
    for (uint8_t i = 0; i < n->data_attr_count; ++i) {
        if (eq_ci(n->data_attrs[i].key, key)) return n->data_attrs[i].value;
    }
    return NULL;
}

int32_t cf_dom_create_element(CfDomDocument *doc, const char *tag, int32_t parent)
{
    if (!doc || doc->node_count >= CF_DOM_MAX_NODES) return -1;
    int32_t idx = (int32_t)doc->node_count++;
    CfDomNode *n = &doc->nodes[idx];
    memset(n, 0, sizeof(*n));
    n->id_num = idx;
    n->parent = parent;
    n->first_child = -1;
    n->next_sibling = -1;
    n->shadow_root = -1;
    n->shadow_host = -1;
    n->image_index = -1;
    n->media_index = -1;
    n->style.opacity = 255;
    for (size_t i = 0; tag && tag[i] && i + 1 < sizeof(n->tag); ++i) {
        n->tag[i] = (char)tolower((unsigned char)tag[i]);
    }

    if (parent >= 0 && (size_t)parent < doc->node_count) {
        CfDomNode *p = &doc->nodes[parent];
        if (p->first_child < 0) {
            p->first_child = idx;
        } else {
            int32_t cur = p->first_child;
            while (doc->nodes[cur].next_sibling >= 0) cur = doc->nodes[cur].next_sibling;
            doc->nodes[cur].next_sibling = idx;
        }
        cf_dom_record_mutation(doc, CF_MUT_CHILD_LIST, parent, NULL);
    }

    if (eq_ci(n->tag, "button") || eq_ci(n->tag, "a") || eq_ci(n->tag, "audio") || eq_ci(n->tag, "video")) {
        n->clickable = true;
    }
    if (eq_ci(n->tag, "input") || eq_ci(n->tag, "textarea") || eq_ci(n->tag, "select")) {
        n->clickable = true;
        n->focusable = true;
    }
    if (eq_ci(n->tag, "head") && doc->head_node < 0) doc->head_node = idx;
    if (eq_ci(n->tag, "body") && doc->body_node < 0) doc->body_node = idx;
    return idx;
}

int32_t cf_dom_attach_shadow(CfDomDocument *doc, int32_t host_idx, bool closed)
{
    if (!doc || host_idx < 0 || (size_t)host_idx >= doc->node_count) return -1;
    if (doc->nodes[host_idx].shadow_root >= 0) return doc->nodes[host_idx].shadow_root;
    int32_t sr = cf_dom_create_element(doc, "#shadow-root", -1);
    if (sr < 0) return -1;
    doc->nodes[sr].is_shadow_root = true;
    doc->nodes[sr].shadow_host = host_idx;
    doc->nodes[sr].shadow_closed = closed;
    doc->nodes[host_idx].shadow_root = sr;
    doc->nodes[host_idx].shadow_closed = closed;
    return sr;
}

static void detach_from_parent(CfDomDocument *doc, int32_t idx)
{
    if (!doc || idx < 0 || (size_t)idx >= doc->node_count) return;
    int32_t par = doc->nodes[idx].parent;
    if (par < 0 || (size_t)par >= doc->node_count) return;
    CfDomNode *p = &doc->nodes[par];
    if (p->first_child == idx) {
        p->first_child = doc->nodes[idx].next_sibling;
    } else {
        int32_t cur = p->first_child;
        while (cur >= 0 && doc->nodes[cur].next_sibling != idx) cur = doc->nodes[cur].next_sibling;
        if (cur >= 0) doc->nodes[cur].next_sibling = doc->nodes[idx].next_sibling;
    }
    doc->nodes[idx].parent = -1;
    doc->nodes[idx].next_sibling = -1;
}

void cf_dom_append_child(CfDomDocument *doc, int32_t parent_idx, int32_t child_idx)
{
    if (!doc || parent_idx < 0 || child_idx < 0 || parent_idx == child_idx ||
        (size_t)parent_idx >= doc->node_count || (size_t)child_idx >= doc->node_count) return;
    detach_from_parent(doc, child_idx);
    doc->nodes[child_idx].parent = parent_idx;
    CfDomNode *p = &doc->nodes[parent_idx];
    if (p->first_child < 0) {
        p->first_child = child_idx;
    } else {
        int32_t cur = p->first_child;
        while (doc->nodes[cur].next_sibling >= 0) cur = doc->nodes[cur].next_sibling;
        doc->nodes[cur].next_sibling = child_idx;
    }
    cf_dom_record_mutation(doc, CF_MUT_CHILD_LIST, parent_idx, NULL);
}

void cf_dom_insert_before(CfDomDocument *doc, int32_t parent_idx, int32_t new_child, int32_t ref_child)
{
    if (!doc || parent_idx < 0 || new_child < 0 || parent_idx == new_child ||
        (size_t)parent_idx >= doc->node_count || (size_t)new_child >= doc->node_count) return;
    if (ref_child < 0) {
        cf_dom_append_child(doc, parent_idx, new_child);
        return;
    }
    detach_from_parent(doc, new_child);
    doc->nodes[new_child].parent = parent_idx;
    CfDomNode *p = &doc->nodes[parent_idx];
    if (p->first_child == ref_child) {
        doc->nodes[new_child].next_sibling = ref_child;
        p->first_child = new_child;
    } else {
        int32_t cur = p->first_child;
        while (cur >= 0 && doc->nodes[cur].next_sibling != ref_child) cur = doc->nodes[cur].next_sibling;
        if (cur >= 0) {
            doc->nodes[new_child].next_sibling = ref_child;
            doc->nodes[cur].next_sibling = new_child;
        } else {
            cf_dom_append_child(doc, parent_idx, new_child);
            return;
        }
    }
    cf_dom_record_mutation(doc, CF_MUT_CHILD_LIST, parent_idx, NULL);
}

static void collect_ordered_rec(const CfDomDocument *doc, int32_t idx, char *out, size_t *pos, size_t cap, int depth)
{
    if (!doc || idx < 0 || (size_t)idx >= doc->node_count || depth > 24 || *pos + 4 >= cap) return;
    const CfDomNode *n = &doc->nodes[idx];
    if (n->style.display == CF_DISPLAY_NONE) return;
    if (eq_ci(n->tag, "br")) {
        if (*pos > 0 && out[*pos - 1] != ' ' && *pos + 2 < cap) out[(*pos)++] = ' ';
        out[*pos] = '\0';
        return;
    }
    if (n->text && n->text[0]) {
        const char *t = n->text;
        bool punct = (t[0] == '.' || t[0] == ',' || t[0] == ';' || t[0] == ':' ||
                      t[0] == '!' || t[0] == '?' || t[0] == ')' || t[0] == ']');
        if (*pos > 0 && out[*pos - 1] != ' ' && !punct && *pos + 2 < cap) {
            out[(*pos)++] = ' ';
        }
        size_t len = strlen(t);
        if (*pos + len >= cap - 1) len = (cap - 1) - *pos;
        memcpy(out + *pos, t, len);
        *pos += len;
        out[*pos] = '\0';
    }
    int32_t c = (n->shadow_root >= 0) ? doc->nodes[n->shadow_root].first_child : n->first_child;
    while (c >= 0 && *pos + 4 < cap) {
        collect_ordered_rec(doc, c, out, pos, cap, depth + 1);
        c = doc->nodes[c].next_sibling;
    }
}

size_t cf_dom_collect_text_ordered(const CfDomDocument *doc, int32_t node_idx, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    size_t pos = 0;
    collect_ordered_rec(doc, node_idx, out, &pos, cap, 0);
    return pos;
}

bool cf_dom_cycle_select(CfDomDocument *doc, int32_t node_idx)
{
    if (!doc || node_idx < 0 || (size_t)node_idx >= doc->node_count) return false;
    CfDomNode *n = &doc->nodes[node_idx];
    if (!eq_ci(n->tag, "select") || n->select_option_count == 0) return false;
    n->select_selected = (uint8_t)((n->select_selected + 1u) % n->select_option_count);
    cf_dom_set_value(doc, node_idx, n->select_values[n->select_selected]);
    cf_dom_set_text(doc, node_idx, n->select_options[n->select_selected]);
    return true;
}

void cf_dom_remove_node(CfDomDocument *doc, int32_t node_idx)
{
    if (!doc || node_idx <= 0 || (size_t)node_idx >= doc->node_count) return;
    int32_t par = doc->nodes[node_idx].parent;
    detach_from_parent(doc, node_idx);
    doc->nodes[node_idx].visible = false;
    doc->nodes[node_idx].style.display = CF_DISPLAY_NONE;
    if (par >= 0) cf_dom_record_mutation(doc, CF_MUT_CHILD_LIST, par, NULL);
}

void cf_dom_set_text(CfDomDocument *doc, int32_t node_idx, const char *text)
{
    if (!doc || node_idx < 0 || (size_t)node_idx >= doc->node_count) return;
    CfDomNode *n = &doc->nodes[node_idx];
    size_t len = text ? strlen(text) : 0;
    if (len + 1 > n->text_cap) {
        size_t new_cap = len + 64;
        char *nb = (char *)realloc(n->text, new_cap);
        if (!nb) return;
        n->text = nb;
        n->text_cap = new_cap;
    }
    if (text) memcpy(n->text, text, len + 1);
    else if (n->text) n->text[0] = '\0';
    cf_dom_record_mutation(doc, CF_MUT_CHAR_DATA, node_idx, NULL);
}

static void append_text(CfDomDocument *doc, int32_t node_idx, const char *chunk)
{
    if (!doc || node_idx < 0 || !chunk || !*chunk) return;
    CfDomNode *n = &doc->nodes[node_idx];
    size_t old_len = n->text ? strlen(n->text) : 0;
    size_t add_len = strlen(chunk);
    if (old_len + add_len + 2 > n->text_cap) {
        size_t new_cap = old_len + add_len + 128;
        char *nb = (char *)realloc(n->text, new_cap);
        if (!nb) return;
        n->text = nb;
        n->text_cap = new_cap;
    }
    if (old_len > 0 && n->text[old_len - 1] != ' ' && chunk[0] != ' ') {
        n->text[old_len++] = ' ';
    }
    memcpy(n->text + old_len, chunk, add_len + 1);
}

void cf_dom_set_value(CfDomDocument *doc, int32_t node_idx, const char *val)
{
    if (!doc || node_idx < 0 || (size_t)node_idx >= doc->node_count) return;
    CfDomNode *n = &doc->nodes[node_idx];
    size_t len = val ? strlen(val) : 0;
    if (len + 1 > n->value_cap) {
        size_t new_cap = len + 64;
        char *nb = (char *)realloc(n->value, new_cap);
        if (!nb) return;
        n->value = nb;
        n->value_cap = new_cap;
    }
    if (val) memcpy(n->value, val, len + 1);
    else if (n->value) n->value[0] = '\0';
    cf_dom_record_mutation(doc, CF_MUT_ATTRIBUTES, node_idx, "value");
}

void cf_dom_apply_style_prop(CfDomDocument *doc, int32_t node_idx, const char *prop, const char *val)
{
    if (!doc || node_idx < 0 || (size_t)node_idx >= doc->node_count) return;
    apply_decl_to_style(doc, &doc->nodes[node_idx].style, prop, val);
    cf_dom_record_mutation(doc, CF_MUT_ATTRIBUTES, node_idx, "style");
}

bool cf_dom_node_has_class(const CfDomNode *n, const char *cls)
{
    if (!n || !n->class_name[0] || !cls || !*cls) return false;
    size_t clen = strlen(cls);
    const char *p = n->class_name;
    while (*p) {
        while (*p && isspace((unsigned char)*p)) ++p;
        const char *start = p;
        while (*p && !isspace((unsigned char)*p)) ++p;
        if ((size_t)(p - start) == clen && strncmp(start, cls, clen) == 0) return true;
    }
    return false;
}

void cf_dom_node_add_class(CfDomDocument *doc, int32_t node_idx, const char *cls)
{
    if (!doc || node_idx < 0 || (size_t)node_idx >= doc->node_count || !cls || !cls[0]) return;
    CfDomNode *n = &doc->nodes[node_idx];
    if (cf_dom_node_has_class(n, cls)) return;
    size_t cur = strlen(n->class_name);
    snprintf(n->class_name + cur, sizeof(n->class_name) - cur, "%s%s", cur > 0 ? " " : "", cls);
    cf_dom_recompute_styles(doc);
    cf_dom_record_mutation(doc, CF_MUT_ATTRIBUTES, node_idx, "class");
}

void cf_dom_node_remove_class(CfDomDocument *doc, int32_t node_idx, const char *cls)
{
    if (!doc || node_idx < 0 || (size_t)node_idx >= doc->node_count || !cls || !cls[0]) return;
    CfDomNode *n = &doc->nodes[node_idx];
    char out[128];
    out[0] = '\0';
    size_t clen = strlen(cls);
    const char *p = n->class_name;
    while (*p) {
        while (*p && isspace((unsigned char)*p)) ++p;
        const char *start = p;
        while (*p && !isspace((unsigned char)*p)) ++p;
        size_t wlen = (size_t)(p - start);
        if (wlen > 0 && !(wlen == clen && strncmp(start, cls, clen) == 0)) {
            size_t o = strlen(out);
            if (o + wlen + 2 < sizeof(out)) {
                if (o > 0) out[o++] = ' ';
                memcpy(out + o, start, wlen);
                out[o + wlen] = '\0';
            }
        }
    }
    copy_str(n->class_name, sizeof(n->class_name), out);
    cf_dom_recompute_styles(doc);
    cf_dom_record_mutation(doc, CF_MUT_ATTRIBUTES, node_idx, "class");
}

static const char *get_node_attr_raw(const CfDomDocument *doc, int32_t idx, const char *name)
{
    const CfDomNode *n = &doc->nodes[idx];
    if (eq_ci(name, "id")) return n->id[0] ? n->id : NULL;
    if (eq_ci(name, "class")) return n->class_name[0] ? n->class_name : NULL;
    if (eq_ci(name, "href")) return n->href[0] ? n->href : NULL;
    if (eq_ci(name, "src")) return n->src[0] ? n->src : NULL;
    if (eq_ci(name, "type")) return n->type[0] ? n->type : NULL;
    if (eq_ci(name, "name")) return n->name[0] ? n->name : NULL;
    if (eq_ci(name, "disabled")) return n->disabled ? "" : NULL;
    if (eq_ci(name, "checked")) return n->checked ? "" : NULL;
    if (strncmp(name, "data-", 5) == 0) return cf_dom_get_data_attr(doc, idx, name + 5);
    return NULL;
}

static bool match_compound_selector(const CfDomDocument *doc, int32_t idx, const char *sel);

static bool match_attr_selector(const CfDomDocument *doc, int32_t idx, const char *expr)
{
    char buf[96];
    copy_str(buf, sizeof(buf), expr);
    char *eq = strchr(buf, '=');
    if (!eq) {
        trim_inplace(buf);
        return get_node_attr_raw(doc, idx, buf) != NULL;
    }
    char op = '=';
    char *k_end = eq;
    if (eq > buf && (eq[-1] == '^' || eq[-1] == '*' || eq[-1] == '$')) {
        op = eq[-1];
        k_end = eq - 1;
    }
    *k_end = '\0';
    char *val = eq + 1;
    trim_inplace(buf);
    trim_inplace(val);
    size_t vl = strlen(val);
    if (vl >= 2 && ((val[0] == '"' && val[vl - 1] == '"') || (val[0] == '\'' && val[vl - 1] == '\''))) {
        val[vl - 1] = '\0';
        val++;
    }
    const char *actual = get_node_attr_raw(doc, idx, buf);
    if (!actual) return false;
    if (op == '=') return strcmp(actual, val) == 0;
    if (op == '^') return strncmp(actual, val, strlen(val)) == 0;
    if (op == '*') return strstr(actual, val) != NULL;
    if (op == '$') {
        size_t al = strlen(actual), wl = strlen(val);
        return al >= wl && strcmp(actual + al - wl, val) == 0;
    }
    return false;
}

static bool match_compound_selector(const CfDomDocument *doc, int32_t idx, const char *sel)
{
    if (!doc || idx < 0 || (size_t)idx >= doc->node_count || !sel || !sel[0]) return false;
    const CfDomNode *n = &doc->nodes[idx];
    const char *p = sel;

    if (*p == '*') { ++p; }
    else if (isalpha((unsigned char)*p)) {
        const char *t0 = p;
        while (*p && (isalnum((unsigned char)*p) || *p == '-' || *p == '_')) ++p;
        char tag[24];
        size_t tl = (size_t)(p - t0);
        if (tl >= sizeof(tag)) tl = sizeof(tag) - 1;
        memcpy(tag, t0, tl); tag[tl] = '\0';
        if (!eq_ci(n->tag, tag)) return false;
    }

    while (*p) {
        if (*p == '#') {
            ++p;
            const char *s0 = p;
            while (*p && (isalnum((unsigned char)*p) || *p == '-' || *p == '_')) ++p;
            char id[64];
            size_t l = (size_t)(p - s0);
            if (l >= sizeof(id)) l = sizeof(id) - 1;
            memcpy(id, s0, l); id[l] = '\0';
            if (strcmp(n->id, id) != 0) return false;
        } else if (*p == '.') {
            ++p;
            const char *s0 = p;
            while (*p && (isalnum((unsigned char)*p) || *p == '-' || *p == '_')) ++p;
            char cls[64];
            size_t l = (size_t)(p - s0);
            if (l >= sizeof(cls)) l = sizeof(cls) - 1;
            memcpy(cls, s0, l); cls[l] = '\0';
            if (!cf_dom_node_has_class(n, cls)) return false;
        } else if (*p == '[') {
            ++p;
            const char *br = strchr(p, ']');
            if (!br) return false;
            char expr[96];
            size_t l = (size_t)(br - p);
            if (l >= sizeof(expr)) l = sizeof(expr) - 1;
            memcpy(expr, p, l); expr[l] = '\0';
            if (!match_attr_selector(doc, idx, expr)) return false;
            p = br + 1;
        } else if (*p == ':') {
            ++p;
            if (starts_ci(p, "not(")) {
                const char *cl = strchr(p + 4, ')');
                if (!cl) return false;
                char inner[64];
                size_t l = (size_t)(cl - (p + 4));
                if (l >= sizeof(inner)) l = sizeof(inner) - 1;
                memcpy(inner, p + 4, l); inner[l] = '\0';
                if (match_compound_selector(doc, idx, inner)) return false;
                p = cl + 1;
            } else {
                const char *s0 = p;
                while (*p && (isalnum((unsigned char)*p) || *p == '-')) ++p;
                char ps[32];
                size_t l = (size_t)(p - s0);
                if (l >= sizeof(ps)) l = sizeof(ps) - 1;
                memcpy(ps, s0, l); ps[l] = '\0';
                if (eq_ci(ps, "checked")) { if (!n->checked) return false; }
                else if (eq_ci(ps, "disabled")) { if (!n->disabled) return false; }
                else if (eq_ci(ps, "focus")) { if (doc->focused_node != idx) return false; }
                else if (eq_ci(ps, "first-child")) {
                    if (n->parent < 0 || doc->nodes[n->parent].first_child != idx) return false;
                } else if (eq_ci(ps, "last-child")) {
                    if (n->next_sibling >= 0) return false;
                } else if (eq_ci(ps, "host")) {
                    if (n->shadow_root < 0) return false;
                }
            }
        } else {
            return false;
        }
    }
    return true;
}

static bool match_selector_in_doc(const CfDomDocument *doc, int32_t node_idx, const char *sel)
{
    if (!doc || node_idx < 0 || (size_t)node_idx >= doc->node_count || !sel || !sel[0]) return false;
    char copy[128];
    copy_str(copy, sizeof(copy), sel);
    trim_inplace(copy);

    /* Combinador filho direto: "parent > child" */
    char *gt = strrchr(copy, '>');
    if (gt && gt > copy) {
        *gt = '\0';
        char *child_sel = gt + 1;
        trim_inplace(copy);
        trim_inplace(child_sel);
        if (!match_compound_selector(doc, node_idx, child_sel)) return false;
        int32_t par = doc->nodes[node_idx].parent;
        return par >= 0 && match_selector_in_doc(doc, par, copy);
    }

    /* Combinador descendente: "anc desc" (ignorando espacos dentro de []) */
    char *last_sp = NULL;
    int in_br = 0;
    for (char *q = copy; *q; ++q) {
        if (*q == '[') in_br++;
        else if (*q == ']' && in_br > 0) in_br--;
        else if (in_br == 0 && isspace((unsigned char)*q)) last_sp = q;
    }
    if (last_sp && last_sp > copy) {
        *last_sp = '\0';
        char *child_sel = last_sp + 1;
        trim_inplace(copy);
        trim_inplace(child_sel);
        if (!match_compound_selector(doc, node_idx, child_sel)) return false;
        int32_t cur = doc->nodes[node_idx].parent;
        while (cur >= 0 && (size_t)cur < doc->node_count) {
            if (match_selector_in_doc(doc, cur, copy)) return true;
            cur = doc->nodes[cur].parent;
        }
        return false;
    }

    return match_compound_selector(doc, node_idx, copy);
}

static int32_t find_node_scope_root(const CfDomDocument *doc, int32_t idx)
{
    int32_t cur = idx;
    while (cur >= 0 && (size_t)cur < doc->node_count) {
        if (doc->nodes[cur].is_shadow_root) return cur;
        cur = doc->nodes[cur].parent;
    }
    return -1; /* documento principal */
}

static bool is_inside_root(const CfDomDocument *doc, int32_t idx, int32_t root_idx)
{
    if (root_idx < 0) return find_node_scope_root(doc, idx) < 0;
    int32_t cur = idx;
    while (cur >= 0 && (size_t)cur < doc->node_count) {
        if (cur == root_idx) return true;
        cur = doc->nodes[cur].parent;
    }
    return false;
}

bool cf_dom_matches(const CfDomDocument *doc, int32_t node_idx, const char *selector)
{
    return match_selector_in_doc(doc, node_idx, selector);
}

int32_t cf_dom_closest(const CfDomDocument *doc, int32_t node_idx, const char *selector)
{
    if (!doc || !selector || !*selector) return -1;
    int32_t cur = node_idx;
    while (cur >= 0 && (size_t)cur < doc->node_count) {
        if (match_selector_in_doc(doc, cur, selector)) return cur;
        cur = doc->nodes[cur].parent;
    }
    return -1;
}

int32_t cf_dom_get_by_id_in_root(const CfDomDocument *doc, int32_t root_idx, const char *id)
{
    if (!doc || !id || !*id) return -1;
    for (size_t i = 0; i < doc->node_count; ++i) {
        if (strcmp(doc->nodes[i].id, id) == 0 && is_inside_root(doc, (int32_t)i, root_idx)) {
            return (int32_t)i;
        }
    }
    return -1;
}

int32_t cf_dom_get_by_id(const CfDomDocument *doc, const char *id)
{
    return cf_dom_get_by_id_in_root(doc, -1, id);
}

int32_t cf_dom_query_selector_in_root(const CfDomDocument *doc, int32_t root_idx, const char *selector)
{
    if (!doc || !selector || !*selector) return -1;
    for (size_t i = 0; i < doc->node_count; ++i) {
        if ((int32_t)i == root_idx) continue;
        if (is_inside_root(doc, (int32_t)i, root_idx) && match_selector_in_doc(doc, (int32_t)i, selector)) {
            return (int32_t)i;
        }
    }
    return -1;
}

int32_t cf_dom_query_selector(const CfDomDocument *doc, const char *selector)
{
    return cf_dom_query_selector_in_root(doc, -1, selector);
}

size_t cf_dom_query_selector_all_in_root(const CfDomDocument *doc, int32_t root_idx, const char *selector,
                                         int32_t *out_indices, size_t max_out)
{
    if (!doc || !selector || !out_indices || max_out == 0) return 0;
    size_t n = 0;
    for (size_t i = 0; i < doc->node_count && n < max_out; ++i) {
        if ((int32_t)i == root_idx) continue;
        if (is_inside_root(doc, (int32_t)i, root_idx) && match_selector_in_doc(doc, (int32_t)i, selector)) {
            out_indices[n++] = (int32_t)i;
        }
    }
    return n;
}

size_t cf_dom_query_selector_all(const CfDomDocument *doc, const char *selector,
                                 int32_t *out_indices, size_t max_out)
{
    return cf_dom_query_selector_all_in_root(doc, -1, selector, out_indices, max_out);
}

static bool is_void_tag(const char *tag)
{
    return eq_ci(tag, "br") || eq_ci(tag, "hr") || eq_ci(tag, "img") ||
           eq_ci(tag, "input") || eq_ci(tag, "meta") || eq_ci(tag, "link") ||
           eq_ci(tag, "source");
}

static bool extract_attr_value(const char *attrs, const char *target_key, char *out, size_t cap)
{
    if (!attrs || !target_key || !out || cap == 0) return false;
    out[0] = '\0';
    const char *p = attrs;
    while (*p) {
        while (*p && isspace((unsigned char)*p)) ++p;
        if (!*p || *p == '/' || *p == '>') break;
        const char *k0 = p;
        while (*p && !isspace((unsigned char)*p) && *p != '=' && *p != '>' && *p != '/') ++p;
        char key[32];
        size_t klen = (size_t)(p - k0);
        if (klen >= sizeof(key)) klen = sizeof(key) - 1;
        memcpy(key, k0, klen);
        key[klen] = '\0';

        while (*p && isspace((unsigned char)*p)) ++p;
        char val[512];
        val[0] = '\0';
        if (*p == '=') {
            ++p;
            while (*p && isspace((unsigned char)*p)) ++p;
            if (*p == '"' || *p == '\'') {
                char q = *p++;
                const char *v0 = p;
                while (*p && *p != q) ++p;
                size_t vlen = (size_t)(p - v0);
                if (vlen >= sizeof(val)) vlen = sizeof(val) - 1;
                memcpy(val, v0, vlen);
                val[vlen] = '\0';
                if (*p == q) ++p;
            } else {
                const char *v0 = p;
                while (*p && !isspace((unsigned char)*p) && *p != '>') ++p;
                size_t vlen = (size_t)(p - v0);
                if (vlen >= sizeof(val)) vlen = sizeof(val) - 1;
                memcpy(val, v0, vlen);
                val[vlen] = '\0';
            }
        }
        if (eq_ci(key, target_key)) {
            decode_html_entities(val, out, cap);
            return true;
        }
    }
    return false;
}

static void parse_attributes(CfDomDocument *doc, int32_t node_idx, const char *attrs)
{
    CfDomNode *node = &doc->nodes[node_idx];
    const char *p = attrs;
    while (*p) {
        while (*p && isspace((unsigned char)*p)) ++p;
        if (!*p || *p == '/' || *p == '>') break;
        const char *k0 = p;
        while (*p && !isspace((unsigned char)*p) && *p != '=' && *p != '>' && *p != '/') ++p;
        char key[40];
        size_t klen = (size_t)(p - k0);
        if (klen >= sizeof(key)) klen = sizeof(key) - 1;
        memcpy(key, k0, klen);
        key[klen] = '\0';

        while (*p && isspace((unsigned char)*p)) ++p;
        char val[512];
        val[0] = '\0';
        if (*p == '=') {
            ++p;
            while (*p && isspace((unsigned char)*p)) ++p;
            if (*p == '"' || *p == '\'') {
                char q = *p++;
                const char *v0 = p;
                while (*p && *p != q) ++p;
                size_t vlen = (size_t)(p - v0);
                if (vlen >= sizeof(val)) vlen = sizeof(val) - 1;
                memcpy(val, v0, vlen);
                val[vlen] = '\0';
                if (*p == q) ++p;
            } else {
                const char *v0 = p;
                while (*p && !isspace((unsigned char)*p) && *p != '>') ++p;
                size_t vlen = (size_t)(p - v0);
                if (vlen >= sizeof(val)) vlen = sizeof(val) - 1;
                memcpy(val, v0, vlen);
                val[vlen] = '\0';
            }
        }
        char dec[512];
        decode_html_entities(val, dec, sizeof(dec));
        if (eq_ci(key, "id")) copy_str(node->id, sizeof(node->id), dec);
        else if (eq_ci(key, "class")) copy_str(node->class_name, sizeof(node->class_name), dec);
        else if (eq_ci(key, "href")) copy_str(node->href, sizeof(node->href), dec);
        else if (eq_ci(key, "src")) copy_str(node->src, sizeof(node->src), dec);
        else if (eq_ci(key, "alt")) copy_str(node->alt, sizeof(node->alt), dec);
        else if (eq_ci(key, "action")) copy_str(node->action, sizeof(node->action), dec);
        else if (eq_ci(key, "method")) copy_str(node->method, sizeof(node->method), dec);
        else if (eq_ci(key, "enctype")) copy_str(node->enctype, sizeof(node->enctype), dec);
        else if (eq_ci(key, "type")) copy_str(node->type, sizeof(node->type), dec);
        else if (eq_ci(key, "name")) copy_str(node->name, sizeof(node->name), dec);
        else if (eq_ci(key, "placeholder")) copy_str(node->placeholder, sizeof(node->placeholder), dec);
        else if (eq_ci(key, "style")) copy_str(node->inline_style, sizeof(node->inline_style), dec);
        else if (eq_ci(key, "checked")) node->checked = true;
        else if (eq_ci(key, "disabled")) node->disabled = true;
        else if (eq_ci(key, "hidden")) node->hidden_attr = true;
        else if (eq_ci(key, "aria-hidden") && eq_ci(dec, "true")) node->hidden_attr = true;
        else if (eq_ci(key, "tabindex")) { node->tabindex = (int16_t)atoi(dec); node->has_tabindex = true; }
        else if (eq_ci(key, "controls")) node->media_controls = true;
        else if (eq_ci(key, "autoplay")) node->media_autoplay = true;
        else if (eq_ci(key, "loop")) node->media_loop = true;
        else if (eq_ci(key, "muted")) node->media_muted = true;
        else if (eq_ci(key, "width")) node->attr_width = atoi(dec);
        else if (eq_ci(key, "height")) node->attr_height = atoi(dec);
        else if (starts_ci(key, "data-") && key[5]) cf_dom_set_data_attr(doc, node_idx, key + 5, dec);
        else if (eq_ci(key, "value")) {
            size_t len = strlen(dec);
            node->value = (char *)malloc(len + 64);
            if (node->value) {
                node->value_cap = len + 64;
                memcpy(node->value, dec, len + 1);
            }
        }
    }
}

static void merge_style(CfComputedStyle *dst, const CfComputedStyle *cs)
{
    if (cs->has_color) { dst->has_color = true; dst->color_rgb = cs->color_rgb; }
    if (cs->has_bg) { dst->has_bg = true; dst->bg_rgb = cs->bg_rgb; }
    if (cs->has_gradient) { dst->has_gradient = true; dst->bg_grad_rgb = cs->bg_grad_rgb; }
    if (cs->has_border) { dst->has_border = true; dst->border_rgb = cs->border_rgb; }
    if (cs->has_shadow) dst->has_shadow = true;
    if (cs->transform_dx != 0) dst->transform_dx = cs->transform_dx;
    if (cs->transform_dy != 0) dst->transform_dy = cs->transform_dy;
    if (cs->display != CF_DISPLAY_BLOCK) dst->display = cs->display;
    if (cs->flex_dir != CF_FLEX_ROW) dst->flex_dir = cs->flex_dir;
    if (cs->flex_wrap) dst->flex_wrap = true;
    if (cs->justify != CF_JUSTIFY_START) dst->justify = cs->justify;
    if (cs->align_items != CF_ALIGN_STRETCH) dst->align_items = cs->align_items;
    if (cs->flex_grow > 0) dst->flex_grow = cs->flex_grow;
    if (cs->grid_cols > 0) {
        dst->grid_cols = cs->grid_cols;
        memcpy(dst->grid_col_px, cs->grid_col_px, sizeof(dst->grid_col_px));
    }
    if (cs->grid_min_col_w > 0) dst->grid_min_col_w = cs->grid_min_col_w;
    if (cs->position != CF_POS_STATIC) dst->position = cs->position;
    if (cs->has_top) { dst->has_top = true; dst->top = cs->top; }
    if (cs->has_left) { dst->has_left = true; dst->left = cs->left; }
    if (cs->has_right) { dst->has_right = true; dst->right = cs->right; }
    if (cs->has_bottom) { dst->has_bottom = true; dst->bottom = cs->bottom; }
    if (cs->z_index != 0) dst->z_index = cs->z_index;
    if (cs->opacity < 255) dst->opacity = cs->opacity;
    if (cs->gap > 0) dst->gap = cs->gap;
    if (cs->row_gap > 0) dst->row_gap = cs->row_gap;
    if (cs->font_px > 0) dst->font_px = cs->font_px;
    if (cs->font_scale > 0) dst->font_scale = cs->font_scale;
    if (cs->font_bold) dst->font_bold = true;
    if (cs->padding > 0) dst->padding = cs->padding;
    if (cs->margin_top > 0) dst->margin_top = cs->margin_top;
    if (cs->margin_bottom > 0) dst->margin_bottom = cs->margin_bottom;
    if (cs->max_width > 0) dst->max_width = cs->max_width;
    if (cs->min_height > 0) dst->min_height = cs->min_height;
    if (cs->border_radius > 0) dst->border_radius = cs->border_radius;
    if (cs->margin_auto_x) dst->margin_auto_x = true;
    if (cs->text_center) dst->text_center = true;
}

void cf_dom_recompute_styles_ex(CfDomDocument *doc, int32_t viewport_w, bool dark_mode)
{
    if (!doc) return;
    doc->last_viewport_w = viewport_w > 0 ? viewport_w : 1200;
    doc->dark_mode = dark_mode;

    /* Ordenacao estavel das regras por especificidade (mantendo cascata) */
    size_t order[CF_DOM_MAX_CSS_RULES];
    for (size_t r = 0; r < doc->css_rule_count; ++r) order[r] = r;
    for (size_t i = 1; i < doc->css_rule_count; ++i) {
        size_t k = order[i];
        int32_t sp = doc->css_rules[k].specificity;
        size_t j = i;
        while (j > 0 && doc->css_rules[order[j - 1]].specificity > sp) {
            order[j] = order[j - 1];
            --j;
        }
        order[j] = k;
    }

    for (size_t i = 0; i < doc->node_count; ++i) {
        CfDomNode *n = &doc->nodes[i];
        int32_t nscope = find_node_scope_root(doc, (int32_t)i);
        memset(&n->style, 0, sizeof(n->style));
        n->style.opacity = 255;
        if (eq_ci(n->tag, "h1")) { n->style.font_px = 28; n->style.font_scale = 2; n->style.font_bold = true; }
        else if (eq_ci(n->tag, "h2")) { n->style.font_px = 22; n->style.font_scale = 2; n->style.font_bold = true; }
        else if (eq_ci(n->tag, "h3")) { n->style.font_px = 19; n->style.font_scale = 1; n->style.font_bold = true; }
        else if (eq_ci(n->tag, "strong") || eq_ci(n->tag, "b") || eq_ci(n->tag, "button")) {
            n->style.font_px = 16; n->style.font_scale = 1; n->style.font_bold = true;
        } else if (eq_ci(n->tag, "small")) {
            n->style.font_px = 13; n->style.font_scale = 1;
        } else {
            n->style.font_px = 16; n->style.font_scale = 1;
        }

        if ((eq_ci(n->tag, "input") && eq_ci(n->type, "hidden")) || n->hidden_attr ||
            strstr(n->class_name, "sr-only") != NULL ||
            strstr(n->class_name, "visually-hidden") != NULL ||
            strstr(n->class_name, "screen-reader-text") != NULL ||
            strstr(n->class_name, "mw-jump-link") != NULL ||
            strstr(n->class_name, "vector-dropdown-checkbox") != NULL ||
            strstr(n->class_name, "vector-dropdown-content") != NULL ||
            strstr(n->class_name, "vector-pinnable-header") != NULL ||
            strstr(n->class_name, "vector-main-menu-landmark") != NULL ||
            strstr(n->class_name, "vector-sticky-header") != NULL ||
            strstr(n->class_name, "vector-page-toolbar") != NULL ||
            strstr(n->class_name, "vector-column-start") != NULL ||
            strstr(n->class_name, "vector-column-end") != NULL ||
            strstr(n->class_name, "mw-editsection") != NULL ||
            strstr(n->class_name, "noprint") != NULL) {
            n->style.display = CF_DISPLAY_NONE;
        }
        for (size_t ri = 0; ri < doc->css_rule_count; ++ri) {
            const CfCssRule *rule = &doc->css_rules[order[ri]];
            /* Isolamento de CSS do Shadow DOM */
            if (rule->scope_root != nscope) continue;
            if (!cf_dom_media_matches(&rule->media, doc->last_viewport_w, doc->dark_mode)) continue;
            if (match_selector_in_doc(doc, (int32_t)i, rule->selector)) {
                merge_style(&n->style, &rule->style);
            }
        }
        if (n->inline_style[0]) {
            parse_decl_block(doc, &n->style, n->inline_style);
        }
        if (eq_ci(n->tag, "body")) {
            if (n->style.has_bg) doc->page_bg_rgb = n->style.bg_rgb;
            if (n->style.has_color) doc->page_fg_rgb = n->style.color_rgb;
        }
    }
}

void cf_dom_recompute_styles(CfDomDocument *doc)
{
    if (!doc) return;
    cf_dom_recompute_styles_ex(doc, doc->last_viewport_w, doc->dark_mode);
}

void cf_dom_apply_external_css(CfDomDocument *doc, const char *css_text)
{
    if (!doc || !css_text || !css_text[0]) return;
    parse_css_rules_with_media(doc, css_text, NULL, -1);
    cf_dom_recompute_styles(doc);
}

static const char *find_tag_end(const char *p)
{
    char q = 0;
    for (++p; *p; ++p) {
        if (q) {
            if (*p == q) q = 0;
        } else if (*p == '"' || *p == '\'') {
            q = *p;
        } else if (*p == '>') {
            return p;
        }
    }
    return NULL;
}

static void promote_own_text_to_child(CfDomDocument *doc, int32_t parent_idx)
{
    if (!doc || parent_idx < 0 || (size_t)parent_idx >= doc->node_count) return;
    CfDomNode *par = &doc->nodes[parent_idx];
    if (!par->text || !par->text[0]) return;
    if (eq_ci(par->tag, "title") || eq_ci(par->tag, "textarea") ||
        eq_ci(par->tag, "select") || eq_ci(par->tag, "option")) return;
    char *saved = strdup(par->text);
    if (!saved) return;
    par->text[0] = '\0';
    int32_t tn = cf_dom_create_element(doc, "#text", parent_idx);
    if (tn >= 0) {
        cf_dom_set_text(doc, tn, saved);
    } else {
        cf_dom_set_text(doc, parent_idx, saved);
    }
    free(saved);
}

static void parse_html_into_parent(CfDomDocument *doc, int32_t root_parent, const char *html,
                                   int32_t css_scope_root, bool capture_scripts)
{
    int32_t stack[64];
    int sp = 0;
    stack[sp++] = root_parent;
    bool in_option = false;
    int32_t option_select = -1;
    char option_val[64] = { 0 };

    const char *p = html;
    while (*p && doc->node_count + 4 < CF_DOM_MAX_NODES) {
        const char *lt = strchr(p, '<');
        if (!lt) lt = p + strlen(p);
        if (lt > p) {
            size_t tlen = (size_t)(lt - p);
            char *clean = (char *)malloc(tlen + 1);
            if (clean) {
                size_t w = 0;
                bool prev_ws = true;
                for (size_t i = 0; i < tlen; ++i) {
                    if (isspace((unsigned char)p[i])) {
                        if (!prev_ws) { clean[w++] = ' '; prev_ws = true; }
                    } else {
                        clean[w++] = p[i];
                        prev_ws = false;
                    }
                }
                if (w > 0 && clean[w - 1] == ' ') --w;
                clean[w] = '\0';
                if (w > 0) {
                    char *dec = (char *)malloc(w + 16);
                    if (dec) {
                        decode_html_entities(clean, dec, w + 16);
                        int32_t cur = stack[sp - 1];
                        if (in_option && option_select >= 0 && (size_t)option_select < doc->node_count) {
                            CfDomNode *sel = &doc->nodes[option_select];
                            if (sel->select_option_count < CF_DOM_MAX_SELECT_OPTIONS) {
                                uint8_t idx_o = sel->select_option_count++;
                                copy_str(sel->select_options[idx_o], sizeof(sel->select_options[idx_o]), dec);
                                copy_str(sel->select_values[idx_o], sizeof(sel->select_values[idx_o]),
                                         option_val[0] ? option_val : dec);
                                if (idx_o == 0) {
                                    cf_dom_set_value(doc, option_select, sel->select_values[0]);
                                    cf_dom_set_text(doc, option_select, sel->select_options[0]);
                                }
                            }
                            in_option = false;
                        } else if (eq_ci(doc->nodes[cur].tag, "title")) {
                            copy_str(doc->title, sizeof(doc->title), dec);
                        } else if (!eq_ci(doc->nodes[cur].tag, "head")) {
                            if (doc->nodes[cur].first_child >= 0 && !eq_ci(doc->nodes[cur].tag, "textarea")) {
                                int32_t tn = cf_dom_create_element(doc, "#text", cur);
                                if (tn >= 0) cf_dom_set_text(doc, tn, dec);
                                else append_text(doc, cur, dec);
                            } else {
                                append_text(doc, cur, dec);
                            }
                        }
                        free(dec);
                    }
                }
                free(clean);
            }
        }
        if (*lt == '\0') break;
        p = lt;

        if (strncmp(p, "<!--", 4) == 0) {
            const char *endc = strstr(p + 4, "-->");
            if (!endc) break;
            p = endc + 3;
            continue;
        }
        if (strncmp(p, "<!", 2) == 0 || strncmp(p, "<?", 2) == 0) {
            const char *gt = strchr(p, '>');
            if (!gt) break;
            p = gt + 1;
            continue;
        }

        const char *gt = find_tag_end(p);
        if (!gt) break;

        if (p[1] == '/') {
            char close_tag[24];
            size_t i = 0;
            const char *q = p + 2;
            while (q < gt && !isspace((unsigned char)*q) && i + 1 < sizeof(close_tag)) {
                close_tag[i++] = (char)tolower((unsigned char)*q++);
            }
            close_tag[i] = '\0';
            if (eq_ci(close_tag, "option")) {
                in_option = false;
                p = gt + 1;
                continue;
            }
            for (int k = sp - 1; k > 0; --k) {
                if (eq_ci(doc->nodes[stack[k]].tag, close_tag)) {
                    sp = k;
                    break;
                }
            }
            p = gt + 1;
            continue;
        }

        char tag[24];
        size_t ti = 0;
        const char *q = p + 1;
        while (q < gt && !isspace((unsigned char)*q) && *q != '/' && ti + 1 < sizeof(tag)) {
            tag[ti++] = (char)tolower((unsigned char)*q++);
        }
        tag[ti] = '\0';

        size_t alen = (size_t)(gt - q);
        char *abuf = (char *)malloc(alen + 1);
        if (abuf) {
            memcpy(abuf, q, alen);
            abuf[alen] = '\0';
        }

        if (eq_ci(tag, "svg")) {
            const char *end_svg = find_ci(gt + 1, "</svg>");
            if (end_svg) {
                size_t svg_len = (size_t)((end_svg + 6) - p);
                char *svg_xml = (char *)malloc(svg_len + 1);
                int32_t idx = cf_dom_create_element(doc, "svg", stack[sp - 1]);
                if (idx >= 0 && abuf) parse_attributes(doc, idx, abuf);
                if (idx >= 0 && svg_xml) {
                    memcpy(svg_xml, p, svg_len);
                    svg_xml[svg_len] = '\0';
                    char key[64];
                    snprintf(key, sizeof(key), "inline:svg:%d", (int)idx);
                    doc->nodes[idx].image_index = cf_image_pool_decode_svg(
                        &doc->images, key, svg_xml,
                        doc->nodes[idx].attr_width, doc->nodes[idx].attr_height);
                }
                free(svg_xml);
                free(abuf);
                p = end_svg + 6;
                continue;
            }
        }

        if (eq_ci(tag, "source") && abuf && sp > 0) {
            int32_t par = stack[sp - 1];
            if (eq_ci(doc->nodes[par].tag, "audio") || eq_ci(doc->nodes[par].tag, "video")) {
                char ssrc[512];
                if (!doc->nodes[par].src[0] && extract_attr_value(abuf, "src", ssrc, sizeof(ssrc)) && ssrc[0]) {
                    copy_str(doc->nodes[par].src, sizeof(doc->nodes[par].src), ssrc);
                }
            }
            free(abuf);
            p = gt + 1;
            continue;
        }

        if (eq_ci(tag, "link") && abuf) {
            char rel[48], href[512];
            if (extract_attr_value(abuf, "rel", rel, sizeof(rel)) &&
                find_ci(rel, "stylesheet") != NULL &&
                extract_attr_value(abuf, "href", href, sizeof(href)) && href[0] &&
                doc->external_css_count < CF_DOM_MAX_EXT_CSS) {
                cf_dom_resolve_url(doc->base_url, href,
                                   doc->external_css_urls[doc->external_css_count], 512);
                doc->external_css_count++;
            }
            free(abuf);
            p = gt + 1;
            continue;
        }

        if (eq_ci(tag, "option")) {
            option_val[0] = '\0';
            if (abuf) extract_attr_value(abuf, "value", option_val, sizeof(option_val));
            option_select = -1;
            for (int k = sp - 1; k >= 0; --k) {
                if (eq_ci(doc->nodes[stack[k]].tag, "select")) { option_select = stack[k]; break; }
            }
            in_option = (option_select >= 0);
            free(abuf);
            p = gt + 1;
            continue;
        }

        if (eq_ci(tag, "noscript") || eq_ci(tag, "template")) {
            const char *end_tag = eq_ci(tag, "noscript") ? "</noscript>" : "</template>";
            const char *found = find_ci(gt + 1, end_tag);
            free(abuf);
            p = found ? (found + strlen(end_tag)) : (gt + 1);
            continue;
        }

        if (eq_ci(tag, "meta") || eq_ci(tag, "base")) {
            free(abuf);
            p = gt + 1;
            continue;
        }

        if (eq_ci(tag, "wbr") || eq_ci(tag, "bdi")) {
            free(abuf);
            p = gt + 1;
            continue;
        }

        if (eq_ci(tag, "style") || eq_ci(tag, "script")) {
            char script_src[512], script_type[32];
            script_type[0] = '\0';
            bool has_src = eq_ci(tag, "script") && abuf &&
                           extract_attr_value(abuf, "src", script_src, sizeof(script_src)) &&
                           script_src[0] != '\0';
            bool is_mod = eq_ci(tag, "script") && abuf &&
                          extract_attr_value(abuf, "type", script_type, sizeof(script_type)) &&
                          eq_ci(script_type, "module");
            free(abuf);

            const char *content_start = gt + 1;
            const char *end_tag = eq_ci(tag, "style") ? "</style>" : "</script>";
            const char *found = find_ci(content_start, end_tag);
            size_t elen = strlen(end_tag);
            size_t clen = found ? (size_t)(found - content_start) : strlen(content_start);
            if (eq_ci(tag, "style")) {
                char *buf = (char *)malloc(clen + 1);
                if (buf) {
                    memcpy(buf, content_start, clen);
                    buf[clen] = '\0';
                    parse_css_rules_with_media(doc, buf, NULL, css_scope_root);
                    free(buf);
                }
            } else if (capture_scripts && doc->script_count < CF_DOM_MAX_SCRIPTS) {
                CfScriptEntry *se = &doc->scripts[doc->script_count++];
                memset(se, 0, sizeof(*se));
                se->is_module = is_mod;
                if (has_src) {
                    se->is_external = true;
                    cf_dom_resolve_url(doc->base_url, script_src, se->src, sizeof(se->src));
                } else {
                    char *buf = (char *)malloc(clen + 1);
                    if (buf) {
                        memcpy(buf, content_start, clen);
                        buf[clen] = '\0';
                        se->code = buf;
                    }
                }
            }
            p = found ? (found + elen) : (content_start + clen);
            continue;
        }

        bool self_close = (gt > p + 1 && *(gt - 1) == '/') || is_void_tag(tag);
        if (sp > 0) {
            promote_own_text_to_child(doc, stack[sp - 1]);
        }
        int32_t idx = cf_dom_create_element(doc, tag, stack[sp - 1]);
        if (idx >= 0) {
            if (abuf) parse_attributes(doc, idx, abuf);
            if (eq_ci(tag, "input") && (eq_ci(doc->nodes[idx].type, "submit") || eq_ci(doc->nodes[idx].type, "button"))) {
                doc->nodes[idx].focusable = false;
                doc->nodes[idx].clickable = true;
                if (!doc->nodes[idx].text && doc->nodes[idx].value) {
                    cf_dom_set_text(doc, idx, doc->nodes[idx].value);
                }
            }
            if (!self_close && sp < 64) {
                stack[sp++] = idx;
            }
        }
        free(abuf);
        p = gt + 1;
    }
}

void cf_dom_set_inner_html(CfDomDocument *doc, int32_t node_idx, const char *html_fragment)
{
    if (!doc || node_idx < 0 || (size_t)node_idx >= doc->node_count) return;
    /* Desvincula filhos antigos */
    int32_t c = doc->nodes[node_idx].first_child;
    while (c >= 0) {
        int32_t nxt = doc->nodes[c].next_sibling;
        doc->nodes[c].parent = -1;
        doc->nodes[c].next_sibling = -1;
        doc->nodes[c].visible = false;
        c = nxt;
    }
    doc->nodes[node_idx].first_child = -1;
    cf_dom_set_text(doc, node_idx, "");

    if (html_fragment && html_fragment[0]) {
        if (strchr(html_fragment, '<') != NULL) {
            int32_t scope = find_node_scope_root(doc, node_idx);
            parse_html_into_parent(doc, node_idx, html_fragment, scope, false);
            cf_dom_recompute_styles(doc);
        } else {
            cf_dom_set_text(doc, node_idx, html_fragment);
        }
    }
    cf_dom_record_mutation(doc, CF_MUT_CHILD_LIST, node_idx, NULL);
}

bool cf_dom_parse_html(CfDomDocument *doc, const char *base_url, const char *html)
{
    if (!doc || !html) return false;
    cf_dom_reset(doc);
    copy_str(doc->base_url, sizeof(doc->base_url), base_url ? base_url : "about:blank");

    int32_t root = cf_dom_create_element(doc, "document", -1);
    parse_html_into_parent(doc, root, html, -1, true);

    if (doc->body_node < 0) doc->body_node = root;
    doc->mutation_count = 0;
    doc->mutation_seq = 0;
    cf_dom_recompute_styles(doc);
    cf_dom_layout(doc, doc->last_viewport_w, 100);
    return true;
}

static bool is_non_visual_tag(const char *tag)
{
    return eq_ci(tag, "head") || eq_ci(tag, "meta") || eq_ci(tag, "link") ||
           eq_ci(tag, "title") || eq_ci(tag, "style") || eq_ci(tag, "script") ||
           eq_ci(tag, "source");
}

static int32_t effective_font_px(const CfDomNode *n, int32_t zoom_pct)
{
    int32_t base = n->style.font_px > 0 ? n->style.font_px : (n->style.font_scale >= 2 ? 26 : 16);
    int32_t px = (base * zoom_pct) / 100;
    if (px < 12) px = 12;
    if (px > 42) px = 42;
    return px;
}

static int32_t measure_text_w(const CfDomDocument *doc, const char *txt, int32_t px, bool bold)
{
    if (!txt || !*txt) return 0;
    if (doc && doc->text_width_fn) return doc->text_width_fn(doc->text_measure_user, txt, px, bold);
    return (int32_t)strlen(txt) * ((px * 56) / 100);
}

static int32_t measure_text_h(const CfDomDocument *doc, const char *txt, int32_t max_w, int32_t px, bool bold, int32_t *out_lines)
{
    if (!txt || !*txt) {
        if (out_lines) *out_lines = 0;
        return 0;
    }
    if (doc && doc->text_height_fn) return doc->text_height_fn(doc->text_measure_user, txt, max_w, px, bold, out_lines);
    int32_t cw = (px * 56) / 100;
    if (cw < 6) cw = 6;
    int32_t cols = max_w > cw ? (max_w / cw) : 12;
    if (cols < 8) cols = 8;
    int32_t tlen = (int32_t)strlen(txt);
    int32_t lines = (tlen + cols - 1) / cols;
    if (lines < 1) lines = 1;
    if (out_lines) *out_lines = lines;
    return lines * (px + px / 3 + 2);
}

static void measure_leaf_box(const CfDomDocument *doc, const CfDomNode *n, int32_t avail_w, int32_t zoom_pct,
                             int32_t *out_w, int32_t *out_h)
{
    int32_t pad = n->style.padding > 0 ? n->style.padding : 0;
    int32_t px = effective_font_px(n, zoom_pct);
    int32_t line_h = px + px / 3 + 2;

    if (eq_ci(n->tag, "img") || eq_ci(n->tag, "svg")) {
        const CfDecodedImage *img = cf_image_pool_get(&doc->images, n->image_index);
        if (img) {
            int32_t iw = (n->attr_width > 0 ? n->attr_width : img->width) * zoom_pct / 100;
            int32_t ih = (n->attr_height > 0 ? n->attr_height : img->height) * zoom_pct / 100;
            if (iw > avail_w && iw > 0) { ih = (int32_t)(((int64_t)ih * avail_w) / iw); iw = avail_w; }
            *out_w = iw > 0 ? iw : 48;
            *out_h = ih > 0 ? ih : 48;
        } else {
            int32_t aw = n->attr_width > 0 ? n->attr_width : 200;
            int32_t ah = n->attr_height > 0 ? n->attr_height : 48;
            if (aw > avail_w) aw = avail_w;
            *out_w = aw; *out_h = ah;
        }
        return;
    }
    if (eq_ci(n->tag, "video")) {
        int32_t vw = n->attr_width > 0 ? n->attr_width : 480;
        int32_t vh = n->attr_height > 0 ? n->attr_height : 270;
        if (vw > avail_w) { vh = (int32_t)(((int64_t)vh * avail_w) / vw); vw = avail_w; }
        *out_w = vw; *out_h = vh + 44;
        return;
    }
    if (eq_ci(n->tag, "audio")) {
        int32_t aw = avail_w > 460 ? 460 : avail_w;
        *out_w = aw; *out_h = 56;
        return;
    }
    if (eq_ci(n->tag, "iframe")) {
        int32_t iw = n->attr_width > 0 ? n->attr_width : avail_w;
        int32_t ih = n->attr_height > 0 ? n->attr_height : 72;
        if (iw > avail_w) iw = avail_w;
        if (ih > 240) ih = 240;
        *out_w = iw; *out_h = ih;
        return;
    }
    if (eq_ci(n->tag, "hr")) {
        *out_w = avail_w; *out_h = 6;
        return;
    }
    if (eq_ci(n->tag, "input") && (eq_ci(n->type, "checkbox") || eq_ci(n->type, "radio"))) {
        *out_w = 26; *out_h = 26;
        return;
    }
    if (eq_ci(n->tag, "button") || (eq_ci(n->tag, "input") && eq_ci(n->type, "submit"))) {
        const char *lbl = (n->text && n->text[0]) ? n->text : "Enviar";
        int32_t bw = measure_text_w(doc, lbl, px, true) + 32;
        if (bw > avail_w) bw = avail_w;
        if (bw < 110) bw = 110;
        *out_w = bw; *out_h = line_h + 14;
        return;
    }
    if (eq_ci(n->tag, "input") || eq_ci(n->tag, "textarea") || eq_ci(n->tag, "select")) {
        *out_w = avail_w;
        *out_h = eq_ci(n->tag, "textarea") ? (line_h * 3 + 16) : (line_h + 16);
        return;
    }
    if (n->text && n->text[0]) {
        int32_t lines = 1;
        int32_t inner_max = avail_w - pad * 2 - 8;
        if (inner_max < 60) inner_max = 60;
        int32_t th = measure_text_h(doc, n->text, inner_max, px, n->style.font_bold, &lines);
        int32_t tw = measure_text_w(doc, n->text, px, n->style.font_bold);
        int32_t w = (lines <= 1) ? (tw + pad * 2 + 16) : avail_w;
        if (w > avail_w) w = avail_w;
        int32_t h = th + pad * 2 + 6;
        if (n->style.min_height > h) h = n->style.min_height;
        *out_w = w;
        *out_h = h;
        return;
    }
    *out_w = avail_w;
    *out_h = n->style.min_height;
}

static void shift_subtree(CfDomDocument *doc, int32_t idx, int32_t dx, int32_t dy)
{
    if (idx < 0 || (size_t)idx >= doc->node_count || (dx == 0 && dy == 0)) return;
    CfDomNode *n = &doc->nodes[idx];
    n->box_x += dx;
    n->box_y += dy;
    int32_t c = (n->shadow_root >= 0) ? doc->nodes[n->shadow_root].first_child : n->first_child;
    while (c >= 0) {
        shift_subtree(doc, c, dx, dy);
        c = doc->nodes[c].next_sibling;
    }
}

static void layout_walk(CfDomDocument *doc, int32_t idx, int32_t x, int32_t *cursor_y,
                        int32_t avail_w, int32_t zoom_pct, int32_t pos_cb_x, int32_t pos_cb_y, int32_t pos_cb_w);

static void layout_grid_container(CfDomDocument *doc, CfDomNode *n, int32_t box_x, int32_t *cursor_y,
                                  int32_t box_w, int32_t zoom_pct, int32_t pos_cb_x, int32_t pos_cb_y, int32_t pos_cb_w)
{
    int32_t pad = n->style.padding > 0 ? n->style.padding : 0;
    int32_t mtop = n->style.margin_top > 0 ? n->style.margin_top : 8;
    int32_t col_gap = n->style.gap > 0 ? n->style.gap : 12;
    int32_t row_gap = n->style.row_gap > 0 ? n->style.row_gap : col_gap;

    *cursor_y += mtop;
    n->box_x = box_x;
    n->box_y = *cursor_y;
    n->box_w = box_w;

    int32_t inner_x = box_x + pad;
    int32_t inner_w = box_w - pad * 2;
    if (inner_w < 100) inner_w = 100;

    int cols = n->style.grid_cols;
    if (cols <= 0 && n->style.grid_min_col_w > 0) {
        cols = (inner_w + col_gap) / (n->style.grid_min_col_w + col_gap);
        if (cols < 1) cols = 1;
        if (cols > CF_DOM_MAX_GRID_COLS) cols = CF_DOM_MAX_GRID_COLS;
    }
    if (cols <= 0) cols = 2;

    int32_t col_w[CF_DOM_MAX_GRID_COLS];
    int32_t fixed_sum = 0;
    int fr_count = 0;
    for (int c = 0; c < cols; ++c) {
        if (n->style.grid_col_px[c] > 0) fixed_sum += n->style.grid_col_px[c];
        else fr_count++;
    }
    int32_t rem = inner_w - fixed_sum - col_gap * (cols - 1);
    if (rem < 60 * fr_count) rem = 60 * fr_count;
    for (int c = 0; c < cols; ++c) {
        col_w[c] = (n->style.grid_col_px[c] > 0) ? n->style.grid_col_px[c]
                                                 : (fr_count > 0 ? rem / fr_count : inner_w / cols);
    }

    int32_t col_x[CF_DOM_MAX_GRID_COLS];
    int32_t acc = inner_x;
    for (int c = 0; c < cols; ++c) {
        col_x[c] = acc;
        acc += col_w[c] + col_gap;
    }

    int32_t cur_y = *cursor_y + pad;
    int col = 0;
    int32_t row_max_h = 0;
    int32_t row_nodes[CF_DOM_MAX_GRID_COLS];
    int row_cnt = 0;

    int32_t child = (n->shadow_root >= 0) ? doc->nodes[n->shadow_root].first_child : n->first_child;
    while (child >= 0) {
        CfDomNode *cn = &doc->nodes[child];
        if (!is_non_visual_tag(cn->tag) && cn->style.display != CF_DISPLAY_NONE) {
            int32_t cy = cur_y;
            layout_walk(doc, child, col_x[col], &cy, col_w[col], zoom_pct, pos_cb_x, pos_cb_y, pos_cb_w);
            int32_t ch = cy - cur_y;
            if (cn->box_h > ch) ch = cn->box_h;
            if (ch > row_max_h) row_max_h = ch;
            row_nodes[row_cnt++] = child;
            col++;
            if (col >= cols) {
                for (int k = 0; k < row_cnt; ++k) {
                    if (doc->nodes[row_nodes[k]].box_h < row_max_h &&
                        (doc->nodes[row_nodes[k]].style.has_bg || doc->nodes[row_nodes[k]].style.has_border)) {
                        doc->nodes[row_nodes[k]].box_h = row_max_h;
                    }
                }
                cur_y += row_max_h + row_gap;
                col = 0;
                row_max_h = 0;
                row_cnt = 0;
            }
        }
        child = cn->next_sibling;
    }
    if (row_cnt > 0) {
        for (int k = 0; k < row_cnt; ++k) {
            if (doc->nodes[row_nodes[k]].box_h < row_max_h &&
                (doc->nodes[row_nodes[k]].style.has_bg || doc->nodes[row_nodes[k]].style.has_border)) {
                doc->nodes[row_nodes[k]].box_h = row_max_h;
            }
        }
        cur_y += row_max_h;
    }

    int32_t total_h = (cur_y - *cursor_y) + pad;
    if (n->style.min_height > total_h) total_h = n->style.min_height;
    n->box_h = total_h;
    *cursor_y += total_h + (n->style.margin_bottom > 0 ? n->style.margin_bottom : 6);
}

static void layout_flex_row(CfDomDocument *doc, CfDomNode *n, int32_t box_x, int32_t *cursor_y,
                            int32_t box_w, int32_t zoom_pct, int32_t pos_cb_x, int32_t pos_cb_y, int32_t pos_cb_w)
{
    int32_t pad = n->style.padding > 0 ? n->style.padding : 0;
    int32_t mtop = n->style.margin_top > 0 ? n->style.margin_top : 8;
    int32_t gap = n->style.gap > 0 ? n->style.gap : 10;

    *cursor_y += mtop;
    n->box_x = box_x;
    n->box_y = *cursor_y;
    n->box_w = box_w;

    int32_t inner_x = box_x + pad;
    int32_t inner_w = box_w - pad * 2;
    if (inner_w < 80) inner_w = 80;

    int32_t items[32];
    int32_t base_w[32];
    int item_count = 0;
    int total_grow = 0;
    int32_t fixed_total = 0;

    int32_t child = (n->shadow_root >= 0) ? doc->nodes[n->shadow_root].first_child : n->first_child;
    while (child >= 0 && item_count < 32) {
        CfDomNode *cn = &doc->nodes[child];
        if (!is_non_visual_tag(cn->tag) && cn->style.display != CF_DISPLAY_NONE) {
            int32_t mw = 0, mh = 0;
            bool has_kids = (cn->first_child >= 0 || cn->shadow_root >= 0);
            if (cn->style.max_width > 0) mw = cn->style.max_width;
            else if (cn->style.flex_grow > 0) mw = 180;
            else if (!has_kids) {
                measure_leaf_box(doc, cn, inner_w, zoom_pct, &mw, &mh);
                if ((eq_ci(cn->tag, "input") || eq_ci(cn->tag, "select")) && mw >= inner_w) mw = inner_w / 3;
            }
            else mw = inner_w / 3;
            if (mw > inner_w) mw = inner_w;
            items[item_count] = child;
            base_w[item_count] = mw;
            total_grow += cn->style.flex_grow;
            fixed_total += mw;
            item_count++;
        }
        child = cn->next_sibling;
    }

    int32_t gaps_w = item_count > 1 ? gap * (item_count - 1) : 0;
    if (total_grow > 0 && fixed_total + gaps_w < inner_w) {
        int32_t extra = inner_w - fixed_total - gaps_w;
        for (int i = 0; i < item_count; ++i) {
            int g = doc->nodes[items[i]].style.flex_grow;
            if (g > 0) base_w[i] += (extra * g) / total_grow;
        }
    }

    int32_t ry = *cursor_y + pad;
    int i = 0;
    while (i < item_count) {
        int line_start = i;
        int32_t line_w = 0;
        while (i < item_count) {
            int32_t add = (i > line_start ? gap : 0) + base_w[i];
            if (i > line_start && n->style.flex_wrap && line_w + add > inner_w) break;
            line_w += add;
            i++;
        }
        int line_n = i - line_start;
        int32_t free_w = inner_w - line_w;
        if (free_w < 0) free_w = 0;

        int32_t cur_x = inner_x;
        int32_t eff_gap = gap;
        if (n->style.justify == CF_JUSTIFY_CENTER) cur_x += free_w / 2;
        else if (n->style.justify == CF_JUSTIFY_END) cur_x += free_w;
        else if (n->style.justify == CF_JUSTIFY_SPACE_BETWEEN && line_n > 1) eff_gap += free_w / (line_n - 1);
        else if (n->style.justify == CF_JUSTIFY_SPACE_AROUND && line_n > 0) {
            int32_t step = free_w / line_n;
            cur_x += step / 2;
            eff_gap += step;
        }

        int32_t row_h = 0;
        for (int k = line_start; k < i; ++k) {
            int32_t cy = ry;
            layout_walk(doc, items[k], cur_x, &cy, base_w[k], zoom_pct, pos_cb_x, pos_cb_y, pos_cb_w);
            int32_t ih = doc->nodes[items[k]].box_h;
            if (cy - ry > ih) ih = cy - ry;
            if (ih > row_h) row_h = ih;
            cur_x += base_w[k] + eff_gap;
        }
        for (int k = line_start; k < i; ++k) {
            CfDomNode *cn = &doc->nodes[items[k]];
            if (n->style.align_items == CF_ALIGN_CENTER && cn->box_h < row_h) {
                shift_subtree(doc, items[k], 0, (row_h - cn->box_h) / 2);
            } else if (n->style.align_items == CF_ALIGN_END && cn->box_h < row_h) {
                shift_subtree(doc, items[k], 0, row_h - cn->box_h);
            } else if (n->style.align_items == CF_ALIGN_STRETCH && cn->box_h < row_h &&
                       (cn->style.has_bg || cn->style.has_border)) {
                cn->box_h = row_h;
            }
        }
        ry += row_h + gap;
    }

    int32_t total_h = (ry - *cursor_y) + pad;
    if (n->style.min_height > total_h) total_h = n->style.min_height;
    n->box_h = total_h;
    *cursor_y += total_h + (n->style.margin_bottom > 0 ? n->style.margin_bottom : 6);
}

static bool is_inline_flow_tag(const char *tag)
{
    return eq_ci(tag, "#text") || eq_ci(tag, "a") || eq_ci(tag, "span") ||
           eq_ci(tag, "b") || eq_ci(tag, "strong") || eq_ci(tag, "i") || eq_ci(tag, "em") ||
           eq_ci(tag, "u") || eq_ci(tag, "s") || eq_ci(tag, "code") || eq_ci(tag, "small") ||
           eq_ci(tag, "mark") || eq_ci(tag, "abbr") || eq_ci(tag, "cite") ||
           eq_ci(tag, "sup") || eq_ci(tag, "sub") || eq_ci(tag, "br") ||
           eq_ci(tag, "time") || eq_ci(tag, "label");
}

static bool has_only_inline_children(const CfDomDocument *doc, const CfDomNode *n)
{
    int32_t c = (n->shadow_root >= 0) ? doc->nodes[n->shadow_root].first_child : n->first_child;
    if (c < 0) return false;
    bool saw_text_or_inline = false;
    while (c >= 0) {
        const CfDomNode *cn = &doc->nodes[c];
        if (!is_non_visual_tag(cn->tag) && cn->style.display != CF_DISPLAY_NONE) {
            if (!is_inline_flow_tag(cn->tag)) return false;
            if (cn->style.has_bg || cn->style.has_border || cn->style.padding > 0 ||
                cn->style.display == CF_DISPLAY_FLEX || cn->style.display == CF_DISPLAY_GRID) {
                return false;
            }
            /* Links diretos em menus/cards (ex.: <div class="card"><a>..</a><a>..</a></div>)
               sem texto solto intercalado ficam em blocos verticais proprios */
            if (eq_ci(cn->tag, "#text")) saw_text_or_inline = true;
            else if (eq_ci(n->tag, "p") || eq_ci(n->tag, "li") || eq_ci(n->tag, "blockquote") ||
                     eq_ci(n->tag, "h1") || eq_ci(n->tag, "h2") || eq_ci(n->tag, "h3") ||
                     eq_ci(n->tag, "h4") || eq_ci(n->tag, "dd") || eq_ci(n->tag, "dt") ||
                     eq_ci(n->tag, "td") || eq_ci(n->tag, "th") || eq_ci(n->tag, "figcaption")) {
                saw_text_or_inline = true;
            }
        }
        c = cn->next_sibling;
    }
    return saw_text_or_inline;
}

typedef struct {
    int32_t inner_x;
    int32_t inner_w;
    int32_t cur_x;
    int32_t cur_y;
    int32_t line_h;
    int32_t zoom_pct;
    int32_t base_px;
    int32_t z_index;
    bool is_fixed;
    bool is_sticky;
    int32_t sticky_top;
    uint8_t opacity;
} InlineFlowCtx;

static void emit_inline_text_runs(CfDomDocument *doc, int32_t node_idx, int32_t click_node,
                                  int32_t font_px, bool bold, bool is_link, uint32_t fg_rgb,
                                  InlineFlowCtx *ctx)
{
    CfDomNode *n = &doc->nodes[node_idx];
    if (!n->text || !n->text[0]) return;
    n->visible = true;
    n->rendered_via_runs = true;

    const char *txt = n->text;
    size_t len = strlen(txt);
    size_t i = 0;
    int32_t space_w = measure_text_w(doc, " ", font_px, bold);
    if (space_w < 3) space_w = 4;

    bool first_box = (n->box_w == 0 && n->box_h == 0);
    int32_t min_x = ctx->inner_x + ctx->inner_w, min_y = ctx->cur_y;
    int32_t max_x = ctx->inner_x, max_y = ctx->cur_y;

    while (i < len && doc->inline_run_count < CF_DOM_MAX_INLINE_RUNS) {
        while (i < len && isspace((unsigned char)txt[i])) ++i;
        if (i >= len) break;

        /* Decide se precisa de espaco antes da primeira palavra deste trecho */
        bool need_space = (ctx->cur_x > ctx->inner_x) &&
                          !(txt[i] == '.' || txt[i] == ',' || txt[i] == ';' || txt[i] == ':' ||
                            txt[i] == '!' || txt[i] == '?' || txt[i] == ')' || txt[i] == ']');
        if (need_space) ctx->cur_x += space_w;

        /* Coleta o maximo de palavras contiguas que cabem nesta linha */
        size_t run_start = i;
        size_t run_end = i;
        int32_t run_w = 0;

        while (i < len) {
            size_t ws = i;
            while (ws < len && isspace((unsigned char)txt[ws])) ++ws;
            if (ws >= len) { i = len; break; }
            size_t we = ws;
            while (we < len && !isspace((unsigned char)txt[we])) ++we;

            size_t cand_len = we - run_start;
            char seg[512];
            size_t copy_len = cand_len < sizeof(seg) - 1 ? cand_len : sizeof(seg) - 1;
            memcpy(seg, txt + run_start, copy_len);
            seg[copy_len] = '\0';
            int32_t cw = measure_text_w(doc, seg, font_px, bold);

            if (run_end > run_start && ctx->cur_x + cw > ctx->inner_x + ctx->inner_w) {
                break;
            }
            if (run_end == run_start && ctx->cur_x > ctx->inner_x &&
                ctx->cur_x + cw > ctx->inner_x + ctx->inner_w) {
                /* Primeira palavra nao cabe no resto da linha atual -> nova linha */
                ctx->cur_x = ctx->inner_x;
                ctx->cur_y += ctx->line_h;
            }
            run_end = we;
            run_w = cw;
            i = we;
            if (ctx->cur_x + run_w >= ctx->inner_x + ctx->inner_w) break;
        }

        if (run_end > run_start) {
            CfInlineRun *r = &doc->inline_runs[doc->inline_run_count++];
            r->node_idx = node_idx;
            r->click_node = click_node;
            r->x = ctx->cur_x;
            r->y = ctx->cur_y;
            r->w = run_w;
            r->h = ctx->line_h;
            r->text_off = (uint32_t)run_start;
            r->text_len = (uint32_t)(run_end - run_start);
            r->font_px = font_px;
            r->z_index = ctx->z_index;
            r->fg_rgb = fg_rgb;
            r->bold = bold;
            r->is_link = is_link;
            r->is_fixed = ctx->is_fixed;
            r->is_sticky = ctx->is_sticky;
            r->sticky_top = ctx->sticky_top;
            r->opacity = ctx->opacity;

            if (r->x < min_x) min_x = r->x;
            if (r->y < min_y) min_y = r->y;
            if (r->x + r->w > max_x) max_x = r->x + r->w;
            if (r->y + r->h > max_y) max_y = r->y + r->h;

            ctx->cur_x += run_w;
            if (i < len && ctx->cur_x >= ctx->inner_x + ctx->inner_w - 8) {
                ctx->cur_x = ctx->inner_x;
                ctx->cur_y += ctx->line_h;
            }
        }
    }

    if (max_x > min_x) {
        if (first_box) {
            n->box_x = min_x;
            n->box_y = min_y;
            n->box_w = max_x - min_x;
            n->box_h = max_y - min_y;
        }
        if (click_node >= 0 && click_node != node_idx) {
            CfDomNode *cn = &doc->nodes[click_node];
            cn->visible = true;
            cn->rendered_via_runs = true;
            if (cn->box_w == 0) {
                cn->box_x = min_x; cn->box_y = min_y;
                cn->box_w = max_x - min_x; cn->box_h = max_y - min_y;
            }
        }
    }
}

static void walk_inline_children(CfDomDocument *doc, int32_t idx, int32_t click_node,
                                 bool inherit_bold, uint32_t inherit_fg, InlineFlowCtx *ctx, int depth)
{
    if (idx < 0 || (size_t)idx >= doc->node_count || depth > 16) return;
    CfDomNode *n = &doc->nodes[idx];
    if (is_non_visual_tag(n->tag) || n->style.display == CF_DISPLAY_NONE) {
        n->visible = false;
        return;
    }
    if (eq_ci(n->tag, "br")) {
        ctx->cur_x = ctx->inner_x;
        ctx->cur_y += ctx->line_h;
        return;
    }

    bool is_link = eq_ci(n->tag, "a") || (click_node >= 0);
    int32_t eff_click = eq_ci(n->tag, "a") ? idx : click_node;
    bool eff_bold = inherit_bold || n->style.font_bold || eq_ci(n->tag, "b") || eq_ci(n->tag, "strong");
    uint32_t eff_fg = n->style.has_color ? n->style.color_rgb
                    : (eq_ci(n->tag, "a") ? (doc->dark_mode ? 0x60A5FAu : 0x0048F7u) : inherit_fg);
    int32_t eff_px = ctx->base_px;
    if (eq_ci(n->tag, "small") || eq_ci(n->tag, "sup") || eq_ci(n->tag, "sub")) {
        eff_px = (ctx->base_px * 82) / 100;
        if (eff_px < 12) eff_px = 12;
    }

    n->visible = true;
    n->rendered_via_runs = true;
    n->z_index = ctx->z_index;

    if (n->text && n->text[0]) {
        emit_inline_text_runs(doc, idx, eff_click, eff_px, eff_bold, is_link, eff_fg, ctx);
    }

    int32_t c = (n->shadow_root >= 0) ? doc->nodes[n->shadow_root].first_child : n->first_child;
    while (c >= 0) {
        walk_inline_children(doc, c, eff_click, eff_bold, eff_fg, ctx, depth + 1);
        c = doc->nodes[c].next_sibling;
    }
}

static void layout_inline_flow(CfDomDocument *doc, int32_t idx, int32_t box_x, int32_t *cursor_y,
                               int32_t box_w, int32_t zoom_pct)
{
    CfDomNode *n = &doc->nodes[idx];
    int32_t pad = n->style.padding > 0 ? n->style.padding : 0;
    int32_t mtop = n->style.margin_top > 0 ? n->style.margin_top : 8;
    int32_t mbot = n->style.margin_bottom > 0 ? n->style.margin_bottom : 6;
    int32_t px = effective_font_px(n, zoom_pct);
    int32_t line_h = px + px / 3 + 3;

    *cursor_y += mtop;
    n->box_x = box_x;
    n->box_y = *cursor_y;
    n->box_w = box_w;
    n->rendered_via_runs = true;

    InlineFlowCtx ctx;
    ctx.inner_x = box_x + pad + 4;
    ctx.inner_w = box_w - pad * 2 - 8;
    if (ctx.inner_w < 80) ctx.inner_w = 80;
    ctx.cur_x = ctx.inner_x;
    ctx.cur_y = *cursor_y + pad + 2;
    ctx.line_h = line_h;
    ctx.zoom_pct = zoom_pct;
    ctx.base_px = px;
    ctx.z_index = n->z_index;
    ctx.is_fixed = n->is_fixed;
    ctx.is_sticky = n->is_sticky;
    ctx.sticky_top = n->sticky_top;
    ctx.opacity = n->style.opacity;

    uint32_t base_fg = n->style.has_color ? n->style.color_rgb : doc->page_fg_rgb;
    int32_t c = (n->shadow_root >= 0) ? doc->nodes[n->shadow_root].first_child : n->first_child;
    while (c >= 0) {
        walk_inline_children(doc, c, -1, n->style.font_bold, base_fg, &ctx, 0);
        c = doc->nodes[c].next_sibling;
    }

    int32_t end_y = (ctx.cur_x > ctx.inner_x) ? (ctx.cur_y + line_h) : ctx.cur_y;
    int32_t total_h = (end_y - *cursor_y) + pad + 4;
    if (total_h < n->style.min_height) total_h = n->style.min_height;
    if (total_h < line_h) total_h = line_h;
    n->box_h = total_h;
    *cursor_y += total_h + mbot;
}

static void layout_table_row(CfDomDocument *doc, CfDomNode *n, int32_t box_x, int32_t *cursor_y,
                             int32_t box_w, int32_t zoom_pct, int32_t pos_cb_x, int32_t pos_cb_y, int32_t pos_cb_w)
{
    int32_t cells[12];
    int count = 0;
    int32_t c = n->first_child;
    while (c >= 0 && count < 12) {
        if (eq_ci(doc->nodes[c].tag, "td") || eq_ci(doc->nodes[c].tag, "th")) {
            cells[count++] = c;
        }
        c = doc->nodes[c].next_sibling;
    }
    if (count <= 0) return;

    n->box_x = box_x;
    n->box_y = *cursor_y;
    n->box_w = box_w;

    int32_t gap = 8;
    int32_t col_w = (box_w - gap * (count - 1)) / count;
    if (col_w < 60) col_w = 60;
    int32_t row_h = 0;
    for (int i = 0; i < count; ++i) {
        int32_t cy = *cursor_y;
        layout_walk(doc, cells[i], box_x + i * (col_w + gap), &cy, col_w, zoom_pct, pos_cb_x, pos_cb_y, pos_cb_w);
        int32_t ch = cy - *cursor_y;
        if (ch > row_h) row_h = ch;
    }
    n->box_h = row_h;
    *cursor_y += row_h + 4;
}

static void layout_walk(CfDomDocument *doc, int32_t idx, int32_t x, int32_t *cursor_y,
                        int32_t avail_w, int32_t zoom_pct, int32_t pos_cb_x, int32_t pos_cb_y, int32_t pos_cb_w)
{
    if (idx < 0 || (size_t)idx >= doc->node_count) return;
    CfDomNode *n = &doc->nodes[idx];
    if (is_non_visual_tag(n->tag) || n->style.display == CF_DISPLAY_NONE) {
        n->visible = false;
        return;
    }

    int32_t pad = n->style.padding > 0 ? n->style.padding : 0;
    int32_t mtop = n->style.margin_top > 0 ? n->style.margin_top : 8;
    int32_t mbot = n->style.margin_bottom > 0 ? n->style.margin_bottom : 6;

    int32_t box_w = avail_w;
    int32_t box_x = x;
    if (n->style.max_width > 0 && n->style.max_width < box_w) {
        box_w = n->style.max_width;
        if (n->style.margin_auto_x) box_x = x + (avail_w - box_w) / 2;
    }

    n->visible = true;
    n->z_index = n->style.z_index;
    if (n->parent >= 0 && (size_t)n->parent < doc->node_count) {
        int32_t pz = doc->nodes[n->parent].z_index;
        if (pz > n->z_index) n->z_index = pz;
    }
    n->is_fixed = (n->style.position == CF_POS_FIXED);
    n->is_sticky = (n->style.position == CF_POS_STICKY);
    n->sticky_top = n->style.has_top ? n->style.top : 0;

    bool out_of_flow = (n->style.position == CF_POS_ABSOLUTE || n->style.position == CF_POS_FIXED);
    int32_t saved_cursor_y = *cursor_y;
    int32_t local_y = saved_cursor_y;
    if (out_of_flow) {
        int32_t ref_x = n->is_fixed ? 0 : pos_cb_x;
        int32_t ref_y = n->is_fixed ? 0 : pos_cb_y;
        int32_t ref_w = n->is_fixed ? doc->last_viewport_w : pos_cb_w;
        if (n->style.has_left) box_x = ref_x + n->style.left;
        else if (n->style.has_right) box_x = ref_x + ref_w - box_w - n->style.right;
        local_y = ref_y + (n->style.has_top ? n->style.top : 0);
        if (n->z_index == 0) n->z_index = n->is_fixed ? 100 : 10;
    }

    int32_t next_cb_x = (n->style.position != CF_POS_STATIC) ? box_x : pos_cb_x;
    int32_t next_cb_y = (n->style.position != CF_POS_STATIC) ? local_y : pos_cb_y;
    int32_t next_cb_w = (n->style.position != CF_POS_STATIC) ? box_w : pos_cb_w;
    int32_t *yptr = out_of_flow ? &local_y : cursor_y;

    if (n->style.display == CF_DISPLAY_GRID) {
        layout_grid_container(doc, n, box_x, yptr, box_w, zoom_pct, next_cb_x, next_cb_y, next_cb_w);
    } else if (n->style.display == CF_DISPLAY_FLEX && n->style.flex_dir == CF_FLEX_ROW) {
        layout_flex_row(doc, n, box_x, yptr, box_w, zoom_pct, next_cb_x, next_cb_y, next_cb_w);
    } else if (eq_ci(n->tag, "tr")) {
        layout_table_row(doc, n, box_x, yptr, box_w, zoom_pct, next_cb_x, next_cb_y, next_cb_w);
    } else if (has_only_inline_children(doc, n)) {
        layout_inline_flow(doc, idx, box_x, yptr, box_w, zoom_pct);
    } else {
        bool has_shadow = (n->shadow_root >= 0);
        bool is_leaf = !has_shadow && (eq_ci(n->tag, "img") || eq_ci(n->tag, "svg") || eq_ci(n->tag, "video") ||
                       eq_ci(n->tag, "audio") || eq_ci(n->tag, "hr") || eq_ci(n->tag, "input") ||
                       eq_ci(n->tag, "textarea") || eq_ci(n->tag, "select") || eq_ci(n->tag, "button") ||
                       (n->text && n->text[0]));

        if (is_leaf) {
            int32_t lw = 0, lh = 0;
            measure_leaf_box(doc, n, box_w, zoom_pct, &lw, &lh);
            *yptr += out_of_flow ? 0 : mtop;
            n->box_x = box_x;
            n->box_y = *yptr;
            bool shrink = eq_ci(n->tag, "button") || eq_ci(n->tag, "img") || eq_ci(n->tag, "svg") ||
                          eq_ci(n->tag, "video") || eq_ci(n->tag, "audio") ||
                          (eq_ci(n->tag, "input") && (eq_ci(n->type, "checkbox") || eq_ci(n->type, "radio") || eq_ci(n->type, "submit")));
            n->box_w = shrink ? lw : box_w;
            n->box_h = lh;
            *yptr += lh + mbot;
        } else {
            *yptr += out_of_flow ? 0 : (pad > 0 ? mtop : 0);
            n->box_x = box_x;
            n->box_y = *yptr;
            n->box_w = box_w;
            n->box_h = n->style.min_height;
        }

        int32_t child_y = *yptr + (pad > 0 && !is_leaf ? pad : 0);
        int32_t child = has_shadow ? doc->nodes[n->shadow_root].first_child : n->first_child;
        while (child >= 0) {
            layout_walk(doc, child, box_x + (pad > 0 ? pad : 0), &child_y,
                        box_w - (pad > 0 ? pad * 2 : 0), zoom_pct, next_cb_x, next_cb_y, next_cb_w);
            child = doc->nodes[child].next_sibling;
        }
        if (child_y > *yptr) {
            if (!is_leaf) {
                int32_t calc_h = child_y - n->box_y + pad;
                n->box_h = calc_h > n->style.min_height ? calc_h : n->style.min_height;
            }
            *yptr = child_y + (pad > 0 && !is_leaf ? pad : 0);
        }
    }

    if (n->style.position == CF_POS_RELATIVE || n->style.transform_dx != 0 || n->style.transform_dy != 0) {
        int32_t dx = (n->style.position == CF_POS_RELATIVE ? (n->style.has_left ? n->style.left : (n->style.has_right ? -n->style.right : 0)) : 0) + n->style.transform_dx;
        int32_t dy = (n->style.position == CF_POS_RELATIVE ? (n->style.has_top ? n->style.top : (n->style.has_bottom ? -n->style.bottom : 0)) : 0) + n->style.transform_dy;
        shift_subtree(doc, idx, dx, dy);
    }

    if (out_of_flow) *cursor_y = saved_cursor_y;
}

void cf_dom_layout(CfDomDocument *doc, int32_t viewport_w, int32_t zoom_pct)
{
    if (!doc) return;
    int32_t vw = viewport_w > 120 ? viewport_w : 1200;
    if (vw != doc->last_viewport_w) {
        cf_dom_recompute_styles_ex(doc, vw, doc->dark_mode);
    }
    doc->inline_run_count = 0;
    for (size_t i = 0; i < doc->node_count; ++i) {
        doc->nodes[i].rendered_via_runs = false;
        doc->nodes[i].box_x = 0;
        doc->nodes[i].box_y = 0;
        doc->nodes[i].box_w = 0;
        doc->nodes[i].box_h = 0;
    }
    int32_t y = 16;
    int32_t avail_w = vw > 120 ? (vw - 48) : 1100;
    layout_walk(doc, doc->body_node >= 0 ? doc->body_node : 0, 24, &y, avail_w,
                zoom_pct > 0 ? zoom_pct : 100, 24, 16, avail_w);
    doc->content_height = y + 56;
}

static bool is_tab_focusable(const CfDomNode *n)
{
    if (!n || !n->visible || n->disabled || n->box_w <= 0 || n->box_h <= 0) return false;
    if (n->has_tabindex) return n->tabindex >= 0;
    return n->focusable || n->clickable;
}

int32_t cf_dom_next_focusable(const CfDomDocument *doc, int32_t current_idx, bool backwards)
{
    if (!doc || doc->node_count == 0) return -1;
    int32_t list[256];
    int32_t n = 0;
    for (size_t i = 0; i < doc->node_count && n < 256; ++i) {
        if (is_tab_focusable(&doc->nodes[i])) list[n++] = (int32_t)i;
    }
    if (n == 0) return -1;

    int32_t pos = -1;
    for (int32_t i = 0; i < n; ++i) {
        if (list[i] == current_idx) { pos = i; break; }
    }
    if (pos < 0) return backwards ? list[n - 1] : list[0];
    return backwards ? list[(pos + n - 1) % n] : list[(pos + 1) % n];
}

size_t cf_dom_find_in_page(const CfDomDocument *doc, const char *query,
                           int32_t *out_nodes, size_t max_out)
{
    if (!doc || !query || !query[0] || !out_nodes || max_out == 0) return 0;
    size_t found = 0;
    for (size_t i = 0; i < doc->node_count && found < max_out; ++i) {
        const CfDomNode *n = &doc->nodes[i];
        if (!n->visible || n->box_h <= 0) continue;
        if (n->text && n->text[0] && find_ci(n->text, query) != NULL) {
            out_nodes[found++] = (int32_t)i;
        }
    }
    return found;
}

int32_t cf_dom_hit_test_ex(const CfDomDocument *doc, int32_t page_x, int32_t page_y, int32_t scroll_y)
{
    if (!doc) return -1;
    int32_t best = -1;
    int32_t best_z = INT32_MIN;
    int32_t vp_y = page_y - scroll_y;

    /* Primeiro testa inline runs clicaveis (links intercalados em frases) */
    for (size_t i = 0; i < doc->inline_run_count; ++i) {
        const CfInlineRun *r = &doc->inline_runs[i];
        if (r->click_node < 0) continue;
        int32_t ry = r->y;
        int32_t ty = r->is_fixed ? vp_y : page_y;
        if (r->is_sticky && scroll_y + r->sticky_top > ry) ry = scroll_y + r->sticky_top;
        if (page_x >= r->x && page_x < r->x + r->w && ty >= ry && ty < ry + r->h) {
            if (r->z_index >= best_z) {
                best = r->click_node;
                best_z = r->z_index;
            }
        }
    }
    if (best >= 0) return best;

    for (size_t i = 0; i < doc->node_count; ++i) {
        const CfDomNode *n = &doc->nodes[i];
        if (!n->visible || n->box_w <= 0 || n->box_h <= 0) continue;

        int32_t ny = n->box_y;
        int32_t ty = page_y;
        if (n->is_fixed) {
            ty = vp_y;
        } else if (n->is_sticky) {
            int32_t sticky_page_y = scroll_y + n->sticky_top;
            if (sticky_page_y > ny) ny = sticky_page_y;
        }

        if (page_x >= n->box_x && page_x < n->box_x + n->box_w &&
            ty >= ny && ty < ny + n->box_h) {
            if (n->z_index >= best_z) {
                if (n->clickable || n->focusable) {
                    best = (int32_t)i;
                    best_z = n->z_index;
                } else if (best < 0 && n->text && n->text[0]) {
                    best = (int32_t)i;
                    best_z = n->z_index;
                }
            }
        }
    }
    return best;
}

int32_t cf_dom_hit_test(const CfDomDocument *doc, int32_t page_x, int32_t page_y)
{
    return cf_dom_hit_test_ex(doc, page_x, page_y, 0);
}

int32_t cf_dom_find_form(const CfDomDocument *doc, int32_t node_idx)
{
    if (!doc) return -1;
    int32_t cur = node_idx;
    while (cur >= 0 && (size_t)cur < doc->node_count) {
        if (eq_ci(doc->nodes[cur].tag, "form")) return cur;
        cur = doc->nodes[cur].parent;
    }
    return -1;
}

static size_t url_encode_append(const char *src, char *dst, size_t pos, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    for (const unsigned char *p = (const unsigned char *)(src ? src : ""); *p && pos + 4 < cap; ++p) {
        unsigned char c = *p;
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            dst[pos++] = (char)c;
        } else if (c == ' ') {
            dst[pos++] = '+';
        } else {
            dst[pos++] = '%';
            dst[pos++] = hex[(c >> 4) & 0xF];
            dst[pos++] = hex[c & 0xF];
        }
    }
    dst[pos] = '\0';
    return pos;
}

static bool is_descendant(const CfDomDocument *doc, int32_t node_idx, int32_t ancestor_idx)
{
    int32_t cur = node_idx;
    while (cur >= 0 && (size_t)cur < doc->node_count) {
        if (cur == ancestor_idx) return true;
        cur = doc->nodes[cur].parent;
    }
    return false;
}

size_t cf_dom_serialize_form(const CfDomDocument *doc, int32_t form_idx, char *out_buf, size_t cap)
{
    if (!doc || !out_buf || cap == 0) return 0;
    out_buf[0] = '\0';
    if (form_idx < 0 || (size_t)form_idx >= doc->node_count) return 0;

    size_t pos = 0;
    for (size_t i = 0; i < doc->node_count; ++i) {
        const CfDomNode *n = &doc->nodes[i];
        if (!n->name[0] || n->disabled) continue;
        if (!is_descendant(doc, (int32_t)i, form_idx)) continue;
        if (!eq_ci(n->tag, "input") && !eq_ci(n->tag, "textarea") && !eq_ci(n->tag, "select")) continue;
        if ((eq_ci(n->type, "checkbox") || eq_ci(n->type, "radio")) && !n->checked) continue;
        if (eq_ci(n->type, "submit") || eq_ci(n->type, "button")) continue;

        if (pos > 0 && pos + 2 < cap) out_buf[pos++] = '&';
        pos = url_encode_append(n->name, out_buf, pos, cap);
        if (pos + 2 < cap) out_buf[pos++] = '=';
        const char *val = n->value ? n->value : ((eq_ci(n->type, "checkbox") || eq_ci(n->type, "radio")) ? "on" : "");
        pos = url_encode_append(val, out_buf, pos, cap);
    }
    out_buf[pos] = '\0';
    return pos;
}

size_t cf_dom_serialize_form_multipart(const CfDomDocument *doc, int32_t form_idx,
                                       const char *boundary, char *out_buf, size_t cap)
{
    if (!doc || !boundary || !out_buf || cap < 64) return 0;
    out_buf[0] = '\0';
    if (form_idx < 0 || (size_t)form_idx >= doc->node_count) return 0;

    size_t pos = 0;
    for (size_t i = 0; i < doc->node_count && pos + 128 < cap; ++i) {
        const CfDomNode *n = &doc->nodes[i];
        if (!n->name[0] || n->disabled) continue;
        if (!is_descendant(doc, (int32_t)i, form_idx)) continue;
        if (!eq_ci(n->tag, "input") && !eq_ci(n->tag, "textarea") && !eq_ci(n->tag, "select")) continue;
        if ((eq_ci(n->type, "checkbox") || eq_ci(n->type, "radio")) && !n->checked) continue;
        if (eq_ci(n->type, "submit") || eq_ci(n->type, "button")) continue;

        const char *val = n->value ? n->value : ((eq_ci(n->type, "checkbox") || eq_ci(n->type, "radio")) ? "on" : "");
        pos += (size_t)snprintf(out_buf + pos, cap - pos,
            "--%s\r\nContent-Disposition: form-data; name=\"%s\"\r\n\r\n%s\r\n",
            boundary, n->name, val);
    }
    pos += (size_t)snprintf(out_buf + pos, cap - pos, "--%s--\r\n", boundary);
    return pos;
}

void cf_dom_resolve_url(const char *base_url, const char *href, char *out, size_t out_size)
{
    if (!out || out_size == 0) return;
    out[0] = '\0';
    if (!href || !href[0]) return;
    if (strstr(href, "://") != NULL || strncmp(href, "about:", 6) == 0 || strncmp(href, "data:", 5) == 0) {
        copy_str(out, out_size, href);
        return;
    }
    if (strncmp(href, "//", 2) == 0) {
        snprintf(out, out_size, "https:%s", href);
        return;
    }
    if (!base_url || !base_url[0]) {
        copy_str(out, out_size, href);
        return;
    }
    const char *scheme = strstr(base_url, "://");
    if (!scheme) {
        copy_str(out, out_size, href);
        return;
    }
    const char *path_start = strchr(scheme + 3, '/');
    if (href[0] == '/') {
        if (path_start) {
            size_t origin_len = (size_t)(path_start - base_url);
            if (origin_len >= out_size) origin_len = out_size - 1;
            memcpy(out, base_url, origin_len);
            out[origin_len] = '\0';
            snprintf(out + origin_len, out_size - origin_len, "%s", href);
        } else {
            snprintf(out, out_size, "%s%s", base_url, href);
        }
        return;
    }
    const char *last_slash = strrchr(base_url, '/');
    if (last_slash && last_slash > scheme + 2) {
        size_t dir_len = (size_t)(last_slash - base_url) + 1;
        if (dir_len >= out_size) dir_len = out_size - 1;
        memcpy(out, base_url, dir_len);
        out[dir_len] = '\0';
        snprintf(out + dir_len, out_size - dir_len, "%s", href);
    } else {
        snprintf(out, out_size, "%s/%s", base_url, href);
    }
}
