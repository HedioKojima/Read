#include "book.h"
#include "markup.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* ================= shared helpers ================= */
void parse_make_cover(Book *b, Gfx *gfx, const uint8_t *data, size_t len) {
    if (!b || b->cover_loaded || !data || len == 0) return;
    ImageBitmap img;
    /* Shelf covers top out around 260 DIP (~390 px at 150% DPI); 420 keeps them sharp without
       holding multi-megabyte 800 px bitmaps for every book. */
    if (gfx_load_image_mem(gfx, data, len, 420, &img)) {
        gfx_image_free(&b->cover);
        b->cover = img;
        b->cover_loaded = true;
    }
}

int parse_resolve_image(ParseCtx *ctx, const char *src, const char *zip_base, int max_dim) {
    if (!ctx || !ctx->book || !src) return -1;
    while (*src && (*src == ' ' || *src == '\t' || *src == '\n' || *src == '\r')) src++;
    if (!*src) return -1;
    if (strncmp(src, "data:", 5) == 0) return -1;
    if (strstr(src, "://") || (src[0] == '/' && src[1] == '/')) return -1;
    char *dec = u8_url_decode(src);
    /* strip query/fragment */
    char *q = dec;
    while (*q && *q != '?' && *q != '#') q++;
    *q = 0;
    if (!dec[0]) { free(dec); return -1; }
    int idx = -1;
    if (ctx->zip) {
        char *resolved = u8_path_resolve(zip_base ? zip_base : "", dec);
        size_t len = 0;
        uint8_t *data = zip_read(ctx->zip, resolved, &len);
        if (!data) {
            free(resolved);
            resolved = u8_path_normalize(dec);
            data = zip_read(ctx->zip, resolved, &len);
        }
        if (data) {
            /* EPUB: reference the ZIP entry instead of keeping the encoded image resident. */
            idx = book_add_image_zip(ctx->book, resolved, resolved, data, len, ctx->gfx, max_dim);
            free(data);
        }
        free(resolved);
    } else if (ctx->local_dir && ctx->local_dir[0]) {
        wchar_t *relw = utf8_to_wide(dec);
        if (relw) {
            for (wchar_t *p = relw; *p; p++) if (*p == L'/') *p = L'\\';
            wchar_t *full = path_join_w(ctx->local_dir, relw);
            size_t len = 0;
            uint8_t *data = read_file_w(full, &len);
            if (data) {
                idx = book_add_image_decoded(ctx->book, dec, data, len, ctx->gfx, max_dim);
                free(data);
            }
            free(full);
            free(relw);
        }
    }
    free(dec);
    return idx;
}

static void book_title_from_path(Book *b) {
    if (b->title && b->title[0]) return;
    const wchar_t *base = (b->orig_name && b->orig_name[0]) ? b->orig_name
                                                             : path_basename_w(b->wpath ? b->wpath : L"");
    wchar_t *t = xwcsdup(base);
    wchar_t *dot = wcsrchr(t, L'.');
    if (dot && dot != t) *dot = 0;
    wc_trim_inplace(t);
    book_set_title(b, t);
    free(t);
}

/* ================= TXT ================= */
typedef struct TxtLine {
    wchar_t *s;
    int len;
    bool blank;
    bool indent;
    bool heading;
} TxtLine;

static bool is_cn_num(wchar_t c) {
    if (c >= L'0' && c <= L'9') return true;
    switch (c) {
        case L'零': case L'〇': case L'一': case L'二': case L'三': case L'四': case L'五':
        case L'六': case L'七': case L'八': case L'九': case L'十': case L'百': case L'千':
        case L'万': case L'两': case L'壹': case L'贰': case L'叁': case L'肆': case L'伍':
        case L'陆': case L'柒': case L'捌': case L'玖': case L'拾':
            return true;
        default: return false;
    }
}

static bool is_sentence_end(wchar_t c) {
    switch (c) {
        case L'。': case L'！': case L'？': case L'!': case L'?': case 0x2026: /* … */
            return true;
        default: return false;
    }
}

static bool ends_sentence(const wchar_t *s, int len) {
    int i = len - 1;
    while (i >= 0 && (s[i] == L' ' || s[i] == L'\t')) i--;
    /* allow closing quotes/brackets after punctuation */
    int guard = 0;
    while (i >= 0 && guard < 3 && (s[i] == L'”' || s[i] == L'"' || s[i] == L'\'' || s[i] == L'’' ||
                                   s[i] == L'」' || s[i] == L'』' || s[i] == L'）' || s[i] == L')' ||
                                   s[i] == L'】' || s[i] == L']')) { i--; guard++; }
    if (i < 0) return false;
    wchar_t c = s[i];
    if (is_sentence_end(c)) return true;
    if (c == L'.') {
        /* ellipsis "..." or abbreviation; treat as sentence end if at end */
        return true;
    }
    return false;
}

