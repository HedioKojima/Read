#ifndef LEAFREAD_READER_H
#define LEAFREAD_READER_H

#include "book.h"
#include "config.h"
#include "layout.h"

struct App;

typedef struct SearchResult {
    int chapter;
    uint32_t off, len;
    wchar_t snippet[96];
} SearchResult;

typedef struct Loc {
    int chapter;
    uint32_t off;
} Loc;

typedef struct PCache {
    bool used;
    int para;
    IDWriteTextLayout *layout;
    int nlines;
    float *tops, *heights;
    float total_h;
    float indent_left;
    float width;
    float size;
    float line_factor;
    uint32_t stamp;
} PCache;

#define READER_PCACHE 64
#define READER_MAX_RESULTS 200

typedef struct Reader {
    Book *book;
    int chapter;
    uint32_t off;
    ChapterLayout cl;
    bool layout_ready;

    /* geometry in client DIP coordinates */
    float view_x, view_y, view_w, view_h;   /* reading viewport (excluding topbar/sidebar/footer) */
    float col_x0, col_y0;                   /* top-left of content box */
    float col_w, col_h;
    float col_gap;
    int cpv;
    bool scroll;
    int page;
    float scroll_y;

    /* view cache */
    uint32_t geom_sig;
    PCache pcache[READER_PCACHE];
    int npcache;
    uint32_t tick;

    /* selection */
    bool sel_active, sel_dragging;
    int sel_chapter;
    uint32_t sel_anchor, sel_start, sel_end;
    int selected_ann_id;
    int mouse_para;
    uint32_t mouse_off;
    bool mouse_on_text;

    /* search */
    SearchResult results[READER_MAX_RESULTS];
    int nresults;
    wchar_t query[128];
    int search_hl_chapter;
    uint32_t search_hl_start, search_hl_end;
    bool search_pending;
    int64_t search_due_ms;
    wchar_t pending_query[160];

    /* history */
    Loc hist[64];
    int nhist;
    bool suppress_hist;

    int64_t last_loc_emit_ms;
    int64_t page_anim_ms;   /* timestamp of the latest page/scroll jump (soft fade-in) */
    uint32_t img_frame;     /* frame sequence for bitmap LRU protection */
} Reader;

void reader_init(Reader *r);
void reader_shutdown(struct App *a);
bool reader_open(struct App *a, Book *b);
void reader_close(struct App *a);

void reader_ensure_layout(struct App *a, float vx, float vy, float vw, float vh);
void reader_draw(struct App *a);
void reader_relayout(struct App *a);
void reader_go_to(struct App *a, int chapter, uint32_t off, bool exact, bool record_hist);
void reader_next(struct App *a);
void reader_prev(struct App *a);
void reader_history_back(struct App *a);
void reader_seek_fraction(struct App *a, float frac);
void reader_font_delta(struct App *a, float d);
void reader_font_reset(struct App *a);
void reader_toggle_bookmark(struct App *a);
void reader_scroll_by(struct App *a, float dy);
float reader_scroll_max(struct App *a);
bool reader_toc_jump(struct App *a, int toc_idx);

void reader_search_update(struct App *a, const wchar_t *query);
void reader_search_schedule(struct App *a, const wchar_t *query);
void reader_search_flush(struct App *a);
void reader_search_tick(struct App *a);
bool reader_hit(struct App *a, float mx, float my, int *para, uint32_t *off, bool *on_text);
void reader_sel_clear(struct App *a);
void reader_sel_begin_at(struct App *a);
void reader_sel_update_at(struct App *a, float mx, float my);
void reader_sel_end(struct App *a);
bool reader_selection_text(struct App *a, wchar_t **out);
bool reader_annotation_add(struct App *a, int color);
bool reader_annotation_remove_selected(struct App *a);
void reader_annotation_set_note(struct App *a, int id, const char *note_utf8);
Annotation *reader_annotation_at(struct App *a, int chapter, uint32_t off);
bool reader_link_at(struct App *a, int chapter, uint32_t off, char **href_out);
void reader_activate_href(struct App *a, const char *href);
bool reader_selection_rect(struct App *a, RectF *out);
void reader_save_position(struct App *a);
double reader_progress(struct App *a);
void reader_page_info(struct App *a, int *global_page, int *total_pages, double *book_progress,
                      int *chapter_page, int *chapter_pages);

#endif