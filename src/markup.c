#include "markup.h"
#include <ctype.h>
#include <string.h>

void markup_tok_clear(MarkupTok *t) {
    if (!t) return;
    for (int i = 0; i < t->nattrs; i++) {
        free(t->attrs[i].name);
        free(t->attrs[i].value);
    }
    t->nattrs = 0;
    free(t->text);
    t->text = NULL;
    t->text_len = 0;
    t->name[0] = 0;
    t->self_close = false;
    t->type = MT_EOF;
}

static bool starts_ci(const wchar_t *p, const wchar_t *lit) {
    while (*lit) {
        wchar_t a = *p++, b = *lit++;
        if (a >= L'A' && a <= L'Z') a += 32;
        if (b >= L'A' && b <= L'Z') b += 32;
        if (a != b) return false;
    }
    return true;
}

static void append_utf8_cp(WStrBuf *out, uint32_t cp) {
    if (cp == 0) cp = 0xFFFD;
    if (cp <= 0xFFFF) {
        if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD;
        wsb_putc(out, (wchar_t)cp);
    } else if (cp <= 0x10FFFF) {
        cp -= 0x10000;
        wsb_putc(out, (wchar_t)(0xD800 + (cp >> 10)));
        wsb_putc(out, (wchar_t)(0xDC00 + (cp & 0x3FF)));
    } else {
        wsb_putc(out, 0xFFFD);
    }
}

void markup_decode_entities(const wchar_t *s, size_t len, WStrBuf *out) {
    size_t i = 0;
    while (i < len) {
        wchar_t c = s[i];
        if (c != L'&') {
            wsb_putc(out, c);
            i++;
            continue;
        }
        /* find ';' within next 12 chars */
        size_t j = i + 1;
        while (j < len && j < i + 14 && s[j] != L';' && s[j] != L'&' && !wc_is_space(s[j])) j++;
        if (j >= len || s[j] != L';') {
            wsb_putc(out, c);
            i++;
            continue;
        }
        size_t n = j - i - 1;
        bool matched = true;
        if (n >= 2 && s[i + 1] == L'#') {
            uint32_t v = 0;
            size_t k = i + 2;
            if (k < j && (s[k] == L'x' || s[k] == L'X')) {
                k++;
                if (k >= j) matched = false;
                for (; k < j && matched; k++) {
                    wchar_t d = s[k];
                    int hv;
                    if (d >= L'0' && d <= L'9') hv = d - L'0';
                    else if (d >= L'a' && d <= L'f') hv = d - L'a' + 10;
                    else if (d >= L'A' && d <= L'F') hv = d - L'A' + 10;
                    else { matched = false; break; }
                    v = (v << 4) | (uint32_t)hv;
                    if (v > 0x10FFFF) { matched = false; break; }
                }
            } else {
                for (; k < j && matched; k++) {
                    if (s[k] < L'0' || s[k] > L'9') { matched = false; break; }
                    v = v * 10 + (uint32_t)(s[k] - L'0');
                    if (v > 0x10FFFF) { matched = false; break; }
                }
            }
            if (matched) append_utf8_cp(out, v);
        } else {
            wchar_t ent[16];
            if (n < 15) {
                memcpy(ent, s + i + 1, n * sizeof(wchar_t));
                ent[n] = 0;
                for (size_t k = 0; k < n; k++) if (ent[k] >= L'A' && ent[k] <= L'Z') ent[k] += 32;
                if (wcs_equal_ci(ent, L"amp")) { wsb_putc(out, L'&'); }
                else if (wcs_equal_ci(ent, L"lt")) { wsb_putc(out, L'<'); }
                else if (wcs_equal_ci(ent, L"gt")) { wsb_putc(out, L'>'); }
                else if (wcs_equal_ci(ent, L"quot")) { wsb_putc(out, L'"'); }
                else if (wcs_equal_ci(ent, L"apos")) { wsb_putc(out, L'\''); }
                else if (wcs_equal_ci(ent, L"nbsp")) { wsb_putc(out, 0x00A0); }
                else if (wcs_equal_ci(ent, L"mdash")) { wsb_putc(out, 0x2014); }
                else if (wcs_equal_ci(ent, L"ndash")) { wsb_putc(out, 0x2013); }
                else if (wcs_equal_ci(ent, L"hellip")) { wsb_putc(out, 0x2026); }
                else if (wcs_equal_ci(ent, L"lsquo")) { wsb_putc(out, 0x2018); }
                else if (wcs_equal_ci(ent, L"rsquo")) { wsb_putc(out, 0x2019); }
                else if (wcs_equal_ci(ent, L"ldquo")) { wsb_putc(out, 0x201C); }
                else if (wcs_equal_ci(ent, L"rdquo")) { wsb_putc(out, 0x201D); }
                else if (wcs_equal_ci(ent, L"copy")) { wsb_putc(out, 0x00A9); }
                else if (wcs_equal_ci(ent, L"middot")) { wsb_putc(out, 0x00B7); }
                else if (wcs_equal_ci(ent, L"bull")) { wsb_putc(out, 0x2022); }
                else matched = false;
            } else matched = false;
        }
        if (matched) {
            i = j + 1;
        } else {
            wsb_putc(out, c);
            i++;
        }
    }
}

