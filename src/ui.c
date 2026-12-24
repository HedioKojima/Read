#include "app.h"
#include "ui.h"
static void scroll_drag_end(App *a);
#include "store.h"
#include "icons.h"
#include <shellapi.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

/* ================= basic helpers ================= */
static Chapter *ui_cur_ch(Reader *r) {
    if (!r || !r->book || !r->book->loaded) return NULL;
    if (r->chapter < 0 || r->chapter >= r->book->nchapters) return NULL;
    return &r->book->chapters[r->chapter];
}

static float SW(App *a) { return a->px_w / (a->scale > 0 ? a->scale : 1.0f); }
static float SH(App *a) { return a->px_h / (a->scale > 0 ? a->scale : 1.0f); }
static const wchar_t *UIF(App *a) { return a->cfg.ui_font[0] ? a->cfg.ui_font : L"Segoe UI"; }

static Color mixc(Color a, Color b, float t) { return color_opaque(color_mix(a, b, t)); }

static Color contrast_on(Color c) {
    float lum = 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
    return lum > 0.62f ? color_hex(0x111111, 1.0f) : color_hex(0xffffff, 1.0f);
}

static Color with_alpha(Color c, float k) {
    c.a *= k;
    return c;
}

static float ease_out_cubic(float t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    float u = 1.0f - t;
    return 1.0f - u * u * u;
}

static float anim_progress(int64_t now, int64_t start_ms, float dur_ms) {
    if (start_ms <= 0) return 1.0f;
    double dt = (double)(now - start_ms) / (double)dur_ms;
    if (dt <= 0.0) return 0.0f;
    if (dt >= 1.0) return 1.0f;
    return (float)dt;
}

static float ui_hover_alpha(App *a, int id, int param) {
    UiState *u = &a->ui;
    if (!ui_is_hover(a, id, param)) return 0.0f;
    return ease_out_cubic(anim_progress(now_ms(), u->hover_since_ms, 130.0f));
}

static Color hover_fill(App *a, RectF r, int id, int param) {
    (void)r;
    float t = ui_hover_alpha(a, id, param);
    if (t <= 0.001f) return color_hex(0, 0);
    return with_alpha(a->pal.hover, t);
}

/* Clip a row's hit rectangle to its scroll viewport. Rows that are partially scrolled off
   the top still register a hit rect; without this, that invisible remainder would sit on
   top of headers / search boxes and swallow their clicks. */
static RectF rect_clip_y(RectF r, float y0, float y1) {
    float a = r.y < y0 ? y0 : r.y;
    float b = r.y + r.h > y1 ? y1 : r.y + r.h;
    r.y = a;
    r.h = b - a;
    if (r.h < 0) r.h = 0;
    return r;
}

static void palette_lerp(Palette *out, const Palette *x, const Palette *y, float t) {
    *out = *y;
    out->bg = color_mix(x->bg, y->bg, t);
    out->fg = color_mix(x->fg, y->fg, t);
    out->primary = color_mix(x->primary, y->primary, t);
    out->panel = color_mix(x->panel, y->panel, t);
    out->panel_alt = color_mix(x->panel_alt, y->panel_alt, t);
    out->border = color_mix(x->border, y->border, t);
    out->fg_muted = color_mix(x->fg_muted, y->fg_muted, t);
    out->fg_faint = color_mix(x->fg_faint, y->fg_faint, t);
    out->hover = color_mix(x->hover, y->hover, t);
    out->accent_soft = color_mix(x->accent_soft, y->accent_soft, t);
    out->selection = color_mix(x->selection, y->selection, t);
    out->overlay = color_mix(x->overlay, y->overlay, t);
    out->shadow = color_mix(x->shadow, y->shadow, t);
}

typedef struct SegAnimSeg {
    int hit_id, group;
    int last, from;
    int64_t start_ms;
} SegAnimSeg;

static SegAnimSeg *ui_seg_anim(App *a, int hit_id, int group, int selected) {
    UiState *u = &a->ui;
    int64_t now = now_ms();
    SegAnimSeg *slot = NULL;
    for (int i = 0; i < (int)ARRAY_LEN(u->seg_anim); i++) {
        SegAnim *sa = &u->seg_anim[i];
        if (sa->hit_id == hit_id && sa->group == group) { slot = (SegAnimSeg *)sa; break; }
        if (!slot && sa->hit_id == 0 && sa->group == 0) slot = (SegAnimSeg *)sa;
    }
    if (!slot) slot = (SegAnimSeg *)&u->seg_anim[ARRAY_LEN(u->seg_anim) - 1];
    if (slot->hit_id != hit_id || slot->group != group) {
        slot->hit_id = hit_id;
        slot->group = group;
        slot->last = selected;
        slot->from = selected;
        slot->start_ms = 0;
    } else if (slot->last != selected) {
        slot->from = slot->last;
        slot->last = selected;
        slot->start_ms = now;
    }
    return slot;
}

static const wchar_t *sort_label(int s) {
    switch (s) {
        case 1: return L"最近添加";
        case 2: return L"按书名";
        case 3: return L"按作者";
        default: return L"最近阅读";
    }
}

static const wchar_t *modal_title(int m) {
    switch (m) {
        case MODAL_SETTINGS: return L"阅读设置";
        case MODAL_HELP: return L"快捷键与操作";
        case MODAL_REMOVE: return L"移除图书";
        case MODAL_NOTE: return L"标注笔记";
        default: return L"";
    }
}

/* ================= hit helpers ================= */
void ui_hit(App *a, int id, RectF r, int param, int param2, int flags) {
    UiState *u = &a->ui;
    if (u->nhits >= MAX_HITS) return;
    HitRegion *h = &u->hits[u->nhits++];
    h->id = id;
    h->r = r;
    h->param = param;
    h->param2 = param2;
    h->flags = flags;
}

HitRegion *ui_hit_test(App *a, float x, float y) {
    UiState *u = &a->ui;
    for (int i = u->nhits - 1; i >= 0; i--) {
        if (rect_contains(u->hits[i].r, x, y)) return &u->hits[i];
    }
    return NULL;
}

bool ui_is_hover(App *a, int id, int param) {
    return a->ui.hover_id == id && (param < 0 || a->ui.hover_param == param);
}
bool ui_hover_any(App *a, int id, int param) { return ui_is_hover(a, id, param); }

/* ================= text helpers ================= */
float ui_text(App *a, const wchar_t *s, RectF r, float size, int weight, Color col, int align, int valign, int wrap,
              int trim) {
    if (!s) return 0;
    return gfx_draw_text(&a->gfx, s, -1, r, UIF(a), size, weight, 0, col, align, valign, wrap, trim);
}

float ui_text_w(App *a, const wchar_t *s, float size, int weight, float max_w) {
    if (!s) return 0;
    float w = 0, h = 0;
    gfx_measure_text(&a->gfx, s, -1, UIF(a), size, weight, 0, 0, max_w, &w, &h);
    return w;
}

void ui_register_edit_rect(App *a, int kind, RectF r) {
    if (kind <= EDIT_NONE || kind >= 4) return;
    a->ui.edit_rect[kind] = r;
    a->ui.edit_rect_ok[kind] = true;
}

/* ================= common widgets ================= */
static void draw_win_controls(App *a, float W) {
    UiState *u = &a->ui;
    float bw = 46.0f, bh = TOPBAR_H;
    float x0 = W - bw * 3.0f;
    for (int i = 0; i < 3; i++) {
        RectF r = rect_make(x0 + i * bw, 0, bw, bh);
        int id = i == 0 ? HIT_WIN_MIN : (i == 1 ? HIT_WIN_MAX : HIT_WIN_CLOSE);
        float ht = ui_hover_alpha(a, id, -1);
        Color c = a->pal.fg;
        if (i == 2 && ht > 0.001f) {
            gfx_fill_rect(&a->gfx, r, color_hex(0xC42B1C, ht));
            c = color_mix(a->pal.fg, color_hex(0xFFFFFF, 1.0f), ht);
        } else if (ht > 0.001f) {
            gfx_fill_rect(&a->gfx, r, with_alpha(a->pal.hover, ht));
        }
        int icon = i == 0 ? ICON_MIN : (i == 1 ? (a->ui.maximized ? ICON_RESTORE : ICON_MAX) : ICON_CLOSE);
        icon_draw(&a->gfx, icon, rect_make(r.x + 15, r.y + (bh - 16.0f) * 0.5f, 16, 16), c, 1.35f);
        ui_hit(a, id, r, 0, 0, HF_HAND);
    }
}

static void draw_icon_btn(App *a, int icon, RectF r, int hit_id, int param, bool active, bool enabled, bool round) {
    UiState *u = &a->ui;
    float ht = enabled ? ui_hover_alpha(a, hit_id, param >= 0 ? param : -1) : 0.0f;
    bool hov = ht > 0.02f;
    bool act = active || (hov && !active);
    Color bg = color_hex(0, 0);
    if (active) {
        bg = color_mix(a->pal.accent_soft, a->pal.hover, ht * 0.55f);
    } else if (ht > 0.01f) {
        bg = with_alpha(a->pal.hover, ht);
    }
    if (bg.a > 0.01f) {
        if (round) gfx_fill_circle(&a->gfx, r.x + r.w * 0.5f, r.y + r.h * 0.5f, (r.w < r.h ? r.w : r.h) * 0.5f, bg);
        else gfx_fill_rrect(&a->gfx, r, 9.0f, bg);
    }
    Color col = !enabled ? a->pal.fg_faint : (active ? a->pal.primary : (act ? a->pal.fg : a->pal.fg_muted));
    float isz = (r.w < r.h ? r.w : r.h) * 0.56f;
    icon_draw(&a->gfx, icon, rect_make(r.x + (r.w - isz) * 0.5f, r.y + (r.h - isz) * 0.5f, isz, isz), col,
              1.7f);
    if (enabled) ui_hit(a, hit_id, r, param, 0, HF_HAND);
}

static void draw_pill_btn(App *a, RectF r, const wchar_t *label, int icon, int hit_id, int param, int style) {
    /* style 0 primary, 1 secondary, 2 ghost, 3 danger */
    UiState *u = &a->ui;
    (void)u;
    float ht = ui_hover_alpha(a, hit_id, param >= 0 ? param : -1);
    Color bg, fg, border = color_hex(0, 0);
    if (style == 0) {
        bg = mixc(a->pal.primary, contrast_on(a->pal.primary), 0.10f * ht);
        fg = contrast_on(bg);
        gfx_fill_rrect(&a->gfx, rect_make(r.x, r.y + 2.0f, r.w, r.h), 11.0f,
                       with_alpha(mixc(a->pal.primary, a->pal.shadow, 0.35f), 0.28f + 0.10f * ht));
    } else if (style == 3) {
        bg = color_mix(color_hex(0xD93C3C, 1.0f), color_hex(0xBF2A2A, 1.0f), ht);
        fg = color_hex(0xFFFFFF, 1.0f);
            } else if (style == 1) {
        bg = mixc(a->pal.panel_alt, a->pal.fg, 0.07f * ht);
        fg = a->pal.fg;
        border = color_mix(a->pal.border, a->pal.fg_muted, 0.25f * ht);
    } else {
        bg = with_alpha(a->pal.hover, ht);
        fg = a->pal.fg;
    }
    if (bg.a > 0.01f) gfx_fill_rrect(&a->gfx, r, 10.0f, bg);
    if (border.a > 0.01f) gfx_stroke_rrect(&a->gfx, r, 10.0f, border, 1.0f);
    float lw = ui_text_w(a, label, 13.5f, GFX_WEIGHT_SEMIBOLD, r.w - 20);
    float iw = icon ? 17.0f : 0.0f;
    float gap = (icon && label && label[0]) ? 7.0f : 0.0f;
    float total = lw + iw + gap;
    float x = r.x + (r.w - total) * 0.5f;
    if (icon) {
        icon_draw(&a->gfx, icon, rect_make(x, r.y + (r.h - 17) * 0.5f, 17, 17), fg, 1.7f);
        x += iw + gap;
    }
    if (label && label[0])
        ui_text(a, label, rect_make(x, r.y, lw + 4, r.h), 13.5f, GFX_WEIGHT_SEMIBOLD, fg, GFX_ALIGN_LEFT,
                GFX_VALIGN_MIDDLE, 0, 0);
    ui_hit(a, hit_id, r, param, 0, HF_HAND);
}

static void draw_segment(App *a, RectF r, const wchar_t *const *labels, int n, int selected, int hit_id, int group,
                         int param_base) {
    if (n <= 0) return;
    if (selected < 0) selected = 0;
    if (selected >= n) selected = n - 1;
    gfx_fill_rrect(&a->gfx, r, 10.0f, a->pal.panel_alt);
    gfx_stroke_rrect(&a->gfx, rect_make(r.x + 0.5f, r.y + 0.5f, r.w - 1, r.h - 1), 10.0f,
                     with_alpha(a->pal.border, 0.55f), 1.0f);
    float pad = 3.0f;
    float iw = (r.w - pad * 2) / (float)n;
    int64_t now = now_ms();
    SegAnim *sa = (SegAnim *)ui_seg_anim(a, hit_id, group, selected);
    float st = ease_out_cubic(anim_progress(now, sa->start_ms, 190.0f));
    float pos = (float)sa->from + ((float)selected - (float)sa->from) * st;
    RectF pill = rect_make(r.x + pad + pos * iw, r.y + pad, iw, r.h - pad * 2.0f);
    gfx_fill_rrect(&a->gfx, rect_make(pill.x, pill.y + 1.5f, pill.w, pill.h), 7.5f,
                   with_alpha(a->pal.shadow, 0.16f));
    gfx_fill_rrect(&a->gfx, pill, 7.5f, a->pal.primary);
    for (int i = 0; i < n; i++) {
        RectF ir = rect_make(r.x + pad + i * iw, r.y + pad, iw, r.h - pad * 2);
        bool sel = i == selected;
        if (!sel) {
            Color hf = hover_fill(a, ir, hit_id, group * 10 + (param_base + i));
            if (hf.a > 0.01f) gfx_fill_rrect(&a->gfx, ir, 7.5f, hf);
        }
        Color tc = sel ? (st < 0.55f ? a->pal.fg : contrast_on(a->pal.primary)) : a->pal.fg_muted;
        ui_text(a, labels[i], ir, 13.0f, sel ? GFX_WEIGHT_SEMIBOLD : GFX_WEIGHT_NORMAL, tc, GFX_ALIGN_CENTER,
                GFX_VALIGN_MIDDLE, 0, 0);
        ui_hit(a, hit_id, ir, param_base + i, group, HF_HAND);
    }
}

static void draw_stepper(App *a, RectF r, const wchar_t *value, int step_id) {
    float bs = 32.0f;
    RectF minus = rect_make(r.x, r.y + (r.h - bs) * 0.5f, bs, bs);
    RectF plus = rect_make(r.x + r.w - bs, r.y + (r.h - bs) * 0.5f, bs, bs);
    draw_icon_btn(a, ICON_MINUS, minus, HIT_STEPPER, step_id, false, true, false);
    draw_icon_btn(a, ICON_PLUS, plus, HIT_STEPPER, step_id, false, true, false);
    /* override param2 for direction: registered above with param2=0; need explicit two-direction hits */
    a->ui.nhits -= 2;
    ui_hit(a, HIT_STEPPER, minus, step_id, -1, HF_HAND);
    ui_hit(a, HIT_STEPPER, plus, step_id, +1, HF_HAND);
    ui_text(a, value, rect_make(r.x + bs + 2, r.y, r.w - bs * 2 - 4, r.h), 14.0f, GFX_WEIGHT_SEMIBOLD, a->pal.fg,
            GFX_ALIGN_CENTER, GFX_VALIGN_MIDDLE, 0, 0);
}

