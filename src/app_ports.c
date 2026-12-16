/* Choosing outputs and inputs in the App: the pop-up lists (tracks' MIDI outputs and inputs, audio channels, monitor), what they apply, and the edits they make. */
#include "app_internal.h"

/* the functions of this file, so that each may be used before it is defined */
static int track_swing_grid_fn(Song *s, const void *arg);
static int port_edit_fn(Song *s, const void *arg);
static int input_edit_fn(Song *s, const void *arg);
static void quiet_thru(App *app, int on_off);
static int port_rows(App *app, int kind, int track, const char **labels, int *selected_out);
static void set_track_channel(App *app, int track, int channel);
static int auto_mode_edit_fn(Song *s, const void *arg);
static int monitor_edit_fn(Song *s, const void *arg);
static int audio_output_edit_fn(Song *s, const void *arg);
static int audio_input_edit_fn(Song *s, const void *arg);

int track_swing_fn(Song *s, const void *arg) {              /* the amount; a track with none of the grid yet swings sixteenths */
    const SwingEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks) return 0;
    Track *t = &s->tracks[e->track];
    int grid = t->swing_grid == SWING_OFF && e->swing > SWING_MIN ? SWING_16 : t->swing_grid;
    if (t->swing == e->swing && t->swing_grid == grid) return 0;
    t->swing = e->swing;
    t->swing_grid = grid;
    return 1;
}

static int track_swing_grid_fn(Song *s, const void *arg) {         /* the grid; one chosen for a track that does not swing yet starts at 58 percent */
    const SwingEdit *e = arg;                                      /* (SwingEdit's second number: the grid here) */
    if (e->track < 0 || e->track >= s->ntracks) return 0;
    Track *t = &s->tracks[e->track];
    int amount = e->swing != SWING_OFF && t->swing <= SWING_MIN ? 58 : t->swing;
    if (t->swing_grid == e->swing && t->swing == amount) return 0;
    t->swing_grid = e->swing;
    t->swing = amount;
    return 1;
}
int commit_swing_fn(Song *s, const void *arg) {
    const SwingEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || !swing_active(&s->tracks[e->track])) return 0;
    return swing_commit(s, e->track) >= 0;                          /* (the track stops swinging even if no note moved: that is a change too) */
}
int track_duck_fn(Song *s, const void *arg) {
    const DuckEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || (memcmp(&s->tracks[e->track].duck, &e->duck, sizeof e->duck) == 0 && s->tracks[e->track].duck_threshold == e->threshold)) return 0;
    s->tracks[e->track].duck = e->duck;
    s->tracks[e->track].duck_threshold = e->threshold;
    return 1;
}
int audio_delay_fn(Song *s, const void *arg) {
    const SwingEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || !s->tracks[e->track].audio || s->tracks[e->track].audio_delay_ms == e->swing) return 0;
    s->tracks[e->track].audio_delay_ms = e->swing;           /* (SwingEdit's second number: milliseconds here too) */
    return 1;
}
int track_delay_fn(Song *s, const void *arg) {
    const SwingEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || s->tracks[e->track].latency_ms == e->swing) return 0;
    s->tracks[e->track].latency_ms = e->swing;               /* (SwingEdit's second number: milliseconds here) */
    return 1;
}
static int port_edit_fn(Song *s, const void *arg) {
    const PortEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || strcmp(s->tracks[e->track].port, e->name) == 0) return 0;
    snprintf(s->tracks[e->track].port, NAME_MAX_LEN, "%s", e->name);
    return 1;
}

int app_set_track_port(App *app, int track, const char *name) {
    PortEdit e = {track, ""};
    snprintf(e.name, sizeof e.name, "%.*s", NAME_MAX_LEN - 1, name ? name : "");
    if (e.name[0] && strcmp(e.name, PORT_NONE) != 0) port_for(app, e.name);          /* open it now, so a wrong name is known before the first note */
    return edit_map(app, port_edit_fn, &e);
}

static int input_edit_fn(Song *s, const void *arg) {
    const PortEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || strcmp(s->tracks[e->track].input, e->name) == 0) return 0;
    snprintf(s->tracks[e->track].input, NAME_MAX_LEN, "%s", e->name);
    return 1;
}

