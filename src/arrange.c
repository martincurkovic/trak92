#include "arrange.h"
#include "core/audiofiles.h"
#include "core/mixer.h"
#include "core/audioplan.h"
#include <limits.h>

#include "chrome.h"
#include "core/bars.h"
#include "core/duck.h"
#include "core/lanes.h"
#include "faderscale.h"
#include "core/swing.h"
#include "core/scheduler.h"      /* clock_now, for double-click timing */
#include "tip_text.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INFO_H 15
#define HEADER_H 16
#define SCROLL_W 16
#define ROW_H 16             /* the default track height; see arrange_set_row_height */
#define TRANSPORT_H 52
#define BUTTON_W 26
#define BUTTON_H 24
#define ZOOM_H_W 72           /* the zoom sliders: along the horizontal scroll bar's row, and down the vertical bar's column (when there is room) */
#define ZOOM_V_H 40

/* Track-list columns: A, M, C (type), Track, Chn. */
#define COL_M 16
#define COL_C 32
#define COL_NAME 48
#define COL_CHN 138
#define NAME_W 170

#define PX_PER_TICK_DEFAULT 0.04      /* the zoom steps are in px_zoom_steps; a bar is 76.8 pixels at the default */
#define DRAG_SLOP 4           /* pixels before a press becomes a drag */
#define EDGE_PX 12            /* a drag this close to an edge of the view scrolls it */
#define EDGE_MAX_OVER 40      /* the pointer further out than this does not scroll any faster */
#define EDGE_STEP 2           /* pixels of scrolling a step, plus half of how far out the pointer is */
#define HANDLE_W 7            /* a part's right edge at the default height: the upper half loops it, the lower half resizes it */
#define START_EDGE_W 4        /* the left edge of a part, the whole height, trims its start */
#define PLAYHEAD_GRAB 5       /* a press this close to the playhead in the ruler drags it, rather than starting a cycle region (pixels) */
#define FLAG_GRAB 6           /* a press this close to a locator's flag takes hold of it (pixels, on the side the flag points) */
#define SUBDIV_MIN_PX 8       /* snap divisions are drawn in the grid when they are at least this far apart */
#define HANDLE_MIN_PART 18    /* narrower parts have no handles */

static int imax(int a, int b) { return a > b ? a : b; }
static int imin(int a, int b) { return a < b ? a : b; }

/* drawing relative to the window's content origin: see chrome.h */
#define p_fill pen_fill
#define p_fillr pen_fillr
#define p_frame pen_frame
#define p_hline pen_hline
#define p_vline pen_vline
#define p_line pen_line
#define p_text pen_text
#define p_dither pen_dither

static void note_glyph(Pen *p, int x, int y, uint32_t c) {
    p_fill(p, x, y + 6, 3, 3, c);
    p_vline(p, x + 2, y, 7, c);
    p_line(p, x + 2, y, x + 5, y + 2, c);
}

/* A folder in the type column: a box with a tab. */
static void folder_glyph(Pen *p, int x, int y, uint32_t c) {
    p_hline(p, x, y, 4, c);
    p_frame(p, rect_make(x, y + 1, 11, 8), c);
}

/* The triangle on a folder's row: pointing right when it is closed, down when it is open. */
static void disclosure(Pen *p, int x, int y, int open, uint32_t c) {
    if (open) for (int k = 0; k < 5; k++) p_hline(p, x + k, y + k, 9 - 2 * k, c);
    else for (int k = 0; k < 5; k++) p_vline(p, x + k, y + k, 9 - 2 * k, c);
}

#define INDENT_PX 10

/* -- layout --------------------------------------------------------------- */

typedef struct { Rect info, header, rows, lane, sig, vbar, hbar, zoomh, zoomv, corner, transport; } Layout;

static Layout layout(const Arrange *a, int w, int h) {
    Layout l;
    l.info = rect_make(0, 0, w, INFO_H);
    l.header = rect_make(0, INFO_H, w - SCROLL_W, HEADER_H);
    l.transport = rect_make(0, h - TRANSPORT_H, w, TRANSPORT_H);
    int area_bottom = l.transport.y - SCROLL_W;                           /* the tracks, and the tempo lane under them, end where the scroll bar begins */
    int want = a->tl_h > 0 ? a->tl_h : TEMPO_LANE_H, room = area_bottom - rect_bottom(l.header) - 3 * ROW_H;      /* the lane's own height, held to what the window can spare */
    if (want > room) want = room;
    room -= SIG_LANE_H;                                                  /* (the Signature lane has its own strip under the tempo lane) */
    if (want > room) want = room;
    int shown = a->tempo_lane && want >= TEMPO_LANE_MIN_H;
    int lane_h = !shown ? 0 : a->tempo_collapsed ? LANE_STRIP_H : want, sig_h = !shown ? 0 : a->sig_collapsed ? LANE_STRIP_H : SIG_LANE_H;
    l.rows = rect_make(0, rect_bottom(l.header), w - SCROLL_W, area_bottom - lane_h - sig_h - rect_bottom(l.header));
    l.lane = rect_make(0, rect_bottom(l.rows), w - SCROLL_W, lane_h);
    l.sig = rect_make(0, rect_bottom(l.lane), w - SCROLL_W, sig_h);
    l.vbar = rect_make(w - SCROLL_W, l.header.y, SCROLL_W, (lane_h > 0 ? rect_bottom(l.sig) : rect_bottom(l.rows)) - l.header.y);       /* it runs down beside the lanes too */
    l.hbar = rect_make(NAME_W, area_bottom, w - SCROLL_W - NAME_W, SCROLL_W);
    l.corner = rect_make(w - SCROLL_W, area_bottom, SCROLL_W, SCROLL_W);
    l.zoomh = l.zoomv = rect_make(0, 0, 0, 0);
    if (l.hbar.w >= ZOOM_H_W + 120) { l.zoomh = rect_make(rect_right(l.hbar) - ZOOM_H_W, l.hbar.y, ZOOM_H_W, SCROLL_W); l.hbar.w -= ZOOM_H_W; }
    if (l.vbar.h >= ZOOM_V_H + 90) { l.zoomv = rect_make(l.vbar.x, rect_bottom(l.vbar) - ZOOM_V_H, SCROLL_W, ZOOM_V_H); l.vbar.h -= ZOOM_V_H; }
    return l;
}

/* Ticks to a content x (and back), through the horizontal scroll. */
static const double TIME_ZOOMS[] = {0.00125, 0.0025, 0.005, 0.01, 0.02, 0.04, 0.08, 0.16, 0.32};
#define NTIME_ZOOMS ((int)(sizeof TIME_ZOOMS / sizeof *TIME_ZOOMS))
static double ppt(const Arrange *a) { return a->px_per_tick > 0 ? a->px_per_tick : PX_PER_TICK_DEFAULT; }
#define PX_PER_TICK ppt(a)

static int x_of(const Arrange *a, int tick) { return NAME_W + (int)floor((tick - a->scroll_tick) * PX_PER_TICK); }
static int tick_of(const Arrange *a, int lx) {
    double t = a->scroll_tick + (lx - NAME_W) / PX_PER_TICK;
    return t < 0 ? 0 : (int)t;
}
static int snap_to(int tick, int grid) { return grid > 0 ? (tick + grid / 2) / grid * grid : tick; }
/* What a drag snaps to: nothing (a tick) while Snap is Off or Shift is held, else the Snap setting's grid. */
static int snap_of(const Arrange *a, const Song *song) { return a->snap_off || a->snap_shift ? 1 : a->snap_ticks > 0 ? a->snap_ticks : song->ppqn / 4; }

static const int ROW_HEIGHTS[] = {16, 24, 32, 48, 64};
#define NROW_HEIGHTS ((int)(sizeof ROW_HEIGHTS / sizeof *ROW_HEIGHTS))

static int row_h(const Arrange *a) { return a->row_h > 0 ? a->row_h : ROW_H; }

/* -- which tracks have a row ---------------------------------------------------------------------------------------------------- */

void arrange_free(Arrange *a) {
    free(a->vis);
    free(a->vpos);
    a->vis = a->vpos = NULL;
    a->nvis = a->ntr = a->vcap = 0;
}

void arrange_refresh(Arrange *a, const Song *song) {
    if (song->ntracks > a->vcap) {
        int cap = song->ntracks + 16;
        int *vis = realloc(a->vis, (size_t)cap * sizeof *vis), *vpos = realloc(a->vpos, (size_t)cap * sizeof *vpos);
        if (vis) a->vis = vis;
        if (vpos) a->vpos = vpos;
        if (!vis || !vpos) { a->nvis = a->ntr = 0; return; }
        a->vcap = cap;
    }
    a->nvis = 0;
    a->ntr = song->ntracks;
    for (int t = 0; t < song->ntracks; t++) {
        if (arr_visible(song, t)) { a->vpos[t] = a->nvis; a->vis[a->nvis++] = t; }
        else a->vpos[t] = -1;
    }
}

int arrange_track_of_row(const Arrange *a, int row) {
    if (row < 0) return row;
    return row < a->nvis ? a->vis[row] : a->ntr + (row - a->nvis);
}

int arrange_row_of_track(const Arrange *a, int track) {
    if (track < 0) return track;
    if (track < a->ntr) return a->vpos[track] >= 0 ? a->vpos[track] : -100000;       /* hidden: a row nobody can see */
    return a->nvis + (track - a->ntr);
}

static Rect part_rect(const Arrange *a, const Layout *l, const Part *part, int track) {
    return rect_make(x_of(a, part->start), l->rows.y + (arrange_row_of_track(a, track) - a->first_track) * row_h(a) + 2,
                     imax(6, (int)(part->length * PX_PER_TICK)), row_h(a) - 4);
}

/* Which end handle of a part a point is on: 0 none, 1 loop (upper right), 2 resize (lower right), 3 the start (the left edge). */
static int handle_w(Rect block) { return imax(HANDLE_W, block.h * 2 / 3); }     /* taller tracks, bigger handles */

/* A looped part's seam, where its pattern ends and the first repeat begins: a drag from there changes the loop's length. It is a line a few pixels either side, the part's whole height. */
#define SEAM_GRAB 3
static int seam_at(const Arrange *a, const Part *part, Rect block, int x, int y) {
    if (!part_is_looped(part) || y < block.y || y >= rect_bottom(block)) return 0;
    int sx = x_of(a, part->start + part->loop_len);
    return sx > block.x + 4 && sx < rect_right(block) - 2 && abs(x - sx) <= SEAM_GRAB;
}

static int handle_at(Rect block, int x, int y) {
    if (block.w < HANDLE_MIN_PART || !rect_contains(block, x, y)) return 0;
    if (x < block.x + START_EDGE_W) return 3;
    if (x < rect_right(block) - handle_w(block)) return 0;
    return y < block.y + block.h / 2 ? 1 : 2;
}

static Rect arm_box(const Arrange *a, const Layout *l, int row) { return rect_make(3, l->rows.y + row * row_h(a) + (row_h(a) - 9) / 2, 9, 9); }
static Rect mute_box(const Arrange *a, const Layout *l, int row) { return rect_make(COL_M + 3, l->rows.y + row * row_h(a) + (row_h(a) - 9) / 2, 9, 9); }

/* Channels live on notes, not tracks, so show what the track really plays. */
static void channel_label(const Track *t, char *out, size_t size) {
    int channel = -1, mixed = 0;
    for (int i = 0; i < t->nparts && !mixed; i++)
        for (int j = 0; j < t->parts[i].nnotes; j++) {
            int c = t->parts[i].notes[j].channel;
            if (channel < 0) channel = c;
            else if (c != channel) { mixed = 1; break; }
        }
    if (mixed) snprintf(out, size, "Mix");
    else snprintf(out, size, "%d", (channel < 0 ? t->channel : channel) + 1);
}


/* -- transport ------------------------------------------------------------ */

static void transport_symbol(Pen *p, Rect r, int which, uint32_t c) {
    int cx = r.x + r.w / 2, cy = r.y + r.h / 2;
    Fb *fb = p->fb;
    int ox = p->ox, oy = p->oy;
    switch (which) {
    case BTN_PLAY: fb_triangle(fb, ox + cx - 4, oy + cy - 6, 11, 13, 1, c); break;
    case BTN_STOP: fb_fill(fb, rect_make(ox + cx - 4, oy + cy - 4, 9, 9), c); break;
    case BTN_RECORD: fb_circle_fill(fb, ox + cx, oy + cy, 5, c); break;
    case BTN_ZERO:
        fb_fill(fb, rect_make(ox + cx - 7, oy + cy - 6, 2, 13), c);
        fb_triangle(fb, ox + cx - 4, oy + cy - 6, 10, 13, -1, c);
        break;
    case BTN_REWIND:
        fb_triangle(fb, ox + cx - 7, oy + cy - 6, 7, 13, -1, c);
        fb_triangle(fb, ox + cx, oy + cy - 6, 7, 13, -1, c);
        break;
    case BTN_FORWARD:
        fb_triangle(fb, ox + cx - 7, oy + cy - 6, 7, 13, 1, c);
        fb_triangle(fb, ox + cx, oy + cy - 6, 7, 13, 1, c);
        break;
    }
}

/* A field wide enough for `chars` digits, and for its label, which hangs underneath. */
static int field_width(const char *label, int chars) {
    int w = chars * font_advance('0') + 14, lw = text_width(label, 1) + 8;
    return w > lw ? w : lw;
}

static Rect labelled_field(Pen *p, int x, int y, const char *label, const char *value, int chars) {
    Rect box = rect_make(x, y, field_width(label, chars), BUTTON_H);
    p_fillr(p, box, WHITE);
    p_frame(p, box, BLACK);
    p_text(p, box.x + (box.w - text_width(value, 1)) / 2, box.y + (box.h - FONT_CAP) / 2, value, BLACK, 1);
    p_text(p, box.x + (box.w - text_width(label, 1)) / 2, rect_bottom(box) + 3, label, BLACK, 1);
    return box;
}

/* The transport buttons' tips are TIP_BTN_ZERO + the button's index (they are in the same order). */
_Static_assert(TIP_BTN_PUNCH_OUT - TIP_BTN_ZERO == BTN_PUNCH_OUT - BTN_ZERO, "tips.def lists the transport buttons in their drawing order");
static const char *button_tip(int button) { return tip_text((TipId)(TIP_BTN_ZERO + button)); }

/* The transport bar, across the whole window. Returns where the last thing ended, so the caller can say how far to shift it to centre it (`shift`). */
static int g_transport_measuring;                  /* a measuring pass draws every field, room or not, so that the caller can tell whether they all fit */
static int draw_transport(Arrange *a, const ArrangeView *v, Pen *p, Rect t, int shift) {
    p_fillr(p, t, FACE);
    p_hline(p, t.x, t.y, t.w, BLACK);

    int y = t.y + 9, x = t.x + 6 + shift;
    /* The MIDI lamps, one above the other: a small square that is black while a message is going through, and its name. */
    for (int i = 0; i < 2; i++) {
        int lit = i == 0 ? v->midi_in_lit : v->midi_out_lit, ly = y + 1 + i * 12;
        p_fillr(p, rect_make(x, ly, 8, 8), lit ? BLACK : WHITE);
        p_frame(p, rect_make(x, ly, 8, 8), BLACK);
        pen_text_small(p, x + 12, ly + 1, i == 0 ? "IN" : "OUT", BLACK);
        pen_tip(p, rect_make(x, ly - 1, 30, 10), tip_text(i == 0 ? TIP_MIDI_IN : TIP_MIDI_OUT));
    }
    x += 30;
    for (int i = 0; i < BTN_CLICK; i++) {
        Rect box = rect_make(x, y, BUTTON_W, BUTTON_H);
        int on = (i == BTN_PLAY && v->playing) || (i == BTN_RECORD && v->armed) || a->pressed == i;
        p_fillr(p, box, on ? BLACK : WHITE);
        if (!on) p_frame(p, box, BLACK);
        transport_symbol(p, box, i, on ? WHITE : BLACK);
        a->button[i] = rect_make(p->ox + box.x, p->oy + box.y, box.w, box.h);
        pen_tip(p, box, button_tip(i));
        x += BUTTON_W + 2;
    }

    x += 3;
    static const struct { int which; const char *label; } texts[] = {
        {BTN_CLICK, "Click"}, {BTN_CYCLE, "Cycle"}, {BTN_PUNCH_IN, "In"}, {BTN_PUNCH_OUT, "Out"}};
    Rect last = {0}, punch_in_box = {0};
    for (int i = 0; i < 4; i++) {
        int bw = text_width(texts[i].label, 1) + 12;
        if (i == 2) x += 4;                                                   /* the punch pair stands a little apart */
        int least = i < 2 ? 38 : 28;
        Rect b = rect_make(x, y, bw > least ? bw : least, BUTTON_H);
        int flag = texts[i].which == BTN_CLICK ? v->metronome : texts[i].which == BTN_CYCLE ? v->cycle
                 : texts[i].which == BTN_PUNCH_IN ? v->punch_in : v->punch_out;
        int on = flag || a->pressed == texts[i].which;
        if (i == 2) punch_in_box = b;
        p_fillr(p, b, on ? BLACK : WHITE);
        if (!on) p_frame(p, b, BLACK);
        p_text(p, b.x + (b.w - text_width(texts[i].label, 1)) / 2, b.y + (b.h - FONT_CAP) / 2,
               texts[i].label, on ? WHITE : BLACK, 1);
        a->button[texts[i].which] = rect_make(p->ox + b.x, p->oy + b.y, b.w, b.h);
        pen_tip(p, b, button_tip(texts[i].which));
        x = rect_right(b) + 3;
        last = b;
    }
    {                                                                         /* "Punch", under the pair of buttons */
        int px = punch_in_box.x + (rect_right(last) - punch_in_box.x - text_width("Punch", 1)) / 2;
        p_text(p, px, rect_bottom(punch_in_box) + 3, "Punch", BLACK, 1);
    }
    x = rect_right(last) + 9;

    const Song *song = v->song;
    double bpm = song->ntempos ? song_bpm_at(song, v->playhead < 0 ? 0 : (int)v->playhead) : DEFAULT_BPM;   /* the tempo in force here */
    if (bpm > 999.99) bpm = 999.99;
    char tempo[16], position[24];
    if (v->tempo_edit) snprintf(tempo, sizeof tempo, "%s_", v->tempo_edit);   /* typing: show the cursor */
    else snprintf(tempo, sizeof tempo, "%6.2f", v->sync_bpm > 0 ? (v->sync_bpm > 999.99 ? 999.99 : v->sync_bpm) : bpm);   /* following a clock: the master's */
    int ticks = (int)(v->playhead < 0 ? 0 : v->playhead);
    BarPos here;
    song_bar_at(song, ticks, &here);
    snprintf(position, sizeof position, "%03d.%02d.%03d", here.bar + 1, here.beat + 1, here.tick);
    char signature[12];
    snprintf(signature, sizeof signature, "%d/%d", here.num, here.den);                  /* the signature of the bar the song is in */

    Rect box = labelled_field(p, x, y, "Tempo", tempo, 5);
    a->tempo_field = rect_make(p->ox + box.x, p->oy + box.y, box.w, box.h);
    pen_tip(p, rect_make(box.x, box.y, box.w, box.h + 14), tip_text(TIP_TEMPO));
    {                                                                          /* the bend buttons, to the right of the reading, as in Ableton */
        int bx = rect_right(box) + 3;
        for (int i = 0; i < 2; i++) {
            Rect b = rect_make(bx, box.y, 12, box.h);
            int on = a->bend_held == (i == 0 ? -1 : 1);
            p_fillr(p, b, on ? BLACK : WHITE);
            p_frame(p, b, BLACK);
            int cx = b.x + 5, cy = b.y + box.h / 2;                            /* a small arrow: < slower, > faster */
            for (int k = 0; k < 3; k++) p_vline(p, i == 0 ? cx - 1 + k : cx + 1 - k, cy - k, 1 + 2 * k, on ? WHITE : BLACK);
            a->bend_btn[i] = rect_make(p->ox + b.x, p->oy + b.y, b.w, b.h);
            pen_tip(p, b, tip_text(i == 0 ? TIP_BEND_SLOWER : TIP_BEND_FASTER));
            bx = rect_right(b) + 1;
        }
        box = rect_make(box.x, box.y, bx - 1 - box.x, box.h);                  /* the next field goes after them */
    }
    x = rect_right(box) + 8;
    box = labelled_field(p, x, y, "Song Position", position, 9);
    pen_tip(p, rect_make(box.x, box.y, box.w, box.h + 14), tip_text(TIP_POSITION));
    x = rect_right(box) + 8;
    box = labelled_field(p, x, y, "Signature", signature, 5);
    a->sig_field = rect_make(p->ox + box.x, p->oy + box.y, box.w, box.h);
    pen_tip(p, rect_make(box.x, box.y, box.w, box.h + 14), tip_text(TIP_SIGNATURE));

    /* The locators, when there is room for them. */
    for (int i = 0; i < 2; i++) {
        int tick = i == 0 ? v->left : v->right;
        char text[24];
        BarPos at;
        song_bar_at(song, tick, &at);
        snprintf(text, sizeof text, "%03d.%02d.%03d", at.bar + 1, at.beat + 1, at.tick);
        int fx = rect_right(box) + 8;
        const char *name = i == 0 ? "Left" : "Right";
        if (!g_transport_measuring && fx + field_width(name, 10) > rect_right(t) - 6) break;
        box = labelled_field(p, fx, y, name, text, 10);
        pen_tip(p, rect_make(box.x, box.y, box.w, box.h + 14), tip_text(i == 0 ? TIP_LOCATOR_LEFT : TIP_LOCATOR_RIGHT));
    }

    /* Where a take will go, just after the last field (not pinned to the window's
     * right edge: on a narrow window that would land on top of the fields). */
    if (v->armed || v->recording || v->punch_in) {
        char line[24];
        const char *state = v->counting_in ? "COUNT" : v->recording ? (v->punch_wait ? "PUNCH" : "REC") : v->armed ? "ARM" : "PUNCH";
        snprintf(line, sizeof line, "%s %02d", state, a->selected + 1);
        static const char *const modes[] = {"NEW", "OVERDUB", "REPLACE"};
        int rx = rect_right(box) + 14;
        p_text(p, rx, t.y + 12, line, BLACK, 1);
        p_text(p, rx, t.y + 25, modes[v->rec_mode], BLACK, 1);
    }
    return rect_right(box);                                                    /* (not the take's label: the bar must not shift when it comes and goes) */
}


/* -- the transport bar in two rows, as Cubase laid it out (the Atari's and the Mac's): in columns of two, each field with its small label under it. A window too narrow for the one-row bar gets this. -- */

#define CELL_H 15                                           /* a field in the stacked bar; its label is under it: 15 + 1 + 7, two rows to the 52 pixels of the bar */

static Rect stacked_field(Pen *p, int x, int y, int w, const char *label, const char *value) {
    Rect box = rect_make(x, y, w, CELL_H);
    p_fillr(p, box, WHITE);
    p_frame(p, box, BLACK);
    p_text(p, box.x + (box.w - text_width(value, 1)) / 2, box.y + (box.h - FONT_CAP) / 2, value, BLACK, 1);
    pen_text_small(p, box.x + (box.w - text_width_small(label)) / 2, y + CELL_H + 1, label, BLACK);
    return box;
}

static int cell_width(const char *label, int chars) {
    int w = chars * font_advance('0') + 12, lw = text_width_small(label) + 6;
    return w > lw ? w : lw;
}

static int draw_transport_stacked(Arrange *a, const ArrangeView *v, Pen *p, Rect t, int shift) {
    p_fillr(p, t, FACE);
    p_hline(p, t.x, t.y, t.w, BLACK);
    int y1 = t.y + 1, y2 = t.y + 27, x = t.x + 6 + shift;
    for (int i = 0; i < 2; i++) {                                              /* the lamps */
        int lit = i == 0 ? v->midi_in_lit : v->midi_out_lit, ly = y1 + 5 + i * 22;
        p_fillr(p, rect_make(x, ly, 8, 8), lit ? BLACK : WHITE);
        p_frame(p, rect_make(x, ly, 8, 8), BLACK);
        pen_text_small(p, x + 12, ly + 1, i == 0 ? "IN" : "OUT", BLACK);
        pen_tip(p, rect_make(x, ly - 1, 30, 10), tip_text(i == 0 ? TIP_MIDI_IN : TIP_MIDI_OUT));
    }
    x += 30;
    for (int i = 0; i < BTN_CLICK; i++) {                                      /* the six buttons in two rows of three: to the start, back, forward; stop, play, record */
        Rect box = rect_make(x + (i % 3) * (BUTTON_W + 2), i < 3 ? y1 : y2, BUTTON_W, BUTTON_H - 1);
        int on = (i == BTN_PLAY && v->playing) || (i == BTN_RECORD && v->armed) || a->pressed == i;
        p_fillr(p, box, on ? BLACK : WHITE);
        if (!on) p_frame(p, box, BLACK);
        transport_symbol(p, box, i, on ? WHITE : BLACK);
        a->button[i] = rect_make(p->ox + box.x, p->oy + box.y, box.w, box.h);
        pen_tip(p, box, button_tip(i));
    }
    x += 3 * (BUTTON_W + 2) + 4;
    {                                                                           /* Click over Cycle */
        int bw = text_width("Cycle", 1) + 12;
        static const struct { int which; const char *label; } texts[] = {{BTN_CLICK, "Click"}, {BTN_CYCLE, "Cycle"}};
        for (int i = 0; i < 2; i++) {
            Rect b = rect_make(x, i ? y2 : y1, bw, BUTTON_H - 1);
            int on = (texts[i].which == BTN_CLICK ? v->metronome : v->cycle) || a->pressed == texts[i].which;
            p_fillr(p, b, on ? BLACK : WHITE);
            if (!on) p_frame(p, b, BLACK);
            p_text(p, b.x + (b.w - text_width(texts[i].label, 1)) / 2, b.y + (b.h - FONT_CAP) / 2, texts[i].label, on ? WHITE : BLACK, 1);
            a->button[texts[i].which] = rect_make(p->ox + b.x, p->oy + b.y, b.w, b.h);
            pen_tip(p, b, button_tip(texts[i].which));
        }
        x += bw + 8;
    }
    const Song *song = v->song;
    char text[2][24];
    for (int i = 0; i < 2; i++) {                                              /* the locators, Left over Right */
        BarPos at;
        song_bar_at(song, i == 0 ? v->left : v->right, &at);
        snprintf(text[i], sizeof text[i], "%03d.%02d.%03d", at.bar + 1, at.beat + 1, at.tick);
    }
    int w = cell_width("Right", 10);
    Rect box = stacked_field(p, x, y1, w, "Left", text[0]);
    pen_tip(p, rect_make(box.x, box.y, box.w, box.h + 10), tip_text(TIP_LOCATOR_LEFT));
    box = stacked_field(p, x, y2, w, "Right", text[1]);
    pen_tip(p, rect_make(box.x, box.y, box.w, box.h + 10), tip_text(TIP_LOCATOR_RIGHT));
    x += w + 8;

    double bpm = song->ntempos ? song_bpm_at(song, v->playhead < 0 ? 0 : (int)v->playhead) : DEFAULT_BPM;
    if (bpm > 999.99) bpm = 999.99;
    char tempo[16], position[24], signature[12];
    if (v->tempo_edit) snprintf(tempo, sizeof tempo, "%s_", v->tempo_edit);
    else snprintf(tempo, sizeof tempo, "%6.2f", v->sync_bpm > 0 ? (v->sync_bpm > 999.99 ? 999.99 : v->sync_bpm) : bpm);
    int ticks = (int)(v->playhead < 0 ? 0 : v->playhead);
    BarPos here;
    song_bar_at(song, ticks, &here);
    snprintf(position, sizeof position, "%03d.%02d.%03d", here.bar + 1, here.beat + 1, here.tick);
    snprintf(signature, sizeof signature, "%d/%d", here.num, here.den);
    w = cell_width("Song Position", 9);                                         /* Song Position over the punch pair */
    box = stacked_field(p, x, y1, w, "Song Position", position);
    pen_tip(p, rect_make(box.x, box.y, box.w, box.h + 10), tip_text(TIP_POSITION));
    {
        int pw = (w - 3) / 2;
        for (int i = 0; i < 2; i++) {
            const char *label = i == 0 ? "In" : "Out";
            int which = i == 0 ? BTN_PUNCH_IN : BTN_PUNCH_OUT, flag = i == 0 ? v->punch_in : v->punch_out;
            Rect b = rect_make(x + i * (pw + 3), y2, pw, CELL_H);
            int on = flag || a->pressed == which;
            p_fillr(p, b, on ? BLACK : WHITE);
            if (!on) p_frame(p, b, BLACK);
            p_text(p, b.x + (b.w - text_width(label, 1)) / 2, b.y + (b.h - FONT_CAP) / 2, label, on ? WHITE : BLACK, 1);
            a->button[which] = rect_make(p->ox + b.x, p->oy + b.y, b.w, b.h);
            pen_tip(p, b, button_tip(which));
        }
        pen_text_small(p, x + (w - text_width_small("Punch")) / 2, y2 + CELL_H + 1, "Punch", BLACK);
    }
    x += w + 8;
    w = cell_width("Signature", 5) + 12;                                        /* Signature over Tempo (and its bend arrows) */
    box = stacked_field(p, x, y1, w, "Signature", signature);
    a->sig_field = rect_make(p->ox + box.x, p->oy + box.y, box.w, box.h);
    pen_tip(p, rect_make(box.x, box.y, box.w, box.h + 10), tip_text(TIP_SIGNATURE));
    int tw = w - 2 * 13 - 2;
    box = stacked_field(p, x, y2, tw, "Tempo", tempo);
    a->tempo_field = rect_make(p->ox + box.x, p->oy + box.y, box.w, box.h);
    pen_tip(p, rect_make(box.x, box.y, box.w, box.h + 10), tip_text(TIP_TEMPO));
    int bx = rect_right(box) + 1;
    for (int i = 0; i < 2; i++) {
        Rect b = rect_make(bx, box.y, 12, box.h);
        int on = a->bend_held == (i == 0 ? -1 : 1);
        p_fillr(p, b, on ? BLACK : WHITE);
        p_frame(p, b, BLACK);
        int cx = b.x + 5, cy = b.y + box.h / 2;
        for (int k = 0; k < 3; k++) p_vline(p, i == 0 ? cx - 1 + k : cx + 1 - k, cy - k, 1 + 2 * k, on ? WHITE : BLACK);
        a->bend_btn[i] = rect_make(p->ox + b.x, p->oy + b.y, b.w, b.h);
        pen_tip(p, b, tip_text(i == 0 ? TIP_BEND_SLOWER : TIP_BEND_FASTER));
        bx = rect_right(b) + 1;
    }
    int end = x + w;
    if (v->armed || v->recording || v->punch_in) {                              /* where a take will go, after the last column */
        char line[24];
        const char *state = v->counting_in ? "COUNT" : v->recording ? (v->punch_wait ? "PUNCH" : "REC") : v->armed ? "ARM" : "PUNCH";
        snprintf(line, sizeof line, "%s %02d", state, a->selected + 1);
        static const char *const modes[] = {"NEW", "OVERDUB", "REPLACE"};
        p_text(p, end + 14, t.y + 12, line, BLACK, 1);
        p_text(p, end + 14, t.y + 25, modes[v->rec_mode], BLACK, 1);
    }
    return end;
}

