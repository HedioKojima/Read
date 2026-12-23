#include "app.h"
#include "store.h"
#include "embedded_scripts.h"
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include <string.h>
#include <stdio.h>

/* ================= helpers ================= */
static void ensure_dir_tree(const wchar_t *p) {
    if (!dir_exists_w(p)) ensure_dir_w(p);
}

static App *lua_app(lua_State *L) { return (App *)lua_touserdata(L, lua_upvalueindex(1)); }

static bool parse_color_val(lua_State *L, int idx, Color *out) {
    idx = lua_absindex(L, idx);
    int tp = lua_type(L, idx);
    if (tp == LUA_TSTRING) {
        uint32_t rgb = 0;
        if (parse_hex_rgb(lua_tostring(L, idx), &rgb)) {
            *out = color_hex(rgb, 1.0f);
            return true;
        }
        return false;
    }
    if (tp == LUA_TTABLE) {
        float v[4] = {0, 0, 0, 1};
        const char *keys[4] = {"r", "g", "b", "a"};
        for (int i = 0; i < 4; i++) {
            lua_getfield(L, idx, keys[i]);
            if (lua_isnumber(L, -1)) v[i] = (float)lua_tonumber(L, -1);
            lua_pop(L, 1);
        }
        if (v[0] > 1.0f || v[1] > 1.0f || v[2] > 1.0f) {
            v[0] /= 255.0f; v[1] /= 255.0f; v[2] /= 255.0f;
        }
        if (v[3] > 1.0f && v[3] <= 255.0f) v[3] /= 255.0f;
        out->r = v[0]; out->g = v[1]; out->b = v[2]; out->a = 1.0f;
        return true;
    }
    return false;
}

static bool read_color_table(lua_State *L, int tidx, Color *bg, Color *fg, Color *pri) {
    tidx = lua_absindex(L, tidx);
    if (!lua_istable(L, tidx)) return false;
    bool ok = true;
    lua_getfield(L, tidx, "bg");
    if (!parse_color_val(L, -1, bg)) ok = false;
    lua_pop(L, 1);
    lua_getfield(L, tidx, "fg");
    if (!parse_color_val(L, -1, fg)) ok = false;
    lua_pop(L, 1);
    lua_getfield(L, tidx, "primary");
    if (!parse_color_val(L, -1, pri)) {
        lua_getfield(L, tidx, "accent");
        if (!parse_color_val(L, -1, pri)) ok = false;
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return ok;
}

static void add_builtin_theme(App *a, const wchar_t *id, const wchar_t *name,
                              uint32_t lbg, uint32_t lfg, uint32_t lpri,
                              uint32_t dbg, uint32_t dfg, uint32_t dpri) {
    if (a->nthemes >= MAX_THEMES) return;
    ThemeDef *t = &a->themes[a->nthemes++];
    memset(t, 0, sizeof(*t));
    char *uid = wide_to_utf8(id);
    if (uid) { strncpy(t->id, uid, sizeof(t->id) - 1); free(uid); }
    wide_copy(t->name, ARRAY_LEN(t->name), name);
    t->light_bg = color_hex(lbg, 1); t->light_fg = color_hex(lfg, 1); t->light_primary = color_hex(lpri, 1);
    t->dark_bg = color_hex(dbg, 1); t->dark_fg = color_hex(dfg, 1); t->dark_primary = color_hex(dpri, 1);
}

static void add_builtin_themes(App *a) {
    add_builtin_theme(a, L"default", L"晨叶", 0xffffff, 0x171717, 0x2f6f57, 0x1e1f1e, 0xe7e5df, 0x8cc7a9);
    add_builtin_theme(a, L"gray", L"素灰", 0xe0e0e0, 0x222222, 0x4488cc, 0x444444, 0xc6c6c6, 0x88ccee);
    add_builtin_theme(a, L"sepia", L"羊皮纸", 0xf1e8d0, 0x5b4636, 0x008b8b, 0x342e25, 0xffd595, 0x48d1cc);
    add_builtin_theme(a, L"nord", L"北境", 0xeceff4, 0x2e3440, 0x5e81ac, 0x2e3440, 0xd8dee9, 0x88c0d0);
}

static ThemeDef *find_theme(App *a, const char *id) {
    if (!id) return NULL;
    for (int i = 0; i < a->nthemes; i++) if (str_ieqd(a->themes[i].id, id)) return &a->themes[i];
    return NULL;
}

ThemeDef *store_active_theme(App *a) {
    ThemeDef *t = find_theme(a, a->cfg.theme);
    if (!t && a->nthemes > 0) t = &a->themes[0];
    return t;
}

void store_apply_theme(App *a) {
    ThemeDef *t = store_active_theme(a);
    bool dark = config_effective_dark(&a->cfg);
    if (t) {
        palette_build(&a->pal, t, dark);
        if (!find_theme(a, a->cfg.theme)) {
            strncpy(a->cfg.theme, t->id, sizeof(a->cfg.theme) - 1);
            a->cfg.theme[sizeof(a->cfg.theme) - 1] = 0;
        }
    } else {
        ThemeDef fallback;
        memset(&fallback, 0, sizeof(fallback));
        fallback.light_bg = color_hex(0xffffff, 1); fallback.light_fg = color_hex(0x171717, 1);
        fallback.light_primary = color_hex(0x2f6f57, 1);
        fallback.dark_bg = color_hex(0x1e1f1e, 1); fallback.dark_fg = color_hex(0xe7e5df, 1);
        fallback.dark_primary = color_hex(0x8cc7a9, 1);
        palette_build(&a->pal, &fallback, dark);
    }
}

/* ================= leaf.* Lua API ================= */
static int l_define_theme(lua_State *L) {
    App *a = lua_app(L);
    if (!lua_istable(L, 1)) return 0;
    lua_getfield(L, 1, "id");
    const char *id = lua_isstring(L, -1) ? lua_tostring(L, -1) : NULL;
    lua_pop(L, 1);
    if (!id || !id[0]) return 0;
    lua_getfield(L, 1, "name");
    const char *name = lua_isstring(L, -1) ? lua_tostring(L, -1) : id;
    wchar_t *wname = utf8_to_wide(name);
    lua_pop(L, 1);
    ThemeDef tmp;
    memset(&tmp, 0, sizeof(tmp));
    strncpy(tmp.id, id, sizeof(tmp.id) - 1);
    wide_copy(tmp.name, ARRAY_LEN(tmp.name), wname ? wname : L"主题");
    free(wname);
    lua_getfield(L, 1, "light");
    bool lok = read_color_table(L, -1, &tmp.light_bg, &tmp.light_fg, &tmp.light_primary);
    lua_pop(L, 1);
    lua_getfield(L, 1, "dark");
    bool dok = read_color_table(L, -1, &tmp.dark_bg, &tmp.dark_fg, &tmp.dark_primary);
    lua_pop(L, 1);
    if (!lok || !dok) {
        if (!lok) { tmp.light_bg = color_hex(0xffffff, 1); tmp.light_fg = color_hex(0x171717, 1); tmp.light_primary = color_hex(0x2f6f57, 1); }
        if (!dok) { tmp.dark_bg = color_hex(0x1e1f1e, 1); tmp.dark_fg = color_hex(0xe7e5df, 1); tmp.dark_primary = color_hex(0x8cc7a9, 1); }
    }
    tmp.light_bg.a = tmp.light_fg.a = tmp.light_primary.a = 1.0f;
    tmp.dark_bg.a = tmp.dark_fg.a = tmp.dark_primary.a = 1.0f;
    ThemeDef *slot = find_theme(a, id);
    if (!slot) {
        if (a->nthemes >= MAX_THEMES) return 0;
        slot = &a->themes[a->nthemes++];
    }
    *slot = tmp;
    return 0;
}

static int l_bind(lua_State *L) {
    App *a = lua_app(L);
    const char *chord8 = luaL_checkstring(L, 1);
    const char *action = luaL_checkstring(L, 2);
    const char *desc8 = lua_isstring(L, 3) ? lua_tostring(L, 3) : NULL;
    wchar_t *chord = utf8_to_wide(chord8);
    wchar_t *desc = desc8 ? utf8_to_wide(desc8) : NULL;
    int found = -1;
    for (int i = 0; i < a->nhotkeys; i++)
        if (wcs_equal_ci(a->hotkeys[i].chord, chord)) { found = i; break; }
    if (found < 0) {
        if (a->nhotkeys >= MAX_HOTKEYS) { free(chord); free(desc); return 0; }
        found = a->nhotkeys++;
        memset(&a->hotkeys[found], 0, sizeof(Hotkey));
        wide_copy(a->hotkeys[found].chord, ARRAY_LEN(a->hotkeys[found].chord), chord);
    }
    strncpy(a->hotkeys[found].action, action, sizeof(a->hotkeys[found].action) - 1);
    if (desc) wide_copy(a->hotkeys[found].desc, ARRAY_LEN(a->hotkeys[found].desc), desc);
    else if (!a->hotkeys[found].desc[0]) wide_copy(a->hotkeys[found].desc, ARRAY_LEN(a->hotkeys[found].desc), chord);
    free(chord);
    free(desc);
    return 0;
}

static int l_on(lua_State *L) {
    const char *ev = luaL_checkstring(L, 1);
    if (!lua_isfunction(L, 2)) return 0;
    lua_getfield(L, LUA_REGISTRYINDEX, "leaf_events");
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, "leaf_events");
    }
    lua_getfield(L, -1, ev);
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, -2, ev);
    }
    lua_Integer n = (lua_Integer)luaL_len(L, -1) + 1;
    lua_pushvalue(L, 2);
    lua_rawseti(L, -2, n);
    lua_pop(L, 2);
    return 0;
}

