#include "check.h"
#include "geometry.h"

int main(void) {
    int cw, ch, w, h;

    /* canvas = window / zoom, rounded down */
    geo_canvas(1024, 768, 1, &cw, &ch);   CHECK(cw == 1024 && ch == 768);
    geo_canvas(1301, 801, 2, &cw, &ch);   CHECK(cw == 650 && ch == 400);
    geo_canvas(2001, 1301, 3, &cw, &ch);  CHECK(cw == 667 && ch == 433);
    geo_canvas(300, 200, 1, &cw, &ch);    CHECK(cw == MIN_CANVAS_W && ch == MIN_CANVAS_H);   /* never below the minimum */

    /* every logical pixel is a whole zoom square: the leftover is under one zoom step */
    for (int width = 1400; width < 1460; width++) {
        geo_canvas(width, 900, 2, &cw, &ch);
        CHECK(cw * 2 <= width && width - cw * 2 < 2);
    }

    /* zoom is clamped */
    CHECK(geo_clamp_zoom(0) == 1);
    CHECK(geo_clamp_zoom(9) == MAX_ZOOM);

    /* the biggest zoom whose minimum window fits the desktop */
    CHECK(geo_max_zoom(1440, 800) == 2);     /* 3x needs 1920x1200 */
    CHECK(geo_max_zoom(2560, 1440) == 3);    /* 4x needs 2560x1600 */
    CHECK(geo_max_zoom(2560, 1600) == 4);
    CHECK(geo_max_zoom(100, 100) == 1);

    /* window for a canvas: scaled, clamped to the desktop, never below the minimum */
    geo_window_for(800, 500, 2, 0, 0, &w, &h);          CHECK(w == 1600 && h == 1000);
    geo_window_for(400, 300, 2, 0, 0, &w, &h);          CHECK(w == 2 * MIN_CANVAS_W && h == 2 * MIN_CANVAS_H);
    geo_window_for(1024, 768, 2, 1440, 800, &w, &h);    CHECK(w == 1440 && h == 800);
    geo_window_for(1024, 768, 1, 100, 100, &w, &h);     CHECK(w == MIN_CANVAS_W && h == MIN_CANVAS_H);

    /* a clamped zoom can be undone: the canvas we remember is not the clamped one */
    geo_window_for(1024, 768, 3, 3000, 2000, &w, &h);   CHECK(w == 3000 && h == 2000);          /* clamped to the desktop */
    geo_window_for(1024, 768, 1, 1440, 800, &w, &h);    CHECK(w == 1024 && h == 768);

    return finish();
}