static bool line_is_heading(const wchar_t *s, int len) {
    if (len <= 0 || len > 70) return false;
    if (ends_sentence(s, len) && len > 0) {
        wchar_t last = s[len - 1];
        if (last == L'。' || last == L'.' || last == L'，' || last == L',' || last == L'；' || last == L';') return false;
    }
    /* Chinese: 第 + numeral + unit */
    if (s[0] == L'第') {
        int i = 1;
        int digits = 0;
        while (i < len && s[i] == L' ') i++;
        while (i < len && is_cn_num(s[i]) && digits < 10) { i++; digits++; }
        if (digits >= 1 && i < len) {
            wchar_t u = s[i];
            if (u == L'章' || u == L'节' || u == L'回' || u == L'卷' || u == L'部' || u == L'篇' ||
                u == L'集' || u == L'幕' || u == L'话') {
                if (i + 1 < len) {
                    wchar_t nx = s[i + 1];
                    if (nx == L'的' || nx == L'是' || nx == L'中' || nx == L'里' || nx == L'讲' ||
                        nx == L'说' || nx == L'写' || nx == L'于' || nx == L'至' || nx == L'和' ||
                        nx == L'与' || nx == L'将' || nx == L'把' || nx == L'内' || nx == L'所')
                        return false;
                }
                return true;
            }
        }
    }
    static const wchar_t *cn_kw[] = {
        L"序章", L"序言", L"序幕", L"楔子", L"引子", L"引言", L"前言", L"后记", L"尾声", L"终章",
        L"番外", L"附录", L"结局", L"尾章", L"开篇", L"后序", L"完本感言"
    };
    for (int k = 0; k < ARRAY_LEN(cn_kw); k++) {
        size_t kl = wcslen(cn_kw[k]);
        if ((size_t)len >= kl && wcsncmp(s, cn_kw[k], kl) == 0) {
            if ((size_t)len == kl) return true;
            wchar_t nx = s[kl];
            if (nx == L' ' || nx == L'：' || nx == L':' || nx == L'·' || nx == L'、' || nx == L'-' || nx == L'—' ||
                nx == L'一' || nx == L'二' || nx == L'三' || nx == L'四' || nx == L'五' || nx == L'六' ||
                nx == L'七' || nx == L'八' || nx == L'九' || nx == L'十')
                return true;
            if (len <= 20 && nx >= 0x4E00) return len <= 30;
        }
    }
    /* English: Chapter 1 / Part II / Prologue */
    static const wchar_t *en_kw[] = {L"chapter ", L"part ", L"prologue", L"epilogue", L"book ", L"volume "};
    for (int k = 0; k < ARRAY_LEN(en_kw); k++) {
        size_t kl = wcslen(en_kw[k]);
        if ((size_t)len > kl && wcs_starts_ci(s, en_kw[k])) {
            wchar_t nx = s[kl];
            if (k == 2 || k == 3) {
                if (nx == L' ' || nx == L':' || nx >= 0x4E00) return len <= 60;
            }
            if ((nx >= L'0' && nx <= L'9') || (nx >= L'A' && nx <= L'Z') || (nx >= L'a' && nx <= L'z') ||
                nx == L'I' || nx == L'V' || nx == L'X')
                return len <= 80;
        }
    }
    return false;
}

static void txt_flush_para(Chapter *c, WStrBuf *cur) {
    size_t n = wc_trim_len(cur->s ? cur->s : L"", cur->len);
    if (n == 0) { wsb_clear(cur); return; }
    size_t lead = 0;
    while (lead < cur->len && wc_is_space(cur->s[lead])) lead++;
    const wchar_t *s = cur->s + lead;
    size_t len = n;
    ParaBuilder pb;
    memset(&pb, 0, sizeof(pb));
    para_reset(&pb, PARA_P, 0);
    size_t pos = 0;
    while (pos < len) {
        size_t chunk = len - pos;
        if (chunk > 6000) {
            chunk = 6000;
            /* try break near punctuation */
            size_t back = chunk;
            while (back > 3000 && !is_sentence_end(s[pos + back - 1])) back--;
            if (back > 3000 && is_sentence_end(s[pos + back - 1])) chunk = back;
        }
        para_add_text(&pb, s + pos, (int)chunk, 0);
        chapter_flush_para(c, &pb);
        para_reset(&pb, PARA_P, 0);
        pos += chunk;
    }
    para_free(&pb);
    wsb_clear(cur);
}

static bool txt_has_ws(const wchar_t *s, int len, const wchar_t *set) {
    for (int i = 0; i < len; i++)
        for (const wchar_t *q = set; *q; q++) if (s[i] == *q) return true;
    return false;
}

static bool txt_chapter_like(const wchar_t *s, int len) {
    if (len <= 0) return false;
    if (s[0] == L'第') {
        for (int i = 1; i < len && i < 8; i++)
            if (s[i] == L'章' || s[i] == L'节' || s[i] == L'卷' || s[i] == L'回' || s[i] == L'部' || s[i] == L'篇')
                return true;
    }
    static const wchar_t *kw[] = {L"序", L"序章", L"序言", L"楔子", L"引子", L"尾声", L"后记", L"番外", L"前言", L"目录", L"正文", L"附录", L"终章"};
    for (int k = 0; k < ARRAY_LEN(kw); k++) {
        size_t kl = wcslen(kw[k]);
        if ((size_t)len >= kl && wcsncmp(s, kw[k], kl) == 0 && ((size_t)len == kl || len - (int)kl <= 8)) return true;
    }
    return false;
}

