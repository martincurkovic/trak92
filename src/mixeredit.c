/* The Mixer (the handbook's chapter 12, as a mixing desk for every track): a strip for each track that is not a folder, with its name, a pan control, a volume fader, a reading, and Mute and Solo
 * buttons. An audio track's fader is in dB (-inf to +6) and has a level meter beside it (a bar for a mono track, two for a stereo one, with a held peak, as in the Track Info pane); its pan is
 * -100 to +100 and goes through the same path as the pane's (the automation modes apply: a track whose automation is read shows the envelope and cannot be dragged). A MIDI or drum track's
 * fader and pan are its Volume and Pan (controllers 7 and 10, 0-127), which the Inspector's rows hold and which are sent at once and at the start of each part. One undo step for each drag.
 *
 * Layout: strips side by side, as many as the width allows (the wheel and the arrow keys move along). The window's height is a strip's, up to a limit: once it is as tall as two strips of the
 * least height, the strips go in two rows (the tracks split between them), and a taller window makes both taller. The window only reports: the app makes the changes. */
#include <SDL_keycode.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "core/autocurve.h"
#include "core/playparams.h"
#include "faderscale.h"
#include "editors.h"
#include "tip_text.h"

#define STRIP_W 62
#define HEAD_H 26
#define PAN_H 26
#define READ_H 12
#define FOOT_H 30
#define SB_H 15                                          /* the scroll bar along the bottom, always there (its right end is the corner the grow box is in), so that the grow box can never be on a button */
#define MIN_STRIP_H 190                                  /* a strip is never shorter than this; twice it is where a second row starts */
#define THUMB_W 21
#define THUMB_H 9
#define VOL_MIN -600
#define VOL_MAX 60
#define METER_FLOOR -60.0f
#define METER_FALL 30.0f
#define METER_HOLD_S 1.2

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

/* The tracks that have a strip: every one that is not a folder. Returns how many (up to max). */
int mixeredit_strips(const Song *s, int *tracks, int max) {
    int n = 0;
    for (int t = 0; t < s->ntracks && n < max; t++) if (!s->tracks[t].folder) tracks[n++] = t;
    return n;
}

/* -- the arrangement of strips ------------------------------------------------------------------------------------------------------------ */

typedef struct { int rows, strip_h, per_row, cols_fit; } Geo;

static Geo geo(int n, int w, int h) {
    Geo g;
    h -= SB_H;                                           /* (what is above the scroll bar) */
    g.rows = (h >= 2 * MIN_STRIP_H && n >= 2) ? 2 : 1;
    g.strip_h = h / g.rows;
    g.per_row = (n + g.rows - 1) / g.rows;
    g.cols_fit = imax(1, w / STRIP_W);
    return g;
}

static void clamp_first(MixerEdit *m, const Geo *g) { m->first = imax(0, imin(m->first, g->per_row - g->cols_fit)); }

static Rect bar_rect(int w, int h) { return rect_make(0, h - SB_H, w - SB_H, SB_H); }
static double bar_first(const MixerEdit *m, const Geo *g) { return g->per_row > g->cols_fit ? (double)m->first / (g->per_row - g->cols_fit) : 0.0; }
static double bar_visible(const Geo *g) { return g->per_row > g->cols_fit ? (double)g->cols_fit / g->per_row : 1.0; }

/* A strip's parts, panel-local: the strip's own corner is (x0, y0) and its height sh. */
static Rect pan_rect(int x0, int y0) { return rect_make(x0 + 6, y0 + HEAD_H + 2, STRIP_W - 12, PAN_H - 10); }
static Rect fader_area(int x0, int y0, int sh) { return rect_make(x0 + 3, y0 + HEAD_H + PAN_H, STRIP_W - 6, sh - HEAD_H - PAN_H - READ_H - FOOT_H - 6); }
static Rect read_rect(int x0, int y0, int sh) { return rect_make(x0, y0 + sh - FOOT_H - READ_H - 2, STRIP_W - 1, READ_H); }
static Rect mute_rect(int x0, int y0, int sh) { return rect_make(x0 + 4, y0 + sh - FOOT_H + 2, (STRIP_W - 12) / 2, 15); }
static Rect solo_rect(int x0, int y0, int sh) { return rect_make(x0 + 4 + (STRIP_W - 12) / 2 + 4, y0 + sh - FOOT_H + 2, (STRIP_W - 12) / 2, 15); }

