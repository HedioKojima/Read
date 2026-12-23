#ifndef LEAFREAD_MARKUP_H
#define LEAFREAD_MARKUP_H

#include "util.h"

typedef enum MarkupTokType {
    MT_EOF = 0,
    MT_TEXT,
    MT_START,
    MT_END
} MarkupTokType;

typedef struct MarkupAttr {
    wchar_t *name;
    wchar_t *value;
} MarkupAttr;

#define MARKUP_MAX_ATTRS 40

typedef struct MarkupTok {
    MarkupTokType type;
    wchar_t name[48];
    MarkupAttr attrs[MARKUP_MAX_ATTRS];
    int nattrs;
    bool self_close;
    wchar_t *text;
    size_t text_len;
} MarkupTok;

void markup_tok_clear(MarkupTok *t);
bool markup_next(const wchar_t **pp, MarkupTok *t);
const wchar_t *markup_attr(const MarkupTok *t, const wchar_t *name);
bool markup_tag_is(const wchar_t *tag, const wchar_t *name);
void markup_decode_entities(const wchar_t *s, size_t len, WStrBuf *out);
/* Advance p past the matching closing tag of raw text elements (script/style/rt...). */
void markup_skip_until_close(const wchar_t **pp, const wchar_t *tag);

#endif