#include "app.h"

#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/overdub.h"
#include "core/recording.h"
#include <sys/stat.h>

#include "core/smf.h"
#include "dialogs.h"
#include "editors.h"

_Static_assert(REC_NEW == OD_NEW && REC_MERGE == OD_MERGE && REC_REPLACE == OD_REPLACE,
               "the UI's record modes and the engine's must agree");

static void set_title(App *app, const char *path) {
    if (!path || !path[0]) { snprintf(app->title, sizeof app->title, "Untitled"); return; }
    const char *slash = strrchr(path, '/');
    snprintf(app->title, sizeof app->title, "%s", slash ? slash + 1 : path);
}

int app_init(App *app, const AppOptions *options) {
    memset(app, 0, sizeof *app);
    app->running = 1;
    app->zoom = 1;
    app->rec_mode = REC_MERGE;
    arrange_init(&app->arrange);
    wm_init(&app->wm);
    app->canvas_w = 1024;
    app->canvas_h = 768;
    history_init(&app->history, 0);

    if (options->file) {
        const char *err = NULL;
        if (!smf_load(options->file, &app->song, &err)) {
            fprintf(stderr, "could not open %s: %s\n", options->file, err ? err : "unknown error");
            return 0;
        }
        snprintf(app->path, sizeof app->path, "%s", options->file);
    } else {
        demo_song(&app->song);
    }
    set_title(app, app->path);

    if (options->open_midi) {
        app->midi = options->midi_match ? midiout_open_port(options->midi_match)
                                        : midiout_open_virtual("midi-sequencer");
        if (!app->midi) {
            if (options->midi_match && midiout_last_error() == 0)
                fprintf(stderr, "MIDI unavailable: no destination matching \"%s\"; playing silently\n",
                        options->midi_match);
            else
                fprintf(stderr, "MIDI unavailable (CoreMIDI error %d); playing silently\n", midiout_last_error());
        }
    }
    player_init(&app->player, midiout_sink, app->midi);

    inbox_init(&app->inbox);
    if (options->open_midi) {
        app->midi_in = options->midi_in_match ? midiin_open_port(options->midi_in_match, &app->inbox)
                                              : midiin_open_virtual("midi-sequencer in", &app->inbox);
        if (!app->midi_in) {
            if (options->midi_in_match && midiin_last_error() == 0)
                fprintf(stderr, "MIDI input unavailable: no source matching \"%s\"; recording needs it\n",
                        options->midi_in_match);
            else
                fprintf(stderr, "MIDI input unavailable (CoreMIDI error %d); recording needs it\n",
                        midiin_last_error());
        } else if (app->midi)
            midiin_set_thru(app->midi_in, midiout_sink, app->midi);    /* hear what you play */
    }

    MenuBar *mb = &app->menubar;
    menubar_init(mb);

    Menu *file = menubar_add(mb, "File");
    menu_add(file, "New", "Cmd N", A_NEW);
    menu_add(file, "Open...", "Cmd O", A_OPEN);
    menu_add_separator(file);
    menu_add(file, "Save", "Cmd S", A_SAVE);
    menu_add(file, "Save As...", "Shift Cmd S", A_SAVE_AS);
    menu_add_separator(file);
    menu_add(file, "Quit", "Cmd Q", A_QUIT);

    Menu *edit = menubar_add(mb, "Edit");
    menu_add(edit, "Undo", "Cmd Z", A_UNDO);
    menu_add(edit, "Redo", "Shift Cmd Z", A_REDO);

    Menu *view = menubar_add(mb, "View");
    menu_add(view, "Key Edit", "", A_KEY_EDIT);
    menu_add(view, "Drum Edit", "Cmd D", A_DRUM_EDIT);
    menu_add(view, "List Edit", "Cmd L", A_LIST_EDIT);

    Menu *opt = menubar_add(mb, "Options");
    menu_add(opt, "Record: New Part", "", A_MODE_NEW);
    menu_add(opt, "Record: Overdub", "", A_MODE_MERGE);
    menu_add(opt, "Record: Replace", "", A_MODE_REPLACE);
    menu_add_separator(opt);
    menu_add(opt, "Record Arm", "R", A_ARM);
    menu_add(opt, "Metronome", "M", A_METRO);
    menu_add_separator(opt);
    menu_add(opt, "Zoom 1x", "Cmd 1", A_ZOOM1);
    menu_add(opt, "Zoom 2x", "Cmd 2", A_ZOOM2);
    menu_add(opt, "Zoom 3x", "Cmd 3", A_ZOOM3);
    return 1;
}