static bool txt_title_like(const wchar_t *s, int len) {
    if (len <= 0 || len > 40) return false;
    if (txt_has_ws(s, len, L"。！？!?；;，,、：“”\"《》")) return false;
    if (txt_chapter_like(s, len)) return false;
    return true;
}

static bool txt_author_like(const wchar_t *s, int len) {
    if (len <= 0 || len > 24) return false;
    if (txt_has_ws(s, len, L"。！？!?；;，,：:“”\"《》")) return false;
    if (txt_chapter_like(s, len)) return false;
    return true;
}

bool txt_parse(Book *b, Gfx *gfx, const uint8_t *data, size_t len, wchar_t *err, int errcap) {
    (void)gfx;
    size_t wlen = 0;
    wchar_t *text = decode_text_bytes(data, len, NULL, 0, &wlen);
    if (!text || wlen == 0) {
        free(text);
        if (err) _snwprintf(err, errcap, L"文本文件为空或无法解码");
        return false;
    }
    /* normalise newlines */
    wchar_t *w = text;
    size_t o = 0;
    for (size_t i = 0; i < wlen; i++) {
        wchar_t ch = text[i];
        if (ch == L'\r') {
            if (i + 1 < wlen && text[i + 1] == L'\n') continue;
            ch = L'\n';
        }
        if (ch == 0) ch = L' ';
        w[o++] = ch;
    }
    w[o] = 0;

    /* split lines */
    int cap = 1024, n = 0;
    TxtLine *lines = xmalloc((size_t)cap * sizeof(TxtLine));
    wchar_t *p = w;
    while (true) {
        wchar_t *ls = p;
        while (*p && *p != L'\n') p++;
        bool has_nl = (*p == L'\n');
        *p = 0;
        int llen = (int)(p - ls);
        TxtLine L;
        memset(&L, 0, sizeof(L));
        L.indent = (llen >= 2 && ls[0] == 0x3000) || (llen >= 2 && ls[0] == L' ' && ls[1] == L' ') ||
                   (llen >= 1 && ls[0] == L'\t');
        int lead = 0;
        while (lead < llen && wc_is_space(ls[lead])) lead++;
        while (llen > lead && wc_is_space(ls[llen - 1])) llen--;
        L.s = ls + lead;
        L.len = llen - lead;
        L.blank = (L.len == 0);
        if (!L.blank) L.heading = line_is_heading(L.s, L.len);
        if (n >= cap) { cap *= 2; lines = xrealloc(lines, (size_t)cap * sizeof(TxtLine)); }
        lines[n++] = L;
        if (!has_nl) break;
        p++;
    }
    /* First short lines: book title, optional author line (only when the text opens with prose/title, not a chapter head). */
    {
        int f = -1;
        for (int i = 0; i < n; i++) if (!lines[i].blank) { f = i; break; }
        if (f >= 0 && txt_title_like(lines[f].s, lines[f].len)) {
            if (!b->title || !b->title[0]) {
                wchar_t tt[160];
                int tl = lines[f].len < 150 ? lines[f].len : 150;
                memcpy(tt, lines[f].s, (size_t)tl * sizeof(wchar_t));
                tt[tl] = 0;
                wc_trim_inplace(tt);
                book_set_title(b, tt);
            }
            lines[f].blank = true;
            int g = -1;
            for (int i = f + 1; i < n; i++) if (!lines[i].blank) { g = i; break; }
            if (g >= 0 && txt_author_like(lines[g].s, lines[g].len)) {
                if (!b->author || !b->author[0]) {
                    wchar_t aa[64];
                    int al = lines[g].len < 60 ? lines[g].len : 60;
                    memcpy(aa, lines[g].s, (size_t)al * sizeof(wchar_t));
                    aa[al] = 0;
                    wc_trim_inplace(aa);
                    book_set_author(b, aa);
                }
                lines[g].blank = true;
            }
        }
    }
    int nhead = 0, first_head = -1;
    for (int i = 0; i < n; i++) if (lines[i].heading) { nhead++; if (first_head < 0) first_head = i; }
    bool split_mode = (nhead >= 1);
    (void)first_head;

    int chapters_made = 0;
    Chapter *c = NULL;
    WStrBuf cur;
    wsb_init(&cur);
    bool cur_active = false;
    int section_no = 0;

    /* helper macro-ish via local variables */
    for (int i = 0; i < n; i++) {
        TxtLine *L = &lines[i];
        if (L->blank) {
            if (cur_active) { txt_flush_para(c, &cur); cur_active = false; }
            continue;
        }
        if (split_mode && L->heading) {
            if (cur_active) { txt_flush_para(c, &cur); cur_active = false; }
            wchar_t title[160];
            int tl = L->len < 150 ? L->len : 150;
            memcpy(title, L->s, (size_t)tl * sizeof(wchar_t));
            title[tl] = 0;
            wc_collapse_ws(title);
            c = book_add_chapter(b, title, "");
            chapters_made++;
            ParaBuilder hb;
            memset(&hb, 0, sizeof(hb));
            para_reset(&hb, PARA_H1, 0);
            para_add_text(&hb, title, (int)wcslen(title), 0);
            chapter_flush_para(c, &hb);
            para_free(&hb);
            continue;
        }
        if (!c) {
            if (split_mode)
                c = book_add_chapter(b, L"开篇", "");
            else {
                wchar_t t[32];
                if (nhead == 1) swprintf(t, 32, L"%ls", lines[first_head].s);
                else wcscpy(t, L"正文");
                c = book_add_chapter(b, t, "");
            }
            chapters_made++;
        }
        /* paragraph break logic */
        bool new_para = !cur_active;
        if (cur_active) {
            if (L->indent) new_para = true;
            else {
                /* previous accumulated text ending tells us if paragraph ended */
                int tail = (int)cur.len;
                while (tail > 0 && wc_is_space(cur.s[tail - 1])) tail--;
                if (tail > 0 && ends_sentence(cur.s, tail)) new_para = true;
                if (!new_para && cur.len == 0) new_para = true;
            }
        }
        if (new_para && cur_active) {
            txt_flush_para(c, &cur);
            cur_active = false;
            if (!split_mode && c->text_len > 5200) {
                wchar_t t[32];
                section_no++;
                swprintf(t, 32, L"第 %d 节", section_no);
                c = book_add_chapter(b, t, "");
                chapters_made++;
            }
        }
        if (!cur_active) {
            if (!split_mode && c->text_len > 5200) {
                wchar_t t[32];
                section_no++;
                swprintf(t, 32, L"第 %d 节", section_no);
                c = book_add_chapter(b, t, "");
                chapters_made++;
            }
            wsb_clear(&cur);
            cur_active = true;
        } else if (cur.len > 0) {
            wchar_t lastch = cur.s[cur.len - 1];
            wchar_t firstch = L->len > 0 ? L->s[0] : 0;
            if (!wc_is_cjk(lastch) && !wc_is_cjk(firstch) && lastch != 0x2014 && firstch != 0x2014)
                wsb_putc(&cur, L' ');
        }
        wsb_appendn(&cur, L->s, (size_t)L->len);
    }
    if (cur_active && c) txt_flush_para(c, &cur);
    wsb_free(&cur);
    free(lines);
    free(text);

    if (chapters_made == 0 || b->nchapters == 0) {
        if (err) _snwprintf(err, errcap, L"文本文件没有可显示的内容");
        return false;
    }
    book_title_from_path(b);
    /* trim trailing empty chapters */
    for (int i = 0; i < b->nchapters; i++) chapter_finalize_title(&b->chapters[i]);
    book_fill_toc_from_chapters(b, 0);
    return true;
}

