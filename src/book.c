#include "book.h"
#include <string.h>
#include <stdio.h>

Book *book_new(void) {
    Book *b = xcalloc(1, sizeof(Book));
    b->next_ann_id = 1;
    b->next_bm_id = 1;
    b->last_chapter = 0;
    return b;
}

void chapter_free(Chapter *c) {
    if (!c) return;
    free(c->title);
    free(c->src);
    free(c->text);
    for (int i = 0; i < c->nruns; i++) { /* runs have no inner allocations */ }
    free(c->runs);
    for (int i = 0; i < c->nlinks; i++) free(c->links[i].href);
    free(c->links);
    for (int i = 0; i < c->nanchors; i++) free(c->anchors[i].id);
    free(c->anchors);
    free(c->paras);
    memset(c, 0, sizeof(*c));
}

void book_image_free(BookImage *img) {
    if (!img) return;
    free(img->id);
    free(img->zip_entry);
    if (img->bitmap) gfx_release_d2d(img->bitmap);
    free(img->data);
    memset(img, 0, sizeof(*img));
}

void book_free_content(Book *b) {
    if (!b) return;
    for (int i = 0; i < b->nchapters; i++) chapter_free(&b->chapters[i]);
    free(b->chapters);
    b->chapters = NULL;
    b->nchapters = b->cap_chapters = 0;
    for (int i = 0; i < b->nimages; i++) book_image_free(&b->images[i]);
    free(b->images);
    b->images = NULL;
    b->nimages = b->cap_images = 0;
    b->bitmap_bytes = 0;
    for (int i = 0; i < b->ntoc; i++) {
        free(b->toc[i].title);
        free(b->toc[i].href);
    }
    free(b->toc);
    b->toc = NULL;
    b->ntoc = b->cap_toc = 0;
    b->total_weight = 0;
    b->loaded = false;
}

void book_free(Book *b) {
    if (!b) return;
    book_free_content(b);
    gfx_image_free(&b->cover);
    free(b->format);
    free(b->relfile);
    free(b->wpath);
    free(b->orig_name);
    free(b->title);
    free(b->author);
    free(b->language);
    free(b->publisher);
    free(b->description);
    for (int i = 0; i < b->nanns; i++) {
        free(b->anns[i].note);
        free(b->anns[i].quote);
    }
    free(b->anns);
    for (int i = 0; i < b->nbms; i++) free(b->bms[i].quote);
    free(b->bms);
    free(b);
}

void book_set_title(Book *b, const wchar_t *title) {
    free(b->title);
    b->title = xwcsdup(title && title[0] ? title : L"未命名图书");
}
void book_set_author(Book *b, const wchar_t *author) {
    free(b->author);
    b->author = author && author[0] ? xwcsdup(author) : NULL;
}

/* ---------- annotation / bookmark management ---------- */
void book_add_annotation(Book *b, Annotation a) {
    if (b->nanns >= b->cap_anns) {
        b->cap_anns = b->cap_anns ? b->cap_anns * 2 : 16;
        b->anns = xrealloc(b->anns, (size_t)b->cap_anns * sizeof(Annotation));
    }
    if (a.id <= 0) a.id = b->next_ann_id++;
    if (a.id >= b->next_ann_id) b->next_ann_id = a.id + 1;
    b->anns[b->nanns++] = a;
    b->state_dirty = true;
}
void book_remove_annotation(Book *b, int id) {
    for (int i = 0; i < b->nanns; i++) {
        if (b->anns[i].id == id) {
            free(b->anns[i].note);
            free(b->anns[i].quote);
            memmove(&b->anns[i], &b->anns[i + 1], (size_t)(b->nanns - i - 1) * sizeof(Annotation));
            b->nanns--;
            b->state_dirty = true;
            return;
        }
    }
}
Annotation *book_find_annotation(Book *b, int id) {
    for (int i = 0; i < b->nanns; i++) if (b->anns[i].id == id) return &b->anns[i];
    return NULL;
}
void book_add_bookmark(Book *b, Bookmark bm) {
    if (b->nbms >= b->cap_bms) {
        b->cap_bms = b->cap_bms ? b->cap_bms * 2 : 16;
        b->bms = xrealloc(b->bms, (size_t)b->cap_bms * sizeof(Bookmark));
    }
    if (bm.id <= 0) bm.id = b->next_bm_id++;
    if (bm.id >= b->next_bm_id) b->next_bm_id = bm.id + 1;
    b->bms[b->nbms++] = bm;
    b->state_dirty = true;
}
void book_remove_bookmark(Book *b, int id) {
    for (int i = 0; i < b->nbms; i++) {
        if (b->bms[i].id == id) {
            free(b->bms[i].quote);
            memmove(&b->bms[i], &b->bms[i + 1], (size_t)(b->nbms - i - 1) * sizeof(Bookmark));
            b->nbms--;
            b->state_dirty = true;
            return;
        }
    }
}
Bookmark *book_find_bookmark_at(Book *b, int chapter, uint32_t off, uint32_t tolerance) {
    for (int i = 0; i < b->nbms; i++) {
        if (b->bms[i].chapter == chapter) {
            uint32_t a = b->bms[i].off, c = off;
            uint32_t d = a > c ? a - c : c - a;
            if (d <= tolerance) return &b->bms[i];
        }
    }
    return NULL;
}
bool book_is_bookmarked_at(Book *b, int chapter, uint32_t off, uint32_t tolerance) {
    return book_find_bookmark_at(b, chapter, off, tolerance) != NULL;
}

/* ---------- chapter builder ---------- */
Chapter *book_add_chapter(Book *b, const wchar_t *title, const char *src) {
    if (b->nchapters >= b->cap_chapters) {
        b->cap_chapters = b->cap_chapters ? b->cap_chapters * 2 : 16;
        b->chapters = xrealloc(b->chapters, (size_t)b->cap_chapters * sizeof(Chapter));
    }
    Chapter *c = &b->chapters[b->nchapters++];
    memset(c, 0, sizeof(*c));
    c->title = xwcsdup(title ? title : L"");
    c->src = xstrdup(src ? src : "");
    c->text_cap = 256;
    c->text = xmalloc(c->text_cap * sizeof(wchar_t));
    c->text[0] = 0;
    return c;
}

