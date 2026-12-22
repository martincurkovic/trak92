/* The application: a song, the transport that plays it, a menu bar and the
 * Arrange window. Knows nothing about SDL windows; it draws into an Fb and is
 * fed canvas-space mouse coordinates, so it can run headless (--shot). */
#ifndef APP_H
#define APP_H

#include "core/atomic_compat.h"

#include "arrange.h"
#include "core/history.h"
#include "core/inbox.h"
#include "core/midiin.h"
#include "core/midiout.h"
#include "core/clocksync.h"
#include "keymap.h"
#include "core/model.h"
#include "core/arrangement.h"
#include "core/audioengine.h"      /* AUDIO_METERS */
#include "core/player.h"
#include "core/quantize.h"
#include "gfx.h"
#include "menu.h"
#include "prefs.h"
#include "tips.h"
#include "wm.h"

enum {
    A_NONE = 0,
    A_NEW, A_OPEN, A_SAVE, A_SAVE_AS, A_EXPORT0, A_EXPORT_MIDI, A_EXPORT_AUDIO, A_EXPORT_AUDIO_LOCATORS, A_MERGE, A_REVERT, A_QUIT,
    A_UNDO, A_REDO,
    A_KEY_EDIT, A_DRUM_EDIT, A_LIST_EDIT,
    A_MODE_NEW, A_MODE_MERGE, A_MODE_REPLACE,
    A_ARM, A_METRO,
    A_ZOOM1, A_ZOOM2, A_ZOOM3,
    A_CYCLE, A_SET_LEFT, A_SET_RIGHT, A_GOTO_LEFT, A_GOTO_RIGHT,
    A_COUNT_OFF, A_COUNT_1, A_COUNT_2, A_COUNT_4,
};

/* Snap and Quantize: a division is A_*_DIV0 + the index into NOTE_DIVISIONS. */
enum {
    A_SNAP_DIV0 = 100, A_SNAP_TRIPLET = 107, A_SNAP_DOTTED, A_SNAP_AUTO,
    A_QUANT_DIV0 = 110, A_QUANT_TRIPLET = 117, A_QUANT_DOTTED,
    A_OVER_QUANTIZE = 120, A_NOTE_ON_QUANTIZE, A_ITERATIVE_QUANTIZE, A_DELETE_DOUBLES,
    A_QUANTIZE_LENGTHS, A_FIXED_LENGTH, A_UNDO_QUANTIZE,
    A_STRENGTH_50 = 131, A_STRENGTH_100 = 133, A_EDIT_QUANTIZE,
    A_SNAP_OFF = 136,                                    /* (it belongs with the Snap items, but 110 was taken by the first Quantize value: the numbers are the menu's identity) */
};

/* Arrange: tracks, parts and the clipboard. */
enum {
    A_CUT = 140, A_COPY, A_PASTE, A_SELECT_ALL,
    A_NEW_TRACK, A_DELETE_TRACK, A_DUPLICATE_TRACK, A_TRACK_UP, A_TRACK_DOWN, A_RENAME_TRACK, A_TRACK_CHANNEL,
    A_NEW_PART, A_RENAME_PART, A_REPEAT, A_SPLIT, A_GLUE, A_DELETE_PARTS, A_SOLO,
    A_CLICK_BEEP, A_CLICK_MIDI, A_BEEP_PITCH, A_UNLOOP, A_TALLER, A_SHORTER, A_ZOOM_IN, A_ZOOM_OUT, A_PART_MUTE,
    A_METRONOME_DIALOG, A_TIPS, A_PREFS,
};

/* The File menu's recent files: A_RECENT0 + i, up to PREFS_MAX_RECENT of them. */
enum { A_RECENT0 = 170 };

/* The drum map: Structure > Drum Track, and (with Drum Edit in front) the sound under the cursor. */
enum { A_DRUM_TRACK = 180, A_DRUM_SOUND, A_DRUM_NAME, A_DRUM_STANDARD };

/* The Master Track window and the tempo changes in it. */
enum { A_MASTER = 190, A_TEMPO_ADD, A_SIG_ADD, A_MASTER_EDIT, A_MASTER_DELETE, A_PUNCH_IN, A_PUNCH_OUT, A_INSPECTOR, A_FREEZE_PLAY,
       A_PART_INFO, A_PART_POSITION };

/* Transport > Play from Last Start Position / Play from Selection (Space and Return play from where the song is). */
enum { A_PLAY_LAST_START = 230, A_PLAY_SELECTION };

