/* Shared by app.c and the files that were split from it (app_audio.c, app_drums.c, app_song.c, app_jobs.c, app_ports.c, app_parts.c): what the App's parts need to know of one another. Private to the App: nothing outside includes it. */
#ifndef APP_INTERNAL_H
#define APP_INTERNAL_H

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

enum { PK_NONE, PK_TRACK_NAME, PK_PART_NAME, PK_CHANNEL, PK_REPEAT, PK_QUANTIZE, PK_BEEP, PK_METRONOME,
       PK_DRUM_SOUND, PK_DRUM_NAME, PK_DRUM_VELOCITY, PK_TEMPO_CHANGE, PK_PART_POSITION, PK_MARKER, PK_TRACK_SWING, PK_TRACK_DELAY, PK_AUDIO_DELAY, PK_CROSSFADE, PK_LOGICAL, PK_LANE_CC, PK_CLIP_GAIN };      /* what a prompt is asking */

#define PROMPT_TEXT 80                   /* what one prompt field can hold: room to spare */

#define FILE_FIXED 13        /* the File menu up to and including the rule after Revert; see sync_recent_menu */

/* The controllers the lane menu names, and so the numbers lane_name knows (Mod Wheel, Breath, Volume, Pan, Expression, Sustain, Reverb, Chorus). */
#define LANE_NAMED 8

/* What source id a track's input has in the inbox: 0 for the default input (a track with none of its own, or one that names it), the number of
 * its own port otherwise (1 and up), and SRC_NOTHING when it names an input that is not known, which then records nothing. */
#define SRC_NOTHING 254
#define SRC_NONE 253                    /* the track has no input at all: not even the computer's keys reach it */
typedef struct { int track, start, length; int64_t offset_us; char name[96]; } AudioTakeResult;        /* what a finished audio take becomes: a region on its track */

/* The song was edited while it plays: have the transport carry on with the edited one. Done at most every LIVE_GAP seconds, so that dragging
 * a note is heard as it goes without a new schedule on every pixel; the last change of a drag is always carried over, a moment after. */
#define LIVE_GAP 0.1

/* The MIDI lamps: each message that goes out or comes in lights its lamp for a short while, however many follow. */
#define MIDI_LAMP_SECONDS 0.07

enum { PICK_NONE = 0, PICK_OUTPUT, PICK_INPUT, PICK_TRACK, PICK_SYNC, PICK_TRACK_IN, PICK_CHANNEL, PICK_SWING_GRID, PICK_TRACK_TYPE, PICK_TRACK_MONITOR, PICK_TRACK_AUTO, PICK_AUTO_PARAM, PICK_LOGICAL_OP };

typedef struct { int track, swing; } SwingEdit;

typedef struct { int track; DuckSettings duck; int threshold; } DuckEdit;

typedef struct { int track; char name[MIDI_NAME_MAX]; } PortEdit;

typedef struct { int track, value; } MonitorEdit;

/* An audio track's input chosen from its list: channel < 0 is the default or None by name (the channel pick is kept for None, cleared for the default); else the 1-based input or pair. */
typedef struct { int track, output; const char *name; } AudioOutEdit;                 /* output: the pair or channel picked, or -1 for the default / none by name */

typedef struct { int track, channel; const char *name; } AudioInEdit;

#define AUTO_SNAP_MIN_PX 12            /* auto snap never goes finer than this many pixels between steps */

enum { TE_SEGMENT, TE_ADD, TE_EDIT, TE_DELETE, TE_DELETE_SET };
typedef struct { int op, index, tick; double bpm; int ramp; const int *set; int nset; } TempoEdit;          /* ramp: 1 glides to the next change, 0 jumps, -1 leaves it as it is */

/* One undo step. The running schedule and position maths belong to the old tempo map and bar lines (the click is
 * made from them), so a change while playing restarts from where the song is. */
typedef int (*MapEdit)(Song *song, const void *arg);

typedef struct { int track, part, dstart, dlength; } RegionEdit;

typedef struct { int track, part, which, value; } ParamEdit;

typedef struct { int track, part; PartFilter filter; } FilterEdit;

typedef struct { int track, part, start, length; } PositionEdit;

typedef struct { int op, index, bar, num, den; } SigEdit;
enum { SE_SET, SE_DELETE };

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