void chapter_reserve_text(Chapter *c, uint32_t extra) {
    uint32_t need = c->text_len + extra + 2;
    if (need <= c->text_cap) return;
    uint32_t nc = c->text_cap ? c->text_cap * 2 : 256;
    while (nc < need) nc *= 2;
    if (nc > LEAFREAD_MAX_CHAPTER_TEXT) nc = LEAFREAD_MAX_CHAPTER_TEXT + 2;
    c->text = xrealloc(c->text, (size_t)nc * sizeof(wchar_t));
    c->text_cap = nc;
}

void chapter_add_style(Chapter *c, uint32_t off, uint32_t len, uint32_t flags) {
    if (!flags || len == 0) return;
    if (c->nruns > 0) {
        StyleRun *last = &c->runs[c->nruns - 1];
        if (last->off + last->len == off && last->flags == flags) {
            last->len += len;
            return;
        }
    }
    if (c->nruns >= c->cap_runs) {
        c->cap_runs = c->cap_runs ? c->cap_runs * 2 : 32;
        c->runs = xrealloc(c->runs, (size_t)c->cap_runs * sizeof(StyleRun));
    }
    c->runs[c->nruns].off = off;
    c->runs[c->nruns].len = len;
    c->runs[c->nruns].flags = flags;
    c->nruns++;
}

void chapter_add_link(Chapter *c, uint32_t off, uint32_t len, const char *href) {
    if (!href || len == 0) return;
    if (c->nlinks > 0) {
        LinkRef *last = &c->links[c->nlinks - 1];
        if (last->off + last->len == off && strcmp(last->href, href) == 0) {
            last->len += len;
            return;
        }
    }
    if (c->nlinks >= c->cap_links) {
        c->cap_links = c->cap_links ? c->cap_links * 2 : 8;
        c->links = xrealloc(c->links, (size_t)c->cap_links * sizeof(LinkRef));
    }
    c->links[c->nlinks].off = off;
    c->links[c->nlinks].len = len;
    c->links[c->nlinks].href = xstrdup(href);
    c->nlinks++;
}

void chapter_add_anchor(Chapter *c, const char *id, uint32_t off) {
    if (!id || !id[0]) return;
    for (int i = 0; i < c->nanchors; i++)
        if (strcmp(c->anchors[i].id, id) == 0) return;
    if (c->nanchors >= c->cap_anchors) {
        c->cap_anchors = c->cap_anchors ? c->cap_anchors * 2 : 8;
        c->anchors = xrealloc(c->anchors, (size_t)c->cap_anchors * sizeof(Anchor));
    }
    c->anchors[c->nanchors].id = xstrdup(id);
    c->anchors[c->nanchors].off = off;
    c->nanchors++;
}

static void chapter_push_para(Chapter *c, const Para *p) {
    if (c->nparas >= c->cap_paras) {
        c->cap_paras = c->cap_paras ? c->cap_paras * 2 : 32;
        c->paras = xrealloc(c->paras, (size_t)c->cap_paras * sizeof(Para));
    }
    c->paras[c->nparas++] = *p;
}

void chapter_add_hr(Chapter *c) {
    Para p;
    memset(&p, 0, sizeof(p));
    p.off = c->text_len;
    p.kind = PARA_HR;
    p.align = 1;
    p.image_idx = -1;
    chapter_push_para(c, &p);
}

void chapter_add_image(Chapter *c, int image_idx, bool fullpage) {
    Para p;
    memset(&p, 0, sizeof(p));
    p.off = c->text_len;
    p.kind = PARA_IMAGE;
    p.align = 1;
    p.flags = fullpage ? PARAF_FULLPAGE : 0;
    p.image_idx = image_idx;
    chapter_push_para(c, &p);
}

void para_reset(ParaBuilder *pb, int kind, int align) {
    if (!pb) return;
    wsb_clear(&pb->text);
    for (int i = 0; i < pb->nlinks; i++) free(pb->links[i].href);
    pb->nruns = 0;
    pb->nlinks = 0;
    pb->kind = (uint8_t)kind;
    pb->align = (uint8_t)align;
    pb->list_level = 0;
    pb->flags = 0;
    pb->marker[0] = 0;
    pb->image_idx = -1;
}
void para_free(ParaBuilder *pb) {
    if (!pb) return;
    wsb_free(&pb->text);
    free(pb->runs);
    for (int i = 0; i < pb->nlinks; i++) free(pb->links[i].href);
    free(pb->links);
    memset(pb, 0, sizeof(*pb));
}
void para_add_text(ParaBuilder *pb, const wchar_t *text, int len, uint32_t flags) {
    if (!text || len <= 0) return;
    uint32_t start = (uint32_t)pb->text.len;
    wsb_appendn(&pb->text, text, (size_t)len);
    if (!flags) return;
    if (pb->nruns > 0) {
        StyleRun *last = &pb->runs[pb->nruns - 1];
        if (last->off + last->len == start && last->flags == flags) {
            last->len += (uint32_t)len;
            return;
        }
    }
    if (pb->nruns >= pb->cap_runs) {
        pb->cap_runs = pb->cap_runs ? pb->cap_runs * 2 : 8;
        pb->runs = xrealloc(pb->runs, (size_t)pb->cap_runs * sizeof(StyleRun));
    }
    pb->runs[pb->nruns].off = start;
    pb->runs[pb->nruns].len = (uint32_t)len;
    pb->runs[pb->nruns].flags = flags;
    pb->nruns++;
}
void para_add_char(ParaBuilder *pb, wchar_t c, uint32_t flags) {
    para_add_text(pb, &c, 1, flags);
}
void para_add_link(ParaBuilder *pb, uint32_t start, uint32_t len, const char *href) {
    if (!href || len == 0) return;
    if (pb->nlinks > 0) {
        LinkRef *last = &pb->links[pb->nlinks - 1];
        if (last->off + last->len == start && strcmp(last->href, href) == 0) {
            last->len += len;
            return;
        }
    }
    if (pb->nlinks >= pb->cap_links) {
        pb->cap_links = pb->cap_links ? pb->cap_links * 2 : 4;
        pb->links = xrealloc(pb->links, (size_t)pb->cap_links * sizeof(LinkRef));
    }
    pb->links[pb->nlinks].off = start;
    pb->links[pb->nlinks].len = len;
    pb->links[pb->nlinks].href = xstrdup(href);
    pb->nlinks++;
}

