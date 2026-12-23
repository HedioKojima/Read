#define INITGUID
#include "gfx.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

static inline ULONG com_release(void *p) {
    if (!p) return 0;
    return ((IUnknown *)p)->lpVtbl->Release((IUnknown *)p);
}

/* Direct2D C helpers: follow inherited base vtables. */
static inline void rt_begin(ID2D1RenderTarget *rt) { rt->lpVtbl->BeginDraw(rt); }
static inline HRESULT rt_end(ID2D1RenderTarget *rt) { return rt->lpVtbl->EndDraw(rt, NULL, NULL); }
static inline void rt_clear(ID2D1RenderTarget *rt, const Color *c) { rt->lpVtbl->Clear(rt, c); }
static inline void rt_set_dpi(ID2D1RenderTarget *rt, float dpi) { rt->lpVtbl->SetDpi(rt, dpi, dpi); }
static inline void rt_set_transform_identity(ID2D1RenderTarget *rt) {
    D2D1_MATRIX_3X2_F m = {1, 0, 0, 1, 0, 0};
    rt->lpVtbl->SetTransform(rt, &m);
}

static D2D1_RECT_F to_d2d_rect(RectF r) {
    D2D1_RECT_F d = {r.x, r.y, r.x + r.w, r.y + r.h};
    return d;
}

bool gfx_init(Gfx *g, HWND hwnd) {
    memset(g, 0, sizeof(*g));
    g->hwnd = hwnd;
    g->dpi = 96.0f;
    g->scale = 1.0f;
    if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IWICImagingFactory, (void **)&g->wic))) {
        log_msg("gfx: WIC factory failed");
        return false;
    }
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &IID_ID2D1Factory, NULL,
                                 (void **)&g->d2d))) {
        log_msg("gfx: D2D1CreateFactory failed");
        return false;
    }
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, &IID_IDWriteFactory,
                                   (IUnknown **)&g->dwrite))) {
        log_msg("gfx: DWriteCreateFactory failed");
        return false;
    }
    g->dwrite->lpVtbl->GetSystemFontCollection(g->dwrite, &g->fonts, FALSE);

    D2D1_STROKE_STYLE_PROPERTIES sp = {D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                       D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f};
    g->d2d->lpVtbl->CreateStrokeStyle(g->d2d, &sp, NULL, 0, &g->round_stroke);
    D2D1_STROKE_STYLE_PROPERTIES dp = {D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                       D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_DASH, 0.0f};
    g->d2d->lpVtbl->CreateStrokeStyle(g->d2d, &dp, NULL, 0, &g->dash_stroke);
    return true;
}

void gfx_clear_brush_cache(Gfx *g) {
    for (int i = 0; i < g->nbrushes; i++) {
        if (g->brushes[i].brush) com_release(g->brushes[i].brush);
    }
    g->nbrushes = 0;
}

static void gfx_clear_format_cache(Gfx *g) {
    for (int i = 0; i < g->nformats; i++) {
        if (g->formats[i].ellipsis) g->formats[i].ellipsis->lpVtbl->Release(g->formats[i].ellipsis);
        if (g->formats[i].fmt) g->formats[i].fmt->lpVtbl->Release(g->formats[i].fmt);
    }
    g->nformats = 0;
}

void gfx_shutdown(Gfx *g) {
    gfx_clear_brush_cache(g);
    gfx_clear_format_cache(g);
    while (g->nlayers > 0) gfx_pop_round_clip(g);
    if (g->rt) com_release(g->rt);
    if (g->dcrt) com_release(g->dcrt);
    if (g->round_stroke) com_release(g->round_stroke);
    if (g->dash_stroke) com_release(g->dash_stroke);
    if (g->fonts) g->fonts->lpVtbl->Release(g->fonts);
    if (g->dwrite) g->dwrite->lpVtbl->Release(g->dwrite);
    if (g->d2d) com_release(g->d2d);
    if (g->wic) g->wic->lpVtbl->Release(g->wic);
    if (g->dib) DeleteObject(g->dib);
    if (g->memdc) DeleteDC(g->memdc);
    memset(g, 0, sizeof(*g));
}

