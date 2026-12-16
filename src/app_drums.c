/* The drum map's side of the App: its sounds, names and velocities, and the questions asked about them. */
#include "app_internal.h"

/* the functions of this file, so that each may be used before it is defined */
static void set_track_drum(App *app, int track, int drum);
static int clamp(int v, int lo, int hi);
static int ensure_sound(App *app, int pitch);
static void replace_song(App *app, Song *song, const char *path, const char *origin, const MtkMarks *marks);


/* -- the drum map ------------------------------------------------------------ */

/* The track the drum commands are about: the one in the front Drum Edit, else the selected track. */
int drum_target(App *app) {
    Panel *front = wm_top(&app->wm);
    int track = front && front->kind == PANEL_DRUM ? ((const DrumEdit *)front->data)->track : app->arrange.selected;
    return track >= 0 && track < app->song.ntracks ? track : -1;
}

/* Make a track a Drum Track or a MIDI track (from the Tracks menu, the track list's type column, or the Track Info pane). */
static void set_track_drum(App *app, int track, int drum) {
    if (track < 0 || track >= app->song.ntracks || app->recording) return;
    Track *t = &app->song.tracks[track];
    if (t->folder || (t->drum != 0) == (drum != 0)) return;
    if (drum) {                                              /* it becomes a Drum Track: the notes stay, the map starts as the kit */
        if (!begin_edit(app)) return;
        t->drum = 1;
        if (app->song.drum_map.n == 0) drum_map_standard(&app->song.drum_map);
        return;
    }
    app->prompt_track = track;                               /* back to a MIDI track: the book asks which notes the parts keep */
    static const char *const labels[] = {"Cancel", "In Notes", "Out Notes"};
    ask(app, ASK_DRUM_OFF, "Turn this Drum Track into a MIDI track. Should its parts keep the notes they were recorded with, "
        "or the notes the drum map sends?", 3, labels, 2, 0);
}

/* A track's type: 0 MIDI, 1 Drum, 2 Audio. A track becomes or stops being an audio track only while it has no parts (a region is not a part of notes). */
void set_track_type(App *app, int track, int type) {
    if (track < 0 || track >= app->song.ntracks || app->recording) return;
    Track *t = &app->song.tracks[track];
    int now = t->audio ? 2 : t->drum ? 1 : 0;
    if (t->folder || type == now || type < 0 || type > 2) return;
    if (type == 2 || now == 2) {
        if (t->nparts > 0) { tell_user(app, "Only a track with no parts in it can become, or stop being, an audio track. Delete its parts first."); return; }
        if (!begin_edit(app)) return;
        t->audio = type == 2;
        t->drum = type == 1;
        if (t->drum && app->song.drum_map.n == 0) drum_map_standard(&app->song.drum_map);
        return;
    }
    set_track_drum(app, track, type == 1);
}
void toggle_drum_track(App *app) {
    int track = drum_target(app);
    if (track >= 0) set_track_drum(app, track, !app->song.tracks[track].drum);
}

static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* The sound for input note `pitch`, made if the map has none yet (and the map made, from the standard kit, if it
 * is empty). -1 if the map is full. Call after begin_edit: it changes the song. */
static int ensure_sound(App *app, int pitch) {
    DrumMap *m = &app->song.drum_map;
    if (m->n == 0) drum_map_standard(m);
    int i = drum_map_find(m, pitch);
    if (i >= 0) return i;
    char buf[16];
    return drum_map_add(m, pitch, pitch, -1, drums_name_for(pitch, buf, sizeof buf));
}
void app_drum_sound_prompt(App *app, int track, int pitch) {
    if (track < 0 || track >= app->song.ntracks || !app->song.tracks[track].drum || pitch < 0 || pitch > 127) return;
    int i = drum_map_find(&app->song.drum_map, pitch);
    char in[8], out[8], chn[8];
    snprintf(in, sizeof in, "%d", pitch);
    snprintf(out, sizeof out, "%d", i >= 0 ? app->song.drum_map.sound[i].out : pitch);
    snprintf(chn, sizeof chn, "%d", i >= 0 ? app->song.drum_map.sound[i].channel + 1 : 0);
    const PromptField fields[] = {
        {"Input note (0-127):", in, 3},
        {"Output note (0-127):", out, 3},
        {"Channel (1-16, 0 = as recorded):", chn, 2},
    };
    app->editing_tempo = 0;
    app->menubar.open = -1;
    app->prompt_track = track;
    app->prompt_pitch = pitch;
    if (wm_add(&app->wm, prompt_fields_new(app->canvas_w, app->canvas_h, "Drum Sound", fields, 3, 1)))
        app->prompt_kind = PK_DRUM_SOUND;
}
void name_drum_sound(App *app) {
    Panel *front = wm_top(&app->wm);
    int pitch = drumedit_selected_pitch(app, front), track = drum_target(app);
    if (pitch < 0 || track < 0 || !app->song.tracks[track].drum) return;
    char buf[16];
    int i = drum_map_find(&app->song.drum_map, pitch);
    app->prompt_track = track;
    app->prompt_pitch = pitch;
    ask_text(app, PK_DRUM_NAME, "Name Sound", "Sound name:",
             i >= 0 ? app->song.drum_map.sound[i].name : drums_name_for(pitch, buf, sizeof buf), DRUM_NAME_MAX - 1, 0);
}

