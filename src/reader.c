#include "app.h"
#include "reader.h"
#include "store.h"
#include <string.h>
#include <math.h>
#include <stdio.h>
#include <shellapi.h>

static Chapter *cur_ch(Reader *r) {
    if (!r || !r->book || !r->book->loaded) return NULL;
    if (r->chapter < 0 || r->chapter >= r->book->nchapters) return NULL;
    return &r->book->chapters[r->chapter];
}

void reader_init(Reader *r) {
    memset(r, 0, sizeof(*r));
    r->selected_ann_id = 0;
    r->mouse_para = -1;
}

static void pcache_entry_clear(PCache *c) {
    if (!c) return;
    if (c->layout) c->layout->lpVtbl->Release(c->layout);
    free(c->tops);
    free(c->heights);
    memset(c, 0, sizeof(*c));
}

static void pcache_clear(Reader *r) {
    for (int i = 0; i < READER_PCACHE; i++) pcache_entry_clear(&r->pcache[i]);
    r->npcache = 0;
    r->tick = 0;
}

static PCache *pcache_get(App *a, int para_idx) {
    Reader *r = &a->reader;
    Chapter *ch = cur_ch(r);
    if (!ch || para_idx < 0 || para_idx >= ch->nparas) return NULL;
    for (int i = 0; i < r->npcache; i++) {
        if (r->pcache[i].used && r->pcache[i].para == para_idx) {
            r->pcache[i].stamp = ++r->tick;
            return &r->pcache[i];
        }
    }
    int slot = -1;
    for (int i = 0; i < READER_PCACHE; i++) {
        if (!r->pcache[i].used) { slot = i; break; }
    }
    if (slot < 0) {
        uint32_t best = 0xFFFFFFFFu;
        for (int i = 0; i < READER_PCACHE; i++) {
            if (r->pcache[i].stamp < best) { best = r->pcache[i].stamp; slot = i; }
        }
    }
    PCache *c = &r->pcache[slot];
    pcache_entry_clear(c);
    const Para *p = &ch->paras[para_idx];
    ParaStyleInfo si;
    layout_para_style(p, &a->cfg, r->cl.col_w, &si);
    IDWriteTextLayout *layout = layout_make_para_layout(&a->gfx, ch, p, &a->cfg, a->cfg.font_size, si.width, &si);
    c->used = true;
    c->para = para_idx;
    c->layout = layout;
    c->indent_left = si.indent_left;
    c->width = si.width;
    c->size = si.size;
    c->line_factor = si.line_factor;
    c->nlines = 0;
    c->total_h = 0;
    if (layout) {
        layout_get_lines(layout, &c->nlines, &c->tops, &c->heights, &c->total_h);
    }
    c->stamp = ++r->tick;
    if (r->npcache < READER_PCACHE) r->npcache++;
    return c;
}

static bool dw_line_char_start(IDWriteTextLayout *layout, int line, uint32_t *out_start) {
    *out_start = 0;
    if (!layout) return false;
    UINT32 n = 0;
    if (FAILED(layout->lpVtbl->GetLineMetrics(layout, NULL, 0, &n)) || n == 0) return false;
    if (n > 20000) n = 20000;
    DWRITE_LINE_METRICS *lm = xcalloc(n, sizeof(DWRITE_LINE_METRICS));
    UINT32 got = 0;
    if (FAILED(layout->lpVtbl->GetLineMetrics(layout, lm, n, &got)) || got == 0) { free(lm); return false; }
    uint32_t sum = 0;
    for (UINT32 i = 0; i < got && (int)i < line; i++) sum += lm[i].length;
    free(lm);
    *out_start = sum;
    return true;
}

static int dw_line_at_char(IDWriteTextLayout *layout, uint32_t rel, int nlines_hint) {
    if (!layout) return 0;
    UINT32 n = 0;
    if (FAILED(layout->lpVtbl->GetLineMetrics(layout, NULL, 0, &n)) || n == 0) return 0;
    if (n > 20000) n = 20000;
    DWRITE_LINE_METRICS *lm = xcalloc(n, sizeof(DWRITE_LINE_METRICS));
    UINT32 got = 0;
    if (FAILED(layout->lpVtbl->GetLineMetrics(layout, lm, n, &got)) || got == 0) { free(lm); return 0; }
    uint32_t sum = 0;
    int res = (int)got - 1;
    for (UINT32 i = 0; i < got; i++) {
        sum += lm[i].length;
        if (rel < sum) { res = (int)i; break; }
    }
    free(lm);
    if (nlines_hint > 0 && res >= nlines_hint) res = nlines_hint - 1;
    return res;
}

static uint32_t reader_sig(App *a, float vx, float vy, float vw, float vh) {
    ReaderConfig *c = &a->cfg;
    int buf[18] = {0};
    buf[0] = (int)(c->font_size * 100);
    buf[1] = (int)(c->line_height * 100);
    buf[2] = (int)(c->para_spacing * 100);
    buf[3] = (int)c->margin;
    buf[4] = c->columns;
    buf[5] = c->view_mode;
    buf[6] = c->justify;
    buf[7] = (int)(vx * 4);
    buf[8] = (int)(vy * 4);
    buf[9] = (int)(vw * 4);
    buf[10] = (int)(vh * 4);
    buf[11] = a->reader.chapter;
    buf[12] = c->font[0] ^ (c->font[1] << 8) ^ (c->font[2] << 16);
    buf[13] = c->first_line_indent;
    buf[14] = c->cjk_font[0] ? 1 : 0;
    uint64_t h = fnv1a64(buf, sizeof(buf), 0x9E3779B97F4A7C15ULL);
    h = fnv1a64(c->font, (int)(wcslen(c->font) * sizeof(wchar_t)), h);
    h = fnv1a64(c->cjk_font, (int)(wcslen(c->cjk_font) * sizeof(wchar_t)), h);
    h = fnv1a64(c->mono_font, (int)(wcslen(c->mono_font) * sizeof(wchar_t)), h);
    return (uint32_t)(h ^ (h >> 32));
}

static void reader_update_off_from_page(App *a);

static int chapter_page_count(Reader *r) {
    if (!r->layout_ready) return 1;
    if (r->scroll) return 1;
    int n = (r->cl.ncols + r->cpv - 1) / (r->cpv > 0 ? r->cpv : 1);
    return n < 1 ? 1 : n;
}

