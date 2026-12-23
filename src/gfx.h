#ifndef LEAFREAD_GFX_H
#define LEAFREAD_GFX_H

#include "util.h"
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>

typedef D2D1_COLOR_F Color;

static inline Color color_hex(uint32_t rgb, float a) {
    Color c;
    c.r = ((rgb >> 16) & 0xFF) / 255.0f;
    c.g = ((rgb >> 8) & 0xFF) / 255.0f;
    c.b = (rgb & 0xFF) / 255.0f;
    c.a = a;
    return c;
}
static inline Color color_rgba(int r, int g, int b, float a) {
    Color c = {r / 255.0f, g / 255.0f, b / 255.0f, a};
    return c;
}
static inline Color color_alpha(Color c, float a) { c.a = a; return c; }
static inline Color color_mix(Color a, Color b, float t) {
    Color c = {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
    return c;
}
static inline Color color_opaque(Color c) { c.a = 1.0f; return c; }
static inline COLORREF color_ref(Color c) {
    return RGB((int)(c.r * 255.0f + 0.5f), (int)(c.g * 255.0f + 0.5f), (int)(c.b * 255.0f + 0.5f));
}
static inline uint32_t color_to_rgb(Color c) {
    return ((uint32_t)(c.r * 255.0f + 0.5f) << 16) | ((uint32_t)(c.g * 255.0f + 0.5f) << 8) | (uint32_t)(c.b * 255.0f + 0.5f);
}

/* alignment constants */
enum { GFX_ALIGN_LEFT = 0, GFX_ALIGN_CENTER = 1, GFX_ALIGN_RIGHT = 2, GFX_ALIGN_JUSTIFIED = 3 };
enum { GFX_VALIGN_TOP = 0, GFX_VALIGN_MIDDLE = 1, GFX_VALIGN_BOTTOM = 2 };
enum { GFX_WEIGHT_NORMAL = 400, GFX_WEIGHT_MEDIUM = 500, GFX_WEIGHT_SEMIBOLD = 600, GFX_WEIGHT_BOLD = 700 };

typedef struct ImageBitmap {
    int w, h;
    uint8_t *pixels;            /* premultiplied BGRA, w*h*4 */
    ID2D1Bitmap *bitmap;        /* lazily created, owned by Gfx render target */
} ImageBitmap;

typedef struct GfxFormatEntry {
    wchar_t family[64];
    float size;
    float line_factor;
    int weight, italic, align, valign, wrap, trim;
    IDWriteTextFormat *fmt;
    IDWriteInlineObject *ellipsis;
} GfxFormatEntry;

#define GFX_MAX_BRUSHES 160
#define GFX_MAX_FORMATS 192

typedef struct GfxBrushEntry {
    Color color;
    ID2D1SolidColorBrush *brush;
} GfxBrushEntry;

typedef struct GfxLayer {
    ID2D1Layer *layer;
    ID2D1RoundedRectangleGeometry *geom;
} GfxLayer;

typedef struct Gfx {
    HWND hwnd;
    ID2D1Factory *d2d;
    IDWriteFactory *dwrite;
    IWICImagingFactory *wic;
    ID2D1DCRenderTarget *dcrt;
    ID2D1RenderTarget *rt;
    ID2D1StrokeStyle *round_stroke;
    ID2D1StrokeStyle *dash_stroke;
    HDC memdc;
    HBITMAP dib;
    void *bits;
    int px_w, px_h;
    float dpi;
    float scale;
    GfxBrushEntry brushes[GFX_MAX_BRUSHES];
    int nbrushes;
    GfxFormatEntry formats[GFX_MAX_FORMATS];
    int nformats;
    IDWriteFontCollection *fonts;
    GfxLayer layers[8];
    int nlayers;
} Gfx;

typedef struct PathB {
    ID2D1PathGeometry *geom;
    ID2D1GeometrySink *sink;
    bool open;
} PathB;

bool gfx_init(Gfx *g, HWND hwnd);
void gfx_shutdown(Gfx *g);
bool gfx_resize(Gfx *g, int px_w, int px_h, UINT dpi);
void gfx_begin(Gfx *g, Color clear);
void gfx_end(Gfx *g, HDC target_dc, int x, int y, int w, int h);
void gfx_clear_brush_cache(Gfx *g);

ID2D1SolidColorBrush *gfx_brush(Gfx *g, Color c);

/* primitives */
void gfx_fill_rect(Gfx *g, RectF r, Color c);
void gfx_fill_vgradient(Gfx *g, RectF r, Color top, Color bottom);
void gfx_fill_rrect(Gfx *g, RectF r, float radius, Color c);
void gfx_set_transform(Gfx *g, float scale, float dx, float dy, float cx, float cy);
void gfx_reset_transform(Gfx *g);
void gfx_stroke_rrect(Gfx *g, RectF r, float radius, Color c, float width);
void gfx_stroke_rect(Gfx *g, RectF r, Color c, float width);
void gfx_line(Gfx *g, float x1, float y1, float x2, float y2, Color c, float width);
void gfx_fill_circle(Gfx *g, float cx, float cy, float radius, Color c);
void gfx_stroke_circle(Gfx *g, float cx, float cy, float radius, Color c, float width);
void gfx_fill_ellipse(Gfx *g, float cx, float cy, float rx, float ry, Color c);
void gfx_stroke_ellipse(Gfx *g, float cx, float cy, float rx, float ry, Color c, float width);
void gfx_fill_rrect_gradient(Gfx *g, RectF r, float radius, Color top, Color bottom, bool vertical);
void gfx_push_clip(Gfx *g, RectF r);
void gfx_pop_clip(Gfx *g);
void gfx_push_round_clip(Gfx *g, RectF r, float radius);
void gfx_pop_round_clip(Gfx *g);

/* paths */
PathB *pb_begin(Gfx *g);
void pb_move(PathB *p, float x, float y);
void pb_line(PathB *p, float x, float y);
void pb_curve(PathB *p, float c1x, float c1y, float c2x, float c2y, float x, float y);
void pb_close(PathB *p);
ID2D1PathGeometry *pb_finish(PathB *p);
void gfx_fill_geom(Gfx *g, ID2D1PathGeometry *geom, Color c);
void gfx_stroke_geom(Gfx *g, ID2D1PathGeometry *geom, Color c, float width, bool round);

/* text */
IDWriteTextFormat *gfx_format(Gfx *g, const wchar_t *family, float size, float line_factor, int weight,
                              int italic, int align, int valign, int wrap, int trim);
IDWriteTextLayout *gfx_layout(Gfx *g, const wchar_t *text, int len, const wchar_t *family, float size,
                              float line_factor, int weight, int italic, int align, int valign,
                              float max_w, float max_h, int wrap, int trim);
float gfx_draw_text(Gfx *g, const wchar_t *text, int len, RectF r, const wchar_t *family, float size,
                    int weight, int italic, Color col, int align, int valign, int wrap, int trim);
void gfx_measure_text(Gfx *g, const wchar_t *text, int len, const wchar_t *family, float size,
                      int weight, int italic, int wrap, float max_w, float *out_w, float *out_h);
void gfx_layout_range_rects(IDWriteTextLayout *layout, int start, int len, D2D1_RECT_F **out, int *count);

/* fonts */
bool gfx_font_exists(Gfx *g, const wchar_t *family);
bool gfx_font_has_cjk(Gfx *g, const wchar_t *family);
/* Enumerate every installed system font family. Returns the number written (sorted, CJK first).
   display[] receives a localized (zh-CN when available) label, family[] the canonical en-US name. */
int gfx_list_font_families(Gfx *g, wchar_t (*display)[64], wchar_t (*family)[64], int max_count);
const wchar_t *gfx_pick_installed_font(Gfx *g, const wchar_t *const *candidates, int n,
                                       wchar_t *out_buf, size_t cap);

/* images */
bool gfx_load_image_mem(Gfx *g, const uint8_t *data, size_t len, int max_dim, ImageBitmap *out);
/* Read only the image header dimensions through WIC (no pixel decode, no allocation of bitmaps). */
bool gfx_image_header_size(Gfx *g, const uint8_t *data, size_t len, int *out_w, int *out_h);
void gfx_image_free(ImageBitmap *img);
ID2D1Bitmap *gfx_bitmap_from_pixels(Gfx *g, int w, int h, const uint8_t *pixels);
ID2D1Bitmap *gfx_image_d2d(Gfx *g, ImageBitmap *img);
void gfx_release_d2d(void *ptr);
void gfx_draw_bitmap(Gfx *g, ID2D1Bitmap *bmp, RectF dest, const D2D1_RECT_F *src, float opacity);
bool gfx_save_cover_raw(const wchar_t *path, const ImageBitmap *img);
bool gfx_load_cover_raw(const wchar_t *path, ImageBitmap *out);

#endif