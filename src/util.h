#ifndef LEAFREAD_UTIL_H
#define LEAFREAD_UTIL_H

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <windows.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdarg.h>
#include <wchar.h>

#define ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define LEAFREAD_VERSION "0.1.0"
#define LEAFREAD_NAME L"拾叶阅读"

typedef struct RectF {
    float x, y, w, h;
} RectF;

static inline RectF rect_make(float x, float y, float w, float h) {
    RectF r = {x, y, w, h};
    return r;
}
static inline bool rect_contains(RectF r, float x, float y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}
static inline RectF rect_inset(RectF r, float d) {
    return rect_make(r.x + d, r.y + d, r.w - 2 * d, r.h - 2 * d);
}
static inline RectF rect_intersect(RectF a, RectF b) {
    float x1 = a.x > b.x ? a.x : b.x;
    float y1 = a.y > b.y ? a.y : b.y;
    float x2 = (a.x + a.w) < (b.x + b.w) ? (a.x + a.w) : (b.x + b.w);
    float y2 = (a.y + a.h) < (b.y + b.h) ? (a.y + a.h) : (b.y + b.h);
    if (x2 <= x1 || y2 <= y1) return rect_make(0, 0, 0, 0);
    return rect_make(x1, y1, x2 - x1, y2 - y1);
}
static inline bool rect_empty(RectF r) { return r.w <= 0 || r.h <= 0; }

/* ---------- allocation ---------- */
void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t sz);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);
wchar_t *xwcsdup(const wchar_t *s);
wchar_t *xwcsndup(const wchar_t *s, size_t n);
void xfree(void *p);

/* ---------- growable buffers ---------- */
typedef struct StrBuf {
    char *s;
    size_t len, cap;
} StrBuf;

typedef struct WStrBuf {
    wchar_t *s;
    size_t len, cap;
} WStrBuf;

void sb_init(StrBuf *b);
void sb_free(StrBuf *b);
void sb_reserve(StrBuf *b, size_t extra);
void sb_appendn(StrBuf *b, const char *s, size_t n);
void sb_append(StrBuf *b, const char *s);
void sb_putc(StrBuf *b, char c);
void sb_printf(StrBuf *b, const char *fmt, ...);
char *sb_take(StrBuf *b);
void sb_clear(StrBuf *b);

void wsb_init(WStrBuf *b);
void wsb_free(WStrBuf *b);
void wsb_reserve(WStrBuf *b, size_t extra);
void wsb_appendn(WStrBuf *b, const wchar_t *s, size_t n);
void wsb_append(WStrBuf *b, const wchar_t *s);
void wsb_putc(WStrBuf *b, wchar_t c);
void wsb_printf(WStrBuf *b, const wchar_t *fmt, ...);
wchar_t *wsb_take(WStrBuf *b);
void wsb_clear(WStrBuf *b);

/* ---------- UTF-8 / UTF-16 ---------- */
wchar_t *utf8_to_wide(const char *s);
wchar_t *utf8_to_wide_n(const char *s, int nbytes);
char *wide_to_utf8(const wchar_t *s);
char *wide_to_utf8_n(const wchar_t *s, int nchars);
void wide_copy(wchar_t *dst, size_t cap, const wchar_t *src);
bool utf8_valid(const uint8_t *data, size_t len);
/* Decode arbitrary text bytes (BOM / XML decl / UTF-8 / GB18030 / ACP). */
wchar_t *decode_text_bytes(const uint8_t *data, size_t len, char *enc_out, size_t enc_cap,
                           size_t *out_len);
/* Decode markup bytes: BOM, XML encoding=, UTF-8, then GB18030 fallback. */
wchar_t *decode_markup_bytes(const uint8_t *data, size_t len, size_t *out_len);

/* ---------- filesystem ---------- */
wchar_t *path_join_w(const wchar_t *a, const wchar_t *b);
wchar_t *path_dirname_w(const wchar_t *p);
const wchar_t *path_basename_w(const wchar_t *p);
const wchar_t *path_ext_w(const wchar_t *p);
bool file_exists_w(const wchar_t *p);
bool dir_exists_w(const wchar_t *p);
int64_t file_size_w(const wchar_t *p);
bool ensure_dir_w(const wchar_t *p);
bool ensure_parent_dir_w(const wchar_t *file_path);
uint8_t *read_file_w(const wchar_t *p, size_t *len_out);
bool write_file_w(const wchar_t *p, const void *data, size_t len);
bool delete_file_w(const wchar_t *p);
wchar_t *exe_dir_w(void);
wchar_t *cwd_w(void);
uint64_t hash_bytes(const void *data, size_t len, uint64_t seed);

/* ---------- time ---------- */
int64_t now_ms(void);
int64_t now_sec(void);
void format_relative_time(wchar_t *out, size_t cap, int64_t ts);

/* ---------- logging ---------- */
void log_set_file(const wchar_t *path);
void log_msg(const char *fmt, ...);

/* ---------- string helpers ---------- */
bool wcs_equal_ci(const wchar_t *a, const wchar_t *b);
bool wcs_starts_ci(const wchar_t *s, const wchar_t *prefix);
bool wcs_contains_ci(const wchar_t *s, const wchar_t *needle);
const wchar_t *wcs_find_ci(const wchar_t *s, const wchar_t *needle);
void wcs_lower_ascii_inplace(wchar_t *s);
char *utf8_lower_ascii(const char *s);
bool wc_is_space(wchar_t c);
bool wc_is_cjk(wchar_t c);
void wc_trim_inplace(wchar_t *s);
size_t wc_trim_len(const wchar_t *s, size_t len);
int wc_collapse_ws(wchar_t *s); /* collapse runs of whitespace, returns new len */
bool str_ieqd(const char *a, const char *b);
void str_lower_inplace(char *s);
bool str_ends_ci(const char *s, const char *suffix);
bool parse_hex_rgb(const char *s, uint32_t *rgb_out);
void format_size(wchar_t *out, size_t cap, int64_t bytes);
void format_count(wchar_t *out, size_t cap, int64_t n);
uint64_t fnv1a64(const void *data, size_t len, uint64_t seed);

/* ---------- zip-internal path helpers ---------- */
char *u8_url_decode(const char *s);
char *u8_path_normalize(const char *path);
char *u8_path_dirname(const char *path);
const char *u8_path_basename(const char *path);
const char *u8_path_ext(const char *path); /* includes dot */
char *u8_path_resolve(const char *base_dir, const char *rel);
int natural_cmp_ci(const char *a, const char *b);

/* ---------- base64 ---------- */
uint8_t *base64_decode(const char *s, size_t len, size_t *out_len);

/* ---------- clipboard ---------- */
bool clipboard_set_text(const wchar_t *text);
wchar_t *clipboard_get_text(void);

#endif