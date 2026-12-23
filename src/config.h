#ifndef LEAFREAD_CONFIG_H
#define LEAFREAD_CONFIG_H

#include "util.h"
#include "gfx.h"

#define MAX_THEMES 32
#define MAX_HOTKEYS 64
#define MAX_HIGHLIGHTS 5

extern const uint32_t HIGHLIGHT_RGB[MAX_HIGHLIGHTS];

typedef struct ThemeDef {
    char id[24];
    wchar_t name[32];
    Color light_bg, light_fg, light_primary;
    Color dark_bg, dark_fg, dark_primary;
} ThemeDef;

typedef struct Hotkey {
    wchar_t chord[64];
    char action[32];
    wchar_t desc[48];
} Hotkey;

typedef struct ReaderConfig {
    char theme[24];
    int theme_mode;        /* 0 light, 1 dark, 2 system */
    wchar_t font[64];
    float font_size;
    float line_height;
    float para_spacing;
    float margin;
    int columns;           /* 0 auto, 1 single, 2 double */
    int view_mode;         /* 0 paged, 1 scroll */
    int justify;
    int first_line_indent; /* indent Chinese body paragraphs by 2 full-width spaces */
    int sidebar_visible;
    int library_view;      /* 0 grid, 1 list */
    int library_sort;      /* 0 recent, 1 added, 2 title, 3 author */
    int win_w, win_h;      /* logical size */

    /* runtime only (not persisted) */
    wchar_t ui_font[64];
    wchar_t cjk_font[64];
    wchar_t mono_font[64];
} ReaderConfig;

typedef struct Palette {
    Color bg;
    Color fg;
    Color primary;
    Color panel;
    Color panel_alt;
    Color border;
    Color fg_muted;
    Color fg_faint;
    Color hover;
    Color accent_soft;
    Color selection;
    Color overlay;
    Color shadow;
    bool dark;
} Palette;

void config_set_defaults(ReaderConfig *c);
bool config_effective_dark(const ReaderConfig *c);
void palette_build(Palette *p, const ThemeDef *t, bool dark);
void theme_set_from_palette(ThemeDef *t, const wchar_t *id, const wchar_t *name, Color bg, Color fg, Color primary,
                            bool dark);
Color highlight_color(int idx, bool dark, bool for_text);

#endif