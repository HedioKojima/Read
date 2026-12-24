#include "util.h"
#include <combaseapi.h>
#include <commdlg.h>
#include <windowsx.h>
#include <shellapi.h>
#include "app.h"
#include "ui.h"
#include "store.h"
#include "icons.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

#define IDI_APP 1
#define WNDCLASS_NAME L"LeafReadMainWindow"
#define TIMER_ID 1
#define TIMER_ANIM 2
#define MIN_WIN_W 960
#define MIN_WIN_H 640

static App *g_app = NULL;

static void trim_working_set_now(void);

static App *app_of(HWND hwnd) {
    return (App *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
}

static float app_scale_of(App *a) { return (a && a->scale > 0.1f) ? a->scale : 1.0f; }

/* ---------- DPI helpers (resolve dynamically for Wine compatibility) ---------- */
typedef UINT(WINAPI *GetDpiForWindowFn)(HWND);
typedef UINT(WINAPI *GetDpiForSystemFn)(void);
typedef BOOL(WINAPI *SetDpiAwarenessCtxFn)(HANDLE);

static UINT query_dpi(HWND hwnd) {
    static GetDpiForWindowFn fn_win = NULL;
    static GetDpiForSystemFn fn_sys = NULL;
    static bool tried = false;
    if (!tried) {
        tried = true;
        HMODULE u = GetModuleHandleW(L"user32.dll");
        if (u) {
            fn_win = (GetDpiForWindowFn)(void *)GetProcAddress(u, "GetDpiForWindow");
            fn_sys = (GetDpiForSystemFn)(void *)GetProcAddress(u, "GetDpiForSystem");
        }
    }
    if (hwnd && fn_win) {
        UINT d = fn_win(hwnd);
        if (d >= 72) return d;
    }
    if (fn_sys) {
        UINT d = fn_sys();
        if (d >= 72) return d;
    }
    HDC dc = GetDC(NULL);
    UINT d = 96;
    if (dc) { d = (UINT)GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(NULL, dc); }
    if (d < 72 || d > 480) d = 96;
    return d;
}

static void init_dpi_awareness(void) {
    static bool done = false;
    if (done) return;
    done = true;
    HMODULE u = GetModuleHandleW(L"user32.dll");
    if (u) {
        SetDpiAwarenessCtxFn fn = (SetDpiAwarenessCtxFn)(void *)GetProcAddress(u, "SetProcessDpiAwarenessContext");
        if (fn) {
            /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == -4 */
            if (fn((HANDLE)(intptr_t)-4)) return;
            if (fn((HANDLE)(intptr_t)-3)) return;
        }
    }
    SetProcessDPIAware();
}

/* ---------- window helpers ---------- */
static void sync_surface(App *a) {
    if (!a || !a->hwnd) return;
    RECT rc;
    GetClientRect(a->hwnd, &rc);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w < 1 || h < 1) return;
    UINT dpi = query_dpi(a->hwnd);
    if (dpi < 72) dpi = 96;
    float old_scale = a->scale;
    a->px_w = w;
    a->px_h = h;
    a->dpi = dpi;
    a->scale = (float)dpi / 96.0f;
    bool gfx_ready = a->gfx.d2d != NULL;
    if (gfx_ready) gfx_resize(&a->gfx, w, h, dpi);
    a->ui.maximized = IsZoomed(a->hwnd) != 0;
    if (gfx_ready && fabsf(old_scale - a->scale) > 0.001f) app_rebuild_edit_font(a);
    app_mark_dirty(a);
}

static void update_window_title(App *a) {
    if (!a || !a->hwnd) return;
    wchar_t title[320];
    Book *b = a->reader.book;
    if (a->ui.view == 1 && b && b->title && b->title[0])
        _snwprintf(title, 320, L"%ls — %ls", b->title, LEAFREAD_NAME);
    else
        _snwprintf(title, 320, L"%ls", LEAFREAD_NAME);
    title[319] = 0;
    SetWindowTextW(a->hwnd, title);
}

static void apply_config_window_size(App *a) {
    if (!a || !a->hwnd) return;
    float sc = app_scale_of(a);
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int ww = wa.right - wa.left, wh = wa.bottom - wa.top;
    int cw = (int)roundf((float)a->cfg.win_w * sc);
    int ch = (int)roundf((float)a->cfg.win_h * sc);
    int minw = (int)roundf(MIN_WIN_W * sc), minh = (int)roundf(MIN_WIN_H * sc);
    if (cw < minw) cw = minw;
    if (ch < minh) ch = minh;
    if (cw > ww) cw = ww;
    if (ch > wh) ch = wh;
    int x = wa.left + (ww - cw) / 2;
    int y = wa.top + (wh - ch) / 2;
    SetWindowPos(a->hwnd, NULL, x, y, cw, ch, SWP_NOZORDER | SWP_NOACTIVATE);
}