int app_set_track_input(App *app, int track, const char *name) {
    PortEdit e = {track, ""};
    snprintf(e.name, sizeof e.name, "%.*s", NAME_MAX_LEN - 1, name ? name : "");
    int ok = edit_map(app, input_edit_fn, &e);
    if (ok) inports_sync(app, 1);                                   /* open it now, so a wrong name is known at once */
    return ok;
}

static void quiet_thru(App *app, int on_off) {                   /* the input thread must not be inside the old output while it is closed */
    for (int i = 0; i < app->ninports; i++) midiin_set_thru(app->inports[i].in, NULL, app);
    if (!app->midi_in) return;
    midiin_set_thru(app->midi_in, on_off ? thru_send : NULL, app);
}

int app_set_output(App *app, const char *name) {
    if (app->recording) return 0;
    if (!name) name = "";
    if (app->midi && strcmp(name, app->out_name) == 0) return 1;
    MidiOut *fresh = name[0] ? midiout_open_port(name) : midiout_open_virtual("Trak92");
    if (!fresh) return 0;
    if (app->player.playing) stop(app, 0);
    app_preview_stop(app);
    quiet_thru(app, 0);
    struct timespec ts = {0, 5 * 1000 * 1000};
    nanosleep(&ts, NULL);                                          /* a message the input thread was sending finishes first */
    MidiOut *old = app->midi;
    app->midi = fresh;
    atomic_store(&app->thru_out, fresh);
    player_set_sink(&app->player, midiout_sink, fresh);
    quiet_thru(app, 1);
    midiout_close(old);
    snprintf(app->out_name, sizeof app->out_name, "%s", name);
    snprintf(app->prefs.midi_out, sizeof app->prefs.midi_out, "%s", name);
    app_save_prefs(app);
    return 1;
}

int app_set_input(App *app, const char *name) {
    if (app->recording) return 0;
    if (!name) name = "";
    if (app->midi_in && strcmp(name, app->in_name) == 0) return 1;
    MidiIn *fresh = name[0] ? midiin_open_port(name, &app->inbox) : midiin_open_virtual("Trak92 in", &app->inbox);
    if (!fresh) return 0;
    midiin_close(app->midi_in);
    app->midi_in = fresh;
    if (app->midi) midiin_set_thru(fresh, thru_send, app);
    snprintf(app->in_name, sizeof app->in_name, "%s", name);
    snprintf(app->prefs.midi_in, sizeof app->prefs.midi_in, "%s", name);
    app_save_prefs(app);
    return 1;
}

/* Row 0 of a picker is the default (or the virtual port); the rows after it are the system's, less our own virtual ports. The rows' names go in
 * app->pick_name (row 0's is empty), their labels in `labels`; returns how many, and which is the one now in use. */
