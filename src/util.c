#include "util.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <wctype.h>
#include <ctype.h>

/* ================= allocation ================= */
void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) {
        MessageBoxW(NULL, L"内存不足，无法继续运行。", LEAFREAD_NAME, MB_ICONERROR);
        ExitProcess(1);
    }
    return p;
}
void *xcalloc(size_t n, size_t sz) {
    void *p = calloc(n ? n : 1, sz ? sz : 1);
    if (!p) {
        MessageBoxW(NULL, L"内存不足，无法继续运行。", LEAFREAD_NAME, MB_ICONERROR);
        ExitProcess(1);
    }
    return p;
}
void *xrealloc(void *p, size_t n) {
    void *q = realloc(p, n ? n : 1);
    if (!q) {
        MessageBoxW(NULL, L"内存不足，无法继续运行。", LEAFREAD_NAME, MB_ICONERROR);
        ExitProcess(1);
    }
    return q;
}
char *xstrdup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s);
    char *p = xmalloc(n + 1);
    memcpy(p, s, n + 1);
    return p;
}
char *xstrndup(const char *s, size_t n) {
    if (!s) return NULL;
    char *p = xmalloc(n + 1);
    memcpy(p, s, n);
    p[n] = 0;
    return p;
}
wchar_t *xwcsdup(const wchar_t *s) {
    if (!s) return NULL;
    size_t n = wcslen(s);
    wchar_t *p = xmalloc((n + 1) * sizeof(wchar_t));
    memcpy(p, s, (n + 1) * sizeof(wchar_t));
    return p;
}
wchar_t *xwcsndup(const wchar_t *s, size_t n) {
    if (!s) return NULL;
    wchar_t *p = xmalloc((n + 1) * sizeof(wchar_t));
    memcpy(p, s, n * sizeof(wchar_t));
    p[n] = 0;
    return p;
}
void xfree(void *p) { free(p); }

/* ================= string buffers ================= */
void sb_init(StrBuf *b) { b->s = NULL; b->len = 0; b->cap = 0; }
void sb_free(StrBuf *b) { free(b->s); b->s = NULL; b->len = b->cap = 0; }
void sb_reserve(StrBuf *b, size_t extra) {
    size_t need = b->len + extra + 1;
    if (need <= b->cap) return;
    size_t nc = b->cap ? b->cap * 2 : 64;
    while (nc < need) nc *= 2;
    b->s = xrealloc(b->s, nc);
    b->cap = nc;
}
void sb_appendn(StrBuf *b, const char *s, size_t n) {
    if (!s || !n) return;
    sb_reserve(b, n);
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = 0;
}
void sb_append(StrBuf *b, const char *s) {
    if (s) sb_appendn(b, s, strlen(s));
}
void sb_putc(StrBuf *b, char c) {
    sb_reserve(b, 1);
    b->s[b->len++] = c;
    b->s[b->len] = 0;
}
void sb_printf(StrBuf *b, const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n > 0) {
        sb_reserve(b, (size_t)n);
        vsnprintf(b->s + b->len, (size_t)n + 1, fmt, ap2);
        b->len += (size_t)n;
    }
    va_end(ap2);
}
char *sb_take(StrBuf *b) {
    if (!b->s) {
        b->s = xcalloc(1, 1);
    }
    char *r = b->s;
    b->s = NULL;
    b->len = b->cap = 0;
    return r;
}
void sb_clear(StrBuf *b) {
    b->len = 0;
    if (b->s) b->s[0] = 0;
}

void wsb_init(WStrBuf *b) { b->s = NULL; b->len = 0; b->cap = 0; }
void wsb_free(WStrBuf *b) { free(b->s); b->s = NULL; b->len = b->cap = 0; }
void wsb_reserve(WStrBuf *b, size_t extra) {
    size_t need = b->len + extra + 1;
    if (need <= b->cap) return;
    size_t nc = b->cap ? b->cap * 2 : 64;
    while (nc < need) nc *= 2;
    b->s = xrealloc(b->s, nc * sizeof(wchar_t));
    b->cap = nc;
}
void wsb_appendn(WStrBuf *b, const wchar_t *s, size_t n) {
    if (!s || !n) return;
    wsb_reserve(b, n);
    memcpy(b->s + b->len, s, n * sizeof(wchar_t));
    b->len += n;
    b->s[b->len] = 0;
}
void wsb_append(WStrBuf *b, const wchar_t *s) {
    if (s) wsb_appendn(b, s, wcslen(s));
}
void wsb_putc(WStrBuf *b, wchar_t c) {
    wsb_reserve(b, 1);
    b->s[b->len++] = c;
    b->s[b->len] = 0;
}
void wsb_printf(WStrBuf *b, const wchar_t *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = _vscwprintf(fmt, ap);
    va_end(ap);
    if (n > 0) {
        wsb_reserve(b, (size_t)n);
        _vsnwprintf(b->s + b->len, (size_t)n + 1, fmt, ap2);
        b->len += (size_t)n;
    }
    va_end(ap2);
}
wchar_t *wsb_take(WStrBuf *b) {
    if (!b->s) b->s = xcalloc(1, sizeof(wchar_t));
    wchar_t *r = b->s;
    b->s = NULL;
    b->len = b->cap = 0;
    return r;
}
void wsb_clear(WStrBuf *b) {
    b->len = 0;
    if (b->s) b->s[0] = 0;
}

