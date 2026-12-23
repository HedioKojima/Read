#include "icons.h"
#include <math.h>

static void il(Gfx *g, float ox, float oy, float s, float x1, float y1, float x2, float y2, Color c, float w) {
    gfx_line(g, ox + x1 * s, oy + y1 * s, ox + x2 * s, oy + y2 * s, c, w);
}
static void ic(Gfx *g, float ox, float oy, float s, float cx, float cy, float r, Color c, float w, bool fill) {
    if (fill) gfx_fill_circle(g, ox + cx * s, oy + cy * s, r * s, c);
    else gfx_stroke_circle(g, ox + cx * s, oy + cy * s, r * s, c, w);
}
static void iround(Gfx *g, float ox, float oy, float s, float x, float y, float w, float h, float rad, Color c, float sw, bool fill) {
    RectF r = rect_make(ox + x * s, oy + y * s, w * s, h * s);
    if (fill) gfx_fill_rrect(g, r, rad * s, c);
    else gfx_stroke_rrect(g, r, rad * s, c, sw);
}

static PathB *pb_start(Gfx *g, float ox, float oy, float s, float x, float y, Color c) {
    PathB *p = pb_begin(g);
    if (!p) return NULL;
    pb_move(p, ox + x * s, oy + y * s);
    return p;
}

