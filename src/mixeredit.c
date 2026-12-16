/* MIDI Mixer (the handbook's chapter 12, in its simplest useful form): a strip for each MIDI track with a volume fader (controller 7), a pan slider (controller 10) and Mute and Solo
 * buttons. A fader sets the track's Volume play parameter (what the Inspector's Volume row holds, sent at the start of each part), a pan slider its Pan, and either also sends the
 * controller at once, on the track's output and channel, so a synth can be mixed by hand. One undo step for each drag. A value that is Off (nothing sent) shows as an outline at the usual
 * place: 100 for a fader, the middle for a pan. The window only reports: the app makes the change (app_mix_set, app_mix_button). */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "core/playparams.h"
#include "editors.h"
#include "tip_text.h"

#define STRIP_W 58
#define HEAD_H 24
#define PAN_H 24
#define FOOT_H 32
#define FADER_MIN_H 60
#define THUMB_W 21
#define THUMB_H 9

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

/* The tracks that have a strip: MIDI tracks that are not folders. Returns how many (up to max). */
int mixeredit_strips(const Song *s, int *tracks, int max) {
    int n = 0;
    for (int t = 0; t < s->ntracks && n < max; t++) if (!s->tracks[t].audio && !s->tracks[t].folder) tracks[n++] = t;
    return n;
}

/* A strip's parts, panel-local. */
static Rect pan_rect(int x0) { return rect_make(x0 + 6, HEAD_H + 2, STRIP_W - 12, PAN_H - 8); }
static Rect fader_area(int x0, int h) { return rect_make(x0 + 4, HEAD_H + PAN_H + 2, STRIP_W - 8, h - HEAD_H - PAN_H - FOOT_H - 16); }
static Rect mute_rect(int x0, int h) { return rect_make(x0 + 6, h - FOOT_H + 3, 20, 15); }
static Rect solo_rect(int x0, int h) { return rect_make(x0 + 30, h - FOOT_H + 3, 20, 15); }

static int fader_top(Rect f) { return f.y + THUMB_H / 2 + 1; }
static int fader_bottom(Rect f) { return rect_bottom(f) - THUMB_H / 2 - 2; }
static int fader_y(Rect f, int value) { return fader_bottom(f) - (fader_bottom(f) - fader_top(f)) * value / 127; }
static int fader_value(Rect f, int y) {
    int top = fader_top(f), bottom = fader_bottom(f);
    if (bottom <= top) return 0;
    int v = (bottom - y) * 127 / (bottom - top);
    return v < 0 ? 0 : v > 127 ? 127 : v;
}
static int pan_x(Rect r, int value) { return r.x + 3 + (r.w - 6) * value / 127; }
static int pan_value(Rect r, int x) {
    int v = (x - r.x - 3) * 127 / (r.w - 6 > 0 ? r.w - 6 : 1);
    return v < 0 ? 0 : v > 127 ? 127 : v;
}

static int visible_strips(int content_w) { return imax(1, content_w / STRIP_W); }

static void pan_text(int v, char *out, size_t size) {
    if (v == 64) snprintf(out, size, "C");
    else if (v < 64) snprintf(out, size, "L%d", 64 - v);
    else snprintf(out, size, "R%d", v - 64);
}