/* Options > Time Display: the SMPTE readout's frame rate. */
enum { A_FPS24 = 240, A_FPS25, A_FPS30 };

/* Transport > Markers. Rename and Delete act on the marker at the song position (click its tag in the ruler to go there). */
/* The diamond menu at the left of the menu bar. */
/* Options > Musical Typing: the letter keys play notes on the selected track (and record, when recording). */
enum { A_TYPING = 280, A_STEP_INPUT };

/* List Edit's pop-ups: A_LIST_SHOW0 + i flips the i-th kind of row (the LIST_ bits, in order: notes, controllers, bend, pressure, program, other);
 * A_LIST_INSERT0 + i adds an event of the i-th of controller, bend, pressure, program. */
enum { A_LIST_SHOW0 = 320, A_LIST_SHOW_LAST = A_LIST_SHOW0 + 5, A_LIST_INSERT0 = 330, A_LIST_INSERT_LAST = A_LIST_INSERT0 + 3 };

/* Key Edit's lane pop-up: what the lane under the grid shows. A_LANE_CC0 + i is the i-th of the named controllers (see LANE_CCS in
 * app.c), A_LANE_OTHER asks for a controller number. */
enum { A_LANE_VELOCITY = 300, A_LANE_BEND, A_LANE_PRESSURE, A_LANE_CC0, A_LANE_CC_LAST = A_LANE_CC0 + 7, A_LANE_OTHER, A_LANE_PROGRAM };

enum { A_ABOUT = 260, A_MIDI_OUTPUT, A_MIDI_INPUT, A_TRACK_OUTPUT, A_TRACK_SWING, A_TRACK_DELAY, A_ZOOM_FIT, A_CLOCK_OUT, A_SYNC_CLOCK, A_SYNC_INPUT, A_TRACK_INFO, A_TRACK_INPUT, A_TEMPO_LANE, A_NEW_FOLDER, A_TRACK_INDENT, A_TRACK_OUTDENT, A_UNGROUP_FOLDER, A_CHECK_UPDATE };

/* Commands that the keyboard shortcuts (keymap.c) can reach: the transport, and the dialog that sets them. */
enum { A_PLAY_STOP = 360, A_PLAY, A_STOP, A_REWIND, A_MUTE_TRACK, A_KEYS_DIALOG, A_TRACK_DUCK, A_COMMIT_SWING, A_IMPORT_AUDIO, A_EXPORT_NORMALISE, A_AUTO_VIEW, A_SONG_START, A_SONG_END, A_SONG_CLEAR,
       A_TOOL_MENU, A_TOOL_POINTER, A_TOOL_PENCIL, A_TOOL_ERASER, A_TOOL_SCISSORS, A_TOOL_TRIM, A_TOOL_FADE, A_TOOL_GLUE, A_TOOL_MUTE, A_TOOL_ZOOM, A_TOOL_BRUSH, A_CROSSFADE, A_LOGICAL, A_MIXER, A_MANUAL, A_CLEAN_AUDIO, A_INPUT_FILTER, A_MULTIRECORD };

/* The drop-down lists of the Track Info pane: A_COMBO0 + the row chosen (see open_combo). */
enum { A_COMBO0 = 400, A_COMBO_LAST = A_COMBO0 + 38 };

enum { A_MARKER_ADD = 250, A_MARKER_RENAME, A_MARKER_DELETE, A_MARKER_NEXT, A_MARKER_PREV };

enum { MOD_CMD = 1, MOD_SHIFT = 2, MOD_ALT = 4 };

/* A check for a newer release (update.h): where one is in flight and what its
 * state is. The platform's thread writes its answer into App.update and the UI
 * thread reads it in app_update, exactly the way the MIDI driver's thread fills
 * the inbox; only `state` crosses threads by itself. */
enum { UPD_IDLE = 0, UPD_RUNNING, UPD_DONE, UPD_FAILED };
#define UPDATE_ERR_MAX 160      /* why a check failed, in one line */

#ifndef TRAK92_VERSION                  /* (the Makefile sets it from the nearest v1.2.3 tag: tools/version.sh; this is for a build without one) */
#define TRAK92_VERSION "0.1.0"
#endif
#define CUE_POINTS 9
enum { EXPORT_NONE = 0, EXPORT_FORMAT1, EXPORT_FORMAT0, EXPORT_WAV, EXPORT_WAV_LOCATORS };

