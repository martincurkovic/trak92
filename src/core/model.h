/* Song model. No SDL, no UI: this directory is the engine.
 *
 * Everything is measured in ticks. Wall-clock time appears only in the tempo
 * map functions, and nowhere else is it allowed to.
 *
 * Notes are first class (a piano roll edits notes). Controllers and everything
 * else live in Event as raw channel-voice bytes. part_messages() merges both
 * for playback and saving.
 *
 * Ownership: a Song owns all of its arrays. song_clone() is a deep copy, which
 * is what undo uses. Functions that allocate return NULL / 0 on out-of-memory
 * and leave the song valid. */
#ifndef CORE_MODEL_H
#define CORE_MODEL_H

#include <stddef.h>
#include <stdint.h>

#define DEFAULT_PPQN 480
#define DEFAULT_BPM 120.0
#define NAME_MAX_LEN 64

/* A named place in the song (Transport > Add Marker): kept with the document like the locators and cue points, not in the song. */
#define MARKER_MAX 64
#define PORT_NONE "(none)"       /* a track's input or output set to nothing at all (not a device's name: the default is the empty string) */
typedef struct { int tick; char name[NAME_MAX_LEN]; } Marker;

/* A raw channel-voice message at a tick: status in b[0], len is 2 or 3. */
typedef struct { int tick; uint8_t len; uint8_t b[3]; } Event;

typedef struct {
    int tick, length;            /* relative to the part */
    uint8_t pitch, velocity, channel;   /* channel is 0-15 */
} Note;

/* The Inspector's play parameters (the handbook's chapter 4.2): a track and a part each have a set, and they change what is
 * played, never what is stored. 0 is always "off", so a zeroed set does nothing. compression and length are percent
 * (0 off, else 1-400: 50 halves, 200 doubles); transpose is semitones, velocity an offset, delay is ticks. */
typedef struct {
    int transpose, velocity, compression, length, delay;
    /* What a part sends when it starts (the Inspector's Bank, Program and Volume): stored as the number sent plus one, so
     * that 0 is off like the others. A part's own value, if it has one, wins over its track's; see playparams.h. */
    int bank, program, volume;
    int pan;                     /* the MIDI Mixer's pan (controller 10), kept like the others (the number sent plus one; 0: off); the Inspector's Pan row */
} PlayParams;
/* A track's set and a part's set together: transpose, velocity and delay add, the percentages multiply. Neutral values:
 * 0, 0, 100, 100, 0. */
typedef struct { int transpose, velocity, compression, length, delay; } PlayEffect;

/* Part Info's filter (the handbook's 4.2.8): kinds of MIDI data a part does not send when it plays, though it still holds them.
 * `kinds` is a set of PF_ bits; a controller listed in `ctl` (the number plus one, 0 for an empty slot) is blocked on its own
 * even when PF_CONTROL (every controller) is not set. Notes are never filtered. A zeroed filter lets everything through. */
enum { PF_POLY = 1, PF_CHANNEL = 2, PF_BEND = 4, PF_PROGRAM = 8, PF_CONTROL = 16, PF_ALL = 31 };
typedef struct { unsigned char kinds; unsigned char ctl[4]; } PartFilter;
int part_filter_blocks(const PartFilter *f, const Event *e);
int part_filter_neutral(const PartFilter *f);

#define AUDIO_FILE_MAX 96
#define CLIP_GAIN_MIN -600
#define CLIP_GAIN_MAX 240

/* A part plays what is in it between its start and its end (start + length): a part made shorter hides what is
 * past its end, and made longer again shows it. loop_len, if set, makes the part repeat: its content is
 * only [0, loop_len), played again and again until the part ends (the part may be many times longer). */
/* A fade's curve, described as a fade in (level against how far through it is); a fade out is the same curve run backwards. Fast: loud early (a fade in jumps up then
 * eases, a fade out holds and drops away at the end); Slow is the other way about; S-curve is gentle at both ends. Equal power keeps two overlapping regions' power constant. */
