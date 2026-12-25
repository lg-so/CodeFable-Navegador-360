#include "cf_reader.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool eq_ci(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        ++a; ++b;
    }
    return *a == '\0' && *b == '\0';
}

static bool inside_boilerplate(const CfDomDocument *doc, int32_t idx)
{
    int32_t cur = idx;
    while (cur >= 0 && (size_t)cur < doc->node_count) {
        const CfDomNode *n = &doc->nodes[cur];
        if (eq_ci(n->tag, "body") || eq_ci(n->tag, "html") || eq_ci(n->tag, "document") ||
            eq_ci(n->tag, "main") || eq_ci(n->tag, "article")) {
            return false;
        }
        if (eq_ci(n->tag, "nav") || eq_ci(n->tag, "footer") || eq_ci(n->tag, "aside") ||
            eq_ci(n->tag, "form") || eq_ci(n->tag, "button") || eq_ci(n->tag, "script") ||
            eq_ci(n->tag, "style")) {
            return true;
        }
        if (strstr(n->class_name, "navbox") || strstr(n->class_name, "sidebar") ||
            strstr(n->class_name, "footer") || strstr(n->class_name, "vector-main-menu") ||
            strstr(n->class_name, "vector-header") || strstr(n->class_name, "vector-toc") ||
            strstr(n->class_name, "vector-page-toolbar") || strstr(n->class_name, "mw-jump-link") ||
            strstr(n->class_name, "vector-dropdown") || strstr(n->class_name, "catlinks") ||
            strstr(n->class_name, "infobox") || strstr(n->class_name, "toc") ||
            strstr(n->id, "mw-navigation") || strstr(n->id, "mw-panel") ||
            strstr(n->id, "footer") || strstr(n->id, "siteSub")) {
            return true;
        }
        cur = n->parent;
    }
    return false;
}

static size_t append_escaped(char *buf, size_t pos, size_t cap, const char *s)
{
    for (const char *p = s ? s : ""; *p && pos + 8 < cap; ++p) {
        if (*p == '<') { memcpy(buf + pos, "&lt;", 4); pos += 4; }
        else if (*p == '>') { memcpy(buf + pos, "&gt;", 4); pos += 4; }
        else if (*p == '&') { memcpy(buf + pos, "&amp;", 5); pos += 5; }
        else if (*p == '"') { memcpy(buf + pos, "&quot;", 6); pos += 6; }
        else buf[pos++] = *p;
    }
    buf[pos] = '\0';
    return pos;
}

static size_t count_words(const char *s)
{
    size_t w = 0;
    bool in_w = false;
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; ++p) {
        if (isspace(*p)) in_w = false;
        else if (!in_w) { in_w = true; w++; }
    }
    return w;
}

static bool is_inline_collectible(const char *tag)
{
    return eq_ci(tag, "#text") || eq_ci(tag, "a") || eq_ci(tag, "span") || eq_ci(tag, "b") || eq_ci(tag, "i") ||
           eq_ci(tag, "em") || eq_ci(tag, "strong") || eq_ci(tag, "code") || eq_ci(tag, "small") ||
           eq_ci(tag, "u") || eq_ci(tag, "s") || eq_ci(tag, "cite") || eq_ci(tag, "abbr") ||
           eq_ci(tag, "sup") || eq_ci(tag, "sub") || eq_ci(tag, "mark") || eq_ci(tag, "time") || eq_ci(tag, "br");
}