static int l_toast(lua_State *L) {
    App *a = lua_app(L);
    const char *s = luaL_optstring(L, 1, "");
    wchar_t *w = utf8_to_wide(s);
    if (w) {
        ui_toast(a, L"%ls", w);
        free(w);
    }
    return 0;
}
static int l_log(lua_State *L) {
    const char *s = luaL_optstring(L, 1, "");
    log_msg("[lua] %s", s);
    return 0;
}
static int l_get_config(lua_State *L) {
    App *a = lua_app(L);
    lua_newtable(L);
    lua_pushstring(L, a->cfg.theme); lua_setfield(L, -2, "theme");
    lua_pushinteger(L, a->cfg.theme_mode); lua_setfield(L, -2, "theme_mode");
    char *u = wide_to_utf8(a->cfg.font);
    lua_pushstring(L, u ? u : ""); free(u); lua_setfield(L, -2, "font");
    lua_pushnumber(L, a->cfg.font_size); lua_setfield(L, -2, "font_size");
    lua_pushnumber(L, a->cfg.line_height); lua_setfield(L, -2, "line_height");
    lua_pushnumber(L, a->cfg.para_spacing); lua_setfield(L, -2, "para_spacing");
    lua_pushnumber(L, a->cfg.margin); lua_setfield(L, -2, "margin");
    lua_pushinteger(L, a->cfg.columns); lua_setfield(L, -2, "columns");
    lua_pushinteger(L, a->cfg.view_mode); lua_setfield(L, -2, "view_mode");
    lua_pushinteger(L, a->cfg.justify); lua_setfield(L, -2, "justify");
    lua_pushinteger(L, a->cfg.first_line_indent); lua_setfield(L, -2, "first_line_indent");
    lua_pushboolean(L, a->cfg.sidebar_visible); lua_setfield(L, -2, "sidebar_visible");
    lua_pushinteger(L, a->cfg.library_view); lua_setfield(L, -2, "library_view");
    lua_pushinteger(L, a->cfg.library_sort); lua_setfield(L, -2, "library_sort");
    return 1;
}
static int l_version(lua_State *L) {
    lua_pushstring(L, LEAFREAD_VERSION);
    return 1;
}