typedef struct {
    const char *file;           /* a song (.mtk) or MIDI file to open, or NULL for the demo song */
    const char *midi_match;     /* send to the first destination matching this, or NULL: virtual port */
    const char *midi_in_match;  /* listen to the first source matching this, or NULL: virtual port */
    int open_midi;              /* 0 for headless runs and tests */
    const char *prefs_path;     /* where preferences and recent files live, or NULL: neither is kept */
    const char *backup_path;    /* where auto save writes, or NULL: no auto save */
} AppOptions;

/* An audio take being recorded: the track it is for, its place in the engine's recorders, and the file it is written to. */
typedef struct {
    struct AudioRec *rec;
    int track, slot;
    char name[96];               /* (AUDIO_FILE_MAX) */
    char path[1400];
} AudioTake;

typedef struct App {
    MenuBar menubar;
    Arrange arrange;
    Wm wm;                      /* the floating editor windows over Arrange */
    int preview_track;          /* the track the sounding preview note belongs to, so its note-off goes to the same output */
    int preview_on, preview_pitch, preview_channel;   /* a note being auditioned from a keyboard or a drum name (see app_preview_note) */
    int bend;                   /* the tempo bend held: -1 slower, +1 faster, 0 none (the buttons by Tempo, the , and . keys) */
    double bend_since;          /* when it was pressed, for how far it has grown */
    int live_dirty;             /* the song was edited while playing: the player carries on with the new song soon (see live_sync) */
    int live_prev_dirty;        /* what live_dirty was before the last undo step was taken, in case that step is dropped */
    double live_last;           /* when it last did */
    int step_input;             /* Step Input is on: notes from the keyboard are entered at the song position instead of being played in */
    int step_held;              /* the keys of the chord being entered that are still down */
    int step_tick;              /* where that chord is being entered, on the song's timeline */
    int step_track, step_part;  /* and into which part (the first note of a chord decides) */
    struct QuantSlot { int track, part; QuantMemory mem; } *qmem;   /* Undo Quantize: what each part's quantizes moved, by (track, part) */
    int nqmem;
    Keymap keys;                /* the keyboard shortcuts in force (keymap.h) */
    KeySets keysets;            /* the user's own sets of them */
    char shortcut_text[KM_MAX_COMMANDS][24];   /* each command's chord as the menus show it */
    int typing;                 /* Musical Typing is on */
    int typing_octave, typing_velocity;   /* the octave A is the C of (C4 is middle C: note 60), and the velocity of what is typed */
    int typing_pitch[128];      /* per key (its ASCII code): the note it started, or -1, so a key up ends the right one even after an octave change */
    int typing_track;           /* the track the held notes belong to */
    int click_midi, click_beep; /* the metronome sounds as a MIDI note, as a beep, or both */
    ClickSettings click;        /* the MIDI click's channel, notes and velocities (the Metronome dialog) */
    int beep_accent_hz, beep_normal_hz;   /* the beep's pitch on the first beat of a bar, and on the others */
    SinkFn beep_sink;           /* the platform's beep, or NULL: set by app_set_beep */
    void (*beep_pitch)(void *ud, int accent_hz, int normal_hz);
    void *beep_ud;
    unsigned audio_sig;          /* a summary of the audio tracks' settings the engine's plan was last built for (audio_plan_ok: it was), to see when it must be again */
    int audio_plan_ok;
    unsigned char audio_mon[256]; /* which tracks the engine was last told to monitor (256 is AUDIO_METERS) */
    struct TouchSession *touch;  /* automation being written by the fader or knob while the song plays (see set_track_gain) */
    int ntouch, touch_edits, touch_changed;
    AudioTake atake[16];         /* the audio takes being recorded (see audio_record_open): one for each audio track that records */
    int natake;
    int arec_start, arec_from;   /* the tick the song began playing at, and where a punched take is waiting to begin (0: it is not): where the takes are drawn from */
    int64_t arec_comp;           /* frames a take is moved earlier by: what the round trip costs it */
    int audio_rt_frames;         /* the device's round-trip latency (app_set_audio_latency) */
    int audio_outputs;           /* how many output channels the audio device has (app_set_audio_outputs): the choices in an audio track's Out list */
    int audio_inputs;            /* how many input channels the audio device has (app_set_audio_inputs): the choices in an audio track's In list */
    struct AudioEngine *engine;  /* where the audio tracks play (set by app_set_audio_engine; NULL: no audio output, they are silent) */
    struct AudioFiles *audio;   /* the song's audio files: where they are and which are open (core/audiofiles.h) */
    int beep_failed;            /* the platform tried and could not open an audio device */
    int (*audio_count)(void *ud);                                   /* the audio outputs there are (the platform's; set by app_set_audio), and how to move the beep to one */
    const char *(*audio_name)(void *ud, int index);
    int (*audio_in_count)(void *ud);                                /* the audio inputs there are, the same way */
    const char *(*audio_in_name)(void *ud, int index);
    int (*audio_configure)(void *ud, const char *device, const char *input, int frames);   /* 1 as asked, 0 the default output is in use instead, -1 nothing opens, 2 the output is as asked but the input could not be used */
    void *audio_ud;
    int (*trash)(const char *path, const char **err);   /* moves a file to the system Trash (core/trash.h; a test gives it a stand-in) */
    void (*open_url)(const char *url);   /* how the manual is shown (main.c gives it SDL_OpenURL; a test gives it a recorder); NULL: it cannot be */
    void (*check_update)(void *ud, int manual);   /* how the platform starts a check for a newer release (update.h): off the UI thread, so startup never waits; NULL: this build cannot (a test, --shot) */
    void *check_update_ud;
    struct {                    /* the check in flight and its answer; see the UPD_* above */
        _Atomic int state;
        int manual;              /* the diamond menu's item asked (a failure is then reported), not the once-a-day startup check */
        char *data;               /* UPD_DONE: GitHub's answer, malloc'd by the thread and freed by the app once read */
        size_t len;               /* how many bytes of it there are */
        char error[UPDATE_ERR_MAX];   /* UPD_FAILED: why, in one line */
    } update;
    char manual_base[1024];     /* the folder the program runs from, where the manual is looked for (see manual.h) */
    Tips tips;                  /* hover help: regions are registered as things are drawn */
    int canvas_w, canvas_h;     /* last drawn size, so new windows open where they fit */
    Song song;
    History history;
    Player player;
    MidiOut *midi;              /* the default output: the virtual port, or the one chosen in Options > MIDI Output */
    MidiIn *midi_in;
#define MAX_PORTS 16            /* the most outputs, and the most extra inputs, in use at once */
    MidiIn *sync_in;            /* the clock of another machine, when following it (MIDI > Sync to Clock) */
    Inbox sync_inbox;
    char sync_name[MIDI_NAME_MAX];   /* what was asked for (empty: the virtual port "Trak92 sync") */
    ClockSync clk;
    int sync_on;                /* Sync to Clock is switched on: Play waits for the master instead of starting */
    int sync_armed;             /* Play was pressed: the song starts when the master sends Start or Continue */
    int sync_following;         /* the running play was started by the master and is held to it */
    int sync_starting;          /* (while play() runs for a start from the master: no count-in) */
    double sync_adjust, sync_relock;   /* when the speed was last corrected, and the position last re-found */
    struct { char name[MIDI_NAME_MAX]; MidiIn *in; double retry; } inports[MAX_PORTS];   /* the other inputs tracks record from, as they are asked for */
    int ninports;
    char out_name[MIDI_NAME_MAX], in_name[MIDI_NAME_MAX];   /* what was asked for (empty: the virtual ports), for the dialogs */
    /* The other outputs tracks play to (Structure > Track Output), opened when first needed and kept until the app closes. */
    struct { char name[MIDI_NAME_MAX]; MidiOut *out; } ports[MAX_PORTS];
    int nports;
    PartFilter in_filter;          /* the input filter (see Prefs): what is dropped before it is recorded, heard through or used for step input */
    _Atomic uint64_t in_filter_bits;   /* the same, packed, for the input thread that echoes what is played (thru_send): kinds, then the four controllers a byte each */
    _Atomic(MidiOut *) thru_out;   /* where what you play is echoed: the selected track's output; read by the input thread */
    /* The picker open for a choice of port: what it was for, the names behind its rows (row 0 is the default / virtual one). */
    int pick_kind, pick_track, pick_n;
    char pick_name[MAX_PORTS * 4][MIDI_NAME_MAX];
    Inbox inbox;                /* filled by the MIDI driver's thread, drained by app_update */

    int recording;
    int record_start;           /* tick the take began at */
    int record_end;             /* a take that ends by itself (punch out): the tick it ends at, else 0 */
    int record_exact;           /* a punched take: anything before record_start is not part of it (not even a warm-up note) */
    int punch_in, punch_out;    /* settings: recording starts at the left locator / ends at the right one (not saved) */
    Event *capture;             /* what has arrived so far, absolute ticks */
    int ncapture, ccapture;

    int editing_tempo;          /* typing into the tempo field */
    char tempo_buf[8];
    char path[1024];            /* where Save writes (the .mtk); empty until the song has been saved */
    char origin[1024];          /* the MIDI file an unsaved song was opened from: only to name it and place the dialogs */
    unsigned saved_edits;       /* history.edits when the file was last opened or saved */
    int ask;                    /* which question the alert on screen is asking (ASK_*) */
    int then;                   /* what to do once that is settled: new, open or quit (THEN_*) */
    int file_mode;              /* FILE_OPEN or FILE_SAVE, for the dialog on screen */
    void (*pump)(void *ud);     /* what a long job calls now and then so the window stays alive: draw, and hear Cancel (main.c); NULL in tests that do not need it */
    void *pump_ud;
    struct {                    /* a long job in progress: its window is made only if it takes longer than `delay` seconds */
        int on;
        double began, last, delay;
        char title[32], label[64];
        Panel *panel;
    } job;
    char export_path[1024];      /* an audio export waiting for the answer to "the mix is too loud": where it goes, whether between the locators, and how loud it is */
    int export_locators;
    double export_peak;
    int told_midi_export;        /* the note that an audio export has no MIDI in it was shown this session */
    int exporting;              /* the Export dialog on screen is for a MIDI file (EXPORT_FORMAT1 or EXPORT_FORMAT0) or the audio mix (EXPORT_WAV, EXPORT_WAV_LOCATORS); a copy, not the document */
    int merging;                /* the Open dialog on screen is for Merge File: add its tracks, do not replace */
    char open_path[1024];       /* the file waiting to be opened */
    char save_path[1024];       /* the file waiting for permission to be replaced */
    char title[256];
    int armed, metronome, rec_mode;
    int mods;                   /* modifier keys held at the last mouse event (MOD_*) */
    int new_velocity;           /* the velocity of notes drawn in Key Edit */
    Clip clip;                  /* the parts last cut or copied */
    Note *note_clip; int nnote_clip;   /* the notes last cut or copied in Key Edit, ticks from the first */
    int prompt_kind;            /* what the prompt on screen is for (PK_*) */
    int prompt_track, prompt_part;
    int prompt_pitch, prompt_tick;   /* a drum sound's input note, and a hit's position, for the drum prompts */
    NoteValue snap;             /* where the mouse puts notes in the editors */
    unsigned long midi_out_seen, midi_in_seen;   /* the message counts last looked at; a change lights the lamp for a moment */
    double midi_out_until, midi_in_until;
    double lamp_seconds;        /* how long a lamp stays lit (0: the usual short flash); tests lengthen it so a stalled machine cannot miss one */
    int last_start;             /* where playback last began (ticks), or -1 before the first play */
    int snap_off;               /* Snap > Off: nothing snaps (the division chosen is still what the grid shows, and what a new note is as long as) */
    int snap_auto;              /* Snap > Auto: instead, the finest division the zoom leaves room for (see app_snap_for_zoom) */
    NoteValue quant;            /* what Q and the other quantize functions move notes to */
    int strength;               /* Iterative Quantize: percent of the way to move */
    int dont_quantize;          /* Iterative Quantize: leave notes this close (ticks) to a line alone */
    int logical_op;             /* the Logical editor: the operation last chosen (LOP_*), and the one being asked about */
    int cycle;                  /* loop between the locators */
    int edit_loop_seen;         /* a Key Edit has its Loop button on (see loop_bounds) */
    int left_loc, right_loc;    /* ticks; not part of the song file */
    int song_start, song_end;   /* the song start and end markers (kept with the song, like the locators; no undo): Stop and Go to Start return to the start, the song ends at the end (0: the end of its last part) */
    int cue[CUE_POINTS];        /* cue points 1-9, in ticks, or -1 where unset; not saved either */
    Marker markers[MARKER_MAX]; /* named markers, sorted by tick: the document's, like the locators and cue points (no undo) */
    int nmarkers;
    int last_stop;              /* where playback last stopped, for the keypad's 9; not saved */
    Prefs prefs;                /* what outlives a run: tips, zoom, auto save, recent files */
    char prefs_path[PREFS_PATH_MAX];   /* empty: nothing is read or written */
    char backup_path[PREFS_PATH_MAX];  /* empty: no auto save */
    double last_autosave;       /* clock_now() of the last auto save (or of the start) */
    char recent_label[PREFS_MAX_RECENT][96];   /* the File menu's recent items point at these */
    int precount;               /* bars of count-in before a recording starts: 0, 1, 2 or 4 */
    int record_loop_end;        /* the loop end if the take being recorded is going round a loop, else 0 */
    int drop_hover, drop_x, drop_y;   /* a file is being dragged over the window from outside (see app_drop_hover): where the pointer is */
    Panel *tool_target; int tool_target_set;   /* the window the Tools palette was opened over (NULL: Arrange), while it is open: its choice is that window's tool */
    float meter_peak[AUDIO_METERS][2];   /* each audio track's output peak since the last draw (1.0 is full scale), read from the engine once a draw so that the pane and the Mixer both see it (the engine's are reset by asking) */
    char drop_path[1024];       /* ... and, when the system says which file it is (app_drop_preview), its path, and how long the WAV plays (0: not a WAV, or not known) */
    double drop_seconds;
    int marker_ctx;              /* a right-click on the ruler chose this song position for the marker commands to act at (-1: none; they use the song position) */
    int mouse_x, mouse_y;
    int mouse_down;              /* the button is held: the loop wakes to let a drag at an edge scroll, and to follow it */
    int zoom;                   /* mirrored from Screen, for the menu check mark */
    double pinch_acc, pinch_time;   /* app_pinch: the spread changes added up so far, and when the last came */
    int running;
    void (*set_zoom)(void *ud, int zoom);   /* provided by the platform layer */
    void *set_zoom_ud;
} App;

