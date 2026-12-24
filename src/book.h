#ifndef LEAFREAD_BOOK_H
#define LEAFREAD_BOOK_H

#include "util.h"
#include "gfx.h"
#include "zip_util.h"

typedef enum ParaKind {
    PARA_P = 0,
    PARA_H1,
    PARA_H2,
    PARA_H3,
    PARA_H4,
    PARA_QUOTE,
    PARA_LI,
    PARA_CODE,
    PARA_HR,
    PARA_IMAGE,
    PARA_CENTER
} ParaKind;

enum {
    SF_BOLD = 1 << 0,
    SF_ITALIC = 1 << 1,
    SF_UNDERLINE = 1 << 2,
    SF_STRIKE = 1 << 3,
    SF_CODE = 1 << 4,
    SF_LINK = 1 << 5,
    SF_SUPER = 1 << 6,
    SF_SUB = 1 << 7,
    SF_SMALL = 1 << 8
};

enum {
    PARAF_FULLPAGE = 1 << 0,
    PARAF_CENTER = 1 << 1
};

typedef struct StyleRun {
    uint32_t off, len;
    uint32_t flags;
} StyleRun;

typedef struct LinkRef {
    uint32_t off, len;
    char *href;
} LinkRef;

typedef struct Anchor {
    char *id;
    uint32_t off;
} Anchor;

typedef struct Para {
    uint32_t off, len;
    uint8_t kind;
    uint8_t align;       /* 0 left, 1 center, 2 right */
    uint8_t list_level;
    uint8_t flags;
    wchar_t marker[6];   /* list bullet or "12." — 5 chars + NUL is plenty for a marker */
    int image_idx;       /* for PARA_IMAGE, -1 otherwise */
} Para;

typedef struct Chapter {
    wchar_t *title;
    char *src;                 /* normalized internal path (zip) or filename */
    wchar_t *text;             /* UTF-16, paragraphs separated by '\n' */
    uint32_t text_len, text_cap;
    StyleRun *runs;
    int nruns, cap_runs;
    LinkRef *links;
    int nlinks, cap_links;
    Anchor *anchors;
    int nanchors, cap_anchors;
    Para *paras;
    int nparas, cap_paras;
    double weight;       /* cached layout weight (chars + images/hr) */
    double weight_start; /* cumulative weight before this chapter */
} Chapter;

typedef struct TocEntry {
    int depth;
    wchar_t *title;
    char *href;
    int chapter;       /* resolved index or -1 */
    uint32_t off;      /* resolved char offset */
} TocEntry;

typedef struct BookImage {
    char *id;
    char *zip_entry;     /* entry inside the book's ZIP container; loaded on demand when non-NULL */
    int w, h;            /* intrinsic dimensions, read from the image header (no pixel decode) */
    int max_dim;         /* downscale cap applied when lazily decoding for display */
    uint8_t *data;       /* inline original bytes (FB2 / local-file formats); NULL for ZIP refs */
    size_t data_len;
    ID2D1Bitmap *bitmap; /* lazily created D2D bitmap; pixels are released right after upload */
    size_t bitmap_bytes; /* approximate GPU/bitmap bytes accounted against Book.bitmap_bytes */
    int64_t last_used;   /* LRU timestamp (ms) for bitmap cache eviction */
} BookImage;

typedef struct Annotation {
    int id;
    int chapter;
    uint32_t start, end;
    int color;         /* 0..4 */
    char *note;        /* UTF-8 or NULL */
    wchar_t *quote;
    int64_t created;
} Annotation;

typedef struct Bookmark {
    int id;
    int chapter;
    uint32_t off;
    wchar_t *quote;
    int64_t created;
} Bookmark;

typedef struct Book {
    char id[24];          /* 16 hex chars */
    char *format;         /* EPUB / TXT / MD / HTML / FB2 / CBZ */
    char *relfile;        /* filename inside <data>/books */
    wchar_t *wpath;       /* absolute path to book file */
    wchar_t *orig_name;   /* original filename at import (for fallback titles) */
    wchar_t *title;
    wchar_t *author;
    wchar_t *language;
    wchar_t *publisher;
    wchar_t *description;
    int64_t file_size;
    int64_t added_at, opened_at;
    double progress;      /* 0..1 (last known) */
    int last_chapter;
    uint32_t last_off;
    bool is_comic;

    /* cover (kept loaded, independent from parsed content) */
    ImageBitmap cover;
    bool cover_loaded;
    bool cover_failed;

    /* parsed content */
    bool loaded;
    Chapter *chapters;
    int nchapters, cap_chapters;
    BookImage *images;
    int nimages, cap_images;
    size_t bitmap_bytes;   /* sum of cached BookImage.bitmap sizes (bounded by BOOK_BITMAP_BUDGET) */
    TocEntry *toc;
    int ntoc, cap_toc;
    double total_weight;  /* cached sum of chapter weights */

    /* annotations / bookmarks state */
    Annotation *anns;
    int nanns, cap_anns;
    Bookmark *bms;
    int nbms, cap_bms;
    int next_ann_id, next_bm_id;
    bool state_dirty;
} Book;

/* ---------- book lifecycle ---------- */
Book *book_new(void);
void book_free_content(Book *b);
void book_free(Book *b);
void book_set_title(Book *b, const wchar_t *title);
void book_set_author(Book *b, const wchar_t *author);
void book_add_annotation(Book *b, Annotation a);
void book_remove_annotation(Book *b, int id);
Annotation *book_find_annotation(Book *b, int id);
void book_add_bookmark(Book *b, Bookmark bm);
void book_remove_bookmark(Book *b, int id);
Bookmark *book_find_bookmark_at(Book *b, int chapter, uint32_t off, uint32_t tolerance);
bool book_is_bookmarked_at(Book *b, int chapter, uint32_t off, uint32_t tolerance);