static void register_leaf(lua_State *L, App *a) {
    lua_newtable(L);
    struct { const char *name; lua_CFunction fn; } fns[] = {
        {"define_theme", l_define_theme}, {"bind", l_bind}, {"on", l_on},
        {"toast", l_toast}, {"log", l_log}, {"get_config", l_get_config}, {"version", l_version}
    };
    for (int i = 0; i < ARRAY_LEN(fns); i++) {
        lua_pushlightuserdata(L, a);
        lua_pushcclosure(L, fns[i].fn, 1);
        lua_setfield(L, -2, fns[i].name);
    }
    lua_setglobal(L, "leaf");
}

static void log_lua_error(lua_State *L, const char *where) {
    const char *msg = lua_tostring(L, -1);
    if (msg) log_msg("lua error (%s): %s", where, msg);
    else log_msg("lua error (%s): non-string error", where);
    lua_pop(L, 1);
}

static bool run_lua(App *a, const char *buf, size_t len, const char *chunkname, const char *where) {
    lua_State *L = a->L;
    if (!L) return false;
    if (luaL_loadbufferx(L, buf, len, chunkname, NULL) != LUA_OK) {
        log_lua_error(L, where);
        return false;
    }
    if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
        log_lua_error(L, where);
        return false;
    }
    return true;
}

/* ================= store init/shutdown ================= */
/* Portable mode is the default: <exe_dir>\data. A writability probe keeps the app usable when the
   exe lives in a read-only location (e.g. Program Files); only then we fall back to %LOCALAPPDATA%. */