bool gfx_resize(Gfx *g, int px_w, int px_h, UINT dpi) {
    if (px_w < 1) px_w = 1;
    if (px_h < 1) px_h = 1;
    if (dpi == 0) dpi = 96;
    g->dpi = (float)dpi;
    g->scale = g->dpi / 96.0f;
    if (!g->memdc) {
        HDC sdc = GetDC(NULL);
        g->memdc = CreateCompatibleDC(sdc);
        ReleaseDC(NULL, sdc);
    }
    if (g->dib && (g->px_w != px_w || g->px_h != px_h)) {
        DeleteObject(g->dib);
        g->dib = NULL;
        g->bits = NULL;
    }
    if (!g->dib) {
        BITMAPINFO bi;
        memset(&bi, 0, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = px_w;
        bi.bmiHeader.biHeight = -px_h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        g->dib = CreateDIBSection(g->memdc, &bi, DIB_RGB_COLORS, &g->bits, NULL, 0);
        if (!g->dib) return false;
        SelectObject(g->memdc, g->dib);
        g->px_w = px_w;
        g->px_h = px_h;
    }
    if (!g->dcrt) {
        D2D1_RENDER_TARGET_PROPERTIES props;
        memset(&props, 0, sizeof(props));
        props.type = D2D1_RENDER_TARGET_TYPE_DEFAULT;
        props.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
        props.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
        props.dpiX = g->dpi;
        props.dpiY = g->dpi;
        props.usage = D2D1_RENDER_TARGET_USAGE_NONE;
        props.minLevel = D2D1_FEATURE_LEVEL_DEFAULT;
        HRESULT hr = g->d2d->lpVtbl->CreateDCRenderTarget(g->d2d, &props, &g->dcrt);
        if (FAILED(hr)) {
            log_msg("gfx: CreateDCRenderTarget failed 0x%lx", (unsigned long)hr);
            return false;
        }
        g->rt = (ID2D1RenderTarget *)g->dcrt;
    }
    rt_set_dpi(g->rt, g->dpi);
    return true;
}

void gfx_begin(Gfx *g, Color clear) {
    RECT rc = {0, 0, g->px_w, g->px_h};
    g->dcrt->lpVtbl->BindDC(g->dcrt, g->memdc, &rc);
    rt_set_dpi(g->rt, g->dpi);
    rt_begin(g->rt);
    rt_set_transform_identity(g->rt);
    rt_clear(g->rt, &clear);
}

void gfx_end(Gfx *g, HDC target_dc, int x, int y, int w, int h) {
    HRESULT hr = rt_end(g->rt);
    if (FAILED(hr)) log_msg("gfx: EndDraw failed 0x%lx", (unsigned long)hr);
    BitBlt(target_dc, x, y, w, h, g->memdc, 0, 0, SRCCOPY);
}

ID2D1SolidColorBrush *gfx_brush(Gfx *g, Color c) {
    /* quantize to 8-bit for a stable cache */
    c.r = floorf(c.r * 255.0f + 0.5f) / 255.0f;
    c.g = floorf(c.g * 255.0f + 0.5f) / 255.0f;
    c.b = floorf(c.b * 255.0f + 0.5f) / 255.0f;
    c.a = floorf(c.a * 255.0f + 0.5f) / 255.0f;
    for (int i = 0; i < g->nbrushes; i++) {
        Color k = g->brushes[i].color;
        if (fabsf(k.r - c.r) < 0.001f && fabsf(k.g - c.g) < 0.001f && fabsf(k.b - c.b) < 0.001f &&
            fabsf(k.a - c.a) < 0.001f)
            return g->brushes[i].brush;
    }
    if (g->nbrushes >= GFX_MAX_BRUSHES) gfx_clear_brush_cache(g);
    ID2D1SolidColorBrush *b = NULL;
    HRESULT hr = g->rt->lpVtbl->CreateSolidColorBrush(g->rt, &c, NULL, &b);
    if (FAILED(hr) || !b) return NULL;
    g->brushes[g->nbrushes].color = c;
    g->brushes[g->nbrushes].brush = b;
    g->nbrushes++;
    return b;
}

void gfx_fill_vgradient(Gfx *g, RectF r, Color top, Color bottom) {
    if (!g || !g->rt || r.w <= 0 || r.h <= 0) return;
    D2D1_GRADIENT_STOP stops[2];
    stops[0].position = 0.0f; stops[0].color = top;
    stops[1].position = 1.0f; stops[1].color = bottom;
    ID2D1GradientStopCollection *gc = NULL;
    if (FAILED(g->rt->lpVtbl->CreateGradientStopCollection(g->rt, stops, 2, D2D1_GAMMA_2_2,
                                                           D2D1_EXTEND_MODE_CLAMP, &gc)) || !gc)
        return;
    D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES lp;
    lp.startPoint.x = r.x; lp.startPoint.y = r.y;
    lp.endPoint.x = r.x; lp.endPoint.y = r.y + r.h;
    ID2D1LinearGradientBrush *br = NULL;
    if (SUCCEEDED(g->rt->lpVtbl->CreateLinearGradientBrush(g->rt, &lp, NULL, gc, &br)) && br) {
        D2D1_RECT_F d = to_d2d_rect(r);
        g->rt->lpVtbl->FillRectangle(g->rt, &d, (ID2D1Brush *)br);
        com_release(br);
    }
    com_release(gc);
}

void gfx_set_transform(Gfx *g, float scale, float dx, float dy, float cx, float cy) {
    if (!g || !g->rt) return;
    D2D1_MATRIX_3X2_F m;
    m._11 = scale; m._12 = 0;
    m._21 = 0; m._22 = scale;
    m._31 = cx * (1.0f - scale) + dx;
    m._32 = cy * (1.0f - scale) + dy;
    g->rt->lpVtbl->SetTransform(g->rt, &m);
}

void gfx_reset_transform(Gfx *g) {
    if (!g || !g->rt) return;
    rt_set_transform_identity(g->rt);
}

void gfx_fill_rect(Gfx *g, RectF r, Color c) {
    ID2D1SolidColorBrush *b = gfx_brush(g, c);
    if (!b) return;
    D2D1_RECT_F d = to_d2d_rect(r);
    g->rt->lpVtbl->FillRectangle(g->rt, &d, (ID2D1Brush *)b);
}

void gfx_fill_rrect(Gfx *g, RectF r, float radius, Color c) {
    if (r.w <= 0 || r.h <= 0) return;
    ID2D1SolidColorBrush *b = gfx_brush(g, c);
    if (!b) return;
    float rad = radius > r.w * 0.5f ? r.w * 0.5f : radius;
    if (rad > r.h * 0.5f) rad = r.h * 0.5f;
    D2D1_ROUNDED_RECT rr = {to_d2d_rect(r), rad, rad};
    g->rt->lpVtbl->FillRoundedRectangle(g->rt, &rr, (ID2D1Brush *)b);
}

void gfx_stroke_rrect(Gfx *g, RectF r, float radius, Color c, float width) {
    if (r.w <= 0 || r.h <= 0) return;
    ID2D1SolidColorBrush *b = gfx_brush(g, c);
    if (!b) return;
    float rad = radius > r.w * 0.5f ? r.w * 0.5f : radius;
    if (rad > r.h * 0.5f) rad = r.h * 0.5f;
    float hw = width * 0.5f;
    RectF ri = {r.x + hw, r.y + hw, r.w - width, r.h - width};
    D2D1_ROUNDED_RECT rr = {to_d2d_rect(ri), rad > hw ? rad - hw : 0, rad > hw ? rad - hw : 0};
    g->rt->lpVtbl->DrawRoundedRectangle(g->rt, &rr, (ID2D1Brush *)b, width, NULL);
}

void gfx_stroke_rect(Gfx *g, RectF r, Color c, float width) {
    ID2D1SolidColorBrush *b = gfx_brush(g, c);
    if (!b) return;
    float hw = width * 0.5f;
    D2D1_RECT_F d = {r.x + hw, r.y + hw, r.x + r.w - hw, r.y + r.h - hw};
    g->rt->lpVtbl->DrawRectangle(g->rt, &d, (ID2D1Brush *)b, width, NULL);
}

void gfx_line(Gfx *g, float x1, float y1, float x2, float y2, Color c, float width) {
    ID2D1SolidColorBrush *b = gfx_brush(g, c);
    if (!b) return;
    D2D1_POINT_2F p1 = {x1, y1}, p2 = {x2, y2};
    g->rt->lpVtbl->DrawLine(g->rt, p1, p2, (ID2D1Brush *)b, width, g->round_stroke);
}

void gfx_fill_circle(Gfx *g, float cx, float cy, float radius, Color c) {
    gfx_fill_ellipse(g, cx, cy, radius, radius, c);
}
void gfx_fill_ellipse(Gfx *g, float cx, float cy, float rx, float ry, Color c) {
    ID2D1SolidColorBrush *b = gfx_brush(g, c);
    if (!b) return;
    D2D1_ELLIPSE e = {{cx, cy}, rx, ry};
    g->rt->lpVtbl->FillEllipse(g->rt, &e, (ID2D1Brush *)b);
}
void gfx_stroke_circle(Gfx *g, float cx, float cy, float radius, Color c, float width) {
    gfx_stroke_ellipse(g, cx, cy, radius, radius, c, width);
}
void gfx_stroke_ellipse(Gfx *g, float cx, float cy, float rx, float ry, Color c, float width) {
    ID2D1SolidColorBrush *b = gfx_brush(g, c);
    if (!b) return;
    D2D1_ELLIPSE e = {{cx, cy}, rx, ry};
    g->rt->lpVtbl->DrawEllipse(g->rt, &e, (ID2D1Brush *)b, width, NULL);
}

void gfx_fill_rrect_gradient(Gfx *g, RectF r, float radius, Color top, Color bottom, bool vertical) {
    D2D1_GRADIENT_STOP stops[2];
    stops[0].position = 0.0f;
    stops[0].color = top;
    stops[1].position = 1.0f;
    stops[1].color = bottom;
    ID2D1GradientStopCollection *col = NULL;
    if (FAILED(g->rt->lpVtbl->CreateGradientStopCollection(g->rt, stops, 2, D2D1_GAMMA_2_2,
                                                           D2D1_EXTEND_MODE_CLAMP, &col)))
        return;
    D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES gp;
    if (vertical) {
        gp.startPoint.x = r.x; gp.startPoint.y = r.y;
        gp.endPoint.x = r.x; gp.endPoint.y = r.y + r.h;
    } else {
        gp.startPoint.x = r.x; gp.startPoint.y = r.y;
        gp.endPoint.x = r.x + r.w; gp.endPoint.y = r.y + r.h;
    }
    ID2D1LinearGradientBrush *brush = NULL;
    if (SUCCEEDED(g->rt->lpVtbl->CreateLinearGradientBrush(g->rt, &gp, NULL, col, &brush)) && brush) {
        float rad = radius > r.w * 0.5f ? r.w * 0.5f : radius;
        if (rad > r.h * 0.5f) rad = r.h * 0.5f;
        D2D1_ROUNDED_RECT rr = {to_d2d_rect(r), rad, rad};
        g->rt->lpVtbl->FillRoundedRectangle(g->rt, &rr, (ID2D1Brush *)brush);
        com_release(brush);
    }
    com_release(col);
}

void gfx_push_clip(Gfx *g, RectF r) {
    D2D1_RECT_F d = to_d2d_rect(r);
    g->rt->lpVtbl->PushAxisAlignedClip(g->rt, &d, D2D1_ANTIALIAS_MODE_ALIASED);
}
void gfx_pop_clip(Gfx *g) { g->rt->lpVtbl->PopAxisAlignedClip(g->rt); }

void gfx_push_round_clip(Gfx *g, RectF r, float radius) {
    if (g->nlayers >= ARRAY_LEN(g->layers)) {
        gfx_push_clip(g, r);
        g->layers[g->nlayers].layer = NULL;
        g->layers[g->nlayers].geom = NULL;
        g->nlayers++;
        return;
    }
    D2D1_ROUNDED_RECT rr = {to_d2d_rect(r), radius, radius};
    ID2D1RoundedRectangleGeometry *geom = NULL;
    ID2D1Layer *layer = NULL;
    g->d2d->lpVtbl->CreateRoundedRectangleGeometry(g->d2d, &rr, &geom);
    g->rt->lpVtbl->CreateLayer(g->rt, NULL, &layer);
    if (!geom || !layer) {
        if (geom) com_release(geom);
        if (layer) com_release(layer);
        gfx_push_clip(g, r);
        g->layers[g->nlayers].layer = NULL;
        g->layers[g->nlayers].geom = NULL;
        g->nlayers++;
        return;
    }
    D2D1_LAYER_PARAMETERS lp;
    memset(&lp, 0, sizeof(lp));
    lp.contentBounds = to_d2d_rect(r);
    lp.geometricMask = (ID2D1Geometry *)geom;
    lp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
    lp.maskTransform.m11 = 1; lp.maskTransform.m22 = 1;
    lp.opacity = 1.0f;
    lp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
    g->rt->lpVtbl->PushLayer(g->rt, &lp, layer);
    g->layers[g->nlayers].layer = layer;
    g->layers[g->nlayers].geom = geom;
    g->nlayers++;
}
void gfx_pop_round_clip(Gfx *g) {
    if (g->nlayers <= 0) return;
    g->nlayers--;
    if (g->layers[g->nlayers].layer) {
        g->rt->lpVtbl->PopLayer(g->rt);
        com_release(g->layers[g->nlayers].layer);
        com_release(g->layers[g->nlayers].geom);
    } else {
        gfx_pop_clip(g);
    }
}

/* ================= paths ================= */
PathB *pb_begin(Gfx *g) {
    PathB *p = xcalloc(1, sizeof(PathB));
    if (FAILED(g->d2d->lpVtbl->CreatePathGeometry(g->d2d, &p->geom))) {
        free(p);
        return NULL;
    }
    if (FAILED(p->geom->lpVtbl->Open(p->geom, &p->sink))) {
        com_release(p->geom);
        free(p);
        return NULL;
    }
    return p;
}
void pb_move(PathB *p, float x, float y) {
    if (!p || !p->sink) return;
    if (p->open) {
        ID2D1GeometrySink_EndFigure(p->sink, D2D1_FIGURE_END_OPEN);
        p->open = false;
    }
    D2D1_POINT_2F pt = {x, y};
    ID2D1GeometrySink_BeginFigure(p->sink, pt, D2D1_FIGURE_BEGIN_FILLED);
    p->open = true;
}
void pb_line(PathB *p, float x, float y) {
    if (!p || !p->sink || !p->open) return;
    D2D1_POINT_2F pt = {x, y};
    ID2D1GeometrySink_AddLine(p->sink, pt);
}
void pb_curve(PathB *p, float c1x, float c1y, float c2x, float c2y, float x, float y) {
    if (!p || !p->sink || !p->open) return;
    D2D1_BEZIER_SEGMENT b = {{c1x, c1y}, {c2x, c2y}, {x, y}};
    ID2D1GeometrySink_AddBezier(p->sink, &b);
}
void pb_close(PathB *p) {
    if (!p || !p->sink || !p->open) return;
    ID2D1GeometrySink_EndFigure(p->sink, D2D1_FIGURE_END_CLOSED);
    p->open = false;
}
ID2D1PathGeometry *pb_finish(PathB *p) {
    if (!p) return NULL;
    ID2D1PathGeometry *geom = p->geom;
    if (p->sink) {
        if (p->open) ID2D1GeometrySink_EndFigure(p->sink, D2D1_FIGURE_END_OPEN);
        ID2D1GeometrySink_Close(p->sink);
        ID2D1GeometrySink_Release(p->sink);
    }
    free(p);
    return geom;
}
void gfx_fill_geom(Gfx *g, ID2D1PathGeometry *geom, Color c) {
    if (!geom) return;
    ID2D1SolidColorBrush *b = gfx_brush(g, c);
    if (b) g->rt->lpVtbl->FillGeometry(g->rt, (ID2D1Geometry *)geom, (ID2D1Brush *)b, NULL);
}
void gfx_stroke_geom(Gfx *g, ID2D1PathGeometry *geom, Color c, float width, bool round) {
    if (!geom) return;
    ID2D1SolidColorBrush *b = gfx_brush(g, c);
    if (b) g->rt->lpVtbl->DrawGeometry(g->rt, (ID2D1Geometry *)geom, (ID2D1Brush *)b, width,
                                       round ? g->round_stroke : NULL);
}

/* ================= text ================= */
static int map_align(int a) {
    switch (a) {
        case GFX_ALIGN_CENTER: return DWRITE_TEXT_ALIGNMENT_CENTER;
        case GFX_ALIGN_RIGHT: return DWRITE_TEXT_ALIGNMENT_TRAILING;
        case GFX_ALIGN_JUSTIFIED: return DWRITE_TEXT_ALIGNMENT_JUSTIFIED;
        default: return DWRITE_TEXT_ALIGNMENT_LEADING;
    }
}
static int map_valign(int a) {
    switch (a) {
        case GFX_VALIGN_MIDDLE: return DWRITE_PARAGRAPH_ALIGNMENT_CENTER;
        case GFX_VALIGN_BOTTOM: return DWRITE_PARAGRAPH_ALIGNMENT_FAR;
        default: return DWRITE_PARAGRAPH_ALIGNMENT_NEAR;
    }
}

static bool font_line_metrics(Gfx *g, const wchar_t *family, int weight, int italic, float size,
                              float *out_ascent, float *out_height) {
    if (!g->fonts || !family || !family[0]) return false;
    UINT32 idx = 0;
    BOOL exists = FALSE;
    if (FAILED(g->fonts->lpVtbl->FindFamilyName(g->fonts, family, &idx, &exists)) || !exists) return false;
    IDWriteFontFamily *fam = NULL;
    if (FAILED(g->fonts->lpVtbl->GetFontFamily(g->fonts, idx, &fam)) || !fam) return false;
    IDWriteFont *font = NULL;
    HRESULT hr = fam->lpVtbl->GetFirstMatchingFont(fam, (DWRITE_FONT_WEIGHT)weight, DWRITE_FONT_STRETCH_NORMAL,
                                                   italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, &font);
    fam->lpVtbl->Release(fam);
    if (FAILED(hr) || !font) return false;
    DWRITE_FONT_METRICS fm;
    memset(&fm, 0, sizeof(fm));
    font->lpVtbl->GetMetrics(font, &fm);
    font->lpVtbl->Release(font);
    if (fm.designUnitsPerEm == 0) return false;
    float sc = size / (float)fm.designUnitsPerEm;
    float h = (fm.ascent + fm.descent + fm.lineGap) * sc;
    if (h < 1.0f) return false;
    *out_height = h;
    *out_ascent = fm.ascent * sc;
    return true;
}

IDWriteTextFormat *gfx_format(Gfx *g, const wchar_t *family, float size, float line_factor, int weight,
                              int italic, int align, int valign, int wrap, int trim) {
    if (!family || !family[0]) family = L"Segoe UI";
    if (size < 1.0f) size = 1.0f;
    if (line_factor <= 0.01f) line_factor = 1.0f;
    if (!wrap) wrap = 0;
    for (int i = 0; i < g->nformats; i++) {
        GfxFormatEntry *e = &g->formats[i];
        if (e->weight == weight && e->italic == !!italic && e->align == align && e->valign == valign &&
            e->wrap == wrap && e->trim == !!trim && fabsf(e->size - size) < 0.01f &&
            fabsf(e->line_factor - line_factor) < 0.005f && wcs_equal_ci(e->family, family))
            return e->fmt;
    }
    if (g->nformats >= GFX_MAX_FORMATS) gfx_clear_format_cache(g);
    IDWriteTextFormat *fmt = NULL;
    HRESULT hr = g->dwrite->lpVtbl->CreateTextFormat(
        g->dwrite, family, NULL, (DWRITE_FONT_WEIGHT)weight,
        italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        size, L"zh-CN", &fmt);
    if (FAILED(hr) || !fmt) {
        hr = g->dwrite->lpVtbl->CreateTextFormat(
            g->dwrite, L"Segoe UI", NULL, (DWRITE_FONT_WEIGHT)weight,
            italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            size, L"zh-CN", &fmt);
        if (FAILED(hr) || !fmt) return NULL;
    }
    fmt->lpVtbl->SetTextAlignment(fmt, (DWRITE_TEXT_ALIGNMENT)map_align(align));
    fmt->lpVtbl->SetParagraphAlignment(fmt, (DWRITE_PARAGRAPH_ALIGNMENT)map_valign(valign));
    fmt->lpVtbl->SetWordWrapping(fmt, wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    if (fabsf(line_factor - 1.0f) > 0.005f) {
        /* Explicit uniform spacing keeps line heights and rendered line positions consistent
           across DirectWrite implementations. */
        float asc = 0, base_h = 0;
        if (font_line_metrics(g, family, weight, italic, size, &asc, &base_h)) {
            float ls = base_h * line_factor;
            float extra = ls - base_h;
            fmt->lpVtbl->SetLineSpacing(fmt, DWRITE_LINE_SPACING_METHOD_UNIFORM, ls, asc + extra * 0.5f);
        } else {
            fmt->lpVtbl->SetLineSpacing(fmt, DWRITE_LINE_SPACING_METHOD_PROPORTIONAL, line_factor, 0.0f);
        }
    }
    GfxFormatEntry *e = &g->formats[g->nformats++];
    memset(e, 0, sizeof(*e));
    wide_copy(e->family, ARRAY_LEN(e->family), family);
    e->size = size;
    e->line_factor = line_factor;
    e->weight = weight;
    e->italic = !!italic;
    e->align = align;
    e->valign = valign;
    e->wrap = wrap;
    e->trim = !!trim;
    e->fmt = fmt;
    e->ellipsis = NULL;
    if (trim) {
        IDWriteInlineObject *sign = NULL;
        if (SUCCEEDED(g->dwrite->lpVtbl->CreateEllipsisTrimmingSign(g->dwrite, fmt, &sign)))
            e->ellipsis = sign;
    }
    return fmt;
}

IDWriteTextLayout *gfx_layout(Gfx *g, const wchar_t *text, int len, const wchar_t *family, float size,
                              float line_factor, int weight, int italic, int align, int valign,
                              float max_w, float max_h, int wrap, int trim) {
    if (!text) return NULL;
    if (len < 0) len = (int)wcslen(text);
    if (max_w <= 0) max_w = 1;
    if (max_h <= 0) max_h = 100000.0f;
    IDWriteTextFormat *fmt = gfx_format(g, family, size, line_factor, weight, italic, align, valign, wrap, trim);
    if (!fmt) return NULL;
    IDWriteTextLayout *layout = NULL;
    HRESULT hr = g->dwrite->lpVtbl->CreateTextLayout(g->dwrite, text, (UINT32)len, fmt, max_w, max_h, &layout);
    if (FAILED(hr) || !layout) return NULL;
    if (trim) {
        /* find cached ellipsis sign */
        for (int i = 0; i < g->nformats; i++) {
            if (g->formats[i].fmt == fmt && g->formats[i].ellipsis) {
                DWRITE_TRIMMING tr;
                tr.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
                tr.delimiter = 0;
                tr.delimiterCount = 0;
                layout->lpVtbl->SetTrimming(layout, &tr, g->formats[i].ellipsis);
                break;
            }
        }
    }
    return layout;
}

float gfx_draw_text(Gfx *g, const wchar_t *text, int len, RectF r, const wchar_t *family, float size,
                    int weight, int italic, Color col, int align, int valign, int wrap, int trim) {
    if (!text) return 0;
    if (len < 0) len = (int)wcslen(text);
    if (len == 0 || r.w <= 0) return 0;
    IDWriteTextLayout *layout = gfx_layout(g, text, len, family, size, 1.0f, weight, italic, align, valign,
                                           r.w, r.h, wrap, trim);
    if (!layout) return 0;
    ID2D1SolidColorBrush *b = gfx_brush(g, col);
    D2D1_POINT_2F origin = {r.x, r.y};
    if (b) g->rt->lpVtbl->DrawTextLayout(g->rt, origin, layout, (ID2D1Brush *)b, D2D1_DRAW_TEXT_OPTIONS_NONE);
    DWRITE_TEXT_METRICS tm;
    float h = 0;
    if (SUCCEEDED(layout->lpVtbl->GetMetrics(layout, &tm))) h = tm.height;
    layout->lpVtbl->Release(layout);
    return h;
}

void gfx_measure_text(Gfx *g, const wchar_t *text, int len, const wchar_t *family, float size,
                      int weight, int italic, int wrap, float max_w, float *out_w, float *out_h) {
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!text) return;
    if (len < 0) len = (int)wcslen(text);
    if (len == 0) return;
    float mw = wrap ? (max_w > 0 ? max_w : 100000.0f) : 100000.0f;
    IDWriteTextLayout *layout = gfx_layout(g, text, len, family, size, 1.0f, weight, italic, GFX_ALIGN_LEFT,
                                           GFX_VALIGN_TOP, mw, 100000.0f, wrap, 0);
    if (!layout) return;
    DWRITE_TEXT_METRICS tm;
    if (SUCCEEDED(layout->lpVtbl->GetMetrics(layout, &tm))) {
        if (out_w) *out_w = tm.widthIncludingTrailingWhitespace;
        if (out_h) *out_h = tm.height;
    }
    layout->lpVtbl->Release(layout);
}

void gfx_layout_range_rects(IDWriteTextLayout *layout, int start, int len, D2D1_RECT_F **out, int *count) {
    *out = NULL;
    *count = 0;
    if (!layout || len <= 0 || start < 0) return;
    UINT32 actual = 0;
    HRESULT hr = layout->lpVtbl->HitTestTextRange(layout, (UINT32)start, (UINT32)len, 0, 0, NULL, 0, &actual);
    if (actual == 0) return;
    if (actual > 4000) actual = 4000;
    DWRITE_HIT_TEST_METRICS *hm = xcalloc(actual, sizeof(DWRITE_HIT_TEST_METRICS));
    UINT32 got = 0;
    hr = layout->lpVtbl->HitTestTextRange(layout, (UINT32)start, (UINT32)len, 0, 0, hm, actual, &got);
    if (FAILED(hr) || got == 0) {
        free(hm);
        return;
    }
    D2D1_RECT_F *rects = xcalloc(got, sizeof(D2D1_RECT_F));
    for (UINT32 i = 0; i < got; i++) {
        rects[i].left = hm[i].left;
        rects[i].top = hm[i].top;
        rects[i].right = hm[i].left + hm[i].width;
        rects[i].bottom = hm[i].top + hm[i].height;
    }
    free(hm);
    *out = rects;
    *count = (int)got;
}

/* ================= fonts ================= */
bool gfx_font_exists(Gfx *g, const wchar_t *family) {
    if (!g->fonts || !family || !family[0]) return false;
    UINT32 idx = 0;
    BOOL exists = FALSE;
    if (FAILED(g->fonts->lpVtbl->FindFamilyName(g->fonts, family, &idx, &exists))) return false;
    return exists != FALSE;
}
bool gfx_font_has_cjk(Gfx *g, const wchar_t *family) {
    if (!g || !g->fonts || !family || !family[0]) return false;
    UINT32 idx = 0;
    BOOL exists = FALSE;
    if (FAILED(g->fonts->lpVtbl->FindFamilyName(g->fonts, family, &idx, &exists)) || !exists) return false;
    IDWriteFontFamily *fam = NULL;
    if (FAILED(g->fonts->lpVtbl->GetFontFamily(g->fonts, idx, &fam)) || !fam) return false;
    IDWriteFont *font = NULL;
    BOOL has = FALSE;
    HRESULT hr = fam->lpVtbl->GetFirstMatchingFont(fam, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                                   DWRITE_FONT_STYLE_NORMAL, &font);
    if (SUCCEEDED(hr) && font) {
        font->lpVtbl->HasCharacter(font, 0x4E2D, &has);
        if (has) font->lpVtbl->HasCharacter(font, 0x6587, &has);
        com_release(font);
    }
    com_release(fam);
    return has != FALSE;
}

typedef struct FontListEntry {
    wchar_t display[64];
    wchar_t family[64];
    bool cjk;
} FontListEntry;

static void layer_read_family_name(IDWriteFontFamily *fam, const wchar_t *locale, bool fallback_first,
                                   wchar_t *out, size_t cap) {
    out[0] = 0;
    IDWriteLocalizedStrings *names = NULL;
    if (FAILED(fam->lpVtbl->GetFamilyNames(fam, &names)) || !names) return;
    UINT32 idx = 0;
    BOOL exists = FALSE;
    HRESULT hr = names->lpVtbl->FindLocaleName(names, locale, &idx, &exists);
    bool ok = SUCCEEDED(hr) && exists;
    if (!ok && fallback_first) { idx = 0; ok = names->lpVtbl->GetCount(names) > 0; }
    if (ok) {
        ok = names->lpVtbl->GetString(names, idx, out, (UINT32)cap) == S_OK;
    }
    if (!ok) out[0] = 0;
    out[cap - 1] = 0;
    com_release(names);
}

static int flist_cmp(const void *pa, const void *pb) {
    const FontListEntry *a = (const FontListEntry *)pa;
    const FontListEntry *b = (const FontListEntry *)pb;
    if (a->cjk != b->cjk) return a->cjk ? -1 : 1;
    int c = _wcsicmp(a->display, b->display);
    if (c != 0) return c;
    return _wcsicmp(a->family, b->family);
}

int gfx_list_font_families(Gfx *g, wchar_t (*display)[64], wchar_t (*family)[64], int max_count) {
    if (!g || !g->fonts || !display || !family || max_count <= 0) return 0;
    UINT32 nf = g->fonts->lpVtbl->GetFontFamilyCount(g->fonts);
    if (nf > 4000) nf = 4000;
    FontListEntry *list = xcalloc(nf > 0 ? nf : 1, sizeof(FontListEntry));
    int n = 0;
    for (UINT32 i = 0; i < nf && n < 4000; i++) {
        IDWriteFontFamily *fam = NULL;
        if (FAILED(g->fonts->lpVtbl->GetFontFamily(g->fonts, i, &fam)) || !fam) continue;
        FontListEntry e;
        memset(&e, 0, sizeof(e));
        layer_read_family_name(fam, L"en-us", true, e.family, 64);
        if (!e.family[0]) { com_release(fam); continue; }
        layer_read_family_name(fam, L"zh-cn", false, e.display, 64);
        if (!e.display[0]) layer_read_family_name(fam, L"zh-hans", false, e.display, 64);
        /* e.display may have been overwritten with empty by a failed zh-hans lookup; fall back to canonical */
        if (!e.display[0]) wide_copy(e.display, 64, e.family);
        IDWriteFont *font = NULL;
        BOOL has = FALSE;
        HRESULT hr = fam->lpVtbl->GetFirstMatchingFont(fam, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                                       DWRITE_FONT_STYLE_NORMAL, &font);
        if (SUCCEEDED(hr) && font) {
            font->lpVtbl->HasCharacter(font, 0x4E2D, &has);
            if (has) font->lpVtbl->HasCharacter(font, 0x6587, &has);
            com_release(font);
        }
        e.cjk = has != FALSE;
        list[n++] = e;
        com_release(fam);
    }
    qsort(list, (size_t)n, sizeof(FontListEntry), flist_cmp);
    int outn = n < max_count ? n : max_count;
    for (int i = 0; i < outn; i++) {
        wide_copy(display[i], 64, list[i].display);
        wide_copy(family[i], 64, list[i].family);
    }
    free(list);
    return outn;
}

const wchar_t *gfx_pick_installed_font(Gfx *g, const wchar_t *const *candidates, int n,
                                       wchar_t *out_buf, size_t cap) {
    for (int i = 0; i < n; i++) {
        if (candidates[i] && gfx_font_exists(g, candidates[i])) {
            wide_copy(out_buf, cap, candidates[i]);
            return out_buf;
        }
    }
    wide_copy(out_buf, cap, candidates[0] ? candidates[0] : L"Segoe UI");
    return out_buf;
}

/* ================= images ================= */
bool gfx_image_header_size(Gfx *g, const uint8_t *data, size_t len, int *out_w, int *out_h) {
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!g || !g->wic || !data || len < 8 || len > 0x7FFFFFF0u) return false;
    IWICStream *stream = NULL;
    IWICBitmapDecoder *dec = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    bool ok = false;
    HRESULT hr = g->wic->lpVtbl->CreateStream(g->wic, &stream);
    if (FAILED(hr)) goto done;
    hr = stream->lpVtbl->InitializeFromMemory(stream, (BYTE *)data, (DWORD)len);
    if (FAILED(hr)) goto done;
    hr = g->wic->lpVtbl->CreateDecoderFromStream(g->wic, (IStream *)stream, NULL,
                                                 WICDecodeMetadataCacheOnDemand, &dec);
    if (FAILED(hr)) goto done;
    hr = dec->lpVtbl->GetFrame(dec, 0, &frame);
    if (FAILED(hr)) goto done;
    UINT w = 0, h = 0;
    hr = frame->lpVtbl->GetSize(frame, &w, &h);
    if (FAILED(hr) || w == 0 || h == 0 || w > 30000 || h > 30000) goto done;
    if (out_w) *out_w = (int)w;
    if (out_h) *out_h = (int)h;
    ok = true;
done:
    if (frame) com_release(frame);
    if (dec) com_release(dec);
    if (stream) com_release(stream);
    return ok;
}