enum { FADE_LINEAR, FADE_EQUAL_POWER, FADE_FAST, FADE_SLOW, FADE_SCURVE, FADE_CURVES };
const char *fade_curve_name(int curve);
#define FADE_MAX_US 600000000       /* ten minutes: a bound for the reader */

typedef struct {
    int start, length;           /* ticks, on the arrange page */
    int mute;                    /* a muted part is not played (it is still saved in a MIDI file, which cannot hold the mute) */
    int loop_len;                /* 0: not looped; otherwise the length of the repeating pattern (< length to have any effect) */
    PlayParams play;             /* this part's play parameters (see PlayParams) */
    PartFilter filter;           /* what it does not send when it plays (see PartFilter) */
    char name[NAME_MAX_LEN];
    char file[AUDIO_FILE_MAX];   /* an audio region (a part of an audio track): the file it plays, by name relative to the project folder ("Audio/take-001.wav"); empty for MIDI */
    int gain;                    /* (audio region) its own level, in tenths of a dB, -600 to +240: the Clip Gain of the Track Info pane, on top of the track's fader */
    int fade_in_us, fade_out_us; /* (audio region) a fade in at its start and out at its end, in microseconds (time, so that a tempo change leaves them alone); 0 none. Never longer than the region */
    int fade_in_curve, fade_out_curve;   /* a FADE_ curve (a crossfade between two regions that overlap is equal power: the two together keep their loudness) */
    int64_t file_offset_us;      /* ...and where in that file it begins, in microseconds (whatever the file's sample rate): trimming its start moves it */
    Event *events; int nevents, cevents;
    Note *notes; int nnotes, cnotes;
    /* What trimming the start has cut off, kept so that dragging the start back brings it again: notes and events with ticks before the part's start (negative, relative to the
     * start as it is now), never played, shown or edited. A note that was across the cut is kept whole here, flagged HEAD_SPLIT in its channel byte, its tail being what the part
     * still holds. Only arr_trim_parts reads and writes these (and the file, in its own chunks). */
    Note *head_notes; int nhead_notes, chead_notes;
    Event *head_events; int nhead_events, chead_events;
} Part;
#define HEAD_SPLIT 0x80          /* in a head note's channel: it was cut across, and the part holds the rest of it */

/* A track's duck (see duck.h and NOTES.md): its level dips at each trigger and recovers, sent as a controller while playing. Every field is
 * zero for "off" or the default, so a zeroed set does nothing. */
enum { DUCK_OFF, DUCK_GRID, DUCK_TRACK };                              /* source */
enum { DUCK_PUMP, DUCK_HARD, DUCK_SMOOTH, DUCK_SLOW, DUCK_SHAPES };    /* shape (the pump first: the default) */
enum { DUCK_GRID_4, DUCK_GRID_8, DUCK_GRID_16, DUCK_GRIDS };           /* a trigger every quarter, eighth or sixteenth note */
enum { DUCK_REL_4, DUCK_REL_8, DUCK_REL_16, DUCK_REL_2, DUCK_REL_1, DUCK_RELEASES };   /* the recovery takes a quarter, eighth... note (a whole note last) */
typedef struct {
    int amount;                  /* 0-100: how far the level falls at a trigger (100: to silence); 0 is off */
    int source;                  /* DUCK_OFF, DUCK_GRID or DUCK_TRACK */
    int grid;                    /* (DUCK_GRID) DUCK_GRID_* */
    int track;                   /* (DUCK_TRACK) the index of the track whose notes trigger it */
    int pitch;                   /* (DUCK_TRACK) only the notes of this pitch as they are played, stored as the pitch plus one; 0 any */
    int shape;                   /* DUCK_PUMP... */
    int release;                 /* DUCK_REL_* */
    int cc11;                    /* sent on controller 11 (expression) instead of 7 (volume) */
    int base;                    /* the level it returns to when the track has no controller data of its own, 1-127; 0: 100 for volume, 127 for expression */
} DuckSettings;