/* ================= FB2 ================= */
typedef struct Fb2Image {
    char *id;
    uint8_t *data;
    size_t len;
} Fb2Image;

static void fb2_append_title_text(WStrBuf *wb, const wchar_t *s) {
    if (wb->len > 0) wsb_putc(wb, L' ');
    while (*s && wc_is_space(*s)) s++;
    while (*s) { wsb_putc(wb, *s++); }
}

bool fb2_parse(Book *b, Gfx *gfx, const uint8_t *data, size_t len, wchar_t *err, int errcap) {
    size_t wlen = 0;
    wchar_t *text = decode_markup_bytes(data, len, &wlen);
    if (!text) {
        if (err) _snwprintf(err, errcap, L"无法解码 FB2 文件");
        return false;
    }
    free(b->author);
    b->author = NULL;
    /* -------- pass 1: binary images (usually at end of file) -------- */
    Fb2Image *imgs = NULL;
    int nimgs = 0, capimgs = 0;
    {
        const wchar_t *p = text;
        MarkupTok t;
        memset(&t, 0, sizeof(t));
        while (markup_next(&p, &t)) {
            if (t.type == MT_START && markup_tag_is(t.name, L"binary")) {
                const wchar_t *id_attr = markup_attr(&t, L"id");
                wchar_t *id = id_attr && id_attr[0] ? xwcsdup(id_attr) : NULL;
                StrBuf sb;
                sb_init(&sb);
                while (markup_next(&p, &t)) {
                    if (t.type == MT_END && markup_tag_is(t.name, L"binary")) break;
                    if (t.type == MT_TEXT && t.text) {
                        char *u = wide_to_utf8_n(t.text, (int)t.text_len);
                        sb_append(&sb, u);
                        free(u);
                    }
                }
                if (id && id[0] && sb.len > 0) {
                    size_t dlen = 0;
                    uint8_t *raw = base64_decode(sb.s, sb.len, &dlen);
                    if (raw && dlen > 0) {
                        if (nimgs >= capimgs) {
                            capimgs = capimgs ? capimgs * 2 : 8;
                            imgs = xrealloc(imgs, (size_t)capimgs * sizeof(Fb2Image));
                        }
                        imgs[nimgs].id = wide_to_utf8(id);
                        imgs[nimgs].data = raw;
                        imgs[nimgs].len = dlen;
                        nimgs++;
                    } else free(raw);
                }
                free(id);
                sb_free(&sb);
            }
        }
        markup_tok_clear(&t);
    }

    /* -------- pass 2: description + bodies -------- */
    const wchar_t *p = text;
    MarkupTok t;
    memset(&t, 0, sizeof(t));

    enum { DESC_NONE, DESC_TITLEINFO } desc = DESC_NONE;
    enum { META_NONE, META_TITLE, META_LANG, META_FIRST, META_MIDDLE, META_LAST } meta = META_NONE;
    WStrBuf meta_buf;
    wsb_init(&meta_buf);
    WStrBuf first_buf, mid_buf, last_buf;
    wsb_init(&first_buf); wsb_init(&mid_buf); wsb_init(&last_buf);

    bool in_body = false;
    int section_depth = 0;
    Chapter *c = NULL;
    bool chapter_title_set = false;
    ParaBuilder pb;
    memset(&pb, 0, sizeof(pb));
    para_reset(&pb, PARA_P, 0);
    bool pb_active = false;
    uint32_t inline_flags = 0;
    int title_depth = 0;
    WStrBuf title_buf;
    wsb_init(&title_buf);
    int quote_depth = 0;
    bool title_is_chapter = false;
    bool in_annotation = false;
    int annotation_depth = 0;

    while (markup_next(&p, &t)) {
        if (t.type == MT_START) {
            const wchar_t *nm = t.name;
            if (markup_tag_is(nm, L"binary")) {
                /* skip whole binary element */
                markup_skip_until_close(&p, nm);
                continue;
            }
            if (!in_body) {
                if (markup_tag_is(nm, L"title-info")) { desc = DESC_TITLEINFO; continue; }
                if (markup_tag_is(nm, L"body")) {
                    in_body = true; section_depth = 0; c = NULL; chapter_title_set = false;
                    continue;
                }
                if (desc == DESC_TITLEINFO) {
                    if (markup_tag_is(nm, L"book-title")) { meta = META_TITLE; wsb_clear(&meta_buf); }
                    else if (markup_tag_is(nm, L"lang")) { meta = META_LANG; wsb_clear(&meta_buf); }
                    else if (markup_tag_is(nm, L"first-name")) { meta = META_FIRST; wsb_clear(&meta_buf); }
                    else if (markup_tag_is(nm, L"middle-name")) { meta = META_MIDDLE; wsb_clear(&meta_buf); }
                    else if (markup_tag_is(nm, L"last-name")) { meta = META_LAST; wsb_clear(&meta_buf); }
                    else if (markup_tag_is(nm, L"annotation")) { in_annotation = true; annotation_depth = 1; }
                    else if (in_annotation) annotation_depth++;
                }
                continue;
            }
            /* inside a body */
            if (!c && !markup_tag_is(nm, L"section") && !markup_tag_is(nm, L"title")) {
                c = book_add_chapter(b, L"扉页", "");
            }
            if (markup_tag_is(nm, L"section")) {
                if (section_depth == 0) {
                    c = book_add_chapter(b, L"", "");
                    chapter_title_set = false;
                }
                section_depth++;
                continue;
            }
            if (markup_tag_is(nm, L"title")) {
                if (section_depth >= 1) {
                    title_depth = 1;
                    wsb_clear(&title_buf);
                    title_is_chapter = (section_depth == 1 && c && !chapter_title_set);
                }
                continue;
            }
            if (title_depth > 0) {
                if (markup_tag_is(nm, L"p")) title_depth++;
                continue;
            }
            if (!c) continue;
            if (markup_tag_is(nm, L"p") || markup_tag_is(nm, L"v")) {
                if (pb_active) {
                    if (chapter_flush_para(c, &pb)) {}
                    para_reset(&pb, quote_depth > 0 ? PARA_QUOTE : PARA_P, 0);
                }
                pb_active = true;
                inline_flags &= ~(SF_BOLD | SF_ITALIC | SF_STRIKE | SF_CODE);
            } else if (markup_tag_is(nm, L"subtitle")) {
                if (pb_active) { chapter_flush_para(c, &pb); para_reset(&pb, PARA_P, 0); pb_active = false; }
                pb_active = true;
                pb.kind = PARA_H3;
                pb.align = 0;
            } else if (markup_tag_is(nm, L"strong")) inline_flags |= SF_BOLD;
            else if (markup_tag_is(nm, L"emphasis")) inline_flags |= SF_ITALIC;
            else if (markup_tag_is(nm, L"strikethrough")) inline_flags |= SF_STRIKE;
            else if (markup_tag_is(nm, L"code")) inline_flags |= SF_CODE;
            else if (markup_tag_is(nm, L"sup")) inline_flags |= SF_SUPER;
            else if (markup_tag_is(nm, L"sub")) inline_flags |= SF_SUB;
            else if (markup_tag_is(nm, L"text-author") || markup_tag_is(nm, L"date")) {
                if (!pb_active) {
                    pb_active = true;
                    para_reset(&pb, PARA_P, 2);
                }
                inline_flags |= SF_ITALIC;
            } else if (markup_tag_is(nm, L"cite") || markup_tag_is(nm, L"epigraph")) {
                quote_depth++;
            } else if (markup_tag_is(nm, L"a")) {
                const wchar_t *href = markup_attr(&t, L"href");
                if (href) {
                    if (!pb_active) { pb_active = true; para_reset(&pb, PARA_P, 0); }
                    char *u = wide_to_utf8(href);
                    if (u && u[0]) {
                        uint32_t st = (uint32_t)pb.text.len;
                        /* zero-length link; length patched on </a> */
                        if (pb.nlinks >= pb.cap_links) {
                            pb.cap_links = pb.cap_links ? pb.cap_links * 2 : 4;
                            pb.links = xrealloc(pb.links, (size_t)pb.cap_links * sizeof(LinkRef));
                        }
                        pb.links[pb.nlinks].off = st;
                        pb.links[pb.nlinks].len = 0;
                        pb.links[pb.nlinks].href = u;
                        pb.nlinks++;
                        inline_flags |= SF_LINK;
                    } else free(u);
                }
            } else if (markup_tag_is(nm, L"image")) {
                const wchar_t *href = markup_attr(&t, L"href");
                if (href && c) {
                    if (pb_active) { chapter_flush_para(c, &pb); para_reset(&pb, PARA_P, 0); pb_active = false; }
                    while (*href == L'#' || *href == L' ') href++;
                    char *id = wide_to_utf8(href);
                    int idx = -1;
                    for (int k = 0; k < nimgs; k++) {
                        if (str_ieqd(imgs[k].id, id)) {
                            idx = book_add_image_decoded(b, id, imgs[k].data, imgs[k].len, gfx, 1600);
                            if (idx >= 0 && !b->cover_loaded)
                                parse_make_cover(b, gfx, imgs[k].data, imgs[k].len);
                            break;
                        }
                    }
                    if (idx >= 0) chapter_add_image(c, idx, false);
                    free(id);
                }
            } else if (markup_tag_is(nm, L"empty-line")) {
                if (pb_active) { chapter_flush_para(c, &pb); para_reset(&pb, PARA_P, 0); pb_active = false; }
            }
        } else if (t.type == MT_END) {
            const wchar_t *nm = t.name;
            if (!in_body) {
                if (markup_tag_is(nm, L"title-info")) { desc = DESC_NONE; }
                else if (in_annotation) {
                    annotation_depth--;
                    if (annotation_depth <= 0) { in_annotation = false; annotation_depth = 0; }
                } else if (desc == DESC_TITLEINFO && meta != META_NONE) {
                    wchar_t *val = xwcsdup(meta_buf.s ? meta_buf.s : L"");
                    wc_trim_inplace(val);
                    if (meta == META_TITLE && val[0]) { free(b->title); b->title = xwcsdup(val); }
                    else if (meta == META_LANG && val[0]) { free(b->language); b->language = xwcsdup(val); }
                    else if (meta == META_FIRST) { wsb_clear(&first_buf); wsb_append(&first_buf, val); }
                    else if (meta == META_MIDDLE) { wsb_clear(&mid_buf); wsb_append(&mid_buf, val); }
                    else if (meta == META_LAST) { wsb_clear(&last_buf); wsb_append(&last_buf, val); }
                    free(val);
                    meta = META_NONE;
                } else if (markup_tag_is(nm, L"author") && desc == DESC_TITLEINFO) {
                    WStrBuf au; wsb_init(&au);
                    if (first_buf.len) wsb_appendn(&au, first_buf.s, first_buf.len);
                    if (mid_buf.len) { if (au.len) wsb_putc(&au, L' '); wsb_appendn(&au, mid_buf.s, mid_buf.len); }
                    if (last_buf.len) { if (au.len) wsb_putc(&au, L' '); wsb_appendn(&au, last_buf.s, last_buf.len); }
                    if (au.len) {
                        size_t tl = wc_trim_len(au.s, au.len);
                        au.s[tl] = 0;
                        wc_trim_inplace(au.s);
                        wchar_t *old = b->author ? xwcsdup(b->author) : NULL;
                        if (old && old[0]) {
                            WStrBuf comb; wsb_init(&comb);
                            wsb_append(&comb, old); wsb_append(&comb, L"、"); wsb_append(&comb, au.s);
                            book_set_author(b, comb.s);
                            wsb_free(&comb);
                        } else book_set_author(b, au.s);
                        free(old);
                    }
                    wsb_free(&au);
                    wsb_clear(&first_buf); wsb_clear(&mid_buf); wsb_clear(&last_buf);
                }
                if (markup_tag_is(nm, L"body")) { in_body = false; }
                continue;
            }
            /* inside body */
            if (title_depth > 0) {
                if (markup_tag_is(nm, L"p")) { title_depth--; continue; }
                if (markup_tag_is(nm, L"title")) {
                    title_depth = 0;
                    wchar_t *tt = xwcsdup(title_buf.s ? title_buf.s : L"");
                    wc_trim_inplace(tt);
                    wc_collapse_ws(tt);
                    if (tt[0] && c) {
                        if (title_is_chapter && !chapter_title_set) {
                            free(c->title);
                            c->title = xwcsdup(tt);
                            chapter_title_set = true;
                            ParaBuilder hb; memset(&hb, 0, sizeof(hb));
                            para_reset(&hb, PARA_H1, 0);
                            para_add_text(&hb, tt, (int)wcslen(tt), 0);
                            chapter_flush_para(c, &hb);
                            para_free(&hb);
                        } else {
                            ParaBuilder hb; memset(&hb, 0, sizeof(hb));
                            para_reset(&hb, PARA_H2, 0);
                            para_add_text(&hb, tt, (int)wcslen(tt), 0);
                            chapter_flush_para(c, &hb);
                            para_free(&hb);
                        }
                    }
                    free(tt);
                    wsb_clear(&title_buf);
                    continue;
                }
            }
            if (markup_tag_is(nm, L"p") || markup_tag_is(nm, L"v") || markup_tag_is(nm, L"subtitle") ||
                markup_tag_is(nm, L"text-author") || markup_tag_is(nm, L"date")) {
                if (pb_active && c) {
                    chapter_flush_para(c, &pb);
                    para_reset(&pb, quote_depth > 0 ? PARA_QUOTE : PARA_P, 0);
                    pb_active = false;
                    inline_flags &= ~(SF_ITALIC | SF_BOLD | SF_SUPER | SF_SUB);
                }
            } else if (markup_tag_is(nm, L"strong")) inline_flags &= ~SF_BOLD;
            else if (markup_tag_is(nm, L"emphasis")) inline_flags &= ~SF_ITALIC;
            else if (markup_tag_is(nm, L"strikethrough")) inline_flags &= ~SF_STRIKE;
            else if (markup_tag_is(nm, L"code")) inline_flags &= ~SF_CODE;
            else if (markup_tag_is(nm, L"sup")) inline_flags &= ~SF_SUPER;
            else if (markup_tag_is(nm, L"sub")) inline_flags &= ~SF_SUB;
            else if (markup_tag_is(nm, L"cite") || markup_tag_is(nm, L"epigraph")) {
                if (quote_depth > 0) quote_depth--;
            } else if (markup_tag_is(nm, L"a")) {
                if (pb_active) {
                    uint32_t now = (uint32_t)pb.text.len;
                    for (int k = pb.nlinks - 1; k >= 0; k--) {
                        if (pb.links[k].len == 0) {
                            pb.links[k].len = now - pb.links[k].off;
                            break;
                        }
                    }
                }
                inline_flags &= ~SF_LINK;
            } else if (markup_tag_is(nm, L"section")) {
                if (section_depth == 1) {
                    if (pb_active && c) { chapter_flush_para(c, &pb); para_reset(&pb, PARA_P, 0); pb_active = false; }
                    if (c) chapter_finalize_title(c);
                    c = NULL;
                }
                if (section_depth > 0) section_depth--;
            } else if (markup_tag_is(nm, L"body")) {
                if (pb_active && c) { chapter_flush_para(c, &pb); para_reset(&pb, PARA_P, 0); pb_active = false; }
                if (c) chapter_finalize_title(c);
                c = NULL;
                in_body = false;
                section_depth = 0;
            }
        } else if (t.type == MT_TEXT) {
            if (!in_body) {
                if (desc == DESC_TITLEINFO && meta != META_NONE && t.text) {
                    wsb_appendn(&meta_buf, t.text, t.text_len);
                }
                continue;
            }
            if (!c) continue;
            if (title_depth > 0) {
                if (t.text) fb2_append_title_text(&title_buf, t.text);
                continue;
            }
            if (t.text && t.text_len > 0) {
                if (!pb_active) {
                    pb_active = true;
                    para_reset(&pb, quote_depth > 0 ? PARA_QUOTE : PARA_P, 0);
                }
                /* collapse whitespace inside text */
                WStrBuf norm;
                wsb_init(&norm);
                bool prev_space = false;
                for (size_t i = 0; i < t.text_len; i++) {
                    wchar_t ch = t.text[i];
                    if (wc_is_space(ch)) {
                        if (!prev_space) wsb_putc(&norm, L' ');
                        prev_space = true;
                    } else {
                        wsb_putc(&norm, ch);
                        prev_space = false;
                    }
                }
                if (norm.len) {
                    if (pb.text.len == 0) {
                        size_t l = 0;
                        while (l < norm.len && norm.s[l] == L' ') l++;
                        if (l < norm.len) para_add_text(&pb, norm.s + l, (int)(norm.len - l), inline_flags);
                    } else para_add_text(&pb, norm.s, (int)norm.len, inline_flags);
                }
                wsb_free(&norm);
            }
        }
    }
    if (pb_active && c) chapter_flush_para(c, &pb);
    para_free(&pb);
    wsb_free(&title_buf);
    wsb_free(&meta_buf);
    wsb_free(&first_buf); wsb_free(&mid_buf); wsb_free(&last_buf);
    markup_tok_clear(&t);
    if (!b->cover_loaded) {
        for (int k = 0; k < nimgs; k++) {
            if (strstr(imgs[k].id, "cover") || strstr(imgs[k].id, "Cover")) {
                parse_make_cover(b, gfx, imgs[k].data, imgs[k].len);
                break;
            }
        }
    }
    for (int k = 0; k < nimgs; k++) { free(imgs[k].id); free(imgs[k].data); }
    free(imgs);
    free(text);

    if (b->nchapters == 0) {
        if (err) _snwprintf(err, errcap, L"FB2 文件没有正文内容");
        return false;
    }
    book_title_from_path(b);
    book_fill_toc_headings(b, 4000);
    return true;
}