static void reader_locate_off(App *a, uint32_t off, int *out_page, float *out_scroll) {
    Reader *r = &a->reader;
    Chapter *ch = cur_ch(r);
    int page = 0;
    float sc = 0;
    if (!ch || !r->cl.valid) { *out_page = 0; *out_scroll = 0; return; }
    if (off > ch->text_len) off = ch->text_len;
    int pidx = chapter_para_at(ch, off);
    if (pidx < 0) { *out_page = 0; *out_scroll = 0; return; }
    /* prefer the nearest text paragraph at/after pidx */
    int tpi = -1;
    for (int k = pidx; k < ch->nparas; k++) {
        if (ch->paras[k].kind != PARA_IMAGE && ch->paras[k].kind != PARA_HR && ch->paras[k].len > 0) { tpi = k; break; }
    }
    if (tpi < 0) {
        for (int k = pidx; k >= 0; k--) {
            if (ch->paras[k].kind != PARA_IMAGE && ch->paras[k].kind != PARA_HR && ch->paras[k].len > 0) { tpi = k; break; }
        }
    }
    int target_line = 0;
    PCache *c = NULL;
    if (tpi >= 0) {
        c = pcache_get(a, tpi);
        uint32_t rel = off > ch->paras[tpi].off ? off - ch->paras[tpi].off : 0;
        if (rel > ch->paras[tpi].len) rel = ch->paras[tpi].len;
        if (c && c->layout) {
            uint32_t pfx = (uint32_t)layout_para_prefix(ch, &ch->paras[tpi], &a->cfg);
            target_line = dw_line_at_char(c->layout, rel + pfx, c->nlines);
        }
    }
    if (r->scroll) {
        for (int si = 0; si < r->cl.nslices; si++) {
            LayoutSlice *s = &r->cl.slices[si];
            if (s->para == tpi) {
                int line = target_line;
                if (line >= s->first_line + s->line_count) line = s->first_line + s->line_count - 1;
                if (line < s->first_line) line = s->first_line;
                float y = s->y;
                if (c && c->tops && line < c->nlines) y += c->tops[line];
                sc = y - 16.0f;
                break;
            }
        }
        float maxs = r->cl.scroll_h - r->col_h;
        if (maxs < 0) maxs = 0;
        if (sc > maxs) sc = maxs;
        if (sc < 0) sc = 0;
        *out_page = 0;
        *out_scroll = sc;
        return;
    }
    for (int col = 0; col < r->cl.ncols && tpi >= 0; col++) {
        LayoutColumn *lc = &r->cl.cols[col];
        for (int k = 0; k < lc->n_slices; k++) {
            LayoutSlice *s = &r->cl.slices[lc->first_slice + k];
            if (s->para == tpi) {
                bool inside = target_line >= s->first_line && target_line < s->first_line + s->line_count;
                if (inside) { page = col / r->cpv; *out_page = page; *out_scroll = 0; return; }
            }
        }
    }
    /* fallback: nearest following slice column */
    for (int col = 0; col < r->cl.ncols && tpi >= 0; col++) {
        LayoutColumn *lc = &r->cl.cols[col];
        for (int k = 0; k < lc->n_slices; k++) {
            LayoutSlice *s = &r->cl.slices[lc->first_slice + k];
            if (s->para >= tpi) { *out_page = col / r->cpv; *out_scroll = 0; return; }
        }
    }
    *out_page = chapter_page_count(r) - 1;
    *out_scroll = 0;
}

static void reader_update_off_from_page(App *a) {
    Reader *r = &a->reader;
    Chapter *ch = cur_ch(r);
    if (!ch || !r->layout_ready) return;
    uint32_t new_off = r->off;
    if (r->scroll) {
        float probe = r->scroll_y + 18.0f;
        bool found = false;
        for (int si = 0; si < r->cl.nslices; si++) {
            LayoutSlice *s = &r->cl.slices[si];
            if (probe >= s->y && probe < s->y + s->h + 2.0f) {
                const Para *p = &ch->paras[s->para];
                if (p->kind == PARA_IMAGE || p->kind == PARA_HR || p->len == 0) { new_off = p->off; }
                else {
                    PCache *c = pcache_get(a, s->para);
                    uint32_t rel = 0;
                    if (c && c->tops) {
                        float ly = probe - s->y;
                        int line = 0;
                        for (int k = 0; k < c->nlines; k++) {
                            if (ly >= c->tops[k]) line = k; else break;
                        }
                        uint32_t ls = 0;
                        if (c->layout) dw_line_char_start(c->layout, line, &ls);
                        uint32_t pfx = (uint32_t)layout_para_prefix(ch, p, &a->cfg);
                        rel = ls > pfx ? ls - pfx : 0;
                    }
                    new_off = p->off + (rel > p->len ? p->len : rel);
                }
                found = true;
                break;
            }
        }
        if (!found) {
            if (r->scroll_y >= reader_scroll_max(a) - 1.0f && r->cl.nslices > 0) {
                LayoutSlice *s = &r->cl.slices[r->cl.nslices - 1];
                new_off = ch->paras[s->para].off;
            } else if (r->cl.nslices > 0) {
                new_off = ch->paras[r->cl.slices[0].para].off;
            }
        }
    } else {
        int nsp = chapter_page_count(r);
        if (r->page < 0) r->page = 0;
        if (r->page >= nsp) r->page = nsp - 1;
        int col = r->page * r->cpv;
        if (col < r->cl.ncols) {
            LayoutColumn *lc = &r->cl.cols[col];
            if (lc->n_slices > 0) {
                LayoutSlice *s = &r->cl.slices[lc->first_slice];
                const Para *p = &ch->paras[s->para];
                uint32_t rel = 0;
                if (p->kind != PARA_IMAGE && p->kind != PARA_HR && p->len > 0) {
                    PCache *c = pcache_get(a, s->para);
                    if (c && c->layout && s->first_line > 0) {
                        dw_line_char_start(c->layout, s->first_line, &rel);
                        uint32_t pfx = (uint32_t)layout_para_prefix(ch, p, &a->cfg);
                        rel = rel > pfx ? rel - pfx : 0;
                    }
                } else {
                    /* if first slice is decorative, prefer following text para start */
                    rel = 0;
                }
                new_off = p->off + (rel > p->len ? p->len : rel);
            }
        }
    }
    if (new_off > ch->text_len) new_off = ch->text_len;
    r->off = new_off;
}

static float reader_scroll_step(Reader *r) {
    float step = r->col_h * 0.86f;
    if (step < 40.0f) step = 40.0f;
    return step;
}

static void reader_touch_location(App *a, bool emit) {
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b) return;
    b->last_chapter = r->chapter;
    b->last_off = r->off;
    double prog = reader_progress(a);
    b->progress = prog;
    store_mark_library_dirty(a);
    if (emit) {
        int64_t now = now_ms();
        if (now - r->last_loc_emit_ms >= 120) {
            r->last_loc_emit_ms = now;
            store_emit(a, "location_change", "iid", r->chapter, (int)r->off, prog);
        }
    }
}

static void reader_layout_build(App *a) {
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b || !b->loaded) return;
    if (r->chapter < 0) r->chapter = 0;
    if (r->chapter >= b->nchapters) r->chapter = b->nchapters - 1;
    if (r->view_w < 40.0f || r->view_h < 40.0f) return;
    float margin = a->cfg.margin;
    float top_pad = 22.0f, bottom_pad = 58.0f;
    if (b->is_comic) { margin = 16.0f; top_pad = 10.0f; bottom_pad = 50.0f; }
    float avail_w = r->view_w - 2.0f * margin;
    float avail_h = r->view_h - top_pad - bottom_pad;
    if (avail_w < 160.0f) avail_w = 160.0f;
    if (avail_h < 100.0f) avail_h = 100.0f;
    r->scroll = a->cfg.view_mode == 1;
    if (r->scroll) {
        r->cpv = 1;
        r->col_gap = 0;
        r->col_w = avail_w > 820.0f && !b->is_comic ? 820.0f : avail_w;
        r->col_h = avail_h;
        r->col_x0 = r->view_x + (r->view_w - r->col_w) * 0.5f;
    } else {
        r->cpv = layout_columns_per_view(&a->cfg, avail_w);
        r->col_gap = LAYOUT_COLUMN_GAP;
        r->col_w = layout_column_width(&a->cfg, avail_w, r->cpv);
        r->col_h = avail_h;
        float total_w = r->col_w * r->cpv + r->col_gap * (r->cpv - 1);
        r->col_x0 = r->view_x + (r->view_w - total_w) * 0.5f;
    }
    r->col_y0 = r->view_y + top_pad;
    pcache_clear(r);
    layout_free(&r->cl);
    int64_t tlay0 = now_ms();
    layout_chapter(&a->gfx, b, r->chapter, &a->cfg, r->col_w, r->col_h, r->scroll, r->cpv, &r->cl);
    if (now_ms() - tlay0 >= 50)
        log_msg("layout ch=%d paras=%d chars=%u: %lld ms", r->chapter, (r->chapter >= 0 && r->chapter < b->nchapters) ? b->chapters[r->chapter].nparas : 0,
                r->chapter >= 0 && r->chapter < b->nchapters ? b->chapters[r->chapter].text_len : 0,
                (long long)(now_ms() - tlay0));
    r->layout_ready = r->cl.valid;
    r->geom_sig = reader_sig(a, r->view_x, r->view_y, r->view_w, r->view_h);
    if (r->layout_ready) {
        int pg = 0;
        float sc = 0;
        reader_locate_off(a, r->off, &pg, &sc);
        r->page = pg;
        r->scroll_y = sc;
        int np = chapter_page_count(r);
        if (r->page >= np) r->page = np - 1;
        if (r->page < 0) r->page = 0;
        if (r->scroll) {
            float maxs = reader_scroll_max(a);
            if (r->scroll_y > maxs) r->scroll_y = maxs;
            if (r->scroll_y < 0) r->scroll_y = 0;
        }
    }
}