static void draw(Panel *p, void *vapp, Pen *pen, Rect content) {
    App *app = vapp;
    MixerEdit *m = p->data;
    const Song *song = &app->song;
    pen_fill(pen, 0, 0, content.w, content.h, FACE);
    int tracks[256], n = mixeredit_strips(song, tracks, 256);
    int shown = visible_strips(content.w);
    if (m->first > n - shown) m->first = n - shown;
    if (m->first < 0) m->first = 0;
    if (n == 0) { pen_text(pen, 10, 12, "No MIDI tracks.", BLACK, 1); return; }
    for (int i = 0; i < shown && m->first + i < n; i++) {
        int t = tracks[m->first + i], x0 = i * STRIP_W;
        const Track *tr = &song->tracks[t];
        pen_vline(pen, x0 + STRIP_W - 1, 0, content.h, BLACK);
        char label[32];
        snprintf(label, sizeof label, "%d", t + 1);
        pen_text_small(pen, x0 + 5, 3, label, BLACK);
        snprintf(label, sizeof label, "%.8s", tr->name);
        pen_text_small(pen, x0 + 5, 13, label, BLACK);
        pen_tip(pen, rect_make(x0, 0, STRIP_W, HEAD_H), tip_text(TIP_MIX_NAME));

        int pan_set = tr->play.pan != 0, pan_v = pan_set ? tr->play.pan - 1 : 64;
        Rect pr = pan_rect(x0);
        pen_hline(pen, pr.x, pr.y + pr.h / 2, pr.w, BLACK);
        pen_vline(pen, pr.x + pr.w / 2, pr.y + 1, pr.h - 2, BLACK);
        Rect thumb = rect_make(pan_x(pr, pan_v) - 3, pr.y, 7, pr.h);
        pen_fillr(pen, thumb, pan_set ? WHITE : FACE);
        pen_frame(pen, thumb, BLACK);
        if (pan_set) pen_vline(pen, thumb.x + 3, thumb.y + 2, thumb.h - 4, BLACK);
        char text[16];
        pan_text(pan_v, text, sizeof text);
        pen_text_small(pen, x0 + (STRIP_W - text_width_small(text)) / 2, pr.y + pr.h + 2, text, BLACK);
        pen_tip(pen, rect_make(x0, HEAD_H, STRIP_W, PAN_H), tip_text(TIP_MIX_PAN));

        Rect fr = fader_area(x0, content.h);
        int vol_set = tr->play.volume != 0, vol_v = vol_set ? tr->play.volume - 1 : 100, cx = fr.x + fr.w / 2;
        pen_vline(pen, cx, fader_top(fr), fader_bottom(fr) - fader_top(fr) + 1, BLACK);
        pen_vline(pen, cx + 1, fader_top(fr), fader_bottom(fr) - fader_top(fr) + 1, BLACK);
        static const int MARKS[] = {0, 32, 64, 100, 127};                         /* the long one is 100, where an untouched fader sits */
        for (int m = 0; m < 5; m++) pen_hline(pen, cx - (MARKS[m] == 100 ? 16 : 12), fader_y(fr, MARKS[m]), MARKS[m] == 100 ? 9 : 5, BLACK);
        Rect knob = rect_make(cx - THUMB_W / 2 + 1, fader_y(fr, vol_v) - THUMB_H / 2, THUMB_W, THUMB_H);
        pen_fillr(pen, knob, vol_set ? WHITE : FACE);
        pen_frame(pen, knob, BLACK);
        if (vol_set) pen_hline(pen, knob.x + 2, knob.y + THUMB_H / 2, THUMB_W - 4, BLACK);
        snprintf(text, sizeof text, "%d", vol_v);
        pen_text_small(pen, x0 + (STRIP_W - text_width_small(text)) / 2, rect_bottom(fr) + 3, text, BLACK);
        pen_tip(pen, fr, tip_text(TIP_MIX_FADER));

        Rect mr = mute_rect(x0, content.h), sr = solo_rect(x0, content.h);
        pen_fillr(pen, mr, tr->mute ? BLACK : WHITE);
        pen_frame(pen, mr, BLACK);
        pen_text_small(pen, mr.x + 7, mr.y + 4, "M", tr->mute ? WHITE : BLACK);
        pen_fillr(pen, sr, tr->solo ? BLACK : WHITE);
        pen_frame(pen, sr, BLACK);
        pen_text_small(pen, sr.x + 7, sr.y + 4, "S", tr->solo ? WHITE : BLACK);
        pen_tip(pen, mr, tip_text(TIP_MIX_MUTE));
        pen_tip(pen, sr, tip_text(TIP_MIX_SOLO));
    }
    if (n > shown) {                                                    /* more strips than fit: the wheel or the arrow keys move along */
        char more[24];
        snprintf(more, sizeof more, "%d-%d of %d", m->first + 1, imin(n, m->first + shown), n);
        pen_text_small(pen, content.w - text_width_small(more) - 4, 3, more, BLACK);
    }
}

