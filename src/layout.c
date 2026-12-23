#include "layout.h"
#include <string.h>
#include <math.h>
#include <stdlib.h>

int layout_columns_per_view(const ReaderConfig *cfg, float content_w) {
    if (content_w >= 1000.0f) {
        if (cfg->columns == 2) return 2;
        if (cfg->columns == 0) return 2;
    }
    if (cfg->columns == 2) return content_w >= 760.0f ? 2 : 1;
    return 1;
}

float layout_column_width(const ReaderConfig *cfg, float content_w, int cpv) {
    (void)cfg;
    if (cpv <= 1) return content_w;
    return (content_w - LAYOUT_COLUMN_GAP * (cpv - 1)) / cpv;
}

void layout_para_style(const Para *p, const ReaderConfig *cfg, float col_w, ParaStyleInfo *si) {
    memset(si, 0, sizeof(*si));
    float base = cfg->font_size;
    si->line_factor = cfg->line_height;
    si->weight = GFX_WEIGHT_NORMAL;
    uint8_t kind = p->kind;
    switch (kind) {
        case PARA_H1:
            si->size = base * 1.62f; si->weight = GFX_WEIGHT_BOLD;
            si->before = si->size * 0.55f; si->after = si->size * 0.42f;
            break;
        case PARA_H2:
            si->size = base * 1.36f; si->weight = GFX_WEIGHT_BOLD;
            si->before = si->size * 0.72f; si->after = si->size * 0.36f;
            break;
        case PARA_H3:
            si->size = base * 1.18f; si->weight = GFX_WEIGHT_BOLD;
            si->before = si->size * 0.66f; si->after = si->size * 0.30f;
            break;
        case PARA_H4:
            si->size = base * 1.06f; si->weight = GFX_WEIGHT_BOLD;
            si->before = si->size * 0.6f; si->after = si->size * 0.26f;
            break;
        case PARA_QUOTE:
            si->size = base * 0.97f;
            si->before = base * 0.32f; si->after = base * (cfg->para_spacing * 0.8f + 0.18f);
            si->indent_left = base * 1.15f; si->indent_right = base * 0.4f;
            break;
        case PARA_LI: {
            si->size = base;
            si->before = base * 0.06f; si->after = base * 0.2f;
            int lv = p->list_level > 3 ? 3 : p->list_level;
            si->indent_left = base * (1.65f + lv * 1.2f); si->indent_right = base * 0.2f;
            break;
        }
        case PARA_CODE:
            si->size = base * 0.88f; si->is_code = true;
            si->before = base * 0.35f + 6.0f; si->after = base * 0.72f + 6.0f;
            si->indent_left = base * 0.9f; si->indent_right = base * 0.9f;
            si->line_factor = cfg->line_height * 0.92f;
            break;
        case PARA_CENTER:
            si->size = base * 0.94f;
            si->before = base * 0.25f; si->after = base * 0.5f;
            break;
        case PARA_HR:
        case PARA_IMAGE:
            si->size = base;
            break;
        default:
            si->size = base;
            si->before = 0.0f;
            si->after = cfg->para_spacing * base;
            break;
    }
    int align = GFX_ALIGN_LEFT;
    if (p->align == 1) align = GFX_ALIGN_CENTER;
    else if (p->align == 2) align = GFX_ALIGN_RIGHT;
    else if (cfg->justify && (kind == PARA_P || kind == PARA_LI || kind == PARA_QUOTE))
        align = GFX_ALIGN_JUSTIFIED;
    if (kind == PARA_CENTER) align = GFX_ALIGN_CENTER;
    if (kind == PARA_CODE || kind == PARA_H1 || kind == PARA_H2 || kind == PARA_H3 || kind == PARA_H4) {
        if (p->align == 0) align = GFX_ALIGN_LEFT;
    }
    si->align = align;
    float avail = col_w - si->indent_left - si->indent_right;
    if (avail < 60.0f) avail = 60.0f;
    si->width = avail;
}

