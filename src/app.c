#include "app.h"

#include <SDL_keycode.h>
#include <math.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/overdub.h"
#include "core/logical.h"
#include "core/portable.h"
#include "core/lanes.h"
#include "core/recording.h"
#include <sys/stat.h>

#include "core/bars.h"
#include "core/swing.h"
#include "core/audiofiles.h"
#include "core/audioengine.h"
#include "core/audioexport.h"
#include "core/drummap.h"
#include "core/drums.h"
#include "core/editing.h"
#include "core/eventlist.h"
#include "core/mtk.h"
#include "core/playparams.h"
#include "core/smf.h"
#include "cursorart.h"
#include "dialogs.h"
#include "manual.h"
#include "core/trash.h"
#include "editors.h"

_Static_assert((int)ARR_MOD_SHIFT == (int)MOD_SHIFT && (int)ARR_MOD_ALT == (int)MOD_ALT, "Arrange reads the app's modifier bits");

_Static_assert((int)REC_NEW == (int)OD_NEW && (int)REC_MERGE == (int)OD_MERGE && (int)REC_REPLACE == (int)OD_REPLACE,
               "the UI's record modes and the engine's must agree");

enum { PK_NONE, PK_TRACK_NAME, PK_PART_NAME, PK_CHANNEL, PK_REPEAT, PK_QUANTIZE, PK_BEEP, PK_METRONOME,
       PK_DRUM_SOUND, PK_DRUM_NAME, PK_DRUM_VELOCITY, PK_TEMPO_CHANGE, PK_PART_POSITION, PK_MARKER, PK_TRACK_SWING, PK_TRACK_DELAY, PK_AUDIO_DELAY, PK_CROSSFADE, PK_LOGICAL, PK_LANE_CC, PK_CLIP_GAIN };      /* what a prompt is asking */

#define PROMPT_TEXT 80                   /* what one prompt field can hold: room to spare */

/* The window title: the song's file, else the MIDI file it was made from, else "Untitled". */
/* -- the project folder ------------------------------------------------------------------------------------------------------- */

static const char *base_name(const char *path);
static void notice(App *app, const char *what, const char *path, const char *why);

/* The folder of a file ("." for a bare name, "/" for one in the root). */
static void dir_of(const char *path, char *out, size_t size) {
    if (out != path) snprintf(out, size, "%s", path);                 /* (the same buffer is fine: it is cut in place; copying a string onto itself is not allowed, and glibc empties it) */
    char *slash = strrchr(out, '/');
    if (!slash) snprintf(out, size, ".");
    else if (slash == out) out[1] = 0;
    else *slash = 0;
}

/* A song saved by Save As lives in a folder of its own name ("Song/Song.mtk", with its audio in "Song/Audio"); an older song, or one that was copied out, is loose. */
static int in_project(const char *path) {
    char dir[1100], stem[300];
    dir_of(path, dir, sizeof dir);
    snprintf(stem, sizeof stem, "%s", base_name(path));
    char *dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    return strcmp(base_name(dir), stem) == 0;
}

/* Where Save As puts a song the user named `typed` ("<folder>/<name>.mtk"): in a folder of that name, which it makes, unless it is already being put in one. */
static void project_path(const char *typed, char *out, size_t size) {
    char dir[1100], stem[300];
    dir_of(typed, dir, sizeof dir);
    snprintf(stem, sizeof stem, "%s", base_name(typed));
    char *dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    if (strcmp(base_name(dir), stem) == 0) snprintf(out, size, "%s", typed);
    else snprintf(out, size, "%s/%s/%s.mtk", dir, stem, stem);
}

/* The audio files the song's regions use, each once, up to `max`. */
static int song_audio_names(const Song *s, const char **names, int max) {
    int n = 0;
    for (int t = 0; t < s->ntracks; t++)
        for (int j = 0; j < s->tracks[t].nparts; j++) {
            const char *f = s->tracks[t].parts[j].file;
            if (!f[0]) continue;
            int seen = 0;
            for (int k = 0; k < n; k++) if (strcmp(names[k], f) == 0) seen = 1;
            if (!seen && n < max) names[n++] = f;
        }
    return n;
}

static void set_title(App *app, const char *path) {
    if ((!path || !path[0]) && app->origin[0]) path = app->origin;
    if (!path || !path[0]) { snprintf(app->title, sizeof app->title, "Untitled"); return; }
    const char *slash = strrchr(path, '/');
    snprintf(app->title, sizeof app->title, "%s", slash ? slash + 1 : path);
}

#define FILE_FIXED 13        /* the File menu up to and including the rule after Revert; see sync_recent_menu */

/* The File menu's recent files, from the preferences (newest first), with Quit at the end. Rebuilt rather
 * than fixed slots, so the menu never shows empty rows. */
/* The controllers the lane menu names, and so the numbers lane_name knows (Mod Wheel, Breath, Volume, Pan, Expression, Sustain, Reverb, Chorus). */
#define LANE_NAMED 8
static const int LANE_CCS[LANE_NAMED] = {1, 2, 7, 10, 11, 64, 91, 93};

/* Undo Quantize's memory of a part, made when asked for. */
static QuantMemory *qmem_of(App *app, int track, int part, int create) {
    for (int i = 0; i < app->nqmem; i++) if (app->qmem[i].track == track && app->qmem[i].part == part) return &app->qmem[i].mem;
    if (!create) return NULL;
    struct QuantSlot *grown = realloc(app->qmem, (size_t)(app->nqmem + 1) * sizeof *grown);
    if (!grown) return NULL;
    app->qmem = grown;
    app->qmem[app->nqmem] = (struct QuantSlot){track, part, {0}};
    return &app->qmem[app->nqmem++].mem;
}

static void qmem_clear(App *app) {
    for (int i = 0; i < app->nqmem; i++) qmem_free(&app->qmem[i].mem);
    free(app->qmem);
    app->qmem = NULL;
    app->nqmem = 0;
}

static void sync_recent_menu(App *app) {
    Menu *file = &app->menubar.menus[0];
    file->n = FILE_FIXED;
    if (app->prefs.nrecent > 0) {
        menu_add_separator(file);
        for (int i = 0; i < app->prefs.nrecent; i++) {
            const char *path = app->prefs.recent[i], *slash = strrchr(path, '/');
            snprintf(app->recent_label[i], sizeof app->recent_label[i], "Recent: %s", slash ? slash + 1 : path);
            menu_add(file, app->recent_label[i], "", A_RECENT0 + i);
        }
    }
    menu_add(file, "Quit", "Cmd Q", A_QUIT);
}

/* The shortcuts in the preferences: the custom sets, and the one in use by name (a built-in or a custom one). */
static void keys_from_prefs(App *app) {
    app->keysets.n = 0;
    for (int s = 0; s < app->prefs.nkeysets && s < KM_MAX_SETS; s++) {
        const PrefKeySet *ps = &app->prefs.keysets[s];
        if (!ps->name[0] || keysets_index_by_name(&app->keysets, ps->name) >= 0) continue;      /* a name taken by a built-in or an earlier set */
        KeySet *set = &app->keysets.set[app->keysets.n++];
        memset(set, 0, sizeof *set);
        snprintf(set->name, sizeof set->name, "%s", ps->name);
        for (int i = 0; i < ps->nbinds; i++) {
            int c = keymap_index_of(ps->binds[i].id);
            if (c >= 0) set->chord[c] = (Chord){ps->binds[i].key, ps->binds[i].mods};
        }
    }
    int at = app->prefs.keys_preset[0] ? keysets_index_by_name(&app->keysets, app->prefs.keys_preset) : PRESET_TRAK92;
    keysets_select(&app->keys, &app->keysets, at);
}

static void keys_to_prefs(App *app) {
    snprintf(app->prefs.keys_preset, sizeof app->prefs.keys_preset, "%s", keysets_name(&app->keysets, app->keys.preset));
    app->prefs.nkeysets = 0;
    for (int s = 0; s < app->keysets.n; s++) {
        PrefKeySet *ps = &app->prefs.keysets[app->prefs.nkeysets++];
        snprintf(ps->name, sizeof ps->name, "%s", app->keysets.set[s].name);
        ps->nbinds = 0;
        for (int i = 0; i < keymap_count() && ps->nbinds < PREFS_MAX_BINDS; i++) {          /* the whole set, cleared commands too */
            PrefBind *b = &ps->binds[ps->nbinds++];
            snprintf(b->id, sizeof b->id, "%s", keymap_command(i)->id);
            b->key = app->keysets.set[s].chord[i].key;
            b->mods = app->keysets.set[s].chord[i].mods;
        }
    }
}

/* The menus show each command's key as it is now set; an item whose command has no key shows none. */
static void sync_shortcut_text(App *app) {
    for (int i = 0; i < keymap_count(); i++) keymap_chord_text(app->keys.chord[i], app->shortcut_text[i], sizeof app->shortcut_text[i]);
    MenuBar *mb = &app->menubar;
    for (int m = 0; m < mb->n; m++)
        for (int k = 0; k < mb->menus[m].n; k++) {
            MenuItem *it = &mb->menus[m].items[k];
            int c = it->separator ? -1 : keymap_index_of_action(it->action);
            if (c >= 0) it->shortcut = app->shortcut_text[c];
        }
}

void app_save_prefs(App *app) {
    if (!app->prefs_path[0]) return;
    app->prefs.tips = app->tips.enabled;
    app->prefs.arrange_zoom = app->prefs.remember_zoom ? arrange_zoom_value(&app->arrange) : 0;
    prefs_save(&app->prefs, app->prefs_path);
}

/* The locators and cue points are the document's, but not the song's: they have no undo, so they are kept
 * beside the song and written with it. A file without them (a MIDI file, an older song) gets the defaults. */
static void marks_of(const App *app, MtkMarks *m) {
    m->present = 1;
    m->left = app->left_loc;
    m->right = app->right_loc;
    for (int i = 0; i < CUE_POINTS; i++) m->cue[i] = app->cue[i];
    m->nmarkers = app->nmarkers;
    memcpy(m->marker, app->markers, sizeof app->markers);
    m->song_start = app->song_start;
    m->song_end = app->song_end;
}

static void apply_marks(App *app, const MtkMarks *m) {
    if (m->present) {
        app->left_loc = m->left;
        app->right_loc = m->right;
        for (int i = 0; i < CUE_POINTS; i++) app->cue[i] = m->cue[i];
        app->nmarkers = m->nmarkers;
        memcpy(app->markers, m->marker, sizeof app->markers);
        app->song_start = m->song_start;
        app->song_end = m->song_end;
        return;
    }
    app->nmarkers = 0;
    app->song_start = app->song_end = 0;
    app->left_loc = 0;
    app->right_loc = song_bar_start(&app->song, 4);    /* bars 1-4: the first thing most people loop */
    for (int i = 0; i < CUE_POINTS; i++) app->cue[i] = -1;
}

/* -- MIDI outputs: the default one, and the others tracks can play to ------------------------------------------------- */

static void null_sink(void *ud, const uint8_t *msg, int len) { (void)ud; (void)msg; (void)len; }   /* a track whose output is missing is silent */

/* The output a track plays to by name, opened the first time it is asked for. NULL if there is none by that name (it is tried again
 * the next time, so plugging a synth in after the song was loaded works). */
static MidiOut *port_for(App *app, const char *name) {
    for (int i = 0; i < app->nports; i++)
        if (strcmp(app->ports[i].name, name) == 0) {
            if (!app->ports[i].out) app->ports[i].out = midiout_open_port(name);
            return app->ports[i].out;
        }
    if (app->nports >= MAX_PORTS) return NULL;
    snprintf(app->ports[app->nports].name, MIDI_NAME_MAX, "%s", name);
    app->ports[app->nports].out = midiout_open_port(name);
    return app->ports[app->nports++].out;
}

static MidiOut *port_cached(const App *app, const char *name) {          /* only what is already open: safe to ask every frame */
    for (int i = 0; i < app->nports; i++) if (strcmp(app->ports[i].name, name) == 0) return app->ports[i].out;
    return NULL;
}

/* -- MIDI inputs: the default one, and the others tracks record from --------------------------------------------------------- */

/* What source id a track's input has in the inbox: 0 for the default input (a track with none of its own, or one that names it), the number of
 * its own port otherwise (1 and up), and SRC_NOTHING when it names an input that is not known, which then records nothing. */
#define SRC_NOTHING 254
#define SRC_NONE 253                    /* the track has no input at all: not even the computer's keys reach it */
static int inport_index(const App *app, const char *name) {
    for (int i = 0; i < app->ninports; i++) if (strcmp(app->inports[i].name, name) == 0) return i;
    return -1;
}

static int track_source(const App *app, int track) {
    if (track < 0 || track >= app->song.ntracks) return 0;
    const char *name = app->song.tracks[track].input;
    if (strcmp(name, PORT_NONE) == 0) return SRC_NONE;
    if (!name[0] || (app->in_name[0] && strcmp(name, app->in_name) == 0)) return 0;
    int i = inport_index(app, name);
    return i >= 0 ? i + 1 : SRC_NOTHING;
}

/* The MIDI tracks a take records on: with Multirecord on, the ones armed (the A box); else, or if none is, the selected track (the number may be out of range in an empty song: the take makes its own track). */
static int midi_record_tracks(const App *app, int *out, int max) {
    int n = 0;
    if (app->prefs.multirecord)
        for (int t = 0; t < app->song.ntracks && n < max; t++)
            if (!app->song.tracks[t].audio && !app->song.tracks[t].folder && app->song.tracks[t].rec_arm) out[n++] = t;
    int sel = app->arrange.selected;
    if (n == 0 && max > 0 && (sel < 0 || sel >= app->song.ntracks || (!app->song.tracks[sel].audio && !app->song.tracks[sel].folder))) out[n++] = sel;
    return n;
}

/* Note the inputs the tracks ask for, and open the ones that are not open (a missing device is looked for again every couple of seconds, so
 * plugging a keyboard in after the song was loaded works). */
static void inports_sync(App *app, int force) {
    double now = clock_now();
    for (int t = 0; t < app->song.ntracks; t++) {
        const char *name = app->song.tracks[t].input;
        if (!name[0] || strcmp(name, PORT_NONE) == 0 || (app->in_name[0] && strcmp(name, app->in_name) == 0) || inport_index(app, name) >= 0) continue;
        if (app->ninports >= MAX_PORTS) break;
        snprintf(app->inports[app->ninports].name, MIDI_NAME_MAX, "%s", name);
        app->inports[app->ninports].in = NULL;
        app->inports[app->ninports].retry = 0;
        app->ninports++;
    }
    for (int i = 0; i < app->ninports; i++) {
        if (app->inports[i].in || (!force && now < app->inports[i].retry)) continue;
        app->inports[i].in = midiin_open_port(app->inports[i].name, &app->inbox);
        if (app->inports[i].in) midiin_set_source(app->inports[i].in, i + 1);
        else app->inports[i].retry = now + 2.0;
    }
}

/* Say where each track's messages go before a play starts (copied by the player). */
static void build_routes(App *app) {
    int n = app->song.ntracks;
    SinkRoute *routes = n > 0 ? calloc((size_t)n, sizeof *routes) : NULL;
    if (n > 0 && !routes) { player_set_routes(&app->player, NULL, 0); return; }
    for (int t = 0; t < n; t++) {
        const char *name = app->song.tracks[t].port;
        if (!name[0]) continue;                                         /* the default output */
        if (strcmp(name, PORT_NONE) == 0) { routes[t] = (SinkRoute){null_sink, NULL}; continue; }       /* no output: nowhere */
        MidiOut *m = port_for(app, name);
        routes[t] = m ? (SinkRoute){midiout_sink, m} : (SinkRoute){null_sink, NULL};
    }
    player_set_routes(&app->player, routes, n);
    free(routes);
}

/* How long each track's gear takes to sound, for the player (see player_set_latencies). */
static void build_latencies(App *app) {
    int n = app->song.ntracks;
    int *ms = n > 0 ? calloc((size_t)n, sizeof *ms) : NULL;
    if (n > 0 && !ms) { player_set_latencies(&app->player, NULL, 0); return; }
    for (int t = 0; t < n; t++) ms[t] = app->song.tracks[t].latency_ms;
    player_set_latencies(&app->player, ms, n);
    free(ms);
}

/* Send one message as a track would: to its own output if it has one, else the default. */
static void send_on_track(App *app, int track, const uint8_t *msg, int len) {
    if (track >= 0 && track < app->song.ntracks && strcmp(app->song.tracks[track].port, PORT_NONE) == 0) return;      /* no output */
    if (track >= 0 && track < app->song.ntracks && app->song.tracks[track].port[0]) {
        MidiOut *m = port_for(app, app->song.tracks[track].port);
        if (m) midiout_send(m, msg, len);
        return;                                                         /* missing output: silent, as in playback */
    }
    if (app->player.sink) app->player.sink(app->player.sink_ud, msg, len);
}

/* What you play on the keyboard is echoed to the selected track's output. The input callback reads this pointer, so it is only ever
 * changed here, on the UI thread, and only to an output that is already open and stays open. */
static void thru_send(void *ud, const uint8_t *msg, int len) {
    App *app = ud;
    MidiOut *m = atomic_load(&app->thru_out);
    if (!m) return;
    uint64_t bits = atomic_load(&app->in_filter_bits);
    if (bits && len >= 1) {                                         /* the input filter: what is dropped is not heard either */
        PartFilter f = {(unsigned char)(bits & 0xFF), {(unsigned char)(bits >> 8), (unsigned char)(bits >> 16), (unsigned char)(bits >> 24), (unsigned char)(bits >> 32)}};
        Event e = {0, len, {msg[0], len > 1 ? msg[1] : 0, len > 2 ? msg[2] : 0}};
        if (part_filter_blocks(&f, &e)) return;
    }
    midiout_send(m, msg, len);
}

static void set_input_filter(App *app, const PartFilter *f) {
    app->in_filter = *f;
    app->prefs.in_filter_kinds = f->kinds;
    for (int i = 0; i < 4; i++) app->prefs.in_filter_ctl[i] = f->ctl[i];
    uint64_t bits = f->kinds;
    for (int i = 0; i < 4; i++) bits |= (uint64_t)f->ctl[i] << (8 * (i + 1));
    atomic_store(&app->in_filter_bits, bits);
}

static void update_thru(App *app) {
    MidiOut *to = app->midi;
    int t = app->arrange.selected;
    if (t >= 0 && t < app->song.ntracks && strcmp(app->song.tracks[t].port, PORT_NONE) == 0) to = NULL;          /* no output: what is played is not heard through it */
    else if (t >= 0 && t < app->song.ntracks && app->song.tracks[t].port[0]) to = port_cached(app, app->song.tracks[t].port);
    atomic_store(&app->thru_out, to);
    int from = track_source(app, t);                                   /* only the input the selected track records from is heard through */
    if (app->midi_in) midiin_set_thru(app->midi_in, from == 0 ? thru_send : NULL, app);
    for (int i = 0; i < app->ninports; i++) midiin_set_thru(app->inports[i].in, from == i + 1 ? thru_send : NULL, app);
}

int app_init(App *app, const AppOptions *options) {
    memset(app, 0, sizeof *app);
    app->marker_ctx = -1;                                   /* (zero would mean "the very start") */
    app->running = 1;
    app->zoom = 1;
    app->rec_mode = REC_MERGE;
    arrange_init(&app->arrange);
    wm_init(&app->wm);
    tips_init(&app->tips);
    prefs_init(&app->prefs);
    if (options->prefs_path) {
        snprintf(app->prefs_path, sizeof app->prefs_path, "%s", options->prefs_path);
        prefs_load(&app->prefs, app->prefs_path);
    }
    {
        PartFilter in = {(unsigned char)(app->prefs.in_filter_kinds & PF_ALL), {0}};
        for (int i = 0; i < 4; i++) in.ctl[i] = (unsigned char)app->prefs.in_filter_ctl[i];
        set_input_filter(app, &in);
    }
    app->arrange.pane_collapsed = app->prefs.pane_collapsed;
    app->arrange.tempo_lane = app->prefs.tempo_lane;
    app->arrange.tempo_collapsed = app->prefs.tempo_collapsed;
    app->arrange.sig_collapsed = app->prefs.sig_collapsed;
    app->arrange.tl_h = app->prefs.tempo_lane_h;
    keys_from_prefs(app);
    if (options->backup_path) snprintf(app->backup_path, sizeof app->backup_path, "%s", options->backup_path);
    app->canvas_w = 1024;
    app->canvas_h = 768;
    history_init(&app->history, 0);
    app->trash = trash_file;
    app->audio = af_new();
    if (!app->audio) return 0;

    MtkMarks marks = {0};
    if (options->file) {
        const char *err = NULL;
        int was_midi = 0;
        if (!mtk_open_any(options->file, &app->song, &marks, &was_midi, &err)) {
            fprintf(stderr, "could not open %s: %s\n", options->file, err ? err : "unknown error");
            af_free(app->audio);                               /* (nothing the caller can close: let go of what was made) */
            app->audio = NULL;
            history_free(&app->history);
            return 0;
        }
        snprintf(was_midi ? app->origin : app->path, sizeof app->path, "%s", options->file);
        if (!was_midi) { char dir[1100]; dir_of(options->file, dir, sizeof dir); af_set_base(app->audio, dir); }          /* its audio is relative to its folder */
    } else {
        demo_song(&app->song);
    }
    set_title(app, app->path);
    apply_marks(app, &marks);
    app->snap = app->quant = (NoteValue){16, 0, 0};
    app->strength = 50;
    app->typing_octave = 4;
    app->typing_velocity = 100;
    for (int i = 0; i < 128; i++) app->typing_pitch[i] = -1;
    app->last_start = -1;
    app->new_velocity = 100;
    app->click_beep = 1;
    app->click_midi = 1;                                    /* until the platform offers a beep, the click is the MIDI one */
    click_settings_init(&app->click);
    app->beep_accent_hz = 1500;
    app->beep_normal_hz = 1000;
    app->dont_quantize = 0;

    const char *want_out = options->midi_match ? options->midi_match : app->prefs.midi_out[0] ? app->prefs.midi_out : NULL;
    const char *want_in = options->midi_in_match ? options->midi_in_match : app->prefs.midi_in[0] ? app->prefs.midi_in : NULL;
    if (want_out) snprintf(app->out_name, sizeof app->out_name, "%s", want_out);
    if (want_in) snprintf(app->in_name, sizeof app->in_name, "%s", want_in);
    if (options->open_midi) {
        app->midi = want_out ? midiout_open_port(want_out) : midiout_open_virtual("Trak92");
        if (!app->midi && want_out && !options->midi_match) {            /* a remembered output that is not there now: the virtual port */
            app->out_name[0] = 0;
            app->midi = midiout_open_virtual("Trak92");
        }
        if (!app->midi) {
            if (options->midi_match && midiout_last_error() == 0)
                fprintf(stderr, "MIDI unavailable: no destination matching \"%s\"; playing silently\n",
                        options->midi_match);
            else
                fprintf(stderr, "MIDI unavailable (MIDI error %d); playing silently\n", midiout_last_error());
        }
    }
    player_init(&app->player, midiout_sink, app->midi);

    inbox_init(&app->inbox);
    inbox_init(&app->sync_inbox);
    clocksync_init(&app->clk, 480);
    snprintf(app->sync_name, sizeof app->sync_name, "%s", app->prefs.midi_sync);
    if (options->open_midi) {
        app->midi_in = want_in ? midiin_open_port(want_in, &app->inbox) : midiin_open_virtual("Trak92 in", &app->inbox);
        if (!app->midi_in && want_in && !options->midi_in_match) {
            app->in_name[0] = 0;
            app->midi_in = midiin_open_virtual("Trak92 in", &app->inbox);
        }
        if (!app->midi_in) {
            if (options->midi_in_match && midiin_last_error() == 0)
                fprintf(stderr, "MIDI input unavailable: no source matching \"%s\"; recording needs it\n",
                        options->midi_in_match);
            else
                fprintf(stderr, "MIDI input unavailable (MIDI error %d); recording needs it\n",
                        midiin_last_error());
        } else if (app->midi) {
            atomic_init(&app->thru_out, app->midi);
            midiin_set_thru(app->midi_in, thru_send, app);    /* hear what you play */
        }
    }

    MenuBar *mb = &app->menubar;
    menubar_init(mb);

    Menu *file = menubar_add(mb, "File");
    menu_add(file, "New", "Cmd N", A_NEW);
    menu_add(file, "Open...", "Cmd O", A_OPEN);
    menu_add_separator(file);
    menu_add(file, "Save", "Cmd S", A_SAVE);
    menu_add(file, "Save As...", "Shift Cmd S", A_SAVE_AS);
    menu_add(file, "Export MIDI File...", "", A_EXPORT_MIDI);
    menu_add(file, "Export MIDI File (One Track)...", "", A_EXPORT0);
    menu_add(file, "Export Audio Mix...", "", A_EXPORT_AUDIO);
    menu_add(file, "Export Audio Mix Between Locators...", "", A_EXPORT_AUDIO_LOCATORS);
    menu_add(file, "Import MIDI File...", "", A_MERGE);
    menu_add(file, "Import Audio...", "", A_IMPORT_AUDIO);
    menu_add(file, "Clean Up Audio Folder...", "", A_CLEAN_AUDIO);
    menu_add(file, "Revert", "", A_REVERT);
    menu_add_separator(file);
    /* Quit, and the recent files before it, are put back by sync_recent_menu: the list changes while it runs. */

    Menu *edit = menubar_add(mb, "Edit");
    menu_add(edit, "Undo", "Cmd Z", A_UNDO);
    menu_add(edit, "Redo", "Shift Cmd Z", A_REDO);
    menu_add_separator(edit);
    menu_add(edit, "Cut", "Cmd X", A_CUT);
    menu_add(edit, "Copy", "Cmd C", A_COPY);
    menu_add(edit, "Paste", "Cmd V", A_PASTE);
    menu_add(edit, "Select All", "Cmd A", A_SELECT_ALL);

    Menu *view = menubar_add(mb, "View");
    menu_add(view, "Key Edit", "", A_KEY_EDIT);
    menu_add(view, "Drum Edit", "Cmd D", A_DRUM_EDIT);
    menu_add(view, "List Edit", "Cmd L", A_LIST_EDIT);
    menu_add(view, "Master Track", "Cmd M", A_MASTER);
    menu_add(view, "Mixer", "X", A_MIXER);
    menu_add(view, "Inspector", "", A_INSPECTOR);
    menu_add_separator(view);
    menu_add(view, "Add Tempo Change...", "", A_TEMPO_ADD);               /* the Master Track's: they were in Transport, which is full now */
    menu_add(view, "Add Signature Change...", "", A_SIG_ADD);
    menu_add(view, "Edit Change...", "", A_MASTER_EDIT);
    menu_add(view, "Delete Change", "", A_MASTER_DELETE);
    menu_add_separator(view);
    menu_add(view, "Zoom In", "Cmd +", A_ZOOM_IN);
    menu_add(view, "Zoom Out", "Cmd -", A_ZOOM_OUT);
    menu_add(view, "Zoom to Fit", "", A_ZOOM_FIT);
    menu_add(view, "Track Info", "", A_TRACK_INFO);
    menu_add(view, "Global Lanes", "", A_TEMPO_LANE);
    menu_add(view, "Tool Palette", "", A_TOOL_MENU);                          /* T: the tools, at the pointer */
    menu_add(view, "Show Automation", "", A_AUTO_VIEW);                       /* audio tracks show an envelope over their regions: click to add a point */
    menu_add(view, "Taller Tracks", "Shift Cmd +", A_TALLER);
    menu_add(view, "Shorter Tracks", "Shift Cmd -", A_SHORTER);

    Menu *opt = menubar_add(mb, "Options");
    menu_add(opt, "Record: New Part", "", A_MODE_NEW);
    menu_add(opt, "Record: Overdub", "", A_MODE_MERGE);
    menu_add(opt, "Record: Replace", "", A_MODE_REPLACE);
    menu_add_separator(opt);
    menu_add(opt, "Record Arm", "R", A_ARM);
    menu_add(opt, "Multirecord", "", A_MULTIRECORD);
    menu_add(opt, "Metronome", "M", A_METRO);
    menu_add(opt, "Metronome...", "", A_METRONOME_DIALOG);
    menu_add(opt, "Click: Beep", "", A_CLICK_BEEP);
    menu_add(opt, "Click: MIDI Note", "", A_CLICK_MIDI);
    menu_add(opt, "Beep Pitch...", "", A_BEEP_PITCH);
    menu_add(opt, "Normalise Audio Export", "", A_EXPORT_NORMALISE);
    menu_add_separator(opt);
    menu_add(opt, "Hover Help", "", A_TIPS);
    menu_add_separator(opt);
    menu_add(opt, "SMPTE: 24 fps", "", A_FPS24);
    menu_add(opt, "SMPTE: 25 fps", "", A_FPS25);
    menu_add(opt, "SMPTE: 30 fps", "", A_FPS30);
    menu_add_separator(opt);
    menu_add(opt, "Zoom 1x", "Cmd 1", A_ZOOM1);
    menu_add(opt, "Zoom 2x", "Cmd 2", A_ZOOM2);
    menu_add(opt, "Zoom 3x", "Cmd 3", A_ZOOM3);
    menu_add_separator(opt);
    menu_add(opt, "Preferences...", "", A_PREFS);
    menu_add(opt, "Keyboard Shortcuts...", "", A_KEYS_DIALOG);

    Menu *tr = menubar_add(mb, "Transport");
    menu_add(tr, "Cycle", "C", A_CYCLE);
    menu_add(tr, "Punch In", "I", A_PUNCH_IN);
    menu_add(tr, "Punch Out", "O", A_PUNCH_OUT);
    menu_add(tr, "Set Left Locator", "[", A_SET_LEFT);
    menu_add(tr, "Set Right Locator", "]", A_SET_RIGHT);
    menu_add(tr, "Go to Left Locator", "", A_GOTO_LEFT);
    menu_add(tr, "Go to Right Locator", "", A_GOTO_RIGHT);
    menu_add(tr, "Set Song Start", "", A_SONG_START);                         /* where Stop and Go to Start return to */
    menu_add(tr, "Set Song End", "", A_SONG_END);                             /* where playing stops, and what an audio export covers */
    menu_add(tr, "Clear Song Start/End", "", A_SONG_CLEAR);
    menu_add_separator(tr);
    menu_add(tr, "Count-in: Off", "", A_COUNT_OFF);
    menu_add(tr, "Count-in: 1 Bar", "", A_COUNT_1);
    menu_add(tr, "Count-in: 2 Bars", "", A_COUNT_2);
    menu_add(tr, "Count-in: 4 Bars", "", A_COUNT_4);
    menu_add_separator(tr);
    menu_add(tr, "Add Marker...", "", A_MARKER_ADD);
    menu_add(tr, "Rename Marker...", "", A_MARKER_RENAME);
    menu_add(tr, "Delete Marker", "", A_MARKER_DELETE);
    menu_add(tr, "Go to Next Marker", "", A_MARKER_NEXT);
    menu_add(tr, "Go to Previous Marker", "", A_MARKER_PREV);
    menu_add_separator(tr);
    menu_add(tr, "Play from Last Start", "", A_PLAY_LAST_START);
    menu_add(tr, "Play from Selection", "", A_PLAY_SELECTION);

    static const char *const snap_names[NOTE_VALUE_COUNT] = {"1/1", "1/2", "1/4", "1/8", "1/16", "1/32", "1/64"};
    static const char *const quant_names[NOTE_VALUE_COUNT] = {"Value: 1/1", "Value: 1/2", "Value: 1/4", "Value: 1/8",
                                                              "Value: 1/16", "Value: 1/32", "Value: 1/64"};
    Menu *snap = menubar_add(mb, "Snap");
    for (int i = 0; i < NOTE_VALUE_COUNT; i++) menu_add(snap, snap_names[i], "", A_SNAP_DIV0 + i);
    menu_add_separator(snap);
    menu_add(snap, "Triplet", "", A_SNAP_TRIPLET);
    menu_add(snap, "Dotted", "", A_SNAP_DOTTED);
    menu_add_separator(snap);
    menu_add(snap, "Auto (Follows Zoom)", "", A_SNAP_AUTO);
    menu_add_separator(snap);
    menu_add(snap, "Off (Shift: Free Drag)", "", A_SNAP_OFF);

    Menu *quant = menubar_add(mb, "Quantize");
    menu_add(quant, "Over Quantize", "Q", A_OVER_QUANTIZE);
    menu_add(quant, "Note-On Quantize", "W", A_NOTE_ON_QUANTIZE);
    menu_add(quant, "Iterative Quantize", "E", A_ITERATIVE_QUANTIZE);
    menu_add(quant, "Undo Quantize", "", A_UNDO_QUANTIZE);
    menu_add(quant, "Delete Doubles", "", A_DELETE_DOUBLES);
    menu_add(quant, "Quantize Lengths", "", A_QUANTIZE_LENGTHS);
    menu_add(quant, "Fixed Length", "", A_FIXED_LENGTH);
    menu_add_separator(quant);
    for (int i = 0; i < NOTE_VALUE_COUNT; i++) menu_add(quant, quant_names[i], "", A_QUANT_DIV0 + i);
    menu_add(quant, "Triplet", "", A_QUANT_TRIPLET);
    menu_add(quant, "Dotted", "", A_QUANT_DOTTED);
    menu_add_separator(quant);
    menu_add(quant, "Strength: 50%", "", A_STRENGTH_50);
    menu_add(quant, "Strength: 100%", "", A_STRENGTH_100);
    menu_add_separator(quant);
    menu_add(quant, "Edit Quantize...", "", A_EDIT_QUANTIZE);

    Menu *st = menubar_add(mb, "Structure");
    menu_add(st, "New Track", "Cmd T", A_NEW_TRACK);
    menu_add(st, "Duplicate Track", "", A_DUPLICATE_TRACK);
    menu_add(st, "Delete Track", "", A_DELETE_TRACK);
    menu_add(st, "Move Track Up", "", A_TRACK_UP);
    menu_add(st, "Move Track Down", "", A_TRACK_DOWN);
    menu_add(st, "Rename Track...", "", A_RENAME_TRACK);
    menu_add(st, "Track Channel...", "", A_TRACK_CHANNEL);
    menu_add(st, "Track Output...", "", A_TRACK_OUTPUT);
    menu_add(st, "Track Swing...", "", A_TRACK_SWING);
    menu_add(st, "Track Delay...", "", A_TRACK_DELAY);
    menu_add_separator(st);
    menu_add(st, "New Part", "Cmd P", A_NEW_PART);
    menu_add(st, "Rename Part...", "", A_RENAME_PART);
    menu_add(st, "Repeat Parts...", "Cmd K", A_REPEAT);
    menu_add(st, "Split at Song Position", "Cmd B", A_SPLIT);
    menu_add(st, "Glue Parts", "Cmd J", A_GLUE);
    menu_add(st, "Unloop Parts", "", A_UNLOOP);
    menu_add(st, "Mute Parts", "", A_PART_MUTE);
    menu_add(st, "Part Info...", "Cmd I", A_PART_INFO);
    menu_add(st, "Part Position...", "", A_PART_POSITION);
    menu_add(st, "Delete Parts", "Del", A_DELETE_PARTS);
    menu_add_separator(st);
    menu_add(st, "Solo Track", "S", A_SOLO);
    menu_add_separator(st);
    menu_add(st, "Freeze Play Parameters", "", A_FREEZE_PLAY);

    Menu *drums = menubar_add(mb, "Tracks");                  /* its own menu: Structure alone no longer fits the smallest window */
    menu_add(drums, "Drum Track", "", A_DRUM_TRACK);
    menu_add(drums, "Drum Sound...", "", A_DRUM_SOUND);
    menu_add(drums, "Name Sound...", "", A_DRUM_NAME);
    menu_add(drums, "Standard Drum Map", "", A_DRUM_STANDARD);
    menu_add_separator(drums);
    menu_add(drums, "New Folder", "", A_NEW_FOLDER);
    menu_add(drums, "Move Into Folder", "", A_TRACK_INDENT);
    menu_add(drums, "Move Out of Folder", "", A_TRACK_OUTDENT);
    menu_add(drums, "Ungroup Folder", "", A_UNGROUP_FOLDER);
    menu_add_separator(drums);
    menu_add(drums, "Track Duck...", "", A_TRACK_DUCK);
    menu_add(drums, "Crossfade Touching Regions...", "", A_CROSSFADE);
    menu_add(drums, "Commit Swing", "", A_COMMIT_SWING);

    Menu *midi = menubar_add(mb, "MIDI");                    /* the ports, the clock, and the keyboard as an instrument: Options no longer had room */
    menu_add(midi, "Output...", "", A_MIDI_OUTPUT);
    menu_add(midi, "Input...", "", A_MIDI_INPUT);
    menu_add(midi, "Input Filter...", "", A_INPUT_FILTER);
    menu_add(midi, "Logical Edit...", "", A_LOGICAL);
    menu_add(midi, "Clock Out", "", A_CLOCK_OUT);
    menu_add(midi, "Sync Input...", "", A_SYNC_INPUT);
    menu_add(midi, "Sync to Clock", "", A_SYNC_CLOCK);
    menu_add_separator(midi);
    menu_add(midi, "Musical Typing", "", A_TYPING);
    menu_add(midi, "Step Input", "", A_STEP_INPUT);

    Menu *recmode = menubar_add(mb, "Record Mode");          /* not in the bar: the pop-up from the Rec field of the info strip */
    if (recmode) {
        recmode->hidden = 1;
        menu_add(recmode, "New Part", "", A_MODE_NEW);
        menu_add(recmode, "Overdub", "", A_MODE_MERGE);
        menu_add(recmode, "Replace", "", A_MODE_REPLACE);
    }

    Menu *markers = menubar_add(mb, "Markers");              /* not in the bar: the pop-up from a right-click on Arrange's ruler */
    if (markers) {
        markers->hidden = 1;
        menu_add(markers, "Add Marker Here...", "", A_MARKER_ADD);
        menu_add(markers, "Rename Marker...", "", A_MARKER_RENAME);
        menu_add(markers, "Delete Marker", "", A_MARKER_DELETE);
    }

    Menu *tool = menubar_add(mb, "Tool");                    /* not in the bar: the palette that T opens at the pointer */
    if (tool) {
        tool->hidden = 1;
        menu_add_icon(tool, "Pointer", "T", A_TOOL_POINTER, CURSOR_ART_POINTER);          /* with the palette open, the letter picks the tool (see handle_key): T twice goes back to the pointer */
        menu_add_icon(tool, "Pencil", "P", A_TOOL_PENCIL, CURSOR_ART_PENCIL);
        menu_add_icon(tool, "Eraser", "E", A_TOOL_ERASER, CURSOR_ART_ERASER);
        menu_add_icon(tool, "Scissors", "I", A_TOOL_SCISSORS, CURSOR_ART_SCISSORS);
        menu_add_icon(tool, "Trim", "R", A_TOOL_TRIM, CURSOR_ART_TRIM);
        menu_add_icon(tool, "Fade", "A", A_TOOL_FADE, CURSOR_ART_FADE);
        menu_add_icon(tool, "Glue", "G", A_TOOL_GLUE, CURSOR_ART_GLUE);
        menu_add_icon(tool, "Mute", "M", A_TOOL_MUTE, CURSOR_ART_MUTE);
        menu_add_icon(tool, "Zoom", "Y", A_TOOL_ZOOM, CURSOR_ART_ZOOM);
        menu_add_icon(tool, "Brush", "B", A_TOOL_BRUSH, CURSOR_ART_BRUSH);
    }

    Menu *lane = menubar_add(mb, "Lane");                    /* not in the bar: the pop-up from the label of Key Edit's lane */
    if (lane) {
        lane->hidden = 1;
        static char names[4 + LANE_NAMED][24];
        lane_long_name((Lane){LANE_VELOCITY, 0}, names[0], sizeof names[0]);
        lane_long_name((Lane){LANE_BEND, 0}, names[1], sizeof names[1]);
        lane_long_name((Lane){LANE_PRESSURE, 0}, names[2], sizeof names[2]);
        menu_add(lane, names[0], "", A_LANE_VELOCITY);
        menu_add(lane, names[1], "", A_LANE_BEND);
        menu_add(lane, names[2], "", A_LANE_PRESSURE);
        lane_long_name((Lane){LANE_PROGRAM, 0}, names[3], sizeof names[3]);
        menu_add(lane, names[3], "", A_LANE_PROGRAM);
        menu_add_separator(lane);
        for (int i = 0; i < LANE_NAMED; i++) {
            lane_long_name((Lane){LANE_CONTROLLER, LANE_CCS[i]}, names[4 + i], sizeof names[4 + i]);
            menu_add(lane, names[4 + i], "", A_LANE_CC0 + i);
        }
        menu_add(lane, "Other Controller...", "", A_LANE_OTHER);
    }

    Menu *lshow = menubar_add(mb, "List Show");              /* the pop-ups of List Edit */
    if (lshow) {
        lshow->hidden = 1;
        static const char *const kinds[6] = {"Notes", "Controllers", "Pitch Bend", "Pressure", "Program Change", "Other"};
        for (int i = 0; i < 6; i++) menu_add(lshow, kinds[i], "", A_LIST_SHOW0 + i);
    }
    Menu *linsert = menubar_add(mb, "List Insert");
    if (linsert) {
        linsert->hidden = 1;
        static const char *const kinds[4] = {"Controller", "Pitch Bend", "Channel Pressure", "Program Change"};
        for (int i = 0; i < 4; i++) menu_add(linsert, kinds[i], "", A_LIST_INSERT0 + i);
    }

    Menu *combo = menubar_add(mb, "Combo");                  /* the drop-down lists of the Track Info pane; its items are made when it is opened */
    if (combo) combo->hidden = 1;

    Menu *about = menubar_add(mb, "");                       /* an empty title is the diamond menu: drawn first, whatever its place in this list */
    menu_add(about, "About Trak92...", "", A_ABOUT);
    menu_add(about, "User Manual", "", A_MANUAL);

    sync_recent_menu(app);
    sync_shortcut_text(app);
    app->tips.enabled = app->prefs.tips != 0;
    if (app->prefs.remember_zoom && app->prefs.arrange_zoom > 0)
        arrange_restore_zoom(&app->arrange, app->prefs.arrange_zoom);
    app->last_autosave = clock_now();
    return 1;
}

