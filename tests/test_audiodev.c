/* The real output device, silent: the callback runs, the engine's transport moves with it, and a start at an instant lands where it should. Skipped where the
 * machine has no output device (a headless runner). Nothing audible is ever played: the engine has no plan. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "core/audiodev.h"
#include "core/scheduler.h"

static void wait_for_callbacks(AudioDev *d, unsigned long n) {
    unsigned long start = audiodev_callbacks(d);
    for (int i = 0; i < 500 && audiodev_callbacks(d) < start + n; i++) usleep(2000);
}

int main(void) {
    char name[AUDIODEV_NAME];
    int count = audiodev_output_count();
    CHECK(count >= 0 && count <= 64);
    CHECK(!audiodev_output_name(-1, name, sizeof name) && name[0] == 0 && !audiodev_output_name(count, name, sizeof name) && !audiodev_output_name(0, name, 0));
    for (int i = 0; i < count; i++) CHECK(audiodev_output_name(i, name, sizeof name) && name[0]);

    int inputs = audiodev_input_count();                                     /* the devices with inputs are listed the same way */
    CHECK(inputs >= 0 && inputs <= 64);
    CHECK(!audiodev_input_name(-1, name, sizeof name) && name[0] == 0 && !audiodev_input_name(inputs, name, sizeof name) && !audiodev_input_name(0, name, 0));
    for (int i = 0; i < inputs; i++) CHECK(audiodev_input_name(i, name, sizeof name) && name[0] && strcmp(name, "Trak92 Input + Output") != 0);    /* (never our own joined device) */

    AudioDev *d = audiodev_open("", "", 256);
    if (!d) { printf("  (no audio output device: skipped)\n"); return finish(); }
    CHECK(audiodev_engine(d) && audiodev_rate(d) >= 8000 && audiodev_rate(d) <= 384000 && audiodev_as_asked(d));
    CHECK(audio_engine_rate(audiodev_engine(d)) == audiodev_rate(d));
    CHECK(audiodev_frames(d) >= AUDIODEV_FRAMES_MIN && audiodev_frames(d) <= 16384 && audiodev_latency_frames(d) >= audiodev_frames(d));
    CHECK(audiodev_name(d)[0] != 0 && audiodev_input_as_asked(d));           /* no separate input asked for: nothing to go wrong */
    CHECK(audiodev_input_channels(d) >= 0 && audiodev_input_channels(d) <= AUDIO_INPUTS && audio_engine_inputs(audiodev_engine(d)) == audiodev_input_channels(d));      /* the engine knows how many inputs came with the device */

    /* it runs: buffers are rendered, the transport sits still until told to play, then moves at the sample rate */
    wait_for_callbacks(d, 5);
    CHECK(audiodev_callbacks(d) >= 5);
    AudioEngine *e = audiodev_engine(d);
    CHECK(!audio_engine_playing(e) && audio_engine_position(e) == 0);
    audio_engine_play(e, 1000, 0.0, 0, 0, 0);
    wait_for_callbacks(d, 3);
    CHECK(audio_engine_playing(e) && audio_engine_position(e) > 1000);
    int64_t p0 = audio_engine_position(e);
    double t0 = clock_now();
    usleep(300000);
    int64_t p1 = audio_engine_position(e);
    double t1 = clock_now();
    double rate = (double)(p1 - p0) / (t1 - t0);
    CHECK(rate > 0.9 * audiodev_rate(d) && rate < 1.1 * audiodev_rate(d));              /* the cursor runs at the device's rate against the program's clock */
    audio_engine_stop(e);
    wait_for_callbacks(d, 3);
    CHECK(!audio_engine_playing(e));

    /* a start at an instant a second ahead: the cursor does not move until then, and has moved by (about) the right amount shortly after. (A second, so that neither a long sleep
     * nor a device that renders well ahead of what is heard gets there first.) */
    double at = clock_now() + 1.0;
    audio_engine_play(e, 0, at, 0, 0, 0);
    usleep(100000);
    CHECK(audio_engine_position(e) == 0);
    usleep(1100000);                                                                       /* 1.2 s after the request: 200 ms of play */
    double before = clock_now() - at;
    double position = (double)audio_engine_position(e);
    double after = clock_now() - at;
    double slack = 0.08 * audiodev_rate(d);                                                /* (the cursor is as of the last callback, */
    CHECK(position > before * audiodev_rate(d) - slack);
    CHECK(position < after * audiodev_rate(d) + audiodev_latency_frames(d) + slack);       /* which renders ahead by as much as the latency) */
    audio_engine_stop(e);

    /* a name that is not there: the default is used, and it says so */
    AudioDev *other = audiodev_open("No Such Interface 9000", "", 512);
    CHECK(other && !audiodev_as_asked(other));
    audiodev_close(other);
    /* an input that is not there: the output is as asked, the input is not, and the output's own inputs are in use (never a separate device, so nothing is joined and no microphone is opened) */
    other = audiodev_open("", "No Such Microphone 9000", 256);
    CHECK(other && audiodev_as_asked(other) && !audiodev_input_as_asked(other));
    audiodev_close(other);
    if (count > 0) {
        audiodev_output_name(0, name, sizeof name);
        other = audiodev_open(name, "", 128);
        CHECK(other && audiodev_as_asked(other) && strcmp(audiodev_name(other), name) == 0);
        audiodev_close(other);
    }
    /* changing the buffer size, as Preferences does, close and open: going up as well as down (a larger buffer once left the new unit running and never called, about half the time) */
    {
        static const int sizes[] = {256, 128, 512, 64, 1024, 32, 2048, 256, 512, 1024};
        int silent = 0;
        for (int i = 0; i < 10; i++) {
            audiodev_close(d);
            d = audiodev_open("", "", sizes[i]);
            CHECK(d != NULL);
            if (!d) { d = audiodev_open("", "", 256); break; }
            unsigned long start = audiodev_callbacks(d);
            for (int k = 0; k < 200 && audiodev_callbacks(d) < start + 5; k++) usleep(5000);
            if (audiodev_callbacks(d) < start + 5) silent++;
        }
        CHECK(silent == 0);
    }
    audiodev_close(d);
    audiodev_close(NULL);
    return finish();
}