int layout_para_prefix(const Chapter *ch, const Para *p, const ReaderConfig *cfg) {
    if (!cfg || !cfg->first_line_indent || !ch || !p || p->kind != PARA_P || p->len == 0) return 0;
    if (p->align == 1 || p->align == 2) return 0;           /* centered / right aligned */
    if (p->off + p->len > ch->text_len) return 0;
    wchar_t first = ch->text[p->off];
    if (first == 0x3000 || first == L' ' || first == L'\t' || first == L'\n' || first == L'\r') return 0;
    bool has_cjk = false;
    for (uint32_t i = 0; i < p->len; i++) {
        if (wc_is_cjk(ch->text[p->off + i])) { has_cjk = true; break; }
    }
    return has_cjk ? 2 : 0;
}

IDWriteTextLayout *layout_make_para_layout(Gfx *g, const Chapter *ch, const Para *p, const ReaderConfig *cfg,
                                           float base_size, float width, const ParaStyleInfo *si) {
    (void)base_size;
    if (!ch || !p || p->len == 0 || p->off + p->len > ch->text_len) return NULL;
    const wchar_t *text = ch->text + p->off;
    int len = (int)p->len;
    int prefix = layout_para_prefix(ch, p, cfg);
    wchar_t *buf = NULL;
    const wchar_t *lay_text = text;
    int lay_len = len;
    if (prefix > 0) {
        buf = xmalloc((size_t)(len + prefix + 1) * sizeof(wchar_t));
        for (int i = 0; i < prefix; i++) buf[i] = 0x3000;
        memcpy(buf + prefix, text, (size_t)len * sizeof(wchar_t));
        buf[prefix + len] = 0;
        lay_text = buf;
        lay_len = len + prefix;
    }
    const wchar_t *family = cfg->font[0] ? cfg->font : L"Segoe UI";
    float size = si->size > 1.0f ? si->size : cfg->font_size;
    float lf = si->line_factor > 0.5f ? si->line_factor : 1.5f;
    int weight = si->weight ? si->weight : GFX_WEIGHT_NORMAL;
    IDWriteTextLayout *layout = gfx_layout(g, lay_text, lay_len, family, size, lf, weight, 0, si->align, GFX_VALIGN_TOP,
                                           width, 1000000.0f, 1, 0);
    if (!layout) { free(buf); return NULL; }
    for (int i = 0; i < ch->nruns; i++) {
        const StyleRun *r = &ch->runs[i];
        uint32_t rs = r->off, re = r->off + r->len;
        uint32_t ps = p->off, pe = p->off + p->len;
        if (re <= ps || rs >= pe) continue;
        uint32_t as = rs > ps ? rs : ps;
        uint32_t ae = re < pe ? re : pe;
        if (ae <= as) continue;
        DWRITE_TEXT_RANGE tr;
        tr.startPosition = (UINT32)(as - ps) + (UINT32)prefix;
        tr.length = ae - as;
        uint32_t f = r->flags;
        if (f & SF_BOLD) layout->lpVtbl->SetFontWeight(layout, DWRITE_FONT_WEIGHT_BOLD, tr);
        if (f & SF_ITALIC) layout->lpVtbl->SetFontStyle(layout, DWRITE_FONT_STYLE_ITALIC, tr);
        if (f & (SF_UNDERLINE | SF_LINK)) layout->lpVtbl->SetUnderline(layout, TRUE, tr);
        if (f & SF_STRIKE) layout->lpVtbl->SetStrikethrough(layout, TRUE, tr);
        float factor = 1.0f;
        if (f & SF_CODE) factor *= 0.9f;
        if (f & SF_SMALL) factor *= 0.85f;
        if (f & (SF_SUPER | SF_SUB)) factor *= 0.72f;
        if (factor < 0.999f) layout->lpVtbl->SetFontSize(layout, size * factor, tr);
        if ((f & SF_CODE) && cfg->mono_font[0])
            layout->lpVtbl->SetFontFamilyName(layout, cfg->mono_font, tr);
    }
    /* CJK fallback only for fonts that actually lack CJK glyphs. If the user picks a font that
       covers Chinese (e.g. Microsoft YaHei / SimSun / LXGW WenKai) it is used as-is. */
    if (cfg->cjk_font[0] && !wcs_equal_ci(cfg->cjk_font, family)) {
        bool body_has_cjk = gfx_font_has_cjk(g, family);
        bool mono_has_cjk = cfg->mono_font[0] ? gfx_font_has_cjk(g, cfg->mono_font) : true;
        if (!body_has_cjk || !mono_has_cjk) {
            int i = 0;
            while (i < lay_len) {
                if (wc_is_cjk(lay_text[i])) {
                    int j = i + 1;
                    while (j < lay_len && wc_is_cjk(lay_text[j])) j++;
                    uint32_t abs_s = (uint32_t)i >= (uint32_t)prefix ? p->off + (uint32_t)i - (uint32_t)prefix : p->off;
                    uint32_t abs_e = (uint32_t)j >= (uint32_t)prefix ? p->off + (uint32_t)j - (uint32_t)prefix : p->off;
                    bool in_code = false;
                    for (int k = 0; k < ch->nruns; k++) {
                        const StyleRun *r = &ch->runs[k];
                        if (!(r->flags & SF_CODE)) continue;
                        if (r->off < abs_e && r->off + r->len > abs_s) { in_code = true; break; }
                    }
                    bool keep = in_code ? (mono_has_cjk && (uint32_t)i >= (uint32_t)prefix) : body_has_cjk;
                    if (!keep) {
                        DWRITE_TEXT_RANGE tr;
                        tr.startPosition = (UINT32)i;
                        tr.length = (UINT32)(j - i);
                        layout->lpVtbl->SetFontFamilyName(layout, cfg->cjk_font, tr);
                    }
                    i = j;
                } else i++;
            }
        }
    }
    free(buf);
    return layout;
}