static bool dir_can_write_w(const wchar_t *dir) {
    if (!dir || !dir[0]) return false;
    if (!ensure_dir_w(dir)) return false;
    wchar_t *probe = path_join_w(dir, L".leafread_write_test");
    HANDLE h = CreateFileW(probe, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    free(probe);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

bool store_init(App *a, const wchar_t *data_dir_override) {
    a->data_fallback = false;
    if (data_dir_override && data_dir_override[0]) {
        a->data_dir = xwcsdup(data_dir_override);
    } else {
        const wchar_t *env = _wgetenv(L"LEAFREAD_DATA_DIR");
        if (env && env[0]) {
            a->data_dir = xwcsdup(env);
        } else {
            wchar_t exe_dir[MAX_PATH * 2];
            GetModuleFileNameW(NULL, exe_dir, MAX_PATH * 2);
            wchar_t *slash = wcsrchr(exe_dir, L'\\');
            if (slash) *slash = 0;
            wchar_t *portable_dir = path_join_w(exe_dir, L"data");
            if (dir_can_write_w(portable_dir)) {
                a->data_dir = portable_dir;
            } else {
                free(portable_dir);
                a->data_fallback = true;
                const wchar_t *lad = _wgetenv(L"LOCALAPPDATA");
                if (!lad || !lad[0]) lad = exe_dir;
                a->data_dir = path_join_w(lad, L"LeafRead");
                char *u8 = wide_to_utf8(a->data_dir);
                log_msg("portable data dir beside exe is not writable, using fallback: %s", u8 ? u8 : "?");
                free(u8);
            }
        }
    }
    a->lib_dir = path_join_w(a->data_dir, L"library");
    a->cover_dir = path_join_w(a->data_dir, L"covers");
    a->books_dir = path_join_w(a->data_dir, L"books");
    a->scripts_dir = path_join_w(a->data_dir, L"scripts");
    a->log_path = path_join_w(a->data_dir, L"leafread.log");
    ensure_dir_tree(a->data_dir);
    ensure_dir_tree(a->lib_dir);
    ensure_dir_tree(a->cover_dir);
    ensure_dir_tree(a->books_dir);
    ensure_dir_tree(a->scripts_dir);
    log_set_file(a->log_path);
    {
        char *u8 = wide_to_utf8(a->data_dir);
        log_msg("LeafRead %s starting, data dir: %s", LEAFREAD_VERSION, u8 ? u8 : "?");
        free(u8);
    }

    add_builtin_themes(a);

    a->L = luaL_newstate();
    if (!a->L) {
        log_msg("failed to create Lua state");
        return true;
    }
    luaL_openlibs(a->L);
    register_leaf(a->L, a);
    a->lua_ok = true;
    run_lua(a, (const char *)EMBEDDED_DEFAULTS_LUA, EMBEDDED_DEFAULTS_LUA_LEN, "@defaults.lua", "defaults");

    /* user.lua: create a template if absent */
    wchar_t *user_path = path_join_w(a->scripts_dir, L"user.lua");
    if (!file_exists_w(user_path)) {
        static const char *tpl =
            "-- 拾叶阅读用户脚本：可在此覆盖主题、快捷键与事件钩子。\n"
            "-- 示例：\n"
            "-- leaf.bind(\"Ctrl+Shift+B\", \"toggle_sidebar\", \"切换侧栏\")\n"
            "-- leaf.define_theme{ id=\"mint\", name=\"薄荷\",\n"
            "--   light={ bg=\"#f4faf6\", fg=\"#1c2a24\", primary=\"#2e8b62\" },\n"
            "--   dark ={ bg=\"#16211c\", fg=\"#dcebe3\", primary=\"#7fd1ad\" } }\n"
            "-- leaf.on(\"book_open\", function(title) leaf.log(\"opened: \" .. tostring(title)) end)\n";
        write_file_w(user_path, tpl, strlen(tpl));
    } else {
        size_t ul = 0;
        uint8_t *ud = read_file_w(user_path, &ul);
        if (ud && ul > 0) run_lua(a, (const char *)ud, ul, "@user.lua", "user.lua");
        free(ud);
    }
    free(user_path);
    return true;
}

void store_shutdown(App *a) {
    store_flush(a, true);
    if (a->L) {
        lua_close(a->L);
        a->L = NULL;
        a->lua_ok = false;
    }
    free(a->data_dir); free(a->lib_dir); free(a->cover_dir); free(a->books_dir);
    free(a->scripts_dir); free(a->log_path);
    a->data_dir = a->lib_dir = a->cover_dir = a->books_dir = a->scripts_dir = a->log_path = NULL;
}

void store_emit(App *a, const char *event, const char *fmt, ...) {
    if (!a->lua_ok || !a->L) return;
    lua_State *L = a->L;
    int top = lua_gettop(L);
    lua_getfield(L, LUA_REGISTRYINDEX, "leaf_events");
    if (!lua_istable(L, -1)) { lua_settop(L, top); return; }
    lua_getfield(L, -1, event);
    if (!lua_istable(L, -1)) { lua_settop(L, top); return; }
    lua_Integer n = (lua_Integer)luaL_len(L, -1);
    for (lua_Integer i = 1; i <= n; i++) {
        lua_rawgeti(L, -1, i);
        if (!lua_isfunction(L, -1)) { lua_pop(L, 1); continue; }
        int nargs = 0;
        if (fmt) {
            va_list ap;
            va_start(ap, fmt);
            for (const char *p = fmt; *p; p++) {
                if (*p == 's') { const char *s = va_arg(ap, const char *); lua_pushstring(L, s ? s : ""); nargs++; }
                else if (*p == 'w') { const wchar_t *w = va_arg(ap, const wchar_t *); char *u = wide_to_utf8(w ? w : L""); lua_pushstring(L, u ? u : ""); free(u); nargs++; }
                else if (*p == 'i') { int v = va_arg(ap, int); lua_pushinteger(L, v); nargs++; }
                else if (*p == 'd') { double v = va_arg(ap, double); lua_pushnumber(L, v); nargs++; }
            }
            va_end(ap);
        }
        if (lua_pcall(L, nargs, 0, 0) != LUA_OK) log_lua_error(L, event);
    }
    lua_settop(L, top);
}

/* ================= dirty / flush ================= */
void store_mark_config_dirty(App *a) { a->config_dirty = true; a->config_dirty_at = now_ms(); }
void store_mark_library_dirty(App *a) { a->library_dirty = true; a->library_dirty_at = now_ms(); }
void store_mark_book_dirty(App *a) { a->book_dirty = true; a->book_dirty_at = now_ms(); }

void store_flush(App *a, bool force) {
    int64_t now = now_ms();
    if (a->config_dirty && (force || now - a->config_dirty_at >= 550)) {
        store_save_config(a);
        a->config_dirty = false;
    }
    if (a->library_dirty && (force || now - a->library_dirty_at >= 550)) {
        store_save_library(a);
        a->library_dirty = false;
    }
    if (a->book_dirty && a->reader.book && (force || now - a->book_dirty_at >= 550)) {
        store_save_book_state(a, a->reader.book);
        a->reader.book->state_dirty = false;
        a->book_dirty = false;
    }
}

/* ================= file writing helpers ================= */
static bool write_atomic(const wchar_t *path, const char *data, size_t len) {
    size_t pl = wcslen(path);
    wchar_t *tmp = xmalloc((pl + 8) * sizeof(wchar_t));
    wcscpy(tmp, path);
    wcscat(tmp, L".tmp");
    bool ok = write_file_w(tmp, data, len);
    if (ok) {
        if (!MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(tmp);
            ok = false;
        }
    }
    free(tmp);
    return ok;
}

static void sb_lua_string(StrBuf *sb, const char *s) {
    sb_putc(sb, '"');
    if (!s) s = "";
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        if (c == '"') sb_append(sb, "\\\"");
        else if (c == '\\') sb_append(sb, "\\\\");
        else if (c == '\n') sb_append(sb, "\\n");
        else if (c == '\r') sb_append(sb, "\\r");
        else if (c == '\t') sb_append(sb, "\\t");
        else if (c < 0x20) sb_printf(sb, "\\%03d", (int)c);
        else sb_putc(sb, (char)c);
    }
    sb_putc(sb, '"');
}
static void sb_lua_wstring(StrBuf *sb, const wchar_t *w) {
    char *u = wide_to_utf8(w ? w : L"");
    sb_lua_string(sb, u ? u : "");
    free(u);
}

/* ================= config ================= */
static bool lua_get_field_int(lua_State *L, int idx, const char *key, lua_Integer *out) {
    idx = lua_absindex(L, idx);
    lua_getfield(L, idx, key);
    bool ok = lua_isinteger(L, -1) || lua_isnumber(L, -1);
    if (ok) *out = lua_tointeger(L, -1);
    lua_pop(L, 1);
    return ok;
}
static bool lua_get_field_num(lua_State *L, int idx, const char *key, double *out) {
    idx = lua_absindex(L, idx);
    lua_getfield(L, idx, key);
    bool ok = lua_isnumber(L, -1);
    if (ok) *out = lua_tonumber(L, -1);
    lua_pop(L, 1);
    return ok;
}
static bool lua_get_field_str(lua_State *L, int idx, const char *key, char *out, size_t cap) {
    idx = lua_absindex(L, idx);
    lua_getfield(L, idx, key);
    bool ok = false;
    if (lua_isstring(L, -1)) {
        const char *s = lua_tostring(L, -1);
        if (s) { strncpy(out, s, cap - 1); out[cap - 1] = 0; ok = true; }
    }
    lua_pop(L, 1);
    return ok;
}
static bool lua_get_field_wstr(lua_State *L, int idx, const char *key, wchar_t *out, size_t cap) {
    char tmp[1024];
    if (!lua_get_field_str(L, idx, key, tmp, sizeof(tmp))) return false;
    wchar_t *w = utf8_to_wide(tmp);
    if (!w) return false;
    wide_copy(out, cap, w);
    free(w);
    return true;
}
static bool lua_get_field_bool(lua_State *L, int idx, const char *key, bool *out) {
    idx = lua_absindex(L, idx);
    lua_getfield(L, idx, key);
    bool ok = lua_isboolean(L, -1) || lua_isnumber(L, -1);
    if (ok) *out = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    return ok;
}

void store_load_config(App *a) {
    wchar_t *path = path_join_w(a->data_dir, L"config.lua");
    size_t len = 0;
    uint8_t *data = read_file_w(path, &len);
    free(path);
    if (!data) return;
    lua_State *L = a->L;
    if (!L) { free(data); return; }
    if (luaL_loadbufferx(L, (const char *)data, len, "@config.lua", NULL) != LUA_OK) {
        log_lua_error(L, "config.lua");
        free(data);
        return;
    }
    free(data);
    if (lua_pcall(L, 0, 1, 0) != LUA_OK) { log_lua_error(L, "config.lua"); return; }
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return; }
    int t = lua_gettop(L);
    char buf[256];
    lua_Integer iv; double dv; bool bv;
    if (lua_get_field_str(L, t, "theme", buf, sizeof(buf)) && buf[0])
        { strncpy(a->cfg.theme, buf, sizeof(a->cfg.theme) - 1); a->cfg.theme[sizeof(a->cfg.theme) - 1] = 0; }
    if (lua_get_field_int(L, t, "theme_mode", &iv)) a->cfg.theme_mode = (int)(iv < 0 ? 0 : iv > 2 ? 2 : iv);
    if (lua_get_field_wstr(L, t, "font", a->cfg.font, ARRAY_LEN(a->cfg.font))) {
        if (!a->cfg.font[0]) wcscpy(a->cfg.font, L"Microsoft YaHei UI");
    }
    if (lua_get_field_num(L, t, "font_size", &dv)) a->cfg.font_size = (float)(dv < 12 ? 12 : dv > 36 ? 36 : dv);
    if (lua_get_field_num(L, t, "line_height", &dv)) a->cfg.line_height = (float)(dv < 1.2 ? 1.2 : dv > 2.4 ? 2.4 : dv);
    if (lua_get_field_num(L, t, "para_spacing", &dv)) a->cfg.para_spacing = (float)(dv < 0 ? 0 : dv > 1.5 ? 1.5 : dv);
    if (lua_get_field_num(L, t, "margin", &dv)) a->cfg.margin = (float)(dv < 24 ? 24 : dv > 120 ? 120 : dv);
    if (lua_get_field_int(L, t, "columns", &iv)) a->cfg.columns = (int)(iv < 0 ? 0 : iv > 2 ? 2 : iv);
    if (lua_get_field_int(L, t, "view_mode", &iv)) a->cfg.view_mode = iv ? 1 : 0;
    if (lua_get_field_int(L, t, "justify", &iv)) a->cfg.justify = iv ? 1 : 0;
    if (lua_get_field_int(L, t, "first_line_indent", &iv)) a->cfg.first_line_indent = iv ? 1 : 0;
    if (lua_get_field_bool(L, t, "sidebar_visible", &bv)) a->cfg.sidebar_visible = bv ? 1 : 0;
    if (lua_get_field_int(L, t, "library_view", &iv)) a->cfg.library_view = iv ? 1 : 0;
    if (lua_get_field_int(L, t, "library_sort", &iv)) a->cfg.library_sort = (int)(iv < 0 ? 0 : iv > 3 ? 3 : iv);
    if (lua_get_field_int(L, t, "win_w", &iv)) a->cfg.win_w = (int)(iv < 960 ? 960 : iv > 3840 ? 3840 : iv);
    if (lua_get_field_int(L, t, "win_h", &iv)) a->cfg.win_h = (int)(iv < 640 ? 640 : iv > 2400 ? 2400 : iv);
    lua_pop(L, 1);
}