static void collect_block_text_rec(const CfDomDocument *doc, int32_t idx, char *out, size_t *pos, size_t cap, int depth)
{
    if (!doc || idx < 0 || (size_t)idx >= doc->node_count || depth > 16 || *pos + 4 >= cap) return;
    const CfDomNode *n = &doc->nodes[idx];
    if (n->style.display == CF_DISPLAY_NONE) return;
    if (depth > 0 && (eq_ci(n->tag, "sup") || strstr(n->class_name, "mw-editsection") != NULL ||
                      strstr(n->class_name, "reference") != NULL)) {
        return; /* limpa marcadores [editar] e [1] de Wikipedia no Modo Leitura */
    }
    if (eq_ci(n->tag, "br")) {
        if (*pos > 0 && out[*pos - 1] != ' ') out[(*pos)++] = ' ';
        out[*pos] = '\0';
        return;
    }
    if (n->text && n->text[0]) {
        bool punct = (n->text[0] == '.' || n->text[0] == ',' || n->text[0] == ';' || n->text[0] == ':' ||
                      n->text[0] == '!' || n->text[0] == '?' || n->text[0] == ')' || n->text[0] == ']');
        if (*pos > 0 && out[*pos - 1] != ' ' && !punct) {
            out[(*pos)++] = ' ';
        }
        size_t len = strlen(n->text);
        if (*pos + len >= cap - 1) len = (cap - 1) - *pos;
        memcpy(out + *pos, n->text, len);
        *pos += len;
        out[*pos] = '\0';
    }
    int32_t c = n->first_child;
    while (c >= 0 && *pos + 4 < cap) {
        if (is_inline_collectible(doc->nodes[c].tag)) {
            collect_block_text_rec(doc, c, out, pos, cap, depth + 1);
        }
        c = doc->nodes[c].next_sibling;
    }
}

static size_t collect_block_text(const CfDomDocument *doc, int32_t idx, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    size_t pos = 0;
    collect_block_text_rec(doc, idx, out, &pos, cap, 0);
    return pos;
}

bool cf_reader_is_article_candidate(const CfDomDocument *doc)
{
    if (!doc) return false;
    size_t words = 0;
    char tmp[2048];
    for (size_t i = 0; i < doc->node_count; ++i) {
        const CfDomNode *n = &doc->nodes[i];
        if (inside_boilerplate(doc, (int32_t)i)) continue;
        if (eq_ci(n->tag, "p") || eq_ci(n->tag, "article") || eq_ci(n->tag, "li") || eq_ci(n->tag, "blockquote")) {
            if (collect_block_text(doc, (int32_t)i, tmp, sizeof(tmp)) > 0) {
                words += count_words(tmp);
            }
        }
    }
    return words >= 25;
}