bool layout_get_lines(IDWriteTextLayout *layout, int *out_nlines, float **out_tops, float **out_heights,
                      float *out_total) {
    if (out_nlines) *out_nlines = 0;
    if (out_tops) *out_tops = NULL;
    if (out_heights) *out_heights = NULL;
    if (out_total) *out_total = 0;
    if (!layout) return false;
    DWRITE_TEXT_METRICS tm;
    float tm_h = 0;
    if (SUCCEEDED(layout->lpVtbl->GetMetrics(layout, &tm))) tm_h = tm.height;
    /* GetLineMetrics: call with a real buffer and grow if the required count is larger.
       (Some implementations report a bogus required count when passed a NULL buffer.) */
    UINT32 cap = 64, got = 0;
    DWRITE_LINE_METRICS *lm = NULL;
    HRESULT hr = E_FAIL;
    for (int attempt = 0; attempt < 6; attempt++) {
        DWRITE_LINE_METRICS *nl = xcalloc(cap, sizeof(DWRITE_LINE_METRICS));
        got = 0;
        hr = layout->lpVtbl->GetLineMetrics(layout, nl, cap, &got);
        if (SUCCEEDED(hr) && got > 0 && got <= cap) {
            lm = nl;
            break;
        }
        free(nl);
        UINT32 need = got > cap ? got : cap * 2;
        if (need > 20000) need = 20000;
        if (need <= cap) break;
        cap = need;
    }
    if (!lm || got == 0) {
        free(lm);
        lm = xcalloc(1, sizeof(DWRITE_LINE_METRICS));
        got = 1;
        lm[0].height = tm_h > 1.0f ? tm_h : 20.0f;
    }
    if (got > 20000) got = 20000;
    float *tops = xmalloc((size_t)got * sizeof(float));
    float *heights = xmalloc((size_t)got * sizeof(float));
    float fallback_h = tm_h > 1.0f ? tm_h / (float)got : 20.0f;
    float y = 0;
    for (UINT32 i = 0; i < got; i++) {
        float h = lm[i].height;
        if (h < 1.0f) h = fallback_h;
        tops[i] = y;
        heights[i] = h;
        y += h;
    }
    free(lm);
    if (out_nlines) *out_nlines = (int)got;
    if (out_tops) *out_tops = tops; else free(tops);
    if (out_heights) *out_heights = heights; else free(heights);
    if (out_total) *out_total = y > tm_h ? y : tm_h;
    return true;
}

void layout_image_rect(int iw, int ih, RectF box, RectF *out) {
    if (iw <= 0 || ih <= 0 || box.w <= 0 || box.h <= 0) {
        *out = rect_make(box.x, box.y, 0, 0);
        return;
    }
    float sx = box.w / (float)iw, sy = box.h / (float)ih;
    float s = sx < sy ? sx : sy;
    float w = iw * s, h = ih * s;
    out->x = box.x + (box.w - w) * 0.5f;
    out->y = box.y + (box.h - h) * 0.5f;
    out->w = w;
    out->h = h;
}

