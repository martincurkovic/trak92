/* The audio tracks inside the App: the engine plays them in step with the song (the plan, the swap), recording audio takes, and writing automation by moving a fader or knob while the song plays (Touch, Latch, Write). */
#include "app_internal.h"

/* the functions of this file, so that each may be used before it is defined */
static int song_has_audio(const Song *s);
static int monitor_active(const App *app, int track);
static void audio_start(App *app);
static int audio_record_tracks(const App *app, int *out, int max);
static void audio_takes_abandon(App *app);
static TouchSession *touch_find(App *app, int track, int param);
static int touch_value_now(const App *app, int track, int param, int tick);
static void touch_sample(TouchSession *s, int tick, int value);
static TouchSession *touch_start(App *app, int track, int param, int mode, int tick, int value);
static int lerp_value(AutoPoint a, AutoPoint b, int tick);
static void touch_merge(App *app, int index, int end_tick);
static void touch_write_begin(App *app);
static void midi_auto_edit(App *app, int track);


/* -- the audio tracks: the engine plays them in step with the song ------------------------------------------------------------- */

void app_set_audio_engine(App *app, AudioEngine *engine) {
    if (app->natake > 0 && engine != app->engine) stop(app, 0);                     /* a take cannot go on across a change of device: it is ended, and kept */
    if (engine != app->engine) {                                              /* a new engine has no plan and monitors nothing: start from there */
        app->audio_plan_ok = 0;
        memset(app->audio_mon, 0, sizeof app->audio_mon);
    }
    app->engine = engine;
    if (engine && app->player.playing) audio_sync(app);                        /* playing while the device changed: carry on through the new one */
}
void app_set_audio_latency(App *app, int round_trip_frames) { app->audio_rt_frames = round_trip_frames < 0 ? 0 : round_trip_frames; }
void app_set_audio_inputs(App *app, int channels) { app->audio_inputs = channels < 0 ? 0 : channels; }
void app_set_audio_outputs(App *app, int channels) { app->audio_outputs = channels < 0 ? 0 : channels; }
int song_has_audio_regions(const Song *s) {                   /* an audio region exists (a track alone makes no sound) */
    for (int t = 0; t < s->ntracks; t++) if (s->tracks[t].audio) for (int j = 0; j < s->tracks[t].nparts; j++) if (s->tracks[t].parts[j].file[0]) return 1;
    return 0;
}

static int song_has_audio(const Song *s) {
    for (int t = 0; t < s->ntracks; t++) if (s->tracks[t].audio) return 1;
    return 0;
}

/* Take the plan (and so every pointer into an audio file) away from the engine and stop it: before a file can be closed. */
void audio_drop(App *app) {
    app->audio_plan_ok = 0;                                        /* (so the next update builds one again, if there is something to build it from) */
    if (!app->engine) return;
    audio_engine_stop(app->engine);
    audio_engine_set_plan(app->engine, NULL);
}

/* Play the audio tracks from the song position the player started at, to sound when the song does (after any count-in); in a loop if the player is. */
void audio_play_from(App *app, double tick, double at_time) {
    if (!app->engine) return;
    int rate = audio_engine_rate(app->engine);
    Player *p = &app->player;
    audio_engine_set_plan(app->engine, song_has_audio(&app->song) ? audioplan_build(&app->song, app->audio, rate) : NULL);
    if (!song_has_audio(&app->song)) { audio_engine_stop(app->engine); return; }
    audio_engine_play(app->engine, audio_frame_at_tick(&app->song, rate, tick), at_time, p->looping,
                      audio_frame_at_tick(&app->song, rate, p->loop_start), audio_frame_at_tick(&app->song, rate, p->loop_end));
}

/* Is a track's input being sent to its output now? On: always. Auto: the track you record on (the selected one), while the song is not playing back (or is recording). Off: never. */
static int monitor_active(const App *app, int track) {
    const Track *t = &app->song.tracks[track];
    if (!t->audio) return 0;
    if (t->monitor == 1) return 1;
    if (t->monitor == 2) return 0;
    return (track == app->arrange.selected || t->rec_arm) && (!app->player.playing || app->recording);
}

/* Keep the engine up to date with what is not about to change by itself: a plan (so that a track can be listened through with nothing on it, and the song plays the instant it is asked to), rebuilt when an audio track's
 * settings change, and which tracks are monitored. Called every update. */