/* -- scrolling ------------------------------------------------------------ */

/* While parts are being dragged they are not in the song yet, so the view has to span where they are going or the drag could
 * never be taken past the end of the song: one more row below the last track too, where a dropped part makes a new track. */
static int dragging_parts(const Arrange *a) { return a->drag_moved && a->drag == DRAG_PARTS; }
static int max_first_track(const Arrange *a, const Song *s) {
    (void)s;
    return imax(0, a->nvis + (dragging_parts(a) ? 1 : 0) - imax(1, a->visible_rows));
}
static int extent_ticks(const Arrange *a, const Song *s) {          /* how far the scroll bar spans: the song and some room */
    return imax(imax(song_length_ticks(s), a->drag_reach) + 4 * s->ppqn * 4, a->view_ticks);
}
/* The furthest a drag has taken a part's end so far. It only grows while the button is down: if the view's range followed the
 * pointer back, pulling a part back would shrink the range, clamp the view, and move what is under the pointer, so the part
 * would jump to where it began. */
static void note_reach(Arrange *a, const Song *s) {
    if (a->drag != DRAG_PARTS && a->drag != DRAG_RESIZE && a->drag != DRAG_LOOP) return;
    PartRef refs[ARR_MAX_SEL + 1];
    int n = arrange_selection(a, s, refs, ARR_MAX_SEL + 1);
    int delta = a->drag == DRAG_PARTS ? a->drag_dtick : a->drag_dlength;
    for (int i = 0; i < n; i++) {
        int at = part_end(&s->tracks[refs[i].track].parts[refs[i].part]) + delta;
        if (at > a->drag_reach) a->drag_reach = at;
    }
}
static int max_scroll_tick(const Arrange *a, const Song *s) { return imax(0, extent_ticks(a, s) - a->view_ticks); }

static void clamp_scroll(Arrange *a, const Song *s) {
    arrange_refresh(a, s);
    a->first_track = imax(0, imin(a->first_track, max_first_track(a, s)));
    a->scroll_tick = imax(0, imin(a->scroll_tick, max_scroll_tick(a, s)));
}

void arrange_show_track(Arrange *a, int track) {
    track = arrange_row_of_track(a, track);                       /* (a hidden track: stays where the view is) */
    if (track < 0) return;
    int rows = imax(1, a->visible_rows);
    if (track < a->first_track) a->first_track = track;
    else if (track >= a->first_track + rows) a->first_track = track - rows + 1;
    if (a->first_track < 0) a->first_track = 0;
}

void arrange_wheel(Arrange *a, const Song *song, int dx, int dy) {
    a->first_track -= dy;
    a->scroll_tick -= dx * song->ppqn;
    clamp_scroll(a, song);
}

/* -- selection ------------------------------------------------------------ */

int arrange_is_selected(const Arrange *a, int track, int part) {
    if (a->selected == track && a->selected_part == part) return 1;
    for (int i = 0; i < a->nsel; i++) if (a->sel[i].track == track && a->sel[i].part == part) return 1;
    return 0;
}

static void sel_add(Arrange *a, int track, int part) {
    if (arrange_is_selected(a, track, part) || a->nsel >= ARR_MAX_SEL) return;
    a->sel[a->nsel++] = (PartRef){track, part};
}

static void sel_remove(Arrange *a, int track, int part) {
    if (a->selected == track && a->selected_part == part) a->selected_part = -1;
    for (int i = 0; i < a->nsel; i++)
        if (a->sel[i].track == track && a->sel[i].part == part) { a->sel[i] = a->sel[--a->nsel]; i--; }
}

void arrange_select_none(Arrange *a) { a->selected_part = -1; a->nsel = 0; }

/* The "primary" part belongs to the record track, so before the record track changes it joins the others. */
static void demote_primary(Arrange *a) {
    PartRef was = {a->selected, a->selected_part};
    a->selected_part = -1;                                           /* first, or sel_add would see it as already selected */
    if (was.part >= 0) sel_add(a, was.track, was.part);
}

void arrange_select(Arrange *a, const PartRef *refs, int n) {
    arrange_select_none(a);
    for (int i = 0; i < n; i++) {
        if (i == 0) { a->selected = refs[0].track; a->selected_part = refs[0].part; }
        else sel_add(a, refs[i].track, refs[i].part);
    }
}

int arrange_selection(const Arrange *a, const Song *song, PartRef *out, int max) {
    int n = 0;
    for (int i = -1; i < a->nsel; i++) {
        PartRef r = i < 0 ? (PartRef){a->selected, a->selected_part} : a->sel[i];
        if (r.track < 0 || r.track >= song->ntracks || r.part < 0 || r.part >= song->tracks[r.track].nparts) continue;
        int dup = 0;
        for (int k = 0; k < n; k++) if (out[k].track == r.track && out[k].part == r.part) dup = 1;
        if (!dup && n < max) out[n++] = r;
    }
    return n;
}

/* -- the tempo changes selected in the lane ----------------------------------------------------------------------------------- */

static int tsel_has(const Arrange *a, int i) {
    for (int k = 0; k < a->ntsel; k++) if (a->tsel[k] == i) return 1;
    return 0;
}
static void tsel_sync(Arrange *a) { a->tempo_sel = a->ntsel == 1 ? a->tsel[0] : -1; }          /* tempo_sel names the one, when there is one */
static void tsel_clear(Arrange *a) { a->ntsel = 0; tsel_sync(a); }
static void tsel_add(Arrange *a, int i) {
    if (!tsel_has(a, i) && a->ntsel < TEMPO_SEL_MAX) a->tsel[a->ntsel++] = i;
    tsel_sync(a);
}
static void tsel_remove(Arrange *a, int i) {
    for (int k = 0; k < a->ntsel; k++) if (a->tsel[k] == i) { a->tsel[k] = a->tsel[--a->ntsel]; break; }
    tsel_sync(a);
}

void arrange_tempo_deselect(Arrange *a) { tsel_clear(a); }

int arrange_tempo_selected(const Arrange *a, int *out, int max) {
    int n = 0;
    for (int k = 0; k < a->ntsel && n < max; k++) out[n++] = a->tsel[k];
    for (int i = 1; i < n; i++)                                                  /* ascending */
        for (int j = i; j > 0 && out[j - 1] > out[j]; j--) { int t = out[j]; out[j] = out[j - 1]; out[j - 1] = t; }
    return n;
}

void arrange_song_replaced(Arrange *a) {
    arrange_select_none(a);
    tsel_clear(a);
    a->sig_sel = -1;
    a->drag = DRAG_NONE;
}

void arrange_step_track(Arrange *a, const Song *song, int delta) {
    if (song->ntracks == 0) return;
    arrange_refresh(a, song);
    int row = arrange_row_of_track(a, a->selected);                /* a track hidden in a folder steps from the folder's row */
    if (row < 0) { int p = arr_parent(song, a->selected); while (p >= 0 && arrange_row_of_track(a, p) < 0) p = arr_parent(song, p); row = p >= 0 ? arrange_row_of_track(a, p) : 0; }
    row += delta;
    row = row < 0 ? 0 : row >= a->nvis ? a->nvis - 1 : row;
    a->selected = arrange_track_of_row(a, row);
    arrange_select_none(a);
    arrange_show_track(a, a->selected);
}

void arrange_step_part(Arrange *a, const Song *song, int delta) {
    if (a->selected < 0 || a->selected >= song->ntracks) return;
    const Track *t = &song->tracks[a->selected];
    if (t->nparts == 0) return;
    /* Parts in time order: find the current one's place, then the neighbour. */
    int order[256], n = imin(t->nparts, 256);
    for (int i = 0; i < n; i++) order[i] = i;
    for (int i = 1; i < n; i++)                                      /* insertion sort by start */
        for (int j = i; j > 0 && t->parts[order[j]].start < t->parts[order[j - 1]].start; j--) {
            int tmp = order[j]; order[j] = order[j - 1]; order[j - 1] = tmp;
        }
    int at = -1;
    for (int i = 0; i < n; i++) if (order[i] == a->selected_part) at = i;
    int next = at < 0 ? (delta > 0 ? 0 : n - 1) : at + delta;
    if (next < 0) next = 0;
    if (next >= n) next = n - 1;
    arrange_select_none(a);
    a->selected_part = order[next];
    int start = t->parts[order[next]].start;
    if (start < a->scroll_tick || start >= a->scroll_tick + a->view_ticks)
        a->scroll_tick = song_bar_floor(song, start);
    clamp_scroll(a, song);
}


/* -- the whole window ----------------------------------------------------- */

int arrange_zoom_fit(Arrange *a, const Song *song) {
    int want = song_length_ticks(song) + song->ppqn * 4;                    /* the song, and a bar of room after it */
    int pick = 0;
    for (int i = 0; i < NTIME_ZOOMS; i++) {                                /* the finest zoom that still shows all of it */
        int view = (int)((a->content.w - SCROLL_W - NAME_W) / TIME_ZOOMS[i]);
        if (view >= want) pick = i;
    }
    int changed = TIME_ZOOMS[pick] != ppt(a) || a->scroll_tick != 0;
    a->px_per_tick = TIME_ZOOMS[pick];
    a->view_ticks = imax(1, (int)((a->content.w - SCROLL_W - NAME_W) / a->px_per_tick));
    a->scroll_tick = 0;
    return changed;
}

int arrange_can_zoom_time(const Arrange *a, int delta) {
    int at = 0;
    for (int i = 0; i < NTIME_ZOOMS; i++) if (TIME_ZOOMS[i] <= ppt(a) * 1.001) at = i;
    return delta < 0 ? at > 0 : at < NTIME_ZOOMS - 1;
}

static int time_zoom_index(const Arrange *a) {
    int at = 0;
    for (int i = 0; i < NTIME_ZOOMS; i++) if (TIME_ZOOMS[i] <= ppt(a) * 1.001) at = i;
    return at;
}

/* Zoom to step `at`, keeping the tick under content x `anchor` (a negative one: the middle of the view) where it is. */
static int zoom_time_to(Arrange *a, int at, int anchor) {
    if (at < 0) at = 0;
    if (at >= NTIME_ZOOMS) at = NTIME_ZOOMS - 1;
    if (TIME_ZOOMS[at] == ppt(a)) return 0;
    int view_w = a->content.w - SCROLL_W - NAME_W;
    double inside = anchor < NAME_W ? view_w / 2.0 : imin(anchor - NAME_W, view_w);        /* how far in from the left of the view the anchor is, in pixels */
    double tick = a->scroll_tick + inside / ppt(a);
    a->px_per_tick = TIME_ZOOMS[at];
    a->view_ticks = imax(1, (int)(view_w / a->px_per_tick));
    a->scroll_tick = imax(0, (int)(tick - inside / a->px_per_tick));
    return 1;
}

int arrange_zoom_time_at(Arrange *a, int delta, int x) {
    return zoom_time_to(a, time_zoom_index(a) + (delta < 0 ? -1 : delta > 0 ? 1 : 0), x < 0 ? -1 : x - a->content.x);
}

int arrange_zoom_time(Arrange *a, int delta) { return arrange_zoom_time_at(a, delta, -1); }

double arrange_zoom_value(const Arrange *a) { return ppt(a); }

void arrange_restore_zoom(Arrange *a, double want) {
    int at = 0;
    for (int i = 1; i < NTIME_ZOOMS; i++)
        if (fabs(TIME_ZOOMS[i] - want) < fabs(TIME_ZOOMS[at] - want)) at = i;
    a->px_per_tick = TIME_ZOOMS[at];
}

static int row_height_index(const Arrange *a) {
    int at = 0;
    for (int i = 0; i < NROW_HEIGHTS; i++) if (ROW_HEIGHTS[i] == row_h(a)) at = i;
    return at;
}

/* Taller or shorter tracks, to step `at`; with a content y `anchor` (not a negative one), the row under it stays under it. */
static int rows_zoom_to(Arrange *a, int at, int anchor) {
    if (at < 0) at = 0;
    if (at >= NROW_HEIGHTS) at = NROW_HEIGHTS - 1;
    if (ROW_HEIGHTS[at] == row_h(a)) return 0;
    int top = INFO_H + HEADER_H, inside = anchor > top ? anchor - top : 0;
    double row = a->first_track + (double)inside / row_h(a);
    a->row_h = ROW_HEIGHTS[at];
    a->first_track = imax(0, (int)(row - (double)inside / a->row_h));
    return 1;
}

void arrange_set_auto_view(Arrange *a, int on) {
    on = on != 0;
    if (on == a->auto_view) return;
    a->auto_view = on;
    if (on) {
        a->auto_saved_row_h = 0;
        if (row_h(a) < 48) { a->auto_saved_row_h = row_h(a); a->row_h = 48; }
    } else {
        if (a->auto_saved_row_h && row_h(a) == 48) a->row_h = a->auto_saved_row_h;           /* (a height chosen meanwhile stays) */
        a->auto_saved_row_h = 0;
    }
}

int arrange_set_row_height(Arrange *a, int delta) { return rows_zoom_to(a, row_height_index(a) + (delta < 0 ? -1 : delta > 0 ? 1 : 0), -1); }

int arrange_zoom_rows_at(Arrange *a, const Song *song, int delta, int y) {
    int changed = rows_zoom_to(a, row_height_index(a) + (delta < 0 ? -1 : delta > 0 ? 1 : 0), y < 0 ? -1 : y - a->content.y);
    if (changed) clamp_scroll(a, song);
    return changed;
}

void arrange_init(Arrange *a) {
    memset(a, 0, sizeof *a);
    a->row_h = ROW_H;
    a->px_per_tick = PX_PER_TICK_DEFAULT;
    a->last_click_track = a->last_click_part = -1;
    a->last_name_track = -1;
    a->selected_part = -1;
    a->meter_for = -1;
    a->auto_sel_track = a->last_auto_track = -1;
    a->pressed = -1;
    a->tempo_lane = 1;
    a->tempo_sel = -1;
    a->last_tpt_index = -1;
    a->sig_sel = -1;
    a->last_sig_index = -9;
    a->visible_rows = 8;
    a->view_ticks = 8 * 7680;
}

static const char *const REC_NAMES[] = {"New Part", "Overdub", "Replace"};

/* The drop position of a part being dragged, clamped as arr_move_parts will clamp it. */
static void ghost_rect(const Arrange *a, const Song *song, const Layout *l, const Part *part, int track,
                       int min_start, int min_track, int max_track, Rect *out) {
    (void)song;
    int dtick = a->drag_dtick, dtrack = a->drag_dtrack;                       /* (rows: a track's row is where it is drawn) */
    int first = arrange_row_of_track(a, min_track), last = arrange_row_of_track(a, max_track);
    if (min_start + dtick < 0) dtick = -min_start;
    if (first + dtrack < 0) dtrack = -first;
    if (last + dtrack > a->nvis) dtrack = a->nvis - last;
    Part moved = *part;
    moved.start += dtick;
    *out = part_rect(a, l, &moved, arrange_track_of_row(a, arrange_row_of_track(a, track) + dtrack));
}

/* What is in a part, as dashes: one for each note, as long as the note and as high as its pitch within the part's own range.
 * It needs room under the name, so only parts on tall tracks have it (Structure > Taller Tracks, or a part on a track made
 * taller); the repeats of a looped part show it again. */
#define NOTES_MIN_BLOCK_H 24
static void draw_part_notes(Pen *p, const Arrange *a, const Part *part, Rect block, int view_w, uint32_t ink) {
    if (block.h < NOTES_MIN_BLOCK_H || part->nnotes == 0) return;
    int lo = 127, hi = 0;
    for (int i = 0; i < part->nnotes; i++) { lo = imin(lo, part->notes[i].pitch); hi = imax(hi, part->notes[i].pitch); }
    int top = block.y + 11, rows = block.h - 11 - 3;              /* under the name, inside the frame */
    int x_lo = imax(block.x + 2, NAME_W + 1), x_hi = imin(rect_right(block) - 2, view_w - 1);
    int pass = part_is_looped(part) ? part->loop_len : part->length;
    for (int rep = 0; (long)rep * pass < part->length && rep < 4096; rep++) {
        int base = part->start + rep * pass;
        if (x_of(a, base) > x_hi) break;
        for (int i = 0; i < part->nnotes; i++) {
            const Note *n = &part->notes[i];
            if (n->tick >= pass) continue;
            int x0 = x_of(a, base + n->tick), x1 = x_of(a, base + imin(n->tick + n->length, pass));
            if (x1 <= x_lo || x0 > x_hi) continue;
            x0 = imax(x0, x_lo);
            x1 = imin(imax(x1, x0 + 1), x_hi + 1);
            int y = top + (hi > lo ? (hi - n->pitch) * (rows - 1) / (hi - lo) : rows / 2);
            p_fill(p, x0, y, x1 - x0, 1, ink);
        }
    }
}

/* An audio region's waveform: for each pixel column, the lowest and highest sample of the file under it (the channels merged), as a line about the middle of the
 * block; a thin line even where it is silent, so the region's extent is clear. Time goes through the tempo map, so a region drawn across a tempo change is true;
 * a looped region draws its pattern again for each repeat. Returns 1 if there was a file to draw. */
static int draw_part_wave(Pen *p, const Arrange *a, const Song *song, AudioFiles *files, const Part *part, Rect block, int view_w, uint32_t ink) {
    if (!files || !part->file[0]) return 0;
    const Wav *w = af_get(files, part->file);
    const Peaks *pk = af_peaks(files, part->file);
    if (!w || !pk) return 0;
    int x_lo = imax(block.x + 2, NAME_W + 1), x_hi = imin(rect_right(block) - 2, view_w - 1);
    int tall = block.h >= NOTES_MIN_BLOCK_H;                          /* a tall block keeps its top line for the name; a short one is all waveform, with the name on a tab */
    int area_top = tall ? block.y + 11 : block.y + 2, area_h = tall ? block.h - 11 - 3 : block.h - 4;
    int mid = area_top + area_h / 2, half = imax(1, (area_h - 1) / 2);
    double rate = (double)wav_rate(w), start_s = song_seconds_at(song, part->start);
    double off = (double)part->file_offset_us / 1e6;
    float clip_k = audio_clip_gain_of(part->gain);
    double loop_s = part_is_looped(part) ? song_seconds_at(song, part->start + part->loop_len) - start_s : 0;
    double end_s = song_seconds_at(song, part_end(part)) - start_s;
    for (int x = x_lo; x <= x_hi; x++) {
        double s0 = song_seconds_at(song, a->scroll_tick + (x - NAME_W) / PX_PER_TICK) - start_s;
        double s1 = song_seconds_at(song, a->scroll_tick + (x + 1 - NAME_W) / PX_PER_TICK) - start_s;
        if (s1 <= 0 || s0 >= end_s) continue;
        if (s0 < 0) s0 = 0;
        if (s1 > end_s) s1 = end_s;
        double span = s1 - s0;
        if (loop_s > 0) { s0 = fmod(s0, loop_s); s1 = s0 + span; }
        float mn = 0, mx = 0;
        peaks_columns(pk, w, (int64_t)llround((off + s0) * rate), span * rate > 1 ? span * rate : 1, 1, &mn, &mx);
        mn *= clip_k; mx *= clip_k;                                              /* the clip's own gain: what is drawn is what is played (held to the block, as the speakers would cut it) */
        if (mn < -1.0f) mn = -1.0f;
        if (mx > 1.0f) mx = 1.0f;
        int top = mid - (int)lroundf(mx * (float)half), bottom = mid - (int)lroundf(mn * (float)half);
        if (bottom < top) bottom = top;
        p_vline(p, x, top, bottom - top + 1, ink);
    }
    return 1;
}

/* -- automation (the envelope of an audio track's volume or pan over its row) -------------------------------------------------------------------------- */

#define AUTO_HIT 6                         /* pixels: a press this close to a point takes hold of it */

/* The envelope is drawn in the row's own height, a little in from the edges: volume from +6 dB at the top to off at the bottom, pan from right at the top to left at the bottom. */
/* An audio region's fades, as a line across the region: up from the bottom-left corner over the fade in (a curve for an equal-power one), down to the bottom-right over the fade out. */
static void draw_part_fades(Pen *p, const Arrange *a, const Song *song, const Part *part, Rect block, uint32_t ink) {
    for (int which = 0; which < 2; which++) {
        int us = which == 0 ? part->fade_in_us : part->fade_out_us, curve = which == 0 ? part->fade_in_curve : part->fade_out_curve;
        if (us <= 0) continue;
        double s0 = which == 0 ? song_seconds_at(song, part->start) : song_seconds_at(song, part_end(part));
        int len = which == 0 ? (int)lround(song_tick_at(song, s0 + us / 1e6)) - part->start : part_end(part) - (int)lround(song_tick_at(song, s0 - us / 1e6));
        int w = (int)lround(len * PX_PER_TICK), top = block.y + 2, bottom = rect_bottom(block) - 3;
        if (w < 2) continue;
        if (w > block.w - 4) w = block.w - 4;
        for (int k = 0; k <= w; k++) {
            double x = (double)k / (double)w;                                    /* how far along the fade: the level at that point */
            double level = mix_fade_shape(curve, (float)(which == 0 ? x : 1.0 - x));        /* (a fade out is the curve run backwards) */
            int px = which == 0 ? block.x + 2 + k : rect_right(block) - 3 - w + k;
            int py = bottom - (int)lround(level * (bottom - top));
            p_fill(p, px, py, 1, 1, WHITE);
            p_fill(p, px, py - 1, 1, 1, ink);
        }
    }
    (void)a;
}

/* The little square at the end of a selected audio region's fade in (which 0) or fade out (1): drag it along the region to set that fade. It sits at the top of the region, at where the fade ends
 * (a fade of nothing: at the corner). 7 pixels wide, so there is room to take hold of it. */
#define FADE_HANDLE 7
static Rect fade_handle(const Arrange *a, const Song *song, const Part *part, Rect block, int which) {
    int us = which == 0 ? part->fade_in_us : part->fade_out_us, w = 0;
    if (us > 0) {
        double s0 = which == 0 ? song_seconds_at(song, part->start) : song_seconds_at(song, part_end(part));
        int len = which == 0 ? (int)lround(song_tick_at(song, s0 + us / 1e6)) - part->start : part_end(part) - (int)lround(song_tick_at(song, s0 - us / 1e6));
        w = (int)lround(len * PX_PER_TICK);
        if (w > block.w - 4 - FADE_HANDLE) w = block.w - 4 - FADE_HANDLE;
        if (w < 0) w = 0;
    }
    int x = which == 0 ? block.x + 3 + w : rect_right(block) - 3 - FADE_HANDLE - w;
    return rect_make(x, block.y + 3, FADE_HANDLE, FADE_HANDLE);
}

static ArrangeEvent none_event(void);
static Rect auto_box(int row_y, int rh) { return rect_make(COL_NAME + 2, row_y + rh - 19, COL_CHN - COL_NAME - 8, 15); }    /* the parameter box under an audio track's name */
static int auto_top(const Arrange *a, int row_y) { (void)a; return row_y + 3; }
static int auto_span(const Arrange *a) { return imax(6, row_h(a) - 7); }
static int auto_y(const Arrange *a, int param, int row_y, double value) {
    double lo = param == AUTO_VOLUME ? -600.0 : -100.0, hi = param == AUTO_VOLUME ? 60.0 : 100.0;
    if (value < lo) value = lo;
    if (value > hi) value = hi;
    return auto_top(a, row_y) + (int)lround((hi - value) / (hi - lo) * auto_span(a));
}
static int auto_value_of_y(const Arrange *a, int param, int row_y, int y) {
    int lo = param == AUTO_VOLUME ? -600 : -100, hi = param == AUTO_VOLUME ? 60 : 100;
    double f = (double)(y - auto_top(a, row_y)) / (double)auto_span(a);
    return auto_clamp(param, hi - (int)lround(f * (hi - lo)));
}

/* -- the same for a MIDI track: the events of one controller (or bend, or pressure) in its parts, drawn as the steps they are (a controller holds its value until the next one) ----------- */

static int midi_y(const Arrange *a, Lane lane, int row_y, int value) {
    int hi = lane_max(lane);
    if (value < 0) value = 0;
    if (value > hi) value = hi;
    return auto_top(a, row_y) + (int)lround((double)(hi - value) / hi * auto_span(a));
}
static int midi_value_of_y(const Arrange *a, Lane lane, int row_y, int y) {
    int hi = lane_max(lane);
    double f = (double)(y - auto_top(a, row_y)) / (double)auto_span(a);
    int v = hi - (int)lround(f * hi);
    return v < 0 ? 0 : v > hi ? hi : v;
}

