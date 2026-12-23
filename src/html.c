#include "book.h"
#include "markup.h"
#include <string.h>
#include <stdio.h>

static void lower_local(const wchar_t *tag, wchar_t *out, size_t cap) {
    if (!tag) tag = L"";
    const wchar_t *colon = wcsrchr(tag, L':');
    if (colon) tag = colon + 1;
    size_t n = 0;
    while (tag[n] && n + 1 < cap) {
        wchar_t c = tag[n];
        if (c >= L'A' && c <= L'Z') c += 32;
        out[n] = c;
        n++;
    }
    out[n] = 0;
}

/* ================= HTML parser ================= */
typedef struct HBlock {
    uint8_t kind, align, list_level;
    wchar_t marker[12];
} HBlock;

typedef struct HElem {
    wchar_t name[24];
    uint32_t saved_flags;
    bool is_block;
    HBlock saved_block;
    bool is_list;
    bool is_link;
    uint32_t link_start;
    char *link_href;
    bool saves_preserve;
    int saved_preserve;
} HElem;

typedef struct HParser {
    Chapter *ch;
    const HtmlParseOptions *opts;
    ParaBuilder pb;
    bool pb_active;
    uint32_t flags;
    bool pending_space;
    int preserve;
    HBlock block;
    HElem *stack;
    int nstack, cap;
    struct { bool ordered; int next; } lists[12];
    int list_depth;
} HParser;

static HElem *hp_push(HParser *P, const wchar_t *lname) {
    if (P->nstack >= P->cap) {
        P->cap = P->cap ? P->cap * 2 : 32;
        P->stack = xrealloc(P->stack, (size_t)P->cap * sizeof(HElem));
    }
    HElem *e = &P->stack[P->nstack++];
    memset(e, 0, sizeof(*e));
    wide_copy(e->name, ARRAY_LEN(e->name), lname);
    e->saved_flags = P->flags;
    e->saved_block = P->block;
    e->saved_preserve = P->preserve;
    return e;
}

static int hp_find(HParser *P, const wchar_t *lname) {
    for (int i = P->nstack - 1; i >= 0; i--)
        if (wcs_equal_ci(P->stack[i].name, lname)) return i;
    return -1;
}

static void hp_flush(HParser *P) {
    if (P->pb_active) {
        chapter_flush_para(P->ch, &P->pb);
        para_reset(&P->pb, P->block.kind, P->block.align);
        P->pb_active = false;
    }
    P->pending_space = false;
}

static void hp_ensure(HParser *P) {
    if (!P->pb_active) {
        para_reset(&P->pb, P->block.kind, P->block.align);
        P->pb.list_level = P->block.list_level;
        wide_copy(P->pb.marker, ARRAY_LEN(P->pb.marker), P->block.marker);
        P->pb.flags = 0;
        P->pb_active = true;
    }
}

static bool punct_open(wchar_t c) {
    switch (c) {
        case L'（': case L'「': case L'『': case L'《': case L'【': case L'“': case L'‘':
        case L'〈': case L'〔': case L'［': case L'｛': case L'(': case L'[':
            return true;
        default: return false;
    }
}
static bool punct_close(wchar_t c) {
    switch (c) {
        case L'，': case L'。': case L'！': case L'？': case L'；': case L'：': case L'、':
        case L'）': case L'」': case L'』': case L'》': case L'】': case L'”': case L'’':
        case L'〉': case L'〕': case L'］': case L'｝': case L'…': case L'—':
        case L',': case L'.': case L'!': case L'?': case L';': case L':': case L')': case L']':
            return true;
        default: return false;
    }
}
static bool need_space(wchar_t prev, wchar_t next) {
    if (prev == L'\n') return false;
    if (wc_is_cjk(prev) && wc_is_cjk(next)) return false;
    if (punct_open(prev) || punct_close(next)) return false;
    return true;
}

static void hp_text_char(HParser *P, wchar_t c) {
    if (P->preserve > 0) {
        if (c == L'\r') return;
        if (c == L'\n') { hp_flush(P); return; }
        if (c == L'\t') {
            uint32_t col = P->pb_active ? (uint32_t)P->pb.text.len : 0;
            int n = 4 - (int)(col % 4);
            hp_ensure(P);
            for (int i = 0; i < n; i++) para_add_char(&P->pb, L' ', P->flags | SF_CODE);
            return;
        }
        hp_ensure(P);
        para_add_char(&P->pb, c, P->flags | SF_CODE);
        return;
    }
    if (wc_is_space(c)) {
        if (P->pb_active && P->pb.text.len > 0) P->pending_space = true;
        return;
    }
    if (P->pending_space) {
        P->pending_space = false;
        if (P->pb_active && P->pb.text.len > 0) {
            wchar_t last = P->pb.text.s[P->pb.text.len - 1];
            if (need_space(last, c)) {
                hp_ensure(P);
                para_add_char(&P->pb, L' ', P->flags);
            }
        }
    }
    hp_ensure(P);
    para_add_char(&P->pb, c, P->flags);
}

static void hp_add_image(HParser *P, const wchar_t *src, const wchar_t *alt) {
    hp_flush(P);
    int idx = -1;
    if (src && src[0] && P->opts && P->opts->ctx) {
        char *s8 = wide_to_utf8(src);
        if (s8) {
            idx = parse_resolve_image(P->opts->ctx, s8, P->opts->zip_base, 1600);
            free(s8);
        }
    }
    if (idx >= 0) {
        chapter_add_image(P->ch, idx, false);
    } else if (alt && alt[0]) {
        ParaBuilder b;
        memset(&b, 0, sizeof(b));
        para_reset(&b, PARA_CENTER, 1);
        para_add_text(&b, alt, (int)wcslen(alt), SF_ITALIC | SF_SMALL);
        chapter_flush_para(P->ch, &b);
        para_free(&b);
    }
}