void audio_sync(App *app) {
    if (!app->engine) return;
    unsigned h = 2166136261u;
#define MIX(v) h = (h ^ (unsigned)(v)) * 16777619u
    MIX(app->song.ntracks);
    for (int t = 0; t < app->song.ntracks; t++) {
        const Track *tr = &app->song.tracks[t];
        if (!tr->audio) continue;
        MIX(t); MIX(tr->volume); MIX(tr->pan); MIX(tr->audio_mono); MIX(tr->audio_invert); MIX(tr->auto_smooth); MIX(tr->audio_delay_ms); MIX(tr->audio_in); MIX(tr->audio_out); MIX(tr->mute); MIX(tr->solo);
        MIX(strcmp(tr->input, PORT_NONE) == 0); MIX(strcmp(tr->port, PORT_NONE) == 0);
    }
#undef MIX
    if (!app->audio_plan_ok || h != app->audio_sig) {
        app->audio_sig = h;
        app->audio_plan_ok = 1;
        if (app->player.playing) audio_refresh(app);
        else audio_engine_set_plan(app->engine, song_has_audio(&app->song) ? audioplan_build(&app->song, app->audio, audio_engine_rate(app->engine)) : NULL);
    }
    for (int t = 0; t < 256; t++) {
        int on = t < app->song.ntracks && monitor_active(app, t);
        if (on != app->audio_mon[t]) { app->audio_mon[t] = (unsigned char)on; audio_engine_set_monitor(app->engine, t, on); }
    }
}

static void audio_start(App *app) { audio_play_from(app, app->player.start_tick, app->player.origin + app->player.pre_roll); }

/* The song or the mutes changed while it plays: a plan from the edited song, and a move of the cursor only if the edit shifted where it should be (a tempo change). */
void audio_refresh(App *app) {
    if (!app->engine || !app->player.playing) return;
    if (app->player.pre_roll > 0 && player_counting_in(&app->player)) return;
    int rate = audio_engine_rate(app->engine);
    if (!song_has_audio(&app->song)) { audio_drop(app); return; }
    double now = player_position(&app->player, &app->song);
    int64_t want = audio_frame_at_tick(&app->song, rate, now);
    if (!audio_engine_playing(app->engine) || llabs(audio_engine_position(app->engine) - want) > rate / 100) {
        audio_play_from(app, now, 0.0);                       /* (it was not going, or the edit moved it: start it again here, at once) */
        return;
    }
    audio_engine_set_plan(app->engine, audioplan_build(&app->song, app->audio, rate));
}

/* -- recording audio ------------------------------------------------------------------------------------------------------ */

/* The audio tracks a take records on: the ones armed (the A box of an audio track), or, if none is, the selected track when it is an audio track. */
static int audio_record_tracks(const App *app, int *out, int max) {
    int n = 0;
    for (int t = 0; t < app->song.ntracks && n < max; t++)
        if (app->song.tracks[t].audio && app->song.tracks[t].rec_arm && !app->song.tracks[t].folder) out[n++] = t;
    int sel = app->arrange.selected;
    if (n == 0 && sel >= 0 && sel < app->song.ntracks && app->song.tracks[sel].audio && !app->song.tracks[sel].folder) out[n++] = sel;
    return n;
}

static void audio_takes_abandon(App *app) {                                           /* close every file opened for a take and remove it */
    if (app->engine) audio_engine_record_detach(app->engine);
    for (int i = 0; i < app->natake; i++) {
        audiorec_close(app->atake[i].rec, NULL);
        remove(app->atake[i].path);
    }
    app->natake = 0;
}

/* The audio tracks that are to record are given a file each and the recorder attached to the engine, ready for the song to start: from song tick `from_tick` to tick `to_tick` (0: from the start; 0: to the end), which is
 * how a punched take takes only a stretch. 1 if there is nothing audio to record, or all is ready; 0 (and the user told, nothing left open) if a take cannot be made. */
int audio_record_open(App *app, int from_tick, int to_tick) {
    int tracks[AUDIO_REC_SLOTS];
    int n = audio_record_tracks(app, tracks, AUDIO_REC_SLOTS);
    if (n == 0) return 1;
    char message[300];
    if (!app->engine || audio_engine_inputs(app->engine) <= 0) { tell_user(app, "There is no audio input to record from. Choose an audio device with inputs in Preferences."); return 0; }
    for (int i = 0; i < n; i++) {                                                     /* every track can record before any starts (a message names the track when there are several) */
        const Track *tr = &app->song.tracks[tracks[i]];
        int ch = tr->audio_in > 0 && tr->audio_in < 255 ? tr->audio_in - 1 : 0, channels = tr->audio_mono ? 1 : 2, first = tr->audio_mono ? ch : 2 * ch;
        const char *problem = NULL;
        if (strcmp(tr->input, PORT_NONE) == 0) problem = "input is set to None, so there is nothing to record. Choose an input in the Track Info pane.";
        else if (first + channels > audio_engine_inputs(app->engine)) problem = "input is not one the audio device has. Choose another in the Track Info pane.";
        if (problem) {
            if (n == 1) snprintf(message, sizeof message, "This track's %s", problem);
            else snprintf(message, sizeof message, "The input of \"%.40s\" is not usable: its %s", tr->name, problem);
            tell_user(app, message);
            return 0;
        }
    }
    int rate = audio_engine_rate(app->engine);
    int64_t from = from_tick > 0 ? audio_frame_at_tick(&app->song, rate, from_tick) : 0, to = to_tick > 0 ? audio_frame_at_tick(&app->song, rate, to_tick) : 0;
    long long comp = (long long)app->audio_rt_frames + (long long)app->prefs.rec_offset_ms * rate / 1000;
    app->arec_comp = comp < 0 ? 0 : comp;
    app->arec_start = app->player.start_tick;
    app->arec_from = from_tick > 0 ? from_tick : 0;
    for (int i = 0; i < n; i++) {
        const Track *tr = &app->song.tracks[tracks[i]];
        int ch = tr->audio_in > 0 && tr->audio_in < 255 ? tr->audio_in - 1 : 0, channels = tr->audio_mono ? 1 : 2, first = tr->audio_mono ? ch : 2 * ch;
        AudioTake *k = &app->atake[app->natake];
        char stem[40];
        snprintf(stem, sizeof stem, "%s", tr->name[0] ? tr->name : "Take");
        if (!af_new_name(app->audio, stem, k->name, sizeof k->name, k->path, sizeof k->path)) { tell_user(app, "The recording could not be given a file name."); audio_takes_abandon(app); return 0; }
        const char *err = NULL;
        k->rec = audiorec_open(k->path, channels, rate, 8.0, &err);
        if (!k->rec) { char path[1400]; snprintf(path, sizeof path, "%s", k->path); notice(app, "record", path, err); audio_takes_abandon(app); return 0; }
        k->track = tracks[i];
        k->slot = audio_engine_record_attach_window(app->engine, k->rec, first, channels, from, to);
        app->natake++;
        if (k->slot < 0) { tell_user(app, "Too many audio tracks to record at once."); audio_takes_abandon(app); return 0; }
    }
    return 1;
}