void store_save_config(App *a) {
    StrBuf sb;
    sb_init(&sb);
    sb_append(&sb, "-- LeafRead configuration\nreturn {\n");
    sb_append(&sb, "  theme = "); sb_lua_string(&sb, a->cfg.theme); sb_append(&sb, ",\n");
    sb_printf(&sb, "  theme_mode = %d,\n", a->cfg.theme_mode);
    sb_append(&sb, "  font = "); sb_lua_wstring(&sb, a->cfg.font); sb_append(&sb, ",\n");
    sb_printf(&sb, "  font_size = %.2f,\n", a->cfg.font_size);
    sb_printf(&sb, "  line_height = %.2f,\n", a->cfg.line_height);
    sb_printf(&sb, "  para_spacing = %.2f,\n", a->cfg.para_spacing);
    sb_printf(&sb, "  margin = %.0f,\n", a->cfg.margin);
    sb_printf(&sb, "  columns = %d,\n", a->cfg.columns);
    sb_printf(&sb, "  view_mode = %d,\n", a->cfg.view_mode);
    sb_printf(&sb, "  justify = %d,\n", a->cfg.justify);
    sb_printf(&sb, "  first_line_indent = %d,\n", a->cfg.first_line_indent);
    sb_printf(&sb, "  sidebar_visible = %s,\n", a->cfg.sidebar_visible ? "true" : "false");
    sb_printf(&sb, "  library_view = %d,\n", a->cfg.library_view);
    sb_printf(&sb, "  library_sort = %d,\n", a->cfg.library_sort);
    sb_printf(&sb, "  win_w = %d,\n", a->cfg.win_w);
    sb_printf(&sb, "  win_h = %d,\n", a->cfg.win_h);
    sb_append(&sb, "}\n");
    wchar_t *path = path_join_w(a->data_dir, L"config.lua");
    write_atomic(path, sb.s ? sb.s : "", sb.len);
    free(path);
    sb_free(&sb);
}

