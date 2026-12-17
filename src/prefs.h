/* Preferences that outlive a run: hover help, the Arrange zoom, auto save and the recent files.
 *
 * A plain text file, one setting per line, so it can be read and edited by hand. The app has no path of its
 * own (tests pass none, so they never touch a real file): the platform layer picks one and hands it over.
 * Loading only overwrites what the file has, so a missing or half-written file leaves the defaults. */
#ifndef PREFS_H
#define PREFS_H

#include <stdint.h>

#define PREFS_MAX_RECENT 5
#define PREFS_PATH_MAX 1024

/* A custom keyboard shortcut set (see keymap.h): its name and a binding for each command, by id (key 0: none). */
#define PREFS_MAX_BINDS 96
#define PREFS_MAX_SETS 8
typedef struct { char id[24]; int key, mods; } PrefBind;
typedef struct { char name[24]; PrefBind binds[PREFS_MAX_BINDS]; int nbinds; } PrefKeySet;

typedef struct {
    int tips;                       /* hover help on */
    int remember_zoom;              /* keep the Arrange zoom for next time */
    char midi_out[128];             /* the MIDI output (a destination's name) Play goes to; empty: the virtual port "Trak92" */
    char midi_sync[128];            /* the MIDI input the clock of another machine arrives on; empty: the virtual port "Trak92 sync" */
    char midi_in[128];              /* the MIDI input (a source's name); empty: the virtual port "Trak92 in" */
    int tempo_lane;                 /* the tempo lane under the tracks in Arrange is shown (on to begin with) */
    int tempo_collapsed, sig_collapsed;   /* the tempo lane and the Signature lane folded to a strip (their arrows) */
    int tempo_lane_h;               /* its height, as dragged by its top edge (0: the usual) */
    char audio_device[128];         /* the audio output the metronome's beep and the audio tracks play on, by name; empty: the system's default */
    char audio_input[128];          /* the device audio tracks record and monitor from, by name; empty: the output device's own inputs */
    int export_normalise;           /* an audio export is always scaled so that its loudest sample is at full scale (off: it is exported as it is, and asked about if it goes over) */
    int rec_offset_ms;              /* audio recording: milliseconds added to the device's reported round-trip latency when a take is placed (-500..500; 0: none) */
    int audio_frames;               /* the buffer size asked of it, in frames (a power of two, 32-4096); 0: the usual */
    int pane_collapsed;             /* the Track Info pane in Arrange is folded away */
    int clock_out;                  /* send MIDI clock, Start, Continue, Stop and Song Position to the default output while playing */
    int frame_rate;                 /* the SMPTE readout's frames a second: 24, 25 or 30 */
    int play_last;                  /* Play starts where playback last began (see app.c: play_pressed) */
    int play_selection;             /* Play starts at the selected part, when there is one */
    int vsync;                      /* frames are shown at the screen's refresh (no tearing; a dragged window is drawn late in the refresh to keep close to the pointer); off: shown at once */
    int reverse_scroll;             /* the wheel and trackpad scroll the other way (for "natural" scrolling) */
    double arrange_zoom;            /* pixels per tick, one of Arrange's steps; 0: the default */
    int multirecord;                /* Options > Multirecord: the A box of a MIDI track arms it too, and a take on several tracks sorts what is played to each by its channel */
    int in_filter_kinds;            /* the input filter: kinds of MIDI data that are dropped on the way in (PF_* bits of a Part Info filter), and up to four controllers, each as its number plus 1 (0: none) */
    int in_filter_ctl[4];
    int autosave_minutes;           /* 0 off, else 2-30 (the book's range) */
    char recent[PREFS_MAX_RECENT][PREFS_PATH_MAX];   /* newest first */
    int nrecent;
    char keys_preset[24];           /* the name of the keyboard shortcut set in use (empty: Trak92's), built in or one of the custom ones */
    PrefKeySet keysets[PREFS_MAX_SETS];
    int nkeysets;
    char update_skip[16];           /* the release whose notice was told to go away (empty: none); a newer one still shows */
    int64_t update_checked;         /* when a check last finished, unix seconds (0: never): the automatic check runs once a day */
} Prefs;

void prefs_init(Prefs *p);
/* 1 if the file was read; whatever it does not mention keeps what was there (so prefs_init first). */
int  prefs_load(Prefs *p, const char *path);
int  prefs_save(const Prefs *p, const char *path);          /* 1 on success */
/* Newest first, one entry per file, empty paths ignored, at most PREFS_MAX_RECENT kept. */
void prefs_add_recent(Prefs *p, const char *path);

#endif