void app_drum_velocity_prompt(App *app, int track, int part, int pitch, int tick) {
    if (track < 0 || track >= app->song.ntracks || part < 0 || part >= app->song.tracks[track].nparts) return;
    const Part *p = &app->song.tracks[track].parts[part];
    int vel = app->new_velocity;
    for (int i = 0; i < p->nnotes; i++) if (p->notes[i].pitch == pitch && p->notes[i].tick == tick) vel = p->notes[i].velocity;
    char text[8];
    snprintf(text, sizeof text, "%d", vel);
    app->prompt_track = track;
    app->prompt_part = part;
    app->prompt_pitch = pitch;
    app->prompt_tick = tick;
    ask_text(app, PK_DRUM_VELOCITY, "Velocity", "Velocity (1-127):", text, 3, 1);
}
void standard_drum_map(App *app) {
    if (app->song.ntracks == 0 || !begin_edit(app)) return;
    drum_map_standard(&app->song.drum_map);
}

/* Apply the answers of the drum prompts. Everything that can be refused is checked before the song is touched, so a
 * refusal leaves no half-made change and no undo step. */
void apply_drum_prompt(App *app, char text[PROMPT_MAX_FIELDS][PROMPT_TEXT]) {
    int track = app->prompt_track, pitch = app->prompt_pitch;
    if (track < 0 || track >= app->song.ntracks) return;
    Song *song = &app->song;
    switch (app->prompt_kind) {
    case PK_DRUM_SOUND: {
        if (!song->tracks[track].drum) return;
        int in = clamp(atoi(text[0]), 0, 127), out = clamp(atoi(text[1]), 0, 127);
        int chn = atoi(text[2]);
        chn = chn < 1 ? -1 : chn > 16 ? 15 : chn - 1;
        int have = drum_map_find(&song->drum_map, pitch);
        int other = in != pitch ? drum_map_find(&song->drum_map, in) : -1;
        if (other >= 0) { tell_user(app, "Another drum sound already has that input note."); return; }
        if (have < 0 && song->drum_map.n >= DRUM_MAP_MAX && song->drum_map.n > 0) { tell_user(app, "The drum map is full."); return; }
        if (!begin_edit(app)) return;
        int i = ensure_sound(app, pitch);
        if (i >= 0 && in != pitch) drum_retarget_input(song, i, in);
        if (i >= 0) drum_map_aim(&song->drum_map, i, out, chn);
        break;
    }
    case PK_DRUM_NAME: {
        if (!song->tracks[track].drum) return;
        if (drum_map_find(&song->drum_map, pitch) < 0 && song->drum_map.n >= DRUM_MAP_MAX) { tell_user(app, "The drum map is full."); return; }
        if (!begin_edit(app)) return;
        int i = ensure_sound(app, pitch);
        if (i >= 0) drum_map_name(&song->drum_map, i, text[0]);
        break;
    }
    case PK_DRUM_VELOCITY: {
        int vel = clamp(atoi(text[0]), 1, 127), part = app->prompt_part, tick = app->prompt_tick;
        if (part < 0 || part >= song->tracks[track].nparts) return;
        Part *p = &song->tracks[track].parts[part];
        int hit = -1;
        for (int i = 0; i < p->nnotes; i++) if (p->notes[i].pitch == pitch && p->notes[i].tick == tick) hit = i;
        if (hit < 0) { app->new_velocity = vel; return; }          /* no hit there: the number is for new hits, a setting */
        if (p->notes[hit].velocity == vel || !begin_edit(app)) return;
        p->notes[hit].velocity = (uint8_t)vel;
        break;
    }
    default: break;
    }
}

/* Where a dialog starts: the folder of the current file, else the home folder. */
void default_dir(const App *app, char *out, size_t size) {
    const char *where = app->path[0] ? app->path : app->origin;
    if (where[0]) {
        snprintf(out, size, "%s", where);
        char *slash = strrchr(out, '/');
        if (slash) { if (slash == out) out[1] = 0; else *slash = 0; }
        return;
    }
    const char *home = portable_home();
    snprintf(out, size, "%s", home ? home : "/");
}
void show_file_dialog(App *app, int mode, const char *dir, const char *name) {
    app->editing_tempo = 0;
    app->menubar.open = -1;
    app->file_mode = mode;
    wm_add(&app->wm, filedialog_new(app->canvas_w, app->canvas_h, mode, dir, name));
}

