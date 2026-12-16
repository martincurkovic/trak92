/* The three editor panels: Key Edit (piano roll), Drum Edit (step grid) and List
 * Edit (every event as a row). Each edits one part, or the whole song, through
 * the App's undo history. Panels address their subject by track/part index,
 * never by pointer: undo replaces the whole song, so a held pointer would go
 * stale. */
#ifndef EDITORS_H
#define EDITORS_H

#include "core/lanes.h"
#include "core/model.h"
#include "wm.h"

enum { PANEL_KEY = 1, PANEL_DRUM, PANEL_LIST, PANEL_MASTER, PANEL_INSPECTOR, PANEL_MIXER };

struct App;

Panel *keyedit_new(Rect rect, int track, int part);
Panel *drumedit_new(Rect rect, int track, int part);
Panel *listedit_new(Rect rect);
Panel *masteredit_new(Rect rect);
Panel *inspector_new(Rect rect);
Panel *mixeredit_new(Rect rect);
/* What the Master Track window has selected: an index into the song's tempos (kind MASTER_TEMPO) or its signatures
 * (MASTER_SIGNATURE), or -1 if `p` is not that window or nothing is there. `kind` may be NULL. */
enum { MASTER_TEMPO = 0, MASTER_SIGNATURE };
int    masteredit_selected(const Panel *p, const struct App *app, int *kind);

/* Panel subject, for finding an editor again: 1 if this panel edits that part. */
int editor_edits(const Panel *p, int track, int part);

/* -- Key Edit ---------------------------------------------------------------- */

#define KEY_W 46                 /* the piano keys down the left */
#define KEY_ROW_H 11             /* the default pitch row height; see keyedit_zoom */
#define KEY_INFO_H 15            /* the info strip along the top */
#define KEY_RULER_H 15           /* the time ruler under it */
#define KEY_TOP (KEY_INFO_H + KEY_RULER_H)   /* where the grid starts */
#define KEY_SCROLL 15            /* scroll bar thickness */
#define KEY_LANE_H 44            /* the velocity lane under the grid */
#define KEY_PX_PER_TICK 0.08     /* the default horizontal zoom; see keyedit_zoom */

typedef enum { KD_NONE, KD_PENDING, KD_BAND, KD_MOVE, KD_RESIZE, KD_TRIMSTART, KD_PREVIEW, KD_LANE_SIZE, KD_REGION_START, KD_REGION_END, KD_PENCIL, KD_SLOPE, KD_VELOCITY, KD_VTHUMB, KD_HTHUMB, KD_HZOOM, KD_VZOOM, KD_BRUSH, KD_CTRL, KD_CTRL_PENCIL, KD_CTRL_SLOPE, KD_CTRL_BAND, KD_PLAYHEAD, KD_TOOL_PENCIL, KD_TOOL_ERASE, KD_TOOL_GLUE } KeyDrag;

/* The fields of the info strip that can be typed into. */
enum { KF_LENGTH, KF_PITCH, KF_VELOCITY, KF_COUNT };

typedef struct {
    int track, part;
    int selected;                /* the note last clicked, or -1 */
    unsigned char *sel; int csel;   /* more selected notes, a flag per note index (see keyedit_selection) */
    int top_pitch;               /* scroll: the pitch of the top row */
    int first_tick;              /* scroll: the tick at the left edge, relative to the part */
    int placed;                  /* the view has been fitted to the part's notes */
    int row_h;                   /* the pitch row height, one of a few steps (see keyedit_zoom) */
    double px_per_tick;          /* the horizontal zoom, one of a few steps (see keyedit_zoom) */
    int last_x, last_y;          /* where the pointer is, so a drag at an edge can scroll and keep up */

    KeyDrag drag;                /* what the mouse is doing */
    int preview_pitch;           /* KD_PREVIEW: the key held down */
    int pen_x, pen_y;            /* KD_PENCIL: where the pointer was, so a fast drag still sets every bar it crossed */
    int region_target;           /* KD_REGION_*: where the dragged flag would go, in ticks of the part (a start: how far it moves; an end: the new length) */
    int lane_h;                  /* the lane's height, dragged by its top edge (0: KEY_LANE_H) */
    Lane lane;                   /* what the lane under the grid shows: velocity (the zero value), or a controller, bend or pressure */
    int lane_sel;                /* the controller event last clicked (an index into the part's events), or -1; set by keyedit_new */
    unsigned char *ev_sel; int cev_sel;   /* more selected controller events, a flag per event index (with lane_sel, the selection) */
    int ctrl_idx;                /* KD_CTRL: the event being dragged */
    Event *ctrl_orig; int nctrl_orig;   /* KD_CTRL_SLOPE: the part's events as they were when the stroke began */
    int grab_note, grab_tick, grab_pitch;   /* MOVE / RESIZE: the note held, and where in it */
    int drag_pushed;             /* an undo step was recorded for this drag */
    int shift_unselect;          /* a Shift-press on a selected note: this note + 1 comes out of the selection when let go, if it was not dragged (0: none) */
    Note *orig; int norig;       /* the part's notes as they were when the drag began */
    int *drag_idx; int ndrag;    /* the notes being moved or resized */
    int press_x, press_y, grab;  /* where the press began; thumb drags: offset into the thumb */
    Rect band;                   /* KD_BAND, panel-local, as the view is now (it may reach outside the grid) */
    double band_tick, band_pitch;   /* where the band began, in time and pitch, so that it stays there while the view scrolls under it */
    int base_selected;           /* a Shift-band keeps what was selected before */
    unsigned char *base; int cbase;
    Rect field[KF_COUNT];        /* where the typeable info fields were drawn (panel-local; w == 0: not shown) */
    int edit_field;              /* the field being typed into, or -1 */
    char edit_buf[8];
    int edit_fresh;              /* typing replaces what the field showed */
    double click_time;           /* the last plain click on the grid, for a double-click: when (0: none), where, and on which note (-1: empty grid) */
    int click_x, click_y, click_note;
    int double_click;            /* the press now held is the second of a double-click */
    int tool;                    /* this window's tool from the Tools palette (TOOL_*, from arrange.h): each window keeps its own, and a window starts with the Pointer */
    int tool_tick, tool_note, tool_count, tool_x, tool_y;   /* the palette's Pencil, Eraser and Glue held down: where the new note starts and which it is, how many an Eraser stroke deleted, and where the pointer was last */
    int brush, brush_step, brush_count;   /* the Brush is on (B, or its button): a drag over the grid paints a note a grid step long at each step; the last step painted, and how many notes this stroke made */
    Rect brush_box;
    int loop;                    /* the Loop button is on: Play goes round this part (see loop_bounds in app.c); the song's own cycle is left alone */
    Rect loop_box;               /* where it was drawn (panel-local) */
} KeyEdit;

