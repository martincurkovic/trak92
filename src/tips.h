/* Hover help, in the spirit of System 7's Balloon Help: rest the pointer on something for a moment and a
 * small box says what it is.
 *
 * Drawing code registers a region and its text every frame (tips_add); regions added later are on top, and
 * a window or menu "blocks" everything under it (tips_block) so a tip never shows through. The app feeds
 * in pointer movement; a tip appears after the pointer has rested on a region for `delay` seconds, stays
 * while the pointer stays inside that region, and is dismissed by a click or a key (until the pointer moves).
 * Pure apart from the drawing: time is passed in, so it is tested without waiting. */
#ifndef TIPS_H
#define TIPS_H

#include "gfx.h"

#define TIP_TEXT 120
#define TIPS_MAX 240
#define TIP_DELAY 0.6

typedef struct { Rect r; char text[TIP_TEXT]; int blocker; } Tip;

typedef struct Tips {
    Tip items[TIPS_MAX];
    int n;
    int mx, my;
    int have_pointer;
    double moved_at;          /* when the pointer last moved (or a tip was dismissed) */
    double delay;             /* how long it must rest */
    int enabled;
    int showing;              /* a tip is up, for the region shown_rect */
    Rect shown_rect;
    int dismissed;            /* hidden by a click or key until the pointer moves */
} Tips;

void tips_init(Tips *t);
void tips_begin(Tips *t);                                  /* a new frame: forget last frame's regions */
/* Canvas coordinates. `text` may have a second line after '\n'. Silently ignored when the table is full. */
void tips_add(Tips *t, Rect r, const char *text);
void tips_block(Tips *t, Rect r);                          /* nothing underneath shows a tip here */
void tips_pointer(Tips *t, int x, int y, double now);
void tips_dismiss(Tips *t);
/* What should be showing now, or NULL; *region is the region it belongs to. */
const char *tips_current(Tips *t, double now, Rect *region);
/* 1 while the pointer is on a region whose tip is not up yet: the caller should wake up soon to show it. */
int  tips_waiting(const Tips *t, double now);
/* Draw the current tip, if any, on top of everything, kept inside `screen`. */
void tips_draw(Tips *t, Fb *fb, double now, Rect screen);

#endif