static void draw_midi_envelope(Arrange *a, Pen *p, const Track *t, int track, int ry, int view_w) {
    Lane lane = lane_auto(t->midi_lane);
    for (int j = 0; j < t->nparts; j++) {
        const Part *part = &t->parts[j];
        int right = x_of(a, part_end(part));
        if (right < NAME_W || x_of(a, part->start) > view_w) continue;
        int px = -1, py = 0;
        for (int k = 0; k < part->nevents; k++) {
            const Event *e = &part->events[k];
            if (!lane_matches(lane, e) || e->tick < 0 || e->tick > part->length) continue;
            int x = x_of(a, part->start + e->tick), y = midi_y(a, lane, ry, lane_value(e));
            if (px >= 0) {                                                     /* the level held to here, then the jump */
                p_hline(p, px, py - 1, x - px + 1, WHITE);
                p_hline(p, px, py, x - px + 1, BLACK);
                p_vline(p, x, imin(py, y) - 1, abs(y - py) + 3, WHITE);
                p_vline(p, x, imin(py, y), abs(y - py) + 1, BLACK);
            }
            px = x; py = y;
        }
        if (px >= 0 && right > px) { p_hline(p, px, py - 1, right - px, WHITE); p_hline(p, px, py, right - px, BLACK); }        /* the last one holds to the end of the part */
        for (int k = 0; k < part->nevents; k++) {
            const Event *e = &part->events[k];
            if (!lane_matches(lane, e) || e->tick < 0 || e->tick > part->length) continue;
            int x = x_of(a, part->start + e->tick), y = midi_y(a, lane, ry, lane_value(e));
            if (x < NAME_W - 3 || x > view_w + 3) continue;
            int chosen = (a->drag == DRAG_AUTO && a->auto_track == track && a->auto_part == j && a->auto_tick == e->tick) ||
                         (a->drag != DRAG_AUTO && a->auto_sel_track == track && a->auto_sel_part == j && a->auto_sel_tick == e->tick);
            Rect box = rect_make(x - 2, y - 2, 5, 5);
            p_fillr(p, box, chosen ? BLACK : WHITE);
            p_frame(p, box, BLACK);
        }
    }
}

/* A press on a MIDI track's row in the automation view: on an event of the shown controller (take hold of it; twice, delete it), or inside a part (make one there and carry on dragging it). */
static ArrangeEvent midi_press(Arrange *a, const Song *song, int track, int row, const Layout *l, int lx, int ly) {
    const Track *t = &song->tracks[track];
    Lane lane = lane_auto(t->midi_lane);
    int ry = l->rows.y + row * row_h(a);
    for (int j = 0; j < t->nparts; j++) {
        const Part *part = &t->parts[j];
        for (int k = 0; k < part->nevents; k++) {
            const Event *e = &part->events[k];
            if (!lane_matches(lane, e) || e->tick < 0 || e->tick > part->length) continue;
            int x = x_of(a, part->start + e->tick), y = midi_y(a, lane, ry, lane_value(e));
            if (abs(x - lx) > AUTO_HIT || abs(y - ly) > AUTO_HIT) continue;
            double now = clock_now();
            int again = a->last_auto_track == track && a->last_auto_tick == part->start + e->tick && now - a->last_auto_time < 0.4;
            a->last_auto_track = again ? -1 : track;
            a->last_auto_tick = part->start + e->tick;
            a->last_auto_time = now;
            a->auto_sel_track = track; a->auto_sel_part = j; a->auto_sel_tick = e->tick;
            if (again) {
                a->auto_edit.op = 2; a->auto_edit.param = t->midi_lane; a->auto_edit.part = j; a->auto_edit.first = 1; a->auto_edit.from = e->tick;
                a->auto_sel_track = -1;
                return (ArrangeEvent){AR_AUTO_EDIT, track, 0, 0, 0};
            }
            a->drag = DRAG_AUTO;
            a->drag_moved = 0;
            a->auto_track = track; a->auto_part = j; a->auto_tick = e->tick; a->auto_value = lane_value(e);
            a->auto_pushed = 0;
            a->press_x = lx + a->content.x;
            a->press_y = ly + a->content.y;
            return none_event();
        }
    }
    int at = imax(0, snap_to(tick_of(a, lx), snap_of(a, song)));
    for (int j = 0; j < t->nparts; j++) {
        const Part *part = &t->parts[j];
        if (at < part->start || at > part_end(part)) continue;
        int tick = at - part->start, value = midi_value_of_y(a, lane, ry, ly);
        if (lane_find(part, lane, tick, 0) >= 0) return none_event();          /* (one there already: grab it, do not stack) */
        a->auto_edit.op = 0; a->auto_edit.param = t->midi_lane; a->auto_edit.part = j; a->auto_edit.first = 1; a->auto_edit.to = tick; a->auto_edit.value = value;
        a->drag = DRAG_AUTO;
        a->drag_moved = 1;
        a->auto_track = track; a->auto_part = j; a->auto_tick = tick; a->auto_value = value;
        a->auto_pushed = 1;
        a->auto_sel_track = track; a->auto_sel_part = j; a->auto_sel_tick = tick;
        a->last_auto_track = -1;
        return (ArrangeEvent){AR_AUTO_EDIT, track, 0, 0, 0};
    }
    return none_event();
}

/* The pointer moves while a MIDI event is held: between its neighbours' ticks and inside its part. */
static ArrangeEvent midi_drag(Arrange *a, const Song *song, int lx, int ly) {
    const Track *t = &song->tracks[a->auto_track];
    if (a->auto_part < 0 || a->auto_part >= t->nparts) return none_event();
    const Part *part = &t->parts[a->auto_part];
    Lane lane = lane_auto(t->midi_lane);
    if (lane_find(part, lane, a->auto_tick, 0) < 0) return none_event();
    int lo = 0, hi = part->length;
    for (int k = 0; k < part->nevents; k++) {                                     /* the neighbours: the nearest events of the lane either side */
        if (!lane_matches(lane, &part->events[k])) continue;
        int tk = part->events[k].tick;
        if (tk < a->auto_tick && tk + 1 > lo) lo = tk + 1;
        if (tk > a->auto_tick && tk - 1 < hi) hi = tk - 1;
    }
    Layout l = layout(a, a->content.w, a->content.h);
    int row = arrange_row_of_track(a, a->auto_track) - a->first_track, ry = l.rows.y + row * row_h(a);
    int tick = snap_to(tick_of(a, lx), snap_of(a, song)) - part->start;
    if (tick < lo) tick = lo;
    if (tick > hi) tick = hi;
    int value = midi_value_of_y(a, lane, ry, ly);
    if (tick == a->auto_tick && value == a->auto_value) return none_event();
    a->auto_edit.op = 1; a->auto_edit.param = t->midi_lane; a->auto_edit.part = a->auto_part; a->auto_edit.first = !a->auto_pushed;
    a->auto_edit.from = a->auto_tick; a->auto_edit.to = tick; a->auto_edit.value = value;
    a->auto_pushed = 1;
    a->drag_moved = 1;
    a->auto_tick = tick;
    a->auto_value = value;
    a->auto_sel_track = a->auto_track; a->auto_sel_part = a->auto_part; a->auto_sel_tick = tick;
    return (ArrangeEvent){AR_AUTO_EDIT, a->auto_track, 0, 0, 0};
}

static void draw_auto_envelopes(Arrange *a, const ArrangeView *v, Pen *p, const Layout *l, int view_w) {
    if (!a->auto_view) return;
    const Song *song = v->song;
    Fb *fb = p->fb;
    fb_set_clip(fb, rect_make(p->ox + NAME_W + 1, p->oy + l->rows.y, view_w - NAME_W - 1, l->rows.h));
    for (int row = 0; row < a->visible_rows; row++) {
        if (a->first_track + row >= a->nvis) break;
        int i = arrange_track_of_row(a, a->first_track + row);
        const Track *t = &song->tracks[i];
        if (!t->audio) {
            if (!t->folder && row_h(a) >= 32) draw_midi_envelope(a, p, t, i, l->rows.y + row * row_h(a), view_w);
            continue;
        }
        int ry = l->rows.y + row * row_h(a), param = t->auto_param, n = t->nautom[param];
        const AutoPoint *pts = t->autom[param];
        double stat = param == AUTO_VOLUME ? t->volume : t->pan;
        int prev = -1;
        for (int x = NAME_W + 1; x < view_w; x++) {
            double value = n ? auto_value_curve(pts, n, a->scroll_tick + (x - NAME_W) / PX_PER_TICK, stat, t->auto_smooth) : stat;
            int y = auto_y(a, param, ry, value);
            if (n == 0) { if ((x & 3) < 2) { pen_pixel(p, x, y - 1, WHITE); pen_pixel(p, x, y + 1, WHITE); pen_pixel(p, x, y, BLACK); } continue; }       /* not automated: the fader's own level, dotted */
            int y0 = prev < 0 ? y : prev;
            int top = imin(y0, y), len = abs(y - y0) + 1;
            p_vline(p, x, top - 1, len + 2, WHITE);                                    /* a white edge, so that it shows on a region as well as on the grid */
            p_vline(p, x, top, len, BLACK);
            prev = y;
        }
        for (int k = 0; k < n; k++) {
            int x = x_of(a, pts[k].tick), y = auto_y(a, param, ry, pts[k].value);
            if (x < NAME_W - 3 || x > view_w + 3) continue;
            int chosen = (a->drag == DRAG_AUTO && a->auto_track == i && a->auto_tick == pts[k].tick) || (a->drag != DRAG_AUTO && a->auto_sel_track == i && a->auto_sel_tick == pts[k].tick);
            Rect box = rect_make(x - 2, y - 2, 5, 5);
            p_fillr(p, box, chosen ? BLACK : WHITE);
            p_frame(p, box, BLACK);
        }
    }
    fb_set_clip(fb, a->content);
}

/* A press on an audio track's row while the automation view is on: on a point (take hold of it; twice, delete it) or on empty row (make a point there and carry on dragging it). */
static ArrangeEvent auto_press(Arrange *a, const Song *song, int track, int row, const Layout *l, int lx, int ly) {
    const Track *t = &song->tracks[track];
    int param = t->auto_param, ry = l->rows.y + row * row_h(a), n = t->nautom[param];
    for (int k = 0; k < n; k++) {
        int x = x_of(a, t->autom[param][k].tick), y = auto_y(a, param, ry, t->autom[param][k].value);
        if (abs(x - lx) > AUTO_HIT || abs(y - ly) > AUTO_HIT) continue;
        double now = clock_now();
        int again = a->last_auto_track == track && a->last_auto_tick == t->autom[param][k].tick && now - a->last_auto_time < 0.4;
        a->last_auto_track = again ? -1 : track;
        a->last_auto_tick = t->autom[param][k].tick;
        a->last_auto_time = now;
        a->auto_sel_track = track;
        a->auto_sel_tick = t->autom[param][k].tick;
        if (again) {
            a->auto_edit.op = 2; a->auto_edit.param = param; a->auto_edit.first = 1; a->auto_edit.from = t->autom[param][k].tick;
            a->auto_sel_track = -1;
            return (ArrangeEvent){AR_AUTO_EDIT, track, 0, 0, 0};
        }
        a->drag = DRAG_AUTO;
        a->drag_moved = 0;
        a->auto_track = track;
        a->auto_tick = t->autom[param][k].tick;
        a->auto_value = t->autom[param][k].value;
        a->auto_pushed = 0;
        a->press_x = lx + a->content.x;
        a->press_y = ly + a->content.y;
        return none_event();
    }
    int tick = imax(0, snap_to(tick_of(a, lx), snap_of(a, song))), value = auto_value_of_y(a, param, ry, ly);
    a->auto_edit.op = 0; a->auto_edit.param = param; a->auto_edit.first = 1; a->auto_edit.to = tick; a->auto_edit.value = value;
    a->drag = DRAG_AUTO;                                                          /* the point is made now, and dragging goes on with it */
    a->drag_moved = 1;
    a->auto_track = track;
    a->auto_tick = tick;
    a->auto_value = value;
    a->auto_pushed = 1;
    a->auto_sel_track = track;
    a->auto_sel_tick = tick;
    a->last_auto_track = -1;
    return (ArrangeEvent){AR_AUTO_EDIT, track, 0, 0, 0};
}

/* The pointer moves while a point is held: where it would be now (the tick to the Snap setting, between its neighbours; the value from the height), sent as a move if it changed. */
static ArrangeEvent auto_drag(Arrange *a, const Song *song, int lx, int ly) {
    if (a->auto_track < 0 || a->auto_track >= song->ntracks) return none_event();
    const Track *t = &song->tracks[a->auto_track];
    if (!t->audio) return midi_drag(a, song, lx, ly);
    int param = t->auto_param, n = t->nautom[param], at = -1;
    for (int k = 0; k < n; k++) if (t->autom[param][k].tick == a->auto_tick) at = k;
    if (at < 0) return none_event();
    Layout l = layout(a, a->content.w, a->content.h);
    int row = arrange_row_of_track(a, a->auto_track) - a->first_track, ry = l.rows.y + row * row_h(a);
    int tick = imax(0, snap_to(tick_of(a, lx), snap_of(a, song)));
    if (at > 0 && tick <= t->autom[param][at - 1].tick) tick = t->autom[param][at - 1].tick + 1;                  /* between its neighbours: points do not pass each other */
    if (at + 1 < n && tick >= t->autom[param][at + 1].tick) tick = t->autom[param][at + 1].tick - 1;
    if (tick < 0) tick = 0;
    int value = auto_value_of_y(a, param, ry, ly);
    if (tick == a->auto_tick && value == a->auto_value) return none_event();
    a->auto_edit.op = 1; a->auto_edit.param = param; a->auto_edit.first = !a->auto_pushed; a->auto_edit.from = a->auto_tick; a->auto_edit.to = tick; a->auto_edit.value = value;
    a->auto_pushed = 1;
    a->drag_moved = 1;
    a->auto_tick = tick;
    a->auto_value = value;
    a->auto_sel_track = a->auto_track;
    a->auto_sel_tick = tick;
    return (ArrangeEvent){AR_AUTO_EDIT, a->auto_track, 0, 0, 0};
}

/* -- the tempo lane ---------------------------------------------------------------------------------------------------------- */

/* The tempo range the lane spans: 60 to 200 unless the song goes outside that, in steps of ten, never past what a tempo can be. */
static void lane_range(const Song *s, double *lo, double *hi) {
    double mn = 1e9, mx = 0;
    for (int i = 0; i < s->ntempos; i++) { if (s->tempos[i].bpm < mn) mn = s->tempos[i].bpm; if (s->tempos[i].bpm > mx) mx = s->tempos[i].bpm; }
    if (s->ntempos == 0) { mn = mx = DEFAULT_BPM; }
    *lo = mn < 70 ? floor((mn - 10) / 10) * 10 : 60;
    *hi = mx > 190 ? ceil((mx + 10) / 10) * 10 : 200;
    if (*lo < 10) *lo = 10;
    if (*hi > 310) *hi = 310;
    if (*hi - *lo < 40) *hi = *lo + 40;
}
static int lane_y(const Rect *lane, double lo, double hi, double bpm) {
    int top = lane->y + 12, span = lane->h - 20;
    return top + (int)lround((hi - bpm) / (hi - lo) * span);
}
static double lane_bpm(const Rect *lane, double lo, double hi, int ly) {            /* whole beats a minute, held to what a tempo can be */
    int top = lane->y + 12, span = lane->h - 20;
    double bpm = hi - (double)(ly - top) / span * (hi - lo);
    bpm = floor(bpm + 0.5);
    return bpm < 20 ? 20 : bpm > 300 ? 300 : bpm;
}

typedef struct { int tick, src; double bpm; int ramp; } LanePoint;

/* The tempo changes as the lane shows them: the song's, with the one being dragged where it is being dragged to. */
static int lane_points(const Arrange *a, const Song *s, LanePoint **out) {
    int n = s->ntempos, k = 0;
    LanePoint *pts = malloc((size_t)(n + 2) * sizeof *pts);
    if (!pts) { *out = NULL; return 0; }
    for (int i = 0; i < n; i++) {
        if (a->drag == DRAG_TEMPO && a->tpt_index == i) continue;
        pts[k++] = (LanePoint){s->tempos[i].tick, i, s->tempos[i].bpm, s->tempos[i].ramp};
    }
    if (a->drag == DRAG_TEMPO) {
        LanePoint moving = {a->tpt_tick, a->tpt_index, a->tpt_bpm, a->tpt_index >= 0 && a->tpt_index < n ? s->tempos[a->tpt_index].ramp : 0};
        int at = k;
        while (at > 0 && pts[at - 1].tick > moving.tick) at--;
        memmove(&pts[at + 1], &pts[at], (size_t)(k - at) * sizeof *pts);
        pts[at] = moving;
        k++;
    }
    *out = pts;
    return k;
}

/* The Signature lane under the tempo lane: a block for each stretch of one time signature, tagged with it; the tag is clicked to choose the change (Delete takes it)
 * and double-clicked to edit it, and a double-click anywhere else makes a change at that bar. */
static void draw_sig_lane(Arrange *a, const ArrangeView *v, Pen *p, const Layout *l, int view_w) {
    const Song *s = v->song;
    Rect lane = l->sig;
    p_fill(p, 0, lane.y, view_w, lane.h, WHITE);
    p_fill(p, 0, lane.y, NAME_W, lane.h + SCROLL_W, FACE);                     /* the label runs on down beside the horizontal scroll bar, not the track list's columns */
    p_hline(p, 0, lane.y, view_w, BLACK);
    p_vline(p, NAME_W, lane.y, lane.h + SCROLL_W, BLACK);
    disclosure(p, 4, lane.y + 4, !a->sig_collapsed, BLACK);
    a->lane_toggle[1] = rect_make(p->ox, p->oy + lane.y, NAME_W, LANE_STRIP_H);
    p_text(p, 18, lane.y + (a->sig_collapsed ? 1 : 2), "Signature", BLACK, 1);
    if (a->sig_collapsed) { a->nsig_rects = 0; pen_tip(p, rect_make(0, lane.y, NAME_W, lane.h), tip_text(TIP_LANE_ARROW)); return; }
    pen_tip(p, rect_make(0, lane.y, NAME_W, LANE_STRIP_H), tip_text(TIP_LANE_ARROW));
    pen_tip(p, rect_make(NAME_W + 1, lane.y, view_w - NAME_W - 1, lane.h), tip_text(TIP_SIG_LANE));
    if (a->sig_sel >= s->nsigs) a->sig_sel = -1;
    Fb *fb = p->fb;
    int left = NAME_W + 1;
    fb_set_clip(fb, rect_make(p->ox + left, p->oy + lane.y, view_w - left, lane.h));
    a->nsig_rects = 0;
    int blocks = s->nsigs > 0 ? s->nsigs : 1;                                  /* a song with none is in 4/4 from the first bar, which is a block that is not a change yet */
    for (int i = 0; i < blocks && a->nsig_rects < 64; i++) {
        int bar = s->nsigs > 0 ? s->sigs[i].bar : 0, num = s->nsigs > 0 ? s->sigs[i].num : 4, den = s->nsigs > 0 ? s->sigs[i].den : 4;
        int x = x_of(a, song_bar_start(s, bar));
        int next = i + 1 < s->nsigs ? x_of(a, song_bar_start(s, s->sigs[i + 1].bar)) : view_w;
        if (next < left || x >= view_w) continue;
        if (x >= left) p_vline(p, x, lane.y + 1, lane.h - 1, BLACK);
        char tag[12];
        snprintf(tag, sizeof tag, "%d/%d", num, den);
        int tw = text_width(tag, 1) + 6, tx = imax(x, left - 1) + 2;
        int chosen = s->nsigs > 0 && i == a->sig_sel;
        Rect box = rect_make(tx, lane.y + 2, imin(tw, imax(0, next - tx - 1)), lane.h - 4);
        if (box.w > 6) {
            p_fillr(p, box, chosen ? BLACK : WHITE);
            p_frame(p, box, BLACK);
            p_text(p, box.x + 3, box.y + 1, tag, chosen ? WHITE : BLACK, 1);
            a->sig_rect[a->nsig_rects] = rect_make(p->ox + box.x, p->oy + box.y, box.w, box.h);
            a->sig_index[a->nsig_rects++] = s->nsigs > 0 ? i : -1;
        }
    }
    if (a->drag == DRAG_SIG && a->drag_moved && a->sig_drag_index < s->nsigs) {                     /* the tag being dragged: where it would land, as a dotted line and an outline */
        int x = x_of(a, song_bar_start(s, a->sig_drag_bar));
        if (x >= left && x < view_w) {
            for (int y = lane.y + 1; y < lane.y + lane.h; y += 2) pen_pixel(p, x, y, BLACK);
            char tag[12];
            snprintf(tag, sizeof tag, "%d/%d", s->sigs[a->sig_drag_index].num, s->sigs[a->sig_drag_index].den);
            Rect box = rect_make(x + 2, lane.y + 2, text_width(tag, 1) + 6, lane.h - 4);
            p_fillr(p, box, WHITE);
            p_frame(p, box, BLACK);
            p_text(p, box.x + 3, box.y + 1, tag, BLACK, 1);
        }
    }
    fb_set_clip(fb, rect_make(p->ox, p->oy + lane.y, view_w, lane.h + SCROLL_W));
}

static void draw_tempo_lane(Arrange *a, const ArrangeView *v, Pen *p, const Layout *l, int view_w) {
    const Song *s = v->song;
    Rect lane = l->lane;
    lane_range(s, &a->tl_lo, &a->tl_hi);
    double lo = a->tl_lo, hi = a->tl_hi;
    for (int k = a->ntsel - 1; k >= 0; k--) if (a->tsel[k] >= s->ntempos) { a->tsel[k] = a->tsel[--a->ntsel]; }       /* a change that is gone */
    tsel_sync(a);
    p_fill(p, 0, lane.y, view_w, lane.h, WHITE);
    p_fill(p, 0, lane.y, NAME_W, lane.h, FACE);
    p_hline(p, 0, lane.y, view_w, BLACK);
    p_vline(p, NAME_W, lane.y, lane.h, BLACK);
    disclosure(p, 4, lane.y + 4, !a->tempo_collapsed, BLACK);                      /* the arrow that folds the lane away */
    a->lane_toggle[0] = rect_make(p->ox, p->oy + lane.y, NAME_W, LANE_STRIP_H);
    pen_tip(p, rect_make(0, lane.y, NAME_W, LANE_STRIP_H), tip_text(TIP_LANE_ARROW));
    int ppt_now = (int)(v->playhead < 0 ? 0 : v->playhead);
    char now[16];
    snprintf(now, sizeof now, "%.2f", song_bpm_at(s, ppt_now));
    if (a->tempo_collapsed) {                                                   /* folded: the name, and the tempo where the song is */
        p_text(p, 18, lane.y + 1, "Tempo", BLACK, 1);
        pen_text_small(p, NAME_W + 6, lane.y + 3, now, BLACK);
        return;
    }
    p_text(p, 18, lane.y + 3, "Tempo", BLACK, 1);
    char range[24];
    snprintf(range, sizeof range, "%d - %d", (int)lo, (int)hi);
    pen_text_small(p, 6, lane.y + 22, range, BLACK);
    pen_text_small(p, 6, lane.y + 34, now, BLACK);
    pen_tip(p, rect_make(0, lane.y + LANE_STRIP_H, NAME_W, lane.h - LANE_STRIP_H), tip_text(TIP_TEMPO_LANE));
    pen_tip(p, rect_make(NAME_W + 1, lane.y, view_w - NAME_W - 1, lane.h), tip_text(TIP_TEMPO_LANE));

    Fb *fb = p->fb;
    Rect keep = rect_make(p->ox + NAME_W + 1, p->oy + lane.y, view_w - NAME_W - 1, lane.h);
    fb_set_clip(fb, keep);
    int left = NAME_W + 1;
    for (int g = 1; g < 4; g++) {                                               /* three faint guide lines across */
        int gy = lane.y + 12 + (lane.h - 20) * g / 4;
        for (int x = left; x < view_w; x += 4) pen_pixel(p, x, gy, FACE);
    }
    LanePoint *pts;
    int n = lane_points(a, s, &pts);
    for (int i = 0; i < n; i++) {
        int x0 = x_of(a, pts[i].tick), x1 = i + 1 < n ? x_of(a, pts[i + 1].tick) : view_w, y = lane_y(&lane, lo, hi, pts[i].bpm);
        int from = imax(x0, left), to = imin(x1, view_w);
        if (i + 1 < n && pts[i].ramp && x1 > x0) {                              /* a change that glides to the next: a sloped line */
            int y2 = lane_y(&lane, lo, hi, pts[i + 1].bpm);
            for (int x = from; x < to; x++) {
                int ya = y + (int)lround((double)(y2 - y) * (x - x0) / (x1 - x0)), yb = y + (int)lround((double)(y2 - y) * (x + 1 - x0) / (x1 - x0));
                p_vline(p, x, imin(ya, yb), abs(yb - ya) + 2, BLACK);
            }
            continue;
        }
        if (to > from) { p_hline(p, from, y, to - from, BLACK); p_hline(p, from, y + 1, to - from, BLACK); }
        if (i + 1 < n && x1 >= left && x1 < view_w) {
            int y2 = lane_y(&lane, lo, hi, pts[i + 1].bpm);
            p_vline(p, x1, imin(y, y2), abs(y2 - y) + 2, BLACK);
        }
    }
    for (int i = 0; i < n; i++) {
        int x = x_of(a, pts[i].tick), y = lane_y(&lane, lo, hi, pts[i].bpm);
        if (x < left - 3 || x > view_w + 3) continue;
        int chosen = a->drag == DRAG_TEMPO ? pts[i].src == a->tpt_index : tsel_has(a, pts[i].src);
        Rect box = rect_make(x - 3, y - 3, 7, 7);
        p_fillr(p, box, chosen ? WHITE : BLACK);
        p_frame(p, box, BLACK);
        if (chosen && (a->drag == DRAG_TEMPO || a->ntsel == 1)) {              /* the tempo of the chosen change, above it */
            char t[16];
            snprintf(t, sizeof t, "%.2f", pts[i].bpm);
            int tw = text_width(t, 1) + 6, tx = imax(left, imin(x - tw / 2, view_w - tw - 1)), ty = y - 17 < lane.y + 1 ? y + 6 : y - 17;
            p_fillr(p, rect_make(tx, ty, tw, 13), WHITE);
            p_frame(p, rect_make(tx, ty, tw, 13), BLACK);
            p_text(p, tx + 3, ty + 2, t, BLACK, 1);
        }
    }
    for (int i = 0; i + 1 < n; i++) {                                           /* the corner where a line meets the jump to the next change: click it to make it glide (or jump again) */
        int x = x_of(a, pts[i + 1].tick), y = lane_y(&lane, lo, hi, pts[i].bpm);
        if (x < left - 3 || x > view_w + 3 || a->drag == DRAG_TEMPO) continue;
        Rect corner = rect_make(x - 2, y - 2, 5, 5);
        p_fillr(p, corner, pts[i].ramp ? BLACK : WHITE);
        p_frame(p, corner, BLACK);
    }
    if (a->drag == DRAG_TBAND && a->tband.w > 0 && a->tband.h > 0) p_frame(p, rect_make(a->tband.x, a->tband.y, a->tband.w, a->tband.h), BLACK);
    free(pts);
}

/* One value in the pane: a white box with the text in it, cut to fit. */
#define PANE_H 15                      /* a row of the Track Info pane: its text is in the small face, which is shorter and narrower, so more of a name or a port fits */

static void pane_label(Pen *p, int x, int row_y, const char *text) { pen_text_small(p, x, row_y + (PANE_H - 7) / 2, text, BLACK); }

static void pane_box(Pen *p, Rect r, const char *text, int field_id, Arrange *a, int combo) {
    p_fillr(p, r, WHITE);
    p_frame(p, r, BLACK);
    if (combo) for (int k = 0; k < 3; k++) p_hline(p, r.x + r.w - 12 + k, r.y + r.h / 2 - 1 + k, 7 - 2 * k, BLACK);   /* a small arrow: this opens a list */
    char shown[96];
    snprintf(shown, sizeof shown, "%s", text);
    shown[text_fit_small(shown, r.w - (combo ? 18 : 8))] = 0;
    pen_text_small(p, r.x + 4, r.y + (r.h - 7) / 2, shown, BLACK);
    a->pane_field[field_id] = rect_make(p->ox + r.x, p->oy + r.y, r.w, r.h);
}