enum { ASK_NONE, ASK_UNSAVED, ASK_OVERWRITE, ASK_NOTICE, ASK_REVERT, ASK_DRUM_OFF, ASK_EXPORT_CLIP, ASK_CLEAN_AUDIO };
enum { THEN_NONE, THEN_NEW, THEN_OPEN, THEN_QUIT };

/* A job that can take a while runs in the middle of an event: it reports its progress here. The window for it appears only if the job is still going after job.delay seconds
 * (a short one never flashes it), and the pump lets the window be drawn and hear Cancel. Returns 1 to go on, 0 once Cancel was asked for. */
#define JOB_DELAY 0.4
#define JOB_REPAINT 0.05

#define NORMAL_PEAK 0.9999                       /* "full scale", a hair under it, so that rounding to 24 bits cannot cut anything */

/* The files in the project's Audio folder that no region of the song uses, nor of anything Undo or Redo can still bring back (every snapshot in the history is looked through):
 * those are the only ones that can go without losing something a key press can reach. */
typedef struct { char (*names)[AUDIO_FILE_MAX]; int n, cap; } NameSet;

#define PINCH_STEP 0.05                                                      /* spread change that makes a step (the trackpad's width is 1) */
#define PINCH_GAP 0.4                                                        /* seconds without one that start the sum afresh */

/* -- what the files share ---------------------------------------------------------------------------------------------------- */

/* from app.c */
void dir_of(const char *path, char *out, size_t size);
int in_project(const char *path);
int song_audio_names(const Song *s, const char **names, int max);
void set_title(App *app, const char *path);
void qmem_clear(App *app);
void app_save_prefs(App *app);
void marks_of(const App *app, MtkMarks *m);
void apply_marks(App *app, const MtkMarks *m);
MidiOut *port_for(App *app, const char *name);
void inports_sync(App *app, int force);
void send_on_track(App *app, int track, const uint8_t *msg, int len);
void thru_send(void *ud, const uint8_t *msg, int len);
void select_record_track(App *app);
void begin_recording(App *app);
void begin_punch(App *app, int start, int end);
void finish_recording(App *app, double end_position);
int loop_bounds(const App *app, int *left, int *right);
void configure_player(App *app);
int app_set_sync_input(App *app, const char *name);
void play_pressed(App *app);
void marker_apply(App *app, const char *text);
int song_position(const App *app);
int carry_on(App *app);
void toggle_cycle(App *app);
void record_button(App *app);
void toggle_punch(App *app, int which);
int app_dirty(const App *app);
const char *base_name(const char *path);
void ask(App *app, int kind, const char *message, int n, const char *const *labels, int def, int cancel);
void notice(App *app, const char *what, const char *path, const char *why);
void tell_user(App *app, const char *message);
void pump(App *app);
void app_open_file(App *app, const char *path);

/* from app_audio.c */
int song_has_audio_regions(const Song *s);
void audio_drop(App *app);
void audio_play_from(App *app, double tick, double at_time);
void audio_sync(App *app);
void audio_refresh(App *app);
int audio_record_open(App *app, int from_tick, int to_tick);
int audio_record_collect(App *app, AudioTakeResult *out, int *dropped_ms);
int audio_take_apply(App *app, const AudioTakeResult *r);
void play(App *app);
void stop(App *app, int rewind);
void seek(App *app, double tick);
void play_from(App *app, int tick);
void gain_release(App *app, int track, int which);
void touch_finish_all(App *app, int end_tick);
void set_track_gain(App *app, int track, int which, int value, int first);
void tool_erase(App *app, int track, int part, int first);
void tool_glue(App *app, int track, int part);
void tool_mute(App *app, int track, int part);
void tool_split(App *app, int track, int part, int tick);
void fade_edit(App *app, int track, int part, int us, int flags);
void auto_edit(App *app, int track);
void set_clip_gain(App *app, int tenths);
void set_clip_fades(App *app, const FadeValues *fv);
void toggle_mute(App *app, int track);
void toggle_solo(App *app, int track);
void button(App *app, int which);

/* from app_drums.c */
int drum_target(App *app);
void set_track_type(App *app, int track, int type);
void toggle_drum_track(App *app);
void app_drum_sound_prompt(App *app, int track, int pitch);
void name_drum_sound(App *app);
void standard_drum_map(App *app);
void apply_drum_prompt(App *app, char text[PROMPT_MAX_FIELDS][PROMPT_TEXT]);
void default_dir(const App *app, char *out, size_t size);
void show_file_dialog(App *app, int mode, const char *dir, const char *name);
void stem_of(const App *app, char *out, size_t size);
void show_save_as(App *app);
void perform(App *app, int then, const char *path);
void request(App *app, int then, const char *path);