bool chapter_flush_para(Chapter *c, ParaBuilder *pb) {
    if (!pb) return false;
    size_t raw_len = pb->text.len;
    size_t lead = 0;
    if (pb->kind != PARA_CODE)
        while (lead < raw_len && wc_is_space(pb->text.s[lead])) lead++;
    size_t end = raw_len;
    while (end > lead && wc_is_space(pb->text.s[end - 1])) end--;
    uint32_t len = (uint32_t)(end - lead);
    if (len == 0) return false;
    if (c->text_len + len + 2 > LEAFREAD_MAX_CHAPTER_TEXT) return false;
    chapter_reserve_text(c, len + 2);
    uint32_t base = c->text_len;
    memcpy(c->text + base, pb->text.s + lead, len * sizeof(wchar_t));
    c->text[base + len] = L'\n';
    c->text[base + len + 1] = 0;
    c->text_len += len + 1;

    for (int i = 0; i < pb->nruns; i++) {
        uint32_t rs = pb->runs[i].off, re = rs + pb->runs[i].len;
        uint32_t ws = rs > (uint32_t)lead ? rs : (uint32_t)lead;
        uint32_t we = re < (uint32_t)end ? re : (uint32_t)end;
        if (we > ws) chapter_add_style(c, base + (ws - (uint32_t)lead), we - ws, pb->runs[i].flags);
    }
    for (int i = 0; i < pb->nlinks; i++) {
        uint32_t ls = pb->links[i].off, le = ls + pb->links[i].len;
        uint32_t ws = ls > (uint32_t)lead ? ls : (uint32_t)lead;
        uint32_t we = le < (uint32_t)end ? le : (uint32_t)end;
        if (we > ws) chapter_add_link(c, base + (ws - (uint32_t)lead), we - ws, pb->links[i].href);
    }
    Para p;
    memset(&p, 0, sizeof(p));
    p.off = base;
    p.len = len;
    p.kind = pb->kind;
    p.align = pb->align;
    p.list_level = pb->list_level;
    p.flags = pb->flags;
    p.image_idx = pb->image_idx;
    wide_copy(p.marker, ARRAY_LEN(p.marker), pb->marker);
    chapter_push_para(c, &p);
    return true;
}

void chapter_finalize_title(Chapter *c) {
    if (!c) return;
    if (c->title && c->title[0]) return;
    for (int i = 0; i < c->nparas; i++) {
        Para *p = &c->paras[i];
        if (p->len > 0 && (p->kind == PARA_H1 || p->kind == PARA_H2 || p->kind == PARA_H3 || p->kind == PARA_H4)) {
            wchar_t *t = chapter_text_range(c, p->off, p->off + p->len);
            wc_collapse_ws(t);
            if (wcslen(t) > 64) t[64] = 0;
            free(c->title);
            c->title = t;
            return;
        }
    }
    for (int i = 0; i < c->nparas; i++) {
        Para *p = &c->paras[i];
        if (p->len > 0 && p->kind != PARA_HR && p->kind != PARA_IMAGE) {
            uint32_t take = p->len < 40 ? p->len : 40;
            wchar_t *raw = chapter_text_range(c, p->off, p->off + take);
            wc_collapse_ws(raw);
            wchar_t *t;
            if (wcslen(raw) > 28) {
                WStrBuf sb;
                wsb_init(&sb);
                wsb_appendn(&sb, raw, 28);
                wsb_append(&sb, L"…");
                t = wsb_take(&sb);
                free(raw);
            } else {
                t = raw;
            }
            free(c->title);
            c->title = t;
            return;
        }
    }
    free(c->title);
    c->title = xwcsdup(L"正文");
}

int chapter_find_anchor(const Chapter *c, const char *id, uint32_t *off_out) {
    if (!c || !id || !id[0]) return -1;
    for (int i = 0; i < c->nanchors; i++) {
        if (strcmp(c->anchors[i].id, id) == 0) {
            if (off_out) *off_out = c->anchors[i].off;
            return i;
        }
    }
    for (int i = 0; i < c->nanchors; i++) {
        if (str_ieqd(c->anchors[i].id, id)) {
            if (off_out) *off_out = c->anchors[i].off;
            return i;
        }
    }
    return -1;
}

int chapter_para_at(const Chapter *c, uint32_t off) {
    if (!c || c->nparas <= 0) return -1;
    int lo = 0, hi = c->nparas - 1, ans = c->nparas;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        uint32_t e = c->paras[mid].off + c->paras[mid].len;
        if (e >= off) { ans = mid; hi = mid - 1; }
        else lo = mid + 1;
    }
    if (ans >= c->nparas) ans = c->nparas - 1;
    return ans;
}

wchar_t *chapter_text_range(const Chapter *c, uint32_t start, uint32_t end) {
    if (!c) return xwcsdup(L"");
    if (start > c->text_len) start = c->text_len;
    if (end > c->text_len) end = c->text_len;
    if (end < start) end = start;
    return xwcsndup(c->text + start, end - start);
}

void chapter_text_snippet(const Chapter *c, uint32_t start, uint32_t max_chars, wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = 0;
    if (!c || start >= c->text_len) return;
    size_t w = 0;
    bool pending_space = false;
    uint32_t i = start;
    while (i < c->text_len && w + 2 < cap) {
        wchar_t ch = c->text[i];
        if (ch == L'\n' || wc_is_space(ch)) {
            if (w > 0) pending_space = true;
            i++;
            continue;
        }
        if (pending_space) {
            if (!wc_is_cjk(ch) && !wc_is_cjk(out[w - 1])) out[w++] = L' ';
            pending_space = false;
        }
        if (w >= max_chars) break;
        out[w++] = ch;
        i++;
    }
    while (w > 0 && wc_is_space(out[w - 1])) w--;
    bool more = false;
    for (uint32_t k = i; k < c->text_len; k++) {
        if (!wc_is_space(c->text[k]) && c->text[k] != L'\n') { more = true; break; }
    }
    if (more && w + 1 < cap) out[w++] = 0x2026;
    out[w] = 0;
}

