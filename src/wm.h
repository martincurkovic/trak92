/* A very small window manager for the floating editor panels.
 *
 * Panels draw into their content area through a Pen, so they never need to know
 * where on the screen they are. The manager draws frames, keeps z-order, drags by
 * the title bar, closes by the close box, and routes events with panel-local
 * coordinates. Arrange is not a panel: it is the document behind all of them.
 *
 * It knows nothing about the app: `app` is an opaque pointer handed back to the
 * panel's callbacks, so it can be tested with fake panels. */
#ifndef WM_H
#define WM_H

#include "chrome.h"
#include "gfx.h"

#define WM_MAX_PANELS 12
#define WM_KINDS 16             /* panel kinds below this remember their size */
#define GROW_SIZE 15            /* the grow box is this many pixels square */

typedef struct Panel Panel;
struct Panel {
    Rect rect;                  /* the whole window, frame and title bar included */
    char title[32];
    int closable;
    int modal;                  /* while it is the front window, nothing else takes input */
    int resizable;              /* has a grow box in its lower right corner; min_w / min_h are the smallest window */
    int min_w, min_h;
    int kind;                   /* for finding an existing panel again */
    void *data;                 /* the panel's own state; freed with free() unless destroy is set */

    /* All optional. Coordinates are local to the content area. */
    void (*draw)(Panel *p, void *app, Pen *pen, Rect content);
    int  (*mouse_down)(Panel *p, void *app, int x, int y);        /* 1 if it did something */
    void (*mouse_move)(Panel *p, void *app, int x, int y);
    void (*mouse_up)(Panel *p, void *app, int x, int y);
    int  (*key_down)(Panel *p, void *app, int key, int mods);     /* 1 if it handled the key */
    void (*wheel)(Panel *p, void *app, int x, int y, int dx, int dy);   /* dy > 0: scroll up, dx > 0: scroll left */
    int  (*autoscroll)(Panel *p, void *app, int x, int y);        /* mouse held at an edge: scroll; 1 if it did */
    int  (*valid)(const Panel *p, const void *app);               /* 0: the thing it edits is gone */
    void (*song_replaced)(Panel *p);                              /* undo/redo swapped the song */
    void (*destroy)(Panel *p);
};

struct Tips;

typedef struct {
    Panel *panels[WM_MAX_PANELS];   /* back to front; the last is the active window */
    int n;
    Panel *dragging;
    int drag_dx, drag_dy;
    Panel *resizing;            /* by its grow box: drag_dx / drag_dy are how far the pointer is inside the corner */
    Rect screen;                /* where windows may go, as of the last draw */
    int kept_w[WM_KINDS], kept_h[WM_KINDS];   /* the size a resizable kind of window was last left at (0: none) */
    struct Tips *tips;          /* where panels register hover help, or NULL (set by the app each frame) */
} Wm;

Panel *panel_new(int kind, const char *title, Rect rect, int closable);
void   wm_init(Wm *wm);
void   wm_free(Wm *wm);                           /* destroys every panel */
/* The grow box of a resizable panel, in canvas coordinates. */
Rect   wm_grow_box(const Panel *p);
/* Takes ownership. Returns the panel, or NULL (and destroys it) if the manager is full. A resizable panel
 * opens at the size its kind was last left at, if any, kept inside the screen. */
Panel *wm_add(Wm *wm, Panel *p);
void   wm_remove(Wm *wm, Panel *p);               /* removes and destroys */
Panel *wm_top(const Wm *wm);
Panel *wm_find(const Wm *wm, int kind);           /* the first panel of that kind, or NULL */
void   wm_raise(Wm *wm, Panel *p);
void   wm_prune(Wm *wm, const void *app);         /* drop panels whose subject is gone */
/* Frames first, then contents, back to front. `screen` is where title bars must
 * stay reachable: a panel dragged off the edge is pulled back. */
void   wm_draw(Wm *wm, void *app, Fb *fb, Rect screen);

/* Mouse events return 1 if a panel took them (so Arrange must not see them). */
int    wm_mouse_down(Wm *wm, void *app, int x, int y);
void   wm_mouse_move(Wm *wm, void *app, int x, int y);
void   wm_mouse_up(Wm *wm, void *app, int x, int y);
int    wm_key_down(Wm *wm, void *app, int key, int mods);   /* to the active panel only */
int    wm_wheel(Wm *wm, void *app, int x, int y, int dx, int dy);   /* to the panel under the pointer */
/* The front panel's autoscroll hook, if it has one: the pointer is held down and the app wakes to let a
 * drag at the edge of a view scroll it. 1 if the panel scrolled. */
int    wm_autoscroll(Wm *wm, void *app, int x, int y);
int    wm_covers(const Wm *wm, int x, int y);              /* 1 if a panel is under the point */
Panel *wm_panel_at(const Wm *wm, int x, int y);            /* the front-most panel under the point, or NULL */
int    wm_modal(const Wm *wm);                              /* 1 while a modal panel is in front */
void   wm_song_replaced(Wm *wm);

#endif