static uint32_t tag_flags_base(const wchar_t *n) {
    if (wcs_equal_ci(n, L"b") || wcs_equal_ci(n, L"strong")) return SF_BOLD;
    if (wcs_equal_ci(n, L"i") || wcs_equal_ci(n, L"em") || wcs_equal_ci(n, L"cite") ||
        wcs_equal_ci(n, L"var") || wcs_equal_ci(n, L"dfn")) return SF_ITALIC;
    if (wcs_equal_ci(n, L"u") || wcs_equal_ci(n, L"ins")) return SF_UNDERLINE;
    if (wcs_equal_ci(n, L"s") || wcs_equal_ci(n, L"strike") || wcs_equal_ci(n, L"del")) return SF_STRIKE;
    if (wcs_equal_ci(n, L"code") || wcs_equal_ci(n, L"kbd") || wcs_equal_ci(n, L"samp") ||
        wcs_equal_ci(n, L"tt")) return SF_CODE;
    if (wcs_equal_ci(n, L"sup")) return SF_SUPER;
    if (wcs_equal_ci(n, L"sub")) return SF_SUB;
    if (wcs_equal_ci(n, L"small")) return SF_SMALL;
    if (wcs_equal_ci(n, L"th")) return SF_BOLD;
    return 0;
}

static uint32_t style_flags(const wchar_t *style) {
    uint32_t f = 0;
    if (!style) return 0;
    if (wcs_contains_ci(style, L"bold") || wcs_contains_ci(style, L"font-weight: 6") ||
        wcs_contains_ci(style, L"font-weight:6") || wcs_contains_ci(style, L"font-weight: 7") ||
        wcs_contains_ci(style, L"font-weight:7") || wcs_contains_ci(style, L"font-weight: 8") ||
        wcs_contains_ci(style, L"font-weight:8") || wcs_contains_ci(style, L"font-weight: 9") ||
        wcs_contains_ci(style, L"font-weight:9"))
        f |= SF_BOLD;
    if (wcs_contains_ci(style, L"italic") || wcs_contains_ci(style, L"oblique")) f |= SF_ITALIC;
    if (wcs_contains_ci(style, L"underline")) f |= SF_UNDERLINE;
    if (wcs_contains_ci(style, L"line-through")) f |= SF_STRIKE;
    return f;
}

static int style_align(const wchar_t *style) {
    if (!style) return -1;
    if (!wcs_contains_ci(style, L"text-align")) return -1;
    if (wcs_contains_ci(style, L"center")) return 1;
    if (wcs_contains_ci(style, L"right")) return 2;
    if (wcs_contains_ci(style, L"justify") || wcs_contains_ci(style, L"left")) return 0;
    return -1;
}

static bool tag_is_inline(const wchar_t *n) {
    static const wchar_t *names[] = {
        L"b", L"strong", L"i", L"em", L"cite", L"var", L"dfn", L"u", L"ins", L"s", L"strike",
        L"del", L"code", L"kbd", L"samp", L"tt", L"sup", L"sub", L"small", L"span", L"font",
        L"mark", L"a", L"label", L"q", L"abbr", L"time", L"th", L"td", L"ruby"
    };
    for (int i = 0; i < ARRAY_LEN(names); i++) if (wcs_equal_ci(n, names[i])) return true;
    return false;
}

static bool tag_is_block(const wchar_t *n) {
    static const wchar_t *names[] = {
        L"p", L"div", L"section", L"article", L"main", L"header", L"footer", L"aside", L"figure",
        L"figcaption", L"center", L"address", L"dl", L"dt", L"dd", L"table", L"tr", L"tbody",
        L"thead", L"tfoot", L"details", L"summary", L"body", L"html", L"fieldset", L"form",
        L"nav", L"caption", L"hgroup"
    };
    for (int i = 0; i < ARRAY_LEN(names); i++) if (wcs_equal_ci(n, names[i])) return true;
    return false;
}

static int heading_level(const wchar_t *n) {
    if (n[0] == L'h' && n[1] >= L'1' && n[1] <= L'6' && n[2] == 0) return n[1] - L'0';
    return 0;
}

static void hp_close_top(HParser *P, HElem *e) {
    if (e->is_link) {
        uint32_t now = P->pb_active ? (uint32_t)P->pb.text.len : 0;
        if (P->pb_active && e->link_href && e->link_start <= now && now > e->link_start)
            para_add_link(&P->pb, e->link_start, now - e->link_start, e->link_href);
    }
    if (e->is_block) {
        hp_flush(P);
        P->block = e->saved_block;
    }
    if (e->is_list) {
        if (P->list_depth > 0) P->list_depth--;
    }
    if (e->saves_preserve) P->preserve = e->saved_preserve;
    P->flags = e->saved_flags;
    free(e->link_href);
    e->link_href = NULL;
}

static void hp_start_block(HParser *P, const wchar_t *lname, int kind, int align, uint32_t extra_flags) {
    hp_flush(P);
    HElem *e = hp_push(P, lname);
    e->is_block = true;
    e->saved_block = P->block;
    P->block.kind = (uint8_t)kind;
    P->block.align = (uint8_t)(align < 0 ? 0 : align);
    P->block.list_level = 0;
    P->block.marker[0] = 0;
    P->flags |= extra_flags;
}

