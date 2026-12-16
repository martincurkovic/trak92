/* The audio device wrapper, against SDL's dummy audio driver (no sound card needed). Built without
 * AddressSanitizer: libSDL2 cannot be linked into one. */
#define SDL_MAIN_HANDLED                         /* (no SDL_main on Windows: the test has its own main) */
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "beep.h"
#include "check.h"

static void sleep_ms(int ms) {
    struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

int main(void) {
    setenv("SDL_AUDIODRIVER", "dummy", 1);

    Beep *b = beep_open();
    CHECK(b != NULL);
    if (b) {
        beep_trigger(b, 1);                                       /* the accent and a normal beat, from this thread... */
        sleep_ms(60);
        beep_trigger(b, 0);
        sleep_ms(60);
        beep_set_pitches(b, 3000, 500);
        beep_set_pitches(b, -5, 999999);                            /* clamped inside, not rejected */
        beep_trigger(b, 1);
        sleep_ms(60);
        uint8_t accent[3] = {0x99, 76, 112}, normal[3] = {0x99, 77, 72}, short_msg[1] = {0x99};
        beep_click_sink(b, accent, 3);                              /* ... and as the dispatcher's click sink */
        beep_click_sink(b, normal, 3);
        beep_click_sink(b, short_msg, 1);                           /* too short to mean anything: ignored */
        sleep_ms(60);
        for (int i = 0; i < 2000; i++) beep_trigger(b, i & 1);      /* a burst from this thread while the callback runs */
        sleep_ms(30);
    }
    beep_close(b);

    /* it can be opened again, and from several threads at once the trigger is safe: just hammer it from the main one */
    b = beep_open();
    CHECK(b != NULL);
    beep_close(b);

    /* the devices the system has, by name; a buffer size is asked for and what was granted is reported, in a power of two within range */
    int n = beep_device_count();
    CHECK(n >= 0 && n < 64);
    for (int i = 0; i < n; i++) CHECK(beep_device_name(i) != NULL && beep_device_name(i)[0]);
    CHECK(beep_device_name(-1) == NULL && beep_device_name(n) == NULL);
    b = beep_open_with(NULL, 128);
    CHECK(b != NULL && beep_device(b)[0] == 0);
    if (b) {
        CHECK(beep_frames(b) == 128 && beep_latency_ms(b) > 1.0 && beep_latency_ms(b) < 6.0);
        CHECK(beep_reopen(b, NULL, 1024) == 1 && beep_frames(b) == 1024 && beep_latency_ms(b) > 20.0);
        CHECK(beep_reopen(b, NULL, 100) == 1 && beep_frames(b) == 128);          /* held to a power of two: the next one up */
        CHECK(beep_reopen(b, NULL, 99999) == 1 && beep_frames(b) == 4096);
        CHECK(beep_reopen(b, NULL, 0) == 1 && beep_frames(b) == BEEP_FRAMES_DEFAULT);
        if (n > 0) {
            char first[BEEP_DEVICE_NAME];
            snprintf(first, sizeof first, "%s", beep_device_name(0));
            CHECK(beep_reopen(b, first, 256) == 1 && strcmp(beep_device(b), first) == 0);          /* a device by its name */
        }
        CHECK(beep_reopen(b, "No Such Device", 256) == 0 && beep_device(b)[0] == 0 && beep_frames(b) == 256);   /* it would not open: the default is in use */
        beep_trigger(b, 1);                                                      /* still a working beep after all that */
        sleep_ms(40);
    }
    beep_close(b);
    Beep *named = beep_open_with("No Such Device", 256);                         /* at launch too: a missing device falls back to the default */
    CHECK(named != NULL && beep_device(named)[0] == 0);
    beep_close(named);
    CHECK(beep_reopen(NULL, NULL, 256) == -1 && beep_device(NULL)[0] == 0 && beep_frames(NULL) == 0 && beep_latency_ms(NULL) == 0.0);

    /* with nothing to open there is no beep, and every call is safe on NULL */
    setenv("SDL_AUDIODRIVER", "no-such-driver", 1);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    CHECK(beep_open() == NULL);
    beep_trigger(NULL, 1);
    beep_set_pitches(NULL, 1, 1);
    beep_click_sink(NULL, (uint8_t[]){0x99, 76, 1}, 3);
    beep_close(NULL);
    return finish();
}