bool gfx_load_image_mem(Gfx *g, const uint8_t *data, size_t len, int max_dim, ImageBitmap *out) {
    memset(out, 0, sizeof(*out));
    if (!data || len < 8 || len > 0x7FFFFFF0u) return false;
    IWICStream *stream = NULL;
    IWICBitmapDecoder *dec = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICBitmapScaler *scaler = NULL;
    IWICFormatConverter *conv = NULL;
    bool ok = false;
    HRESULT hr = g->wic->lpVtbl->CreateStream(g->wic, &stream);
    if (FAILED(hr)) goto done;
    hr = stream->lpVtbl->InitializeFromMemory(stream, (BYTE *)data, (DWORD)len);
    if (FAILED(hr)) goto done;
    hr = g->wic->lpVtbl->CreateDecoderFromStream(g->wic, (IStream *)stream, NULL,
                                                 WICDecodeMetadataCacheOnLoad, &dec);
    if (FAILED(hr)) goto done;
    hr = dec->lpVtbl->GetFrame(dec, 0, &frame);
    if (FAILED(hr)) goto done;
    IWICBitmapSource *src = (IWICBitmapSource *)frame;
    UINT w = 0, h = 0;
    hr = src->lpVtbl->GetSize(src, &w, &h);
    if (FAILED(hr) || w == 0 || h == 0 || w > 30000 || h > 30000) goto done;
    if (max_dim > 0 && ((int)w > max_dim || (int)h > max_dim)) {
        double s = (double)max_dim / (double)(w > h ? w : h);
        UINT nw = (UINT)(w * s + 0.5);
        UINT nh = (UINT)(h * s + 0.5);
        if (nw < 1) nw = 1;
        if (nh < 1) nh = 1;
        hr = g->wic->lpVtbl->CreateBitmapScaler(g->wic, &scaler);
        if (FAILED(hr)) goto done;
        hr = scaler->lpVtbl->Initialize(scaler, src, nw, nh, WICBitmapInterpolationModeCubic);
        if (FAILED(hr)) goto done;
        src = (IWICBitmapSource *)scaler;
    }
    hr = g->wic->lpVtbl->CreateFormatConverter(g->wic, &conv);
    if (FAILED(hr)) goto done;
    hr = conv->lpVtbl->Initialize(conv, src, &GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                  NULL, 0.0, WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) goto done;
    hr = ((IWICBitmapSource *)conv)->lpVtbl->GetSize((IWICBitmapSource *)conv, &w, &h);
    if (FAILED(hr) || w == 0 || h == 0 || (uint64_t)w * h > 40u * 1000u * 1000u) goto done;
    uint8_t *pixels = xmalloc((size_t)w * h * 4);
    hr = ((IWICBitmapSource *)conv)->lpVtbl->CopyPixels((IWICBitmapSource *)conv, NULL, w * 4, w * h * 4, pixels);
    if (FAILED(hr)) {
        free(pixels);
        goto done;
    }
    out->w = (int)w;
    out->h = (int)h;
    out->pixels = pixels;
    out->bitmap = NULL;
    ok = true;
done:
    if (conv) conv->lpVtbl->Release(conv);
    if (scaler) scaler->lpVtbl->Release(scaler);
    if (frame) frame->lpVtbl->Release(frame);
    if (dec) dec->lpVtbl->Release(dec);
    if (stream) stream->lpVtbl->Release(stream);
    return ok;
}