static int mouse_down(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    MixerEdit *m = p->data;
    Rect c = chrome_content(p->rect);
    int tracks[256], n = mixeredit_strips(&app->song, tracks, 256), shown = visible_strips(c.w);
    m->drag = 0;
    for (int i = 0; i < shown && m->first + i < n; i++) {
        int t = tracks[m->first + i], x0 = i * STRIP_W;
        if (rect_contains(mute_rect(x0, c.h), x, y)) { app_mix_button(app, t, 0); return 1; }
        if (rect_contains(solo_rect(x0, c.h), x, y)) { app_mix_button(app, t, 1); return 1; }
        Rect pr = rect_inflate(pan_rect(x0), 2, 3);
        if (rect_contains(pr, x, y)) {
            double now = clock_now();
            if (m->last_pan_track == t + 1 && now - m->last_time < 0.4) { m->last_pan_track = 0; app_mix_set(app, t, PP_PAN, 64, 1); return 1; }          /* a double-click: the middle */
            m->last_pan_track = t + 1;
            m->last_time = now;
            m->drag = 2; m->track = t; m->x0 = x0; m->first_change = 1;
            app_mix_set(app, t, PP_PAN, pan_value(pan_rect(x0), x), 1);
            m->first_change = 0;
            return 1;
        }
        Rect fr = fader_area(x0, c.h);
        if (rect_contains(rect_inflate(fr, 2, 2), x, y)) {
            double now = clock_now();
            if (m->last_fader_track == t + 1 && now - m->last_time < 0.4) { m->last_fader_track = 0; app_mix_set(app, t, PP_VOLUME, 100, 1); return 1; }       /* a double-click: the usual 100 */
            m->last_fader_track = t + 1;
            m->last_time = now;
            m->drag = 1; m->track = t; m->x0 = x0;
            app_mix_set(app, t, PP_VOLUME, fader_value(fr, y), 1);
            return 1;
        }
    }
    return 1;
}

static void mouse_move(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    MixerEdit *m = p->data;
    if (!m->drag || m->track < 0 || m->track >= app->song.ntracks) return;
    Rect c = chrome_content(p->rect);
    if (m->drag == 1) app_mix_set(app, m->track, PP_VOLUME, fader_value(fader_area(m->x0, c.h), y), 0);
    else app_mix_set(app, m->track, PP_PAN, pan_value(pan_rect(m->x0), x), 0);
}

static void mouse_up(Panel *p, void *vapp, int x, int y) {
    (void)vapp; (void)x; (void)y;
    ((MixerEdit *)p->data)->drag = 0;
}

static void wheel(Panel *p, void *vapp, int x, int y, int dx, int dy) {
    App *app = vapp;
    MixerEdit *m = p->data;
    (void)x; (void)y;
    int tracks[256], n = mixeredit_strips(&app->song, tracks, 256), shown = visible_strips(chrome_content(p->rect).w);
    m->first -= dx != 0 ? dx : dy;
    if (m->first > n - shown) m->first = n - shown;
    if (m->first < 0) m->first = 0;
}

static int key_down(Panel *p, void *vapp, int key, int mods) {
    (void)mods;
    App *app = vapp;
    MixerEdit *m = p->data;
    int tracks[256], n = mixeredit_strips(&app->song, tracks, 256), shown = visible_strips(chrome_content(p->rect).w);
    if (key == SDLK_LEFT && m->first > 0) { m->first--; return 1; }
    if (key == SDLK_RIGHT && m->first < n - shown) { m->first++; return 1; }
    return 0;
}

Panel *mixeredit_new(Rect rect) {
    Panel *p = panel_new(PANEL_MIXER, "MIDI Mixer", rect, 1);
    MixerEdit *m = calloc(1, sizeof *m);
    if (!p || !m) { free(m); free(p); return NULL; }
    p->resizable = 1;
    p->min_w = 190;
    p->min_h = HEAD_H + PAN_H + FOOT_H + FADER_MIN_H + 20;
    p->data = m;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->mouse_move = mouse_move;
    p->mouse_up = mouse_up;
    p->wheel = wheel;
    p->key_down = key_down;
    return p;
}