void reader_ensure_layout(App *a, float vx, float vy, float vw, float vh) {
    Reader *r = &a->reader;
    if (!r->book || !r->book->loaded) return;
    uint32_t old_chapter = (uint32_t)r->chapter;
    uint32_t sig = reader_sig(a, vx, vy, vw, vh);
    bool view_changed = (r->view_x != vx || r->view_y != vy || r->view_w != vw || r->view_h != vh);
    r->view_x = vx; r->view_y = vy; r->view_w = vw; r->view_h = vh;
    if (!r->layout_ready || view_changed || sig != r->geom_sig) {
        (void)old_chapter;
        reader_layout_build(a);
        if (r->layout_ready) reader_touch_location(a, false);
    }
}

void reader_relayout(App *a) {
    Reader *r = &a->reader;
    if (!r->book || !r->book->loaded) return;
    if (r->view_w < 40.0f) { r->layout_ready = false; return; }
    reader_layout_build(a);
    reader_touch_location(a, false);
    app_mark_dirty(a);
}

float reader_scroll_max(App *a) {
    Reader *r = &a->reader;
    if (!r->layout_ready || !r->scroll) return 0;
    float m = r->cl.scroll_h - r->col_h;
    return m > 0 ? m : 0;
}

/* ================= open / close ================= */
bool reader_open(App *a, Book *b) {
    Reader *r = &a->reader;
    if (!b) return false;
    if (r->book == b && r->layout_ready) return true;
    if (r->book) reader_close(a);
    reader_init(r);
    r->book = b;
    store_load_book_state(a, b);
    if (!b->loaded) {
        wchar_t err[256] = {0};
        if (!book_parse_file(b, &a->gfx, err, ARRAY_LEN(err))) {
            ui_toast(a, L"打开失败：%ls", err[0] ? err : L"无法解析图书");
            r->book = NULL;
            return false;
        }
    }
    if (b->nchapters <= 0) {
        ui_toast(a, L"打开失败：图书没有内容");
        r->book = NULL;
        return false;
    }
    r->chapter = b->last_chapter;
    if (r->chapter < 0) r->chapter = 0;
    if (r->chapter >= b->nchapters) r->chapter = b->nchapters - 1;
    uint32_t tl = b->chapters[r->chapter].text_len;
    r->off = b->last_off > tl ? tl : b->last_off;
    r->view_w = 0; r->view_h = 0; r->layout_ready = false;
    r->page = 0; r->scroll_y = 0;
    r->sel_active = r->sel_dragging = false;
    r->selected_ann_id = 0;
    r->nhist = 0;
    r->nresults = 0;
    r->query[0] = 0;
    r->search_hl_chapter = -1;
    r->last_loc_emit_ms = 0;
    b->opened_at = now_sec();
    store_mark_library_dirty(a);
    store_emit(a, "book_open", "wwd", b->title ? b->title : L"", b->author ? b->author : L"", b->progress);
    return true;
}

void reader_save_position(App *a) {
    Reader *r = &a->reader;
    if (!r->book) return;
    reader_touch_location(a, false);
}

void reader_close(App *a) {
    Reader *r = &a->reader;
    if (!r->book) return;
    Book *b = r->book;
    reader_touch_location(a, false);
    store_save_book_state(a, b);
    b->state_dirty = false;
    if (a->book_dirty && a->reader.book == b) a->book_dirty = false;
    store_save_library(a);
    a->library_dirty = false;
    store_emit(a, "book_close", "s", b->id);
    pcache_clear(r);
    layout_free(&r->cl);
    r->layout_ready = false;
    r->book = NULL;
    r->sel_active = r->sel_dragging = false;
    r->selected_ann_id = 0;
    r->nhist = 0;
    r->nresults = 0;
    r->query[0] = 0;
    r->search_hl_chapter = -1;
    if (b->loaded) book_free_content(b);
}

/* ================= navigation ================= */
static void history_push(Reader *r, int chapter, uint32_t off) {
    if (r->nhist > 0 && r->hist[r->nhist - 1].chapter == chapter && r->hist[r->nhist - 1].off == off) return;
    if (r->nhist >= ARRAY_LEN(r->hist)) {
        memmove(&r->hist[0], &r->hist[1], (ARRAY_LEN(r->hist) - 1) * sizeof(Loc));
        r->nhist = ARRAY_LEN(r->hist) - 1;
    }
    r->hist[r->nhist].chapter = chapter;
    r->hist[r->nhist].off = off;
    r->nhist++;
}

static void reader_goto_internal(App *a, int chapter, uint32_t off, bool exact, bool record_hist) {
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b || !b->loaded) return;
    if (chapter < 0) chapter = 0;
    if (chapter >= b->nchapters) chapter = b->nchapters - 1;
    if (record_hist && !r->suppress_hist) history_push(r, r->chapter, r->off);
    bool chapter_changed = chapter != r->chapter;
    r->chapter = chapter;
    uint32_t tl = b->chapters[chapter].text_len;
    if (off > tl) off = tl;
    r->off = off;
    r->sel_active = r->sel_dragging = false;
    r->selected_ann_id = 0;
    r->search_hl_chapter = -1;
    r->page_anim_ms = now_ms();
    if (chapter_changed) pcache_clear(r);
    if (r->view_w >= 40.0f) {
        reader_layout_build(a);
        /* keep exact off; locate page/scroll from it */
        reader_touch_location(a, true);
    } else {
        r->layout_ready = false;
    }
    (void)exact;
    app_mark_dirty(a);
}

void reader_go_to(App *a, int chapter, uint32_t off, bool exact, bool record_hist) {
    reader_goto_internal(a, chapter, off, exact, record_hist);
}

void reader_history_back(App *a) {
    Reader *r = &a->reader;
    if (!r->book) return;
    if (r->nhist <= 0) { ui_toast(a, L"没有可返回的阅读位置"); return; }
    Loc l = r->hist[--r->nhist];
    r->suppress_hist = true;
    reader_goto_internal(a, l.chapter, l.off, true, false);
    r->suppress_hist = false;
}

void reader_scroll_by(App *a, float dy) {
    Reader *r = &a->reader;
    if (!r->book || !r->layout_ready) return;
    if (!r->scroll) return;
    float maxs = reader_scroll_max(a);
    float ny = r->scroll_y + dy;
    if (ny < 0) ny = 0;
    if (ny > maxs) ny = maxs;
    if (ny == r->scroll_y) return;
    r->scroll_y = ny;
    reader_update_off_from_page(a);
    reader_touch_location(a, true);
    app_mark_dirty(a);
}

void reader_next(App *a) {
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b || !r->layout_ready) return;
    if (r->scroll) {
        float step = reader_scroll_step(r);
        if (r->scroll_y + step <= reader_scroll_max(a) + 1.0f) {
            float target = r->scroll_y + step;
            float maxs = reader_scroll_max(a);
            if (target > maxs) target = maxs;
            if (target != r->scroll_y) {
                r->scroll_y = target;
                reader_update_off_from_page(a);
                reader_touch_location(a, true);
                app_mark_dirty(a);
            }
            return;
        }
        if (r->chapter + 1 < b->nchapters) {
            r->off = 0;
            reader_goto_internal(a, r->chapter + 1, 0, true, false);
            return;
        }
        ui_toast(a, L"已到全书末尾");
        return;
    }
    int np = chapter_page_count(r);
    if (r->page + 1 < np) {
        r->page++;
        r->page_anim_ms = now_ms();
        reader_update_off_from_page(a);
        reader_touch_location(a, true);
        app_mark_dirty(a);
        return;
    }
    if (r->chapter + 1 < b->nchapters) {
        reader_goto_internal(a, r->chapter + 1, 0, true, false);
        return;
    }
    ui_toast(a, L"已到全书末尾");
}