/* The lane under the grid, and choosing it (the Lane pop-up). Changing it drops the event selection. */
Lane keyedit_lane(const Panel *p);
void keyedit_set_lane(Panel *p, Lane lane);

Rect keyedit_note_rect(const KeyEdit *k, const Note *n);        /* panel-local, through the scroll */
/* The pointer's shape over Key Edit at canvas point (x, y): the trim cursor (ARR_CURSOR_TRIM, from arrange.h) over either end of a
 * note, where a drag changes its length, and for as long as such a drag lasts wherever the pointer goes; else 0 (the arrow). */
int  keyedit_cursor(const Panel *p, const struct App *app, int x, int y);
int  drumedit_cursor(const Panel *p, const struct App *app, int x, int y);          /* the same for Drum Edit */
/* Zoom in (delta > 0) or out by one step, keeping what is in the middle of the view there: along time, or,
 * with `rows`, the pitch rows. Returns 1 if it changed. */
int  keyedit_zoom(struct App *app, Panel *p, int delta, int rows);
/* The same, keeping what is under the panel-local point (x, y) there, as the wheel does; a point outside the grid is the middle. */
int  keyedit_zoom_at(struct App *app, Panel *p, int delta, int rows, int x, int y);
/* 1 if a step that way exists (for dimming the menu). */
int  keyedit_can_zoom(const Panel *p, int delta, int rows);
/* The selected notes (the one last clicked and any others), valid and without repeats. Returns how many fit. */
int  keyedit_selection(const Panel *p, const Part *part, int *out, int max);
/* Cut / copy the selected notes into the app's note clipboard, paste at the song position, select every note. */
void keyedit_copy(struct App *app, Panel *p, int cut);
void keyedit_paste(struct App *app, Panel *p);
void keyedit_select_all(struct App *app, Panel *p);

/* -- Drum Edit --------------------------------------------------------------- */

#define DRUM_LABEL_W 176
#define DRUM_ROW_H 18
#define DRUM_INFO_H 18               /* the info line along the top */
#define DRUM_HEADER_H (DRUM_INFO_H + 18)   /* the info line and the column heads: the grid starts below */

typedef struct {
    int track, part;
    int step_ticks;
    int sel_row, sel_step;
    int first_row;
    Rect vel_field;              /* the velocity in the info line, which a click edits (panel-local; empty if none) */
    int last_label_row;          /* a click on a sound's name, for the double-click that edits the sound */
    double last_label_time;
    int held_row;                /* the sound name being held to hear it (row + 1; 0: none): drawn grey */
    int last_cell_row, last_cell_step;   /* the same for a cell (row + 1; 0: none), whose double-click toggles the hit */
    double last_cell_time;
    unsigned char *sel; int csel;   /* the hits selected, a flag per note index of the part (cleared by any edit that could move them) */
    unsigned char *base; int cbase; /* what was selected when a Shift band began, to keep */
    int scrub;                      /* a press in the column heads is moving the song position, and a drag goes on doing so */
    int band;                       /* 0 none, 1 pressed on the grid (a click, unless it moves), 2 a rubber band being dragged */
    int press_x, press_y, cur_x, cur_y;   /* panel-local: where it began and where the pointer is */
    int tool;                    /* this window's tool from the Tools palette (see KeyEdit): the Pointer, Pencil, Eraser or Brush mean something here */
    int brush, brush_row, brush_step, brush_count;   /* the Brush is on (B, or its button): a drag paints a hit in each cell it crosses; the row and step last painted (brush_row -1: none yet), and how many hits this stroke made */
    Rect brush_box;              /* its button in the info line (panel-local) */
} DrumEdit;