/* Automation of an audio track's volume or pan: points of (tick, value), in time order with one to a tick, the value going in a straight line from point to point and holding at the first before it and at the last after it.
 * A volume is in tenths of a dB (-600, off, to +60), a pan from -100 to +100. A lane with no points is not automated: the track's own fader and pan stand. */
typedef struct { int tick, value; } AutoPoint;
enum { AUTO_VOLUME = 0, AUTO_PAN = 1, AUTO_PARAMS = 2 };
/* How a track's fader and knob act on its automation while the song plays: Read follows it; Touch writes while the control is held, then glides back to what was there; Latch writes from the first touch until
 * the song stops; Write writes from the start of the pass whether the control is touched or not. */
enum { AUTO_READ = 0, AUTO_TOUCH = 1, AUTO_LATCH = 2, AUTO_WRITE = 3, AUTO_MODES = 4 };
const char *auto_mode_name(int mode);
#define AUTO_MAX 4096                /* points in a lane */

typedef struct {
    char name[NAME_MAX_LEN];
    int channel;                 /* default for an empty track, 0-15 */
    int mute;
    int solo;                    /* while any track is soloed, only the soloed ones sound */
    int folder;                  /* a Folder: a row that groups the tracks after it that are deeper than it (no parts of its own; see arrangement.h) */
    int depth;                   /* how deep in folders it is: 0 at the top level. A track is never more than one deeper than a folder just above it, or the same as another's */
    int collapsed;               /* (folders) the tracks inside are hidden in the track list */
    int drum;                    /* a Drum Track: what it plays goes through the song's drum map */
    int latency_ms;              /* -500..500: its MIDI is sent that many milliseconds early (a negative number: late). The program shows it the other way round, as the Delay that audio tracks have: plays later (+) or earlier (-), which is -latency_ms */
    int swing;                   /* how far its swung steps are pushed, 50 (straight) to 74 percent of the way through each pair; 0 is straight too (see swing.h) */
    int swing_grid;              /* the steps it swings: SWING_OFF (0), 1/8, 1/16 or 1/32 */
    char input[NAME_MAX_LEN];    /* the MIDI input it records from, by the name the system gives it; "" is the default input, PORT_NONE is no input at all */
    char port[NAME_MAX_LEN];     /* the MIDI output it plays to, by the name the system gives it; "" is the default output, PORT_NONE is no output (it plays nowhere). An audio track uses the same two: "" or PORT_NONE */
    PlayParams play;             /* play parameters for every part of the track */
    DuckSettings duck;
    int audio;                   /* an audio track: its parts are regions that play files (Part.file), with no notes; see NOTES.md (the audio entries) */
    int audio_mono;              /* (audio) one channel instead of two */
    int audio_invert;            /* (audio) the polarity is inverted: every sample is turned upside down (before the fader), for a microphone that is out of phase with another */
    int volume;                  /* (audio) in tenths of a dB, -600 (off) to +60; 0 is 0 dB */
    int pan;                     /* (audio) -100 (left) to +100 (right) */
    int auto_mode;               /* (audio) AUTO_READ ... AUTO_WRITE: saved with the song */
    int duck_threshold;          /* (audio) its duck follows an audio track: how many dB below full scale that track must rise to trigger a dip (1-60); 0: 24. Saved with the song */
    int audio_delay_ms;          /* (audio) -500..500: its regions play this many milliseconds later (earlier if negative), to line a track up with the others: saved with the song */
    int auto_param;              /* (audio) which lane its envelope shows while the automation view is on: AUTO_VOLUME or AUTO_PAN. Runtime only (a view setting, not saved, and not an undo step; the App carries it across Undo) */
    int midi_lane;               /* (MIDI) which controller its automation view shows: an index into lane_auto() (0: Volume). Runtime only, like auto_param (the App carries it across Undo) */
    int auto_smooth;             /* (audio) its automation runs along a smooth curve through the points instead of straight lines: saved with the song */
    int auto_live;               /* (audio) runtime only: the lanes whose bits (1 << AUTO_VOLUME, 1 << AUTO_PAN) are set are being written, so the plan uses the control's own value and ignores the lane until the pass is merged */
    int rec_arm;                 /* (audio) armed to record: runtime only, never saved and not an undo step (the App carries it across Undo); a copy of the track is not armed */
    int monitor;                 /* (audio) hear the input while armed: 0 Auto, 1 On, 2 Off */
    int audio_in, audio_out;     /* (audio) which input and output of the device: 0 is the default, then 1, 2... */
    AutoPoint *autom[AUTO_PARAMS]; int nautom[AUTO_PARAMS], cautom[AUTO_PARAMS];    /* (audio) the volume and pan automation (see AutoPoint) */
    Part *parts; int nparts, cparts;
} Track;