/* Close the takes' files (the recorders are detached first) and work out each region: it begins at the song frame the take's first frame was (the song's start, or the punch), moved on to the next tick, and the file is entered
 * by the round trip (the device's latency and the Preferences offset) so that what was played in time lands in time, and a little more for the part of a tick between the frame and the tick. A take with nothing worth keeping
 * leaves no file. Returns how many regions; `*dropped_ms` is the most any take lost to a disk that could not keep up. */
int audio_record_collect(App *app, AudioTakeResult *out, int *dropped_ms) {
    int count = 0;
    *dropped_ms = 0;
    int64_t starts[AUDIO_REC_SLOTS];
    for (int i = 0; i < app->natake; i++) starts[i] = app->engine ? audio_engine_record_start(app->engine, app->atake[i].slot) : -1;
    if (app->engine) audio_engine_record_detach(app->engine);
    for (int i = 0; i < app->natake; i++) {
        AudioTake *k = &app->atake[i];
        int64_t dropped = audiorec_dropped(k->rec), written = 0, comp = app->arec_comp;
        int rate = audiorec_rate(k->rec);
        int ok = audiorec_close(k->rec, &written);
        if (!ok) tell_user(app, "The recording could not be written to disk.");
        int keep = ok && starts[i] >= 0 && k->track < app->song.ntracks;
        double first_sec = keep ? (double)starts[i] / (double)rate : 0;
        int start = 0;
        int64_t offset = comp;
        if (keep) {
            start = (int)ceil(song_tick_at(&app->song, first_sec) - 0.1);              /* (a tick, less a little for the rounding of frames) */
            if (start < 0) start = 0;
            double extra = (song_seconds_at(&app->song, start) - first_sec) * (double)rate;
            offset = comp + (extra > 0 ? (int64_t)llround(extra) : 0);
            keep = written - offset >= rate / 50;                                      /* (less than a fiftieth of a second is nothing worth keeping) */
        }
        if (!keep) { remove(k->path); continue; }
        double secs = (double)(written - offset) / (double)rate;
        int length = (int)ceil(song_tick_at(&app->song, song_seconds_at(&app->song, start) + secs) - 1e-9) - start;
        AudioTakeResult *r = &out[count++];
        r->track = k->track;
        r->start = start;
        r->length = length < 1 ? 1 : length;
        r->offset_us = (int64_t)llround((double)offset / (double)rate * 1e6);
        snprintf(r->name, sizeof r->name, "%s", k->name);
        int lost_ms = (int)(dropped * 1000 / rate);
        if (lost_ms > *dropped_ms) *dropped_ms = lost_ms;
    }
    app->natake = 0;
    return count;
}