bool html_parse_chapter(Chapter *ch, const wchar_t *html, size_t len, const HtmlParseOptions *opts) {
    HParser P;
    memset(&P, 0, sizeof(P));
    P.ch = ch;
    P.opts = opts;
    para_reset(&P.pb, PARA_P, 0);
    P.block.kind = PARA_P;
    P.block.align = 0;

    const wchar_t *p = html;
    const wchar_t *end = html + len;
    MarkupTok t;
    memset(&t, 0, sizeof(t));
    /* markup_next expects NUL-terminated; html from decode is NUL-terminated */
    (void)end;
    while (markup_next(&p, &t)) {
        wchar_t lname[32];
        if (t.type == MT_START) {
            lower_local(t.name, lname, ARRAY_LEN(lname));
            /* raw text elements to skip completely */
            if (wcs_equal_ci(lname, L"script") || wcs_equal_ci(lname, L"style") ||
                wcs_equal_ci(lname, L"head") || wcs_equal_ci(lname, L"title") ||
                wcs_equal_ci(lname, L"rt") || wcs_equal_ci(lname, L"rp") ||
                wcs_equal_ci(lname, L"noscript") || wcs_equal_ci(lname, L"template") ||
                wcs_equal_ci(lname, L"iframe") || wcs_equal_ci(lname, L"svgtitle")) {
                if (!t.self_close) markup_skip_until_close(&p, t.name);
                continue;
            }
            /* anchors on any element */
            const wchar_t *idattr = markup_attr(&t, L"id");
            if (idattr && idattr[0]) {
                char *id8 = wide_to_utf8(idattr);
                if (id8) {
                    uint32_t off = ch->text_len + (P.pb_active ? (uint32_t)P.pb.text.len : 0);
                    chapter_add_anchor(ch, id8, off);
                    free(id8);
                }
            }
            if (wcs_equal_ci(lname, L"br")) {
                if (P.preserve > 0) { hp_flush(&P); }
                else { hp_ensure(&P); P.pending_space = false; para_add_char(&P.pb, L'\n', P.flags); }
                continue;
            }
            if (wcs_equal_ci(lname, L"wbr")) continue;
            if (wcs_equal_ci(lname, L"hr")) {
                hp_flush(&P);
                chapter_add_hr(ch);
                continue;
            }
            if (wcs_equal_ci(lname, L"img") || wcs_equal_ci(lname, L"image")) {
                const wchar_t *src = markup_attr(&t, wcs_equal_ci(lname, L"img") ? L"src" : L"href");
                if (!src) src = markup_attr(&t, L"data-src");
                const wchar_t *alt = markup_attr(&t, L"alt");
                if (src && src[0]) hp_add_image(&P, src, alt);
                continue;
            }
            if (wcs_equal_ci(lname, L"meta") || wcs_equal_ci(lname, L"link") || wcs_equal_ci(lname, L"input") ||
                wcs_equal_ci(lname, L"col") || wcs_equal_ci(lname, L"area") || wcs_equal_ci(lname, L"base") ||
                wcs_equal_ci(lname, L"param") || wcs_equal_ci(lname, L"source") || wcs_equal_ci(lname, L"track") ||
                wcs_equal_ci(lname, L"embed")) {
                continue;
            }
            const wchar_t *style = markup_attr(&t, L"style");
            uint32_t sflags = style_flags(style);
            int salign = style_align(style);

            if (wcs_equal_ci(lname, L"pre")) {
                hp_flush(&P);
                HElem *e = hp_push(&P, lname);
                e->is_block = true;
                e->saves_preserve = true;
                e->saved_block = P.block;
                P.block.kind = PARA_CODE;
                P.block.align = 0;
                P.block.list_level = 0;
                P.block.marker[0] = 0;
                P.preserve++;
                P.flags |= SF_CODE;
                continue;
            }
            if (wcs_equal_ci(lname, L"blockquote")) {
                hp_start_block(&P, lname, PARA_QUOTE, salign >= 0 ? salign : 0, sflags);
                continue;
            }
            if (wcs_equal_ci(lname, L"center")) {
                hp_start_block(&P, lname, PARA_P, 1, sflags);
                continue;
            }
            if (wcs_equal_ci(lname, L"ul") || wcs_equal_ci(lname, L"ol")) {
                if (P.pb_active) hp_flush(&P);
                HElem *e = hp_push(&P, lname);
                e->is_list = true;
                if (P.list_depth < ARRAY_LEN(P.lists)) {
                    P.lists[P.list_depth].ordered = wcs_equal_ci(lname, L"ol");
                    P.lists[P.list_depth].next = 1;
                    P.list_depth++;
                }
                continue;
            }
            if (wcs_equal_ci(lname, L"li")) {
                hp_flush(&P);
                HElem *e = hp_push(&P, lname);
                e->is_block = true;
                e->saved_block = P.block;
                P.block.kind = PARA_LI;
                P.block.align = salign >= 0 ? (uint8_t)salign : 0;
                int ld = P.list_depth > 0 ? P.list_depth - 1 : 0;
                if (ld > 3) ld = 3;
                P.block.list_level = (uint8_t)ld;
                P.block.marker[0] = 0;
                if (P.list_depth > 0) {
                    int idx = P.list_depth - 1;
                    if (P.lists[idx].ordered) {
                        swprintf(P.block.marker, ARRAY_LEN(P.block.marker), L"%d.", P.lists[idx].next);
                        P.lists[idx].next++;
                    } else {
                        wcscpy(P.block.marker, L"•");
                    }
                } else wcscpy(P.block.marker, L"•");
                P.flags |= sflags;
                continue;
            }
            int hl = heading_level(lname);
            if (hl > 0) {
                int kind = PARA_H1;
                if (hl == 2) kind = PARA_H2;
                else if (hl == 3) kind = PARA_H3;
                else if (hl >= 4) kind = PARA_H4;
                hp_start_block(&P, lname, kind, salign >= 0 ? salign : 0, sflags);
                continue;
            }
            if (tag_is_block(lname)) {
                int kind = PARA_P;
                int align = salign;
                uint32_t extra = sflags;
                if (wcs_equal_ci(lname, L"figcaption") || wcs_equal_ci(lname, L"caption")) {
                    if (align < 0) align = 1;
                    extra |= SF_SMALL;
                }
                if (wcs_equal_ci(lname, L"dt")) extra |= SF_BOLD;
                hp_start_block(&P, lname, kind, align >= 0 ? align : 0, extra);
                /* self-closing block: close immediately */
                if (t.self_close) {
                    hp_close_top(&P, &P.stack[P.nstack - 1]);
                    P.nstack--;
                }
                continue;
            }
            if (wcs_equal_ci(lname, L"a")) {
                HElem *e = hp_push(&P, lname);
                const wchar_t *href = markup_attr(&t, L"href");
                if (!href) href = markup_attr(&t, L"name");
                if (href && href[0]) {
                    e->is_link = true;
                    e->link_start = P.pb_active ? (uint32_t)P.pb.text.len : 0;
                    e->link_href = wide_to_utf8(href);
                }
                if (e->is_link) P.flags |= SF_LINK;
                P.flags |= sflags;
                continue;
            }
            uint32_t basef = tag_flags_base(lname);
            if (tag_is_inline(lname) || sflags != 0 || basef != 0) {
                if (wcs_equal_ci(lname, L"td") || wcs_equal_ci(lname, L"th")) {
                    if (P.pb_active && P.pb.text.len > 0) {
                        P.pending_space = true;
                    }
                }
                HElem *e = hp_push(&P, lname);
                (void)e;
                P.flags |= basef | sflags;
                if (t.self_close) {
                    P.flags = P.stack[P.nstack - 1].saved_flags;
                    P.nstack--;
                }
            }
        } else if (t.type == MT_TEXT) {
            if (t.text) {
                for (size_t i = 0; i < t.text_len; i++) hp_text_char(&P, t.text[i]);
            }
        } else if (t.type == MT_END) {
            lower_local(t.name, lname, ARRAY_LEN(lname));
            int k = hp_find(&P, lname);
            if (k >= 0) {
                for (int i = P.nstack - 1; i >= k; i--) hp_close_top(&P, &P.stack[i]);
                P.nstack = k;
            }
        }
    }
    hp_flush(&P);
    for (int i = P.nstack - 1; i >= 0; i--) hp_close_top(&P, &P.stack[i]);
    P.nstack = 0;
    free(P.stack);
    para_free(&P.pb);
    markup_tok_clear(&t);
    return true;
}

