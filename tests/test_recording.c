#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/recording.h"

static Event msg(int tick, int a, int b, int c) {
    Event e = {tick, (uint8_t)((a & 0xF0) == 0xC0 || (a & 0xF0) == 0xD0 ? 2 : 3), {(uint8_t)a, (uint8_t)b, (uint8_t)c}};
    return e;
}

int main(void) {
    Take t;

    /* a simple note pair */
    Event pair[] = {msg(0, 0x90, 60, 100), msg(480, 0x80, 60, 0)};
    CHECK(recording_build(pair, 2, 0, &t));
    CHECK(t.nnotes == 1 && t.nevents == 0);
    CHECK(t.notes[0].tick == 0 && t.notes[0].length == 480 && t.notes[0].pitch == 60 &&
          t.notes[0].velocity == 100 && t.notes[0].channel == 0);
    take_free(&t);

    /* ticks are relative to the start tick */
    Event rel[] = {msg(1920, 0x90, 60, 100), msg(2400, 0x80, 60, 0)};
    CHECK(recording_build(rel, 2, 1920, &t));
    CHECK(t.notes[0].tick == 0 && t.notes[0].length == 480);
    take_free(&t);

    /* note-on with velocity 0 closes the note */
    Event zero[] = {msg(0, 0x90, 60, 100), msg(240, 0x90, 60, 0)};
    CHECK(recording_build(zero, 2, 0, &t));
    CHECK(t.nnotes == 1 && t.notes[0].length == 240);
    take_free(&t);

    /* retriggering a held note closes the previous one */
    Event retrig[] = {msg(0, 0x90, 60, 100), msg(120, 0x90, 60, 90), msg(360, 0x80, 60, 0)};
    CHECK(recording_build(retrig, 3, 0, &t));
    CHECK(t.nnotes == 2);
    CHECK(t.notes[0].tick == 0 && t.notes[0].length == 120 && t.notes[0].velocity == 100);
    CHECK(t.notes[1].tick == 120 && t.notes[1].length == 240 && t.notes[1].velocity == 90);
    take_free(&t);

    /* a note still held at the end is closed at the last tick (minimum length 1) */
    Event held[] = {msg(0, 0x90, 60, 100)};
    CHECK(recording_build(held, 1, 0, &t));
    CHECK(t.nnotes == 1 && t.notes[0].length == 1);
    take_free(&t);

    /* ...and at the last message's tick when there is one */
    Event held2[] = {msg(0, 0x90, 60, 100), msg(300, 0xB0, 7, 1)};
    CHECK(recording_build(held2, 2, 0, &t));
    CHECK(t.notes[0].length == 300 && t.nevents == 1);
    take_free(&t);

    /* controllers become events */
    Event cc[] = {msg(100, 0xB0, 7, 90), msg(200, 0xB0, 7, 100)};
    CHECK(recording_build(cc, 2, 0, &t));
    CHECK(t.nnotes == 0 && t.nevents == 2);
    CHECK(t.events[0].tick == 100 && t.events[1].tick == 200);
    CHECK(t.events[0].b[0] == 0xB0 && t.events[0].b[1] == 7 && t.events[0].b[2] == 90);
    take_free(&t);

    /* two-byte messages (program change) are kept with their length */
    Event pc[] = {msg(10, 0xC2, 5, 0)};
    CHECK(recording_build(pc, 1, 0, &t));
    CHECK(t.nevents == 1 && t.events[0].len == 2 && t.events[0].b[0] == 0xC2);
    take_free(&t);

    /* notes and controllers interleaved */
    Event mixed[] = {msg(0, 0x90, 60, 100), msg(50, 0xB0, 64, 127), msg(400, 0x80, 60, 0)};
    CHECK(recording_build(mixed, 3, 0, &t));
    CHECK(t.nnotes == 1 && t.nevents == 1);
    take_free(&t);

    /* channels stay separate: the same pitch on two channels is two notes */
    Event chans[] = {msg(0, 0x90, 60, 100), msg(0, 0x91, 60, 80), msg(100, 0x81, 60, 0), msg(200, 0x80, 60, 0)};
    CHECK(recording_build(chans, 4, 0, &t));
    CHECK(t.nnotes == 2);
    int ch0 = -1, ch1 = -1;
    for (int i = 0; i < 2; i++) { if (t.notes[i].channel == 0) ch0 = i; else ch1 = i; }
    CHECK(ch0 >= 0 && ch1 >= 0 && t.notes[ch0].length == 200 && t.notes[ch1].length == 100);
    take_free(&t);

    /* an unmatched note-off is ignored */
    Event orphan[] = {msg(10, 0x80, 60, 0)};
    CHECK(recording_build(orphan, 1, 0, &t));
    CHECK(t.nnotes == 0 && t.nevents == 0);
    take_free(&t);

    /* an event before the start tick clamps to zero rather than going negative */
    Event early[] = {msg(5, 0xB0, 7, 1)};
    CHECK(recording_build(early, 1, 100, &t));
    CHECK(t.events[0].tick == 0);
    take_free(&t);

    /* empty input */
    CHECK(recording_build(NULL, 0, 0, &t) && t.nnotes == 0 && t.nevents == 0 && t.notes == NULL);
    take_free(&t);

    /* recorded round a loop of 0..1920: a note pressed at 1800 and released at 100 on the next
     * pass was held across the loop end, and lasts until the end of the loop */
    Event wrap[] = {msg(1800, 0x90, 60, 100), msg(100, 0x80, 60, 0), msg(300, 0x90, 64, 80), msg(400, 0x80, 64, 0)};
    CHECK(recording_build_loop(wrap, 4, 0, 1920, &t) && t.nnotes == 2);
    CHECK(t.notes[0].pitch == 60 && t.notes[0].tick == 1800 && t.notes[0].length == 120);
    CHECK(t.notes[1].pitch == 64 && t.notes[1].tick == 300 && t.notes[1].length == 100);
    take_free(&t);
    CHECK(recording_build(wrap, 4, 0, &t) && t.notes[0].length == 1);     /* without a loop it is just 1 tick */
    take_free(&t);
    /* a note still held when the take stops after wrapping, and a retrigger that wrapped */
    Event wrap2[] = {msg(1900, 0x90, 60, 100), msg(50, 0x90, 60, 90), msg(200, 0x80, 60, 0), msg(1700, 0x90, 62, 70), msg(30, 0xB0, 7, 5)};
    CHECK(recording_build_loop(wrap2, 5, 0, 1920, &t) && t.nnotes == 3);
    CHECK(t.notes[0].tick == 1900 && t.notes[0].length == 20);
    CHECK(t.notes[2].pitch == 62 && t.notes[2].tick == 1700 && t.notes[2].length == 220);
    take_free(&t);

    /* a big burst: no overflow, every note paired */
    enum { N = 4000 };
    Event *burst = malloc(2 * N * sizeof *burst);
    for (int i = 0; i < N; i++) {
        burst[2 * i] = msg(i * 10, 0x90, i % 128, 100);
        burst[2 * i + 1] = msg(i * 10 + 5, 0x80, i % 128, 0);
    }
    CHECK(recording_build(burst, 2 * N, 0, &t) && t.nnotes == N && t.nevents == 0);
    take_free(&t);
    free(burst);

    /* a punched take: only [start, end] counts; a note held at the end is closed there, not at the last message */
    Event punched[] = {msg(100, 0x90, 55, 90), msg(150, 0x80, 55, 0),          /* before the start: not part of it */
                       msg(500, 0x90, 60, 100), msg(620, 0x80, 60, 0),         /* inside */
                       msg(900, 0x90, 64, 80),                                  /* held when the punch ends */
                       msg(1100, 0x90, 67, 70), msg(1150, 0x80, 67, 0)};       /* after the end */
    CHECK(recording_build_range(punched, 7, 480, 960, &t));
    CHECK(t.nnotes == 2);
    CHECK(t.notes[0].tick == 20 && t.notes[0].length == 120 && t.notes[0].pitch == 60);
    CHECK(t.notes[1].tick == 420 && t.notes[1].length == 60 && t.notes[1].pitch == 64);     /* 900 to 960 */
    take_free(&t);
    Event stray_off[] = {msg(300, 0x80, 60, 0), msg(500, 0x90, 62, 100), msg(700, 0x80, 62, 0)};   /* the release of a note held before */
    CHECK(recording_build_range(stray_off, 3, 480, 960, &t) && t.nnotes == 1 && t.notes[0].pitch == 62);
    take_free(&t);
    Event inside_cc[] = {msg(490, 0xB0, 7, 100), msg(2000, 0xB0, 7, 20)};
    CHECK(recording_build_range(inside_cc, 2, 480, 960, &t) && t.nevents == 1 && t.events[0].tick == 10);
    take_free(&t);
    CHECK(recording_build_range(punched, 0, 480, 960, &t) && t.nnotes == 0 && t.nevents == 0);       /* nothing played: empty */
    CHECK(recording_build_range(punched, 7, 480, 480, &t));                                            /* an end at the start still makes sense */
    CHECK(t.nnotes == 0);
    take_free(&t);
    Event held_only[] = {msg(600, 0x90, 60, 100)};
    CHECK(recording_build_range(held_only, 1, 480, 1000, &t) && t.nnotes == 1 && t.notes[0].length == 400);   /* to the end of the range */
    take_free(&t);

    return finish();
}