/* ================= CBZ ================= */
static void cbz_read_meta(Book *b, const char *xml_bytes, size_t len) {
    size_t wlen = 0;
    wchar_t *xml = decode_markup_bytes((const uint8_t *)xml_bytes, len, &wlen);
    if (!xml) return;
    const wchar_t *p = xml;
    MarkupTok t;
    memset(&t, 0, sizeof(t));
    const wchar_t *want = NULL;
    WStrBuf buf;
    wsb_init(&buf);
    while (markup_next(&p, &t)) {
        if (t.type == MT_START) {
            if (markup_tag_is(t.name, L"Title")) { want = L"Title"; wsb_clear(&buf); }
            else if (markup_tag_is(t.name, L"Writer")) { want = L"Writer"; wsb_clear(&buf); }
            else if (markup_tag_is(t.name, L"Summary")) { want = L"Summary"; wsb_clear(&buf); }
        } else if (t.type == MT_TEXT && want && t.text) {
            wsb_appendn(&buf, t.text, t.text_len);
        } else if (t.type == MT_END && want && markup_tag_is(t.name, want)) {
            wchar_t *val = xwcsdup(buf.s ? buf.s : L"");
            wc_trim_inplace(val);
            if (val[0]) {
                if (wcs_equal_ci(want, L"Title")) { free(b->title); b->title = xwcsdup(val); }
                else if (wcs_equal_ci(want, L"Writer")) book_set_author(b, val);
                else if (wcs_equal_ci(want, L"Summary")) { free(b->description); b->description = xwcsdup(val); }
            }
            free(val);
            want = NULL;
        }
    }
    wsb_free(&buf);
    markup_tok_clear(&t);
    free(xml);
}

