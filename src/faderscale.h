/* The scale of an audio track's volume fader, shared by the Track Info pane and the Mixer: how far down the fader's travel (0 at the top, 1 at the bottom) a level in tenths of a dB is.
 * It is not a straight line, as no mixing desk's fader is: the travel is crowded near 0 dB, where it matters, and thins out below. The point that is fixed is that 0 dB is where 100 is on
 * a MIDI track's fader (27/127 of the way down: 127 at the top), so that unity lines up from one strip to the next. Between the points it runs straight. */
#ifndef FADERSCALE_H
#define FADERSCALE_H

#define FADER_UNITY_FRAC (27.0 / 127.0)

static inline double fader_frac(int tenths) {
    static const struct { int tenths; double frac; } P[] = {
        {60, 0.0}, {0, FADER_UNITY_FRAC}, {-100, 0.38}, {-200, 0.52}, {-300, 0.64}, {-400, 0.75}, {-500, 0.87}, {-600, 1.0}};
    enum { N = (int)(sizeof P / sizeof P[0]) };
    if (tenths >= P[0].tenths) return P[0].frac;
    for (int i = 1; i < N; i++)
        if (tenths >= P[i].tenths) return P[i - 1].frac + (P[i].frac - P[i - 1].frac) * (double)(P[i - 1].tenths - tenths) / (double)(P[i - 1].tenths - P[i].tenths);
    return 1.0;
}

static inline int fader_tenths_at(double frac) {
    static const struct { int tenths; double frac; } P[] = {
        {60, 0.0}, {0, FADER_UNITY_FRAC}, {-100, 0.38}, {-200, 0.52}, {-300, 0.64}, {-400, 0.75}, {-500, 0.87}, {-600, 1.0}};
    enum { N = (int)(sizeof P / sizeof P[0]) };
    if (frac <= 0.0) return P[0].tenths;
    for (int i = 1; i < N; i++)
        if (frac <= P[i].frac) {
            double t = (frac - P[i - 1].frac) / (P[i].frac - P[i - 1].frac);
            double v = P[i - 1].tenths + (P[i].tenths - P[i - 1].tenths) * t;
            return (int)(v < 0 ? v - 0.5 : v + 0.5);
        }
    return P[N - 1].tenths;
}

#endif