void app_update_window_attrs(App *a) {
    if (!a || !a->hwnd) return;
    typedef HRESULT(WINAPI *DwmSetAttrFn)(HWND, DWORD, LPCVOID, DWORD);
    static DwmSetAttrFn fn = NULL;
    static bool tried = false;
    if (!tried) {
        tried = true;
        HMODULE m = LoadLibraryW(L"dwmapi.dll");
        if (m) fn = (DwmSetAttrFn)(void *)GetProcAddress(m, "DwmSetWindowAttribute");
    }
    if (!fn) return;
    BOOL dark = a->pal.dark ? TRUE : FALSE;
    if (FAILED(fn(a->hwnd, 20, &dark, sizeof(dark)))) fn(a->hwnd, 19, &dark, sizeof(dark));
    int corner = 2; /* DWMWCP_ROUND */
    fn(a->hwnd, 33, &corner, sizeof(corner));
    COLORREF bc = color_ref(a->pal.border);
    fn(a->hwnd, 34, &bc, sizeof(bc));
    COLORREF cc = color_ref(a->pal.bg);
    fn(a->hwnd, 35, &cc, sizeof(cc));
}

/* ---------- theme / fonts ---------- */
const wchar_t *app_ui_font(App *a) {
    return (a && a->cfg.ui_font[0]) ? a->cfg.ui_font : L"Segoe UI";
}

void app_rebuild_edit_font(App *a) {
    if (!a) return;
    UiState *u = &a->ui;
    if (u->edit_font) { DeleteObject(u->edit_font); u->edit_font = NULL; }
    if (u->edit_brush) { DeleteObject(u->edit_brush); u->edit_brush = NULL; }
    float px = roundf(14.0f * app_scale_of(a));
    if (px < 8) px = 8;
    u->edit_font = CreateFontW(-(int)px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_DONTCARE, app_ui_font(a));
    for (int k = 1; k <= 3; k++) {
        if (u->edits[k] && u->edit_font) {
            SendMessageW(u->edits[k], WM_SETFONT, (WPARAM)u->edit_font, TRUE);
            InvalidateRect(u->edits[k], NULL, TRUE);
        }
    }
    u->edit_brush = CreateSolidBrush(color_ref(a->pal.panel_alt));
    u->edit_bg_ref = color_ref(a->pal.panel_alt);
    if (a->hwnd) {
        for (int k = 1; k <= 3; k++) if (u->edits[k] && IsWindowVisible(u->edits[k])) InvalidateRect(u->edits[k], NULL, TRUE);
    }
}

void app_apply_theme(App *a, bool emit) {
    if (!a) return;
    Palette old = a->pal;
    store_apply_theme(a);
    if (a->gfx.d2d) gfx_clear_brush_cache(&a->gfx);
    if (a->gfx.d2d && old.bg.a > 0.01f &&
        (fabsf(old.bg.r - a->pal.bg.r) + fabsf(old.bg.g - a->pal.bg.g) + fabsf(old.bg.b - a->pal.bg.b) +
         fabsf(old.primary.r - a->pal.primary.r) + fabsf(old.primary.g - a->pal.primary.g) +
         fabsf(old.primary.b - a->pal.primary.b)) > 0.01f) {
        a->pal_from = old;
        a->pal_target = a->pal;
        a->pal_anim_start = now_ms();
        a->pal_anim_active = true;
    }
    app_rebuild_edit_font(a);
    app_update_window_attrs(a);
    if (emit) {
        ThemeDef *t = store_active_theme(a);
        store_emit(a, "theme_change", "ss", t ? t->id : "default", a->pal.dark ? "dark" : "light");
    }
    app_mark_dirty(a);
}

void app_refresh(App *a) {
    if (!a) return;
    app_mark_dirty(a);
    if (a->hwnd) UpdateWindow(a->hwnd);
}

static void choose_fonts(App *a) {
    static const wchar_t *ui_cands[] = {
        L"Microsoft YaHei UI", L"微软雅黑 UI", L"Microsoft YaHei", L"微软雅黑",
        L"Noto Sans CJK SC", L"Source Han Sans SC", L"WenQuanYi Micro Hei", L"Segoe UI", L"DejaVu Sans", L"Arial"
    };
    static const wchar_t *read_cands[] = {
        L"Microsoft YaHei", L"微软雅黑", L"Noto Serif CJK SC", L"Noto Sans CJK SC",
        L"SimSun", L"宋体", L"AR PL UMing CN", L"DejaVu Serif", L"Georgia", L"Segoe UI", L"Arial"
    };
    static const wchar_t *cjk_cands[] = {
        L"Microsoft YaHei UI", L"微软雅黑 UI", L"Microsoft YaHei", L"微软雅黑",
        L"Noto Sans CJK SC", L"Noto Serif CJK SC", L"SimSun", L"宋体", L"AR PL UMing CN", L"DejaVu Sans"
    };
    static const wchar_t *mono_cands[] = {
        L"Consolas", L"Cascadia Mono", L"Cascadia Code", L"DejaVu Sans Mono",
        L"Liberation Mono", L"Courier New", L"Noto Sans Mono CJK SC"
    };
    const wchar_t *p;
    p = gfx_pick_installed_font(&a->gfx, ui_cands, ARRAY_LEN(ui_cands), a->cfg.ui_font, ARRAY_LEN(a->cfg.ui_font));
    if (!p || !a->cfg.ui_font[0]) wide_copy(a->cfg.ui_font, ARRAY_LEN(a->cfg.ui_font), L"Segoe UI");
    if (!a->cfg.font[0] || !gfx_font_exists(&a->gfx, a->cfg.font)) {
        p = gfx_pick_installed_font(&a->gfx, read_cands, ARRAY_LEN(read_cands), a->cfg.font, ARRAY_LEN(a->cfg.font));
        if (!p || !a->cfg.font[0]) wide_copy(a->cfg.font, ARRAY_LEN(a->cfg.font), a->cfg.ui_font);
    }
    p = gfx_pick_installed_font(&a->gfx, cjk_cands, ARRAY_LEN(cjk_cands), a->cfg.cjk_font, ARRAY_LEN(a->cfg.cjk_font));
    if (!p || !a->cfg.cjk_font[0]) wide_copy(a->cfg.cjk_font, ARRAY_LEN(a->cfg.cjk_font), a->cfg.ui_font);
    p = gfx_pick_installed_font(&a->gfx, mono_cands, ARRAY_LEN(mono_cands), a->cfg.mono_font, ARRAY_LEN(a->cfg.mono_font));
    if (!p || !a->cfg.mono_font[0]) wide_copy(a->cfg.mono_font, ARRAY_LEN(a->cfg.mono_font), a->cfg.ui_font);
}

