#include "check.h"
#include "geometry.h"

int main(void) {
    int cw, ch, w, h;

    /* canvas = window / zoom, rounded down */
    geo_canvas(1024, 768, 1, &cw, &ch);   CHECK(cw == 1024 && ch == 768);
    geo_canvas(1025, 769, 2, &cw, &ch);   CHECK(cw == 512 && ch == 384);
    geo_canvas(1027, 771, 3, &cw, &ch);   CHECK(cw == 342 && ch == 257);

    /* every logical pixel is a whole zoom square: the leftover is under one zoom step */
    for (int width = 700; width < 760; width++) {
        geo_canvas(width, 600, 2, &cw, &ch);
        CHECK(cw * 2 <= width && width - cw * 2 < 2);
    }

    /* zoom is clamped */
    CHECK(geo_clamp_zoom(0) == 1);
    CHECK(geo_clamp_zoom(9) == MAX_ZOOM);

    /* the biggest zoom whose minimum window fits the desktop */
    CHECK(geo_max_zoom(1440, 800) == 3);     /* 4x needs 1280x960 */
    CHECK(geo_max_zoom(2560, 1440) == 4);
    CHECK(geo_max_zoom(100, 100) == 1);

    /* window for a canvas: scaled, clamped to the desktop, never below the minimum */
    geo_window_for(400, 300, 2, 0, 0, &w, &h);          CHECK(w == 800 && h == 600);
    geo_window_for(1024, 768, 3, 1440, 800, &w, &h);    CHECK(w == 1440 && h == 800);
    geo_window_for(1024, 768, 1, 100, 100, &w, &h);     CHECK(w == MIN_CANVAS_W && h == MIN_CANVAS_H);

    /* a clamped zoom can be undone: the canvas we remember is not the clamped one */
    geo_window_for(1024, 768, 2, 1440, 800, &w, &h);    CHECK(w == 1440 && h == 800);
    geo_window_for(1024, 768, 1, 1440, 800, &w, &h);    CHECK(w == 1024 && h == 768);

    return finish();
}