/* ---------- chapter builder ---------- */
Chapter *book_add_chapter(Book *b, const wchar_t *title, const char *src);
void chapter_free(Chapter *c);
void chapter_reserve_text(Chapter *c, uint32_t extra);
void chapter_add_anchor(Chapter *c, const char *id, uint32_t off);
void chapter_add_link(Chapter *c, uint32_t off, uint32_t len, const char *href);
void chapter_add_style(Chapter *c, uint32_t off, uint32_t len, uint32_t flags);
void chapter_add_hr(Chapter *c);
void chapter_add_image(Chapter *c, int image_idx, bool fullpage);
void chapter_finalize_title(Chapter *c);
int chapter_find_anchor(const Chapter *c, const char *id, uint32_t *off_out);
int chapter_para_at(const Chapter *c, uint32_t off);
wchar_t *chapter_text_range(const Chapter *c, uint32_t start, uint32_t end);
void chapter_text_snippet(const Chapter *c, uint32_t start, uint32_t max_chars, wchar_t *out, size_t cap);

typedef struct ParaBuilder {
    WStrBuf text;
    StyleRun *runs;
    int nruns, cap_runs;
    LinkRef *links;
    int nlinks, cap_links;
    uint8_t kind;
    uint8_t align;
    uint8_t list_level;
    uint8_t flags;
    wchar_t marker[12];
    int image_idx;
} ParaBuilder;

void para_reset(ParaBuilder *pb, int kind, int align);
void para_free(ParaBuilder *pb);
void para_add_text(ParaBuilder *pb, const wchar_t *text, int len, uint32_t flags);
void para_add_char(ParaBuilder *pb, wchar_t c, uint32_t flags);
void para_add_link(ParaBuilder *pb, uint32_t start, uint32_t len, const char *href);
bool chapter_flush_para(Chapter *c, ParaBuilder *pb);

/* ---------- toc / images ---------- */
void book_add_toc(Book *b, int depth, const wchar_t *title, const char *href);
void book_resolve_toc(Book *b);
void book_fill_toc_from_chapters(Book *b, int max_depth);
void book_fill_toc_headings(Book *b, int max_entries);
int book_find_chapter_by_src(const Book *b, const char *src);
int book_add_image_decoded(Book *b, const char *id, const uint8_t *data, size_t len, Gfx *gfx,
                           int max_dim);
int book_add_image_zip(Book *b, const char *id, const char *entry, const uint8_t *probe, size_t probe_len,
                       Gfx *gfx, int max_dim);
BookImage *book_find_image(Book *b, const char *id);
int book_image_index(Book *b, const char *id);
void book_image_free(BookImage *img);
bool book_resolve_href(Book *b, int from_chapter, const char *href, int *out_chapter,
                       uint32_t *out_off);
uint8_t *book_image_load_bytes(Book *b, BookImage *im, size_t *out_len, bool *must_free);

/* ---------- shared parsing ---------- */
#define LEAFREAD_MAX_BOOK_BYTES (300u * 1024u * 1024u)
/* Raised so a single ~20 MB text document fits before post-parse chapter splitting. */
#define LEAFREAD_MAX_CHAPTER_TEXT (32u * 1000u * 1000u)
#define LEAFREAD_MAX_PARA_CHARS 12000u
#define BOOK_BITMAP_BUDGET (16u * 1024u * 1024u)
#define LEAFREAD_SPLIT_TARGET 24000.0

const char *book_detect_format(const wchar_t *path);
bool book_is_supported_path(const wchar_t *path);
bool book_parse_file(Book *b, Gfx *gfx, wchar_t *err, int errcap);

/* implemented in formats.c, used by html/md parser */
typedef struct ParseCtx {
    Gfx *gfx;
    Book *book;
    ZipArchive *zip;
    wchar_t *local_dir;
} ParseCtx;
int parse_resolve_image(ParseCtx *ctx, const char *src, const char *zip_base, int max_dim);
void parse_make_cover(Book *b, Gfx *gfx, const uint8_t *data, size_t len);

/* parser entry points */
bool epub_parse(Book *b, Gfx *gfx, const uint8_t *data, size_t len, wchar_t *err, int errcap);
bool txt_parse(Book *b, Gfx *gfx, const uint8_t *data, size_t len, wchar_t *err, int errcap);
bool md_parse(Book *b, Gfx *gfx, const uint8_t *data, size_t len, const wchar_t *wpath, wchar_t *err, int errcap);
bool html_file_parse(Book *b, Gfx *gfx, const uint8_t *data, size_t len, const wchar_t *wpath, wchar_t *err, int errcap);
bool fb2_parse(Book *b, Gfx *gfx, const uint8_t *data, size_t len, wchar_t *err, int errcap);
bool cbz_parse(Book *b, Gfx *gfx, const uint8_t *data, size_t len, wchar_t *err, int errcap);

/* HTML / XHTML document parser (html.c) */
typedef struct HtmlParseOptions {
    ParseCtx *ctx;
    const char *zip_base;       /* base dir for resolving images, or NULL */
    bool collect_headings;      /* unused placeholder */
} HtmlParseOptions;
bool html_parse_chapter(Chapter *ch, const wchar_t *html, size_t len, const HtmlParseOptions *opts);

#endif