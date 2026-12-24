#ifndef LEAFREAD_UI_H
#define LEAFREAD_UI_H

#include "util.h"
#include "gfx.h"
#include "config.h"
#include "book.h"
#include "reader.h"

struct App;

#define TOPBAR_H 48.0f
#define SIDEBAR_W 324.0f
#define MAX_HITS 700
#define UI_MAX_FONTS 512
#define FONT_DROP_VISIBLE 9

enum HitId {
    HIT_NONE = 0,
    HIT_WIN_MIN, HIT_WIN_MAX, HIT_WIN_CLOSE,
    /* library */
    HIT_LIB_IMPORT, HIT_LIB_SEARCH_BOX, HIT_LIB_SORT, HIT_LIB_VIEW_GRID, HIT_LIB_VIEW_LIST,
    HIT_BOOK_OPEN, HIT_BOOK_MORE, HIT_CONTINUE_OPEN, HIT_EMPTY_IMPORT, HIT_LIB_CLEAR_SEARCH,
    HIT_SORT_OPTION, HIT_POPUP_BG,
    /* reader topbar */
    HIT_BACK_LIB, HIT_TOGGLE_SIDEBAR, HIT_HISTORY_BACK, HIT_READER_SEARCH_BTN, HIT_BOOKMARK_BTN,
    HIT_SETTINGS_BTN, HIT_HELP_BTN,
    /* sidebar */
    HIT_SIDEBAR_TAB, HIT_TOC_ENTRY, HIT_TOC_COLLAPSE_ALL, HIT_SEARCH_RESULT, HIT_ANNO_ENTRY, HIT_BKM_ENTRY,
    HIT_SIDEBAR_SEARCH_BOX, HIT_SIDEBAR_CLEAR,
    /* viewer */
    HIT_PAGE_PREV, HIT_PAGE_NEXT, HIT_SEEK,
    HIT_TOOL_HL, HIT_TOOL_COPY, HIT_TOOL_NOTE, HIT_TOOL_DELETE,
    /* modal generic */
    HIT_MODAL_BACKDROP, HIT_MODAL_CLOSE,
    HIT_SETTINGS_TAB, HIT_MODE_OPTION, HIT_THEME_CARD,
    HIT_FONT_DROPDOWN, HIT_FONT_ITEM, HIT_STEPPER,
    HIT_SEG_OPTION,
    HIT_CONFIRM_REMOVE, HIT_CANCEL_REMOVE, HIT_NOTE_SAVE, HIT_NOTE_CANCEL, HIT_HELP_CLOSE,
    HIT_HELP_OK,
    HIT_SCROLLBAR
};

enum HitFlags { HF_NONE = 0, HF_HAND = 1, HF_IBEAM = 2 };

enum ModalId { MODAL_NONE = 0, MODAL_SETTINGS, MODAL_HELP, MODAL_REMOVE, MODAL_NOTE };
enum EditKind { EDIT_NONE = 0, EDIT_LIB_SEARCH, EDIT_READER_SEARCH, EDIT_NOTE };

enum StepperId { STEP_FONT_SIZE = 0, STEP_LINE_HEIGHT, STEP_PARA_SPACE, STEP_MARGIN };
enum SegId {
    SEG_ALIGN_LEFT = 0, SEG_ALIGN_JUSTIFY,
    SEG_COLS_AUTO = 0, SEG_COLS_SINGLE, SEG_COLS_DOUBLE,
    SEG_VIEW_PAGED = 0, SEG_VIEW_SCROLL,
    SEG_MODE_LIGHT = 0, SEG_MODE_DARK, SEG_MODE_SYSTEM,
    SEG_TAB_APPEARANCE = 0, SEG_TAB_TYPOGRAPHY
};

typedef struct HitRegion {
    int id;
    RectF r;
    int param, param2;
    int flags;
} HitRegion;

typedef struct SegAnim {
    int hit_id, group;
    int last, from;
    int64_t start_ms;
} SegAnim;

typedef struct ScrollGeom {
    bool valid;
    float y, h, content_h, view_h, scroll;
} ScrollGeom;