/* ---------- app actions ---------- */
static void apply_cfg_change(App *a) {
    store_mark_config_dirty(a);
    if (a->reader.book) reader_relayout(a);
    app_mark_dirty(a);
}

void app_do_action(App *a, const char *action, int param, int param2) {
    (void)param; (void)param2;
    if (!a || !action) return;
    UiState *u = &a->ui;
    Reader *r = &a->reader;
    if (u->modal != MODAL_NONE) {
        if (strcmp(action, "escape") == 0 || strcmp(action, "back") == 0) {
            ui_close_modal(a);
            return;
        }
        return;
    }
    if (strcmp(action, "import") == 0) {
        app_import_dialog(a);
    } else if (strcmp(action, "search") == 0) {
        if (u->view == 0) {
            u->want_focus_edit = EDIT_LIB_SEARCH;
            app_mark_dirty(a);
        } else if (r->book) {
            if (!a->cfg.sidebar_visible) {
                a->cfg.sidebar_visible = 1;
                store_mark_config_dirty(a);
            }
            u->sidebar_tab = 1;
            u->want_focus_edit = EDIT_READER_SEARCH;
            app_mark_dirty(a);
        }
    } else if (strcmp(action, "toggle_sidebar") == 0) {
        if (u->view == 1 && r->book) {
            a->cfg.sidebar_visible = !a->cfg.sidebar_visible;
            store_mark_config_dirty(a);
            if (!a->cfg.sidebar_visible &&
                (u->edit_focus == EDIT_READER_SEARCH || u->want_focus_edit == EDIT_READER_SEARCH))
                ui_release_focus(a);
            app_mark_dirty(a);
        }
    } else if (strcmp(action, "toggle_bookmark") == 0) {
        if (u->view == 1 && r->book) reader_toggle_bookmark(a);
    } else if (strcmp(action, "settings") == 0) {
        ui_open_modal(a, MODAL_SETTINGS, 0);
    } else if (strcmp(action, "help") == 0) {
        ui_open_modal(a, MODAL_HELP, 0);
    } else if (strcmp(action, "escape") == 0) {
        if (u->sort_menu_open) { u->sort_menu_open = false; app_mark_dirty(a); return; }
        if (u->font_drop_open) { u->font_drop_open = false; app_mark_dirty(a); return; }
        if (u->edit_focus != EDIT_NONE || u->want_focus_edit != EDIT_NONE) { ui_release_focus(a); return; }
        if (u->view == 1 && r->book) {
            if (r->sel_active || r->selected_ann_id > 0) { reader_sel_clear(a); return; }
            app_back_to_library(a);
        }
    } else if (strcmp(action, "back") == 0) {
        if (u->view == 1 && r->book) app_back_to_library(a);
    } else if (strcmp(action, "prev_page") == 0) {
        if (u->view == 1 && r->book) reader_prev(a);
    } else if (strcmp(action, "next_page") == 0) {
        if (u->view == 1 && r->book) reader_next(a);
    } else if (strcmp(action, "chapter_start") == 0) {
        if (u->view == 1 && r->book) reader_go_to(a, r->chapter, 0, true, true);
    } else if (strcmp(action, "chapter_end") == 0) {
        if (u->view == 1 && r->book && r->book->loaded) {
            int ch = r->chapter;
            if (ch >= 0 && ch < r->book->nchapters) reader_go_to(a, ch, r->book->chapters[ch].text_len, true, true);
        }
    } else if (strcmp(action, "book_start") == 0) {
        if (u->view == 1 && r->book) reader_go_to(a, 0, 0, true, true);
    } else if (strcmp(action, "book_end") == 0) {
        if (u->view == 1 && r->book && r->book->loaded && r->book->nchapters > 0) {
            int ch = r->book->nchapters - 1;
            reader_go_to(a, ch, r->book->chapters[ch].text_len, true, true);
        }
    } else if (strcmp(action, "font_inc") == 0) {
        if (u->view == 1 && r->book) reader_font_delta(a, 1.0f);
        else ui_toast(a, L"请先打开一本图书");
    } else if (strcmp(action, "font_dec") == 0) {
        if (u->view == 1 && r->book) reader_font_delta(a, -1.0f);
        else ui_toast(a, L"请先打开一本图书");
    } else if (strcmp(action, "font_reset") == 0) {
        if (u->view == 1 && r->book) reader_font_reset(a);
        else ui_toast(a, L"请先打开一本图书");
    } else if (strcmp(action, "history_back") == 0) {
        if (u->view == 1 && r->book) reader_history_back(a);
    }
}

