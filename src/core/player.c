#include "player.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

void player_init(Player *p, SinkFn sink, void *ud) {
    memset(p, 0, sizeof *p);
    p->sink = sink;
    p->sink_ud = ud;
    click_settings_init(&p->click);
    dispatcher_init(&p->disp, sink, ud);
}

void player_free(Player *p) {
    dispatcher_destroy(&p->disp);
    free(p->routes);
    p->routes = NULL;
    p->nroutes = 0;
    free(p->latency_ms);
    p->latency_ms = NULL;
    p->nlatency = 0;
}

void player_set_latencies(Player *p, const int *milliseconds, int n) {
    free(p->latency_ms);
    p->latency_ms = NULL;
    p->nlatency = 0;
    if (!milliseconds || n <= 0) return;
    p->latency_ms = malloc((size_t)n * sizeof *p->latency_ms);
    if (!p->latency_ms) return;
    memcpy(p->latency_ms, milliseconds, (size_t)n * sizeof *p->latency_ms);
    p->nlatency = n;
}

void player_set_sink(Player *p, SinkFn sink, void *ud) {
    if (p->playing) return;
    p->sink = sink;
    p->sink_ud = ud;
    p->disp.sink = sink;
    p->disp.sink_ud = ud;
}

void player_set_routes(Player *p, const SinkRoute *routes, int n) {
    free(p->routes);
    p->routes = NULL;
    p->nroutes = 0;
    if (!routes || n <= 0) return;
    p->routes = malloc((size_t)n * sizeof *p->routes);
    if (!p->routes) return;
    memcpy(p->routes, routes, (size_t)n * sizeof *p->routes);
    p->nroutes = n;
}

void player_set_click(Player *p, SinkFn beep, void *ud) { dispatcher_set_click(&p->disp, beep, ud); }
void player_set_click_mode(Player *p, int midi, int beep) { dispatcher_set_click_mode(&p->disp, midi, beep); }

void player_apply_mutes(Player *p, const Song *song) {
    if (!p->playing) return;
    for (int t = 0; t < song->ntracks; t++) dispatcher_set_mute(&p->disp, t, !track_audible(song, t));
}

int player_track_silenced(const Player *p, int track) { return dispatcher_is_muted(&p->disp, track); }

void player_panic(Player *p) {
    for (int channel = 0; channel < 16; channel++) {
        uint8_t off[3] = {(uint8_t)(0xB0 | channel), 123, 0};
        uint8_t sound[3] = {(uint8_t)(0xB0 | channel), 120, 0};
        p->sink(p->sink_ud, off, 3);
        p->sink(p->sink_ud, sound, 3);
        for (int t = 0; t < p->nroutes; t++)                         /* and every port a track has of its own */
            if (p->routes[t].sink) { p->routes[t].sink(p->routes[t].ud, off, 3); p->routes[t].sink(p->routes[t].ud, sound, 3); }
    }
}

double player_tick_at(const Player *p, const Song *song, double when) {
    double s = when - p->origin - p->pre_roll;             /* seconds since the song itself began */
    if (!p->looping || s < 0 || s < p->first_seconds) return song_tick_at(song, p->start_seconds + s);
    return song_tick_at(song, p->loop_origin + fmod(s - p->first_seconds, p->loop_seconds));
}

int player_counting_in(const Player *p) { return p->playing && clock_now() < p->origin + p->pre_roll; }

double player_position(const Player *p, const Song *song) {
    if (!p->playing) return p->playhead;
    if (player_counting_in(p)) return p->start_tick;       /* the song has not begun */
    return player_tick_at(p, song, clock_now());
}

