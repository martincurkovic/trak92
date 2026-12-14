#include <math.h>
#include <string.h>
#include <time.h>

#include "check.h"
#include "core/player.h"

#define MAX_LOG 512
static uint8_t g_log[MAX_LOG][3];
static int g_n;
static void log_sink(void *ud, const uint8_t *msg, int len) {
    (void)ud;
    if (g_n < MAX_LOG && len == 3) memcpy(g_log[g_n++], msg, 3);
}

static void sleep_ms(int ms) {
    struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

static Song one_note(void) {              /* one note, 0 .. 480 ticks = 0.5 s at 120 bpm */
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "t", 0);
    Part *p = track_add_part(t, 0, 480, "p");
    part_add_note(p, (Note){0, 480, 60, 100, 0});
    return s;
}

static int count_status(int status) {
    int c = 0;
    for (int i = 0; i < g_n; i++) if (g_log[i][0] == status) c++;
    return c;
}

int main(void) {
    Song song = one_note();
    Player p;
    player_init(&p, log_sink, NULL);

    /* nothing to play: refuse, unless recording into an empty song */
    Song empty;
    song_init(&empty, 480);
    CHECK(!player_play(&p, &empty, 0));
    CHECK(!p.playing);
    song_free(&empty);

    /* play: the note starts, position follows the clock */
    g_n = 0;
    CHECK(player_play(&p, &song, 0) && p.playing);
    sleep_ms(100);
    double pos = player_position(&p, &song);
    CHECK(pos > 40 && pos < 340);                     /* 0.1 s = 96 ticks; generous for a busy box */
    CHECK(count_status(0x90) == 1 && count_status(0x80) == 0);

    /* stop keeps the position and silences every channel: 32 messages */
    player_stop(&p, &song, 0);
    CHECK(!p.playing && p.playhead > 40 && p.playhead < 400);
    int controllers = 0;
    for (int i = 0; i < g_n; i++) if ((g_log[i][0] & 0xF0) == 0xB0) controllers++;
    CHECK(controllers == 32);

    /* resuming starts from the playhead, not the top */
    double resume_from = p.playhead;
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    CHECK(p.start_tick == (int)resume_from);
    player_stop(&p, &song, 1);
    CHECK(p.playhead == 0.0);

    /* at the end of the song it stops by itself and rewinds */
    p.playhead = 0.0;
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    int stopped = 0;
    for (int i = 0; i < 100 && !stopped; i++) { sleep_ms(20); stopped = player_update(&p, &song, 0); }
    CHECK(stopped && !p.playing && p.playhead == 0.0);
    CHECK(count_status(0x80) >= 1);                    /* the note was released */

    /* recording keeps going past the end */
    p.playhead = 0.0;
    CHECK(player_play(&p, &song, 1));
    sleep_ms(650);
    CHECK(player_update(&p, &song, 1) == 0 && p.playing && p.playhead > 480);
    player_stop(&p, &song, 0);

    /* the metronome makes an empty song playable and clicks on channel 10 */
    Song quiet;
    song_init(&quiet, 480);
    p.playhead = 0.0;
    p.metronome = 1;
    g_n = 0;
    CHECK(player_play(&p, &quiet, 0));
    sleep_ms(30);
    player_stop(&p, &quiet, 1);
    CHECK(count_status(0x99) >= 1);
    song_free(&quiet);

    song_free(&song);
    return finish();
}