/* One drum sound. `in` is the pitch the notes of a Drum Track are stored with (and the row Drum Edit shows them
 * in); what is sent is `out`, on `channel` (-1: the channel the note has). Changing `out` or `channel` re-aims the
 * sound without touching a single note. `in` is unique within the map. */
#define DRUM_MAP_MAX 64
#define DRUM_NAME_MAX 24
typedef struct { uint8_t in, out; int8_t channel; char name[DRUM_NAME_MAX]; } DrumSound;
typedef struct { DrumSound sound[DRUM_MAP_MAX]; int n; } DrumMap;

/* A tempo change. ramp: from this change to the next one the tempo glides in a straight line (in beats per minute over ticks) to the next change's, instead
 * of jumping there; the last change has nothing to glide to, so it cannot ramp. Zero is the jump, as it always was. */
typedef struct { int tick; double bpm; int ramp; } Tempo;

/* A time signature from bar `bar` (0-based) on: `num` beats a bar, a beat being 1/`den` of a whole note. They are
 * kept by bar, not by tick, so a change always starts at a bar line. Invariant: sorted by bar, and either none (the
 * song is 4/4 throughout) or the first is at bar 0. See bars.h. */
#define SIG_MAX 256
typedef struct { int bar; int num, den; } Signature;

/* Invariant: tempos is sorted by tick, non-empty, and tempos[0].tick == 0.
 * song_init and smf_read establish it; code that edits tempos keeps it. */
typedef struct {
    int ppqn;
    Track *tracks; int ntracks, ctracks;
    Tempo *tempos; int ntempos, ctempos;
    DrumMap drum_map;            /* one for the song; empty (n == 0) until one is made */
    Signature sigs[SIG_MAX]; int nsigs;      /* the time signatures; none means 4/4 */
} Song;

int  song_init(Song *s, int ppqn);          /* 1 on success */
void song_free(Song *s);
int  song_clone(Song *dst, const Song *src);
void part_free(Part *p);                    /* releases its arrays and zeroes it */
void track_free(Track *t);                  /* releases the track's parts */
int  part_add_head_note(Part *p, Note n);
int  part_add_head_event(Part *p, Event e);
int  part_clone(Part *dst, const Part *src);   /* a deep copy; 0 on out-of-memory (dst is then empty) */
/* Is the part really repeating: looped, and longer than the pattern. */
static inline int part_is_looped(const Part *p) { return p->loop_len > 0 && p->loop_len < p->length; }
/* How long the part's own content is: the pattern of a looped part, else the whole part. This is what the editors show. */
static inline int part_pattern_len(const Part *p) { return part_is_looped(p) ? p->loop_len : p->length; }
/* Make the content what the part plays: every repeat becomes real notes and events, and anything hidden past
 * the end is dropped. The part is then not looped. 0 on out-of-memory (the part is untouched). */
int  part_flatten(Part *p);

Track *song_add_track(Song *s, const char *name, int channel);

