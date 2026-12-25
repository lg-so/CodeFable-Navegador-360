#include "cf_pdf.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CF_ENABLE_ZLIB
#include <zlib.h>
#endif

static bool str_ci_contains(const char *hay, const char *needle)
{
    if (!hay || !needle || !*needle) return false;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; ++p) {
        size_t i = 0;
        while (i < nl && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) ++i;
        if (i == nl) return true;
    }
    return false;
}

bool cf_pdf_is_document(const char *content_type, const char *url,
                        const uint8_t *data, size_t len)
{
    if (data && len >= 5 && memcmp(data, "%PDF-", 5) == 0) return true;
    if (content_type && str_ci_contains(content_type, "application/pdf")) return true;
    if (url && str_ci_contains(url, ".pdf") && data && len >= 4 && memcmp(data, "%PDF", 4) == 0) return true;
    return false;
}

static size_t append_html_esc(char *dst, size_t pos, size_t cap, const char *s, size_t slen)
{
    for (size_t i = 0; i < slen && pos + 8 < cap; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == '<') { memcpy(dst + pos, "&lt;", 4); pos += 4; }
        else if (c == '>') { memcpy(dst + pos, "&gt;", 4); pos += 4; }
        else if (c == '&') { memcpy(dst + pos, "&amp;", 5); pos += 5; }
        else if (c == '"') { memcpy(dst + pos, "&quot;", 6); pos += 6; }
        else if (c >= 0x20u || c == '\n' || c == '\t') {
            dst[pos++] = (char)c;
        }
    }
    dst[pos] = '\0';
    return pos;
}