static void stop(App *app, int rewind);

void app_close(App *app) {
    stop(app, 0);                                      /* a take in progress is kept, not lost */
    wm_free(&app->wm);
    midiin_close(app->midi_in);                        /* before the inbox and the output go away */
    app->midi_in = NULL;
    free(app->capture);
    app->capture = NULL;
    midiout_close(app->midi);
    history_free(&app->history);
    song_free(&app->song);
    app->midi = NULL;
}

static void capture_push(App *app, Event e) {
    if (app->ncapture == app->ccapture) {
        int cap = app->ccapture ? app->ccapture * 2 : 256;
        Event *p = realloc(app->capture, (size_t)cap * sizeof *p);
        if (!p) return;                                  /* out of memory: drop it, keep going */
        app->capture = p;
        app->ccapture = cap;
    }
    app->capture[app->ncapture++] = e;
}

/* Everything the MIDI thread queued since last time. Anything that arrives while
 * we are not recording is simply discarded (thru already played it). */
static void drain_input(App *app) {
    InMsg m;
    while (inbox_pop(&app->inbox, &m)) {
        if (!app->recording) continue;
        int tick = (int)player_tick_at(&app->player, &app->song, m.time);
        if (tick < app->record_start) tick = app->record_start;
        capture_push(app, (Event){tick, m.len, {m.b[0], m.b[1], m.b[2]}});
    }
}

void app_update(App *app) {
    drain_input(app);
    /* While recording, keep going past the end of the song: that is how an empty
     * song gets its first part. */
    player_update(&app->player, &app->song, app->recording);
}

int app_animating(const App *app) { return app->player.playing; }

static void sync_menus(App *app) {
    MenuBar *mb = &app->menubar;
    menubar_set_checked(mb, A_MODE_NEW, app->rec_mode == REC_NEW);
    menubar_set_checked(mb, A_MODE_MERGE, app->rec_mode == REC_MERGE);
    menubar_set_checked(mb, A_MODE_REPLACE, app->rec_mode == REC_REPLACE);
    menubar_set_checked(mb, A_ARM, app->armed);
    menubar_set_checked(mb, A_METRO, app->metronome);
    menubar_set_checked(mb, A_ZOOM1, app->zoom == 1);
    menubar_set_checked(mb, A_ZOOM2, app->zoom == 2);
    menubar_set_checked(mb, A_ZOOM3, app->zoom == 3);
    menubar_set_disabled(mb, A_UNDO, !history_can_undo(&app->history));
    menubar_set_disabled(mb, A_REDO, !history_can_redo(&app->history));
}

void app_draw(App *app, Fb *fb) {
    sync_menus(app);
    app->canvas_w = fb->w;
    app->canvas_h = fb->h;
    wm_prune(&app->wm, app);
    fb_reset_clip(fb);
    fb_fill(fb, rect_make(0, 0, fb->w, fb->h), WHITE);

    ArrangeView view = {
        .song = &app->song, .title = app->title, .playhead = app->player.playhead,
        .playing = app->player.playing, .armed = app->armed, .recording = app->recording,
        .metronome = app->metronome, .rec_mode = app->rec_mode,
        .tempo_edit = app->editing_tempo ? app->tempo_buf : NULL,
        .capture = app->capture, .ncapture = app->ncapture,
        .active = app->wm.n == 0,
    };
    Rect screen = rect_make(0, MENU_BAR_H, fb->w, fb->h - MENU_BAR_H);
    arrange_draw(&app->arrange, fb, screen, &view, app->mouse_x);
    wm_draw(&app->wm, app, fb, screen);
    menubar_draw_bar(&app->menubar, fb, fb->w);
    /* Last: a pull-down hangs over the window below it. */
    menubar_draw_drop(&app->menubar, fb, app->mouse_x, app->mouse_y);
}

/* -- transport ------------------------------------------------------------ */