int  app_init(App *app, const AppOptions *options);   /* 0 on failure (message on stderr) */
void app_close(App *app);
int  app_job_progress(App *app, double fraction);   /* what a long job reports (0 to 1): 0 back once Cancel was asked for; its window appears if the job outlasts job.delay (for tests: the export uses it itself) */
void app_update(App *app);                  /* every loop turn: follow the transport, take in MIDI */
int  app_animating(const App *app);         /* 1 while the screen changes by itself */
int  app_waiting_for_tip(const App *app);   /* 1 while a tooltip is about to appear: redraw soon */
void app_draw(App *app, Fb *fb);
void app_action(App *app, int action);
/* Give the app the engine its audio tracks play through (the device layer's, or a test's, which renders it by hand). The app starts and stops it with the song, keeps its plan
 * up to date with edits made while playing, and takes the plan away before any audio file is closed. The engine stays the caller's. */
struct AudioEngine;
void app_set_audio_engine(App *app, struct AudioEngine *engine);
/* The audio device's input channels (0: none), for the In list of audio tracks; set with the engine, and again when the device changes. */
void app_set_audio_inputs(App *app, int channels);
void app_set_audio_outputs(App *app, int channels);
/* The round trip through the device, in frames: from the engine to the speaker plus from the microphone to the engine. A take is moved earlier by this (and the Preferences offset). */
void app_set_audio_latency(App *app, int round_trip_frames);
void app_mouse_down(App *app, int x, int y);
/* The right button: on Arrange's ruler, a pop-up of marker commands (add one there, rename or delete the one under the pointer). */
void app_right_click(App *app, int x, int y);
void app_mouse_up(App *app, int x, int y);
void app_mouse_move(App *app, int x, int y);
void app_wheel(App *app, int x, int y, int dx, int dy);
/* A Key Edit's Loop button was pressed (or its window closed): the transport goes round that part now, or no longer does. */
void app_edit_loop_changed(App *app);
/* A pinch on the trackpad: `dist` is how much the two fingers' spread changed (positive: apart, zoom in). The changes add up until they come to a step of the zoom, so a slow pinch
 * and a quick one both move step by step; it zooms time about the pointer, or with Shift held the heights. A two-finger scroll sends tiny changes too, so a wheel turn clears the sum. */