/* Select every hit of the part (Cmd+A). */
void drumedit_select_all(struct App *app, Panel *p);

/* The sound rows, as the input notes they stand for. On a Drum Track with a drum map: the map's sounds in its
 * order, then any other pitch the part uses. Otherwise the core kit plus whatever the part uses, ascending. */
int  drumedit_rows(const Song *song, int track, const Part *p, int out[128]);
/* The name a sound goes by: the drum map's (on a Drum Track), else the General MIDI drum name. */
const char *drumedit_sound_name(const Song *song, int track, int pitch, char *buf, int size);
/* The input note of the row the front Drum Edit has selected, or -1. */
int  drumedit_selected_pitch(const struct App *app, const Panel *p);
Rect drumedit_cell(const DrumEdit *d, const Part *p, int content_w, int row, int step);

/* -- Inspector --------------------------------------------------------------- */

/* The play parameters of the selected track and (when one is selected) part, as a grid of typed values: a row for each
 * parameter (PP_* in core/playparams.h), a column for the track and one for the part. */
#define INSP_HEADER_H 34
#define INSP_ROW_H 20
#define INSP_LABEL_X 8
#define INSP_COL_TRACK 112
#define INSP_COL_PART 206
#define INSP_CELL_W 84
enum { INSP_TRACK = 0, INSP_PART = 1 };

typedef struct {
    int row, col;                /* the value chosen */
    int editing;                 /* typing into it */
    char buf[8];
    int fresh;                   /* what was shown is replaced by the first thing typed */
} Inspector;

/* The Mixer window: which column is first, the drag in progress (1 a fader, 2 a pan) and what the audio meters show (their ballistics: the level and the held peak, per channel of each audio track). */
typedef struct {
    int first;
    int drag, track, x0, y0, strip_h, pushed, grab;      /* drag: 1 a fader, 2 a pan, 3 the scroll bar's thumb (grab: where on it) */
    int last_pan_track, last_fader_track;      /* the strip last pressed on (track + 1; 0: none), for the double-click that resets it */
    double last_time, last_draw;
    float db[AUDIO_METERS][2], hold[AUDIO_METERS][2];
    double hold_at[AUDIO_METERS][2];
} MixerEdit;
int mixeredit_strips(const Song *s, int *tracks, int max);       /* the tracks that have a strip: every track that is not a folder */
/* Where a part of a track's strip is, panel-local (w 0: the track has no strip on show): what is 0 the pan, 1 the fader's whole area, 2 Mute, 3 Solo, 4 the name. For the tests. */
Rect mixeredit_part(const Panel *p, const struct App *app, int track, int what);
int mixeredit_rows(const Panel *p, const struct App *app);        /* how many rows of strips the window shows now (1 or 2) */
int mixeredit_moving(const Panel *p);                            /* a meter is still falling or has a peak held: the program keeps drawing (NULL: no Mixer: 0) */

/* Where a value is, panel-local. */
Rect inspector_cell(int row, int col);
/* What the Inspector is showing: the selected track, and its selected part or -1. 0 if there is no track. */
int  inspector_target(const struct App *app, int *track, int *part);

/* -- Master Track ------------------------------------------------------------ */

#define MASTER_HEADER_H 18
#define MASTER_ROW_H 16

typedef struct {
    int sel_kind, sel_index;     /* the change chosen: it is remembered as what it is, not as a row, so edits do not move it */
    int first;                   /* the first row shown */
    int last_row;                /* for the double-click that edits one (row + 1; 0: none) */
    double last_click;
} MasterEdit;

/* -- List Edit --------------------------------------------------------------- */

#define LIST_HEADER_H 18
#define LIST_ROW_H 14

typedef struct {
    int selected, first, column;
    int scrolled;                /* the wheel has moved the list: it stays there instead of following the selection, until a key or click */
    int editing;                 /* typing a value */
    char buffer[12];
    int hidden;                  /* the kinds of row not shown (LIST_ bits from core/eventlist.h); 0 shows everything */
} ListEdit;

/* The kinds List Edit hides, and flipping one (the Show pop-up). */
int  listedit_hidden(const Panel *p);
void listedit_toggle_kind(Panel *p, int kind);
/* Add an event of `kind` (a LIST_ bit: controllers, bend, pressure, program) at the selected row's time in its part, or in the selected
 * track's first part if the list is empty, as one undo step; the new row becomes the selected one. Returns 1 if it was added. */
int  listedit_insert(struct App *app, Panel *p, int kind);

#endif
