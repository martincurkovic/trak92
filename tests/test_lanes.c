#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/lanes.h"

static Part empty(void) {
    Part p;
    memset(&p, 0, sizeof p);
    p.length = 100000;
    return p;
}
static void drop(Part *p) { free(p->notes); free(p->events); }

static void test_events(void) {
    Lane cc = {LANE_CONTROLLER, 1}, bend = {LANE_BEND, 0}, press = {LANE_PRESSURE, 0}, vel = {LANE_VELOCITY, 0};
    CHECK(lane_max(cc) == 127 && lane_max(bend) == 16383 && lane_max(press) == 127);

    Event e = lane_event(cc, 3, 480, 99);
    CHECK(e.tick == 480 && e.len == 3 && e.b[0] == 0xB3 && e.b[1] == 1 && e.b[2] == 99);
    CHECK(lane_event((Lane){LANE_PROGRAM, 0}, 4, 0, 33).len == 2 && lane_event((Lane){LANE_PROGRAM, 0}, 4, 0, 33).b[0] == 0xC4);
    CHECK(lane_matches((Lane){LANE_PROGRAM, 0}, &(Event){0, 2, {0xC1, 9, 0}}) && lane_value(&(Event){0, 2, {0xC1, 9, 0}}) == 9);
    CHECK(lane_matches(cc, &e) && lane_value(&e) == 99 && !lane_matches((Lane){LANE_CONTROLLER, 7}, &e) && !lane_matches(bend, &e));
    e = lane_event(cc, 3, 0, 500);                                                  /* held within range */
    CHECK(lane_value(&e) == 127);
    e = lane_event(cc, 99, 0, -4);                                                  /* and the channel */
    CHECK(e.b[0] == 0xBF && lane_value(&e) == 0);

    e = lane_event(bend, 0, 10, BEND_CENTER);
    CHECK(e.b[0] == 0xE0 && e.b[1] == 0 && e.b[2] == 0x40 && lane_value(&e) == BEND_CENTER && lane_matches(bend, &e));
    e = lane_event(bend, 1, 10, 16383);
    CHECK(e.b[1] == 0x7F && e.b[2] == 0x7F && lane_value(&e) == 16383);
    e = lane_event(bend, 1, 10, 1000);
    CHECK(lane_value(&e) == 1000);
    e = lane_event(press, 2, 5, 70);
    CHECK(e.len == 2 && e.b[0] == 0xD2 && e.b[1] == 70 && lane_value(&e) == 70 && lane_matches(press, &e));
    CHECK(!lane_matches(vel, &e));                                                  /* velocity has no events */

    char n[16];
    lane_name(vel, n, sizeof n); CHECK(strcmp(n, "Vel") == 0);
    lane_name(bend, n, sizeof n); CHECK(strcmp(n, "Bend") == 0);
    lane_name(cc, n, sizeof n); CHECK(strcmp(n, "Mod") == 0);
    lane_name((Lane){LANE_CONTROLLER, 21}, n, sizeof n); CHECK(strcmp(n, "CC 21") == 0);
    lane_long_name(cc, n, sizeof n); CHECK(strcmp(n, "Mod Wheel (1)") == 0);
    lane_long_name((Lane){LANE_CONTROLLER, 21}, n, sizeof n); CHECK(strcmp(n, "Controller 21") == 0);
}

static void test_edit(void) {
    Lane mod = {LANE_CONTROLLER, 1}, vol = {LANE_CONTROLLER, 7};
    Part p = empty();
    CHECK(lane_set(&p, mod, 2, 100, 50) == 1 && p.nevents == 1);
    CHECK(lane_set(&p, mod, 5, 100, 50) == 0 && p.nevents == 1);                   /* already there */
    CHECK(lane_set(&p, mod, 5, 100, 60) == 1 && p.nevents == 1 && lane_value(&p.events[0]) == 60);
    CHECK((p.events[0].b[0] & 15) == 2);                                           /* it kept its channel */
    CHECK(lane_set(&p, vol, 2, 100, 10) == 1 && p.nevents == 2);                   /* another controller, same tick */
    CHECK(lane_set(&p, mod, 2, 200, 70) == 1 && p.nevents == 3);

    CHECK(lane_find(&p, mod, 190, 20) == 2 && lane_find(&p, mod, 190, 5) == -1);
    CHECK(lane_find(&p, mod, 140, 100) == 0);                                      /* the nearer of two */
    CHECK(lane_find(&p, vol, 100, 0) == 1);

    CHECK(lane_remove(&p, 0) == 1 && p.nevents == 2 && p.events[0].b[1] == 7);
    CHECK(lane_remove(&p, 5) == 0 && lane_remove(&p, -1) == 0);
    drop(&p);

    Part q = empty();                                                               /* a ramp */
    CHECK(lane_ramp(&q, mod, 0, 0, 0, 480, 120, 120) == 5 && q.nevents == 5);
    int vals[] = {0, 30, 60, 90, 120};
    for (int i = 0; i < 5; i++) {
        int found = 0;
        for (int j = 0; j < 5; j++) if (q.events[j].tick == i * 120 && lane_value(&q.events[j]) == vals[i]) found = 1;
        CHECK(found);
    }
    CHECK(lane_ramp(&q, mod, 0, 0, 0, 480, 120, 120) == 0);                         /* again: nothing changes */
    CHECK(lane_ramp(&q, mod, 0, 480, 0, 0, 120, 200) == 4 && q.nevents == 7);   /* backwards, coarser: events at 0, 200, 400, 480 (two of them were there) */
    drop(&q);

    Part r = empty();
    CHECK(lane_ramp(&r, mod, 0, 50, 10, 50, 90, 120) == 1 && r.nevents == 1 && lane_value(&r.events[0]) == 90);   /* one point */
    drop(&r);
    Part b = empty();                                                               /* a bend ramp from the bottom to the top */
    CHECK(lane_ramp(&b, (Lane){LANE_BEND, 0}, 0, 0, 0, 960, 16383, 480) == 3);
    drop(&b);
}

int main(void) {
    test_events();
    test_edit();
    return finish();
}