static void begin_recording(App *app) {
    app->recording = 1;
    app->ncapture = 0;
    app->record_start = app->player.start_tick;
    if (app->song.ntracks && app->arrange.selected >= app->song.ntracks)
        app->arrange.selected = app->song.ntracks - 1;
}

/* Turn the captured MIDI into a take and put it where the record mode says. */
static void finish_recording(App *app, double end_position) {
    if (!app->recording) return;
    app->recording = 0;

    Take take;
    if (!recording_build(app->capture, app->ncapture, app->record_start, &take)) { app->ncapture = 0; return; }
    app->ncapture = 0;

    /* An empty take still means something in replace mode: it erases. */
    if (take.nnotes == 0 && take.nevents == 0 && app->rec_mode != REC_REPLACE) { take_free(&take); return; }

    if (app->song.ntracks == 0 && !song_add_track(&app->song, "Track 1", 0)) { take_free(&take); return; }
    int index = app->arrange.selected;
    if (index >= app->song.ntracks) index = app->song.ntracks - 1;
    if (index < 0) index = 0;
    int end_tick = (int)end_position;
    if (end_tick < app->record_start + 1) end_tick = app->record_start + 1;

    if (history_push(&app->history, &app->song)) {
        int oom;
        Part *part = overdub_apply(&app->song.tracks[index], app->record_start, &take, app->rec_mode,
                                   end_tick, "Rec", &oom);
        if (!part) history_drop_last(&app->history);        /* nothing changed: nothing to undo */
    }
    take_free(&take);
}

static void play(App *app) {
    app->player.metronome = app->metronome;
    /* An armed song may be empty: recording into silence is the whole point. */
    if (player_play(&app->player, &app->song, app->armed) && app->armed) begin_recording(app);
}

static void stop(App *app, int rewind) {
    double position = app->player.playing ? player_position(&app->player, &app->song) : app->player.playhead;
    player_stop(&app->player, &app->song, rewind);
    finish_recording(app, position);
}

/* Jump to a position; if the song is playing it carries on from there. */
static void seek(App *app, double tick) {
    int was_playing = app->player.playing;
    if (was_playing) stop(app, 0);
    app->player.playhead = tick < 0 ? 0 : tick;
    if (was_playing) play(app);
}

static void undo_redo(App *app, int redo) {
    stop(app, 0);                    /* a held schedule would play the old song */
    int ok = redo ? history_redo(&app->history, &app->song) : history_undo(&app->history, &app->song);
    if (ok) {                        /* the song object was replaced: panels' selections mean nothing now */
        wm_song_replaced(&app->wm);
        wm_prune(&app->wm, app);
    }
}

int app_push_undo(App *app) { return history_push(&app->history, &app->song); }
void app_drop_undo(App *app) { history_drop_last(&app->history); }

/* New windows cascade from a starting corner and are sized to fit the canvas. */
static Rect window_rect(const App *app, int x, int y, int w, int h) {
    int n = app->wm.n;
    int step = 16 * (n > 8 ? 8 : n);
    int maxw = app->canvas_w - 16, maxh = app->canvas_h - MENU_BAR_H - 12;
    if (w > maxw) w = maxw;
    if (h > maxh) h = maxh;
    x += step;
    y += step;
    if (x + w > app->canvas_w - 4) x = app->canvas_w - 4 - w;
    if (y + h > app->canvas_h - 4) y = app->canvas_h - 4 - h;
    if (x < 4) x = 4;
    if (y < MENU_BAR_H + 4) y = MENU_BAR_H + 4;
    return rect_make(x, y, w, h);
}

static int part_exists(const App *app, int track, int part) {
    return track >= 0 && track < app->song.ntracks && part >= 0 && part < app->song.tracks[track].nparts;
}

static int raise_existing(App *app, int kind, int track, int part) {
    for (int i = 0; i < app->wm.n; i++) {
        Panel *p = app->wm.panels[i];
        if (p->kind == kind && editor_edits(p, track, part)) { wm_raise(&app->wm, p); return 1; }
    }
    return 0;
}

void app_open_key_edit(App *app, int track, int part) {
    if (!part_exists(app, track, part) || raise_existing(app, PANEL_KEY, track, part)) return;
    wm_add(&app->wm, keyedit_new(window_rect(app, 120, 60, 700, 520), track, part));
}