static size_t append_utf8_cp(char *dst, size_t pos, size_t cap, uint32_t cp)
{
    if (cp == 0 || pos + 5 >= cap) return pos;
    if (cp < 0x80u) {
        dst[pos++] = (char)cp;
    } else if (cp < 0x800u) {
        dst[pos++] = (char)(0xC0u | (cp >> 6));
        dst[pos++] = (char)(0x80u | (cp & 0x3Fu));
    } else if (cp < 0x10000u) {
        dst[pos++] = (char)(0xE0u | (cp >> 12));
        dst[pos++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        dst[pos++] = (char)(0x80u | (cp & 0x3Fu));
    }
    dst[pos] = '\0';
    return pos;
}

static uint32_t winansi_to_unicode(uint8_t b)
{
    if (b < 0x80u || b >= 0xA0u) return b;
    static const uint16_t tbl[32] = {
        0x20AC, 0x0020, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
        0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x0020, 0x017D, 0x0020,
        0x0020, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x0020, 0x017E, 0x0178
    };
    return tbl[b - 0x80u];
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Extrai texto de um content stream PDF (operadores BT/ET, Tj, TJ, ', ", Td, T*). */
static size_t extract_pdf_stream_text(const uint8_t *s, size_t len, char *out, size_t cap)
{
    size_t pos = 0;
    bool in_bt = false;
    size_t i = 0;
    while (i < len && pos + 16 < cap) {
        /* Detecta BT e ET delimitados */
        if (i + 2 <= len && s[i] == 'B' && s[i + 1] == 'T' &&
            (i == 0 || isspace(s[i - 1]) || s[i - 1] == '\n') &&
            (i + 2 == len || isspace(s[i + 2]) || s[i + 2] == '/')) {
            in_bt = true;
            i += 2;
            continue;
        }
        if (in_bt && i + 2 <= len && s[i] == 'E' && s[i + 1] == 'T' &&
            (i == 0 || isspace(s[i - 1])) &&
            (i + 2 == len || isspace(s[i + 2]))) {
            in_bt = false;
            if (pos > 0 && out[pos - 1] != '\n') out[pos++] = '\n';
            i += 2;
            continue;
        }
        if (!in_bt) { ++i; continue; }

        /* String literal PDF: (...) */
        if (s[i] == '(') {
            ++i;
            int depth = 1;
            while (i < len && depth > 0 && pos + 8 < cap) {
                uint8_t c = s[i++];
                if (c == '\\' && i < len) {
                    uint8_t e = s[i++];
                    if (e == 'n') out[pos++] = '\n';
                    else if (e == 'r') out[pos++] = '\n';
                    else if (e == 't') out[pos++] = ' ';
                    else if (e == '(' || e == ')' || e == '\\') out[pos++] = (char)e;
                    else if (e >= '0' && e <= '7') {
                        int val = e - '0';
                        for (int k = 0; k < 2 && i < len && s[i] >= '0' && s[i] <= '7'; ++k) {
                            val = val * 8 + (s[i++] - '0');
                        }
                        pos = append_utf8_cp(out, pos, cap, winansi_to_unicode((uint8_t)(val & 0xFF)));
                    }
                } else if (c == '(') {
                    depth++;
                    out[pos++] = '(';
                } else if (c == ')') {
                    depth--;
                    if (depth > 0) out[pos++] = ')';
                } else if (c >= 0x20u) {
                    pos = append_utf8_cp(out, pos, cap, winansi_to_unicode(c));
                }
            }
            continue;
        }

        /* String hexadecimal PDF: <...> (nao dicionario <<) */
        if (s[i] == '<' && i + 1 < len && s[i + 1] != '<') {
            ++i;
            uint8_t hbytes[256];
            size_t hb = 0;
            while (i < len && s[i] != '>' && hb < sizeof(hbytes)) {
                while (i < len && isspace(s[i])) ++i;
                if (i >= len || s[i] == '>') break;
                int hi = hex_val((char)s[i++]);
                while (i < len && isspace(s[i])) ++i;
                int lo = (i < len && s[i] != '>') ? hex_val((char)s[i++]) : 0;
                if (hi >= 0) hbytes[hb++] = (uint8_t)((hi << 4) | (lo >= 0 ? lo : 0));
            }
            if (i < len && s[i] == '>') ++i;
            if (hb >= 2 && hbytes[0] == 0xFE && hbytes[1] == 0xFF) {
                for (size_t k = 2; k + 1 < hb; k += 2) {
                    uint32_t cp = ((uint32_t)hbytes[k] << 8) | hbytes[k + 1];
                    if (cp >= 0x20u) pos = append_utf8_cp(out, pos, cap, cp);
                }
            } else {
                for (size_t k = 0; k < hb; ++k) {
                    if (hbytes[k] >= 0x20u) pos = append_utf8_cp(out, pos, cap, winansi_to_unicode(hbytes[k]));
                }
            }
            continue;
        }

        /* Operadores de quebra de linha / espacamento */
        if (i + 2 <= len && ((s[i] == 'T' && (s[i + 1] == '*' || s[i + 1] == 'd' || s[i + 1] == 'D')))) {
            if (pos > 0 && out[pos - 1] != '\n' && out[pos - 1] != ' ') out[pos++] = '\n';
            i += 2;
            continue;
        }
        /* Ajuste de kerning grande dentro de array TJ: ex. -250 significa espaco entre palavras */
        if (s[i] == '-' && i + 3 < len && isdigit(s[i + 1]) && isdigit(s[i + 2]) && isdigit(s[i + 3])) {
            int kern = atoi((const char *)(s + i + 1));
            if (kern >= 180 && pos > 0 && out[pos - 1] != ' ' && out[pos - 1] != '\n') {
                out[pos++] = ' ';
            }
        }
        ++i;
    }
    out[pos] = '\0';
    return pos;
}

static bool has_readable_text(const char *s, size_t len)
{
    size_t alpha = 0;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (isalnum(c) || c >= 0xC0u) alpha++;
    }
    return alpha >= 4;
}

static const uint8_t *find_bytes(const uint8_t *hay, size_t hlen, const char *needle)
{
    size_t nlen = strlen(needle);
    if (nlen == 0 || hlen < nlen) return NULL;
    for (size_t i = 0; i + nlen <= hlen; ++i) {
        if (hay[i] == (uint8_t)needle[0] && memcmp(hay + i, needle, nlen) == 0) {
            return hay + i;
        }
    }
    return NULL;
}

char *cf_pdf_render_to_html(const uint8_t *data, size_t len, const char *url,
                            bool dark_theme, size_t *out_page_count)
{
    if (out_page_count) *out_page_count = 0;
    if (!data || len < 8) return NULL;

    bool encrypted = (find_bytes(data, len, "/Encrypt") != NULL);

    size_t cap = 131072;
    char *html = (char *)malloc(cap);
    if (!html) return NULL;

    const char *bg = dark_theme ? "#0d1322" : "#f8fafc";
    const char *fg = dark_theme ? "#e5e9f0" : "#0f172a";
    const char *card = dark_theme ? "#131c31" : "#ffffff";
    const char *bd = dark_theme ? "#233252" : "#cbd5e1";
    const char *muted = dark_theme ? "#94a3b8" : "#475569";

    size_t pos = 0;
    pos += (size_t)snprintf(html + pos, cap - pos,
        "<!DOCTYPE html><html><head><title>Documento PDF - CodeFable Navegador 360</title>"
        "<style>"
        "body { background: %s; color: %s; }"
        "main { max-width: 860px; margin: 0 auto; padding: 14px; }"
        ".pdf-head { background: %s; border-color: #0048f7; border-radius: 12px; padding: 14px; margin-bottom: 14px; }"
        ".pdf-page { background: %s; border-color: %s; border-radius: 12px; padding: 18px; margin-top: 12px; box-shadow: 1; }"
        ".pdf-tag { color: #38bdf8; font-size: 13px; font-weight: bold; }"
        ".pdf-url { color: %s; font-size: 13px; }"
        "p { font-size: 16px; margin-top: 8px; margin-bottom: 8px; }"
        "</style></head><body><main>"
        "<div class=\"pdf-head\">"
        "<div class=\"pdf-tag\">Leitor Nativo de Documentos PDF</div>"
        "<div class=\"pdf-url\">",
        bg, fg, card, card, bd, muted);
    pos = append_html_esc(html, pos, cap, url ? url : "documento.pdf", strlen(url ? url : "documento.pdf"));
    pos += (size_t)snprintf(html + pos, cap - pos, " (%u KiB)</div></div>", (unsigned)((len + 1023u) / 1024u));

    size_t pages = 0;
    if (encrypted) {
        pos += (size_t)snprintf(html + pos, cap - pos,
            "<div class=\"pdf-page\"><p>Este documento PDF está protegido por senha ou criptografia. "
            "Documentos protegidos não podem ser exibidos diretamente no console.</p></div>");
    } else {
        const uint8_t *cur = data;
        const uint8_t *end = data + len;
        char *text_buf = (char *)malloc(32768);
        uint8_t *inflated = (uint8_t *)malloc(262144);

        while (cur < end && pages < 40 && pos + 1024 < cap && text_buf && inflated) {
            const uint8_t *st = find_bytes(cur, (size_t)(end - cur), "stream");
            if (!st) break;
            /* Verifica dicionario anterior para FlateDecode e ignora streams de imagem */
            const uint8_t *dict_start = (st - data > 512) ? (st - 512) : data;
            size_t dict_len = (size_t)(st - dict_start);
            bool is_image = (find_bytes(dict_start, dict_len, "/Subtype /Image") != NULL ||
                             find_bytes(dict_start, dict_len, "/Subtype/Image") != NULL);
            bool is_flate = (find_bytes(dict_start, dict_len, "/FlateDecode") != NULL);

            const uint8_t *sdata = st + 6;
            if (sdata < end && *sdata == '\r') ++sdata;
            if (sdata < end && *sdata == '\n') ++sdata;
            const uint8_t *est = find_bytes(sdata, (size_t)(end - sdata), "endstream");
            if (!est) break;
            size_t slen = (size_t)(est - sdata);
            cur = est + 9;
            if (is_image || slen == 0 || slen > 512u * 1024u) continue;

            const uint8_t *content = sdata;
            size_t content_len = slen;

            if (is_flate) {
#ifdef CF_ENABLE_ZLIB
                uLongf dlen = 262144;
                if (uncompress(inflated, &dlen, sdata, (uLong)slen) == Z_OK) {
                    content = inflated;
                    content_len = (size_t)dlen;
                } else {
                    continue;
                }
#else
                continue;
#endif
            }

            size_t tlen = extract_pdf_stream_text(content, content_len, text_buf, 32768);
            if (!has_readable_text(text_buf, tlen)) continue;

            pages++;
            pos += (size_t)snprintf(html + pos, cap - pos,
                "<div class=\"pdf-page\"><div class=\"pdf-tag\">Seção / Página %u</div>", (unsigned)pages);

            /* Divide em paragrafos por linhas nao vazias */
            const char *lp = text_buf;
            while (*lp && pos + 256 < cap) {
                while (*lp == '\n' || *lp == '\r' || *lp == ' ') ++lp;
                if (!*lp) break;
                const char *nl = strchr(lp, '\n');
                size_t ll = nl ? (size_t)(nl - lp) : strlen(lp);
                if (ll > 0) {
                    pos += (size_t)snprintf(html + pos, cap - pos, "<p>");
                    pos = append_html_esc(html, pos, cap, lp, ll);
                    pos += (size_t)snprintf(html + pos, cap - pos, "</p>");
                }
                if (!nl) break;
                lp = nl + 1;
            }
            pos += (size_t)snprintf(html + pos, cap - pos, "</div>");
        }
        free(text_buf);
        free(inflated);

        if (pages == 0) {
            pos += (size_t)snprintf(html + pos, cap - pos,
                "<div class=\"pdf-page\"><p>Este PDF contém apenas imagens digitalizadas ou usa um filtro de "
                "compressão avançado sem camada de texto extraível.</p></div>");
        }
    }

    pos += (size_t)snprintf(html + pos, cap - pos, "</main></body></html>");
    if (out_page_count) *out_page_count = pages;
    return html;
}