void gfx_image_free(ImageBitmap *img) {
    if (!img) return;
    if (img->bitmap) com_release(img->bitmap);
    free(img->pixels);
    memset(img, 0, sizeof(*img));
}

ID2D1Bitmap *gfx_bitmap_from_pixels(Gfx *g, int w, int h, const uint8_t *pixels) {
    if (!pixels || w <= 0 || h <= 0) return NULL;
    D2D1_BITMAP_PROPERTIES props;
    props.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    props.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
    props.dpiX = 96.0f;
    props.dpiY = 96.0f;
    D2D1_SIZE_U sz;
    sz.width = (UINT32)w;
    sz.height = (UINT32)h;
    ID2D1Bitmap *b = NULL;
    HRESULT hr = g->rt->lpVtbl->CreateBitmap(g->rt, sz, pixels, (UINT32)(w * 4), &props, &b);
    if (FAILED(hr)) return NULL;
    return b;
}

ID2D1Bitmap *gfx_image_d2d(Gfx *g, ImageBitmap *img) {
    if (!img || img->w <= 0 || img->h <= 0) return NULL;
    if (img->bitmap) return img->bitmap;
    if (!img->pixels) return NULL;
    img->bitmap = gfx_bitmap_from_pixels(g, img->w, img->h, img->pixels);
    return img->bitmap;
}