void icon_draw(Gfx *g, int icon, RectF r, Color col, float stroke) {
    float side = r.w < r.h ? r.w : r.h;
    float s = side / 24.0f;
    float ox = r.x + (r.w - side) * 0.5f;
    float oy = r.y + (r.h - side) * 0.5f;
    float w = stroke > 0 ? stroke : 1.75f * (side / 20.0f);
    if (w < 1.1f) w = 1.1f;
    switch (icon) {
        case ICON_LEAF: {
            PathB *p = pb_start(g, ox, oy, s, 4.0f, 20.0f, col);
            if (p) {
                pb_curve(p, ox + 4.0f * s, oy + 9.0f * s, ox + 10.5f * s, oy + 4.0f * s, ox + 21.0f * s, oy + 4.0f * s);
                pb_curve(p, ox + 21.0f * s, oy + 15.0f * s, ox + 15.0f * s, oy + 21.0f * s, ox + 4.0f * s, oy + 20.0f * s);
                pb_close(p);
                ID2D1PathGeometry *geom = pb_finish(p);
                if (geom) {
                    gfx_fill_geom(g, geom, color_alpha(col, col.a * 0.16f));
                    gfx_stroke_geom(g, geom, col, w, true);
                    gfx_release_d2d(geom);
                }
            }
            il(g, ox, oy, s, 4.0f, 20.0f, 15.5f, 9.0f, col, w * 0.85f);
            il(g, ox, oy, s, 10.5f, 13.5f, 10.5f, 9.5f, col, w * 0.75f);
            il(g, ox, oy, s, 13.0f, 11.0f, 16.5f, 11.0f, col, w * 0.75f);
            break;
        }
        case ICON_SEARCH:
            ic(g, ox, oy, s, 10.5f, 10.5f, 6.4f, col, w, false);
            il(g, ox, oy, s, 15.4f, 15.4f, 20.5f, 20.5f, col, w * 1.05f);
            break;
        case ICON_SIDEBAR:
            iround(g, ox, oy, s, 3.2f, 4.2f, 17.6f, 15.6f, 2.6f, col, w, false);
            il(g, ox, oy, s, 9.2f, 4.4f, 9.2f, 19.6f, col, w);
            break;
        case ICON_BACK:
            il(g, ox, oy, s, 19.5f, 12.0f, 5.0f, 12.0f, col, w);
            il(g, ox, oy, s, 11.2f, 5.8f, 5.0f, 12.0f, col, w);
            il(g, ox, oy, s, 11.2f, 18.2f, 5.0f, 12.0f, col, w);
            break;
        case ICON_HISTORY: {
            PathB *p = pb_start(g, ox, oy, s, 12.0f, 4.0f, col);
            if (p) {
                pb_curve(p, ox + 16.42f * s, oy + 4.0f * s, ox + 20.0f * s, oy + 7.58f * s, ox + 20.0f * s, oy + 12.0f * s);
                pb_curve(p, ox + 20.0f * s, oy + 16.42f * s, ox + 16.42f * s, oy + 20.0f * s, ox + 12.0f * s, oy + 20.0f * s);
                pb_curve(p, ox + 7.58f * s, oy + 20.0f * s, ox + 4.0f * s, oy + 16.42f * s, ox + 4.0f * s, oy + 12.0f * s);
                pb_curve(p, ox + 4.0f * s, oy + 9.9f * s, ox + 5.0f * s, oy + 8.0f * s, ox + 6.7f * s, oy + 6.6f * s);
                ID2D1PathGeometry *geom = pb_finish(p);
                if (geom) { gfx_stroke_geom(g, geom, col, w, true); gfx_release_d2d(geom); }
            }
            il(g, ox, oy, s, 12.0f, 4.4f, 7.3f, 6.6f, col, w);
            il(g, ox, oy, s, 7.3f, 6.6f, 7.4f, 3.2f, col, w);
            il(g, ox, oy, s, 7.3f, 6.6f, 10.7f, 6.2f, col, w);
            il(g, ox, oy, s, 12.0f, 8.2f, 12.0f, 12.4f, col, w);
            il(g, ox, oy, s, 12.0f, 12.4f, 15.2f, 14.2f, col, w);
            break;
        }
        case ICON_BOOKMARK:
        case ICON_BOOKMARK_FILL: {
            PathB *p = pb_start(g, ox, oy, s, 6.8f, 4.2f, col);
            if (p) {
                pb_line(p, ox + 17.2f * s, oy + 4.2f * s);
                pb_line(p, ox + 17.2f * s, oy + 20.0f * s);
                pb_line(p, ox + 12.0f * s, oy + 16.2f * s);
                pb_line(p, ox + 6.8f * s, oy + 20.0f * s);
                pb_close(p);
                ID2D1PathGeometry *geom = pb_finish(p);
                if (geom) {
                    if (icon == ICON_BOOKMARK_FILL) gfx_fill_geom(g, geom, col);
                    else gfx_stroke_geom(g, geom, col, w, true);
                    gfx_release_d2d(geom);
                }
            }
            break;
        }
        case ICON_HELP:
            ic(g, ox, oy, s, 12.0f, 12.0f, 8.6f, col, w, false);
            {
                PathB *p = pb_start(g, ox, oy, s, 9.1f, 9.4f, col);
                if (p) {
                    pb_curve(p, ox + 9.2f * s, oy + 5.8f * s, ox + 15.2f * s, oy + 5.8f * s, ox + 15.1f * s, oy + 9.4f * s);
                    pb_curve(p, ox + 15.0f * s, oy + 12.0f * s, ox + 12.0f * s, oy + 11.8f * s, ox + 12.0f * s, oy + 14.4f * s);
                    ID2D1PathGeometry *geom = pb_finish(p);
                    if (geom) { gfx_stroke_geom(g, geom, col, w, true); gfx_release_d2d(geom); }
                }
            }
            ic(g, ox, oy, s, 12.0f, 17.4f, 1.15f, col, 0, true);
            break;
        case ICON_MIN:
            il(g, ox, oy, s, 5.0f, 12.0f, 19.0f, 12.0f, col, w);
            break;
        case ICON_MAX:
            iround(g, ox, oy, s, 5.2f, 5.2f, 13.6f, 13.6f, 1.6f, col, w, false);
            break;
        case ICON_RESTORE:
            iround(g, ox, oy, s, 5.0f, 8.2f, 10.8f, 10.8f, 1.4f, col, w * 0.9f, false);
            il(g, ox, oy, s, 8.4f, 5.2f, 17.5f, 5.2f, col, w * 0.9f);
            il(g, ox, oy, s, 18.8f, 5.2f, 18.8f, 15.2f, col, w * 0.9f);
            il(g, ox, oy, s, 16.0f, 8.2f, 16.0f, 8.2f, col, w);
            break;
        case ICON_CLOSE:
            il(g, ox, oy, s, 6.2f, 6.2f, 17.8f, 17.8f, col, w);
            il(g, ox, oy, s, 17.8f, 6.2f, 6.2f, 17.8f, col, w);
            break;
        case ICON_CHEV_LEFT:
            il(g, ox, oy, s, 14.6f, 5.4f, 8.0f, 12.0f, col, w);
            il(g, ox, oy, s, 8.0f, 12.0f, 14.6f, 18.6f, col, w);
            break;
        case ICON_CHEV_RIGHT:
            il(g, ox, oy, s, 9.4f, 5.4f, 16.0f, 12.0f, col, w);
            il(g, ox, oy, s, 16.0f, 12.0f, 9.4f, 18.6f, col, w);
            break;
        case ICON_CHEV_DOWN:
            il(g, ox, oy, s, 5.4f, 9.2f, 12.0f, 15.6f, col, w);
            il(g, ox, oy, s, 12.0f, 15.6f, 18.6f, 9.2f, col, w);
            break;
        case ICON_CHEV_UP:
            il(g, ox, oy, s, 5.4f, 14.8f, 12.0f, 8.4f, col, w);
            il(g, ox, oy, s, 12.0f, 8.4f, 18.6f, 14.8f, col, w);
            break;
        case ICON_GRID:
            iround(g, ox, oy, s, 4.0f, 4.0f, 6.8f, 6.8f, 1.6f, col, w, true);
            iround(g, ox, oy, s, 13.2f, 4.0f, 6.8f, 6.8f, 1.6f, col, w, true);
            iround(g, ox, oy, s, 4.0f, 13.2f, 6.8f, 6.8f, 1.6f, col, w, true);
            iround(g, ox, oy, s, 13.2f, 13.2f, 6.8f, 6.8f, 1.6f, col, w, true);
            break;
        case ICON_LIST:
            ic(g, ox, oy, s, 5.0f, 7.0f, 1.3f, col, 0, true);
            ic(g, ox, oy, s, 5.0f, 12.0f, 1.3f, col, 0, true);
            ic(g, ox, oy, s, 5.0f, 17.0f, 1.3f, col, 0, true);
            il(g, ox, oy, s, 9.5f, 7.0f, 20.0f, 7.0f, col, w);
            il(g, ox, oy, s, 9.5f, 12.0f, 20.0f, 12.0f, col, w);
            il(g, ox, oy, s, 9.5f, 17.0f, 20.0f, 17.0f, col, w);
            break;
        case ICON_PLUS:
            il(g, ox, oy, s, 12.0f, 5.0f, 12.0f, 19.0f, col, w);
            il(g, ox, oy, s, 5.0f, 12.0f, 19.0f, 12.0f, col, w);
            break;
        case ICON_MINUS:
            il(g, ox, oy, s, 5.0f, 12.0f, 19.0f, 12.0f, col, w);
            break;
        case ICON_SORT:
            il(g, ox, oy, s, 4.0f, 7.0f, 16.0f, 7.0f, col, w);
            il(g, ox, oy, s, 4.0f, 12.0f, 13.0f, 12.0f, col, w);
            il(g, ox, oy, s, 4.0f, 17.0f, 10.0f, 17.0f, col, w);
            il(g, ox, oy, s, 18.5f, 5.0f, 18.5f, 18.6f, col, w);
            il(g, ox, oy, s, 15.2f, 15.4f, 18.5f, 18.8f, col, w);
            il(g, ox, oy, s, 21.8f, 15.4f, 18.5f, 18.8f, col, w);
            break;
        case ICON_COPY:
            iround(g, ox, oy, s, 4.2f, 4.2f, 11.6f, 12.6f, 2.0f, col, w, false);
            iround(g, ox, oy, s, 8.2f, 8.2f, 11.6f, 12.6f, 2.0f, col, w, false);
            break;
        case ICON_NOTE:
            il(g, ox, oy, s, 5.0f, 19.0f, 6.2f, 14.2f, col, w);
            il(g, ox, oy, s, 6.2f, 14.2f, 16.2f, 4.2f, col, w);
            il(g, ox, oy, s, 16.2f, 4.2f, 19.8f, 7.8f, col, w);
            il(g, ox, oy, s, 19.8f, 7.8f, 9.8f, 17.8f, col, w);
            il(g, ox, oy, s, 9.8f, 17.8f, 5.0f, 19.0f, col, w);
            il(g, ox, oy, s, 14.2f, 6.2f, 17.8f, 9.8f, col, w * 0.8f);
            break;
        case ICON_TRASH:
            il(g, ox, oy, s, 4.6f, 7.0f, 19.4f, 7.0f, col, w);
            il(g, ox, oy, s, 9.0f, 7.0f, 9.0f, 4.4f, col, w);
            il(g, ox, oy, s, 9.0f, 4.4f, 15.0f, 4.4f, col, w);
            il(g, ox, oy, s, 15.0f, 4.4f, 15.0f, 7.0f, col, w);
            il(g, ox, oy, s, 6.6f, 7.2f, 7.5f, 19.6f, col, w);
            il(g, ox, oy, s, 7.5f, 19.6f, 16.5f, 19.6f, col, w);
            il(g, ox, oy, s, 16.5f, 19.6f, 17.4f, 7.2f, col, w);
            il(g, ox, oy, s, 10.2f, 10.8f, 10.4f, 16.2f, col, w * 0.85f);
            il(g, ox, oy, s, 13.8f, 10.8f, 13.6f, 16.2f, col, w * 0.85f);
            break;
        case ICON_CHECK:
            il(g, ox, oy, s, 4.8f, 12.4f, 9.8f, 17.2f, col, w * 1.1f);
            il(g, ox, oy, s, 9.8f, 17.2f, 19.2f, 6.8f, col, w * 1.1f);
            break;
        case ICON_MORE:
            ic(g, ox, oy, s, 6.0f, 12.0f, 1.5f, col, 0, true);
            ic(g, ox, oy, s, 12.0f, 12.0f, 1.5f, col, 0, true);
            ic(g, ox, oy, s, 18.0f, 12.0f, 1.5f, col, 0, true);
            break;
        case ICON_IMPORT:
            il(g, ox, oy, s, 12.0f, 4.0f, 12.0f, 15.0f, col, w);
            il(g, ox, oy, s, 7.4f, 10.6f, 12.0f, 15.0f, col, w);
            il(g, ox, oy, s, 16.6f, 10.6f, 12.0f, 15.0f, col, w);
            il(g, ox, oy, s, 4.4f, 15.8f, 4.4f, 20.0f, col, w);
            il(g, ox, oy, s, 4.4f, 20.0f, 19.6f, 20.0f, col, w);
            il(g, ox, oy, s, 19.6f, 20.0f, 19.6f, 15.8f, col, w);
            break;
        default: break;
    }
}