void layout_free(ChapterLayout *cl) {
    if (!cl) return;
    free(cl->cols);
    free(cl->slices);
    memset(cl, 0, sizeof(*cl));
}

static void cl_start_col(ChapterLayout *cl) {
    if (cl->ncols >= cl->cap_cols) {
        cl->cap_cols = cl->cap_cols ? cl->cap_cols * 2 : 8;
        cl->cols = xrealloc(cl->cols, (size_t)cl->cap_cols * sizeof(LayoutColumn));
    }
    cl->cols[cl->ncols].first_slice = cl->nslices;
    cl->cols[cl->ncols].n_slices = 0;
    cl->ncols++;
}

static void cl_add_slice(ChapterLayout *cl, int para, int first_line, int line_count, float y, float h) {
    if (cl->nslices >= cl->cap_slices) {
        cl->cap_slices = cl->cap_slices ? cl->cap_slices * 2 : 64;
        cl->slices = xrealloc(cl->slices, (size_t)cl->cap_slices * sizeof(LayoutSlice));
    }
    LayoutSlice *s = &cl->slices[cl->nslices++];
    s->para = para;
    s->first_line = first_line;
    s->line_count = line_count;
    s->y = y;
    s->h = h;
    if (cl->ncols > 0) cl->cols[cl->ncols - 1].n_slices++;
}

static float para_next_min_height(const Chapter *ch, int pi, const ReaderConfig *cfg, float col_w, float col_h) {
    for (int j = pi + 1; j < ch->nparas; j++) {
        const Para *np = &ch->paras[j];
        if (np->kind == PARA_HR) continue;
        if (np->kind == PARA_IMAGE) return col_h * 0.35f;
        if (np->len > 0) {
            ParaStyleInfo nsi;
            layout_para_style(np, cfg, col_w, &nsi);
            float h = 2.2f * nsi.size * nsi.line_factor;
            if (h > col_h * 0.5f) h = col_h * 0.5f;
            return h;
        }
    }
    return 0;
}

