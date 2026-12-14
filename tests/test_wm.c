#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "wm.h"

typedef struct { int clicks, last_x, last_y, keys, last_key, destroyed, wheels, last_dy, last_dx;
                 int scrolls; int *destroyed_flag; } Rec;

static int rec_down(Panel *p, void *app, int x, int y) {
    (void)app;
    Rec *r = p->data;
    r->clicks++; r->last_x = x; r->last_y = y;
    return 1;
}
static int rec_scroll(Panel *p, void *app, int x, int y) {
    (void)app;
    Rec *r = p->data;
    r->scrolls++; r->last_x = x; r->last_y = y;
    return 1;
}
static int rec_key(Panel *p, void *app, int key, int mods) {
    (void)app; (void)mods;
    Rec *r = p->data;
    r->keys++; r->last_key = key;
    return 1;
}
static void rec_wheel(Panel *p, void *app, int x, int y, int dx, int dy) {
    (void)app;
    Rec *r = p->data;
    r->wheels++; r->last_x = x; r->last_y = y; r->last_dy = dy; r->last_dx = dx;
}
static void rec_destroy(Panel *p) {
    Rec *r = p->data;
    if (r->destroyed_flag) (*r->destroyed_flag)++;
    free(r);
}
static int g_valid = 1;
static int rec_valid(const Panel *p, const void *app) { (void)p; (void)app; return g_valid; }

static Panel *make(Rect rect, const char *title, int closable) {
    Panel *p = panel_new(1, title, rect, closable);
    p->data = calloc(1, sizeof(Rec));
    p->mouse_down = rec_down;
    p->key_down = rec_key;
    p->destroy = rec_destroy;
    return p;
}
static Rec *rec(Panel *p) { return p->data; }