void reader_prev(App *a) {
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b || !r->layout_ready) return;
    if (r->scroll) {
        if (r->scroll_y > 1.0f) {
            float step = reader_scroll_step(r);
            float target = r->scroll_y - step;
            if (target < 0) target = 0;
            r->scroll_y = target;
            reader_update_off_from_page(a);
            reader_touch_location(a, true);
            app_mark_dirty(a);
            return;
        }
        if (r->chapter > 0) {
            reader_goto_internal(a, r->chapter - 1, b->chapters[r->chapter - 1].text_len, true, false);
            r->scroll_y = reader_scroll_max(a);
            reader_update_off_from_page(a);
            reader_touch_location(a, true);
            app_mark_dirty(a);
            return;
        }
        ui_toast(a, L"已是全书开头");
        return;
    }
    if (r->page > 0) {
        r->page--;
        r->page_anim_ms = now_ms();
        reader_update_off_from_page(a);
        reader_touch_location(a, true);
        app_mark_dirty(a);
        return;
    }
    if (r->chapter > 0) {
        reader_goto_internal(a, r->chapter - 1, b->chapters[r->chapter - 1].text_len, true, false);
        int np = chapter_page_count(r);
        if (r->page != np - 1) {
            r->page = np - 1;
            reader_update_off_from_page(a);
            reader_touch_location(a, true);
            app_mark_dirty(a);
        }
        return;
    }
    ui_toast(a, L"已是全书开头");
}

void reader_seek_fraction(App *a, float frac) {
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b || !b->loaded || b->nchapters <= 0) return;
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    if (r->scroll && r->layout_ready) {
        r->scroll_y = frac * reader_scroll_max(a);
        reader_update_off_from_page(a);
        reader_touch_location(a, true);
        app_mark_dirty(a);
        return;
    }
    double total = b->total_weight > 0 ? b->total_weight : 1.0;
    double target = frac * total;
    int ch = b->nchapters - 1;
    double acc = 0, wch = 1.0;
    for (int i = 0; i < b->nchapters; i++) {
        double w = b->chapters[i].weight > 0 ? b->chapters[i].weight : 1.0;
        if (acc + w >= target) { ch = i; wch = w; break; }
        acc += w;
        wch = w;
    }
    if (ch < 0) ch = 0;
    double within = wch > 0 ? (target - acc) / wch : 0;
    if (within < 0) within = 0;
    if (within > 1) within = 1;
    Chapter *c = &b->chapters[ch];
    uint32_t off = (uint32_t)(within * (double)c->text_len);
    if (b->is_comic) off = 0;
    if (r->scroll) {
        /* keep scroll mode but target chapter layout at approximate scroll */
        r->off = off;
        r->chapter = ch;
        r->layout_ready = false;
        if (r->view_w >= 40.0f) {
            reader_layout_build(a);
            r->scroll_y = within * reader_scroll_max(a);
            reader_update_off_from_page(a);
        }
    } else {
        reader_goto_internal(a, ch, off, true, true);
        if (b->is_comic && r->layout_ready) {
            int np = (int)(within * chapter_page_count(r));
            if (np < 0) np = 0;
            if (np >= chapter_page_count(r)) np = chapter_page_count(r) - 1;
            r->page = np;
            reader_update_off_from_page(a);
        }
    }
    reader_touch_location(a, true);
    app_mark_dirty(a);
}

void reader_font_delta(App *a, float d) {
    float nf = a->cfg.font_size + d;
    if (nf < 12.0f) nf = 12.0f;
    if (nf > 36.0f) nf = 36.0f;
    if (nf == a->cfg.font_size) return;
    a->cfg.font_size = nf;
    store_mark_config_dirty(a);
    reader_relayout(a);
    if (a->reader.book) ui_toast(a, L"字号 %.0f", nf);
}

void reader_font_reset(App *a) {
    if (a->cfg.font_size == 19.0f) return;
    a->cfg.font_size = 19.0f;
    store_mark_config_dirty(a);
    reader_relayout(a);
    if (a->reader.book) ui_toast(a, L"已恢复默认字号 19");
}

void reader_toggle_bookmark(App *a) {
    Reader *r = &a->reader;
    Book *b = r->book;
    Chapter *ch = cur_ch(r);
    if (!b || !ch) return;
    Bookmark *bm = book_find_bookmark_at(b, r->chapter, r->off, 40);
    if (bm) {
        book_remove_bookmark(b, bm->id);
        store_mark_book_dirty(a);
        ui_toast(a, L"已移除书签");
    } else {
        Bookmark nb;
        memset(&nb, 0, sizeof(nb));
        nb.id = 0;
        nb.chapter = r->chapter;
        nb.off = r->off;
        nb.created = now_sec();
        wchar_t snip[128];
        uint32_t snip_off = r->off;
        if (snip_off == 0) {
            /* prefer the opening body paragraph over the chapter heading text */
            for (int j = 0; j < ch->nparas; j++) {
                const Para *p = &ch->paras[j];
                if (p->len > 0 && p->kind != PARA_H1 && p->kind != PARA_H2 && p->kind != PARA_H3) {
                    snip_off = p->off;
                    break;
                }
            }
        }
        chapter_text_snippet(ch, snip_off, 34, snip, ARRAY_LEN(snip));
        nb.quote = xwcsdup(snip);
        book_add_bookmark(b, nb);
        store_mark_book_dirty(a);
        ui_toast(a, L"已添加书签");
    }
    app_mark_dirty(a);
}

bool reader_toc_jump(App *a, int toc_idx) {
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b || toc_idx < 0 || toc_idx >= b->ntoc) return false;
    TocEntry *e = &b->toc[toc_idx];
    if (e->chapter < 0 || e->chapter >= b->nchapters) return false;
    reader_goto_internal(a, e->chapter, e->off, true, true);
    return true;
}

/* ================= search ================= */
static wchar_t lower_w(wchar_t c) { return (c >= L'A' && c <= L'Z') ? c + 32 : c; }

static bool find_ci(const wchar_t *hay, uint32_t hay_len, const wchar_t *needle, uint32_t nlen, uint32_t start,
                    uint32_t *pos_out) {
    if (nlen == 0 || hay_len < nlen) return false;
    wchar_t first = lower_w(needle[0]);
    uint32_t last = hay_len - nlen;
    for (uint32_t i = start; i <= last; i++) {
        if (lower_w(hay[i]) != first) continue;
        uint32_t k = 1;
        while (k < nlen && lower_w(hay[i + k]) == lower_w(needle[k])) k++;
        if (k == nlen) { *pos_out = i; return true; }
    }
    return false;
}

void reader_search_update(App *a, const wchar_t *query) {
    Reader *r = &a->reader;
    Book *b = r->book;
    r->nresults = 0;
    r->search_hl_chapter = -1;
    if (!b || !b->loaded || !query) { wide_copy(r->query, ARRAY_LEN(r->query), L""); return; }
    wide_copy(r->query, ARRAY_LEN(r->query), query);
    uint32_t ql = (uint32_t)wcslen(r->query);
    if (ql == 0) return;
    for (int ci = 0; ci < b->nchapters && r->nresults < READER_MAX_RESULTS; ci++) {
        Chapter *c = &b->chapters[ci];
        if (b->is_comic) break;
        uint32_t start = 0;
        while (r->nresults < READER_MAX_RESULTS) {
            uint32_t pos = 0;
            if (!find_ci(c->text, c->text_len, r->query, ql, start, &pos)) break;
            SearchResult *sr = &r->results[r->nresults++];
            sr->chapter = ci;
            sr->off = pos;
            sr->len = ql;
            uint32_t sn = pos > 22 ? pos - 22 : 0;
            chapter_text_snippet(c, sn, 74, sr->snippet, ARRAY_LEN(sr->snippet));
            start = pos + ql;
            if (start >= c->text_len) break;
        }
    }
    if (r->nresults > 0) {
        SearchResult *sr = &r->results[0];
        int ch = sr->chapter;
        uint32_t off = sr->off, len = sr->len;
        reader_goto_internal(a, ch, off, true, false);
        /* reader_goto_internal clears any previous highlight; re-apply the current hit */
        r->search_hl_chapter = ch;
        r->search_hl_start = off;
        r->search_hl_end = off + len;
        app_mark_dirty(a);
    } else {
        app_mark_dirty(a);
    }
}