typedef struct UiState {
    int view;                /* 0 library, 1 reader */
    HitRegion hits[MAX_HITS];
    int nhits;
    int hover_id, hover_param;
    float mouse_x, mouse_y;
    bool mouse_in;
    int cursor;              /* 0 arrow, 1 hand, 2 ibeam */
    bool dirty;
    int64_t hover_since_ms;  /* hover fade-in start */
    int64_t last_dirty_ms;   /* last invalidate request (idle working-set trim) */
    int64_t last_paint_ms;   /* last completed frame */
    int64_t last_trim_ms;    /* last idle working-set trim */

    /* lightweight motion / polish (all time-based, 60 Hz timer while active) */
    int64_t modal_open_ms;
    int64_t view_anim_ms;
    int last_view;           /* -1 until first frame */
    int64_t sidebar_anim_ms;
    int sidebar_anim_prev;
    int sb_tab_from, sb_tab_drawn;
    int64_t sb_tab_ms;
    SegAnim seg_anim[20];

    /* library */
    float lib_scroll;
    float lib_content_h, lib_view_h;
    wchar_t lib_query[128];
    bool sort_menu_open;

    /* reader sidebar */
    int sidebar_tab;         /* 0 toc, 1 search, 2 annotations, 3 bookmarks */
    float sb_scroll[4];
    float sb_content_h, sb_view_h;

    /* draggable scrollbars (slots: 0 library, 1..4 sidebar tabs, 5 font drop, 6 help) */
    ScrollGeom scr_geom[8];
    int sb_drag_slot;        /* -1 when idle */
    float sb_drag_grab;      /* pointer offset from thumb top */
    float sb_drag_y, sb_drag_h, sb_drag_bh, sb_drag_maxs;
    bool seek_dragging;
    float seek_last_frac;
    RectF seek_rect;

    /* collapsible TOC tree */
    unsigned char *toc_collapsed;
    int toc_cap;
    int *toc_rows;
    int toc_rows_cap;
    int toc_nrows;
    const Book *toc_book;
    int toc_last_active;

    /* modals */
    int modal;
    int modal_param;         /* book index for remove, annotation id for note */
    int settings_tab;
    bool font_drop_open;
    float font_drop_scroll;
    float help_scroll;
    int nfonts;
    bool font_list_loaded;
    wchar_t fonts[UI_MAX_FONTS][64];
    wchar_t font_names[UI_MAX_FONTS][64];

    /* note modal */
    int note_ann_id;
    wchar_t note_quote[160];

    /* native EDIT children: 1=lib search, 2=reader search, 3=note */
    HWND edits[4];
    int edit_focus;
    int want_focus_edit;
    bool edit_syncing;
    HFONT edit_font;
    HBRUSH edit_brush;
    COLORREF edit_bg_ref;
    RectF edit_rect[4];
    bool edit_rect_ok[4];

    /* toast */
    wchar_t toast[160];
    int64_t toast_start_ms;
    int64_t toast_until;

    bool maximized;
} UiState;

/* ---------- lifecycle / events ---------- */
void ui_init(struct App *a);
void ui_shutdown(struct App *a);
void ui_invalidate(struct App *a);
void ui_render_now(struct App *a);
void ui_toast(struct App *a, const wchar_t *fmt, ...);
void ui_open_modal(struct App *a, int modal, int param);
void ui_close_modal(struct App *a);
void ui_release_focus(struct App *a);
void ui_ensure_font_list(struct App *a);
bool ui_anim_tick(struct App *a);

void ui_on_mouse_move(struct App *a, float x, float y);
void ui_on_mouse_leave(struct App *a);
void ui_on_lbutton_down(struct App *a, float x, float y, bool dbl);
void ui_on_lbutton_up(struct App *a, float x, float y);
void ui_on_rbutton_down(struct App *a, float x, float y);
void ui_on_wheel(struct App *a, float x, float y, int delta);
bool ui_handle_hotkey(struct App *a, const char *action);
void ui_on_edit_change(struct App *a, int kind);
void ui_on_edit_key(struct App *a, int kind, WPARAM vk);
void ui_edit_sync(struct App *a);
void ui_reset_toc_state(struct App *a);

/* ---------- drawing helpers (shared with views.c) ---------- */
bool ui_is_hover(struct App *a, int id, int param);
void ui_hit(struct App *a, int id, RectF r, int param, int param2, int flags);
HitRegion *ui_hit_test(struct App *a, float x, float y);
float ui_text(struct App *a, const wchar_t *s, RectF r, float size, int weight, Color col, int align,
              int valign, int wrap, int trim);
float ui_text_w(struct App *a, const wchar_t *s, float size, int weight, float max_w);
bool ui_hover_any(struct App *a, int id, int param);
void ui_draw_search_box(struct App *a, RectF r, bool focused, const wchar_t *placeholder, bool show_placeholder);
void ui_register_edit_rect(struct App *a, int kind, RectF r);

#endif