static int fader_top(Rect f) { return f.y + THUMB_H / 2 + 1; }
static int fader_bottom(Rect f) { return rect_bottom(f) - THUMB_H / 2 - 2; }
static int fader_cx(Rect f, int audio) { return audio ? f.x + 15 : f.x + f.w / 2; }       /* an audio strip's fader leaves room for its meter on the right */

/* The fader's height for a value, and the value for a height: tenths of a dB for an audio track, 0-127 for the others. */
static int value_y(Rect f, int audio, int v) {
    int top = fader_top(f), bottom = fader_bottom(f);
    if (audio) { v = imax(VOL_MIN, imin(VOL_MAX, v)); return top + (int)lround(fader_frac(v) * (bottom - top)); }          /* (0 dB is where 100 is on the MIDI faders) */
    v = imax(0, imin(127, v));
    return top + (int)lround((double)(127 - v) / 127.0 * (bottom - top));
}
static int y_value(Rect f, int audio, int y) {
    int top = fader_top(f), bottom = fader_bottom(f);
    if (bottom <= top) return audio ? 0 : 100;
    double frac = (double)(y - top) / (bottom - top);
    if (audio) return imax(VOL_MIN, imin(VOL_MAX, fader_tenths_at(frac)));
    return imax(0, imin(127, 127 - (int)lround(frac * 127.0)));
}
static int pan_x(Rect r, int audio, int v) {
    int lo = audio ? -100 : 0, hi = audio ? 100 : 127;
    v = imax(lo, imin(hi, v));
    return r.x + 3 + (int)lround((double)(r.w - 6) * (v - lo) / (hi - lo));
}
static int x_pan(Rect r, int audio, int x) {
    int lo = audio ? -100 : 0, hi = audio ? 100 : 127;
    int v = lo + (int)lround((double)(x - r.x - 3) * (hi - lo) / (double)imax(1, r.w - 6));
    return imax(lo, imin(hi, v));
}

/* An audio track's control as it is right now: the envelope's value at the playhead while the song's automation sets it (and it cannot be dragged then), else its own. */
static int audio_value(const App *app, const Track *t, int which, int *automated) {
    int param = which ? AUTO_PAN : AUTO_VOLUME, own = which ? t->pan : t->volume;
    int lane = t->nautom[param] > 0 && !(t->auto_live & (1 << param));
    *automated = lane;
    if (!lane) return own;
    return (int)lround(auto_value_curve(t->autom[param], t->nautom[param], app->player.playhead, own, t->auto_smooth));
}
static int audio_locked(const Track *t, int which) {                                                                          /* the envelope sets it, not the hand */
    int param = which ? AUTO_PAN : AUTO_VOLUME;
    return t->nautom[param] > 0 && !(t->auto_live & (1 << param)) && t->auto_mode == AUTO_READ;
}

static void midi_levels(const Track *t, int *vol, int *pan, int *vol_set, int *pan_set) {
    *vol_set = t->play.volume != 0; *pan_set = t->play.pan != 0;
    *vol = *vol_set ? t->play.volume - 1 : 100;
    *pan = *pan_set ? t->play.pan - 1 : 64;
}

static void pan_label(int audio, int v, char *out, size_t size) {
    int centre = audio ? 0 : 64, d = v - centre;
    if (d == 0) snprintf(out, size, "C");
    else snprintf(out, size, "%c%d", d < 0 ? 'L' : 'R', d < 0 ? -d : d);
}

