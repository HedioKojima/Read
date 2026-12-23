#include "config.h"
#include <string.h>

const uint32_t HIGHLIGHT_RGB[MAX_HIGHLIGHTS] = {
    0xFFD866, 0xA7E8BD, 0xA9CCFF, 0xFFB3C7, 0xD6B8FF
};

void config_set_defaults(ReaderConfig *c) {
    memset(c, 0, sizeof(*c));
    strcpy(c->theme, "default");
    c->theme_mode = 0;
    wcscpy(c->font, L"Microsoft YaHei UI");
    c->font_size = 19.0f;
    c->line_height = 1.7f;
    c->para_spacing = 0.65f;
    c->margin = 56.0f;
    c->columns = 0;
    c->view_mode = 0;
    c->justify = 1;
    c->first_line_indent = 1;
    c->sidebar_visible = 1;
    c->library_view = 0;
    c->library_sort = 0;
    c->win_w = 1320;
    c->win_h = 860;
    wcscpy(c->ui_font, L"Microsoft YaHei UI");
    wcscpy(c->cjk_font, L"Microsoft YaHei UI");
    wcscpy(c->mono_font, L"Consolas");
}

bool config_effective_dark(const ReaderConfig *c) {
    if (c->theme_mode == 1) return true;
    if (c->theme_mode == 0) return false;
    HKEY hk = NULL;
    DWORD val = 1, size = sizeof(val), type = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &hk) == ERROR_SUCCESS) {
        RegQueryValueExW(hk, L"AppsUseLightTheme", NULL, &type, (LPBYTE)&val, &size);
        RegCloseKey(hk);
    }
    return val == 0;
}

static Color mix_alpha(Color a, Color b, float t) {
    Color c = color_mix(a, b, t);
    c.a = 1.0f;
    return c;
}

void palette_build(Palette *p, const ThemeDef *t, bool dark) {
    memset(p, 0, sizeof(*p));
    p->dark = dark;
    p->bg = color_opaque(dark ? t->dark_bg : t->light_bg);
    p->fg = color_opaque(dark ? t->dark_fg : t->light_fg);
    p->primary = color_opaque(dark ? t->dark_primary : t->light_primary);
    p->panel = mix_alpha(p->bg, p->fg, dark ? 0.055f : 0.035f);
    p->panel_alt = mix_alpha(p->bg, p->fg, dark ? 0.095f : 0.06f);
    p->border = mix_alpha(p->bg, p->fg, dark ? 0.15f : 0.12f);
    p->hover = mix_alpha(p->bg, p->fg, dark ? 0.10f : 0.065f);
    p->fg_muted = mix_alpha(p->fg, p->bg, 0.40f);
    p->fg_faint = mix_alpha(p->fg, p->bg, 0.58f);
    p->accent_soft = mix_alpha(p->bg, p->primary, dark ? 0.20f : 0.13f);
    p->selection = mix_alpha(p->bg, p->primary, dark ? 0.36f : 0.26f);
    p->overlay = color_hex(0x000000, dark ? 0.58f : 0.38f);
    p->shadow = color_hex(0x000000, dark ? 0.45f : 0.18f);
}

void theme_set_from_palette(ThemeDef *t, const wchar_t *id, const wchar_t *name, Color bg, Color fg, Color primary,
                            bool dark) {
    if (!t) return;
    if (!dark) {
        t->light_bg = color_opaque(bg);
        t->light_fg = color_opaque(fg);
        t->light_primary = color_opaque(primary);
    } else {
        t->dark_bg = color_opaque(bg);
        t->dark_fg = color_opaque(fg);
        t->dark_primary = color_opaque(primary);
    }
    if (id) {
        char *u = wide_to_utf8(id);
        if (u) {
            strncpy(t->id, u, sizeof(t->id) - 1);
            t->id[sizeof(t->id) - 1] = 0;
            free(u);
        }
        wide_copy(t->name, ARRAY_LEN(t->name), name ? name : id);
    }
    /* ensure all fields have alpha 1 */
    t->light_bg.a = t->light_fg.a = t->light_primary.a = 1.0f;
    t->dark_bg.a = t->dark_fg.a = t->dark_primary.a = 1.0f;
}

Color highlight_color(int idx, bool dark, bool for_text) {
    if (idx < 0 || idx >= MAX_HIGHLIGHTS) idx = 0;
    Color c = color_hex(HIGHLIGHT_RGB[idx], dark ? 0.34f : 0.62f);
    if (!for_text) return c;
    return color_hex(HIGHLIGHT_RGB[idx], dark ? 0.96f : 0.92f);
}