static void clear_edit_text(App *a, int kind) {
    if (kind <= EDIT_NONE || kind >= 4 || !a->ui.edits[kind]) return;
    a->ui.edit_syncing = true;
    SetWindowTextW(a->ui.edits[kind], L"");
    a->ui.edit_syncing = false;
}

void app_open_book(App *a, Book *b) {
    if (!a || !b) return;
    UiState *u = &a->ui;
    if (u->modal != MODAL_NONE) ui_close_modal(a);
    ui_release_focus(a);
    u->sort_menu_open = false;
    u->font_drop_open = false;
    if (!reader_open(a, b)) return;
    /* Free cached covers of other shelf books while reading; they reload from covers/<id>.cov on return. */
    for (int i = 0; i < a->nbooks; i++) {
        Book *ob = a->books[i];
        if (!ob || ob == b) continue;
        gfx_image_free(&ob->cover);
        ob->cover_loaded = false;
        ob->cover_failed = false;
    }
    u->view = 1;
    u->sidebar_tab = 0;
    for (int i = 0; i < 4; i++) u->sb_scroll[i] = 0;
    u->sb_content_h = 0;
    u->sb_view_h = 0;
    ui_reset_toc_state(a);
    clear_edit_text(a, EDIT_READER_SEARCH);
    store_mark_library_dirty(a);
    update_window_title(a);
    app_mark_dirty(a);
    trim_working_set_now();   /* drop parse buffers/file mapping right away; timer re-trims after first paint */
}

void app_back_to_library(App *a) {
    if (!a) return;
    UiState *u = &a->ui;
    if (u->modal != MODAL_NONE) ui_close_modal(a);
    ui_release_focus(a);
    u->sort_menu_open = false;
    u->font_drop_open = false;
    ui_reset_toc_state(a);
    if (a->reader.book) reader_close(a);
    u->view = 0;
    u->sidebar_tab = 0;
    u->want_focus_edit = EDIT_NONE;
    store_mark_library_dirty(a);
    store_flush(a, false);
    update_window_title(a);
    app_mark_dirty(a);
    trim_working_set_now();   /* release chapter text/layout caches immediately on leaving the reader */
}

/* ---------- import ---------- */
void app_import_dialog(App *a) {
    if (!a) return;
    ui_release_focus(a);
    a->ui.sort_menu_open = false;
    wchar_t *buf = xcalloc(65536, sizeof(wchar_t));
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = a->hwnd;
    ofn.lpstrFilter = L"支持的图书 (*.epub;*.txt;*.md;*.html;*.fb2;*.cbz)\0*.epub;*.txt;*.md;*.markdown;*.html;*.xhtml;*.htm;*.fb2;*.cbz\0所有文件 (*.*)\0*.*\0\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = 65536;
    ofn.lpstrTitle = L"导入图书";
    ofn.Flags = OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_HIDEREADONLY;
    ofn.lpstrDefExt = L"epub";
    if (GetOpenFileNameW(&ofn)) {
        wchar_t **paths = xcalloc(512, sizeof(wchar_t *));
        int n = 0;
        size_t l0 = wcslen(buf);
        if (l0 > 0 && buf[l0 + 1] != 0) {
            /* directory + multiple file names */
            const wchar_t *dir = buf;
            const wchar_t *p = buf + l0 + 1;
            while (*p && n < 512) {
                size_t pl = wcslen(p);
                if (pl == 0) break;
                wchar_t *full = xmalloc((l0 + pl + 2) * sizeof(wchar_t));
                wcscpy(full, dir);
                if (full[l0 - 1] != L'\\' && full[l0 - 1] != L'/') wcscat(full, L"\\");
                wcscat(full, p);
                paths[n++] = full;
                p += pl + 1;
            }
        } else if (l0 > 0) {
            paths[n++] = xwcsdup(buf);
        }
        if (n > 0) app_import_paths(a, paths, n, true);
        for (int i = 0; i < n; i++) free(paths[i]);
        free(paths);
    }
    free(buf);
    app_mark_dirty(a);
}

int app_import_paths(App *a, wchar_t **paths, int count, bool open_first) {
    if (!a || !paths || count <= 0) return 0;
    int ok = 0, fail = 0;
    Book *first = NULL;
    wchar_t last_err[256] = {0};
    for (int i = 0; i < count; i++) {
        if (!paths[i] || !paths[i][0]) continue;
        wchar_t err[256] = {0};
        Book *b = store_import_file(a, paths[i], err, ARRAY_LEN(err));
        if (b) {
            ok++;
            if (!first) first = b;
        } else {
            fail++;
            if (err[0]) wide_copy(last_err, ARRAY_LEN(last_err), err);
        }
    }
    store_mark_library_dirty(a);
    store_flush(a, true);
    if (ok > 0) {
        if (open_first && first) app_open_book(a, first);
        if (ok == 1 && first && first->title && first->title[0]) ui_toast(a, L"已导入《%ls》", first->title);
        else if (ok > 1) ui_toast(a, L"已导入 %d 本图书", ok);
        if (fail > 0) ui_toast(a, L"已导入 %d 本，%d 本失败", ok, fail);
    } else if (fail > 0) {
        ui_toast(a, L"导入失败：%ls", last_err[0] ? last_err : L"不支持的文件");
    }
    app_mark_dirty(a);
    return ok;
}