static void stop(App *app, int rewind);
static void finish_recording(App *app, double end_position);
static int freeze_scope_has_params(const App *app);
static void freeze_play(App *app);
static void part_info(App *app);
static void part_position(App *app);
static void apply_part_position(App *app, char text[PROMPT_MAX_FIELDS][PROMPT_TEXT]);
static void apply_part_filter(App *app, const PartFilter *filter);

static void typing_release_all(App *app);
static void toggle_mute(App *app, int track);
static void toggle_solo(App *app, int track);
static void ask_logical(App *app, int op);
static void apply_logical(App *app, char text[][PROMPT_TEXT]);
static int edit_loop_on(const App *app);
static void audio_drop(App *app);
static void audio_refresh(App *app);
static void audio_sync(App *app);
static void set_clip_gain(App *app, int tenths);
static void auto_edit(App *app, int track);
static void tool_erase(App *app, int track, int part, int first);
static void tool_glue(App *app, int track, int part);
static void tool_mute(App *app, int track, int part);
static void brush_part(App *app, int track, int start, int length);
static void tool_split(App *app, int track, int part, int tick);
static void fade_edit(App *app, int track, int part, int us, int flags);
static int song_has_audio_regions(const Song *s);
static void structure_changed(App *app);
static void touch_finish_all(App *app, int end_tick);
static void touch_write_begin(App *app);
typedef struct { int track, start, length; int64_t offset_us; char name[96]; } AudioTakeResult;        /* what a finished audio take becomes: a region on its track */
static int audio_record_collect(App *app, AudioTakeResult *out, int *dropped_ms);
static int audio_take_apply(App *app, const AudioTakeResult *r);
static void end_edit(App *app, int changed);

