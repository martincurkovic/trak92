/* Inspector: the play parameters (Transpose, Velocity, Compression, Length, Delay) of the selected track and part. They
 * change what is played, never what is stored. Click a value and type a number (Return applies, Esc gives up); 0 is Off.
 * Up and Down choose another parameter, Left and Right the track's column or the part's. The window follows the selection
 * in Arrange. It only reports: the app makes the change, as one undo step. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "core/playparams.h"
#include "editors.h"
#include "tip_text.h"

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

Rect inspector_cell(int row, int col) {
    return rect_make(col == INSP_PART ? INSP_COL_PART : INSP_COL_TRACK, INSP_HEADER_H + row * INSP_ROW_H, INSP_CELL_W, INSP_ROW_H - 3);
}

int inspector_target(const App *app, int *track, int *part) {
    int t = app->arrange.selected;
    if (t < 0 || t >= app->song.ntracks) return 0;
    int p = app->arrange.selected_part;
    *track = t;
    *part = p >= 0 && p < app->song.tracks[t].nparts ? p : -1;
    return 1;
}

static const PlayParams *params_of(const App *app, int track, int part, int col) {
    return col == INSP_PART ? &app->song.tracks[track].parts[part].play : &app->song.tracks[track].play;
}

/* How a value reads: 0 is "Off" for the percentages, a sign shows on the others. */
static void value_text(int which, int value, char *out, size_t size) {
    if (which >= PP_BANK) {                                 /* bank, program, volume: -1 is off, 0 is a real value */
        if (value < 0) snprintf(out, size, "Off");
        else snprintf(out, size, "%d", value);
    } else if (which == PP_COMPRESSION || which == PP_LENGTH) {
        if (value == 0) snprintf(out, size, "Off");
        else snprintf(out, size, "%d%%", value);
    } else if (which == PP_DELAY || value == 0) {
        snprintf(out, size, "%d", value);
    } else {
        snprintf(out, size, "%+d", value);
    }
}

static void draw(Panel *p, void *vapp, Pen *pen, Rect content) {
    App *app = vapp;
    Inspector *in = p->data;
    int w = content.w, h = content.h, track, part;
    pen_fill(pen, 0, 0, w, h, FACE);
    pen_tip(pen, rect_make(0, 0, w, h), tip_text(TIP_INSPECTOR_PANEL));
    if (!inspector_target(app, &track, &part)) {
        pen_text(pen, 10, 10, "No track", BLACK, 1);
        return;
    }
    char line[96];
    const Track *t = &app->song.tracks[track];
    snprintf(line, sizeof line, "%02d  %s", track + 1, t->name);
    pen_text(pen, INSP_COL_TRACK, 3, line, BLACK, 1);
    snprintf(line, sizeof line, "%s", part >= 0 ? t->parts[part].name : "(no part)");
    pen_text(pen, INSP_COL_PART, 3, line, BLACK, 1);
    pen_text(pen, INSP_COL_TRACK, 17, "TRACK", BLACK, 1);
    pen_text(pen, INSP_COL_PART, 17, "PART", BLACK, 1);
    pen_hline(pen, 0, INSP_HEADER_H - 2, w, BLACK);
    if (in->col == INSP_PART && part < 0) in->col = INSP_TRACK;               /* the part went away: back to the track */

    for (int row = 0; row < PP_COUNT; row++) {
        int y = INSP_HEADER_H + row * INSP_ROW_H;
        pen_text(pen, INSP_LABEL_X, y + 3, playparam_name(row), BLACK, 1);
        for (int col = INSP_TRACK; col <= INSP_PART; col++) {
            Rect c = inspector_cell(row, col);
            int enabled = col == INSP_TRACK || part >= 0;
            pen_fillr(pen, c, enabled ? WHITE : FACE);
            pen_frame(pen, c, BLACK);
            if (!enabled) continue;
            pen_tip(pen, c, tip_text(TIP_INSPECTOR_VALUE));
            int chosen = in->row == row && in->col == col;
            char text[16];
            if (chosen && in->editing) {
                snprintf(text, sizeof text, "%s_", in->buf);
                pen_fill(pen, c.x + 1, c.y + 1, c.w - 2, c.h - 2, BLACK);
                pen_text(pen, c.x + 6, c.y + 3, text, WHITE, 1);
                continue;
            }
            value_text(row, playparam_get(params_of(app, track, part, col), row), text, sizeof text);
            if (chosen) pen_frame(pen, rect_inflate(c, -2, -2), BLACK);
            pen_text(pen, c.x + 6, c.y + 3, text, BLACK, 1);
        }
    }
    pen_text_small(pen, INSP_LABEL_X, INSP_HEADER_H + PP_COUNT * INSP_ROW_H + 2, "Type a number, Return applies. Delete: Off.", BLACK);
}