/* ================= single-file HTML ================= */
static bool wci_prefix(const wchar_t *s, const wchar_t *pat) {
    while (*pat) {
        wchar_t a = *s, b = *pat;
        if (a >= L'A' && a <= L'Z') a += 32;
        if (a != b) return false;
        s++; pat++;
    }
    return true;
}

static const wchar_t *wfind_ci(const wchar_t *hay, const wchar_t *needle) {
    if (!hay || !needle || !needle[0]) return NULL;
    for (const wchar_t *p = hay; *p; p++) if (wci_prefix(p, needle)) return p;
    return NULL;
}

static bool html_meta_attr(const wchar_t *tag, size_t tlen, const wchar_t *attr, WStrBuf *out) {
    size_t al = wcslen(attr);
    size_t i = 0;
    while (i + al + 1 < tlen) {
        bool boundary = (i == 0 || !((tag[i - 1] >= L'a' && tag[i - 1] <= L'z') || (tag[i - 1] >= L'A' && tag[i - 1] <= L'Z') ||
                                     (tag[i - 1] >= L'0' && tag[i - 1] <= L'9') || tag[i - 1] == L'-' || tag[i - 1] == L'_'));
        bool match = true;
        for (size_t k = 0; k < al; k++) {
            wchar_t a = tag[i + k], b = attr[k];
            if (a >= L'A' && a <= L'Z') a += 32;
            if (a != b) { match = false; break; }
        }
        if (boundary && match) {
            size_t j = i + al;
            while (j < tlen && (tag[j] == L' ' || tag[j] == L'\t' || tag[j] == L'\n' || tag[j] == L'\r')) j++;
            if (j < tlen && tag[j] == L'=') {
                j++;
                while (j < tlen && (tag[j] == L' ' || tag[j] == L'\t' || tag[j] == L'\n' || tag[j] == L'\r')) j++;
                if (j < tlen && (tag[j] == L'"' || tag[j] == L'\'')) {
                    wchar_t q = tag[j++];
                    size_t st = j;
                    while (j < tlen && tag[j] != q) j++;
                    WStrBuf raw; wsb_init(&raw);
                    wsb_appendn(&raw, tag + st, j - st);
                    markup_decode_entities(raw.s ? raw.s : L"", raw.len, out);
                    wsb_free(&raw);
                    return true;
                }
            }
        }
        i++;
    }
    return false;
}

static void html_extract_metadata(Book *b, const wchar_t *html, size_t len) {
    if (!b || !html) return;
    /* <title>...</title> */
    if (!b->title || !b->title[0]) {
        const wchar_t *p = wfind_ci(html, L"<title");
        if (p && (size_t)(p - html) < len) {
            const wchar_t *gt = wcschr(p, L'>');
            if (gt) {
                const wchar_t *end = wfind_ci(gt + 1, L"</title");
                if (end) {
                    WStrBuf title; wsb_init(&title);
                    markup_decode_entities(gt + 1, (size_t)(end - gt - 1), &title);
                    if (title.s) {
                        size_t tl = wc_trim_len(title.s, title.len);
                        title.s[tl] = 0;
                        wc_trim_inplace(title.s);
                        if (title.s[0]) book_set_title(b, title.s);
                    }
                    wsb_free(&title);
                }
            }
        }
    }
    /* <meta name="author" content="..."> or property="author" */
    const wchar_t *p = html;
    const wchar_t *limit = html + len;
    while (p < limit) {
        const wchar_t *mt = wfind_ci(p, L"<meta");
        if (!mt || mt >= limit) break;
        const wchar_t *gt = wcschr(mt, L'>');
        if (!gt || gt >= limit) break;
        size_t tlen = (size_t)(gt - mt);
        WStrBuf nm, ct;
        wsb_init(&nm); wsb_init(&ct);
        if (html_meta_attr(mt, tlen, L"name", &nm) || html_meta_attr(mt, tlen, L"property", &nm)) {
            size_t nl = wc_trim_len(nm.s ? nm.s : L"", nm.len);
            nm.s[nl] = 0;
            wc_trim_inplace(nm.s);
            if (wcs_equal_ci(nm.s, L"author") || wcs_equal_ci(nm.s, L"dc.creator")) {
                if (html_meta_attr(mt, tlen, L"content", &ct) && ct.s) {
                    size_t cl = wc_trim_len(ct.s, ct.len);
                    ct.s[cl] = 0;
                    wc_trim_inplace(ct.s);
                    if (ct.s[0] && (!b->author || !b->author[0])) book_set_author(b, ct.s);
                }
            } else if (wcs_equal_ci(nm.s, L"description")) {
                if (html_meta_attr(mt, tlen, L"content", &ct) && ct.s) {
                    size_t cl = wc_trim_len(ct.s, ct.len);
                    ct.s[cl] = 0;
                    wc_trim_inplace(ct.s);
                    if (ct.s[0] && (!b->description || !b->description[0])) { free(b->description); b->description = xwcsdup(ct.s); }
                }
            }
        }
        wsb_free(&nm); wsb_free(&ct);
        p = gt + 1;
    }
}