/* ---------- keyboard chords ---------- */
static bool vk_key_name(WPARAM vk, bool shift, wchar_t *out, int cap) {
    out[0] = 0;
    if (vk >= 'A' && vk <= 'Z') { out[0] = (wchar_t)vk; out[1] = 0; return true; }
    if (vk >= '0' && vk <= '9') { out[0] = (wchar_t)vk; out[1] = 0; return true; }
    if (vk >= VK_F1 && vk <= VK_F24) { _snwprintf(out, cap, L"F%d", (int)(vk - VK_F1 + 1)); out[cap - 1] = 0; return true; }
    switch (vk) {
        case VK_SPACE: wide_copy(out, cap, L"Space"); return true;
        case VK_LEFT: wide_copy(out, cap, L"Left"); return true;
        case VK_RIGHT: wide_copy(out, cap, L"Right"); return true;
        case VK_UP: wide_copy(out, cap, L"Up"); return true;
        case VK_DOWN: wide_copy(out, cap, L"Down"); return true;
        case VK_PRIOR: wide_copy(out, cap, L"PageUp"); return true;
        case VK_NEXT: wide_copy(out, cap, L"PageDown"); return true;
        case VK_HOME: wide_copy(out, cap, L"Home"); return true;
        case VK_END: wide_copy(out, cap, L"End"); return true;
        case VK_ESCAPE: wide_copy(out, cap, L"Esc"); return true;
        case VK_RETURN: wide_copy(out, cap, L"Enter"); return true;
        case VK_TAB: wide_copy(out, cap, L"Tab"); return true;
        case VK_BACK: wide_copy(out, cap, L"Backspace"); return true;
        case VK_DELETE: wide_copy(out, cap, L"Delete"); return true;
        case VK_INSERT: wide_copy(out, cap, L"Insert"); return true;
        case VK_OEM_COMMA: wide_copy(out, cap, shift ? L"<" : L","); return true;
        case VK_OEM_PERIOD: wide_copy(out, cap, shift ? L">" : L"."); return true;
        case VK_OEM_PLUS: wide_copy(out, cap, shift ? L"+" : L"="); return true;
        case VK_OEM_MINUS: wide_copy(out, cap, shift ? L"_" : L"-"); return true;
        case VK_OEM_1: wide_copy(out, cap, shift ? L":" : L";"); return true;
        case VK_OEM_2: wide_copy(out, cap, shift ? L"?" : L"/"); return true;
        case VK_OEM_3: wide_copy(out, cap, shift ? L"~" : L"`"); return true;
        case VK_OEM_4: wide_copy(out, cap, shift ? L"{" : L"["); return true;
        case VK_OEM_5: wide_copy(out, cap, shift ? L"|" : L"\\"); return true;
        case VK_OEM_6: wide_copy(out, cap, shift ? L"}" : L"]"); return true;
        case VK_OEM_7: wide_copy(out, cap, shift ? L"\"" : L"'"); return true;
        case VK_OEM_102: wide_copy(out, cap, shift ? L">" : L"\\"); return true;
        default: return false;
    }
}

static void build_chord(wchar_t *buf, int cap, WPARAM vk) {
    buf[0] = 0;
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    bool oem = (vk == VK_OEM_COMMA || vk == VK_OEM_PERIOD || vk == VK_OEM_PLUS || vk == VK_OEM_MINUS ||
                vk == VK_OEM_1 || vk == VK_OEM_2 || vk == VK_OEM_3 || vk == VK_OEM_4 || vk == VK_OEM_5 ||
                vk == VK_OEM_6 || vk == VK_OEM_7 || vk == VK_OEM_102);
    bool shift_in_chord = shift && !oem;
    wchar_t key[32];
    if (!vk_key_name(vk, shift, key, 32)) return;
    if (ctrl) wcscat(buf, L"Ctrl+");
    if (alt) wcscat(buf, L"Alt+");
    if (shift_in_chord) wcscat(buf, L"Shift+");
    wcsncat(buf, key, cap - 1);
    buf[cap - 1] = 0;
}

bool app_handle_chord_key(App *a, WPARAM vk) {
    if (!a) return false;
    wchar_t chord[96];
    build_chord(chord, 96, vk);
    if (!chord[0]) return false;
    for (int i = 0; i < a->nhotkeys; i++) {
        if (a->hotkeys[i].action[0] && _wcsicmp(a->hotkeys[i].chord, chord) == 0) {
            ui_handle_hotkey(a, a->hotkeys[i].action);
            return true;
        }
    }
    return false;
}

/* ---------- idle memory trim ----------
   Parsing a 20 MB EPUB leaves freed heap pages and cold chapter pages in the process
   working set. Once the UI has been idle for ~0.5 s, release those pages back to the OS
   (K32EmptyWorkingSet / EmptyWorkingSet) and compact the heaps. Only pages touched by
   the next interaction fault back in, so page turns stay fast while idle footprint drops. */