void app_pinch(App *app, int x, int y, double dist);   /* dy > 0: scroll up, dx > 0: scroll left */
void app_set_mods(App *app, int mods);      /* the platform layer reports the modifier keys before mouse events */
/* mods: MOD_CMD / MOD_SHIFT. Returns 1 if handled. */
int  app_key(App *app, int key, int mods);
/* A key came up: ends the note Musical Typing started with it. */
void app_key_up(App *app, int key);
/* Bend the playback speed while held (dir -1 slower, +1 faster); dir 0 lets go. It starts at BEND_START percent and grows by one every BEND_STEP
 * seconds up to BEND_MAX, so a small drift can be nudged and a big one chased. */
#define BEND_START 1
#define BEND_MAX 8
#define BEND_STEP 0.25
void app_bend(App *app, int dir);

/* Has the song changed since it was opened or saved? (Undo and redo count as changes,
 * so undoing back to the saved state still asks: wrong in the safe direction.) */
int  app_dirty(const App *app);
/* Open a file, as if chosen in the Open dialog: asks about unsaved changes first.
 * Used for files dropped on the window. Ignored while a dialog is up. */
void app_open_file(App *app, const char *path);
/* A file dropped on the window at (x, y): a WAV goes in as an audio region on the audio track under the pointer (or on a new track), at the time under it; anything else
 * is opened as app_open_file does. */