bool html_file_parse(Book *b, Gfx *gfx, const uint8_t *data, size_t len, const wchar_t *wpath,
                     wchar_t *err, int errcap) {
    size_t wl = 0;
    wchar_t *html = decode_markup_bytes(data, len, &wl);
    if (!html) {
        if (err) _snwprintf(err, errcap, L"无法解码 HTML 文件");
        return false;
    }
    html_extract_metadata(b, html, wl);
    Chapter *c = book_add_chapter(b, L"", "index.html");
    ParseCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.gfx = gfx; ctx.book = b; ctx.zip = NULL;
    ctx.local_dir = path_dirname_w(wpath);
    HtmlParseOptions opts;
    memset(&opts, 0, sizeof(opts));
    opts.ctx = &ctx;
    opts.zip_base = NULL;
    html_parse_chapter(c, html, wl, &opts);
    free(ctx.local_dir);
    free(html);
    if (c->nparas == 0) {
        b->nchapters--;
        chapter_free(c);
        if (err) _snwprintf(err, errcap, L"HTML 文件中没有可显示的内容");
        return false;
    }
    chapter_finalize_title(c);
    if (!b->title || !b->title[0]) {
        const wchar_t *base = (b->orig_name && b->orig_name[0]) ? b->orig_name
                                                                 : path_basename_w(wpath ? wpath : L"");
        wchar_t *tt = xwcsdup(base);
        wchar_t *dot = wcsrchr(tt, L'.');
        if (dot && dot != tt) *dot = 0;
        wc_trim_inplace(tt);
        book_set_title(b, tt);
        free(tt);
    }
    book_fill_toc_headings(b, 4000);
    return true;
}

/* ================= Markdown ================= */
static void md_escape(WStrBuf *o, const wchar_t *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        wchar_t c = s[i];
        if (c == L'&') wsb_append(o, L"&amp;");
        else if (c == L'<') wsb_append(o, L"&lt;");
        else if (c == L'>') wsb_append(o, L"&gt;");
        else wsb_putc(o, c);
    }
}

static bool md_space(wchar_t c) { return c == L' ' || c == L'\t' || c == L'\n' || c == L'\r' || c == L'\f'; }
static bool md_alnum(wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c >= 0x80; }

static void md_inline(WStrBuf *o, const wchar_t *s, size_t n);

static bool md_allowed_tag(const wchar_t *tag, size_t tl) {
    static const wchar_t *names[] = {
        L"a", L"b", L"strong", L"i", L"em", L"u", L"s", L"del", L"ins", L"code", L"kbd", L"samp",
        L"sub", L"sup", L"br", L"span", L"img", L"mark", L"small", L"font", L"abbr", L"cite", L"q"
    };
    if (tl == 0) return false;
    for (int i = 0; i < ARRAY_LEN(names); i++) {
        size_t l = wcslen(names[i]);
        if (l != tl) continue;
        bool eq = true;
        for (size_t k = 0; k < l; k++) {
            wchar_t x = tag[k], y = names[i][k];
            if (x >= L'A' && x <= L'Z') x += 32;
            if (x != y) { eq = false; break; }
        }
        if (eq) return true;
    }
    return false;
}

static void md_inline(WStrBuf *o, const wchar_t *s, size_t n) {
    size_t i = 0;
    while (i < n) {
        wchar_t c = s[i];
        if (c == L'\\' && i + 1 < n && !md_alnum(s[i + 1])) {
            md_escape(o, &s[i + 1], 1);
            i += 2;
            continue;
        }
        if (c == L'`') {
            size_t ticks = 0;
            while (i + ticks < n && s[i + ticks] == L'`') ticks++;
            size_t j = i + ticks;
            bool found = false;
            size_t k = j;
            while (k < n) {
                if (s[k] == L'`') {
                    size_t t2 = 0;
                    while (k + t2 < n && s[k + t2] == L'`') t2++;
                    if (t2 == ticks) { found = true; break; }
                    k += t2;
                } else k++;
            }
            if (found) {
                wsb_append(o, L"<code>");
                md_escape(o, s + j, k - j);
                wsb_append(o, L"</code>");
                i = k + ticks;
                continue;
            }
        }
        if (c == L'!' && i + 1 < n && s[i + 1] == L'[') {
            size_t close = i + 2;
            while (close < n && s[close] != L']' && s[close] != L'\n') close++;
            if (close < n && s[close] == L']' && close + 1 < n && s[close + 1] == L'(') {
                size_t us = close + 2, ue = us;
                int depth = 1;
                while (ue < n && depth > 0) {
                    if (s[ue] == L'(') depth++;
                    else if (s[ue] == L')') { depth--; if (depth == 0) break; }
                    ue++;
                }
                if (depth == 0) {
                    size_t uend = us;
                    while (uend < ue && !md_space(s[uend]) && s[uend] != L')') uend++;
                    wsb_append(o, L"<img src=\"");
                    md_escape(o, s + us, uend - us);
                    wsb_append(o, L"\" alt=\"");
                    md_escape(o, s + i + 2, close - (i + 2));
                    wsb_append(o, L"\"/>");
                    i = ue + 1;
                    continue;
                }
            }
        }
        if (c == L'[') {
            size_t close = i + 1;
            int nest = 1;
            while (close < n && s[close] != L'\n') {
                if (s[close] == L'[') nest++;
                else if (s[close] == L']') { nest--; if (nest == 0) break; }
                close++;
            }
            if (close < n && s[close] == L']' && close + 1 < n && s[close + 1] == L'(') {
                size_t us = close + 2, ue = us;
                int depth = 1;
                while (ue < n && depth > 0) {
                    if (s[ue] == L'(') depth++;
                    else if (s[ue] == L')') { depth--; if (depth == 0) break; }
                    ue++;
                }
                if (depth == 0) {
                    size_t uend = us;
                    while (uend < ue && !md_space(s[uend]) && s[uend] != L')') uend++;
                    wsb_append(o, L"<a href=\"");
                    md_escape(o, s + us, uend - us);
                    wsb_append(o, L"\">");
                    md_inline(o, s + i + 1, close - (i + 1));
                    wsb_append(o, L"</a>");
                    i = ue + 1;
                    continue;
                }
            }
        }
        if (c == L'<' && i + 1 < n) {
            size_t j = i + 1;
            size_t ts = j;
            if (j < n && s[j] == L'/') j++;
            ts = j;
            while (j < n && s[j] != L'>' && s[j] != L'\n') j++;
            if (j < n && s[j] == L'>') {
                size_t tn = ts;
                while (tn < j && (md_alnum(s[tn]) || s[tn] == L'-')) tn++;
                size_t tl = tn - ts;
                if (md_allowed_tag(s + ts, tl)) {
                    wsb_appendn(o, s + i, j - i + 1);
                    i = j + 1;
                    continue;
                }
            }
        }
        if ((c == L'*' || c == L'_' || c == L'~') && i + 1 < n) {
            size_t dlen = 1;
            if (i + 1 < n && s[i + 1] == c) dlen = 2;
            if (c == L'~' && dlen != 2) dlen = 0;
            if (dlen > 0) {
                bool left_ok = true;
                if (c == L'_' && i > 0 && md_alnum(s[i - 1])) left_ok = false;
                if (i + dlen < n && md_space(s[i + dlen])) left_ok = false;
                size_t j = i + dlen;
                bool found = false;
                while (j + dlen <= n) {
                    if (s[j] == L'\\') { j += 2; continue; }
                    if (s[j] == c && (dlen == 1 || (j + 1 < n && s[j + 1] == c))) {
                        if (md_space(s[j - 1])) { j++; continue; }
                        if (dlen == 2 && j + 1 < n && s[j + 1] == c && j > i + dlen) {
                            bool right_ok = true;
                            if (c == L'_' && j + 2 < n && md_alnum(s[j + 2])) right_ok = false;
                            if (right_ok) { found = true; break; }
                        } else if (dlen == 1 && s[j] == c) {
                            bool right_ok = true;
                            if (c == L'_' && j + 1 < n && md_alnum(s[j + 1])) right_ok = false;
                            if (!(j + 1 < n && s[j + 1] == c)) {
                                if (right_ok) { found = true; break; }
                            }
                        }
                    }
                    j++;
                }
                if (found && left_ok) {
                    const wchar_t *open = L"<em>", *close = L"</em>";
                    if (dlen == 2) {
                        if (c == L'~') { open = L"<del>"; close = L"</del>"; }
                        else { open = L"<strong>"; close = L"</strong>"; }
                    }
                    wsb_append(o, open);
                    md_inline(o, s + i + dlen, j - (i + dlen));
                    wsb_append(o, close);
                    i = j + dlen;
                    continue;
                }
            }
        }
        if (c == L'\n') {
            /* hard break if line ends with two spaces or backslash */
            if (i > 0 && s[i - 1] == L'\\') {
                if (o->len > 0 && o->s[o->len - 1] == L'\\') o->s[--o->len] = 0;
                wsb_append(o, L"<br/>");
            } else {
                wsb_putc(o, L' ');
            }
            i++;
            continue;
        }
        /* plain run */
        size_t j = i;
        while (j < n) {
            wchar_t d = s[j];
            if (d == L'\\' || d == L'`' || d == L'!' || d == L'[' || d == L'<' || d == L'*' || d == L'_' ||
                d == L'~' || d == L'\n')
                break;
            j++;
        }
        if (j == i) { md_escape(o, s + i, 1); i++; }
        else { md_escape(o, s + i, j - i); i = j; }
    }
}