/* Put a take on its track as a region (in Replace mode the audio under it goes first). Returns 1 if it changed the song. */
int audio_take_apply(App *app, const AudioTakeResult *r) {
    Track *t = &app->song.tracks[r->track];
    if (app->rec_mode == REC_REPLACE) arr_clear_audio_range(&app->song, r->track, r->start, r->start + r->length);
    t = &app->song.tracks[r->track];
    int made = arr_new_part(t, r->start, r->length, t->name[0] ? t->name : "Take");
    if (made < 0) return 0;
    snprintf(t->parts[made].name, sizeof t->parts[made].name, "%s", r->name[0] ? r->name : "Take");
    char *dot = strrchr(t->parts[made].name, '.');
    if (dot) *dot = 0;
    char *slash = strrchr(t->parts[made].name, '/');
    if (slash) memmove(t->parts[made].name, slash + 1, strlen(slash));
    snprintf(t->parts[made].file, sizeof t->parts[made].file, "%s", r->name);
    t->parts[made].file_offset_us = r->offset_us;
    return 1;
}
void play(App *app) {
    configure_player(app);
    app->player.precount_bars = app->armed && !app->sync_starting ? app->precount : 0;       /* a count-in is for recording (the master's start is the count-in) */
    /* The locators punch only when not cycling (round a loop a take is the whole loop). Recording with Punch In
     * starts at the left locator; without Record armed, Punch In records from the left locator on its way past. */
    int loop_left, loop_right, looping = loop_bounds(app, &loop_left, &loop_right), punching = !looping;
    if (app->armed && punching && app->punch_in) app->player.playhead = app->left_loc;
    if (looping && (app->armed || looping == 2) && loop_right > loop_left && (app->player.playhead < loop_left || app->player.playhead >= loop_right))
        app->player.playhead = loop_left;                            /* a take round a loop begins at the loop: it is the loop that is recorded; and an editor's loop is where Play begins when the song position is elsewhere */
    /* An armed song may be empty: recording into silence is the whole point. */
    int started = player_play(&app->player, &app->song, app->armed);
    int punch_wait = started && !app->armed && punching && app->punch_in && app->player.start_tick < app->left_loc;
    if (started && (app->armed || punch_wait)) {                                       /* the audio tracks that record get their files, and the engine its recorders, before the song starts */
        select_record_track(app);
        int from = punch_wait ? app->left_loc : 0;
        int to = punch_wait ? (app->punch_out ? app->right_loc : 0)
                            : (app->punch_out && !app->player.looping && app->right_loc > (int)app->player.start_tick ? app->right_loc : 0);
        if (!audio_record_open(app, from, to)) { stop(app, 0); return; }                  /* a take cannot be made: it is not started */
    }
    if (started) audio_start(app);
    if (started && !app->armed) touch_write_begin(app);                                 /* a track in Write mode writes from the start of the pass */
    if (started) app->last_start = (int)app->player.start_tick;
    if (started && app->armed) begin_recording(app);
    else if (punch_wait) begin_punch(app, app->left_loc, app->punch_out ? app->right_loc : 0);
}
void stop(App *app, int rewind) {
    app->live_dirty = 0;
    double position = app->player.playing ? player_position(&app->player, &app->song) : app->player.playhead;
    if (app->player.playing) app->last_stop = (int)position;      /* keypad 9 goes back here */
    touch_finish_all(app, (int)position);                         /* automation being written ends where the song does (while it still plays: the plan follows) */
    player_stop(&app->player, &app->song, rewind);
    if (app->engine) audio_engine_stop(app->engine);
    finish_recording(app, position);
}

/* Jump to a position; if the song is playing it carries on from there. */
void seek(App *app, double tick) {
    int was_playing = app->player.playing;
    if (was_playing) stop(app, 0);
    app->player.playhead = tick < 0 ? 0 : tick;
    if (was_playing) play(app);
}

void app_seek(App *app, double tick) { if (!app->recording) seek(app, tick); }

/* Play from a given place, whether or not the song is going now (a song that is playing is stopped first and restarted there). */
void play_from(App *app, int tick) {
    if (app->recording || tick < 0) return;
    if (app->player.playing) stop(app, 0);
    app->player.playhead = tick;
    play(app);
}

static TouchSession *touch_find(App *app, int track, int param) {
    for (int i = 0; i < app->ntouch; i++) if (app->touch[i].track == track && app->touch[i].param == param) return &app->touch[i];
    return NULL;
}

static int touch_value_now(const App *app, int track, int param, int tick) {      /* what the control shows: the lane where the song is, or its own value */
    const Track *t = &app->song.tracks[track];
    int own = param == AUTO_PAN ? t->pan : t->volume;
    if (t->nautom[param] > 0 && !(t->auto_live & (1 << param))) return (int)lround(auto_value_curve(t->autom[param], t->nautom[param], tick, own, t->auto_smooth));
    return own;
}

static void touch_sample(TouchSession *s, int tick, int value) {
    if (s->nrec > 0 && s->rec[s->nrec - 1].tick >= tick) { s->rec[s->nrec - 1].value = value; return; }        /* the same tick: the latest value */
    if (s->nrec == s->crec) {
        int cap = s->crec ? s->crec * 2 : 64;
        AutoPoint *bigger = realloc(s->rec, (size_t)cap * sizeof *bigger);
        if (!bigger) return;
        s->rec = bigger;
        s->crec = cap;
    }
    s->rec[s->nrec++] = (AutoPoint){tick, value};
}

