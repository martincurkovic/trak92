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

static int g_beeps_total;
static void beep_counter(void *ud, const uint8_t *msg, int len) {
    int *accents = ud;
    (void)len;
    g_beeps_total++;
    if (msg[1] == 76) (*accents)++;
}

static int near(double a, double b) { return fabs(a - b) < 1e-6; }

/* Messages of one kind on any channel (0x90 for every note-on). */
static int count_type(int type) {
    int c = 0;
    for (int i = 0; i < g_n; i++) if ((g_log[i][0] & 0xF0) == type) c++;
    return c;
}

static int count_status(int status) {
    int c = 0;
    for (int i = 0; i < g_n; i++) if (g_log[i][0] == status) c++;
    return c;
}

/* Latency compensation, per track: the track whose gear is slowest is sent on time, the others are held back to match, and the song
 * position starts that long after the first message. */
static double g_when[MAX_LOG];
static void timed_sink(void *ud, const uint8_t *msg, int len) {
    (void)ud;
    if (g_n < MAX_LOG && len == 3) { g_when[g_n] = clock_now(); memcpy(g_log[g_n++], msg, 3); }
}

static double when_of(int status, int pitch) {
    for (int i = 0; i < g_n; i++) if (g_log[i][0] == status && g_log[i][1] == pitch) return g_when[i];
    return -1;
}

static void test_latency(void) {
    Song song;
    song_init(&song, 480);
    Track *a = song_add_track(&song, "quick", 0);
    part_add_note(track_add_part(a, 0, 480, "p"), (Note){0, 480, 60, 100, 0});
    Track *b = song_add_track(&song, "slow", 1);
    part_add_note(track_add_part(b, 0, 480, "q"), (Note){0, 480, 62, 100, 1});
    Player p;
    player_init(&p, timed_sink, NULL);
    player_set_latencies(&p, (int[]){0, 150}, 2);                      /* the first track's gear is instant, the second's takes 150 ms */
    g_n = 0;
    double before = clock_now();
    CHECK(player_play(&p, &song, 0));
    sleep_ms(300);
    double slow_on = when_of(0x91, 62), quick_on = when_of(0x90, 60);
    CHECK(slow_on > 0 && quick_on > 0);
    CHECK(slow_on - before < 0.05);                                    /* the slow one goes out at once... */
    CHECK(quick_on - slow_on > 0.12 && quick_on - slow_on < 0.22);     /* ...and the quick one 150 ms later, to sound together */
    CHECK(p.origin - slow_on > 0.12 && p.origin - slow_on < 0.22);     /* the position starts when the slow one's sound does */
    CHECK(fabs(p.origin - quick_on) < 0.03);
    double pos = player_position(&p, &song);
    CHECK(pos > 40 && pos < 400);                                      /* 0.3 s - 0.15 s: about 0.15 s of position = ~144 ticks */
    player_stop(&p, &song, 1);
    player_free(&p);

    /* a negative one holds that track back, past the others, and the position still starts with the first message */
    Player n;
    player_init(&n, timed_sink, NULL);
    player_set_latencies(&n, (int[]){0, -150}, 2);                     /* the second plays 150 ms later than the first */
    g_n = 0;
    double began = clock_now();
    CHECK(player_play(&n, &song, 0));
    sleep_ms(300);
    CHECK(when_of(0x90, 60) > 0 && when_of(0x91, 62) > 0);
    CHECK(when_of(0x90, 60) - began < 0.05);                           /* the first at once... */
    CHECK(when_of(0x91, 62) - when_of(0x90, 60) > 0.12 && when_of(0x91, 62) - when_of(0x90, 60) < 0.22);       /* ...the second 150 ms after it */
    CHECK(fabs(n.origin - when_of(0x90, 60)) < 0.03);
    player_stop(&n, &song, 1);
    player_free(&n);

    /* a slow one and a late one together: the late one waits for the slow one's lead as well */
    Player m;
    player_init(&m, timed_sink, NULL);
    player_set_latencies(&m, (int[]){100, -100}, 2);
    g_n = 0;
    CHECK(player_play(&m, &song, 0));
    sleep_ms(400);
    CHECK(when_of(0x90, 60) > 0 && when_of(0x91, 62) - when_of(0x90, 60) > 0.18 && when_of(0x91, 62) - when_of(0x90, 60) < 0.26);       /* 200 ms apart */
    CHECK(fabs(m.origin - (when_of(0x90, 60) + 0.1)) < 0.03);          /* the position begins when the slow one sounds, 100 ms after it is sent */
    player_stop(&m, &song, 1);
    player_free(&m);

    /* no latencies, or a track that has none set: everything on time, the position starts with the first message */
    Player q;
    player_init(&q, timed_sink, NULL);
    player_set_latencies(&q, (int[]){0}, 1);
    g_n = 0;
    CHECK(player_play(&q, &song, 0));
    sleep_ms(80);
    CHECK(fabs(when_of(0x90, 60) - when_of(0x91, 62)) < 0.02 && fabs(q.origin - when_of(0x90, 60)) < 0.03);
    player_stop(&q, &song, 1);
    player_free(&q);

    /* looping with different delays: the pass boundary is not disturbed, every note of every pass sounds, and the slow track's lead holds */
    Player r;
    player_init(&r, timed_sink, NULL);
    player_set_latencies(&r, (int[]){0, 100}, 2);
    r.cycle = 1;
    r.loop_start = 0;
    r.loop_end = 480;
    g_n = 0;
    CHECK(player_play(&r, &song, 0));
    sleep_ms(1300);
    player_stop(&r, &song, 1);
    int quick_ons = 0, slow_ons = 0;
    for (int i = 0; i < g_n; i++) { if (g_log[i][0] == 0x90) quick_ons++; if (g_log[i][0] == 0x91) slow_ons++; }
    CHECK(quick_ons >= 2 && quick_ons >= slow_ons - 1 && slow_ons >= 2);
    player_free(&r);
    song_free(&song);
}