static bool name_start(wchar_t c) {
    return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || c == L'_' || c == L':' || c >= 0x80;
}
static bool name_char(wchar_t c) {
    return name_start(c) || (c >= L'0' && c <= L'9') || c == L'-' || c == L'.';
}

static bool looks_like_tag(const wchar_t *p) {
    /* p points at '<' */
    if (p[1] == L'/' || p[1] == L'!' || p[1] == L'?') return true;
    return name_start(p[1]);
}

bool markup_next(const wchar_t **pp, MarkupTok *t) {
    markup_tok_clear(t);
    const wchar_t *p = *pp;
    while (*p) {
        if (*p != L'<') {
            const wchar_t *start = p;
            while (*p) {
                if (*p == L'<') {
                    if (looks_like_tag(p)) break;
                }
                p++;
            }
            WStrBuf out;
            wsb_init(&out);
            markup_decode_entities(start, (size_t)(p - start), &out);
            t->type = MT_TEXT;
            t->text_len = out.len;
            t->text = wsb_take(&out);
            *pp = p;
            return true;
        }
        /* comment */
        if (starts_ci(p, L"<!--")) {
            const wchar_t *e = wcsstr(p + 4, L"-->");
            if (!e) { p += wcslen(p); break; }
            p = e + 3;
            continue;
        }
        /* CDATA */
        if (starts_ci(p, L"<![CDATA[")) {
            const wchar_t *start = p + 9;
            const wchar_t *e = wcsstr(start, L"]]>");
            if (!e) e = start + wcslen(start);
            t->type = MT_TEXT;
            t->text = xwcsndup(start, (size_t)(e - start));
            t->text_len = (size_t)(e - start);
            p = *e ? e + 3 : e;
            *pp = p;
            return true;
        }
        /* processing instruction */
        if (p[1] == L'?') {
            const wchar_t *e = wcsstr(p + 2, L"?>");
            p = e ? e + 2 : p + wcslen(p);
            continue;
        }
        /* doctype / declaration */
        if (p[1] == L'!') {
            const wchar_t *q = p + 2;
            int bracket = 0;
            while (*q) {
                if (*q == L'[') bracket++;
                else if (*q == L']' && bracket > 0) bracket--;
                else if (*q == L'>' && bracket == 0) { q++; break; }
                q++;
            }
            p = q;
            continue;
        }
        /* end tag */
        if (p[1] == L'/') {
            const wchar_t *q = p + 2;
            while (*q && wc_is_space(*q)) q++;
            const wchar_t *ns = q;
            while (*q && name_char(*q)) q++;
            size_t n = (size_t)(q - ns);
            if (n >= ARRAY_LEN(t->name)) n = ARRAY_LEN(t->name) - 1;
            memcpy(t->name, ns, n * sizeof(wchar_t));
            t->name[n] = 0;
            while (*q && *q != L'>') q++;
            if (*q == L'>') q++;
            t->type = MT_END;
            *pp = q;
            return true;
        }
        if (!name_start(p[1])) {
            /* literal '<' in text */
            const wchar_t *start = p;
            p++;
            while (*p) {
                if (*p == L'<') {
                    if (looks_like_tag(p)) break;
                }
                p++;
            }
            WStrBuf out;
            wsb_init(&out);
            markup_decode_entities(start, (size_t)(p - start), &out);
            t->type = MT_TEXT;
            t->text_len = out.len;
            t->text = wsb_take(&out);
            *pp = p;
            return true;
        }
        /* start tag */
        const wchar_t *q = p + 1;
        const wchar_t *ns = q;
        while (*q && name_char(*q)) q++;
        size_t n = (size_t)(q - ns);
        if (n >= ARRAY_LEN(t->name)) n = ARRAY_LEN(t->name) - 1;
        memcpy(t->name, ns, n * sizeof(wchar_t));
        t->name[n] = 0;
        t->nattrs = 0;
        while (*q) {
            while (*q && wc_is_space(*q)) q++;
            if (!*q) break;
            if (*q == L'>') { q++; break; }
            if (*q == L'/' && q[1] == L'>') { t->self_close = true; q += 2; break; }
            if (*q == L'/') { q++; continue; }
            const wchar_t *as = q;
            while (*q && !wc_is_space(*q) && *q != L'=' && *q != L'>' && *q != L'/') q++;
            size_t an = (size_t)(q - as);
            if (an == 0) { q++; continue; }
            wchar_t *aname = xwcsndup(as, an);
            while (*q && wc_is_space(*q)) q++;
            wchar_t *aval = xwcsdup(L"");
            if (*q == L'=') {
                q++;
                while (*q && wc_is_space(*q)) q++;
                const wchar_t *vs;
                size_t vn;
                if (*q == L'"' || *q == L'\'') {
                    wchar_t quote = *q++;
                    vs = q;
                    while (*q && *q != quote) q++;
                    vn = (size_t)(q - vs);
                    if (*q == quote) q++;
                } else {
                    vs = q;
                    while (*q && !wc_is_space(*q) && *q != L'>') q++;
                    vn = (size_t)(q - vs);
                }
                WStrBuf vb;
                wsb_init(&vb);
                markup_decode_entities(vs, vn, &vb);
                free(aval);
                aval = wsb_take(&vb);
            }
            if (t->nattrs < MARKUP_MAX_ATTRS) {
                t->attrs[t->nattrs].name = aname;
                t->attrs[t->nattrs].value = aval;
                t->nattrs++;
            } else {
                free(aname);
                free(aval);
            }
        }
        t->type = MT_START;
        *pp = q;
        return true;
    }
    t->type = MT_EOF;
    *pp = p;
    return false;
}