static TouchSession *touch_start(App *app, int track, int param, int mode, int tick, int value) {
    if (app->ntouch >= 64) return NULL;
    if (app->ntouch == 0) {                                                       /* the first of a pass: the undo step, taken before anything is changed */
        if (!history_push(&app->history, &app->song)) return NULL;
        app->touch_edits = (int)app->history.edits;
        app->touch_changed = 0;
    }
    TouchSession *bigger = realloc(app->touch, (size_t)(app->ntouch + 1) * sizeof *bigger);
    if (!bigger) { if (app->ntouch == 0) history_drop_last(&app->history); return NULL; }
    app->touch = bigger;
    Track *t = &app->song.tracks[track];
    TouchSession *s = &app->touch[app->ntouch];
    memset(s, 0, sizeof *s);
    s->track = track; s->param = param; s->mode = mode;
    s->orig_static = param == AUTO_PAN ? t->pan : t->volume;
    s->norig = t->nautom[param];
    if (s->norig > 0) {
        s->orig = malloc((size_t)s->norig * sizeof *s->orig);
        if (!s->orig) { if (app->ntouch == 0) history_drop_last(&app->history); return NULL; }
        memcpy(s->orig, t->autom[param], (size_t)s->norig * sizeof *s->orig);
    }
    app->ntouch++;
    t->auto_live |= 1 << param;
    touch_sample(s, tick, value);
    return s;
}

static int lerp_value(AutoPoint a, AutoPoint b, int tick) { return b.tick == a.tick ? b.value : (int)lround(a.value + (double)(b.value - a.value) * (tick - a.tick) / (double)(b.tick - a.tick)); }

/* End a pass on one control: the lane becomes what was there before the first touch, what was written, and (Touch) a glide back to what was there, or (Latch, Write) the held value to the end of the pass. */
static void touch_merge(App *app, int index, int end_tick) {
    TouchSession *s = &app->touch[index];
    if (s->track >= 0 && s->track < app->song.ntracks && s->nrec > 0) {
        Track *t = &app->song.tracks[s->track];
        int cap = s->norig + s->nrec + 8;
        AutoPoint *out = malloc((size_t)cap * sizeof *out);
        if (out) {
            int n = 0, first = s->rec[0].tick, last_tick = s->rec[s->nrec - 1].tick, last_value = s->rec[s->nrec - 1].value;
            #define ORIG_AT(tick) ((int)lround(auto_value_at(s->orig, s->norig, (tick), s->orig_static)))
            for (int i = 0; i < s->norig; i++) if (s->orig[i].tick < first) out[n++] = s->orig[i];
            if (first > 0 && (n == 0 || out[n - 1].tick < first - 1)) out[n++] = (AutoPoint){first - 1, ORIG_AT(first - 1)};       /* the old line holds up to the first touch */
            for (int i = 0; i < s->nrec; i++) out[n++] = s->rec[i];
            int after;                                                            /* what comes after: the old points from this tick on */
            if (s->mode == AUTO_TOUCH) {
                int glide = (int)lround(song_tick_at(&app->song, song_seconds_at(&app->song, last_tick) + TOUCH_GLIDE_S)) - last_tick;
                if (glide < 1) glide = 1;
                after = last_tick + glide;
                out[n++] = (AutoPoint){after, ORIG_AT(after)};
            } else {
                int end = end_tick > last_tick ? end_tick : last_tick;
                if (end > last_tick) out[n++] = (AutoPoint){end, last_value};
                after = end;
                int more = 0;
                for (int i = 0; i < s->norig; i++) more += s->orig[i].tick > end;
                if (more) { out[n++] = (AutoPoint){end + 1, ORIG_AT(end + 1)}; after = end + 1; }
            }
            #undef ORIG_AT
            for (int i = 0; i < s->norig; i++) if (s->orig[i].tick > after) out[n++] = s->orig[i];
            int kept = 0;                                                         /* thinned: a point on the straight line between its neighbours (to a tenth of a dB, or a percent of pan) is not needed */
            for (int i = 0; i < n; i++) {
                if (kept > 0 && i + 1 < n && abs(lerp_value(out[kept - 1], out[i + 1], out[i].tick) - out[i].value) <= 1 && out[i].tick > out[kept - 1].tick) continue;
                out[kept++] = out[i];
            }
            n = kept;
            int lo = s->param == AUTO_PAN ? -100 : -600, hi = s->param == AUTO_PAN ? 100 : 60;
            if (n > AUTO_MAX) n = AUTO_MAX;
            t->nautom[s->param] = 0;
            for (int i = 0; i < n; i++) track_auto_set(t, s->param, out[i].tick, out[i].value < lo ? lo : out[i].value > hi ? hi : out[i].value);
            app->touch_changed = 1;
            free(out);
        }
        t->auto_live &= ~(1 << s->param);
    } else if (s->track >= 0 && s->track < app->song.ntracks) app->song.tracks[s->track].auto_live &= ~(1 << s->param);
    free(s->orig);
    free(s->rec);
    memmove(s, s + 1, (size_t)(app->ntouch - index - 1) * sizeof *s);
    app->ntouch--;
    if (app->ntouch == 0) {                                                       /* the pass is over: if nothing was written the undo step goes, and what is heard follows the lanes again */
        if (!app->touch_changed && (int)app->history.edits == app->touch_edits) history_drop_last(&app->history);
        app->touch_changed = 0;
        free(app->touch);
        app->touch = NULL;
    }
}

