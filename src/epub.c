#include "book.h"
#include "markup.h"
#include <string.h>
#include <stdio.h>

typedef struct MItem {
    char *id;
    char *href;     /* resolved path inside zip */
    char *media;
    char *props;
} MItem;

static void m_item_free(MItem *it) {
    free(it->id); free(it->href); free(it->media); free(it->props);
}

static const char *base_no_dir(const char *path) {
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

bool epub_parse(Book *b, Gfx *gfx, const uint8_t *data, size_t len, wchar_t *err, int errcap) {
    ZipArchive z;
    if (!zip_open_mem(&z, (uint8_t *)data, len)) {
        if (err) _snwprintf(err, errcap, L"无法打开 EPUB（不是有效的 ZIP 压缩包）");
        return false;
    }
    bool ok = false;
    char *opf_path = NULL;
    MItem *items = NULL;
    int nitems = 0, capitems = 0;
    char **spine = NULL;
    int nspine = 0, capspine = 0;
    char *spine_toc_id = NULL;
    char *meta_cover_id = NULL;
    char *guide_cover_href = NULL;
    char *nav_item_src = NULL;
    char *ncx_src = NULL;
    char **enc_paths = NULL;
    int nenc = 0, capenc = 0;
    WStrBuf author_buf, title_buf, lang_buf, pub_buf, desc_buf, field_buf;
    wsb_init(&author_buf); wsb_init(&title_buf); wsb_init(&lang_buf); wsb_init(&pub_buf);
    wsb_init(&desc_buf); wsb_init(&field_buf);

    /* ---------- 1. container.xml ---------- */
    {
        size_t cl = 0;
        uint8_t *cd = zip_read(&z, "META-INF/container.xml", &cl);
        if (cd) {
            size_t wl = 0;
            wchar_t *cw = decode_markup_bytes(cd, cl, &wl);
            free(cd);
            if (cw) {
                const wchar_t *p = cw;
                MarkupTok t;
                memset(&t, 0, sizeof(t));
                while (markup_next(&p, &t)) {
                    if (t.type == MT_START && markup_tag_is(t.name, L"rootfile")) {
                        const wchar_t *fp = markup_attr(&t, L"full-path");
                        if (fp && fp[0]) { opf_path = wide_to_utf8(fp); break; }
                    }
                }
                markup_tok_clear(&t);
                free(cw);
            }
        }
    }
    if (!opf_path) {
        if (err) _snwprintf(err, errcap, L"EPUB 缺少 META-INF/container.xml 或 OPF 声明");
        goto done;
    }
    opf_path = u8_path_normalize(opf_path);

    /* ---------- 2. encryption.xml (DRM check) ---------- */
    {
        size_t el = 0;
        uint8_t *ed = zip_read(&z, "META-INF/encryption.xml", &el);
        if (ed) {
            size_t wl = 0;
            wchar_t *ew = decode_markup_bytes(ed, el, &wl);
            free(ed);
            if (ew) {
                const wchar_t *p = ew;
                MarkupTok t;
                memset(&t, 0, sizeof(t));
                while (markup_next(&p, &t)) {
                    if (t.type == MT_START && markup_tag_is(t.name, L"CipherReference")) {
                        const wchar_t *uri = markup_attr(&t, L"URI");
                        if (uri && uri[0]) {
                            char *u8 = wide_to_utf8(uri);
                            char *dec = u8_url_decode(u8);
                            free(u8);
                            char *norm = u8_path_normalize(dec);
                            free(dec);
                            if (nenc >= capenc) { capenc = capenc ? capenc * 2 : 4; enc_paths = xrealloc(enc_paths, (size_t)capenc * sizeof(char *)); }
                            enc_paths[nenc++] = norm;
                        }
                    }
                }
                markup_tok_clear(&t);
                free(ew);
            }
        }
    }

    /* ---------- 3. OPF ---------- */
    {
        size_t ol = 0;
        uint8_t *od = zip_read(&z, opf_path, &ol);
        if (!od) {
            if (err) _snwprintf(err, errcap, L"EPUB 中找不到 OPF 文件");
            goto done;
        }
        size_t wl = 0;
        wchar_t *ow = decode_markup_bytes(od, ol, &wl);
        free(od);
        if (!ow) {
            if (err) _snwprintf(err, errcap, L"无法解码 EPUB OPF 内容");
            goto done;
        }
        char *opf_dir = u8_path_dirname(opf_path);
        const wchar_t *p = ow;
        MarkupTok t;
        memset(&t, 0, sizeof(t));
        int sec = 0;      /* 1 metadata, 2 manifest, 3 spine, 4 guide */
        int field = 0;    /* 1 title, 2 creator, 3 lang, 4 publisher, 5 desc */
        while (markup_next(&p, &t)) {
            if (t.type == MT_START) {
                if (markup_tag_is(t.name, L"metadata")) { sec = 1; continue; }
                if (markup_tag_is(t.name, L"manifest")) { sec = 2; continue; }
                if (markup_tag_is(t.name, L"spine")) {
                    sec = 3;
                    const wchar_t *toc = markup_attr(&t, L"toc");
                    if (toc && toc[0]) { free(spine_toc_id); spine_toc_id = wide_to_utf8(toc); }
                    continue;
                }
                if (markup_tag_is(t.name, L"guide")) { sec = 4; continue; }
                if (sec == 1) {
                    if (markup_tag_is(t.name, L"title")) { field = 1; wsb_clear(&field_buf); }
                    else if (markup_tag_is(t.name, L"creator")) { field = 2; wsb_clear(&field_buf); }
                    else if (markup_tag_is(t.name, L"language")) { field = 3; wsb_clear(&field_buf); }
                    else if (markup_tag_is(t.name, L"publisher")) { field = 4; wsb_clear(&field_buf); }
                    else if (markup_tag_is(t.name, L"description")) { field = 5; wsb_clear(&field_buf); }
                    else if (markup_tag_is(t.name, L"meta")) {
                        const wchar_t *nm = markup_attr(&t, L"name");
                        const wchar_t *ct = markup_attr(&t, L"content");
                        if (nm && wcs_equal_ci(nm, L"cover") && ct && ct[0]) {
                            free(meta_cover_id);
                            meta_cover_id = wide_to_utf8(ct);
                        }
                    }
                } else if (sec == 2 && markup_tag_is(t.name, L"item")) {
                    const wchar_t *id = markup_attr(&t, L"id");
                    const wchar_t *href = markup_attr(&t, L"href");
                    const wchar_t *media = markup_attr(&t, L"media-type");
                    const wchar_t *props = markup_attr(&t, L"properties");
                    if (href && href[0]) {
                        char *h8 = wide_to_utf8(href);
                        char *hdec = u8_url_decode(h8);
                        free(h8);
                        char *hash = strchr(hdec, '#');
                        if (hash) *hash = 0;
                        char *resolved = u8_path_resolve(opf_dir, hdec);
                        free(hdec);
                        if (nitems >= capitems) { capitems = capitems ? capitems * 2 : 32; items = xrealloc(items, (size_t)capitems * sizeof(MItem)); }
                        MItem *it = &items[nitems++];
                        memset(it, 0, sizeof(*it));
                        it->id = id ? wide_to_utf8(id) : xstrdup("");
                        it->href = resolved;
                        it->media = media ? wide_to_utf8(media) : xstrdup("");
                        it->props = props ? wide_to_utf8(props) : xstrdup("");
                    }
                } else if (sec == 3 && markup_tag_is(t.name, L"itemref")) {
                    const wchar_t *idref = markup_attr(&t, L"idref");
                    const wchar_t *linear = markup_attr(&t, L"linear");
                    if (linear && wcs_equal_ci(linear, L"no")) continue;
                    if (idref && idref[0]) {
                        char *id8 = wide_to_utf8(idref);
                        if (nspine >= capspine) { capspine = capspine ? capspine * 2 : 32; spine = xrealloc(spine, (size_t)capspine * sizeof(char *)); }
                        spine[nspine++] = id8;
                    }
                } else if (sec == 4 && markup_tag_is(t.name, L"reference")) {
                    const wchar_t *type = markup_attr(&t, L"type");
                    const wchar_t *href = markup_attr(&t, L"href");
                    if (type && href && wcs_equal_ci(type, L"cover")) {
                        char *h8 = wide_to_utf8(href);
                        char *hdec = u8_url_decode(h8);
                        free(h8);
                        char *hash = strchr(hdec, '#');
                        if (hash) *hash = 0;
                        free(guide_cover_href);
                        guide_cover_href = u8_path_resolve(opf_dir, hdec);
                        free(hdec);
                    }
                }
            } else if (t.type == MT_TEXT) {
                if (sec == 1 && field && t.text) wsb_appendn(&field_buf, t.text, t.text_len);
            } else if (t.type == MT_END) {
                if (markup_tag_is(t.name, L"metadata") || markup_tag_is(t.name, L"manifest") ||
                    markup_tag_is(t.name, L"spine") || markup_tag_is(t.name, L"guide")) {
                    sec = 0;
                } else if (sec == 1 && field) {
                    bool match = (field == 1 && markup_tag_is(t.name, L"title")) ||
                                 (field == 2 && markup_tag_is(t.name, L"creator")) ||
                                 (field == 3 && markup_tag_is(t.name, L"language")) ||
                                 (field == 4 && markup_tag_is(t.name, L"publisher")) ||
                                 (field == 5 && markup_tag_is(t.name, L"description"));
                    if (match) {
                        wchar_t *val = xwcsdup(field_buf.s ? field_buf.s : L"");
                        wc_collapse_ws(val);
                        wc_trim_inplace(val);
                        if (val[0]) {
                            if (field == 1) wsb_clear(&title_buf), wsb_append(&title_buf, val);
                            else if (field == 2) {
                                if (author_buf.len) wsb_append(&author_buf, L"、");
                                wsb_append(&author_buf, val);
                            } else if (field == 3) { if (!lang_buf.len) wsb_append(&lang_buf, val); }
                            else if (field == 4) { if (!pub_buf.len) wsb_append(&pub_buf, val); }
                            else if (field == 5) { if (!desc_buf.len) { wsb_append(&desc_buf, val); if (desc_buf.len > 600) desc_buf.s[600] = 0; } }
                        }
                        free(val);
                        field = 0;
                    }
                }
            }
        }
        markup_tok_clear(&t);
        free(ow);
        free(opf_dir);
    }

    if (title_buf.len) { free(b->title); b->title = xwcsdup(title_buf.s); }
    if (author_buf.len) book_set_author(b, author_buf.s);
    if (lang_buf.len) { free(b->language); b->language = xwcsdup(lang_buf.s); }
    if (pub_buf.len) { free(b->publisher); b->publisher = xwcsdup(pub_buf.s); }
    if (desc_buf.len) { free(b->description); b->description = xwcsdup(desc_buf.s); }

    /* ---------- 4. spine -> chapters ---------- */
    if (nspine == 0) {
        if (err) _snwprintf(err, errcap, L"EPUB 的 OPF 中没有阅读顺序（spine）");
        goto done;
    }
    for (int si = 0; si < nspine; si++) {
        MItem *it = NULL;
        for (int k = 0; k < nitems; k++) {
            if (strcmp(items[k].id, spine[si]) == 0) { it = &items[k]; break; }
        }
        if (!it) continue;
        /* DRM check */
        for (int e = 0; e < nenc; e++) {
            if (str_ieqd(enc_paths[e], it->href)) {
                if (err) _snwprintf(err, errcap, L"该 EPUB 受 DRM 加密保护，无法打开");
                goto done;
            }
        }
        size_t fl = 0;
        uint8_t *fd = zip_read(&z, it->href, &fl);
        if (!fd) continue;
        size_t wl = 0;
        wchar_t *html = decode_markup_bytes(fd, fl, &wl);
        free(fd);
        if (!html) continue;
        Chapter *c = book_add_chapter(b, L"", it->href);
        ParseCtx ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.gfx = gfx; ctx.book = b; ctx.zip = &z; ctx.local_dir = NULL;
        char *base = u8_path_dirname(it->href);
        HtmlParseOptions opts;
        memset(&opts, 0, sizeof(opts));
        opts.ctx = &ctx;
        opts.zip_base = base;
        html_parse_chapter(c, html, wl, &opts);
        free(base);
        free(html);
        if (c->nparas == 0) {
            b->nchapters--;
            chapter_free(c);
            continue;
        }
        chapter_finalize_title(c);
    }
    if (b->nchapters == 0) {
        if (err) _snwprintf(err, errcap, L"EPUB 中没有可显示的章节内容");
        goto done;
    }
    if (!b->title || !b->title[0]) {
        const wchar_t *base = path_basename_w(b->wpath ? b->wpath : L"");
        wchar_t *tt = xwcsdup(base);
        wchar_t *dot = wcsrchr(tt, L'.');
        if (dot && dot != tt) *dot = 0;
        wc_trim_inplace(tt);
        book_set_title(b, tt);
        free(tt);
    }

    /* ---------- 5. cover ---------- */
    {
        MItem *ci = NULL;
        for (int k = 0; k < nitems; k++) {
            if (items[k].props && strstr(items[k].props, "cover-image")) { ci = &items[k]; break; }
        }
        if (!ci && meta_cover_id) {
            for (int k = 0; k < nitems; k++) if (strcmp(items[k].id, meta_cover_id) == 0) { ci = &items[k]; break; }
        }
        if (!ci && guide_cover_href) {
            for (int k = 0; k < nitems; k++) if (str_ieqd(items[k].href, guide_cover_href)) { ci = &items[k]; break; }
            /* guide cover may point to an HTML page; look for an image inside it later, skip here */
        }
        if (!ci) {
            for (int k = 0; k < nitems; k++) {
                if (strstr(items[k].props, "cover") && strstr(items[k].media, "image")) { ci = &items[k]; break; }
            }
        }
        if (!ci) {
            for (int k = 0; k < nitems; k++) {
                const char *bn = base_no_dir(items[k].href);
                if (strstr(bn, "cover") && strstr(items[k].media, "image")) { ci = &items[k]; break; }
            }
        }
        if (ci) {
            size_t il = 0;
            uint8_t *id = zip_read(&z, ci->href, &il);
            if (id) { parse_make_cover(b, gfx, id, il); free(id); }
        }
    }

    /* ---------- 6. TOC: nav document, then NCX ---------- */
    for (int k = 0; k < nitems; k++) {
        if (strstr(items[k].props, "nav")) { free(nav_item_src); nav_item_src = xstrdup(items[k].href); break; }
    }
    if (spine_toc_id) {
        for (int k = 0; k < nitems; k++) if (strcmp(items[k].id, spine_toc_id) == 0) { free(ncx_src); ncx_src = xstrdup(items[k].href); break; }
    }
    if (!ncx_src) {
        for (int k = 0; k < nitems; k++) {
            if (strstr(items[k].media, "dtbncx") || str_ends_ci(items[k].href, ".ncx")) { free(ncx_src); ncx_src = xstrdup(items[k].href); break; }
        }
    }

    bool toc_done = false;
    if (nav_item_src) {
        size_t nl = 0;
        uint8_t *nd = zip_read(&z, nav_item_src, &nl);
        if (nd) {
            size_t wl = 0;
            wchar_t *nw = decode_markup_bytes(nd, nl, &wl);
            free(nd);
            if (nw) {
                char *nav_dir = u8_path_dirname(nav_item_src);
                const wchar_t *p = nw;
                MarkupTok t;
                memset(&t, 0, sizeof(t));
                bool in_nav = false, nav_finished = false, a_started = false;
                int ol_depth = 0;
                char *a_href = NULL;
                WStrBuf a_text;
                wsb_init(&a_text);
                while (markup_next(&p, &t) && !nav_finished) {
                    if (t.type == MT_START) {
                        if (!in_nav && markup_tag_is(t.name, L"nav")) {
                            const wchar_t *type = markup_attr(&t, L"type");
                            if (!type || wcs_contains_ci(type, L"toc")) { in_nav = true; ol_depth = 0; }
                            continue;
                        }
                        if (!in_nav) continue;
                        if (markup_tag_is(t.name, L"ol")) ol_depth++;
                        else if (markup_tag_is(t.name, L"a")) {
                            const wchar_t *href = markup_attr(&t, L"href");
                            free(a_href); a_href = href ? wide_to_utf8(href) : NULL;
                            wsb_clear(&a_text);
                            a_started = (a_href != NULL);
                        }
                    } else if (t.type == MT_TEXT && in_nav && a_started && t.text) {
                        wsb_appendn(&a_text, t.text, t.text_len);
                    } else if (t.type == MT_END) {
                        if (!in_nav) continue;
                        if (markup_tag_is(t.name, L"a") && a_started) {
                            wchar_t *txt = xwcsdup(a_text.s ? a_text.s : L"");
                            wc_collapse_ws(txt);
                            wc_trim_inplace(txt);
                            if (txt[0] && a_href) {
                                char *dec = u8_url_decode(a_href);
                                char *hash = strchr(dec, '#');
                                char *frag = NULL;
                                if (hash) { *hash = 0; frag = xstrdup(hash + 1); }
                                char *path = u8_path_resolve(nav_dir, dec);
                                free(dec);
                                StrBuf hb;
                                sb_init(&hb);
                                sb_append(&hb, path);
                                if (frag && frag[0]) { sb_putc(&hb, '#'); sb_append(&hb, frag); }
                                int depth = ol_depth > 0 ? ol_depth - 1 : 0;
                                if (depth > 4) depth = 4;
                                book_add_toc(b, depth, txt, hb.s ? hb.s : "");
                                sb_free(&hb);
                                free(frag);
                                free(path);
                            }
                            free(txt);
                            free(a_href); a_href = NULL;
                            a_started = false;
                        } else if (markup_tag_is(t.name, L"ol")) {
                            if (ol_depth > 0) ol_depth--;
                        } else if (markup_tag_is(t.name, L"nav")) {
                            in_nav = false;
                            nav_finished = true;
                        }
                    }
                }
                if (a_href) free(a_href);
                wsb_free(&a_text);
                markup_tok_clear(&t);
                free(nw);
                free(nav_dir);
                if (b->ntoc > 0) { book_resolve_toc(b); toc_done = true; }
            }
        }
    }
    if (!toc_done && ncx_src) {
        size_t nl = 0;
        uint8_t *nd = zip_read(&z, ncx_src, &nl);
        if (nd) {
            size_t wl = 0;
            wchar_t *nw = decode_markup_bytes(nd, nl, &wl);
            free(nd);
            if (nw) {
                char *ncx_dir = u8_path_dirname(ncx_src);
                const wchar_t *p = nw;
                MarkupTok t;
                memset(&t, 0, sizeof(t));
                int np_depth = 0;
                bool in_text = false;
                WStrBuf tbuf;
                wsb_init(&tbuf);
                while (markup_next(&p, &t)) {
                    if (t.type == MT_START) {
                        if (markup_tag_is(t.name, L"navPoint")) {
                            np_depth++;
                            wsb_clear(&tbuf);
                        } else if (markup_tag_is(t.name, L"text")) {
                            in_text = true;
                        } else if (markup_tag_is(t.name, L"content")) {
                            const wchar_t *src = markup_attr(&t, L"src");
                            if (src && src[0]) {
                                wchar_t *txt = xwcsdup(tbuf.s ? tbuf.s : L"");
                                wc_collapse_ws(txt);
                                wc_trim_inplace(txt);
                                if (!txt[0]) { free(txt); txt = xwcsdup(L"未命名"); }
                                char *s8 = wide_to_utf8(src);
                                char *dec = u8_url_decode(s8);
                                free(s8);
                                char *hash = strchr(dec, '#');
                                char *frag = NULL;
                                if (hash) { *hash = 0; frag = xstrdup(hash + 1); }
                                char *path = u8_path_resolve(ncx_dir, dec);
                                free(dec);
                                StrBuf hb;
                                sb_init(&hb);
                                sb_append(&hb, path);
                                if (frag && frag[0]) { sb_putc(&hb, '#'); sb_append(&hb, frag); }
                                int depth = np_depth > 0 ? np_depth - 1 : 0;
                                if (depth > 4) depth = 4;
                                book_add_toc(b, depth, txt, hb.s ? hb.s : "");
                                sb_free(&hb);
                                free(path);
                                free(frag);
                                free(txt);
                            }
                        }
                    } else if (t.type == MT_TEXT) {
                        if (in_text && t.text) wsb_appendn(&tbuf, t.text, t.text_len);
                    } else if (t.type == MT_END) {
                        if (markup_tag_is(t.name, L"text")) in_text = false;
                        else if (markup_tag_is(t.name, L"navPoint")) { if (np_depth > 0) np_depth--; }
                    }
                }
                wsb_free(&tbuf);
                markup_tok_clear(&t);
                free(nw);
                free(ncx_dir);
                if (b->ntoc > 0) { book_resolve_toc(b); toc_done = true; }
            }
        }
    }

    /* filter unresolved toc entries */
    if (b->ntoc > 0) {
        int w = 0;
        for (int i = 0; i < b->ntoc; i++) {
            if (b->toc[i].chapter >= 0 && b->toc[i].chapter < b->nchapters) {
                if (w != i) b->toc[w] = b->toc[i];
                w++;
            } else {
                free(b->toc[i].title);
                free(b->toc[i].href);
            }
        }
        b->ntoc = w;
    }
    if (b->ntoc == 0) {
        int heads = 0;
        for (int i = 0; i < b->nchapters && heads < 1; i++)
            for (int j = 0; j < b->chapters[i].nparas; j++)
                if (b->chapters[i].paras[j].kind <= PARA_H3 && b->chapters[i].paras[j].len > 0) { heads++; break; }
        if (heads > 0) book_fill_toc_headings(b, 3000);
        else book_fill_toc_from_chapters(b, 0);
    }
    ok = true;

done:
    for (int i = 0; i < nitems; i++) m_item_free(&items[i]);
    free(items);
    for (int i = 0; i < nspine; i++) free(spine[i]);
    free(spine);
    for (int i = 0; i < nenc; i++) free(enc_paths[i]);
    free(enc_paths);
    free(opf_path);
    free(spine_toc_id);
    free(meta_cover_id);
    free(guide_cover_href);
    free(nav_item_src);
    free(ncx_src);
    wsb_free(&author_buf); wsb_free(&title_buf); wsb_free(&lang_buf); wsb_free(&pub_buf);
    wsb_free(&desc_buf); wsb_free(&field_buf);
    zip_close(&z);
    return ok;
}