void app_drop_file(App *app, const char *path, int x, int y);
/* A file seems to be being dragged over the window (the main loop sees the button held, over the window, while the window is not the one in front: SDL tells of a drop only when it
 * happens): while it is, Arrange shows where a WAV would start, a line at the time under the pointer and the audio track it would go on. Returns 1 if that changed what is drawn. */
int  app_drop_hover(App *app, int active, int x, int y);
/* The file being dragged in, if the system says which it is (the Mac does): a WAV's length is read, so that Arrange can outline the region it would make. NULL or "" for none.
 * Returns 1 if that changed what is drawn. */
int  app_drop_preview(App *app, const char *path);

/* The two grids, in ticks of this song. */
/* The platform layer (main.c) owns the audio device and hands the app a way to beep, like set_zoom: `sink`
 * receives the click messages (note 76 is the accent), `set_pitches` the pitches. The beep then replaces the MIDI
 * click by default. app_beep_failed says the device could not be opened: Beep is dimmed and the MIDI click stays. */
void app_set_beep(App *app, SinkFn sink, void (*set_pitches)(void *ud, int accent_hz, int normal_hz), void *ud);
void app_beep_failed(App *app);
/* Where the platform lets the beep's audio output be chosen (Preferences): the number of outputs and their names, and a call that moves the beep to
 * a device (NULL or "" the default) with a buffer of `frames` (0 the usual). It returns 1 if it did as asked, 0 if it had to use the default, -1 if nothing opens. */