void ui_draw_search_box(App *a, RectF r, bool focused, const wchar_t *placeholder, bool show_placeholder) {
    UiState *u = &a->ui;
    gfx_fill_rrect(&a->gfx, r, 11.0f, a->pal.panel_alt);
    gfx_stroke_rrect(&a->gfx, rect_make(r.x + 0.5f, r.y + 0.5f, r.w - 1, r.h - 1), 11.0f,
                     focused ? a->pal.primary : a->pal.border, focused ? 1.5f : 1.0f);
    icon_draw(&a->gfx, ICON_SEARCH, rect_make(r.x + 13, r.y + (r.h - 17) * 0.5f, 17, 17), a->pal.fg_muted, 1.7f);
    if (show_placeholder)
        ui_text(a, placeholder, rect_make(r.x + 40, r.y, r.w - 54, r.h), 13.5f, GFX_WEIGHT_NORMAL, a->pal.fg_faint,
                GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
}

/* Draw a slim, draggable scrollbar. `x` is the horizontal centre of the 5 px bar; the invisible
   hit zone is 22 px wide so thumbs are easy to grab. Geometry is remembered for drag handling. */
static void draw_scrollbar(App *a, int slot, float x, float y, float h, float content_h, float view_h, float scroll) {
    if (slot < 0 || slot >= 8) return;
    if (content_h <= view_h + 1.0f || h <= 2.0f) return;
    UiState *u = &a->ui;
    if (scroll < 0) scroll = 0;
    float maxs = content_h - view_h;
    if (scroll > maxs) scroll = maxs;
    u->scr_geom[slot].valid = true;
    u->scr_geom[slot].y = y;
    u->scr_geom[slot].h = h;
    u->scr_geom[slot].content_h = content_h;
    u->scr_geom[slot].view_h = view_h;
    u->scr_geom[slot].scroll = scroll;
    float bh = h * (view_h / content_h);
    if (bh < 30.0f) bh = 30.0f;
    if (bh > h) bh = h;
    float t = maxs > 0.5f ? scroll / maxs : 0;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    float by = y + (h - bh) * t;
    bool hov = ui_is_hover(a, HIT_SCROLLBAR, slot);
    bool drag = (u->sb_drag_slot == slot);
    Color track = color_alpha(a->pal.fg, hov || drag ? 0.075f : 0.045f);
    Color thumb = color_alpha(a->pal.fg, drag ? 0.52f : (hov ? 0.38f : 0.23f));
    gfx_fill_rrect(&a->gfx, rect_make(x - 2.0f, y, 4.0f, h), 2.0f, track);
    float tw = drag ? 7.0f : (hov ? 6.0f : 5.0f);
    gfx_fill_rrect(&a->gfx, rect_make(x - tw * 0.5f, by, tw, bh), tw * 0.5f, thumb);
    ui_hit(a, HIT_SCROLLBAR, rect_make(x - 11.0f, y, 22.0f, h), slot, 0, HF_HAND);
}

static void draw_cover(App *a, Book *b, RectF r, float radius) {
    if (!b) return;
    gfx_push_round_clip(&a->gfx, r, radius);
    if (!b->cover_loaded && !b->cover_failed) {
        wchar_t name[64];
        _snwprintf(name, 64, L"%hs.cov", b->id);
        name[63] = 0;
        wchar_t *cp = path_join_w(a->cover_dir, name);
        if (cp) {
            b->cover_loaded = gfx_load_cover_raw(cp, &b->cover);
            free(cp);
        }
        if (!b->cover_loaded) b->cover_failed = true;
    }
    if (b->cover.w > 0 && (b->cover.pixels || b->cover.bitmap)) {
        ID2D1Bitmap *bm = gfx_image_d2d(&a->gfx, &b->cover);
        if (bm) {
            /* The D2D bitmap owns its own copy; drop the CPU-side BGRA pixels to halve cover memory. */
            if (b->cover.pixels) { free(b->cover.pixels); b->cover.pixels = NULL; }
            gfx_fill_rect(&a->gfx, r, a->pal.panel_alt);
            gfx_draw_bitmap(&a->gfx, bm, r, NULL, 1.0f);
            gfx_pop_round_clip(&a->gfx);
            return;
        }
    }
    /* placeholder gradient + initial */
    Color top = color_hex(0x3E7C67, 1.0f), bot = color_hex(0x24503F, 1.0f);
    if (a->pal.dark) { top = color_hex(0x4E8D77, 1.0f); bot = color_hex(0x243B33, 1.0f); }
    gfx_fill_rrect_gradient(&a->gfx, r, 0, top, bot, true);
    /* subtle decorative ring */
    gfx_stroke_circle(&a->gfx, r.x + r.w * 0.82f, r.y + r.h * 0.16f, r.w * 0.32f, color_alpha(color_hex(0xFFFFFF, 1), 0.10f), 1.5f);
    gfx_stroke_circle(&a->gfx, r.x + r.w * 0.82f, r.y + r.h * 0.16f, r.w * 0.20f, color_alpha(color_hex(0xFFFFFF, 1), 0.08f), 1.5f);
    wchar_t ch[2] = {0, 0};
    if (b->title && b->title[0]) ch[0] = b->title[0];
    else ch[0] = L'书';
    RectF ir = rect_make(r.x, r.y + r.h * 0.06f, r.w, r.h * 0.62f);
    gfx_draw_text(&a->gfx, ch, 1, ir, UIF(a), r.h * 0.26f, GFX_WEIGHT_BOLD, 0, color_hex(0xFFFFFF, 0.86f),
                  GFX_ALIGN_CENTER, GFX_VALIGN_MIDDLE, 0, 0);
    gfx_pop_round_clip(&a->gfx);
}

/* Release cover bitmaps for cards that scrolled out of view (or were filtered away).
   draw_cover() reloads them from covers/<id>.cov the next time they become visible. */
static void evict_covers_except(App *a, const int *order, int from, int to) {
    if (!a) return;
    for (int bi = 0; bi < a->nbooks; bi++) {
        Book *b = a->books[bi];
        if (!b) continue;
        bool visible = false;
        if (order) {
            for (int p = from; p < to; p++) {
                if (order[p] == bi) { visible = true; break; }
            }
        }
        if (visible) continue;
        if (b->cover.bitmap || b->cover.pixels) {
            gfx_image_free(&b->cover);
            b->cover_loaded = false;
            b->cover_failed = false;
        }
    }
}

static void draw_format_badge(App *a, Book *b, float x, float y) {
    if (!b || !b->format) return;
    wchar_t fmtw[16];
    int n = MultiByteToWideChar(CP_UTF8, 0, b->format, -1, fmtw, 16);
    if (n <= 0) return;
    fmtw[15] = 0;
    float tw = ui_text_w(a, fmtw, 10.5f, GFX_WEIGHT_SEMIBOLD, 80);
    RectF br = rect_make(x, y, tw + 14, 20);
    gfx_fill_rrect(&a->gfx, br, 6.0f, color_hex(0x000000, 0.55f));
    ui_text(a, fmtw, br, 10.5f, GFX_WEIGHT_SEMIBOLD, color_hex(0xFFFFFF, 0.95f), GFX_ALIGN_CENTER,
            GFX_VALIGN_MIDDLE, 0, 0);
}

static void draw_finished_badge(App *a, float right, float y) {
    const wchar_t *t = L"已读完";
    float tw = ui_text_w(a, t, 10.5f, GFX_WEIGHT_SEMIBOLD, 80);
    RectF br = rect_make(right - tw - 16, y, tw + 16, 20);
    gfx_fill_rrect(&a->gfx, br, 6.0f, a->pal.primary);
    ui_text(a, t, br, 10.5f, GFX_WEIGHT_SEMIBOLD, contrast_on(a->pal.primary), GFX_ALIGN_CENTER,
            GFX_VALIGN_MIDDLE, 0, 0);
}

/* ================= toast / modal ================= */
void ui_toast(App *a, const wchar_t *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(a->ui.toast, ARRAY_LEN(a->ui.toast) - 1, fmt, ap);
    va_end(ap);
    a->ui.toast[ARRAY_LEN(a->ui.toast) - 1] = 0;
    a->ui.toast_start_ms = now_ms();
    a->ui.toast_until = a->ui.toast_start_ms + 2350;
    app_mark_dirty(a);
}

void ui_release_focus(App *a) {
    UiState *u = &a->ui;
    u->want_focus_edit = EDIT_NONE;
    if (u->edit_focus != EDIT_NONE) {
        u->edit_focus = EDIT_NONE;
        if (a->hwnd) SetFocus(a->hwnd);
        app_mark_dirty(a);
    }
}

void ui_ensure_font_list(App *a) {
    UiState *u = &a->ui;
    if (!u->font_list_loaded) {
        u->nfonts = gfx_list_font_families(&a->gfx, u->font_names, u->fonts, UI_MAX_FONTS - 1);
        u->font_list_loaded = true;
        if (u->nfonts < 0) u->nfonts = 0;
    }
    /* Always keep the active font selectable (e.g. set via config.lua / user.lua). */
    const wchar_t *cur = a->cfg.font[0] ? a->cfg.font : UIF(a);
    bool have_cur = false;
    for (int k = 0; k < u->nfonts; k++) if (_wcsicmp(u->fonts[k], cur) == 0) have_cur = true;
    if (!have_cur && u->nfonts < UI_MAX_FONTS) {
        wide_copy(u->fonts[u->nfonts], 64, cur);
        wide_copy(u->font_names[u->nfonts], 64, cur);
        u->nfonts++;
    }
    if (u->nfonts == 0) {
        wide_copy(u->fonts[0], 64, UIF(a));
        wide_copy(u->font_names[0], 64, UIF(a));
        u->nfonts = 1;
    }
}

static const wchar_t *ui_font_display_name(App *a, const wchar_t *family) {
    UiState *u = &a->ui;
    if (!family) return L"";
    for (int k = 0; k < u->nfonts; k++) {
        if (_wcsicmp(u->fonts[k], family) == 0) return u->font_names[k];
    }
    return family;
}

static int ui_font_find_index(App *a, const wchar_t *family) {
    UiState *u = &a->ui;
    if (!family) return -1;
    for (int k = 0; k < u->nfonts; k++) {
        if (_wcsicmp(u->fonts[k], family) == 0) return k;
    }
    return -1;
}

static void note_prefill(App *a, int ann_id) {
    UiState *u = &a->ui;
    wchar_t empty[1] = {0};
    u->edit_syncing = true;
    if (u->edits[EDIT_NOTE]) SetWindowTextW(u->edits[EDIT_NOTE], empty);
    Book *b = a->reader.book;
    if (b) {
        Annotation *an = book_find_annotation(b, ann_id);
        if (an) {
            if (an->quote) wide_copy(u->note_quote, ARRAY_LEN(u->note_quote), an->quote);
            else u->note_quote[0] = 0;
            if (an->note) {
                wchar_t *w = utf8_to_wide(an->note);
                if (w) {
                    if (u->edits[EDIT_NOTE]) SetWindowTextW(u->edits[EDIT_NOTE], w);
                    free(w);
                }
            }
        }
    }
    u->edit_syncing = false;
}

void ui_open_modal(App *a, int modal, int param) {
    UiState *u = &a->ui;
    ui_release_focus(a);
    if (u->modal == MODAL_NOTE && modal == MODAL_NOTE) note_prefill(a, param);
    u->modal = modal;
    u->modal_param = param;
    u->modal_open_ms = now_ms();
    u->font_drop_open = false;
    u->help_scroll = 0;
    if (modal == MODAL_SETTINGS) {
        u->settings_tab = 0;
        ui_ensure_font_list(a);
    } else if (modal == MODAL_NOTE) {
        u->note_ann_id = param;
        note_prefill(a, param);
        u->want_focus_edit = EDIT_NOTE;
    }
    app_mark_dirty(a);
}

void ui_close_modal(App *a) {
    UiState *u = &a->ui;
    if (u->modal == MODAL_NONE) return;
    if (u->modal == MODAL_NOTE) {
        if (u->edit_focus == EDIT_NOTE) ui_release_focus(a);
        u->want_focus_edit = (u->want_focus_edit == EDIT_NOTE) ? EDIT_NONE : u->want_focus_edit;
    }
    scroll_drag_end(a);
    u->seek_dragging = false;
    u->modal = MODAL_NONE;
    u->modal_param = 0;
    u->font_drop_open = false;
    u->sort_menu_open = false;
    app_mark_dirty(a);
}

/* ================= native edit management ================= */
static WNDPROC g_edit_old[4];

static LRESULT CALLBACK edit_subclass_proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    int kind = (int)GetDlgCtrlID(h) - 1000;
    App *a = (App *)GetWindowLongPtrW(GetParent(h), GWLP_USERDATA);
    if (kind < 1 || kind > 3) return DefWindowProcW(h, msg, w, l);
    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        if (!a) goto fallthrough;
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        if (w == VK_ESCAPE) {
            if (kind == EDIT_NOTE) ui_close_modal(a);
            else ui_release_focus(a);
            return 0;
        }
        if (kind == EDIT_NOTE && ctrl && w == VK_RETURN) {
            ui_handle_hotkey(a, "__note_save");
            return 0;
        }
        if (kind != EDIT_NOTE && w == VK_RETURN) {
            ui_handle_hotkey(a, kind == EDIT_LIB_SEARCH ? "__lib_search_enter" : "__reader_search_enter");
            return 0;
        }
        if (kind != EDIT_NOTE && (w == VK_DOWN || w == VK_UP)) {
            ui_handle_hotkey(a, w == VK_DOWN ? "__search_down" : "__search_up");
            return 0;
        }
        if ((ctrl || alt || (w >= VK_F1 && w <= VK_F24)) && app_handle_chord_key(a, w)) return 0;
        goto fallthrough;
    }
    if (msg == WM_CHAR) {
        if (w == 27) return 0;
        if (w == 13 && kind != EDIT_NOTE) return 0;
        if (w == 9 && kind != EDIT_NOTE) return 0;
        goto fallthrough;
    }
fallthrough:
    if (g_edit_old[kind]) return CallWindowProcW(g_edit_old[kind], h, msg, w, l);
    return DefWindowProcW(h, msg, w, l);
}

void ui_init(App *a) {
    UiState *u = &a->ui;
    memset(u, 0, sizeof(*u));
    u->hover_id = -1;
    u->hover_param = -1;
    u->last_view = -1;
    u->font_drop_open = false;
    u->sb_drag_slot = -1;
    u->toc_book = NULL;
    u->toc_last_active = -1;
    for (int k = 1; k <= 3; k++) {
        DWORD style = WS_CHILD | ES_LEFT;
        if (k == EDIT_NOTE) {
            style |= ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | ES_NOHIDESEL;
        } else {
            style |= ES_AUTOHSCROLL | ES_NOHIDESEL;
        }
        HWND e = CreateWindowExW(0, L"EDIT", L"", style, 0, 0, 10, 10, a->hwnd ? a->hwnd : GetDesktopWindow(),
                                 (HMENU)(INT_PTR)(1000 + k), a->inst ? a->inst : GetModuleHandleW(NULL), NULL);
        u->edits[k] = e;
        if (e) {
            SetWindowLongPtrW(e, GWLP_USERDATA, 0);
            WNDPROC old = (WNDPROC)SetWindowLongPtrW(e, GWLP_WNDPROC, (LONG_PTR)edit_subclass_proc);
            g_edit_old[k] = old;
            SendMessageW(e, EM_SETLIMITTEXT, k == EDIT_NOTE ? 4000 : 200, 0);
            if (k == EDIT_NOTE) {
                SendMessageW(e, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(2, 2));
            } else {
                SendMessageW(e, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(0, 0));
            }
            ShowWindow(e, SW_HIDE);
        }
    }
}

void ui_shutdown(App *a) {
    UiState *u = &a->ui;
    for (int k = 1; k <= 3; k++) {
        if (u->edits[k]) { DestroyWindow(u->edits[k]); u->edits[k] = NULL; }
    }
    if (u->edit_font) { DeleteObject(u->edit_font); u->edit_font = NULL; }
    if (u->edit_brush) { DeleteObject(u->edit_brush); u->edit_brush = NULL; }
    free(u->toc_collapsed); u->toc_collapsed = NULL; u->toc_cap = 0;
    free(u->toc_rows); u->toc_rows = NULL; u->toc_rows_cap = 0; u->toc_nrows = 0;
}

void ui_ensure_edit_font_later(App *a);