/* The song's name without its extension: the file it is saved in, else the MIDI file it came from, else "Untitled". */
void stem_of(const App *app, char *out, size_t size) {
    const char *from = app->path[0] ? app->path : app->origin[0] ? app->origin : "Untitled";
    snprintf(out, size, "%s", base_name(from));
    char *dot = strrchr(out, '.');
    if (dot && (filedialog_is_song_name(dot) || filedialog_is_midi_name(dot))) *dot = 0;
}
void show_save_as(App *app) {
    app->exporting = EXPORT_NONE;
    char dir[1024], name[300];
    default_dir(app, dir, sizeof dir);
    if (app->path[0] && in_project(app->path)) dir_of(dir, dir, sizeof dir);          /* a new project goes beside this one, not inside it */
    stem_of(app, name, sizeof name - 5);
    strcat(name, ".mtk");
    show_file_dialog(app, FILE_SAVE, dir, name);
}

/* Make `song` (taken over) the document: playback stops, editors close, undo starts over. `path` is the song's
 * file, or NULL for one that has none yet; `origin` is the MIDI file it was read from, if it was. */
static void replace_song(App *app, Song *song, const char *path, const char *origin, const MtkMarks *marks) {
    stop(app, 1);
    wm_free(&app->wm);
    wm_init(&app->wm);
    song_free(&app->song);
    qmem_clear(app);
    app->song = *song;
    history_free(&app->history);
    history_init(&app->history, 0);
    app->saved_edits = app->history.edits;
    double zoom = arrange_zoom_value(&app->arrange);    /* a new document does not change the zoom you work at, nor which of the pane and the tempo lane are shown */
    int pane_collapsed = app->arrange.pane_collapsed, tempo_lane = app->arrange.tempo_lane, tl_h = app->arrange.tl_h;
    int tempo_collapsed = app->arrange.tempo_collapsed, sig_collapsed = app->arrange.sig_collapsed;
    arrange_free(&app->arrange);
    arrange_init(&app->arrange);
    arrange_restore_zoom(&app->arrange, zoom);
    app->arrange.pane_collapsed = pane_collapsed;
    app->arrange.tl_h = tl_h;
    app->arrange.tempo_collapsed = tempo_collapsed;
    app->arrange.sig_collapsed = sig_collapsed;
    app->arrange.tempo_lane = tempo_lane;
    app->editing_tempo = 0;
    app->ncapture = 0;
    snprintf(app->path, sizeof app->path, "%s", path ? path : "");
    snprintf(app->origin, sizeof app->origin, "%s", origin ? origin : "");
    {                                                   /* the audio files are found beside the song; a new or imported one has none yet (a temporary folder, when it gets some) */
        char dir[1100] = "";
        if (path && path[0]) dir_of(path, dir, sizeof dir);
        audio_drop(app);
        af_set_base(app->audio, dir);
    }
    set_title(app, app->path);
    apply_marks(app, marks);
}
void perform(App *app, int then, const char *path) {
    switch (then) {
    case THEN_QUIT:
        app->running = 0;
        break;
    case THEN_NEW: {
        Song song;
        if (!song_init(&song, 480)) break;
        if (!song_add_track(&song, "Track 1", 0)) { song_free(&song); break; }
        replace_song(app, &song, NULL, NULL, &(MtkMarks){0});
        break;
    }
    case THEN_OPEN: {
        Song song;
        MtkMarks marks;
        const char *err = NULL;
        int was_midi = 0;
        if (!mtk_open_any(path, &song, &marks, &was_midi, &err)) { notice(app, "open", path, err); break; }
        /* A MIDI file is read, not edited in place: Save will ask for a name for the song. */
        replace_song(app, &song, was_midi ? NULL : path, was_midi ? path : NULL, &marks);
        prefs_add_recent(&app->prefs, path);
        app_save_prefs(app);
        break;
    }
    default: break;
    }
}

/* Do `then`, but first offer to save if the song has unsaved changes. */
void request(App *app, int then, const char *path) {
    if (!app_dirty(app)) { perform(app, then, path); return; }
    app->then = then;
    snprintf(app->open_path, sizeof app->open_path, "%s", path ? path : "");
    static const char *const verb[] = {"", "starting a new song", "opening another file", "quitting"};
    char message[512];
    snprintf(message, sizeof message, "Save changes to \"%s\" before %s?", app->title, verb[then]);
    static const char *const labels[] = {"Don't Save", "Cancel", "Save"};
    ask(app, ASK_UNSAVED, message, 3, labels, 2, 1);
}
