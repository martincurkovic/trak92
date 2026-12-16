/* The smooth curve through an automation lane's points (a monotone cubic, Fritsch-Butland): it passes through every point, has no kinks, and never goes beyond the two points
 * it runs between, so a fader that rises from -6 dB to 0 dB never swells past 0. Shared by the model (ticks) and the mixer (frames): the caller hands it the four points around
 * the segment, and whether there is one before and after. No SDL, no UI. */
#ifndef CORE_AUTOCURVE_H
#define CORE_AUTOCURVE_H

/* The slope at a point the segments of slope `before` and `after` meet at, `hb` and `ha` long: 0 at a turning point, else a weighted harmonic mean. */
static inline double autocurve_slope(double before, double hb, double after, double ha) {
    if (before * after <= 0.0) return 0.0;
    double w1 = 2.0 * ha + hb, w2 = ha + 2.0 * hb;
    return (w1 + w2) / (w1 / before + w2 / after);
}

/* The value at `x` between (x0, y0) and (x1, y1). (xa, ya) is the point before (x0, y0) and (xb, yb) the one after (x1, y1); has_a / has_b say whether there is one. */
static inline double autocurve_at(double x0, double y0, double x1, double y1, double xa, double ya, int has_a, double xb, double yb, int has_b, double x) {
    double h = x1 - x0, d = (y1 - y0) / h;
    double m0 = d, m1 = d;                                              /* the ends of a lane lean as the one segment does */
    if (has_a && x0 > xa) m0 = autocurve_slope((y0 - ya) / (x0 - xa), x0 - xa, d, h);
    if (has_b && xb > x1) m1 = autocurve_slope(d, h, (yb - y1) / (xb - x1), xb - x1);
    double t = (x - x0) / h, t2 = t * t, t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * y0 + (t3 - 2 * t2 + t) * h * m0 + (-2 * t3 + 3 * t2) * y1 + (t3 - t2) * h * m1;
}

#endif