/* MIDI clock out: Start, then 24 pulses a quarter note, and Stop when it stops; Song Position and Continue from partway. */
static int g_lens[MAX_LOG];
static void clock_sink(void *ud, const uint8_t *msg, int len) {
    (void)ud;
    if (g_n < MAX_LOG) { g_when[g_n] = clock_now(); memcpy(g_log[g_n], msg, (size_t)len); g_lens[g_n] = len; g_n++; }
}

static void test_clock(void) {
    Song song = one_note();
    Player p;
    player_init(&p, clock_sink, NULL);

    g_n = 0;
    CHECK(player_play(&p, &song, 0));                                     /* no clock asked for: none sent */
    sleep_ms(80);
    player_stop(&p, &song, 1);
    for (int i = 0; i < g_n; i++) CHECK(g_log[i][0] != 0xF8 && g_log[i][0] != 0xFA && g_log[i][0] != 0xFC);

    p.clock = 1;
    g_n = 0;
    double began = clock_now();
    CHECK(player_play(&p, &song, 0));
    sleep_ms(300);
    player_stop(&p, &song, 1);
    double ran = clock_now() - began;                                    /* 0.3 s, or more on a busy machine */
    int start_at = -1, pulses = 0, stop_at = -1;
    for (int i = 0; i < g_n; i++) {
        if (g_lens[i] == 1 && g_log[i][0] == 0xFA && start_at < 0) start_at = i;
        if (g_lens[i] == 1 && g_log[i][0] == 0xF8) pulses++;
        if (g_lens[i] == 1 && g_log[i][0] == 0xFC) stop_at = i;
    }
    CHECK(start_at >= 0 && start_at < 3);                               /* Start comes first (after at most the note) */
    CHECK(pulses >= 10 && pulses <= (int)(ran * 48) + 3);               /* 48 pulses a second at 120 bpm, for as long as it really ran */
    CHECK(stop_at == g_n - 1 || stop_at >= 0);                          /* and Stop is sent when it stops */
    double gap = 0;
    int seen = 0, last = -1;
    for (int i = 0; i < g_n; i++) if (g_lens[i] == 1 && g_log[i][0] == 0xF8) { if (last >= 0) { gap += g_when[i] - g_when[last]; seen++; } last = i; }
    CHECK(seen > 5 && fabs(gap / seen - 0.5 / 24) < 0.004);             /* one every 20.8 ms */

    /* from partway: the position (in sixteenths) and Continue */
    p.playhead = 240;                                                   /* 240 ticks = 2 sixteenths */
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    sleep_ms(60);
    player_stop(&p, &song, 0);
    int spp = -1, cont = -1;
    for (int i = 0; i < g_n; i++) {
        if (g_lens[i] == 3 && g_log[i][0] == 0xF2 && spp < 0) spp = i;
        if (g_lens[i] == 1 && g_log[i][0] == 0xFB && cont < 0) cont = i;
    }
    CHECK(spp >= 0 && g_log[spp][1] == 2 && g_log[spp][2] == 0 && cont > spp);
    player_free(&p);
    song_free(&song);
}