void reader_search_schedule(App *a, const wchar_t *query) {
    Reader *r = &a->reader;
    wide_copy(r->pending_query, ARRAY_LEN(r->pending_query), query ? query : L"");
    if (!r->pending_query[0]) {
        r->search_pending = false;
        reader_search_update(a, L"");
        return;
    }
    r->search_pending = true;
    r->search_due_ms = now_ms() + 140;
}

void reader_search_flush(App *a) {
    Reader *r = &a->reader;
    if (!r->search_pending) return;
    r->search_pending = false;
    reader_search_update(a, r->pending_query);
}

void reader_search_tick(App *a) {
    Reader *r = &a->reader;
    if (r->search_pending && now_ms() >= r->search_due_ms) reader_search_flush(a);
}

/* ================= progress / page info ================= */
double reader_progress(App *a) {
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b || b->nchapters <= 0) return 0;
    int ch = r->chapter < 0 ? 0 : (r->chapter >= b->nchapters ? b->nchapters - 1 : r->chapter);
    Chapter *cc = &b->chapters[ch];
    double total = b->total_weight > 0 ? b->total_weight : 1.0;
    double before = cc->weight_start;
    double cur = cc->weight > 0 ? cc->weight : 1.0;
    if (before < 0) before = 0;
    if (before > total) before = total;
    double within = 0;
    if (r->layout_ready) {
        if (r->scroll) {
            float maxs = reader_scroll_max(a);
            within = maxs > 1.0f ? (double)(r->scroll_y / maxs) : 0.0;
            if (r->chapter == b->nchapters - 1 && r->scroll_y >= maxs - 1.0f) within = 1.0;
        } else {
            int np = chapter_page_count(r);
            within = (double)(r->page + 1) / (double)(np > 0 ? np : 1);
            if (within < 0) within = 0;
            if (within > 1) within = 1;
        }
    } else if (cur > 0) {
        Chapter *c = &b->chapters[ch];
        if (c->text_len > 0) within = (double)r->off / (double)c->text_len;
    }
    double total_prog = total > 0 ? (before + within * cur) / total : 0;
    if (total_prog < 0) total_prog = 0;
    if (total_prog > 1) total_prog = 1;
    return total_prog;
}

void reader_page_info(App *a, int *global_page, int *total_pages, double *book_progress, int *chapter_page,
                      int *chapter_pages) {
    Reader *r = &a->reader;
    Book *b = r->book;
    int cp = 1, cpages = 1;
    double prog = 0;
    int gp = 1, tp = 1;
    if (b && b->nchapters > 0) {
        cpages = chapter_page_count(r);
        cp = r->scroll ? 0 : r->page + 1;

        prog = reader_progress(a);
        if (b->is_comic) {
            tp = b->nchapters;
            gp = r->chapter + 1;
        } else {
            int ch = r->chapter < 0 ? 0 : (r->chapter >= b->nchapters ? b->nchapters - 1 : r->chapter);
            Chapter *cc = &b->chapters[ch];
            double w = cc->weight > 0 ? cc->weight : 1.0;
            double before_w = cc->weight_start > 0 ? cc->weight_start : 0.0;
            double total_w = b->total_weight > 0 ? b->total_weight : before_w + w;
            if (total_w < before_w + w) total_w = before_w + w;
            double cpp = w / (double)(cpages > 0 ? cpages : 1);
            if (cpp < 30.0) cpp = 30.0;
            tp = (int)ceil(total_w / cpp);
            if (tp < cpages) tp = cpages;
            if (tp < 1) tp = 1;
            gp = (int)floor(before_w / cpp) + (r->scroll ? 1 : r->page + 1);
            if (gp < 1) gp = 1;
            if (gp > tp) gp = tp;
        }
    }
    if (global_page) *global_page = gp;
    if (total_pages) *total_pages = tp;
    if (book_progress) *book_progress = prog;
    if (chapter_page) *chapter_page = cp;
    if (chapter_pages) *chapter_pages = cpages;
}

/* ================= hit testing ================= */
static bool slice_hit_point(App *a, int col, LayoutSlice *s, float mx, float my, float ytop,
                            int *out_para, uint32_t *out_off, bool *on_text) {
    Reader *r = &a->reader;
    Chapter *ch = cur_ch(r);
    if (!ch) return false;
    const Para *p = &ch->paras[s->para];
    *out_para = s->para;
    *out_off = p->off;
    *on_text = false;
    if (p->kind == PARA_IMAGE || p->kind == PARA_HR || p->len == 0) return true;
    PCache *c = pcache_get(a, s->para);
    if (!c || !c->layout) return true;
    float col_x = r->scroll ? r->col_x0 : r->col_x0 + (col % r->cpv) * (r->col_w + r->col_gap);
    float ox = col_x + c->indent_left;
    float oy = ytop + s->y - (c->tops && s->first_line < c->nlines ? c->tops[s->first_line] : 0);
    float lx = mx - ox, ly = my - oy;
    BOOL trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS hm;
    memset(&hm, 0, sizeof(hm));
    HRESULT hr = c->layout->lpVtbl->HitTestPoint(c->layout, lx, ly, &trailing, &inside, &hm);
    if (FAILED(hr)) return true;
    uint32_t pfx = (uint32_t)layout_para_prefix(ch, p, &a->cfg);
    uint32_t pos = hm.textPosition;
    if (pos < pfx) pos = 0;
    else pos -= pfx;
    if (pos > p->len) pos = p->len;
    *out_off = p->off + pos;
    *on_text = true;
    return true;
}

bool reader_hit(App *a, float mx, float my, int *para, uint32_t *off, bool *on_text) {
    Reader *r = &a->reader;
    if (para) *para = -1;
    if (off) *off = 0;
    if (on_text) *on_text = false;
    if (!r->book || !r->layout_ready) return false;
    if (r->scroll) {
        if (mx < r->col_x0 - 12 || mx > r->col_x0 + r->col_w + 12) return false;
        if (my < r->view_y || my > r->view_y + r->view_h) return false;
        float ym = my - r->col_y0 + r->scroll_y;
        LayoutColumn *lc = &r->cl.cols[0];
        for (int k = 0; k < lc->n_slices; k++) {
            LayoutSlice *s = &r->cl.slices[lc->first_slice + k];
            if (ym >= s->y - 3.0f && ym <= s->y + s->h + 3.0f) {
                return slice_hit_point(a, 0, s, mx, my, r->col_y0 - r->scroll_y, para, off, on_text);
            }
        }
        /* below last slice */
        return false;
    }
    float relx = mx - r->col_x0;
    if (relx < 0) return false;
    int col_local = (int)(relx / (r->col_w + r->col_gap));
    if (col_local < 0 || col_local >= r->cpv) return false;
    float cx = relx - col_local * (r->col_w + r->col_gap);
    if (cx > r->col_w + 8.0f) return false;
    int col = r->page * r->cpv + col_local;
    if (col < 0 || col >= r->cl.ncols) return false;
    float yl = my - r->col_y0;
    if (yl < -4.0f || yl > r->col_h + 4.0f) return false;
    LayoutColumn *lc = &r->cl.cols[col];
    for (int k = 0; k < lc->n_slices; k++) {
        LayoutSlice *s = &r->cl.slices[lc->first_slice + k];
        if (yl >= s->y - 2.5f && yl <= s->y + s->h + 2.5f) {
            return slice_hit_point(a, col, s, mx, my, r->col_y0, para, off, on_text);
        }
    }
    return false;
}

