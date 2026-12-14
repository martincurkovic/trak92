/* The three editor panels: Key Edit (piano roll), Drum Edit (step grid) and List
 * Edit (every event as a row). Each edits one part, or the whole song, through
 * the App's undo history. Panels address their subject by track/part index,
 * never by pointer: undo replaces the whole song, so a held pointer would go
 * stale. */
#ifndef EDITORS_H
#define EDITORS_H

#include "core/model.h"
#include "wm.h"

enum { PANEL_KEY = 1, PANEL_DRUM, PANEL_LIST };

struct App;

Panel *keyedit_new(Rect rect, int track, int part);
Panel *drumedit_new(Rect rect, int track, int part);
Panel *listedit_new(Rect rect);

/* Panel subject, for finding an editor again: 1 if this panel edits that part. */
int editor_edits(const Panel *p, int track, int part);

/* -- Key Edit ---------------------------------------------------------------- */

#define KEY_W 46
#define KEY_ROW_H 11
#define KEY_TOP_PITCH 80
#define KEY_PX_PER_TICK 0.08

typedef struct {
    int track, part;
    int selected;                /* note index, or -1 */
    int dragging;                /* note index being dragged, or -1 */
    int grab_tick, grab_pitch;
    int drag_pushed;             /* an undo step was recorded for this drag */
} KeyEdit;

Rect keyedit_note_rect(const Note *n);        /* panel-local */

/* -- Drum Edit --------------------------------------------------------------- */

#define DRUM_LABEL_W 132
#define DRUM_ROW_H 18
#define DRUM_HEADER_H 18

typedef struct {
    int track, part;
    int step_ticks;
    int sel_row, sel_step;
    int first_row;
} DrumEdit;

/* The sound rows: the core kit plus anything else the part already uses, ascending. */
int  drumedit_rows(const Part *p, int out[128]);
Rect drumedit_cell(const DrumEdit *d, const Part *p, int content_w, int row, int step);

/* -- List Edit --------------------------------------------------------------- */

#define LIST_HEADER_H 18
#define LIST_ROW_H 14

typedef struct {
    int selected, first, column;
    int editing;                 /* typing a value */
    char buffer[12];
} ListEdit;

#endif