/* ================= library ================= */
static bool safe_relfile(const char *rel) {
    if (!rel || !rel[0]) return false;
    if (strchr(rel, '/') || strchr(rel, '\\') || strstr(rel, "..")) return false;
    return true;
}

void store_load_library(App *a) {
    wchar_t *path = path_join_w(a->data_dir, L"library.lua");
    size_t len = 0;
    uint8_t *data = read_file_w(path, &len);
    free(path);
    if (!data) return;
    lua_State *L = a->L;
    if (!L) { free(data); return; }
    if (luaL_loadbufferx(L, (const char *)data, len, "@library.lua", NULL) != LUA_OK) {
        log_lua_error(L, "library.lua");
        free(data);
        return;
    }
    free(data);
    if (lua_pcall(L, 0, 1, 0) != LUA_OK) { log_lua_error(L, "library.lua"); return; }
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return; }
    int root = lua_gettop(L);
    lua_getfield(L, root, "books");
    if (lua_istable(L, -1)) {
        lua_Integer n = (lua_Integer)luaL_len(L, -1);
        for (lua_Integer i = 1; i <= n; i++) {
            lua_geti(L, -1, i);
            if (lua_istable(L, -1)) {
                int ti = lua_gettop(L);
                char id[32] = {0}, fmt[24] = {0}, file[128] = {0};
                lua_get_field_str(L, ti, "id", id, sizeof(id));
                lua_get_field_str(L, ti, "format", fmt, sizeof(fmt));
                lua_get_field_str(L, ti, "file", file, sizeof(file));
                if (id[0] && safe_relfile(file)) {
                    bool dup = false;
                    for (int k = 0; k < a->nbooks; k++) if (strcmp(a->books[k]->id, id) == 0) { dup = true; break; }
                    if (!dup) {
                        Book *b = book_new();
                        strncpy(b->id, id, sizeof(b->id) - 1);
                        b->format = xstrdup(fmt[0] ? fmt : "TXT");
                        b->relfile = xstrdup(file);
                        {
                            wchar_t *relw = utf8_to_wide(b->relfile);
                            b->wpath = path_join_w(a->lib_dir, relw ? relw : L"");
                            free(relw);
                        }
                        wchar_t *title = NULL, *author = NULL, *lang = NULL, *pub = NULL, *desc = NULL;
                        /* read wide strings via temp helper */
                        char tmp[2048];
                        if (lua_get_field_str(L, ti, "title", tmp, sizeof(tmp))) title = utf8_to_wide(tmp);
                        if (lua_get_field_str(L, ti, "author", tmp, sizeof(tmp))) author = utf8_to_wide(tmp);
                        if (lua_get_field_str(L, ti, "language", tmp, sizeof(tmp))) lang = utf8_to_wide(tmp);
                        if (lua_get_field_str(L, ti, "publisher", tmp, sizeof(tmp))) pub = utf8_to_wide(tmp);
                        if (lua_get_field_str(L, ti, "description", tmp, sizeof(tmp))) desc = utf8_to_wide(tmp);
                        free(b->title); b->title = title;
                        free(b->author); b->author = author;
                        free(b->language); b->language = lang;
                        free(b->publisher); b->publisher = pub;
                        free(b->description); b->description = desc;
                        lua_Integer iv; double dv; bool bv;
                        if (lua_get_field_int(L, ti, "added_at", &iv)) b->added_at = iv;
                        if (lua_get_field_int(L, ti, "opened_at", &iv)) b->opened_at = iv;
                        if (lua_get_field_num(L, ti, "progress", &dv)) b->progress = dv;
                        if (lua_get_field_int(L, ti, "last_chapter", &iv)) b->last_chapter = (int)iv;
                        if (lua_get_field_int(L, ti, "last_off", &iv)) b->last_off = (uint32_t)(iv < 0 ? 0 : iv);
                        if (lua_get_field_bool(L, ti, "is_comic", &bv)) b->is_comic = bv;
                        b->file_size = file_size_w(b->wpath);
                        /* load saved cover if present */
                        wchar_t *cov = xmalloc((wcslen(a->cover_dir) + 40) * sizeof(wchar_t));
                        swprintf(cov, wcslen(a->cover_dir) + 40, L"%ls\\%hs.cov", a->cover_dir, b->id);
                        if (gfx_load_cover_raw(cov, &b->cover)) b->cover_loaded = true;
                        free(cov);
                        if (a->nbooks >= a->cap_books) {
                            a->cap_books = a->cap_books ? a->cap_books * 2 : 16;
                            a->books = xrealloc(a->books, (size_t)a->cap_books * sizeof(Book *));
                        }
                        a->books[a->nbooks++] = b;
                    }
                }
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    lua_pop(L, 1);
}

void store_save_library(App *a) {
    StrBuf sb;
    sb_init(&sb);
    sb_append(&sb, "-- LeafRead library\nreturn {\n  books = {\n");
    for (int i = 0; i < a->nbooks; i++) {
        Book *b = a->books[i];
        sb_append(&sb, "    { ");
        sb_append(&sb, "id = "); sb_lua_string(&sb, b->id);
        sb_append(&sb, ", format = "); sb_lua_string(&sb, b->format ? b->format : "TXT");
        sb_append(&sb, ", file = "); sb_lua_string(&sb, b->relfile ? b->relfile : "");
        sb_append(&sb, ", title = "); sb_lua_wstring(&sb, b->title ? b->title : L"");
        sb_append(&sb, ", author = "); sb_lua_wstring(&sb, b->author ? b->author : L"");
        sb_append(&sb, ", language = "); sb_lua_wstring(&sb, b->language ? b->language : L"");
        sb_append(&sb, ", publisher = "); sb_lua_wstring(&sb, b->publisher ? b->publisher : L"");
        const wchar_t *desc = b->description ? b->description : L"";
        if (wcslen(desc) > 800) {
            wchar_t tmp[801];
            memcpy(tmp, desc, 800 * sizeof(wchar_t));
            tmp[800] = 0;
            sb_append(&sb, ", description = "); sb_lua_wstring(&sb, tmp);
        } else {
            sb_append(&sb, ", description = "); sb_lua_wstring(&sb, desc);
        }
        sb_printf(&sb, ", added_at = %lld", (long long)b->added_at);
        sb_printf(&sb, ", opened_at = %lld", (long long)b->opened_at);
        sb_printf(&sb, ", progress = %.6f", b->progress);
        sb_printf(&sb, ", last_chapter = %d", b->last_chapter);
        sb_printf(&sb, ", last_off = %u", (unsigned)b->last_off);
        sb_printf(&sb, ", is_comic = %s", b->is_comic ? "true" : "false");
        sb_append(&sb, " },\n");
    }
    sb_append(&sb, "  },\n}\n");
    wchar_t *path = path_join_w(a->data_dir, L"library.lua");
    write_atomic(path, sb.s ? sb.s : "", sb.len);
    free(path);
    sb_free(&sb);
}

/* ================= book state ================= */
static void book_state_path(App *a, Book *b, wchar_t *out, size_t cap) {
    swprintf(out, cap, L"%ls\\%hs.lua", a->books_dir, b->id);
}

void store_load_book_state(App *a, Book *b) {
    wchar_t path[MAX_PATH * 2];
    book_state_path(a, b, path, ARRAY_LEN(path));
    size_t len = 0;
    uint8_t *data = read_file_w(path, &len);
    if (!data) return;
    lua_State *L = a->L;
    if (!L) { free(data); return; }
    if (luaL_loadbufferx(L, (const char *)data, len, "@book_state.lua", NULL) != LUA_OK) {
        log_lua_error(L, "book_state");
        free(data);
        return;
    }
    free(data);
    if (lua_pcall(L, 0, 1, 0) != LUA_OK) { log_lua_error(L, "book_state"); return; }
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return; }
    int root = lua_gettop(L);
    lua_getfield(L, root, "annotations");
    if (lua_istable(L, -1)) {
        lua_Integer n = (lua_Integer)luaL_len(L, -1);
        for (lua_Integer i = 1; i <= n; i++) {
            lua_geti(L, -1, i);
            if (lua_istable(L, -1)) {
                int ti = lua_gettop(L);
                Annotation an;
                memset(&an, 0, sizeof(an));
                lua_Integer iv; char note[2048];
                if (lua_get_field_int(L, ti, "id", &iv)) an.id = (int)iv;
                if (lua_get_field_int(L, ti, "chapter", &iv)) an.chapter = (int)iv;
                if (lua_get_field_int(L, ti, "start", &iv)) an.start = (uint32_t)(iv < 0 ? 0 : iv);
                if (lua_get_field_int(L, ti, "end", &iv)) an.end = (uint32_t)(iv < 0 ? 0 : iv);
                if (lua_get_field_int(L, ti, "color", &iv)) an.color = (int)iv;
                if (lua_get_field_int(L, ti, "created", &iv)) an.created = iv;
                if (lua_get_field_str(L, ti, "note", note, sizeof(note)) && note[0]) an.note = xstrdup(note);
                if (lua_get_field_str(L, ti, "quote", note, sizeof(note)) && note[0]) an.quote = utf8_to_wide(note);
                if (an.id > 0 && an.chapter >= 0 && an.end > an.start) book_add_annotation(b, an);
                else { free(an.note); free(an.quote); }
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    lua_getfield(L, root, "bookmarks");
    if (lua_istable(L, -1)) {
        lua_Integer n = (lua_Integer)luaL_len(L, -1);
        for (lua_Integer i = 1; i <= n; i++) {
            lua_geti(L, -1, i);
            if (lua_istable(L, -1)) {
                int ti = lua_gettop(L);
                Bookmark bm;
                memset(&bm, 0, sizeof(bm));
                lua_Integer iv; char quote[1024];
                if (lua_get_field_int(L, ti, "id", &iv)) bm.id = (int)iv;
                if (lua_get_field_int(L, ti, "chapter", &iv)) bm.chapter = (int)iv;
                if (lua_get_field_int(L, ti, "off", &iv)) bm.off = (uint32_t)(iv < 0 ? 0 : iv);
                if (lua_get_field_int(L, ti, "created", &iv)) bm.created = iv;
                if (lua_get_field_str(L, ti, "quote", quote, sizeof(quote)) && quote[0]) bm.quote = utf8_to_wide(quote);
                if (bm.id > 0 && bm.chapter >= 0) book_add_bookmark(b, bm);
                else free(bm.quote);
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    lua_Integer iv;
    if (lua_get_field_int(L, root, "next_ann_id", &iv) && iv > b->next_ann_id) b->next_ann_id = (int)iv;
    if (lua_get_field_int(L, root, "next_bm_id", &iv) && iv > b->next_bm_id) b->next_bm_id = (int)iv;
    lua_pop(L, 1);
    b->state_dirty = false;
}

void store_save_book_state(App *a, Book *b) {
    if (!b) return;
    StrBuf sb;
    sb_init(&sb);
    sb_append(&sb, "-- LeafRead book state\nreturn {\n  annotations = {\n");
    for (int i = 0; i < b->nanns; i++) {
        Annotation *an = &b->anns[i];
        sb_printf(&sb, "    { id = %d, chapter = %d, start = %u, end = %u, color = %d, created = %lld",
                  an->id, an->chapter, (unsigned)an->start, (unsigned)an->end, an->color, (long long)an->created);
        sb_append(&sb, ", note = "); sb_lua_string(&sb, an->note ? an->note : "");
        sb_append(&sb, ", quote = "); sb_lua_wstring(&sb, an->quote ? an->quote : L"");
        sb_append(&sb, " },\n");
    }
    sb_append(&sb, "  },\n  bookmarks = {\n");
    for (int i = 0; i < b->nbms; i++) {
        Bookmark *bm = &b->bms[i];
        sb_printf(&sb, "    { id = %d, chapter = %d, off = %u, created = %lld",
                  bm->id, bm->chapter, (unsigned)bm->off, (long long)bm->created);
        sb_append(&sb, ", quote = "); sb_lua_wstring(&sb, bm->quote ? bm->quote : L"");
        sb_append(&sb, " },\n");
    }
    sb_append(&sb, "  },\n");
    sb_printf(&sb, "  next_ann_id = %d,\n  next_bm_id = %d,\n}\n", b->next_ann_id, b->next_bm_id);
    wchar_t path[MAX_PATH * 2];
    book_state_path(a, b, path, ARRAY_LEN(path));
    write_atomic(path, sb.s ? sb.s : "", sb.len);
    sb_free(&sb);
}

/* ================= import / remove ================= */
Book *app_find_book(App *a, const char *id) {
    for (int i = 0; i < a->nbooks; i++) if (strcmp(a->books[i]->id, id) == 0) return a->books[i];
    return NULL;
}

Book *store_import_file(App *a, const wchar_t *path, wchar_t *err, int errcap) {
    if (err && errcap) err[0] = 0;
    if (!path || !path[0]) return NULL;
    const char *fmt = book_detect_format(path);
    if (!fmt) {
        if (err) _snwprintf(err, errcap, L"不支持的文件格式：%ls", path_basename_w(path));
        return NULL;
    }
    size_t len = 0;
    uint8_t *data = read_file_w(path, &len);
    if (!data || len == 0) {
        free(data);
        if (err) _snwprintf(err, errcap, L"无法读取文件：%ls", path_basename_w(path));
        return NULL;
    }
    if (len > LEAFREAD_MAX_BOOK_BYTES) {
        free(data);
        if (err) _snwprintf(err, errcap, L"文件过大（超过 300 MB）");
        return NULL;
    }
    uint64_t h = fnv1a64(data, len, 0xCBF29CE484222325ULL);
    char id[24];
    snprintf(id, sizeof(id), "%016llx", (unsigned long long)h);
    Book *existing = app_find_book(a, id);
    if (existing) { free(data); return existing; }

    const wchar_t *wext = path_ext_w(path);
    char *ext8 = wide_to_utf8(wext && wext[0] ? wext : L".bin");
    str_lower_inplace(ext8);
    char relfile[64];
    snprintf(relfile, sizeof(relfile), "%s%s", id, ext8 ? ext8 : ".bin");
    free(ext8);

    Book *b = book_new();
    strncpy(b->id, id, sizeof(b->id) - 1);
    b->format = xstrdup(fmt);
    b->orig_name = xwcsdup(path_basename_w(path));
    b->relfile = xstrdup(relfile);
    wchar_t *wrel = utf8_to_wide(relfile);
    b->wpath = path_join_w(a->lib_dir, wrel);
    free(wrel);
    if (!write_file_w(b->wpath, data, len)) {
        free(data);
        book_free(b);
        if (err) _snwprintf(err, errcap, L"无法写入数据目录（磁盘空间或权限不足）");
        return NULL;
    }
    free(data);
    b->added_at = now_sec();
    b->opened_at = 0;
    b->file_size = (int64_t)len;
    if (!book_parse_file(b, &a->gfx, err, errcap)) {
        delete_file_w(b->wpath);
        book_free(b);
        return NULL;
    }
    if (!b->title || !b->title[0]) {
        wchar_t *t = xwcsdup(path_basename_w(path));
        wchar_t *dot = wcsrchr(t, L'.');
        if (dot && dot != t) *dot = 0;
        book_set_title(b, t);
        free(t);
    }
    if (b->cover_loaded) {
        wchar_t cov[MAX_PATH * 2];
        wchar_t *idw = utf8_to_wide(id);
        swprintf(cov, ARRAY_LEN(cov), L"%ls\\%ls.cov", a->cover_dir, idw ? idw : L"");
        gfx_save_cover_raw(cov, &b->cover);
        free(idw);
    }
    /* parsed text/images are freed; reopening reloads from library file */
    book_free_content(b);
    if (a->nbooks >= a->cap_books) {
        a->cap_books = a->cap_books ? a->cap_books * 2 : 16;
        a->books = xrealloc(a->books, (size_t)a->cap_books * sizeof(Book *));
    }
    a->books[a->nbooks++] = b;
    store_mark_library_dirty(a);
    return b;
}

bool store_remove_book(App *a, Book *b) {
    if (!a || !b) return false;
    int idx = -1;
    for (int i = 0; i < a->nbooks; i++) if (a->books[i] == b) { idx = i; break; }
    if (idx < 0) return false;
    if (b->wpath) delete_file_w(b->wpath);
    wchar_t tmp[MAX_PATH * 2];
    swprintf(tmp, ARRAY_LEN(tmp), L"%ls\\%hs.cov", a->cover_dir, b->id);
    delete_file_w(tmp);
    swprintf(tmp, ARRAY_LEN(tmp), L"%ls\\%hs.lua", a->books_dir, b->id);
    delete_file_w(tmp);
    memmove(&a->books[idx], &a->books[idx + 1], (size_t)(a->nbooks - idx - 1) * sizeof(Book *));
    a->nbooks--;
    book_free(b);
    store_mark_library_dirty(a);
    return true;
}