/* -- the audio track's pane: a pan knob above a volume fader ------------------------------------------------------------------ */

#define VOL_MIN -600                  /* tenths of a dB; the bottom of the fader is "off" */
#define VOL_MAX 60
#define KNOB_R 13
#define THUMB_W 17
#define THUMB_H 7

static int fader_y(int top, int bottom, int tenths) {              /* the centre of the thumb, for a volume */
    if (tenths < VOL_MIN) tenths = VOL_MIN;
    if (tenths > VOL_MAX) tenths = VOL_MAX;
    return top + (int)lround(fader_frac(tenths) * (bottom - top));                    /* (0 dB at the height of a MIDI fader's 100: see faderscale.h) */
}
static int fader_value(int top, int bottom, int y) {               /* and the volume for a thumb centre */
    if (bottom <= top) return 0;
    double f = (double)(y - top) / (bottom - top);
    int v = fader_tenths_at(f);
    return v < VOL_MIN ? VOL_MIN : v > VOL_MAX ? VOL_MAX : v;
}

static void volume_text(int tenths, char *out, size_t size) {
    if (tenths <= VOL_MIN) snprintf(out, size, "-inf dB");
    else snprintf(out, size, "%+.1f dB", tenths / 10.0);
}

static void pan_text(int pan, char *out, size_t size) {
    if (pan == 0) snprintf(out, size, "C");
    else snprintf(out, size, "%c%d", pan < 0 ? 'L' : 'R', pan < 0 ? -pan : pan);
}

/* A circle outline of radius r (midpoint algorithm) filled white inside. */
static void knob_disc(Pen *p, int cx, int cy, int r) {
    for (int dy = -r; dy <= r; dy++) {
        int dx = (int)lround(sqrt((double)(r * r - dy * dy)));
        p_hline(p, cx - dx, cy + dy, 2 * dx + 1, WHITE);
    }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        static const int sx[8] = {1, 1, -1, -1, 1, 1, -1, -1}, sy[8] = {1, -1, 1, -1, 1, -1, 1, -1};
        for (int k = 0; k < 8; k++) {
            int ox = k < 4 ? x : y, oy = k < 4 ? y : x;
            pen_pixel(p, cx + sx[k] * ox, cy + sy[k] * oy, BLACK);
        }
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

/* -- the level meter beside the fader ----------------------------------------------------------------------------------------- */

#define METER_FLOOR -60.0f
#define METER_FALL 30.0f              /* dB a second the bar falls at */
#define METER_HOLD_S 1.2              /* how long a peak is held before it falls too */
#define METER_CLIP_S 3.0              /* how long the clip lamp stays lit after a sample at or past full scale */

static float to_db(float peak) { return peak > 1e-6f ? 20.0f * log10f(peak) : -120.0f; }

/* Bring the meter's state up to the peaks since the last draw. A different track starts it over. */
static void meter_update(Arrange *a, const ArrangeView *v, int track) {
    a->meter_seen = 1;
    double now = clock_now();
    float dt = a->meter_last > 0 ? (float)(now - a->meter_last) : 0.0f;
    if (dt > 0.25f) dt = 0.25f;
    a->meter_last = now;
    if (a->meter_for != track) {
        a->meter_for = track;
        for (int c = 0; c < 2; c++) { a->meter_db[c] = a->meter_hold[c] = -120.0f; a->meter_hold_at[c] = a->meter_clip_at[c] = 0; }
        return;                                                                   /* (what the engine had saved up for it is not shown) */
    }
    float peak[2] = {v->meter_track == track ? v->meter_l : 0.0f, v->meter_track == track ? v->meter_r : 0.0f};
    for (int c = 0; c < 2; c++) {
        float db = to_db(peak[c]);
        a->meter_db[c] = db > a->meter_db[c] ? db : a->meter_db[c] - METER_FALL * dt;
        if (a->meter_db[c] < -120.0f) a->meter_db[c] = -120.0f;
        if (db >= a->meter_hold[c]) { a->meter_hold[c] = db; a->meter_hold_at[c] = now; }
        else if (now - a->meter_hold_at[c] > METER_HOLD_S) {
            a->meter_hold[c] -= METER_FALL * dt;
            if (a->meter_hold[c] < a->meter_db[c]) a->meter_hold[c] = a->meter_db[c];
        }
        if (peak[c] >= 1.0f) a->meter_clip_at[c] = now;
    }
}

int arrange_meter_moving(const Arrange *a) {
    return a->meter_for >= 0 && (a->meter_db[0] > METER_FLOOR || a->meter_db[1] > METER_FLOOR || a->meter_hold[0] > METER_FLOOR || a->meter_hold[1] > METER_FLOOR ||
                                 (a->meter_clip_at[0] > 0 && clock_now() - a->meter_clip_at[0] < METER_CLIP_S) || (a->meter_clip_at[1] > 0 && clock_now() - a->meter_clip_at[1] < METER_CLIP_S));
}

/* One bar of the meter, as a ladder of little blocks from the bottom of the fader up: the ones below the level are black, a block at the held peak too; a lamp above it for a clip. */
static void meter_bar(Pen *p, int x, int w, int top, int bottom, float db, float hold, int clipped) {
    int level_y = fader_y(top, bottom, db <= METER_FLOOR ? VOL_MIN : (int)lroundf(db * 10.0f));
    int hold_y = fader_y(top, bottom, hold <= METER_FLOOR ? VOL_MIN : (int)lroundf(hold * 10.0f));
    for (int sy = bottom; sy >= top; sy -= 4) {
        Rect seg = rect_make(x, sy - 2, w, 3);
        int lit = db > METER_FLOOR && level_y <= sy, held = hold > METER_FLOOR && abs(hold_y - sy) <= 1;
        p_fillr(p, seg, lit || held ? BLACK : WHITE);
        if (!lit && !held) p_frame(p, seg, BLACK);
    }
    Rect lamp = rect_make(x, top - 7, w, 4);
    p_fillr(p, lamp, clipped ? BLACK : WHITE);
    p_frame(p, lamp, BLACK);
}

/* The duck as the pane shows it: what it follows, and how far it dips ("Off" when it follows nothing). */
static void duck_text(const Track *t, const Song *song, char *text, size_t size) {
    const DuckSettings *dk = &t->duck;
    if (dk->source == DUCK_GRID && dk->grid >= 0 && dk->grid < DUCK_GRIDS) snprintf(text, size, "%d%%  %s", dk->amount, duck_grid_name(dk->grid));
    else if (dk->source == DUCK_TRACK && dk->track >= 0 && dk->track < song->ntracks) snprintf(text, size, "%d%% < %s", dk->amount, song->tracks[dk->track].name);
    else snprintf(text, size, "Off");
}

/* What an audio track's In or Out box says: None, Default, or the channel (a mono track) or pair (a stereo one) picked. */
static void audio_io_text(const Track *t, int none, int pick, const char *what, char *text, size_t size) {
    if (none) snprintf(text, size, "None");
    else if (pick <= 0) snprintf(text, size, "Default");
    else if (t->audio_mono) snprintf(text, size, "%s %d", what, pick);
    else snprintf(text, size, "%ss %d-%d", what, 2 * pick - 1, 2 * pick);
}

/* Mute and Solo for every kind of track: two small buttons under the fader and its reading, black while on. They are the track's own flags (the M box in the list, Solo Track in the menu). */
#define MS_ROW 20
static void draw_mute_solo(Arrange *a, Pen *p, Rect r, const Track *t) {
    int fw = r.w - 11, w = (fw - 4) / 2, y = r.h - MS_ROW + 2;
    for (int i = 0; i < 2; i++) {
        int on = i == 0 ? t->mute : t->solo;
        Rect b = rect_make(5 + i * (w + 4), y, w, PANE_H);
        p_fillr(p, b, on ? BLACK : WHITE);
        p_frame(p, b, BLACK);
        const char *label = i == 0 ? "Mute" : "Solo";
        pen_text_small(p, b.x + (b.w - text_width_small(label)) / 2, b.y + (b.h - 7) / 2, label, on ? WHITE : BLACK);
        a->pane_field[i == 0 ? PANE_MUTE : PANE_SOLO] = rect_make(p->ox + b.x, p->oy + b.y, b.w, b.h);
        pen_tip(p, b, tip_text(i == 0 ? TIP_PANE_MUTE : TIP_PANE_SOLO));
    }
}

/* The selected region's name, as the Track Info pane's "Region" row: click it to rename it ("--" with none selected). It is the first selected part, of any track. */
static void draw_region_row(Arrange *a, const ArrangeView *v, Pen *p, int x, int y, int bx, int fw, int lw) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = arrange_selection(a, v->song, refs, ARR_MAX_SEL + 1);
    const char *name = n > 0 ? v->song->tracks[refs[0].track].parts[refs[0].part].name : "--";
    pane_label(p, x, y, "Region");
    pane_box(p, rect_make(bx, y, fw - lw, PANE_H), name, PANE_REGION, a, 0);
    if (n == 0) a->pane_field[PANE_REGION] = rect_make(0, 0, 0, 0);               /* (nothing to rename: not a button) */
    pen_tip(p, rect_make(x, y, fw, PANE_H), tip_text(TIP_PANE_REGION));
}

#define ROW_GAP 3                                                         /* between the audio pane's rows: it has more of them than a MIDI track's, and the knob and fader need their room at the shortest window */
static void draw_audio_pane(Arrange *a, const ArrangeView *v, Pen *p, Rect r, const Track *t, int x, int y, int fw) {
    int lw = text_width_small("Delay") + 8, bx = x + lw;
    pane_label(p, x, y, "In");                                         /* where it records from and plays to: the default, or nowhere (the device's channels come with recording) */
    char io_text[24];
    audio_io_text(t, strcmp(t->input, PORT_NONE) == 0, t->audio_in, "Input", io_text, sizeof io_text);
    pane_box(p, rect_make(bx, y, fw - lw, PANE_H), io_text, PANE_INPUT, a, 1);
    pen_tip(p, rect_make(x, y, fw, PANE_H), tip_text(TIP_PANE_INPUT));
    y += PANE_H + ROW_GAP;
    pane_label(p, x, y, "Out");
    audio_io_text(t, strcmp(t->port, PORT_NONE) == 0, t->audio_out, "Output", io_text, sizeof io_text);
    pane_box(p, rect_make(bx, y, fw - lw, PANE_H), io_text, PANE_OUTPUT, a, 1);
    pen_tip(p, rect_make(x, y, fw, PANE_H), tip_text(TIP_PANE_OUTPUT));
    y += PANE_H + ROW_GAP;
    pane_label(p, x, y, "Auto");                                       /* what the fader and knob do to the automation while the song plays (the track's type is changed from the track list) */
    int curve_w = 26;
    pane_box(p, rect_make(bx, y, fw - lw - curve_w - 3, PANE_H), auto_mode_name(t->auto_mode), PANE_AUTO, a, 1);
    pen_tip(p, rect_make(x, y, fw - curve_w - 3, PANE_H), tip_text(TIP_PANE_AUTO));
    Rect curve = rect_make(x + fw - curve_w, y, curve_w, PANE_H);                  /* beside it, the shape of the lines between the points: a button that is black while they are smooth curves */
    pane_box(p, curve, "", PANE_SMOOTH, a, 0);
    if (t->auto_smooth) p_fillr(p, curve, BLACK);
    for (int i = 0; i < curve.w - 8; i++) {                                    /* a small S-curve on it */
        double u = (double)i / (curve.w - 9);
        p_fill(p, curve.x + 4 + i, curve.y + curve.h - 5 - (int)lround((3 * u * u - 2 * u * u * u) * (curve.h - 10)), 1, 2, t->auto_smooth ? WHITE : BLACK);
    }
    pen_tip(p, curve, tip_text(TIP_PANE_SMOOTH));
    y += PANE_H + ROW_GAP;
    pane_label(p, x, y, "Chan");
    int inv_w = text_width_small("Inv") + 10, chan_w = fw - lw - inv_w - 3;
    pane_box(p, rect_make(bx, y, chan_w, PANE_H), t->audio_mono ? "Mono" : "Stereo", PANE_MONO, a, 0);
    pen_tip(p, rect_make(x, y, lw + chan_w, PANE_H), tip_text(TIP_PANE_MONO));
    Rect inv = rect_make(bx + chan_w + 3, y, inv_w, PANE_H);                        /* beside it, the phase: a button that is black while the polarity is inverted */
    pane_box(p, inv, "Inv", PANE_INVERT, a, 0);
    if (t->audio_invert) { p_fillr(p, inv, BLACK); pen_text_small(p, inv.x + 5, inv.y + (inv.h - 7) / 2, "Inv", WHITE); }
    pen_tip(p, inv, tip_text(TIP_PANE_INVERT));
    y += PANE_H + ROW_GAP;
    pane_label(p, x, y, "Mon");                                       /* whether its input is heard through it: Auto, On or Off */
    pane_box(p, rect_make(bx, y, fw - lw, PANE_H), t->monitor == 1 ? "On" : t->monitor == 2 ? "Off" : "Auto", PANE_MONITOR, a, 1);
    pen_tip(p, rect_make(x, y, fw, PANE_H), tip_text(TIP_PANE_MONITOR));
    y += PANE_H + ROW_GAP;
    {                                                                              /* its own delay: later (+) or earlier (-), to line it up with the others */
        char dtext[24];
        if (t->audio_delay_ms) snprintf(dtext, sizeof dtext, "%+d ms", t->audio_delay_ms); else snprintf(dtext, sizeof dtext, "0 ms");
        pane_label(p, x, y, "Delay");
        pane_box(p, rect_make(bx, y, 64, PANE_H), dtext, PANE_DELAY, a, 0);
        pen_tip(p, rect_make(x, y, lw + 64, PANE_H), tip_text(TIP_PANE_AUDIO_DELAY));
        y += PANE_H + ROW_GAP;
    }
    {                                                                            /* the duck: what it follows (a MIDI track's notes, or the grid) and how far it dips */
        char dtext[48];
        duck_text(t, v->song, dtext, sizeof dtext);
        pane_label(p, x, y, "Duck");
        pane_box(p, rect_make(bx, y, fw - lw, PANE_H), dtext, PANE_DUCK, a, 0);
        pen_tip(p, rect_make(x, y, fw, PANE_H), tip_text(TIP_PANE_DUCK));
    }
    y += PANE_H + ROW_GAP;
    draw_region_row(a, v, p, x, y, bx, fw, lw);
    y += PANE_H + ROW_GAP;
    {                                                                            /* the selected clips' own gain, as Logic's region inspector has: "--" with none selected, "Mixed" when they differ */
        PartRef refs[ARR_MAX_SEL + 1];
        int n = arrange_selection(a, v->song, refs, ARR_MAX_SEL + 1), audio = 0, same = 1, gain = 0;
        for (int i = 0; i < n; i++) {
            const Part *q = &v->song->tracks[refs[i].track].parts[refs[i].part];
            if (!q->file[0]) continue;
            if (audio == 0) gain = q->gain; else if (q->gain != gain) same = 0;
            audio++;
        }
        char shown[24];
        if (audio == 0) snprintf(shown, sizeof shown, "--");
        else if (!same) snprintf(shown, sizeof shown, "Mixed");
        else if (gain <= CLIP_GAIN_MIN) snprintf(shown, sizeof shown, "-inf dB");
        else snprintf(shown, sizeof shown, "%+.1f dB", gain / 10.0);
        pane_label(p, x, y, "Clip");
        pane_box(p, rect_make(bx, y, fw - lw, PANE_H), shown, PANE_CLIP, a, 0);
        if (audio == 0) a->pane_field[PANE_CLIP] = rect_make(0, 0, 0, 0);                  /* (nothing to set: not a button) */
        pen_tip(p, rect_make(x, y, fw, PANE_H), tip_text(TIP_PANE_CLIP));
    }
    y += PANE_H + ROW_GAP;
    {                                                                            /* the selected regions' fades: the first one's fade in and fade out (a dialog sets length and curve) */
        PartRef refs[ARR_MAX_SEL + 1];
        int n = arrange_selection(a, v->song, refs, ARR_MAX_SEL + 1), found = 0, in_us = 0, out_us = 0;
        for (int i = 0; i < n && !found; i++) {
            const Part *q = &v->song->tracks[refs[i].track].parts[refs[i].part];
            if (q->file[0]) { found = 1; in_us = q->fade_in_us; out_us = q->fade_out_us; }
        }
        char shown[32];
        if (!found) snprintf(shown, sizeof shown, "--");
        else if (!in_us && !out_us) snprintf(shown, sizeof shown, "None");
        else snprintf(shown, sizeof shown, "%d / %d ms", in_us / 1000, out_us / 1000);
        pane_label(p, x, y, "Fade");
        pane_box(p, rect_make(bx, y, fw - lw, PANE_H), shown, PANE_FADES, a, 0);
        if (!found) a->pane_field[PANE_FADES] = rect_make(0, 0, 0, 0);
        pen_tip(p, rect_make(x, y, fw, PANE_H), tip_text(TIP_PANE_FADES));
    }
    y += PANE_H + 5;

    /* The knob and the fader hang from the bottom of the pane, the volume's reading at the very bottom; the fader takes what room there is between them and the rows above (36-120 px). */
    char text[32];
    int cx = r.w / 2;
    int read_y = r.h - 17 - MS_ROW;                                                       /* the volume's reading */
    int knob_block = 2 * KNOB_R + 5 + 5 + 14;                                    /* the knob, its reading, and a gap */
    int track_h = read_y - 3 - (y + knob_block + 4);
    track_h = track_h < 36 ? 36 : track_h > 120 ? 120 : track_h;
    int lane_y = read_y - 3 - track_h;                                           /* the top of the fader's lane */
    int cy = lane_y - 14 - KNOB_R - 5;                                           /* the knob's centre */
    knob_disc(p, cx, cy, KNOB_R);
    int pan_auto = t->nautom[AUTO_PAN] > 0 && !(t->auto_live & 2), vol_auto = t->nautom[AUTO_VOLUME] > 0 && !(t->auto_live & 1);                       /* an automated parameter shows the envelope's value at the playhead, and is not set by the control */
    int pan_val = pan_auto ? (int)lround(auto_value_curve(t->autom[AUTO_PAN], t->nautom[AUTO_PAN], v->playhead, t->pan, t->auto_smooth)) : t->pan;
    int vol_val = vol_auto ? (int)lround(auto_value_curve(t->autom[AUTO_VOLUME], t->nautom[AUTO_VOLUME], v->playhead, t->volume, t->auto_smooth)) : t->volume;
    double angle = (double)pan_val / 100.0 * (135.0 * M_PI / 180.0);              /* a pointer from the middle, 135 degrees either way from straight up */
    int len = KNOB_R - 3;
    for (int k = 0; k <= len; k++) {
        pen_pixel(p, cx + (int)lround(sin(angle) * k), cy - (int)lround(cos(angle) * k), BLACK);
        pen_pixel(p, cx + (int)lround(sin(angle) * k) + 1, cy - (int)lround(cos(angle) * k), BLACK);
    }
    for (int k = -1; k <= 1; k++) {                                              /* the stops and the centre, outside the circle */
        double ta = k * 135.0 * M_PI / 180.0;
        pen_pixel(p, cx + (int)lround(sin(ta) * (KNOB_R + 3)), cy - (int)lround(cos(ta) * (KNOB_R + 3)), BLACK);
    }
    Rect knob = rect_make(cx - KNOB_R - 2, cy - KNOB_R - 2, 2 * KNOB_R + 5, 2 * KNOB_R + 5);
    a->pane_field[PANE_PAN] = rect_make(p->ox + knob.x, p->oy + knob.y, knob.w, knob.h);
    pen_tip(p, knob, tip_text(TIP_PANE_PAN));
    y = cy + KNOB_R + 5;
    pan_text(pan_val, text, sizeof text);
    if (pan_auto) strcat(text, " A");
    p_text(p, cx - text_width(text, 1) / 2, y, text, BLACK, 1);
    y = lane_y;
    int top = y + THUMB_H / 2 + 1, bottom = y + track_h - THUMB_H / 2 - 1;
    p_vline(p, cx, top, bottom - top + 1, BLACK);                                /* the groove */
    p_vline(p, cx + 1, top, bottom - top + 1, BLACK);
    for (int tick = -600; tick <= 60; tick += 60) {                              /* dB marks every 6 dB, a longer one at 0 */
        int ty = fader_y(top, bottom, tick);
        p_hline(p, cx - (tick == 0 ? 14 : 9), ty, tick == 0 ? 7 : 4, BLACK);
    }
    {                                                                            /* the meter, to the right of the fader on the same scale: one bar for a mono track, two (left and right) for a stereo one */
        pen_tip(p, rect_make(cx + 10, top - 8, 18, bottom - top + 9), tip_text(TIP_PANE_METER));
        meter_update(a, v, a->selected);
        double now = clock_now();
        int clip0 = a->meter_clip_at[0] > 0 && now - a->meter_clip_at[0] < METER_CLIP_S, clip1 = a->meter_clip_at[1] > 0 && now - a->meter_clip_at[1] < METER_CLIP_S;
        if (t->audio_mono) {
            float db = a->meter_db[0] > a->meter_db[1] ? a->meter_db[0] : a->meter_db[1], hold = a->meter_hold[0] > a->meter_hold[1] ? a->meter_hold[0] : a->meter_hold[1];
            meter_bar(p, cx + 15, 7, top, bottom, db, hold, clip0 || clip1);
        } else {
            meter_bar(p, cx + 12, 6, top, bottom, a->meter_db[0], a->meter_hold[0], clip0);
            meter_bar(p, cx + 19, 6, top, bottom, a->meter_db[1], a->meter_hold[1], clip1);
        }
    }
    int ty = fader_y(top, bottom, vol_val);
    Rect thumb = rect_make(cx - THUMB_W / 2 + 1, ty - THUMB_H / 2, THUMB_W, THUMB_H);
    p_fillr(p, thumb, WHITE);
    p_frame(p, thumb, BLACK);
    p_hline(p, thumb.x + 2, ty, THUMB_W - 4, BLACK);
    Rect lane = rect_make(cx - THUMB_W / 2 - 14, y, THUMB_W + 28, track_h);
    a->pane_field[PANE_VOLUME] = rect_make(p->ox + lane.x, p->oy + lane.y, lane.w, lane.h);
    a->fader_top = p->oy + top;                                                   /* (in the same coordinates as the field) */
    a->fader_bottom = p->oy + bottom;
    pen_tip(p, lane, tip_text(TIP_PANE_VOLUME));
    y = read_y;
    volume_text(vol_val, text, sizeof text);
    if (vol_auto) strcat(text, " A");
    p_text(p, cx - text_width(text, 1) / 2, y, text, BLACK, 1);
    draw_mute_solo(a, p, r, t);
}

/* -- a MIDI track's fader and knob: its Volume (controller 7) and Pan (controller 10), 0-127, the same play parameters as the Inspector's and the MIDI Mixer's. Nothing set shows as an outline at 100 and the middle. -- */

static int midi_fader_y(int top, int bottom, int v) { return top + (int)lround((double)(127 - v) / 127.0 * (bottom - top)); }
static int midi_fader_value(int top, int bottom, int y) {
    if (bottom <= top) return 0;
    int v = 127 - (int)lround((double)(y - top) / (bottom - top) * 127.0);
    return v < 0 ? 0 : v > 127 ? 127 : v;
}
static void midi_pan_text(int v, char *out, size_t size) {
    if (v == 64) snprintf(out, size, "C");
    else if (v < 64) snprintf(out, size, "L%d", 64 - v);
    else snprintf(out, size, "R%d", v - 64);
}
static void midi_levels(const Track *t, int *vol, int *pan, int *vol_set, int *pan_set) {
    *vol_set = t->play.volume != 0; *pan_set = t->play.pan != 0;
    *vol = *vol_set ? t->play.volume - 1 : 100;
    *pan = *pan_set ? t->play.pan - 1 : 64;
}

/* The knob and the fader hang from the bottom of the pane as an audio track's do (without the meter), below the rows of `y`. */
static void draw_midi_faders(Arrange *a, Pen *p, Rect r, const Track *t, int y) {
    int vol, pan, vol_set, pan_set;
    midi_levels(t, &vol, &pan, &vol_set, &pan_set);
    char text[32];
    int cx = r.w / 2;
    int read_y = r.h - 17 - MS_ROW;
    int knob_block = 2 * KNOB_R + 5 + 5 + 14;
    int track_h = read_y - 3 - (y + knob_block + 4);
    track_h = track_h < 36 ? 36 : track_h > 120 ? 120 : track_h;
    int lane_y = read_y - 3 - track_h;
    int cy = lane_y - 14 - KNOB_R - 5;
    knob_disc(p, cx, cy, KNOB_R);
    double angle = (double)(pan - 64) / 64.0 * (135.0 * M_PI / 180.0);
    int len = KNOB_R - 3;
    for (int k = 0; k <= len; k++) {
        int px = cx + (int)lround(sin(angle) * k), py = cy - (int)lround(cos(angle) * k);
        pen_pixel(p, px, py, BLACK);
        pen_pixel(p, px + 1, py, BLACK);
    }
    for (int k = -1; k <= 1; k++) {
        double ta = k * 135.0 * M_PI / 180.0;
        pen_pixel(p, cx + (int)lround(sin(ta) * (KNOB_R + 3)), cy - (int)lround(cos(ta) * (KNOB_R + 3)), BLACK);
    }
    Rect knob = rect_make(cx - KNOB_R - 2, cy - KNOB_R - 2, 2 * KNOB_R + 5, 2 * KNOB_R + 5);
    a->pane_field[PANE_PAN] = rect_make(p->ox + knob.x, p->oy + knob.y, knob.w, knob.h);
    pen_tip(p, knob, tip_text(TIP_PANE_MIDI_PAN));
    midi_pan_text(pan, text, sizeof text);
    if (!pan_set) { char inner[32]; snprintf(inner, sizeof inner, "(%s)", text); snprintf(text, sizeof text, "%s", inner); }          /* (nothing set on it yet: the reading in brackets, the control drawn as ever) */
    pen_text_small(p, cx - text_width_small(text) / 2, cy + KNOB_R + 6, text, BLACK);
    int top = lane_y + THUMB_H / 2 + 1, bottom = lane_y + track_h - THUMB_H / 2 - 1;
    p_vline(p, cx, top, bottom - top + 1, BLACK);
    p_vline(p, cx + 1, top, bottom - top + 1, BLACK);
    static const int MARKS[] = {0, 32, 64, 100, 127};                            /* the long notch is at 100, where a fader that was never touched sits (and Delete or a double-click returns it) */
    for (int m = 0; m < 5; m++) p_hline(p, cx - (MARKS[m] == 100 ? 14 : 9), midi_fader_y(top, bottom, MARKS[m]), MARKS[m] == 100 ? 7 : 4, BLACK);
    int ty = midi_fader_y(top, bottom, vol);
    Rect thumb = rect_make(cx - THUMB_W / 2 + 1, ty - THUMB_H / 2, THUMB_W, THUMB_H);
    p_fillr(p, thumb, WHITE);
    p_frame(p, thumb, BLACK);
    p_hline(p, thumb.x + 2, ty, THUMB_W - 4, BLACK);
    Rect lane = rect_make(cx - THUMB_W / 2 - 14, lane_y, THUMB_W + 28, track_h);
    a->pane_field[PANE_VOLUME] = rect_make(p->ox + lane.x, p->oy + lane.y, lane.w, lane.h);
    a->fader_top = p->oy + top;
    a->fader_bottom = p->oy + bottom;
    pen_tip(p, lane, tip_text(TIP_PANE_MIDI_VOLUME));
    snprintf(text, sizeof text, vol_set ? "%d" : "(%d)", vol);
    pen_text_small(p, cx - text_width_small(text) / 2, read_y + 4, text, BLACK);
    draw_mute_solo(a, p, r, t);
}