/* ---------- toc ---------- */
void book_add_toc(Book *b, int depth, const wchar_t *title, const char *href) {
    if (b->ntoc >= b->cap_toc) {
        b->cap_toc = b->cap_toc ? b->cap_toc * 2 : 32;
        b->toc = xrealloc(b->toc, (size_t)b->cap_toc * sizeof(TocEntry));
    }
    TocEntry *e = &b->toc[b->ntoc++];
    memset(e, 0, sizeof(*e));
    e->depth = depth < 0 ? 0 : depth;
    e->title = xwcsdup(title && title[0] ? title : L"未命名");
    e->href = href && href[0] ? xstrdup(href) : NULL;
    e->chapter = -1;
    e->off = 0;
}

int book_find_chapter_by_src(const Book *b, const char *src) {
    if (!b || !src || !src[0]) return -1;
    if (strstr(src, "://") || src[0] == '#') return -1;
    char *norm = u8_path_normalize(src);
    int found = -1;
    for (int i = 0; i < b->nchapters; i++) {
        if (str_ieqd(b->chapters[i].src, norm)) { found = i; break; }
    }
    if (found < 0) {
        const char *bn = strrchr(norm, '/');
        bn = bn ? bn + 1 : norm;
        for (int i = 0; i < b->nchapters; i++) {
            const char *cs = strrchr(b->chapters[i].src, '/');
            cs = cs ? cs + 1 : b->chapters[i].src;
            if (str_ieqd(cs, bn)) { found = i; break; }
        }
    }
    free(norm);
    return found;
}

bool book_resolve_href(Book *b, int from_chapter, const char *href, int *out_chapter, uint32_t *out_off) {
    if (out_chapter) *out_chapter = -1;
    if (out_off) *out_off = 0;
    if (!b || !href || !href[0]) return false;
    if (strstr(href, "://") || strncmp(href, "mailto:", 7) == 0) return false;
    const char *hash = strchr(href, '#');
    char *path_part = hash ? xstrndup(href, (size_t)(hash - href)) : xstrdup(href);
    char *frag = NULL;
    if (hash) {
        frag = u8_url_decode(hash + 1);
    }
    char *target = NULL;
    int ch = -1;
    if (path_part[0] == 0) {
        if (from_chapter >= 0) ch = from_chapter;
        else ch = 0;
        target = xstrdup("");
    } else {
        char *dec = u8_url_decode(path_part);
        if (from_chapter >= 0 && from_chapter < b->nchapters) {
            char *base = u8_path_dirname(b->chapters[from_chapter].src);
            target = u8_path_resolve(base, dec);
            free(base);
        } else {
            target = u8_path_normalize(dec[0] == '/' ? dec + 1 : dec);
        }
        free(dec);
        ch = book_find_chapter_by_src(b, target);
    }
    free(path_part);
    if (ch < 0 || ch >= b->nchapters) {
        free(target);
        free(frag);
        return false;
    }
    uint32_t off = 0;
    if (frag && frag[0]) {
        if (!chapter_find_anchor(&b->chapters[ch], frag, &off)) {
            /* A large source document may be split into several consecutive pieces sharing src:
               look for the anchor in the other pieces before falling back to the chapter start. */
            const char *want_src = (target && target[0]) ? target
                                   : ((from_chapter >= 0 && from_chapter < b->nchapters)
                                          ? b->chapters[from_chapter].src : NULL);
            if (want_src) {
                const char *want_base = strrchr(want_src, '/');
                want_base = want_base ? want_base + 1 : want_src;
                for (int i = 0; i < b->nchapters; i++) {
                    if (i == ch) continue;
                    const char *isrc = b->chapters[i].src ? b->chapters[i].src : "";
                    bool same = str_ieqd(isrc, want_src);
                    if (!same) {
                        const char *ibase = strrchr(isrc, '/');
                        ibase = ibase ? ibase + 1 : isrc;
                        same = str_ieqd(ibase, want_base);
                    }
                    if (same && chapter_find_anchor(&b->chapters[i], frag, &off)) {
                        ch = i;
                        break;
                    }
                }
            }
        }
    }
    free(frag);
    free(target);
    if (out_chapter) *out_chapter = ch;
    if (out_off) *out_off = off;
    return true;
}

void book_resolve_toc(Book *b) {
    for (int i = 0; i < b->ntoc; i++) {
        TocEntry *e = &b->toc[i];
        if (e->href && e->href[0]) {
            int ch = -1;
            uint32_t off = 0;
            if (book_resolve_href(b, -1, e->href, &ch, &off)) {
                e->chapter = ch;
                e->off = off;
            }
        }
    }
}

void book_fill_toc_from_chapters(Book *b, int max_depth) {
    (void)max_depth;
    for (int i = 0; i < b->ntoc; i++) {
        free(b->toc[i].title);
        free(b->toc[i].href);
    }
    b->ntoc = 0;
    for (int i = 0; i < b->nchapters; i++) {
        Chapter *c = &b->chapters[i];
        if (!c->title || !c->title[0]) chapter_finalize_title(c);
        uint32_t off = 0;
        for (int j = 0; j < c->nparas; j++) {
            if (c->paras[j].len > 0) { off = c->paras[j].off; break; }
        }
        int idx = b->ntoc;
        book_add_toc(b, 0, c->title, NULL);
        b->toc[idx].chapter = i;
        b->toc[idx].off = off;
    }
}

void book_fill_toc_headings(Book *b, int max_entries) {
    for (int i = 0; i < b->ntoc; i++) {
        free(b->toc[i].title);
        free(b->toc[i].href);
    }
    b->ntoc = 0;
    for (int i = 0; i < b->nchapters && b->ntoc < max_entries; i++) {
        Chapter *c = &b->chapters[i];
        for (int j = 0; j < c->nparas && b->ntoc < max_entries; j++) {
            Para *p = &c->paras[j];
            if (p->len == 0) continue;
            int depth = -1;
            if (p->kind == PARA_H1) depth = 0;
            else if (p->kind == PARA_H2) depth = 1;
            else if (p->kind == PARA_H3) depth = 2;
            if (depth < 0) continue;
            wchar_t *t = chapter_text_range(c, p->off, p->off + p->len);
            wc_collapse_ws(t);
            if (wcslen(t) > 72) { t[72] = 0; }
            int idx = b->ntoc;
            book_add_toc(b, depth, t, NULL);
            b->toc[idx].chapter = i;
            b->toc[idx].off = p->off;
            free(t);
        }
    }
    if (b->ntoc == 0) book_fill_toc_from_chapters(b, 0);
}