/* ================= selection / annotations ================= */
void reader_sel_clear(App *a) {
    Reader *r = &a->reader;
    if (!r->sel_active && !r->sel_dragging && r->selected_ann_id == 0) return;
    r->sel_active = false;
    r->sel_dragging = false;
    r->selected_ann_id = 0;
    r->sel_start = r->sel_end = 0;
    app_mark_dirty(a);
}

void reader_sel_begin_at(App *a) {
    Reader *r = &a->reader;
    Chapter *ch = cur_ch(r);
    if (!ch) return;
    int para = r->mouse_para;
    uint32_t off = r->mouse_off;
    if (!r->mouse_on_text || para < 0) return;
    Annotation *an = reader_annotation_at(a, r->chapter, off);
    if (an) {
        r->sel_active = true;
        r->sel_dragging = false;
        r->sel_chapter = r->chapter;
        r->sel_start = an->start;
        r->sel_end = an->end;
        r->selected_ann_id = an->id;
        app_mark_dirty(a);
        return;
    }
    r->selected_ann_id = 0;
    r->sel_chapter = r->chapter;
    r->sel_anchor = off;
    r->sel_start = off;
    r->sel_end = off;
    r->sel_active = true;
    r->sel_dragging = true;
    app_mark_dirty(a);
}

void reader_sel_update_at(App *a, float mx, float my) {
    Reader *r = &a->reader;
    if (!r->sel_dragging) return;
    Chapter *ch = cur_ch(r);
    if (!ch) return;
    int para;
    uint32_t off;
    bool on_text;
    if (reader_hit(a, mx, my, &para, &off, &on_text) && on_text) {
        if (off < r->sel_anchor) { r->sel_start = off; r->sel_end = r->sel_anchor; }
        else { r->sel_start = r->sel_anchor; r->sel_end = off; }
        if (r->sel_end > ch->text_len) r->sel_end = ch->text_len;
        r->sel_active = true;
        app_mark_dirty(a);
    }
}

void reader_sel_end(App *a) {
    Reader *r = &a->reader;
    if (!r->sel_dragging) return;
    r->sel_dragging = false;
    if (r->sel_start >= r->sel_end) {
        r->sel_active = false;
        r->selected_ann_id = 0;
    }
    app_mark_dirty(a);
}

bool reader_selection_text(App *a, wchar_t **out) {
    Reader *r = &a->reader;
    if (out) *out = NULL;
    Chapter *ch = cur_ch(r);
    if (!ch || !r->sel_active || r->sel_end <= r->sel_start) return false;
    if (r->sel_chapter != r->chapter) return false;
    wchar_t *t = chapter_text_range(ch, r->sel_start, r->sel_end);
    if (!t) return false;
    if (out) *out = t; else free(t);
    return true;
}

Annotation *reader_annotation_at(App *a, int chapter, uint32_t off) {
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b) return NULL;
    for (int i = 0; i < b->nanns; i++) {
        Annotation *an = &b->anns[i];
        if (an->chapter == chapter && off >= an->start && off < an->end) return an;
    }
    return NULL;
}

bool reader_annotation_add(App *a, int color) {
    Reader *r = &a->reader;
    Book *b = r->book;
    Chapter *ch = cur_ch(r);
    if (!b || !ch) return false;
    if (color < 0 || color >= MAX_HIGHLIGHTS) color = 0;
    if (r->sel_active && r->sel_chapter == r->chapter && r->sel_end > r->sel_start) {
        if (r->selected_ann_id > 0) {
            Annotation *an = book_find_annotation(b, r->selected_ann_id);
            if (an) {
                an->color = color;
                b->state_dirty = true;
                store_mark_book_dirty(a);
                r->sel_active = false;
                r->selected_ann_id = 0;
                ui_toast(a, L"已更改高亮颜色");
                app_mark_dirty(a);
                return true;
            }
        }
        Annotation an;
        memset(&an, 0, sizeof(an));
        an.chapter = r->chapter;
        an.start = r->sel_start;
        an.end = r->sel_end;
        an.color = color;
        an.created = now_sec();
        wchar_t quote[160];
        chapter_text_snippet(ch, an.start, 90, quote, ARRAY_LEN(quote));
        an.quote = xwcsdup(quote);
        book_add_annotation(b, an);
        store_mark_book_dirty(a);
        r->sel_active = false;
        r->sel_dragging = false;
        r->selected_ann_id = 0;
        ui_toast(a, L"已添加高亮");
        app_mark_dirty(a);
        return true;
    }
    return false;
}

bool reader_annotation_remove_selected(App *a) {
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b || r->selected_ann_id <= 0) return false;
    int id = r->selected_ann_id;
    book_remove_annotation(b, id);
    store_mark_book_dirty(a);
    r->sel_active = false;
    r->sel_dragging = false;
    r->selected_ann_id = 0;
    ui_toast(a, L"已删除标注");
    app_mark_dirty(a);
    return true;
}

void reader_annotation_set_note(App *a, int id, const char *note_utf8) {
    Book *b = a->reader.book;
    if (!b) return;
    Annotation *an = book_find_annotation(b, id);
    if (!an) return;
    free(an->note);
    an->note = (note_utf8 && note_utf8[0]) ? xstrdup(note_utf8) : NULL;
    b->state_dirty = true;
    store_mark_book_dirty(a);
    if (an->note) ui_toast(a, L"笔记已保存");
    else ui_toast(a, L"已清除笔记");
    app_mark_dirty(a);
}

bool reader_link_at(App *a, int chapter, uint32_t off, char **href_out) {
    if (href_out) *href_out = NULL;
    Book *b = a->reader.book;
    if (!b || chapter < 0 || chapter >= b->nchapters) return false;
    Chapter *ch = &b->chapters[chapter];
    for (int i = 0; i < ch->nlinks; i++) {
        LinkRef *l = &ch->links[i];
        if (off >= l->off && off < l->off + l->len) {
            if (href_out) *href_out = xstrdup(l->href);
            return true;
        }
    }
    return false;
}

void reader_activate_href(App *a, const char *href) {
    if (!href || !href[0]) return;
    if (strncmp(href, "http://", 7) == 0 || strncmp(href, "https://", 8) == 0 ||
        strncmp(href, "mailto:", 7) == 0) {
        wchar_t *w = utf8_to_wide(href);
        if (w) {
            ShellExecuteW(NULL, L"open", w, NULL, NULL, SW_SHOWNORMAL);
            free(w);
        }
        return;
    }
    Book *b = a->reader.book;
    if (!b) return;
    int ch = -1;
    uint32_t off = 0;
    if (book_resolve_href(b, a->reader.chapter, href, &ch, &off)) {
        reader_goto_internal(a, ch, off, true, true);
    } else {
        ui_toast(a, L"无法打开该链接");
    }
}

/* ================= rendering ================= */
typedef struct Underlay {
    uint32_t start, end;   /* chapter offsets */
    Color color;
    bool note_dot;
} Underlay;

static void draw_range_rects(App *a, IDWriteTextLayout *layout, float ox, float oy, uint32_t rel_start,
                             uint32_t rel_len, Color col, bool rounded) {
    if (rel_len == 0) return;
    UINT32 actual = 0;
    /* NOTE: DirectWrite returns E_NOT_SUFFICIENT_BUFFER (not S_OK) when probing the count. */
    HRESULT hr = layout->lpVtbl->HitTestTextRange(layout, rel_start, rel_len, 0, 0, NULL, 0, &actual);
    if (actual == 0) return;
    if (actual > 500) actual = 500;
    DWRITE_HIT_TEST_METRICS *hm = xcalloc(actual, sizeof(DWRITE_HIT_TEST_METRICS));
    UINT32 got = 0;
    hr = layout->lpVtbl->HitTestTextRange(layout, rel_start, rel_len, 0, 0, hm, actual, &got);
    if (got > 0) {
        for (UINT32 i = 0; i < got; i++) {
            if (hm[i].width <= 0.1f) continue;
            RectF r = rect_make(ox + hm[i].left - 1.0f, oy + hm[i].top, hm[i].width + 2.0f, hm[i].height);
            if (rounded) gfx_fill_rrect(&a->gfx, r, 3.5f, col);
            else gfx_fill_rect(&a->gfx, r, col);
        }
    }
    free(hm);
}