void app_open_drum_edit(App *app, int track, int part) {
    if (!part_exists(app, track, part) || raise_existing(app, PANEL_DRUM, track, part)) return;
    wm_add(&app->wm, drumedit_new(window_rect(app, 90, 50, 840, 560), track, part));
}

void app_open_list_edit(App *app) {
    Panel *existing = wm_find(&app->wm, PANEL_LIST);
    if (existing) { wm_raise(&app->wm, existing); return; }
    wm_add(&app->wm, listedit_new(window_rect(app, 70, 40, 780, 580)));
}

/* The part an editor opened from the menu should show: the selected one, else the
 * first part of the selected track. */
static void selected_part(const App *app, int *track, int *part) {
    *track = app->arrange.selected;
    *part = app->arrange.selected_part >= 0 ? app->arrange.selected_part : 0;
}

int app_commit_tempo(App *app, const char *text) {
    if (app->recording || !text || !text[0] || app->song.ntempos == 0) return 0;
    char *end = NULL;
    double bpm = strtod(text, &end);
    if (end == text || *end != 0) return 0;                  /* "nonsense", "1.2.3", "" */
    if (bpm < 20.0) bpm = 20.0;
    if (bpm > 300.0) bpm = 300.0;

    /* The running schedule and position maths belong to the old tempo, so a change
     * mid-song restarts from where it is. */
    int was_playing = app->player.playing;
    double at = was_playing ? player_position(&app->player, &app->song) : 0;
    if (was_playing) stop(app, 0);
    int ok = history_push(&app->history, &app->song);
    if (ok) app->song.tempos[0].bpm = bpm;
    if (was_playing) { app->player.playhead = at; play(app); }
    return ok;
}

static void tempo_key(App *app, int key) {
    size_t n = strlen(app->tempo_buf);
    int digit = -1;
    if (key >= SDLK_0 && key <= SDLK_9) digit = key - SDLK_0;
    else if (key >= SDLK_KP_1 && key <= SDLK_KP_9) digit = key - SDLK_KP_1 + 1;
    else if (key == SDLK_KP_0) digit = 0;

    if (digit >= 0 && n + 1 < 6) { app->tempo_buf[n] = (char)('0' + digit); app->tempo_buf[n + 1] = 0; }
    else if ((key == SDLK_PERIOD || key == SDLK_KP_PERIOD) && n + 1 < 6) { app->tempo_buf[n] = '.'; app->tempo_buf[n + 1] = 0; }
    else if (key == SDLK_BACKSPACE && n) app->tempo_buf[n - 1] = 0;
    else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
        app_commit_tempo(app, app->tempo_buf);
        app->editing_tempo = 0;
    } else if (key == SDLK_ESCAPE) app->editing_tempo = 0;
}

static void toggle_mute(App *app, int track) {
    if (track < 0 || track >= app->song.ntracks) return;
    if (!history_push(&app->history, &app->song)) return;
    /* Takes effect on the next play: the running schedule was built from the old
     * state, and rebuilding it mid-song would cut every other track's held notes. */
    app->song.tracks[track].mute = !app->song.tracks[track].mute;
}

static void button(App *app, int which) {
    int bar = app->song.ppqn * 4;
    switch (which) {
    case BTN_ZERO: stop(app, 1); break;
    case BTN_REWIND: seek(app, app->player.playhead - bar); break;
    case BTN_FORWARD: seek(app, app->player.playhead + bar); break;
    case BTN_STOP: stop(app, 0); break;
    case BTN_PLAY: if (app->player.playing) stop(app, 0); else play(app); break;
    case BTN_RECORD: app->armed = !app->armed; break;
    case BTN_CLICK: app->metronome = !app->metronome; app->player.metronome = app->metronome; break;
    default: break;
    }
}


/* -- files, and the questions that come with them --------------------------- */

enum { ASK_NONE, ASK_UNSAVED, ASK_OVERWRITE, ASK_NOTICE };
enum { THEN_NONE, THEN_NEW, THEN_OPEN, THEN_QUIT };

int app_dirty(const App *app) { return app->history.edits != app->saved_edits; }