/* ---------- large-book post-processing: paragraph/chapter splitting + weight cache ---------- */
static bool para_is_heading(const Para *p) {
    return p->kind >= PARA_H1 && p->kind <= PARA_H4;
}

static double para_weight_of(const Para *p) {
    double w = p->len ? (double)p->len + 1.0 : 0.0;
    if (p->kind == PARA_IMAGE) w += 260.0;
    else if (p->kind == PARA_HR) w += 80.0;
    return w;
}

static double chapter_weight_of(const Chapter *c) {
    double w = 0;
    for (int i = 0; i < c->nparas; i++) w += para_weight_of(&c->paras[i]);
    return w;
}

static void book_update_metrics(Book *b) {
    double acc = 0;
    for (int i = 0; i < b->nchapters; i++) {
        Chapter *c = &b->chapters[i];
        double w = chapter_weight_of(c);
        if (w < 1.0) w = 1.0;
        c->weight = w;
        c->weight_start = acc;
        acc += w;
    }
    b->total_weight = acc > 0 ? acc : 1.0;
}

static bool wc_is_high_surrogate(wchar_t ch) { return ch >= 0xD800 && ch <= 0xDBFF; }

static bool md_sentence_break_char(wchar_t ch) {
    return ch == L'\n' || ch == L'。' || ch == L'！' || ch == L'？' || ch == L'.' || ch == L'!' ||
           ch == L'?' || ch == L'；' || ch == L';';
}

static bool md_like_break_char(wchar_t ch) {
    return md_sentence_break_char(ch) || ch == L' ' || ch == L'\t' || ch == L'，' || ch == L'、' ||
           ch == L',' || ch == L':' || ch == L'：';
}

/* Split an oversized single paragraph into <= LEAFREAD_MAX_PARA_CHARS slices at natural boundaries.
   Paragraph offsets stay in the chapter's original text coordinates. */
static void chapter_split_long_paras(Chapter *c) {
    if (!c) return;
    bool any = false;
    for (int i = 0; i < c->nparas; i++) {
        if (c->paras[i].len > LEAFREAD_MAX_PARA_CHARS) { any = true; break; }
    }
    if (!any) return;
    Para *np = NULL;
    int nn = 0, ncap = 0;
    for (int i = 0; i < c->nparas; i++) {
        Para p = c->paras[i];
        if (p.len <= LEAFREAD_MAX_PARA_CHARS) {
            if (nn >= ncap) { ncap = ncap ? ncap * 2 : 64; np = xrealloc(np, (size_t)ncap * sizeof(Para)); }
            np[nn++] = p;
            continue;
        }
        uint32_t pos = 0;
        bool first = true;
        while (pos < p.len) {
            uint32_t remain = p.len - pos;
            uint32_t take = remain > LEAFREAD_MAX_PARA_CHARS ? LEAFREAD_MAX_PARA_CHARS : remain;
            if (remain > LEAFREAD_MAX_PARA_CHARS) {
                uint32_t lo = take * 55 / 100;
                uint32_t best = 0;
                for (uint32_t k = take; k > lo; k--) {
                    if (md_sentence_break_char(c->text[p.off + pos + k - 1])) { best = k; break; }
                }
                if (best < lo) {
                    for (uint32_t k = take; k > lo; k--) {
                        if (md_like_break_char(c->text[p.off + pos + k - 1])) { best = k; break; }
                    }
                }
                if (best >= lo) take = best;
                if (take > 1 && wc_is_high_surrogate(c->text[p.off + pos + take - 1])) take--;
            }
            if (take == 0) take = 1;
            Para q = p;
            q.off = p.off + pos;
            q.len = take;
            if (!first) q.marker[0] = 0;
            if (nn >= ncap) { ncap = ncap ? ncap * 2 : 64; np = xrealloc(np, (size_t)ncap * sizeof(Para)); }
            np[nn++] = q;
            pos += take;
            first = false;
        }
    }
    free(c->paras);
    c->paras = np;
    c->nparas = nn;
    c->cap_paras = ncap;
}

static int *chapter_calc_cuts(const Chapter *c, int *out_ncuts) {
    int n = c->nparas;
    int cap = 8, nc = 0;
    int *cuts = xmalloc((size_t)cap * sizeof(int));
    cuts[nc++] = 0;
    int i = 0;
    while (i < n) {
        int start = i;
        double w = 0;
        while (i < n) {
            w += para_weight_of(&c->paras[i]);
            i++;
            if (w >= LEAFREAD_SPLIT_TARGET) break;
        }
        if (i >= n) break;
        /* Prefer cutting just before a nearby heading so sections stay intact. */
        int best = -1;
        double look_w = 0;
        for (int j = i; j < n && j < i + 64; j++) {
            if (look_w > LEAFREAD_SPLIT_TARGET * 0.40) break;
            if (para_is_heading(&c->paras[j])) { best = j; break; }
            look_w += para_weight_of(&c->paras[j]);
        }
        if (best > start) i = best;
        if (i <= start || i >= n) break;
        if (nc >= cap) { cap *= 2; cuts = xrealloc(cuts, (size_t)cap * sizeof(int)); }
        cuts[nc++] = i;
    }
    *out_ncuts = nc;
    return cuts;
}