/* Live edits: the song is changed while it plays, and player_resync carries on from where it had got to with the new song. */
static int count_msgs(int status, int pitch) {                        /* note-ons (0x90) or -offs (0x80) of a pitch so far */
    int n = 0;
    for (int i = 0; i < g_n; i++) if (g_lens[i] == 3 && (g_log[i][0] & 0xF0) == status && g_log[i][1] == pitch && (status != 0x90 || g_log[i][2] > 0)) n++;
    return n;
}
static double msg_time(int status, int pitch, int nth) {                /* seconds after `t0` of the nth such message, or -1 */
    for (int i = 0; i < g_n; i++)
        if (g_lens[i] == 3 && (g_log[i][0] & 0xF0) == status && g_log[i][1] == pitch && (status != 0x90 || g_log[i][2] > 0) && nth-- == 0) return g_when[i];
    return -1;
}

static Song three_notes(void) {                                       /* 60 at 0 (0.5 s), 62 at 960 (1.0 s), 64 at 1920 (2.0 s); 120 bpm, 480 ticks a quarter */
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "t", 0);
    Part *p = track_add_part(t, 0, 4000, "p");
    part_add_note(p, (Note){0, 480, 60, 100, 0});
    part_add_note(p, (Note){960, 240, 62, 100, 0});
    part_add_note(p, (Note){1920, 240, 64, 100, 0});
    return s;
}

static void test_resync(void) {
    Player p;
    player_init(&p, clock_sink, NULL);

    /* a resync with nothing changed is invisible: nothing sounded twice, nothing cut, everything on time */
    Song song = three_notes();
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    double t0 = clock_now();
    sleep_ms(250);                                                      /* in the middle of the first note */
    double before = player_position(&p, &song);
    CHECK(player_resync(&p, &song) && p.playing);
    double after = player_position(&p, &song);
    CHECK(after >= before - 20 && after - before < 120);                /* ticks: about 1 ms = 1 tick at this tempo; no jump */
    sleep_ms(1150);
    player_stop(&p, &song, 1);
    CHECK(count_msgs(0x90, 60) == 1 && count_msgs(0x80, 60) == 1);       /* the sounding note went on, once, and ended once */
    CHECK(count_msgs(0x90, 62) == 1 && count_msgs(0x80, 62) == 1);
    double on60 = msg_time(0x90, 60, 0), off60 = msg_time(0x80, 60, 0), on62 = msg_time(0x90, 62, 0);
    CHECK(fabs(off60 - on60 - 0.5) < 0.02 && fabs(on62 - on60 - 1.0) < 0.02);
    (void)t0;
    song_free(&song);

    /* a note removed while it sounds is ended at once, and never again */
    song = three_notes();
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    sleep_ms(200);
    song.tracks[0].parts[0].nnotes = 3;
    memmove(&song.tracks[0].parts[0].notes[0], &song.tracks[0].parts[0].notes[1], 2 * sizeof(Note));
    song.tracks[0].parts[0].nnotes = 2;                                  /* the first note is gone */
    double cut = clock_now();
    CHECK(player_resync(&p, &song));
    CHECK(count_msgs(0x80, 60) == 1 && msg_time(0x80, 60, 0) >= cut - 0.005 && msg_time(0x80, 60, 0) < cut + 0.05);
    sleep_ms(1200);
    player_stop(&p, &song, 1);
    CHECK(count_msgs(0x90, 60) == 1 && count_msgs(0x80, 60) == 1 && count_msgs(0x90, 62) == 1 && count_msgs(0x80, 62) == 1);
    song_free(&song);

    /* a note shortened while it sounds ends where the edit says; one added ahead of the position is heard, once, in its place */
    song = three_notes();
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    double started = clock_now();
    sleep_ms(100);
    Part *part = &song.tracks[0].parts[0];
    part->notes[0].length = 240;                                         /* now ends at 0.25 s */
    part_add_note(part, (Note){720, 120, 70, 100, 0});                   /* new, at 0.75 s */
    CHECK(player_resync(&p, &song));
    sleep_ms(1050);
    player_stop(&p, &song, 1);
    double on = msg_time(0x90, 60, 0), off = msg_time(0x80, 60, 0), new_on = msg_time(0x90, 70, 0);
    CHECK(count_msgs(0x90, 60) == 1 && count_msgs(0x80, 60) == 1 && fabs(off - on - 0.25) < 0.02);
    CHECK(count_msgs(0x90, 70) == 1 && count_msgs(0x80, 70) == 1 && fabs(new_on - on - 0.75) < 0.02);
    CHECK(count_msgs(0x90, 62) == 1 && fabs(msg_time(0x90, 62, 0) - on - 1.0) < 0.02);
    (void)started;

    /* an edit that is already in the past is not played late: a note added behind the position stays silent */
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    sleep_ms(300);
    part_add_note(part, (Note){100, 50, 80, 100, 0});                    /* at 0.1 s: already gone by */
    CHECK(player_resync(&p, &song));
    sleep_ms(100);
    player_stop(&p, &song, 1);
    CHECK(count_msgs(0x90, 80) == 0);

    /* not while stopped, and a resync leaves the transport playing where it was (the song position keeps running) */
    CHECK(!player_resync(&p, &song));
    song_free(&song);

    /* MIDI clock switched on while playing: the receiver is told where we are and to continue, then the pulses follow; switched off, they stop */
    song = three_notes();
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    sleep_ms(150);
    p.clock = 1;
    p.resume_clock_start = 1;
    CHECK(player_resync(&p, &song));
    sleep_ms(200);
    int spp = -1, cont = -1, pulses = 0;
    for (int i = 0; i < g_n; i++) {
        if (g_lens[i] == 3 && g_log[i][0] == 0xF2 && spp < 0) spp = i;
        if (g_lens[i] == 1 && g_log[i][0] == 0xFB && cont < 0) cont = i;
        pulses += g_lens[i] == 1 && g_log[i][0] == 0xF8;
    }
    CHECK(spp >= 0 && cont > spp && pulses >= 5 && p.resume_clock_start == 0);
    p.clock = 0;
    CHECK(player_resync(&p, &song));
    int mark = g_n;
    sleep_ms(250);
    for (int i = mark; i < g_n; i++) CHECK(!(g_lens[i] == 1 && g_log[i][0] == 0xF8));
    player_stop(&p, &song, 1);
    song_free(&song);

    /* looping: a resync inside the loop keeps looping, with the edit heard on the next pass */
    song = three_notes();
    p.cycle = 1; p.loop_start = 0; p.loop_end = 960;
    g_n = 0;
    CHECK(player_play(&p, &song, 0) && p.looping);
    sleep_ms(300);
    part = &song.tracks[0].parts[0];
    part_add_note(part, (Note){480, 120, 72, 100, 0});                   /* at 0.5 s of every pass */
    CHECK(player_resync(&p, &song) && p.playing && p.looping);
    sleep_ms(1500);                                                      /* the rest of this pass and most of the next */
    player_stop(&p, &song, 1);
    CHECK(count_msgs(0x90, 72) >= 2 && count_msgs(0x90, 60) >= 2);       /* the new note every pass, the old one still looping */
    p.cycle = 0;
    song_free(&song);
    player_free(&p);
}