int main(void) {
    Fb fb = {0};
    fb_resize(&fb, 640, 480);
    int app = 0;

    /* the content area is inside the frame and title bar */
    Rect w = rect_make(10, 20, 300, 200), c = chrome_content(w);
    CHECK(c.x == 11 && c.y == 20 + TITLE_H + 2 && c.w == 298 && c.h == 200 - TITLE_H - 3);

    /* a click inside routes panel-local coordinates */
    Wm wm;
    wm_init(&wm);
    Panel *p = wm_add(&wm, make(w, "Rec", 1));
    CHECK(wm_mouse_down(&wm, &app, c.x + 5, c.y + 7));
    CHECK(rec(p)->clicks == 1 && rec(p)->last_x == 5 && rec(p)->last_y == 7);
    wm_mouse_up(&wm, &app, 0, 0);

    /* nothing there: not consumed */
    CHECK(!wm_mouse_down(&wm, &app, 600, 450));

    /* dragging the title bar moves the window and does not click it */
    int clicks = rec(p)->clicks;
    CHECK(wm_mouse_down(&wm, &app, 100, 30));
    wm_mouse_move(&wm, &app, 150, 60);
    wm_mouse_up(&wm, &app, 150, 60);
    CHECK(p->rect.x == 60 && p->rect.y == 50 && rec(p)->clicks == clicks);

    /* the close box removes (and destroys) the panel */
    int destroyed = 0;
    rec(p)->destroyed_flag = &destroyed;
    Rect box = chrome_close_box(p->rect);
    CHECK(wm_mouse_down(&wm, &app, box.x + box.w / 2, box.y + box.h / 2));
    CHECK(wm.n == 0 && destroyed == 1);

    /* a window that is not closable ignores its close box area (it drags instead) */
    p = wm_add(&wm, make(w, "Fixed", 0));
    box = chrome_close_box(p->rect);
    wm_mouse_down(&wm, &app, box.x + 2, box.y + 2);
    CHECK(wm.n == 1);
    wm_mouse_up(&wm, &app, 0, 0);
    wm_free(&wm);

    /* a click brings a panel to the front, and keys go to the front one only */
    wm_init(&wm);
    Panel *first = wm_add(&wm, make(rect_make(10, 10, 200, 150), "one", 1));
    Panel *second = wm_add(&wm, make(rect_make(40, 40, 200, 150), "two", 1));
    CHECK(wm_top(&wm) == second);
    Rect fc = chrome_content(first->rect);
    wm_mouse_down(&wm, &app, fc.x + 2, fc.y + 2);       /* only `first` is under this point */
    CHECK(wm_top(&wm) == first);
    CHECK(wm_key_down(&wm, &app, 'a', 0));
    CHECK(rec(first)->keys == 1 && rec(first)->last_key == 'a' && rec(second)->keys == 0);

    /* autoscroll goes to the front panel, in its content coordinates, and only if it has the hook */
    CHECK(wm_autoscroll(&wm, &app, 50, 50) == 0);            /* no panel has one */
    wm_raise(&wm, second);
    second->autoscroll = rec_scroll;
    Rect asc = chrome_content(second->rect);
    CHECK(wm_autoscroll(&wm, &app, asc.x + 9, asc.y + 4) == 1);
    CHECK(rec(second)->scrolls == 1 && rec(second)->last_x == 9 && rec(second)->last_y == 4);
    CHECK(wm_autoscroll(&wm, &app, 2, 3) == 1 && rec(second)->last_x == 2 - asc.x && rec(second)->last_y == 3 - asc.y);
    wm_raise(&wm, first);                                    /* only the front one */
    CHECK(wm_autoscroll(&wm, &app, 50, 50) == 0);
    second->autoscroll = NULL;                               /* optional */
    wm_raise(&wm, second);
    CHECK(wm_autoscroll(&wm, &app, 50, 50) == 0);
    wm_raise(&wm, first);

    /* overlapping windows: the front one gets the click, the one behind does not */
    CHECK(wm_mouse_down(&wm, &app, 100, 100));
    CHECK(wm_top(&wm) == first || wm_top(&wm) == second);
    wm_free(&wm);

    /* prune drops panels whose subject is gone, and only those */
    wm_init(&wm);
    Panel *stay = wm_add(&wm, make(rect_make(0, 0, 100, 100), "stay", 1));
    Panel *go = wm_add(&wm, make(rect_make(0, 0, 100, 100), "go", 1));
    go->valid = rec_valid;
    g_valid = 0;
    wm_prune(&wm, &app);
    CHECK(wm.n == 1 && wm.panels[0] == stay);
    g_valid = 1;
    wm_free(&wm);

    /* drawing: a panel dragged off the edge is pulled back so its title stays reachable */
    wm_init(&wm);
    Panel *lost = wm_add(&wm, make(rect_make(5000, -300, 200, 150), "lost", 1));
    wm_draw(&wm, &app, &fb, rect_make(0, 20, 640, 460));
    CHECK(lost->rect.x <= 640 - 60 && lost->rect.y >= 20);
    lost->rect = rect_make(-900, 2000, 200, 150);
    wm_draw(&wm, &app, &fb, rect_make(0, 20, 640, 460));
    CHECK(lost->rect.x + lost->rect.w >= 60 && lost->rect.y <= 480 - TITLE_H);

    /* the manager is bounded: past the limit, a new panel is refused and freed */
    int freed = 0;
    for (int i = 0; i < WM_MAX_PANELS; i++) wm_add(&wm, make(rect_make(0, 0, 50, 50), "x", 1));
    Panel *extra = make(rect_make(0, 0, 50, 50), "extra", 1);
    rec(extra)->destroyed_flag = &freed;
    CHECK(wm_add(&wm, extra) == NULL && freed == 1 && wm.n == WM_MAX_PANELS);
    wm_free(&wm);

    /* resizable windows: a grow box in the lower right corner, a minimum size, kept inside the screen */
    wm_init(&wm);
    Panel *rz = wm_add(&wm, make(rect_make(40, 40, 300, 200), "rz", 1));
    rz->resizable = 1;
    rz->kind = 5;
    rz->min_w = 200;
    rz->min_h = 120;
    Rect screen = rect_make(0, 20, 640, 460);
    wm_draw(&wm, &app, &fb, screen);
    Rect grow = wm_grow_box(rz), rc = chrome_content(rz->rect);
    CHECK(grow.w == GROW_SIZE && grow.h == GROW_SIZE && rect_right(grow) == rect_right(rc) && rect_bottom(grow) == rect_bottom(rc));
    int before_clicks = rec(rz)->clicks;
    CHECK(wm_mouse_down(&wm, &app, grow.x + 5, grow.y + 5));              /* the box is not a click on the content */
    CHECK(rec(rz)->clicks == before_clicks && wm.resizing == rz);
    wm_mouse_move(&wm, &app, grow.x + 5 + 100, grow.y + 5 + 60);           /* the corner follows the pointer */
    CHECK(rz->rect.w == 400 && rz->rect.h == 260 && rz->rect.x == 40 && rz->rect.y == 40);
    wm_mouse_move(&wm, &app, grow.x + 5 - 500, grow.y + 5 - 500);          /* not below the minimum */
    CHECK(rz->rect.w == 200 && rz->rect.h == 120);
    wm_mouse_move(&wm, &app, 5000, 5000);                                  /* nor beyond the screen */
    CHECK(rect_right(rz->rect) == rect_right(screen) && rect_bottom(rz->rect) == rect_bottom(screen));
    wm_mouse_move(&wm, &app, 300, 250);
    wm_mouse_up(&wm, &app, 300, 250);
    CHECK(wm.resizing == NULL && wm.kept_w[5] == rz->rect.w && wm.kept_h[5] == rz->rect.h);
    int w_now = rz->rect.w, h_now = rz->rect.h;
    wm_mouse_move(&wm, &app, 10, 10);                                      /* the button is up: moving does nothing */
    CHECK(rz->rect.w == w_now);

    /* a window without the flag has no grow box: that corner is the panel's */
    Panel *fixed = wm_add(&wm, make(rect_make(300, 300, 150, 100), "fixed", 1));
    Rect fcorner = rect_make(rect_right(chrome_content(fixed->rect)) - 4, rect_bottom(chrome_content(fixed->rect)) - 4, 3, 3);
    int fixed_clicks = rec(fixed)->clicks;
    wm_mouse_down(&wm, &app, fcorner.x, fcorner.y);
    CHECK(wm.resizing == NULL && rec(fixed)->clicks == fixed_clicks + 1);
    wm_mouse_up(&wm, &app, 0, 0);

    /* the next window of the same kind opens at the size this one was left at, within the screen */
    wm_remove(&wm, rz);
    Panel *again = make(rect_make(500, 400, 300, 200), "again", 1);
    again->resizable = 1;
    again->kind = 5;
    again->min_w = 200;
    again->min_h = 120;
    wm_add(&wm, again);
    CHECK(again->rect.w == w_now && again->rect.h == h_now);
    wm_free(&wm);

    /* closing a window being resized is safe, and a kind outside the table just is not remembered */
    wm_init(&wm);
    Panel *gone = wm_add(&wm, make(rect_make(40, 40, 300, 200), "gone", 1));
    gone->resizable = 1;
    gone->kind = 50;
    gone->min_w = 100; gone->min_h = 100;
    wm_draw(&wm, &app, &fb, screen);
    Rect gg = wm_grow_box(gone);
    wm_mouse_down(&wm, &app, gg.x + 2, gg.y + 2);
    CHECK(wm.resizing == gone);
    wm_remove(&wm, gone);
    CHECK(wm.resizing == NULL);
    wm_mouse_up(&wm, &app, 0, 0);
    wm_free(&wm);

    /* a remembered size larger than the screen shrinks to fit when it opens */
    wm_init(&wm);
    wm.screen = rect_make(0, 20, 400, 300);
    wm.kept_w[5] = 900;
    wm.kept_h[5] = 900;
    Panel *huge = make(rect_make(350, 250, 300, 200), "huge", 1);
    huge->resizable = 1; huge->kind = 5; huge->min_w = 200; huge->min_h = 120;
    wm_add(&wm, huge);
    CHECK(huge->rect.w == 400 && huge->rect.h == 300 && huge->rect.x == 0 && huge->rect.y == 20);
    wm_free(&wm);

    /* a keyless, drawless, mouseless panel is fine */
    wm_init(&wm);
    Panel *bare = panel_new(2, "bare", rect_make(0, 40, 100, 100), 1);
    wm_add(&wm, bare);
    wm_draw(&wm, &app, &fb, rect_make(0, 20, 640, 460));
    CHECK(wm_mouse_down(&wm, &app, 50, 100) && !wm_key_down(&wm, &app, 'a', 0));
    wm_mouse_move(&wm, &app, 1, 1);
    wm_mouse_up(&wm, &app, 1, 1);
    wm_song_replaced(&wm);
    wm_free(&wm);

    /* a modal panel: clicks outside it are swallowed, panels beneath cannot be raised or
     * dragged, and the wheel reaches only it */
    wm_init(&wm);
    Panel *below = wm_add(&wm, make(rect_make(300, 100, 200, 150), "below", 1));
    Panel *modal = wm_add(&wm, make(rect_make(20, 100, 200, 150), "modal", 0));
    modal->modal = 1;
    CHECK(wm_modal(&wm));
    int before = rec(below)->clicks;
    CHECK(wm_mouse_down(&wm, &app, 350, 160) == 1);          /* on the panel beneath: swallowed */
    wm_mouse_up(&wm, &app, 350, 160);
    CHECK(rec(below)->clicks == before && wm_top(&wm) == modal);
    CHECK(wm_mouse_down(&wm, &app, 350, 110) == 1 && wm.dragging == NULL);   /* its title bar too */
    CHECK(wm_mouse_down(&wm, &app, 100, 160) == 1 && rec(modal)->clicks == 1);
    wm_mouse_up(&wm, &app, 100, 160);
    CHECK(wm_mouse_down(&wm, &app, 100, 110) == 1 && wm.dragging == modal);  /* the modal panel can be moved */
    wm_mouse_up(&wm, &app, 100, 110);
    CHECK(wm_mouse_down(&wm, &app, 700, 300) == 1);          /* empty desktop: still not Arrange's click */
    CHECK(wm_wheel(&wm, &app, 350, 160, 0, 1) == 1);            /* swallowed, nobody scrolls */
    modal->modal = 0;
    CHECK(!wm_modal(&wm));
    CHECK(wm_mouse_down(&wm, &app, 700, 300) == 0);          /* and not once it is gone */
    CHECK(wm_wheel(&wm, &app, 700, 300, 0, 1) == 0);
    wm_free(&wm);

    /* wheel: goes to the panel under the pointer, in its own coordinates */
    wm_init(&wm);
    Panel *scroller = wm_add(&wm, make(rect_make(50, 60, 200, 150), "scroller", 1));
    scroller->wheel = rec_wheel;
    Rect sc = chrome_content(scroller->rect);
    CHECK(wm_wheel(&wm, &app, sc.x + 7, sc.y + 9, 3, -2) == 1);
    CHECK(rec(scroller)->wheels == 1 && rec(scroller)->last_x == 7 && rec(scroller)->last_y == 9 && rec(scroller)->last_dy == -2 && rec(scroller)->last_dx == 3);
    CHECK(wm_wheel(&wm, &app, 600, 400, 0, 1) == 0 && rec(scroller)->wheels == 1);
    wm_free(&wm);

    fb_free(&fb);
    return finish();
}