static void chapter_make_piece(Chapter *dst, const Chapter *src, int pa, int pb, uint32_t start_off,
                               uint32_t end_off, bool last_piece, const wchar_t *title) {
    memset(dst, 0, sizeof(*dst));
    dst->title = title ? xwcsdup(title) : xwcsdup(L"");
    dst->src = xstrdup(src->src ? src->src : "");
    if (end_off < start_off) end_off = start_off;
    if (end_off > src->text_len) end_off = src->text_len;
    if (start_off > src->text_len) start_off = src->text_len;
    uint32_t len = end_off - start_off;
    dst->text = xmalloc((size_t)(len + 1) * sizeof(wchar_t));
    if (len) memcpy(dst->text, src->text + start_off, (size_t)len * sizeof(wchar_t));
    dst->text[len] = 0;
    dst->text_len = len;
    dst->text_cap = len + 1;

    int np = pb - pa;
    if (np < 1) np = 1;
    dst->paras = xmalloc((size_t)np * sizeof(Para));
    dst->cap_paras = np;
    for (int i = pa; i < pb; i++) {
        Para p = src->paras[i];
        if (p.off >= start_off) p.off -= start_off; else p.off = 0;
        if (p.off > len) p.off = len;
        dst->paras[dst->nparas++] = p;
    }

    for (int i = 0; i < src->nruns; i++) {
        const StyleRun *r = &src->runs[i];
        uint32_t rs = r->off, re = rs + r->len;
        if (re <= start_off || rs >= end_off) continue;
        uint32_t ws = rs > start_off ? rs : start_off;
        uint32_t we = re < end_off ? re : end_off;
        if (we > ws) chapter_add_style(dst, ws - start_off, we - ws, r->flags);
    }
    for (int i = 0; i < src->nlinks; i++) {
        const LinkRef *l = &src->links[i];
        uint32_t ls = l->off, le = ls + l->len;
        if (le <= start_off || ls >= end_off) continue;
        uint32_t ws = ls > start_off ? ls : start_off;
        uint32_t we = le < end_off ? le : end_off;
        if (we > ws) chapter_add_link(dst, ws - start_off, we - ws, l->href);
    }
    for (int i = 0; i < src->nanchors; i++) {
        const Anchor *a = &src->anchors[i];
        bool in = a->off >= start_off && (a->off < end_off || (last_piece && a->off <= src->text_len));
        if (len == 0 && !last_piece) in = false;
        if (in) {
            uint32_t ao = a->off >= start_off ? a->off - start_off : 0;
            if (ao > len) ao = len;
            chapter_add_anchor(dst, a->id, ao);
        }
    }
}

typedef struct SplitMap {
    int new_first;
    int npieces;
    uint32_t *starts;
} SplitMap;

static void split_map_pos(const SplitMap *m, uint32_t off, int *ch, uint32_t *o) {
    int k = 0;
    if (m->npieces > 1 && m->starts) {
        for (int j = 0; j < m->npieces; j++) {
            if (off >= m->starts[j]) k = j; else break;
        }
    }
    *ch = m->new_first + k;
    uint32_t base = (m->npieces > 1 && m->starts) ? m->starts[k] : 0;
    *o = off >= base ? off - base : 0;
}

static void book_split_large_chapters(Book *b) {
    if (!b || b->nchapters <= 0 || b->is_comic) return;
    for (int i = 0; i < b->nchapters; i++) chapter_split_long_paras(&b->chapters[i]);
    bool any = false;
    for (int i = 0; i < b->nchapters; i++) {
        if (chapter_weight_of(&b->chapters[i]) > LEAFREAD_SPLIT_TARGET && b->chapters[i].nparas > 1) {
            any = true;
            break;
        }
    }
    if (!any) return;

    int oldn = b->nchapters;
    SplitMap *maps = xcalloc((size_t)oldn, sizeof(SplitMap));
    int newcap = oldn + 16;
    Chapter *nc = xcalloc((size_t)newcap, sizeof(Chapter));
    int out = 0, split_src = 0, pieces_total = 0;
    for (int i = 0; i < oldn; i++) {
        Chapter *c = &b->chapters[i];
        double w = chapter_weight_of(c);
        if (w <= LEAFREAD_SPLIT_TARGET || c->nparas <= 1) {
            if (out >= newcap) { newcap *= 2; nc = xrealloc(nc, (size_t)newcap * sizeof(Chapter)); }
            maps[i].new_first = out;
            maps[i].npieces = 1;
            maps[i].starts = NULL;
            nc[out++] = *c;
            memset(c, 0, sizeof(*c));
            continue;
        }
        int ncuts = 1;
        int *cuts = chapter_calc_cuts(c, &ncuts);
        if (ncuts <= 1) {
            free(cuts);
            if (out >= newcap) { newcap *= 2; nc = xrealloc(nc, (size_t)newcap * sizeof(Chapter)); }
            maps[i].new_first = out;
            maps[i].npieces = 1;
            nc[out++] = *c;
            memset(c, 0, sizeof(*c));
            continue;
        }
        while (out + ncuts > newcap) { newcap *= 2; nc = xrealloc(nc, (size_t)newcap * sizeof(Chapter)); }
        maps[i].new_first = out;
        maps[i].npieces = ncuts;
        maps[i].starts = xmalloc((size_t)ncuts * sizeof(uint32_t));
        for (int k = 0; k < ncuts; k++) {
            int pa = cuts[k];
            int pb = k + 1 < ncuts ? cuts[k + 1] : c->nparas;
            uint32_t start = c->paras[pa].off;
            uint32_t end = k + 1 < ncuts ? c->paras[cuts[k + 1]].off : c->text_len;
            maps[i].starts[k] = start;
            wchar_t *title = NULL;
            if (k == 0) {
                title = xwcsdup(c->title ? c->title : L"");
            } else if (c->title && c->title[0]) {
                size_t tl = wcslen(c->title);
                title = xmalloc((tl + 8) * sizeof(wchar_t));
                swprintf(title, tl + 8, L"%ls（续）", c->title);
            } else {
                title = xwcsdup(L"");
            }
            chapter_make_piece(&nc[out], c, pa, pb, start, end, k + 1 == ncuts, title);
            free(title);
            if (!nc[out].title || !nc[out].title[0]) chapter_finalize_title(&nc[out]);
            out++;
        }
        free(cuts);
        chapter_free(c);
        split_src++;
        pieces_total += ncuts;
    }
    free(b->chapters);
    b->chapters = nc;
    b->nchapters = out;
    b->cap_chapters = newcap;

    /* Remap TOC, saved position, annotations and bookmarks from old chapter indices/offsets. */
    for (int i = 0; i < b->ntoc; i++) {
        TocEntry *e = &b->toc[i];
        if (e->chapter < 0 || e->chapter >= oldn) continue;
        int nch = e->chapter; uint32_t noff = e->off;
        split_map_pos(&maps[e->chapter], e->off, &nch, &noff);
        if (nch >= 0 && nch < b->nchapters) {
            if (noff > b->chapters[nch].text_len) noff = b->chapters[nch].text_len;
            e->chapter = nch; e->off = noff;
        }
    }
    if (b->last_chapter >= 0 && b->last_chapter < oldn) {
        int nch = b->last_chapter; uint32_t noff = b->last_off;
        split_map_pos(&maps[b->last_chapter], b->last_off, &nch, &noff);
        if (nch >= 0 && nch < b->nchapters) {
            if (noff > b->chapters[nch].text_len) noff = b->chapters[nch].text_len;
            b->last_chapter = nch; b->last_off = noff;
        }
    }
    for (int i = 0; i < b->nanns; i++) {
        Annotation *an = &b->anns[i];
        if (an->chapter < 0 || an->chapter >= oldn) continue;
        int nch = an->chapter; uint32_t noff = an->start;
        split_map_pos(&maps[an->chapter], an->start, &nch, &noff);
        uint32_t noff_end = an->end;
        if (maps[an->chapter].npieces > 1 && maps[an->chapter].starts) {
            int k = nch - maps[an->chapter].new_first;
            uint32_t base = maps[an->chapter].starts[k];
            int kend = 0;
            for (int j = 0; j < maps[an->chapter].npieces; j++) {
                if (an->end >= maps[an->chapter].starts[j]) kend = j; else break;
            }
            if (kend == k) noff_end = an->end - base;
            else {
                uint32_t piece_end = k + 1 < maps[an->chapter].npieces ? maps[an->chapter].starts[k + 1]
                                                                       : b->chapters[nch].text_len;
                uint32_t plen = b->chapters[nch].text_len;
                (void)piece_end;
                noff_end = plen;
            }
        } else {
            noff_end = an->end;
        }
        if (nch >= 0 && nch < b->nchapters) {
            uint32_t tl = b->chapters[nch].text_len;
            if (noff > tl) noff = tl;
            if (noff_end > tl) noff_end = tl;
            if (noff_end < noff) noff_end = noff;
            an->chapter = nch; an->start = noff; an->end = noff_end;
        }
    }
    for (int i = 0; i < b->nbms; i++) {
        Bookmark *bm = &b->bms[i];
        if (bm->chapter < 0 || bm->chapter >= oldn) continue;
        int nch = bm->chapter; uint32_t noff = bm->off;
        split_map_pos(&maps[bm->chapter], bm->off, &nch, &noff);
        if (nch >= 0 && nch < b->nchapters) {
            uint32_t tl = b->chapters[nch].text_len;
            if (noff > tl) noff = tl;
            bm->chapter = nch; bm->off = noff;
        }
    }
    for (int i = 0; i < oldn; i++) free(maps[i].starts);
    free(maps);
    log_msg("split: %d source chapter(s) into %d pieces (%d -> %d chapters)", split_src, pieces_total, oldn, out);
}