/* Playback rate: the song's own tempo scaled, from the start and while playing, with the position following. */
static void test_rate(void) {
    Player p;
    player_init(&p, clock_sink, NULL);
    Song song = three_notes();

    p.rate = 2.0;                                                       /* twice as fast: the note at 1.0 s is heard at 0.5 s */
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    CHECK(fabs(player_tick_at(&p, &song, p.origin + 0.3) - 0.3 * 2 * 960) < 1.0);   /* ticks: 0.3 s at twice 960 ticks a second */
    sleep_ms(650);
    player_stop(&p, &song, 1);
    double on60 = msg_time(0x90, 60, 0), on62 = msg_time(0x90, 62, 0), off60 = msg_time(0x80, 60, 0);
    CHECK(on60 > 0 && on62 > 0 && fabs(on62 - on60 - 0.5) < 0.025 && fabs(off60 - on60 - 0.25) < 0.025);

    /* changed while playing: a quarter of the song has gone by at normal speed, the rest at one and a half times */
    p.rate = 1.0;
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    sleep_ms(200);
    double before = player_position(&p, &song);
    double changed = clock_now() - p.origin;                            /* 0.2 s in, or later on a busy machine */
    player_set_rate(&p, &song, 1.5);
    double after = player_position(&p, &song);
    CHECK(p.playing && fabs(after - before) < 60);                      /* no jump */
    sleep_ms(700);
    player_stop(&p, &song, 1);
    on60 = msg_time(0x90, 60, 0);
    on62 = msg_time(0x90, 62, 0);
    CHECK(count_msgs(0x90, 60) == 1 && count_msgs(0x90, 62) == 1 && count_msgs(0x80, 60) == 1);
    CHECK(fabs(on62 - on60 - (changed + (1.0 - changed) / 1.5)) < 0.04);   /* 1.0 s of music: what had gone by at normal speed, the rest at one and a half */

    /* back to normal while playing, and the limits */
    p.rate = 1.25;
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    sleep_ms(100);
    player_set_rate(&p, &song, 1.0);
    CHECK(p.rate == 1.0);
    player_stop(&p, &song, 1);
    player_set_rate(&p, &song, 9.0);
    CHECK(p.rate == 2.0);
    player_set_rate(&p, &song, 0.01);
    CHECK(p.rate == 0.5);
    CHECK(!p.playing);                                                  /* stopped: only the setting changes */
    song_free(&song);
    player_free(&p);
}