const wchar_t *markup_attr(const MarkupTok *t, const wchar_t *name) {
    if (!t || !name) return NULL;
    for (int i = 0; i < t->nattrs; i++)
        if (wcs_equal_ci(t->attrs[i].name, name)) return t->attrs[i].value;
    size_t nl = wcslen(name);
    for (int i = 0; i < t->nattrs; i++) {
        const wchar_t *an = t->attrs[i].name;
        size_t al = wcslen(an);
        if (al > nl && an[al - nl - 1] == L':' && wcs_equal_ci(an + al - nl, name))
            return t->attrs[i].value;
    }
    return NULL;
}

bool markup_tag_is(const wchar_t *tag, const wchar_t *name) {
    if (!tag || !name) return false;
    if (wcs_equal_ci(tag, name)) return true;
    const wchar_t *colon = wcschr(tag, L':');
    if (colon && wcschr(name, L':') == NULL) return wcs_equal_ci(colon + 1, name);
    return false;
}

void markup_skip_until_close(const wchar_t **pp, const wchar_t *tag) {
    const wchar_t *p = *pp;
    size_t tl = wcslen(tag);
    while (*p) {
        if (*p == L'<' && p[1] == L'/') {
            const wchar_t *q = p + 2;
            while (*q && wc_is_space(*q)) q++;
            const wchar_t *ns = q;
            while (*q && name_char(*q)) q++;
            if ((size_t)(q - ns) == tl) {
                bool eq = true;
                for (size_t i = 0; i < tl; i++) {
                    wchar_t a = ns[i], b = tag[i];
                    if (a >= L'A' && a <= L'Z') a += 32;
                    if (b >= L'A' && b <= L'Z') b += 32;
                    if (a != b) { eq = false; break; }
                }
                if (eq) {
                    while (*q && *q != L'>') q++;
                    if (*q == L'>') q++;
                    *pp = q;
                    return;
                }
            }
        }
        p++;
    }
    *pp = p;
}