void gfx_release_d2d(void *ptr) { com_release(ptr); }

void gfx_draw_bitmap(Gfx *g, ID2D1Bitmap *bmp, RectF dest, const D2D1_RECT_F *src, float opacity) {
    if (!bmp) return;
    D2D1_RECT_F d = to_d2d_rect(dest);
    g->rt->lpVtbl->DrawBitmap(g->rt, bmp, &d, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, src);
}

typedef struct CoverHeader {
    char magic[4];
    uint32_t w, h;
} CoverHeader;

bool gfx_save_cover_raw(const wchar_t *path, const ImageBitmap *img) {
    if (!img || !img->pixels || img->w <= 0 || img->h <= 0) return false;
    size_t bytes = (size_t)img->w * img->h * 4;
    uint8_t *buf = xmalloc(sizeof(CoverHeader) + bytes);
    CoverHeader h;
    memcpy(h.magic, "LRCV", 4);
    h.w = (uint32_t)img->w;
    h.h = (uint32_t)img->h;
    memcpy(buf, &h, sizeof(h));
    memcpy(buf + sizeof(h), img->pixels, bytes);
    bool ok = write_file_w(path, buf, sizeof(h) + bytes);
    free(buf);
    return ok;
}
bool gfx_load_cover_raw(const wchar_t *path, ImageBitmap *out) {
    memset(out, 0, sizeof(*out));
    size_t len = 0;
    uint8_t *buf = read_file_w(path, &len);
    if (!buf) return false;
    if (len < sizeof(CoverHeader)) { free(buf); return false; }
    CoverHeader h;
    memcpy(&h, buf, sizeof(h));
    if (memcmp(h.magic, "LRCV", 4) != 0 || h.w == 0 || h.h == 0 || h.w > 4000 || h.h > 4000) {
        free(buf);
        return false;
    }
    size_t bytes = (size_t)h.w * h.h * 4;
    if (len < sizeof(h) + bytes) { free(buf); return false; }
    out->w = (int)h.w;
    out->h = (int)h.h;
    out->pixels = xmalloc(bytes);
    memcpy(out->pixels, buf + sizeof(h), bytes);
    free(buf);
    return true;
}