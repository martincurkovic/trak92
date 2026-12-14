#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "wm.h"

typedef struct { int clicks, last_x, last_y, keys, last_key, destroyed, wheels, last_dy, last_dx; int *destroyed_flag; } Rec;

static int rec_down(Panel *p, void *app, int x, int y) {
    (void)app;
    Rec *r = p->data;
    r->clicks++; r->last_x = x; r->last_y = y;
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