static Song duck_song(void) {                                          /* a held pad, ducked to a kick on every beat */
    Song s;
    song_init(&s, 480);
    Track *pad = song_add_track(&s, "pad", 0);
    part_add_note(track_add_part(pad, 0, 3840, "pad"), (Note){0, 3840, 60, 100, 0});
    Track *kick = song_add_track(&s, "kick", 9);
    Part *kp = track_add_part(kick, 0, 3840, "kick");
    for (int beat = 0; beat < 8; beat++) part_add_note(kp, (Note){beat * 480, 60, 36, 100, 9});
    pad->duck = (DuckSettings){60, DUCK_TRACK, 0, 1, 0, DUCK_HARD, DUCK_REL_4, 0, 0};
    return s;
}

static int last_cc7(void) {                                            /* the value of the last volume message sent, or -1 */
    for (int i = g_n - 1; i >= 0; i--) if (g_log[i][0] == 0xB0 && g_log[i][1] == 7) return g_log[i][2];
    return -1;
}

static int lowest_cc7(void) {
    int low = 128;
    for (int i = 0; i < g_n; i++) if (g_log[i][0] == 0xB0 && g_log[i][1] == 7 && g_log[i][2] < low) low = g_log[i][2];
    return low;
}

static void test_duck_restore(void) {
    Player p;
    player_init(&p, log_sink, NULL);
    Song song = duck_song();

    /* stopped in the middle of a dip: the level goes back, after the silence, so the pad is not left quiet */
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    sleep_ms(120);
    CHECK(lowest_cc7() < 100);
    player_stop(&p, &song, 0);
    CHECK(g_n > 33 && g_log[g_n - 1][0] == 0xB0 && g_log[g_n - 1][1] == 7 && g_log[g_n - 1][2] == 100 && (g_log[g_n - 1][0] & 15) == 0);

    /* the duck switched off while playing: a resync puts the level back, once */
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    sleep_ms(120);
    CHECK(lowest_cc7() < 100);
    song.tracks[0].duck.amount = 0;
    CHECK(player_resync(&p, &song));
    sleep_ms(80);
    CHECK(last_cc7() == 100);
    int restores = 0;
    for (int i = 0; i < g_n; i++) if (g_log[i][0] == 0xB0 && g_log[i][1] == 7 && g_log[i][2] == 100) restores++;
    CHECK(restores == 1);
    player_stop(&p, &song, 1);
    CHECK(last_cc7() == 100);                                          /* nothing ducked any more: nothing more to restore */
    int after = g_n;
    CHECK(after > 0);

    /* a duck that stays on carries on through a resync with the level of the moment, not a restore to full */
    song.tracks[0].duck.amount = 60;
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    sleep_ms(60);
    int before_resync = g_n;
    CHECK(player_resync(&p, &song));
    sleep_ms(40);
    int dipped = 0;
    for (int i = before_resync; i < g_n; i++) if (g_log[i][0] == 0xB0 && g_log[i][1] == 7 && g_log[i][2] < 100) dipped = 1;
    CHECK(dipped);
    player_stop(&p, &song, 1);
    song_free(&song);
    player_free(&p);
}

/* Where a play begins, with Cycle on: where the playhead is. Before the loop it plays up to it and goes round; past it, it plays on; and a loop round
 * a silent stretch of a song still plays (only a song with nothing in it is refused). */
