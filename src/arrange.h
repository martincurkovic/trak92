/* The Arrange window: info strip, track list, bar ruler, parts, scroll bars and
 * the transport strip, in System 7 chrome.
 *
 * It is a view over a Song. It owns only UI state (selection, the pressed
 * transport button) and never edits the song: a click comes back as an
 * ArrangeEvent for the app to act on, which is what lets undo live in one place. */
#ifndef ARRANGE_H
#define ARRANGE_H

#include "core/model.h"
#include "gfx.h"

#define TRANSPORT_BUTTONS 8

/* Transport button indices, in drawing order. */
enum { BTN_ZERO, BTN_REWIND, BTN_FORWARD, BTN_STOP, BTN_PLAY, BTN_RECORD, BTN_CLICK, BTN_CYCLE };

enum { REC_NEW, REC_MERGE, REC_REPLACE };

typedef struct {
    const Song *song;
    const char *title;      /* shown in the title bar after "Arrange - " */
    double playhead;        /* ticks */
    int playing, armed, recording, metronome, rec_mode;
    int counting_in;        /* playing, but still in the count-in */
    int cycle;              /* looping between the locators */
    int left, right;        /* locators, in ticks */
    const char *snap, *quant;   /* "1/16", "1/8T": shown in the info strip */
    const char *tempo_edit; /* text being typed into the tempo field, or NULL */
    const Event *capture;   /* what has been recorded so far, absolute ticks (note-ons are shown) */
    int ncapture;
    int active;             /* the front window: drawn with the ruled title bar */
} ArrangeView;

typedef enum { AR_NONE, AR_TOGGLE_MUTE, AR_BUTTON, AR_EDIT_TEMPO, AR_OPEN_PART,
               AR_SEEK, AR_LOCATORS } ArrangeEventKind;
/* index: the track, or the button; part: for AR_OPEN_PART, a double-click on a part.
 * AR_SEEK: a click on the ruler, to song position `tick`. AR_LOCATORS: dragging along the
 * ruler, which sets the locators to tick..tick2 (snapped to beats, tick < tick2). */
typedef struct { ArrangeEventKind kind; int index; int part; int tick, tick2; } ArrangeEvent;

typedef struct {
    int selected;           /* selected (record) track */
    int selected_part;      /* part of that track, or -1 */
    int pressed;            /* transport button being held, or -1 */

    Rect button[TRANSPORT_BUTTONS];   /* canvas coordinates, from the last draw */
    Rect tempo_field;
    double last_click_time;           /* for double-click: when, and on which part */
    int last_click_track, last_click_part;
    Rect content;                     /* the window's content area, likewise */
    int ruler_down, ruler_dragged;    /* a press on the ruler: a click seeks, a drag sets locators */
    int ruler_x, ruler_tick;
} Arrange;

void arrange_init(Arrange *a);
void arrange_draw(Arrange *a, Fb *fb, Rect window, const ArrangeView *view, int mouse_x);
ArrangeEvent arrange_mouse_down(Arrange *a, const Song *song, int x, int y);
/* Pointer moved with the button down: returns AR_LOCATORS while dragging along the ruler. */
ArrangeEvent arrange_mouse_move(Arrange *a, const Song *song, int x, int y);
void arrange_mouse_up(Arrange *a);

#endif