char *cf_reader_build_html(const CfDomDocument *doc, bool dark_theme)
{
    if (!doc) return NULL;
    size_t cap = 98304;
    char *buf = (char *)malloc(cap);
    if (!buf) return NULL;

    char block[4096];
    size_t total_words = 0;
    for (size_t i = 0; i < doc->node_count; ++i) {
        const CfDomNode *n = &doc->nodes[i];
        if (n->style.display == CF_DISPLAY_NONE || inside_boilerplate(doc, (int32_t)i)) continue;
        if (eq_ci(n->tag, "p") || eq_ci(n->tag, "li") || eq_ci(n->tag, "blockquote") ||
            eq_ci(n->tag, "h1") || eq_ci(n->tag, "h2") || eq_ci(n->tag, "h3")) {
            if (collect_block_text(doc, (int32_t)i, block, sizeof(block)) >= 4) {
                total_words += count_words(block);
            }
        }
    }
    size_t read_min = (total_words + 179u) / 180u;
    if (read_min < 1) read_min = 1;

    const char *bg = dark_theme ? "#111622" : "#faf6ee"; /* tom quente agradavel para leitura */
    const char *fg = dark_theme ? "#e5e9f0" : "#1f2937";
    const char *card = dark_theme ? "#182032" : "#f3ede0";
    const char *muted = dark_theme ? "#94a3b8" : "#475569";
    const char *accent = dark_theme ? "#60a5fa" : "#0048f7";

    size_t pos = 0;
    pos += (size_t)snprintf(buf + pos, cap - pos,
        "<!DOCTYPE html><html><head><title>Modo Leitura - %s</title>"
        "<style>"
        "body { background: %s; color: %s; }"
        "article { max-width: 780px; margin: 0 auto; padding: 14px; }"
        ".meta { background: %s; color: %s; padding: 10px; border-left: %s; border-radius: 8px; font-size: 13px; }"
        "h1 { font-size: 28px; color: %s; margin-top: 14px; }"
        "h2 { font-size: 22px; color: %s; margin-top: 16px; }"
        "h3 { font-size: 19px; color: %s; margin-top: 12px; }"
        "p { font-size: 18px; margin-top: 8px; margin-bottom: 10px; }"
        "blockquote { background: %s; padding: 12px; border-left: %s; border-radius: 8px; font-size: 17px; }"
        "</style></head><body><article>"
        "<div class=\"meta\">Modo Leitura CodeFable | %u palavras (~%u min de leitura) | Origem: ",
        doc->title[0] ? doc->title : "Artigo",
        bg, fg, card, muted, accent,
        accent, accent, fg, card, accent,
        (unsigned)total_words, (unsigned)read_min);

    pos = append_escaped(buf, pos, cap, doc->base_url);
    pos += (size_t)snprintf(buf + pos, cap - pos, "</div><h1>");
    pos = append_escaped(buf, pos, cap, doc->title[0] ? doc->title : "Artigo em Modo Leitura");
    pos += (size_t)snprintf(buf + pos, cap - pos, "</h1>");

    size_t emitted = 0;
    for (size_t i = 0; i < doc->node_count && pos + 512 < cap; ++i) {
        const CfDomNode *n = &doc->nodes[i];
        if (n->style.display == CF_DISPLAY_NONE || inside_boilerplate(doc, (int32_t)i)) continue;

        if (eq_ci(n->tag, "img")) {
            continue; /* Modo Leitura foca em tipografia limpa sem placeholders de imagem nao carregada */
        }
        if (eq_ci(n->tag, "h1") || eq_ci(n->tag, "h2") || eq_ci(n->tag, "h3")) {
            if (collect_block_text(doc, (int32_t)i, block, sizeof(block)) < 2) continue;
            if (strcmp(block, doc->title) == 0 || strncmp(doc->title, block, strlen(block)) == 0) continue;
            const char *htag = eq_ci(n->tag, "h1") ? "h2" : (eq_ci(n->tag, "h2") ? "h2" : "h3");
            pos += (size_t)snprintf(buf + pos, cap - pos, "<%s>", htag);
            pos = append_escaped(buf, pos, cap, block);
            pos += (size_t)snprintf(buf + pos, cap - pos, "</%s>", htag);
            emitted++;
        } else if (eq_ci(n->tag, "p") || eq_ci(n->tag, "blockquote") || eq_ci(n->tag, "li") || eq_ci(n->tag, "pre")) {
            if (collect_block_text(doc, (int32_t)i, block, sizeof(block)) < 4) continue;
            const char *ptag = eq_ci(n->tag, "blockquote") ? "blockquote" : "p";
            pos += (size_t)snprintf(buf + pos, cap - pos, "<%s>%s", ptag, eq_ci(n->tag, "li") ? "• " : "");
            pos = append_escaped(buf, pos, cap, block);
            pos += (size_t)snprintf(buf + pos, cap - pos, "</%s>", ptag);
            emitted++;
        }
    }

    /* Fallback para documentos longos cujo conteudo principal ficou em divs */
    if (emitted == 0) {
        for (size_t i = 0; i < doc->node_count && pos + 512 < cap; ++i) {
            const CfDomNode *n = &doc->nodes[i];
            if (n->style.display == CF_DISPLAY_NONE || inside_boilerplate(doc, (int32_t)i)) continue;
            if (n->text && strlen(n->text) >= 60) {
                pos += (size_t)snprintf(buf + pos, cap - pos, "<p>");
                pos = append_escaped(buf, pos, cap, n->text);
                pos += (size_t)snprintf(buf + pos, cap - pos, "</p>");
                emitted++;
            }
        }
    }

    if (emitted == 0) {
        pos += (size_t)snprintf(buf + pos, cap - pos,
            "<p>Esta pagina possui pouco texto estruturado para o Modo Leitura. "
            "Use o menu para voltar a visualizacao normal.</p>");
    }

    pos += (size_t)snprintf(buf + pos, cap - pos, "</article></body></html>");
    return buf;
}