static void test_start_and_loop(void) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "t", 0);
    part_add_note(track_add_part(t, 0, 480, "a"), (Note){0, 240, 60, 100, 0});
    part_add_note(track_add_part(t, 96000, 480, "b"), (Note){0, 240, 72, 100, 0});
    Player p;
    player_init(&p, log_sink, NULL);
    p.cycle = 1;
    p.loop_start = 1920;
    p.loop_end = 3840;

    p.playhead = 960;                                                       /* before the loop */
    CHECK(player_play(&p, &s, 0) && p.looping && p.start_tick == 960 && near(p.first_seconds, (3840 - 960) * 60.0 / (120 * 480)));
    player_stop(&p, &s, 0);
    p.playhead = 5000;                                                      /* past it: plays on, not round it */
    CHECK(player_play(&p, &s, 0) && !p.looping && p.start_tick == 5000);
    sleep_ms(100);
    CHECK(p.playing && player_position(&p, &s) >= 5000);
    player_stop(&p, &s, 0);
    p.playhead = 2000;                                                      /* inside it, where nothing is: the loop plays (silently) */
    CHECK(player_play(&p, &s, 0) && p.looping && p.start_tick == 2000);
    sleep_ms(100);
    CHECK(p.playing);
    player_stop(&p, &s, 0);
    p.cycle = 0;                                                            /* and with no loop, from the middle of the gap */
    p.playhead = 50000;
    CHECK(player_play(&p, &s, 0) && p.playing && p.start_tick == 50000);
    player_stop(&p, &s, 0);

    Song empty;
    song_init(&empty, 480);
    song_add_track(&empty, "t", 0);
    p.playhead = 0;
    CHECK(!player_play(&p, &empty, 0) && !p.playing);                       /* nothing in it at all: refused */
    CHECK(player_play(&p, &empty, 1));                                      /* unless recording into it */
    player_stop(&p, &empty, 1);
    song_free(&empty);
    song_free(&s);
    player_free(&p);
}