/* Evict least-recently-used decoded bitmaps until `need` more bytes fit in the budget.
   Bitmaps already drawn in the current frame (last_used == frame) are protected, so a
   page showing several images never thrashes; the cache may softly exceed the budget by
   the images visible on that page and shrinks as soon as the reader turns the page. */
static void reader_bitmap_evict(Book *b, BookImage *keep, size_t need, uint32_t frame) {
    if (!b || need > (size_t)32u * 1024u * 1024u) return;
    while (b->bitmap_bytes + need > BOOK_BITMAP_BUDGET) {
        BookImage *victim = NULL;
        for (int i = 0; i < b->nimages; i++) {
            BookImage *o = &b->images[i];
            if (o == keep || !o->bitmap) continue;
            if (frame && o->last_used == (int64_t)frame) continue;
            if (!victim || o->last_used < victim->last_used) victim = o;
        }
        if (!victim) break;
        gfx_release_d2d(victim->bitmap);
        victim->bitmap = NULL;
        if (b->bitmap_bytes >= victim->bitmap_bytes) b->bitmap_bytes -= victim->bitmap_bytes;
        else b->bitmap_bytes = 0;
        victim->bitmap_bytes = 0;
    }
}

static size_t reader_image_est_bytes(const BookImage *im) {
    int w = im->w, h = im->h;
    int m = w > h ? w : h;
    int md = im->max_dim > 0 ? im->max_dim : 1600;
    if (m > md && m > 0) {
        w = (int)((long long)w * md / m);
        h = (int)((long long)h * md / m);
    }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    return (size_t)w * (size_t)h * 4u;
}

/* Lazily decode a BookImage (inline bytes or a ZIP entry loaded on demand) and upload it to a
   D2D bitmap. Decoded pixels and raw entry bytes are freed immediately; bitmaps are LRU-capped. */
static ID2D1Bitmap *reader_image_bitmap(App *a, Book *b, BookImage *im) {
    if (!im) return NULL;
    uint32_t frame = a->reader.img_frame;
    if (im->bitmap) {
        im->last_used = (int64_t)frame;
        return im->bitmap;
    }
    size_t raw_len = 0;
    bool must_free = false;
    uint8_t *raw = book_image_load_bytes(b, im, &raw_len, &must_free);
    if (!raw || raw_len == 0) return NULL;
    reader_bitmap_evict(b, im, reader_image_est_bytes(im), frame);
    ImageBitmap img;
    bool ok = gfx_load_image_mem(&a->gfx, raw, raw_len, im->max_dim, &img);
    if (must_free) free(raw);
    if (!ok) return NULL;
    ID2D1Bitmap *bm = gfx_bitmap_from_pixels(&a->gfx, img.w, img.h, img.pixels);
    free(img.pixels);
    if (!bm) return NULL;
    size_t need = (size_t)img.w * (size_t)img.h * 4u;
    reader_bitmap_evict(b, im, need, frame);
    im->bitmap = bm;
    im->bitmap_bytes = need;
    b->bitmap_bytes += need;
    im->last_used = (int64_t)frame;
    im->w = img.w;
    im->h = img.h;
    return im->bitmap;
}

static void draw_slice(App *a, int col, float col_x, float ytop, LayoutSlice *s) {
    (void)col;
    Reader *r = &a->reader;
    Book *b = r->book;
    Chapter *ch = cur_ch(r);
    if (!ch) return;
    const Para *p = &ch->paras[s->para];
    float sy = ytop + s->y;
    if (p->kind == PARA_HR) {
        Color c = a->pal.border;
        gfx_line(&a->gfx, col_x + r->col_w * 0.22f, sy + 7.0f, col_x + r->col_w * 0.78f, sy + 7.0f, c, 1.2f);
        return;
    }
    if (p->kind == PARA_IMAGE) {
        BookImage *im = (p->image_idx >= 0 && p->image_idx < b->nimages) ? &b->images[p->image_idx] : NULL;
        RectF box = rect_make(col_x, sy, r->col_w, s->h);
        if (im) {
            ID2D1Bitmap *bm = reader_image_bitmap(a, b, im);
            if (bm) {
                RectF dst;
                layout_image_rect(im->w, im->h, box, &dst);
                gfx_draw_bitmap(&a->gfx, bm, dst, NULL, 1.0f);
                return;
            }
        }
        /* placeholder */
        RectF ph = rect_make(box.x + box.w * 0.2f, box.y + box.h * 0.2f, box.w * 0.6f, box.h * 0.6f);
        gfx_fill_rrect(&a->gfx, ph, 10.0f, a->pal.panel_alt);
        return;
    }
    PCache *c = pcache_get(a, s->para);
    if (!c || !c->layout || !c->tops || !c->heights) return;
    if (s->first_line >= c->nlines) return;
    int end_line = s->first_line + s->line_count;
    if (end_line > c->nlines) end_line = c->nlines;
    float ox = col_x + c->indent_left;
    float oy = sy - c->tops[s->first_line];

    RectF clip_r = rect_make(col_x - 4.0f, sy - 0.5f, r->col_w + 8.0f, s->h + 1.0f);
    if (r->scroll) {
        /* vertical clip to viewport handled by outer clip */
    }
    gfx_push_clip(&a->gfx, clip_r);

    /* code background */
    if (p->kind == PARA_CODE) {
        RectF bg = rect_make(col_x + 6.0f, sy - 6.0f, r->col_w - 12.0f, s->h + 12.0f);
        gfx_fill_rrect(&a->gfx, bg, 8.0f, a->pal.panel_alt);
    }
    /* quote bar */
    if (p->kind == PARA_QUOTE) {
        RectF bar = rect_make(col_x + c->indent_left * 0.28f, sy, 3.0f, s->h);
        gfx_fill_rrect(&a->gfx, bar, 1.5f, color_alpha(a->pal.primary, 0.7f));
    }

    /* underlays: annotations, search hit, selection (layout indices include the synthetic indent) */
    uint32_t ps = p->off, pe = p->off + p->len;
    uint32_t pfx = (uint32_t)layout_para_prefix(ch, p, &a->cfg);
    for (int i = 0; i < b->nanns; i++) {
        Annotation *an = &b->anns[i];
        if (an->chapter != r->chapter) continue;
        if (an->end <= ps || an->start >= pe) continue;
        uint32_t as = an->start > ps ? an->start : ps;
        uint32_t ae = an->end < pe ? an->end : pe;
        if (ae <= as) continue;
        Color hc = highlight_color(an->color, a->pal.dark, false);
        draw_range_rects(a, c->layout, ox, oy, as - ps + pfx, ae - as, hc, true);
        if (an->note && an->note[0]) {
            UINT32 actual = 0;
            UINT32 note_pos = ae - ps - 1 + pfx;
            c->layout->lpVtbl->HitTestTextRange(c->layout, note_pos, 1, 0, 0, NULL, 0, &actual);
            if (actual > 0) {
                DWRITE_HIT_TEST_METRICS hm;
                UINT32 got = 0;
                if (SUCCEEDED(c->layout->lpVtbl->HitTestTextRange(c->layout, note_pos, 1, 0, 0, &hm, 1, &got)) && got > 0) {
                    float dx = ox + hm.left + hm.width + 5.0f;
                    float dy = oy + hm.top + hm.height - 5.0f;
                    gfx_fill_circle(&a->gfx, dx, dy, 3.0f, a->pal.primary);
                }
            }
        }
    }
    if (r->search_hl_chapter == r->chapter && r->search_hl_end > ps && r->search_hl_start < pe) {
        uint32_t hs = r->search_hl_start > ps ? r->search_hl_start : ps;
        uint32_t he = r->search_hl_end < pe ? r->search_hl_end : pe;
        if (he > hs) draw_range_rects(a, c->layout, ox, oy, hs - ps + pfx, he - hs,
                                      color_hex(0xFFD866, a->pal.dark ? 0.42f : 0.55f), true);
    }
    if (r->sel_active && r->sel_chapter == r->chapter && r->sel_end > ps && r->sel_start < pe) {
        uint32_t ss = r->sel_start > ps ? r->sel_start : ps;
        uint32_t se = r->sel_end < pe ? r->sel_end : pe;
        if (se > ss) draw_range_rects(a, c->layout, ox, oy, ss - ps + pfx, se - ss,
                                      color_alpha(a->pal.selection, 0.82f), true);
    }

    /* list marker */
    if (p->kind == PARA_LI && s->first_line == 0 && p->marker[0]) {
        float mw = c->size * 2.2f;
        float mh = c->heights[0] > 0 ? c->heights[0] : c->size * c->line_factor;
        RectF mr = rect_make(col_x + c->indent_left - mw - c->size * 0.25f, sy, mw, mh);
        gfx_draw_text(&a->gfx, p->marker, (int)wcslen(p->marker), mr, a->cfg.font, c->size,
                      GFX_WEIGHT_NORMAL, 0, a->pal.fg_muted, GFX_ALIGN_RIGHT, GFX_VALIGN_TOP, 0, 0);
    }

    ID2D1Brush *brush = (ID2D1Brush *)gfx_brush(&a->gfx, a->pal.fg);
    if (brush) {
        D2D1_POINT_2F origin = {ox, oy};
        a->gfx.rt->lpVtbl->DrawTextLayout(a->gfx.rt, origin, c->layout, brush, D2D1_DRAW_TEXT_OPTIONS_NONE);
    }
    gfx_pop_clip(&a->gfx);
}