/* The Track Info pane for the selected track: its name, where it records from and plays to, its channel, swing and delay. */
static void draw_pane(Arrange *a, const ArrangeView *v, Fb *fb, Rect r, int collapsed) {
    Pen pen = {fb, r.x, r.y, v->tips}, *p = &pen;
    for (int i = 0; i < PANE_FIELDS; i++) a->pane_field[i] = rect_make(0, 0, 0, 0);
    p_fill(p, 0, 0, r.w, r.h, FACE);
    p_vline(p, r.w - 1, 0, r.h, BLACK);
    Rect tab = rect_make(collapsed ? 2 : r.w - 15, 3, 11, 11);                    /* the button that folds it away */
    p_fillr(p, tab, WHITE);
    p_frame(p, tab, BLACK);
    for (int k = 0; k < 3; k++) p_vline(p, collapsed ? tab.x + 4 + k : tab.x + 6 - k, tab.y + 5 - k, 1 + 2 * k, BLACK);   /* > open it, < fold it */
    a->pane_field[PANE_TOGGLE] = rect_make(p->ox + tab.x, p->oy + tab.y, tab.w, tab.h);
    pen_tip(p, tab, tip_text(TIP_PANE_TOGGLE));
    if (collapsed) return;
    p_text(p, 5, 3, "Track Info", BLACK, 1);
    p_hline(p, 0, 17, r.w - 1, BLACK);
    const Song *song = v->song;
    if (a->selected < 0 || a->selected >= song->ntracks) { p_text(p, 6, 26, "No track", BLACK, 1); return; }
    const Track *t = &song->tracks[a->selected];
    int fw = r.w - 11, x = 5, y = 22;
    char text[96];
    snprintf(text, sizeof text, "%02d  %s", a->selected + 1, t->name);
    pane_box(p, rect_make(x, y, fw, PANE_H), text, PANE_NAME, a, 0);
    pen_tip(p, rect_make(x, y, fw, PANE_H), tip_text(TIP_PANE_NAME));
    if (t->folder) {                                                       /* a folder has a name, and what is inside it, and nothing to send anywhere */
        int inside = arr_subtree_end(song, a->selected) - a->selected - 1;
        snprintf(text, sizeof text, inside == 1 ? "Folder: 1 track" : "Folder: %d tracks", inside);
        pen_text_small(p, x, y + PANE_H + 10, text, BLACK);
        return;
    }
    y += PANE_H + 8;
    if (t->audio) { draw_audio_pane(a, v, p, r, t, x, y, fw); return; }
    int lw = text_width_small("Delay") + 8, bx = x + lw;                          /* the small ones: a label, and a box beside it (as the audio pane's, so that the fader has room below) */
    pane_label(p, x, y, "In");
    pane_box(p, rect_make(bx, y, fw - lw, PANE_H), strcmp(t->input, PORT_NONE) == 0 ? "None" : t->input[0] ? t->input : "Default", PANE_INPUT, a, 1);
    pen_tip(p, rect_make(x, y, fw, PANE_H), tip_text(TIP_PANE_INPUT));
    y += PANE_H + ROW_GAP;
    pane_label(p, x, y, "Out");
    pane_box(p, rect_make(bx, y, fw - lw, PANE_H), strcmp(t->port, PORT_NONE) == 0 ? "None" : t->port[0] ? t->port : "Default", PANE_OUTPUT, a, 1);
    pen_tip(p, rect_make(x, y, fw, PANE_H), tip_text(TIP_PANE_OUTPUT));
    y += PANE_H + ROW_GAP;
    pane_label(p, x, y, "Type");
    pane_box(p, rect_make(bx, y, fw - lw, PANE_H), t->audio ? "Audio" : t->drum ? "Drum" : "MIDI", PANE_TYPE, a, 1);
    pen_tip(p, rect_make(x, y, fw, PANE_H), tip_text(TIP_PANE_TYPE));
    y += PANE_H + ROW_GAP;
    snprintf(text, sizeof text, "%d", t->channel + 1);
    pane_label(p, x, y, "Chn");
    pane_box(p, rect_make(bx, y, 50, PANE_H), text, PANE_CHANNEL, a, 1);
    pen_tip(p, rect_make(x, y, lw + 44, PANE_H), tip_text(TIP_PANE_CHANNEL));
    y += PANE_H + ROW_GAP;
    pane_label(p, x, y, "Swing");                                     /* the steps it swings, and by how much */
    pane_box(p, rect_make(bx, y, 46, PANE_H), t->swing_grid ? swing_grid_name(t->swing_grid) : "Off", PANE_SWING_GRID, a, 1);
    pen_tip(p, rect_make(bx, y, 46, PANE_H), tip_text(TIP_PANE_SWING_GRID));
    if (t->swing_grid && t->swing > 50) snprintf(text, sizeof text, "%d%%", t->swing); else snprintf(text, sizeof text, t->swing_grid ? "50%%" : "--");
    pane_box(p, rect_make(bx + 50, y, fw - lw - 50, PANE_H), text, PANE_SWING, a, 0);
    pen_tip(p, rect_make(x, y, lw, PANE_H), tip_text(TIP_PANE_SWING));
    pen_tip(p, rect_make(bx + 50, y, fw - lw - 50, PANE_H), tip_text(TIP_PANE_SWING));
    y += PANE_H + ROW_GAP;
    if (t->latency_ms) snprintf(text, sizeof text, "%+d ms", -t->latency_ms); else snprintf(text, sizeof text, "0 ms");
    pane_label(p, x, y, "Delay");
    pane_box(p, rect_make(bx, y, 64, PANE_H), text, PANE_DELAY, a, 0);
    pen_tip(p, rect_make(x, y, lw + 64, PANE_H), tip_text(TIP_PANE_DELAY));
    y += PANE_H + ROW_GAP;
    duck_text(t, song, text, sizeof text);
    pane_label(p, x, y, "Duck");
    pane_box(p, rect_make(bx, y, fw - lw, PANE_H), text, PANE_DUCK, a, 0);
    pen_tip(p, rect_make(x, y, fw, PANE_H), tip_text(TIP_PANE_DUCK));
    y += PANE_H + ROW_GAP;
    draw_region_row(a, v, p, x, y, bx, fw, lw);
    draw_midi_faders(a, p, r, t, y + PANE_H + ROW_GAP);
}

void arrange_draw(Arrange *a, Fb *fb, Rect window, const ArrangeView *v, int mouse_x) {
    const Song *song = v->song;
    char title[96];
    snprintf(title, sizeof title, "Arrange - %s", v->title ? v->title : "Untitled");
    chrome_window(fb, window, title, v->active, 0, 0);
    Rect whole = chrome_content(window);
    int tab_only = a->pane_collapsed || whole.w < PANE_W + 560;                 /* it folds itself away in a window too narrow to spare it */
    int pw = tab_only ? PANE_TAB_W : PANE_W;
    a->full = whole;
    a->pane = rect_make(whole.x, whole.y, pw, whole.h - TRANSPORT_H);                          /* it stops at the transport bar, which runs under it */
    fb_set_clip(fb, a->pane);
    a->meter_seen = 0;
    draw_pane(a, v, fb, a->pane, tab_only);
    if (!a->meter_seen) a->meter_for = -1;                                      /* not on show (another kind of track, or the pane is folded): nothing to keep falling */
    Rect c = rect_make(whole.x + pw, whole.y, whole.w - pw, whole.h);           /* everything else is drawn beside it, as a window of its own */
    a->content = c;
    fb_set_clip(fb, c);
    Pen pen = {fb, c.x, c.y, v->tips}, *p = &pen;
    Layout l = layout(a, c.w, c.h);
    int view_w = l.rows.w;

    a->visible_rows = imax(1, l.rows.h / row_h(a));
    a->loc_left = v->left;
    a->loc_right = v->right;
    a->playhead_tick = v->playhead;
    a->multirecord = v->multirecord;
    a->audio = v->audio;
    a->view_ticks = imax(1, (int)((view_w - NAME_W) / PX_PER_TICK));
    a->snap_ticks = v->snap_ticks;
    a->snap_off = v->snap_off;
    if (a->selected >= song->ntracks) a->selected = song->ntracks ? song->ntracks - 1 : 0;
    /* Follow the song: while it plays, keep the playhead in view. */
    if (v->playing && a->drag != DRAG_HTHUMB && (v->playhead < a->scroll_tick || v->playhead >= a->scroll_tick + a->view_ticks))
        a->scroll_tick = song_bar_floor(song, (int)v->playhead);
    clamp_scroll(a, song);
    for (int i = 0; i < a->nsel; i++)                                 /* forget selected parts that no longer exist */
        if (a->sel[i].track >= song->ntracks || a->sel[i].part >= song->tracks[a->sel[i].track].nparts) a->sel[i--] = a->sel[--a->nsel];
    if (a->selected_part >= 0 && a->selected < song->ntracks && a->selected_part >= song->tracks[a->selected].nparts)
        a->selected_part = -1;

    p_fill(p, 0, 0, c.w, c.h, WHITE);

    /* Info strip: what is under the mouse, and where a take will go. */
    p_hline(p, 0, INFO_H - 1, c.w, BLACK);
    char buf[32] = "";
    int lx = mouse_x - c.x;
    if (lx >= NAME_W) {
        int tick = tick_of(a, lx);
        BarPos at;
        song_bar_at(song, tick, &at);
        snprintf(buf, sizeof buf, "%d.%d", at.bar + 1, at.beat + 1);
    }
    p_text(p, 4, 4, "Mouse", BLACK, 1);
    p_text(p, 4 + text_width("Mouse", 1) + 8, 4, buf, BLACK, 1);
    p_vline(p, NAME_W - 1, 0, INFO_H - 1, BLACK);
    p_text(p, NAME_W + 4, 4, "Rec", BLACK, 1);
    p_text(p, NAME_W + 4 + text_width("Rec", 1) + 8, 4, REC_NAMES[v->rec_mode], BLACK, 1);
    p_vline(p, NAME_W + 149, 0, INFO_H - 1, BLACK);
    a->info_field[0] = rect_make(NAME_W, 0, 149, INFO_H - 1);                  /* each of the three is a pop-up menu when clicked */
    a->info_field[1] = a->info_field[2] = rect_make(0, 0, 0, 0);
    int info_end = NAME_W + 156;                                               /* where the text in the strip ends so far */
    if (v->snap && v->quant) {
        char snap_t[24], quant_t[40];
        snprintf(snap_t, sizeof snap_t, "Snap %s", v->snap);
        snprintf(quant_t, sizeof quant_t, "Quantize %s", v->quant);
        int sx = NAME_W + 156, qx = sx + text_width(snap_t, 1) + text_width("   ", 1);
        p_text(p, sx, 4, snap_t, BLACK, 1);
        p_text(p, qx, 4, quant_t, BLACK, 1);
        a->info_field[1] = rect_make(sx - 3, 0, text_width(snap_t, 1) + 6, INFO_H - 1);
        a->info_field[2] = rect_make(qx - 3, 0, text_width(quant_t, 1) + 6, INFO_H - 1);
        info_end = qx + text_width(quant_t, 1);
    }
    if (v->sync_text) {                                                        /* following a clock: what it is doing */
        int tx = info_end + 14;
        p_text(p, tx, 4, v->sync_text, BLACK, 1);
        info_end = tx + text_width(v->sync_text, 1);
    }
    if (v->typing_text) {                                                      /* Musical Typing: the octave and velocity, in the middle of the strip */
        int tx = info_end + 14;
        p_text(p, tx, 4, v->typing_text, BLACK, 1);
        info_end = tx + text_width(v->typing_text, 1);
    }
    if (v->time_text) {                                                        /* the SMPTE readout, at the right, when there is room */
        char t[40];
        snprintf(t, sizeof t, "SMPTE %s", v->time_text);
        int tx = c.w - text_width(t, 1) - 8;
        if (tx > info_end + 12) p_text(p, tx, 4, t, BLACK, 1);
    }

    /* Column header and bar ruler. */
    p_hline(p, 0, rect_bottom(l.header) - 1, l.header.w, BLACK);
    static const struct { const char *label; int x; } heads[] = {
        {"A", 4}, {"M", COL_M + 3}, {"C", COL_C + 4}, {"Track", COL_NAME}, {"Chn", COL_CHN + 3}};
    for (int i = 0; i < 5; i++) p_text(p, heads[i].x, l.header.y + 4, heads[i].label, BLACK, 1);

    BarPos first;
    song_bar_at(song, a->scroll_tick, &first);
    int bar_step = 1;                                                      /* zoomed out: label every 2nd, 4th, 8th... bar */
    while (first.bar_ticks * PX_PER_TICK * bar_step < 30 && bar_step < (1 << 20)) bar_step *= 2;
    for (int bar = first.bar / bar_step * bar_step; ; bar += bar_step) {
        int x = x_of(a, song_bar_start(song, bar));
        if (x >= view_w) break;
        if (x < NAME_W) continue;
        p_vline(p, x, l.header.y + 1, HEADER_H - 1, BLACK);
        char n[12];
        snprintf(n, sizeof n, "%d", bar + 1);
        pen_text_small(p, x + 3, l.header.y + 4, n, BLACK);                 /* bar numbers: the small face */
    }
    for (int bar = first.bar; ; bar++) {                                   /* the beats inside each bar: a short tick */
        int start = song_bar_start(song, bar);
        if (x_of(a, start) >= view_w) break;
        BarPos bp;
        song_bar_at(song, start, &bp);
        if (bp.beat_ticks * PX_PER_TICK < 5) continue;
        for (int b = 1; b < bp.num; b++) {
            int x = x_of(a, start + b * bp.beat_ticks);
            if (x >= view_w) break;
            if (x >= NAME_W) p_vline(p, x, rect_bottom(l.header) - 4, 3, BLACK);
        }
    }

    /* The locators: flags on the ruler, a bar between them, and while cycling the loop is
     * marked through the tracks too. */
    if (v->right > v->left) {
        int xl = x_of(a, v->left), xr = x_of(a, v->right);
        int bottom = rect_bottom(l.header) - 1;
        fb_set_clip(fb, rect_clip(c, rect_make(c.x + NAME_W + 1, c.y, view_w - NAME_W - 1, c.h)));
        int x0 = xl < NAME_W ? NAME_W : xl, x1 = xr > view_w ? view_w : xr;
        if (x1 > x0) p_fill(p, x0, bottom - (v->cycle ? 3 : 1), x1 - x0, v->cycle ? 3 : 1, BLACK);
        if (xl >= NAME_W && xl < view_w) {
            p_vline(p, xl, l.header.y + 1, HEADER_H - 2, BLACK);
            fb_triangle(fb, p->ox + xl, p->oy + l.header.y + 1, 5, 7, 1, BLACK);
        }
        if (xr >= NAME_W && xr < view_w) {
            p_vline(p, xr, l.header.y + 1, HEADER_H - 2, BLACK);
            fb_triangle(fb, p->ox + xr - 4, p->oy + l.header.y + 1, 5, 7, -1, BLACK);
        }
        if (v->cycle)                                          /* dotted guides down through the tracks */
            for (int y = rect_bottom(l.header); y < rect_bottom(l.rows); y += 3) {
                if (xl >= NAME_W && xl < view_w) p_hline(p, xl, y, 1, BLACK);
                if (xr >= NAME_W && xr < view_w) p_hline(p, xr, y, 1, BLACK);
            }
        fb_set_clip(fb, c);
    }

    /* The song start and end: a dotted line down through the tracks with an S or an E at the foot of the ruler. */
    fb_set_clip(fb, rect_clip(c, rect_make(c.x + NAME_W + 1, c.y, view_w - NAME_W - 1, c.h)));
    for (int k = 0; k < 2; k++) {
        int tick = k == 0 ? v->song_start : v->song_end;
        if (k == 1 && tick <= 0) continue;
        if (k == 0 && tick <= 0) tick = 0;
        int x = x_of(a, tick);
        if (x < NAME_W || x >= view_w) continue;
        for (int y = rect_bottom(l.header); y < rect_bottom(l.rows); y += 4) p_vline(p, x, y, 2, BLACK);
        Rect flag = rect_make(k == 0 ? x : x - 8, rect_bottom(l.header) - 10, 9, 9);
        if (v->song_start <= 0 && k == 0) continue;                           /* (a start at the very beginning is the default: nothing is drawn for it) */
        p_fillr(p, flag, BLACK);
        pen_text_small(p, flag.x + 2, flag.y + 1, k == 0 ? "S" : "E", WHITE);
    }
    fb_set_clip(fb, c);

    /* Markers: a tag at the top of the ruler, a little flag and the name in a white box, drawn over whatever is there. */
    a->nmarker_rects = 0;
    fb_set_clip(fb, rect_clip(c, rect_make(c.x + NAME_W + 1, c.y, view_w - NAME_W - 1, c.h)));
    for (int i = 0; v->markers && i < v->nmarkers && a->nmarker_rects < MARKER_MAX; i++) {
        int x = x_of(a, v->markers[i].tick), w = text_width_small(v->markers[i].name) + 10;
        Rect tag = rect_make(x, l.header.y + 1, w, 9);
        a->marker_tick[a->nmarker_rects] = v->markers[i].tick;
        a->marker_rect[a->nmarker_rects++] = tag;
        if (x + w < NAME_W || x >= view_w) continue;
        p_fillr(p, tag, WHITE);
        p_frame(p, tag, BLACK);
        fb_triangle(fb, p->ox + x + 1, p->oy + tag.y + 1, 4, 7, 1, BLACK);
        pen_text_small(p, x + 7, tag.y + 1, v->markers[i].name, BLACK);
    }
    fb_set_clip(fb, c);

    /* Cue points: a small numbered flag at the foot of the ruler. */
    for (int i = 0; v->cue && i < v->ncue; i++) {
        if (v->cue[i] < 0) continue;
        int x = x_of(a, v->cue[i]);
        if (x < NAME_W || x + 7 >= view_w) continue;
        char digit[2] = {(char)('1' + i), 0};
        p_fill(p, x, rect_bottom(l.header) - 11, 7, 10, BLACK);
        pen_text_small(p, x + 1, rect_bottom(l.header) - 10, digit, WHITE);
    }

    /* Column rules run the full height of the list; rows themselves are not ruled. */
    static const int rules[] = {COL_M, COL_C, COL_NAME - 3, COL_CHN, NAME_W};
    for (int i = 0; i < 5; i++) p_vline(p, rules[i], l.header.y, rect_bottom(l.hbar) - l.header.y, BLACK);          /* down to the bar below, past the scroll bar's strip */

    if (p->tips) {                                       /* hover help: the general regions first, so parts sit on top of them */
        int rows_bottom = rect_bottom(l.rows), list_h = rows_bottom - l.header.y;
        pen_tip(p, rect_make(0, 0, NAME_W - 1, INFO_H - 1), tip_text(TIP_ARR_MOUSE));
        pen_tip(p, rect_make(NAME_W, 0, 150, INFO_H - 1), tip_text(TIP_ARR_RECMODE));
        pen_tip(p, rect_make(NAME_W + 150, 0, view_w - NAME_W - 150, INFO_H - 1),
                tip_text(TIP_ARR_GRIDS));
        pen_tip(p, rect_make(NAME_W, l.header.y, view_w - NAME_W, HEADER_H),
                tip_text(TIP_ARR_RULER));
        pen_tip(p, rect_make(0, l.header.y, COL_M, list_h), tip_text(TIP_ARR_COL_ARM));
        pen_tip(p, rect_make(COL_M, l.header.y, COL_C - COL_M, list_h), tip_text(TIP_ARR_COL_MUTE));
        pen_tip(p, rect_make(COL_C, l.header.y, COL_NAME - 3 - COL_C, list_h), tip_text(TIP_ARR_COL_TYPE));
        pen_tip(p, rect_make(COL_NAME - 3, l.header.y, COL_CHN - COL_NAME + 3, list_h), tip_text(TIP_ARR_COL_NAME));
        for (int row = 0; row < a->visible_rows && a->first_track + row < a->nvis; row++) {       /* a track's own output, where it is not the default */
            const Track *tr = &song->tracks[arrange_track_of_row(a, a->first_track + row)];
            if (!tr->port[0] && !swing_active(tr) && !tr->latency_ms) continue;
            char tip[TIP_TEXT], more[80] = "";
            size_t at = 0;
            if (strcmp(tr->port, PORT_NONE) == 0) at += (size_t)snprintf(more + at, sizeof more - at, "No output");
            else if (tr->port[0]) at += (size_t)snprintf(more + at, sizeof more - at, "Plays to %.40s", tr->port);
            if (swing_active(tr)) at += (size_t)snprintf(more + at, sizeof more - at, "%sSwing %s %d%%", at ? "; " : "", swing_grid_name(tr->swing_grid), tr->swing);
            if (tr->latency_ms) snprintf(more + at, sizeof more - at, "%sDelay %+d ms", at ? "; " : "", -tr->latency_ms);
            snprintf(tip, sizeof tip, "%.30s\n%s", tr->name, more);
            pen_tip(p, rect_make(COL_NAME - 3, l.rows.y + row * row_h(a), COL_CHN - COL_NAME + 3, row_h(a)), tip);
        }
        pen_tip(p, rect_make(COL_CHN, l.header.y, NAME_W - COL_CHN, list_h), tip_text(TIP_ARR_COL_CHAN));
        pen_tip(p, rect_make(NAME_W + 1, l.rows.y, view_w - NAME_W - 1, l.rows.h), tip_text(TIP_ARR_EMPTY));
        pen_tip(p, l.vbar, tip_text(TIP_ARR_VSCROLL));
        pen_tip(p, l.hbar, tip_text(TIP_ARR_HSCROLL));
        pen_tip(p, l.zoomh, tip_text(TIP_ARR_ZOOM_H));
        pen_tip(p, l.zoomv, tip_text(TIP_ARR_ZOOM_V));
    }
    Rect parts_area = rect_clip(c, rect_make(c.x + NAME_W + 1, c.y, view_w - NAME_W - 1, c.h));
    /* The grid behind the parts, from faint to firm so the empty space reads as time without competing with the parts:
     * a dotted line under each track, a dotted line on every beat, and a solid line at the start of each bar (the
     * bars the ruler labels). Parts are drawn over it. */
    fb_set_clip(fb, parts_area);
    for (int row = 0; row < a->visible_rows; row++) {
        if (a->first_track + row >= a->nvis) break;
        int y = l.rows.y + (row + 1) * row_h(a) - 1;
        for (int x = NAME_W + 1; x < view_w; x += 2) pen_pixel(p, x, y, BLACK);
    }
    if (bar_step == 1)
        for (int bar = first.bar; ; bar++) {
            int start = song_bar_start(song, bar);
            if (x_of(a, start) >= view_w) break;
            BarPos bp;
            song_bar_at(song, start, &bp);
            if (bp.beat_ticks * PX_PER_TICK < 6) continue;
            for (int b = 1; b < bp.num; b++) {
                int x = x_of(a, start + b * bp.beat_ticks);
                if (x >= view_w) break;
                if (x <= NAME_W) continue;
                for (int y = l.rows.y + 1; y < rect_bottom(l.rows); y += 4) pen_pixel(p, x, y, BLACK);
            }
            /* Zoomed in far enough, the divisions the mouse snaps to show too, fainter than the beats (a pixel in eight). */
            int step = a->snap_ticks;
            if (step > 0 && step < bp.beat_ticks && step * PX_PER_TICK >= SUBDIV_MIN_PX)
                for (int t = step; t < bp.bar_ticks; t += step) {
                    if (t % bp.beat_ticks == 0) continue;
                    int x = x_of(a, start + t);
                    if (x >= view_w) break;
                    if (x <= NAME_W) continue;
                    for (int y = l.rows.y + 2; y < rect_bottom(l.rows); y += 8) pen_pixel(p, x, y, BLACK);
                }
        }
    for (int bar = first.bar / bar_step * bar_step; ; bar += bar_step) {
        int x = x_of(a, song_bar_start(song, bar));
        if (x >= view_w) break;
        if (x <= NAME_W) continue;
        pen_vline(p, x, l.rows.y, l.rows.h, BLACK);
    }
    fb_set_clip(fb, c);
    int visible = a->visible_rows;
    for (int row = 0; row < visible; row++) {
        if (a->first_track + row >= a->nvis) break;
        int i = arrange_track_of_row(a, a->first_track + row);
        const Track *t = &song->tracks[i];
        int y = l.rows.y + row * row_h(a), rh = row_h(a), sel = i == a->selected;
        uint32_t ink = sel ? WHITE : BLACK;
        if (sel) p_fill(p, 1, y, NAME_W - 1, rh, BLACK);

        Rect arm = arm_box(a, &l, row), mute = mute_box(a, &l, row);
        if (!t->folder) {                                                  /* (a folder is not recorded into) */
            p_frame(p, arm, ink);
            int armable = t->audio || v->multirecord;
            if (v->armed && (sel || (armable && t->rec_arm))) p_fillr(p, rect_inflate(arm, -2, -2), ink);
            else if (armable && t->rec_arm) p_fillr(p, rect_inflate(arm, -3, -3), ink);                   /* armed, and the Record button not yet: a smaller dot */
        }
        p_frame(p, mute, ink);
        if (t->mute) p_fillr(p, rect_inflate(mute, -1, -1), ink);

        if (t->solo) p_text(p, COL_C + 4, y + (rh - 8) / 2, "S", ink, 1);   /* a soloed track shows an S where the note glyph is */
        else if (t->folder) folder_glyph(p, COL_C + 2, y + (rh - 10) / 2, ink);
        else if (t->drum) p_text(p, COL_C + 4, y + (rh - 8) / 2, "D", ink, 1);   /* and a Drum Track a D */
        else if (t->audio) {                                                     /* an audio track a little waveform */
            static const int bar[4] = {3, 8, 5, 2};
            for (int k = 0; k < 4; k++) p_vline(p, COL_C + 3 + k * 2, y + (rh - bar[k]) / 2, bar[k], ink);
        }
        else note_glyph(p, COL_C + 5, y + (rh - 10) / 2, ink);
        char label[NAME_MAX_LEN + 8], chn[8];
        if (t->folder) snprintf(label, sizeof label, "%s", t->name);
        else snprintf(label, sizeof label, "%02d  %s", i + 1, t->name);
        int indent = t->depth * INDENT_PX, nx = COL_NAME + indent + (t->folder ? 12 : 0);
        fb_set_clip(fb, rect_clip(c, rect_make(c.x + COL_NAME, c.y, COL_CHN - COL_NAME - 3, c.h)));
        if (t->folder) disclosure(p, COL_NAME + indent, y + (rh - 9) / 2, !t->collapsed, ink);
        int boxed = a->auto_view && !t->folder && rh >= 32;                      /* with the automation view on, an audio track has a box for the parameter under its name */
        int taller = (t->port[0] && rh >= 24) || boxed;                      /* a track with an output of its own names it under its name, when there is room */
        p_text(p, nx, taller ? y + 3 : y + (rh - 8) / 2, label, ink, 1);
        if (boxed) {
            Rect box = auto_box(y, rh);
            p_fillr(p, box, WHITE);
            p_frame(p, box, BLACK);
            for (int k = 0; k < 3; k++) p_hline(p, box.x + box.w - 12 + k, box.y + box.h / 2 - 1 + k, 7 - 2 * k, BLACK);
            char lname[24] = "Volume";
            if (!t->audio) lane_long_name(lane_auto(t->midi_lane), lname, sizeof lname);
            else if (t->auto_param == AUTO_PAN) snprintf(lname, sizeof lname, "Pan");
            char *paren = strchr(lname, '(');                                  /* "Mod Wheel (1)": the name alone fits the box */
            if (paren && paren > lname) paren[-1] = 0;
            p_text(p, box.x + 4, box.y + (box.h - FONT_CAP) / 2, lname, BLACK, 1);
            pen_tip(p, box, tip_text(TIP_ARR_AUTO_PARAM));
        } else if (taller) pen_text_small(p, nx + 2, y + rh - 11, strcmp(t->port, PORT_NONE) == 0 ? "No output" : t->port, ink);
        fb_set_clip(fb, c);
        if (!t->folder) {
            channel_label(t, chn, sizeof chn);
            p_text(p, COL_CHN + 3, y + (rh - 8) / 2, chn, ink, 1);
        }

        fb_set_clip(fb, parts_area);
        if (t->folder) {                                                     /* what is inside, as a thin strip of grey blocks, so a closed folder still shows where there is music */
            int end = arr_subtree_end(song, i), by = y + rh / 2 - 3, bh = 6;
            for (int k = i + 1; k < end; k++)
                for (int j = 0; j < song->tracks[k].nparts; j++) {
                    const Part *q = &song->tracks[k].parts[j];
                    int x0 = x_of(a, q->start), x1 = x_of(a, q->start + q->length);
                    if (x1 < NAME_W || x0 >= view_w) continue;
                    x0 = imax(x0, NAME_W + 1);
                    x1 = imin(imax(x1, x0 + 2), view_w);
                    p_fill(p, x0, by, x1 - x0, bh, FACE);
                    p_frame(p, rect_make(x0, by, x1 - x0, bh), BLACK);
                }
        }
        for (int j = 0; j < t->nparts; j++) {
            const Part *part = &t->parts[j];
            Rect block = part_rect(a, &l, part, i);
            if (rect_right(block) < NAME_W || block.x >= view_w) continue;
            /* A part is a white block in a two-pixel frame; the selected ones are inverted, black with white lettering. A muted part is
             * a checkerboard (inverted when selected, with the name on a white tab so it can be read). */
            int selected = arrange_is_selected(a, i, j), silent = !track_audible(song, i) || part->mute;
            uint32_t ink = selected && !silent ? WHITE : BLACK;
            p_fillr(p, block, selected && !silent ? BLACK : WHITE);
            if (part_is_looped(part)) {                                   /* the first pass is the part; the repeats are grey */
                int rx = x_of(a, part->start + part->loop_len);
                if (rx < block.x + 1) rx = block.x + 1;
                if (rect_right(block) - 1 > rx) p_fill(p, rx, block.y + 1, rect_right(block) - 1 - rx, block.h - 2, FACE);
            }
            int waved = part->file[0] && draw_part_wave(p, a, song, v->audio, part, block, view_w, ink);
            draw_part_notes(p, a, part, block, view_w, ink);
            if (part->file[0]) draw_part_fades(p, a, song, part, block, ink);
            if (part->file[0] && selected && block.w >= 4 * FADE_HANDLE + 8 && block.h >= 12 && !a->auto_view)                  /* its fade handles, while it is selected */
                for (int which = 0; which < 2; which++) {
                    Rect hd = fade_handle(a, song, part, block, which);
                    p_fillr(p, hd, WHITE);
                    p_frame(p, hd, BLACK);
                    pen_tip(p, hd, tip_text(which == 0 ? TIP_FADE_HANDLE_IN : TIP_FADE_HANDLE_OUT));
                }
            if (silent) {                                                 /* muted, or not soloed while another is */
                Rect in = rect_inflate(block, -1, -1);
                if (!selected) p_dither(p, in);
                else for (int y = in.y; y < rect_bottom(in); y++)         /* the same checkerboard the other way round */
                    for (int x = in.x; x < rect_right(in); x++) p_fill(p, x, y, 1, 1, ((x + p->ox + y + p->oy) & 1) ? BLACK : WHITE);
            }
            p_frame(p, block, BLACK);
            p_frame(p, rect_inflate(block, -1, -1), BLACK);
            p_vline(p, rect_right(block), block.y + 1, block.h, BLACK);                          /* a one-pixel shadow, right and below: */
            p_hline(p, block.x + 1, rect_bottom(block), block.w, BLACK);                          /* the part stands out from the grid */
            fb_set_clip(fb, rect_clip(parts_area, rect_make(p->ox + block.x + 2, p->oy + block.y + 2, block.w - 4, block.h - 4)));   /* a long name stops at the part's frame */
            int tabbed = (selected && silent) || (waved && block.h < NOTES_MIN_BLOCK_H);                /* (a name over a waveform, on a short block, is on a white tab) */
            if (tabbed) p_fill(p, block.x + 3, block.y + 2, imin(text_width_small(part->name) + 3, imax(0, block.w - 6)), 8, WHITE);      /* (the whole name, as far as the block goes: it was cut at 60 pixels, and the rest was black on the waveform) */
            pen_text_small(p, block.x + 4, block.y + 2, part->name, waved && !(selected && silent) && block.h < NOTES_MIN_BLOCK_H ? BLACK : ink);    /* the small face: a part is only 14 px tall */
            fb_set_clip(fb, parts_area);
            if (part_is_looped(part) && part->loop_len * PX_PER_TICK >= 4) {      /* where the pattern starts over */
                int k = a->scroll_tick > part->start ? (a->scroll_tick - part->start) / part->loop_len : 1;
                for (k = k < 1 ? 1 : k; (long)k * part->loop_len < part->length; k++) {
                    int x = x_of(a, part->start + k * part->loop_len);
                    if (x >= view_w) break;
                    if (x > NAME_W) p_vline(p, x, block.y + 1, block.h - 2, BLACK);
                }
            }
            if (p->tips) {
                Rect area = rect_make(NAME_W + 1, l.rows.y, view_w - NAME_W - 1, l.rows.h);
                char tip[TIP_TEXT];
                snprintf(tip, sizeof tip, "%.40s\n%s", part->name, tip_text(TIP_ARR_PART));
                pen_tip(p, rect_clip(block, area), tip);
                if (block.w >= HANDLE_MIN_PART) {                                     /* later regions sit on top of earlier ones */
                    int hw = handle_w(block);
                    pen_tip(p, rect_clip(rect_make(block.x, block.y, START_EDGE_W, block.h), area), tip_text(TIP_ARR_START));
                    if (part_is_looped(part)) {                                       /* a loop: both corners of its end are the loop handle, and the seam has its own */
                        pen_tip(p, rect_clip(rect_make(rect_right(block) - hw, block.y, hw, block.h), area), tip_text(TIP_ARR_LOOP));
                        pen_tip(p, rect_clip(rect_make(x_of(a, part->start + part->loop_len) - SEAM_GRAB, block.y, 2 * SEAM_GRAB + 1, block.h), area), tip_text(TIP_ARR_SEAM));
                    } else {
                        pen_tip(p, rect_clip(rect_make(rect_right(block) - hw, block.y, hw, block.h / 2), area), tip_text(TIP_ARR_LOOP));
                        pen_tip(p, rect_clip(rect_make(rect_right(block) - hw, block.y + block.h / 2, hw, block.h - block.h / 2), area), tip_text(TIP_ARR_SIZE));
                    }
                }
            }
        }
        fb_set_clip(fb, c);
    }

    draw_auto_envelopes(a, v, p, &l, view_w);

    /* An audio take being recorded: a dithered block on its track from where it began to the playhead. */
    for (int k = 0; v->rec_audio_start >= 0 && k < v->rec_audio_n && k < 16; k++) {
        int rt = v->rec_audio_tracks[k];
        if (rt < 0 || rt >= song->ntracks) continue;
        int row = arrange_row_of_track(a, rt) - a->first_track;
        if (row >= 0 && row < visible) {
            int x0 = imax(NAME_W + 1, x_of(a, v->rec_audio_start)), x1 = imin(view_w - 1, x_of(a, (int)v->playhead));
            if (x1 > x0) {
                Rect take = rect_make(x0, l.rows.y + row * row_h(a) + 2, x1 - x0, row_h(a) - 4);
                fb_set_clip(fb, parts_area);
                p_dither(p, take);
                p_frame(p, take, BLACK);
                fb_set_clip(fb, c);
            }
        }
    }

    /* Live feedback: notes appear as they arrive, before the part exists. */
    int rec_row = arrange_row_of_track(a, a->selected) - a->first_track;
    if (v->recording && a->selected < song->ntracks && rec_row >= 0 && rec_row < visible) {
        int y = l.rows.y + rec_row * row_h(a);
        fb_set_clip(fb, parts_area);
        for (int i = 0; i < v->ncapture; i++) {
            const Event *e = &v->capture[i];
            if ((e->b[0] & 0xF0) != 0x90 || e->len < 3 || e->b[2] == 0) continue;
            int x = x_of(a, e->tick);
            if (x >= NAME_W && x < view_w) p_fill(p, x, y + 2, 3, row_h(a) - 4, BLACK);
        }
        fb_set_clip(fb, c);
    }

    /* A track being moved: a bar where it would go, across the list and the parts. */
    if (a->drag == DRAG_TRACK && a->drag_moved) {
        int slot = arrange_row_of_track(a, a->track_to) + (a->track_to > a->track_from ? 1 : 0) - a->first_track;
        int by = l.rows.y + slot * row_h(a);
        if (by >= l.rows.y - 1 && by <= rect_bottom(l.rows)) {
            p_fill(p, 0, by - 1, l.rows.w, 3, BLACK);
        }
    }

    /* Parts being dragged: where they would land. */
    if (a->drag == DRAG_PARTS && a->drag_moved) {
        PartRef refs[ARR_MAX_SEL + 1];
        int n = arrange_selection(a, song, refs, ARR_MAX_SEL + 1), min_start = 0, min_track = 0, max_track = 0;
        for (int k = 0; k < n; k++) {
            int start = song->tracks[refs[k].track].parts[refs[k].part].start;
            if (k == 0 || start < min_start) min_start = start;
            if (k == 0 || refs[k].track < min_track) min_track = refs[k].track;
            if (k == 0 || refs[k].track > max_track) max_track = refs[k].track;
        }
        fb_set_clip(fb, parts_area);
        for (int k = 0; k < n; k++) {
            Rect g;
            ghost_rect(a, song, &l, &song->tracks[refs[k].track].parts[refs[k].part], refs[k].track,
                       min_start, min_track, max_track, &g);
            if (g.y < l.rows.y || g.y >= rect_bottom(l.rows)) continue;
            p_dither(p, g);
            p_frame(p, g, BLACK);
        }
        fb_set_clip(fb, c);
    }

    /* A loop's seam being dragged: where it would be, on each selected looped part. */
    if (a->drag == DRAG_SEAM && a->drag_moved) {
        PartRef refs[ARR_MAX_SEL + 1];
        int n = arrange_selection(a, song, refs, ARR_MAX_SEL + 1);
        fb_set_clip(fb, parts_area);
        for (int k = 0; k < n; k++) {
            const Part *q = &song->tracks[refs[k].track].parts[refs[k].part];
            if (!part_is_looped(q)) continue;
            Rect block = part_rect(a, &l, q, refs[k].track);
            if (block.y < l.rows.y || block.y >= rect_bottom(l.rows)) continue;
            int from = x_of(a, q->start + q->loop_len), to = x_of(a, q->start + q->loop_len + a->drag_dlength);
            p_dither(p, rect_make(imin(from, to), block.y, abs(to - from) + 1, block.h));
            p_vline(p, to, block.y, block.h, BLACK);
            p_vline(p, to + 1, block.y, block.h, BLACK);
        }
        fb_set_clip(fb, c);
    }

    /* Parts having their ends dragged: where the ends would be. */
    if ((a->drag == DRAG_RESIZE || a->drag == DRAG_LOOP || a->drag == DRAG_TRIMSTART) && a->drag_moved) {
        PartRef refs[ARR_MAX_SEL + 1];
        int n = arrange_selection(a, song, refs, ARR_MAX_SEL + 1);
        fb_set_clip(fb, parts_area);
        for (int k = 0; k < n; k++) {
            Part grown = song->tracks[refs[k].track].parts[refs[k].part];
            Rect now = part_rect(a, &l, &grown, refs[k].track);
            if (a->drag == DRAG_TRIMSTART) { grown.start += a->drag_dlength; grown.length = imax(1, grown.length - a->drag_dlength); }
            else grown.length = imax(a->drag == DRAG_LOOP ? part_pattern_len(&grown) : 1, grown.length + a->drag_dlength);
            Rect g = part_rect(a, &l, &grown, refs[k].track);
            if (g.y < l.rows.y || g.y >= rect_bottom(l.rows)) continue;
            if (g.w > now.w && a->drag == DRAG_TRIMSTART) p_dither(p, rect_make(g.x, g.y, now.x - g.x, g.h));
            else if (g.w > now.w) p_dither(p, rect_make(rect_right(now), g.y, g.w - now.w, g.h));
            else if (g.w < now.w) {                                       /* shorter: the part being cut off is a checkerboard, so it shows on a selected (black) part */
                if (a->drag == DRAG_TRIMSTART) p_dither(p, rect_make(now.x, g.y, g.x - now.x, g.h));
                else p_dither(p, rect_make(rect_right(g), g.y, now.w - g.w, g.h));
            }
            p_frame(p, g, BLACK);
            if (g.w < now.w && g.w > 4) p_frame(p, rect_inflate(g, -1, -1), WHITE);   /* and the new outline has a white side too */
        }
        fb_set_clip(fb, c);
    }

    /* The rubber band. */
    if ((a->drag == DRAG_BAND || a->drag == DRAG_ZBAND || a->drag == DRAG_BRUSH) && a->band.w > 0) {
        Rect b = rect_make(a->band.x - c.x, a->band.y - c.y, a->band.w, a->band.h);
        fb_set_clip(fb, parts_area);
        p_frame(p, b, BLACK);
        fb_set_clip(fb, c);
    }

    a->lane_toggle[0] = a->lane_toggle[1] = rect_make(0, 0, 0, 0);
    if (l.lane.h > 0) { fb_set_clip(fb, c); draw_tempo_lane(a, v, p, &l, view_w); fb_set_clip(fb, c); draw_sig_lane(a, v, p, &l, view_w); fb_set_clip(fb, c); }

    /* A file on its way in from outside: a dotted line where it would start, and the audio track it would go on framed (none framed: it would be a new track). */
    if (v->drop_tick >= 0) {
        int dx = x_of(a, v->drop_tick);
        if (dx >= NAME_W && dx < view_w) {
            int top = l.header.y + 1, bottom = rect_bottom(l.rows);
            for (int y = top; y < bottom; y += 2) { p_hline(p, dx, y, 2, BLACK); }
            fb_triangle_v(fb, p->ox + dx - 3, p->oy + top, 8, 4, 1, BLACK);
        }
        if (v->drop_track >= 0) {
            int row = arrange_row_of_track(a, v->drop_track) - a->first_track;
            if (row >= 0 && row < a->visible_rows) {
                Rect lane = rect_make(NAME_W + 1, l.rows.y + row * row_h(a), l.rows.w - NAME_W - 1, row_h(a));
                p_frame(p, lane, BLACK);
            }
        }
        if (v->drop_len > 0 && dx < view_w) {                                    /* the region itself, as a dotted outline from there to where the file ends, on its track's row (or the empty row below the last track, where a new one would go) */
            int row = v->drop_track >= 0 ? arrange_row_of_track(a, v->drop_track) - a->first_track : a->nvis - a->first_track;
            int x0 = imax(dx, NAME_W + 1), x1 = imin(x_of(a, v->drop_tick + v->drop_len), view_w - 1);
            if (row >= 0 && row < a->visible_rows && x1 > x0) {
                Rect box = rect_make(x0, l.rows.y + row * row_h(a) + 2, x1 - x0, row_h(a) - 4);
                p_fillr(p, box, WHITE);
                for (int x = box.x; x < rect_right(box); x += 2) { p_fill(p, x, box.y, 1, 1, BLACK); p_fill(p, x, rect_bottom(box) - 1, 1, 1, BLACK); }
                for (int y = box.y; y < rect_bottom(box); y += 2) { p_fill(p, box.x, y, 1, 1, BLACK); p_fill(p, rect_right(box) - 1, y, 1, 1, BLACK); }
                if (v->drop_name && box.w > 12) {
                    fb_set_clip(fb, rect_clip(rect_make(p->ox + box.x + 2, p->oy + box.y + 1, box.w - 4, box.h - 2), c));
                    pen_text_small(p, box.x + 3, box.y + (box.h - 7) / 2, v->drop_name, BLACK);
                    fb_set_clip(fb, c);
                }
            }
        }
    }

    /* The playhead. */
    int px = x_of(a, (int)v->playhead);
    if (px >= NAME_W && px < view_w) {                                          /* two pixels wide, with a white pixel either side, so a bar line under it does not hide it */
        int top = l.header.y + 1, len = (l.lane.h > 0 ? rect_bottom(l.sig) : rect_bottom(l.rows)) - l.header.y - 1;
        if (px - 1 > NAME_W) p_vline(p, px - 1, top, len, WHITE);
        p_vline(p, px, top, len, BLACK);
        if (px + 1 < view_w) { p_vline(p, px + 1, top, len, BLACK); if (px + 2 < view_w) p_vline(p, px + 2, top, len, WHITE); }
        int hy = rect_bottom(l.header) - 7;                                     /* a pointer head in the ruler: the handle to drag it by */
        for (int r = 0; r < 4; r++) {
            int x0 = px - 3 + r, w = 8 - 2 * r;
            if (x0 < NAME_W) { w -= NAME_W - x0; x0 = NAME_W; }
            if (x0 + w > view_w) w = view_w - x0;
            if (w > 0) p_hline(p, x0, hy + r, w, BLACK);
        }
    }

    /* Scroll bars. */
    double visible_tracks = a->nvis > visible ? (double)visible / a->nvis : 1.0;
    int extent = extent_ticks(a, song);
    chrome_vscrollbar(fb, rect_make(c.x + l.vbar.x, c.y + l.vbar.y, l.vbar.w, l.vbar.h),
                      chrome_scroll_fraction(a->first_track, a->nvis, visible), visible_tracks);
    chrome_hscrollbar(fb, rect_make(c.x + l.hbar.x, c.y + l.hbar.y, l.hbar.w, l.hbar.h),
                      extent > a->view_ticks ? (double)a->scroll_tick / (extent - a->view_ticks) : 0.0,
                      (double)a->view_ticks / extent);
    if (l.zoomh.w > 0) chrome_zoom_slider(fb, rect_make(c.x + l.zoomh.x, c.y + l.zoomh.y, l.zoomh.w, l.zoomh.h), 0, NTIME_ZOOMS, time_zoom_index(a));
    if (l.zoomv.h > 0) chrome_zoom_slider(fb, rect_make(c.x + l.zoomv.x, c.y + l.zoomv.y, l.zoomv.w, l.zoomv.h), 1, NROW_HEIGHTS, row_height_index(a));
    p_fillr(p, l.corner, FACE);
    p_frame(p, l.corner, BLACK);

    /* The bar runs under the Track Info pane too, the whole width of the window, and what is on it is centred in that. */
    int under = c.x - whole.x;
    Rect bar = rect_make(-under, l.transport.y, c.w + under, l.transport.h);
    fb_set_clip(fb, rect_make(0, 0, 0, 0));                                   /* a first pass that draws nothing, to measure */
    Pen dry = *p;
    dry.tips = NULL;
    g_transport_measuring = 1;
    int used = draw_transport(a, v, &dry, bar, 0) - bar.x - 6;
    int stacked = used > bar.w - 12;                                          /* too wide for one row: two, as Cubase's was */
    if (stacked) used = draw_transport_stacked(a, v, &dry, bar, 0) - bar.x - 6;
    g_transport_measuring = 0;
    fb_set_clip(fb, rect_make(whole.x, c.y + bar.y, whole.w, bar.h));
    int shift = bar.w - used - 12 > 0 ? (bar.w - used - 12) / 2 : 0;
    if (stacked) draw_transport_stacked(a, v, p, bar, shift);
    else draw_transport(a, v, p, bar, shift);
    fb_reset_clip(fb);
}