int  auto_clamp(int param, int value);                                      /* a value held to what a volume (-600..60) or a pan (-100..100) can be */
/* Put a point in a lane: replaces the one at that tick, else is inserted in time order. The value is held to its range, the tick to 0 or more. Returns the point's index, or -1 (out of memory, or AUTO_MAX points). */
int  track_auto_set(Track *t, int param, int tick, int value);
void track_auto_remove(Track *t, int param, int index);                     /* out of range: nothing */
int  track_auto_copy(Track *dst, const Track *src);                         /* a deep copy of both lanes into a track that has none yet; 0 on out-of-memory (dst has none then) */
/* The lane's value at a tick (fractional): straight between points, held outside them, `dflt` with no points. */
/* About how many bytes of memory the song holds (the notes, events and automation of every part and track: what a snapshot of it for Undo costs), for budgeting. */
size_t song_bytes(const Song *s);
double auto_value_at(const AutoPoint *points, int n, double tick, double dflt);
/* The same, along a smooth curve through the points instead of straight lines when `smooth` (see core/autocurve.h). */
double auto_value_curve(const AutoPoint *points, int n, double tick, double dflt, int smooth);
Part  *track_add_part(Track *t, int start, int length, const char *name);
int    part_add_note(Part *p, Note n);
int    part_add_event(Part *p, Event e);
int    song_add_tempo(Song *s, int tick, double bpm);   /* keeps the invariant */
/* What the program lets a tempo be (a file may hold others, and plays them). */
#define TEMPO_MIN 20.0
#define TEMPO_MAX 300.0
double tempo_clamp(double bpm);
/* The tempo change in force at `tick`: its index in tempos (always valid: there is one at tick 0). */
int    song_tempo_index_at(const Song *s, int tick);
/* Give `tick` the tempo `bpm` (clamped): changes the one already there, else adds a change. 0 on out-of-memory. */
int    song_set_tempo(Song *s, int tick, double bpm);
/* Remove the change at `index`. Not the first one (the song always has a tempo from tick 0): 0 for that or a bad index. */
int    song_remove_tempo(Song *s, int index);
/* Make the change at `index` glide to the next one (or jump to it again). 0 for a bad index or the last change, which cannot ramp. */
int    song_set_tempo_ramp(Song *s, int index, int ramp);

static inline int note_end(const Note *n) { return n->tick + n->length; }
static inline int part_end(const Part *p) { return p->start + p->length; }
int song_length_ticks(const Song *s);

/* Everything a part plays as events relative to the part, offs before ons at the
 * same tick (a note ending where the next begins must send its off first).
 * Caller frees *out. */
int part_messages(const Part *p, Event **out, int *n);
/* The same as it is played with play parameters `fx` (NULL: none). Delay moves notes and events within the part: one
 * pushed past either end is not played. A note's length is scaled first, then its velocity (compressed, then offset, kept
 * 1-127) and pitch (a note moved off the keyboard is not played). */
int part_messages_fx(const Part *p, const PlayEffect *fx, Event **out, int *n);
/* What track `track`'s part `part` plays: part_messages_fx with the two sets of parameters combined. The drum map is not
 * applied here (it is the last step, on the messages). */
int song_part_messages(const Song *s, int track, int part, Event **out, int *n);
/* The effect of a track's set with a part's. */
void play_effect(const PlayParams *track, const PlayParams *part, PlayEffect *out);
/* Make the part's stored content what it plays with `fx` (loops written out, anything it would not play dropped): the
 * part is then played without the parameters and sounds the same. 0 on out-of-memory (the part is untouched). */
int part_bake(Part *p, const PlayEffect *fx);
/* Every playable message of unmuted tracks, in absolute ticks, stable-sorted by
 * time. Caller frees *out. */
int song_events_absolute(const Song *s, Event **out, int *n);
/* Whether a track sounds: not muted, and either nothing is soloed or it is. */
int track_audible(const Song *s, int track);
/* The same list with each message's track, and (audible_only = 0) the silenced tracks included: the
 * transport applies mute and solo as it plays, so they can change without rebuilding the schedule. */
typedef struct { Event e; int track; } TaggedEvent;
int song_events_tagged(const Song *s, int audible_only, TaggedEvent **out, int *n);

/* Tempo map: ticks <-> seconds honouring tempo changes. */
double song_seconds_at(const Song *s, double tick);
double song_tick_at(const Song *s, double seconds);
double song_seconds_per_tick(const Song *s, double bpm);
double song_bpm_at(const Song *s, int tick);            /* the tempo in force at a tick */

#endif