/* -- meters ------------------------------------------------------------------------------------------------------------------------------ */

static float to_db(float peak) { return peak > 1e-6f ? 20.0f * log10f(peak) : -120.0f; }

static void meters_update(MixerEdit *m, const App *app) {
    double now = clock_now();
    float dt = m->last_draw > 0 ? (float)(now - m->last_draw) : 0.0f;
    if (dt > 0.25f) dt = 0.25f;
    m->last_draw = now;
    for (int t = 0; t < app->song.ntracks && t < AUDIO_METERS; t++) {
        if (!app->song.tracks[t].audio) continue;
        for (int c = 0; c < 2; c++) {
            float db = to_db(app->meter_peak[t][c]);
            m->db[t][c] = db > m->db[t][c] ? db : m->db[t][c] - METER_FALL * dt;
            if (m->db[t][c] < -120.0f) m->db[t][c] = -120.0f;
            if (db >= m->hold[t][c]) { m->hold[t][c] = db; m->hold_at[t][c] = now; }
            else if (now - m->hold_at[t][c] > METER_HOLD_S) {
                m->hold[t][c] -= METER_FALL * dt;
                if (m->hold[t][c] < m->db[t][c]) m->hold[t][c] = m->db[t][c];
            }
        }
    }
}

int mixeredit_moving(const Panel *p) {
    if (!p || !p->data) return 0;
    const MixerEdit *m = p->data;
    for (int t = 0; t < AUDIO_METERS; t++)
        for (int c = 0; c < 2; c++) if (m->db[t][c] > METER_FLOOR || m->hold[t][c] > METER_FLOOR) return 1;
    return 0;
}

/* One bar of a meter as a ladder of little blocks from the bottom up (the same scale as the fader): the ones below the level are black, and one at the held peak. */
static void meter_bar(Pen *pen, int x, int w, Rect f, float db, float hold) {
    int top = fader_top(f), bottom = fader_bottom(f);
    int level_y = value_y(f, 1, db <= METER_FLOOR ? VOL_MIN : (int)lroundf(db * 10.0f));
    int hold_y = value_y(f, 1, hold <= METER_FLOOR ? VOL_MIN : (int)lroundf(hold * 10.0f));
    for (int sy = bottom; sy >= top; sy -= 4) {
        Rect seg = rect_make(x, sy - 2, w, 3);
        int lit = db > METER_FLOOR && level_y <= sy, held = hold > METER_FLOOR && abs(hold_y - sy) <= 1;
        pen_fillr(pen, seg, lit || held ? BLACK : WHITE);
        if (!lit && !held) pen_frame(pen, seg, BLACK);
    }
}

/* -- drawing ----------------------------------------------------------------------------------------------------------------------------- */

