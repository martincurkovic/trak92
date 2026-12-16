#include "player.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "duck.h"

void player_init(Player *p, SinkFn sink, void *ud) {
    memset(p, 0, sizeof *p);
    p->sink = sink;
    p->sink_ud = ud;
    click_settings_init(&p->click);
    dispatcher_init(&p->disp, sink, ud);
}

void player_free(Player *p) {
    dispatcher_destroy(&p->disp);
    free(p->ducked);
    p->ducked = NULL;
    p->nducked = 0;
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

/* Put a track's ducked controller back to where its own data (or its level) has it at `tick`, through the track's own route. */
static void restore_duck(Player *p, const Song *song, int t, int cc, int tick) {
    Event e[16];
    int n = duck_restore(song, t, cc, tick, e);
    for (int i = 0; i < n; i++) {
        if (t < p->nroutes && p->routes[t].sink) p->routes[t].sink(p->routes[t].ud, e[i].b, 3);
        else p->sink(p->sink_ud, e[i].b, 3);
    }
}

/* Really counting in: a count-in before the song, not only the moment after a start before the song position (which runs `latency` behind the
 * first message) has got going. */
static int in_count_in(const Player *p) { return p->pre_roll > 0 && player_counting_in(p); }

static double rate_of(const Player *p) { return p->rate >= 0.5 && p->rate <= 2.0 ? p->rate : 1.0; }

double player_tick_at(const Player *p, const Song *song, double when) {
    double r = p->play_rate > 0 ? p->play_rate : 1.0;
    double s = when - p->origin - p->pre_roll;             /* real seconds since the song itself began (pre_roll, first_seconds and loop_seconds are real) */
    if (!p->looping || s < 0 || s < p->first_seconds) return song_tick_at(song, p->start_seconds + s * r);
    return song_tick_at(song, p->loop_origin + fmod(s - p->first_seconds, p->loop_seconds) * r);
}

void player_set_rate(Player *p, const Song *song, double rate) {
    p->rate = rate < 0.5 ? 0.5 : rate > 2.0 ? 2.0 : rate;
    if (p->playing && !in_count_in(p)) player_resync(p, song);
}

int player_counting_in(const Player *p) { return p->playing && clock_now() < p->origin + p->pre_roll; }

double player_position(const Player *p, const Song *song) {
    if (!p->playing) return p->playhead;
    if (player_counting_in(p)) return p->start_tick;       /* the song has not begun */
    return player_tick_at(p, song, clock_now());
}

/* Does any part hold anything to play, wherever it is? (An audio region does: the engine plays it, the player only keeps the time.) */
static int song_has_events(const Song *song) {
    for (int t = 0; t < song->ntracks; t++)
        for (int j = 0; j < song->tracks[t].nparts; j++)
            if (song->tracks[t].parts[j].nnotes > 0 || song->tracks[t].parts[j].nevents > 0 || song->tracks[t].parts[j].file[0]) return 1;
    return 0;
}

int player_play(Player *p, const Song *song, int allow_empty) {
    if (p->playing) return 1;
    dispatcher_join(&p->disp);                 /* a finished thread still holds its schedule */
    p->start_tick = p->resume ? p->resume_tick : (int)p->playhead;
    p->looping = p->cycle && p->loop_end > p->loop_start;
    if (p->looping && p->start_tick >= p->loop_end) p->looping = 0;    /* started past the loop: it plays on from there, not back into it. (Started before it, the song plays up to it and then goes round.) */
    int horizon = p->song_end > 0 ? p->song_end : song_length_ticks(song);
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
    if (content == 0 && !allow_empty && !song_has_events(song)) goto fail;        /* an empty song does not play; a silent stretch of a song does (a gap, or a loop round one) */
    if (p->clock) {                                          /* after the check: the clock alone does not make an empty song playable */
        if (!schedule_add_clock(&first, song, p->start_tick, p->looping ? p->loop_end : horizon, !p->resume || p->resume_clock_start)) goto fail;   /* carrying on: no new Start, unless the clock has only now been switched on */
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
    }
    double rate = rate_of(p);                                /* everything from here on is real time: the song's seconds divided by the rate */
    p->play_rate = rate;
    if (rate != 1.0) {
        schedule_scale(&first, 1.0 / rate);
        schedule_scale(&loop, 1.0 / rate);
        p->pre_roll /= rate;
        p->first_seconds /= rate;
        p->loop_seconds /= rate;
    }
    if (p->looping) first_len = p->pre_roll + p->first_seconds;
    silenced = malloc((size_t)(song->ntracks > 0 ? song->ntracks : 1));
    if (!silenced) goto fail;
    for (int t = 0; t < song->ntracks; t++) silenced[t] = !track_audible(song, t);
    free(p->ducked);
    p->ducked = calloc((size_t)(song->ntracks > 0 ? song->ntracks : 1), 1);
    p->nducked = p->ducked ? song->ntracks : 0;
    for (int t = 0; t < p->nducked; t++) p->ducked[t] = duck_active(song, t) ? (uint8_t)duck_cc(&song->tracks[t].duck) : 0;
    dispatcher_prepare_mutes(&p->disp, silenced, song->ntracks);
    dispatcher_prepare_routes(&p->disp, p->routes, p->nroutes);
    free(silenced);
    silenced = NULL;
    /* The song position runs from `origin`; the MIDI goes out `latency` earlier, so that what is heard (after the synth's delay)
     * lines up with the position, and with what is recorded against it. Starting now, the position starts `latency` from now. */
    int slowest = 0;                                         /* (a track's number is how early its MIDI goes; a negative one holds it back, past even the slowest, and so plays later than the others) */
    for (int t = 0; t < song->ntracks && t < p->nlatency; t++) if (p->latency_ms[t] > slowest) slowest = p->latency_ms[t];
    if (slowest > 500) slowest = 500;
    double *hold = song->ntracks > 0 ? calloc((size_t)song->ntracks, sizeof *hold) : NULL;
    if (hold) for (int t = 0; t < song->ntracks; t++) {
        int own = t < p->nlatency ? p->latency_ms[t] : 0;
        own = own < -500 ? -500 : own > 500 ? 500 : own;
        hold[t] = (slowest - own) / 1000.0;                      /* the others wait for the slowest */
    }
    dispatcher_prepare_delays(&p->disp, hold, song->ntracks, slowest / 1000.0);
    free(hold);
    double latency = slowest / 1000.0;
    double sent_from = p->resume ? p->resume_time : clock_now();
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
    if (p->playing)                                                  /* nothing is left ducked: a pad that stopped mid-dip is not quiet next time */
        for (int t = 0; t < p->nducked && t < song->ntracks; t++)
            if (p->ducked[t]) restore_duck(p, song, t, p->ducked[t], (int)position);
    if (p->clock && p->playing) p->sink(p->sink_ud, (const uint8_t[]){0xFC}, 1);       /* Stop, for the gear that follows */
    p->playing = 0;
    p->playhead = rewind ? (double)p->song_start : position;
}

int player_update(Player *p, const Song *song, int keep_going) {
    if (!p->playing) return 0;
    double position = player_position(p, song);
    if (!keep_going && !p->looping && position >= (p->song_end > 0 ? p->song_end : song_length_ticks(song))) {
        player_stop(p, song, 1);
        return 1;
    }
    p->playhead = position;
    return 0;
}

int player_resync(Player *p, const Song *song) {
    if (!p->playing || in_count_in(p)) return 0;
    double now = clock_now();
    dispatcher_suspend(&p->disp);
    int last_tick, next_tick;
    double last_time, next_time;
    dispatcher_progress(&p->disp, &last_tick, &last_time, &next_tick, &next_time);

    /* Where the old schedule had got to: everything up to last_tick is sent, and the next message waits at next_tick. Between the two lies "now". */
    double tick_now;
    int from;
    double due;                                              /* when `from` is due */
    if (next_tick >= 0 && last_tick > next_tick) {           /* a loop has wrapped: nothing is left of this pass, start the next */
        from = next_tick;
        due = next_time;
    } else {
        if (last_tick < 0) { last_tick = p->start_tick - 1; last_time = p->origin - p->pre_roll; }
        if (next_tick >= 0 && next_time > last_time) {
            double f = (now - last_time) / (next_time - last_time);
            f = f < 0 ? 0 : f > 1 ? 1 : f;
            tick_now = last_tick + f * (next_tick - last_tick);
        } else if (next_tick >= 0) {
            tick_now = next_tick;
        } else {                                             /* all sent: only the tempo map can say how far on we are */
            tick_now = last_tick + (now - last_time) * (p->play_rate > 0 ? p->play_rate : 1.0) / song_seconds_per_tick(song, song_bpm_at(song, last_tick));
        }
        from = (int)floor(tick_now) + 1;
        if (from <= last_tick) from = last_tick + 1;         /* never send again what has gone */
        due = now + (from - tick_now) * song_seconds_per_tick(song, song_bpm_at(song, from)) / rate_of(p);
    }

    if (p->looping && p->disp.loop_len > 0 && from >= p->loop_end) {   /* past the end of the loop: the next pass is what is due, when it was due to begin */
        double rel = now - p->disp.origin - p->disp.first_len;
        double passes = rel <= 0 ? 0 : ceil(rel / p->disp.loop_len);
        from = p->loop_start;
        due = p->disp.origin + p->disp.first_len + passes * p->disp.loop_len;
    }

    /* Notes the old play had started: those the edited song still has sounding at `from` carry on (their ends come with the new schedule),
     * the rest are ended now. If the tracks changed, nothing about them can be trusted: everything is ended. */
    int nt = song->ntracks;
    if (nt > 0 && p->disp.nmute == nt) {
        for (int t = 0; t < nt; t++) {                       /* a track that now plays somewhere else (or later) lets go of its notes on the old port */
            SinkRoute was = t < p->disp.nroute ? p->disp.route[t] : (SinkRoute){0}, now_route = t < p->nroutes ? p->routes[t] : (SinkRoute){0};
            if (was.sink == now_route.sink && was.ud == now_route.ud) continue;
            for (int ch = 0; ch < 16; ch++)
                for (int pitch = 0; pitch < 128; pitch++) dispatcher_end_held(&p->disp, t, ch, pitch);
        }
        uint8_t *sounding = malloc((size_t)nt * 2048);
        int known = sounding && schedule_sounding(song, from, sounding);
        for (int t = 0; t < nt; t++)
            for (int ch = 0; ch < 16; ch++)
                for (int pitch = 0; pitch < 128; pitch++)
                    if (dispatcher_held_count(&p->disp, t, ch, pitch) && (!known || !sounding[(size_t)t * 2048 + ch * 128 + pitch]))
                        dispatcher_end_held(&p->disp, t, ch, pitch);
        free(sounding);
        dispatcher_keep_held(&p->disp);
    } else {
        player_panic(p);
    }

    p->playing = 0;
    p->resume = 1;
    p->resume_tick = from;
    p->resume_time = due;
    int precount = p->precount_bars;
    p->precount_bars = 0;
    uint8_t *was_ducked = p->ducked;                         /* what the old play had ducked, to put right what the edit no longer ducks */
    int nwas = p->nducked;
    p->ducked = NULL;
    p->nducked = 0;
    for (int t = 0; t < nwas && t < song->ntracks; t++)      /* (before the new play starts: nothing else is sending yet) */
        if (was_ducked[t] && !(duck_active(song, t) && duck_cc(&song->tracks[t].duck) == was_ducked[t])) restore_duck(p, song, t, was_ducked[t], from);
    free(was_ducked);
    int ok = player_play(p, song, 1);
    p->precount_bars = precount;
    p->resume = 0;
    p->resume_clock_start = 0;
    if (!ok) { player_panic(p); p->playing = 0; return 0; }
    return 1;
}