typedef struct MdLine { const wchar_t *s; int len; } MdLine;

static void md_trim_span(const wchar_t *s, int len, int *a, int *b) {
    int l = 0, r = len;
    while (l < r && (s[l] == L' ' || s[l] == L'\t' || s[l] == L'\r')) l++;
    while (r > l && (s[r - 1] == L' ' || s[r - 1] == L'\t' || s[r - 1] == L'\r')) r--;
    *a = l; *b = r;
}

static int md_indent(const wchar_t *s, int len) {
    int ind = 0;
    for (int i = 0; i < len; i++) {
        if (s[i] == L' ') ind++;
        else if (s[i] == L'\t') ind += 4;
        else break;
    }
    return ind;
}

static bool md_is_hr(const wchar_t *s, int len) {
    int a, b;
    md_trim_span(s, len, &a, &b);
    if (b - a < 3) return false;
    wchar_t ch = 0;
    int cnt = 0;
    for (int i = a; i < b; i++) {
        if (s[i] == L' ') continue;
        if (!ch) { ch = s[i]; if (ch != L'-' && ch != L'*' && ch != L'_') return false; }
        if (s[i] != ch) return false;
        cnt++;
    }
    return cnt >= 3;
}

static void md_to_html(const wchar_t *md, size_t len, WStrBuf *out) {
    (void)len;
    int cap = 256, nl = 0;
    MdLine *lines = xmalloc((size_t)cap * sizeof(MdLine));
    const wchar_t *p = md;
    while (true) {
        const wchar_t *ls = p;
        while (*p && *p != L'\n') p++;
        bool more = (*p == L'\n');
        int ll = (int)(p - ls);
        if (nl >= cap) { cap *= 2; lines = xrealloc(lines, (size_t)cap * sizeof(MdLine)); }
        lines[nl].s = ls;
        lines[nl].len = ll;
        nl++;
        if (!more) break;
        p++;
    }

    int nlist = 0;
    struct { bool ordered; int indent; } lstack[6];
    bool item_open = false;
    WStrBuf para;
    wsb_init(&para);
    bool para_active = false;

    /* inline lambda-style helpers via small local code repeated */
    for (int i = 0; i < nl; i++) {
        const wchar_t *s = lines[i].s;
        int len = lines[i].len;
        int a, b;
        md_trim_span(s, len, &a, &b);
        int tlen = b - a;
        const wchar_t *ts = s + a;

        /* blank line */
        if (tlen == 0) {
            if (para_active) {
                wsb_append(out, L"<p>");
                md_inline(out, para.s, para.len);
                wsb_append(out, L"</p>\n");
                wsb_clear(&para);
                para_active = false;
            }
            if (item_open) { wsb_append(out, L"</li>\n"); item_open = false; }
            while (nlist > 0) {
                wsb_append(out, lstack[nlist - 1].ordered ? L"</ol>\n" : L"</ul>\n");
                nlist--;
            }
            continue;
        }
        int indent = md_indent(s, len);

        /* fenced code */
        if (indent <= 3 && (tlen >= 3 && (ts[0] == L'`' || ts[0] == L'~'))) {
            wchar_t fch = ts[0];
            int fc = 0;
            while (fc < tlen && ts[fc] == fch) fc++;
            if (fc >= 3) {
                if (para_active) { wsb_append(out, L"<p>"); md_inline(out, para.s, para.len); wsb_append(out, L"</p>\n"); wsb_clear(&para); para_active = false; }
                if (item_open) { wsb_append(out, L"</li>\n"); item_open = false; }
                while (nlist > 0) { wsb_append(out, lstack[nlist - 1].ordered ? L"</ol>\n" : L"</ul>\n"); nlist--; }
                WStrBuf code;
                wsb_init(&code);
                int j = i + 1;
                for (; j < nl; j++) {
                    int ca, cb; md_trim_span(lines[j].s, lines[j].len, &ca, &cb);
                    int cl = cb - ca;
                    int cnt = 0;
                    while (cnt < cl && lines[j].s[ca + cnt] == fch) cnt++;
                    if (cnt >= fc && cl - cnt <= 1) break;
                    if (code.len) wsb_putc(&code, L'\n');
                    const wchar_t *ls = lines[j].s;
                    int ll = lines[j].len;
                    while (ll > 0 && (ls[ll - 1] == L'\r')) ll--;
                    wsb_appendn(&code, ls, (size_t)ll);
                }
                wsb_append(out, L"<pre><code>");
                md_escape(out, code.s ? code.s : L"", code.len);
                wsb_append(out, L"</code></pre>\n");
                wsb_free(&code);
                i = j;
                continue;
            }
        }

        /* ATX heading */
        if (indent <= 3 && ts[0] == L'#') {
            int h = 0;
            while (h < tlen && ts[h] == L'#') h++;
            if (h >= 1 && h <= 6 && (h == tlen || ts[h] == L' ' || ts[h] == L'\t')) {
                if (para_active) { wsb_append(out, L"<p>"); md_inline(out, para.s, para.len); wsb_append(out, L"</p>\n"); wsb_clear(&para); para_active = false; }
                if (item_open) { wsb_append(out, L"</li>\n"); item_open = false; }
                while (nlist > 0) { wsb_append(out, lstack[nlist - 1].ordered ? L"</ol>\n" : L"</ul>\n"); nlist--; }
                int hs = h;
                while (hs < tlen && (ts[hs] == L' ' || ts[hs] == L'\t')) hs++;
                int he = tlen;
                while (he > hs && (ts[he - 1] == L'#' || ts[he - 1] == L' ' || ts[he - 1] == L'\t')) {
                    if (ts[he - 1] == L'#') {
                        /* only strip trailing # run if preceded by space */
                        if (he - 2 < hs || ts[he - 2] != L' ') break;
                    }
                    he--;
                }
                wchar_t tag[4] = {L'h', (wchar_t)(L'0' + h), L'>', 0};
                wsb_putc(out, L'<');
                wsb_append(out, tag);
                md_inline(out, ts + hs, (size_t)(he - hs));
                wsb_append(out, L"</h");
                wsb_putc(out, (wchar_t)(L'0' + h));
                wsb_append(out, L">\n");
                continue;
            }
        }

        /* hr */
        if (indent <= 3 && md_is_hr(s, len)) {
            if (para_active) { wsb_append(out, L"<p>"); md_inline(out, para.s, para.len); wsb_append(out, L"</p>\n"); wsb_clear(&para); para_active = false; }
            if (item_open) { wsb_append(out, L"</li>\n"); item_open = false; }
            while (nlist > 0) { wsb_append(out, lstack[nlist - 1].ordered ? L"</ol>\n" : L"</ul>\n"); nlist--; }
            wsb_append(out, L"<hr/>\n");
            continue;
        }

        /* blockquote */
        if (indent <= 3 && ts[0] == L'>') {
            if (para_active) { wsb_append(out, L"<p>"); md_inline(out, para.s, para.len); wsb_append(out, L"</p>\n"); wsb_clear(&para); para_active = false; }
            if (item_open) { wsb_append(out, L"</li>\n"); item_open = false; }
            while (nlist > 0) { wsb_append(out, lstack[nlist - 1].ordered ? L"</ol>\n" : L"</ul>\n"); nlist--; }
            int qs = 1;
            while (qs < tlen && (ts[qs] == L' ' || ts[qs] == L'\t')) qs++;
            wsb_append(out, L"<blockquote><p>");
            md_inline(out, ts + qs, (size_t)(tlen - qs));
            wsb_append(out, L"</p></blockquote>\n");
            continue;
        }

        /* list item? */
        bool is_ul = false, is_ol = false;
        int content_off = 0;
        int ol_start = 1;
        if (tlen >= 2 && (ts[0] == L'-' || ts[0] == L'*' || ts[0] == L'+') && (ts[1] == L' ' || ts[1] == L'\t')) {
            is_ul = true;
            content_off = 1;
            while (content_off < tlen && (ts[content_off] == L' ' || ts[content_off] == L'\t')) content_off++;
        } else if (ts[0] >= L'0' && ts[0] <= L'9') {
            int d = 0;
            while (d < tlen && ts[d] >= L'0' && ts[d] <= L'9') d++;
            if (d > 0 && d <= 9 && d + 1 < tlen && (ts[d] == L'.' || ts[d] == L')') &&
                (ts[d + 1] == L' ' || ts[d + 1] == L'\t')) {
                is_ol = true;
                ol_start = 0;
                for (int k = 0; k < d; k++) ol_start = ol_start * 10 + (ts[k] - L'0');
                content_off = d + 1;
                while (content_off < tlen && (ts[content_off] == L' ' || ts[content_off] == L'\t')) content_off++;
            }
        }

        /* continuation line of an open list item */
        if (!is_ul && !is_ol && item_open && indent >= 2 && !(ts[0] == L'#')) {
            wsb_putc(out, L' ');
            md_inline(out, ts, (size_t)tlen);
            continue;
        }

        if (is_ul || is_ol) {
            if (para_active) { wsb_append(out, L"<p>"); md_inline(out, para.s, para.len); wsb_append(out, L"</p>\n"); wsb_clear(&para); para_active = false; }
            if (item_open) { wsb_append(out, L"</li>\n"); item_open = false; }
            while (nlist > 0 && indent < lstack[nlist - 1].indent) {
                wsb_append(out, lstack[nlist - 1].ordered ? L"</ol>\n" : L"</ul>\n");
                nlist--;
            }
            if (nlist == 0 || indent > lstack[nlist - 1].indent) {
                if (nlist < ARRAY_LEN(lstack)) {
                    lstack[nlist].ordered = is_ol;
                    lstack[nlist].indent = indent;
                    nlist++;
                    if (is_ol) {
                        char tmp[32];
                        snprintf(tmp, sizeof(tmp), "<ol start=\"%d\">\n", ol_start);
                        wsb_append(out, L"<ol start=\"");
                        wchar_t nw[16];
                        swprintf(nw, 16, L"%d", ol_start);
                        wsb_append(out, nw);
                        wsb_append(out, L"\">\n");
                        (void)tmp;
                    } else wsb_append(out, L"<ul>\n");
                }
            } else if (lstack[nlist - 1].ordered != is_ol) {
                wsb_append(out, lstack[nlist - 1].ordered ? L"</ol>\n" : L"</ul>\n");
                lstack[nlist - 1].ordered = is_ol;
                lstack[nlist - 1].indent = indent;
                if (is_ol) {
                    wsb_append(out, L"<ol>\n");
                } else wsb_append(out, L"<ul>\n");
            }
            wsb_append(out, L"<li>");
            const wchar_t *cs = ts + content_off;
            int cl = tlen - content_off;
            if (cl >= 3 && cs[0] == L'[' && cs[2] == L']' && (cs[3] == L' ' || cs[3] == L'\t')) {
                wchar_t mark = cs[1];
                if (mark == L' ' || mark == L'x' || mark == L'X') {
                    wsb_append(out, (mark == L' ') ? L"☐ " : L"☑ ");
                    cs += 4;
                    cl -= 4;
                }
            }
            md_inline(out, cs, (size_t)cl);
            item_open = true;
            continue;
        }

        /* paragraph text */
        if (item_open) { wsb_append(out, L"</li>\n"); item_open = false; }
        while (nlist > 0) {
            wsb_append(out, lstack[nlist - 1].ordered ? L"</ol>\n" : L"</ul>\n");
            nlist--;
        }
        if (para_active) wsb_putc(&para, L'\n');
        wsb_appendn(&para, ts, (size_t)tlen);
        para_active = true;
    }
    if (para_active) {
        wsb_append(out, L"<p>");
        md_inline(out, para.s, para.len);
        wsb_append(out, L"</p>\n");
    }
    if (item_open) wsb_append(out, L"</li>\n");
    while (nlist > 0) {
        wsb_append(out, lstack[nlist - 1].ordered ? L"</ol>\n" : L"</ul>\n");
        nlist--;
    }
    wsb_free(&para);
    free(lines);
}