static void draw_strip(App *app, MixerEdit *m, Pen *pen, int t, int x0, int y0, int sh) {
    const Track *tr = &app->song.tracks[t];
    int audio = tr->audio;
    char text[40];
    pen_vline(pen, x0 + STRIP_W - 1, y0, sh, BLACK);
    int chosen = app->arrange.selected == t;
    Rect head = rect_make(x0, y0, STRIP_W - 1, HEAD_H);
    if (chosen) pen_fillr(pen, head, BLACK);
    snprintf(text, sizeof text, "%d", t + 1);
    pen_text_small(pen, x0 + 5, y0 + 3, text, chosen ? WHITE : BLACK);
    snprintf(text, sizeof text, "%.9s", tr->name);
    pen_text_small(pen, x0 + 5, y0 + 14, text, chosen ? WHITE : BLACK);
    pen_hline(pen, x0, y0 + HEAD_H - 1, STRIP_W - 1, BLACK);
    pen_tip(pen, head, tip_text(audio ? TIP_MIX_NAME_AUDIO : TIP_MIX_NAME));

    /* pan */
    int pan_auto = 0, pan_v, pan_set = 1;
    if (audio) pan_v = audio_value(app, tr, 1, &pan_auto);
    else { int vol, vs; midi_levels(tr, &vol, &pan_v, &vs, &pan_set); }
    Rect pr = pan_rect(x0, y0);
    pen_hline(pen, pr.x, pr.y + pr.h / 2, pr.w, BLACK);
    pen_vline(pen, pr.x + pr.w / 2, pr.y + 1, pr.h - 2, BLACK);
    Rect thumb = rect_make(pan_x(pr, audio, pan_v) - 3, pr.y, 7, pr.h);
    pen_fillr(pen, thumb, WHITE);                                           /* (every thumb is drawn alike; a MIDI control nothing was set on has its reading in brackets) */
    pen_frame(pen, thumb, BLACK);
    pen_vline(pen, thumb.x + 3, thumb.y + 2, thumb.h - 4, BLACK);
    pan_label(audio, pan_v, text, sizeof text);
    if (pan_auto) strcat(text, " A");
    if (!pan_set) { char inner[40]; snprintf(inner, sizeof inner, "(%s)", text); snprintf(text, sizeof text, "%s", inner); }
    pen_text_small(pen, x0 + (STRIP_W - text_width_small(text)) / 2, pr.y + pr.h + 2, text, BLACK);
    pen_tip(pen, rect_make(x0, y0 + HEAD_H, STRIP_W - 1, PAN_H), tip_text(audio ? TIP_MIX_PAN_AUDIO : TIP_MIX_PAN));

    /* fader (and the audio meter) */
    Rect fr = fader_area(x0, y0, sh);
    int cx = fader_cx(fr, audio), top = fader_top(fr), bottom = fader_bottom(fr);
    int vol_auto = 0, vol_v, vol_set = 1;
    if (audio) vol_v = audio_value(app, tr, 0, &vol_auto);
    else { int pv, ps; midi_levels(tr, &vol_v, &pv, &vol_set, &ps); }
    pen_vline(pen, cx, top, bottom - top + 1, BLACK);
    pen_vline(pen, cx + 1, top, bottom - top + 1, BLACK);
    if (audio) {
        for (int tick = VOL_MIN; tick <= VOL_MAX; tick += 60) pen_hline(pen, cx - (tick == 0 ? 14 : 9), value_y(fr, 1, tick), tick == 0 ? 7 : 4, BLACK);     /* a mark every 6 dB, a longer one at 0 */
        if (t < AUDIO_METERS) {
            int mx = cx + 12;
            if (tr->audio_mono) meter_bar(pen, mx + 3, 7, fr, fmaxf(m->db[t][0], m->db[t][1]), fmaxf(m->hold[t][0], m->hold[t][1]));
            else { meter_bar(pen, mx, 6, fr, m->db[t][0], m->hold[t][0]); meter_bar(pen, mx + 7, 6, fr, m->db[t][1], m->hold[t][1]); }
            pen_tip(pen, rect_make(mx - 2, top - 4, 18, bottom - top + 8), tip_text(TIP_MIX_METER));
        }
    } else {
        static const int MARKS[] = {0, 32, 64, 100, 127};                         /* the long notch is at 100, where an untouched fader sits */
        for (int k = 0; k < 5; k++) pen_hline(pen, cx - (MARKS[k] == 100 ? 14 : 9), value_y(fr, 0, MARKS[k]), MARKS[k] == 100 ? 7 : 4, BLACK);
    }
    Rect knob = rect_make(cx - THUMB_W / 2 + 1, value_y(fr, audio, vol_v) - THUMB_H / 2, THUMB_W, THUMB_H);
    pen_fillr(pen, knob, WHITE);
    pen_frame(pen, knob, BLACK);
    pen_hline(pen, knob.x + 2, knob.y + THUMB_H / 2, THUMB_W - 4, BLACK);
    pen_tip(pen, fr, tip_text(audio ? TIP_MIX_FADER_AUDIO : TIP_MIX_FADER));

    Rect rr = read_rect(x0, y0, sh);
    if (audio) { if (vol_v <= VOL_MIN) snprintf(text, sizeof text, "-inf dB"); else snprintf(text, sizeof text, "%+.1f dB", vol_v / 10.0); }
    else snprintf(text, sizeof text, "%d", vol_v);
    if (vol_auto) strcat(text, " A");
    if (!vol_set) { char inner[40]; snprintf(inner, sizeof inner, "(%s)", text); snprintf(text, sizeof text, "%s", inner); }
    pen_text_small(pen, rr.x + (rr.w - text_width_small(text)) / 2, rr.y + 2, text, BLACK);

    Rect mr = mute_rect(x0, y0, sh), sr = solo_rect(x0, y0, sh);
    pen_fillr(pen, mr, tr->mute ? BLACK : WHITE);
    pen_frame(pen, mr, BLACK);
    pen_text_small(pen, mr.x + (mr.w - text_width_small("M")) / 2, mr.y + 4, "M", tr->mute ? WHITE : BLACK);
    pen_fillr(pen, sr, tr->solo ? BLACK : WHITE);
    pen_frame(pen, sr, BLACK);
    pen_text_small(pen, sr.x + (sr.w - text_width_small("S")) / 2, sr.y + 4, "S", tr->solo ? WHITE : BLACK);
    pen_tip(pen, mr, tip_text(TIP_MIX_MUTE));
    pen_tip(pen, sr, tip_text(TIP_MIX_SOLO));
}