void app_set_audio(App *app, int (*count)(void *ud), const char *(*name)(void *ud, int index), int (*configure)(void *ud, const char *device, const char *input, int frames), void *ud);
/* The audio inputs there are (for the Audio input list in Preferences); without them the list has only "Same as Output". */
void app_set_audio_input_devices(App *app, int (*count)(void *ud), const char *(*name)(void *ud, int index));

/* 1 while the MIDI Out / In lamp in the transport bar is lit (a message went out / came in a moment ago). */
int  app_midi_out_lit(const App *app);
int  app_midi_in_lit(const App *app);
/* The song position (ticks) as SMPTE-style time, hh:mm:ss:ff at the Options frame rate. */
void app_smpte_text(const App *app, double tick, char *out, size_t size);
int  app_snap_ticks(const App *app);
/* What the mouse snaps to in a view that shows `px_per_tick`: the Snap value, or with Snap > Auto the finest division (down to a
 * 32nd note, up to a whole note) whose steps are still wide enough on screen to tell apart. Arrange and Key Edit use this, each
 * with its own zoom; Drum Edit's steps and the nudge keys in List Edit use app_snap_ticks, which Auto does not change. */
int  app_snap_for_zoom(const App *app, double px_per_tick);   /* what a drag snaps to: 1 tick while Snap is Off or Shift is held, else the grid below */
int  app_grid_for_zoom(const App *app, double px_per_tick);   /* the grid the Snap setting names (Auto: follows the zoom), whatever Off or Shift say: for drawing it, and for the length of a new note */
int  app_quantize_ticks(const App *app);

/* Undo support for editors. app_push_undo snapshots the song before an edit; if the
 * edit then turns out to change nothing, app_drop_undo forgets the snapshot. */
int  app_push_undo(App *app);
void app_drop_undo(App *app);

/* Open (or raise, if already open) an editor on a part. Silently does nothing if
 * the track or part does not exist. */
void app_open_key_edit(App *app, int track, int part);
void app_open_drum_edit(App *app, int track, int part);
/* Drum Edit asks for these: the numbers of the sound whose input note is `pitch` (on a Drum Track), and the
 * velocity of the hit at `tick` (or, where there is none, of new hits). Each opens a prompt; the answer is applied
 * by the app, as one undo step. */
void app_drum_sound_prompt(App *app, int track, int pitch);
/* Hear a note: sound `pitch` (an input note, on a Drum Track) on the output as the track's part would play it, on the channel the
 * part's notes use (the track's if it has none), at the velocity new notes get. It sounds until app_preview_stop, which the
 * app also calls when the mouse button is up. Starting another note ends the one sounding. */