void reader_draw(App *a) {
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b || !b->loaded || !r->layout_ready) return;
    Chapter *ch = cur_ch(r);
    if (!ch) return;
    r->img_frame++;
    RectF view_clip = rect_make(r->view_x + 2.0f, r->view_y + 2.0f, r->view_w - 4.0f, r->view_h - 4.0f);
    gfx_push_clip(&a->gfx, view_clip);
    if (r->scroll) {
        gfx_push_clip(&a->gfx, rect_make(r->view_x + 2.0f, r->col_y0 - 8.0f, r->view_w - 4.0f, r->col_h + 16.0f));
        float ybase = r->col_y0 - r->scroll_y;
        LayoutColumn *lc = &r->cl.cols[0];
        for (int k = 0; k < lc->n_slices; k++) {
            LayoutSlice *s = &r->cl.slices[lc->first_slice + k];
            float sy = ybase + s->y;
            if (sy + s->h < r->col_y0 - 16.0f) continue;
            if (sy > r->col_y0 + r->col_h + 16.0f) break;
            draw_slice(a, 0, r->col_x0, ybase, s);
        }
        gfx_pop_clip(&a->gfx);
    } else {
        int start = r->page * r->cpv;
        for (int k = 0; k < r->cpv; k++) {
            int col = start + k;
            if (col < 0 || col >= r->cl.ncols) break;
            float col_x = r->col_x0 + k * (r->col_w + r->col_gap);
            LayoutColumn *lc = &r->cl.cols[col];
            gfx_push_clip(&a->gfx, rect_make(col_x - 4.0f, r->col_y0 - 2.0f, r->col_w + 8.0f, r->col_h + 4.0f));
            for (int j = 0; j < lc->n_slices; j++) {
                LayoutSlice *s = &r->cl.slices[lc->first_slice + j];
                draw_slice(a, col, col_x, r->col_y0, s);
            }
            gfx_pop_clip(&a->gfx);
        }
    }
    gfx_pop_clip(&a->gfx);
    /* Trim bitmaps left over from earlier pages as soon as the budget is exceeded. */
    if (b->bitmap_bytes > BOOK_BITMAP_BUDGET) reader_bitmap_evict(b, NULL, 0, r->img_frame);
    /* Soft fade after page / chapter jumps: keeps page turns from feeling abrupt. */
    if (r->page_anim_ms > 0) {
        double dt = (double)(now_ms() - r->page_anim_ms) / 140.0;
        if (dt >= 0.0 && dt < 1.0) {
            float t = (float)dt;
            float e = 1.0f - (1.0f - t) * (1.0f - t);
            Color veil = a->pal.bg;
            veil.a = (1.0f - e) * 0.42f;
            gfx_fill_rect(&a->gfx, rect_make(r->view_x, r->view_y, r->view_w, r->view_h), veil);
        }
    }
}

bool reader_selection_rect(App *a, RectF *out) {
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!out) return false;
    *out = rect_make(0, 0, 0, 0);
    if (!b || !r->layout_ready || !r->sel_active || r->sel_chapter != r->chapter || r->sel_end <= r->sel_start)
        return false;
    Chapter *ch = cur_ch(r);
    if (!ch) return false;
    float minx = 1e9f, miny = 1e9f, maxx = -1e9f, maxy = -1e9f;
    bool any = false;
    float view_top = r->view_y + 2.0f;
    float view_bot = r->view_y + r->view_h - 48.0f;

    for (int si = 0; si < r->cl.nslices; si++) {
        LayoutSlice *s = &r->cl.slices[si];
        int col = -1;
        for (int cidx = 0; cidx < r->cl.ncols; cidx++) {
            int fs = r->cl.cols[cidx].first_slice, ns = r->cl.cols[cidx].n_slices;
            if (si >= fs && si < fs + ns) { col = cidx; break; }
        }
        if (col < 0) continue;
        float col_x, ytop;
        if (r->scroll) { col_x = r->col_x0; ytop = r->col_y0 - r->scroll_y; }
        else {
            if (col / r->cpv != r->page) continue;
            col_x = r->col_x0 + (col % r->cpv) * (r->col_w + r->col_gap);
            ytop = r->col_y0;
        }
        const Para *p = &ch->paras[s->para];
        uint32_t ps = p->off, pe = p->off + p->len;
        if (p->len == 0 || r->sel_end <= ps || r->sel_start >= pe) continue;
        PCache *c = pcache_get(a, s->para);
        if (!c || !c->layout || !c->tops) continue;
        uint32_t ss = r->sel_start > ps ? r->sel_start : ps;
        uint32_t se = r->sel_end < pe ? r->sel_end : pe;
        if (se <= ss) continue;
        UINT32 actual = 0;
        uint32_t pfx = (uint32_t)layout_para_prefix(ch, p, &a->cfg);
        c->layout->lpVtbl->HitTestTextRange(c->layout, ss - ps + pfx, se - ss, 0, 0, NULL, 0, &actual);
        if (actual == 0) continue;
        if (actual > 200) actual = 200;
        DWRITE_HIT_TEST_METRICS *hm = xcalloc(actual, sizeof(DWRITE_HIT_TEST_METRICS));
        UINT32 got = 0;
        if (SUCCEEDED(c->layout->lpVtbl->HitTestTextRange(c->layout, ss - ps + pfx, se - ss, 0, 0, hm, actual, &got)) && got > 0) {
            float ox = col_x + c->indent_left;
            float oy = ytop + s->y - c->tops[s->first_line];
            for (UINT32 k = 0; k < got; k++) {
                if (hm[k].width <= 0.1f) continue;
                float x1 = ox + hm[k].left, y1 = oy + hm[k].top;
                float x2 = x1 + hm[k].width, y2 = y1 + hm[k].height;
                if (y2 < view_top || y1 > view_bot) continue;
                if (y1 < view_top) y1 = view_top;
                if (y2 > view_bot) y2 = view_bot;
                if (x1 < minx) minx = x1;
                if (y1 < miny) miny = y1;
                if (x2 > maxx) maxx = x2;
                if (y2 > maxy) maxy = y2;
                any = true;
            }
        }
        free(hm);
    }
    if (!any) return false;
    *out = rect_make(minx, miny, maxx - minx, maxy - miny);
    return true;
}