static void draw(Panel *p, void *vapp, Pen *pen, Rect content) {
    App *app = vapp;
    MixerEdit *m = p->data;
    pen_fill(pen, 0, 0, content.w, content.h, FACE);
    int tracks[256], n = mixeredit_strips(&app->song, tracks, 256);
    if (n == 0) { pen_text(pen, 10, 12, "No tracks.", BLACK, 1); return; }
    meters_update(m, app);
    Geo g = geo(n, content.w, content.h);
    clamp_first(m, &g);
    for (int r = 0; r < g.rows; r++) {
        if (r > 0) pen_hline(pen, 0, r * g.strip_h, content.w, BLACK);
        for (int c = 0; c < g.cols_fit && m->first + c < g.per_row; c++) {
            int idx = r * g.per_row + m->first + c;
            if (idx >= n) break;
            draw_strip(app, m, pen, tracks[idx], c * STRIP_W, r * g.strip_h, g.strip_h);
        }
    }
    pen_hline(pen, 0, content.h - SB_H - 1, content.w, BLACK);
    Rect bar = bar_rect(content.w, content.h);
    chrome_hscrollbar(pen->fb, rect_make(pen->ox + bar.x, pen->oy + bar.y, bar.w, bar.h), bar_first(m, &g), bar_visible(&g));
    pen_tip(pen, bar, tip_text(TIP_MIX_SCROLL));
    pen_fillr(pen, rect_make(content.w - SB_H, content.h - SB_H, SB_H, SB_H), FACE);                      /* the corner: the grow box's, clear of every button */
}

Rect mixeredit_part(const Panel *p, const App *app, int track, int what) {
    Rect none = rect_make(0, 0, 0, 0);
    const MixerEdit *m = p->data;
    Rect c = chrome_content(p->rect);
    int tracks[256], n = mixeredit_strips(&app->song, tracks, 256);
    Geo g = geo(n, c.w, c.h);
    for (int r = 0; r < g.rows; r++)
        for (int col = 0; col < g.cols_fit && m->first + col < g.per_row; col++) {
            int idx = r * g.per_row + m->first + col;
            if (idx >= n) break;
            if (tracks[idx] != track) continue;
            int x0 = col * STRIP_W, y0 = r * g.strip_h;
            switch (what) {
            case 0: return pan_rect(x0, y0);
            case 1: return fader_area(x0, y0, g.strip_h);
            case 2: return mute_rect(x0, y0, g.strip_h);
            case 3: return solo_rect(x0, y0, g.strip_h);
            default: return rect_make(x0, y0, STRIP_W - 1, HEAD_H);
            }
        }
    return none;
}