bool layout_chapter(Gfx *g, Book *b, int chapter_idx, const ReaderConfig *cfg, float col_w, float col_h,
                    bool scroll, int cols_per_view, ChapterLayout *out) {
    layout_free(out);
    if (!b || chapter_idx < 0 || chapter_idx >= b->nchapters || col_w < 20.0f) return false;
    const Chapter *ch = &b->chapters[chapter_idx];
    out->chapter = chapter_idx;
    out->view_mode = scroll ? 1 : 0;
    out->cols_per_view = scroll ? 1 : (cols_per_view < 1 ? 1 : cols_per_view);
    out->col_w = col_w;
    out->col_h = col_h > 80.0f ? col_h : 80.0f;
    cl_start_col(out);
    float y = 0.0f;
    bool have = false;

    for (int pi = 0; pi < ch->nparas; pi++) {
        const Para *p = &ch->paras[pi];
        if (p->kind == PARA_HR) {
            if (scroll) {
                y += 6.0f;
                cl_add_slice(out, pi, 0, 0, y, 14.0f);
                y += 14.0f + 10.0f;
            } else {
                if (have && y + 26.0f > out->col_h) {
                    cl_start_col(out);
                    y = 0.0f;
                    have = false;
                }
                cl_add_slice(out, pi, 0, 0, y + 6.0f, 14.0f);
                y += 6.0f + 14.0f + 10.0f;
                have = true;
            }
            continue;
        }
        if (p->kind == PARA_IMAGE) {
            BookImage *im = (p->image_idx >= 0 && p->image_idx < b->nimages) ? &b->images[p->image_idx] : NULL;
            bool full = (p->flags & PARAF_FULLPAGE) || b->is_comic;
            float spacing = cfg->font_size * 0.7f;
            if (scroll) {
                float h;
                if (im) {
                    float fit_w = col_w;
                    float ratio = (float)im->h / (float)im->w;
                    h = fit_w * ratio;
                    float maxh = full ? out->col_h * 1.25f : out->col_h * 0.85f;
                    if (h > maxh) h = maxh;
                } else h = 180.0f;
                if (h < 40.0f) h = 40.0f;
                cl_add_slice(out, pi, 0, 0, y, h);
                y += h + spacing;
                have = true;
            } else if (full) {
                if (have) {
                    cl_start_col(out);
                    y = 0.0f;
                    have = false;
                }
                cl_add_slice(out, pi, 0, 0, 0.0f, out->col_h);
                have = true;
                cl_start_col(out);
                y = 0.0f;
                have = false;
            } else {
                float h;
                if (im) {
                    float max_w = col_w, max_h = out->col_h * 0.74f;
                    float s = max_w / (float)im->w;
                    float s2 = max_h / (float)im->h;
                    if (s2 < s) s = s2;
                    h = im->h * s;
                } else h = 180.0f;
                if (h < 40.0f) h = 40.0f;
                if (have && y + h + spacing > out->col_h + 0.5f) {
                    cl_start_col(out);
                    y = 0.0f;
                    have = false;
                }
                cl_add_slice(out, pi, 0, 0, y, h);
                y += h + spacing;
                have = true;
            }
            continue;
        }
        if (p->len == 0) continue;
        ParaStyleInfo si;
        layout_para_style(p, cfg, col_w, &si);
        IDWriteTextLayout *layout = layout_make_para_layout(g, ch, p, cfg, cfg->font_size, si.width, &si);
        if (!layout) continue;
        int nlines = 0;
        float *tops = NULL, *heights = NULL, *unused_tops = NULL, total_h = 0;
        layout_get_lines(layout, &nlines, &unused_tops, &heights, &total_h);
        (void)tops;
        layout->lpVtbl->Release(layout);
        if (nlines <= 0 || !heights) {
            free(unused_tops);
            free(heights);
            continue;
        }
        if (scroll) {
            float before = y > 0.5f ? si.before : 0.0f;
            cl_add_slice(out, pi, 0, nlines, y + before, total_h);
            y += before + total_h + si.after;
            have = true;
            free(unused_tops);
            free(heights);
            continue;
        }
        float before = have ? si.before : 0.0f;
        /* heading keep-with-next */
        bool heading = p->kind == PARA_H1 || p->kind == PARA_H2 || p->kind == PARA_H3 || p->kind == PARA_H4;
        if (have && heading) {
            float need_next = para_next_min_height(ch, pi, cfg, col_w, out->col_h);
            if (y + before + total_h + need_next > out->col_h + 0.5f) {
                cl_start_col(out);
                y = 0.0f;
                have = false;
                before = 0.0f;
            }
        }
        if (have && y + before + heights[0] > out->col_h + 0.5f) {
            cl_start_col(out);
            y = 0.0f;
            have = false;
            before = 0.0f;
        }
        y += before;
        int li = 0;
        while (li < nlines) {
            float avail = out->col_h - y;
            if (avail < 2.0f && have) {
                cl_start_col(out);
                y = 0.0f;
                avail = out->col_h;
                have = false;
            }
            int k = 0;
            float hsum = 0.0f;
            while (li + k < nlines) {
                float lh = heights[li + k];
                if (k > 0 && hsum + lh > avail + 0.01f) break;
                if (k == 0 && lh > avail && have) break;
                hsum += lh;
                k++;
            }
            if (k == 0) {
                cl_start_col(out);
                y = 0.0f;
                have = false;
                continue;
            }
            cl_add_slice(out, pi, li, k, y, hsum);
            y += hsum;
            have = true;
            li += k;
            if (li < nlines) {
                cl_start_col(out);
                y = 0.0f;
                have = false;
            }
        }
        if (have && y > 0.0f) y += si.after;
        free(unused_tops);
        free(heights);
    }

    if (scroll) {
        out->ncols = 1;
        out->cols[0].first_slice = 0;
        out->cols[0].n_slices = out->nslices;
        out->scroll_h = y;
    } else {
        while (out->ncols > 1 && out->cols[out->ncols - 1].n_slices == 0) out->ncols--;
        /* recompute first_slice/n_slices consistency for surviving columns */
        out->scroll_h = 0;
    }
    out->valid = true;
    return true;
}