static void trim_working_set_now(void) {
    typedef BOOL(WINAPI * EmptyWorkingSetFn)(HANDLE);
    static EmptyWorkingSetFn ews = NULL;
    static bool looked_up = false;
    if (!looked_up) {
        looked_up = true;
        HMODULE k = GetModuleHandleW(L"kernel32.dll");
        if (k) ews = (EmptyWorkingSetFn)(void *)GetProcAddress(k, "K32EmptyWorkingSet");
        if (!ews) {
            HMODULE p = GetModuleHandleW(L"psapi.dll");
            if (!p) p = LoadLibraryW(L"psapi.dll");
            if (p) ews = (EmptyWorkingSetFn)(void *)GetProcAddress(p, "EmptyWorkingSet");
        }
    }
    if (ews) ews(GetCurrentProcess());
    HANDLE heaps[32];
    DWORD n = GetProcessHeaps(ARRAY_LEN(heaps), heaps);
    if (n > ARRAY_LEN(heaps)) n = ARRAY_LEN(heaps);
    for (DWORD i = 0; i < n; i++) HeapCompact(heaps[i], 0);
}

static void maybe_trim_working_set(App *a) {
    UiState *u = &a->ui;
    int64_t now = now_ms();
    if (u->last_dirty_ms <= 0 || u->last_trim_ms >= u->last_dirty_ms) return;
    if (now - u->last_dirty_ms < 520) return;
    if (u->last_paint_ms > 0 && now - u->last_paint_ms < 260) return;
    if (u->sb_drag_slot >= 0) return;
    trim_working_set_now();
    u->last_trim_ms = now;
}