/* The fader (part 0) or knob (part 1) of a track was let go of: Touch ends its pass and glides back to the old lane, Latch goes on writing the value it has until Stop. */
void gain_release(App *app, int track, int which) {
    TouchSession *s = track >= 0 && track < app->song.ntracks ? touch_find(app, track, which ? AUTO_PAN : AUTO_VOLUME) : NULL;
    if (!s) return;
    if (s->mode == AUTO_TOUCH) {
        int tick = song_position(app);
        const Track *t = &app->song.tracks[track];
        touch_sample(s, tick, which ? t->pan : t->volume);                    /* (the value it was held at, up to the instant it was let go of) */
        touch_merge(app, (int)(s - app->touch), tick);
        audio_refresh(app);
    } else s->released = 1;
}
void touch_finish_all(App *app, int end_tick) {
    if (app->ntouch == 0) return;
    while (app->ntouch > 0) touch_merge(app, app->ntouch - 1, end_tick);
    audio_refresh(app);
}

/* A track in Write mode writes from the start of the pass: both controls, with the value they show, until Stop. */
static void touch_write_begin(App *app) {
    if (app->recording) return;
    int tick = song_position(app);
    for (int t = 0; t < app->song.ntracks; t++)
        if (app->song.tracks[t].audio && app->song.tracks[t].auto_mode == AUTO_WRITE)
            for (int param = 0; param < AUTO_PARAMS; param++)
                if (!touch_find(app, t, param)) touch_start(app, t, param, AUTO_WRITE, tick, touch_value_now(app, t, param, tick));
    audio_refresh(app);
}
void set_track_gain(App *app, int track, int which, int value, int first) {
    if (track >= 0 && track < app->song.ntracks && !app->song.tracks[track].audio) {            /* a MIDI track's fader and knob: its Volume and Pan (controllers 7 and 10), 0-127 */
        app_mix_set(app, track, which ? PP_PAN : PP_VOLUME, value, first);
        return;
    }
    if (track < 0 || track >= app->song.ntracks || !app->song.tracks[track].audio || app->recording) return;
    Track *t = &app->song.tracks[track];
    int *field = which ? &t->pan : &t->volume;
    int param = which ? AUTO_PAN : AUTO_VOLUME;
    if (t->auto_mode != AUTO_READ) {
        if (app->player.playing) {                                                  /* the song plays: the control writes (Touch, Latch) */
            int tick = song_position(app);
            TouchSession *s = touch_find(app, track, param);
            if (!s) s = touch_start(app, track, param, t->auto_mode, tick, value);
            if (!s) return;
            *field = value;                                                         /* (heard at once: the lane is ignored while it is written) */
            touch_sample(s, tick, value);
            audio_refresh(app);
            return;
        }
        if (t->nautom[param] > 0 && !(t->auto_live & (1 << param))) return;         /* stopped, with a lane: the lane sets the control, not the other way about */
    }
    if (*field == value) return;
    if (first && !history_push(&app->history, &app->song)) return;
    *field = value;
    audio_refresh(app);                                       /* (only the audio plan: the MIDI is left alone) */
}

void app_set_audio_gain(App *app, int track, int which, int value, int first) { set_track_gain(app, track, which, value, first); }
void app_gain_release(App *app, int track, int which) { gain_release(app, track, which); }
void app_select_track(App *app, int track) { if (track >= 0 && track < app->song.ntracks) select_track(app, track); }

/* The eraser: the part clicked is deleted (one undo step). */
void tool_erase(App *app, int track, int part, int first) {
    if (app->recording) return;
    if (track >= 0) {
        if (track >= app->song.ntracks || part < 0 || part >= app->song.tracks[track].nparts) return;
        arrange_select(&app->arrange, &(PartRef){track, part}, 1);
        delete_parts(app);
        return;
    }
    /* the Eraser's stroke: the parts it has crossed since the last move (they are the selection) go at once, and the stroke is one undo step, taken at the first deletion */
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0) return;
    if (first && !begin_edit(app)) return;
    int removed = arr_delete_parts(&app->song, refs, n);
    arrange_select_none(&app->arrange);
    if (first && removed == 0) app_drop_undo(app);
    if (removed > 0) structure_changed(app);
}

/* The glue: the part clicked is joined with the next one on its track (the one that starts next), as Glue Parts does for a selection. */
void tool_glue(App *app, int track, int part) {
    if (app->recording) return;
    if (track < 0) { glue_parts(app); return; }                          /* the parts the Glue crossed, which are selected */
    if (track < 0 || track >= app->song.ntracks || part < 0 || part >= app->song.tracks[track].nparts || app->song.tracks[track].audio) return;
    const Track *t = &app->song.tracks[track];
    int next = -1;
    for (int j = 0; j < t->nparts; j++)
        if (j != part && (t->parts[j].start > t->parts[part].start || (t->parts[j].start == t->parts[part].start && j > part)) && (next < 0 || t->parts[j].start < t->parts[next].start)) next = j;
    if (next < 0) return;
    PartRef refs[2] = {{track, part}, {track, next}};
    arrange_select(&app->arrange, refs, 2);
    glue_parts(app);
}