int main(void) {
    test_start_and_loop();
    test_duck_restore();
    test_rate();
    test_resync();
    test_clock();
    test_latency();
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

    player_free(&p);
    song_free(&song);

    /* -- count-in ------------------------------------------------------------------------------ */
    Song ci = one_note();
    Player q;
    player_init(&q, log_sink, NULL);
    q.precount_bars = 1;                              /* one bar at 120 bpm is 2 s: a short one for the test */
    ci.tempos[0].bpm = 600.0;                         /* 0.4 s */
    g_n = 0;
    CHECK(player_play(&q, &ci, 0) && q.playing);
    CHECK(near(q.pre_roll, 0.4) && player_counting_in(&q));
    sleep_ms(150);
    CHECK(player_counting_in(&q) && player_position(&q, &ci) == 0.0);       /* the song has not moved */
    CHECK(count_status(0x99) >= 1 && count_status(0x90) == 0);               /* clicks, but not the song yet */
    CHECK(player_tick_at(&q, &ci, q.origin + 0.2) < 0);                      /* a note a moment early is before the start */
    sleep_ms(450);
    CHECK(!player_counting_in(&q) && count_status(0x90) == 1);               /* the song started after the click bar */
    CHECK(count_status(0x99) == 4);                                          /* four clicks in a bar */
    double after = player_position(&q, &ci);
    double since = clock_now() - (q.origin + q.pre_roll);                    /* ~0.2 s, or more on a busy machine */
    CHECK(after > 300 && after <= since * 4800 + 1);                         /* a 600 bpm song: 4800 ticks a second */
    player_stop(&q, &ci, 1);

    /* stopping during the count-in keeps the position where it was and sends no song */
    q.playhead = 0;
    g_n = 0;
    CHECK(player_play(&q, &ci, 0));
    sleep_ms(100);
    player_stop(&q, &ci, 0);
    CHECK(q.playhead == 0.0 && count_status(0x90) == 0);
    q.precount_bars = 0;
    player_free(&q);
    song_free(&ci);

    /* -- cycle ------------------------------------------------------------------------------- */
    Song cy;
    song_init(&cy, 480);
    cy.tempos[0].bpm = 120.0;                          /* 480 ticks = 0.5 s */
    Track *ct = song_add_track(&cy, "t", 0);
    Part *cp = track_add_part(ct, 0, 4800, "p");
    part_add_note(cp, (Note){480, 100, 60, 100, 0});    /* 0.5 s */
    part_add_note(cp, (Note){720, 1000, 64, 100, 0});   /* sounding at the loop end: must be released */
    Player c;
    player_init(&c, log_sink, NULL);
    c.cycle = 1;
    c.loop_start = 480;
    c.loop_end = 960;                                   /* a 0.5 s loop */
    c.playhead = 480;
    g_n = 0;
    CHECK(player_play(&c, &cy, 0) && c.looping && c.start_tick == 480);
    CHECK(near(c.loop_seconds, 0.5) && near(c.first_seconds, 0.5));
    sleep_ms(1300);
    double where = player_position(&c, &cy);
    CHECK(where >= 480 && where < 960);                 /* the position stays inside the loop */
    CHECK(player_update(&c, &cy, 0) == 0 && c.playing); /* a loop never reaches the end of the song */
    CHECK(count_status(0x90) >= 4 && count_status(0x90) <= 6);   /* two notes per pass, ~2.6 passes */
    CHECK(count_status(0x80) >= count_status(0x90) - 2); /* every note is released at the loop end */
    /* ticks map through the wrap: 0.25 s into the 2nd pass is 480 + 240 */
    double second_pass = c.origin + 0.5 + 0.25;
    CHECK(fabs(player_tick_at(&c, &cy, second_pass) - 720) < 1.0);
    CHECK(fabs(player_tick_at(&c, &cy, c.origin + 0.5 * 4 + 0.1) - (480 + 96)) < 1.0);
    player_stop(&c, &cy, 0);
    CHECK(!c.playing && c.playhead >= 480 && c.playhead < 960);

    /* starting inside the loop plays on from there, then wraps */
    c.playhead = 720;
    g_n = 0;
    CHECK(player_play(&c, &cy, 0) && c.start_tick == 720);
    CHECK(near(c.first_seconds, 0.25));
    CHECK(fabs(player_tick_at(&c, &cy, c.origin + 0.12) - (720 + 0.12 * 960)) < 1.0);    /* asked of given instants: a sleep can run long */
    CHECK(fabs(player_tick_at(&c, &cy, c.origin + 0.25 + 0.1) - (480 + 96)) < 1.0);
    player_stop(&c, &cy, 0);

    /* a loop that is not a loop (end <= start) plays straight through, and cycling off does too */
    c.loop_end = c.loop_start;
    c.playhead = 0;
    CHECK(player_play(&c, &cy, 0) && !c.looping);
    player_stop(&c, &cy, 1);
    c.loop_end = 960;
    c.cycle = 0;
    CHECK(player_play(&c, &cy, 0) && !c.looping);
    player_stop(&c, &cy, 1);

    /* count-in and cycle together: clicks first, then the loop */
    c.cycle = 1;
    c.precount_bars = 1;
    cy.tempos[0].bpm = 600.0;
    c.playhead = 480;
    g_n = 0;
    CHECK(player_play(&c, &cy, 0) && near(c.pre_roll, 0.4));
    sleep_ms(100);
    CHECK(player_counting_in(&c) && count_status(0x90) == 0);
    player_stop(&c, &cy, 1);
    song_free(&cy);
    player_free(&c);

    /* -- chase: starting mid-song first sends the state the synth should be in --------------------- */
    Song chase;
    song_init(&chase, 480);
    chase.tempos[0].bpm = 600.0;                                  /* 4800 ticks a second */
    Track *ct2 = song_add_track(&chase, "t", 0);
    Part *cp2 = track_add_part(ct2, 0, 6000, "p");
    part_add_event(cp2, (Event){0, 3, {0xB0, 7, 100}});           /* volume, set before the start we play from */
    part_add_event(cp2, (Event){300, 3, {0xB0, 7, 80}});          /* ... and changed */
    part_add_event(cp2, (Event){400, 3, {0xB0, 64, 127}});        /* sustain pedal down */
    part_add_note(cp2, (Note){1200, 240, 60, 90, 0});             /* 0.25 s into the song */
    Player cq;
    player_init(&cq, log_sink, NULL);
    cq.playhead = 1000;
    g_n = 0;
    CHECK(player_play(&cq, &chase, 0));
    sleep_ms(120);
    player_stop(&cq, &chase, 0);
    CHECK(g_n >= 3 && g_log[0][0] == 0xB0 && g_log[1][0] == 0xB0);
    int vol = -1, pedal = -1, first_note = -1;
    for (int i = 0; i < g_n; i++) {
        if (g_log[i][0] == 0xB0 && g_log[i][1] == 7 && vol < 0) vol = g_log[i][2];
        if (g_log[i][0] == 0xB0 && g_log[i][1] == 64 && pedal < 0) pedal = g_log[i][2];
        if (g_log[i][0] == 0x90 && first_note < 0) first_note = i;
    }
    CHECK(vol == 80 && pedal == 127);                              /* the latest values, not the first */
    CHECK(first_note >= 2 || first_note < 0);                      /* both chased controllers came before any note */
    cq.playhead = 0;                                               /* from the start there is nothing before it */
    g_n = 0;
    CHECK(player_play(&cq, &chase, 0));
    sleep_ms(30);
    player_stop(&cq, &chase, 0);
    int first_volumes = 0;                                         /* no chase: the volume at the start is sent first, and once. (What follows it depends on how long the sleep really took.) */
    for (int i = 0; i < g_n; i++) if (g_log[i][0] == 0xB0 && g_log[i][1] == 7 && g_log[i][2] == 100) first_volumes++;
    CHECK(g_n > 0 && g_log[0][0] == 0xB0 && g_log[0][1] == 7 && g_log[0][2] == 100 && first_volumes == 1);
    player_free(&cq);
    song_free(&chase);

    /* -- mute and solo while playing --------------------------------------------------------------- */
    Song duo;
    song_init(&duo, 480);
    duo.tempos[0].bpm = 120.0;
    part_add_note(track_add_part(song_add_track(&duo, "a", 0), 0, 9600, "p"), (Note){0, 9000, 60, 90, 0});
    part_add_note(track_add_part(song_add_track(&duo, "b", 1), 0, 9600, "p"), (Note){0, 9000, 64, 90, 1});
    part_add_note(track_add_part(song_add_track(&duo, "c", 2), 0, 9600, "p"), (Note){0, 9000, 67, 90, 2});
    Player mp;
    player_init(&mp, log_sink, NULL);
    g_n = 0;
    CHECK(player_play(&mp, &duo, 0));
    sleep_ms(60);
    CHECK(count_type(0x90) == 3 && count_type(0x80) == 0);
    double started = mp.origin;
    duo.tracks[1].mute = 1;
    player_apply_mutes(&mp, &duo);
    sleep_ms(40);
    CHECK(player_track_silenced(&mp, 1) && !player_track_silenced(&mp, 0));
    int off64 = 0;
    for (int i = 0; i < g_n; i++) if ((g_log[i][0] & 0xF0) == 0x80 && g_log[i][1] == 64) off64++;
    CHECK(off64 == 1 && count_type(0x80) == 1);                  /* only the silenced track's note was ended */
    CHECK(mp.playing && mp.origin == started);                     /* nothing was restarted */
    duo.tracks[2].solo = 1;                                        /* solo c: a is silenced too (b already is) */
    player_apply_mutes(&mp, &duo);
    sleep_ms(40);
    CHECK(player_track_silenced(&mp, 0) && player_track_silenced(&mp, 1) && !player_track_silenced(&mp, 2));
    CHECK(count_type(0x80) == 2);
    duo.tracks[2].solo = 0;
    duo.tracks[1].mute = 0;
    player_apply_mutes(&mp, &duo);
    CHECK(!player_track_silenced(&mp, 0) && !player_track_silenced(&mp, 1) && !player_track_silenced(&mp, 2));
    player_stop(&mp, &duo, 1);
    player_apply_mutes(&mp, &duo);                                  /* while stopped: harmless */

    /* playing with a track muted from the start */
    duo.tracks[0].mute = 1;
    g_n = 0;
    mp.playhead = 0;
    CHECK(player_play(&mp, &duo, 0));
    sleep_ms(40);
    CHECK(count_type(0x90) == 2 && player_track_silenced(&mp, 0));
    player_stop(&mp, &duo, 1);
    for (int t = 0; t < 3; t++) duo.tracks[t].mute = 1;             /* a fully muted song still plays (silently) */
    mp.playhead = 0;
    g_n = 0;
    CHECK(player_play(&mp, &duo, 0));
    sleep_ms(30);
    CHECK(count_type(0x90) == 0);
    player_stop(&mp, &duo, 1);
    player_free(&mp);
    song_free(&duo);

    /* -- where the click goes ----------------------------------------------------------------------- */
    Song click_song;
    song_init(&click_song, 480);
    click_song.tempos[0].bpm = 600.0;                              /* a beat is 0.1 s */
    int accents = 0;
    Player clicker;
    player_init(&clicker, log_sink, NULL);
    player_set_click(&clicker, beep_counter, &accents);
    clicker.metronome = 1;
    g_n = 0;
    g_beeps_total = 0;
    CHECK(player_play(&clicker, &click_song, 0));                       /* by default the click goes to MIDI only */
    sleep_ms(30);
    player_stop(&clicker, &click_song, 1);
    CHECK(count_status(0x99) >= 1 && g_beeps_total == 0);
    player_set_click_mode(&clicker, 0, 1);                              /* beep only */
    g_n = 0;
    CHECK(player_play(&clicker, &click_song, 0));
    sleep_ms(30);
    player_stop(&clicker, &click_song, 1);
    CHECK(count_status(0x99) == 0 && g_beeps_total >= 1 && accents >= 1);     /* the first click is the accent */
    player_set_click_mode(&clicker, 1, 1);                              /* both; and the count-in is routed the same way */
    g_beeps_total = 0;
    g_n = 0;
    clicker.precount_bars = 1;
    CHECK(player_play(&clicker, &click_song, 1));
    sleep_ms(130);
    CHECK(player_counting_in(&clicker) && count_status(0x99) >= 2 && g_beeps_total == count_status(0x99));
    player_stop(&clicker, &click_song, 1);
    player_free(&clicker);
    song_free(&click_song);

    return finish();
}