static int port_rows(App *app, int kind, int track, const char **labels, int *selected_out) {
    static char names[MAX_PORTS * 4][MIDI_NAME_MAX];
    int is_in = kind == PICK_INPUT || kind == PICK_SYNC || kind == PICK_TRACK_IN;
    int total = is_in ? midiin_list(names, MAX_PORTS * 4) : midiout_list(names, MAX_PORTS * 4);
    if (total > MAX_PORTS * 4) total = MAX_PORTS * 4;
    const char *own = is_in ? "Trak92" : "Trak92 in";          /* what we made ourselves is not a place to send to */
    int n = 0, selected = 0;
    const char *current = kind == PICK_OUTPUT ? app->out_name : kind == PICK_INPUT ? app->in_name : kind == PICK_SYNC ? app->sync_name : kind == PICK_TRACK_IN ? app->song.tracks[track].input : app->song.tracks[track].port;
    int track_kind = kind == PICK_TRACK || kind == PICK_TRACK_IN;
    app->pick_name[n][0] = 0;
    labels[n++] = kind == PICK_INPUT ? "Trak92 in (virtual port)" : kind == PICK_SYNC ? "Trak92 sync (virtual port)" : kind == PICK_TRACK_IN ? "Default input" : kind == PICK_OUTPUT ? "Trak92 (virtual port)" : "Default output";
    if (track_kind) {                                                            /* and the one that goes nowhere */
        snprintf(app->pick_name[n], MIDI_NAME_MAX, "%s", PORT_NONE);
        labels[n] = "None";
        if (strcmp(current, PORT_NONE) == 0) selected = n;
        n++;
    }
    for (int i = 0; i < total && n < MAX_PORTS * 4; i++) {
        if (strcmp(names[i], own) == 0 || !names[i][0]) continue;
        snprintf(app->pick_name[n], MIDI_NAME_MAX, "%s", names[i]);
        labels[n] = app->pick_name[n];
        if (current[0] && strcmp(current, names[i]) == 0) selected = n;
        n++;
    }
    if (current[0] && selected == 0 && strcmp(current, PORT_NONE) != 0 && n < MAX_PORTS * 4) {                     /* the one asked for is not there now: still shown, so it can be kept */
        snprintf(app->pick_name[n], MIDI_NAME_MAX, "%s", current);
        static char missing[MAX_PORTS * 4 + 1][MIDI_NAME_MAX + 16];
        snprintf(missing[n], sizeof missing[n], "%s (not connected)", current);
        labels[n] = missing[n];
        selected = n++;
    }
    *selected_out = selected;
    return n;
}
void open_picker(App *app, int kind, int track) {
    app->editing_tempo = 0;
    app->menubar.open = -1;
    const char *labels[MAX_PORTS * 4 + 1];
    int selected = 0, n = port_rows(app, kind, track, labels, &selected);
    char prompt[96], title[32];
    if (kind == PICK_TRACK) snprintf(prompt, sizeof prompt, "Output for track %d, %.40s:", track + 1, app->song.tracks[track].name);
    else if (kind == PICK_TRACK_IN) snprintf(prompt, sizeof prompt, "Input for track %d, %.40s:", track + 1, app->song.tracks[track].name);
    else snprintf(prompt, sizeof prompt, kind == PICK_INPUT ? "Where MIDI is recorded from:" : kind == PICK_SYNC ? "Where the clock to follow comes from:" : "Where MIDI is played to:");
    snprintf(title, sizeof title, kind == PICK_INPUT ? "MIDI Input" : kind == PICK_SYNC ? "Sync Input" : kind == PICK_OUTPUT ? "MIDI Output" : kind == PICK_TRACK_IN ? "Track Input" : "Track Output");
    if (wm_add(&app->wm, picker_new(app->canvas_w, app->canvas_h, title, prompt, labels, n, selected))) {
        app->pick_kind = kind;
        app->pick_track = track;
        app->pick_n = n;
    }
}

/* The same lists as the pickers, as a drop-down from a field of the Track Info pane (a hidden menu filled each time it is asked for). The channel
 * is a list of 1 to 16. */