/* Trim growth slack left by the doubling builders so the retained book stays compact. */
static void chapter_shrink_buffers(Chapter *c) {
    if (!c) return;
    if (c->text && c->text_cap > c->text_len + 1) {
        wchar_t *nt = xrealloc(c->text, ((size_t)c->text_len + 1) * sizeof(wchar_t));
        c->text = nt;
        c->text_cap = c->text_len + 1;
    }
    if (c->paras && c->cap_paras > c->nparas) {
        c->paras = xrealloc(c->paras, (size_t)c->nparas * sizeof(Para));
        c->cap_paras = c->nparas;
    }
    if (c->runs && c->cap_runs > c->nruns) {
        c->runs = xrealloc(c->runs, (size_t)c->nruns * sizeof(StyleRun));
        c->cap_runs = c->nruns;
    }
    if (c->links && c->cap_links > c->nlinks) {
        c->links = xrealloc(c->links, (size_t)c->nlinks * sizeof(LinkRef));
        c->cap_links = c->nlinks;
    }
    if (c->anchors && c->cap_anchors > c->nanchors) {
        c->anchors = xrealloc(c->anchors, (size_t)c->nanchors * sizeof(Anchor));
        c->cap_anchors = c->nanchors;
    }
}

/* ---------- images ---------- */
int book_add_image_decoded(Book *b, const char *id, const uint8_t *data, size_t len, Gfx *gfx,
                           int max_dim) {
    char *norm = u8_path_normalize(id);
    for (int i = 0; i < b->nimages; i++) {
        if (str_ieqd(b->images[i].id, norm)) {
            free(norm);
            return i;
        }
    }
    int iw = 0, ih = 0;
    if (!gfx_image_header_size(gfx, data, len, &iw, &ih) || iw <= 0 || ih <= 0) {
        free(norm);
        return -1;
    }
    if (b->nimages >= b->cap_images) {
        b->cap_images = b->cap_images ? b->cap_images * 2 : 8;
        b->images = xrealloc(b->images, (size_t)b->cap_images * sizeof(BookImage));
    }
    BookImage *bi = &b->images[b->nimages];
    memset(bi, 0, sizeof(*bi));
    bi->id = norm;
    bi->w = iw;
    bi->h = ih;
    bi->max_dim = max_dim > 0 ? max_dim : 1600;
    bi->data = xmalloc(len);
    memcpy(bi->data, data, len);
    bi->data_len = len;
    bi->bitmap = NULL;
    bi->bitmap_bytes = 0;
    return b->nimages++;
}

/* Register an image by its ZIP entry only; raw bytes are re-read on demand at display time. */
int book_add_image_zip(Book *b, const char *id, const char *entry, const uint8_t *probe, size_t probe_len,
                       Gfx *gfx, int max_dim) {
    if (!b || !id || !entry || !entry[0]) return -1;
    char *norm = u8_path_normalize(id);
    for (int i = 0; i < b->nimages; i++) {
        if (str_ieqd(b->images[i].id, norm)) {
            free(norm);
            return i;
        }
    }
    int iw = 0, ih = 0;
    if (!gfx_image_header_size(gfx, probe, probe_len, &iw, &ih) || iw <= 0 || ih <= 0) {
        free(norm);
        return -1;
    }
    if (b->nimages >= b->cap_images) {
        b->cap_images = b->cap_images ? b->cap_images * 2 : 8;
        b->images = xrealloc(b->images, (size_t)b->cap_images * sizeof(BookImage));
    }
    BookImage *bi = &b->images[b->nimages];
    memset(bi, 0, sizeof(*bi));
    bi->id = norm;
    bi->zip_entry = xstrdup(entry);
    bi->w = iw;
    bi->h = ih;
    bi->max_dim = max_dim > 0 ? max_dim : 1600;
    bi->data = NULL;
    bi->data_len = 0;
    return b->nimages++;
}