/* from app_song.c */
int edit_map(App *app, MapEdit fn, const void *arg);
int edit_tempo_map(App *app, const TempoEdit *e);
void app_tempo_prompt(App *app, int index);
void apply_tempo_prompt(App *app, char text[PROMPT_MAX_FIELDS][PROMPT_TEXT]);
int app_set_tempo_point(App *app, int index, int tick, double bpm);
void app_delete_tempos(App *app, const int *indices, int n);
void app_delete_tempo(App *app, int index);
void app_preview_stop(App *app);
void app_mix_set(App *app, int track, int which, int value, int first);
int freeze_scope_has_params(const App *app);
void freeze_play(App *app);
void apply_part_filter(App *app, const PartFilter *filter);
void part_info(App *app);
void part_position(App *app);
void apply_part_position(App *app, char text[PROMPT_MAX_FIELDS][PROMPT_TEXT]);
int do_sig_edit(Song *s, const void *arg);
void app_signature_prompt(App *app, int index);
void signature_prompt(App *app, int index, int at_bar);
void apply_signature(App *app, int index, int bar_typed, int num, int den);
void app_delete_signature(App *app, int index);
void tempo_key(App *app, int key);

/* from app_ports.c */
int track_swing_fn(Song *s, const void *arg);
int commit_swing_fn(Song *s, const void *arg);
int track_duck_fn(Song *s, const void *arg);
int audio_delay_fn(Song *s, const void *arg);
int track_delay_fn(Song *s, const void *arg);
void open_picker(App *app, int kind, int track);
void open_combo(App *app, int kind, int track, Rect field);
void apply_combo(App *app, int row);
void apply_pick(App *app, int row);

/* from app_parts.c */
void structure_changed(App *app);
int begin_edit(App *app);
void end_edit(App *app, int changed);
int selected_parts(App *app, PartRef *out, int max);
void select_track(App *app, int track);
void new_track(App *app);
void delete_track(App *app);
void duplicate_track(App *app);
void move_track_to(App *app, int from, int to);
void copy_track_to(App *app, int from, int to);
void move_track(App *app, int delta);
void new_folder(App *app);
void shift_track(App *app, int delta);
void ungroup_folder(App *app);
void toggle_folder(App *app, int track);
void new_part(App *app);
void import_audio_file(App *app, const char *path);
void new_part_at(App *app, int track, int tick);
void brush_part(App *app, int track, int start, int length);
void delete_parts(App *app);
void copy_parts(App *app);
void cut_parts(App *app);
void paste_parts(App *app);
void select_all_parts(App *app);
void split_parts(App *app);
void ask_logical(App *app, int op);
void glue_parts(App *app);
void loop_seam_selected(App *app, int dloop);
void resize_selected_parts(App *app, int dlength, int loop);
void trim_selected_parts(App *app, int dstart);
void mute_parts(App *app);
void unloop_parts(App *app);
void move_selected_parts(App *app, int dtick, int dtrack, int copy);
void ask_text(App *app, int kind, const char *title, const char *label, const char *initial, int maxlen, int numeric);
int primary_part(const App *app, PartRef *out);
void rename_track(App *app);
void edit_channel(App *app);
void rename_part(App *app);
void repeat_parts(App *app);
void edit_quantize(App *app);
void beep_pitch_dialog(App *app);
void metronome_dialog(App *app);
void preferences_dialog(App *app);
void keys_dialog(App *app);
void apply_prompt(App *app, char text[PROMPT_MAX_FIELDS][PROMPT_TEXT]);
void undo_redo(App *app, int redo);
int app_push_undo(App *app);
void app_drop_undo(App *app);
void app_open_key_edit(App *app, int track, int part);
void app_open_drum_edit(App *app, int track, int part);
void app_open_list_edit(App *app);
void app_open_master(App *app);
void app_open_mixer(App *app);
void app_open_inspector(App *app);
void selected_part(const App *app, int *track, int *part);

/* from app_jobs.c */
int export_audio_with(App *app, const char *path, int locators, double gain);
int export_to(App *app, const char *path);
void show_export(App *app, int kind);
void merge_file(App *app, const char *path);
void revert(App *app);
int save_to(App *app, const char *path);
void saved(App *app);
void save(App *app);
void clean_audio_ask(App *app);
void clean_audio(App *app);

#endif