static void begin_edit_cell(App *app, Inspector *in, int track, int part) {
    int value = playparam_get(params_of(app, track, part, in->col), in->row);
    in->editing = 1;
    in->fresh = 1;
    snprintf(in->buf, sizeof in->buf, "%d", value);
}

static int mouse_down(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    Inspector *in = p->data;
    int track, part;
    in->editing = 0;                                       /* a click anywhere abandons what was being typed */
    if (!inspector_target(app, &track, &part)) return 1;
    for (int row = 0; row < PP_COUNT; row++)
        for (int col = INSP_TRACK; col <= INSP_PART; col++)
            if (rect_contains(inspector_cell(row, col), x, y) && (col == INSP_TRACK || part >= 0)) {
                in->row = row;
                in->col = col;
                begin_edit_cell(app, in, track, part);
                return 1;
            }
    in->row = -1;                                          /* a click on nothing (or a dimmed value) chooses nothing */
    return 1;
}

static void commit(App *app, Inspector *in, int track, int part) {
    in->editing = 0;
    if (!in->buf[0] || strcmp(in->buf, "-") == 0) return;
    app_set_play_param(app, track, in->col == INSP_PART ? part : -1, in->row, atoi(in->buf));
}

static int key_down(Panel *p, void *vapp, int key, int mods) {
    App *app = vapp;
    Inspector *in = p->data;
    int track, part;
    if ((mods & MOD_CMD) || !inspector_target(app, &track, &part)) return 0;
    int digit = (key >= SDLK_0 && key <= SDLK_9) ? key - SDLK_0
              : (key >= SDLK_KP_1 && key <= SDLK_KP_9) ? key - SDLK_KP_1 + 1
              : key == SDLK_KP_0 ? 0 : -1;
    int minus = key == SDLK_MINUS || key == SDLK_KP_MINUS;
    if (in->col == INSP_PART && part < 0) in->col = INSP_TRACK;
    if (in->row < 0) {                                     /* nothing chosen: a movement key chooses the first value, typing does nothing */
        if (key == SDLK_UP || key == SDLK_DOWN || key == SDLK_LEFT || key == SDLK_RIGHT || key == SDLK_TAB ||
            key == SDLK_RETURN || key == SDLK_KP_ENTER) { in->row = 0; in->col = INSP_TRACK; return 1; }
        return digit >= 0 || minus || key == SDLK_DELETE || key == SDLK_BACKSPACE;
    }

    if (in->editing) {                                     /* typing a value: everything is ours */
        size_t len = strlen(in->buf);
        if (key == SDLK_ESCAPE) in->editing = 0;
        else if (key == SDLK_BACKSPACE) { if (in->fresh) { in->buf[0] = 0; in->fresh = 0; } else if (len) in->buf[len - 1] = 0; }
        else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) commit(app, in, track, part);
        else if (digit >= 0 || minus) {
            if (in->fresh) { in->buf[0] = 0; len = 0; in->fresh = 0; }
            if (minus && len == 0) { in->buf[0] = '-'; in->buf[1] = 0; }
            else if (digit >= 0 && len + 1 < sizeof in->buf) { in->buf[len] = (char)('0' + digit); in->buf[len + 1] = 0; }
        } else if (key == SDLK_TAB) { commit(app, in, track, part); in->col = part >= 0 ? 1 - in->col : INSP_TRACK; }
        else if (key == SDLK_UP || key == SDLK_DOWN) { commit(app, in, track, part); in->row = imax(0, imin(PP_COUNT - 1, in->row + (key == SDLK_DOWN ? 1 : -1))); }
        return 1;
    }
    switch (key) {
    case SDLK_UP: in->row = imax(0, in->row - 1); return 1;
    case SDLK_DOWN: in->row = imin(PP_COUNT - 1, in->row + 1); return 1;
    case SDLK_LEFT: case SDLK_RIGHT: case SDLK_TAB: if (part >= 0) in->col = 1 - in->col; return 1;
    case SDLK_RETURN: case SDLK_KP_ENTER: begin_edit_cell(app, in, track, part); return 1;
    case SDLK_DELETE: case SDLK_BACKSPACE:                  /* back to off */
        app_set_play_param(app, track, in->col == INSP_PART ? part : -1, in->row, playparam_off(in->row));
        return 1;
    default:
        if (digit >= 0 || minus) {
            begin_edit_cell(app, in, track, part);
            return key_down(p, vapp, key, mods);
        }
        return 0;
    }
}

Panel *inspector_new(Rect rect) {
    Panel *p = panel_new(PANEL_INSPECTOR, "Inspector", rect, 1);
    Inspector *in = calloc(1, sizeof *in);
    if (!p || !in) { free(in); free(p); return NULL; }
    p->data = in;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->key_down = key_down;
    return p;
}