/* -- mouse ---------------------------------------------------------------- */

static ArrangeEvent none_event(void) { return (ArrangeEvent){AR_NONE, 0, 0, 0, 0}; }

/* -- the tools --------------------------------------------------------------------------------------------------------------- */

/* A fade's length as the pointer sets it: from the region's start (the fade in) or its end (the fade out) to the pointer, to the Snap setting, in microseconds through the tempo map. */
static int fade_len_us(const Arrange *a, const Song *song, const Part *part, int which, int lx) {
    int tick = snap_to(tick_of(a, lx), snap_of(a, song));
    int len = which == 0 ? tick - part->start : part_end(part) - tick;
    if (len < 0) len = 0;
    if (len > part->length) len = part->length;
    double secs = which == 0 ? song_seconds_at(song, part->start + len) - song_seconds_at(song, part->start)
                             : song_seconds_at(song, part_end(part)) - song_seconds_at(song, part_end(part) - len);
    return (int)lround(secs * 1e6);
}

/* A press on part `j` of track `i` with a tool in hand: the eraser removes it, the scissors cut it where the pointer is, the fade tool takes hold of the nearer end of an audio region
 * (the pencil does nothing on a part; the trim tool is the pointer's own end handles, in the press code). */
/* The bar line nearest to a tick. */
static int nearest_bar(const Song *song, int tick) {
    BarPos bar;
    song_bar_at(song, tick < 0 ? 0 : tick, &bar);
    return tick - bar.bar_start < bar.bar_ticks - (tick - bar.bar_start) ? bar.bar_start : bar.bar_start + bar.bar_ticks;
}

/* The brush's stroke as the part it would make: from the nearer bar of where it began to the nearer bar of where it is, at least one bar, and not into another part of the track. */
static void brush_span(const Arrange *a, const Song *song, int *start, int *length) {
    int from = a->brush_from, to = a->brush_to, s = from < to ? from : to, e = from < to ? to : from;
    if (e <= s && a->brush_pencil) { *start = s; *length = 0; return; }                   /* (the Pencil: nothing until it is dragged) */
    if (e <= s) {
        BarPos bar;
        song_bar_at(song, s, &bar);
        e = bar.bar_start + bar.bar_ticks > s ? bar.bar_start + bar.bar_ticks : s + song->ppqn * 4;
        if (e <= s) e = s + song->ppqn * 4;
    }
    const Track *t = &song->tracks[a->brush_track];
    for (int i = 0; i < t->nparts; i++) {
        const Part *q = &t->parts[i];
        if (q->start <= s && part_end(q) > s) { *start = s; *length = 0; return; }       /* it begins on a part: nothing */
        if (q->start > s && q->start < e) e = q->start;
    }
    *start = s;
    *length = e - s;
}

/* Take hold of a region's fade in (out 0) or fade out (1): the pointer then sets its length (see fade_drag). */
static void begin_fade_drag(Arrange *a, const Part *part, int i, int j, int out) {
    arrange_select_none(a);
    a->selected = i;
    a->selected_part = j;
    a->drag = DRAG_FADE;
    a->drag_moved = 0;
    a->fade_track = i;
    a->fade_part = j;
    a->fade_out = out;
    a->fade_us = out ? part->fade_out_us : part->fade_in_us;
    a->fade_pushed = 0;
}

static int row_at(const Arrange *a, const Layout *l, int ly);

/* The Eraser and the Glue are strokes: the parts the pointer crosses are chosen (they show selected) and the tool does its work on all of them when the button comes up. */
static int stroke_add(Arrange *a, const Song *song, const Layout *l, int lx, int ly) {
    int row = row_at(a, l, ly);
    if (row < 0 || row >= a->visible_rows || a->first_track + row >= a->nvis || lx < NAME_W) return 0;
    int i = arrange_track_of_row(a, a->first_track + row);
    if (a->tool == TOOL_GLUE && song->tracks[i].audio) return 0;                    /* (audio regions are not glued) */
    for (int j = song->tracks[i].nparts - 1; j >= 0; j--)
        if (rect_contains(part_rect(a, l, &song->tracks[i].parts[j], i), lx, ly)) { sel_add(a, i, j); return 1; }
    return 0;
}

/* The Eraser deletes as it goes (the app does it, from the selection the stroke has made); the first deletion is the stroke's undo step. */
static ArrangeEvent stroke_erase_event(Arrange *a) {
    if (a->tool != TOOL_ERASER || a->nsel == 0) return none_event();
    ArrangeEvent e = {AR_TOOL_ERASE, -1, 0, 0, a->stroke_pushed ? 0 : 1};                /* (tick2: the first deletion of the stroke) */
    a->stroke_pushed = 1;
    return e;
}

static ArrangeEvent stroke_begin(Arrange *a, const Song *song, const Layout *l, int lx, int ly) {
    arrange_select_none(a);
    a->drag = DRAG_STROKE;
    a->drag_moved = 0;
    a->stroke_pushed = 0;
    a->stroke_x = lx;
    a->stroke_y = ly;
    stroke_add(a, song, l, lx, ly);
    return stroke_erase_event(a);
}

static ArrangeEvent tool_press(Arrange *a, const Song *song, int i, int j, const Layout *l, int lx, int ly) {
    const Part *part = &song->tracks[i].parts[j];
    switch (a->tool) {
    case TOOL_ERASER: case TOOL_GLUE: { ArrangeEvent e = stroke_begin(a, song, l, lx, ly); a->selected = i; return e; }
    case TOOL_MUTE: return (ArrangeEvent){AR_TOOL_MUTE, i, j, 0, 0};
    case TOOL_SCISSORS: {
        int tick = snap_to(tick_of(a, lx), snap_of(a, song));
        if (tick <= part->start || tick >= part_end(part)) return none_event();
        return (ArrangeEvent){AR_TOOL_SPLIT, i, j, tick, 0};
    }
    case TOOL_FADE: {
        if (!part->file[0]) return none_event();
        Rect block = part_rect(a, l, part, i);
        begin_fade_drag(a, part, i, j, lx >= block.x + block.w / 2);
        return none_event();
    }
    default: return none_event();
    }
}

/* The fade tool's pointer moves: the length it would now be, sent when it changes. */
static ArrangeEvent fade_drag(Arrange *a, const Song *song, int lx) {
    if (a->fade_track < 0 || a->fade_track >= song->ntracks || a->fade_part < 0 || a->fade_part >= song->tracks[a->fade_track].nparts) return none_event();
    const Part *part = &song->tracks[a->fade_track].parts[a->fade_part];
    int us = fade_len_us(a, song, part, a->fade_out, lx);
    if (us == a->fade_us) return none_event();
    a->fade_us = us;
    a->drag_moved = 1;
    ArrangeEvent e = {AR_FADE, a->fade_track, a->fade_part, us, a->fade_out | (a->fade_pushed ? 0 : 2)};
    a->fade_pushed = 1;
    return e;
}

/* The track row under content-local y (may be negative or past the last track). */
static int row_at(const Arrange *a, const Layout *l, int ly) {
    int d = ly - l->rows.y;
    return a->first_track + (d >= 0 ? d / row_h(a) : -((-d + row_h(a) - 1) / row_h(a)));
}

/* Where the selected parts would land: how far the tick under the pointer has moved, snapped, and the row
 * under it. Then the same limits arr_move_parts applies: nothing before tick 0, nothing above the first
 * track, and no further below the last than one new track. */
static void update_parts_drag(Arrange *a, const Song *song, const Layout *l, int lx, int ly) {
    int snap = snap_of(a, song);
    a->drag_dtick = (int)lround((double)(tick_of(a, lx) - a->press_tick) / snap) * snap;
    a->drag_dtrack = row_at(a, l, ly) - a->press_row;                          /* in rows of the list as shown */
    PartRef refs[ARR_MAX_SEL + 1];
    int n = arrange_selection(a, song, refs, ARR_MAX_SEL + 1), min_start = 0, min_row = 0, max_row = 0;
    for (int k = 0; k < n; k++) {
        int start = song->tracks[refs[k].track].parts[refs[k].part].start, row = arrange_row_of_track(a, refs[k].track);
        if (k == 0 || start < min_start) min_start = start;
        if (k == 0 || row < min_row) min_row = row;
        if (k == 0 || row > max_row) max_row = row;
    }
    if (n) {
        if (min_start + a->drag_dtick < 0) a->drag_dtick = -min_start;
        if (min_row + a->drag_dtrack < 0) a->drag_dtrack = -min_row;
        if (max_row + a->drag_dtrack > a->nvis) a->drag_dtrack = a->nvis - max_row;
    }
    note_reach(a, song);
}

/* How much longer (or shorter) a part's end would be: the end follows the tick under the pointer, snapped,
 * and never goes below one grid step. */
