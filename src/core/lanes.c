#include "lanes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static const Lane AUTO_LANES[] = {{LANE_CONTROLLER, 7}, {LANE_CONTROLLER, 10}, {LANE_CONTROLLER, 1}, {LANE_CONTROLLER, 11}, {LANE_CONTROLLER, 64},
                                  {LANE_BEND, 0}, {LANE_PRESSURE, 0}, {LANE_CONTROLLER, 91}, {LANE_CONTROLLER, 93}};
int  lane_auto_count(void) { return (int)(sizeof AUTO_LANES / sizeof *AUTO_LANES); }
Lane lane_auto(int index) { return AUTO_LANES[index >= 0 && index < lane_auto_count() ? index : 0]; }

int lane_max(Lane l) { return l.kind == LANE_BEND ? 16383 : 127; }

int lane_matches(Lane l, const Event *e) {
    int status = e->b[0] & 0xF0;
    switch (l.kind) {
    case LANE_CONTROLLER: return status == 0xB0 && e->len == 3 && e->b[1] == l.cc;
    case LANE_BEND: return status == 0xE0 && e->len == 3;
    case LANE_PRESSURE: return status == 0xD0 && e->len >= 2;
    case LANE_PROGRAM: return status == 0xC0 && e->len >= 2;
    default: return 0;
    }
}

int lane_value(const Event *e) {
    switch (e->b[0] & 0xF0) {
    case 0xE0: return ((e->b[2] & 0x7F) << 7) | (e->b[1] & 0x7F);
    case 0xD0: case 0xC0: return e->b[1] & 0x7F;
    default: return e->b[2] & 0x7F;
    }
}

Event lane_event(Lane l, int channel, int tick, int value) {
    Event e = {tick, 3, {0, 0, 0}};
    int v = clampi(value, 0, lane_max(l)), ch = clampi(channel, 0, 15);
    switch (l.kind) {
    case LANE_BEND: e.b[0] = (uint8_t)(0xE0 | ch); e.b[1] = (uint8_t)(v & 0x7F); e.b[2] = (uint8_t)(v >> 7); break;
    case LANE_PRESSURE: e.len = 2; e.b[0] = (uint8_t)(0xD0 | ch); e.b[1] = (uint8_t)v; break;
    case LANE_PROGRAM: e.len = 2; e.b[0] = (uint8_t)(0xC0 | ch); e.b[1] = (uint8_t)v; break;
    default: e.b[0] = (uint8_t)(0xB0 | ch); e.b[1] = (uint8_t)clampi(l.cc, 0, 127); e.b[2] = (uint8_t)v; break;
    }
    return e;
}

static const struct { int cc; const char *shortname, *longname; } KNOWN[] = {
    {1, "Mod", "Mod Wheel"}, {2, "Breath", "Breath"}, {7, "Vol", "Volume"}, {10, "Pan", "Pan"}, {11, "Expr", "Expression"},
    {64, "Sust", "Sustain"}, {91, "Reverb", "Reverb"}, {93, "Chorus", "Chorus"},
};

void lane_name(Lane l, char *out, size_t size) {
    switch (l.kind) {
    case LANE_VELOCITY: snprintf(out, size, "Vel"); return;
    case LANE_BEND: snprintf(out, size, "Bend"); return;
    case LANE_PRESSURE: snprintf(out, size, "Press"); return;
    case LANE_PROGRAM: snprintf(out, size, "Prog"); return;
    default: break;
    }
    for (size_t i = 0; i < sizeof KNOWN / sizeof *KNOWN; i++)
        if (KNOWN[i].cc == l.cc) { snprintf(out, size, "%s", KNOWN[i].shortname); return; }
    snprintf(out, size, "CC %d", l.cc);
}

void lane_long_name(Lane l, char *out, size_t size) {
    switch (l.kind) {
    case LANE_VELOCITY: snprintf(out, size, "Velocity"); return;
    case LANE_BEND: snprintf(out, size, "Pitch Bend"); return;
    case LANE_PRESSURE: snprintf(out, size, "Channel Pressure"); return;
    case LANE_PROGRAM: snprintf(out, size, "Program Change"); return;
    default: break;
    }
    for (size_t i = 0; i < sizeof KNOWN / sizeof *KNOWN; i++)
        if (KNOWN[i].cc == l.cc) { snprintf(out, size, "%s (%d)", KNOWN[i].longname, l.cc); return; }
    snprintf(out, size, "Controller %d", l.cc);
}

int lane_find(const Part *p, Lane l, int tick, int slop) {
    int best = -1, best_d = slop + 1;
    for (int i = 0; i < p->nevents; i++) {
        if (!lane_matches(l, &p->events[i])) continue;
        int d = abs(p->events[i].tick - tick);
        if (d < best_d) { best_d = d; best = i; }
    }
    return best;
}

int lane_set(Part *p, Lane l, int channel, int tick, int value) {
    int at = lane_find(p, l, tick, 0);
    if (at >= 0) {
        Event now = p->events[at];
        Event want = lane_event(l, now.b[0] & 0x0F, tick, value);
        if (memcmp(&now, &want, sizeof now) == 0) return 0;
        p->events[at] = want;
        return 1;
    }
    return part_add_event(p, lane_event(l, channel, tick, value)) ? 1 : -1;
}

int lane_remove(Part *p, int index) {
    if (index < 0 || index >= p->nevents) return 0;
    memmove(&p->events[index], &p->events[index + 1], (size_t)(p->nevents - index - 1) * sizeof *p->events);
    p->nevents--;
    return 1;
}

int lane_ramp(Part *p, Lane l, int channel, int t0, int v0, int t1, int v1, int step) {
    if (step < 1) step = 1;
    if (t1 < t0) { int t = t0; t0 = t1; t1 = t; t = v0; v0 = v1; v1 = t; }
    int set = 0;
    for (int t = t0;; t += step) {
        int last = t >= t1;
        if (last) t = t1;
        int v = t1 == t0 ? v1 : (int)((long)v0 + ((long)(v1 - v0) * (t - t0) + (v1 >= v0 ? (t1 - t0) / 2 : -(t1 - t0) / 2)) / (t1 - t0));
        int r = lane_set(p, l, channel, t, v);
        if (r < 0) return -1;
        set += r;
        if (last) break;
    }
    return set;
}