uint8_t *book_image_load_bytes(Book *b, BookImage *im, size_t *out_len, bool *must_free) {
    if (out_len) *out_len = 0;
    if (must_free) *must_free = false;
    if (!b || !im) return NULL;
    if (im->data && im->data_len > 0) {
        if (out_len) *out_len = im->data_len;
        return im->data;
    }
    if (!im->zip_entry || !im->zip_entry[0] || !b->wpath) return NULL;
    /* Map the archive read-only instead of loading the whole file into the heap: only the
       central directory and the requested entry's pages are touched, then unmapped. */
    HANDLE hf = CreateFileW(b->wpath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER li;
    if (!GetFileSizeEx(hf, &li) || li.QuadPart <= 0) {
        CloseHandle(hf);
        return NULL;
    }
    HANDLE hm = CreateFileMappingW(hf, NULL, PAGE_READONLY, 0, 0, NULL);
    void *view = hm ? MapViewOfFile(hm, FILE_MAP_READ, 0, 0, 0) : NULL;
    uint8_t *d = NULL;
    if (view) {
        ZipArchive z;
        if (zip_open_mem(&z, view, (size_t)li.QuadPart)) {
            size_t dl = 0;
            d = zip_read(&z, im->zip_entry, &dl);
            zip_close(&z);
            if (d) {
                if (out_len) *out_len = dl;
                if (must_free) *must_free = true;
            }
        }
        UnmapViewOfFile(view);
    }
    if (hm) CloseHandle(hm);
    CloseHandle(hf);
    return d;
}

BookImage *book_find_image(Book *b, const char *id) {
    int idx = book_image_index(b, id);
    return idx >= 0 ? &b->images[idx] : NULL;
}
int book_image_index(Book *b, const char *id) {
    if (!b || !id) return -1;
    char *norm = u8_path_normalize(id);
    int found = -1;
    for (int i = 0; i < b->nimages; i++) {
        if (str_ieqd(b->images[i].id, norm)) { found = i; break; }
    }
    if (found < 0) {
        const char *bn = u8_path_basename(norm);
        for (int i = 0; i < b->nimages; i++) {
            if (str_ieqd(u8_path_basename(b->images[i].id), bn)) { found = i; break; }
        }
    }
    free(norm);
    return found;
}

/* ---------- formats ---------- */
const char *book_detect_format(const wchar_t *path) {
    const wchar_t *ext = path_ext_w(path);
    if (wcs_equal_ci(ext, L".epub")) return "EPUB";
    if (wcs_equal_ci(ext, L".txt")) return "TXT";
    if (wcs_equal_ci(ext, L".md") || wcs_equal_ci(ext, L".markdown")) return "MD";
    if (wcs_equal_ci(ext, L".html") || wcs_equal_ci(ext, L".htm") || wcs_equal_ci(ext, L".xhtml")) return "HTML";
    if (wcs_equal_ci(ext, L".fb2")) return "FB2";
    if (wcs_equal_ci(ext, L".cbz")) return "CBZ";
    return NULL;
}

bool book_is_supported_path(const wchar_t *path) {
    return book_detect_format(path) != NULL;
}

bool book_parse_file(Book *b, Gfx *gfx, wchar_t *err, int errcap) {
    if (err && errcap) err[0] = 0;
    if (!b || !b->wpath) return false;
    if (!b->format) {
        const char *fmt = book_detect_format(b->wpath);
        if (!fmt) {
            if (err) _snwprintf(err, errcap, L"不支持的文件格式");
            return false;
        }
        b->format = xstrdup(fmt);
    }
    size_t len = 0;
    uint8_t *data = read_file_w(b->wpath, &len);
    if (!data) {
        if (err) _snwprintf(err, errcap, L"无法读取图书文件");
        return false;
    }
    bool ok = false;
    int64_t t_parse0 = now_ms();
    bool is_epub = str_ieqd(b->format, "EPUB");
    bool is_txt = str_ieqd(b->format, "TXT");
    bool is_md = str_ieqd(b->format, "MD");
    bool is_html = str_ieqd(b->format, "HTML");
    bool is_fb2 = str_ieqd(b->format, "FB2");
    bool is_cbz = str_ieqd(b->format, "CBZ");
    if (is_epub) ok = epub_parse(b, gfx, data, len, err, errcap);
    else if (is_txt) ok = txt_parse(b, gfx, data, len, err, errcap);
    else if (is_md) ok = md_parse(b, gfx, data, len, b->wpath, err, errcap);
    else if (is_html) ok = html_file_parse(b, gfx, data, len, b->wpath, err, errcap);
    else if (is_fb2) ok = fb2_parse(b, gfx, data, len, err, errcap);
    else if (is_cbz) ok = cbz_parse(b, gfx, data, len, err, errcap);
    else if (err) _snwprintf(err, errcap, L"不支持的文件格式");
    free(data);
    if (ok) {
        b->file_size = file_size_w(b->wpath);
        int64_t tsplit0 = now_ms();
        book_split_large_chapters(b);
        for (int i = 0; i < b->nchapters; i++) chapter_shrink_buffers(&b->chapters[i]);
        if (b->chapters && b->cap_chapters > b->nchapters) {
            b->chapters = xrealloc(b->chapters, (size_t)b->nchapters * sizeof(Chapter));
            b->cap_chapters = b->nchapters;
        }
        book_update_metrics(b);
        if (now_ms() - tsplit0 >= 20)
            log_msg("post-process: %lld ms", (long long)(now_ms() - tsplit0));
        b->loaded = true;
        log_msg("parsed %s: %d ch, %.1f MB, %lld ms", b->format,
                b->nchapters, (double)len / 1048576.0, (long long)(now_ms() - t_parse0));
    } else {
        book_free_content(b);
    }
    return ok;
}