/* ---------- main window procedure ---------- */
static LRESULT CALLBACK main_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    App *a = app_of(hwnd);
    switch (msg) {
        case WM_NCCREATE: {
            CREATESTRUCTW *cs = (CREATESTRUCTW *)lParam;
            App *app = (App *)cs->lpCreateParams;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)app);
            if (app) { app->hwnd = hwnd; }
            return TRUE;
        }
        case WM_NCCALCSIZE:
            if (wParam) return 0;
            break;
        case WM_NCACTIVATE:
            return TRUE;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            if (a && a->gfx.d2d) ui_render_now(a);
            EndPaint(hwnd, &ps);
            (void)hdc;
            return 0;
        }
        case WM_SIZE: {
            if (a) sync_surface(a);
            return 0;
        }
        case WM_DPICHANGED: {
            RECT *prc = (RECT *)lParam;
            if (prc) SetWindowPos(hwnd, NULL, prc->left, prc->top, prc->right - prc->left, prc->bottom - prc->top,
                                  SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_GETMINMAXINFO: {
            MINMAXINFO *mmi = (MINMAXINFO *)lParam;
            float sc = app_scale_of(a);
            mmi->ptMinTrackSize.x = (LONG)roundf(MIN_WIN_W * sc);
            mmi->ptMinTrackSize.y = (LONG)roundf(MIN_WIN_H * sc);
            MONITORINFO mi;
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
                mmi->ptMaxPosition.x = mi.rcWork.left - mi.rcMonitor.left;
                mmi->ptMaxPosition.y = mi.rcWork.top - mi.rcMonitor.top;
                mmi->ptMaxSize.x = mi.rcWork.right - mi.rcWork.left;
                mmi->ptMaxSize.y = mi.rcWork.bottom - mi.rcWork.top;
            }
            return 0;
        }
        case WM_EXITSIZEMOVE: {
            if (a && a->gfx.d2d && !IsZoomed(hwnd) && !IsIconic(hwnd) && a->px_w > 0 && a->px_h > 0) {
                float sc = app_scale_of(a);
                int lw = (int)roundf(a->px_w / sc), lh = (int)roundf(a->px_h / sc);
                if (lw < MIN_WIN_W) lw = MIN_WIN_W;
                if (lh < MIN_WIN_H) lh = MIN_WIN_H;
                if (lw != a->cfg.win_w || lh != a->cfg.win_h) {
                    a->cfg.win_w = lw;
                    a->cfg.win_h = lh;
                    store_mark_config_dirty(a);
                }
            }
            return 0;
        }
        case WM_NCHITTEST: {
            if (!a || !a->gfx.d2d) break;
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd, &pt);
            float sc = app_scale_of(a);
            float x = pt.x / sc, y = pt.y / sc;
            float W = a->px_w / sc, H = a->px_h / sc;
            bool zoomed = IsZoomed(hwnd) != 0;
            if (!zoomed) {
                const float b = 7.0f;
                bool left = x >= 0 && x < b;
                bool right = x > W - b && x <= W;
                bool top = y >= 0 && y < b;
                bool bottom = y > H - b && y <= H;
                if (top && left) return HTTOPLEFT;
                if (top && right) return HTTOPRIGHT;
                if (bottom && left) return HTBOTTOMLEFT;
                if (bottom && right) return HTBOTTOMRIGHT;
                if (left) return HTLEFT;
                if (right) return HTRIGHT;
                if (top) return HTTOP;
                if (bottom) return HTBOTTOM;
            }
            if (a->ui.modal == MODAL_NONE && y >= 0 && y < TOPBAR_H) {
                HitRegion *h = ui_hit_test(a, x, y);
                if (h && (h->flags & (HF_HAND | HF_IBEAM))) return HTCLIENT;
                return HTCAPTION;
            }
            return HTCLIENT;
        }
        case WM_SETCURSOR: {
            if (a && LOWORD(lParam) == HTCLIENT) {
                static HCURSOR cur_arrow = NULL, cur_hand = NULL, cur_ibeam = NULL;
                if (!cur_arrow) {
                    cur_arrow = LoadCursorW(NULL, IDC_ARROW);
                    cur_hand = LoadCursorW(NULL, IDC_HAND);
                    cur_ibeam = LoadCursorW(NULL, IDC_IBEAM);
                }
                HCURSOR c = cur_arrow;
                if (a->ui.cursor == 1) c = cur_hand;
                else if (a->ui.cursor == 2) c = cur_ibeam;
                SetCursor(c);
                return TRUE;
            }
            break;
        }
        case WM_MOUSEMOVE: {
            if (!a) break;
            float sc = app_scale_of(a);
            float x = (float)GET_X_LPARAM(lParam) / sc;
            float y = (float)GET_Y_LPARAM(lParam) / sc;
            ui_on_mouse_move(a, x, y);
            TRACKMOUSEEVENT tme;
            memset(&tme, 0, sizeof(tme));
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (a) ui_on_mouse_leave(a);
            return 0;
        case WM_LBUTTONDOWN: {
            if (!a) break;
            float sc = app_scale_of(a);
            ui_on_lbutton_down(a, (float)GET_X_LPARAM(lParam) / sc, (float)GET_Y_LPARAM(lParam) / sc, false);
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            if (!a) break;
            float sc = app_scale_of(a);
            ui_on_lbutton_down(a, (float)GET_X_LPARAM(lParam) / sc, (float)GET_Y_LPARAM(lParam) / sc, true);
            return 0;
        }
        case WM_LBUTTONUP: {
            if (!a) break;
            float sc = app_scale_of(a);
            ui_on_lbutton_up(a, (float)GET_X_LPARAM(lParam) / sc, (float)GET_Y_LPARAM(lParam) / sc);
            return 0;
        }
        case WM_RBUTTONDOWN: {
            if (!a) break;
            float sc = app_scale_of(a);
            ui_on_rbutton_down(a, (float)GET_X_LPARAM(lParam) / sc, (float)GET_Y_LPARAM(lParam) / sc);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (!a) break;
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd, &pt);
            float sc = app_scale_of(a);
            ui_on_wheel(a, pt.x / sc, pt.y / sc, GET_WHEEL_DELTA_WPARAM(wParam));
            return 0;
        }
        case WM_KEYDOWN: {
            if (!a) break;
            if (app_handle_chord_key(a, wParam)) return 0;
            break;
        }
        case WM_SYSKEYDOWN: {
            if (!a) break;
            if (app_handle_chord_key(a, wParam)) return 0;
            break;
        }
        case WM_SETFOCUS: {
            if (a && a->ui.edit_focus != EDIT_NONE) {
                HWND f = GetFocus();
                HWND e = a->ui.edits[a->ui.edit_focus];
                if (f != e) {
                    a->ui.edit_focus = EDIT_NONE;
                    app_mark_dirty(a);
                }
            }
            return 0;
        }
        case WM_COMMAND: {
            if (!a) break;
            int id = LOWORD(wParam), code = HIWORD(wParam);
            HWND ctl = (HWND)lParam;
            if (ctl) {
                int kind = 0;
                for (int k = 1; k <= 3; k++) if (a->ui.edits[k] == ctl) kind = k;
                if (kind) {
                    if (code == EN_CHANGE) {
                        ui_on_edit_change(a, kind);
                        return 0;
                    } else if (code == EN_SETFOCUS) {
                        a->ui.edit_focus = kind;
                        a->ui.want_focus_edit = EDIT_NONE;
                        app_mark_dirty(a);
                        return 0;
                    } else if (code == EN_KILLFOCUS) {
                        if (a->ui.edit_focus == kind) {
                            /* main's WM_SETFOCUS clears when focus returns to main; keep focus state until then */
                            app_mark_dirty(a);
                        }
                        return 0;
                    }
                }
            }
            (void)id;
            break;
        }
        case WM_CTLCOLOREDIT: {
            if (!a) break;
            HDC hdc = (HDC)wParam;
            SetTextColor(hdc, color_ref(a->pal.fg));
            SetBkColor(hdc, a->ui.edit_bg_ref);
            if (a->ui.edit_brush) return (LRESULT)a->ui.edit_brush;
            break;
        }
        case WM_TIMER: {
            if (wParam == TIMER_ANIM && a) {
                if (a->gfx.d2d && ui_anim_tick(a)) app_mark_dirty(a);
                return 0;
            }
            if (wParam == TIMER_ID && a) {
                reader_search_tick(a);
                store_flush(a, false);
                if (a->ui.toast[0] && now_ms() >= a->ui.toast_until) app_mark_dirty(a);
                if (a->ui.dirty && a->gfx.d2d) app_mark_dirty(a);
                if (!a->ui.dirty) maybe_trim_working_set(a);
            }
            return 0;
        }
        case WM_DROPFILES: {
            HDROP hd = (HDROP)wParam;
            UINT n = DragQueryFileW(hd, 0xFFFFFFFF, NULL, 0);
            wchar_t **paths = xcalloc(n > 0 ? n : 1, sizeof(wchar_t *));
            int cnt = 0;
            for (UINT i = 0; i < n; i++) {
                UINT len = DragQueryFileW(hd, i, NULL, 0);
                if (len == 0) continue;
                wchar_t *p = xmalloc((len + 2) * sizeof(wchar_t));
                DragQueryFileW(hd, i, p, len + 1);
                paths[cnt++] = p;
            }
            DragFinish(hd);
            if (a && cnt > 0) app_import_paths(a, paths, cnt, true);
            for (int i = 0; i < cnt; i++) free(paths[i]);
            free(paths);
            return 0;
        }
        case WM_CLOSE: {
            if (a) {
                a->closing = true;
                if (a->reader.book) {
                    reader_save_position(a);
                    if (a->reader.book->loaded) store_save_book_state(a, a->reader.book);
                }
                store_flush(a, true);
            }
            DestroyWindow(hwnd);
            return 0;
        }
        case WM_DESTROY:
            if (a) a->hwnd = NULL;
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/* ---------- entry point ---------- */
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int showcmd) {
    (void)prev; (void)cmdline; (void)showcmd;
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    (void)co;
    init_dpi_awareness();

    App *a = xcalloc(1, sizeof(App));
    g_app = a;
    a->inst = inst;
    a->scale = 1.0f;
    a->dpi = 96;
    config_set_defaults(&a->cfg);

    /* command line */
    wchar_t *data_dir_arg = NULL;
    wchar_t **cli_files = NULL;
    int n_cli_files = 0;
    {
        int argc = 0;
        PWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv) {
            cli_files = xcalloc(argc > 0 ? argc : 1, sizeof(wchar_t *));
            for (int i = 1; i < argc; i++) {
                if (wcscmp(argv[i], L"--data-dir") == 0 && i + 1 < argc) {
                    free(data_dir_arg);
                    data_dir_arg = xwcsdup(argv[++i]);
                } else if (wcsncmp(argv[i], L"--data-dir=", 11) == 0) {
                    free(data_dir_arg);
                    data_dir_arg = xwcsdup(argv[i] + 11);
                } else if (argv[i][0] == L'-') {
                    /* ignore unknown switches */
                } else if (argv[i][0]) {
                    cli_files[n_cli_files++] = xwcsdup(argv[i]);
                }
            }
            LocalFree(argv);
        }
    }

    /* register window class */
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = main_wnd_proc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = WNDCLASS_NAME;
    RegisterClassExW(&wc);

    UINT sdpi = query_dpi(NULL);
    float ssc = sdpi / 96.0f;
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int ww = wa.right - wa.left, wh = wa.bottom - wa.top;
    int cw = (int)roundf(1320.0f * ssc), ch = (int)roundf(860.0f * ssc);
    if (cw > ww) cw = ww;
    if (ch > wh) ch = wh;
    int wx = wa.left + (ww - cw) / 2, wy = wa.top + (wh - ch) / 2;

    /* No WS_CAPTION: the custom title bar owns min/max/close. Keeping the caption
       makes Windows 11 draw a second native set of caption buttons over the client area. */
    DWORD wstyle = WS_POPUP | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_CLIPCHILDREN;
    HWND hwnd = CreateWindowExW(WS_EX_APPWINDOW, WNDCLASS_NAME, LEAFREAD_NAME, wstyle, wx, wy, cw, ch, NULL, NULL,
                                inst, a);
    if (!hwnd) {
        log_msg("failed to create main window");
        return 1;
    }
    a->hwnd = hwnd;

    if (!gfx_init(&a->gfx, hwnd)) {
        log_msg("failed to initialize graphics");
        MessageBoxW(hwnd, L"图形子系统初始化失败。", LEAFREAD_NAME, MB_ICONERROR);
        return 1;
    }

    store_init(a, data_dir_arg);
    free(data_dir_arg);
    ui_init(a);
    ui_ensure_font_list(a);
    store_load_config(a);
    store_load_library(a);
    choose_fonts(a);
    store_apply_theme(a);
    ui_ensure_font_list(a);
    app_rebuild_edit_font(a);
    sync_surface(a);
    apply_config_window_size(a);
    sync_surface(a);
    app_update_window_attrs(a);
    DragAcceptFiles(hwnd, TRUE);
    SetTimer(hwnd, TIMER_ID, 200, NULL);
    SetTimer(hwnd, TIMER_ANIM, 15, NULL);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    SetFocus(hwnd);
    update_window_title(a);
    if (a->data_fallback && n_cli_files == 0)
        ui_toast(a, L"程序目录不可写，数据改存到 %ls", a->data_dir);

    if (n_cli_files > 0) {
        app_import_paths(a, cli_files, n_cli_files, true);
    }
    for (int i = 0; i < n_cli_files; i++) free(cli_files[i]);
    free(cli_files);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (a->reader.book) {
        reader_save_position(a);
        if (a->reader.book->loaded) store_save_book_state(a, a->reader.book);
    }
    store_flush(a, true);
    KillTimer(hwnd, TIMER_ID);
    KillTimer(hwnd, TIMER_ANIM);
    ui_shutdown(a);
    store_shutdown(a);
    gfx_shutdown(&a->gfx);
    if (g_app) g_app = NULL;
    free(a);
    CoUninitialize();
    return 0;
}