void app_close(App *app) {
    app_preview_stop(app);
    audio_drop(app);                                   /* (the engine's plan points into the files that are about to close) */
    af_free(app->audio);                               /* (a song with no project folder yet has a temporary one, removed here) */
    app->audio = NULL;
    typing_release_all(app);
    app_save_prefs(app);
    stop(app, 0);                                      /* a take in progress is kept, not lost */
    player_free(&app->player);
    wm_free(&app->wm);
    arrange_free(&app->arrange);
    midiin_close(app->midi_in);                        /* before the inbox and the output go away */
    app->midi_in = NULL;
    midiin_close(app->sync_in);
    app->sync_in = NULL;
    for (int i = 0; i < app->ninports; i++) midiin_close(app->inports[i].in);
    app->ninports = 0;
    free(app->capture);
    app->capture = NULL;
    midiout_close(app->midi);
    for (int i = 0; i < app->nports; i++) midiout_close(app->ports[i].out);
    app->nports = 0;
    clip_free(&app->clip);
    free(app->note_clip);
    app->note_clip = NULL;
    history_free(&app->history);
    song_free(&app->song);
    qmem_clear(app);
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
/* -- step input ------------------------------------------------------------------------------------------------------------------- */

static void seek(App *app, double tick);
static int primary_part(const App *app, PartRef *out);

/* Where a step-entered note goes: the front Key Edit's part, else the selected part, else the selected track's part under the song
 * position, else a new bar-long part on the selected track. Call after the undo step is pushed (it can add a part). 0 if there is nowhere. */
/* How far a step is: the Quantize value, or the grid of the Drum Edit in front. */
static int step_size(const App *app) {
    const Panel *top = wm_top(&app->wm);
    if (top && top->kind == PANEL_DRUM) {
        const DrumEdit *d = top->data;
        if (d->step_ticks > 0) return d->step_ticks;
    }
    return app_quantize_ticks(app);
}

static int step_target(App *app, int tick, int *track, int *part) {
    Panel *top = wm_top(&app->wm);
    if (top && top->kind == PANEL_DRUM) {
        const DrumEdit *d = top->data;
        if (d->track >= 0 && d->track < app->song.ntracks && d->part >= 0 && d->part < app->song.tracks[d->track].nparts) {
            *track = d->track; *part = d->part;
            return 1;
        }
    }
    if (top && top->kind == PANEL_KEY) {
        const KeyEdit *k = top->data;
        if (k->track >= 0 && k->track < app->song.ntracks && k->part >= 0 && k->part < app->song.tracks[k->track].nparts) {
            *track = k->track; *part = k->part;
            return 1;
        }
    }
    PartRef ref;
    if (primary_part(app, &ref)) { *track = ref.track; *part = ref.part; return 1; }
    int t = app->arrange.selected;
    if (t < 0 || t >= app->song.ntracks) t = app->song.ntracks > 0 ? 0 : -1;
    if (t < 0) return 0;
    Track *tr = &app->song.tracks[t];
    for (int i = 0; i < tr->nparts; i++)
        if (tick >= tr->parts[i].start && tick < tr->parts[i].start + tr->parts[i].length) { *track = t; *part = i; return 1; }
    BarPos bp;
    song_bar_at(&app->song, tick, &bp);
    if (!track_add_part(tr, bp.bar_start, bp.bar_ticks, "Step")) return 0;
    *track = t;
    *part = tr->nparts - 1;
    return 1;
}

static void step_message(App *app, const InMsg *m) {
    int status = m->b[0] & 0xF0, step = step_size(app);
    int off = status == 0x80 || (status == 0x90 && m->b[2] == 0);
    if (off) {
        if (app->step_held > 0 && --app->step_held == 0) seek(app, app->step_tick + step);     /* the chord is over: on to the next step */
        return;
    }
    if (status != 0x90 || m->len < 3) return;
    if (app->step_held == 0) {                                   /* the first note of a chord decides where it goes, and is one undo step */
        if (!app_push_undo(app)) return;
        app->step_tick = (int)app->player.playhead;
        if (!step_target(app, app->step_tick, &app->step_track, &app->step_part)) { app_drop_undo(app); return; }
    }
    if (app->step_track >= app->song.ntracks || app->step_part >= app->song.tracks[app->step_track].nparts) return;
    Track *tr = &app->song.tracks[app->step_track];
    Part *part = &tr->parts[app->step_part];
    if (app->step_tick < part->start) app->step_tick = part->start;       /* a part elsewhere: the chord goes at its start */
    int rel = app->step_tick - part->start;
    if (rel + step > part->length) {                                      /* past its end: the part grows to the bar that holds the note's end */
        BarPos bp;
        song_bar_at(&app->song, part->start + rel + step - 1, &bp);
        part->length = bp.bar_start + bp.bar_ticks - part->start;
    }
    if (editing_insert_note(part, rel, m->b[1], step, m->b[2] < 1 ? 1 : m->b[2], tr->channel) >= 0) app->step_held++;
}

/* The song was edited while it plays: have the transport carry on with the edited one. Done at most every LIVE_GAP seconds, so that dragging
 * a note is heard as it goes without a new schedule on every pixel; the last change of a drag is always carried over, a moment after. */
#define LIVE_GAP 0.1
static void bend_follow(App *app);
static void sync_update(App *app);
static void configure_player(App *app);
static void live_sync(App *app) {
    if (!app->live_dirty) return;
    if (!app->player.playing) { app->live_dirty = 0; return; }
    if (app->player.pre_roll > 0 && player_counting_in(&app->player)) return;     /* a count-in: wait (not the moment after a start) */
    double now = clock_now();
    if (now - app->live_last < LIVE_GAP) return;
    app->live_dirty = 0;
    app->live_last = now;
    configure_player(app);
    player_resync(&app->player, &app->song);
    audio_refresh(app);
}

static void drain_input(App *app) {
    InMsg m;
    int wants[16], nwants = 0;                                            /* a track takes what comes from its own input, and the computer's keys: with several tracks recording, what any of them takes */
    if (app->recording && app->prefs.multirecord) {
        int tracks[16], n = midi_record_tracks(app, tracks, 16);
        for (int i = 0; i < n; i++) wants[nwants++] = track_source(app, tracks[i]);
    }
    if (nwants == 0) wants[nwants++] = track_source(app, app->arrange.selected);
    while (inbox_pop(&app->inbox, &m)) {
        int taken = 0;
        for (int i = 0; i < nwants; i++) if (wants[i] != SRC_NONE && (m.src == SRC_KEYBOARD || m.src == wants[i])) taken = 1;
        if (!taken) continue;                                                                 /* (a track with no input takes nothing) */
        if (m.src != SRC_KEYBOARD && (app->in_filter.kinds || app->in_filter.ctl[0] || app->in_filter.ctl[1] || app->in_filter.ctl[2] || app->in_filter.ctl[3])) {
            Event e = {0, m.len, {m.b[0], m.b[1], m.b[2]}};
            if (part_filter_blocks(&app->in_filter, &e)) continue;                              /* the input filter: dropped, for the take and for step input */
        }
        if (!app->recording) {
            if (app->step_input && !app->player.playing) step_message(app, &m);
            continue;
        }
        int tick = (int)floor(player_tick_at(&app->player, &app->song, m.time));
        /* During a count-in a note a moment ahead of the beat is kept (it lands on the beat);
         * anything earlier than a beat before the start is just someone warming up. */
        if (app->record_exact) { if (tick < app->record_start) continue; }      /* a punched take starts exactly there */
        else {
            if (tick < app->record_start - app->song.ppqn) continue;
            if (tick < app->record_start) tick = app->record_start;
        }
        capture_push(app, (Event){tick, m.len, {m.b[0], m.b[1], m.b[2]}});
    }
}

/* Tell the transport where the click goes. The beep only counts when the platform provided one. */
static void apply_click(App *app) {
    player_set_click_mode(&app->player, app->click_midi, app->click_beep && app->beep_sink != NULL);
}

void app_set_beep(App *app, SinkFn sink, void (*set_pitches)(void *ud, int accent_hz, int normal_hz), void *ud) {
    app->beep_sink = sink;
    app->beep_pitch = set_pitches;
    app->beep_ud = ud;
    app->beep_failed = 0;
    app->click_midi = 0;                                    /* a beep you can hear without routing anything replaces it */
    player_set_click(&app->player, sink, ud);
    if (set_pitches) set_pitches(ud, app->beep_accent_hz, app->beep_normal_hz);
    apply_click(app);
}

void app_set_audio(App *app, int (*count)(void *ud), const char *(*name)(void *ud, int index), int (*configure)(void *ud, const char *device, const char *input, int frames), void *ud) {
    app->audio_count = count;
    app->audio_name = name;
    app->audio_configure = configure;
    app->audio_ud = ud;
}

void app_set_audio_input_devices(App *app, int (*count)(void *ud), const char *(*name)(void *ud, int index)) {
    app->audio_in_count = count;
    app->audio_in_name = name;
}

void app_beep_failed(App *app) {
    app->beep_failed = 1;
    app->beep_sink = NULL;
    app->click_beep = 0;
    app->click_midi = 1;                                    /* keep a click somewhere: the MIDI one */
    apply_click(app);
}

static void poll_midi(App *app);

void app_update(App *app) {
    audio_sync(app);
    poll_midi(app);
    inports_sync(app, 0);
    update_thru(app);
    sync_update(app);
    drain_input(app);
    if (edit_loop_on(app) != app->edit_loop_seen) app_edit_loop_changed(app);                 /* (an editor with its Loop on was closed) */
    /* While recording, keep going past the end of the song: that is how an empty
     * song gets its first part. */
    player_update(&app->player, &app->song, app->recording);
    if (app->engine && !app->player.playing && audio_engine_playing(app->engine)) audio_engine_stop(app->engine);       /* the song ran out by itself (the player stopped, not the app): so does the audio */
    bend_follow(app);
    live_sync(app);
    /* A take that ends by itself (Punch Out) ends when the song reaches its end; the song carries on. */
    if (app->recording && app->record_end > 0 && app->player.playing && !player_counting_in(&app->player) &&
        player_position(&app->player, &app->song) >= app->record_end) {
        finish_recording(app, app->record_end);
        app->armed = 0;
    }
    if (app->preview_on && !app->mouse_down) app_preview_stop(app);       /* the button went up somewhere we did not see */
    /* A drag held at an edge scrolls its view; the notes or parts follow the pointer. */
    if (app->mouse_down && !wm_modal(&app->wm)) {
        if (app->arrange.drag != DRAG_NONE)
            arrange_autoscroll(&app->arrange, &app->song, app->mouse_x, app->mouse_y);
        else
            wm_autoscroll(&app->wm, app, app->mouse_x, app->mouse_y);
    }
    /* Auto save writes a backup copy of a changed song, never the document itself. */
    if (!app->recording && app->prefs.autosave_minutes >= 2 && app->backup_path[0] && app_dirty(app)) {
        double now = clock_now();
        if (now - app->last_autosave >= app->prefs.autosave_minutes * 60.0) {
            const char *err = NULL;
            MtkMarks marks;
            marks_of(app, &marks);
            if (mtk_save(&app->song, &marks, app->backup_path, &err)) app->last_autosave = now;
        }
    }
}

/* The MIDI lamps: each message that goes out or comes in lights its lamp for a short while, however many follow. */
#define MIDI_LAMP_SECONDS 0.07
static void poll_midi(App *app) {
    double now = clock_now(), lit = app->lamp_seconds > 0 ? app->lamp_seconds : MIDI_LAMP_SECONDS;
    unsigned long out = midiout_count(app->midi), in = midiin_count(app->midi_in);
    for (int i = 0; i < app->ninports; i++) in += midiin_count(app->inports[i].in);
    if (out != app->midi_out_seen) { app->midi_out_seen = out; app->midi_out_until = now + lit; }
    if (in != app->midi_in_seen) { app->midi_in_seen = in; app->midi_in_until = now + lit; }
}
int app_midi_out_lit(const App *app) { return clock_now() < app->midi_out_until; }
int app_midi_in_lit(const App *app) { return clock_now() < app->midi_in_until; }

int app_animating(const App *app) { return app->player.playing || app_midi_out_lit(app) || app_midi_in_lit(app) || arrange_meter_moving(&app->arrange) || mixeredit_moving(wm_find((Wm *)&app->wm, PANEL_MIXER)); }
int app_waiting_for_tip(const App *app) { return tips_waiting(&app->tips, clock_now()); }

static int selection_start(const App *app);
static void typing_set(App *app, int on);
static void open_picker(App *app, int kind, int track);
static int edit_map(App *app, int (*fn)(Song *, const void *), const void *arg);
static int begin_edit(App *app);
static void tell_user(App *app, const char *message);
static void apply_pick(App *app, int row);
static int song_position(const App *app);
static void ask_text(App *app, int kind, const char *title, const char *label, const char *initial, int maxlen, int numeric);

static int marker_at(const App *app);
static int marker_after(const App *app);
static int marker_before(const App *app);

/* -- the Tools palette: each window has its own tool -------------------------------------------------------------------------------------- */

/* Which tools a window has: Arrange all of them; Key Edit the Pointer, Pencil, Eraser, Scissors, Glue, Zoom and Brush; Drum Edit the Pointer, Pencil, Eraser and Brush; any other window only the Pointer. */
static int tool_ok(int kind, int tool) {
    if (tool == TOOL_POINTER) return 1;
    if (kind == 0) return 1;
    if (kind == PANEL_KEY) return tool == TOOL_PENCIL || tool == TOOL_ERASER || tool == TOOL_SCISSORS || tool == TOOL_GLUE || tool == TOOL_ZOOM || tool == TOOL_BRUSH;
    if (kind == PANEL_DRUM) return tool == TOOL_PENCIL || tool == TOOL_ERASER || tool == TOOL_BRUSH;
    return 0;
}

/* The window the palette is for: the one it was opened over, if it is still there, else the one in front (Arrange when there is none): NULL is Arrange. */
static Panel *tool_window(const App *app) {
    if (app->tool_target_set) {
        if (!app->tool_target) return NULL;
        for (int i = 0; i < app->wm.n; i++) if (app->wm.panels[i] == app->tool_target) return app->tool_target;
    }
    return wm_top(&app->wm);
}

/* That window's tool, where it is kept (NULL: a window with none). */
static int *tool_slot(App *app, Panel *w) {
    if (!w) return &app->arrange.tool;
    if (w->kind == PANEL_KEY) return &((KeyEdit *)w->data)->tool;
    if (w->kind == PANEL_DRUM) return &((DrumEdit *)w->data)->tool;
    return NULL;
}

static void sync_menus(App *app) {
    MenuBar *mb = &app->menubar;
    sync_recent_menu(app);                              /* the recent files come and go; Quit stays at the end */
    menubar_set_checked(mb, A_MODE_NEW, app->rec_mode == REC_NEW);
    menubar_set_checked(mb, A_MODE_MERGE, app->rec_mode == REC_MERGE);
    menubar_set_checked(mb, A_MODE_REPLACE, app->rec_mode == REC_REPLACE);
    menubar_set_checked(mb, A_ARM, app->armed);
    menubar_set_checked(mb, A_METRO, app->metronome);
    menubar_set_checked(mb, A_MULTIRECORD, app->prefs.multirecord);
    menubar_set_disabled(mb, A_MULTIRECORD, app->recording);
    menubar_set_checked(mb, A_CLICK_BEEP, app->click_beep && !app->beep_failed);
    menubar_set_checked(mb, A_CLICK_MIDI, app->click_midi);
    menubar_set_checked(mb, A_TIPS, app->tips.enabled);
    menubar_set_checked(mb, A_EXPORT_NORMALISE, app->prefs.export_normalise);
    menubar_set_checked(mb, A_AUTO_VIEW, app->arrange.auto_view);
    {                                                                       /* the palette shows the tool of the window it is for, and only the tools that window has */
        Panel *tw = tool_window(app);
        int *slot = tool_slot(app, tw), kind = tw ? tw->kind : 0;
        for (int k = 0; k < TOOLS; k++) {
            menubar_set_checked(mb, A_TOOL_POINTER + k, (slot ? *slot : TOOL_POINTER) == k);
            menubar_set_disabled(mb, A_TOOL_POINTER + k, !tool_ok(kind, k));
        }
    }
    menubar_set_disabled(mb, A_CLICK_BEEP, app->beep_failed);
    menubar_set_disabled(mb, A_BEEP_PITCH, app->beep_failed);
    menubar_set_checked(mb, A_CYCLE, app->cycle);
    menubar_set_checked(mb, A_PUNCH_IN, app->punch_in);
    menubar_set_checked(mb, A_PUNCH_OUT, app->punch_out);
    menubar_set_disabled(mb, A_FREEZE_PLAY, app->recording || !freeze_scope_has_params(app));
    menubar_set_disabled(mb, A_PUNCH_IN, app->recording);
    menubar_set_disabled(mb, A_PUNCH_OUT, app->recording);
    menubar_set_checked(mb, A_COUNT_OFF, app->precount == 0);
    menubar_set_checked(mb, A_COUNT_1, app->precount == 1);
    menubar_set_checked(mb, A_COUNT_2, app->precount == 2);
    menubar_set_checked(mb, A_COUNT_4, app->precount == 4);
    for (int i = 0; i < NOTE_VALUE_COUNT; i++) {
        menubar_set_checked(mb, A_SNAP_DIV0 + i, app->snap.division == NOTE_DIVISIONS[i]);
        menubar_set_checked(mb, A_QUANT_DIV0 + i, app->quant.division == NOTE_DIVISIONS[i]);
    }
    menubar_set_checked(mb, A_SNAP_TRIPLET, app->snap.triplet);
    menubar_set_checked(mb, A_SNAP_DOTTED, app->snap.dotted);
    menubar_set_checked(mb, A_SNAP_AUTO, app->snap_auto);
    menubar_set_checked(mb, A_SNAP_OFF, app->snap_off);
    menubar_set_checked(mb, A_TYPING, app->typing);
    menubar_set_checked(mb, A_STEP_INPUT, app->step_input);
    menubar_set_checked(mb, A_CLOCK_OUT, app->prefs.clock_out);
    menubar_set_checked(mb, A_SYNC_CLOCK, app->sync_on);
    menubar_set_checked(mb, A_TRACK_INFO, !app->arrange.pane_collapsed);
    menubar_set_checked(mb, A_TEMPO_LANE, app->arrange.tempo_lane);
    Panel *kp = wm_find(&app->wm, PANEL_KEY);
    Lane now = keyedit_lane(wm_top(&app->wm) && wm_top(&app->wm)->kind == PANEL_KEY ? wm_top(&app->wm) : kp);
    Panel *lp = wm_find(&app->wm, PANEL_LIST);
    for (int i = 0; i < 6; i++) menubar_set_checked(mb, A_LIST_SHOW0 + i, !(listedit_hidden(lp) & (1 << i)));      /* ticked: shown */
    menubar_set_checked(mb, A_LANE_VELOCITY, now.kind == LANE_VELOCITY);
    menubar_set_checked(mb, A_LANE_BEND, now.kind == LANE_BEND);
    menubar_set_checked(mb, A_LANE_PRESSURE, now.kind == LANE_PRESSURE);
    menubar_set_checked(mb, A_LANE_PROGRAM, now.kind == LANE_PROGRAM);
    for (int i = 0; i < LANE_NAMED; i++) menubar_set_checked(mb, A_LANE_CC0 + i, now.kind == LANE_CONTROLLER && now.cc == LANE_CCS[i]);
    int named = 0;
    for (int i = 0; i < LANE_NAMED; i++) if (now.cc == LANE_CCS[i]) named = 1;
    menubar_set_checked(mb, A_LANE_OTHER, now.kind == LANE_CONTROLLER && !named);
    menubar_set_checked(mb, A_FPS24, app->prefs.frame_rate == 24);
    menubar_set_checked(mb, A_FPS25, app->prefs.frame_rate != 24 && app->prefs.frame_rate != 30);
    menubar_set_checked(mb, A_FPS30, app->prefs.frame_rate == 30);
    menubar_set_checked(mb, A_QUANT_TRIPLET, app->quant.triplet);
    menubar_set_checked(mb, A_QUANT_DOTTED, app->quant.dotted);
    menubar_set_checked(mb, A_STRENGTH_50, app->strength == 50);
    menubar_set_checked(mb, A_STRENGTH_100, app->strength == 100);
    menubar_set_checked(mb, A_ZOOM1, app->zoom == 1);
    menubar_set_checked(mb, A_ZOOM2, app->zoom == 2);
    menubar_set_checked(mb, A_ZOOM3, app->zoom == 3);
    PartRef refs[ARR_MAX_SEL + 1];
    int nsel = arrange_selection(&app->arrange, &app->song, refs, ARR_MAX_SEL + 1);
    int nloops = 0;
    for (int i = 0; i < nsel; i++) nloops += part_is_looped(&app->song.tracks[refs[i].track].parts[refs[i].part]);
    int tracks = app->song.ntracks, sel = app->arrange.selected;
    Panel *front = wm_top(&app->wm);
    int in_notes = front && front->kind == PANEL_KEY, nnotes_sel = 0;
    if (in_notes) {                                          /* the Edit commands follow the front window */
        const KeyEdit *k = front->data;
        if (k->track < tracks && k->part < app->song.tracks[k->track].nparts) {
            int idx[1];
            nnotes_sel = keyedit_selection(front, &app->song.tracks[k->track].parts[k->part], idx, 1);
        }
    }
    menubar_set_disabled(mb, A_CUT, in_notes ? nnotes_sel == 0 : nsel == 0);
    menubar_set_disabled(mb, A_COPY, in_notes ? nnotes_sel == 0 : nsel == 0);
    menubar_set_disabled(mb, A_PASTE, in_notes ? app->nnote_clip == 0 : app->clip.n == 0);
    menubar_set_disabled(mb, A_SELECT_ALL, in_notes ? 0 : tracks == 0);
    menubar_set_disabled(mb, A_DELETE_PARTS, nsel == 0);
    menubar_set_disabled(mb, A_PART_INFO, nsel == 0 || app->recording);
    menubar_set_disabled(mb, A_PART_POSITION, nsel == 0 || app->recording);
    menubar_set_disabled(mb, A_REPEAT, nsel == 0);
    menubar_set_disabled(mb, A_SPLIT, nsel == 0);
    menubar_set_disabled(mb, A_GLUE, nsel < 2);
    menubar_set_disabled(mb, A_CROSSFADE, nsel < 2 || app->recording);
    menubar_set_disabled(mb, A_UNLOOP, nloops == 0);
    int nmuted = 0;
    for (int i = 0; i < nsel; i++) nmuted += app->song.tracks[refs[i].track].parts[refs[i].part].mute != 0;
    menubar_set_disabled(mb, A_PART_MUTE, nsel == 0);
    menubar_set_checked(mb, A_PART_MUTE, nsel > 0 && nmuted == nsel);
    menubar_set_disabled(mb, A_MARKER_ADD, app->recording || app->nmarkers >= MARKER_MAX);
    menubar_set_disabled(mb, A_MARKER_RENAME, marker_at(app) < 0);
    menubar_set_disabled(mb, A_MARKER_DELETE, marker_at(app) < 0);
    menubar_set_disabled(mb, A_MARKER_NEXT, marker_after(app) < 0);
    menubar_set_disabled(mb, A_MARKER_PREV, marker_before(app) < 0);
    menubar_set_disabled(mb, A_PLAY_LAST_START, app->recording || app->last_start < 0);
    menubar_set_disabled(mb, A_PLAY_SELECTION, app->recording || selection_start(app) < 0);
    menubar_set_disabled(mb, A_ZOOM_IN, in_notes ? !keyedit_can_zoom(front, 1, 0) : !arrange_can_zoom_time(&app->arrange, 1));
    menubar_set_disabled(mb, A_ZOOM_OUT, in_notes ? !keyedit_can_zoom(front, -1, 0) : !arrange_can_zoom_time(&app->arrange, -1));
    menubar_set_disabled(mb, A_TALLER, in_notes ? !keyedit_can_zoom(front, 1, 1) : app->arrange.row_h >= 64);
    menubar_set_disabled(mb, A_SHORTER, in_notes ? !keyedit_can_zoom(front, -1, 1) : app->arrange.row_h <= 16);
    menubar_set_disabled(mb, A_RENAME_PART, nsel == 0);
    menubar_set_disabled(mb, A_DELETE_TRACK, tracks == 0);
    menubar_set_disabled(mb, A_DUPLICATE_TRACK, tracks == 0);
    menubar_set_disabled(mb, A_RENAME_TRACK, tracks == 0);
    menubar_set_disabled(mb, A_TRACK_CHANNEL, tracks == 0);
    menubar_set_disabled(mb, A_TRACK_OUTPUT, tracks == 0 || app->recording);
    menubar_set_disabled(mb, A_TRACK_SWING, tracks == 0 || app->recording);
    menubar_set_disabled(mb, A_IMPORT_AUDIO, app->recording);
    menubar_set_disabled(mb, A_CLEAN_AUDIO, app->recording || !app->audio || af_in_session(app->audio) || !af_base(app->audio)[0]);       /* a project only: an untitled song has a temporary folder that goes by itself */
    menubar_set_disabled(mb, A_EXPORT_AUDIO, app->recording || !song_has_audio_regions(&app->song));
    menubar_set_disabled(mb, A_EXPORT_AUDIO_LOCATORS, app->recording || !song_has_audio_regions(&app->song) || app->right_loc <= app->left_loc);
    menubar_set_disabled(mb, A_COMMIT_SWING, tracks == 0 || app->recording || app->arrange.selected < 0 || app->arrange.selected >= tracks || !swing_active(&app->song.tracks[app->arrange.selected]));
    menubar_set_disabled(mb, A_TRACK_DELAY, tracks == 0 || app->recording);
    menubar_set_disabled(mb, A_TRACK_DUCK, tracks == 0 || app->recording || (app->arrange.selected >= 0 && app->arrange.selected < tracks && app->song.tracks[app->arrange.selected].folder));
    menubar_set_disabled(mb, A_MIDI_OUTPUT, app->recording);
    menubar_set_disabled(mb, A_MIDI_INPUT, app->recording);
    menubar_set_disabled(mb, A_INPUT_FILTER, app->recording);
    menubar_set_disabled(mb, A_LOGICAL, app->recording);
    menubar_set_disabled(mb, A_TRACK_UP, tracks == 0 || sel <= 0);
    menubar_set_disabled(mb, A_TRACK_DOWN, tracks == 0 || sel >= tracks - 1);
    menubar_set_disabled(mb, A_NEW_PART, tracks == 0);
    menubar_set_disabled(mb, A_SOLO, tracks == 0);
    menubar_set_disabled(mb, A_REVERT, app->path[0] == 0 || !app_dirty(app));
    menubar_set_checked(mb, A_SOLO, sel >= 0 && sel < tracks && app->song.tracks[sel].solo);
    int drum_track = front && front->kind == PANEL_DRUM ? ((const DrumEdit *)front->data)->track : sel;
    int drum_ok = drum_track >= 0 && drum_track < tracks;
    int sound_ok = front && front->kind == PANEL_DRUM && drum_ok && app->song.tracks[drum_track].drum &&
                   drumedit_selected_pitch(app, front) >= 0;
    menubar_set_disabled(mb, A_DRUM_TRACK, !drum_ok);
    menubar_set_checked(mb, A_DRUM_TRACK, drum_ok && app->song.tracks[drum_track].drum);
    menubar_set_disabled(mb, A_DRUM_SOUND, !sound_ok);
    menubar_set_disabled(mb, A_DRUM_NAME, !sound_ok);
    menubar_set_disabled(mb, A_DRUM_STANDARD, tracks == 0);
    int change_sel = front && front->kind == PANEL_MASTER ? masteredit_selected(front, app, NULL) : -1;
    menubar_set_disabled(mb, A_TEMPO_ADD, app->recording);
    menubar_set_disabled(mb, A_SIG_ADD, app->recording);
    menubar_set_disabled(mb, A_MASTER_EDIT, change_sel < 0 || app->recording);
    menubar_set_disabled(mb, A_MASTER_DELETE, change_sel < 1 || app->recording);        /* the first of each kind is the song's own start */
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
    tips_begin(&app->tips);                                 /* the regions are registered again as things are drawn */
    app->wm.tips = &app->tips;

    const char *sync_text = !app->sync_on ? NULL : app->sync_following ? "Clock: following" : app->sync_armed ? "Clock: waiting" : "Clock: press Play";
    char typing_text[32];
    snprintf(typing_text, sizeof typing_text, "Keys C%d v%d", app->typing_octave, app->typing_velocity);
    char time_text[16];
    app_smpte_text(app, app->player.playhead, time_text, sizeof time_text);
    char snap_label[12], quant_label[12];
    if (app->snap_off) snprintf(snap_label, sizeof snap_label, "Off");
    else if (app->snap_auto) snprintf(snap_label, sizeof snap_label, "Auto");
    else note_value_name(app->snap, snap_label, sizeof snap_label);
    note_value_name(app->quant, quant_label, sizeof quant_label);
    ArrangeView view = {
        .snap = snap_label, .quant = quant_label,
        .song = &app->song, .title = app->title, .playhead = app->player.playhead,
        .playing = app->player.playing, .armed = app->armed, .recording = app->recording, .multirecord = app->prefs.multirecord,
        .metronome = app->metronome, .rec_mode = app->rec_mode,
        .counting_in = player_counting_in(&app->player), .cycle = app->cycle,
        .punch_in = app->punch_in, .punch_out = app->punch_out,
        .punch_wait = app->recording && app->record_exact && app->player.playhead < app->record_start,
        .typing_text = app->typing ? typing_text : NULL, .sync_text = sync_text, .sync_bpm = app->sync_following ? clocksync_bpm(&app->clk) : 0, .time_text = time_text, .midi_in_lit = app_midi_in_lit(app), .midi_out_lit = app_midi_out_lit(app),
        .left = app->left_loc, .right = app->right_loc, .song_start = app->song_start, .song_end = app->song_end, .snap_ticks = app_grid_for_zoom(app, app->arrange.px_per_tick), .snap_off = app->snap_off, .meter_track = -1, .rec_audio_start = app->natake ? (app->arec_from > app->arec_start ? app->arec_from : app->arec_start) : -1, .rec_audio_n = app->natake, .audio = app->audio, .drop_tick = -1, .drop_track = -1,
        .cue = app->cue, .ncue = CUE_POINTS, .markers = app->markers, .nmarkers = app->nmarkers, .tips = &app->tips,
        .tempo_edit = app->editing_tempo ? app->tempo_buf : NULL,
        .capture = app->capture, .ncapture = app->ncapture,
        .active = app->wm.n == 0,
    };
    memset(app->meter_peak, 0, sizeof app->meter_peak);
    if (app->engine)                                                                                        /* every audio track's output since the last draw, asked of the engine once (asking resets it) for whoever draws a meter */
        for (int t = 0; t < app->song.ntracks && t < AUDIO_METERS; t++)
            if (app->song.tracks[t].audio) audio_engine_meter(app->engine, t, &app->meter_peak[t][0], &app->meter_peak[t][1]);
    if (app->engine && app->arrange.selected >= 0 && app->arrange.selected < app->song.ntracks && app->song.tracks[app->arrange.selected].audio) {
        int sel = app->arrange.selected;
        const Track *st = &app->song.tracks[sel];
        view.meter_l = sel < AUDIO_METERS ? app->meter_peak[sel][0] : 0.0f;                                  /* what the selected audio track has put out since the last draw */
        view.meter_r = sel < AUDIO_METERS ? app->meter_peak[sel][1] : 0.0f;
        view.meter_track = sel;
        int inputs = audio_engine_inputs(app->engine);
        float in[2] = {0, 0};
        int ch = st->audio_in > 0 && st->audio_in < 255 ? st->audio_in - 1 : 0, first = st->audio_mono ? ch : 2 * ch, count = st->audio_mono ? 1 : 2;
        for (int c = 0; c < count && first + c < inputs && strcmp(st->input, PORT_NONE) != 0; c++) audio_engine_input_peak(app->engine, first + c, &in[c]);
        if (!app->audio_mon[sel] && (!app->player.playing || app->natake > 0) && inputs > 0 && strcmp(st->input, PORT_NONE) != 0) {  /* not heard through it and nothing playing: the level coming in, to set a recording level by */
            view.meter_l = in[0];
            view.meter_r = count == 2 ? in[1] : in[0];
        }
    }
    if (app->drop_hover && !wm_covers(&app->wm, app->drop_x, app->drop_y)) {         /* a file on its way in: where it would start, and on which track */
        int track, tick;
        if (arrange_drop_at(&app->arrange, &app->song, app->drop_x, app->drop_y, &track, &tick) && tick >= 0) {
            view.drop_tick = tick;
            view.drop_track = track >= 0 && track < app->song.ntracks && app->song.tracks[track].audio ? track : -1;
            if (app->drop_seconds > 0.0) {                                                  /* the file is known: the region it would make, outlined */
                view.drop_len = (int)ceil(song_tick_at(&app->song, song_seconds_at(&app->song, tick) + app->drop_seconds) - 1e-9) - tick;
                if (view.drop_len < 1) view.drop_len = 1;
                view.drop_name = base_name(app->drop_path);
            }
        }
    }
    Rect screen = rect_make(0, MENU_BAR_H, fb->w, fb->h - MENU_BAR_H);
    arrange_draw(&app->arrange, fb, screen, &view, app->mouse_x);
    wm_draw(&app->wm, app, fb, screen);
    menubar_draw_bar(&app->menubar, fb, fb->w);
    /* Last: a pull-down hangs over the window below it. */
    menubar_draw_drop(&app->menubar, fb, app->mouse_x, app->mouse_y);
    if (app->menubar.open >= 0 || wm_modal(&app->wm)) tips_block(&app->tips, rect_make(0, 0, fb->w, fb->h));   /* none while a menu is down or a dialog is up */
    tips_draw(&app->tips, fb, clock_now(), rect_make(0, MENU_BAR_H, fb->w, fb->h - MENU_BAR_H));
}

/* -- transport ------------------------------------------------------------ */

static void select_record_track(App *app) {
    if (app->song.ntracks && app->arrange.selected >= app->song.ntracks)
        app->arrange.selected = app->song.ntracks - 1;
    int t = app->arrange.selected;
    if (t >= 0 && t < app->song.ntracks && app->song.tracks[t].folder) {        /* a take goes into a track: the first one inside the folder */
        int end = arr_subtree_end(&app->song, t);
        for (int i = t + 1; i < end; i++) if (!app->song.tracks[i].folder) { app->arrange.selected = i; break; }
    }
}

/* A take from where the song starts playing (or from the loop start, going round a loop). With Punch Out it ends by
 * itself at the right locator, unless it is going round a loop. */
static void begin_recording(App *app) {
    app->recording = 1;
    app->ncapture = 0;
    app->record_exact = 0;
    /* Going round a loop, a take covers the whole loop however far in it began. */
    app->record_loop_end = app->player.looping ? app->player.loop_end : 0;
    app->record_start = app->player.looping ? app->player.loop_start : app->player.start_tick;
    app->record_end = app->punch_out && !app->player.looping && app->right_loc > app->record_start ? app->right_loc : 0;
    select_record_track(app);
}

/* A punched take: it is exactly [start, end] (end 0: until stopped or punched out). It may begin in the future, with the
 * song playing up to it; what is played before `start` is not recorded. */
static void begin_punch(App *app, int start, int end) {
    app->recording = 1;
    app->ncapture = 0;
    app->record_exact = 1;
    app->record_loop_end = 0;
    app->record_start = start;
    app->record_end = end > start ? end : 0;
    select_record_track(app);
}

/* Turn the captured MIDI into a take and put it where the record mode says. */
static void finish_recording(App *app, double end_position) {
    if (!app->recording) return;
    app->recording = 0;
    AudioTakeResult results[AUDIO_REC_SLOTS];                                     /* the audio takes first: their files are closed (what was recorded is in them whatever else happens) */
    int dropped_ms = 0, naudio = app->natake > 0 ? audio_record_collect(app, results, &dropped_ms) : 0;

    int exact = app->record_exact, end = app->record_end > 0 && end_position > app->record_end ? app->record_end : (int)end_position;
    app->record_exact = 0;
    int ranged = exact || app->record_end > 0;
    app->record_end = 0;
    /* The MIDI goes to the selected track if it is a MIDI one (an audio track is recorded from its file), or with Multirecord to every armed MIDI track, each taking what was played on its channel. */
    Take takes[16];
    int take_track[16], ntakes = 0, targets[16], ntargets = midi_record_tracks(app, targets, 16);
    for (int k = 0; k < ntargets && !(exact && end_position < app->record_start); k++) {          /* (stopped before the punch in: no take at all) */
        const Event *messages = app->capture;
        int count = app->ncapture;
        Event *mine = NULL;
        if (ntargets > 1) {                                                       /* what the other tracks' channels carry is theirs */
            mine = malloc((size_t)(app->ncapture > 0 ? app->ncapture : 1) * sizeof *mine);
            if (!mine) continue;
            count = 0;
            for (int i = 0; i < app->ncapture; i++)
                if ((app->capture[i].b[0] & 0xF0) == 0xF0 || (app->capture[i].b[0] & 0x0F) == app->song.tracks[targets[k]].channel) mine[count++] = app->capture[i];
            messages = mine;
        }
        Take take;
        int built = ranged && !app->record_loop_end
                        ? recording_build_range(messages, count, app->record_start, end, &take)
                        : recording_build_loop(messages, count, app->record_start, app->record_loop_end, &take);
        free(mine);
        if (built) {
            if (take.nnotes == 0 && take.nevents == 0 && app->rec_mode != REC_REPLACE) take_free(&take);        /* (an empty take still means something in replace mode: it erases) */
            else { takes[ntakes] = take; take_track[ntakes++] = targets[k]; }
        }
    }
    int have_midi = ntakes > 0;
    app->ncapture = 0;
    if (!have_midi && naudio == 0) {
        if (dropped_ms > 0) { char m[200]; snprintf(m, sizeof m, "The disk could not keep up while recording: about %d ms of the take is missing from the file.", dropped_ms); tell_user(app, m); }
        return;
    }

    /* One undo step for the whole take, whatever it holds: the MIDI part and the audio regions. */
    if (have_midi && app->song.ntracks == 0 && !song_add_track(&app->song, "Track 1", 0)) { for (int k = 0; k < ntakes; k++) take_free(&takes[k]); have_midi = 0; ntakes = 0; if (naudio == 0) return; }
    int changed = 0;
    if (history_push(&app->history, &app->song)) {
        for (int k = 0; k < ntakes; k++) {
            int index = take_track[k];
            if (index >= app->song.ntracks) index = app->song.ntracks - 1;
            if (index < 0) index = 0;
            int end_tick = app->record_loop_end ? app->record_loop_end : end;
            if (end_tick < app->record_start + 1) end_tick = app->record_start + 1;
            int oom;
            Part *part = overdub_apply(&app->song.tracks[index], app->record_start, &takes[k], app->rec_mode, end_tick, "Rec", &oom);
            if (part) {
                changed = 1;
                if (app->record_loop_end) {                                          /* a take recorded round a loop is as long as the loop */
                    int covers = app->record_loop_end - part->start;
                    if (part->length < covers) part->length = covers;
                }
            }
        }
        int last = -1;
        for (int i = 0; i < naudio; i++) if (audio_take_apply(app, &results[i])) { changed = 1; last = i; }
        if (last >= 0) {                                                             /* the take is what is selected, as a recorded part is */
            const Track *lt = &app->song.tracks[results[last].track];
            for (int j = 0; j < lt->nparts; j++)
                if (lt->parts[j].start == results[last].start && strcmp(lt->parts[j].file, results[last].name) == 0) arrange_select(&app->arrange, &(PartRef){results[last].track, j}, 1);
        }
        if (!changed) history_drop_last(&app->history);                              /* nothing changed: nothing to undo */
        else if (naudio > 0) structure_changed(app);
    }
    for (int k = 0; k < ntakes; k++) take_free(&takes[k]);
    if (dropped_ms > 0) {
        char message[200];
        snprintf(message, sizeof message, "The disk could not keep up while recording: about %d ms of the take is missing from the file.", dropped_ms);
        tell_user(app, message);
    }
}

/* The loop the transport goes round: a Key Edit's Loop button (that part's own range, the topmost such window: 2), else the cycle between the locators when it is on (1). 0: no loop. The song's cycle setting and the
 * locators are never changed by the editor's loop. */
static int loop_bounds(const App *app, int *left, int *right) {
    for (int i = app->wm.n - 1; i >= 0; i--) {
        const Panel *p = app->wm.panels[i];
        if (p->kind != PANEL_KEY || !p->data) continue;
        const KeyEdit *k = p->data;
        if (!k->loop || k->track < 0 || k->track >= app->song.ntracks || k->part < 0 || k->part >= app->song.tracks[k->track].nparts) continue;
        const Part *part = &app->song.tracks[k->track].parts[k->part];
        *left = part->start;
        *right = part_end(part);
        return 2;
    }
    *left = app->left_loc;
    *right = app->right_loc;
    return app->cycle;
}

static int edit_loop_on(const App *app) {
    for (int i = 0; i < app->wm.n; i++) if (app->wm.panels[i]->kind == PANEL_KEY && app->wm.panels[i]->data && ((const KeyEdit *)app->wm.panels[i]->data)->loop) return 1;
    return 0;
}

void app_edit_loop_changed(App *app) {
    app->edit_loop_seen = edit_loop_on(app);
    if (app->player.playing && !app->recording) { app->live_dirty = 1; app->live_last = 0; }        /* it goes round the new loop (or no loop) from where it is */
}

/* What the transport needs to know before it plays or carries on: the click, the loop, the clock, where each track goes and how late it sounds. */
static void configure_player(App *app) {
    app->player.metronome = app->metronome;
    app->player.click = app->click;
    int left, right;
    app->player.cycle = loop_bounds(app, &left, &right) != 0;
    app->player.loop_start = left;
    app->player.loop_end = right;
    app->player.song_start = app->song_start;
    app->player.song_end = app->song_end;
    app->player.clock = app->prefs.clock_out != 0;
    build_routes(app);
    build_latencies(app);
}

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

static int song_has_audio_regions(const Song *s) {                   /* an audio region exists (a track alone makes no sound) */
    for (int t = 0; t < s->ntracks; t++) if (s->tracks[t].audio) for (int j = 0; j < s->tracks[t].nparts; j++) if (s->tracks[t].parts[j].file[0]) return 1;
    return 0;
}

static int song_has_audio(const Song *s) {
    for (int t = 0; t < s->ntracks; t++) if (s->tracks[t].audio) return 1;
    return 0;
}

/* Take the plan (and so every pointer into an audio file) away from the engine and stop it: before a file can be closed. */
static void audio_drop(App *app) {
    app->audio_plan_ok = 0;                                        /* (so the next update builds one again, if there is something to build it from) */
    if (!app->engine) return;
    audio_engine_stop(app->engine);
    audio_engine_set_plan(app->engine, NULL);
}

/* Play the audio tracks from the song position the player started at, to sound when the song does (after any count-in); in a loop if the player is. */
static void audio_play_from(App *app, double tick, double at_time) {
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
static void audio_sync(App *app) {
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
static void audio_refresh(App *app) {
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
static int audio_record_open(App *app, int from_tick, int to_tick) {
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
static int audio_record_collect(App *app, AudioTakeResult *out, int *dropped_ms) {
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
static int audio_take_apply(App *app, const AudioTakeResult *r) {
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

static void play(App *app) {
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

static void stop(App *app, int rewind) {
    app->live_dirty = 0;
    double position = app->player.playing ? player_position(&app->player, &app->song) : app->player.playhead;
    if (app->player.playing) app->last_stop = (int)position;      /* keypad 9 goes back here */
    touch_finish_all(app, (int)position);                         /* automation being written ends where the song does (while it still plays: the plan follows) */
    player_stop(&app->player, &app->song, rewind);
    if (app->engine) audio_engine_stop(app->engine);
    finish_recording(app, position);
}

/* Jump to a position; if the song is playing it carries on from there. */
static void seek(App *app, double tick) {
    int was_playing = app->player.playing;
    if (was_playing) stop(app, 0);
    app->player.playhead = tick < 0 ? 0 : tick;
    if (was_playing) play(app);
}

void app_seek(App *app, double tick) { if (!app->recording) seek(app, tick); }

/* Play from a given place, whether or not the song is going now (a song that is playing is stopped first and restarted there). */
static void play_from(App *app, int tick) {
    if (app->recording || tick < 0) return;
    if (app->player.playing) stop(app, 0);
    app->player.playhead = tick;
    play(app);
}

/* -- choosing outputs and inputs ---------------------------------------------------------------------------------------- */

enum { PICK_NONE = 0, PICK_OUTPUT, PICK_INPUT, PICK_TRACK, PICK_SYNC, PICK_TRACK_IN, PICK_CHANNEL, PICK_SWING_GRID, PICK_TRACK_TYPE, PICK_TRACK_MONITOR, PICK_TRACK_AUTO, PICK_AUTO_PARAM, PICK_LOGICAL_OP };

typedef struct { int track, swing; } SwingEdit;
static int track_swing_fn(Song *s, const void *arg) {              /* the amount; a track with none of the grid yet swings sixteenths */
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

static int commit_swing_fn(Song *s, const void *arg) {
    const SwingEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || !swing_active(&s->tracks[e->track])) return 0;
    return swing_commit(s, e->track) >= 0;                          /* (the track stops swinging even if no note moved: that is a change too) */
}

typedef struct { int track; DuckSettings duck; int threshold; } DuckEdit;
static int track_duck_fn(Song *s, const void *arg) {
    const DuckEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || (memcmp(&s->tracks[e->track].duck, &e->duck, sizeof e->duck) == 0 && s->tracks[e->track].duck_threshold == e->threshold)) return 0;
    s->tracks[e->track].duck = e->duck;
    s->tracks[e->track].duck_threshold = e->threshold;
    return 1;
}

static int audio_delay_fn(Song *s, const void *arg) {
    const SwingEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || !s->tracks[e->track].audio || s->tracks[e->track].audio_delay_ms == e->swing) return 0;
    s->tracks[e->track].audio_delay_ms = e->swing;           /* (SwingEdit's second number: milliseconds here too) */
    return 1;
}

static int track_delay_fn(Song *s, const void *arg) {
    const SwingEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || s->tracks[e->track].latency_ms == e->swing) return 0;
    s->tracks[e->track].latency_ms = e->swing;               /* (SwingEdit's second number: milliseconds here) */
    return 1;
}

typedef struct { int track; char name[MIDI_NAME_MAX]; } PortEdit;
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

static void open_picker(App *app, int kind, int track) {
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

static void open_combo(App *app, int kind, int track, Rect field) {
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

static void set_track_drum(App *app, int track, int drum);
static void set_track_type(App *app, int track, int type);
static void tell_user(App *app, const char *message);

typedef struct { int track, value; } MonitorEdit;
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

/* An audio track's input chosen from its list: channel < 0 is the default or None by name (the channel pick is kept for None, cleared for the default); else the 1-based input or pair. */
typedef struct { int track, output; const char *name; } AudioOutEdit;                 /* output: the pair or channel picked, or -1 for the default / none by name */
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

typedef struct { int track, channel; const char *name; } AudioInEdit;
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

static void apply_combo(App *app, int row) {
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

static void apply_pick(App *app, int row) {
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

/* -- musical typing: the computer keyboard as a piano ------------------------------------------------------------------------ */

/* A W S E D F T G Y H U J K O L P are the notes from C (the white ones on the home row, the black ones above them, as on a piano), Z and X
 * take the octave down and up, C and V the velocity. The notes go where a keyboard's would: to the selected track's output, and
 * into the recording when one is being made (they are put in the same inbox the MIDI input uses). */
static int typing_offset(int key) {
    switch (key) {
    case SDLK_a: return 0;  case SDLK_w: return 1;  case SDLK_s: return 2;  case SDLK_e: return 3;  case SDLK_d: return 4;
    case SDLK_f: return 5;  case SDLK_t: return 6;  case SDLK_g: return 7;  case SDLK_y: return 8;  case SDLK_h: return 9;
    case SDLK_u: return 10; case SDLK_j: return 11; case SDLK_k: return 12; case SDLK_o: return 13; case SDLK_l: return 14;
    case SDLK_p: return 15;
    default: return -1;
    }
}

static void typed_note(App *app, int track, int pitch, int on) {
    if (track < 0 || track >= app->song.ntracks || pitch < 0 || pitch > 127) return;
    const Track *t = &app->song.tracks[track];
    uint8_t raw[3] = {(uint8_t)((on ? 0x90 : 0x80) | (t->channel & 15)), (uint8_t)pitch, (uint8_t)(on ? app->typing_velocity : 0)};
    Event sound = {0, 3, {raw[0], raw[1], raw[2]}};
    if (t->drum) drum_map_apply(&app->song.drum_map, &sound);          /* what is heard goes through the drum map; what is recorded is the key */
    send_on_track(app, track, sound.b, 3);
    inbox_push_from(&app->inbox, SRC_KEYBOARD, clock_now(), raw, 3);
}

static void typing_release_all(App *app) {
    for (int k = 0; k < 128; k++)
        if (app->typing_pitch[k] >= 0) { typed_note(app, app->typing_track, app->typing_pitch[k], 0); app->typing_pitch[k] = -1; }
}

static void typing_set(App *app, int on) {
    if (!on) typing_release_all(app);
    app->typing = on != 0;
}

/* A key with Musical Typing on: 1 if it was one of its keys (and so is not a shortcut). */
static int typing_key(App *app, int key, int mods) {
    if (!app->typing || (mods & MOD_CMD)) return 0;
    if (key == SDLK_ESCAPE) { typing_set(app, 0); return 1; }
    int offset = typing_offset(key);
    if (offset >= 0 && key < 128) {
        int track = app->arrange.selected;
        if (track < 0 || track >= app->song.ntracks) track = 0;
        int pitch = (app->typing_octave + 1) * 12 + offset;
        if (pitch > 127) return 1;
        if (app->typing_pitch[key] >= 0) return 1;                      /* already down */
        app->typing_track = track;
        app->typing_pitch[key] = pitch;
        typed_note(app, track, pitch, 1);
        return 1;
    }
    if (key == SDLK_z) { if (app->typing_octave > -1) app->typing_octave--; return 1; }
    if (key == SDLK_x) { if (app->typing_octave < 8) app->typing_octave++; return 1; }
    if (key == SDLK_c) { app->typing_velocity = app->typing_velocity > 17 ? app->typing_velocity - 16 : 1; return 1; }
    if (key == SDLK_v) { app->typing_velocity = app->typing_velocity < 112 ? app->typing_velocity + 16 : 127; return 1; }
    return key >= SDLK_a && key <= SDLK_z;                              /* the other letters are not shortcuts while typing */
}

static int bend_percent(const App *app) {                                      /* BEND_START, and one more for every BEND_STEP seconds held, to BEND_MAX */
    int pct = BEND_START + (int)((clock_now() - app->bend_since) / BEND_STEP);
    return pct > BEND_MAX ? BEND_MAX : pct;
}

void app_bend(App *app, int dir) {
    dir = dir < 0 ? -1 : dir > 0 ? 1 : 0;
    if (dir == app->bend || (dir && app->sync_following)) return;                   /* the master sets the speed */
    app->bend = dir;
    app->bend_since = clock_now();
    player_set_rate(&app->player, &app->song, 1.0 + dir * (dir ? BEND_START : 0) / 100.0);
}

/* While a bend is held it grows, a step at a time: a fine nudge to begin with, more the longer it is kept. */
static void bend_follow(App *app) {
    if (!app->bend) return;
    double rate = 1.0 + app->bend * bend_percent(app) / 100.0;
    if (fabs(rate - app->player.rate) > 1e-9) player_set_rate(&app->player, &app->song, rate);
}

void app_key_up(App *app, int key) {
    if ((key == SDLK_COMMA && app->bend < 0) || (key == SDLK_PERIOD && app->bend > 0)) { app_bend(app, 0); return; }
    if (key < 0 || key >= 128 || app->typing_pitch[key] < 0) return;
    typed_note(app, app->typing_track, app->typing_pitch[key], 0);
    app->typing_pitch[key] = -1;
}

/* -- following another machine's clock -------------------------------------------------------------------------------------------- */

static int sync_open(App *app) {
    if (app->sync_in) return 1;
    app->sync_in = app->sync_name[0] ? midiin_open_port_sync(app->sync_name, &app->sync_inbox) : midiin_open_virtual_sync("Trak92 sync", &app->sync_inbox);
    return app->sync_in != NULL;
}

static void sync_close(App *app) {
    midiin_close(app->sync_in);
    app->sync_in = NULL;
}

int app_set_sync_input(App *app, const char *name) {
    if (!name) name = "";
    int was_open = app->sync_in != NULL;
    if (was_open && strcmp(name, app->sync_name) == 0) return 1;
    char old[MIDI_NAME_MAX];
    snprintf(old, sizeof old, "%s", app->sync_name);
    sync_close(app);
    snprintf(app->sync_name, sizeof app->sync_name, "%s", name);
    if (app->sync_on && !sync_open(app)) {                          /* the new one will not open: back to the old, still listening */
        snprintf(app->sync_name, sizeof app->sync_name, "%s", old);
        sync_open(app);
        return 0;
    }
    snprintf(app->prefs.midi_sync, sizeof app->prefs.midi_sync, "%s", name);
    app_save_prefs(app);
    return 1;
}

static void sync_set_on(App *app, int on) {
    if (on == app->sync_on) return;
    if (on) {
        if (!sync_open(app)) { tell_user(app, "The clock input could not be opened."); return; }
        clocksync_reset(&app->clk, app->song.ppqn);
        app->sync_on = 1;
    } else {
        app->sync_on = 0;
        app->sync_armed = 0;
        if (app->sync_following) player_set_rate(&app->player, &app->song, 1.0);       /* it plays on, at its own speed */
        app->sync_following = 0;
        sync_close(app);
    }
}

/* The master has begun (or was already going when Play was pressed): start where it is, at its speed. */
static void sync_start(App *app) {
    if (!app->sync_on || !app->sync_armed || app->player.playing || app->recording) return;
    double now = clock_now(), tick = clocksync_tick_at(&app->clk, now), bpm = clocksync_bpm(&app->clk);
    double own = song_bpm_at(&app->song, (int)tick);
    double rate = bpm > 0 && own > 0 ? bpm / own : 1.0;
    app->player.rate = rate < 0.5 ? 0.5 : rate > 2.0 ? 2.0 : rate;
    app->player.playhead = tick;
    app->sync_starting = 1;
    play(app);
    app->sync_starting = 0;
    app->sync_following = app->player.playing;
    app->sync_adjust = app->sync_relock = now;
}

/* Hold the running play to the master: its speed from the spacing of the clocks, a little more or less to close what is left between the
 * two positions, and a fresh start from the master's position if they have come far apart. */
static void sync_follow(App *app) {
    if (!app->sync_following) return;
    if (!app->player.playing) { app->sync_following = 0; return; }
    if (!app->clk.running || app->clk.waiting || app->clk.period <= 0) return;
    double now = clock_now(), master = clocksync_tick_at(&app->clk, now), mine = player_position(&app->player, &app->song);
    double err = master - mine, ppqn = app->song.ppqn;
    if (fabs(err) > ppqn / 4 && !app->recording && now - app->sync_relock > 0.5) {         /* more than a sixteenth apart: find the place again */
        app->sync_relock = now;
        seek(app, master);
        return;
    }
    if (now - app->sync_adjust < 0.2) return;
    double own = song_bpm_at(&app->song, (int)mine), base = own > 0 ? clocksync_bpm(&app->clk) / own : 1.0;
    double pull = err / ppqn;                                                              /* closing the gap over about a quarter note */
    pull = pull < -0.05 ? -0.05 : pull > 0.05 ? 0.05 : pull;
    double rate = base * (1.0 + pull);
    rate = rate < 0.5 ? 0.5 : rate > 2.0 ? 2.0 : rate;
    if (fabs(rate - app->player.rate) < 0.003) return;
    app->sync_adjust = now;
    player_set_rate(&app->player, &app->song, rate);
}

static void sync_update(App *app) {
    InMsg m;
    while (inbox_pop(&app->sync_inbox, &m)) {
        if (!app->sync_on) continue;
        app->clk.ppqn = app->song.ppqn > 0 ? app->song.ppqn : app->clk.ppqn;
        ClockAction a = clocksync_message(&app->clk, m.time, m.b, m.len);
        if (a == CS_START) sync_start(app);
        else if (a == CS_STOP && app->sync_following) { app->sync_following = 0; stop(app, 0); }
    }
    sync_follow(app);
}

/* Play, with Sync to Clock on, waits for the master: it arms, or (armed) lets go. If the master is already going it joins in. */
static void sync_play_pressed(App *app) {
    app->sync_armed = !app->sync_armed;
    if (app->sync_armed && app->clk.running && !app->clk.waiting) sync_start(app);
}

/* The Play button, Space and Return: from where the song is, unless Preferences says Play starts from the selection or from the last
 * start position (the selection first, when there is one). Recording takes its own start, so these do not apply to it. */
static void play_pressed(App *app) {
    if (app->sync_on) { sync_play_pressed(app); return; }
    if (!app->armed && !app->recording) {
        int at = app->prefs.play_selection ? selection_start(app) : -1;
        if (at < 0 && app->prefs.play_last) at = app->last_start;
        if (at >= 0) app->player.playhead = at;
    }
    play(app);
}

/* -- markers: named places, kept with the document (no undo, like the locators and cue points) ------------------------------ */

static int marker_pos(const App *app) { return app->marker_ctx >= 0 ? app->marker_ctx : song_position(app); }

static int marker_at(const App *app) {                       /* the marker exactly at the song position (or where the ruler was right-clicked), or -1 */
    int at = marker_pos(app);
    for (int i = 0; i < app->nmarkers; i++) if (app->markers[i].tick == at) return i;
    return -1;
}
/* A marker tag dragged along the ruler: the first marker at `from` is now at `to`, and the list stays in time order. */
static void marker_move(App *app, int from, int to) {
    for (int i = 0; i < app->nmarkers; i++) {
        if (app->markers[i].tick != from) continue;
        Marker m = app->markers[i];
        m.tick = to;
        for (int j = i; j + 1 < app->nmarkers; j++) app->markers[j] = app->markers[j + 1];
        int at = app->nmarkers - 1;
        while (at > 0 && app->markers[at - 1].tick > to) { app->markers[at] = app->markers[at - 1]; at--; }
        app->markers[at] = m;
        return;
    }
}

static int marker_after(const App *app) {                    /* the first marker past the song position, or -1 */
    int at = song_position(app);
    for (int i = 0; i < app->nmarkers; i++) if (app->markers[i].tick > at) return i;
    return -1;
}
static int marker_before(const App *app) {                   /* the last marker before the song position, or -1 */
    int at = song_position(app), found = -1;
    for (int i = 0; i < app->nmarkers; i++) if (app->markers[i].tick < at) found = i;
    return found;
}

static void marker_prompt(App *app, int index) {              /* index < 0: a new marker at the song position */
    char initial[NAME_MAX_LEN];
    if (index >= 0) snprintf(initial, sizeof initial, "%s", app->markers[index].name);
    else snprintf(initial, sizeof initial, "Marker %d", app->nmarkers + 1);
    app->prompt_track = index;
    app->prompt_part = marker_pos(app);
    ask_text(app, PK_MARKER, index >= 0 ? "Rename Marker" : "Add Marker", "Name:", initial, 23, 0);
}

static void marker_apply(App *app, const char *text) {
    char name[24];
    snprintf(name, sizeof name, "%s", text);
    for (char *c = name; *c; c++) if ((unsigned char)*c < 32) *c = ' ';
    if (!name[0]) snprintf(name, sizeof name, "Marker");
    int index = app->prompt_track;
    if (index >= 0 && index < app->nmarkers) { snprintf(app->markers[index].name, NAME_MAX_LEN, "%s", name); return; }
    int tick = app->prompt_part;
    for (int i = 0; i < app->nmarkers; i++)                      /* one marker to a place: a second there renames the first */
        if (app->markers[i].tick == tick) { snprintf(app->markers[i].name, NAME_MAX_LEN, "%s", name); return; }
    if (app->nmarkers >= MARKER_MAX) return;
    int at = app->nmarkers;
    while (at > 0 && app->markers[at - 1].tick > tick) { app->markers[at] = app->markers[at - 1]; at--; }
    app->markers[at].tick = tick;
    snprintf(app->markers[at].name, NAME_MAX_LEN, "%s", name);
    app->nmarkers++;
}

/* Where the selection begins: the front Key Edit's part, or else the earliest selected part in Arrange; -1 if there is none. */
static int selection_start(const App *app) {
    const Panel *top = wm_top(&app->wm);
    if (top && (top->kind == PANEL_KEY || top->kind == PANEL_DRUM)) {
        int track = top->kind == PANEL_KEY ? ((const KeyEdit *)top->data)->track : ((const DrumEdit *)top->data)->track;
        int part = top->kind == PANEL_KEY ? ((const KeyEdit *)top->data)->part : ((const DrumEdit *)top->data)->part;
        if (track >= 0 && track < app->song.ntracks && part >= 0 && part < app->song.tracks[track].nparts)
            return app->song.tracks[track].parts[part].start;
        return -1;
    }
    PartRef refs[ARR_MAX_SEL + 1];
    int n = arrange_selection(&app->arrange, &app->song, refs, ARR_MAX_SEL + 1), at = -1;
    for (int i = 0; i < n; i++) {
        int start = app->song.tracks[refs[i].track].parts[refs[i].part].start;
        if (at < 0 || start < at) at = start;
    }
    return at;
}

/* -- locators, cycle, count-in ---------------------------------------------- */

static int song_position(const App *app) {
    double at = app->player.playing ? player_position(&app->player, &app->song) : app->player.playhead;
    return at < 0 ? 0 : (int)at;
}

/* Carry on from where we are with the new loop settings. */
static void restart_if_playing(App *app) {
    if (app->player.playing) seek(app, player_position(&app->player, &app->song));
}

/* A setting the running play was built with has changed (the click, the loop, the clock...): have the transport carry on with it from where it
 * is, without stopping, at the next frame. Returns 0 if nothing is playing. */
static int carry_on(App *app) {
    if (!app->player.playing) return 0;
    app->live_dirty = 1;
    app->live_last = 0;
    return 1;
}

/* The locators stay in order and at least a beat apart. They are the loop, not song data, so
 * they are not undoable and not saved. */
static void set_locators(App *app, int left, int right) {
    if (app->recording) return;
    int beat = app->song.ppqn;
    if (left < 0) left = 0;
    if (right < left + beat) right = left + beat;
    app->left_loc = left;
    app->right_loc = right;
}

/* Cue points: Shift+digit stores the song position, the digit goes there. */
static void cue_key(App *app, int n, int store) {
    if (n < 0 || n >= CUE_POINTS) return;
    if (store) { app->cue[n] = song_position(app); return; }
    if (app->cue[n] >= 0 && !app->recording) seek(app, app->cue[n]);
}

static void toggle_cycle(App *app) {
    if (app->recording) return;                          /* a take in progress keeps its shape */
    app->cycle = !app->cycle;
    carry_on(app);
}

/* -- the numeric keypad, from the book's transport table --------------------- */

/* Record pressed while the song plays (the book's manual punch): in goes a take from here, with no count-in and no
 * restart, and pressing it again punches out, the song carrying on. Round a loop it is the cycle recording as always.
 * Returns 0 if the song is not playing, for the caller to decide. */
static int punch_by_hand(App *app) {
    if (!app->player.playing) return 0;
    if (app->recording) {
        if (player_counting_in(&app->player)) { stop(app, 0); return 1; }        /* during the count-in there is nothing to punch out of */
        finish_recording(app, player_position(&app->player, &app->song));
        app->armed = 0;
        return 1;
    }
    if (app->player.looping) { app->armed = 1; restart_if_playing(app); return 1; }
    int at = song_position(app);
    int to = app->punch_out && app->right_loc > at ? app->right_loc : 0;
    select_record_track(app);
    if (!audio_record_open(app, at, to)) return 1;                                      /* (the audio take cannot be made: told, and no take at all) */
    begin_punch(app, at, to);
    app->armed = 1;                                          /* the Record button shows that a take is under way */
    return 1;
}

/* The Record button: while the song plays it punches in and out; stopped, it arms or disarms. */
static void record_button(App *app) {
    if (!punch_by_hand(app)) app->armed = !app->armed;
}

/* Keypad *: begin a take here (stopped: arm and play), or, with the song going, punch in / out. */
static void toggle_record(App *app) {
    if (punch_by_hand(app)) return;
    app->armed = 1;
    play(app);
}

/* Punch In / Punch Out: which locators start and end a take by themselves. Not while a take is under way, whose shape
 * is already decided. */
static void toggle_punch(App *app, int which) {
    if (app->recording) return;
    if (which == BTN_PUNCH_IN) app->punch_in = !app->punch_in;
    else app->punch_out = !app->punch_out;
}

/* Keypad 0, like a tape machine's stop: stop; then to the left locator; then to bar 1. */
static void stop_key(App *app) {
    if (app->player.playing || app->recording) { stop(app, 0); return; }
    if (app->left_loc > 0 && (int)app->player.playhead != app->left_loc) seek(app, app->left_loc);
    else seek(app, app->song_start);
}

/* Keypad 1-9: the locators, cue points 3-8 and the last stop. Shift saves (a locator, a cue point). */
static void keypad_number(App *app, int n, int store) {
    switch (n) {
    case 1: app_action(app, store ? A_SET_LEFT : A_GOTO_LEFT); break;
    case 2: app_action(app, store ? A_SET_RIGHT : A_GOTO_RIGHT); break;
    case 9: if (!app->recording) seek(app, app->last_stop); break;
    default: if (n >= 3 && n <= 8) cue_key(app, n - 1, store); break;
    }
}

/* -- snap and quantize -------------------------------------------------------- */

/* The song position as hours:minutes:seconds:frames, through the tempo map (so tempo changes count). */
void app_smpte_text(const App *app, double tick, char *out, size_t size) {
    int fps = app->prefs.frame_rate == 24 || app->prefs.frame_rate == 30 ? app->prefs.frame_rate : 25;
    double seconds = tick <= 0 ? 0 : song_seconds_at(&app->song, tick);
    long frames = (long)floor(seconds * fps + 1e-6), total = frames / fps;
    snprintf(out, size, "%02ld:%02ld:%02ld:%02ld", total / 3600, total / 60 % 60, total % 60, frames % fps);
}

int app_snap_ticks(const App *app) { return note_value_ticks(app->snap, app->song.ppqn); }

#define AUTO_SNAP_MIN_PX 12            /* auto snap never goes finer than this many pixels between steps */
int app_snap_for_zoom(const App *app, double px_per_tick) {
    if (app->snap_off || (app->mods & MOD_SHIFT)) return 1;
    return app_grid_for_zoom(app, px_per_tick);
}

int app_grid_for_zoom(const App *app, double px_per_tick) {
    if (!app->snap_auto) return app_snap_ticks(app);
    int ppqn = app->song.ppqn, best = ppqn * 4;                   /* a whole note, however far out the view is */
    for (int d = ppqn * 4; d >= 1 && d >= ppqn / 8 && d * px_per_tick >= AUTO_SNAP_MIN_PX; d /= 2) best = d;
    return best;
}
int app_quantize_ticks(const App *app) { return note_value_ticks(app->quant, app->song.ppqn); }

static void toggle_modifier(NoteValue *v, int triplet) {
    if (triplet) { v->triplet = !v->triplet; v->dotted = 0; }
    else { v->dotted = !v->dotted; v->triplet = 0; }
}

/* Quantize what the user is looking at. In Key Edit that is the selected note, or the whole part if
 * none is selected; in Drum Edit the part; otherwise the selected part in Arrange, or every part of
 * the selected track. One undo step, and none at all if nothing moved. */
static void quantize(App *app, int action) {
    if (app->recording) return;
    /* What to work on in one part: every note (notes == NULL) or just the listed ones. */
    typedef struct { int track, part; int *notes; int nnotes; } Target;
    Target targets[ARR_MAX_SEL];
    int ntargets = 0;
    Panel *top = wm_top(&app->wm);
    if (top && top->kind == PANEL_KEY) {
        const KeyEdit *k = top->data;
        Target t = {k->track, k->part, NULL, 0};
        if (k->track < app->song.ntracks && k->part < app->song.tracks[k->track].nparts) {
            const Part *part = &app->song.tracks[k->track].parts[k->part];
            t.notes = malloc((size_t)(part->nnotes > 0 ? part->nnotes : 1) * sizeof *t.notes);
            t.nnotes = t.notes ? keyedit_selection(top, part, t.notes, part->nnotes) : 0;
        }
        targets[ntargets++] = t;
    } else if (top && top->kind == PANEL_DRUM) {
        const DrumEdit *d = top->data;
        targets[ntargets++] = (Target){d->track, d->part, NULL, 0};
    } else {
        PartRef refs[ARR_MAX_SEL + 1];
        int n = arrange_selection(&app->arrange, &app->song, refs, ARR_MAX_SEL + 1);
        for (int i = 0; i < n && ntargets < ARR_MAX_SEL; i++) targets[ntargets++] = (Target){refs[i].track, refs[i].part, NULL, 0};
        int track = app->arrange.selected;                    /* none selected: every part of the record track */
        if (n == 0 && track >= 0 && track < app->song.ntracks)
            for (int j = 0; j < app->song.tracks[track].nparts && ntargets < ARR_MAX_SEL; j++)
                targets[ntargets++] = (Target){track, j, NULL, 0};
    }
    int changed = 0, pushed = ntargets > 0 && app_push_undo(app);
    if (pushed) {
        int grid = app_quantize_ticks(app), chord = app->song.ppqn / 16;
        if (chord < 1) chord = 1;
        for (int i = 0; i < ntargets; i++) {
            if (targets[i].track >= app->song.ntracks || targets[i].part >= app->song.tracks[targets[i].track].nparts) continue;
            Part *part = &app->song.tracks[targets[i].track].parts[targets[i].part];
            const int *only = targets[i].nnotes > 0 ? targets[i].notes : NULL;
            int n = targets[i].nnotes;
            int moves_ticks = action == A_OVER_QUANTIZE || action == A_NOTE_ON_QUANTIZE || action == A_ITERATIVE_QUANTIZE;
            int *before = moves_ticks && part->nnotes > 0 ? malloc((size_t)part->nnotes * sizeof *before) : NULL;
            if (before) for (int j = 0; j < part->nnotes; j++) before[j] = part->notes[j].tick;
            switch (action) {
            case A_OVER_QUANTIZE: changed += quantize_over(part, grid, chord, only, n); break;
            case A_NOTE_ON_QUANTIZE: changed += quantize_note_on(part, grid, only, n); break;
            case A_ITERATIVE_QUANTIZE: changed += quantize_iterative(part, grid, app->strength, app->dont_quantize, only, n); break;
            case A_DELETE_DOUBLES: changed += quantize_delete_doubles(part); break;
            case A_QUANTIZE_LENGTHS: changed += quantize_lengths(part, grid, only, n); break;
            case A_FIXED_LENGTH: changed += quantize_fixed_length(part, grid, only, n); break;
            case A_UNDO_QUANTIZE: {
                QuantMemory *mem = qmem_of(app, targets[i].track, targets[i].part, 0);
                if (mem) changed += qmem_restore(mem, part, only, n);
                break;
            }
            default: break;
            }
            if (before && moves_ticks) {                                                     /* remember where the notes came from */
                QuantMemory *mem = qmem_of(app, targets[i].track, targets[i].part, 1);
                if (mem) qmem_record(mem, part, before);
            }
            free(before);
        }
    }
    for (int i = 0; i < ntargets; i++) free(targets[i].notes);
    if (!pushed) return;
    if (!changed) { app_drop_undo(app); return; }
    if (action == A_DELETE_DOUBLES) wm_song_replaced(&app->wm);   /* note indices shifted: editors forget their selection */
}

/* -- tracks, parts and the clipboard ------------------------------------------ */

/* Part editors hold (track, part) indices, which structural edits shift: close them rather than let
 * one quietly show a different part. List Edit shows the whole song, so it only drops its selection. */
static void structure_changed(App *app) {
    qmem_clear(app);                                          /* the parts it was filed under may be other parts now */
    for (int i = app->wm.n - 1; i >= 0; i--) {
        Panel *p = app->wm.panels[i];
        if (p->kind == PANEL_KEY || p->kind == PANEL_DRUM) wm_remove(&app->wm, p);
    }
    wm_song_replaced(&app->wm);
}

/* Take the undo snapshot; false if recording (the song is not ours to change yet) or out of memory. */
static int begin_edit(App *app) { return !app->recording && app_push_undo(app); }

static void end_edit(App *app, int changed) {
    if (!changed) app_drop_undo(app);
    else structure_changed(app);
}

static int selected_parts(App *app, PartRef *out, int max) { return arrange_selection(&app->arrange, &app->song, out, max); }

static void select_track(App *app, int track) {
    app->arrange.selected = track;
    arrange_select_none(&app->arrange);
    arrange_show_track(&app->arrange, track);
}

static void new_track(App *app) {
    if (!begin_edit(app)) return;
    int ok = arr_ensure_tracks(&app->song, app->song.ntracks + 1);
    if (ok) select_track(app, app->song.ntracks - 1);
    end_edit(app, ok);
}

static void delete_track(App *app) {
    int track = app->arrange.selected;
    if (track < 0 || track >= app->song.ntracks || !begin_edit(app)) return;
    int ok = arr_delete_track(&app->song, track);
    if (ok) select_track(app, track < app->song.ntracks ? track : app->song.ntracks - 1);
    end_edit(app, ok);
}

static void duplicate_track(App *app) {
    if (app->arrange.selected >= app->song.ntracks || !begin_edit(app)) return;
    int made = arr_duplicate_track(&app->song, app->arrange.selected);
    if (made >= 0) select_track(app, made);
    end_edit(app, made >= 0);
}

/* Where a track (with what is inside it) dropped on the row of track `to` goes: below it when moving down, above it when moving up, and at
 * the depth of the row it comes under (inside an open folder it follows, beside a closed one or a track it is level with it).
 * `copy` puts a copy there instead. Returns where the block starts, or -1. */
static int drop_track_block(App *app, int from, int to, int copy) {
    Song *s = &app->song;
    int end = arr_subtree_end(s, from), k = end - from;
    int p = to > from ? (s->tracks[to].folder && s->tracks[to].collapsed ? arr_subtree_end(s, to) : to + 1) : to;     /* before which track it goes */
    if (!copy && p > from && p < end) return from;                                            /* onto itself */
    int above = p - 1;
    if (!copy && above >= from && above < end) above = from - 1;                              /* (what is above it is what was above the block) */
    while (above >= 0 && !arr_visible(s, above)) above--;                                      /* a track hidden in a closed folder: the folder */
    if (above >= from && above < end && !copy) above = from - 1;
    int depth = arr_depth_below(s, above);
    if (!copy) return arr_move_block(s, from, p, depth);
    int made = arr_duplicate_track(s, from);
    if (made < 0) return -1;
    if (p > end) p += k;                                                                       /* the copy sits where the original block ends */
    return arr_move_block(s, made, p, depth);
}

static void move_track_to(App *app, int from, int to) {
    if (from < 0 || from >= app->song.ntracks || to < 0 || to >= app->song.ntracks || from == to || !begin_edit(app)) return;
    int at = drop_track_block(app, from, to, 0);
    if (at >= 0) select_track(app, at);
    end_edit(app, at >= 0);
}

/* A copy of track `from` (with its parts) put where a drag to place `to` would put it: the original stays. */
static void copy_track_to(App *app, int from, int to) {
    if (from < 0 || from >= app->song.ntracks || to < 0 || to >= app->song.ntracks || !begin_edit(app)) return;
    int at = drop_track_block(app, from, to, 1);
    if (at >= 0) select_track(app, at);
    end_edit(app, at >= 0);
}

/* One place up or down the list as shown (past a closed folder's contents in one step). */
static void move_track(App *app, int delta) {
    arrange_refresh(&app->arrange, &app->song);
    int from = app->arrange.selected, row = arrange_row_of_track(&app->arrange, from) + delta;
    if (from < 0 || from >= app->song.ntracks || row < 0 || row >= app->arrange.nvis) return;
    move_track_to(app, from, arrange_track_of_row(&app->arrange, row));
}

static void new_folder(App *app) {
    int at = app->arrange.selected;
    if (at < 0 || at >= app->song.ntracks) at = app->song.ntracks;
    if (!begin_edit(app)) return;
    int made = arr_new_folder(&app->song, at);
    if (made >= 0) select_track(app, made);
    end_edit(app, made >= 0);
}

static void shift_track(App *app, int delta) {
    int t = app->arrange.selected;
    if (t < 0 || t >= app->song.ntracks || !begin_edit(app)) return;
    end_edit(app, arr_shift_depth(&app->song, t, delta));
}

static void ungroup_folder(App *app) {
    int t = app->arrange.selected;
    if (t < 0 || t >= app->song.ntracks || !app->song.tracks[t].folder || !begin_edit(app)) return;
    int ok = arr_ungroup_folder(&app->song, t);
    if (ok) select_track(app, t < app->song.ntracks ? t : app->song.ntracks - 1);
    end_edit(app, ok);
}

/* Open or close a folder: part of the view, so it is not an undo step. */
static void toggle_folder(App *app, int track) {
    if (track < 0 || track >= app->song.ntracks || !app->song.tracks[track].folder) return;
    app->song.tracks[track].collapsed = !app->song.tracks[track].collapsed;
    arrange_refresh(&app->arrange, &app->song);
    int sel = app->arrange.selected;                                      /* what is selected inside a closed folder is the folder now */
    if (sel >= 0 && sel < app->song.ntracks && !arr_visible(&app->song, sel)) {
        int p = arr_parent(&app->song, sel);
        while (p >= 0 && !arr_visible(&app->song, p)) p = arr_parent(&app->song, p);
        if (p >= 0) { app->arrange.selected = p; arrange_select_none(&app->arrange); }
    }
}

static void new_part(App *app) {
    int track = app->arrange.selected;
    if (track < 0 || track >= app->song.ntracks) return;
    if (app->song.tracks[track].audio) { tell_user(app, "An audio track's parts are regions of recorded or imported audio, not blank parts."); return; }
    if (!begin_edit(app)) return;
    int made = arr_new_part(&app->song.tracks[track], app->left_loc, app->right_loc - app->left_loc, "Part");
    if (made >= 0) arrange_select(&app->arrange, &(PartRef){track, made}, 1);
    end_edit(app, made >= 0);
}

/* File > Import Audio: a WAV file becomes a region on the selected audio track at the song position, copied into the project's Audio folder (the song's own temporary
 * one if it has no project yet). Its length is the file's, in ticks by the tempo map there. One undo step. */
/* Put a WAV file in the song as a region: on `track` if that is an audio track (tick < 0: at the song position), else on a new audio track at the end of the list,
 * named after the file. One undo step. */
static void import_audio_at(App *app, const char *path, int track, int tick) {
    if (app->recording) return;
    char name[AUDIO_FILE_MAX];
    const char *err = NULL;
    if (!af_import(app->audio, path, name, sizeof name, &err)) { notice(app, "import", path, err); return; }
    const Wav *w = af_get(app->audio, name);
    if (!w) { notice(app, "import", path, "the file could not be read"); return; }
    if (track >= 0 && (track >= app->song.ntracks || !app->song.tracks[track].audio)) track = -1;
    int start = tick >= 0 ? tick : (int)song_position(app);
    double seconds = (double)wav_frames(w) / (double)wav_rate(w);
    int length = (int)ceil(song_tick_at(&app->song, song_seconds_at(&app->song, start) + seconds) - 1e-9) - start;
    if (length < 1) length = 1;
    char stem[NAME_MAX_LEN];
    snprintf(stem, sizeof stem, "%s", base_name(path));
    char *dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    if (!begin_edit(app)) return;
    int ok = 1;
    if (track < 0) {                                                       /* a track of its own */
        ok = arr_ensure_tracks(&app->song, app->song.ntracks + 1);
        if (ok) {
            track = app->song.ntracks - 1;
            Track *nt = &app->song.tracks[track];
            nt->audio = 1;
            snprintf(nt->name, sizeof nt->name, "%s", stem);
        }
    }
    int made = -1;
    if (ok) {
        Track *t = &app->song.tracks[track];
        if (t->nparts == 0) t->audio_mono = wav_channels(w) == 1;           /* the first file on a track sets whether it is mono or stereo */
        made = arr_new_part(t, start, length, stem);
        if (made >= 0) {
            snprintf(t->parts[made].file, sizeof t->parts[made].file, "%s", name);
            t->parts[made].file_offset_us = 0;
            select_track(app, track);
            arrange_select(&app->arrange, &(PartRef){track, made}, 1);
        }
    }
    end_edit(app, made >= 0);
}

static void import_audio_file(App *app, const char *path) { import_audio_at(app, path, -1, -1); }

int app_drop_hover(App *app, int active, int x, int y) {
    if (wm_modal(&app->wm) || app->recording) active = 0;
    int changed = active != app->drop_hover || (active && (x != app->drop_x || y != app->drop_y));
    app->drop_hover = active;
    app->drop_x = x;
    app->drop_y = y;
    return changed;
}

int app_drop_preview(App *app, const char *path) {
    if (!path || !path[0] || !filedialog_is_wav_name(path) || !app->drop_hover) {
        int changed = app->drop_path[0] != 0;
        app->drop_path[0] = 0;
        app->drop_seconds = 0.0;
        return changed;
    }
    if (strcmp(app->drop_path, path) == 0) return 0;
    snprintf(app->drop_path, sizeof app->drop_path, "%s", path);
    app->drop_seconds = 0.0;
    const char *err = NULL;
    Wav *w = wav_open(path, &err);                                          /* (just its header is read: the file is mapped, not loaded) */
    if (w) {
        if (wav_rate(w) > 0) app->drop_seconds = (double)wav_frames(w) / (double)wav_rate(w);
        wav_close(w);
    }
    return 1;
}

void app_drop_file(App *app, const char *path, int x, int y) {
    app->drop_hover = 0;
    app->drop_path[0] = 0;
    app->drop_seconds = 0.0;
    if (wm_modal(&app->wm) || !path || !path[0]) return;
    if (!filedialog_is_wav_name(path)) { app_open_file(app, path); return; }
    int track = -1, tick = -1;
    if (!wm_covers(&app->wm, x, y) && !arrange_drop_at(&app->arrange, &app->song, x, y, &track, &tick)) { track = -1; tick = -1; }
    if (wm_covers(&app->wm, x, y)) { track = -1; tick = -1; }
    import_audio_at(app, path, track, tick);
}

/* A double-click on empty space in a track: a blank part of one bar, starting on the bar line the click is in, but never over
 * a neighbour (it starts where an earlier part ends, and ends where a later one starts). */
static void new_part_at(App *app, int track, int tick) {
    if (app->recording || track < 0 || track >= app->song.ntracks || app->song.tracks[track].audio) return;
    BarPos bar;
    song_bar_at(&app->song, tick, &bar);
    int start = bar.bar_start, end = bar.bar_start + bar.bar_ticks;
    const Track *t = &app->song.tracks[track];
    for (int i = 0; i < t->nparts; i++) {
        const Part *q = &t->parts[i];
        if (q->start <= tick && part_end(q) > tick) return;                      /* the click is on a part after all */
        if (part_end(q) > start && part_end(q) <= tick) start = part_end(q);
        if (q->start > tick && q->start < end) end = q->start;
    }
    if (end <= start || !begin_edit(app)) return;
    int made = arr_new_part(&app->song.tracks[track], start, end - start, "Part");
    if (made >= 0) arrange_select(&app->arrange, &(PartRef){track, made}, 1);
    end_edit(app, made >= 0);
}

/* The brush: a part from `start` for `length` ticks (bar to bar, as the stroke made it) on a MIDI track, held clear of the parts there. One undo step. */
static void brush_part(App *app, int track, int start, int length) {
    if (app->recording || track < 0 || track >= app->song.ntracks || app->song.tracks[track].audio || app->song.tracks[track].folder || length <= 0) return;
    const Track *t = &app->song.tracks[track];
    for (int i = 0; i < t->nparts; i++) {
        const Part *q = &t->parts[i];
        if (q->start <= start && part_end(q) > start) return;                          /* it began on a part */
        if (q->start > start && q->start < start + length) length = q->start - start;
    }
    if (length <= 0 || !begin_edit(app)) return;
    int made = arr_new_part(&app->song.tracks[track], start, length, "Part");
    if (made >= 0) arrange_select(&app->arrange, &(PartRef){track, made}, 1);
    end_edit(app, made >= 0);
}

static void delete_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0 || !begin_edit(app)) return;
    int removed = arr_delete_parts(&app->song, refs, n);
    arrange_select_none(&app->arrange);
    end_edit(app, removed > 0);
}

static void copy_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n > 0) clip_copy(&app->clip, &app->song, refs, n);
}

static void cut_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    if (app->recording || selected_parts(app, refs, ARR_MAX_SEL + 1) == 0) return;
    copy_parts(app);
    delete_parts(app);
}

static void paste_parts(App *app) {
    if (app->clip.n == 0 || app->song.ntracks == 0 || !begin_edit(app)) return;
    PartRef out[ARR_MAX_SEL];
    int n = app->clip.n < ARR_MAX_SEL ? app->clip.n : ARR_MAX_SEL;
    int placed = clip_paste(&app->clip, &app->song, song_position(app), app->arrange.selected, out);
    if (placed > 0) arrange_select(&app->arrange, out, n);
    end_edit(app, placed > 0);
}

static void select_all_parts(App *app) {
    PartRef refs[ARR_MAX_SEL];
    int n = 0;
    for (int t = 0; t < app->song.ntracks; t++)
        for (int p = 0; p < app->song.tracks[t].nparts && n < ARR_MAX_SEL; p++) refs[n++] = (PartRef){t, p};
    if (n) arrange_select(&app->arrange, refs, n);
}

static void split_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0 || !begin_edit(app)) return;
    end_edit(app, arr_split_parts(&app->song, refs, n, song_position(app)) > 0);
}

/* The Logical editor, step two: the numbers for the operation chosen (the filter, and what the operation needs). */
static void ask_logical(App *app, int op) {
    if (op < 0 || op >= LOP_COUNT) return;
    app->logical_op = op;
    const char *amount = logical_op_amount(op);
    static char initial[7][12];
    snprintf(initial[0], sizeof initial[0], "0"); snprintf(initial[1], sizeof initial[1], "127");
    snprintf(initial[2], sizeof initial[2], "1"); snprintf(initial[3], sizeof initial[3], "127");
    snprintf(initial[4], sizeof initial[4], "0"); snprintf(initial[5], sizeof initial[5], "99999");
    snprintf(initial[6], sizeof initial[6], "%d", op == LOP_TRANSPOSE ? 12 : op == LOP_VELOCITY_ADD ? 10 : op == LOP_VELOCITY_SET ? 100 : op == LOP_LENGTH_SET ? app->song.ppqn / 4 : 100);
    PromptField fields[7] = {{"Pitch from:", initial[0], 3}, {"Pitch to:", initial[1], 3}, {"Velocity from:", initial[2], 3}, {"Velocity to:", initial[3], 3},
                             {"Length from:", initial[4], 5}, {"Length to:", initial[5], 5}, {"", initial[6], 5}};
    int n = 6;
    if (amount) { fields[6].label = amount; n = 7; }
    char title[48];
    snprintf(title, sizeof title, "Logical Edit: %s", logical_op_name(op));
    app->editing_tempo = 0;
    app->menubar.open = -1;
    if (wm_add(&app->wm, prompt_fields_new(app->canvas_w, app->canvas_h, title, fields, n, logical_op_signed(op) ? 2 : 1)))
        app->prompt_kind = PK_LOGICAL;
}

static int logical_num(const char *t, int dflt) { return t[0] ? atoi(t) : dflt; }

/* ...and step three: every note of the parts that matches the filter gets the operation, in one undo step. The parts are the one in the editor in front, or else the selected ones. */
static void apply_logical(App *app, char text[][PROMPT_TEXT]) {
    LogicalFilter f;
    f.pitch_lo = logical_num(text[0], 0); f.pitch_hi = logical_num(text[1], 127);
    f.vel_lo = logical_num(text[2], 1); f.vel_hi = logical_num(text[3], 127);
    f.len_lo = logical_num(text[4], 0); f.len_hi = logical_num(text[5], 99999);
    if (f.pitch_lo > f.pitch_hi) { int t = f.pitch_lo; f.pitch_lo = f.pitch_hi; f.pitch_hi = t; }
    if (f.vel_lo > f.vel_hi) { int t = f.vel_lo; f.vel_lo = f.vel_hi; f.vel_hi = t; }
    int op = app->logical_op, amount = logical_op_amount(op) ? atoi(text[6]) : 0;
    PartRef refs[ARR_MAX_SEL + 1];
    int n = 0;
    Panel *top = wm_top(&app->wm);
    if (top && top->kind == PANEL_KEY && top->data) {
        const KeyEdit *k = top->data;
        refs[n++] = (PartRef){k->track, k->part};
    } else n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0) { tell_user(app, "Select a part (or open it in Key Edit) first."); return; }
    if (!begin_edit(app)) return;
    int changed = 0;
    for (int i = 0; i < n; i++) {
        if (refs[i].track < 0 || refs[i].track >= app->song.ntracks || refs[i].part < 0 || refs[i].part >= app->song.tracks[refs[i].track].nparts || app->song.tracks[refs[i].track].audio) continue;
        changed += logical_apply(&app->song.tracks[refs[i].track].parts[refs[i].part], &f, (LogicalOp)op, amount);
    }
    end_edit(app, changed > 0);
    if (changed > 0) wm_song_replaced(&app->wm);                 /* (notes may have gone: the editors forget their selections) */
    else tell_user(app, "No note matched.");
}

/* How long a region's file is, in seconds (0: not there), for the crossfade command. */
static double crossfade_file_seconds(void *ud, const char *name) {
    App *app = ud;
    const Wav *w = app->audio ? af_get(app->audio, name) : NULL;
    return w && wav_rate(w) > 0 ? (double)wav_frames(w) / (double)wav_rate(w) : 0.0;
}

static void glue_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n < 2 || !begin_edit(app)) return;
    int absorbed = arr_glue_parts(&app->song, refs, n);
    arrange_select_none(&app->arrange);                       /* the survivors' indices may have shifted */
    end_edit(app, absorbed > 0);
}