int mixeredit_rows(const Panel *p, const App *app) {
    Rect c = chrome_content(p->rect);
    int tracks[256], n = mixeredit_strips(&app->song, tracks, 256);
    return geo(n, c.w, c.h).rows;
}

/* -- the mouse --------------------------------------------------------------------------------------------------------------------------- */

static int set_value(App *app, const Track *tr, int t, int which, int value, int first) {
    if (tr->audio) {
        if (audio_locked(tr, which)) return 0;
        app_set_audio_gain(app, t, which, value, first);
    } else app_mix_set(app, t, which ? PP_PAN : PP_VOLUME, value, first);
    return 1;
}

static int mouse_down(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    MixerEdit *m = p->data;
    Rect c = chrome_content(p->rect);
    int tracks[256], n = mixeredit_strips(&app->song, tracks, 256);
    Geo g = geo(n, c.w, c.h);
    m->drag = 0;
    Rect bar = bar_rect(c.w, c.h);
    if (rect_contains(bar, x, y)) {                                                          /* the scroll bar along the bottom */
        ScrollGeom sg = chrome_hscroll_geom(bar, bar_first(m, &g), bar_visible(&g));
        switch (chrome_scroll_hit(sg, bar, 0, x, y)) {
        case SB_BACK: m->first--; break;
        case SB_FORWARD: m->first++; break;
        case SB_PAGE_BACK: m->first -= g.cols_fit - 1; break;
        case SB_PAGE_FORWARD: m->first += g.cols_fit - 1; break;
        case SB_THUMB: m->drag = 3; m->grab = x - sg.thumb_pos; break;
        default: break;
        }
        clamp_first(m, &g);
        return 1;
    }
    for (int r = 0; r < g.rows; r++)
        for (int col = 0; col < g.cols_fit && m->first + col < g.per_row; col++) {
            int idx = r * g.per_row + m->first + col;
            if (idx >= n) break;
            int t = tracks[idx], x0 = col * STRIP_W, y0 = r * g.strip_h, sh = g.strip_h;
            const Track *tr = &app->song.tracks[t];
            if (!rect_contains(rect_make(x0, y0, STRIP_W, sh), x, y)) continue;
            if (rect_contains(mute_rect(x0, y0, sh), x, y)) { app_mix_button(app, t, 0); return 1; }
            if (rect_contains(solo_rect(x0, y0, sh), x, y)) { app_mix_button(app, t, 1); return 1; }
            if (y < y0 + HEAD_H) { app_select_track(app, t); return 1; }
            Rect pr = rect_inflate(pan_rect(x0, y0), 2, 3);
            Rect fr = fader_area(x0, y0, sh);
            int audio = tr->audio, which = -1;
            if (rect_contains(pr, x, y)) which = 1;
            else if (rect_contains(rect_inflate(fr, 2, 2), x, y)) which = 0;
            if (which < 0) return 1;
            double now = clock_now();
            int *last = which ? &m->last_pan_track : &m->last_fader_track;
            if (*last == t + 1 && now - m->last_time < 0.4) {                                  /* a double-click: the middle, and the usual level (0 dB, or 100) */
                *last = 0;
                set_value(app, tr, t, which, which ? (audio ? 0 : 64) : (audio ? 0 : 100), 1);
                if (audio) app_gain_release(app, t, which);
                return 1;
            }
            *last = t + 1;
            m->last_time = now;
            m->drag = which + 1; m->track = t; m->x0 = x0; m->y0 = y0; m->strip_h = sh; m->pushed = 0;
            int v = which ? x_pan(pan_rect(x0, y0), audio, x) : y_value(fr, audio, y);
            int current = which ? (audio ? tr->pan : playparam_get(&tr->play, PP_PAN)) : (audio ? tr->volume : playparam_get(&tr->play, PP_VOLUME));
            if (!audio || v != current) { if (set_value(app, tr, t, which, v, 1)) m->pushed = 1; }
            return 1;
        }
    return 1;
}

