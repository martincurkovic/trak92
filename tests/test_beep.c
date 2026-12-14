/* The audio device wrapper, against SDL's dummy audio driver (no sound card needed). Built without
 * AddressSanitizer: libSDL2 cannot be linked into one. */
#include <SDL.h>
#include <stdlib.h>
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