static const char *base_name(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static void ask(App *app, int kind, const char *message, int n, const char *const *labels, int def, int cancel) {
    app->editing_tempo = 0;
    app->menubar.open = -1;
    if (wm_add(&app->wm, alert_new(app->canvas_w, app->canvas_h, "midi-sequencer", message, n, labels, def, cancel)))
        app->ask = kind;
}

static void notice(App *app, const char *what, const char *path, const char *why) {
    char message[512];
    snprintf(message, sizeof message, "Could not %s \"%s\": %s.", what, base_name(path), why ? why : "unknown error");
    static const char *const ok[] = {"OK"};
    ask(app, ASK_NOTICE, message, 1, ok, 0, 0);
}

/* Where a dialog starts: the folder of the current file, else the home folder. */
static void default_dir(const App *app, char *out, size_t size) {
    if (app->path[0]) {
        snprintf(out, size, "%s", app->path);
        char *slash = strrchr(out, '/');
        if (slash) { if (slash == out) out[1] = 0; else *slash = 0; }
        return;
    }
    const char *home = getenv("HOME");
    snprintf(out, size, "%s", home && home[0] ? home : "/");
}

static void show_file_dialog(App *app, int mode, const char *dir, const char *name) {
    app->editing_tempo = 0;
    app->menubar.open = -1;
    app->file_mode = mode;
    wm_add(&app->wm, filedialog_new(app->canvas_w, app->canvas_h, mode, dir, name));
}

static void show_save_as(App *app) {
    char dir[1024];
    default_dir(app, dir, sizeof dir);
    show_file_dialog(app, FILE_SAVE, dir, app->path[0] ? base_name(app->path) : "Untitled.mid");
}

/* Make `song` (taken over) the document: playback stops, editors close, undo starts over. */
static void replace_song(App *app, Song *song, const char *path) {
    stop(app, 1);
    wm_free(&app->wm);
    wm_init(&app->wm);
    song_free(&app->song);
    app->song = *song;
    history_free(&app->history);
    history_init(&app->history, 0);
    app->saved_edits = app->history.edits;
    arrange_init(&app->arrange);
    app->editing_tempo = 0;
    app->ncapture = 0;
    snprintf(app->path, sizeof app->path, "%s", path ? path : "");
    set_title(app, app->path);
}

static void perform(App *app, int then, const char *path) {
    switch (then) {
    case THEN_QUIT:
        app->running = 0;
        break;
    case THEN_NEW: {
        Song song;
        if (!song_init(&song, 480)) break;
        if (!song_add_track(&song, "Track 1", 0)) { song_free(&song); break; }
        replace_song(app, &song, NULL);
        break;
    }
    case THEN_OPEN: {
        Song song;
        const char *err = NULL;
        if (!smf_load(path, &song, &err)) { notice(app, "open", path, err); break; }
        replace_song(app, &song, path);
        break;
    }
    default: break;
    }
}

/* Do `then`, but first offer to save if the song has unsaved changes. */
static void request(App *app, int then, const char *path) {
    if (!app_dirty(app)) { perform(app, then, path); return; }
    app->then = then;
    snprintf(app->open_path, sizeof app->open_path, "%s", path ? path : "");
    static const char *const verb[] = {"", "starting a new song", "opening another file", "quitting"};
    char message[512];
    snprintf(message, sizeof message, "Save changes to \"%s\" before %s?", app->title, verb[then]);
    static const char *const labels[] = {"Don't Save", "Cancel", "Save"};
    ask(app, ASK_UNSAVED, message, 3, labels, 2, 1);
}

static int save_to(App *app, const char *path) {
    const char *err = NULL;
    if (!smf_save(&app->song, path, &err)) { notice(app, "save", path, err); return 0; }
    if (path != app->path) snprintf(app->path, sizeof app->path, "%s", path);
    set_title(app, app->path);
    app->saved_edits = app->history.edits;
    return 1;
}

/* A save finished: carry on with whatever it was the first half of. */
static void saved(App *app) {
    int then = app->then;
    app->then = THEN_NONE;
    if (then != THEN_NONE) perform(app, then, app->open_path);
}

static void save(App *app) {
    if (!app->path[0]) { show_save_as(app); return; }
    if (save_to(app, app->path)) saved(app);
    else app->then = THEN_NONE;
}

static void answered(App *app, int kind, int button) {
    switch (kind) {
    case ASK_UNSAVED:
        if (button == 0) { int then = app->then; app->then = THEN_NONE; perform(app, then, app->open_path); }   /* Don't Save */
        else if (button == 1) app->then = THEN_NONE;                                                          /* Cancel */
        else save(app);                                                                                       /* Save */
        break;
    case ASK_OVERWRITE:
        if (button == 1) {
            if (save_to(app, app->save_path)) saved(app);
            else app->then = THEN_NONE;
        } else {                                       /* back to the dialog, not out of the whole thing */
            char dir[1024];
            snprintf(dir, sizeof dir, "%s", app->save_path);
            char *slash = strrchr(dir, '/');
            if (slash) { if (slash == dir) dir[1] = 0; else *slash = 0; }
            show_file_dialog(app, FILE_SAVE, dir, base_name(app->save_path));
        }
        break;
    default: break;
    }
}

static void chosen(App *app, int mode, const char *path) {
    if (mode == FILE_OPEN) { request(app, THEN_OPEN, path); return; }
    struct stat st;
    if (stat(path, &st) == 0) {
        snprintf(app->save_path, sizeof app->save_path, "%s", path);
        char message[512];
        snprintf(message, sizeof message, "\"%s\" already exists. Do you want to replace it?", base_name(path));
        static const char *const labels[] = {"Cancel", "Replace"};
        ask(app, ASK_OVERWRITE, message, 2, labels, 0, 0);
        return;
    }
    if (save_to(app, path)) saved(app);
    else app->then = THEN_NONE;
}

/* Collect the answer of whichever dialog was just dismissed. Called after every
 * input event, because a panel can only report an answer, not act on it. */
static void pump(App *app) {
    Panel *alert = wm_find(&app->wm, PANEL_ALERT);
    if (alert && alert_result(alert) >= 0) {
        int button = alert_result(alert), kind = app->ask;
        app->ask = ASK_NONE;
        wm_remove(&app->wm, alert);
        answered(app, kind, button);
    }
    Panel *dialog = wm_find(&app->wm, PANEL_FILE);
    char path[1100];
    int result = dialog ? filedialog_result(dialog, path, sizeof path) : 0;
    if (result) {
        wm_remove(&app->wm, dialog);
        if (result < 0) app->then = THEN_NONE;         /* cancelling Save As abandons the open/quit it was part of */
        else chosen(app, app->file_mode, path);
    }
}

void app_open_file(App *app, const char *path) {
    if (wm_modal(&app->wm) || !path || !path[0]) return;
    request(app, THEN_OPEN, path);
}

void app_action(App *app, int action) {
    if (wm_modal(&app->wm)) return;                     /* answer the dialog first */
    switch (action) {
    case A_QUIT: request(app, THEN_QUIT, NULL); break;
    case A_NEW: request(app, THEN_NEW, NULL); break;
    case A_OPEN: {
        char dir[1024];
        default_dir(app, dir, sizeof dir);
        show_file_dialog(app, FILE_OPEN, dir, NULL);
        break;
    }
    case A_SAVE: save(app); break;
    case A_SAVE_AS: show_save_as(app); break;
    case A_KEY_EDIT: { int t, p; selected_part(app, &t, &p); app_open_key_edit(app, t, p); break; }
    case A_DRUM_EDIT: { int t, p; selected_part(app, &t, &p); app_open_drum_edit(app, t, p); break; }
    case A_LIST_EDIT: app_open_list_edit(app); break;
    case A_UNDO: undo_redo(app, 0); break;
    case A_REDO: undo_redo(app, 1); break;
    case A_MODE_NEW: app->rec_mode = REC_NEW; break;
    case A_MODE_MERGE: app->rec_mode = REC_MERGE; break;
    case A_MODE_REPLACE: app->rec_mode = REC_REPLACE; break;
    case A_ARM: app->armed = !app->armed; break;
    case A_METRO: app->metronome = !app->metronome; app->player.metronome = app->metronome; break;
    case A_ZOOM1: case A_ZOOM2: case A_ZOOM3:
        if (app->set_zoom) app->set_zoom(app->set_zoom_ud, action - A_ZOOM1 + 1);
        break;
    default: break;
    }
}

static void handle_mouse_down(App *app, int x, int y);

void app_mouse_down(App *app, int x, int y) {
    app->mouse_x = x;
    app->mouse_y = y;
    if (wm_modal(&app->wm)) wm_mouse_down(&app->wm, app, x, y);   /* menus and Arrange are out of reach */
    else handle_mouse_down(app, x, y);
    pump(app);
}

static void handle_mouse_down(App *app, int x, int y) {
    int action;
    if (menubar_press(&app->menubar, x, y, &action)) {
        app_action(app, action);
        return;
    }
    if (wm_mouse_down(&app->wm, app, x, y)) {                /* a floating window took the click */
        app->editing_tempo = 0;
        return;
    }
    ArrangeEvent e = arrange_mouse_down(&app->arrange, &app->song, x, y);
    if (e.kind != AR_EDIT_TEMPO) app->editing_tempo = 0;     /* clicking away abandons the edit */
    switch (e.kind) {
    case AR_TOGGLE_MUTE: toggle_mute(app, e.index); break;
    case AR_BUTTON: button(app, e.index); break;
    case AR_OPEN_PART: app_open_key_edit(app, e.index, e.part); break;
    case AR_EDIT_TEMPO:
        if (!app->recording) { app->editing_tempo = 1; app->tempo_buf[0] = 0; }
        break;
    default: break;
    }
}

void app_mouse_up(App *app, int x, int y) {
    app->mouse_x = x;
    app->mouse_y = y;
    arrange_mouse_up(&app->arrange);
    wm_mouse_up(&app->wm, app, x, y);
    pump(app);
}

void app_wheel(App *app, int x, int y, int dy) {
    app->mouse_x = x;
    app->mouse_y = y;
    wm_wheel(&app->wm, app, x, y, dy);
}

void app_mouse_move(App *app, int x, int y) {
    app->mouse_x = x;
    app->mouse_y = y;
    menubar_motion(&app->menubar, x, y);
    wm_mouse_move(&app->wm, app, x, y);
}

static int handle_key(App *app, int key, int mods);

int app_key(App *app, int k, int mods) {
    if (wm_modal(&app->wm)) {                             /* a dialog owns the keyboard, Cmd keys included */
        wm_key_down(&app->wm, app, k, mods);
        pump(app);
        return 1;
    }
    int handled = handle_key(app, k, mods);
    pump(app);
    return handled;
}

static int handle_key(App *app, int key, int mods) {
    if (app->editing_tempo && !(mods & MOD_CMD)) { tempo_key(app, key); return 1; }
    if (key == SDLK_ESCAPE && app->menubar.open >= 0) {
        app->menubar.open = -1;
        return 1;
    }
    /* The front editor sees plain keys first; Cmd shortcuts are always the app's. */
    if (!(mods & MOD_CMD) && wm_key_down(&app->wm, app, key, mods)) return 1;
    if (mods & MOD_CMD) {
        switch (key) {
        case SDLK_n: app_action(app, A_NEW); return 1;
        case SDLK_o: app_action(app, A_OPEN); return 1;
        case SDLK_d: app_action(app, A_DRUM_EDIT); return 1;
        case SDLK_l: app_action(app, A_LIST_EDIT); return 1;
        case SDLK_q: app_action(app, A_QUIT); return 1;
        case SDLK_s: app_action(app, (mods & MOD_SHIFT) ? A_SAVE_AS : A_SAVE); return 1;
        case SDLK_z: app_action(app, (mods & MOD_SHIFT) ? A_REDO : A_UNDO); return 1;
        case SDLK_1: app_action(app, A_ZOOM1); return 1;
        case SDLK_2: app_action(app, A_ZOOM2); return 1;
        case SDLK_3: app_action(app, A_ZOOM3); return 1;
        default: return 0;
        }
    }
    switch (key) {
    case SDLK_SPACE: button(app, BTN_PLAY); return 1;
    case SDLK_ESCAPE: stop(app, 0); return 1;
    case SDLK_HOME: stop(app, 1); return 1;
    case SDLK_r: app_action(app, A_ARM); return 1;
    case SDLK_m: app_action(app, A_METRO); return 1;
    default: return 0;
    }
}
