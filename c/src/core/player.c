#include "player.h"

#include <string.h>

void player_init(Player *p, SinkFn sink, void *ud) {
    memset(p, 0, sizeof *p);
    p->sink = sink;
    p->sink_ud = ud;
    dispatcher_init(&p->disp, sink, ud);
}

void player_panic(Player *p) {
    for (int channel = 0; channel < 16; channel++) {
        uint8_t off[3] = {(uint8_t)(0xB0 | channel), 123, 0};
        uint8_t sound[3] = {(uint8_t)(0xB0 | channel), 120, 0};
        p->sink(p->sink_ud, off, 3);
        p->sink(p->sink_ud, sound, 3);
    }
}

double player_tick_at(const Player *p, const Song *song, double when) {
    return song_tick_at(song, p->start_seconds + (when - p->origin));
}

double player_position(const Player *p, const Song *song) {
    if (!p->playing) return p->playhead;
    return player_tick_at(p, song, clock_now());
}

int player_play(Player *p, const Song *song, int allow_empty) {
    if (p->playing) return 1;
    dispatcher_join(&p->disp);                 /* a finished thread still holds its schedule */
    p->start_tick = (int)p->playhead;

    Schedule schedule;
    if (!schedule_build(song, p->start_tick, &schedule)) return 0;
    if (p->metronome) {
        int horizon = song_length_ticks(song);
        int minimum = p->start_tick + song->ppqn * 4 * 64;   /* a long take keeps its click */
        if (minimum > horizon) horizon = minimum;
        if (!schedule_add_clicks(&schedule, song, p->start_tick, horizon)) { schedule_free(&schedule); return 0; }
        schedule_sort(&schedule);
    }
    if (schedule.n == 0 && !allow_empty) { schedule_free(&schedule); return 0; }

    p->origin = clock_now();
    p->start_seconds = song_seconds_at(song, p->start_tick);
    if (!dispatcher_start(&p->disp, &schedule, p->origin)) { schedule_free(&schedule); return 0; }
    p->playing = 1;
    return 1;
}

void player_stop(Player *p, const Song *song, int rewind) {
    double position = p->playing ? player_position(p, song) : p->playhead;
    dispatcher_stop(&p->disp);
    dispatcher_join(&p->disp);
    player_panic(p);
    p->playing = 0;
    p->playhead = rewind ? 0.0 : position;
}

int player_update(Player *p, const Song *song, int keep_going) {
    if (!p->playing) return 0;
    double position = player_position(p, song);
    if (!keep_going && position >= song_length_ticks(song)) {
        player_stop(p, song, 1);
        return 1;
    }
    p->playhead = position;
    return 0;
}
