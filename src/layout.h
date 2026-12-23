#ifndef LEAFREAD_LAYOUT_H
#define LEAFREAD_LAYOUT_H

#include "book.h"
#include "config.h"

#define LAYOUT_COLUMN_GAP 56.0f

typedef struct LayoutSlice {
    int para;
    int first_line;
    int line_count;
    float y, h;          /* relative to column content box top */
} LayoutSlice;

typedef struct LayoutColumn {
    int first_slice;
    int n_slices;
} LayoutColumn;

typedef struct ChapterLayout {
    int chapter;
    int view_mode;       /* 0 paged, 1 scroll */
    int cols_per_view;
    float col_w, col_h;
    int ncols;
    LayoutColumn *cols;
    int cap_cols;
    LayoutSlice *slices;
    int nslices, cap_slices;
    float scroll_h;
    bool valid;
} ChapterLayout;

typedef struct ParaStyleInfo {
    float size;
    float line_factor;
    float before, after;
    float indent_left, indent_right;
    float width;         /* text box width = col_w - indents */
    int align;           /* GFX_ALIGN_* */
    int weight;
    bool is_code;
} ParaStyleInfo;

void layout_free(ChapterLayout *cl);
int layout_columns_per_view(const ReaderConfig *cfg, float content_w);
float layout_column_width(const ReaderConfig *cfg, float content_w, int cpv);
void layout_para_style(const Para *p, const ReaderConfig *cfg, float col_w, ParaStyleInfo *si);
/* Number of synthetic full-width spaces prepended to the paragraph layout (0 or 2).
   The chapter text itself is never modified; see reader.c for offset mapping. */
int layout_para_prefix(const Chapter *ch, const Para *p, const ReaderConfig *cfg);
IDWriteTextLayout *layout_make_para_layout(Gfx *g, const Chapter *ch, const Para *p, const ReaderConfig *cfg,
                                           float base_size, float width, const ParaStyleInfo *si);
bool layout_get_lines(IDWriteTextLayout *layout, int *out_nlines, float **out_tops, float **out_heights,
                      float *out_total);
bool layout_chapter(Gfx *g, Book *b, int chapter_idx, const ReaderConfig *cfg, float col_w, float col_h,
                    bool scroll, int cols_per_view, ChapterLayout *out);
void layout_image_rect(int iw, int ih, RectF box, RectF *out);

#endif