static void set_track_channel(App *app, int track, int channel) {
    if (track < 0 || track >= app->song.ntracks || channel < 0 || channel > 15 || app->song.tracks[track].channel == channel || !begin_edit(app)) return;
    arr_set_track_channel(&app->song.tracks[track], channel);
}
void open_combo(App *app, int kind, int track, Rect field) {
    int mi = menubar_find(&app->menubar, "Combo");
    if (mi < 0) return;
    app->editing_tempo = 0;
    Menu *m = &app->menubar.menus[mi];
    static char label[39][MIDI_NAME_MAX + 20];
    const char *labels[MAX_PORTS * 4 + 1];
    int selected = 0, n;
    if (kind == PICK_CHANNEL) {
        n = 16;
        for (int i = 0; i < n; i++) { snprintf(label[i], sizeof label[i], "%d", i + 1); labels[i] = label[i]; }
        selected = app->song.tracks[track].channel;
    } else if (kind == PICK_TRACK_TYPE) {
        n = 3;
        snprintf(label[0], sizeof label[0], "MIDI Track"); snprintf(label[1], sizeof label[1], "Drum Track"); snprintf(label[2], sizeof label[2], "Audio Track");
        labels[0] = label[0]; labels[1] = label[1]; labels[2] = label[2];
        selected = app->song.tracks[track].audio ? 2 : app->song.tracks[track].drum ? 1 : 0;
    } else if (kind == PICK_TRACK_AUTO) {
        n = AUTO_MODES;
        for (int i = 0; i < n; i++) { snprintf(label[i], sizeof label[i], "%s", auto_mode_name(i)); labels[i] = label[i]; }
        selected = app->song.tracks[track].auto_mode;
    } else if (kind == PICK_LOGICAL_OP) {
        n = LOP_COUNT;
        for (int i = 0; i < n; i++) { snprintf(label[i], sizeof label[i], "%s", logical_op_name(i)); labels[i] = label[i]; }
        selected = app->logical_op >= 0 && app->logical_op < LOP_COUNT ? app->logical_op : 0;
    } else if (kind == PICK_AUTO_PARAM && !app->song.tracks[track].audio) {                 /* a MIDI track: which controller its automation view shows */
        n = lane_auto_count();
        if (n > (int)(sizeof label / sizeof label[0])) n = (int)(sizeof label / sizeof label[0]);
        for (int i = 0; i < n; i++) { lane_long_name(lane_auto(i), label[i], sizeof label[i]); labels[i] = label[i]; }
        selected = app->song.tracks[track].midi_lane;
    } else if (kind == PICK_AUTO_PARAM) {
        n = 2;
        snprintf(label[0], sizeof label[0], "Volume"); snprintf(label[1], sizeof label[1], "Pan");
        labels[0] = label[0]; labels[1] = label[1];
        selected = app->song.tracks[track].auto_param == AUTO_PAN;
    } else if (kind == PICK_TRACK_MONITOR) {
        n = 3;
        snprintf(label[0], sizeof label[0], "Auto"); snprintf(label[1], sizeof label[1], "On"); snprintf(label[2], sizeof label[2], "Off");
        for (int i = 0; i < 3; i++) labels[i] = label[i];
        selected = app->song.tracks[track].monitor >= 0 && app->song.tracks[track].monitor <= 2 ? app->song.tracks[track].monitor : 0;
    } else if (kind == PICK_TRACK_IN && app->song.tracks[track].audio) {                    /* an audio track's input: the default, none, or one of the device's inputs (one for a mono track, a pair for a stereo one) */
        const Track *tr = &app->song.tracks[track];
        int choices = tr->audio_mono ? app->audio_inputs : app->audio_inputs / 2;
        if (choices > 37) choices = 37;
        n = 2 + choices;
        snprintf(label[0], sizeof label[0], "Default"); snprintf(label[1], sizeof label[1], "None");
        app->pick_name[0][0] = 0;
        snprintf(app->pick_name[1], MIDI_NAME_MAX, "%s", PORT_NONE);
        for (int i = 0; i < choices; i++) {
            if (tr->audio_mono) snprintf(label[2 + i], sizeof label[2 + i], "Input %d", i + 1);
            else snprintf(label[2 + i], sizeof label[2 + i], "Inputs %d-%d", 2 * i + 1, 2 * i + 2);
            snprintf(app->pick_name[2 + i], MIDI_NAME_MAX, "#%d", i + 1);
        }
        for (int i = 0; i < n; i++) labels[i] = label[i];
        selected = strcmp(tr->input, PORT_NONE) == 0 ? 1 : tr->audio_in > 0 && tr->audio_in <= choices ? tr->audio_in + 1 : 0;
    } else if (kind == PICK_TRACK && app->song.tracks[track].audio) {                       /* an audio track's output: the default (the first two), none, or one of the device's other outputs (one for a mono track, a pair for a stereo one) */
        const Track *tr = &app->song.tracks[track];
        int choices = tr->audio_mono ? app->audio_outputs : app->audio_outputs / 2 - 1;          /* (a stereo track's first pair is the default) */
        if (choices < 0) choices = 0;
        if (choices > 37) choices = 37;
        n = 2 + choices;
        snprintf(label[0], sizeof label[0], "Default"); snprintf(label[1], sizeof label[1], "None");
        app->pick_name[0][0] = 0;
        snprintf(app->pick_name[1], MIDI_NAME_MAX, "%s", PORT_NONE);
        for (int i = 0; i < choices; i++) {
            int pick = tr->audio_mono ? i + 1 : i + 2;                                           /* the output (mono) or the pair (stereo) it stands for */
            if (tr->audio_mono) snprintf(label[2 + i], sizeof label[2 + i], "Output %d", pick);
            else snprintf(label[2 + i], sizeof label[2 + i], "Outputs %d-%d", 2 * pick - 1, 2 * pick);
            snprintf(app->pick_name[2 + i], MIDI_NAME_MAX, "#%d", pick);
        }
        for (int i = 0; i < n; i++) labels[i] = label[i];
        int shown = strcmp(tr->port, PORT_NONE) == 0 ? 1 : tr->audio_out > 0 ? 2 + (tr->audio_mono ? tr->audio_out - 1 : tr->audio_out - 2) : 0;
        selected = shown >= 0 && shown < n ? shown : 0;
    } else if (kind == PICK_SWING_GRID) {
        n = SWING_GRIDS;
        for (int i = 0; i < n; i++) { snprintf(label[i], sizeof label[i], "%s", i == SWING_OFF ? "No swing" : swing_grid_name(i)); labels[i] = label[i]; }
        selected = app->song.tracks[track].swing_grid;
    } else if ((kind == PICK_TRACK || kind == PICK_TRACK_IN) && app->song.tracks[track].audio) {      /* an audio track: the default, or none (the device's channels come with recording) */
        n = 2;
        const char *now = kind == PICK_TRACK ? app->song.tracks[track].port : app->song.tracks[track].input;
        snprintf(label[0], sizeof label[0], "Default"); snprintf(label[1], sizeof label[1], "None");
        labels[0] = label[0]; labels[1] = label[1];
        app->pick_name[0][0] = 0;
        snprintf(app->pick_name[1], MIDI_NAME_MAX, "%s", PORT_NONE);
        selected = strcmp(now, PORT_NONE) == 0;
    } else {
        n = port_rows(app, kind, track, labels, &selected);
        if (n > 39) n = 39;
    }
    m->n = 0;
    for (int i = 0; i < n; i++) {
        if (kind != PICK_CHANNEL && kind != PICK_SWING_GRID && kind != PICK_TRACK_TYPE && kind != PICK_TRACK_MONITOR && kind != PICK_TRACK_AUTO && kind != PICK_AUTO_PARAM && kind != PICK_LOGICAL_OP && !(kind == PICK_TRACK_IN && app->song.tracks[track].audio) && !(kind == PICK_TRACK && app->song.tracks[track].audio)) snprintf(label[i], sizeof label[i], "%s", labels[i]);
        menu_add(m, label[i], "", A_COMBO0 + i);
        m->items[m->n - 1].checked = i == selected;
    }
    app->pick_kind = kind;
    app->pick_track = track;
    app->pick_n = n;
    menubar_popup(&app->menubar, mi, field.x, rect_bottom(field));
}
static int auto_mode_edit_fn(Song *s, const void *arg) {
    const MonitorEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || !s->tracks[e->track].audio || s->tracks[e->track].auto_mode == e->value || e->value < 0 || e->value >= AUTO_MODES) return 0;
    s->tracks[e->track].auto_mode = e->value;
    return 1;
}
static int monitor_edit_fn(Song *s, const void *arg) {
    const MonitorEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || s->tracks[e->track].monitor == e->value) return 0;
    s->tracks[e->track].monitor = e->value;
    return 1;
}
static int audio_output_edit_fn(Song *s, const void *arg) {
    const AudioOutEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks) return 0;
    Track *t = &s->tracks[e->track];
    char name[NAME_MAX_LEN] = "";
    int pick = t->audio_out;
    if (e->output >= 1) pick = e->output;
    else if (strcmp(e->name, PORT_NONE) == 0) snprintf(name, sizeof name, "%s", PORT_NONE);
    else pick = 0;                                                                  /* the default */
    if (strcmp(t->port, name) == 0 && t->audio_out == pick) return 0;
    snprintf(t->port, NAME_MAX_LEN, "%s", name);
    t->audio_out = pick;
    return 1;
}
static int audio_input_edit_fn(Song *s, const void *arg) {
    const AudioInEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks) return 0;
    Track *t = &s->tracks[e->track];
    char name[NAME_MAX_LEN] = "";
    int pick = t->audio_in;
    if (e->channel >= 1) pick = e->channel;
    else if (strcmp(e->name, PORT_NONE) == 0) snprintf(name, sizeof name, "%s", PORT_NONE);
    else pick = 0;                                                                  /* the default */
    if (strcmp(t->input, name) == 0 && t->audio_in == pick) return 0;
    snprintf(t->input, NAME_MAX_LEN, "%s", name);
    t->audio_in = pick;
    return 1;
}
void apply_combo(App *app, int row) {
    if (row < 0 || row >= app->pick_n) return;
    if (app->pick_kind == PICK_CHANNEL) set_track_channel(app, app->pick_track, row);
    else if (app->pick_kind == PICK_TRACK_TYPE) set_track_type(app, app->pick_track, row);
    else if (app->pick_kind == PICK_SWING_GRID) edit_map(app, track_swing_grid_fn, &(SwingEdit){app->pick_track, row});
    else if (app->pick_kind == PICK_TRACK_MONITOR) edit_map(app, monitor_edit_fn, &(MonitorEdit){app->pick_track, row});
    else if (app->pick_kind == PICK_LOGICAL_OP) ask_logical(app, row);
    else if (app->pick_kind == PICK_AUTO_PARAM && !app->song.tracks[app->pick_track].audio) { app->song.tracks[app->pick_track].midi_lane = row; app->arrange.auto_sel_track = -1; }
    else if (app->pick_kind == PICK_AUTO_PARAM) { app->song.tracks[app->pick_track].auto_param = row == 1 ? AUTO_PAN : AUTO_VOLUME; app->arrange.auto_sel_track = -1; }      /* (a view setting: not an undo step) */
    else if (app->pick_kind == PICK_TRACK_AUTO) { touch_finish_all(app, song_position(app)); edit_map(app, auto_mode_edit_fn, &(MonitorEdit){app->pick_track, row}); }
    else if (app->pick_kind == PICK_TRACK_IN && app->pick_track >= 0 && app->pick_track < app->song.ntracks && app->song.tracks[app->pick_track].audio)
        edit_map(app, audio_input_edit_fn, &(AudioInEdit){app->pick_track, app->pick_name[row][0] == '#' ? atoi(app->pick_name[row] + 1) : -1, app->pick_name[row]});
    else if (app->pick_kind == PICK_TRACK_IN) app_set_track_input(app, app->pick_track, app->pick_name[row]);
    else if (app->pick_kind == PICK_TRACK && app->pick_track >= 0 && app->pick_track < app->song.ntracks && app->song.tracks[app->pick_track].audio)
        edit_map(app, audio_output_edit_fn, &(AudioOutEdit){app->pick_track, app->pick_name[row][0] == '#' ? atoi(app->pick_name[row] + 1) : -1, app->pick_name[row]});
    else if (app->pick_kind == PICK_TRACK) app_set_track_port(app, app->pick_track, app->pick_name[row]);
}
void apply_pick(App *app, int row) {
    const char *name = app->pick_name[row];
    if (app->pick_kind == PICK_OUTPUT) {
        if (!app_set_output(app, name)) tell_user(app, "That MIDI output could not be opened.");
    } else if (app->pick_kind == PICK_INPUT) {
        if (!app_set_input(app, name)) tell_user(app, "That MIDI input could not be opened.");
    } else if (app->pick_kind == PICK_SYNC) {
        if (!app_set_sync_input(app, name)) tell_user(app, "That MIDI input could not be opened.");
    } else if (app->pick_kind == PICK_TRACK_IN) {
        app_set_track_input(app, app->pick_track, name);
    } else if (app->pick_kind == PICK_TRACK) {
        app_set_track_port(app, app->pick_track, name);
    }
}