static void update_end_drag(Arrange *a, const Song *song, int lx) {
    if (a->selected >= song->ntracks || a->selected_part < 0 || a->selected_part >= song->tracks[a->selected].nparts) return;
    const Part *main = &song->tracks[a->selected].parts[a->selected_part];
    int snap = snap_of(a, song), end = part_end(main);
    int target = snap_to(end + tick_of(a, lx) - a->press_tick, snap);
    int least = imin(snap, main->length);
    if (a->drag == DRAG_LOOP) least = part_pattern_len(main);                 /* the loop handle stops at the pattern */
    a->drag_dlength = imax(target - end, least - main->length);
    if (a->drag != DRAG_LOOP) {                                                /* an audio region stops at the end of its file, whatever else is selected with it */
        PartRef refs[ARR_MAX_SEL + 1];
        int n = arrange_selection(a, song, refs, ARR_MAX_SEL + 1);
        for (int i = 0; i < n; i++) {
            const Part *q = &song->tracks[refs[i].track].parts[refs[i].part];
            int room = audio_part_max_length(song, a->audio, q);
            if (room != INT_MAX && a->drag_dlength > room - q->length) a->drag_dlength = imax(room - q->length, least - main->length);
        }
    }
    note_reach(a, song);
}

/* How much longer (or shorter) the loops' patterns would be: the seam follows the tick under the pointer, snapped; no pattern under a step (or a tick), and an audio pattern no longer than what is left of its file. */
static void update_seam_drag(Arrange *a, const Song *song, int lx) {
    if (a->selected >= song->ntracks || a->selected_part < 0 || a->selected_part >= song->tracks[a->selected].nparts) return;
    const Part *main = &song->tracks[a->selected].parts[a->selected_part];
    int snap = snap_of(a, song), seam = main->start + main->loop_len;
    int d = snap_to(seam + tick_of(a, lx) - a->press_tick, snap) - seam;
    PartRef refs[ARR_MAX_SEL + 1];
    int n = arrange_selection(a, song, refs, ARR_MAX_SEL + 1);
    for (int i = 0; i < n; i++) {
        const Part *q = &song->tracks[refs[i].track].parts[refs[i].part];
        if (!part_is_looped(q)) continue;
        d = imax(d, imin(snap, q->loop_len) - q->loop_len);
        int room = audio_part_file_ticks(song, a->audio, q);
        if (room != INT_MAX) d = imin(d, imax(room, 1) - q->loop_len);
    }
    a->drag_dlength = d;
}

/* How much later (or earlier) the starts would be: the start of the part grabbed follows the pointer, snapped, and the whole
 * selection takes the same step, held so that none starts before 0 or is left under a grid step. */
static void update_start_drag(Arrange *a, const Song *song, int lx) {
    if (a->selected >= song->ntracks || a->selected_part < 0 || a->selected_part >= song->tracks[a->selected].nparts) return;
    const Part *main = &song->tracks[a->selected].parts[a->selected_part];
    int snap = snap_of(a, song);
    int d = snap_to(main->start + tick_of(a, lx) - a->press_tick, snap) - main->start;
    PartRef refs[ARR_MAX_SEL + 1];
    int n = arrange_selection(a, song, refs, ARR_MAX_SEL + 1);
    for (int i = 0; i < n; i++) {
        const Part *q = &song->tracks[refs[i].track].parts[refs[i].part];
        d = imax(d, -q->start);
        int span = part_is_looped(q) ? q->loop_len : q->length;                                   /* (a loop's pattern is what is trimmed) */
        d = imin(d, span - imin(snap, span));
        if (q->file[0] && q->file_offset_us < INT64_MAX / 2) {                 /* an audio region's start cannot go back past the start of its file */
            double base = song_seconds_at(song, q->start);
            long lowest = (long)ceil(song_tick_at(song, base - (double)q->file_offset_us / 1e6) - 1e-9) - q->start;
            if (d < lowest) d = (int)lowest;
        }
    }
    a->drag_dlength = d;
}

/* The rubber band, and the parts it picks (canvas coordinates, like the band itself). */
static void update_band(Arrange *a, const Song *song, const Layout *l, int x, int y) {
    int ax = a->content.x + x_of(a, a->band_tick);
    int ay = a->content.y + l->rows.y + (int)lround((a->band_row - a->first_track) * row_h(a));
    int x0 = imin(ax, x), y0 = imin(ay, y);
    a->band = rect_make(x0, y0, imax(1, abs(x - ax)), imax(1, abs(y - ay)));
    Rect band = rect_make(a->band.x - a->content.x, a->band.y - a->content.y, a->band.w, a->band.h);
    arrange_select_none(a);
    for (int k = 0; k < a->nbase; k++) sel_add(a, a->base[k].track, a->base[k].part);
    for (int row = 0; row < a->visible_rows; row++) {
        if (a->first_track + row >= a->nvis) break;
        int i = arrange_track_of_row(a, a->first_track + row);
        for (int j = 0; j < song->tracks[i].nparts; j++) {
            Rect r = part_rect(a, l, &song->tracks[i].parts[j], i);
            if (rect_clip(r, band).w > 0 && rect_clip(r, band).h > 0) sel_add(a, i, j);
        }
    }
}

/* The pointer, held near an edge of the parts area, scrolls the view: a step, and faster the further out
 * it is. Returns 1 if the view moved. */
static int edge_scroll(Arrange *a, const Song *song, const Layout *l, int lx, int ly) {
    int before_tick = a->scroll_tick, before_track = a->first_track;
    int step = imax(1, (int)(EDGE_STEP / PX_PER_TICK));
    if (lx < NAME_W + EDGE_PX) {
        int over = imin(NAME_W + EDGE_PX - lx, EDGE_MAX_OVER);
        a->scroll_tick -= step + (int)((over / 2) / PX_PER_TICK);
    } else if (lx > l->rows.w - EDGE_PX) {
        int over = imin(lx - (l->rows.w - EDGE_PX), EDGE_MAX_OVER);
        a->scroll_tick += step + (int)((over / 2) / PX_PER_TICK);
    }
    if (ly < l->rows.y + EDGE_PX) a->first_track--;
    else if (ly > rect_bottom(l->rows) - EDGE_PX) a->first_track++;
    clamp_scroll(a, song);
    return a->scroll_tick != before_tick || a->first_track != before_track;
}

int arrange_autoscroll(Arrange *a, const Song *song, int x, int y) {
    if (!a->drag_moved) return 0;
    if (a->drag == DRAG_TRACK) {                                  /* a track pulled past the top or bottom of the list: the list scrolls */
        Layout l = layout(a, a->content.w, a->content.h);
        int ly = y - a->content.y, before = a->first_track;
        if (ly < l.rows.y + EDGE_PX) a->first_track--;
        else if (ly > rect_bottom(l.rows) - EDGE_PX) a->first_track++;
        clamp_scroll(a, song);
        if (a->first_track == before) return 0;
        a->track_to = arrange_track_of_row(a, imax(0, imin(row_at(a, &l, ly), a->nvis - 1)));
        return 1;
    }
    if (a->drag != DRAG_PARTS && a->drag != DRAG_RESIZE && a->drag != DRAG_LOOP && a->drag != DRAG_SEAM && a->drag != DRAG_TRIMSTART && a->drag != DRAG_BAND) return 0;
    Layout l = layout(a, a->content.w, a->content.h);
    int lx = x - a->content.x, ly = y - a->content.y;
    if (!edge_scroll(a, song, &l, lx, ly)) return 0;
    switch (a->drag) {
    case DRAG_PARTS: update_parts_drag(a, song, &l, lx, ly); break;
    case DRAG_RESIZE: case DRAG_LOOP: update_end_drag(a, song, lx); break;
    case DRAG_TRIMSTART: update_start_drag(a, song, lx); break;
    case DRAG_SEAM: update_seam_drag(a, song, lx); break;
    case DRAG_BAND: update_band(a, song, &l, x, y); break;
    default: break;
    }
    return 1;
}

/* A press or drag on a zoom slider: the zoom goes to the step nearest the pointer, about the middle of the view (or the top of the tracks). */
static void zoom_slider_drag(Arrange *a, const Song *song, const Layout *l, int lx, int ly) {
    if (a->drag == DRAG_HZOOM) {
        zoom_time_to(a, chrome_zoom_hit(l->zoomh, 0, NTIME_ZOOMS, lx, ly), -1);
        clamp_scroll(a, song);
    } else {
        rows_zoom_to(a, chrome_zoom_hit(l->zoomv, 1, NROW_HEIGHTS, lx, ly), -1);
        clamp_scroll(a, song);
    }
}

static void scroll_bar_press(Arrange *a, const Song *song, const Layout *l, int vertical, int lx, int ly) {
    int rows = a->visible_rows, ntracks = a->nvis;
    (void)song;
    if (vertical) {
        double vis = ntracks > rows ? (double)rows / ntracks : 1.0;
        ScrollGeom g = chrome_vscroll_geom(l->vbar, chrome_scroll_fraction(a->first_track, ntracks, rows), vis);
        switch (chrome_scroll_hit(g, l->vbar, 1, lx, ly)) {
        case SB_BACK: a->first_track--; break;
        case SB_FORWARD: a->first_track++; break;
        case SB_PAGE_BACK: a->first_track -= rows; break;
        case SB_PAGE_FORWARD: a->first_track += rows; break;
        case SB_THUMB: a->drag = DRAG_VTHUMB; a->grab = ly - g.thumb_pos; break;
        default: break;
        }
    } else {
        int extent = extent_ticks(a, song), beat = song->ppqn;
        ScrollGeom g = chrome_hscroll_geom(l->hbar, extent > a->view_ticks ? (double)a->scroll_tick / (extent - a->view_ticks) : 0.0,
                                           (double)a->view_ticks / extent);
        switch (chrome_scroll_hit(g, l->hbar, 0, lx, ly)) {
        case SB_BACK: a->scroll_tick -= beat; break;
        case SB_FORWARD: a->scroll_tick += beat; break;
        case SB_PAGE_BACK: a->scroll_tick -= a->view_ticks - beat; break;
        case SB_PAGE_FORWARD: a->scroll_tick += a->view_ticks - beat; break;
        case SB_THUMB: a->drag = DRAG_HTHUMB; a->grab = lx - g.thumb_pos; break;
        default: break;
        }
    }
    clamp_scroll(a, song);
}

/* A press on the pane's knob or fader: a double-click puts the value back (pan centre, volume 0 dB); otherwise it takes hold of it, the fader jumping to the pointer if the press
 * was not on its thumb. */
static ArrangeEvent gain_press(Arrange *a, const Song *song, int field, int y) {
    int t = a->selected;
    if (t < 0 || t >= song->ntracks) return none_event();
    if (!song->tracks[t].audio) {                                                 /* a MIDI track's: 0-127, double-click for the middle and 100 */
        int pan = field == PANE_PAN, vol, pv, vs, ps;
        midi_levels(&song->tracks[t], &vol, &pv, &vs, &ps);
        int value = pan ? pv : vol;
        double now = clock_now();
        int again = a->last_gain_field == field + 1 && now - a->last_gain_time < 0.4;
        a->last_gain_field = field + 1;
        a->last_gain_time = now;
        if (again) { a->last_gain_time = 0; return (ArrangeEvent){AR_TRACK_GAIN, t, pan, pan ? 64 : 100, 1}; }
        a->drag = pan ? DRAG_PAN : DRAG_VOLUME;
        a->gain_start = a->gain_cur = value;
        a->gain_press_y = y;
        a->gain_pushed = 0;
        a->gain_grab = 0;
        a->gain_touch_track = 0;
        if (!pan) {
            int ty = midi_fader_y(a->fader_top, a->fader_bottom, value);
            if (abs(y - ty) <= THUMB_H / 2 + 1) a->gain_grab = ty - y;
            else {
                int v = midi_fader_value(a->fader_top, a->fader_bottom, y);
                a->gain_cur = v;
                a->gain_pushed = 1;
                return (ArrangeEvent){AR_TRACK_GAIN, t, 0, v, 1};
            }
        }
        return none_event();
    }
    int pan = field == PANE_PAN, value = pan ? song->tracks[t].pan : song->tracks[t].volume;
    const Track *tk = &song->tracks[t];
    int lane = tk->nautom[pan ? AUTO_PAN : AUTO_VOLUME] > 0 && !(tk->auto_live & (pan ? 2 : 1));
    if (lane && tk->auto_mode == AUTO_READ) return none_event();                                          /* automated: the envelope sets it (View > Show Automation), not this */
    if (lane) value = (int)lround(auto_value_curve(tk->autom[pan ? AUTO_PAN : AUTO_VOLUME], tk->nautom[pan ? AUTO_PAN : AUTO_VOLUME], a->playhead_tick, value, tk->auto_smooth));       /* (what the control shows: the envelope where the song is) */
    double now = clock_now();
    int again = a->last_gain_field == field + 1 && now - a->last_gain_time < 0.4;
    a->last_gain_field = field + 1;
    a->last_gain_time = now;
    if (again) {
        a->last_gain_time = 0;
        return (ArrangeEvent){AR_TRACK_GAIN, t, pan, 0, 1};
    }
    a->drag = pan ? DRAG_PAN : DRAG_VOLUME;
    a->gain_start = a->gain_cur = value;
    a->gain_press_y = y;
    a->gain_pushed = 0;
    a->gain_grab = 0;
    if (tk->auto_mode != AUTO_READ) { a->gain_touch_track = t + 1; a->gain_touch_param = pan ? 1 : 0; }     /* (writing: letting go is told) */
    if (!pan) {
        int ty = fader_y(a->fader_top, a->fader_bottom, value);
        if (abs(y - ty) <= THUMB_H / 2 + 1) a->gain_grab = ty - y;
        else {
            int v = fader_value(a->fader_top, a->fader_bottom, y);
            a->gain_cur = v;
            a->gain_pushed = 1;
            return (ArrangeEvent){AR_TRACK_GAIN, t, 0, v, 1};
        }
    }
    if (tk->auto_mode != AUTO_READ) { a->gain_pushed = 1; return (ArrangeEvent){AR_TRACK_GAIN, t, pan, value, 1}; }        /* touching is writing what is there, however little the control is moved */
    return none_event();
}

ArrangeEvent arrange_mouse_down(Arrange *a, const Song *song, int x, int y, int mods) {
    ArrangeEvent none = none_event();
    a->auto_sel_track = -1;                                                       /* (a press on a point makes it the chosen one again) */
    for (int i = 0; i < PANE_FIELDS; i++)
        if (a->pane_field[i].w > 0 && rect_contains(a->pane_field[i], x, y)) {
            if (i == PANE_PAN || i == PANE_VOLUME) return gain_press(a, song, i, y);
            if (i == PANE_TOGGLE) a->pane_collapsed = !a->pane_collapsed;
            return (ArrangeEvent){AR_PANE, i, 0, 0, 0};
        }
    for (int i = 0; i < 2; i++)                                                  /* the arrow of a global lane: fold it away, or bring it back */
        if (a->lane_toggle[i].w > 0 && rect_contains(a->lane_toggle[i], x, y)) {
            if (i == 0) a->tempo_collapsed = !a->tempo_collapsed; else a->sig_collapsed = !a->sig_collapsed;
            a->drag = DRAG_NONE;
            tsel_clear(a);
            return (ArrangeEvent){AR_LANE_TOGGLE, i, 0, 0, 0};
        }
    if (rect_contains(a->pane, x, y)) return none;                              /* the rest of the pane is only paper */
    Rect c = a->content;
    if (!rect_contains(a->full, x, y)) return none;
    a->drag = DRAG_NONE;
    a->drag_moved = 0;

    for (int i = 0; i < TRANSPORT_BUTTONS; i++)
        if (rect_contains(a->button[i], x, y)) {
            a->pressed = i;
            return (ArrangeEvent){AR_BUTTON, i, 0, 0, 0};
        }
    for (int i = 0; i < 2; i++)
        if (rect_contains(a->bend_btn[i], x, y)) { a->bend_held = i == 0 ? -1 : 1; return (ArrangeEvent){AR_BEND, a->bend_held, 0, 0, 0}; }
    if (rect_contains(a->tempo_field, x, y)) return (ArrangeEvent){AR_EDIT_TEMPO, 0, 0, 0, 0};
    if (rect_contains(a->sig_field, x, y)) return (ArrangeEvent){AR_EDIT_SIGNATURE, 0, 0, 0, 0};
    if (!rect_contains(c, x, y)) return none;                                   /* (what is left of the transport bar, under the pane, is only paper) */

    Layout l = layout(a, c.w, c.h);
    int lx = x - c.x, ly = y - c.y;
    if (rect_contains(l.zoomh, lx, ly)) { a->drag = DRAG_HZOOM; zoom_slider_drag(a, song, &l, lx, ly); return none; }
    if (rect_contains(l.zoomv, lx, ly)) { a->drag = DRAG_VZOOM; zoom_slider_drag(a, song, &l, lx, ly); return none; }
    if (rect_contains(l.vbar, lx, ly)) { scroll_bar_press(a, song, &l, 1, lx, ly); return none; }
    if (rect_contains(l.hbar, lx, ly)) { scroll_bar_press(a, song, &l, 0, lx, ly); return none; }
    if (l.lane.h > 0 && !a->tempo_collapsed && lx >= 0 && lx < l.lane.w && ly >= l.lane.y - 1 && ly < l.lane.y + 3) {           /* the lane's top edge: drag it to resize the lane (not a folded one) */
        a->drag = DRAG_TLANE;
        a->drag_moved = 0;
        a->press_y = y;
        return none;
    }
    if (l.sig.h > 0 && !a->sig_collapsed && lx > NAME_W && rect_contains(l.sig, lx, ly)) {              /* the Signature lane: click a tag to choose it, double-click it to edit, double-click elsewhere to make a change there */
        tsel_clear(a);
        double now = clock_now();
        for (int k = 0; k < a->nsig_rects; k++)
            if (rect_contains(a->sig_rect[k], x, y)) {
                int idx = a->sig_index[k], twice = a->last_sig_index == idx && now - a->last_sig_time < 0.4;
                a->last_sig_index = twice ? -9 : idx;
                a->last_sig_time = now;
                a->sig_sel = idx;
                if (twice) return idx >= 0 ? (ArrangeEvent){AR_SIG_EDIT, idx, 0, 0, 0} : (ArrangeEvent){AR_SIG_ADD, 0, 0, 0, 0};
                if (idx >= 1) {                                                    /* a change after the first can be dragged to another bar */
                    a->drag = DRAG_SIG;
                    a->drag_moved = 0;
                    a->press_x = x;
                    a->sig_drag_index = idx;
                    a->sig_drag_from = a->sig_drag_bar = song->sigs[idx].bar;
                }
                return none;
            }
        int twice = a->last_sig_index == -2 && now - a->last_sig_time < 0.4;
        a->last_sig_index = twice ? -9 : -2;
        a->last_sig_time = now;
        a->sig_sel = -1;
        if (!twice) return none;
        BarPos at;
        song_bar_at(song, tick_of(a, lx), &at);
        return (ArrangeEvent){AR_SIG_ADD, at.bar, 0, 0, 0};
    }
    a->sig_sel = -1;
    if (!(l.lane.h > 0 && !a->tempo_collapsed && lx > NAME_W && rect_contains(l.lane, lx, ly))) tsel_clear(a);          /* a click anywhere else lets go of the changes */
    if (l.lane.h > 0 && !a->tempo_collapsed && lx > NAME_W && rect_contains(l.lane, lx, ly)) {            /* the tempo lane: a mark, a change, its corner, or empty space to make one */
        int hit = -1;
        for (int i = 0; i < song->ntempos && hit < 0; i++)
            if (abs(x_of(a, song->tempos[i].tick) - lx) <= 6 && abs(lane_y(&l.lane, a->tl_lo, a->tl_hi, song->tempos[i].bpm) - ly) <= 6) hit = i;
        if (hit < 0)                                                                /* the corner of a line and the jump after it: a handle for the glide */
            for (int i = 0; i + 1 < song->ntempos && hit < 0; i++)
                if (abs(x_of(a, song->tempos[i + 1].tick) - lx) <= 4 && abs(lane_y(&l.lane, a->tl_lo, a->tl_hi, song->tempos[i].bpm) - ly) <= 4) {
                    a->last_tpt_index = -1;
                    return (ArrangeEvent){AR_TEMPO_GLIDE, i, 0, 0, 0};
                }
        double now = clock_now();
        if (hit >= 0 && a->last_tpt_index == hit && now - a->last_tpt_time < 0.4) {
            a->last_tpt_index = -1;
            tsel_clear(a);
            tsel_add(a, hit);
            return (ArrangeEvent){AR_TEMPO_EDIT, hit, 0, 0, 0};
        }
        a->last_tpt_index = hit;
        a->last_tpt_time = now;
        a->drag = DRAG_TEMPO;
        a->drag_moved = 0;
        a->press_x = x;
        a->press_y = y;
        if (hit >= 0) {                                                             /* a change: Shift adds it to (or takes it from) the chosen ones, else it is the one chosen */
            if (mods & ARR_MOD_SHIFT) { if (tsel_has(a, hit)) tsel_remove(a, hit); else tsel_add(a, hit); }
            else if (!tsel_has(a, hit) || a->ntsel > 1) { tsel_clear(a); tsel_add(a, hit); }
        } else if (!(mods & ARR_MOD_SHIFT)) tsel_clear(a);
        a->tpt_index = hit;
        a->tpt_new = hit < 0;
        if (hit >= 0) { a->tpt_tick = song->tempos[hit].tick; a->tpt_bpm = song->tempos[hit].bpm; }
        else {                                                                      /* a new change, at the beat nearest the click: it is made when the button comes up, unless the press turns into a rubber band */
            a->tpt_tick = imax(0, snap_to(tick_of(a, lx), song->ppqn));
            a->tpt_bpm = lane_bpm(&l.lane, a->tl_lo, a->tl_hi, ly);
            if (a->tpt_tick == 0) a->tpt_index = 0;                                 /* the very start has its tempo already: this changes it */
        }
        return none;
    }

    if (ly < INFO_H) {                                              /* the info strip: its Rec, Snap and Quantize fields open pop-up menus */
        for (int i = 0; i < 3; i++)
            if (a->info_field[i].w > 0 && rect_contains(a->info_field[i], lx, ly))
                return (ArrangeEvent){AR_OPEN_MENU, i, 0, c.x + a->info_field[i].x, c.y + rect_bottom(a->info_field[i])};
    }
    if (lx >= NAME_W && rect_contains(l.header, lx, ly)) {         /* the ruler: click to go there, drag to set the locators */
        for (int i = 0; i < a->nmarker_rects; i++)
            if (rect_contains(a->marker_rect[i], lx, ly)) {         /* a marker's tag: a click goes there, a drag moves the marker */
                a->drag = DRAG_MARKER;
                a->marker_cur = a->marker_tick[i];
                a->marker_moved = 0;
                a->press_x = lx;
                a->press_tick = tick_of(a, lx) - a->marker_tick[i];        /* where in the tag it was taken hold of */
                return none;
            }
        int on_left = 0, on_right = 0, dl = 0, dr = 0;
        if (a->loc_right > a->loc_left) {
            dl = lx - x_of(a, a->loc_left); dr = x_of(a, a->loc_right) - lx;          /* the left flag points right, the right one left */
            on_left = dl >= -2 && dl <= FLAG_GRAB; on_right = dr >= -2 && dr <= FLAG_GRAB;
        }
        int dp = lx - x_of(a, (int)a->playhead_tick);                               /* the playhead: the line is drawn at dp 0 and 1, with its head across them */
        int on_head = a->playhead_tick >= a->scroll_tick && dp >= -PLAYHEAD_GRAB && dp <= PLAYHEAD_GRAB + 1;
        int on_flag_tip = (on_left || on_right) && ly - l.header.y < 8;              /* (where the flags' triangles are: on one that sits at the playhead, the flag wins) */
        if (on_head && !on_flag_tip) {                                              /* drag it about; the press itself does not move it */
            a->drag = DRAG_PLAYHEAD;
            a->ruler_dragged = 0;
            a->press_x = lx;
            return none;
        }
        if (on_left || on_right) {                                                  /* ...or take hold of one flag and move only that one */
            a->drag = on_left && (!on_right || dl <= dr) ? DRAG_LOC_LEFT : DRAG_LOC_RIGHT;
            a->ruler_dragged = 0;
            a->press_x = lx;
            return none;
        }
        a->drag = DRAG_RULER;
        a->ruler_dragged = 0;
        a->press_x = lx;
        a->press_tick = tick_of(a, lx);
        return (ArrangeEvent){AR_SEEK, 0, 0, snap_to(a->press_tick, song->ppqn / 4), 0};
    }
    if (!rect_contains(l.rows, lx, ly)) return none;

    if (a->tool == TOOL_ZOOM && lx > NAME_W) {                                    /* the Zoom tool: a click zooms in about it (Alt: out), a drag across the tracks zooms to fit what it spans */
        a->drag = DRAG_ZBAND;
        a->drag_moved = 0;
        a->press_x = x;
        a->press_y = y;
        a->band_tick = tick_of(a, lx);
        a->zoom_end_tick = a->band_tick;
        a->band = rect_make(x, y, 0, 0);
        return none;
    }
    for (int row = 0; row < a->visible_rows; row++) {
        if (a->first_track + row >= a->nvis) break;
        int i = arrange_track_of_row(a, a->first_track + row);
        if (rect_contains(mute_box(a, &l, row), lx, ly)) return (ArrangeEvent){AR_TOGGLE_MUTE, i, 0, 0, 0};
        if (!song->tracks[i].folder && rect_contains(rect_make(COL_C, l.rows.y + row * row_h(a), COL_NAME - 3 - COL_C, row_h(a)), lx, ly))     /* the type column: a menu of track types */
            return (ArrangeEvent){AR_TRACK_TYPE, i, 0, c.x + COL_C, c.y + l.rows.y + (row + 1) * row_h(a)};
        if (!song->tracks[i].folder && rect_contains(arm_box(a, &l, row), lx, ly)) {      /* the A box picks the record track; on an audio track it also arms it (several can be) */
            if (a->selected != i) arrange_select_none(a);
            a->selected = i;
            if (song->tracks[i].audio || a->multirecord) return (ArrangeEvent){AR_TOGGLE_ARM, i, 0, 0, 0};
            return none;
        }
        if (a->auto_view && !song->tracks[i].folder && row_h(a) >= 32 && rect_contains(auto_box(l.rows.y + row * row_h(a), row_h(a)), lx, ly))
            return (ArrangeEvent){AR_AUTO_PARAM, i, 0, c.x + COL_NAME + 2, c.y + l.rows.y + row * row_h(a) + row_h(a) - 4};
        if (a->auto_view && song->tracks[i].audio && lx > NAME_W && ly >= l.rows.y + row * row_h(a) && ly < l.rows.y + (row + 1) * row_h(a)) return auto_press(a, song, i, row, &l, lx, ly);
        if (a->auto_view && !song->tracks[i].audio && !song->tracks[i].folder && row_h(a) >= 32 && lx > NAME_W && ly >= l.rows.y + row * row_h(a) && ly < l.rows.y + (row + 1) * row_h(a)) return midi_press(a, song, i, row, &l, lx, ly);
        if (song->tracks[i].audio && a->tool == TOOL_POINTER && !a->auto_view)                  /* the fade handles of a selected audio region */
            for (int j = song->tracks[i].nparts - 1; j >= 0; j--) {
                const Part *q = &song->tracks[i].parts[j];
                if (!q->file[0] || !arrange_is_selected(a, i, j)) continue;
                Rect block = part_rect(a, &l, q, i);
                if (block.w < 4 * FADE_HANDLE + 8 || block.h < 12) continue;
                for (int which = 0; which < 2; which++)
                    if (rect_contains(fade_handle(a, song, q, block, which), lx, ly)) { begin_fade_drag(a, q, i, j, which); return none; }
            }
        if (a->tool != TOOL_POINTER && a->tool != TOOL_TRIM)                          /* a tool takes the region on top (the last of those under the pointer: later ones are drawn over earlier ones) */
            for (int j = song->tracks[i].nparts - 1; j >= 0; j--)
                if (rect_contains(part_rect(a, &l, &song->tracks[i].parts[j], i), lx, ly)) return tool_press(a, song, i, j, &l, lx, ly);
        for (int j = 0; j < song->tracks[i].nparts; j++)
            if (rect_contains(part_rect(a, &l, &song->tracks[i].parts[j], i), lx, ly)) {
                double now = clock_now();
                int again = a->last_click_track == i && a->last_click_part == j && now - a->last_click_time < 0.4;
                int shifted = (mods & ARR_MOD_SHIFT) != 0;
                a->shift_unselect_track = 0;
                if (shifted) {                               /* add to the selection, and drag it (without snapping: Shift is held); one that was in is taken out when let go, if it was only clicked */
                    demote_primary(a);
                    if (arrange_is_selected(a, i, j)) { a->shift_unselect_track = i + 1; a->shift_unselect_part = j; }
                    else sel_add(a, i, j);
                    a->selected = i;
                    a->last_click_track = a->last_click_part = -1;
                    a->drag = DRAG_PARTS;
                    a->press_x = x;
                    a->press_y = y;
                    a->press_tick = tick_of(a, lx);
                    a->press_row = row_at(a, &l, ly);
                    a->drag_dtick = a->drag_dtrack = 0;
                    return none;
                }
                if (!arrange_is_selected(a, i, j)) arrange_select_none(a);   /* a plain click on one of several keeps them, to drag */
                else demote_primary(a);
                a->selected = i;
                a->selected_part = j;
                Rect block = part_rect(a, &l, &song->tracks[i].parts[j], i);
                int handle = handle_at(block, lx, ly);
                if (handle == 2 && part_is_looped(&song->tracks[i].parts[j])) handle = 1;        /* a loop's end is the loop handle, at either corner */
                if (a->tool == TOOL_TRIM) handle = lx < block.x + block.w / 2 ? 3 : 2;           /* the trim tool: the nearer end, anywhere on the part, and never the loop or the seam */
                int seam = !handle && seam_at(a, &song->tracks[i].parts[j], block, lx, ly);
                if (handle || seam) {                        /* an end of the part: drag to loop, or trim either end; or the seam of a loop */
                    a->drag = seam ? DRAG_SEAM : handle == 1 ? DRAG_LOOP : handle == 3 ? DRAG_TRIMSTART : DRAG_RESIZE;
                    a->press_x = x;
                    a->press_tick = tick_of(a, lx);
                    a->drag_dlength = 0;
                    a->last_click_track = a->last_click_part = -1;
                    return none;
                }
                a->last_click_track = i;
                a->last_click_part = j;
                a->last_click_time = again ? 0 : now;        /* a triple-click is not two doubles */
                a->drag = DRAG_PARTS;
                a->press_x = x;
                a->press_y = y;
                a->press_tick = tick_of(a, lx);
                a->press_row = row_at(a, &l, ly);
                a->drag_dtick = a->drag_dtrack = 0;
                return again ? (ArrangeEvent){AR_OPEN_PART, i, j, 0, 0} : none;
            }
        if (ly >= l.rows.y + row * row_h(a) && ly < l.rows.y + (row + 1) * row_h(a) && lx < NAME_W) {
            double now = clock_now();
            if (song->tracks[i].folder && lx >= COL_NAME + song->tracks[i].depth * INDENT_PX - 2 && lx < COL_NAME + song->tracks[i].depth * INDENT_PX + 11)
                return (ArrangeEvent){AR_TOGGLE_FOLDER, i, 0, 0, 0};            /* the triangle: open or close it */
            int col = lx >= COL_CHN ? 2 : lx >= COL_NAME - 3 ? 1 : 0;          /* 1: the name, 2: the channel */
            int again = col && a->last_name_track == i && a->last_name_col == col && now - a->last_name_time < 0.4;
            a->last_name_track = i;
            a->last_name_col = col;
            a->last_name_time = again ? 0 : now;
            a->selected = i;
            arrange_select_none(a);
            if (again) return (ArrangeEvent){col == 2 ? AR_EDIT_CHANNEL : AR_RENAME_TRACK, i, 0, 0, 0};
            a->drag = DRAG_TRACK;                                    /* held and pulled up or down, the track moves */
            a->press_y = y;
            a->track_from = a->track_to = i;
            return none;
        }
    }
    /* Empty space: a plain click deselects; dragging from it draws a rubber band; a double-click in a track makes a part. */
    if (lx >= NAME_W) {
        int row = (ly - l.rows.y) / row_h(a), track = arrange_track_of_row(a, a->first_track + row);
        if (a->tool == TOOL_ERASER || a->tool == TOOL_GLUE) { a->last_empty_track = 0; return stroke_begin(a, song, &l, lx, ly); }      /* the Eraser and the Glue start from empty row too, to be dragged across parts */
        if (a->tool == TOOL_PENCIL && row >= 0 && row < a->visible_rows && a->first_track + row < a->nvis) {          /* the pencil: a click on empty row makes a part there, and a drag along it makes one as long as the drag */
            a->last_empty_track = 0;
            if (song->tracks[track].folder || song->tracks[track].audio) return none;
            a->drag = DRAG_BRUSH;
            a->brush_pencil = 1;
            a->drag_moved = 0;
            a->brush_track = track;
            a->brush_from = a->brush_to = snap_to(tick_of(a, lx), snap_of(a, song));
            brush_span(a, song, &a->brush_start, &a->brush_len);
            a->press_x = x;
            a->press_y = y;
            a->band = rect_make(0, 0, 0, 0);
            return none;
        }
        if (a->tool == TOOL_BRUSH && row >= 0 && row < a->visible_rows && a->first_track + row < a->nvis) {              /* the brush: a drag along an empty stretch of a MIDI track makes one part, bar to bar */
            a->last_empty_track = 0;
            if (song->tracks[track].folder || song->tracks[track].audio) return none;
            a->drag = DRAG_BRUSH;
            a->brush_pencil = 0;
            a->drag_moved = 0;
            a->brush_track = track;
            a->brush_from = a->brush_to = nearest_bar(song, tick_of(a, lx));
            brush_span(a, song, &a->brush_start, &a->brush_len);
            a->press_x = x;
            a->press_y = y;
            a->band = rect_make(x_of(a, a->brush_start) + c.x, c.y + l.rows.y + row * row_h(a), imax(1, (int)(a->brush_len * PX_PER_TICK)), row_h(a));
            return none;
        }
        if (row >= 0 && row < a->visible_rows && a->first_track + row < a->nvis) {
            int again = a->last_empty_track == track + 1 && abs(lx - a->last_empty_x) <= DRAG_SLOP &&
                        clock_now() - a->last_empty_time < 0.4;
            a->last_empty_track = 0;                                 /* a triple-click is not two doubles */
            a->empty_press_track = track + 1;                        /* a click if the button comes up without a drag */
            a->empty_press_x = lx;
            a->empty_double = again;                                 /* ...and then the second of a double: it makes the part */
            a->empty_tick = tick_of(a, lx);
        } else {
            a->last_empty_track = 0;
        }
        a->drag = DRAG_BAND;
        a->press_x = x;
        a->press_y = y;
        a->band_tick = tick_of(a, lx);
        a->band_row = a->first_track + (double)(ly - l.rows.y) / row_h(a);
        a->band = rect_make(x, y, 0, 0);
        a->nbase = 0;
        if (mods & ARR_MOD_SHIFT) a->nbase = arrange_selection(a, song, a->base, ARR_MAX_SEL);
        else arrange_select_none(a);
    } else {
        arrange_select_none(a);
    }
    return none;
}