bool cbz_parse(Book *b, Gfx *gfx, const uint8_t *data, size_t len, wchar_t *err, int errcap) {
    ZipArchive z;
    if (!zip_open_mem(&z, (uint8_t *)data, len)) {
        if (err) _snwprintf(err, errcap, L"无法打开 CBZ 压缩包");
        return false;
    }
    int n = zip_count(&z);
    typedef struct { char *name; } Entry;
    Entry *list = NULL;
    int nl = 0, capl = 0;
    for (int i = 0; i < n; i++) {
        char *nm = zip_name_at(&z, i);
        if (!nm) continue;
        const char *base = u8_path_basename(nm);
        if (base[0] == 0 || nm[strlen(nm) - 1] == '/') { free(nm); continue; }
        const char *ext = u8_path_ext(nm);
        bool is_img = str_ieqd(ext, ".jpg") || str_ieqd(ext, ".jpeg") || str_ieqd(ext, ".png") ||
                      str_ieqd(ext, ".gif") || str_ieqd(ext, ".bmp") || str_ieqd(ext, ".webp");
        if (str_ieqd(base, "ComicInfo.xml")) {
            size_t xl = 0;
            uint8_t *xd = zip_read(&z, nm, &xl);
            if (xd) { cbz_read_meta(b, (const char *)xd, xl); free(xd); }
            free(nm);
            continue;
        }
        if (!is_img) { free(nm); continue; }
        if (nl >= capl) { capl = capl ? capl * 2 : 64; list = xrealloc(list, (size_t)capl * sizeof(Entry)); }
        list[nl++].name = nm;
    }
    /* natural sort */
    for (int i = 1; i < nl; i++) {
        Entry key = list[i];
        int j = i - 1;
        while (j >= 0 && natural_cmp_ci(list[j].name, key.name) > 0) { list[j + 1] = list[j]; j--; }
        list[j + 1] = key;
    }
    int pages = 0;
    for (int i = 0; i < nl; i++) {
        size_t il = 0;
        uint8_t *id = zip_read(&z, list[i].name, &il);
        if (!id) continue;
        int idx = book_add_image_zip(b, list[i].name, list[i].name, id, il, gfx, 2200);
        if (idx >= 0) {
            if (pages == 0) parse_make_cover(b, gfx, id, il);
            wchar_t title[48];
            swprintf(title, 48, L"第 %d 页", pages + 1);
            Chapter *c = book_add_chapter(b, title, list[i].name);
            chapter_add_image(c, idx, true);
            pages++;
        }
        free(id);
    }
    for (int i = 0; i < nl; i++) free(list[i].name);
    free(list);
    zip_close(&z);
    if (pages == 0) {
        if (err) _snwprintf(err, errcap, L"CBZ 压缩包中没有可显示的图片");
        return false;
    }
    b->is_comic = true;
    book_title_from_path(b);
    book_fill_toc_from_chapters(b, 0);
    return true;
}