/* Drop of a drag on a part's end: change the length of the selected parts, or loop them. */
/* The seam of the selected loops dragged: their patterns are that much longer or shorter (an audio pattern stops at the end of its file). */
static void loop_seam_selected(App *app, int dloop) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0) return;
    for (int i = 0; i < n; i++) {
        const Part *q = &app->song.tracks[refs[i].track].parts[refs[i].part];
        int room = part_is_looped(q) ? audio_part_file_ticks(&app->song, app->audio, q) : INT_MAX;
        if (room != INT_MAX && dloop > room - q->loop_len) dloop = room - q->loop_len;
    }
    if (!begin_edit(app)) return;
    int changed = arr_set_loop_len(&app->song, refs, n, dloop);
    end_edit(app, changed > 0);
    audio_refresh(app);
}

static void resize_selected_parts(App *app, int dlength, int loop) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0) return;
    if (!loop)                                                       /* an audio region cannot be made longer than its file */
        for (int i = 0; i < n; i++) {
            const Part *q = &app->song.tracks[refs[i].track].parts[refs[i].part];
            int room = audio_part_max_length(&app->song, app->audio, q);
            if (room != INT_MAX && dlength > room - q->length) dlength = room - q->length;
        }
    if (!begin_edit(app)) return;
    int changed = loop ? arr_loop_parts(&app->song, refs, n, dlength) : arr_resize_parts(&app->song, refs, n, dlength);
    end_edit(app, changed > 0);
}