bool md_parse(Book *b, Gfx *gfx, const uint8_t *data, size_t len, const wchar_t *wpath,
              wchar_t *err, int errcap) {
    int64_t tmd0 = now_ms();
    size_t wl = 0;
    wchar_t *text = decode_text_bytes(data, len, NULL, 0, &wl);
    log_msg("md: decode %lld ms (%zu chars)", (long long)(now_ms() - tmd0), wl);
    if (!text || wl == 0) {
        free(text);
        if (err) _snwprintf(err, errcap, L"Markdown 文件为空或无法解码");
        return false;
    }
    /* normalise CRLF */
    size_t o = 0;
    for (size_t i = 0; i < wl; i++) {
        wchar_t ch = text[i];
        if (ch == L'\r') { if (i + 1 < wl && text[i + 1] == L'\n') continue; ch = L'\n'; }
        text[o++] = ch;
    }
    text[o] = 0;
    wl = o;

    /* YAML frontmatter */
    size_t body_off = 0;
    if (wl >= 4 && wcsncmp(text, L"---\n", 4) == 0) {
        wchar_t *line = text + 4;
        while (*line) {
            wchar_t *nl = wcschr(line, L'\n');
            size_t ll = nl ? (size_t)(nl - line) : wcslen(line);
            if ((ll >= 3 && wcsncmp(line, L"---", 3) == 0 && (ll == 3 || line[3] == L' ')) ||
                (ll == 3 && wcsncmp(line, L"...", 3) == 0)) {
                body_off = (size_t)((nl ? nl + 1 : line + ll) - text);
                break;
            }
            if (wcsncmp(line, L"title:", 6) == 0) {
                wchar_t *v = xwcsndup(line + 6, ll - 6);
                wc_trim_inplace(v);
                size_t vl = wcslen(v);
                if (vl >= 2 && ((v[0] == L'"' && v[vl - 1] == L'"') || (v[0] == L'\'' && v[vl - 1] == L'\''))) {
                    memmove(v, v + 1, (vl - 2) * sizeof(wchar_t));
                    v[vl - 2] = 0;
                }
                if (v[0]) book_set_title(b, v);
                free(v);
            } else if (wcsncmp(line, L"author:", 7) == 0) {
                wchar_t *v = xwcsndup(line + 7, ll - 7);
                wc_trim_inplace(v);
                size_t vl = wcslen(v);
                if (vl >= 2 && ((v[0] == L'"' && v[vl - 1] == L'"') || (v[0] == L'\'' && v[vl - 1] == L'\''))) {
                    memmove(v, v + 1, (vl - 2) * sizeof(wchar_t));
                    v[vl - 2] = 0;
                }
                if (v[0]) book_set_author(b, v);
                free(v);
            }
            if (!nl) break;
            line = nl + 1;
        }
    }

    int64_t tmd1 = now_ms();
    WStrBuf html;
    wsb_init(&html);
    md_to_html(text + body_off, wl - body_off, &html);
    free(text);
    log_msg("md: md_to_html %lld ms (%zu chars)", (long long)(now_ms() - tmd1), html.len);

    Chapter *c = book_add_chapter(b, L"", "index.md");
    ParseCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.gfx = gfx; ctx.book = b; ctx.zip = NULL;
    ctx.local_dir = path_dirname_w(wpath);
    HtmlParseOptions opts;
    memset(&opts, 0, sizeof(opts));
    opts.ctx = &ctx;
    opts.zip_base = NULL;
    int64_t tmd2 = now_ms();
    html_parse_chapter(c, html.s ? html.s : L"", html.len, &opts);
    log_msg("md: html_parse %lld ms (%d paras, %u chars)", (long long)(now_ms() - tmd2), c->nparas, c->text_len);
    int64_t tmd3 = now_ms();
    free(ctx.local_dir);
    wsb_free(&html);
    if (c->nparas == 0) {
        b->nchapters--;
        chapter_free(c);
        if (err) _snwprintf(err, errcap, L"Markdown 文件中没有可显示的内容");
        return false;
    }
    chapter_finalize_title(c);
    if (!b->title || !b->title[0]) book_set_title(b, c->title);
    book_fill_toc_headings(b, 4000);
    log_msg("md: toc %lld ms (%d entries)", (long long)(now_ms() - tmd3), b->ntoc);
    return true;
}