void app_preview_note(App *app, int track, int part, int pitch);
void app_preview_stop(App *app);
/* Move the song position (a song that is playing carries on from there), as dragging the playhead in an editor does; not while recording. */
void app_seek(App *app, double tick);
/* The default MIDI output / input by name ("" is the virtual port): reopened at once, remembered in the preferences. 1 if it worked
 * (otherwise the old one stays). Stops playing first; refused while recording. */
int  app_set_output(App *app, const char *name);
int  app_set_input(App *app, const char *name);
/* The input a track records from (a source's name; empty: the default input), as one undo step; opened if it is not yet. 0 if nothing changed. */
int  app_set_track_input(App *app, int track, const char *name);
/* Where the clock of another machine is heard (a source's name; empty: the virtual port "Trak92 sync"). Reopens it if Sync to Clock is on. */
int  app_set_sync_input(App *app, const char *name);
/* Make a track play to the output called `name` ("" the default one): one undo step. 1 if it changed. */
int  app_set_track_port(App *app, int track, const char *name);
/* Change a part's region from inside its editor, as one undo step and without closing the editor: move its start by `dstart` ticks
 * (what is before the new start is cut, the notes keep their place in the song), and its end by `dlength` ticks. 1 if it changed. */
int  app_edit_region(App *app, int track, int part, int dstart, int dlength);
void app_drum_velocity_prompt(App *app, int track, int part, int pitch, int tick);
/* The pointer's shape for where it is now (an ARR_CURSOR_* value): the arrow everywhere except over the loop and trim
 * zones at the right end of a part in Arrange, and never over a menu, a window or a dialog. */
int  app_cursor(const App *app);
void app_open_list_edit(App *app);
void app_open_master(App *app);
void app_open_inspector(App *app);
void app_open_mixer(App *app);
/* Set one play parameter (PP_*) of a track (part -1) or one of its parts, as one undo step. The value is brought into range;
 * setting what is already there changes nothing. While the song plays it carries on from where it is. */
void app_set_play_param(App *app, int track, int part, int which, int value);
/* The MIDI Mixer: a track's Volume (PP_VOLUME) or Pan (PP_PAN) set to a value 0-127 and sent at once as a controller on its output; `first` is the first change of a drag, which takes the undo step. */
void app_mix_set(App *app, int track, int which, int value, int first);
void app_mix_button(App *app, int track, int solo);
/* The Mixer's controls for an audio track: its volume (which 0, tenths of a dB) or pan (1, -100..100), as the pane's fader and knob set them (one undo step from `first`; the automation modes apply), and the end of a drag. */
void app_set_audio_gain(App *app, int track, int which, int value, int first);
void app_gain_release(App *app, int track, int which);
void app_select_track(App *app, int track);                /* the Mixer's click on a strip's name: the track chosen in Arrange */    /* Mute (solo 0) or Solo of a track, as the buttons of the track list do */
/* Ask for a tempo change: the numbers of change `index`, or (-1) a new one at the song position. The answer is applied by
 * the app as one undo step. app_delete_tempo removes change `index` (not the first, which is the song's starting tempo). */
void app_tempo_prompt(App *app, int index);
void app_delete_tempo(App *app, int index);
/* Several at once (ascending indices; the first change is never taken): one undo step. */
void app_delete_tempos(App *app, const int *indices, int n);
/* The tempo lane's edit: index -1 adds a change at `tick`; otherwise change `index` is moved to `tick` and given `bpm` (the first change stays at 0). */
int  app_set_tempo_point(App *app, int index, int tick, double bpm);
/* The same for time signatures: `index` is the signature to edit, or -1 for a new one at the bar the song is in. */
void app_signature_prompt(App *app, int index);
void app_delete_signature(App *app, int index);

/* Type-in tempo: the text is parsed, clamped to 20..300 and applied (undoable).
 * Ignored while recording. Returns 1 if the tempo changed. */
int  app_commit_tempo(App *app, const char *text);

/* Write the preferences file: hover help, the Arrange zoom (when it is remembered), the auto-save
 * interval and the recent files. Does nothing when the app was given no path (tests). */
void app_save_prefs(App *app);

/* Look for a newer release (update.h). `manual`: the diamond menu's item asked, so a failure is
 * reported and no notice is skipped; otherwise this is the once-a-day startup check, which stays
 * quiet whatever happens. Does nothing while a check is already in flight, or when this build has
 * no way to run one (then it says so, if asked by hand). */
void app_check_updates(App *app, int manual);

/* The built-in four-bar song, so there is something to play. */
void demo_song(Song *song);

#endif