/* ================= UTF-8 / UTF-16 ================= */
wchar_t *utf8_to_wide_n(const char *s, int nbytes) {
    if (!s) return xcalloc(1, sizeof(wchar_t));
    if (nbytes < 0) nbytes = (int)strlen(s);
    if (nbytes == 0) return xcalloc(1, sizeof(wchar_t));
    int n = MultiByteToWideChar(CP_UTF8, 0, s, nbytes, NULL, 0);
    if (n <= 0) {
        /* tolerate malformed input: decode bytes as latin-1 */
        wchar_t *w = xmalloc(((size_t)nbytes + 1) * sizeof(wchar_t));
        for (int i = 0; i < nbytes; i++) w[i] = (unsigned char)s[i];
        w[nbytes] = 0;
        return w;
    }
    wchar_t *w = xmalloc(((size_t)n + 1) * sizeof(wchar_t));
    MultiByteToWideChar(CP_UTF8, 0, s, nbytes, w, n);
    w[n] = 0;
    return w;
}
wchar_t *utf8_to_wide(const char *s) { return utf8_to_wide_n(s, -1); }

char *wide_to_utf8_n(const wchar_t *s, int nchars) {
    if (!s) return xcalloc(1, 1);
    if (nchars < 0) nchars = (int)wcslen(s);
    if (nchars == 0) return xcalloc(1, 1);
    int n = WideCharToMultiByte(CP_UTF8, 0, s, nchars, NULL, 0, NULL, NULL);
    if (n <= 0) return xcalloc(1, 1);
    char *c = xmalloc((size_t)n + 1);
    WideCharToMultiByte(CP_UTF8, 0, s, nchars, c, n, NULL, NULL);
    c[n] = 0;
    return c;
}
char *wide_to_utf8(const wchar_t *s) { return wide_to_utf8_n(s, -1); }

void wide_copy(wchar_t *dst, size_t cap, const wchar_t *src) {
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = 0; return; }
    size_t n = wcslen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n * sizeof(wchar_t));
    dst[n] = 0;
}