void ui_edit_sync(App *a) {
    UiState *u = &a->ui;
    if (!a->hwnd) return;
    if (!u->edit_font) {
        float px = roundf(14.0f * a->scale);
        u->edit_font = CreateFontW(-(int)px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                   OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                                   UIF(a));
        if (u->edit_font) {
            for (int k = 1; k <= 3; k++) if (u->edits[k]) SendMessageW(u->edits[k], WM_SETFONT, (WPARAM)u->edit_font, TRUE);
        }
    }
    if (!u->edit_brush) {
        u->edit_brush = CreateSolidBrush(color_ref(a->pal.panel_alt));
        u->edit_bg_ref = color_ref(a->pal.panel_alt);
    }
    for (int k = 1; k <= 3; k++) {
        HWND e = u->edits[k];
        if (!e) continue;
        bool want_focus = (u->want_focus_edit == k);
        bool focused = (u->edit_focus == k) || want_focus;
        bool allowed = false;
        if (k == EDIT_LIB_SEARCH) allowed = (u->view == 0 && u->modal == MODAL_NONE);
        else if (k == EDIT_READER_SEARCH)
            allowed = (u->view == 1 && u->modal == MODAL_NONE && a->cfg.sidebar_visible && u->sidebar_tab == 1);
        else if (k == EDIT_NOTE) allowed = (u->modal == MODAL_NOTE);
        wchar_t txt[8];
        txt[0] = 0;
        if (k != EDIT_NOTE) GetWindowTextW(e, txt, 8);
        bool show = allowed && u->edit_rect_ok[k] && (focused || txt[0] != 0);
        if (show) {
            RectF r = u->edit_rect[k];
            if (k != EDIT_NOTE) r = rect_make(r.x, r.y + 1.0f, r.w, r.h - 2.0f);
            int x = (int)roundf(r.x * a->scale), y = (int)roundf(r.y * a->scale);
            int w = (int)roundf(r.w * a->scale), h = (int)roundf(r.h * a->scale);
            if (w < 10) w = 10;
            if (h < 10) h = 10;
            SetWindowPos(e, HWND_TOP, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            InvalidateRect(e, NULL, TRUE);
        } else {
            if (IsWindowVisible(e)) ShowWindow(e, SW_HIDE);
            if (u->edit_focus == k) {
                u->edit_focus = EDIT_NONE;
                SetFocus(a->hwnd);
            }
        }
    }
    if (u->want_focus_edit != EDIT_NONE) {
        int k = u->want_focus_edit;
        u->want_focus_edit = EDIT_NONE;
        HWND e = u->edits[k];
        if (e && IsWindowVisible(e)) {
            u->edit_focus = k;
            SetFocus(e);
            int len = GetWindowTextLengthW(e);
            SendMessageW(e, EM_SETSEL, len, len);
        }
    }
}

void ui_on_edit_change(App *a, int kind) {
    UiState *u = &a->ui;
    if (u->edit_syncing) return;
    HWND e = u->edits[kind];
    if (!e) return;
    if (kind == EDIT_LIB_SEARCH) {
        wchar_t buf[160];
        GetWindowTextW(e, buf, 160);
        wide_copy(u->lib_query, ARRAY_LEN(u->lib_query), buf);
        u->lib_scroll = 0;
        app_mark_dirty(a);
    } else if (kind == EDIT_READER_SEARCH) {
        wchar_t buf[160];
        GetWindowTextW(e, buf, 160);
        u->sb_scroll[1] = 0;
        reader_search_schedule(a, buf);
        app_mark_dirty(a);
    } else if (kind == EDIT_NOTE) {
        app_mark_dirty(a);
    }
}

void ui_on_edit_key(App *a, int kind, WPARAM vk) {
    (void)kind; (void)vk;
    (void)a;
}

/* ================= hover ================= */
static void update_hover(App *a) {
    UiState *u = &a->ui;
    HitRegion *ht = ui_hit_test(a, u->mouse_x, u->mouse_y);
    int nid = ht ? ht->id : -1;
    int npar = ht ? ht->param : -1;
    if (nid != u->hover_id || npar != u->hover_param) {
        u->hover_id = nid;
        u->hover_param = npar;
        u->hover_since_ms = now_ms();
    }
    u->cursor = 0;
    if (ht && (ht->flags & HF_HAND)) u->cursor = 1;
    else if (ht && (ht->flags & HF_IBEAM)) u->cursor = 2;
    else if (u->modal == MODAL_NONE && u->view == 1 && a->reader.book) {
        float W = SW(a), H = SH(a);
        float sx = (a->cfg.sidebar_visible && W > 900) ? SIDEBAR_W : 0;
        if (u->mouse_x > sx + 6 && u->mouse_x < W - 6 && u->mouse_y > TOPBAR_H + 6 && u->mouse_y < H - 6) {
            int para = -1;
            uint32_t off = 0;
            bool on_text = false;
            if (reader_hit(a, u->mouse_x, u->mouse_y, &para, &off, &on_text) && on_text &&
                reader_link_at(a, a->reader.chapter, off, NULL))
                u->cursor = 1;
            else
                u->cursor = 2;
        }
    }
}
/* ================= library view ================= */
static int lib_build_order(App *a, int *order) {
    UiState *u = &a->ui;
    int n = 0;
    const wchar_t *q = u->lib_query;
    wchar_t qtrim[128];
    wide_copy(qtrim, ARRAY_LEN(qtrim), q);
    int ql = (int)wcslen(qtrim);
    while (ql > 0 && qtrim[ql - 1] == L' ') qtrim[--ql] = 0;
    int qs = 0;
    while (qtrim[qs] == L' ') qs++;
    const wchar_t *qq = qtrim + qs;
    for (int i = 0; i < a->nbooks; i++) {
        Book *b = a->books[i];
        if (!b) continue;
        if (qq[0]) {
            bool match = false;
            if (b->title && wcs_contains_ci(b->title, qq)) match = true;
            if (!match && b->author && wcs_contains_ci(b->author, qq)) match = true;
            if (!match && b->format) {
                wchar_t fw[24];
                if (MultiByteToWideChar(CP_UTF8, 0, b->format, -1, fw, 24) > 0 && wcs_contains_ci(fw, qq)) match = true;
            }
            if (!match) continue;
        }
        order[n++] = i;
    }
    /* insertion sort */
    for (int i = 1; i < n; i++) {
        int v = order[i];
        Book *bv = a->books[v];
        int j = i - 1;
        while (j >= 0) {
            Book *bj = a->books[order[j]];
            int c = 0;
            switch (a->cfg.library_sort) {
                case 1:
                    if (bj->added_at == bv->added_at) c = bj->opened_at > bv->opened_at ? -1 : (bj->opened_at < bv->opened_at ? 1 : 0);
                    else c = bj->added_at > bv->added_at ? -1 : 1;
                    break;
                case 2:
                    c = _wcsicmp(bj->title ? bj->title : L"", bv->title ? bv->title : L"");
                    if (c == 0) c = _wcsicmp(bj->author ? bj->author : L"", bv->author ? bv->author : L"");
                    break;
                case 3:
                    c = _wcsicmp(bj->author ? bj->author : L"", bv->author ? bv->author : L"");
                    if (c == 0) c = _wcsicmp(bj->title ? bj->title : L"", bv->title ? bv->title : L"");
                    break;
                default:
                    if (bj->opened_at == bv->opened_at) c = bj->added_at > bv->added_at ? -1 : (bj->added_at < bv->added_at ? 1 : 0);
                    else c = bj->opened_at > bv->opened_at ? -1 : 1;
                    break;
            }
            if (c > 0) { order[j + 1] = order[j]; j--; } else break;
        }
        order[j + 1] = v;
    }
    return n;
}

static Book *lib_continue_book(App *a) {
    Book *best = NULL;
    for (int i = 0; i < a->nbooks; i++) {
        Book *b = a->books[i];
        if (!b || b->opened_at <= 0) continue;
        if (!best || b->opened_at > best->opened_at) best = b;
    }
    return best;
}

static void fmt_book_format(Book *b, wchar_t *out, int cap) {
    out[0] = 0;
    if (b && b->format) {
        if (MultiByteToWideChar(CP_UTF8, 0, b->format, -1, out, cap) <= 0) out[0] = 0;
    }
}

static void draw_book_meta_line(App *a, Book *b, RectF r, float size) {
    wchar_t meta[256];
    wchar_t fw[24];
    fmt_book_format(b, fw, 24);
    const wchar_t *author = (b->author && b->author[0]) ? b->author : L"未知作者";
    int pct = (int)(b->progress * 100.0 + 0.5);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    if (pct > 0 && pct < 100) _snwprintf(meta, 256, L"%ls · %ls · 已读 %d%%", author, fw[0] ? fw : L"BOOK", pct);
    else if (pct >= 100) _snwprintf(meta, 256, L"%ls · %ls · 已读完", author, fw[0] ? fw : L"BOOK");
    else _snwprintf(meta, 256, L"%ls · %ls", author, fw[0] ? fw : L"BOOK");
    meta[255] = 0;
    ui_text(a, meta, r, size, GFX_WEIGHT_NORMAL, a->pal.fg_muted, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
}

static void draw_library(App *a, float W, float H) {
    UiState *u = &a->ui;
    gfx_fill_vgradient(&a->gfx, rect_make(0, 0, W, H), a->pal.bg,
                       mixc(a->pal.bg, a->pal.primary, a->pal.dark ? 0.045f : 0.038f));
    float pad = W < 1120 ? 36.0f : 52.0f;
    float content_w = W - pad * 2;
    float y = TOPBAR_H + 22.0f;

    /* Brand */
    icon_draw(&a->gfx, ICON_LEAF, rect_make(pad, 12, 24, 24), a->pal.primary, 1.9f);
    ui_text(a, LEAFREAD_NAME, rect_make(pad + 32, 5, 140, 25), 16.0f, GFX_WEIGHT_SEMIBOLD, a->pal.fg,
            GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 0);
    ui_text(a, L"本地阅读器", rect_make(pad + 32, 27, 160, 15), 10.0f, GFX_WEIGHT_MEDIUM, a->pal.fg_faint,
            GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 0);

    /* Title */
    ui_text(a, L"我的书架", rect_make(pad, y, 400, 38), 27.0f, GFX_WEIGHT_SEMIBOLD, a->pal.fg, GFX_ALIGN_LEFT,
            GFX_VALIGN_MIDDLE, 0, 0);
    int total_n = a->nbooks;
    wchar_t sub[96];
    _snwprintf(sub, 96, L"共 %d 本图书 · 本地书库", total_n);
    sub[95] = 0;
    ui_text(a, sub, rect_make(pad, y + 40, 400, 18), 12.5f, GFX_WEIGHT_NORMAL, a->pal.fg_muted, GFX_ALIGN_LEFT,
            GFX_VALIGN_MIDDLE, 0, 0);

    /* Import button */
    RectF imp_btn = rect_make(W - pad - 148, y + 6, 148, 42);
    draw_pill_btn(a, imp_btn, L"导入图书", ICON_IMPORT, HIT_LIB_IMPORT, 0, 0);
    y += 66.0f;

    /* Controls row */
    float row_h = 42.0f;
    float sw = content_w - 132 - 10 - 90 - 14;
    if (sw > 360) sw = 360;
    if (sw < 200) sw = 200;
    RectF sbox = rect_make(pad, y, sw, row_h);
    bool lib_focus = (u->edit_focus == EDIT_LIB_SEARCH || u->want_focus_edit == EDIT_LIB_SEARCH);
    bool lib_empty = u->lib_query[0] == 0;
    ui_draw_search_box(a, sbox, lib_focus, L"搜索书名、作者或格式…", lib_empty && !lib_focus);
    ui_register_edit_rect(a, EDIT_LIB_SEARCH, rect_make(sbox.x + 38, sbox.y + 8, sbox.w - 56, sbox.h - 16));
    ui_hit(a, HIT_LIB_SEARCH_BOX, sbox, 0, 0, HF_IBEAM);

    RectF view_tg = rect_make(W - pad - 86, y, 86, row_h);
    gfx_fill_rrect(&a->gfx, view_tg, 11.0f, a->pal.panel_alt);
    for (int i = 0; i < 2; i++) {
        RectF hr = rect_make(view_tg.x + 3 + i * 40, view_tg.y + 3, 40, row_h - 6);
        bool sel = (a->cfg.library_view == i);
        int hid = i == 0 ? HIT_LIB_VIEW_GRID : HIT_LIB_VIEW_LIST;
        if (sel) {
            gfx_fill_rrect(&a->gfx, hr, 8.0f, a->pal.bg);
            gfx_stroke_rrect(&a->gfx, hr, 8.0f, a->pal.border, 1.0f);
        } else {
            Color hf = hover_fill(a, hr, hid, 0);
            if (hf.a > 0.01f) gfx_fill_rrect(&a->gfx, hr, 8.0f, hf);
        }
        icon_draw(&a->gfx, i == 0 ? ICON_GRID : ICON_LIST, rect_make(hr.x + 11, hr.y + 11, 18, 18),
                  sel ? a->pal.primary : a->pal.fg_muted, 1.7f);
        ui_hit(a, hid, hr, 0, 0, HF_HAND);
    }
    RectF sort_btn = rect_make(view_tg.x - 10 - 132, y, 132, row_h);
    float sort_t = u->sort_menu_open ? 1.0f : ui_hover_alpha(a, HIT_LIB_SORT, 0);
    gfx_fill_rrect(&a->gfx, sort_btn, 11.0f, mixc(a->pal.panel_alt, a->pal.fg, 0.06f * sort_t));
    gfx_stroke_rrect(&a->gfx, sort_btn, 11.0f, a->pal.border, 1.0f);
    icon_draw(&a->gfx, ICON_SORT, rect_make(sort_btn.x + 11, sort_btn.y + 13, 16, 16), a->pal.fg_muted, 1.6f);
    ui_text(a, sort_label(a->cfg.library_sort), rect_make(sort_btn.x + 34, sort_btn.y, 74, row_h), 12.5f,
            GFX_WEIGHT_MEDIUM, a->pal.fg, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
    icon_draw(&a->gfx, u->sort_menu_open ? ICON_CHEV_UP : ICON_CHEV_DOWN, rect_make(sort_btn.x + 108, sort_btn.y + 15, 14, 14),
              a->pal.fg_muted, 1.6f);
    ui_hit(a, HIT_LIB_SORT, sort_btn, 0, 0, HF_HAND);

    y += row_h + 20.0f;

    /* Continue reading card */
    Book *cont = lib_continue_book(a);
    if (cont) {
        RectF card = rect_make(pad, y, content_w, 94.0f);
        gfx_fill_rrect(&a->gfx, card, 15.0f, mixc(a->pal.panel_alt, a->pal.bg, a->pal.dark ? 0.25f : 0.15f));
        gfx_stroke_rrect(&a->gfx, card, 15.0f, a->pal.border, 1.0f);
        RectF cr = rect_make(card.x + 16, card.y + 13, 48, 68);
        draw_cover(a, cont, cr, 6.0f);
        gfx_stroke_rrect(&a->gfx, cr, 6.0f, color_alpha(a->pal.fg, 0.10f), 1.0f);
        int bidx = 0;
        for (int i = 0; i < a->nbooks; i++) if (a->books[i] == cont) { bidx = i; break; }
        ui_text(a, L"继续阅读", rect_make(card.x + 82, card.y + 12, 160, 18), 11.5f, GFX_WEIGHT_SEMIBOLD,
                a->pal.primary, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 0);
        ui_text(a, cont->title ? cont->title : L"未命名", rect_make(card.x + 82, card.y + 29, card.w - 82 - 160, 26),
                17.0f, GFX_WEIGHT_SEMIBOLD, a->pal.fg, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
        draw_book_meta_line(a, cont, rect_make(card.x + 82, card.y + 57, card.w - 82 - 160, 20), 12.5f);
        /* left region clickable */
        ui_hit(a, HIT_CONTINUE_OPEN, rect_make(card.x, card.y, card.w - 152, card.h), bidx, 0, HF_HAND);
        RectF cbtn = rect_make(card.x + card.w - 142, card.y + 27, 126, 40);
        draw_pill_btn(a, cbtn, L"继续阅读", 0, HIT_CONTINUE_OPEN, bidx, 0);
        y += 94.0f + 22.0f;
    }

    int *order = NULL;
    int count = 0;
    if (a->nbooks > 0) {
        order = xmalloc((size_t)a->nbooks * sizeof(int));
        count = lib_build_order(a, order);
    }
    float view_y = y;
    float view_h = H - 10.0f - view_y;
    if (view_h < 80.0f) view_h = 80.0f;
    u->lib_view_h = view_h;
    float view_w = W - pad * 2 - 12.0f;

    if (a->nbooks == 0) {
        u->lib_content_h = view_h;
        RectF card = rect_make(pad, view_y + 8, content_w, view_h < 430 ? view_h - 8 : 430);
        if (card.h < 260) card.h = 260;
        gfx_fill_rrect(&a->gfx, card, 18.0f, a->pal.panel);
        gfx_stroke_rrect(&a->gfx, card, 18.0f, a->pal.border, 1.2f);
        ui_hit(a, HIT_EMPTY_IMPORT, card, 0, 0, HF_HAND);
        float cx = card.x + card.w * 0.5f;
        icon_draw(&a->gfx, ICON_LEAF, rect_make(cx - 34, card.y + 48, 68, 68), a->pal.primary, 2.4f);
        ui_text(a, L"书架还是空的", rect_make(card.x, card.y + 132, card.w, 34), 22.0f, GFX_WEIGHT_SEMIBOLD,
                a->pal.fg, GFX_ALIGN_CENTER, GFX_VALIGN_MIDDLE, 0, 0);
        ui_text(a, L"导入 EPUB、TXT、Markdown、HTML、FB2 或 CBZ 图书，\n也可以把文件直接拖进这个窗口。",
                rect_make(cx - 250, card.y + 170, 500, 48), 13.5f, GFX_WEIGHT_NORMAL, a->pal.fg_muted,
                GFX_ALIGN_CENTER, GFX_VALIGN_TOP, 1, 0);
        RectF btn = rect_make(cx - 82, card.y + 236, 164, 44);
        draw_pill_btn(a, btn, L"导入图书", ICON_IMPORT, HIT_EMPTY_IMPORT, 0, 0);
        draw_win_controls(a, W);
        free(order);
        return;
    }

    if (count == 0) {
        u->lib_content_h = view_h;
        ui_hit(a, HIT_LIB_CLEAR_SEARCH, rect_make(pad, view_y + 96, content_w, 40), 0, 0, HF_HAND);
        ui_text(a, L"没有找到匹配的图书", rect_make(pad, view_y + 40, content_w, 28), 16.0f, GFX_WEIGHT_SEMIBOLD,
                a->pal.fg, GFX_ALIGN_CENTER, GFX_VALIGN_MIDDLE, 0, 0);
        ui_text(a, L"试试更换关键词，或清除当前搜索条件。", rect_make(pad, view_y + 68, content_w, 20), 13.0f,
                GFX_WEIGHT_NORMAL, a->pal.fg_muted, GFX_ALIGN_CENTER, GFX_VALIGN_MIDDLE, 0, 0);
        RectF cb = rect_make(pad + content_w * 0.5f - 60, view_y + 104, 120, 38);
        draw_pill_btn(a, cb, L"清除搜索", 0, HIT_LIB_CLEAR_SEARCH, 0, 1);
        evict_covers_except(a, NULL, 0, 0);
        draw_win_controls(a, W);
        free(order);
        return;
    }

    /* scroll clamp before drawing */
    bool grid = a->cfg.library_view == 0;
    float gap = 22.0f;
    int cols = 2;
    float col_w = 160, cover_h = 240, row_h_grid = 300;
    if (grid) {
        cols = (int)((content_w + gap) / (170.0f + gap));
        if (cols < 2) cols = 2;
        if (cols > 8) cols = 8;
        col_w = (content_w - gap * (cols - 1)) / cols;
        cover_h = col_w * 1.46f;
        row_h_grid = cover_h + 64.0f;
        int rows = (count + cols - 1) / cols;
        u->lib_content_h = rows * row_h_grid + 8.0f;
    } else {
        u->lib_content_h = count * 86.0f + 8.0f;
    }
    float maxs = u->lib_content_h - view_h;
    if (maxs < 0) maxs = 0;
    if (u->lib_scroll > maxs) u->lib_scroll = maxs;
    if (u->lib_scroll < 0) u->lib_scroll = 0;
    float scroll = u->lib_scroll;

    int vis_from = 0, vis_to = 0;
    gfx_push_clip(&a->gfx, rect_make(0, view_y, W, view_h));
    if (grid) {
        int r0 = (int)(scroll / row_h_grid);
        int r1 = (int)((scroll + view_h) / row_h_grid) + 1;
        if (r1 > (count + cols - 1) / cols) r1 = (count + cols - 1) / cols;
        vis_from = r0 * cols;
        vis_to = r1 * cols;
        if (vis_to > count) vis_to = count;
        for (int r = r0; r < r1; r++) {
            for (int c = 0; c < cols; c++) {
                int pos = r * cols + c;
                if (pos >= count) break;
                int bi = order[pos];
                Book *b = a->books[bi];
                if (!b) continue;
                float x = pad + c * (col_w + gap);
                float iy = view_y + r * row_h_grid - scroll;
                RectF hr = rect_make(x - 8, iy - 8, col_w + 16, row_h_grid - 10);
                if (ui_is_hover(a, HIT_BOOK_OPEN, bi))
                    gfx_fill_rrect(&a->gfx, hr, 14.0f, a->pal.hover);
                RectF cr = rect_make(x, iy, col_w, cover_h);
                draw_cover(a, b, cr, 12.0f);
                gfx_stroke_rrect(&a->gfx, cr, 12.0f, color_alpha(a->pal.fg, 0.10f), 1.0f);
                draw_format_badge(a, b, x + 9, iy + 9);
                if (b->progress >= 0.985) draw_finished_badge(a, x + col_w - 9, iy + 9);
                if (b->progress > 0.005f) {
                    float p = (float)b->progress;
                    if (p > 1) p = 1;
                    gfx_fill_rrect(&a->gfx, rect_make(x + 10, iy + cover_h - 15, col_w - 20, 4), 2.0f,
                                   color_hex(0x000000, 0.38f));
                    float fw = (col_w - 20) * p;
                    if (fw < 4) fw = 4;
                    gfx_fill_rrect(&a->gfx, rect_make(x + 10, iy + cover_h - 15, fw, 4), 2.0f,
                                   color_hex(0xFFFFFF, 0.94f));
                }
                /* title & author */
                ui_text(a, b->title ? b->title : L"未命名", rect_make(x, iy + cover_h + 10, col_w, 22), 14.5f,
                        GFX_WEIGHT_MEDIUM, a->pal.fg, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
                ui_text(a, (b->author && b->author[0]) ? b->author : L"未知作者",
                        rect_make(x, iy + cover_h + 32, col_w, 19), 12.5f, GFX_WEIGHT_NORMAL, a->pal.fg_muted,
                        GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
                RectF hr_v = rect_clip_y(hr, view_y, view_y + view_h);
                if (hr_v.h > 6.0f) ui_hit(a, HIT_BOOK_OPEN, hr_v, bi, 0, HF_HAND);
                /* more button */
                RectF mr = rect_make(x + col_w - 34, iy + 8, 27, 27);
                bool mh = ui_is_hover(a, HIT_BOOK_MORE, bi) || ui_is_hover(a, HIT_BOOK_OPEN, bi);
                if (mh) {
                    gfx_fill_circle(&a->gfx, mr.x + mr.w * 0.5f, mr.y + mr.h * 0.5f, 13.5f, color_hex(0x000000, 0.5f));
                    icon_draw(&a->gfx, ICON_MORE, rect_make(mr.x + 6, mr.y + 6, 15, 15), color_hex(0xFFFFFF, 0.95f), 1.7f);
                }
                RectF mr_v = rect_clip_y(mr, view_y, view_y + view_h);
                if (mr_v.h > 6.0f) ui_hit(a, HIT_BOOK_MORE, mr_v, bi, 0, HF_HAND);
            }
        }
    } else {
        float rh = 86.0f;
        int i0 = (int)(scroll / rh);
        int i1 = (int)((scroll + view_h) / rh) + 1;
        if (i1 > count) i1 = count;
        vis_from = i0;
        vis_to = i1;
        for (int i = i0; i < i1; i++) {
            int bi = order[i];
            Book *b = a->books[bi];
            if (!b) continue;
            float iy = view_y + i * rh - scroll;
            RectF card = rect_make(pad, iy, content_w, rh - 8.0f);
            if (ui_is_hover(a, HIT_BOOK_OPEN, bi))
                gfx_fill_rrect(&a->gfx, card, 12.0f, a->pal.hover);
            RectF cr = rect_make(card.x + 12, iy + (rh - 8 - 64) * 0.5f, 46, 64);
            draw_cover(a, b, cr, 6.0f);
            gfx_stroke_rrect(&a->gfx, cr, 6.0f, color_alpha(a->pal.fg, 0.10f), 1.0f);
            float tx = card.x + 74;
            float tw = content_w - 74 - 250;
            if (tw < 120) tw = 120;
            ui_text(a, b->title ? b->title : L"未命名", rect_make(tx, iy + 14, tw, 23), 15.0f, GFX_WEIGHT_MEDIUM,
                    a->pal.fg, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
            draw_book_meta_line(a, b, rect_make(tx, iy + 40, tw, 20), 12.5f);
            /* progress column */
            float px = card.x + content_w - 246;
            float pw = 140;
            wchar_t ptxt[48];
            int pct = (int)(b->progress * 100.0 + 0.5);
            if (pct <= 0) wide_copy(ptxt, 48, L"未读");
            else if (pct >= 100) wide_copy(ptxt, 48, L"已读完");
            else _snwprintf(ptxt, 48, L"已读 %d%%", pct);
            ui_text(a, ptxt, rect_make(px, iy + 20, pw, 18), 12.0f, GFX_WEIGHT_NORMAL, a->pal.fg_muted,
                    GFX_ALIGN_RIGHT, GFX_VALIGN_MIDDLE, 0, 0);
            gfx_fill_rrect(&a->gfx, rect_make(px, iy + 44, pw, 4), 2.0f, a->pal.panel_alt);
            float p = (float)b->progress;
            if (p > 1) p = 1;
            if (p > 0.005f) {
                float fw = pw * p;
                if (fw < 4) fw = 4;
                gfx_fill_rrect(&a->gfx, rect_make(px, iy + 44, fw, 4), 2.0f, a->pal.primary);
            }
            RectF card_hit = rect_clip_y(rect_make(card.x, card.y, content_w - 58, card.h), view_y, view_y + view_h);
            if (card_hit.h > 6.0f) ui_hit(a, HIT_BOOK_OPEN, card_hit, bi, 0, HF_HAND);
            RectF more_vis = rect_make(card.x + content_w - 48, iy + (card.h - 34) * 0.5f, 34, 34);
            float mh_a = ui_hover_alpha(a, HIT_BOOK_MORE, bi);
            if (mh_a > 0.01f)
                gfx_fill_circle(&a->gfx, more_vis.x + 17, more_vis.y + 17, 16.0f, with_alpha(a->pal.hover, mh_a));
            icon_draw(&a->gfx, ICON_MORE,
                      rect_make(more_vis.x + 8, more_vis.y + 8, 18, 18),
                      mh_a > 0.02f ? a->pal.fg : a->pal.fg_muted, 1.7f);
            RectF more_r = rect_clip_y(more_vis, view_y, view_y + view_h);
            if (more_r.h > 6.0f)
                ui_hit(a, HIT_BOOK_MORE, more_r, bi, 0, HF_HAND);
        }
    }
    gfx_pop_clip(&a->gfx);
    evict_covers_except(a, order, vis_from, vis_to);
    draw_scrollbar(a, 0, W - 9, view_y, view_h, u->lib_content_h, view_h, scroll);
    free(order);

    draw_win_controls(a, W);

    /* sort popup */
    if (u->sort_menu_open) {
        ui_hit(a, HIT_POPUP_BG, rect_make(0, 0, W, H), 0, 0, HF_NONE);
        float mw = 168.0f, ih = 40.0f;
        float mh = ih * 4 + 12.0f;
        float mx = sort_btn.x + sort_btn.w - mw;
        if (mx < 8) mx = 8;
        float my = sort_btn.y + sort_btn.h + 8.0f;
        RectF mr = rect_make(mx, my, mw, mh);
        gfx_fill_rrect(&a->gfx, rect_make(mx, my + 4, mw, mh), 13.0f, color_alpha(a->pal.shadow, 0.35f));
        gfx_fill_rrect(&a->gfx, mr, 13.0f, mixc(a->pal.bg, a->pal.fg, a->pal.dark ? 0.10f : 0.04f));
        gfx_stroke_rrect(&a->gfx, mr, 13.0f, a->pal.border, 1.0f);
        for (int i = 0; i < 4; i++) {
            RectF ir = rect_make(mx + 6, my + 6 + i * ih, mw - 12, ih);
            if (ui_is_hover(a, HIT_SORT_OPTION, i)) gfx_fill_rrect(&a->gfx, ir, 8.0f, a->pal.hover);
            bool sel = a->cfg.library_sort == i;
            ui_text(a, sort_label(i), rect_make(ir.x + 12, ir.y, ir.w - 44, ir.h), 13.5f,
                    sel ? GFX_WEIGHT_SEMIBOLD : GFX_WEIGHT_NORMAL, sel ? a->pal.primary : a->pal.fg,
                    GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 0);
            if (sel) icon_draw(&a->gfx, ICON_CHECK, rect_make(ir.x + ir.w - 30, ir.y + 12, 16, 16), a->pal.primary, 1.9f);
            ui_hit(a, HIT_SORT_OPTION, ir, i, 0, HF_HAND);
        }
    }
}

/* ================= reader sidebar ================= */
static void chapter_label(const Book *b, int ci, wchar_t *out, int cap) {
    out[0] = 0;
    if (!b || ci < 0 || ci >= b->nchapters) return;
    Chapter *c = &b->chapters[ci];
    if (c->title && c->title[0]) {
        _snwprintf(out, cap, L"%ls", c->title);
    } else {
        _snwprintf(out, cap, L"第 %d 章", ci + 1);
    }
    out[cap - 1] = 0;
}

static int toc_active_index(App *a) {
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b) return -1;
    int best = -1;
    uint32_t best_off = 0;
    for (int i = 0; i < b->ntoc; i++) {
        TocEntry *e = &b->toc[i];
        if (e->chapter != r->chapter) continue;
        if (e->off <= r->off) {
            if (best < 0 || e->off >= best_off) { best = i; best_off = e->off; }
        } else if (best < 0) {
            best = i;
        }
    }
    return best;
}

static bool toc_node_has_child(const Book *b, int i) {
    if (!b || i < 0 || i + 1 >= b->ntoc) return false;
    int d0 = b->toc[i].depth < 0 ? 0 : b->toc[i].depth;
    int d1 = b->toc[i + 1].depth < 0 ? 0 : b->toc[i + 1].depth;
    return d1 > d0;
}

static int toc_node_parent(const Book *b, int i) {
    if (!b || i <= 0 || i >= b->ntoc) return -1;
    int d = b->toc[i].depth < 0 ? 0 : b->toc[i].depth;
    for (int j = i - 1; j >= 0; j--) {
        int dj = b->toc[j].depth < 0 ? 0 : b->toc[j].depth;
        if (dj < d) return j;
    }
    return -1;
}

static void toc_ensure_capacity(UiState *u, int n) {
    if (n <= u->toc_cap) return;
    int cap = u->toc_cap > 0 ? u->toc_cap : 64;
    while (cap < n) cap *= 2;
    u->toc_collapsed = xrealloc(u->toc_collapsed, (size_t)cap * sizeof(unsigned char));
    u->toc_rows = xrealloc(u->toc_rows, (size_t)cap * sizeof(int));
    if (u->toc_cap > 0) {
        memset(u->toc_collapsed + u->toc_cap, 0, (size_t)(cap - u->toc_cap) * sizeof(unsigned char));
    } else {
        memset(u->toc_collapsed, 0, (size_t)cap * sizeof(unsigned char));
    }
    u->toc_cap = cap;
}

/* Reset per-book TOC tree state; call when a book is opened or closed. */
void ui_reset_toc_state(App *a) {
    if (!a) return;
    UiState *u = &a->ui;
    u->toc_book = NULL;
    u->toc_last_active = -1;
    u->toc_nrows = 0;
    u->sb_drag_slot = -1;
    u->seek_dragging = false;
    if (u->toc_collapsed && u->toc_cap > 0) memset(u->toc_collapsed, 0, (size_t)u->toc_cap);
}

/* Build the list of visible TOC rows from the collapsed flags. Parent entries default to
   collapsed; ancestors of the current reading position are expanded when the active entry
   changes (never repeatedly, so a user can still collapse the branch they are reading).
   Returns the active entry index and sets *out_reveal when the active branch was revealed. */
static int toc_prepare_rows(App *a, Book *b, bool *out_reveal) {
    UiState *u = &a->ui;
    if (out_reveal) *out_reveal = false;
    if (!b || b->ntoc <= 0) { u->toc_nrows = 0; return -1; }
    toc_ensure_capacity(u, b->ntoc);
    if (u->toc_book != b) {
        u->toc_book = b;
        u->toc_last_active = -1;
        for (int i = 0; i < b->ntoc; i++) u->toc_collapsed[i] = toc_node_has_child(b, i) ? 1 : 0;
        u->sb_scroll[0] = 0;
    }
    int active = toc_active_index(a);
    if (active >= 0 && active != u->toc_last_active) {
        u->toc_last_active = active;
        int p = toc_node_parent(b, active);
        while (p >= 0) {
            u->toc_collapsed[p] = 0;
            p = toc_node_parent(b, p);
        }
        if (out_reveal) *out_reveal = true;
    }
    int stack[64];
    int sp = 0;
    u->toc_nrows = 0;
    for (int i = 0; i < b->ntoc; i++) {
        int d = b->toc[i].depth;
        if (d < 0) d = 0;
        while (sp > 0) {
            int td = b->toc[stack[sp - 1]].depth;
            if (td < 0) td = 0;
            if (td < d) break;
            sp--;
        }
        bool hidden = false;
        for (int k = 0; k < sp; k++) {
            if (u->toc_collapsed[stack[k]]) { hidden = true; break; }
        }
        if (!hidden) u->toc_rows[u->toc_nrows++] = i;
        if (sp < 64) stack[sp++] = i;
    }
    return active;
}

static wchar_t lc_w(wchar_t c) {
    if (c >= L'A' && c <= L'Z') return (wchar_t)(c + 32);
    return c;
}

static int find_ci_w(const wchar_t *hay, int hlen, const wchar_t *ndl, int nlen) {
    if (!hay || !ndl || nlen <= 0 || hlen < nlen) return -1;
    for (int i = 0; i + nlen <= hlen; i++) {
        int k = 0;
        while (k < nlen && lc_w(hay[i + k]) == lc_w(ndl[k])) k++;
        if (k == nlen) return i;
    }
    return -1;
}

static void draw_sidebar(App *a, float W, float H) {
    UiState *u = &a->ui;
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b) return;
    float sw = SIDEBAR_W;
    RectF sb = rect_make(0, TOPBAR_H, sw, H - TOPBAR_H);
    gfx_fill_vgradient(&a->gfx, sb, mixc(a->pal.panel, a->pal.bg, 0.22f), a->pal.panel);
    gfx_fill_rect(&a->gfx, rect_make(sw - 1.0f, TOPBAR_H, 1.0f, H - TOPBAR_H), a->pal.border);

    /* book header */
    float hy = TOPBAR_H + 14.0f;
    RectF cr = rect_make(16, hy, 56, 80);
    draw_cover(a, b, cr, 6.0f);
    gfx_stroke_rrect(&a->gfx, cr, 6.0f, color_alpha(a->pal.fg, 0.10f), 1.0f);
    float tx = 84, tw = sw - tx - 14;
    ui_text(a, b->title ? b->title : L"未命名", rect_make(tx, hy - 2, tw, 40), 15.0f, GFX_WEIGHT_SEMIBOLD,
            a->pal.fg, GFX_ALIGN_LEFT, GFX_VALIGN_TOP, 1, 1);
    ui_text(a, (b->author && b->author[0]) ? b->author : L"未知作者", rect_make(tx, hy + 40, tw, 18), 12.5f,
            GFX_WEIGHT_NORMAL, a->pal.fg_muted, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
    wchar_t meta[80], fw[24];
    fmt_book_format(b, fw, 24);
    int pct = (int)(b->progress * 100.0 + 0.5);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    _snwprintf(meta, 80, L"已读 %d%% · %ls", pct, fw[0] ? fw : L"BOOK");
    meta[79] = 0;
    ui_text(a, meta, rect_make(tx, hy + 60, tw, 18), 11.5f, GFX_WEIGHT_NORMAL, a->pal.fg_faint, GFX_ALIGN_LEFT,
            GFX_VALIGN_MIDDLE, 0, 0);
    float prog = (float)b->progress;
    if (prog < 0) prog = 0;
    if (prog > 1) prog = 1;
    gfx_fill_rrect(&a->gfx, rect_make(tx, hy + 86, tw, 3), 1.5f, a->pal.panel_alt);
    if (prog > 0.01f) gfx_fill_rrect(&a->gfx, rect_make(tx, hy + 86, tw * prog, 3), 1.5f, a->pal.primary);

    /* tabs */
    float tabs_y = TOPBAR_H + 104.0f;
    float tabs_h = 38.0f;
    float tab_w = (sw - 20.0f) / 4.0f;
    const wchar_t *tab_names[4] = {L"目录", L"搜索", L"标注", L"书签"};
    int64_t now = now_ms();
    if (u->sb_tab_drawn != u->sidebar_tab) {
        u->sb_tab_from = u->sb_tab_drawn;
        u->sb_tab_drawn = u->sidebar_tab;
        u->sb_tab_ms = now;
    }
    float tab_t = ease_out_cubic(anim_progress(now, u->sb_tab_ms, 190.0f));
    float tab_pos = (float)u->sb_tab_from + ((float)u->sidebar_tab - (float)u->sb_tab_from) * tab_t;
    gfx_fill_rrect(&a->gfx, rect_make(10 + tab_pos * tab_w + 6, tabs_y + 4, tab_w - 12, tabs_h - 8), 9.0f,
                   with_alpha(a->pal.accent_soft, 0.72f));
    for (int i = 0; i < 4; i++) {
        RectF tr = rect_make(10 + i * tab_w, tabs_y, tab_w, tabs_h);
        bool sel = u->sidebar_tab == i;
        if (!sel) {
            Color hf = hover_fill(a, rect_inset(tr, 3), HIT_SIDEBAR_TAB, i);
            if (hf.a > 0.01f) gfx_fill_rrect(&a->gfx, rect_inset(tr, 3), 8.0f, hf);
        }
        ui_text(a, tab_names[i], tr, 13.5f, sel ? GFX_WEIGHT_SEMIBOLD : GFX_WEIGHT_NORMAL,
                sel ? a->pal.primary : a->pal.fg_muted, GFX_ALIGN_CENTER, GFX_VALIGN_MIDDLE, 0, 0);
        ui_hit(a, HIT_SIDEBAR_TAB, tr, i, 0, HF_HAND);
    }
    gfx_fill_rect(&a->gfx, rect_make(12, tabs_y + tabs_h + 4, sw - 24, 1), a->pal.border);

    float cx = 12.0f, cy = tabs_y + tabs_h + 14.0f;
    float cw = sw - 24.0f - 10.0f;
    float ch = H - cy - 14.0f;
    if (ch < 40.0f) ch = 40.0f;
    int tab = u->sidebar_tab;

    if (tab == 0) {
        /* TOC: collapsible tree (parent entries have a chevron; click toggles + jumps) */
        float row_h = 34.0f;
        bool has_parents = false;
        for (int i = 0; i < b->ntoc; i++) {
            if (toc_node_has_child(b, i)) { has_parents = true; break; }
        }
        if (b->ntoc == 0) {
            u->sb_view_h = ch;
            u->sb_content_h = 0;
            ui_text(a, L"本书没有目录信息", rect_make(cx, cy + 30, cw, 24), 13.0f, GFX_WEIGHT_NORMAL,
                    a->pal.fg_muted, GFX_ALIGN_CENTER, GFX_VALIGN_MIDDLE, 0, 0);
            return;
        }
        float head_h = has_parents ? 30.0f : 0.0f;
        float list_y = cy + head_h;
        float list_h = ch - head_h;
        if (list_h < 40.0f) list_h = 40.0f;
        bool reveal = false;
        int active = toc_prepare_rows(a, b, &reveal);
        float content_h = u->toc_nrows * row_h + 6.0f;
        float maxs = content_h - list_h;
        if (maxs < 0) maxs = 0;
        if (u->sb_scroll[0] > maxs) u->sb_scroll[0] = maxs;
        if (u->sb_scroll[0] < 0) u->sb_scroll[0] = 0;
        if (reveal && active >= 0) {
            for (int r = 0; r < u->toc_nrows; r++) {
                if (u->toc_rows[r] == active) {
                    float want = r * row_h - list_h * 0.42f;
                    if (want < 0) want = 0;
                    if (want > maxs) want = maxs;
                    u->sb_scroll[0] = want;
                    break;
                }
            }
        }
        u->sb_view_h = list_h;
        u->sb_content_h = content_h;
        if (has_parents) {
            wchar_t info[64];
            _snwprintf(info, 64, L"共 %d 项 · 父级可折叠", b->ntoc);
            info[63] = 0;
            ui_text(a, info, rect_make(cx + 4, cy, cw - 66, 26), 10.8f, GFX_WEIGHT_NORMAL, a->pal.fg_faint,
                    GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
            bool any_open = false;
            for (int i = 0; i < b->ntoc; i++) {
                if (toc_node_has_child(b, i) && !u->toc_collapsed[i]) { any_open = true; break; }
            }
            RectF btn = rect_make(cx + cw - 62, cy + 2, 62, 23);
            Color hf = hover_fill(a, btn, HIT_TOC_COLLAPSE_ALL, 0);
            gfx_fill_rrect(&a->gfx, btn, 7.0f, mixc(a->pal.panel_alt, a->pal.hover, 0.35f));
            if (hf.a > 0.01f) gfx_fill_rrect(&a->gfx, btn, 7.0f, hf);
            ui_text(a, any_open ? L"全部折叠" : L"全部展开", btn, 10.8f, GFX_WEIGHT_MEDIUM, a->pal.fg_muted,
                    GFX_ALIGN_CENTER, GFX_VALIGN_MIDDLE, 0, 0);
            ui_hit(a, HIT_TOC_COLLAPSE_ALL, btn, 0, 0, HF_HAND);
        }
        float scroll = u->sb_scroll[0];
        int i0 = (int)(scroll / row_h);
        int i1 = (int)((scroll + list_h) / row_h) + 1;
        if (i1 > u->toc_nrows) i1 = u->toc_nrows;
        gfx_push_clip(&a->gfx, rect_make(cx - 2, list_y, sw - 20.0f, list_h));
        for (int r = i0; r < i1; r++) {
            int i = u->toc_rows[r];
            TocEntry *te = &b->toc[i];
            float iy = list_y + r * row_h - scroll;
            RectF rr = rect_make(cx, iy, cw, row_h - 2.0f);
            bool act = (i == active);
            bool parent = toc_node_has_child(b, i);
            bool open = parent && !u->toc_collapsed[i];
            if (act) gfx_fill_rrect(&a->gfx, rr, 8.0f, a->pal.accent_soft);
            else {
                Color hf = hover_fill(a, rr, HIT_TOC_ENTRY, i);
                if (hf.a > 0.01f) gfx_fill_rrect(&a->gfx, rr, 8.0f, hf);
            }
            int depth = te->depth;
            if (depth < 0) depth = 0;
            if (depth > 6) depth = 6;
            float ind = rr.x + 8.0f + depth * 13.0f;
            if (parent) {
                icon_draw(&a->gfx, open ? ICON_CHEV_DOWN : ICON_CHEV_RIGHT,
                          rect_make(ind, rr.y + (rr.h - 14.0f) * 0.5f, 14, 14),
                          act ? a->pal.primary : a->pal.fg_muted, 1.55f);
            }
            float textx = ind + 18.0f;
            float textw = rr.x + rr.w - textx - 6.0f;
            if (textw < 30.0f) textw = 30.0f;
            const wchar_t *tt = te->title ? te->title : L"未命名";
            int weight = act ? GFX_WEIGHT_SEMIBOLD : (parent || depth == 0 ? GFX_WEIGHT_MEDIUM : GFX_WEIGHT_NORMAL);
            ui_text(a, tt, rect_make(textx, rr.y, textw, rr.h), 13.2f, weight,
                    act ? a->pal.primary : a->pal.fg, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
            RectF hit = rect_clip_y(rr, list_y, list_y + list_h);
            if (hit.h > 4.0f) ui_hit(a, HIT_TOC_ENTRY, hit, i, 0, HF_HAND);
        }
        gfx_pop_clip(&a->gfx);
        draw_scrollbar(a, 1, sw - 10, list_y, list_h, content_h, list_h, scroll);
    } else if (tab == 1) {
        /* Search */
        bool focused = (u->edit_focus == EDIT_READER_SEARCH || u->want_focus_edit == EDIT_READER_SEARCH);
        RectF box = rect_make(cx, cy, sw - 24.0f, 40.0f);
        ui_draw_search_box(a, box, focused, L"搜索全书内容…", r->query[0] == 0);
        ui_register_edit_rect(a, EDIT_READER_SEARCH, rect_make(box.x + 38, box.y + 8, box.w - 82, box.h - 16));
        ui_hit(a, HIT_SIDEBAR_SEARCH_BOX, box, 0, 0, HF_IBEAM);
        if (r->query[0]) {
            RectF clr = rect_make(box.x + box.w - 34, box.y + 7, 26, 26);
            if (ui_is_hover(a, HIT_SIDEBAR_CLEAR, 0)) gfx_fill_circle(&a->gfx, clr.x + 13, clr.y + 13, 12.0f, a->pal.hover);
            icon_draw(&a->gfx, ICON_CLOSE, rect_make(clr.x + 7, clr.y + 7, 12, 12), a->pal.fg_muted, 1.6f);
            ui_hit(a, HIT_SIDEBAR_CLEAR, clr, 0, 0, HF_HAND);
        }
        float ly = cy + 50.0f;
        if (r->query[0] && r->nresults > 0) {
            wchar_t cnt[96];
            if (r->nresults >= 200) _snwprintf(cnt, 96, L"已列出前 200 处匹配");
            else _snwprintf(cnt, 96, L"找到 %d 处匹配", r->nresults);
            cnt[95] = 0;
            ui_text(a, cnt, rect_make(cx + 4, ly - 2, cw - 4, 22), 11.2f, GFX_WEIGHT_MEDIUM, a->pal.primary,
                    GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
            ly += 24.0f;
        } else if (r->query[0] && r->nresults == 0) {
            ly += 24.0f;
        }
        float lh = cy + ch - ly;
        if (lh < 30.0f) lh = 30.0f;
        float row_h = 68.0f;
        float content_h = r->nresults * row_h + 6.0f;
        float maxs = content_h - lh;
        if (maxs < 0) maxs = 0;
        if (u->sb_scroll[1] > maxs) u->sb_scroll[1] = maxs;
        if (u->sb_scroll[1] < 0) u->sb_scroll[1] = 0;
        u->sb_view_h = lh;
        u->sb_content_h = content_h;
        if (r->query[0] == 0) {
            ui_text(a, L"输入关键词，搜索全书内容", rect_make(cx, ly + 26, cw, 24), 13.0f, GFX_WEIGHT_NORMAL,
                    a->pal.fg_muted, GFX_ALIGN_CENTER, GFX_VALIGN_MIDDLE, 0, 0);
        } else if (r->nresults == 0) {
            ui_text(a, L"没有找到匹配的内容", rect_make(cx, ly + 26, cw, 24), 13.0f, GFX_WEIGHT_NORMAL,
                    a->pal.fg_muted, GFX_ALIGN_CENTER, GFX_VALIGN_MIDDLE, 0, 0);
        } else {
            float scroll = u->sb_scroll[1];
            int i0 = (int)(scroll / row_h);
            int i1 = (int)((scroll + lh) / row_h) + 1;
            if (i1 > r->nresults) i1 = r->nresults;
            int qlen = (int)wcslen(r->query);
            if (qlen > 110) qlen = 110;
            gfx_push_clip(&a->gfx, rect_make(0, ly, sw - 1, lh));
            for (int i = i0; i < i1; i++) {
                SearchResult *sr = &r->results[i];
                float iy = ly + i * row_h - scroll;
                RectF rr = rect_make(cx, iy, cw, row_h - 6.0f);
                bool act = (sr->chapter == r->search_hl_chapter && sr->off == r->search_hl_start);
                if (act) gfx_fill_rrect(&a->gfx, rr, 10.0f, a->pal.accent_soft);
                else {
                    Color hf = hover_fill(a, rr, HIT_SEARCH_RESULT, i);
                    if (hf.a > 0.01f) gfx_fill_rrect(&a->gfx, rr, 10.0f, hf);
                }
                if (!act) gfx_stroke_rrect(&a->gfx, rect_make(rr.x + 0.5f, rr.y + 0.5f, rr.w - 1, rr.h - 1), 10.0f,
                                           color_alpha(a->pal.border, 0.6f), 1.0f);
                float tx = rr.x + 10.0f, tw = rr.w - 20.0f;
                wchar_t cl[96];
                chapter_label(b, sr->chapter, cl, 96);
                ui_text(a, cl, rect_make(tx, rr.y + 5, tw, 16), 11.0f, GFX_WEIGHT_SEMIBOLD,
                        act ? a->pal.primary : a->pal.fg_muted, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
                const wchar_t *snip = sr->snippet;
                int slen = (int)wcslen(snip);
                int m = (qlen > 0) ? find_ci_w(snip, slen, r->query, qlen) : -1;
                if (m < 0) {
                    ui_text(a, snip, rect_make(tx, rr.y + 22, tw, 36), 12.5f, GFX_WEIGHT_NORMAL, a->pal.fg,
                            GFX_ALIGN_LEFT, GFX_VALIGN_TOP, 1, 1);
                } else {
                    if (m > 0) {
                        wchar_t pre[128];
                        int pn = m > 110 ? 110 : m;
                        wmemcpy(pre, snip, (size_t)pn);
                        pre[pn] = 0;
                        ui_text(a, pre, rect_make(tx, rr.y + 22, tw, 15), 11.5f, GFX_WEIGHT_NORMAL, a->pal.fg_muted,
                                GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
                    }
                    float l2y = rr.y + 39.0f;
                    float kw_nat = ui_text_w(a, r->query, 12.5f, GFX_WEIGHT_SEMIBOLD, 2000.0f);
                    float kw_w = kw_nat;
                    if (kw_w > tw - 12.0f) kw_w = tw - 12.0f;
                    if (kw_w < 8.0f) kw_w = 8.0f;
                    RectF pill = rect_make(tx - 2.0f, l2y + 0.5f, kw_w + 10.0f, 18.0f);
                    gfx_fill_rrect(&a->gfx, pill, 6.0f, a->pal.primary);
                    wchar_t kw[128];
                    wmemcpy(kw, r->query, (size_t)qlen);
                    kw[qlen] = 0;
                    ui_text(a, kw, rect_make(tx + 3.0f, l2y, kw_w + 2.0f, 19.0f), 12.5f, GFX_WEIGHT_SEMIBOLD,
                            contrast_on(a->pal.primary), GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
                    float sx = tx + kw_w + 12.0f;
                    if (sx < tx + tw - 8.0f && m + qlen < slen) {
                        ui_text(a, snip + m + qlen, rect_make(sx, l2y, tx + tw - sx, 19.0f), 12.5f,
                                GFX_WEIGHT_NORMAL, a->pal.fg, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
                    }
                }
                RectF hit = rect_clip_y(rr, ly, ly + lh);
                if (hit.h > 4.0f) ui_hit(a, HIT_SEARCH_RESULT, hit, i, 0, HF_HAND);
            }
            gfx_pop_clip(&a->gfx);
            draw_scrollbar(a, 2, sw - 10, ly, lh, content_h, lh, scroll);
        }
    } else if (tab == 2) {
        /* Annotations */
        float row_h = 80.0f;
        float content_h = b->nanns * row_h + 6.0f;
        float maxs = content_h - ch;
        if (maxs < 0) maxs = 0;
        if (u->sb_scroll[2] > maxs) u->sb_scroll[2] = maxs;
        if (u->sb_scroll[2] < 0) u->sb_scroll[2] = 0;
        u->sb_view_h = ch;
        u->sb_content_h = content_h;
        if (b->nanns == 0) {
            ui_text(a, L"还没有标注。\n拖选正文文字即可添加高亮或笔记。", rect_make(cx + 10, cy + 24, cw - 20, 60), 13.0f,
                    GFX_WEIGHT_NORMAL, a->pal.fg_muted, GFX_ALIGN_CENTER, GFX_VALIGN_TOP, 1, 0);
        } else {
            float scroll = u->sb_scroll[2];
            int i0 = (int)(scroll / row_h);
            int i1 = (int)((scroll + ch) / row_h) + 1;
            if (i1 > b->nanns) i1 = b->nanns;
            gfx_push_clip(&a->gfx, rect_make(0, cy, sw - 1, ch));
            for (int i = i0; i < i1; i++) {
                Annotation *an = &b->anns[i];
                float iy = cy + i * row_h - scroll;
                RectF rr = rect_make(cx, iy, cw, row_h - 6.0f);
                bool sel = an->id == r->selected_ann_id;
                if (sel) gfx_fill_rrect(&a->gfx, rr, 10.0f, a->pal.accent_soft);
                else {
                    Color hf = hover_fill(a, rr, HIT_ANNO_ENTRY, an->id);
                    if (hf.a > 0.01f) gfx_fill_rrect(&a->gfx, rr, 10.0f, hf);
                }
                Color hc = color_opaque(highlight_color(an->color, a->pal.dark, false));
                gfx_fill_rrect(&a->gfx, rect_make(rr.x + 6, rr.y + 10, 4, rr.h - 20), 2.0f, hc);
                ui_text(a, an->quote ? an->quote : L"", rect_make(rr.x + 20, rr.y + 6, rr.w - 30, 38), 12.5f,
                        GFX_WEIGHT_NORMAL, a->pal.fg, GFX_ALIGN_LEFT, GFX_VALIGN_TOP, 1, 1);
                wchar_t cl[96];
                chapter_label(b, an->chapter, cl, 96);
                ui_text(a, cl, rect_make(rr.x + 20, rr.y + 46, rr.w - 90, 18), 11.0f, GFX_WEIGHT_NORMAL,
                        a->pal.fg_muted, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
                if (an->note && an->note[0]) {
                    icon_draw(&a->gfx, ICON_NOTE, rect_make(rr.x + rr.w - 54, rr.y + 46, 13, 13), a->pal.primary, 1.6f);
                    ui_text(a, L"笔记", rect_make(rr.x + rr.w - 38, rr.y + 44, 32, 18), 11.0f, GFX_WEIGHT_MEDIUM,
                            a->pal.primary, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 0);
                }
                RectF hit = rect_clip_y(rr, cy, cy + ch);
                if (hit.h > 4.0f) ui_hit(a, HIT_ANNO_ENTRY, hit, an->id, 0, HF_HAND);
            }
            gfx_pop_clip(&a->gfx);
            draw_scrollbar(a, 3, sw - 10, cy, ch, content_h, ch, scroll);
        }
    } else {
        /* Bookmarks */
        float row_h = 82.0f;
        float content_h = b->nbms * row_h + 6.0f;
        float maxs = content_h - ch;
        if (maxs < 0) maxs = 0;
        if (u->sb_scroll[3] > maxs) u->sb_scroll[3] = maxs;
        if (u->sb_scroll[3] < 0) u->sb_scroll[3] = 0;
        u->sb_view_h = ch;
        u->sb_content_h = content_h;
        if (b->nbms == 0) {
            ui_text(a, L"还没有书签。\n按 Ctrl+D 可为当前位置添加书签。", rect_make(cx + 10, cy + 24, cw - 20, 60), 13.0f,
                    GFX_WEIGHT_NORMAL, a->pal.fg_muted, GFX_ALIGN_CENTER, GFX_VALIGN_TOP, 1, 0);
        } else {
            float scroll = u->sb_scroll[3];
            int i0 = (int)(scroll / row_h);
            int i1 = (int)((scroll + ch) / row_h) + 1;
            if (i1 > b->nbms) i1 = b->nbms;
            gfx_push_clip(&a->gfx, rect_make(0, cy, sw - 1, ch));
            for (int i = i0; i < i1; i++) {
                Bookmark *bm = &b->bms[i];
                float iy = cy + i * row_h - scroll;
                RectF rr = rect_make(cx, iy, cw, row_h - 6.0f);
                bool hov = ui_is_hover(a, HIT_BKM_ENTRY, bm->id);
                if (hov) gfx_fill_rrect(&a->gfx, rr, 10.0f, a->pal.hover);
                icon_draw(&a->gfx, ICON_BOOKMARK_FILL, rect_make(rr.x + 8, rr.y + 11, 15, 15), a->pal.primary, 1.7f);
                ui_text(a, bm->quote ? bm->quote : L"", rect_make(rr.x + 32, rr.y + 8, rr.w - 42, 40), 12.5f,
                        GFX_WEIGHT_NORMAL, a->pal.fg, GFX_ALIGN_LEFT, GFX_VALIGN_TOP, 1, 1);
                wchar_t cl[96], rel[32], meta[160];
                chapter_label(b, bm->chapter, cl, 96);
                format_relative_time(rel, 32, bm->created);
                _snwprintf(meta, 160, L"%ls · %ls", cl, rel);
                meta[159] = 0;
                ui_text(a, meta, rect_make(rr.x + 32, rr.y + 52, rr.w - 42, 18), 11.0f, GFX_WEIGHT_NORMAL,
                        a->pal.fg_muted, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
                RectF hit = rect_clip_y(rr, cy, cy + ch);
                if (hit.h > 4.0f) ui_hit(a, HIT_BKM_ENTRY, hit, bm->id, 0, HF_HAND);
            }
            gfx_pop_clip(&a->gfx);
            draw_scrollbar(a, 4, sw - 10, cy, ch, content_h, ch, scroll);
        }
    }
}

/* ================= reader main area ================= */
static bool reader_can_prev(App *a) {
    Reader *r = &a->reader;
    if (!r->book || !r->layout_ready) return false;
    if (r->scroll) return r->scroll_y > 1.0f || r->chapter > 0;
    return r->page > 0 || r->chapter > 0;
}
static bool reader_can_next(App *a) {
    Reader *r = &a->reader;
    if (!r->book || !r->layout_ready) return false;
    int cp, cpages;
    reader_page_info(a, NULL, NULL, NULL, &cp, &cpages);
    if (r->scroll) return r->scroll_y < reader_scroll_max(a) - 1.0f || r->chapter + 1 < r->book->nchapters;
    return r->page + 1 < cpages || r->chapter + 1 < r->book->nchapters;
}

static void draw_reader_arrows(App *a, float vx, float vy, float vw, float vh) {
    UiState *u = &a->ui;
    Reader *r = &a->reader;
    if (!r->book || !r->layout_ready) return;
    if (r->sel_active && r->sel_dragging) return;
    float cy = vy + (vh - 58.0f) * 0.5f;
    bool near_l = u->mouse_x > vx && u->mouse_x < vx + 72.0f && u->mouse_y > vy && u->mouse_y < vy + vh - 44.0f;
    bool near_r = u->mouse_x < vx + vw && u->mouse_x > vx + vw - 72.0f && u->mouse_y > vy && u->mouse_y < vy + vh - 44.0f;
    if (near_l && reader_can_prev(a)) {
        RectF btn = rect_make(vx + 12, cy - 24, 44, 44);
        bool hov = ui_is_hover(a, HIT_PAGE_PREV, 0);
        gfx_fill_circle(&a->gfx, btn.x + 22, btn.y + 22, 20.0f, hov ? a->pal.panel_alt : color_alpha(a->pal.panel_alt, 0.88f));
        gfx_stroke_circle(&a->gfx, btn.x + 22, btn.y + 22, 20.0f, a->pal.border, 1.0f);
        icon_draw(&a->gfx, ICON_CHEV_LEFT, rect_make(btn.x + 10, btn.y + 10, 24, 24), hov ? a->pal.fg : a->pal.fg_muted, 2.0f);
        ui_hit(a, HIT_PAGE_PREV, btn, 0, 0, HF_HAND);
    }
    if (near_r && reader_can_next(a)) {
        RectF btn = rect_make(vx + vw - 56, cy - 24, 44, 44);
        bool hov = ui_is_hover(a, HIT_PAGE_NEXT, 0);
        gfx_fill_circle(&a->gfx, btn.x + 22, btn.y + 22, 20.0f, hov ? a->pal.panel_alt : color_alpha(a->pal.panel_alt, 0.88f));
        gfx_stroke_circle(&a->gfx, btn.x + 22, btn.y + 22, 20.0f, a->pal.border, 1.0f);
        icon_draw(&a->gfx, ICON_CHEV_RIGHT, rect_make(btn.x + 10, btn.y + 10, 24, 24), hov ? a->pal.fg : a->pal.fg_muted, 2.0f);
        ui_hit(a, HIT_PAGE_NEXT, btn, 0, 0, HF_HAND);
    }
}

static void draw_reader_footer(App *a, float vx, float vy, float vw, float vh) {
    UiState *u = &a->ui;
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b) return;
    int gp = 1, tp = 1, cp = 1, cpages = 1;
    double prog = 0;
    reader_page_info(a, &gp, &tp, &prog, &cp, &cpages);
    float base_y = vy + vh - 42.0f;
    wchar_t left[64];
    if (r->scroll) {
        int pct = 0;
        float maxs = reader_scroll_max(a);
        if (maxs > 1.0f) pct = (int)(r->scroll_y * 100.0f / maxs + 0.5f);
        if (r->scroll_y >= maxs - 1.0f) pct = 100;
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        _snwprintf(left, 64, L"本章 %d%% · 滚动视图", pct);
    } else {
        _snwprintf(left, 64, L"本章 %d / %d 页", cp, cpages);
    }
    left[63] = 0;
    ui_text(a, left, rect_make(vx + 28, base_y, 240, 20), 12.0f, GFX_WEIGHT_NORMAL, a->pal.fg_muted,
            GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 0);
    wchar_t right[96];
    int pct = (int)(prog * 100.0 + 0.5);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    if (b->is_comic) _snwprintf(right, 96, L"第 %d / %d 页", gp, tp);
    else _snwprintf(right, 96, L"全书 %d%% · 第 %d / 约 %d 页", pct, gp, tp);
    right[95] = 0;
    ui_text(a, right, rect_make(vx + vw - 28 - 320, base_y, 320, 20), 12.0f, GFX_WEIGHT_NORMAL, a->pal.fg_muted,
            GFX_ALIGN_RIGHT, GFX_VALIGN_MIDDLE, 0, 0);

    RectF track = rect_make(vx + 28, base_y + 26, vw - 56, 3.0f);
    RectF seek = rect_make(vx + 18, base_y + 16, vw - 36, 24);
    u->seek_rect = seek;
    bool hov = ui_is_hover(a, HIT_SEEK, 0) || u->seek_dragging;
    gfx_fill_rrect(&a->gfx, track, 1.5f, color_alpha(a->pal.fg, hov ? 0.20f : 0.12f));
    float p = (float)prog;
    if (p < 0) p = 0;
    if (p > 1) p = 1;
    if (p > 0.002f) {
        float fw = track.w * p;
        if (fw < 3) fw = 3;
        gfx_fill_rrect(&a->gfx, rect_make(track.x, track.y - (hov ? 0.5f : 0), fw, hov ? 4.0f : 3.0f), 2.0f,
                       a->pal.primary);
        if (hov) gfx_fill_circle(&a->gfx, track.x + fw, track.y + 1.5f, 5.0f, a->pal.primary);
    }
    ui_hit(a, HIT_SEEK, seek, 0, 0, HF_HAND);
}

static void draw_reader_toolbar(App *a, float vx, float vy, float vw, float vh) {
    UiState *u = &a->ui;
    Reader *r = &a->reader;
    if (!r->book || !r->layout_ready) return;
    if (!r->sel_active || r->sel_dragging || r->sel_end <= r->sel_start || r->sel_chapter != r->chapter) return;
    RectF sr;
    if (!reader_selection_rect(a, &sr)) return;
    bool has_ann = r->selected_ann_id > 0;
    int nbtn = has_ann ? 3 : 2;
    float colors_w = 5 * 28.0f;
    float tw = 12 + colors_w + 8 + 1 + 8 + nbtn * 34.0f + 4 + 10.0f;
    float th = 42.0f;
    float tx = sr.x + (sr.w - tw) * 0.5f;
    if (tx < vx + 10) tx = vx + 10;
    if (tx + tw > vx + vw - 10) tx = vx + vw - 10 - tw;
    float ty = sr.y - th - 12.0f;
    if (ty < vy + 8) ty = sr.y + sr.h + 12.0f;
    if (ty > vy + vh - th - 48.0f) ty = vy + vh - th - 48.0f;
    if (ty < vy + 6) ty = vy + 6;
    RectF bar = rect_make(tx, ty, tw, th);
    gfx_fill_rrect(&a->gfx, rect_make(tx, ty + 3, tw, th), 14.0f, color_alpha(a->pal.shadow, 0.35f));
    gfx_fill_rrect(&a->gfx, bar, 14.0f, mixc(a->pal.bg, a->pal.fg, a->pal.dark ? 0.16f : 0.085f));
    gfx_stroke_rrect(&a->gfx, bar, 14.0f, a->pal.border, 1.0f);

    Annotation *sel_an = NULL;
    if (has_ann) sel_an = book_find_annotation(r->book, r->selected_ann_id);
    float x = tx + 12.0f, cyy = ty + th * 0.5f;
    for (int c = 0; c < MAX_HIGHLIGHTS; c++) {
        RectF ir = rect_make(x, ty + 4, 28, th - 8);
        float ccx = ir.x + 14, ccy = ty + th * 0.5f;
        bool hov = ui_is_hover(a, HIT_TOOL_HL, c);
        if (hov) gfx_fill_circle(&a->gfx, ccx, ccy, 13.0f, a->pal.hover);
        Color hc = color_opaque(highlight_color(c, a->pal.dark, false));
        gfx_fill_circle(&a->gfx, ccx, ccy, 8.5f, hc);
        gfx_stroke_circle(&a->gfx, ccx, ccy, 8.5f, color_alpha(a->pal.fg, 0.18f), 1.0f);
        if (sel_an && sel_an->color == c)
            gfx_stroke_circle(&a->gfx, ccx, ccy, 11.5f, a->pal.primary, 2.0f);
        ui_hit(a, HIT_TOOL_HL, ir, c, 0, HF_HAND);
        x += 28.0f;
    }
    x += 8.0f;
    gfx_fill_rect(&a->gfx, rect_make(x, ty + 10, 1, th - 20), a->pal.border);
    x += 9.0f;
    for (int i = 0; i < nbtn; i++) {
        int icon, hid; int param = 0;
        if (i == 0) { icon = ICON_COPY; hid = HIT_TOOL_COPY; }
        else if (i == 1) { icon = ICON_NOTE; hid = HIT_TOOL_NOTE; }
        else { icon = ICON_TRASH; hid = HIT_TOOL_DELETE; }
        RectF br = rect_make(x, ty + 4, 34, th - 8);
        bool hov = ui_is_hover(a, hid, param);
        if (hov) gfx_fill_rrect(&a->gfx, br, 8.0f, a->pal.hover);
        Color ic = hov ? a->pal.fg : a->pal.fg_muted;
        if (hid == HIT_TOOL_DELETE && hov) ic = color_hex(0xD93C3C, 1.0f);
        icon_draw(&a->gfx, icon, rect_make(br.x + 8, br.y + 8, 18, 18), ic, 1.7f);
        ui_hit(a, hid, br, param, 0, HF_HAND);
        x += 34.0f;
    }
}

static void draw_reader_view(App *a, float W, float H) {
    UiState *u = &a->ui;
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b) return;

    gfx_fill_vgradient(&a->gfx, rect_make(0, 0, W, TOPBAR_H), mixc(a->pal.bg, a->pal.panel, 0.55f), a->pal.bg);
    gfx_fill_rect(&a->gfx, rect_make(0, TOPBAR_H - 1.0f, W, 1.0f), with_alpha(a->pal.border, 0.75f));

    /* topbar */
    float tby = (TOPBAR_H - 36.0f) * 0.5f;
    draw_icon_btn(a, ICON_BACK, rect_make(12, tby, 36, 36), HIT_BACK_LIB, 0, false, true, true);
    draw_icon_btn(a, ICON_SIDEBAR, rect_make(52, tby, 36, 36), HIT_TOGGLE_SIDEBAR, 0, a->cfg.sidebar_visible, true, true);
    draw_icon_btn(a, ICON_HISTORY, rect_make(92, tby, 36, 36), HIT_HISTORY_BACK, 0, false, r->nhist > 0, true);

    float rx = W - 138.0f - 8.0f - 156.0f;
    if (rx < 136.0f) rx = 136.0f;
    bool search_act = a->cfg.sidebar_visible && W > 900.0f && u->sidebar_tab == 1;
    draw_icon_btn(a, ICON_SEARCH, rect_make(rx, tby, 36, 36), HIT_READER_SEARCH_BTN, 0, search_act, true, true);
    bool bm = book_is_bookmarked_at(b, r->chapter, r->off, 40);
    draw_icon_btn(a, bm ? ICON_BOOKMARK_FILL : ICON_BOOKMARK, rect_make(rx + 40, tby, 36, 36), HIT_BOOKMARK_BTN, 0,
                  bm, true, true);
    /* Aa settings button */
    {
        RectF ar = rect_make(rx + 80, tby, 36, 36);
        float at = (u->modal == MODAL_SETTINGS) ? 1.0f : ui_hover_alpha(a, HIT_SETTINGS_BTN, 0);
        if (at > 0.01f) {
            Color ac = u->modal == MODAL_SETTINGS ? color_mix(a->pal.accent_soft, a->pal.hover, at * 0.4f)
                                                   : with_alpha(a->pal.hover, at);
            gfx_fill_circle(&a->gfx, ar.x + 18, ar.y + 18, 18.0f, ac);
        }
        bool act = at > 0.4f || u->modal == MODAL_SETTINGS;
        ui_text(a, L"Aa", ar, 14.0f, GFX_WEIGHT_SEMIBOLD, act ? a->pal.primary : a->pal.fg_muted, GFX_ALIGN_CENTER,
                GFX_VALIGN_MIDDLE, 0, 0);
        ui_hit(a, HIT_SETTINGS_BTN, ar, 0, 0, HF_HAND);
    }
    draw_icon_btn(a, ICON_HELP, rect_make(rx + 120, tby, 36, 36), HIT_HELP_BTN, 0, false, true, true);

    /* chapter title */
    wchar_t cl[160];
    chapter_label(b, r->chapter, cl, 160);
    float tx = 140.0f, tw = rx - 140.0f - 16.0f;
    if (tw < 60) tw = 60;
    ui_text(a, cl, rect_make(tx, 0, tw, TOPBAR_H), 14.5f, GFX_WEIGHT_MEDIUM, a->pal.fg, GFX_ALIGN_LEFT,
            GFX_VALIGN_MIDDLE, 0, 1);

    bool sb_vis = a->cfg.sidebar_visible && W > 900.0f;
    int sb_now = sb_vis ? 1 : 0;
    if (u->sidebar_anim_prev != sb_now) {
        u->sidebar_anim_prev = sb_now;
        u->sidebar_anim_ms = now_ms();
    }
    if (sb_vis) {
        float st = ease_out_cubic(anim_progress(now_ms(), u->sidebar_anim_ms, 190.0f));
        if (st < 0.999f) {
            gfx_set_transform(&a->gfx, 1.0f, -(1.0f - st) * 18.0f, 0.0f, 0.0f, 0.0f);
            draw_sidebar(a, W, H);
            gfx_reset_transform(&a->gfx);
        } else {
            draw_sidebar(a, W, H);
        }
    }
    float vx = sb_vis ? SIDEBAR_W : 0.0f;
    float vy = TOPBAR_H;
    float vw = W - vx;
    float vh = H - vy;
    reader_ensure_layout(a, vx, vy, vw, vh);
    reader_draw(a);
    draw_reader_arrows(a, vx, vy, vw, vh);
    draw_reader_footer(a, vx, vy, vw, vh);
    draw_reader_toolbar(a, vx, vy, vw, vh);
    draw_win_controls(a, W);
}

/* ================= modals ================= */
static void draw_panel_base(App *a, RectF p, float radius) {
    gfx_fill_rrect(&a->gfx, rect_make(p.x - 6, p.y + 16, p.w + 12, p.h - 4), radius + 10,
                   color_alpha(a->pal.shadow, 0.16f));
    gfx_fill_rrect(&a->gfx, rect_make(p.x, p.y + 7, p.w, p.h), radius + 2, color_alpha(a->pal.shadow, 0.34f));
    /* D2D linear gradients are rectangular: clip them to the panel's rounded shape. */
    gfx_push_round_clip(&a->gfx, p, radius);
    gfx_fill_vgradient(&a->gfx, p, mixc(a->pal.bg, a->pal.panel, 0.55f), a->pal.bg);
    gfx_pop_round_clip(&a->gfx);
    gfx_stroke_rrect(&a->gfx, rect_make(p.x + 0.5f, p.y + 0.5f, p.w - 1, p.h - 1), radius,
                     mixc(a->pal.border, a->pal.fg, 0.10f), 1.0f);
    ui_hit(a, HIT_NONE, p, 0, 0, HF_NONE);
}

static void draw_close_btn(App *a, float right, float top, int hit_id, int param) {
    RectF br = rect_make(right - 44, top + 12, 32, 32);
    draw_icon_btn(a, ICON_CLOSE, br, hit_id, param, false, true, true);
}

static void draw_settings(App *a, float W, float H) {
    UiState *u = &a->ui;
    float pw = 700.0f, ph = 660.0f;
    if (pw > W - 32) pw = W - 32;
    if (ph > H - 32) ph = H - 32;
    float px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
    RectF panel = rect_make(px, py, pw, ph);
    draw_panel_base(a, panel, 18.0f);

    ui_text(a, L"阅读设置", rect_make(px + 28, py + 14, 220, 34), 18.0f, GFX_WEIGHT_SEMIBOLD, a->pal.fg,
            GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 0);
    const wchar_t *tabs[2] = {L"外观", L"排版"};
    RectF tabr = rect_make(px + (pw - 184) * 0.5f, py + 16, 184, 36);
    draw_segment(a, tabr, tabs, 2, u->settings_tab, HIT_SETTINGS_TAB, 0, 0);
    draw_close_btn(a, px + pw - 2, py + 2, HIT_MODAL_CLOSE, 0);
    gfx_fill_rect(&a->gfx, rect_make(px + 24, py + 64, pw - 48, 1), a->pal.border);

    float x0 = px + 32.0f;
    float cw = pw - 64.0f;
    float y = py + 84.0f;

    if (u->settings_tab == 0) {
        /* mode */
        ui_text(a, L"显示模式", rect_make(x0, y, 200, 36), 14.0f, GFX_WEIGHT_MEDIUM, a->pal.fg, GFX_ALIGN_LEFT,
                GFX_VALIGN_MIDDLE, 0, 0);
        const wchar_t *modes[3] = {L"浅色", L"深色", L"跟随系统"};
        draw_segment(a, rect_make(x0 + cw - 270, y, 270, 36), modes, 3, a->cfg.theme_mode, HIT_MODE_OPTION, 0, 0);
        y += 54.0f;

        ui_text(a, L"阅读主题", rect_make(x0, y, 200, 28), 14.5f, GFX_WEIGHT_SEMIBOLD, a->pal.fg, GFX_ALIGN_LEFT,
                GFX_VALIGN_MIDDLE, 0, 0);
        ui_text(a, L"共 11 套 · 可用 scripts/user.lua 自定义", rect_make(x0 + cw - 320, y, 320, 28), 12.0f,
                GFX_WEIGHT_NORMAL, a->pal.fg_muted, GFX_ALIGN_RIGHT, GFX_VALIGN_MIDDLE, 0, 0);
        y += 34.0f;

        int cols = 3;
        float gap = 14.0f;
        float card_w = (cw - gap * (cols - 1)) / cols;
        float card_h = 90.0f;
        int nt = a->nthemes;
        if (nt > MAX_THEMES) nt = MAX_THEMES;
        for (int i = 0; i < nt; i++) {
            ThemeDef *t = &a->themes[i];
            int row = i / cols, col = i % cols;
            RectF cr = rect_make(x0 + col * (card_w + gap), y + row * (card_h + gap), card_w, card_h);
            if (cr.y + cr.h > py + ph - 24) break;
            bool preview_dark = (a->cfg.theme_mode == 1) || (a->cfg.theme_mode == 2 && a->pal.dark);
            Color bg = preview_dark ? t->dark_bg : t->light_bg;
            Color fg = preview_dark ? t->dark_fg : t->light_fg;
            Color pri = preview_dark ? t->dark_primary : t->light_primary;
            bool active = strcmp(a->cfg.theme, t->id) == 0;
            float hov_t = ui_hover_alpha(a, HIT_THEME_CARD, i);
            if (active) {
                gfx_fill_rrect(&a->gfx, rect_make(cr.x + 2, cr.y + 4, cr.w - 4, cr.h), 13.0f,
                               color_alpha(a->pal.shadow, 0.26f));
            }
            gfx_fill_rrect(&a->gfx, cr, 13.0f, bg);
            Color bcol = active ? a->pal.primary
                                : color_mix(color_alpha(a->pal.fg, 0.14f), pri, 0.72f * hov_t);
            gfx_stroke_rrect(&a->gfx, rect_make(cr.x + 0.5f, cr.y + 0.5f, cr.w - 1, cr.h - 1), 13.0f, bcol,
                             active ? 2.4f : (1.0f + 0.6f * hov_t));
            /* Aa */
            gfx_draw_text(&a->gfx, L"Aa", 2, rect_make(cr.x + 15, cr.y + 8, 70, 36), UIF(a), 23.0f,
                          GFX_WEIGHT_SEMIBOLD, 0, fg, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 0);
            /* faux text lines */
            for (int k = 0; k < 3; k++) {
                float lw = k == 1 ? 34.0f : 46.0f;
                gfx_fill_rrect(&a->gfx, rect_make(cr.x + cr.w - 16 - lw, cr.y + 17 + k * 8.0f, lw, 3.0f), 1.5f,
                               color_alpha(fg, k == 1 ? 0.20f : 0.28f));
            }
            /* accent dot */
            gfx_fill_circle(&a->gfx, cr.x + cr.w - 24, cr.y + cr.h - 22, 5.0f, pri);
            ui_text(a, t->name, rect_make(cr.x + 15, cr.y + cr.h - 34, cr.w - 58, 24), 12.5f, GFX_WEIGHT_MEDIUM,
                    fg, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
            if (active) {
                gfx_fill_circle(&a->gfx, cr.x + cr.w - 22, cr.y + cr.h - 21, 9.5f, a->pal.primary);
                icon_draw(&a->gfx, ICON_CHECK, rect_make(cr.x + cr.w - 29, cr.y + cr.h - 28, 14, 14),
                          contrast_on(a->pal.primary), 2.0f);
            }
            ui_hit(a, HIT_THEME_CARD, cr, i, 0, HF_HAND);
        }
    } else {
        float row_h = 49.0f;
        float ctrl_h = 36.0f;
        float ctrl_w = 280.0f;
        float ry = y;

        /* font row */
        ui_text(a, L"字体", rect_make(x0, ry, 200, ctrl_h), 14.0f, GFX_WEIGHT_MEDIUM, a->pal.fg, GFX_ALIGN_LEFT,
                GFX_VALIGN_MIDDLE, 0, 0);
        RectF fb = rect_make(x0 + cw - ctrl_w, ry, ctrl_w, ctrl_h);
        float fh_t = u->font_drop_open ? 1.0f : ui_hover_alpha(a, HIT_FONT_DROPDOWN, 0);
        gfx_fill_rrect(&a->gfx, fb, 10.0f, mixc(a->pal.panel_alt, a->pal.fg, 0.06f * fh_t));
        gfx_stroke_rrect(&a->gfx, fb, 10.0f, u->font_drop_open ? a->pal.primary
                                    : color_mix(a->pal.border, a->pal.fg_muted, 0.35f * fh_t),
                         u->font_drop_open ? 1.5f : 1.0f);
        ui_text(a, ui_font_display_name(a, a->cfg.font[0] ? a->cfg.font : UIF(a)),
                rect_make(fb.x + 12, fb.y, fb.w - 40, fb.h), 13.5f, GFX_WEIGHT_NORMAL, a->pal.fg,
                GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
        icon_draw(&a->gfx, u->font_drop_open ? ICON_CHEV_UP : ICON_CHEV_DOWN,
                  rect_make(fb.x + fb.w - 26, fb.y + 11, 14, 14), a->pal.fg_muted, 1.7f);
        ui_hit(a, HIT_FONT_DROPDOWN, fb, 0, 0, HF_HAND);
        ry += row_h;

        /* font size */
        wchar_t val[64];
        ui_text(a, L"字号", rect_make(x0, ry, 200, ctrl_h), 14.0f, GFX_WEIGHT_MEDIUM, a->pal.fg, GFX_ALIGN_LEFT,
                GFX_VALIGN_MIDDLE, 0, 0);
        _snwprintf(val, 64, L"%.0f", a->cfg.font_size);
        draw_stepper(a, rect_make(x0 + cw - 190, ry, 190, ctrl_h), val, STEP_FONT_SIZE);
        ry += row_h;

        ui_text(a, L"行距", rect_make(x0, ry, 200, ctrl_h), 14.0f, GFX_WEIGHT_MEDIUM, a->pal.fg, GFX_ALIGN_LEFT,
                GFX_VALIGN_MIDDLE, 0, 0);
        _snwprintf(val, 64, L"%.1f", a->cfg.line_height);
        draw_stepper(a, rect_make(x0 + cw - 190, ry, 190, ctrl_h), val, STEP_LINE_HEIGHT);
        ry += row_h;

        ui_text(a, L"段落间距", rect_make(x0, ry, 200, ctrl_h), 14.0f, GFX_WEIGHT_MEDIUM, a->pal.fg, GFX_ALIGN_LEFT,
                GFX_VALIGN_MIDDLE, 0, 0);
        _snwprintf(val, 64, L"%.2f", a->cfg.para_spacing);
        draw_stepper(a, rect_make(x0 + cw - 190, ry, 190, ctrl_h), val, STEP_PARA_SPACE);
        ry += row_h;

        ui_text(a, L"页边距", rect_make(x0, ry, 200, ctrl_h), 14.0f, GFX_WEIGHT_MEDIUM, a->pal.fg, GFX_ALIGN_LEFT,
                GFX_VALIGN_MIDDLE, 0, 0);
        _snwprintf(val, 64, L"%.0f", a->cfg.margin);
        draw_stepper(a, rect_make(x0 + cw - 190, ry, 190, ctrl_h), val, STEP_MARGIN);
        ry += row_h;

        ui_text(a, L"对齐方式", rect_make(x0, ry, 200, ctrl_h), 14.0f, GFX_WEIGHT_MEDIUM, a->pal.fg, GFX_ALIGN_LEFT,
                GFX_VALIGN_MIDDLE, 0, 0);
        const wchar_t *al[2] = {L"左对齐", L"两端对齐"};
        draw_segment(a, rect_make(x0 + cw - 260, ry, 260, ctrl_h), al, 2, a->cfg.justify ? 1 : 0, HIT_SEG_OPTION,
                     0, 0);
        ry += row_h;

        ui_text(a, L"分栏", rect_make(x0, ry, 200, ctrl_h), 14.0f, GFX_WEIGHT_MEDIUM, a->pal.fg, GFX_ALIGN_LEFT,
                GFX_VALIGN_MIDDLE, 0, 0);
        const wchar_t *cl[3] = {L"自动", L"单栏", L"双栏"};
        int cs = a->cfg.columns;
        if (cs < 0 || cs > 2) cs = 0;
        draw_segment(a, rect_make(x0 + cw - 280, ry, 280, ctrl_h), cl, 3, cs, HIT_SEG_OPTION, 1, 0);
        ry += row_h;

        ui_text(a, L"视图模式", rect_make(x0, ry, 200, ctrl_h), 14.0f, GFX_WEIGHT_MEDIUM, a->pal.fg, GFX_ALIGN_LEFT,
                GFX_VALIGN_MIDDLE, 0, 0);
        const wchar_t *vm[2] = {L"分页", L"滚动"};
        draw_segment(a, rect_make(x0 + cw - 240, ry, 240, ctrl_h), vm, 2, a->cfg.view_mode ? 1 : 0, HIT_SEG_OPTION,
                     2, 0);
        ry += row_h;

        ui_text(a, L"中文首行缩进", rect_make(x0, ry, 240, ctrl_h), 14.0f, GFX_WEIGHT_MEDIUM, a->pal.fg, GFX_ALIGN_LEFT,
                GFX_VALIGN_MIDDLE, 0, 0);
        const wchar_t *ind[2] = {L"关闭", L"缩进两字"};
        draw_segment(a, rect_make(x0 + cw - 220, ry, 220, ctrl_h), ind, 2, a->cfg.first_line_indent ? 1 : 0,
                     HIT_SEG_OPTION, 3, 0);
        ry += row_h;

        ui_text(a, L"提示：修改会立即应用到当前图书，并自动保存。", rect_make(x0, py + ph - 34, cw, 20), 11.5f,
                GFX_WEIGHT_NORMAL, a->pal.fg_faint, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 0);

        if (u->font_drop_open && u->nfonts > 0) {
            ui_hit(a, HIT_POPUP_BG, rect_make(0, 0, W, H), 0, 0, HF_NONE);
            int vis = u->nfonts > FONT_DROP_VISIBLE ? FONT_DROP_VISIBLE : u->nfonts;
            float rh = 36.0f;
            float maxs = (float)(u->nfonts - vis);
            if (u->font_drop_scroll < 0) u->font_drop_scroll = 0;
            if (u->font_drop_scroll > maxs) u->font_drop_scroll = maxs;
            float mw = ctrl_w, mh = vis * rh + 10.0f;
            float mx = fb.x, my = fb.y + fb.h + 6.0f;
            RectF mr = rect_make(mx, my, mw, mh);
            gfx_fill_rrect(&a->gfx, rect_make(mx, my + 4, mw, mh), 12.0f, color_alpha(a->pal.shadow, 0.4f));
            gfx_fill_rrect(&a->gfx, mr, 12.0f, mixc(a->pal.bg, a->pal.fg, a->pal.dark ? 0.10f : 0.04f));
            gfx_stroke_rrect(&a->gfx, mr, 12.0f, a->pal.border, 1.0f);
            gfx_push_clip(&a->gfx, rect_make(mx + 1, my + 3, mw - 2, mh - 6));
            int i0 = (int)u->font_drop_scroll;
            float frac_off = (u->font_drop_scroll - i0) * rh;
            for (int k = i0; k < u->nfonts; k++) {
                float iy = my + 5.0f + (k - i0) * rh - frac_off;
                if (iy > my + mh - 2) break;
                if (iy + rh < my) continue;
                RectF ir = rect_make(mx + 5, iy, mw - 10, rh);
                bool sel = _wcsicmp(a->cfg.font, u->fonts[k]) == 0;
                if (sel) gfx_fill_rrect(&a->gfx, ir, 8.0f, with_alpha(a->pal.accent_soft, 0.70f));
                Color hf = hover_fill(a, ir, HIT_FONT_ITEM, k);
                if (hf.a > 0.01f) gfx_fill_rrect(&a->gfx, ir, 8.0f, hf);
                ui_text(a, u->font_names[k], rect_make(ir.x + 12, ir.y, ir.w - 44, ir.h), 13.5f,
                        sel ? GFX_WEIGHT_SEMIBOLD : GFX_WEIGHT_NORMAL, sel ? a->pal.primary : a->pal.fg,
                        GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
                if (sel) icon_draw(&a->gfx, ICON_CHECK, rect_make(ir.x + ir.w - 26, ir.y + 11, 15, 15), a->pal.primary, 1.9f);
                RectF hitr = ir;
                float vtop = my + 4.0f, vbot = my + mh - 4.0f;
                if (hitr.y < vtop) { hitr.h -= vtop - hitr.y; hitr.y = vtop; }
                if (hitr.y + hitr.h > vbot) hitr.h = vbot - hitr.y;
                if (hitr.h > 2.0f) ui_hit(a, HIT_FONT_ITEM, hitr, k, 0, HF_HAND);
            }
            gfx_pop_clip(&a->gfx);
            if (maxs > 0.5f) draw_scrollbar(a, 5, mx + mw - 8, my + 6, mh - 12, u->nfonts * rh, vis * rh, u->font_drop_scroll * rh);
        }
    }
}

static int help_entry_count(App *a) {
    int n = 0;
    for (int i = 0; i < a->nhotkeys; i++) {
        if (!a->hotkeys[i].desc[0]) continue;
        if (strncmp(a->hotkeys[i].action, "__", 2) == 0) continue;
        n++;
    }
    return n;
}

static void help_help_metrics(App *a, float W, float H, float *pw_out, float *ph_out, float *view_h, float *content_h) {
    float pw = 680.0f, ph = 620.0f;
    if (pw > W - 32) pw = W - 32;
    if (ph > H - 32) ph = H - 32;
    int n = help_entry_count(a);
    int rows = (n + 1) / 2;
    *pw_out = pw;
    *ph_out = ph;
    *view_h = ph - 78.0f - 74.0f;
    *content_h = rows * 31.0f + 8.0f;
}

static void draw_help(App *a, float W, float H) {
    UiState *u = &a->ui;
    float pw, ph, view_h, content_h;
    help_help_metrics(a, W, H, &pw, &ph, &view_h, &content_h);
    float px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
    RectF panel = rect_make(px, py, pw, ph);
    draw_panel_base(a, panel, 18.0f);
    ui_text(a, L"快捷键与操作", rect_make(px + 28, py + 16, 300, 36), 18.0f, GFX_WEIGHT_SEMIBOLD, a->pal.fg,
            GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 0);
    draw_close_btn(a, px + pw - 2, py + 2, HIT_HELP_CLOSE, 0);
    gfx_fill_rect(&a->gfx, rect_make(px + 24, py + 64, pw - 48, 1), a->pal.border);

    float maxs = content_h - view_h;
    if (maxs < 0) maxs = 0;
    if (u->help_scroll > maxs) u->help_scroll = maxs;
    if (u->help_scroll < 0) u->help_scroll = 0;
    float scroll = u->help_scroll;
    float vy = py + 78.0f;
    int n = help_entry_count(a);
    int rows = (n + 1) / 2;
    float col_w = (pw - 56.0f - 28.0f) * 0.5f;
    float xL = px + 28.0f, xR = xL + col_w + 28.0f;
    gfx_push_clip(&a->gfx, rect_make(px + 16, vy, pw - 32, view_h));
    int idx = 0;
    for (int i = 0; i < a->nhotkeys; i++) {
        Hotkey *hk = &a->hotkeys[i];
        if (!hk->desc[0]) continue;
        if (strncmp(hk->action, "__", 2) == 0) continue;
        int col = idx / (rows > 0 ? rows : 1);
        int row = idx % (rows > 0 ? rows : 1);
        if (col > 1) break;
        float x = col == 0 ? xL : xR;
        float y = vy + row * 31.0f - scroll;
        idx++;
        if (y + 28 < vy || y > vy + view_h) continue;
        float kw = ui_text_w(a, hk->chord, 11.5f, GFX_WEIGHT_MEDIUM, col_w * 0.55f) + 16.0f;
        if (kw < 34) kw = 34;
        if (kw > col_w * 0.62f) kw = col_w * 0.62f;
        RectF kr = rect_make(x, y + 2, kw, 24);
        gfx_fill_rrect(&a->gfx, kr, 6.0f, a->pal.panel_alt);
        gfx_stroke_rrect(&a->gfx, kr, 6.0f, a->pal.border, 1.0f);
        ui_text(a, hk->chord, kr, 11.5f, GFX_WEIGHT_MEDIUM, a->pal.fg, GFX_ALIGN_CENTER, GFX_VALIGN_MIDDLE, 0, 1);
        ui_text(a, hk->desc, rect_make(x + kw + 10, y, col_w - kw - 10, 28), 13.0f, GFX_WEIGHT_NORMAL, a->pal.fg,
                GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
    }
    gfx_pop_clip(&a->gfx);
    if (maxs > 0.5f) draw_scrollbar(a, 6, px + pw - 14, vy, view_h, content_h, view_h, scroll);

    gfx_fill_rect(&a->gfx, rect_make(px + 24, py + ph - 64, pw - 48, 1), a->pal.border);
    ui_text(a, L"鼠标：拖选正文可高亮、复制或写笔记 · 滚轮翻页 · 拖动底部进度条跳转", rect_make(px + 28, py + ph - 54, pw - 28 - 150, 22),
            11.5f, GFX_WEIGHT_NORMAL, a->pal.fg_muted, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
    RectF ok = rect_make(px + pw - 28 - 104, py + ph - 58, 104, 38);
    draw_pill_btn(a, ok, L"知道了", 0, HIT_HELP_OK, 0, 0);
}

static void draw_remove_modal(App *a, float W, float H) {
    UiState *u = &a->ui;
    float pw = 430.0f, ph = 224.0f;
    if (pw > W - 32) pw = W - 32;
    float px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
    draw_panel_base(a, rect_make(px, py, pw, ph), 18.0f);
    ui_text(a, L"移除图书", rect_make(px + 24, py + 18, 260, 30), 17.5f, GFX_WEIGHT_SEMIBOLD, a->pal.fg,
            GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 0);
    Book *b = (u->modal_param >= 0 && u->modal_param < a->nbooks) ? a->books[u->modal_param] : NULL;
    wchar_t msg[320];
    _snwprintf(msg, 320, L"确定要从书架移除《%ls》吗？", (b && b->title) ? b->title : L"未命名");
    msg[319] = 0;
    ui_text(a, msg, rect_make(px + 24, py + 62, pw - 48, 44), 14.5f, GFX_WEIGHT_MEDIUM, a->pal.fg, GFX_ALIGN_LEFT,
            GFX_VALIGN_TOP, 1, 1);
    ui_text(a, L"本地文件副本、封面与笔记也会一并删除，且无法恢复。", rect_make(px + 24, py + 108, pw - 48, 36),
            12.5f, GFX_WEIGHT_NORMAL, a->pal.fg_muted, GFX_ALIGN_LEFT, GFX_VALIGN_TOP, 1, 0);
    RectF cancel = rect_make(px + pw - 24 - 104 - 10 - 96, py + ph - 58, 96, 38);
    RectF ok = rect_make(px + pw - 24 - 104, py + ph - 58, 104, 38);
    draw_pill_btn(a, cancel, L"取消", 0, HIT_CANCEL_REMOVE, 0, 1);
    draw_pill_btn(a, ok, L"移除", 0, HIT_CONFIRM_REMOVE, 0, 3);
}

static void draw_note_modal(App *a, float W, float H) {
    UiState *u = &a->ui;
    float pw = 540.0f, ph = 400.0f;
    if (pw > W - 32) pw = W - 32;
    if (ph > H - 32) ph = H - 32;
    float px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
    draw_panel_base(a, rect_make(px, py, pw, ph), 18.0f);
    ui_text(a, L"标注笔记", rect_make(px + 24, py + 16, 220, 32), 17.5f, GFX_WEIGHT_SEMIBOLD, a->pal.fg,
            GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 0);
    draw_close_btn(a, px + pw - 2, py + 2, HIT_MODAL_CLOSE, 0);
    Book *b = a->reader.book;
    Annotation *an = b ? book_find_annotation(b, u->note_ann_id) : NULL;
    if (an) {
        Color hc = color_opaque(highlight_color(an->color, a->pal.dark, false));
        gfx_fill_circle(&a->gfx, px + 36, py + 32, 5.0f, hc);
        gfx_stroke_circle(&a->gfx, px + 36, py + 32, 6.5f, color_alpha(a->pal.fg, 0.18f), 1.0f);
    }
    RectF qr = rect_make(px + 24, py + 58, pw - 48, 58);
    gfx_fill_rrect(&a->gfx, qr, 10.0f, a->pal.panel_alt);
    const wchar_t *qt = u->note_quote[0] ? u->note_quote : L"（无引用文字）";
    ui_text(a, qt, rect_make(qr.x + 14, qr.y + 8, qr.w - 28, qr.h - 16), 12.5f, GFX_WEIGHT_NORMAL, a->pal.fg_muted,
            GFX_ALIGN_LEFT, GFX_VALIGN_TOP, 1, 1);

    RectF box = rect_make(px + 24, py + 128, pw - 48, ph - 128 - 74);
    if (box.h < 80) box.h = 80;
    bool focused = (u->edit_focus == EDIT_NOTE || u->want_focus_edit == EDIT_NOTE);
    gfx_fill_rrect(&a->gfx, box, 10.0f, a->pal.panel_alt);
    gfx_stroke_rrect(&a->gfx, box, 10.0f, focused ? a->pal.primary : a->pal.border, focused ? 1.5f : 1.0f);
    ui_register_edit_rect(a, EDIT_NOTE, rect_make(box.x + 12, box.y + 10, box.w - 24, box.h - 20));
    /* placeholder when empty and not focused is handled poorly by native edit if focused; always let native edit show */
    ui_text(a, L"写下你的想法…", rect_make(box.x + 14, box.y + 10, box.w - 28, 24), 13.5f, GFX_WEIGHT_NORMAL,
            a->pal.fg_faint, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 0);

    ui_text(a, L"Ctrl+Enter 保存 · Esc 取消", rect_make(px + 24, py + ph - 46, 260, 22), 11.5f, GFX_WEIGHT_NORMAL,
            a->pal.fg_faint, GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 0);
    RectF cancel = rect_make(px + pw - 24 - 96 - 10 - 88, py + ph - 54, 88, 38);
    RectF save = rect_make(px + pw - 24 - 96, py + ph - 54, 96, 38);
    draw_pill_btn(a, cancel, L"取消", 0, HIT_NOTE_CANCEL, 0, 1);
    draw_pill_btn(a, save, L"保存", 0, HIT_NOTE_SAVE, 0, 0);
}

static void draw_modals(App *a, float W, float H) {
    UiState *u = &a->ui;
    int64_t now = now_ms();
    float t = ease_out_cubic(anim_progress(now, u->modal_open_ms, 200.0f));
    gfx_fill_rect(&a->gfx, rect_make(0, 0, W, H), color_alpha(a->pal.overlay, 0.55f * (0.25f + 0.75f * t)));
    ui_hit(a, HIT_MODAL_BACKDROP, rect_make(0, 0, W, H), 0, 0, HF_NONE);
    bool transform = (u->modal != MODAL_NOTE) && t < 0.999f;
    if (transform) {
        float sc = 0.965f + 0.035f * t;
        gfx_set_transform(&a->gfx, sc, 0.0f, (1.0f - t) * 14.0f, W * 0.5f, H * 0.5f);
    }
    if (u->modal == MODAL_SETTINGS) draw_settings(a, W, H);
    else if (u->modal == MODAL_HELP) draw_help(a, W, H);
    else if (u->modal == MODAL_REMOVE) draw_remove_modal(a, W, H);
    else if (u->modal == MODAL_NOTE) draw_note_modal(a, W, H);
    if (transform) gfx_reset_transform(&a->gfx);
    /* reset hit offsets? hits are registered in the target (untransformed) coordinates by design. */
}

static void draw_toast(App *a, float W, float H) {
    UiState *u = &a->ui;
    if (!u->toast[0]) return;
    int64_t now = now_ms();
    if (now >= u->toast_until) { u->toast[0] = 0; return; }
    float din = ease_out_cubic(anim_progress(now, u->toast_start_ms, 180.0f));
    float remain = (float)(u->toast_until - now) / 260.0f;
    float dout = ease_out_cubic(remain > 1.0f ? 1.0f : (remain < 0 ? 0.0f : remain));
    float alpha = din < dout ? din : dout;
    float tw = ui_text_w(a, u->toast, 13.0f, GFX_WEIGHT_MEDIUM, W - 160);
    if (tw > W - 160) tw = W - 160;
    float bw = tw + 58.0f, bh = 42.0f;
    float x = (W - bw) * 0.5f, y = H - 88.0f + (1.0f - din) * 12.0f;
    RectF br = rect_make(x, y, bw, bh);
    gfx_fill_rrect(&a->gfx, rect_make(x, y + 5, bw, bh), 14.0f,
                   with_alpha(a->pal.shadow, 0.42f * alpha));
    gfx_fill_rrect(&a->gfx, rect_make(x, y + 1, bw, bh), 13.0f,
                   with_alpha(mixc(a->pal.bg, a->pal.fg, a->pal.dark ? 0.22f : 0.11f), alpha));
    gfx_stroke_rrect(&a->gfx, rect_make(x + 0.5f, y + 0.5f, bw - 1, bh - 1), 13.0f,
                     with_alpha(mixc(a->pal.border, a->pal.fg, 0.12f), alpha), 1.0f);
    gfx_fill_circle(&a->gfx, x + 22.0f, y + bh * 0.5f, 7.0f, with_alpha(a->pal.accent_soft, alpha));
    gfx_fill_circle(&a->gfx, x + 22.0f, y + bh * 0.5f, 3.2f, with_alpha(a->pal.primary, alpha));
    ui_text(a, u->toast, rect_make(br.x + 37, br.y, tw + 2, bh), 13.0f, GFX_WEIGHT_MEDIUM, with_alpha(a->pal.fg, alpha),
            GFX_ALIGN_LEFT, GFX_VALIGN_MIDDLE, 0, 1);
}

void ui_invalidate(App *a) { app_mark_dirty(a); }

bool ui_anim_tick(App *a) {
    if (!a || !a->gfx.d2d) return false;
    UiState *u = &a->ui;
    int64_t now = now_ms();
    if (a->pal_anim_active && now - a->pal_anim_start < 300) return true;
    if (u->modal != MODAL_NONE && now - u->modal_open_ms < 230) return true;
    if (u->view_anim_ms > 0 && now - u->view_anim_ms < 200) return true;
    if (u->sidebar_anim_ms > 0 && now - u->sidebar_anim_ms < 220) return true;
    if (u->sb_tab_ms > 0 && now - u->sb_tab_ms < 220) return true;
    for (int i = 0; i < (int)ARRAY_LEN(u->seg_anim); i++) {
        SegAnim *sa = &u->seg_anim[i];
        if (sa->hit_id && sa->start_ms > 0 && now - sa->start_ms < 210) return true;
    }
    if (u->hover_id >= 0 && now - u->hover_since_ms < 150) return true;
    if (a->reader.page_anim_ms > 0 && now - a->reader.page_anim_ms < 160) return true;
    if (u->toast[0] && now < u->toast_until) {
        if (now - u->toast_start_ms < 200) return true;
        if (u->toast_until - now < 300) return true;
    }
    return false;
}

void ui_render_now(App *a) {
    UiState *u = &a->ui;
    if (!a->hwnd) return;
    int64_t now = now_ms();
    if (a->pal_anim_active) {
        float pt = anim_progress(now, a->pal_anim_start, 260.0f);
        if (pt >= 1.0f) {
            a->pal = a->pal_target;
            a->pal_anim_active = false;
        } else {
            palette_lerp(&a->pal, &a->pal_from, &a->pal_target, ease_out_cubic(pt));
        }
    }
    if (u->last_view < 0) u->last_view = u->view;
    else if (u->last_view != u->view) {
        u->last_view = u->view;
        u->view_anim_ms = now;
    }
    u->nhits = 0;
    for (int k = 1; k <= 3; k++) u->edit_rect_ok[k] = false;
    for (int k = 0; k < 8; k++) u->scr_geom[k].valid = false;
    u->seek_rect.w = 0;
    float W = SW(a), H = SH(a);
    if (W < 5 || H < 5) return;
    gfx_begin(&a->gfx, a->pal.bg);
    if (u->view == 1 && a->reader.book) draw_reader_view(a, W, H);
    else draw_library(a, W, H);
    if (u->view_anim_ms > 0) {
        double dt = (double)(now - u->view_anim_ms) / 180.0;
        if (dt >= 0.0 && dt < 1.0) {
            Color veil = a->pal.bg;
            veil.a = (1.0f - ease_out_cubic((float)dt)) * 0.58f;
            gfx_fill_rect(&a->gfx, rect_make(0, 0, W, H), veil);
        }
    }
    if (u->modal != MODAL_NONE) draw_modals(a, W, H);
    draw_toast(a, W, H);
    update_hover(a);
    HDC dc = GetDC(a->hwnd);
    if (dc) {
        gfx_end(&a->gfx, dc, 0, 0, a->px_w, a->px_h);
        ReleaseDC(a->hwnd, dc);
    }
    ui_edit_sync(a);
    u->dirty = false;
    u->last_paint_ms = now_ms();
}

/* ================= click handling ================= */
static void clear_edit_box(App *a, int kind) {
    UiState *u = &a->ui;
    if (kind <= EDIT_NONE || kind >= 4) return;
    u->edit_syncing = true;
    if (u->edits[kind]) SetWindowTextW(u->edits[kind], L"");
    u->edit_syncing = false;
}

static void apply_theme_change(App *a) {
    store_mark_config_dirty(a);
    app_apply_theme(a, true);
    if (a->reader.book) reader_relayout(a);
    app_mark_dirty(a);
}

static void apply_typo_change(App *a) {
    store_mark_config_dirty(a);
    if (a->reader.book) reader_relayout(a);
    app_mark_dirty(a);
}

static void save_note_now(App *a) {
    UiState *u = &a->ui;
    if (u->modal != MODAL_NOTE) return;
    wchar_t buf[4200];
    buf[0] = 0;
    if (u->edits[EDIT_NOTE]) GetWindowTextW(u->edits[EDIT_NOTE], buf, 4200);
    buf[4199] = 0;
    char *utf8 = wide_to_utf8(buf);
    reader_annotation_set_note(a, u->note_ann_id, utf8 ? utf8 : "");
    free(utf8);
    ui_close_modal(a);
}

static void goto_search_result(App *a, int idx) {
    Reader *r = &a->reader;
    if (idx < 0 || idx >= r->nresults) return;
    SearchResult *sr = &r->results[idx];
    int ch = sr->chapter;
    uint32_t off = sr->off, len = sr->len;
    reader_go_to(a, ch, off, true, true);
    r = &a->reader;
    r->search_hl_chapter = ch;
    r->search_hl_start = off;
    r->search_hl_end = off + len;
    app_mark_dirty(a);
}

static void cycle_search_result(App *a, int dir) {
    Reader *r = &a->reader;
    if (r->nresults <= 0) return;
    int cur = -1;
    for (int i = 0; i < r->nresults; i++) {
        if (r->results[i].chapter == r->search_hl_chapter && r->results[i].off == r->search_hl_start) { cur = i; break; }
    }
    if (cur < 0) cur = dir > 0 ? -1 : 0;
    int next = (cur + dir + r->nresults) % r->nresults;
    goto_search_result(a, next);
    /* bring into view in sidebar list */
    UiState *u = &a->ui;
    float row_h = 68.0f;
    float y = next * row_h;
    if (y < u->sb_scroll[1]) u->sb_scroll[1] = y;
    if (y + row_h > u->sb_scroll[1] + u->sb_view_h) u->sb_scroll[1] = y + row_h - u->sb_view_h;
    if (u->sb_scroll[1] < 0) u->sb_scroll[1] = 0;
}

bool ui_handle_hotkey(App *a, const char *action) {
    UiState *u = &a->ui;
    if (!action) return false;
    if (strcmp(action, "__note_save") == 0) { save_note_now(a); return true; }
    if (strcmp(action, "__lib_search_enter") == 0) {
        if (a->nbooks > 0) {
            int *order = xmalloc((size_t)a->nbooks * sizeof(int));
            int n = lib_build_order(a, order);
            if (n > 0) {
                int bi = order[0];
                free(order);
                app_open_book(a, a->books[bi]);
            } else {
                free(order);
                ui_toast(a, L"没有匹配的图书");
            }
        }
        return true;
    }
    if (strcmp(action, "__reader_search_enter") == 0) {
        reader_search_flush(a);
        if (a->reader.nresults > 0) {
            Reader *r = &a->reader;
            if (r->search_hl_chapter == r->results[0].chapter && r->search_hl_start == r->results[0].off) {
                goto_search_result(a, 0);
            } else goto_search_result(a, 0);
            ui_release_focus(a);
        } else if (a->reader.query[0]) {
            ui_toast(a, L"没有找到匹配的内容");
        }
        return true;
    }
    if (strcmp(action, "__search_down") == 0) {
        if (u->edit_focus == EDIT_READER_SEARCH || u->view == 1) cycle_search_result(a, 1);
        return true;
    }
    if (strcmp(action, "__search_up") == 0) {
        if (u->edit_focus == EDIT_READER_SEARCH || u->view == 1) cycle_search_result(a, -1);
        return true;
    }
    app_do_action(a, action, 0, 0);
    return true;
}

static void select_annotation(App *a, int ann_id) {
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b) return;
    Annotation *an = book_find_annotation(b, ann_id);
    if (!an) return;
    int ch = an->chapter;
    uint32_t s = an->start, e = an->end;
    reader_go_to(a, ch, s, true, true);
    r = &a->reader;
    r->sel_active = true;
    r->sel_dragging = false;
    r->sel_chapter = ch;
    r->sel_start = s;
    r->sel_end = e;
    r->selected_ann_id = ann_id;
    app_mark_dirty(a);
}

static void select_word_or_anno(App *a, uint32_t off) {
    Reader *r = &a->reader;
    Book *b = r->book;
    if (!b) return;
    Chapter *ch = ui_cur_ch(r);
    if (!ch) return;
    Annotation *an = reader_annotation_at(a, r->chapter, off);
    if (an) { select_annotation(a, an->id); return; }
    if (off >= ch->text_len) { reader_sel_clear(a); return; }
    wchar_t c = ch->text[off];
    uint32_t s = off, e = off + 1;
    if (c < 128) {
        if (!iswalnum((wint_t)c) && c != L'_') { reader_sel_clear(a); return; }
        while (s > 0 && ch->text[s - 1] < 128 && (iswalnum((wint_t)ch->text[s - 1]) || ch->text[s - 1] == L'_')) s--;
        while (e < ch->text_len && ch->text[e] < 128 && (iswalnum((wint_t)ch->text[e]) || ch->text[e] == L'_')) e++;
    } else if (c == L' ' || c == L'\t' || c == L'\n' || c == 0x3000) {
        reader_sel_clear(a);
        return;
    }
    r->sel_active = true;
    r->sel_dragging = false;
    r->sel_chapter = r->chapter;
    r->sel_start = s;
    r->sel_end = e;
    r->selected_ann_id = 0;
    app_mark_dirty(a);
}

static void adjust_stepper(App *a, int step, int dir) {
    ReaderConfig *c = &a->cfg;
    switch (step) {
        case STEP_FONT_SIZE: {
            float v = c->font_size + (float)dir;
            if (v < 12) v = 12;
            if (v > 36) v = 36;
            c->font_size = roundf(v);
            break;
        }
        case STEP_LINE_HEIGHT: {
            float v = c->line_height + 0.1f * (float)dir;
            v = roundf(v * 10.0f) / 10.0f;
            if (v < 1.2f) v = 1.2f;
            if (v > 2.4f) v = 2.4f;
            c->line_height = v;
            break;
        }
        case STEP_PARA_SPACE: {
            float v = c->para_spacing + 0.05f * (float)dir;
            v = roundf(v * 100.0f) / 100.0f;
            if (v < 0) v = 0;
            if (v > 1.5f) v = 1.5f;
            c->para_spacing = v;
            break;
        }
        case STEP_MARGIN: {
            float v = c->margin + 8.0f * (float)dir;
            if (v < 24) v = 24;
            if (v > 120) v = 120;
            c->margin = roundf(v);
            break;
        }
        default: return;
    }
    apply_typo_change(a);
}

/* ---------- draggable scrollbars / seek bar ---------- */
static void scroll_slot_apply(App *a, int slot, float val, float maxs) {
    UiState *u = &a->ui;
    if (val < 0) val = 0;
    if (val > maxs) val = maxs;
    if (slot == 0) u->lib_scroll = val;
    else if (slot >= 1 && slot <= 4) u->sb_scroll[slot - 1] = val;
    else if (slot == 5) u->font_drop_scroll = val / 36.0f;
    else if (slot == 6) u->help_scroll = val;
}

static void scroll_drag_end(App *a) {
    UiState *u = &a->ui;
    if (u->sb_drag_slot >= 0) {
        u->sb_drag_slot = -1;
        if (GetCapture() == a->hwnd) ReleaseCapture();
    }
}

static void scroll_drag_begin(App *a, int slot, float py) {
    UiState *u = &a->ui;
    if (slot < 0 || slot >= 8 || !u->scr_geom[slot].valid) return;
    ScrollGeom *g = &u->scr_geom[slot];
    float maxs = g->content_h - g->view_h;
    if (maxs <= 0.5f || g->h <= 2.0f) return;
    float bh = g->h * (g->view_h / g->content_h);
    if (bh < 30.0f) bh = 30.0f;
    if (bh > g->h) bh = g->h;
    float t = g->scroll / maxs;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    float by = g->y + (g->h - bh) * t;
    float grab = py - by;
    bool jump = (grab < 0 || grab > bh);
    if (jump) grab = bh * 0.5f;
    u->sb_drag_slot = slot;
    u->sb_drag_grab = grab;
    u->sb_drag_y = g->y;
    u->sb_drag_h = g->h;
    u->sb_drag_bh = bh;
    u->sb_drag_maxs = maxs;
    if (jump) {
        float range = g->h - bh;
        float nt = range > 0.5f ? (py - grab - g->y) / range : 0.0f;
        if (nt < 0) nt = 0;
        if (nt > 1) nt = 1;
        scroll_slot_apply(a, slot, nt * maxs, maxs);
    }
    SetCapture(a->hwnd);
    u->hover_id = HIT_SCROLLBAR;
    u->hover_param = slot;
    u->cursor = 1;
}

static void scroll_drag_move(App *a, float py) {
    UiState *u = &a->ui;
    int slot = u->sb_drag_slot;
    if (slot < 0) return;
    float range = u->sb_drag_h - u->sb_drag_bh;
    if (range < 0.5f) return;
    float top = py - u->sb_drag_grab;
    float t = (top - u->sb_drag_y) / range;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    scroll_slot_apply(a, slot, t * u->sb_drag_maxs, u->sb_drag_maxs);
    app_mark_dirty(a);
}

static void seek_apply_x(App *a, float x) {
    UiState *u = &a->ui;
    if (u->seek_rect.w <= 1.0f) return;
    float frac = (x - u->seek_rect.x) / u->seek_rect.w;
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    if (fabsf(frac - u->seek_last_frac) < 0.002f) return;
    u->seek_last_frac = frac;
    reader_seek_fraction(a, frac);
}

static void handle_hit(App *a, HitRegion *h, float x, float y, bool dbl) {
    UiState *u = &a->ui;
    Reader *r = &a->reader;
    if (!h) return;
    switch (h->id) {
        case HIT_WIN_MIN:
            PostMessageW(a->hwnd, WM_SYSCOMMAND, SC_MINIMIZE, 0);
            break;
        case HIT_WIN_MAX:
            PostMessageW(a->hwnd, WM_SYSCOMMAND, IsZoomed(a->hwnd) ? SC_RESTORE : SC_MAXIMIZE, 0);
            break;
        case HIT_WIN_CLOSE:
            PostMessageW(a->hwnd, WM_CLOSE, 0, 0);
            break;
        case HIT_LIB_IMPORT:
        case HIT_EMPTY_IMPORT:
            app_import_dialog(a);
            break;
        case HIT_LIB_SEARCH_BOX:
            u->want_focus_edit = EDIT_LIB_SEARCH;
            app_mark_dirty(a);
            break;
        case HIT_LIB_SORT:
            u->sort_menu_open = !u->sort_menu_open;
            app_mark_dirty(a);
            break;
        case HIT_POPUP_BG:
            u->sort_menu_open = false;
            u->font_drop_open = false;
            app_mark_dirty(a);
            break;
        case HIT_SORT_OPTION:
            a->cfg.library_sort = h->param;
            store_mark_config_dirty(a);
            u->sort_menu_open = false;
            app_mark_dirty(a);
            break;
        case HIT_LIB_VIEW_GRID:
        case HIT_LIB_VIEW_LIST: {
            int v = h->id == HIT_LIB_VIEW_LIST ? 1 : 0;
            if (a->cfg.library_view != v) {
                a->cfg.library_view = v;
                store_mark_config_dirty(a);
                u->lib_scroll = 0;
                app_mark_dirty(a);
            }
            break;
        }
        case HIT_LIB_CLEAR_SEARCH:
            u->lib_query[0] = 0;
            clear_edit_box(a, EDIT_LIB_SEARCH);
            u->lib_scroll = 0;
            app_mark_dirty(a);
            break;
        case HIT_BOOK_OPEN:
        case HIT_CONTINUE_OPEN:
            if (h->param >= 0 && h->param < a->nbooks) app_open_book(a, a->books[h->param]);
            break;
        case HIT_BOOK_MORE:
            if (h->param >= 0 && h->param < a->nbooks) ui_open_modal(a, MODAL_REMOVE, h->param);
            break;
        case HIT_BACK_LIB:
            app_back_to_library(a);
            break;
        case HIT_TOGGLE_SIDEBAR:
            a->cfg.sidebar_visible = !a->cfg.sidebar_visible;
            store_mark_config_dirty(a);
            if (!a->cfg.sidebar_visible &&
                (u->edit_focus == EDIT_READER_SEARCH || u->want_focus_edit == EDIT_READER_SEARCH))
                ui_release_focus(a);
            app_mark_dirty(a);
            break;
        case HIT_HISTORY_BACK:
            reader_history_back(a);
            break;
        case HIT_READER_SEARCH_BTN: {
            /* Toggle: a second click on the magnifier closes the search sidebar. */
            float W = (a->scale > 0.1f) ? (float)a->px_w / a->scale : SW(a);
            bool search_open = a->cfg.sidebar_visible && W > 900.0f && u->sidebar_tab == 1;
            if (search_open) {
                a->cfg.sidebar_visible = 0;
                store_mark_config_dirty(a);
                if (u->edit_focus == EDIT_READER_SEARCH || u->want_focus_edit == EDIT_READER_SEARCH)
                    ui_release_focus(a);
            } else {
                a->cfg.sidebar_visible = 1;
                store_mark_config_dirty(a);
                u->sidebar_tab = 1;
                u->want_focus_edit = EDIT_READER_SEARCH;
            }
            app_mark_dirty(a);
            break;
        }
        case HIT_BOOKMARK_BTN:
            reader_toggle_bookmark(a);
            break;
        case HIT_SETTINGS_BTN:
            ui_open_modal(a, MODAL_SETTINGS, 0);
            break;
        case HIT_HELP_BTN:
            ui_open_modal(a, MODAL_HELP, 0);
            break;
        case HIT_SIDEBAR_TAB: {
            int nt = h->param;
            if (nt < 0 || nt > 3) break;
            scroll_drag_end(a);
            if (u->sidebar_tab == 1 && nt != 1 &&
                (u->edit_focus == EDIT_READER_SEARCH || u->want_focus_edit == EDIT_READER_SEARCH))
                ui_release_focus(a);
            u->sidebar_tab = nt;
            if (nt == 1) u->want_focus_edit = EDIT_READER_SEARCH;
            app_mark_dirty(a);
            break;
        }
        case HIT_SIDEBAR_SEARCH_BOX:
            u->want_focus_edit = EDIT_READER_SEARCH;
            app_mark_dirty(a);
            break;
        case HIT_SIDEBAR_CLEAR:
            r->query[0] = 0;
            r->nresults = 0;
            r->search_hl_chapter = -1;
            clear_edit_box(a, EDIT_READER_SEARCH);
            u->sb_scroll[1] = 0;
            u->want_focus_edit = EDIT_READER_SEARCH;
            app_mark_dirty(a);
            break;
        case HIT_TOC_ENTRY: {
            if (!r->book) break;
            int idx = h->param;
            if (idx < 0 || idx >= r->book->ntoc) break;
            bool parent = toc_node_has_child(r->book, idx);
            bool newcol = parent ? !(u->toc_cap > idx ? u->toc_collapsed[idx] : 1) : false;
            reader_toc_jump(a, idx);
            if (parent) {
                /* Single click on a parent row folds/unfolds it (and jumps to its chapter);
                   a double-click only navigates, so the row ends up expanded instead of toggling twice. */
                if (dbl) newcol = false;
                if (u->toc_cap > idx) u->toc_collapsed[idx] = newcol ? 1 : 0;
                u->toc_last_active = toc_active_index(a);
            }
            app_mark_dirty(a);
            break;
        }
        case HIT_TOC_COLLAPSE_ALL: {
            if (!r->book) break;
            Book *tb = r->book;
            bool any_open = false;
            for (int i = 0; i < tb->ntoc; i++) {
                if (toc_node_has_child(tb, i) && !u->toc_collapsed[i]) { any_open = true; break; }
            }
            for (int i = 0; i < tb->ntoc; i++) {
                if (toc_node_has_child(tb, i)) u->toc_collapsed[i] = any_open ? 1 : 0;
            }
            u->toc_last_active = toc_active_index(a);
            u->sb_scroll[0] = 0;
            app_mark_dirty(a);
            break;
        }
        case HIT_SEARCH_RESULT:
            goto_search_result(a, h->param);
            break;
        case HIT_ANNO_ENTRY:
            select_annotation(a, h->param);
            break;
        case HIT_BKM_ENTRY: {
            if (!r->book) break;
            Bookmark *bm = NULL;
            for (int i = 0; i < r->book->nbms; i++) if (r->book->bms[i].id == h->param) { bm = &r->book->bms[i]; break; }
            if (bm) reader_go_to(a, bm->chapter, bm->off, true, true);
            break;
        }
        case HIT_PAGE_PREV:
            reader_prev(a);
            break;
        case HIT_PAGE_NEXT:
            reader_next(a);
            break;
        case HIT_SEEK: {
            float frac = (x - h->r.x) / (h->r.w > 1 ? h->r.w : 1);
            if (frac < 0) frac = 0;
            if (frac > 1) frac = 1;
            u->seek_dragging = true;
            u->seek_last_frac = frac;
            SetCapture(a->hwnd);
            reader_seek_fraction(a, frac);
            break;
        }
        case HIT_TOOL_HL:
            reader_annotation_add(a, h->param);
            break;
        case HIT_TOOL_COPY: {
            wchar_t *txt = NULL;
            if (reader_selection_text(a, &txt) && txt) {
                if (clipboard_set_text(txt)) ui_toast(a, L"已复制到剪贴板");
                else ui_toast(a, L"复制失败");
                free(txt);
            }
            break;
        }
        case HIT_TOOL_NOTE: {
            if (r->selected_ann_id > 0) {
                ui_open_modal(a, MODAL_NOTE, r->selected_ann_id);
            } else if (r->sel_active && r->sel_end > r->sel_start) {
                if (reader_annotation_add(a, 0)) {
                    Book *b = r->book;
                    int id = (b && b->nanns > 0) ? b->anns[b->nanns - 1].id : 0;
                    if (id > 0) ui_open_modal(a, MODAL_NOTE, id);
                }
            }
            break;
        }
        case HIT_TOOL_DELETE:
            reader_annotation_remove_selected(a);
            break;
        case HIT_MODAL_BACKDROP:
            ui_close_modal(a);
            break;
        case HIT_MODAL_CLOSE:
            ui_close_modal(a);
            break;
        case HIT_SETTINGS_TAB:
            u->settings_tab = h->param;
            u->font_drop_open = false;
            app_mark_dirty(a);
            break;
        case HIT_MODE_OPTION:
            if (a->cfg.theme_mode != h->param) {
                a->cfg.theme_mode = h->param;
                apply_theme_change(a);
            }
            break;
        case HIT_THEME_CARD:
            if (h->param >= 0 && h->param < a->nthemes) {
                const char *id = a->themes[h->param].id;
                if (strcmp(a->cfg.theme, id) != 0) {
                    strncpy(a->cfg.theme, id, sizeof(a->cfg.theme) - 1);
                    a->cfg.theme[sizeof(a->cfg.theme) - 1] = 0;
                    apply_theme_change(a);
                }
            }
            break;
        case HIT_FONT_DROPDOWN:
            u->font_drop_open = !u->font_drop_open;
            u->font_drop_scroll = 0;
            if (u->font_drop_open) {
                int sel = ui_font_find_index(a, a->cfg.font);
                if (sel > 2) {
                    float maxs = (float)(u->nfonts - FONT_DROP_VISIBLE);
                    float want = (float)(sel - FONT_DROP_VISIBLE / 2);
                    if (want < 0) want = 0;
                    if (want > maxs) want = maxs;
                    u->font_drop_scroll = want;
                }
            }
            app_mark_dirty(a);
            break;
        case HIT_FONT_ITEM:
            if (h->param >= 0 && h->param < u->nfonts) {
                wide_copy(a->cfg.font, ARRAY_LEN(a->cfg.font), u->fonts[h->param]);
                u->font_drop_open = false;
                apply_typo_change(a);
            }
            break;
        case HIT_STEPPER:
            adjust_stepper(a, h->param, h->param2);
            break;
        case HIT_SEG_OPTION: {
            int group = h->param2, opt = h->param;
            if (group == 0) a->cfg.justify = opt ? 1 : 0;
            else if (group == 1) a->cfg.columns = opt;
            else if (group == 2) a->cfg.view_mode = opt ? 1 : 0;
            else if (group == 3) a->cfg.first_line_indent = opt ? 1 : 0;
            else break;
            apply_typo_change(a);
            break;
        }
        case HIT_CONFIRM_REMOVE: {
            int idx = u->modal_param;
            Book *b = (idx >= 0 && idx < a->nbooks) ? a->books[idx] : NULL;
            ui_close_modal(a);
            if (b && store_remove_book(a, b)) {
                ui_toast(a, L"已从书架移除");
                u->lib_scroll = 0;
            }
            app_mark_dirty(a);
            break;
        }
        case HIT_CANCEL_REMOVE:
            ui_close_modal(a);
            break;
        case HIT_NOTE_SAVE:
            save_note_now(a);
            break;
        case HIT_NOTE_CANCEL:
            ui_close_modal(a);
            break;
        case HIT_HELP_CLOSE:
        case HIT_HELP_OK:
            ui_close_modal(a);
            break;
        default:
            break;
    }
    (void)dbl;
}

/* ================= mouse events ================= */
void ui_on_mouse_move(App *a, float x, float y) {
    UiState *u = &a->ui;
    int oh = u->hover_id, op = u->hover_param, oc = u->cursor;
    u->mouse_x = x;
    u->mouse_y = y;
    u->mouse_in = true;
    if (u->sb_drag_slot >= 0) {
        scroll_drag_move(a, y);
        update_hover(a);
        return;
    }
    if (u->seek_dragging) {
        seek_apply_x(a, x);
        update_hover(a);
        return;
    }
    if (u->modal == MODAL_NONE && u->view == 1 && a->reader.book && a->reader.sel_dragging) {
        reader_sel_update_at(a, x, y);
    }
    update_hover(a);
    if (oh != u->hover_id || op != u->hover_param || oc != u->cursor) app_mark_dirty(a);
}

void ui_on_mouse_leave(App *a) {
    UiState *u = &a->ui;
    if (u->sb_drag_slot >= 0 || u->seek_dragging) return;
    if (u->view == 1 && a->reader.sel_dragging) return;
    u->mouse_in = false;
    u->mouse_x = -10000;
    u->mouse_y = -10000;
    int oh = u->hover_id, op = u->hover_param, oc = u->cursor;
    update_hover(a);
    if (oh != u->hover_id || op != u->hover_param || oc != u->cursor) app_mark_dirty(a);
}

void ui_on_lbutton_down(App *a, float x, float y, bool dbl) {
    UiState *u = &a->ui;
    u->mouse_x = x;
    u->mouse_y = y;
    u->mouse_in = true;
    HitRegion *h = ui_hit_test(a, x, y);
    if (h) {
        if (h->id != HIT_SIDEBAR_SEARCH_BOX && h->id != HIT_LIB_SEARCH_BOX && u->edit_focus != EDIT_NONE)
            ui_release_focus(a);
        if (h->id == HIT_SCROLLBAR) {
            scroll_drag_begin(a, h->param, y);
            update_hover(a);
            return;
        }
        handle_hit(a, h, x, y, dbl);
        update_hover(a);
        return;
    }
    if (u->view == 1 && u->modal == MODAL_NONE && a->reader.book) {
        float W = SW(a), H = SH(a);
        float vx = (a->cfg.sidebar_visible && W > 900.0f) ? SIDEBAR_W : 0.0f;
        if (x > vx && x < W && y > TOPBAR_H && y < H) {
            if (u->edit_focus != EDIT_NONE || u->want_focus_edit != EDIT_NONE) ui_release_focus(a);
            Reader *r = &a->reader;
            int para = -1;
            uint32_t off = 0;
            bool on_text = false;
            bool ht = reader_hit(a, x, y, &para, &off, &on_text);
            r->mouse_para = para;
            r->mouse_off = off;
            r->mouse_on_text = ht && on_text;
            if (ht && on_text) {
                char *href = NULL;
                if (!dbl && reader_link_at(a, r->chapter, off, &href)) {
                    /* Internal TOC / footnote / cross-reference link: follow it before starting a selection. */
                    r->sel_active = r->sel_dragging = false;
                    reader_activate_href(a, href);
                    free(href);
                    update_hover(a);
                    return;
                }
                free(href);
                if (dbl) select_word_or_anno(a, off);
                else {
                    reader_sel_begin_at(a);
                    if (r->sel_dragging) SetCapture(a->hwnd);
                }
            } else {
                reader_sel_clear(a);
            }
            app_mark_dirty(a);
        }
    }
}

void ui_on_lbutton_up(App *a, float x, float y) {
    UiState *u = &a->ui;
    u->mouse_x = x;
    u->mouse_y = y;
    if (u->sb_drag_slot >= 0) {
        scroll_drag_end(a);
        update_hover(a);
        app_mark_dirty(a);
        return;
    }
    if (u->seek_dragging) {
        seek_apply_x(a, x);
        u->seek_dragging = false;
        if (GetCapture() == a->hwnd) ReleaseCapture();
        update_hover(a);
        app_mark_dirty(a);
        return;
    }
    if (u->view == 1 && a->reader.book && a->reader.sel_dragging) {
        reader_sel_end(a);
        if (GetCapture() == a->hwnd) ReleaseCapture();
        app_mark_dirty(a);
    }
    update_hover(a);
}

void ui_on_rbutton_down(App *a, float x, float y) {
    UiState *u = &a->ui;
    u->mouse_x = x;
    u->mouse_y = y;
    HitRegion *h = ui_hit_test(a, x, y);
    if (h) {
        if (h->id == HIT_POPUP_BG) {
            u->sort_menu_open = false;
            u->font_drop_open = false;
            app_mark_dirty(a);
            return;
        }
        if (h->id == HIT_BOOK_OPEN || h->id == HIT_BOOK_MORE) {
            if (h->param >= 0 && h->param < a->nbooks) ui_open_modal(a, MODAL_REMOVE, h->param);
            return;
        }
        return;
    }
    if (u->view == 1 && u->modal == MODAL_NONE && a->reader.book) {
        int para = -1;
        uint32_t off = 0;
        bool on_text = false;
        float W = SW(a);
        float vx = (a->cfg.sidebar_visible && W > 900.0f) ? SIDEBAR_W : 0.0f;
        if (x > vx && y > TOPBAR_H && reader_hit(a, x, y, &para, &off, &on_text) && on_text) {
            Annotation *an = reader_annotation_at(a, a->reader.chapter, off);
            if (an) select_annotation(a, an->id);
        }
    }
}

void ui_on_wheel(App *a, float x, float y, int delta) {
    UiState *u = &a->ui;
    u->mouse_x = x;
    u->mouse_y = y;
    if (delta == 0) return;
    float steps = (float)delta / 120.0f;
    if (u->modal == MODAL_SETTINGS && u->font_drop_open) {
        int vis = u->nfonts > FONT_DROP_VISIBLE ? FONT_DROP_VISIBLE : u->nfonts;
        float maxs = (float)(u->nfonts - vis);
        u->font_drop_scroll -= steps * 2.0f;
        if (u->font_drop_scroll < 0) u->font_drop_scroll = 0;
        if (u->font_drop_scroll > maxs) u->font_drop_scroll = maxs;
        app_mark_dirty(a);
        return;
    }
    if (u->modal == MODAL_HELP) {
        float W = SW(a), H = SH(a), pw, ph, vh, ch;
        help_help_metrics(a, W, H, &pw, &ph, &vh, &ch);
        float maxs = ch - vh;
        if (maxs < 0) maxs = 0;
        u->help_scroll -= steps * 56.0f;
        if (u->help_scroll < 0) u->help_scroll = 0;
        if (u->help_scroll > maxs) u->help_scroll = maxs;
        app_mark_dirty(a);
        return;
    }
    if (u->modal != MODAL_NONE) return;

    if (u->view == 0) {
        float maxs = u->lib_content_h - u->lib_view_h;
        if (maxs < 0) maxs = 0;
        u->lib_scroll -= steps * 76.0f;
        if (u->lib_scroll < 0) u->lib_scroll = 0;
        if (u->lib_scroll > maxs) u->lib_scroll = maxs;
        app_mark_dirty(a);
        return;
    }
    /* reader */
    float W = SW(a), H = SH(a);
    bool sb_vis = a->cfg.sidebar_visible && W > 900.0f;
    if (sb_vis && x < SIDEBAR_W && y > TOPBAR_H + 140.0f) {
        int tab = u->sidebar_tab;
        if (tab < 0 || tab > 3) tab = 0;
        float maxs = u->sb_content_h - u->sb_view_h;
        if (maxs < 0) maxs = 0;
        u->sb_scroll[tab] -= steps * 58.0f;
        if (u->sb_scroll[tab] < 0) u->sb_scroll[tab] = 0;
        if (u->sb_scroll[tab] > maxs) u->sb_scroll[tab] = maxs;
        app_mark_dirty(a);
        return;
    }
    if (!a->reader.book) return;
    if (a->cfg.view_mode == 1) {
        reader_scroll_by(a, -steps * 72.0f);
    } else {
        /* Wheel up (positive delta) = previous page; wheel down = next page. */
        float abs_step = steps < 0 ? -steps : steps;
        int clicks = (int)(abs_step + 0.001f);
        if (clicks < 1) clicks = 1;
        if (clicks > 12) clicks = 12;
        for (int i = 0; i < clicks; i++) {
            if (delta > 0) reader_prev(a); else reader_next(a);
        }
    }
}
