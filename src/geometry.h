/* Window / canvas geometry. Pure functions: no SDL, so they can be tested.
 *
 * The canvas is window / zoom (whole numbers only), anchored top-left, so every
 * logical pixel is exactly zoom x zoom screen pixels. The window's minimum size
 * is MIN_CANVAS * zoom, so the canvas can never drop below the minimum and zoom
 * never has to be quietly lowered. */
#ifndef GEOMETRY_H
#define GEOMETRY_H

#define MIN_CANVAS_W 640
#define MIN_CANVAS_H 400
#define MAX_ZOOM 4

int  geo_clamp_zoom(int zoom);
/* Largest zoom whose minimum window still fits the desktop (at least 1). */
int  geo_max_zoom(int desk_w, int desk_h);
void geo_canvas(int win_w, int win_h, int zoom, int *cw, int *ch);
/* Window size that shows a cw x ch canvas at `zoom`, clamped to the desktop
 * (desk_* <= 0 means no clamp) and never below the minimum for that zoom. */
void geo_window_for(int cw, int ch, int zoom, int desk_w, int desk_h, int *w, int *h);

#endif