static void trim_selected_parts(App *app, int dstart) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0 || !begin_edit(app)) return;
    end_edit(app, arr_trim_parts(&app->song, refs, n, dstart) > 0);
}

/* Part mute is not a structure change: no part moves, so the editors stay open. While playing, the new
 * schedule is built from where the song is, so the change is heard at once. */
static void mute_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0 || !begin_edit(app)) return;
    if (arr_mute_parts(&app->song, refs, n, -1) <= 0) app_drop_undo(app);       /* (the undo step marks the song changed: the play carries on with it) */
}

static void unloop_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0 || !begin_edit(app)) return;
    end_edit(app, arr_unloop_parts(&app->song, refs, n) > 0);
}

/* Drop of a drag in Arrange: move (or, with Alt, copy) the selected parts. */
static void move_selected_parts(App *app, int dtick, int dtrack, int copy) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0 || !begin_edit(app)) return;
    PartRef merged[ARR_MAX_SEL + 1], plain[ARR_MAX_SEL + 1];
    int nmerged = 0, nplain = 0, done = 0;
    if (copy) {                                                      /* an Alt-drag that lands on another part of a MIDI track: its notes are merged in (Replace mode: over what is there), the source staying */
        for (int i = 0; i < n; i++) {
            int to = refs[i].track + dtrack, target = arr_merge_target(&app->song, refs[i], to, dtick);
            if (target >= 0 && (to != refs[i].track || dtick != 0) && arr_merge_part(&app->song, refs[i], to, target, dtick, app->rec_mode == REC_REPLACE)) { merged[nmerged++] = (PartRef){to, target}; done++; }
            else plain[nplain++] = refs[i];
        }
    } else for (int i = 0; i < n; i++) plain[nplain++] = refs[i];
    int placed = 0;
    PartRef placed_at[ARR_MAX_SEL + 1];
    if (nplain > 0) placed = arr_move_parts(&app->song, plain, nplain, dtick, dtrack, copy, placed_at);
    int total = 0;
    PartRef sel[2 * ARR_MAX_SEL + 2];
    for (int i = 0; i < nmerged; i++) sel[total++] = merged[i];
    if (placed > 0) for (int i = 0; i < nplain; i++) sel[total++] = placed_at[i];
    if (total > 0) arrange_select(&app->arrange, sel, total);
    end_edit(app, placed > 0 || done > 0);
}

static void ask_text(App *app, int kind, const char *title, const char *label, const char *initial, int maxlen, int numeric) {
    app->editing_tempo = 0;
    app->menubar.open = -1;
    if (wm_add(&app->wm, prompt_new(app->canvas_w, app->canvas_h, title, label, initial, maxlen, numeric)))
        app->prompt_kind = kind;
}

static int primary_part(const App *app, PartRef *out) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = arrange_selection(&app->arrange, &app->song, refs, ARR_MAX_SEL + 1);
    if (n == 0) return 0;
    *out = refs[0];                                           /* the last clicked comes first */
    return 1;
}

static void rename_track(App *app) {
    int track = app->arrange.selected;
    if (track < 0 || track >= app->song.ntracks) return;
    app->prompt_track = track;
    ask_text(app, PK_TRACK_NAME, "Rename Track", "Track name:", app->song.tracks[track].name, NAME_MAX_LEN - 1, 0);
}

static void edit_channel(App *app) {
    int track = app->arrange.selected;
    if (track < 0 || track >= app->song.ntracks) return;
    char now[8];
    snprintf(now, sizeof now, "%d", app->song.tracks[track].channel + 1);
    app->prompt_track = track;
    ask_text(app, PK_CHANNEL, "Track Channel", "MIDI channel (1-16), for every note on the track:", now, 2, 1);
}

static void rename_part(App *app) {
    PartRef ref;
    if (!primary_part(app, &ref)) return;
    app->prompt_track = ref.track;
    app->prompt_part = ref.part;
    ask_text(app, PK_PART_NAME, "Rename Part", "Part name:", app->song.tracks[ref.track].parts[ref.part].name, NAME_MAX_LEN - 1, 0);
}

static void repeat_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    if (selected_parts(app, refs, ARR_MAX_SEL + 1) == 0) return;
    ask_text(app, PK_REPEAT, "Repeat Parts", "Number of copies:", "1", 2, 1);
}

static void edit_quantize(App *app) {
    char strength[8], dont[8];
    snprintf(strength, sizeof strength, "%d", app->strength);
    snprintf(dont, sizeof dont, "%d", app->dont_quantize);
    app->editing_tempo = 0;
    app->menubar.open = -1;
    const PromptField fields[] = {
        {"Strength, 0-100 (%):", strength, 3},
        {"Skip notes within (ticks):", dont, 4},
    };
    if (wm_add(&app->wm, prompt_fields_new(app->canvas_w, app->canvas_h, "Edit Quantize", fields, 2, 1)))
        app->prompt_kind = PK_QUANTIZE;
}

static void beep_pitch_dialog(App *app) {
    if (app->beep_failed) return;
    char accent[8], normal[8];
    snprintf(accent, sizeof accent, "%d", app->beep_accent_hz);
    snprintf(normal, sizeof normal, "%d", app->beep_normal_hz);
    app->editing_tempo = 0;
    app->menubar.open = -1;
    if (wm_add(&app->wm, prompt2_new(app->canvas_w, app->canvas_h, "Beep Pitch",
                                     "First beat of a bar (Hz, 100-8000):", accent, 4,
                                     "Other beats (Hz, 100-8000):", normal, 4)))
        app->prompt_kind = PK_BEEP;
}

/* The book's Metronome box: the MIDI click's channel and its notes and velocities. The fields are laid out
 * two to a row, the accent pair first. */
static void metronome_dialog(App *app) {
    char accent_note[4], accent_vel[4], note[4], vel[4], channel[4];
    snprintf(accent_note, sizeof accent_note, "%d", app->click.accent_note);
    snprintf(accent_vel, sizeof accent_vel, "%d", app->click.accent_velocity);
    snprintf(note, sizeof note, "%d", app->click.note);
    snprintf(vel, sizeof vel, "%d", app->click.velocity);
    snprintf(channel, sizeof channel, "%d", app->click.channel + 1);
    const PromptField fields[] = {
        {"Accent note (0-127):", accent_note, 3},
        {"Accent vel (1-127):", accent_vel, 3},
        {"Other note (0-127):", note, 3},
        {"Other vel (1-127):", vel, 3},
        {"MIDI channel (1-16):", channel, 2},
    };
    app->editing_tempo = 0;
    app->menubar.open = -1;
    if (wm_add(&app->wm, prompt_fields_new(app->canvas_w, app->canvas_h, "Metronome", fields, 5, 1)))
        app->prompt_kind = PK_METRONOME;
}

static void preferences_dialog(App *app) {
    app->editing_tempo = 0;
    app->menubar.open = -1;
    PrefsValues now;
    memset(&now, 0, sizeof now);
    now.tips = app->tips.enabled;
    now.remember_zoom = app->prefs.remember_zoom;
    now.reverse_scroll = app->prefs.reverse_scroll;
    now.play_last = app->prefs.play_last;
    now.play_selection = app->prefs.play_selection;
    now.vsync = app->prefs.vsync;
    now.autosave_minutes = app->prefs.autosave_minutes;
    now.rec_offset_ms = app->prefs.rec_offset_ms;
    snprintf(now.audio_device, sizeof now.audio_device, "%s", app->prefs.audio_device);
    snprintf(now.audio_input, sizeof now.audio_input, "%s", app->prefs.audio_input);
    now.audio_frames = app->prefs.audio_frames;
    now.audio_available = app->audio_configure != NULL && !app->beep_failed;
    if (now.audio_available && app->audio_count && app->audio_name) {
        int n = app->audio_count(app->audio_ud);
        for (int i = 0; i < n && now.ndevices < PREFS_DEVICES_MAX; i++) {
            const char *name = app->audio_name(app->audio_ud, i);
            if (name && name[0]) snprintf(now.devices[now.ndevices++], sizeof now.devices[0], "%s", name);
        }
    }
    if (now.audio_available && app->audio_in_count && app->audio_in_name) {
        int n = app->audio_in_count(app->audio_ud);
        for (int i = 0; i < n && now.ninputs < PREFS_DEVICES_MAX; i++) {
            const char *name = app->audio_in_name(app->audio_ud, i);
            if (name && name[0]) snprintf(now.inputs[now.ninputs++], sizeof now.inputs[0], "%s", name);
        }
    }
    wm_add(&app->wm, prefsdialog_new(app->canvas_w, app->canvas_h, &now));
}

static void keys_dialog(App *app) {
    app->editing_tempo = 0;
    app->menubar.open = -1;
    wm_add(&app->wm, keysdialog_new(app->canvas_w, app->canvas_h, &app->keys, &app->keysets));
}

static void apply_drum_prompt(App *app, char text[PROMPT_MAX_FIELDS][PROMPT_TEXT]);
static void apply_tempo_prompt(App *app, char text[PROMPT_MAX_FIELDS][PROMPT_TEXT]);
static void tell_user(App *app, const char *message);

static void apply_prompt(App *app, char text[PROMPT_MAX_FIELDS][PROMPT_TEXT]) {                       /* (not const: a pointer to an array of const is not what gcc takes for one of char) */
    int track = app->prompt_track, part = app->prompt_part;
    switch (app->prompt_kind) {
    case PK_TRACK_NAME:
        if (track < 0 || track >= app->song.ntracks || strcmp(app->song.tracks[track].name, text[0]) == 0 || !begin_edit(app)) break;
        snprintf(app->song.tracks[track].name, NAME_MAX_LEN, "%s", text[0]);
        break;
    case PK_PART_NAME:
        if (track < 0 || track >= app->song.ntracks || part < 0 || part >= app->song.tracks[track].nparts) break;
        if (strcmp(app->song.tracks[track].parts[part].name, text[0]) == 0 || !begin_edit(app)) break;
        snprintf(app->song.tracks[track].parts[part].name, NAME_MAX_LEN, "%s", text[0]);
        break;
    case PK_CHANNEL: {
        int channel = atoi(text[0]);
        if (channel < 1) channel = 1;
        if (channel > 16) channel = 16;
        if (track < 0 || track >= app->song.ntracks || app->song.tracks[track].channel == channel - 1 || !begin_edit(app)) break;
        arr_set_track_channel(&app->song.tracks[track], channel - 1);
        break;
    }
    case PK_BEEP: {
        int accent = atoi(text[0]), normal = atoi(text[1]);
        app->beep_accent_hz = accent < 100 ? 100 : accent > 8000 ? 8000 : accent;
        app->beep_normal_hz = normal < 100 ? 100 : normal > 8000 ? 8000 : normal;
        if (app->beep_pitch) app->beep_pitch(app->beep_ud, app->beep_accent_hz, app->beep_normal_hz);
        if (app->beep_sink) {                               /* let the new pitch be heard: one of each, as a bar starts */
            const uint8_t high[3] = {0x99, 76, 112};
            app->beep_sink(app->beep_ud, high, 3);
        }
        break;
    }
    case PK_METRONOME: {
        int channel = atoi(text[4]), accent_note = atoi(text[0]), accent_vel = atoi(text[1]);
        int note = atoi(text[2]), vel = atoi(text[3]);
        app->click.channel = channel < 1 ? 0 : channel > 16 ? 15 : channel - 1;
        app->click.accent_note = accent_note < 0 ? 0 : accent_note > 127 ? 127 : accent_note;
        app->click.accent_velocity = accent_vel < 1 ? 1 : accent_vel > 127 ? 127 : accent_vel;
        app->click.note = note < 0 ? 0 : note > 127 ? 127 : note;
        app->click.velocity = vel < 1 ? 1 : vel > 127 ? 127 : vel;
        carry_on(app);                                                    /* the click that is playing takes the new notes */
        break;
    }
    case PK_QUANTIZE: {
        int strength = atoi(text[0]), dont = atoi(text[1]);
        if (strength < 0) strength = 0;
        if (strength > 100) strength = 100;
        if (dont < 0) dont = 0;
        if (dont > app->song.ppqn * 4) dont = app->song.ppqn * 4;     /* more than a bar means "never quantize" */
        app->strength = strength;                                    /* settings, not song data: no undo step */
        app->dont_quantize = dont;
        break;
    }
    case PK_MARKER: marker_apply(app, text[0]); break;
    case PK_LANE_CC: {
        Panel *top = NULL;
        for (Panel *q = wm_find(&app->wm, PANEL_KEY); q; q = NULL)           /* the one the question was asked from, if it is still open */
            top = editor_edits(q, app->prompt_track, app->prompt_part) ? q : NULL;
        int v = atoi(text[0]);
        if (top) keyedit_set_lane(top, (Lane){LANE_CONTROLLER, v < 0 ? 0 : v > 127 ? 127 : v});
        break;
    }
    case PK_CLIP_GAIN: {                                                       /* "-3.5", "+2", "6" or "-inf", in dB: every selected audio clip gets it, one undo step */
        int tenths;
        if (strncasecmp(text[0], "-inf", 4) == 0) tenths = CLIP_GAIN_MIN;
        else {
            char *end = NULL;
            double db = strtod(text[0], &end);
            if (end == text[0]) { tell_user(app, "Type the gain as a number of decibels, like -3.5 or +2."); break; }
            tenths = (int)lround(db * 10.0);
            if (tenths < CLIP_GAIN_MIN) tenths = CLIP_GAIN_MIN;
            if (tenths > CLIP_GAIN_MAX) tenths = CLIP_GAIN_MAX;
        }
        set_clip_gain(app, tenths);
        break;
    }
    case PK_TRACK_DELAY: {
        int v = atoi(text[0]);
        edit_map(app, track_delay_fn, &(SwingEdit){track, v < -500 ? 500 : v > 500 ? -500 : -v});   /* (shown as later = plus; stored as how early the MIDI goes) */
        break;
    }
    case PK_LOGICAL: apply_logical(app, text); break;
    case PK_CROSSFADE: {
        PartRef refs[ARR_MAX_SEL + 1];
        int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
        if (n < 2 || !begin_edit(app)) break;
        int pairs = arr_crossfade_touching(&app->song, refs, n, atoi(text[0]) * 1000, crossfade_file_seconds, app);
        end_edit(app, pairs > 0);
        if (pairs > 0) audio_refresh(app);
        else tell_user(app, "No two of the selected audio regions touch, end to start, on the same track.");
        break;
    }
    case PK_AUDIO_DELAY: {
        int v = atoi(text[0]);
        edit_map(app, audio_delay_fn, &(SwingEdit){track, v < -500 ? -500 : v > 500 ? 500 : v});
        audio_refresh(app);
        break;
    }
    case PK_TRACK_SWING: {
        int v = atoi(text[0]);
        if (v != 0) v = v < SWING_MIN ? SWING_MIN : v > SWING_MAX ? SWING_MAX : v;        /* 0 or a real amount; 1-49 become straight (50) */
        edit_map(app, track_swing_fn, &(SwingEdit){track, v});
        break;
    }
    case PK_REPEAT: {
        PartRef refs[ARR_MAX_SEL + 1];
        int n = selected_parts(app, refs, ARR_MAX_SEL + 1), copies = atoi(text[0]);
        if (copies < 1) copies = 1;
        if (n == 0 || !begin_edit(app)) break;
        end_edit(app, arr_repeat_parts(&app->song, refs, n, copies) > 0);
        break;
    }
    case PK_TEMPO_CHANGE: apply_tempo_prompt(app, text); break;
    case PK_PART_POSITION: apply_part_position(app, text); break;
    default: apply_drum_prompt(app, text); break;
    }
}

static void undo_redo(App *app, int redo) {
    touch_finish_all(app, song_position(app));                  /* (automation being written is made part of the song first: it is what Undo would take back) */
    int carry_on = app->player.playing && !app->recording;      /* a song that plays carries on with the old or new one, as an edit would */
    if (!carry_on) stop(app, 0);
    unsigned char arms[MTK_MAX_TRACKS], params[MTK_MAX_TRACKS], lanes[MTK_MAX_TRACKS];                         /* which audio tracks are armed is not part of the song's history: it is carried across */
    int narms = app->song.ntracks < MTK_MAX_TRACKS ? app->song.ntracks : MTK_MAX_TRACKS;
    for (int i = 0; i < narms; i++) { arms[i] = (unsigned char)(app->song.tracks[i].rec_arm != 0); params[i] = (unsigned char)app->song.tracks[i].auto_param; lanes[i] = (unsigned char)app->song.tracks[i].midi_lane; }
    int ok = redo ? history_redo(&app->history, &app->song) : history_undo(&app->history, &app->song);
    if (ok) for (int i = 0; i < narms && i < app->song.ntracks; i++) app->song.tracks[i].rec_arm = (app->song.tracks[i].audio || app->prefs.multirecord) && arms[i];
    if (ok) for (int i = 0; i < narms && i < app->song.ntracks; i++) { app->song.tracks[i].auto_param = params[i]; app->song.tracks[i].midi_lane = lanes[i]; }
    if (ok) for (int i = 0; i < app->song.ntracks; i++) app->song.tracks[i].auto_live = 0;
    if (ok && carry_on) app->live_dirty = 1;
    if (ok) {                        /* the song object was replaced: panels' selections mean nothing now */
        arrange_song_replaced(&app->arrange);
        wm_song_replaced(&app->wm);
        wm_prune(&app->wm, app);
    }
}

/* Every edit takes an undo step first, so that is where a song that is playing learns it is about to change: the transport carries on with
 * the new song a moment later (live_sync). A step that is dropped because nothing changed takes that back. */
int app_push_undo(App *app) {
    int ok = history_push(&app->history, &app->song);
    app->live_prev_dirty = app->live_dirty;
    if (ok && app->player.playing && !app->recording) app->live_dirty = 1;
    return ok;
}
void app_drop_undo(App *app) {
    history_drop_last(&app->history);
    app->live_dirty = app->live_prev_dirty;
}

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

void app_open_master(App *app) {
    Panel *existing = wm_find(&app->wm, PANEL_MASTER);
    if (existing) { wm_raise(&app->wm, existing); return; }
    wm_add(&app->wm, masteredit_new(window_rect(app, 130, 90, 300, 240)));
}

void app_open_mixer(App *app) {
    Panel *existing = wm_find(&app->wm, PANEL_MIXER);
    if (existing) { wm_raise(&app->wm, existing); return; }
    int strips[256], n = mixeredit_strips(&app->song, strips, 256);
    int w = n * 62 + 2;
    wm_add(&app->wm, mixeredit_new(window_rect(app, 90, 50, w < 200 ? 200 : w > 760 ? 760 : w, 330)));
}

void app_open_inspector(App *app) {
    Panel *existing = wm_find(&app->wm, PANEL_INSPECTOR);
    if (existing) { wm_raise(&app->wm, existing); return; }
    wm_add(&app->wm, inspector_new(window_rect(app, 180, 110, INSP_COL_PART + INSP_CELL_W + 24, INSP_HEADER_H + PP_COUNT * INSP_ROW_H + 40)));
}

/* The part an editor opened from the menu should show: the selected one, else the
 * first part of the selected track. */
static void selected_part(const App *app, int *track, int *part) {
    *track = app->arrange.selected;
    *part = app->arrange.selected_part >= 0 ? app->arrange.selected_part : 0;
}

/* -- tempo changes -------------------------------------------------------------- */

enum { TE_SEGMENT, TE_ADD, TE_EDIT, TE_DELETE, TE_DELETE_SET };
typedef struct { int op, index, tick; double bpm; int ramp; const int *set; int nset; } TempoEdit;          /* ramp: 1 glides to the next change, 0 jumps, -1 leaves it as it is */

/* The change itself, on a song. 0 if it asks for something that cannot be done, or changes nothing worth an undo step. */
static int do_tempo_edit(Song *s, const TempoEdit *e) {
    switch (e->op) {
    case TE_SEGMENT: {                                       /* the typed tempo: the change in force at that tick */
        s->tempos[song_tempo_index_at(s, e->tick)].bpm = tempo_clamp(e->bpm);
        return 1;
    }
    case TE_ADD: return song_set_tempo(s, e->tick, e->bpm);
    case TE_EDIT: {
        if (e->index < 0 || e->index >= s->ntempos) return 0;
        int ramp = e->ramp < 0 ? s->tempos[e->index].ramp : e->ramp != 0;
        if (e->index + 1 >= s->ntempos && e->ramp >= 0) ramp = s->tempos[e->index].ramp;   /* the last change has nothing to glide to */
        if (e->index == 0) {
            if (s->tempos[0].bpm == tempo_clamp(e->bpm) && s->tempos[0].ramp == ramp) return 0;
            s->tempos[0].bpm = tempo_clamp(e->bpm);
            s->tempos[0].ramp = ramp;
            return 1;
        }
        if (s->tempos[e->index].tick == e->tick && s->tempos[e->index].bpm == tempo_clamp(e->bpm) && s->tempos[e->index].ramp == ramp) return 0;
        if (!song_remove_tempo(s, e->index) || !song_set_tempo(s, e->tick, e->bpm)) return 0;     /* moved: out, and in at its new place, gliding as it did */
        song_set_tempo_ramp(s, song_tempo_index_at(s, e->tick), ramp);
        return 1;
    }
    case TE_DELETE: return song_remove_tempo(s, e->index);
    case TE_DELETE_SET: {                                      /* several at once, from the last so the indices hold; the first is never taken */
        int removed = 0;
        for (int k = 0; k < e->nset; k++) {                      /* (ascending in, so descending out) */
            int i = e->set[e->nset - 1 - k];
            if (i >= 1 && i < s->ntempos && song_remove_tempo(s, i)) removed++;
        }
        return removed > 0;
    }
    default: return 0;
    }
}

/* One undo step. The running schedule and position maths belong to the old tempo map and bar lines (the click is
 * made from them), so a change while playing restarts from where the song is. */
typedef int (*MapEdit)(Song *song, const void *arg);

static int edit_map(App *app, MapEdit fn, const void *arg) {
    if (app->recording) return 0;
    int ok = app_push_undo(app);                    /* a song that plays carries on with the change (where a track plays and how late it sounds included) */
    if (ok && !fn(&app->song, arg)) { app_drop_undo(app); ok = 0; }
    return ok;
}

typedef struct { int track, part, dstart, dlength; } RegionEdit;
static int region_edit_fn(Song *s, const void *arg) {
    const RegionEdit *e = arg;
    PartRef ref = {e->track, e->part};
    int changed = 0;
    if (e->dlength) changed += arr_resize_parts(s, &ref, 1, e->dlength) > 0;          /* the end first: a start trim shortens by what it cuts */
    if (e->dstart) changed += arr_trim_parts(s, &ref, 1, e->dstart) > 0;
    return changed;
}
int app_edit_region(App *app, int track, int part, int dstart, int dlength) {
    if (track < 0 || track >= app->song.ntracks || part < 0 || part >= app->song.tracks[track].nparts) return 0;
    return edit_map(app, region_edit_fn, &(RegionEdit){track, part, dstart, dlength});
}

static int tempo_edit_fn(Song *s, const void *arg) { return do_tempo_edit(s, arg); }
static int edit_tempo_map(App *app, const TempoEdit *e) { return edit_map(app, tempo_edit_fn, e); }

int app_commit_tempo(App *app, const char *text) {
    if (app->recording || !text || !text[0] || app->song.ntempos == 0) return 0;
    char *end = NULL;
    double bpm = strtod(text, &end);
    if (end == text || *end != 0) return 0;                  /* "nonsense", "1.2.3", "" */
    /* The Tempo field shows the tempo where the song is, so what is typed changes that one. */
    return edit_tempo_map(app, &(TempoEdit){TE_SEGMENT, 0, song_position(app), bpm, -1, NULL, 0});
}