static void mouse_move(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    MixerEdit *m = p->data;
    if (m->drag == 3) {                                                                     /* the scroll bar's thumb */
        Rect c = chrome_content(p->rect);
        int tracks[256], n = mixeredit_strips(&app->song, tracks, 256);
        Geo g = geo(n, c.w, c.h);
        Rect bar = bar_rect(c.w, c.h);
        ScrollGeom sg = chrome_hscroll_geom(bar, bar_first(m, &g), bar_visible(&g));
        int span = sg.length - 2 - sg.thumb_len;
        double frac = span > 0 ? (double)(x - m->grab - (sg.start + 1)) / span : 0.0;
        m->first = (int)lround(frac * (g.per_row - g.cols_fit));
        clamp_first(m, &g);
        return;
    }
    if (!m->drag || m->track < 0 || m->track >= app->song.ntracks) return;
    const Track *tr = &app->song.tracks[m->track];
    int which = m->drag - 1, audio = tr->audio;
    int v = which ? x_pan(pan_rect(m->x0, m->y0), audio, x) : y_value(fader_area(m->x0, m->y0, m->strip_h), audio, y);
    int current = which ? (audio ? tr->pan : playparam_get(&tr->play, PP_PAN)) : (audio ? tr->volume : playparam_get(&tr->play, PP_VOLUME));
    if (v == current && m->pushed) return;
    if (set_value(app, tr, m->track, which, v, !m->pushed)) m->pushed = 1;
}

static void mouse_up(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    MixerEdit *m = p->data;
    (void)x; (void)y;
    if (m->drag && m->drag != 3 && m->track >= 0 && m->track < app->song.ntracks && app->song.tracks[m->track].audio) app_gain_release(app, m->track, m->drag - 1);      /* (letting go ends what Touch or Latch was writing) */
    m->drag = 0;
}

static void wheel(Panel *p, void *vapp, int x, int y, int dx, int dy) {
    App *app = vapp;
    MixerEdit *m = p->data;
    (void)x; (void)y;
    Rect c = chrome_content(p->rect);
    int tracks[256], n = mixeredit_strips(&app->song, tracks, 256);
    Geo g = geo(n, c.w, c.h);
    m->first -= dx != 0 ? dx : dy;
    clamp_first(m, &g);
}

static int key_down(Panel *p, void *vapp, int key, int mods) {
    (void)mods;
    App *app = vapp;
    MixerEdit *m = p->data;
    Rect c = chrome_content(p->rect);
    int tracks[256], n = mixeredit_strips(&app->song, tracks, 256);
    Geo g = geo(n, c.w, c.h);
    if (key == SDLK_LEFT && m->first > 0) { m->first--; return 1; }
    if (key == SDLK_RIGHT && m->first < g.per_row - g.cols_fit) { m->first++; return 1; }
    return 0;
}

Panel *mixeredit_new(Rect rect) {
    Panel *p = panel_new(PANEL_MIXER, "Mixer", rect, 1);
    MixerEdit *m = calloc(1, sizeof *m);
    if (!p || !m) { free(m); free(p); return NULL; }
    for (int t = 0; t < AUDIO_METERS; t++) for (int c = 0; c < 2; c++) m->db[t][c] = m->hold[t][c] = -120.0f;
    p->resizable = 1;
    p->min_w = 190;
    p->min_h = MIN_STRIP_H + 30;
    p->data = m;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->mouse_move = mouse_move;
    p->mouse_up = mouse_up;
    p->wheel = wheel;
    p->key_down = key_down;
    return p;
}