/* The mute tool: the part clicked is muted, or unmuted if it was. */
void tool_mute(App *app, int track, int part) {
    if (app->recording || track < 0 || track >= app->song.ntracks || part < 0 || part >= app->song.tracks[track].nparts) return;
    arrange_select(&app->arrange, &(PartRef){track, part}, 1);
    mute_parts(app);
}

/* The scissors: the part clicked is cut at the tick (one undo step). */
void tool_split(App *app, int track, int part, int tick) {
    if (app->recording || track < 0 || track >= app->song.ntracks || part < 0 || part >= app->song.tracks[track].nparts || !begin_edit(app)) return;
    PartRef ref = {track, part};
    int cut = arr_split_parts(&app->song, &ref, 1, tick);
    end_edit(app, cut > 0);
    if (cut > 0) audio_refresh(app);
}

/* The fade tool dragged a fade of an audio region to `us` microseconds (flags: bit 0 the fade out, bit 1 the first change of the drag, which takes the undo step). A fade that starts inside an earlier region
 * (or an earlier region's fade out that ends inside a later one) is a crossfade: the two regions get the same length, held to the overlap, and an equal-power curve, which keeps the loudness. */
void fade_edit(App *app, int track, int part, int us, int flags) {
    if (app->recording || track < 0 || track >= app->song.ntracks || part < 0 || part >= app->song.tracks[track].nparts) return;
    Track *t = &app->song.tracks[track];
    if (!t->audio || !t->parts[part].file[0]) return;
    int out = flags & 1;
    if ((flags & 2) && !history_push(&app->history, &app->song)) return;
    t = &app->song.tracks[track];
    Part *q = &t->parts[part];
    double len_us = (song_seconds_at(&app->song, part_end(q)) - song_seconds_at(&app->song, q->start)) * 1e6;
    if (us > (int)len_us) us = (int)len_us;
    if (us < 0) us = 0;
    int partner = -1, overlap_us = 0;
    for (int k = 0; k < t->nparts; k++) {
        if (k == part || !t->parts[k].file[0]) continue;
        const Part *o = &t->parts[k];
        if (!out && o->start < q->start && part_end(o) > q->start && (partner < 0 || part_end(o) > part_end(&t->parts[partner]))) {      /* an earlier region that runs into the start */
            partner = k;
            overlap_us = (int)((song_seconds_at(&app->song, part_end(o)) - song_seconds_at(&app->song, q->start)) * 1e6);
        } else if (out && o->start > q->start && o->start < part_end(q) && part_end(o) > part_end(q) && (partner < 0 || o->start < t->parts[partner].start)) {   /* a later region that starts inside the end */
            partner = k;
            overlap_us = (int)((song_seconds_at(&app->song, part_end(q)) - song_seconds_at(&app->song, o->start)) * 1e6);
        }
    }
    if (partner >= 0) {
        if (us > overlap_us) us = overlap_us;
        Part *o = &t->parts[partner];
        int curve = us > 0 ? FADE_EQUAL_POWER : FADE_LINEAR;
        if (!out) { q->fade_in_us = us; q->fade_in_curve = curve; o->fade_out_us = us; o->fade_out_curve = curve; }
        else { q->fade_out_us = us; q->fade_out_curve = curve; o->fade_in_us = us; o->fade_in_curve = curve; }
    } else if (!out) { q->fade_in_us = us; if (us == 0) q->fade_in_curve = FADE_LINEAR; }                 /* (the curve chosen for it stays; taken to nothing it is plain again) */
    else { q->fade_out_us = us; if (us == 0) q->fade_out_curve = FADE_LINEAR; }
    audio_refresh(app);
}