bool utf8_valid(const uint8_t *d, size_t len) {
    size_t i = 0;
    while (i < len) {
        uint8_t c = d[i];
        if (c < 0x80) { i++; continue; }
        int need;
        uint32_t cp;
        if ((c & 0xE0) == 0xC0) { need = 1; cp = c & 0x1F; if (cp < 2) return false; }
        else if ((c & 0xF0) == 0xE0) { need = 2; cp = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { need = 3; cp = c & 0x07; if (cp > 4) return false; }
        else return false;
        if (i + (size_t)need >= len) return false;
        for (int k = 1; k <= need; k++) {
            if ((d[i + k] & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (d[i + k] & 0x3F);
        }
        if (need == 2 && cp < 0x800) return false;
        if (need == 3 && cp < 0x10000) return false;
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        i += (size_t)need + 1;
    }
    return true;
}

static wchar_t *utf16_to_wide(const uint8_t *d, size_t len, bool big_endian) {
    size_t n = len / 2;
    wchar_t *w = xmalloc((n + 1) * sizeof(wchar_t));
    for (size_t i = 0; i < n; i++) {
        uint16_t a = d[i * 2], b = d[i * 2 + 1];
        w[i] = big_endian ? (wchar_t)((a << 8) | b) : (wchar_t)(a | (b << 8));
    }
    w[n] = 0;
    return w;
}

static wchar_t *decode_codepage(const uint8_t *data, size_t len, UINT cp, DWORD flags) {
    if (len > 0x7FFFFFF0u) return NULL;
    int n = MultiByteToWideChar(cp, flags, (const char *)data, (int)len, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = xmalloc(((size_t)n + 1) * sizeof(wchar_t));
    MultiByteToWideChar(cp, flags, (const char *)data, (int)len, w, n);
    w[n] = 0;
    return w;
}

wchar_t *decode_text_bytes(const uint8_t *data, size_t len, char *enc_out, size_t enc_cap,
                           size_t *out_len) {
    if (enc_out && enc_cap) enc_out[0] = 0;
    if (out_len) *out_len = 0;
    if (!data) return xcalloc(1, sizeof(wchar_t));
    if (len >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
        data += 3; len -= 3;
        if (enc_out && enc_cap) snprintf(enc_out, enc_cap, "UTF-8");
        wchar_t *w = utf8_to_wide_n((const char *)data, (int)len);
        if (out_len) *out_len = wcslen(w);
        return w;
    }
    if (len >= 2 && data[0] == 0xFF && data[1] == 0xFE) {
        if (enc_out && enc_cap) snprintf(enc_out, enc_cap, "UTF-16LE");
        wchar_t *w = utf16_to_wide(data + 2, len - 2, false);
        if (out_len) *out_len = wcslen(w);
        return w;
    }
    if (len >= 2 && data[0] == 0xFE && data[1] == 0xFF) {
        if (enc_out && enc_cap) snprintf(enc_out, enc_cap, "UTF-16BE");
        wchar_t *w = utf16_to_wide(data + 2, len - 2, true);
        if (out_len) *out_len = wcslen(w);
        return w;
    }
    if (utf8_valid(data, len)) {
        if (enc_out && enc_cap) snprintf(enc_out, enc_cap, "UTF-8");
        wchar_t *w = utf8_to_wide_n((const char *)data, (int)len);
        if (out_len) *out_len = wcslen(w);
        return w;
    }
    wchar_t *w = decode_codepage(data, len, 54936, MB_ERR_INVALID_CHARS); /* GB18030 */
    if (w) {
        if (enc_out && enc_cap) snprintf(enc_out, enc_cap, "GB18030");
        if (out_len) *out_len = wcslen(w);
        return w;
    }
    w = decode_codepage(data, len, CP_ACP, 0);
    if (w) {
        if (enc_out && enc_cap) snprintf(enc_out, enc_cap, "CP_ACP");
    } else {
        w = utf8_to_wide_n((const char *)data, (int)len);
        if (enc_out && enc_cap) snprintf(enc_out, enc_cap, "UTF-8?");
    }
    if (out_len) *out_len = wcslen(w);
    return w;
}

wchar_t *decode_markup_bytes(const uint8_t *data, size_t len, size_t *out_len) {
    if (!data) return xcalloc(1, sizeof(wchar_t));
    if (len >= 2) {
        if ((data[0] == 0xFF && data[1] == 0xFE) || (data[0] == 0xFE && data[1] == 0xFF)) {
            bool be = data[0] == 0xFE;
            wchar_t *w = utf16_to_wide(data + 2, len - 2, be);
            if (out_len) *out_len = wcslen(w);
            return w;
        }
    }
    if (len >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
        wchar_t *w = utf8_to_wide_n((const char *)(data + 3), (int)(len - 3));
        if (out_len) *out_len = wcslen(w);
        return w;
    }
    /* try to read encoding= from the first bytes */
    char head[256];
    size_t hl = len < 250 ? len : 250;
    for (size_t i = 0; i < hl; i++) head[i] = (data[i] >= 32 && data[i] < 127) ? (char)tolower(data[i]) : ' ';
    head[hl] = 0;
    const char *enc = strstr(head, "encoding=");
    if (enc) {
        enc += 9;
        if (*enc == '"' || *enc == '\'') enc++;
        if (strncmp(enc, "utf-16", 6) == 0 || strncmp(enc, "utf16", 5) == 0) {
            /* detect byte order by zero-byte pattern in ASCII markup */
            size_t zeros_even = 0, zeros_odd = 0;
            size_t n = len < 200 ? len : 200;
            for (size_t i = 0; i + 1 < n; i += 2) {
                if (data[i] == 0) zeros_even++;
                if (data[i + 1] == 0) zeros_odd++;
            }
            bool be = zeros_even > zeros_odd;
            wchar_t *w = utf16_to_wide(data, len, be);
            if (out_len) *out_len = wcslen(w);
            return w;
        }
        if (strncmp(enc, "gbk", 3) == 0 || strncmp(enc, "gb2312", 6) == 0 || strncmp(enc, "gb18030", 7) == 0) {
            wchar_t *w = decode_codepage(data, len, 54936, MB_ERR_INVALID_CHARS);
            if (w) {
                if (out_len) *out_len = wcslen(w);
                return w;
            }
        }
    }
    /* UTF-16 without BOM heuristic */
    if (len >= 4) {
        size_t zeros_even = 0, zeros_odd = 0, n = len < 400 ? len : 400;
        for (size_t i = 0; i + 1 < n; i += 2) {
            if (data[i] == 0) zeros_even++;
            if (data[i + 1] == 0) zeros_odd++;
        }
        if (zeros_even > n / 8 && zeros_odd == 0) {
            wchar_t *w = utf16_to_wide(data, len, true);
            if (out_len) *out_len = wcslen(w);
            return w;
        }
        if (zeros_odd > n / 8 && zeros_even == 0) {
            wchar_t *w = utf16_to_wide(data, len, false);
            if (out_len) *out_len = wcslen(w);
            return w;
        }
    }
    if (utf8_valid(data, len)) {
        wchar_t *w = utf8_to_wide_n((const char *)data, (int)len);
        if (out_len) *out_len = wcslen(w);
        return w;
    }
    wchar_t *w = decode_codepage(data, len, 54936, MB_ERR_INVALID_CHARS);
    if (!w) w = utf8_to_wide_n((const char *)data, (int)len);
    if (out_len) *out_len = wcslen(w);
    return w;
}

/* ================= filesystem ================= */
wchar_t *path_join_w(const wchar_t *a, const wchar_t *b) {
    if (!a || !a[0]) return xwcsdup(b ? b : L"");
    if (!b || !b[0]) return xwcsdup(a);
    if (b[0] == L'\\' || b[0] == L'/' || (b[1] == L':' && (b[2] == L'\\' || b[2] == L'/')))
        return xwcsdup(b);
    size_t la = wcslen(a), lb = wcslen(b);
    wchar_t *r = xmalloc((la + lb + 2) * sizeof(wchar_t));
    memcpy(r, a, la * sizeof(wchar_t));
    size_t p = la;
    if (p && r[p - 1] != L'\\' && r[p - 1] != L'/') r[p++] = L'\\';
    memcpy(r + p, b, (lb + 1) * sizeof(wchar_t));
    return r;
}
wchar_t *path_dirname_w(const wchar_t *p) {
    if (!p) return xwcsdup(L"");
    const wchar_t *sep = NULL;
    for (const wchar_t *q = p; *q; q++) if (*q == L'\\' || *q == L'/') sep = q;
    if (!sep) return xwcsdup(L"");
    if (sep == p) return xwcsndup(p, 1);
    return xwcsndup(p, (size_t)(sep - p));
}
const wchar_t *path_basename_w(const wchar_t *p) {
    if (!p) return L"";
    const wchar_t *base = p;
    for (const wchar_t *q = p; *q; q++) if (*q == L'\\' || *q == L'/') base = q + 1;
    return base;
}
const wchar_t *path_ext_w(const wchar_t *p) {
    const wchar_t *base = path_basename_w(p);
    const wchar_t *dot = NULL;
    for (const wchar_t *q = base; *q; q++) if (*q == L'.') dot = q;
    return dot ? dot : L"";
}
bool file_exists_w(const wchar_t *p) {
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
bool dir_exists_w(const wchar_t *p) {
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
int64_t file_size_w(const wchar_t *p) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(p, GetFileExInfoStandard, &d)) return -1;
    LARGE_INTEGER li;
    li.HighPart = d.nFileSizeHigh;
    li.LowPart = d.nFileSizeLow;
    return li.QuadPart;
}
bool ensure_dir_w(const wchar_t *p) {
    if (!p || !p[0]) return false;
    if (dir_exists_w(p)) return true;
    wchar_t *tmp = xwcsdup(p);
    size_t n = wcslen(tmp);
    for (size_t i = 0; i < n; i++) {
        if (tmp[i] == L'/') tmp[i] = L'\\';
    }
    /* skip drive prefix */
    size_t start = 0;
    if (n >= 2 && tmp[1] == L':') start = 2;
    for (size_t i = start; i <= n; i++) {
        if (i == n || tmp[i] == L'\\') {
            if (i == start) continue;
            wchar_t saved = tmp[i];
            tmp[i] = 0;
            if (tmp[0] && !dir_exists_w(tmp)) CreateDirectoryW(tmp, NULL);
            tmp[i] = saved;
        }
    }
    bool ok = dir_exists_w(p);
    free(tmp);
    return ok;
}
bool ensure_parent_dir_w(const wchar_t *file_path) {
    wchar_t *dir = path_dirname_w(file_path);
    bool ok = ensure_dir_w(dir);
    free(dir);
    return ok;
}
uint8_t *read_file_w(const wchar_t *p, size_t *len_out) {
    if (len_out) *len_out = 0;
    HANDLE h = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || sz.QuadPart > (int64_t)400 * 1024 * 1024) {
        CloseHandle(h);
        return NULL;
    }
    size_t len = (size_t)sz.QuadPart;
    uint8_t *buf = xmalloc(len + 1);
    size_t got = 0;
    while (got < len) {
        DWORD chunk = (DWORD)((len - got) > 0x40000000u ? 0x40000000u : (len - got));
        DWORD rd = 0;
        if (!ReadFile(h, buf + got, chunk, &rd, NULL) || rd == 0) break;
        got += rd;
    }
    CloseHandle(h);
    buf[got] = 0;
    if (len_out) *len_out = got;
    return buf;
}
bool write_file_w(const wchar_t *p, const void *data, size_t len) {
    if (!ensure_parent_dir_w(p)) return false;
    HANDLE h = CreateFileW(p, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    const uint8_t *q = (const uint8_t *)data;
    size_t done = 0;
    bool ok = true;
    while (done < len) {
        DWORD chunk = (DWORD)((len - done) > 0x40000000u ? 0x40000000u : (len - done));
        DWORD wr = 0;
        if (!WriteFile(h, q + done, chunk, &wr, NULL) || wr == 0) { ok = false; break; }
        done += wr;
    }
    CloseHandle(h);
    return ok;
}
bool delete_file_w(const wchar_t *p) {
    if (!file_exists_w(p)) return true;
    SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL);
    return DeleteFileW(p) != 0;
}
wchar_t *exe_dir_w(void) {
    wchar_t buf[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(NULL, buf, ARRAY_LEN(buf));
    if (!n || n >= ARRAY_LEN(buf)) return xwcsdup(L".");
    for (DWORD i = n; i > 0; i--) {
        if (buf[i - 1] == L'\\' || buf[i - 1] == L'/') { buf[i - 1] = 0; break; }
    }
    return xwcsdup(buf[0] ? buf : L".");
}
wchar_t *cwd_w(void) {
    DWORD n = GetCurrentDirectoryW(0, NULL);
    wchar_t *b = xmalloc((n + 1) * sizeof(wchar_t));
    GetCurrentDirectoryW(n + 1, b);
    return b;
}
uint64_t hash_bytes(const void *data, size_t len, uint64_t seed) {
    return fnv1a64(data, len, seed);
}

/* ================= time ================= */
int64_t now_ms(void) {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return (int64_t)((u.QuadPart - 116444736000000000ULL) / 10000ULL);
}
int64_t now_sec(void) { return now_ms() / 1000; }

void format_relative_time(wchar_t *out, size_t cap, int64_t ts) {
    int64_t sec = now_sec();
    int64_t d = sec - ts;
    if (ts <= 0) { _snwprintf(out, cap, L"—"); out[cap - 1] = 0; return; }
    if (d < 0) d = 0;
    if (d < 60) _snwprintf(out, cap, L"刚刚");
    else if (d < 3600) _snwprintf(out, cap, L"%d 分钟前", (int)(d / 60));
    else if (d < 86400) _snwprintf(out, cap, L"%d 小时前", (int)(d / 3600));
    else if (d < 86400 * 7) _snwprintf(out, cap, L"%d 天前", (int)(d / 86400));
    else {
        FILETIME ft, lft;
        ULARGE_INTEGER u;
        u.QuadPart = (uint64_t)(ts * 10000000LL + 116444736000000000ULL);
        ft.dwLowDateTime = u.LowPart;
        ft.dwHighDateTime = u.HighPart;
        FileTimeToLocalFileTime(&ft, &lft);
        SYSTEMTIME st;
        FileTimeToSystemTime(&lft, &st);
        _snwprintf(out, cap, L"%04d/%02d/%02d", st.wYear, st.wMonth, st.wDay);
    }
    out[cap - 1] = 0;
}

/* ================= logging ================= */
static wchar_t g_log_path[MAX_PATH * 3];
void log_set_file(const wchar_t *path) {
    if (path) wide_copy(g_log_path, ARRAY_LEN(g_log_path), path);
    else g_log_path[0] = 0;
}
void log_msg(const char *fmt, ...) {
    char buf[4096];
    SYSTEMTIME st;
    GetLocalTime(&st);
    int n = snprintf(buf, sizeof(buf), "[%02d:%02d:%02d] ", st.wHour, st.wMinute, st.wSecond);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf + n, sizeof(buf) - (size_t)n - 2, fmt, ap);
    va_end(ap);
    size_t l = strlen(buf);
    if (l < sizeof(buf) - 1) { buf[l++] = '\n'; buf[l] = 0; }
    OutputDebugStringA(buf);
    if (g_log_path[0]) {
        HANDLE h = CreateFileW(g_log_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                               OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD wr = 0;
            WriteFile(h, buf, (DWORD)l, &wr, NULL);
            CloseHandle(h);
        }
    }
}

/* ================= string helpers ================= */
bool wcs_equal_ci(const wchar_t *a, const wchar_t *b) {
    if (a == b) return true;
    if (!a || !b) return false;
    while (*a && *b) {
        wchar_t ca = *a++, cb = *b++;
        if (ca >= L'A' && ca <= L'Z') ca += 32;
        if (cb >= L'A' && cb <= L'Z') cb += 32;
        if (ca != cb) return false;
    }
    return *a == *b;
}
bool wcs_starts_ci(const wchar_t *s, const wchar_t *prefix) {
    if (!s || !prefix) return false;
    while (*prefix) {
        wchar_t a = *s++, b = *prefix++;
        if (a >= L'A' && a <= L'Z') a += 32;
        if (b >= L'A' && b <= L'Z') b += 32;
        if (a != b) return false;
    }
    return true;
}
const wchar_t *wcs_find_ci(const wchar_t *s, const wchar_t *needle) {
    if (!s || !needle) return NULL;
    if (!*needle) return s;
    size_t nl = wcslen(needle);
    for (const wchar_t *p = s; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i]) {
            wchar_t a = p[i], b = needle[i];
            if (a >= L'A' && a <= L'Z') a += 32;
            if (b >= L'A' && b <= L'Z') b += 32;
            if (a != b) break;
            i++;
        }
        if (i == nl) return p;
    }
    return NULL;
}
bool wcs_contains_ci(const wchar_t *s, const wchar_t *needle) {
    return wcs_find_ci(s, needle) != NULL;
}
void wcs_lower_ascii_inplace(wchar_t *s) {
    if (!s) return;
    for (; *s; s++) if (*s >= L'A' && *s <= L'Z') *s += 32;
}
char *utf8_lower_ascii(const char *s) {
    char *r = xstrdup(s ? s : "");
    for (char *p = r; *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 32;
    return r;
}
bool wc_is_space(wchar_t c) {
    return c == L' ' || c == L'\t' || c == L'\n' || c == L'\r' || c == L'\f' || c == L'\v' ||
           c == 0x00A0 || c == 0x3000 || c == 0x200B || c == 0xFEFF;
}
bool wc_is_cjk(wchar_t c) {
    return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) ||
           (c >= 0xFF00 && c <= 0xFFEF) || (c >= 0xFE30 && c <= 0xFE4F);
}
size_t wc_trim_len(const wchar_t *s, size_t len) {
    size_t a = 0, b = len;
    while (a < b && wc_is_space(s[a])) a++;
    while (b > a && wc_is_space(s[b - 1])) b--;
    return b - a;
}
void wc_trim_inplace(wchar_t *s) {
    if (!s) return;
    size_t n = wcslen(s);
    size_t a = 0;
    while (a < n && wc_is_space(s[a])) a++;
    size_t b = n;
    while (b > a && wc_is_space(s[b - 1])) b--;
    if (a > 0) memmove(s, s + a, (b - a) * sizeof(wchar_t));
    s[b - a] = 0;
}
int wc_collapse_ws(wchar_t *s) {
    if (!s) return 0;
    int w = 0;
    bool pending = false;
    for (int i = 0; s[i]; i++) {
        if (wc_is_space(s[i])) {
            if (w > 0) pending = true;
        } else {
            if (pending && w > 0 && !wc_is_cjk(s[i]) && !wc_is_cjk(s[w - 1])) s[w++] = L' ';
            pending = false;
            s[w++] = s[i];
        }
    }
    s[w] = 0;
    return w;
}
bool str_ieqd(const char *a, const char *b) {
    if (a == b) return true;
    if (!a || !b) return false;
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++, cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return false;
    }
    return *a == *b;
}
void str_lower_inplace(char *s) {
    if (!s) return;
    for (; *s; s++) if (*s >= 'A' && *s <= 'Z') *s += 32;
}
bool str_ends_ci(const char *s, const char *suffix) {
    if (!s || !suffix) return false;
    size_t ls = strlen(s), lf = strlen(suffix);
    if (lf > ls) return false;
    return str_ieqd(s + ls - lf, suffix);
}
bool parse_hex_rgb(const char *s, uint32_t *rgb_out) {
    if (!s) return false;
    if (*s == '#') s++;
    size_t n = strlen(s);
    if (n != 6 && n != 3) return false;
    uint32_t v = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return false;
        if (n == 3) v = (v << 8) | (uint32_t)(d * 17);
        else v = (v << 4) | (uint32_t)d;
    }
    *rgb_out = v & 0xFFFFFF;
    return true;
}
static void insert_group_sep(wchar_t *buf, int digits, int group) {
    if (group <= 0 || digits <= group) return;
    int pos = digits - group;
    int len = (int)wcslen(buf);
    memmove(buf + pos + 1, buf + pos, (size_t)(len - pos + 1) * sizeof(wchar_t));
    buf[pos] = L',';
    insert_group_sep(buf, digits + 1, group);
}
void format_count(wchar_t *out, size_t cap, int64_t n) {
    wchar_t tmp[64];
    _snwprintf(tmp, ARRAY_LEN(tmp), L"%lld", (long long)n);
    tmp[ARRAY_LEN(tmp) - 1] = 0;
    insert_group_sep(tmp, (int)wcslen(tmp), 3);
    wide_copy(out, cap, tmp);
}
void format_size(wchar_t *out, size_t cap, int64_t bytes) {
    if (bytes < 0) { wide_copy(out, cap, L"—"); return; }
    if (bytes < 1024) _snwprintf(out, cap, L"%lld B", (long long)bytes);
    else if (bytes < 1024 * 1024) _snwprintf(out, cap, L"%.1f KB", bytes / 1024.0);
    else _snwprintf(out, cap, L"%.1f MB", bytes / (1024.0 * 1024.0));
    out[cap - 1] = 0;
}
uint64_t fnv1a64(const void *data, size_t len, uint64_t seed) {
    const uint8_t *p = (const uint8_t *)data;
    uint64_t h = seed ? seed : 1469598103934665603ULL;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

/* ================= zip path helpers ================= */
char *u8_url_decode(const char *s) {
    if (!s) return xstrdup("");
    StrBuf b;
    sb_init(&b);
    for (size_t i = 0; s[i]; i++) {
        if (s[i] == '%' && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
            int hi = isdigit((unsigned char)s[i + 1]) ? s[i + 1] - '0' : (tolower((unsigned char)s[i + 1]) - 'a' + 10);
            int lo = isdigit((unsigned char)s[i + 2]) ? s[i + 2] - '0' : (tolower((unsigned char)s[i + 2]) - 'a' + 10);
            sb_putc(&b, (char)((hi << 4) | lo));
            i += 2;
        } else {
            sb_putc(&b, s[i]);
        }
    }
    return sb_take(&b);
}
char *u8_path_normalize(const char *path) {
    if (!path) return xstrdup("");
    char *tmp = xstrdup(path);
    for (char *p = tmp; *p; p++) if (*p == '\\') *p = '/';
    const char **parts = xmalloc(sizeof(char *) * (strlen(tmp) + 2));
    int np = 0;
    char *p = tmp;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        char *start = p;
        while (*p && *p != '/') p++;
        if (*p) *p++ = 0;
        if (strcmp(start, ".") == 0) continue;
        if (strcmp(start, "..") == 0) { if (np > 0) np--; continue; }
        parts[np++] = start;
    }
    StrBuf b;
    sb_init(&b);
    for (int i = 0; i < np; i++) {
        if (i) sb_putc(&b, '/');
        sb_append(&b, parts[i]);
    }
    free(parts);
    free(tmp);
    return sb_take(&b);
}
char *u8_path_dirname(const char *path) {
    if (!path) return xstrdup("");
    const char *slash = NULL;
    for (const char *p = path; *p; p++) if (*p == '/' || *p == '\\') slash = p;
    if (!slash) return xstrdup("");
    return xstrndup(path, (size_t)(slash - path));
}
const char *u8_path_basename(const char *path) {
    if (!path) return "";
    const char *base = path;
    for (const char *p = path; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
    return base;
}
const char *u8_path_ext(const char *path) {
    const char *base = u8_path_basename(path);
    const char *dot = NULL;
    for (const char *p = base; *p; p++) if (*p == '.') dot = p;
    return dot ? dot : "";
}
char *u8_path_resolve(const char *base_dir, const char *rel) {
    if (!rel) rel = "";
    char *dec = u8_url_decode(rel);
    for (char *p = dec; *p; p++) if (*p == '\\') *p = '/';
    char *full;
    if (dec[0] == '/') {
        full = xstrdup(dec + 1);
    } else if (base_dir && base_dir[0]) {
        StrBuf b;
        sb_init(&b);
        sb_append(&b, base_dir);
        if (b.len && b.s[b.len - 1] != '/') sb_putc(&b, '/');
        sb_append(&b, dec);
        full = sb_take(&b);
    } else {
        full = xstrdup(dec);
    }
    free(dec);
    char *norm = u8_path_normalize(full);
    free(full);
    return norm;
}
int natural_cmp_ci(const char *a, const char *b) {
    const unsigned char *p = (const unsigned char *)a, *q = (const unsigned char *)b;
    while (*p && *q) {
        if (isdigit(*p) && isdigit(*q)) {
            while (*p == '0') p++;
            while (*q == '0') q++;
            const unsigned char *p0 = p, *q0 = q;
            while (isdigit(*p)) p++;
            while (isdigit(*q)) q++;
            size_t lp = (size_t)(p - p0), lq = (size_t)(q - q0);
            if (lp != lq) return lp < lq ? -1 : 1;
            int c = memcmp(p0, q0, lp);
            if (c) return c < 0 ? -1 : 1;
        } else {
            int ca = tolower(*p), cb = tolower(*q);
            if (ca != cb) return ca < cb ? -1 : 1;
            p++; q++;
        }
    }
    if (*p) return 1;
    if (*q) return -1;
    return 0;
}

/* ================= base64 ================= */
static int b64val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}
uint8_t *base64_decode(const char *s, size_t len, size_t *out_len) {
    uint8_t *out = xmalloc(len / 4 * 3 + 8);
    size_t o = 0;
    int vals[4], nv = 0;
    for (size_t i = 0; i < len; i++) {
        char c = s[i];
        if (c == '=' ) { break; }
        int v = b64val(c);
        if (v < 0) continue;
        vals[nv++] = v;
        if (nv == 4) {
            uint32_t x = ((uint32_t)vals[0] << 18) | ((uint32_t)vals[1] << 12) | ((uint32_t)vals[2] << 6) | (uint32_t)vals[3];
            out[o++] = (uint8_t)(x >> 16);
            out[o++] = (uint8_t)(x >> 8);
            out[o++] = (uint8_t)x;
            nv = 0;
        }
    }
    if (nv == 2) {
        uint32_t x = ((uint32_t)vals[0] << 18) | ((uint32_t)vals[1] << 12);
        out[o++] = (uint8_t)(x >> 16);
    } else if (nv == 3) {
        uint32_t x = ((uint32_t)vals[0] << 18) | ((uint32_t)vals[1] << 12) | ((uint32_t)vals[2] << 6);
        out[o++] = (uint8_t)(x >> 16);
        out[o++] = (uint8_t)(x >> 8);
    }
    out[o] = 0;
    if (out_len) *out_len = o;
    return out;
}

/* ================= clipboard ================= */
bool clipboard_set_text(const wchar_t *text) {
    if (!text) text = L"";
    if (!OpenClipboard(NULL)) return false;
    EmptyClipboard();
    size_t bytes = (wcslen(text) + 1) * sizeof(wchar_t);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!h) { CloseClipboard(); return false; }
    void *p = GlobalLock(h);
    memcpy(p, text, bytes);
    GlobalUnlock(h);
    SetClipboardData(CF_UNICODETEXT, h);
    CloseClipboard();
    return true;
}
wchar_t *clipboard_get_text(void) {
    if (!OpenClipboard(NULL)) return NULL;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    wchar_t *r = NULL;
    if (h) {
        const wchar_t *p = (const wchar_t *)GlobalLock(h);
        if (p) { r = xwcsdup(p); GlobalUnlock(h); }
    }
    CloseClipboard();
    return r;
}