#ifndef LEAFREAD_APP_H
#define LEAFREAD_APP_H

#include "util.h"
#include "gfx.h"
#include "config.h"
#include "book.h"
#include "reader.h"
#include "ui.h"
#include "lua.h"

typedef struct App {
    HINSTANCE inst;
    HWND hwnd;
    bool closing;

    Gfx gfx;
    UINT dpi;
    float scale;
    int px_w, px_h;

    ReaderConfig cfg;
    Palette pal;
    Palette pal_from;      /* palette transition */
    Palette pal_target;
    int64_t pal_anim_start;
    bool pal_anim_active;
    ThemeDef themes[MAX_THEMES];
    int nthemes;
    Hotkey hotkeys[MAX_HOTKEYS];
    int nhotkeys;

    lua_State *L;
    bool lua_ok;

    wchar_t *data_dir, *lib_dir, *cover_dir, *books_dir, *scripts_dir, *log_path;

    Book **books;
    int nbooks, cap_books;

    Reader reader;
    UiState ui;

    bool config_dirty, library_dirty, book_dirty;
    int64_t config_dirty_at, library_dirty_at, book_dirty_at;
    bool data_fallback;   /* portable exe-dir data folder was not writable */
} App;

static inline void app_mark_dirty(App *a) {
    if (!a) return;
    a->ui.dirty = true;
    a->ui.last_dirty_ms = now_ms();
    if (a->hwnd) InvalidateRect(a->hwnd, NULL, FALSE);
}

/* implemented in main.c / actions */
void app_refresh(App *a);
void app_do_action(App *a, const char *action, int param, int param2);
void app_import_dialog(App *a);
int app_import_paths(App *a, wchar_t **paths, int count, bool open_first);
void app_open_book(App *a, Book *b);
void app_back_to_library(App *a);
Book *app_find_book(App *a, const char *id);
void app_apply_theme(App *a, bool emit);
void app_update_window_attrs(App *a);
void app_rebuild_edit_font(App *a);
const wchar_t *app_ui_font(App *a);
bool app_handle_chord_key(App *a, WPARAM vk);

#endif