/* An automation point added, moved or deleted by the mouse (what exactly is in arrange.auto_edit): the first change of a gesture is the undo step; what is heard follows at once. */
static void midi_auto_edit(App *app, int track) {
    Track *t = &app->song.tracks[track];
    int op = app->arrange.auto_edit.op, first = app->arrange.auto_edit.first, pi = app->arrange.auto_edit.part;
    int from = app->arrange.auto_edit.from, to = app->arrange.auto_edit.to, value = app->arrange.auto_edit.value;
    if (pi < 0 || pi >= t->nparts) return;
    Lane lane = lane_auto(app->arrange.auto_edit.param);
    int at = lane_find(&t->parts[pi], lane, from, 0);
    if (op == 0) { if (lane_find(&t->parts[pi], lane, to, 0) >= 0) return; }
    else if (at < 0) return;                                                    /* (the event is gone: an undo while it was held) */
    if (first && !history_push(&app->history, &app->song)) return;
    t = &app->song.tracks[track];
    Part *part = &t->parts[pi];
    int channel = t->channel;
    if (op != 0) { channel = part->events[at].b[0] & 15; lane_remove(part, at); }
    if (op != 2) lane_set(part, lane, channel, to, value);
    if (app->player.playing && !app->recording) app->live_dirty = 1;           /* what plays follows the edit */
}
void auto_edit(App *app, int track) {
    if (track < 0 || track >= app->song.ntracks || app->recording) return;
    if (!app->song.tracks[track].audio) { if (!app->song.tracks[track].folder) midi_auto_edit(app, track); return; }
    Track *t = &app->song.tracks[track];
    int op = app->arrange.auto_edit.op, param = app->arrange.auto_edit.param, first = app->arrange.auto_edit.first;
    int from = app->arrange.auto_edit.from, to = app->arrange.auto_edit.to, value = app->arrange.auto_edit.value;
    if (param < 0 || param >= AUTO_PARAMS) return;
    int at = -1;
    for (int k = 0; k < t->nautom[param]; k++) if (t->autom[param][k].tick == from) at = k;
    if (op != 0 && at < 0) return;                                              /* (the point is gone: an undo while it was held) */
    if (first && !history_push(&app->history, &app->song)) return;
    t = &app->song.tracks[track];
    if (op == 2) track_auto_remove(t, param, at);
    else {
        if (op == 1) track_auto_remove(t, param, at);
        track_auto_set(t, param, to, value);
    }
    audio_refresh(app);
}

/* Every selected audio clip gets this gain (tenths of a dB); one undo step, and it is heard at once. */
void set_clip_gain(App *app, int tenths) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1), changed = 0;
    if (n == 0 || app->recording || !begin_edit(app)) return;
    for (int i = 0; i < n; i++) {
        Part *q = &app->song.tracks[refs[i].track].parts[refs[i].part];
        if (q->file[0] && q->gain != tenths) { q->gain = tenths; changed++; }
    }
    end_edit(app, changed > 0);
    audio_refresh(app);
}

/* Every selected audio clip gets these fades (never longer than the clip); one undo step, heard at once. */
void set_clip_fades(App *app, const FadeValues *fv) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1), changed = 0;
    if (n == 0 || app->recording || !begin_edit(app)) return;
    for (int i = 0; i < n; i++) {
        Part *q = &app->song.tracks[refs[i].track].parts[refs[i].part];
        if (!q->file[0]) continue;
        double len_us = (song_seconds_at(&app->song, part_end(q)) - song_seconds_at(&app->song, q->start)) * 1e6;
        int in_us = fv->in_us > (int)len_us ? (int)len_us : fv->in_us, out_us = fv->out_us > (int)len_us ? (int)len_us : fv->out_us;
        if (q->fade_in_us != in_us || q->fade_out_us != out_us || q->fade_in_curve != fv->in_curve || q->fade_out_curve != fv->out_curve) {
            q->fade_in_us = in_us; q->fade_out_us = out_us; q->fade_in_curve = fv->in_curve; q->fade_out_curve = fv->out_curve;
            changed++;
        }
    }
    end_edit(app, changed > 0);
    audio_refresh(app);
}
void toggle_mute(App *app, int track) {
    if (track < 0 || track >= app->song.ntracks) return;
    if (!history_push(&app->history, &app->song)) return;
    app->song.tracks[track].mute = !app->song.tracks[track].mute;
    player_apply_mutes(&app->player, &app->song);              /* heard at once, without restarting anything */
    audio_refresh(app);
}
void toggle_solo(App *app, int track) {
    if (track < 0 || track >= app->song.ntracks || !history_push(&app->history, &app->song)) return;
    app->song.tracks[track].solo = !app->song.tracks[track].solo;
    player_apply_mutes(&app->player, &app->song);
    audio_refresh(app);
}
void button(App *app, int which) {
    BarPos here, before;                                       /* a bar is as long as the signature there says */
    song_bar_at(&app->song, (int)app->player.playhead, &here);
    song_bar_at(&app->song, (int)app->player.playhead - 1, &before);
    switch (which) {
    case BTN_ZERO: stop(app, 1); break;
    case BTN_REWIND: seek(app, app->player.playhead - before.bar_ticks); break;
    case BTN_FORWARD: seek(app, app->player.playhead + here.bar_ticks); break;
    case BTN_STOP: app->sync_armed = 0; stop(app, 0); break;
    case BTN_PLAY: if (app->player.playing) { app->sync_armed = 0; stop(app, 0); } else play_pressed(app); break;
    case BTN_RECORD: record_button(app); break;
    case BTN_PUNCH_IN: case BTN_PUNCH_OUT: toggle_punch(app, which); break;
    case BTN_CLICK: app->metronome = !app->metronome; app->player.metronome = app->metronome; carry_on(app); break;
    case BTN_CYCLE: toggle_cycle(app); break;
    default: break;
    }
}