void app_tempo_prompt(App *app, int index) {
    const Song *s = &app->song;
    if (app->recording || index >= s->ntempos) return;
    int tick = index >= 0 ? s->tempos[index].tick : song_position(app);
    BarPos at;
    song_bar_at(s, tick, &at);
    char bar_text[12], beat_text[4], tempo_text[16];
    snprintf(bar_text, sizeof bar_text, "%d", at.bar + 1);
    snprintf(beat_text, sizeof beat_text, "%d", at.beat + 1);
    snprintf(tempo_text, sizeof tempo_text, "%.2f", index >= 0 ? s->tempos[index].bpm : song_bpm_at(s, tick));
    app->editing_tempo = 0;
    app->menubar.open = -1;
    app->prompt_track = index;
    PromptField fields[4];
    int n = 0;
    char ramp_text[2] = {index >= 0 && s->tempos[index].ramp ? '1' : '0', 0};
    if (index != 0) {                                        /* the first change is always at the very start */
        fields[n++] = (PromptField){"Bar:", bar_text, 5};
        fields[n++] = (PromptField){"Beat:", beat_text, 2};
    }
    fields[n++] = (PromptField){index == 0 ? "Tempo at the start (20-300):" : "Tempo (20-300):", tempo_text, 6};
    if (index >= 0 && index + 1 < s->ntempos) fields[n++] = (PromptField){"Glide to the next (1 yes, 0 jump):", ramp_text, 1};    /* the last change has nothing to glide to */
    if (wm_add(&app->wm, prompt_fields_new(app->canvas_w, app->canvas_h, index < 0 ? "Add Tempo Change" : "Tempo Change",
                                           fields, n, 0)))
        app->prompt_kind = PK_TEMPO_CHANGE;
}

static void apply_tempo_prompt(App *app, char text[PROMPT_MAX_FIELDS][PROMPT_TEXT]) {
    int index = app->prompt_track;
    const char *tempo_text = index == 0 ? text[0] : text[2];
    int ramp = -1;
    if (index >= 0 && index + 1 < app->song.ntempos) ramp = text[index == 0 ? 1 : 3][0] == '1';       /* (the glide field follows the tempo) */
    char *end = NULL;
    double bpm = strtod(tempo_text, &end);
    if (end == tempo_text || *end != 0) return;              /* not a number: nothing changes */
    if (index == 0) { edit_tempo_map(app, &(TempoEdit){TE_EDIT, 0, 0, bpm, ramp, NULL, 0}); return; }
    int bar = atoi(text[0]), beat = atoi(text[1]);
    if (bar < 1) bar = 1;
    if (bar > 99999) bar = 99999;
    BarPos in_bar;
    song_bar_at(&app->song, song_bar_start(&app->song, bar - 1), &in_bar);
    if (beat < 1) beat = 1;
    if (beat > in_bar.num) beat = in_bar.num;                    /* the last beat of that bar */
    int tick = in_bar.bar_start + (beat - 1) * in_bar.beat_ticks;
    if (index > 0 && tick == 0) { tell_user(app, "The first tempo is the one at the very start: edit that one instead."); return; }
    edit_tempo_map(app, &(TempoEdit){index < 0 ? TE_ADD : TE_EDIT, index, tick, bpm, ramp, NULL, 0});
}

/* A change made in the tempo lane: index -1 adds one at `tick`, otherwise change `index` goes to `tick` and `bpm` (the first stays at the start). */
int app_set_tempo_point(App *app, int index, int tick, double bpm) {
    if (app->recording) return 0;
    if (index < 0 && tick == 0) index = 0;
    if (index == 0) tick = 0;
    return edit_tempo_map(app, &(TempoEdit){index < 0 ? TE_ADD : TE_EDIT, index, tick, bpm, -1, NULL, 0});
}

void app_delete_tempos(App *app, const int *indices, int n) {
    if (app->recording || n <= 0) return;
    edit_tempo_map(app, &(TempoEdit){TE_DELETE_SET, 0, 0, 0, -1, indices, n});
}

void app_delete_tempo(App *app, int index) {
    if (index < 1) return;                                   /* the song always starts with a tempo */
    edit_tempo_map(app, &(TempoEdit){TE_DELETE, index, 0, 0, -1, NULL, 0});
}

/* -- play parameters ---------------------------------------------------------------- */

typedef struct { int track, part, which, value; } ParamEdit;

static int param_edit_fn(Song *s, const void *arg) {
    const ParamEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks) return 0;
    Track *t = &s->tracks[e->track];
    PlayParams *set = &t->play;
    if (e->part >= 0) {
        if (e->part >= t->nparts) return 0;
        set = &t->parts[e->part].play;
    }
    return playparam_set(set, e->which, e->value, s->ppqn);          /* 0, so no undo step, when nothing changes */
}

/* Bank, Program and Volume are heard as they are chosen (the book: so a patch can be picked by ear): what the part (or track)
 * sends at its start goes to the output at once. */
void app_preview_stop(App *app) {
    if (!app->preview_on) return;
    app->preview_on = 0;
    send_on_track(app, app->preview_track, (uint8_t[]){(uint8_t)(0x80 | app->preview_channel), (uint8_t)app->preview_pitch, 0}, 3);
}

void app_preview_note(App *app, int track, int part, int pitch) {
    app_preview_stop(app);
    if (!app->player.sink || track < 0 || track >= app->song.ntracks || pitch < 0 || pitch > 127) return;
    const Track *t = &app->song.tracks[track];
    int channel = t->channel;
    if (part >= 0 && part < t->nparts && t->parts[part].nnotes > 0) channel = t->parts[part].notes[0].channel;
    Event e = {0, 3, {(uint8_t)(0x90 | (channel & 15)), (uint8_t)pitch, (uint8_t)(app->new_velocity > 0 ? app->new_velocity : 80)}};
    if (t->drum) drum_map_apply(&app->song.drum_map, &e);
    send_on_track(app, track, e.b, 3);
    app->preview_track = track;
    app->preview_on = 1;
    app->preview_pitch = e.b[1];
    app->preview_channel = e.b[0] & 15;
}

static void audition_patch(App *app, int track, int part) {
    if (!app->player.sink) return;
    Event ev[64];
    int n = song_patch_events(&app->song, track, part, ev, 64);
    for (int i = 0; i < n; i++) send_on_track(app, track, ev[i].b, ev[i].len);
}

void app_mix_set(App *app, int track, int which, int value, int first) {
    if (app->recording || track < 0 || track >= app->song.ntracks || (which != PP_VOLUME && which != PP_PAN) || value < 0) return;
    if (first && !history_push(&app->history, &app->song)) return;
    Track *t = &app->song.tracks[track];
    if (!playparam_set(&t->play, which, value, app->song.ppqn) && !first) return;
    value = value > 127 ? 127 : value;
    uint8_t msg[3] = {(uint8_t)(0xB0 | (t->channel & 15)), (uint8_t)(which == PP_PAN ? 10 : 7), (uint8_t)value};          /* heard at once, on the track's own output */
    send_on_track(app, track, msg, 3);
    if (app->player.playing && !app->recording) { app->live_dirty = 1; app->live_last = 0; }
}

void app_mix_button(App *app, int track, int solo) {
    if (app->recording) return;
    if (solo) toggle_solo(app, track); else toggle_mute(app, track);
}

void app_set_play_param(App *app, int track, int part, int which, int value) {
    if (edit_map(app, param_edit_fn, &(ParamEdit){track, part, which, value}) && which >= PP_BANK) audition_patch(app, track, part);
}

/* Freeze Play Parameters: what the selected parts play, with their parameters and their track's, becomes what they hold. With
 * no part selected, every part of the selected track. */
static int freeze_scope_has_params(const App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = arrange_selection(&app->arrange, &app->song, refs, ARR_MAX_SEL + 1);
    if (n == 0) {
        int t = app->arrange.selected;
        if (t < 0 || t >= app->song.ntracks) return 0;
        if (!playparams_neutral(&app->song.tracks[t].play)) return 1;
        for (int i = 0; i < app->song.tracks[t].nparts; i++) if (!playparams_neutral(&app->song.tracks[t].parts[i].play)) return 1;
        return 0;
    }
    for (int i = 0; i < n; i++) {
        const Track *t = &app->song.tracks[refs[i].track];
        if (!playparams_neutral(&t->play) || !playparams_neutral(&t->parts[refs[i].part].play)) return 1;
    }
    return 0;
}

static void freeze_play(App *app) {
    if (app->recording || !freeze_scope_has_params(app)) return;
    PartRef refs[ARR_MAX_SEL + 1];
    int n = arrange_selection(&app->arrange, &app->song, refs, ARR_MAX_SEL + 1);
    if (!begin_edit(app)) return;
    int changed = 0, failed = 0;
    if (n == 0) {
        int r = playparams_freeze(&app->song, app->arrange.selected, NULL, 0);
        if (r < 0) failed = 1; else changed += r;
    }
    for (int i = 0; i < n; i++) {                                   /* each track once, with all its selected parts */
        int track = refs[i].track, seen = 0;
        for (int k = 0; k < i; k++) if (refs[k].track == track) seen = 1;
        if (seen) continue;
        int parts[ARR_MAX_SEL + 1], np = 0;
        for (int k = 0; k < n; k++) if (refs[k].track == track) parts[np++] = refs[k].part;
        int r = playparams_freeze(&app->song, track, parts, np);
        if (r < 0) failed = 1; else changed += r;
    }
    end_edit(app, changed > 0);
    if (failed) tell_user(app, "Out of memory: some parts could not be frozen.");
}

/* -- Part Info: the filter, and a part's start and end typed ---------------------------- */

typedef struct { int track, part; PartFilter filter; } FilterEdit;

static int filter_edit_fn(Song *s, const void *arg) {
    const FilterEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || e->part < 0 || e->part >= s->tracks[e->track].nparts) return 0;
    Part *p = &s->tracks[e->track].parts[e->part];
    if (memcmp(&p->filter, &e->filter, sizeof p->filter) == 0) return 0;
    p->filter = e->filter;
    return 1;
}

static void apply_part_filter(App *app, const PartFilter *filter) {
    edit_map(app, filter_edit_fn, &(FilterEdit){app->prompt_track, app->prompt_part, *filter});
}

static void part_info(App *app) {
    PartRef ref;
    if (app->recording || !primary_part(app, &ref)) return;
    const Part *p = &app->song.tracks[ref.track].parts[ref.part];
    app->editing_tempo = 0;
    app->menubar.open = -1;
    app->prompt_track = ref.track;
    app->prompt_part = ref.part;
    wm_add(&app->wm, partinfo_new(app->canvas_w, app->canvas_h, p->name, &p->filter));
}

typedef struct { int track, part, start, length; } PositionEdit;

static int position_edit_fn(Song *s, const void *arg) {
    const PositionEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || e->part < 0 || e->part >= s->tracks[e->track].nparts) return 0;
    Part *p = &s->tracks[e->track].parts[e->part];
    if (p->start == e->start && p->length == e->length) return 0;
    p->start = e->start;
    p->length = e->length;
    return 1;
}

/* A part's start and end as bar, beat and tick (all from the song's own bars), typed. */
static void part_position(App *app) {
    PartRef ref;
    if (app->recording || !primary_part(app, &ref)) return;
    const Part *p = &app->song.tracks[ref.track].parts[ref.part];
    BarPos a, b;
    song_bar_at(&app->song, p->start, &a);
    song_bar_at(&app->song, part_end(p), &b);
    char v[6][12];
    snprintf(v[0], sizeof v[0], "%d", a.bar + 1); snprintf(v[1], sizeof v[1], "%d", a.beat + 1); snprintf(v[2], sizeof v[2], "%d", a.tick);
    snprintf(v[3], sizeof v[3], "%d", b.bar + 1); snprintf(v[4], sizeof v[4], "%d", b.beat + 1); snprintf(v[5], sizeof v[5], "%d", b.tick);
    const PromptField fields[] = {
        {"Start bar:", v[0], 5}, {"End bar:", v[3], 5},
        {"Start beat:", v[1], 2}, {"End beat:", v[4], 2},
        {"Start tick:", v[2], 4}, {"End tick:", v[5], 4},
    };
    app->editing_tempo = 0;
    app->menubar.open = -1;
    app->prompt_track = ref.track;
    app->prompt_part = ref.part;
    if (wm_add(&app->wm, prompt_fields_new(app->canvas_w, app->canvas_h, "Part Position", fields, 6, 1)))
        app->prompt_kind = PK_PART_POSITION;
}

/* bar, beat and tick (1-based bar and beat) to a tick, with beat and tick brought inside their bar and beat. */
static int ticks_of(const Song *s, int bar, int beat, int tick) {
    BarPos in_bar;
    if (bar < 1) bar = 1;
    if (bar > 99999) bar = 99999;
    song_bar_at(s, song_bar_start(s, bar - 1), &in_bar);
    if (beat < 1) beat = 1;
    if (beat > in_bar.num) beat = in_bar.num;
    if (tick < 0) tick = 0;
    if (tick >= in_bar.beat_ticks) tick = in_bar.beat_ticks - 1;
    return in_bar.bar_start + (beat - 1) * in_bar.beat_ticks + tick;
}

static void apply_part_position(App *app, char text[PROMPT_MAX_FIELDS][PROMPT_TEXT]) {
    int start = ticks_of(&app->song, atoi(text[0]), atoi(text[2]), atoi(text[4]));
    int end = ticks_of(&app->song, atoi(text[1]), atoi(text[3]), atoi(text[5]));
    if (end <= start) { tell_user(app, "A part must end after it starts."); return; }
    if (app->prompt_track >= 0 && app->prompt_track < app->song.ntracks && app->prompt_part >= 0 && app->prompt_part < app->song.tracks[app->prompt_track].nparts) {
        Part moved = app->song.tracks[app->prompt_track].parts[app->prompt_part];          /* an audio region ends where its file does, if it is moved to start here */
        moved.start = start;
        int room = audio_part_max_length(&app->song, app->audio, &moved);
        if (room != INT_MAX && end - start > room) end = start + room;
    }
    edit_map(app, position_edit_fn, &(PositionEdit){app->prompt_track, app->prompt_part, start, end - start});
}

/* -- time signature changes ------------------------------------------------------- */

typedef struct { int op, index, bar, num, den; } SigEdit;
enum { SE_SET, SE_DELETE };

static int do_sig_edit(Song *s, const void *arg) {
    const SigEdit *e = arg;
    if (e->op == SE_DELETE) return song_remove_signature(s, e->index);
    int have = song_sig_index_at(s, e->bar);
    int exact = have >= 0 && s->sigs[have].bar == e->bar;                    /* one already starts at this bar */
    if (e->index <= 0 && e->bar == 0) {                                       /* the song's opening signature */
        if (s->nsigs == 0 ? (e->num == 4 && e->den == 4) : (s->sigs[0].num == e->num && s->sigs[0].den == e->den)) return 0;
        return song_set_signature(s, 0, e->num, e->den);
    }
    if (e->index > 0) {                                                      /* an existing one, perhaps moved */
        if (e->index >= s->nsigs) return 0;
        if (s->sigs[e->index].bar == e->bar && s->sigs[e->index].num == e->num && s->sigs[e->index].den == e->den) return 0;
        return song_remove_signature(s, e->index) && song_set_signature(s, e->bar, e->num, e->den);
    }
    if (exact && s->sigs[have].num == e->num && s->sigs[have].den == e->den) return 0;      /* nothing new */
    return song_set_signature(s, e->bar, e->num, e->den);
}

static void signature_prompt(App *app, int index, int at_bar);
void app_signature_prompt(App *app, int index) { signature_prompt(app, index, -1); }

/* index >= 0 edits that change; -1 adds one, at `at_bar` (0-based) or, if that is negative, where the song position is. */
static void signature_prompt(App *app, int index, int at_bar) {
    const Song *s = &app->song;
    if (app->recording || index >= s->nsigs) return;
    BarPos at;
    song_bar_at(s, at_bar >= 0 ? song_bar_start(s, at_bar) : song_position(app), &at);
    int bar = index >= 0 ? s->sigs[index].bar : at.bar;
    int num = index >= 0 ? s->sigs[index].num : at.num, den = index >= 0 ? s->sigs[index].den : at.den;
    app->editing_tempo = 0;
    app->menubar.open = -1;
    app->prompt_track = index;
    wm_add(&app->wm, sigdialog_new(app->canvas_w, app->canvas_h, index < 0 ? "Add Signature Change" : "Time Signature", index != 0, bar + 1, num, den));
}

/* The answer of the Time Signature dialog: change `index` (-1: a new one) to bar (1-based, as typed), num and den. */
static void apply_signature(App *app, int index, int bar_typed, int num, int den) {
    int at = index;
    if (!sig_valid(num, den)) { tell_user(app, "A time signature has 1 to 32 beats in a bar, and each beat is a 1, 2, 4, 8, 16 or 32nd note."); return; }
    int bar = index == 0 ? 0 : bar_typed - 1;
    if (bar < 0) bar = 0;
    if (bar > 99999) bar = 99999;
    if (at > 0 && bar == 0) { tell_user(app, "The first signature is the one at the very start: edit that one instead."); return; }
    edit_map(app, do_sig_edit, &(SigEdit){SE_SET, index, bar, num, den});
}

void app_delete_signature(App *app, int index) {
    if (index < 1) return;                                   /* the song always starts in some signature */
    edit_map(app, do_sig_edit, &(SigEdit){SE_DELETE, index, 0, 0, 0});
}

static void tempo_key(App *app, int key) {
    size_t n = strlen(app->tempo_buf);
    int digit = -1;
    if (key >= SDLK_0 && key <= SDLK_9) digit = key - SDLK_0;
    else if (key >= SDLK_KP_1 && key <= SDLK_KP_9) digit = key - SDLK_KP_1 + 1;
    else if (key == SDLK_KP_0) digit = 0;

    if (digit >= 0 && n + 1 < 7) { app->tempo_buf[n] = (char)('0' + digit); app->tempo_buf[n + 1] = 0; }
    else if ((key == SDLK_PERIOD || key == SDLK_KP_PERIOD) && n + 1 < 7) { app->tempo_buf[n] = '.'; app->tempo_buf[n + 1] = 0; }
    else if (key == SDLK_BACKSPACE && n) app->tempo_buf[n - 1] = 0;
    else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
        app_commit_tempo(app, app->tempo_buf);
        app->editing_tempo = 0;
    } else if (key == SDLK_ESCAPE) app->editing_tempo = 0;
}

/* The pane's fader or knob: set an audio track's volume (which 0, tenths of a dB) or pan (1). The first change of a drag is the undo step; what is heard follows at once. */
/* -- writing automation by moving the fader or knob while the song plays ----------------------------------------------------------- */

/* A pass of writing on one control of one track. What is written is kept here, not in the song, while it goes on: the track's own value is set by the control as it moves (so it is heard at once) and the lane is
 * ignored by the mixer (Track.auto_live), so that the song's snapshots and the undo history are never half a pass. At the end the lane is made from what was there and what was written, as one undo step. */
typedef struct TouchSession {
    int track, param, mode;
    int released;                    /* Latch and Write: the control has been let go of (it goes on writing the value it had) */
    int orig_static;                 /* the control's value before the pass, where Touch glides back to if the lane was empty */
    AutoPoint *orig; int norig;      /* the lane as it was */
    AutoPoint *rec; int nrec, crec;  /* what was written, one point to a tick in time order */
} TouchSession;