int arrange_cursor(const Arrange *a, const Song *song, int x, int y) {
    if (a->drag == DRAG_LOOP) return ARR_CURSOR_LOOP;
    if (a->drag == DRAG_RESIZE || a->drag == DRAG_TRIMSTART || a->drag == DRAG_SEAM) return ARR_CURSOR_TRIM;
    if (a->drag == DRAG_TLANE) return ARR_CURSOR_VSIZE;
    if (a->drag == DRAG_FADE) return ARR_CURSOR_FADE;
    if (a->drag == DRAG_ZBAND) return ARR_CURSOR_ZOOM;
    if (a->drag == DRAG_BRUSH) return a->brush_pencil ? ARR_CURSOR_PENCIL : ARR_CURSOR_BRUSH;
    if (a->drag == DRAG_STROKE) return a->tool == TOOL_ERASER ? ARR_CURSOR_ERASER : ARR_CURSOR_GLUE;
    if (a->drag != DRAG_NONE) return ARR_CURSOR_ARROW;
    Rect c = a->content;
    Layout l = layout(a, c.w, c.h);
    int lx = x - c.x, ly = y - c.y;
    if (l.lane.h > 0 && !a->tempo_collapsed && lx >= 0 && lx < l.lane.w && ly >= l.lane.y - 1 && ly < l.lane.y + 3) return ARR_CURSOR_VSIZE;
    if (lx < NAME_W || !rect_contains(l.rows, lx, ly)) return ARR_CURSOR_ARROW;
    if (a->tool != TOOL_POINTER)                                                 /* a tool in hand: its own pointer over the tracks */
        return a->tool == TOOL_PENCIL ? ARR_CURSOR_PENCIL : a->tool == TOOL_ERASER ? ARR_CURSOR_ERASER : a->tool == TOOL_SCISSORS ? ARR_CURSOR_SCISSORS : a->tool == TOOL_FADE ? ARR_CURSOR_FADE :
               a->tool == TOOL_GLUE ? ARR_CURSOR_GLUE : a->tool == TOOL_MUTE ? ARR_CURSOR_MUTE : a->tool == TOOL_ZOOM ? ARR_CURSOR_ZOOM : a->tool == TOOL_BRUSH ? ARR_CURSOR_BRUSH : ARR_CURSOR_TRIM;
    for (int row = 0; row < a->visible_rows; row++) {
        int i = a->first_track + row;
        if (i >= song->ntracks) break;
        for (int j = 0; j < song->tracks[i].nparts; j++) {
            Rect block = part_rect(a, &l, &song->tracks[i].parts[j], i);
            if (!rect_contains(block, lx, ly)) continue;                 /* the first part under the pointer, as a click finds it */
            int handle = handle_at(block, lx, ly);
            if (handle == 2 && part_is_looped(&song->tracks[i].parts[j])) handle = 1;          /* a loop's end is the loop handle, at either corner */
            if (!handle && seam_at(a, &song->tracks[i].parts[j], block, lx, ly)) return ARR_CURSOR_TRIM;
            return handle == 1 ? ARR_CURSOR_LOOP : handle ? ARR_CURSOR_TRIM : ARR_CURSOR_ARROW;
        }
    }
    return ARR_CURSOR_ARROW;
}

ArrangeEvent arrange_mouse_move(Arrange *a, const Song *song, int x, int y) {
    Rect c = a->content;
    Layout l = layout(a, c.w, c.h);
    int lx = x - c.x, ly = y - c.y;
    switch (a->drag) {
    case DRAG_RULER: {
        if (!a->ruler_dragged && abs(lx - a->press_x) < DRAG_SLOP) return none_event();
        a->ruler_dragged = 1;
        int grid = song->ppqn, now = tick_of(a, lx);
        int from = snap_to(imin(a->press_tick, now), grid), to = snap_to(imax(a->press_tick, now), grid);
        if (to <= from) to = from + grid;
        return (ArrangeEvent){AR_LOCATORS, 0, 0, from, to};
    }
    case DRAG_MARKER: {
        if (!a->marker_moved && abs(lx - a->press_x) < DRAG_SLOP) return none_event();
        a->marker_moved = 1;
        int to = imax(0, snap_to(tick_of(a, lx) - a->press_tick, snap_of(a, song)));      /* to the Snap setting, as parts do */
        if (to == a->marker_cur) return none_event();
        ArrangeEvent e = {AR_MARKER_MOVE, 0, 0, a->marker_cur, to};
        a->marker_cur = to;
        return e;
    }
    case DRAG_AUTO: return auto_drag(a, song, lx, ly);
    case DRAG_FADE: return fade_drag(a, song, lx);
    case DRAG_PAN:
    case DRAG_VOLUME: {
        int t = a->selected;
        if (t < 0 || t >= song->ntracks) return none_event();
        int pan = a->drag == DRAG_PAN, midi = !song->tracks[t].audio;
        int v = pan ? a->gain_start + (a->gain_press_y - y) * (midi ? 1 : 2) : midi ? midi_fader_value(a->fader_top, a->fader_bottom, y + a->gain_grab) : fader_value(a->fader_top, a->fader_bottom, y + a->gain_grab);
        if (pan) v = midi ? (v < 0 ? 0 : v > 127 ? 127 : v) : (v < -100 ? -100 : v > 100 ? 100 : v);
        if (v == a->gain_cur) return none_event();
        a->gain_cur = v;
        ArrangeEvent e = {AR_TRACK_GAIN, t, pan, v, a->gain_pushed ? 0 : 1};
        a->gain_pushed = 1;
        return e;
    }
    case DRAG_PLAYHEAD:
        return (ArrangeEvent){AR_SEEK, 0, 0, imax(0, snap_to(tick_of(a, lx), song->ppqn / 4)), 0};
    case DRAG_LOC_LEFT:
    case DRAG_LOC_RIGHT: {
        if (!a->ruler_dragged && abs(lx - a->press_x) < DRAG_SLOP) return none_event();
        a->ruler_dragged = 1;
        int grid = song->ppqn, at = snap_to(imax(0, tick_of(a, lx)), grid);
        if (a->drag == DRAG_LOC_LEFT) return (ArrangeEvent){AR_LOCATORS, 0, 0, imin(at, a->loc_right - grid), a->loc_right};
        return (ArrangeEvent){AR_LOCATORS, 0, 0, a->loc_left, imax(at, a->loc_left + grid)};
    }
    case DRAG_SIG: {
        if (!a->drag_moved && abs(x - a->press_x) < DRAG_SLOP) return none_event();
        a->drag_moved = 1;
        BarPos at;
        song_bar_at(song, tick_of(a, lx), &at);
        a->sig_drag_bar = imax(1, at.bar);                                          /* the bar line the pointer is in; never bar 1 (the song's opening is the first change's) */
        return none_event();
    }
    case DRAG_TLANE: {
        if (!a->drag_moved && abs(y - a->press_y) < DRAG_SLOP) return none_event();
        a->drag_moved = 1;
        int bottom = rect_bottom(l.lane), room = bottom - rect_bottom(l.header) - 3 * ROW_H;
        a->tl_h = imax(TEMPO_LANE_MIN_H, imin(bottom - ly, room));
        return none_event();
    }
    case DRAG_TBAND: {
        int x0 = imin(a->press_x - c.x, lx), y0 = imin(a->press_y - c.y, ly);
        a->tband = rect_make(x0, y0, abs(lx - (a->press_x - c.x)), abs(ly - (a->press_y - c.y)));
        a->drag_moved = 1;
        tsel_clear(a);                                                              /* the changes inside the band are the chosen ones, as it is drawn */
        for (int i = 0; i < song->ntempos; i++)
            if (rect_contains(a->tband, x_of(a, song->tempos[i].tick), lane_y(&l.lane, a->tl_lo, a->tl_hi, song->tempos[i].bpm))) tsel_add(a, i);
        return none_event();
    }
    case DRAG_TEMPO: {
        if (!a->drag_moved && abs(x - a->press_x) < DRAG_SLOP && abs(y - a->press_y) < DRAG_SLOP) return none_event();
        if (a->tpt_new) {                                                           /* a press on empty lane that moves is a rubber band, not a new change */
            a->drag = DRAG_TBAND;
            a->tpt_new = 0;
            a->tband = rect_make(0, 0, 0, 0);
            return arrange_mouse_move(a, song, x, y);
        }
        a->drag_moved = 1;
        a->tpt_bpm = lane_bpm(&l.lane, a->tl_lo, a->tl_hi, ly);
        a->tpt_tick = a->tpt_index == 0 ? 0 : imax(1, snap_to(imax(0, tick_of(a, lx)), song->ppqn));        /* the first change stays at the start */
        return none_event();
    }
    case DRAG_TRACK: {
        if (!a->drag_moved && abs(y - a->press_y) < DRAG_SLOP) return none_event();
        a->drag_moved = 1;
        int to = row_at(a, &l, ly);
        a->track_to = arrange_track_of_row(a, imax(0, imin(to, a->nvis - 1)));
        return none_event();
    }
    case DRAG_PARTS: {
        if (!a->drag_moved && abs(x - a->press_x) < DRAG_SLOP && abs(y - a->press_y) < DRAG_SLOP) return none_event();
        a->drag_moved = 1;
        update_parts_drag(a, song, &l, lx, ly);
        return none_event();
    }
    case DRAG_RESIZE:
    case DRAG_LOOP:
    case DRAG_SEAM:
    case DRAG_TRIMSTART: {
        if (!a->drag_moved && abs(x - a->press_x) < DRAG_SLOP) return none_event();
        a->drag_moved = 1;
        if (a->drag == DRAG_TRIMSTART) update_start_drag(a, song, lx);
        else if (a->drag == DRAG_SEAM) update_seam_drag(a, song, lx);
        else update_end_drag(a, song, lx);
        return none_event();
    }
    case DRAG_BAND: {
        if (a->band.w == 0 && a->band.h == 0 && abs(x - a->press_x) < DRAG_SLOP && abs(y - a->press_y) < DRAG_SLOP) return none_event();
        a->drag_moved = 1;
        update_band(a, song, &l, x, y);
        return none_event();
    }
    case DRAG_STROKE: {
        int steps = imax(abs(lx - a->stroke_x), abs(ly - a->stroke_y)) / 3 + 1;                       /* the points the pointer passed, a few pixels apart */
        for (int k = 1; k <= steps; k++) stroke_add(a, song, &l, a->stroke_x + (lx - a->stroke_x) * k / steps, a->stroke_y + (ly - a->stroke_y) * k / steps);
        a->stroke_x = lx;
        a->stroke_y = ly;
        a->drag_moved = 1;
        return stroke_erase_event(a);
    }
    case DRAG_BRUSH: {
        a->brush_to = a->brush_pencil ? snap_to(tick_of(a, lx), snap_of(a, song)) : nearest_bar(song, tick_of(a, lx));
        if (abs(x - a->press_x) >= DRAG_SLOP || a->brush_to != a->brush_from) a->drag_moved = 1;
        brush_span(a, song, &a->brush_start, &a->brush_len);
        int row = arrange_row_of_track(a, a->brush_track) - a->first_track;
        a->band = rect_make(c.x + x_of(a, a->brush_start), c.y + l.rows.y + row * row_h(a), imax(1, (int)(a->brush_len * PX_PER_TICK)), row_h(a));
        return none_event();
    }
    case DRAG_ZBAND: {
        if (abs(x - a->press_x) < DRAG_SLOP && abs(y - a->press_y) < DRAG_SLOP && !a->drag_moved) return none_event();
        a->drag_moved = 1;
        a->zoom_end_tick = tick_of(a, lx);
        a->band = rect_make(imin(a->press_x, x), imin(a->press_y, y), imax(1, abs(x - a->press_x)), imax(1, abs(y - a->press_y)));
        return none_event();
    }
    case DRAG_HZOOM: case DRAG_VZOOM: zoom_slider_drag(a, song, &l, lx, ly); return none_event();
    case DRAG_VTHUMB: {
        int rows = a->visible_rows;
        double vis = a->nvis > rows ? (double)rows / a->nvis : 1.0;
        ScrollGeom g = chrome_vscroll_geom(l.vbar, chrome_scroll_fraction(a->first_track, a->nvis, rows), vis);
        int span = g.length - g.thumb_len;
        double frac = span > 0 ? (double)(ly - a->grab - g.start) / span : 0.0;
        a->first_track = (int)lround(frac * max_first_track(a, song));
        clamp_scroll(a, song);
        return none_event();
    }
    case DRAG_HTHUMB: {
        int extent = extent_ticks(a, song);
        ScrollGeom g = chrome_hscroll_geom(l.hbar, extent > a->view_ticks ? (double)a->scroll_tick / (extent - a->view_ticks) : 0.0,
                                           (double)a->view_ticks / extent);
        int span = g.length - 2 - g.thumb_len;
        double frac = span > 0 ? (double)(lx - a->grab - (g.start + 1)) / span : 0.0;
        a->scroll_tick = (int)lround(frac * max_scroll_tick(a, song));
        clamp_scroll(a, song);
        return none_event();
    }
    default:
        return none_event();
    }
}

int arrange_drop_at(const Arrange *a, const Song *song, int x, int y, int *track, int *tick) {
    Rect c = a->content;
    Layout l = layout(a, c.w, c.h);
    int lx = x - c.x, ly = y - c.y;
    if (lx < 0 || ly < 0 || lx >= c.w || ly >= c.h) return 0;
    *track = -1;
    *tick = -1;
    if (lx >= NAME_W && lx < l.rows.w) {
        *tick = imax(0, snap_to(tick_of(a, lx), snap_of(a, song)));
        if (rect_contains(l.rows, lx, ly)) {
            int row = a->first_track + (ly - l.rows.y) / row_h(a);
            if (row >= 0 && row < a->nvis) *track = arrange_track_of_row(a, row);
        }
    }
    return 1;
}

int arrange_ruler_at(const Arrange *a, const Song *song, int x, int y, int *tick) {
    Rect c = a->content;
    Layout l = layout(a, c.w, c.h);
    int lx = x - c.x, ly = y - c.y;
    if (lx < NAME_W || !rect_contains(l.header, lx, ly)) return 0;
    for (int i = 0; i < a->nmarker_rects; i++)
        if (rect_contains(a->marker_rect[i], lx, ly)) { *tick = a->marker_tick[i]; return 1; }
    *tick = imax(0, snap_to(tick_of(a, lx), snap_of(a, song)));       /* (a marker goes where the Snap setting puts it) */
    return 1;
}

ArrangeEvent arrange_mouse_up(Arrange *a, int mods) {
    ArrangeEvent e = none_event();
    if (a->drag == DRAG_PARTS && !a->drag_moved && a->shift_unselect_track > 0) sel_remove(a, a->shift_unselect_track - 1, a->shift_unselect_part);      /* a Shift-click on a selected part: out of the selection */
    a->shift_unselect_track = 0;
    if (a->drag == DRAG_MARKER && !a->marker_moved) e = (ArrangeEvent){AR_SEEK, 0, 0, a->marker_cur, 0};       /* a click on a tag goes to it */
    if (a->drag == DRAG_HZOOM || a->drag == DRAG_VZOOM) e = (ArrangeEvent){AR_ZOOMED, 0, 0, 0, 0};
    if (a->drag == DRAG_BRUSH && a->brush_pencil && !a->drag_moved) e = (ArrangeEvent){AR_NEW_PART_AT, a->brush_track, 0, a->brush_from, 0};        /* a Pencil click: the usual part */
    else if (a->drag == DRAG_BRUSH && a->brush_len > 0) e = (ArrangeEvent){AR_BRUSH_PART, a->brush_track, 0, a->brush_start, a->brush_len};
    if (a->drag == DRAG_STROKE && a->nsel > 0) {                                                        /* the Eraser or the Glue let go: on every part it crossed */
        if (a->tool == TOOL_GLUE) e = a->nsel == 1 ? (ArrangeEvent){AR_TOOL_GLUE, a->sel[0].track, a->sel[0].part, 0, 0} : (ArrangeEvent){AR_TOOL_GLUE, -1, 0, 0, 0};
    }
    if (a->drag == DRAG_ZBAND) {                                                   /* a drag: the span fills the view; a click: one step in (Alt: out) about it */
        int view_w = a->content.w - SCROLL_W - NAME_W;
        if (a->drag_moved && view_w > 0) {
            int t0 = imin(a->band_tick, a->zoom_end_tick), span = imax(1, abs(a->zoom_end_tick - a->band_tick)), at = 0;
            for (int i = 0; i < NTIME_ZOOMS; i++) if ((double)span * TIME_ZOOMS[i] <= view_w) at = i;
            zoom_time_to(a, at, -1);
            a->scroll_tick = imax(0, t0);
        } else {
            zoom_time_to(a, time_zoom_index(a) + ((mods & ARR_MOD_ALT) ? -1 : 1), a->press_x - a->content.x);
        }
        e = (ArrangeEvent){AR_ZOOMED, 0, 0, 0, 0};
    }
    if (a->drag == DRAG_TLANE && a->drag_moved) e = (ArrangeEvent){AR_LANE_SIZE, 0, 0, a->tl_h, 0};
    if (a->drag == DRAG_SIG && a->drag_moved && a->sig_drag_bar != a->sig_drag_from) e = (ArrangeEvent){AR_SIG_MOVE, a->sig_drag_index, 0, a->sig_drag_bar, 0};
    if (a->drag == DRAG_TBAND) a->tband = rect_make(0, 0, 0, 0);                                         /* (the changes inside it were chosen as it was drawn) */
    if (a->drag == DRAG_TEMPO && (a->tpt_new || a->drag_moved)) a->last_tpt_index = -1;                    /* a drag is not the first click of a double-click */
    if (a->drag == DRAG_TEMPO && (a->tpt_new || a->drag_moved))
        e = (ArrangeEvent){AR_TEMPO_POINT, a->tpt_index, 0, a->tpt_tick, (int)lround(a->tpt_bpm * 100)};
    if (a->drag == DRAG_PARTS && a->drag_moved && (a->drag_dtick || a->drag_dtrack))
        e = (ArrangeEvent){AR_MOVE_PARTS, (mods & ARR_MOD_ALT) ? 1 : 0, 0, a->drag_dtick,        /* rows of the list as shown, as tracks: the same unless a folder is closed */
                           arrange_track_of_row(a, a->press_row + a->drag_dtrack) - arrange_track_of_row(a, a->press_row)};
    if (a->drag == DRAG_TRIMSTART && a->drag_moved && a->drag_dlength)
        e = (ArrangeEvent){AR_TRIM_PARTS, 0, 0, a->drag_dlength, 0};
    if (a->drag == DRAG_TRACK && a->drag_moved && a->track_to != a->track_from)
        e = (ArrangeEvent){AR_MOVE_TRACK, a->track_from, 0, a->track_to, (mods & ARR_MOD_ALT) ? 1 : 0};
    if (a->drag == DRAG_SEAM && a->drag_moved && a->drag_dlength) e = (ArrangeEvent){AR_LOOP_SEAM, 0, 0, a->drag_dlength, 0};
    if ((a->drag == DRAG_RESIZE || a->drag == DRAG_LOOP) && a->drag_moved && a->drag_dlength)
        e = (ArrangeEvent){a->drag == DRAG_LOOP ? AR_LOOP_PARTS : AR_RESIZE_PARTS, 0, 0, a->drag_dlength, 0};
    if (a->drag == DRAG_BAND && !a->drag_moved && a->empty_press_track && a->empty_double) {   /* the second click of a double */
        e = (ArrangeEvent){AR_NEW_PART_AT, a->empty_press_track - 1, 0, a->empty_tick, 0};
        a->last_empty_track = 0;
    } else if (a->drag == DRAG_BAND && !a->drag_moved && a->empty_press_track) {            /* a plain click: the first of a double */
        a->last_empty_track = a->empty_press_track;
        a->last_empty_x = a->empty_press_x;
        a->last_empty_time = clock_now();
    } else {
        a->last_empty_track = 0;
    }
    if (a->bend_held) { a->bend_held = 0; e = (ArrangeEvent){AR_BEND, 0, 0, 0, 0}; }
    if (a->gain_touch_track > 0 && (a->drag == DRAG_PAN || a->drag == DRAG_VOLUME)) e = (ArrangeEvent){AR_GAIN_RELEASE, a->gain_touch_track - 1, a->gain_touch_param, 0, 0};
    a->gain_touch_track = 0;
    a->empty_press_track = 0;
    a->empty_double = 0;
    a->pressed = -1;
    a->drag = DRAG_NONE;
    a->drag_moved = 0;
    a->drag_reach = 0;
    a->ruler_dragged = 0;
    a->band = rect_make(0, 0, 0, 0);
    return e;
}
