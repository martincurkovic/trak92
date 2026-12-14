#include "geometry.h"

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

int geo_clamp_zoom(int zoom) { return imax(1, imin(MAX_ZOOM, zoom)); }

int geo_max_zoom(int desk_w, int desk_h) {
    int z = MAX_ZOOM;
    while (z > 1 && (MIN_CANVAS_W * z > desk_w || MIN_CANVAS_H * z > desk_h)) z--;
    return z;
}

void geo_canvas(int win_w, int win_h, int zoom, int *cw, int *ch) {
    zoom = geo_clamp_zoom(zoom);
    *cw = imax(MIN_CANVAS_W, win_w / zoom);
    *ch = imax(MIN_CANVAS_H, win_h / zoom);
}

void geo_window_for(int cw, int ch, int zoom, int desk_w, int desk_h, int *w, int *h) {
    zoom = geo_clamp_zoom(zoom);
    int ww = cw * zoom, hh = ch * zoom;
    if (desk_w > 0) ww = imin(ww, desk_w);
    if (desk_h > 0) hh = imin(hh, desk_h);
    *w = imax(ww, MIN_CANVAS_W * zoom);
    *h = imax(hh, MIN_CANVAS_H * zoom);
}