#define TOUCH_GLIDE_S 0.5            /* Touch: seconds from the control's release back to the lane that was there */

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
static void gain_release(App *app, int track, int which) {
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

static void touch_finish_all(App *app, int end_tick) {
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

static void set_track_gain(App *app, int track, int which, int value, int first) {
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
static void tool_erase(App *app, int track, int part, int first) {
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
static void tool_glue(App *app, int track, int part) {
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
static void tool_mute(App *app, int track, int part) {
    if (app->recording || track < 0 || track >= app->song.ntracks || part < 0 || part >= app->song.tracks[track].nparts) return;
    arrange_select(&app->arrange, &(PartRef){track, part}, 1);
    mute_parts(app);
}

/* The scissors: the part clicked is cut at the tick (one undo step). */
static void tool_split(App *app, int track, int part, int tick) {
    if (app->recording || track < 0 || track >= app->song.ntracks || part < 0 || part >= app->song.tracks[track].nparts || !begin_edit(app)) return;
    PartRef ref = {track, part};
    int cut = arr_split_parts(&app->song, &ref, 1, tick);
    end_edit(app, cut > 0);
    if (cut > 0) audio_refresh(app);
}

/* The fade tool dragged a fade of an audio region to `us` microseconds (flags: bit 0 the fade out, bit 1 the first change of the drag, which takes the undo step). A fade that starts inside an earlier region
 * (or an earlier region's fade out that ends inside a later one) is a crossfade: the two regions get the same length, held to the overlap, and an equal-power curve, which keeps the loudness. */
static void fade_edit(App *app, int track, int part, int us, int flags) {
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

static void auto_edit(App *app, int track) {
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
static void set_clip_gain(App *app, int tenths) {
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
static void set_clip_fades(App *app, const FadeValues *fv) {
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

static void toggle_mute(App *app, int track) {
    if (track < 0 || track >= app->song.ntracks) return;
    if (!history_push(&app->history, &app->song)) return;
    app->song.tracks[track].mute = !app->song.tracks[track].mute;
    player_apply_mutes(&app->player, &app->song);              /* heard at once, without restarting anything */
    audio_refresh(app);
}

static void toggle_solo(App *app, int track) {
    if (track < 0 || track >= app->song.ntracks || !history_push(&app->history, &app->song)) return;
    app->song.tracks[track].solo = !app->song.tracks[track].solo;
    player_apply_mutes(&app->player, &app->song);
    audio_refresh(app);
}

static void button(App *app, int which) {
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


/* -- files, and the questions that come with them --------------------------- */

enum { ASK_NONE, ASK_UNSAVED, ASK_OVERWRITE, ASK_NOTICE, ASK_REVERT, ASK_DRUM_OFF, ASK_EXPORT_CLIP, ASK_CLEAN_AUDIO };
enum { THEN_NONE, THEN_NEW, THEN_OPEN, THEN_QUIT };

int app_dirty(const App *app) { return app->history.edits != app->saved_edits; }

static const char *base_name(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static void ask(App *app, int kind, const char *message, int n, const char *const *labels, int def, int cancel) {
    app->editing_tempo = 0;
    app->menubar.open = -1;
    if (wm_add(&app->wm, alert_new(app->canvas_w, app->canvas_h, "Trak92", message, n, labels, def, cancel)))
        app->ask = kind;
}

static void notice(App *app, const char *what, const char *path, const char *why) {
    char message[512];
    snprintf(message, sizeof message, "Could not %s \"%s\": %s.", what, base_name(path), why ? why : "unknown error");
    static const char *const ok[] = {"OK"};
    ask(app, ASK_NOTICE, message, 1, ok, 0, 0);
}

static void tell_user(App *app, const char *message) {
    static const char *const ok[] = {"OK"};
    ask(app, ASK_NOTICE, message, 1, ok, 0, 0);
}

/* -- the drum map ------------------------------------------------------------ */

/* The track the drum commands are about: the one in the front Drum Edit, else the selected track. */
static int drum_target(App *app) {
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
static void set_track_type(App *app, int track, int type) {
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

static void toggle_drum_track(App *app) {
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

static void name_drum_sound(App *app) {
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

static void standard_drum_map(App *app) {
    if (app->song.ntracks == 0 || !begin_edit(app)) return;
    drum_map_standard(&app->song.drum_map);
}

/* Apply the answers of the drum prompts. Everything that can be refused is checked before the song is touched, so a
 * refusal leaves no half-made change and no undo step. */
static void apply_drum_prompt(App *app, char text[PROMPT_MAX_FIELDS][PROMPT_TEXT]) {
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
static void default_dir(const App *app, char *out, size_t size) {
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

static void show_file_dialog(App *app, int mode, const char *dir, const char *name) {
    app->editing_tempo = 0;
    app->menubar.open = -1;
    app->file_mode = mode;
    wm_add(&app->wm, filedialog_new(app->canvas_w, app->canvas_h, mode, dir, name));
}

/* The song's name without its extension: the file it is saved in, else the MIDI file it came from, else "Untitled". */
static void stem_of(const App *app, char *out, size_t size) {
    const char *from = app->path[0] ? app->path : app->origin[0] ? app->origin : "Untitled";
    snprintf(out, size, "%s", base_name(from));
    char *dot = strrchr(out, '.');
    if (dot && (filedialog_is_song_name(dot) || filedialog_is_midi_name(dot))) *dot = 0;
}

static void show_save_as(App *app) {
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

static void perform(App *app, int then, const char *path) {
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

/* A copy as a MIDI file (format 1, or format 0 in one track). Loops are written as the notes they play and a part's
 * mute is dropped, which a MIDI file cannot hold. The document, its name and whether it is "changed" are untouched. */
/* The audio tracks as one stereo WAV: the whole song (between the song start and end markers, if they are set), or between the locators. Rendered at once with the same mixer as playback, at the audio device's rate (44.1 kHz with none); the MIDI tracks are not in it.
 * First the mix is measured (nothing is written). With "Normalise Audio Export" on, it is scaled so that its loudest sample is at full scale, however loud or quiet it was. Otherwise it goes as it is, unless it is over full
 * scale: then you choose between stopping, cutting off what is over (clipping), and scaling it down to fit. */
/* -- long jobs ------------------------------------------------------------------------------------------------------------ */

/* A job that can take a while runs in the middle of an event: it reports its progress here. The window for it appears only if the job is still going after job.delay seconds
 * (a short one never flashes it), and the pump lets the window be drawn and hear Cancel. Returns 1 to go on, 0 once Cancel was asked for. */
#define JOB_DELAY 0.4
#define JOB_REPAINT 0.05

static void job_begin(App *app, const char *title) {
    app->job.on = 1;
    app->job.began = clock_now();
    app->job.last = 0;
    if (app->job.delay <= 0) app->job.delay = JOB_DELAY;
    snprintf(app->job.title, sizeof app->job.title, "%s", title);
    app->job.label[0] = 0;
    app->job.panel = NULL;
}

static void job_end(App *app) {
    if (app->job.panel) wm_remove(&app->wm, app->job.panel);
    app->job.panel = NULL;
    app->job.on = 0;
}

static int job_progress(void *ud, double fraction) {
    App *app = ud;
    if (!app->job.on) return 1;
    double now = clock_now();
    if (!app->job.panel) {
        if (now - app->job.began < app->job.delay) return 1;
        app->job.panel = progressdialog_new(app->canvas_w, app->canvas_h, app->job.title);
        if (!app->job.panel) return 1;
        wm_add(&app->wm, app->job.panel);
    } else if (now - app->job.last < JOB_REPAINT && fraction < 1.0) return !progressdialog_cancelled(app->job.panel);       /* (not painted again yet, but a Cancel is always heard) */
    app->job.last = now;
    progressdialog_set(app->job.panel, app->job.label, fraction);
    if (app->pump) app->pump(app->pump_ud);
    return !progressdialog_cancelled(app->job.panel);
}

int app_job_progress(App *app, double fraction) { return job_progress(app, fraction); }

/* One render of the export, under a progress window; "cancelled" is not a failure to tell the user about (they asked). */
static int run_audio_export(App *app, const char *label, int locators, double gain, const char *path, AudioExportResult *r, const char **err) {
    int rate = app->engine ? audio_engine_rate(app->engine) : 44100;
    snprintf(app->job.label, sizeof app->job.label, "%s", label);
    return audio_export(&app->song, app->audio, rate, locators ? app->left_loc : app->song_start, locators ? app->right_loc : app->song_end, gain, path, r, err, job_progress, app);
}

static int export_audio_with(App *app, const char *path, int locators, double gain) {
    const char *err = NULL;
    AudioExportResult r;
    int own = !app->job.on;                                                       /* (the measuring pass before it may have begun the job already) */
    if (own) job_begin(app, "Export Audio Mix");
    int ok = run_audio_export(app, "Writing the file...", locators, gain, path, &r, &err);
    if (own) job_end(app);
    if (!ok) { if (!err || strcmp(err, "cancelled") != 0) notice(app, "export", path, err); return 0; }
    char message[300] = "";
    if (r.clipped > 0) snprintf(message, sizeof message, "The mix is louder than full scale in places (up to %.1f dB over), and was cut off there in the file.", 20.0 * log10(r.peak));
    else if (!app->told_midi_export) {
        for (int t = 0; t < app->song.ntracks && !message[0]; t++)
            if (!app->song.tracks[t].audio) for (int j = 0; j < app->song.tracks[t].nparts; j++) if (app->song.tracks[t].parts[j].nnotes) { snprintf(message, sizeof message, "The file has the audio tracks only: the MIDI tracks are played by your instruments, so they are not in it."); break; }
        if (message[0]) app->told_midi_export = 1;
    }
    if (message[0]) tell_user(app, message);
    return 1;
}

#define NORMAL_PEAK 0.9999                       /* "full scale", a hair under it, so that rounding to 24 bits cannot cut anything */

static int export_audio(App *app, const char *path, int locators) {
    const char *err = NULL;
    AudioExportResult r;
    job_begin(app, "Export Audio Mix");
    int ok = run_audio_export(app, "Measuring the mix...", locators, 1.0, NULL, &r, &err);
    if (!ok) { job_end(app); if (!err || strcmp(err, "cancelled") != 0) notice(app, "export", path, err); return 0; }
    if (app->prefs.export_normalise || r.peak <= 1.0f) {                         /* (the same window goes on through the second pass) */
        int done = export_audio_with(app, path, locators, app->prefs.export_normalise ? (r.peak > 0 ? NORMAL_PEAK / r.peak : 1.0) : 1.0);
        job_end(app);
        return done;
    }
    job_end(app);
    snprintf(app->export_path, sizeof app->export_path, "%s", path);
    app->export_locators = locators;
    app->export_peak = r.peak;
    char message[300];
    snprintf(message, sizeof message, "The mix goes %.1f dB over full scale. Stop the export, clip it (cut off what is over), or normalise it (lower all of it to fit)?", 20.0 * log10(r.peak));
    static const char *const labels[] = {"Stop", "Clip", "Normalise"};
    ask(app, ASK_EXPORT_CLIP, message, 3, labels, 2, 0);
    return 1;
}

static int export_to(App *app, const char *path) {
    const char *err = NULL;
    if (app->exporting == EXPORT_WAV || app->exporting == EXPORT_WAV_LOCATORS) {
        int locators = app->exporting == EXPORT_WAV_LOCATORS;
        app->exporting = EXPORT_NONE;
        return export_audio(app, path, locators);
    }
    int format0 = app->exporting == EXPORT_FORMAT0;
    app->exporting = EXPORT_NONE;
    int ok = format0 ? smf_save_format0(&app->song, path, &err) : smf_save(&app->song, path, &err);
    if (!ok) { notice(app, "export", path, err); return 0; }
    return 1;
}

static void show_export(App *app, int kind) {
    char dir[1024], name[300];
    default_dir(app, dir, sizeof dir);
    stem_of(app, name, sizeof name - 16);
    int wav = kind == EXPORT_WAV || kind == EXPORT_WAV_LOCATORS;
    strcat(name, wav ? (kind == EXPORT_WAV_LOCATORS ? " (locators).wav" : ".wav") : kind == EXPORT_FORMAT0 ? " (format 0).mid" : ".mid");
    show_file_dialog(app, wav ? FILE_EXPORT_WAV : FILE_EXPORT, dir, name);
    app->exporting = kind;                                    /* after show_file_dialog: it does not reset it */
}

/* The audio of a song being merged in: each file its regions play is copied into this project's Audio folder under a new name (one copy however many regions use it), and the
 * regions are pointed at the copies, so nothing depends on the other project staying where it is. The names are relative to the folder the file is in. A file that cannot be
 * copied (it is not there, or not a WAV this program plays) leaves its regions with no file: silent, rather than playing whatever shares the name here. Returns how many files that was. */
static int merge_audio(App *app, Song *src, const char *path) {
    char folder[1100];
    dir_of(path, folder, sizeof folder);
    enum { MAX_FILES = 256 };
    static char from[MAX_FILES][AUDIO_FILE_MAX], to[MAX_FILES][AUDIO_FILE_MAX];            /* (a name, and its copy: empty if it could not be made) */
    int n = 0, failed = 0;
    for (int t = 0; t < src->ntracks; t++) {
        if (!src->tracks[t].audio) continue;
        for (int i = 0; i < src->tracks[t].nparts; i++) {
            Part *part = &src->tracks[t].parts[i];
            if (!part->file[0]) continue;
            int k = 0;
            while (k < n && strcmp(from[k], part->file) != 0) k++;
            if (k == n && n < MAX_FILES) {
                snprintf(from[n], sizeof from[n], "%s", part->file);
                to[n][0] = 0;
                char full[1300];
                const char *err = NULL;
                if (af_name_ok(part->file)) {
                    snprintf(full, sizeof full, "%s/%s", folder, part->file);
                    if (!af_import(app->audio, full, to[n], sizeof to[n], &err)) to[n][0] = 0;
                }
                if (!to[n][0]) failed++;
                n++;
            }
            if (k < n) snprintf(part->file, sizeof part->file, "%s", to[k]);
            else { part->file[0] = 0; failed++; }                                          /* (more files than it keeps track of) */
        }
    }
    return failed;
}

/* Add another file's tracks to this song, as one undo step. The song's tempo map stays. */
static void merge_file(App *app, const char *path) {
    app->merging = 0;
    if (app->recording) return;
    Song src;
    const char *err = NULL;
    if (!mtk_open_any(path, &src, NULL, NULL, &err)) { notice(app, "import", path, err); return; }
    if (src.ntracks == 0) { song_free(&src); notice(app, "import", path, "the file has no tracks"); return; }
    if (!app_push_undo(app)) { song_free(&src); return; }
    int failed = merge_audio(app, &src, path);
    int first = app->song.ntracks, added = arr_merge_song(&app->song, &src);
    song_free(&src);
    if (added <= 0) { app_drop_undo(app); return; }
    app->arrange.selected = first;
    arrange_select_none(&app->arrange);
    arrange_show_track(&app->arrange, first);
    for (int i = app->wm.n - 1; i >= 0; i--) {                 /* part editors find their part by position: close them */
        Panel *p = app->wm.panels[i];
        if (p->kind == PANEL_KEY || p->kind == PANEL_DRUM) wm_remove(&app->wm, p);
    }
    wm_song_replaced(&app->wm);
    if (failed > 0) {
        char message[256];
        snprintf(message, sizeof message, "%d audio file%s of \"%.60s\" could not be copied in (missing, or not a WAV this program plays): %s regions are silent.", failed, failed == 1 ? "" : "s", base_name(path), failed == 1 ? "its" : "their");
        tell_user(app, message);
    }
}

static void revert(App *app) {
    if (!app->path[0] || !app_dirty(app)) return;
    char message[512];
    snprintf(message, sizeof message, "Discard the changes to \"%s\" and go back to the last saved version?", app->title);
    static const char *const labels[] = {"Cancel", "Revert"};
    ask(app, ASK_REVERT, message, 2, labels, 0, 0);
}

static int save_to(App *app, const char *path) {
    const char *err = NULL;
    MtkMarks marks;
    marks_of(app, &marks);
    char dir[1100];
    dir_of(path, dir, sizeof dir);
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) { notice(app, "save", path, "the project folder could not be made"); return 0; }
    const char *names[256];
    int used = song_audio_names(&app->song, names, 256);
    int audio_was_going = app->engine && app->player.playing && audio_engine_playing(app->engine);
    if (audio_was_going) audio_drop(app);                                       /* (the files are about to move: the engine lets go of them first) */
    int relocated = af_relocate(app->audio, dir, names, used);
    if (audio_was_going) audio_play_from(app, player_position(&app->player, &app->song), 0.0);
    if (!relocated) { notice(app, "save", path, "the audio files could not be copied into the project"); return 0; }     /* the audio goes in with the song */
    if (!mtk_save(&app->song, &marks, path, &err)) { notice(app, "save", path, err); return 0; }
    if (path != app->path) snprintf(app->path, sizeof app->path, "%s", path);
    app->origin[0] = 0;                                    /* it has a file of its own now */
    set_title(app, app->path);
    app->saved_edits = app->history.edits;
    prefs_add_recent(&app->prefs, app->path);
    app_save_prefs(app);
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
    const char *any[1];
    if (song_audio_names(&app->song, any, 1) > 0 && !in_project(app->path)) { show_save_as(app); return; }       /* audio needs a project folder of its own: this song is loose, so it is saved as a project */
    if (save_to(app, app->path)) saved(app);
    else app->then = THEN_NONE;
}

/* -- clearing out unused audio ------------------------------------------------------------------------------------------- */

/* The files in the project's Audio folder that no region of the song uses, nor of anything Undo or Redo can still bring back (every snapshot in the history is looked through):
 * those are the only ones that can go without losing something a key press can reach. */
typedef struct { char (*names)[AUDIO_FILE_MAX]; int n, cap; } NameSet;

static void names_add_song(NameSet *set, const Song *song) {
    for (int t = 0; t < song->ntracks; t++)
        for (int p = 0; p < song->tracks[t].nparts; p++) {
            const char *file = song->tracks[t].parts[p].file;
            if (!file[0]) continue;
            int have = 0;
            for (int i = 0; i < set->n && !have; i++) have = strcmp(set->names[i], file) == 0;
            if (have) continue;
            if (set->n == set->cap) {
                char (*bigger)[AUDIO_FILE_MAX] = realloc(set->names, (size_t)(set->cap ? set->cap * 2 : 32) * sizeof *set->names);
                if (!bigger) return;
                set->names = bigger;
                set->cap = set->cap ? set->cap * 2 : 32;
            }
            snprintf(set->names[set->n++], AUDIO_FILE_MAX, "%s", file);
        }
}

/* The unused files (a malloc'd list; *total their bytes), or -1 if it cannot be made. */
static int unused_audio(const App *app, AudioFileInfo **unused, long long *total) {
    *unused = NULL;
    *total = 0;
    AudioFileInfo *all = NULL;
    int n = af_list(app->audio, &all);
    if (n <= 0) { free(all); return n < 0 ? -1 : 0; }
    NameSet used = {0};
    names_add_song(&used, &app->song);
    for (int i = 0; i < app->history.npast; i++) names_add_song(&used, &app->history.past[i]);
    for (int i = 0; i < app->history.nfuture; i++) names_add_song(&used, &app->history.future[i]);
    int kept = 0;
    for (int i = 0; i < n; i++) {
        int in_use = 0;
        for (int k = 0; k < used.n && !in_use; k++) in_use = strcmp(used.names[k], all[i].name) == 0;
        if (in_use) continue;
        all[kept++] = all[i];
        *total += all[i].bytes;
    }
    free(used.names);
    if (kept == 0) { free(all); return 0; }
    *unused = all;
    return kept;
}

static void clean_audio_ask(App *app) {
    if (app->recording || !app->audio || af_in_session(app->audio) || !af_base(app->audio)[0]) return;
    AudioFileInfo *unused;
    long long total;
    int n = unused_audio(app, &unused, &total);
    free(unused);
    if (n <= 0) { tell_user(app, "There are no unused audio files in this project's Audio folder."); return; }
    char message[300];
    snprintf(message, sizeof message, "%d audio file%s (%.1f MB) in this project's Audio folder %s used by nothing in the song, nor by anything Undo can bring back. Move %s to the Trash?",
             n, n == 1 ? "" : "s", (double)total / 1e6, n == 1 ? "is" : "are", n == 1 ? "it" : "them");
    static const char *const labels[] = {"Cancel", "Move to Trash"};
    ask(app, ASK_CLEAN_AUDIO, message, 2, labels, 1, 0);
}

static void clean_audio(App *app) {
    AudioFileInfo *unused;
    long long total;
    int n = unused_audio(app, &unused, &total);
    if (n <= 0 || !app->trash) { free(unused); return; }
    audio_drop(app);                                                              /* (the engine lets go of its files first, and every file is closed) */
    af_forget(app->audio);
    int moved = 0, failed = 0;
    long long freed = 0;
    for (int i = 0; i < n; i++) {
        char path[1500];
        const char *err = NULL;
        snprintf(path, sizeof path, "%s/%s", af_base(app->audio), unused[i].name);
        if (app->trash(path, &err)) { moved++; freed += unused[i].bytes; } else failed++;
    }
    free(unused);
    audio_refresh(app);
    char message[200];
    if (failed) snprintf(message, sizeof message, "%d file%s moved to the Trash; %d could not be.", moved, moved == 1 ? "" : "s", failed);
    else snprintf(message, sizeof message, "%d file%s (%.1f MB) moved to the Trash.", moved, moved == 1 ? "" : "s", (double)freed / 1e6);
    tell_user(app, message);
}

static void answered(App *app, int kind, int button) {
    switch (kind) {
    case ASK_UNSAVED:
        if (button == 0) { int then = app->then; app->then = THEN_NONE; perform(app, then, app->open_path); }   /* Don't Save */
        else if (button == 1) app->then = THEN_NONE;                                                          /* Cancel */
        else save(app);                                                                                       /* Save */
        break;
    case ASK_DRUM_OFF:
        if (button != 0 && app->prompt_track >= 0 && app->prompt_track < app->song.ntracks && begin_edit(app))
            end_edit(app, drum_track_to_midi(&app->song, app->prompt_track, button == 2));
        break;
    case ASK_EXPORT_CLIP:                                                        /* Stop, Clip, Normalise */
        if (button == 1) export_audio_with(app, app->export_path, app->export_locators, 1.0);
        else if (button == 2) export_audio_with(app, app->export_path, app->export_locators, app->export_peak > 0 ? NORMAL_PEAK / app->export_peak : 1.0);
        break;
    case ASK_CLEAN_AUDIO:                                                        /* Cancel, Move to Trash */
        if (button == 1) clean_audio(app);
        break;
    case ASK_REVERT:
        if (button == 1) {
            char path[1024];
            snprintf(path, sizeof path, "%s", app->path);          /* perform() rewrites app->path from its argument */
            perform(app, THEN_OPEN, path);
        }
        break;
    case ASK_OVERWRITE:
        if (button == 1 && app->exporting) {
            export_to(app, app->save_path);
        } else if (button == 1) {
            if (save_to(app, app->save_path)) saved(app);
            else app->then = THEN_NONE;
        } else {                                       /* back to the dialog, not out of the whole thing */
            char dir[1024];
            dir_of(app->save_path, dir, sizeof dir);
            if (!app->exporting && in_project(app->save_path)) dir_of(dir, dir, sizeof dir);                      /* (the dialog was in the folder the project would be made in) */
            show_file_dialog(app, app->exporting == EXPORT_WAV || app->exporting == EXPORT_WAV_LOCATORS ? FILE_EXPORT_WAV : app->exporting ? FILE_EXPORT : FILE_SAVE, dir, base_name(app->save_path));
        }
        break;
    default: break;
    }
}

static void import_audio_file(App *app, const char *path);

static void chosen(App *app, int mode, const char *path) {
    if (mode == FILE_OPEN && app->merging) { merge_file(app, path); return; }
    if (mode == FILE_OPEN) { request(app, THEN_OPEN, path); return; }
    if (mode == FILE_AUDIO) { import_audio_file(app, path); return; }
    char project[1200];
    if (mode == FILE_SAVE && !app->exporting) { project_path(path, project, sizeof project); path = project; }        /* a song is saved in a folder of its own */
    struct stat st;
    if (stat(path, &st) == 0) {
        snprintf(app->save_path, sizeof app->save_path, "%s", path);
        char message[512];
        snprintf(message, sizeof message, "\"%s\" already exists. Do you want to replace it?", base_name(path));
        static const char *const labels[] = {"Cancel", "Replace"};
        ask(app, ASK_OVERWRITE, message, 2, labels, 0, 0);
        return;
    }
    if (app->exporting) { export_to(app, path); return; }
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
    Panel *prompt = wm_find(&app->wm, PANEL_PROMPT);
    char text[PROMPT_MAX_FIELDS][PROMPT_TEXT];
    int answer = prompt ? prompt_result(prompt, NULL, 0) : 0;
    if (answer) {
        for (int i = 0; i < PROMPT_MAX_FIELDS; i++) {
            text[i][0] = 0;
            if (answer > 0) prompt_field_result(prompt, i, text[i], sizeof text[i]);
        }
        wm_remove(&app->wm, prompt);
        if (answer > 0) apply_prompt(app, text);
        app->prompt_kind = PK_NONE;
    }
    Panel *sigd = wm_find(&app->wm, PANEL_SIG);
    int sig_answer = sigd ? sigdialog_result(sigd) : 0;
    if (sig_answer) {
        if (sig_answer > 0) {
            int bar, num, den;
            sigdialog_values(sigd, &bar, &num, &den);
            apply_signature(app, app->prompt_track, bar, num, den);
        }
        wm_remove(&app->wm, sigd);
    }
    Panel *duck = wm_find(&app->wm, PANEL_DUCK);
    int duck_answer = duck ? duckdialog_result(duck) : 0;
    if (duck_answer) {
        if (duck_answer > 0) {
            DuckEdit e = {app->prompt_track, {0}, 0};
            duckdialog_values(duck, &e.duck);
            e.threshold = duckdialog_threshold(duck);
            edit_map(app, track_duck_fn, &e);
        }
        wm_remove(&app->wm, duck);
    }
    Panel *fades = wm_find(&app->wm, PANEL_FADES);
    int fades_answer = fades ? fadedialog_result(fades) : 0;
    if (fades_answer) {
        if (fades_answer > 0) {
            FadeValues fv = {0, 0, 0, 0};
            fadedialog_values(fades, &fv);
            set_clip_fades(app, &fv);
        }
        wm_remove(&app->wm, fades);
    }
    Panel *keys = wm_find(&app->wm, PANEL_KEYS);
    int keys_answer = keys ? keysdialog_result(keys) : 0;
    if (keys_answer) {
        if (keys_answer > 0) {
            keysdialog_keymap(keys, &app->keys, &app->keysets);
            keys_to_prefs(app);
            sync_shortcut_text(app);
            app_save_prefs(app);
        }
        wm_remove(&app->wm, keys);
    }
    Panel *prefs = wm_find(&app->wm, PANEL_PREFS);
    int prefs_answer = prefs ? prefsdialog_result(prefs) : 0;
    if (prefs_answer) {
        if (prefs_answer > 0) {
            PrefsValues got;
            memset(&got, 0, sizeof got);
            prefsdialog_values(prefs, &got);
            app->tips.enabled = got.tips != 0;
            if (!app->tips.enabled) tips_dismiss(&app->tips);
            app->prefs.remember_zoom = got.remember_zoom != 0;
            app->prefs.reverse_scroll = got.reverse_scroll != 0;
            app->prefs.play_last = got.play_last != 0;
            app->prefs.play_selection = got.play_selection != 0;
            app->prefs.vsync = got.vsync != 0;                  /* (main.c applies it to the screen on the next pass: no restart) */
            app->prefs.autosave_minutes = got.autosave_minutes;
            app->prefs.rec_offset_ms = got.rec_offset_ms;
            app->last_autosave = clock_now();               /* a fresh interval for a new setting */
            if (got.audio_available && app->audio_configure &&
                (strcmp(got.audio_device, app->prefs.audio_device) != 0 || strcmp(got.audio_input, app->prefs.audio_input) != 0 || got.audio_frames != app->prefs.audio_frames)) {
                int r = app->audio_configure(app->audio_ud, got.audio_device, got.audio_input, got.audio_frames);
                if (r == 1 || r == 2) {                      /* as asked (or the input not): remembered, so that an input that is plugged in later is used */
                    snprintf(app->prefs.audio_device, sizeof app->prefs.audio_device, "%s", got.audio_device);
                    snprintf(app->prefs.audio_input, sizeof app->prefs.audio_input, "%s", got.audio_input);
                    app->prefs.audio_frames = got.audio_frames;
                    if (r == 2) tell_user(app, "That audio input could not be used, so the output's own inputs are in use instead.");
                } else if (r == 0) {                         /* that output would not open: the default is in use, and is what is remembered */
                    app->prefs.audio_device[0] = 0;
                    snprintf(app->prefs.audio_input, sizeof app->prefs.audio_input, "%s", got.audio_input);
                    app->prefs.audio_frames = got.audio_frames;
                    tell_user(app, "That audio output could not be opened. The system default is being used instead.");
                } else {
                    tell_user(app, "No audio output could be opened, so the beep is silent. The MIDI click still works.");
                }
            }
            app_save_prefs(app);
        }
        wm_remove(&app->wm, prefs);
    }
    Panel *pick = wm_find(&app->wm, PANEL_PICKER);
    int pick_answer = pick ? picker_result(pick) : 0;
    if (pick_answer) {
        int row = picker_selected(pick);
        wm_remove(&app->wm, pick);
        if (pick_answer > 0 && row >= 0 && row < app->pick_n) apply_pick(app, row);
        app->pick_kind = PICK_NONE;
    }
    Panel *info = wm_find(&app->wm, PANEL_PARTINFO);
    int info_answer = info ? partinfo_result(info) : 0;
    if (info_answer) {
        if (info_answer > 0) {
            PartFilter f;
            partinfo_filter(info, &f);
            wm_remove(&app->wm, info);
            if (app->prompt_track < 0) { set_input_filter(app, &f); app_save_prefs(app); }
            else apply_part_filter(app, &f);
        } else wm_remove(&app->wm, info);
    }
    Panel *dialog = wm_find(&app->wm, PANEL_FILE);
    char path[1100];
    int result = dialog ? filedialog_result(dialog, path, sizeof path) : 0;
    if (result) {
        wm_remove(&app->wm, dialog);
        if (result < 0) { app->then = THEN_NONE; app->exporting = EXPORT_NONE; app->merging = 0; }   /* cancelling Save As abandons the open/quit it was part of */
        else chosen(app, app->file_mode, path);
    }
}

void app_open_file(App *app, const char *path) {
    if (wm_modal(&app->wm) || !path || !path[0]) return;
    request(app, THEN_OPEN, path);
}

void app_action(App *app, int action) {
    if (wm_modal(&app->wm)) return;                     /* answer the dialog first */
    if (action < A_MARKER_ADD || action > A_MARKER_DELETE) app->marker_ctx = -1;      /* (a right-click's place is for the marker commands only) */
    switch (action) {
    case A_QUIT: request(app, THEN_QUIT, NULL); break;
    case A_NEW: request(app, THEN_NEW, NULL); break;
    case A_OPEN: case A_MERGE: {
        char dir[1024];
        default_dir(app, dir, sizeof dir);
        app->merging = action == A_MERGE;
        show_file_dialog(app, FILE_OPEN, dir, NULL);
        break;
    }
    case A_REVERT: revert(app); break;
    case A_SAVE: save(app); break;
    case A_SAVE_AS: show_save_as(app); break;
    case A_IMPORT_AUDIO:
        if (!app->recording) {
            char dir[1024];
            default_dir(app, dir, sizeof dir);
            show_file_dialog(app, FILE_AUDIO, dir, NULL);
        }
        break;
    case A_CLEAN_AUDIO: clean_audio_ask(app); break;
    case A_EXPORT0: show_export(app, EXPORT_FORMAT0); break;
    case A_EXPORT_MIDI: show_export(app, EXPORT_FORMAT1); break;
    case A_EXPORT_AUDIO: if (!app->recording && song_has_audio_regions(&app->song)) show_export(app, EXPORT_WAV); break;
    case A_EXPORT_AUDIO_LOCATORS: if (!app->recording && song_has_audio_regions(&app->song) && app->right_loc > app->left_loc) show_export(app, EXPORT_WAV_LOCATORS); break;
    case A_KEY_EDIT: { int t, p; selected_part(app, &t, &p); app_open_key_edit(app, t, p); break; }
    case A_DRUM_EDIT: { int t, p; selected_part(app, &t, &p); app_open_drum_edit(app, t, p); break; }
    case A_LIST_EDIT: app_open_list_edit(app); break;
    case A_MASTER: app_open_master(app); break;
    case A_INSPECTOR: app_open_inspector(app); break;
    case A_MIXER: {                                            /* X: shows the Mixer, or hides it if it is there */
        Panel *mixer = wm_find(&app->wm, PANEL_MIXER);
        if (mixer) wm_remove(&app->wm, mixer); else app_open_mixer(app);
        break;
    }
    case A_FREEZE_PLAY: freeze_play(app); break;
    case A_PART_INFO: part_info(app); break;
    case A_PART_POSITION: part_position(app); break;
    case A_TEMPO_ADD: app_tempo_prompt(app, -1); break;
    case A_SIG_ADD: app_signature_prompt(app, -1); break;
    case A_MASTER_EDIT: {
        int kind, i = masteredit_selected(wm_top(&app->wm), app, &kind);
        if (i < 0) break;
        if (kind == MASTER_TEMPO) app_tempo_prompt(app, i);
        else app_signature_prompt(app, i);
        break;
    }
    case A_MASTER_DELETE: {
        int kind, i = masteredit_selected(wm_top(&app->wm), app, &kind);
        if (kind == MASTER_TEMPO) app_delete_tempo(app, i);
        else app_delete_signature(app, i);
        break;
    }
    case A_UNDO: undo_redo(app, 0); break;
    case A_REDO: undo_redo(app, 1); break;
    case A_MODE_NEW: app->rec_mode = REC_NEW; break;
    case A_MODE_MERGE: app->rec_mode = REC_MERGE; break;
    case A_MODE_REPLACE: app->rec_mode = REC_REPLACE; break;
    case A_ARM: app->armed = !app->armed; break;
    case A_PUNCH_IN: toggle_punch(app, BTN_PUNCH_IN); break;
    case A_PUNCH_OUT: toggle_punch(app, BTN_PUNCH_OUT); break;
    case A_MULTIRECORD:                                         /* several MIDI tracks at once: their A boxes arm them; off, only the selected one records */
        if (app->recording) break;
        app->prefs.multirecord = !app->prefs.multirecord;
        if (!app->prefs.multirecord) for (int t = 0; t < app->song.ntracks; t++) if (!app->song.tracks[t].audio) app->song.tracks[t].rec_arm = 0;
        app_save_prefs(app);
        break;
    case A_METRO: app->metronome = !app->metronome; app->player.metronome = app->metronome; carry_on(app); break;
    case A_CYCLE: toggle_cycle(app); break;
    case A_SONG_START: {                                                       /* where Stop and Go to Start return to */
        int at = song_position(app);
        if (app->recording || (app->song_end > 0 && at >= app->song_end)) break;
        app->song_start = at;
        configure_player(app);
        break;
    }
    case A_SONG_END: {                                                         /* where the song ends: playing stops there */
        int at = song_position(app);
        if (app->recording || at <= app->song_start) break;
        app->song_end = at;
        configure_player(app);
        break;
    }
    case A_SONG_CLEAR: app->song_start = app->song_end = 0; configure_player(app); break;
    case A_SET_LEFT: set_locators(app, song_position(app), app->right_loc); carry_on(app); break;
    case A_SET_RIGHT: {
        int at = song_position(app);
        BarPos bp;
        song_bar_at(&app->song, at, &bp);
        set_locators(app, app->left_loc < at ? app->left_loc : at - bp.bar_ticks, at);
        carry_on(app);
        break;
    }
    case A_GOTO_LEFT: if (!app->recording) seek(app, app->left_loc); break;
    case A_ABOUT:
        tell_user(app, "Trak92 v" TRAK92_VERSION ": a linear MIDI and audio sequencer in the spirit of Cubase Audio, with the look of Mac System 7. "
                  "Plain C and SDL2. The type is ChiKareGo2 by Giles Booth (CC BY 4.0), a recreation of Chicago. "
                  "Free software under the GNU General Public License, version 3 or later (see LICENSE). Not affiliated with Apple or Steinberg.");
        break;
    case A_MANUAL: {
        char path[1024], url[1600];
        if (!app->open_url || !manual_find(app->manual_base, path, sizeof path)) {
            tell_user(app, "The user manual was not found beside the program. It is docs/MANUAL.md in the source, and make manual builds it as a page you can open in a browser.");
            break;
        }
        manual_url(path, url, sizeof url);
        app->open_url(url);
        break;
    }
    case A_TYPING: typing_set(app, !app->typing); break;
    case A_STEP_INPUT: app->step_input = !app->step_input; app->step_held = 0; break;
    case A_LANE_VELOCITY: case A_LANE_BEND: case A_LANE_PRESSURE: case A_LANE_PROGRAM: {
        Panel *top = wm_top(&app->wm);
        if (top && top->kind == PANEL_KEY)
            keyedit_set_lane(top, action == A_LANE_BEND ? (Lane){LANE_BEND, 0} : action == A_LANE_PRESSURE ? (Lane){LANE_PRESSURE, 0} :
                                  action == A_LANE_PROGRAM ? (Lane){LANE_PROGRAM, 0} : (Lane){LANE_VELOCITY, 0});
        break;
    }
    case A_LANE_OTHER: {
        Panel *top = wm_top(&app->wm);
        if (!top || top->kind != PANEL_KEY) break;
        char now[8];
        Lane l = keyedit_lane(top);
        snprintf(now, sizeof now, "%d", l.kind == LANE_CONTROLLER ? l.cc : 1);
        app->prompt_track = ((const KeyEdit *)top->data)->track;                  /* which Key Edit the answer is for */
        app->prompt_part = ((const KeyEdit *)top->data)->part;
        ask_text(app, PK_LANE_CC, "Controller Lane", "Controller number (0-127):", now, 3, 1);
        break;
    }
    case A_SYNC_CLOCK: sync_set_on(app, !app->sync_on); break;
    case A_TOOL_MENU: {                                                            /* the palette, where the pointer is */
        int menu = menubar_find(&app->menubar, "Tool");
        if (menu >= 0 && !wm_modal(&app->wm)) {
            app->editing_tempo = 0;
            app->menubar.open = -1;
            app->tool_target = app->mouse_y >= MENU_BAR_H ? wm_panel_at(&app->wm, app->mouse_x, app->mouse_y) : wm_top(&app->wm);       /* the window under the pointer (from the menu bar, the front one) */
            app->tool_target_set = 1;
            sync_menus(app);
            menubar_popup(&app->menubar, menu, app->mouse_x, app->mouse_y);
        }
        break;
    }
    case A_TOOL_POINTER: case A_TOOL_PENCIL: case A_TOOL_ERASER: case A_TOOL_SCISSORS: case A_TOOL_TRIM: case A_TOOL_FADE: case A_TOOL_GLUE: case A_TOOL_MUTE: case A_TOOL_ZOOM: case A_TOOL_BRUSH:
        {
            Panel *tw = tool_window(app);
            int *slot = tool_slot(app, tw), tool = action - A_TOOL_POINTER;
            if (slot) *slot = tool_ok(tw ? tw->kind : 0, tool) ? tool : TOOL_POINTER;                   /* (a tool the window has not: the Pointer) */
            app->tool_target_set = 0;
        }
        break;
    case A_AUTO_VIEW:                                           /* the envelopes: taller tracks, and each audio track's box under its name says volume or pan */
        arrange_set_auto_view(&app->arrange, !app->arrange.auto_view);
        app->arrange.auto_sel_track = -1;
        if (app->arrange.selected >= 0) arrange_show_track(&app->arrange, app->arrange.selected);
        break;
    case A_EXPORT_NORMALISE: app->prefs.export_normalise = !app->prefs.export_normalise; app_save_prefs(app); break;
    case A_TEMPO_LANE: app->arrange.tempo_lane = !app->arrange.tempo_lane; app->prefs.tempo_lane = app->arrange.tempo_lane; app_save_prefs(app); break;
    case A_TRACK_INFO: app->arrange.pane_collapsed = !app->arrange.pane_collapsed; app->prefs.pane_collapsed = app->arrange.pane_collapsed; app_save_prefs(app); break;
    case A_TRACK_INPUT: if (app->arrange.selected >= 0 && app->arrange.selected < app->song.ntracks) open_picker(app, PICK_TRACK_IN, app->arrange.selected); break;
    case A_SYNC_INPUT: open_picker(app, PICK_SYNC, -1); break;
    case A_CLOCK_OUT:
        app->prefs.clock_out = !app->prefs.clock_out;
        app_save_prefs(app);
        if (app->player.playing && app->player.clock && !app->prefs.clock_out) app->player.sink(app->player.sink_ud, (const uint8_t[]){0xFC}, 1);   /* off: tell what follows to stop */
        if (app->prefs.clock_out) app->player.resume_clock_start = 1;     /* on, while playing: it is told where we are and to continue */
        carry_on(app);
        break;
    case A_MARKER_ADD: if (!app->recording && app->nmarkers < MARKER_MAX) marker_prompt(app, -1); app->marker_ctx = -1; break;
    case A_MARKER_RENAME: { int i = marker_at(app); if (i >= 0) marker_prompt(app, i); app->marker_ctx = -1; break; }
    case A_MARKER_DELETE: {
        int i = marker_at(app);
        app->marker_ctx = -1;
        if (i < 0) break;
        for (int j = i; j + 1 < app->nmarkers; j++) app->markers[j] = app->markers[j + 1];
        app->nmarkers--;
        break;
    }
    case A_MARKER_NEXT: { int i = marker_after(app); if (i >= 0 && !app->recording) seek(app, app->markers[i].tick); break; }
    case A_MARKER_PREV: { int i = marker_before(app); if (i >= 0 && !app->recording) seek(app, app->markers[i].tick); break; }
    case A_PLAY_LAST_START: play_from(app, app->last_start); break;
    case A_PLAY_SELECTION: { int at = selection_start(app); if (at >= 0) play_from(app, at); break; }
    case A_GOTO_RIGHT: if (!app->recording) seek(app, app->right_loc); break;
    case A_SOLO: toggle_solo(app, app->arrange.selected); break;
    case A_DRUM_TRACK: toggle_drum_track(app); break;
    case A_DRUM_SOUND: {
        int pitch = drumedit_selected_pitch(app, wm_top(&app->wm)), track = drum_target(app);
        if (pitch >= 0 && track >= 0) app_drum_sound_prompt(app, track, pitch);
        break;
    }
    case A_DRUM_NAME: name_drum_sound(app); break;
    case A_DRUM_STANDARD: standard_drum_map(app); break;
    case A_CUT: case A_COPY: case A_PASTE: case A_SELECT_ALL: {
        Panel *top = wm_top(&app->wm);
        if (top && top->kind == PANEL_KEY) {                 /* in Key Edit the Edit commands are about notes */
            if (action == A_CUT || action == A_COPY) keyedit_copy(app, top, action == A_CUT);
            else if (action == A_PASTE) keyedit_paste(app, top);
            else keyedit_select_all(app, top);
        } else if (top && top->kind == PANEL_DRUM && action == A_SELECT_ALL) {
            drumedit_select_all(app, top);
        } else if (action == A_CUT) cut_parts(app);
        else if (action == A_COPY) copy_parts(app);
        else if (action == A_PASTE) paste_parts(app);
        else select_all_parts(app);
        break;
    }
    case A_NEW_TRACK: new_track(app); break;
    case A_DELETE_TRACK: delete_track(app); break;
    case A_DUPLICATE_TRACK: duplicate_track(app); break;
    case A_PLAY_STOP: button(app, BTN_PLAY); break;
    case A_PLAY: if (!app->player.playing) play_pressed(app); break;
    case A_STOP: app->sync_armed = 0; stop(app, 0); break;
    case A_REWIND: stop(app, 1); break;
    case A_MUTE_TRACK: toggle_mute(app, app->arrange.selected); break;
    case A_KEYS_DIALOG: keys_dialog(app); break;
    case A_NEW_FOLDER: new_folder(app); break;
    case A_TRACK_INDENT: shift_track(app, 1); break;
    case A_TRACK_OUTDENT: shift_track(app, -1); break;
    case A_UNGROUP_FOLDER: ungroup_folder(app); break;
    case A_TRACK_UP: move_track(app, -1); break;
    case A_TRACK_DOWN: move_track(app, 1); break;
    case A_RENAME_TRACK: rename_track(app); break;
    case A_TRACK_CHANNEL: edit_channel(app); break;
    case A_MIDI_OUTPUT: open_picker(app, PICK_OUTPUT, -1); break;
    case A_MIDI_INPUT: open_picker(app, PICK_INPUT, -1); break;
    case A_INPUT_FILTER:                                       /* the Part Info dialog again, for what is dropped before it is recorded or heard */
        if (app->recording) break;
        app->editing_tempo = 0;
        app->menubar.open = -1;
        app->prompt_track = -1;
        wm_add(&app->wm, partinfo_new(app->canvas_w, app->canvas_h, NULL, &app->in_filter));
        break;
    case A_TRACK_SWING:
        if (app->arrange.selected >= 0 && app->arrange.selected < app->song.ntracks && !app->recording) {
            char initial[8];
            snprintf(initial, sizeof initial, "%d", app->song.tracks[app->arrange.selected].swing);
            app->prompt_track = app->arrange.selected;
            ask_text(app, PK_TRACK_SWING, "Track Swing", "Swing amount, 50-74 (0: straight):", initial, 2, 1);
        }
        break;
    case A_TRACK_DELAY:
        if (app->arrange.selected >= 0 && app->arrange.selected < app->song.ntracks && !app->recording) {
            char initial[8];
            const Track *dt = &app->song.tracks[app->arrange.selected];
            snprintf(initial, sizeof initial, "%d", dt->audio ? dt->audio_delay_ms : -dt->latency_ms);
            app->prompt_track = app->arrange.selected;
            if (dt->audio) ask_text(app, PK_AUDIO_DELAY, "Track Delay", "Play later by (ms, -500 to 500; minus is earlier):", initial, 4, 0);
            else ask_text(app, PK_TRACK_DELAY, "Track Delay", "Play later by (ms, -500 to 500; minus is earlier, for slow gear):", initial, 4, 2);
        }
        break;
    case A_TRACK_DUCK:
        if (app->arrange.selected >= 0 && app->arrange.selected < app->song.ntracks && !app->song.tracks[app->arrange.selected].folder && !app->recording) {
            app->editing_tempo = 0;
            app->menubar.open = -1;
            app->prompt_track = app->arrange.selected;
            wm_add(&app->wm, duckdialog_new(app->canvas_w, app->canvas_h, &app->song, app->arrange.selected));
        }
        break;
    case A_COMMIT_SWING:                                          /* write the selected track's swing into its notes: one undo step */
        if (app->arrange.selected >= 0 && app->arrange.selected < app->song.ntracks && !app->recording) edit_map(app, commit_swing_fn, &(SwingEdit){app->arrange.selected, 0});
        break;
    case A_TRACK_OUTPUT: if (app->arrange.selected >= 0 && app->arrange.selected < app->song.ntracks) open_picker(app, PICK_TRACK, app->arrange.selected); break;
    case A_NEW_PART: new_part(app); break;
    case A_RENAME_PART: rename_part(app); break;
    case A_REPEAT: repeat_parts(app); break;
    case A_SPLIT: split_parts(app); break;
    case A_GLUE: glue_parts(app); break;
    case A_LOGICAL:                                             /* the operation first (a pop-up where the pointer is), then its numbers */
        if (!app->recording) open_combo(app, PICK_LOGICAL_OP, 0, rect_make(app->mouse_x, app->mouse_y - 1, 0, 1));
        break;
    case A_CROSSFADE:
        { PartRef sel[ARR_MAX_SEL + 1]; if (!app->recording && selected_parts(app, sel, ARR_MAX_SEL + 1) >= 2) ask_text(app, PK_CROSSFADE, "Crossfade", "Crossfade length, in milliseconds (1-1000):", "20", 4, 1); }
        break;
    case A_UNLOOP: unloop_parts(app); break;
    case A_PART_MUTE: mute_parts(app); break;
    case A_ZOOM_FIT: if (arrange_zoom_fit(&app->arrange, &app->song) && app->prefs.remember_zoom) app_save_prefs(app); break;
    case A_ZOOM_IN: case A_ZOOM_OUT: {
        int delta = action == A_ZOOM_IN ? 1 : -1;
        Panel *top = wm_top(&app->wm);
        if (top && top->kind == PANEL_KEY) keyedit_zoom(app, top, delta, 0);   /* the front view zooms */
        else if (arrange_zoom_time(&app->arrange, delta) && app->prefs.remember_zoom) app_save_prefs(app);
        break;
    }
    case A_TALLER: case A_SHORTER: {
        int delta = action == A_TALLER ? 1 : -1;
        Panel *top = wm_top(&app->wm);
        if (top && top->kind == PANEL_KEY) keyedit_zoom(app, top, delta, 1);
        else {
            arrange_set_row_height(&app->arrange, delta);
            arrange_show_track(&app->arrange, app->arrange.selected);      /* keep the record track in view at the new height */
        }
        break;
    }
    case A_DELETE_PARTS: delete_parts(app); break;
    case A_OVER_QUANTIZE: case A_NOTE_ON_QUANTIZE: case A_ITERATIVE_QUANTIZE: case A_DELETE_DOUBLES: case A_QUANTIZE_LENGTHS: case A_FIXED_LENGTH: case A_UNDO_QUANTIZE:
        quantize(app, action);
        break;
    case A_SNAP_TRIPLET: app->snap_auto = 0; toggle_modifier(&app->snap, 1); break;
    case A_SNAP_DOTTED: app->snap_auto = 0; toggle_modifier(&app->snap, 0); break;
    case A_SNAP_AUTO: app->snap_auto = !app->snap_auto; app->snap_off = 0; break;
    case A_SNAP_OFF: app->snap_off = !app->snap_off; break;
    case A_FPS24: case A_FPS25: case A_FPS30: app->prefs.frame_rate = action == A_FPS24 ? 24 : action == A_FPS30 ? 30 : 25; app_save_prefs(app); break;
    case A_QUANT_TRIPLET: toggle_modifier(&app->quant, 1); break;
    case A_QUANT_DOTTED: toggle_modifier(&app->quant, 0); break;
    case A_EDIT_QUANTIZE: edit_quantize(app); break;
    case A_CLICK_BEEP: if (!app->beep_failed) { app->click_beep = !app->click_beep; apply_click(app); } break;
    case A_CLICK_MIDI: app->click_midi = !app->click_midi; apply_click(app); break;
    case A_BEEP_PITCH: beep_pitch_dialog(app); break;
    case A_METRONOME_DIALOG: metronome_dialog(app); break;
    case A_TIPS:
        app->tips.enabled = !app->tips.enabled;
        if (!app->tips.enabled) tips_dismiss(&app->tips);       /* a tip that is up goes with it */
        app_save_prefs(app);
        break;
    case A_PREFS: preferences_dialog(app); break;
    case A_STRENGTH_50: app->strength = 50; break;
    case A_STRENGTH_100: app->strength = 100; break;
    case A_COUNT_OFF: app->precount = 0; break;
    case A_COUNT_1: app->precount = 1; break;
    case A_COUNT_2: app->precount = 2; break;
    case A_COUNT_4: app->precount = 4; break;
    case A_ZOOM1: case A_ZOOM2: case A_ZOOM3:
        if (app->set_zoom) app->set_zoom(app->set_zoom_ud, action - A_ZOOM1 + 1);
        break;
    default:
        if (action >= A_RECENT0 && action < A_RECENT0 + PREFS_MAX_RECENT) {
            int i = action - A_RECENT0;
            if (i < app->prefs.nrecent) request(app, THEN_OPEN, app->prefs.recent[i]);
        } else if (action >= A_SNAP_DIV0 && action < A_SNAP_DIV0 + NOTE_VALUE_COUNT) { app->snap.division = NOTE_DIVISIONS[action - A_SNAP_DIV0]; app->snap_auto = 0; app->snap_off = 0; }
        else if (action >= A_QUANT_DIV0 && action < A_QUANT_DIV0 + NOTE_VALUE_COUNT) app->quant.division = NOTE_DIVISIONS[action - A_QUANT_DIV0];
        else if (action >= A_COMBO0 && action <= A_COMBO_LAST) apply_combo(app, action - A_COMBO0);
        else if (action >= A_LIST_SHOW0 && action <= A_LIST_SHOW_LAST) listedit_toggle_kind(wm_find(&app->wm, PANEL_LIST), 1 << (action - A_LIST_SHOW0));
        else if (action >= A_LIST_INSERT0 && action <= A_LIST_INSERT_LAST) {
            static const int kinds[4] = {LIST_CONTROLLERS, LIST_BEND, LIST_PRESSURE, LIST_PROGRAM};
            listedit_insert(app, wm_find(&app->wm, PANEL_LIST), kinds[action - A_LIST_INSERT0]);
        }
        else if (action >= A_LANE_CC0 && action <= A_LANE_CC_LAST) {
            Panel *top = wm_top(&app->wm);
            if (top && top->kind == PANEL_KEY) keyedit_set_lane(top, (Lane){LANE_CONTROLLER, LANE_CCS[action - A_LANE_CC0]});
        }
        break;
    }
}

static void handle_mouse_down(App *app, int x, int y);

void app_right_click(App *app, int x, int y) {
    app->mouse_x = x;
    app->mouse_y = y;
    app->marker_ctx = -1;
    if (wm_modal(&app->wm) || app->recording || app->mouse_down || wm_covers(&app->wm, x, y)) return;
    int tick;
    if (!arrange_ruler_at(&app->arrange, &app->song, x, y, &tick)) return;
    int menu = menubar_find(&app->menubar, "Markers");
    if (menu < 0) return;
    app->marker_ctx = tick;
    sync_menus(app);                                          /* (so the pop-up's items are enabled for this place) */
    menubar_popup(&app->menubar, menu, x, y);
}

void app_mouse_down(App *app, int x, int y) {
    app->mouse_x = x;
    app->mouse_y = y;
    app->mouse_down = 1;
    tips_dismiss(&app->tips);                              /* a click answers the question the tip was asking */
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
    app->marker_ctx = -1;                                    /* not a pick from the marker pop-up: it was dismissed */
    if (wm_mouse_down(&app->wm, app, x, y)) {                /* a floating window took the click */
        app->editing_tempo = 0;
        return;
    }
    ArrangeEvent e = arrange_mouse_down(&app->arrange, &app->song, x, y, app->mods);
    if (e.kind != AR_EDIT_TEMPO) app->editing_tempo = 0;     /* clicking away abandons the edit */
    switch (e.kind) {
    case AR_TOGGLE_MUTE: toggle_mute(app, e.index); break;
    case AR_TOGGLE_ARM:                                        /* the A box of an audio track: armed to record or not (not an edit: no undo step, the song is not changed) */
        if (e.index >= 0 && e.index < app->song.ntracks && (app->song.tracks[e.index].audio || app->prefs.multirecord) && !app->song.tracks[e.index].folder && !app->recording) app->song.tracks[e.index].rec_arm = !app->song.tracks[e.index].rec_arm;
        break;
    case AR_LANE_TOGGLE:                                       /* a global lane folded away or back: remembered */
        app->prefs.tempo_collapsed = app->arrange.tempo_collapsed;
        app->prefs.sig_collapsed = app->arrange.sig_collapsed;
        app_save_prefs(app);
        break;
    case AR_TRACK_GAIN: set_track_gain(app, e.index, e.part, e.tick, e.tick2); break;
    case AR_AUTO_EDIT: auto_edit(app, e.index); break;
    case AR_TOOL_ERASE: tool_erase(app, e.index, e.part, e.tick2); break;
    case AR_TOOL_GLUE: tool_glue(app, e.index, e.part); break;
    case AR_TOOL_MUTE: tool_mute(app, e.index, e.part); break;
    case AR_NEW_PART_AT: new_part_at(app, e.index, e.tick); break;                   /* (the pencil: a press, where a double-click makes it on the release) */
    case AR_TOOL_SPLIT: tool_split(app, e.index, e.part, e.tick); break;
    case AR_TOGGLE_FOLDER: toggle_folder(app, e.index); break;
    case AR_BUTTON: button(app, e.index); break;
    case AR_BEND: app_bend(app, e.index); break;
    case AR_AUTO_PARAM:                                        /* the box under an audio track's name, with the automation view on: volume or pan */
        if (e.index >= 0 && e.index < app->song.ntracks && !app->song.tracks[e.index].folder)
            open_combo(app, PICK_AUTO_PARAM, e.index, rect_make(e.tick, e.tick2 - 1, 0, 1));
        break;
    case AR_TRACK_TYPE:                                        /* the type column: a menu of track types, for that row's track */
        if (!app->recording && e.index >= 0 && e.index < app->song.ntracks && !app->song.tracks[e.index].folder)
            open_combo(app, PICK_TRACK_TYPE, e.index, rect_make(e.tick, e.tick2 - 1, 0, 1));
        break;
    case AR_TEMPO_EDIT: app_tempo_prompt(app, e.index); break;
    case AR_TEMPO_GLIDE:                                       /* the corner of a change: glide to the next, or jump again */
        if (!app->recording && e.index >= 0 && e.index + 1 < app->song.ntempos)
            edit_tempo_map(app, &(TempoEdit){TE_EDIT, e.index, app->song.tempos[e.index].tick, app->song.tempos[e.index].bpm, !app->song.tempos[e.index].ramp, NULL, 0});
        break;
    case AR_SIG_EDIT: app_signature_prompt(app, e.index); break;
    case AR_SIG_ADD: signature_prompt(app, -1, e.index); break;
    case AR_PANE: {                                            /* a field of the Track Info pane: the same commands as the menus and the track list */
        int t = app->arrange.selected;
        if (e.index == PANE_TOGGLE) { app->prefs.pane_collapsed = app->arrange.pane_collapsed; app_save_prefs(app); break; }
        if (t < 0 || t >= app->song.ntracks || app->recording) break;
        switch (e.index) {
        case PANE_NAME: rename_track(app); break;
        case PANE_INPUT: open_combo(app, PICK_TRACK_IN, t, app->arrange.pane_field[PANE_INPUT]); break;
        case PANE_OUTPUT: open_combo(app, PICK_TRACK, t, app->arrange.pane_field[PANE_OUTPUT]); break;
        case PANE_TYPE: open_combo(app, PICK_TRACK_TYPE, t, app->arrange.pane_field[PANE_TYPE]); break;
        case PANE_CLIP: {                                                      /* the selected clips' gain, typed */
            PartRef refs[ARR_MAX_SEL + 1];
            int n = selected_parts(app, refs, ARR_MAX_SEL + 1), first = -1;
            for (int i = 0; i < n && first < 0; i++) if (app->song.tracks[refs[i].track].parts[refs[i].part].file[0]) first = i;
            if (first >= 0) {
                char initial[16];
                int g = app->song.tracks[refs[first].track].parts[refs[first].part].gain;
                snprintf(initial, sizeof initial, "%.1f", g / 10.0);
                ask_text(app, PK_CLIP_GAIN, "Clip Gain", "Gain in dB (-60 to +24, or -inf):", initial, 7, 0);
            }
            break;
        }
        case PANE_FADES: {                                                     /* the selected clips' fades: a dialog */
            PartRef refs[ARR_MAX_SEL + 1];
            int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
            for (int i = 0; i < n; i++) {
                const Part *q = &app->song.tracks[refs[i].track].parts[refs[i].part];
                if (!q->file[0]) continue;
                FadeValues fv = {q->fade_in_us, q->fade_out_us, q->fade_in_curve, q->fade_out_curve};
                Panel *dlg = fadedialog_new(app->canvas_w, app->canvas_h, &fv);
                if (dlg) wm_add(&app->wm, dlg);
                break;
            }
            break;
        }
        case PANE_AUTO: open_combo(app, PICK_TRACK_AUTO, t, app->arrange.pane_field[PANE_AUTO]); break;
        case PANE_MONITOR: open_combo(app, PICK_TRACK_MONITOR, t, app->arrange.pane_field[PANE_MONITOR]); break;
        case PANE_INVERT:
            if (app->song.tracks[t].audio && begin_edit(app)) { app->song.tracks[t].audio_invert = !app->song.tracks[t].audio_invert; end_edit(app, 1); audio_refresh(app); }
            break;
        case PANE_SMOOTH:
            if (app->song.tracks[t].audio && begin_edit(app)) { app->song.tracks[t].auto_smooth = !app->song.tracks[t].auto_smooth; end_edit(app, 1); audio_refresh(app); }
            break;
        case PANE_MONO:
            if (app->song.tracks[t].audio && begin_edit(app)) { app->song.tracks[t].audio_mono = !app->song.tracks[t].audio_mono; end_edit(app, 1); audio_refresh(app); }
            break;
        case PANE_REGION: app_action(app, A_RENAME_PART); break;
        case PANE_MUTE: toggle_mute(app, t); break;
        case PANE_SOLO: toggle_solo(app, t); break;
        case PANE_CHANNEL: open_combo(app, PICK_CHANNEL, t, app->arrange.pane_field[PANE_CHANNEL]); break;
        case PANE_SWING_GRID: open_combo(app, PICK_SWING_GRID, t, app->arrange.pane_field[PANE_SWING_GRID]); break;
        case PANE_SWING: app_action(app, A_TRACK_SWING); break;
        case PANE_DELAY: app_action(app, A_TRACK_DELAY); break;
        case PANE_DUCK: app_action(app, A_TRACK_DUCK); break;
        default: break;
        }
        break;
    }
    case AR_OPEN_PART:                                         /* a double-click on a part: the editor that suits its track, the drum editor for a Drum Track */
        if (e.index >= 0 && e.index < app->song.ntracks && app->song.tracks[e.index].audio) break;       /* (audio regions have no editor yet) */
        if (e.index >= 0 && e.index < app->song.ntracks && app->song.tracks[e.index].drum) app_open_drum_edit(app, e.index, e.part);
        else app_open_key_edit(app, e.index, e.part);
        break;
    case AR_SEEK: if (!app->recording) seek(app, e.tick); break;
    case AR_RENAME_TRACK: rename_track(app); break;
    case AR_OPEN_MENU: {                                       /* a field of the info strip: its menu drops from the field */
        static const char *const menu_of[3] = {"Record Mode", "Snap", "Quantize"};
        if (e.index >= 0 && e.index < 3 && !app->recording) {
            app->editing_tempo = 0;
            menubar_popup(&app->menubar, menubar_find(&app->menubar, menu_of[e.index]), e.tick, e.tick2);
        }
        break;
    }
    case AR_EDIT_CHANNEL: edit_channel(app); break;
    case AR_EDIT_TEMPO:
        if (!app->recording) { app->editing_tempo = 1; app->tempo_buf[0] = 0; }
        break;
    case AR_EDIT_SIGNATURE: app_signature_prompt(app, -1); break;
    default: break;
    }
}

void app_mouse_up(App *app, int x, int y) {
    app->mouse_x = x;
    app->mouse_y = y;
    app->mouse_down = 0;
    int dragged_loop = app->arrange.ruler_dragged;
    ArrangeEvent e = arrange_mouse_up(&app->arrange, app->mods);
    if (dragged_loop && app->cycle) carry_on(app);                /* the new loop, once, not on every pixel */
    if (e.kind == AR_BEND) app_bend(app, e.index);
    if (e.kind == AR_ZOOMED && app->prefs.remember_zoom) app_save_prefs(app);
    if (e.kind == AR_BRUSH_PART) brush_part(app, e.index, e.tick, e.tick2);
    if (e.kind == AR_TOOL_GLUE) tool_glue(app, e.index, e.part);                 /* (the Glue acts when the button comes up, on all it crossed) */
    if (e.kind == AR_GAIN_RELEASE) gain_release(app, e.index, e.part);
    if (e.kind == AR_SEEK && !app->recording) seek(app, e.tick);                  /* a click on a marker's tag, let go without moving it */
    if (e.kind == AR_TEMPO_POINT) app_set_tempo_point(app, e.index, e.tick, e.tick2 / 100.0);
    if (e.kind == AR_SIG_MOVE && e.index >= 1 && e.index < app->song.nsigs && !app->recording) {         /* a tag dragged to another bar */
        const Signature g = app->song.sigs[e.index];
        edit_map(app, do_sig_edit, &(SigEdit){SE_SET, e.index, e.tick, g.num, g.den});
        app->arrange.sig_sel = song_sig_index_at(&app->song, e.tick);                                /* the tag stays chosen where it went */
    }
    if (e.kind == AR_LANE_SIZE) { app->prefs.tempo_lane_h = app->arrange.tl_h; app_save_prefs(app); }      /* (the lane was resized: remembered) */
    if (e.kind == AR_MOVE_PARTS) move_selected_parts(app, e.tick, e.tick2, e.index);
    if (e.kind == AR_TRIM_PARTS) trim_selected_parts(app, e.tick);
    if (e.kind == AR_MOVE_TRACK) { if (e.tick2) copy_track_to(app, e.index, e.tick); else move_track_to(app, e.index, e.tick); }
    if (e.kind == AR_NEW_PART_AT) new_part_at(app, e.index, e.tick);
    if (e.kind == AR_RESIZE_PARTS || e.kind == AR_LOOP_PARTS) resize_selected_parts(app, e.tick, e.kind == AR_LOOP_PARTS);
    if (e.kind == AR_LOOP_SEAM) loop_seam_selected(app, e.tick);
    wm_mouse_up(&app->wm, app, x, y);
    pump(app);
}

/* Zoom what is under the pointer by one step, about the pointer: time, or with `rows` the heights (tracks, or a Key Edit's pitch rows). */
static void zoom_at(App *app, int x, int y, int step, int rows) {
    Panel *over = wm_panel_at(&app->wm, x, y);
    if (over && over->kind == PANEL_KEY) {
        Rect c = chrome_content(over->rect);
        keyedit_zoom_at(app, over, step, rows, x - c.x, y - c.y);
    } else if (!over) {
        if (rows) arrange_zoom_rows_at(&app->arrange, &app->song, step, y);
        else if (arrange_zoom_time_at(&app->arrange, step, x) && app->prefs.remember_zoom) app_save_prefs(app);
    }
}

#define PINCH_STEP 0.05                                                      /* spread change that makes a step (the trackpad's width is 1) */
#define PINCH_GAP 0.4                                                        /* seconds without one that start the sum afresh */

void app_pinch(App *app, int x, int y, double dist) {
    app->mouse_x = x;
    app->mouse_y = y;
    if (wm_modal(&app->wm)) return;
    double now = clock_now();
    if (now - app->pinch_time > PINCH_GAP) app->pinch_acc = 0;
    app->pinch_time = now;
    app->pinch_acc += dist;
    if (app->pinch_acc > -PINCH_STEP && app->pinch_acc < PINCH_STEP) return;
    int step = app->pinch_acc > 0 ? 1 : -1;
    app->pinch_acc = 0;
    zoom_at(app, x, y, step, (app->mods & MOD_SHIFT) != 0);
}

void app_wheel(App *app, int x, int y, int dx, int dy) {
    app->mouse_x = x;
    app->mouse_y = y;
    app->pinch_acc = 0;
    if (app->prefs.reverse_scroll) { dx = -dx; dy = -dy; }
    int zooming = (app->mods & (MOD_ALT | MOD_CMD)) != 0, shift = (app->mods & MOD_SHIFT) != 0;
    int amount = dy != 0 ? dy : dx;                                          /* (a mouse wheel turned with Shift held may come as sideways: it is the same turn of the wheel) */
    if (zooming && amount != 0 && !wm_modal(&app->wm)) {                    /* Option (or Cmd) and the wheel zoom what is under the pointer, about the pointer; with Shift, the heights */
        zoom_at(app, x, y, amount > 0 ? 1 : -1, shift);
        return;
    }
    if (shift && !zooming && amount != 0) { dx = amount; dy = 0; }           /* Shift and the wheel scroll sideways */
    if (!wm_wheel(&app->wm, app, x, y, dx, dy) && !wm_modal(&app->wm)) arrange_wheel(&app->arrange, &app->song, dx, dy);
}

void app_set_mods(App *app, int mods) { app->mods = mods; }

void app_mouse_move(App *app, int x, int y) {
    app->mouse_x = x;
    app->mouse_y = y;
    tips_pointer(&app->tips, x, y, clock_now());
    menubar_motion(&app->menubar, x, y);
    wm_mouse_move(&app->wm, app, x, y);
    if (!wm_modal(&app->wm)) {
        app->arrange.snap_shift = (app->mods & MOD_SHIFT) != 0;                /* Shift held: parts and markers move without snapping */
        ArrangeEvent e = arrange_mouse_move(&app->arrange, &app->song, x, y);
        if (e.kind == AR_LOCATORS) set_locators(app, e.tick, e.tick2);
        else if (e.kind == AR_MARKER_MOVE) marker_move(app, e.tick, e.tick2);
        else if (e.kind == AR_TRACK_GAIN) set_track_gain(app, e.index, e.part, e.tick, e.tick2);
        else if (e.kind == AR_AUTO_EDIT) auto_edit(app, e.index);
        else if (e.kind == AR_FADE) fade_edit(app, e.index, e.part, e.tick, e.tick2);
        else if (e.kind == AR_TOOL_ERASE) tool_erase(app, e.index, e.part, e.tick2);   /* the Eraser dragged over a part: it goes at once */
        else if (e.kind == AR_SEEK && !app->recording) seek(app, e.tick);               /* dragging the playhead */
    }
}

int app_cursor(const App *app) {
    int held = arrange_cursor(&app->arrange, &app->song, app->mouse_x, app->mouse_y);
    if (app->arrange.drag == DRAG_LOOP || app->arrange.drag == DRAG_RESIZE || app->arrange.drag == DRAG_TRIMSTART) return held;     /* a drag keeps its cursor */
    Panel *front = wm_top(&app->wm);
    if (front && front->kind == PANEL_KEY && app->mouse_down) {                               /* so does a note's trim */
        int shape = keyedit_cursor(front, app, app->mouse_x, app->mouse_y);
        if (shape == ARR_CURSOR_TRIM) return shape;
    }
    if (wm_modal(&app->wm) || app->menubar.open >= 0 || app->mouse_y < MENU_BAR_H) return ARR_CURSOR_ARROW;
    Panel *under = wm_panel_at(&app->wm, app->mouse_x, app->mouse_y);
    if (under) return under->kind == PANEL_KEY ? keyedit_cursor(under, app, app->mouse_x, app->mouse_y) : under->kind == PANEL_DRUM ? drumedit_cursor(under, app, app->mouse_x, app->mouse_y) : ARR_CURSOR_ARROW;
    return held;
}

static int handle_key(App *app, int key, int mods);

int app_key(App *app, int k, int mods) {
    tips_dismiss(&app->tips);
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
    if (typing_key(app, key, mods)) return 1;
    if (app->step_input && (key == SDLK_RIGHT || key == SDLK_LEFT) && !(mods & MOD_CMD) && !app->player.playing && !app->recording) {
        if (wm_key_down(&app->wm, app, key, mods)) return 1;                       /* an editor with something selected takes the arrow */
        seek(app, app->player.playhead + (key == SDLK_RIGHT ? 1 : -1) * step_size(app));      /* else: a rest forward, or a step back */
        return 1;
    }
    if (app->editing_tempo && !(mods & MOD_CMD)) { tempo_key(app, key); return 1; }
    if (key == SDLK_ESCAPE && app->menubar.open >= 0) {
        app->menubar.open = -1;
        return 1;
    }
    {                                                      /* the tool palette is open (T): a letter picks its tool, whatever else the letter means, and T again is the pointer */
        static const struct { int key, action; } TOOL_KEYS[] = {{SDLK_t, A_TOOL_POINTER}, {SDLK_p, A_TOOL_PENCIL}, {SDLK_e, A_TOOL_ERASER}, {SDLK_i, A_TOOL_SCISSORS}, {SDLK_r, A_TOOL_TRIM}, {SDLK_a, A_TOOL_FADE}, {SDLK_g, A_TOOL_GLUE}, {SDLK_m, A_TOOL_MUTE}, {SDLK_y, A_TOOL_ZOOM}, {SDLK_b, A_TOOL_BRUSH}};
        int palette = menubar_find(&app->menubar, "Tool");
        if (palette >= 0 && app->menubar.open == palette && !(mods & MOD_CMD))
            for (size_t i = 0; i < sizeof TOOL_KEYS / sizeof *TOOL_KEYS; i++)
                if (key == TOOL_KEYS[i].key) { app->menubar.open = -1; app_action(app, TOOL_KEYS[i].action); return 1; }
    }
    /* The front editor sees plain keys first; Cmd shortcuts are always the app's. */
    if (!(mods & MOD_CMD) && wm_key_down(&app->wm, app, key, mods)) return 1;
    if ((key == SDLK_DELETE || key == SDLK_BACKSPACE) && !(mods & MOD_CMD) && app->arrange.tempo_lane && app->arrange.ntsel > 0 && !app->editing_tempo) {        /* the tempo changes chosen in the lane (never the first, which is the song's) */
        int chosen[TEMPO_SEL_MAX];
        int n = arrange_tempo_selected(&app->arrange, chosen, TEMPO_SEL_MAX), k = 0;
        for (int i = 0; i < n; i++) if (chosen[i] >= 1) chosen[k++] = chosen[i];
        if (k > 0) {
            arrange_tempo_deselect(&app->arrange);
            app_delete_tempos(app, chosen, k);
            return 1;
        }
    }
    if ((key == SDLK_DELETE || key == SDLK_BACKSPACE) && !(mods & MOD_CMD) && app->arrange.auto_view && app->arrange.auto_sel_track >= 0 && !app->recording) {         /* the automation point chosen */
        int track = app->arrange.auto_sel_track;
        app->arrange.auto_edit.op = 2;
        app->arrange.auto_edit.param = track < app->song.ntracks ? (app->song.tracks[track].audio ? app->song.tracks[track].auto_param : app->song.tracks[track].midi_lane) : 0;
        app->arrange.auto_edit.part = app->arrange.auto_sel_part;
        app->arrange.auto_edit.first = 1;
        app->arrange.auto_edit.from = app->arrange.auto_sel_tick;
        app->arrange.auto_sel_track = -1;
        auto_edit(app, track);
        return 1;
    }
    if ((key == SDLK_DELETE || key == SDLK_BACKSPACE) && !(mods & MOD_CMD) && app->arrange.tempo_lane && app->arrange.sig_sel >= 1 && !app->editing_tempo) {    /* the signature change chosen in the Signature lane (never the first) */
        int i = app->arrange.sig_sel;
        app->arrange.sig_sel = -1;
        app_delete_signature(app, i);
        return 1;
    }
    int command = keymap_find(&app->keys, key, mods);                          /* the shortcuts, as set in the Keyboard Shortcuts dialog */
    if (command >= 0) { app_action(app, keymap_command(command)->action); return 1; }
    if (mods & MOD_CMD) return 0;                                              /* (every Cmd key the app has is a command in keymap.c) */
    if (app->wm.n == 0) {                                   /* with no editor open, the keys are Arrange's */
        switch (key) {
        case SDLK_UP: arrange_step_track(&app->arrange, &app->song, -1); return 1;
        case SDLK_DOWN: arrange_step_track(&app->arrange, &app->song, 1); return 1;
        case SDLK_LEFT: arrange_step_part(&app->arrange, &app->song, -1); return 1;
        case SDLK_RIGHT: arrange_step_part(&app->arrange, &app->song, 1); return 1;
        case SDLK_DELETE: case SDLK_BACKSPACE: app_action(app, A_DELETE_PARTS); return 1;
        default:
            if (key >= SDLK_1 && key <= SDLK_9) { cue_key(app, key - SDLK_1, (mods & MOD_SHIFT) != 0); return 1; }
            if (key >= SDLK_KP_1 && key <= SDLK_KP_9) {
                keypad_number(app, key - SDLK_KP_1 + 1, (mods & MOD_SHIFT) != 0);      /* the book's keypad table */
                return 1;
            }
            if (key == SDLK_KP_0) { stop_key(app); return 1; }
            if (key == SDLK_0) { button(app, BTN_PLAY); return 1; }
            break;
        }
    }
    switch (key) {                                         /* what is left cannot be moved: the keypad, and the bend, which needs to know when the key comes up */
    case SDLK_KP_MULTIPLY: toggle_record(app); return 1;
    case SDLK_KP_DIVIDE: case SDLK_SLASH: toggle_cycle(app); return 1;
    case SDLK_COMMA: app_bend(app, -1); return 1;
    case SDLK_PERIOD: app_bend(app, 1); return 1;
    default: return 0;
    }
}