int player_play(Player *p, const Song *song, int allow_empty) {
    if (p->playing) return 1;
    dispatcher_join(&p->disp);                 /* a finished thread still holds its schedule */
    p->start_tick = (int)p->playhead;
    p->looping = p->cycle && p->loop_end > p->loop_start;
    if (p->looping && (p->start_tick < p->loop_start || p->start_tick >= p->loop_end)) p->start_tick = p->loop_start;
    int horizon = song_length_ticks(song);
    int minimum = p->start_tick + song->ppqn * 4 * 64;       /* a long take keeps its click */
    if (minimum > horizon) horizon = minimum;

    Schedule first, loop = {0};
    uint8_t *silenced = NULL;
    if (!schedule_build_range(song, p->start_tick, p->looping ? p->loop_end : -1, &first)) return 0;
    if (p->metronome && !schedule_add_clicks(&first, song, p->start_tick, p->looping ? p->loop_end : horizon, &p->click)) goto fail;
    int content = first.n;                                   /* the click counts: it makes an empty song playable */
    if (p->looping) {
        if (!schedule_build_range(song, p->loop_start, p->loop_end, &loop)) goto fail;
        if (p->metronome && !schedule_add_clicks(&loop, song, p->loop_start, p->loop_end, &p->click)) goto fail;
        schedule_sort(&loop);
        content += loop.n;
    }
    if (content == 0 && !allow_empty) goto fail;
    if (p->clock) {                                          /* after the check: the clock alone does not make an empty song playable */
        if (!schedule_add_clock(&first, song, p->start_tick, p->looping ? p->loop_end : horizon, 1)) goto fail;
        if (p->looping) {                                    /* back round the loop: the position and Continue again */
            if (!schedule_add_clock(&loop, song, p->loop_start, p->loop_end, 1)) goto fail;
            schedule_sort(&loop);
        }
    }

    p->pre_roll = 0.0;
    if (!schedule_add_precount(&first, song, p->start_tick, p->precount_bars, &p->click, &p->pre_roll)) goto fail;
    schedule_shift(&first, p->pre_roll);
    schedule_sort(&first);

    p->start_seconds = song_seconds_at(song, p->start_tick);
    p->loop_origin = song_seconds_at(song, p->loop_start);
    double first_len = 0.0;
    if (p->looping) {
        p->first_seconds = song_seconds_at(song, p->loop_end) - p->start_seconds;
        p->loop_seconds = song_seconds_at(song, p->loop_end) - p->loop_origin;
        first_len = p->pre_roll + p->first_seconds;
    }
    silenced = malloc((size_t)(song->ntracks > 0 ? song->ntracks : 1));
    if (!silenced) goto fail;
    for (int t = 0; t < song->ntracks; t++) silenced[t] = !track_audible(song, t);
    dispatcher_prepare_mutes(&p->disp, silenced, song->ntracks);
    dispatcher_prepare_routes(&p->disp, p->routes, p->nroutes);
    free(silenced);
    silenced = NULL;
    /* The song position runs from `origin`; the MIDI goes out `latency` earlier, so that what is heard (after the synth's delay)
     * lines up with the position, and with what is recorded against it. Starting now, the position starts `latency` from now. */
    int slowest = 0;
    for (int t = 0; t < song->ntracks && t < p->nlatency; t++) if (p->latency_ms[t] > slowest) slowest = p->latency_ms[t];
    if (slowest > 500) slowest = 500;
    double *hold = song->ntracks > 0 ? calloc((size_t)song->ntracks, sizeof *hold) : NULL;
    if (hold) for (int t = 0; t < song->ntracks; t++) {
        int own = t < p->nlatency ? p->latency_ms[t] : 0;
        own = own < 0 ? 0 : own > 500 ? 500 : own;
        hold[t] = (slowest - own) / 1000.0;                      /* the others wait for the slowest */
    }
    dispatcher_prepare_delays(&p->disp, hold, song->ntracks, slowest / 1000.0);
    free(hold);
    double latency = slowest / 1000.0;
    double sent_from = clock_now();
    p->origin = sent_from + latency;
    if (!dispatcher_start_loop(&p->disp, &first, &loop, first_len, p->looping ? p->loop_seconds : 0.0, sent_from)) goto fail;
    p->playing = 1;
    return 1;
fail:
    free(silenced);
    schedule_free(&first);
    schedule_free(&loop);
    return 0;
}

void player_stop(Player *p, const Song *song, int rewind) {
    double position = p->playing ? player_position(p, song) : p->playhead;
    dispatcher_stop(&p->disp);
    dispatcher_join(&p->disp);
    player_panic(p);
    if (p->clock && p->playing) p->sink(p->sink_ud, (const uint8_t[]){0xFC}, 1);       /* Stop, for the gear that follows */
    p->playing = 0;
    p->playhead = rewind ? 0.0 : position;
}

int player_update(Player *p, const Song *song, int keep_going) {
    if (!p->playing) return 0;
    double position = player_position(p, song);
    if (!keep_going && !p->looping && position >= song_length_ticks(song)) {
        player_stop(p, song, 1);
        return 1;
    }
    p->playhead = position;
    return 0;
}
