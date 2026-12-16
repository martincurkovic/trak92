/* The Arrange window: info strip, track list, bar ruler, parts, scroll bars and
 * the transport strip, in System 7 chrome.
 *
 * It is a view over a Song. It owns only UI state (selection, scroll position, a drag in progress,
 * the pressed transport button) and never edits the song: a click or a finished drag comes back as an
 * ArrangeEvent for the app to act on, which is what lets undo live in one place.
 *
 * Selection: `selected` is the record track; `selected_part` (or -1) is the part last clicked; `sel`
 * holds any further parts picked with Shift-click or the rubber band. The selected parts are
 * all of those together (arrange_selection). Parts are addressed by index, so the app clears the
 * selection when the song is replaced (arrange_song_replaced). */
#ifndef ARRANGE_H
#define ARRANGE_H

#include "core/arrangement.h"
#include "core/model.h"
#include "gfx.h"

#define TRANSPORT_BUTTONS 10
#define ARR_MAX_SEL 256

/* Modifier bits, the same values as the app's MOD_SHIFT / MOD_ALT. */
enum { ARR_MOD_SHIFT = 2, ARR_MOD_ALT = 4 };

/* Transport button indices, in drawing order. */
enum { BTN_ZERO, BTN_REWIND, BTN_FORWARD, BTN_STOP, BTN_PLAY, BTN_RECORD, BTN_CLICK, BTN_CYCLE, BTN_PUNCH_IN, BTN_PUNCH_OUT };

enum { REC_NEW, REC_MERGE, REC_REPLACE };

typedef struct {
    const Song *song;
    const char *title;      /* shown in the title bar after "Arrange - " */
    double playhead;        /* ticks */
    int playing, armed, recording, metronome, rec_mode;
    int multirecord;        /* Multirecord is on: a MIDI track's A box arms it, as an audio track's does */
    int counting_in;        /* playing, but still in the count-in */
    int cycle;              /* looping between the locators */
    int punch_in, punch_out;    /* recording starts at the left locator / ends at the right one */
    int punch_wait;         /* a punched take is armed and the song has not reached its start yet */
    int left, right;        /* locators, in ticks */
    int song_start, song_end;   /* the song start and end markers, in ticks (the end 0: not set: the end of the last part) */
    const Marker *markers;  /* named markers, sorted by tick (drawn as tags at the top of the ruler), or NULL */
    int nmarkers;
    const char *sync_text;      /* "Clock: waiting" or "Clock: following" while Sync to Clock is on, else NULL */
    double sync_bpm;            /* following: the master's tempo, shown in the Tempo field in place of the song's (0: not following) */
    const char *typing_text;    /* "Keys C4 v100" while Musical Typing is on, else NULL */
    const char *time_text;  /* the SMPTE readout for the song position ("00:00:01:12"), or NULL */
    int midi_in_lit, midi_out_lit;   /* the lamps at the left of the transport bar */
    const char *snap, *quant;   /* "1/16", "1/8T": shown in the info strip */
    struct Tips *tips;      /* where to register hover help, or NULL */
    const int *cue;         /* cue points in ticks, -1 where unset (CUE_POINTS of them), or NULL */
    int ncue;
    int snap_ticks;         /* the grid the Snap setting names (what dragging a part snaps to, unless snap_off or Shift) */
    int snap_off;           /* Snap > Off */
    const char *tempo_edit; /* text being typed into the tempo field, or NULL */
    const Event *capture;   /* what has been recorded so far, absolute ticks (note-ons are shown) */
    int ncapture;
    int active;             /* the front window: drawn with the ruled title bar */
    int drop_tick, drop_track;  /* a file is being dragged over the window: where a WAV would start (-1: nothing is) and the audio track it would go on (-1: a new one) */
    int drop_len;               /* ... and, if the file is known, how many ticks the region would last (0: not known) and its file name */
    const char *drop_name;
    float meter_l, meter_r;     /* the selected audio track's peak on each side since the last draw (1.0 is full scale), from the engine; meter_track is which track (-1: none) */
    int meter_track;
    int rec_audio_start;        /* audio takes are being recorded from this tick (-1: none): each drawn growing from there to the playhead, on the tracks listed (a take that is waiting for its punch in is not yet there) */
    int rec_audio_tracks[16], rec_audio_n;
    struct AudioFiles *audio;   /* the song's audio files, for the waveforms in audio regions (or NULL: none are drawn) */
} ArrangeView;

typedef enum {
    AR_NONE, AR_TOGGLE_MUTE, AR_BUTTON, AR_EDIT_TEMPO, AR_EDIT_SIGNATURE, AR_OPEN_PART,
    AR_SEEK, AR_LOCATORS, AR_MOVE_PARTS, AR_NEW_PART_AT, AR_RENAME_TRACK, AR_EDIT_CHANNEL, AR_RESIZE_PARTS, AR_LOOP_PARTS, AR_TRIM_PARTS, AR_MOVE_TRACK, AR_OPEN_MENU, AR_BEND, AR_PANE, AR_TEMPO_POINT, AR_TEMPO_EDIT, AR_SIG_EDIT, AR_TOGGLE_FOLDER, AR_TEMPO_GLIDE, AR_LANE_SIZE, AR_SIG_ADD, AR_SIG_MOVE, AR_TRACK_TYPE, AR_MARKER_MOVE, AR_TRACK_GAIN, AR_LOOP_SEAM, AR_LANE_TOGGLE, AR_AUTO_EDIT, AR_TOOL_ERASE, AR_TOOL_SPLIT, AR_FADE, AR_TOGGLE_ARM, AR_GAIN_RELEASE, AR_ZOOMED, AR_AUTO_PARAM, AR_TOOL_GLUE, AR_TOOL_MUTE, AR_BRUSH_PART,
} ArrangeEventKind;
/* AR_BRUSH_PART: the Brush tool was dragged along an empty stretch of MIDI track `index`: a part from tick `tick` of `tick2` ticks, from the nearest bar to the nearest bar.
 * AR_TOOL_GLUE: the Glue tool was clicked on part `part` of track `index`: it is joined with the next part of the track (index -1: it was dragged over several: the ones selected are joined, as Glue Parts does). AR_TOOL_ERASE: likewise (index -1: the selected ones, all that the Eraser crossed). AR_TOOL_MUTE: the Mute tool was clicked on it: its mute is flipped.
 * AR_AUTO_PARAM: the box under an audio or MIDI track's name (shown while the automation view is on) was clicked: track `index`; `tick` and `tick2` are the screen point its list drops from.
 * AR_ZOOMED: a zoom slider was let go of: the zoom is to be remembered (see the preference).
 * AR_GAIN_RELEASE: the fader (part 0) or knob (part 1) of audio track `index` was let go of: with an automation mode other than Read, the app ends what it was writing.
 * AR_TOGGLE_ARM: the A box of an audio track: it is armed or disarmed for recording (track `index`); a MIDI track's A box only chooses it, as before, unless Multirecord is on and it arms it too.
 * index: the track, or the button; part: for AR_OPEN_PART, a double-click on a part.
 * AR_TRACK_GAIN: an audio track's volume (part 0, tenths of a dB) or pan (part 1, -100..100) is being set from the pane's fader or knob: track `index`, new value `tick`; `tick2` is 1
 * on the first of a drag, where the app takes its undo step.
 * AR_LANE_TOGGLE: the arrow of a global lane was clicked (index 0 the Tempo lane, 1 the Signature lane) and the lane has folded away or come back: the app remembers it.
 * AR_TOOL_ERASE: the Eraser was clicked on part `part` of track `index`. AR_TOOL_SPLIT: the Scissors were clicked on it, at song position `tick` (to the Snap setting, inside the part).
 * AR_FADE: the Fade tool is dragging a fade of audio part `part` of track `index`: its new length is `tick` microseconds; `tick2` is 0 for the fade in, 1 for the fade out, plus 2 on the first change of the drag (the undo step).
 * AR_AUTO_EDIT: an automation point of audio (or, in its `part`, MIDI) track `index` was added, moved or deleted by the mouse: what exactly is in Arrange.auto_edit (read it when this comes).
 * AR_LOOP_SEAM: the seam of the selected looped parts (where the pattern ends and the first repeat begins) was dragged by `tick` ticks.
 * AR_MARKER_MOVE: a marker tag is being dragged: the marker at `tick` is now at `tick2` (sent as it moves, not when it is let go).
 * AR_SEEK: a click on the ruler, to song position `tick`. AR_LOCATORS: dragging along the
 * ruler, which sets the locators to tick..tick2 (snapped to beats, tick < tick2).
 * AR_LOCATORS: also from dragging one flag of the pair on its own, the other staying where it is.
 * AR_MOVE_TRACK: a track was dragged by its name in the list: track `index` goes to place `tick` (the others shift); tick2 is 1 for a copy
 * (Alt held when released), which leaves the original where it is.
 * AR_OPEN_MENU: a click on a field of the info strip: index 0 Rec (record mode), 1 Snap, 2 Quantize; tick, tick2 where its pop-up menu drops from.
 * AR_PANE: a click in the Track Info pane on its field `index` (a PANE_ value); the toggle is dealt with here, the app is told so it can remember it.
 * AR_TEMPO_POINT: a tempo change was made in the tempo lane: `index` is the change that was dragged (-1: a new one), `tick` where it goes, `tick2` the
 * tempo in hundredths of a beat a minute. AR_TEMPO_EDIT: a double-click on change `index`. AR_SIG_EDIT: a click on the mark of signature change `index`.
 * AR_TOGGLE_FOLDER: a click on the triangle of folder `index`.
 * AR_TEMPO_GLIDE: a click on the corner of tempo change `index` (where its line meets the jump to the next one): make it glide to the next, or jump again.
 * AR_SIG_ADD: a double-click on the Signature lane at bar `index` (0-based), to make a signature change there.
 * AR_TRACK_TYPE: a click on the type column of track `index`: its menu (MIDI Track / Drum Track) drops from canvas point (tick, tick2).
 * AR_SIG_MOVE: a signature tag was dragged to another bar: change `index` goes to bar `tick` (0-based; never the first change, never bar 0).
 * AR_LANE_SIZE: the tempo lane was resized by its top edge; its height is Arrange.tl_h.
 * AR_BEND: a bend button under the Tempo field went down (index -1: slower, +1: faster) or came up (index 0).
 * AR_NEW_PART_AT: a double-click on empty space in track `index`, at song position `tick`: make a part there.
 * AR_MOVE_PARTS: the selected parts were dragged by `tick` ticks and `tick2` tracks; index is 1 to copy
 * (Alt held when released). AR_RESIZE_PARTS / AR_LOOP_PARTS: the selected parts' ends were dragged by `tick` ticks (from
 * a part's lower right corner, or its upper right one, which repeats it). AR_TRIM_PARTS: their starts were dragged by `tick` ticks
 * (from the left edge of a part). AR_RENAME_TRACK / AR_EDIT_CHANNEL: a double-click on a track's name / channel. */
typedef struct { ArrangeEventKind kind; int index; int part; int tick, tick2; } ArrangeEvent;

/* The Track Info pane: the settings of the selected track, in a column at the left of the Arrange window (Cubase's Trackinfo). */
#define PANE_W 140
#define PANE_TAB_W 15
enum { PANE_NAME, PANE_INPUT, PANE_OUTPUT, PANE_TYPE, PANE_CHANNEL, PANE_SWING_GRID, PANE_SWING, PANE_DELAY, PANE_DUCK, PANE_TOGGLE, PANE_MONO, PANE_PAN, PANE_VOLUME, PANE_MONITOR, PANE_CLIP, PANE_INVERT, PANE_FADES, PANE_AUTO, PANE_SMOOTH, PANE_MUTE, PANE_SOLO, PANE_REGION, PANE_FIELDS };

#define TEMPO_LANE_H 58
#define TEMPO_LANE_MIN_H 28
#define LANE_STRIP_H 14               /* a global lane folded away: its name and its arrow, and nothing else */
#define SIG_LANE_H 18                 /* the Signature lane under the tempo lane (shown with it) */
#define TEMPO_SEL_MAX 128

typedef enum { DRAG_NONE, DRAG_RULER, DRAG_PARTS, DRAG_BAND, DRAG_VTHUMB, DRAG_HTHUMB, DRAG_RESIZE, DRAG_LOOP, DRAG_TRIMSTART, DRAG_LOC_LEFT, DRAG_LOC_RIGHT, DRAG_TRACK, DRAG_TEMPO, DRAG_TBAND, DRAG_TLANE, DRAG_SIG, DRAG_PLAYHEAD, DRAG_MARKER, DRAG_PAN, DRAG_VOLUME, DRAG_SEAM, DRAG_AUTO, DRAG_FADE, DRAG_HZOOM, DRAG_VZOOM, DRAG_ZBAND, DRAG_BRUSH, DRAG_STROKE } ArrangeDrag;

/* The tools of the mouse in Arrange (T opens the palette; Logic has the same). The Pointer is the ordinary behaviour; the others change what a click on a part, or on empty row, does. */
enum { TOOL_POINTER, TOOL_PENCIL, TOOL_ERASER, TOOL_SCISSORS, TOOL_TRIM, TOOL_FADE, TOOL_GLUE, TOOL_MUTE, TOOL_ZOOM, TOOL_BRUSH, TOOLS };

typedef struct {
    int tool;               /* the tool in hand (TOOL_*) */
    int fade_track, fade_part, fade_out, fade_us, fade_pushed;   /* DRAG_FADE: the region, which end (0 in, 1 out), its length now, and whether the first change has been sent */
    int selected;           /* selected (record) track */
    int selected_part;      /* part of that track last clicked, or -1 */
    PartRef sel[ARR_MAX_SEL]; int nsel;   /* more selected parts (not including the one above) */
    Rect full;              /* the window's whole content, pane and transport bar included (absolute) */
    Rect pane;              /* the Track Info pane at the left of the window, as drawn last (absolute) */
    Rect pane_field[PANE_FIELDS];   /* its clickable fields; w == 0 where not shown */
    int pane_collapsed;     /* the pane is shrunk to its tab (View > Track Info; remembered in the preferences) */
    int tempo_lane;         /* the tempo lane under the tracks is shown (View > Tempo Lane) */
    int tempo_sel;          /* the tempo change selected in it (an index into the song's tempos), or -1; with several selected, -1 */
    int tsel[TEMPO_SEL_MAX], ntsel;   /* every selected change (a click, Shift-click, or a rubber band drawn over empty lane) */
    Rect tband;             /* DRAG_TBAND: the rubber band, in content coordinates */
    int tl_h;               /* the lane's height (dragged by its top edge), or 0 for TEMPO_LANE_H */
    int tpt_index, tpt_tick;   /* DRAG_TEMPO: the change being dragged (-1: a new one) and where it would go now... */
    double tpt_bpm;            /* ...and at what tempo */
    int tpt_new;               /* it began on empty lane: a click makes the change, where a click on an existing one only selects it */
    double tl_lo, tl_hi;    /* the tempo range the lane spans, as drawn last */
    double last_tpt_time;   /* a click on a change, for the double-click that types its value: when, and which */
    int last_tpt_index;
    Rect sig_rect[64];      /* the tags of the signature changes shown in the Signature lane (absolute), and which change each is (-1: the song's opening 4/4, which has none yet) */
    int sig_index[64], nsig_rects;
    int sig_drag_index, sig_drag_from, sig_drag_bar;   /* DRAG_SIG: the change being dragged, the bar it began at and the bar it would go to now */
    int sig_sel;            /* the signature change chosen in it (an index into the song's sigs), or -1 */
    double last_sig_time;   /* a click on a tag or on empty lane, for the double-click: when, and which (a tag's index; -2 for the lane) */
    int last_sig_index;
    int pressed;            /* transport button being held, or -1 */
    Rect bend_btn[2];       /* the slower and faster bend buttons (absolute, as drawn last) */
    int bend_held;          /* which of them is down: -1, 0 (none) or +1 */
    int first_track;        /* scroll: the row at the top of the list (a row of the list as shown: a collapsed folder's tracks have none) */
    int *vis, *vpos;        /* the tracks that have a row, in order (vis[row] is the track), and each track's row, -1 if a collapsed folder hides it */
    int nvis, ntr, vcap;    /* how many rows, how many tracks there were when this was made, and the room in vis and vpos */
    int scroll_tick;        /* scroll: the tick at the left edge of the parts */

    Rect button[TRANSPORT_BUTTONS];   /* canvas coordinates, from the last draw */
    Rect tempo_field;
    Rect sig_field;               /* the Signature field, which a click edits (absolute, as drawn last) */
    double last_click_time;           /* for double-click: when, and on which part */
    int last_click_track, last_click_part;
    double last_empty_time;           /* a click on empty track space, for the double-click that makes a part: when, which track + 1, where */
    int last_empty_track, last_empty_x;
    int empty_double, empty_tick;           /* ... and it is the second of a double-click, which makes a part there when released */
    int empty_press_track, empty_press_x;   /* the press on empty track space now held: it counts as a click only if it did not drag */
    double last_name_time;            /* ... and on a track's name or channel */
    int last_name_track, last_name_col;
    Rect content;                     /* the window's content area, likewise */
    int visible_rows, view_ticks;     /* how much fits, from the last draw */
    int row_h;                        /* the height of a track in pixels: one of a few steps, see arrange_set_row_height */
    int multirecord;                  /* from the view: the A box of a MIDI track arms it (see AR_TOGGLE_ARM) */
    double px_per_tick;               /* the horizontal zoom, one of a few steps, see arrange_zoom_time */
    int snap_ticks;

    ArrangeDrag drag;                 /* a press in progress */
    int press_x, press_y, press_tick, press_row;
    int drag_moved, drag_dtick, drag_dtrack;     /* DRAG_PARTS: where it would drop */
    Rect marker_rect[MARKER_MAX];     /* the marker tags as last drawn (content-relative), so a press on one can find it */
    int marker_tick[MARKER_MAX];      /* and where each is */
    int nmarker_rects;
    int brush_pencil;                 /* the stroke is the Pencil's: its ends are on the Snap grid, not on bars, and a click without a drag makes the usual one-bar part */
    int stroke_pushed;                /* the Eraser stroke has made its undo step (its first deletion) */
    int stroke_x, stroke_y;           /* DRAG_STROKE (the Eraser or the Glue dragged): where the pointer was last, so that a quick stroke misses no part */
    int brush_track, brush_from, brush_to, brush_start, brush_len;   /* the Brush tool: the track, the bars (ticks) its stroke runs from and to, and the part that would make (length 0: none) */
    int zoom_end_tick;                /* the Zoom tool: the tick under the pointer while a span is dragged (the start is band_tick) */
    int auto_view;                    /* the automation view is on (audio tracks show a parameter's envelope over their regions and clicks edit it); which one is each track's own, Track.auto_param (the box under its name) */
    int auto_saved_row_h;             /* the track height before the view made the rows taller (0: it did not) */
    int auto_sel_track, auto_sel_tick;   /* the point last clicked, to delete (track -1: none); a point is named by its tick, which is unique in its lane */
    int auto_track, auto_tick, auto_value, auto_pushed;   /* DRAG_AUTO: the track, where the point held is now (and its value), and whether the first change has been sent (the undo step) */
    double last_auto_time; int last_auto_track, last_auto_tick;   /* the last press on a point, for the double-click that deletes it */
    int auto_part, auto_sel_part;     /* (a MIDI track's point) the part it is in: its events are named by tick within the part, as the audio points are by tick in the lane */
    struct { int op, param, first, from, to, value, part; } auto_edit;   /* what AR_AUTO_EDIT means: op 0 add (to, value), 1 move (from -> to, value), 2 delete (from); `first` starts an undo step */
    float meter_db[2], meter_hold[2];  /* the pane's level meter as drawn: the level and the peak hold, in dB (-120: nothing) */
    double meter_hold_at[2], meter_clip_at[2], meter_last;   /* when the hold was set, when it last clipped (0: not lately), and the last draw */
    int meter_for, meter_seen;        /* the track the meter state is for (-1: none yet); meter_seen: this draw showed it (if none does, it is forgotten) */
    int tempo_collapsed, sig_collapsed;   /* the global lanes folded to a strip (their arrows); remembered in the preferences */
    Rect lane_toggle[2];              /* the arrow cells, as last drawn (content-relative, like pane_field): w == 0 where the lane is not shown */
    int fader_top, fader_bottom;      /* the Track Info pane's fader: the y of its thumb at the top and at the bottom, as the field is */
    int gain_cur;                     /* DRAG_PAN / DRAG_VOLUME: the value last sent */
    int gain_start, gain_pushed;      /* DRAG_PAN / DRAG_VOLUME: the value when it was taken hold of, and whether the first change has been sent */
    int gain_press_y, gain_grab;      /* where the press was; the fader: the pointer's offset into its thumb */
    int gain_touch_track, gain_touch_param;   /* a fader or knob is held on an audio track whose automation mode writes: its track plus one (0: not), and which control, so letting go says so */
    double last_gain_time; int last_gain_field;   /* the last press on the fader or knob, for the double-click that puts it back (the field is 1 + PANE_PAN or PANE_VOLUME: zero means none) */
    int marker_cur, marker_moved;     /* DRAG_MARKER: where the marker held is now, and whether the press has turned into a drag (else it was a click) */
    int track_from, track_to;         /* DRAG_TRACK: the track held, and the place it would take */
    Rect info_field[3];               /* the Rec, Snap and Quantize fields of the info strip as last drawn (content-relative) */
    int loc_left, loc_right;          /* the locators as last drawn (ticks; right <= left: none shown), so a press on a flag can find it */
    int drag_reach;                   /* DRAG_PARTS / RESIZE / LOOP: the furthest end a part has been taken to in this drag */
    struct AudioFiles *audio;         /* the song's audio files as last drawn, to know how long a region can be (NULL: no limit) */
    int snap_off, snap_shift;         /* as last drawn: Snap is Off; and (set by the app on every move) Shift is held: either way a drag is free */
    int shift_unselect_track, shift_unselect_part;   /* a Shift-press on a part that was selected: it is taken out of the selection when let go, unless it was dragged (the track + 1; 0: none) */
    double playhead_tick;             /* where the playhead was drawn, so a press on it can take hold of it */
    int drag_dlength;                 /* DRAG_RESIZE / DRAG_LOOP: how much longer (or shorter) the ends would become;
                                         DRAG_TRIMSTART: how much later the starts would be */
    int ruler_dragged;
    Rect band;                        /* DRAG_BAND, in canvas coordinates */
    int band_tick;                    /* where the band began in time ... */
    double band_row;                  /* ... and in tracks (a fraction through a row), so scrolling carries it along */
    PartRef base[ARR_MAX_SEL]; int nbase;        /* what was selected before a Shift-band began */
    int grab;                         /* DRAG_*THUMB: pixels from the thumb's start to the press */
} Arrange;

void arrange_init(Arrange *a);
int  arrange_meter_moving(const Arrange *a);       /* the level meter is not at rest: keep redrawing so that it falls back */
void arrange_free(Arrange *a);
/* Work out which tracks have a row: all of them, except those inside a collapsed folder. Called by every function here that is given the song. */
void arrange_refresh(Arrange *a, const Song *song);
/* The track that is shown at a row of the list, and the row a track is shown at (-1 if hidden). Rows past the last row stand for the tracks
 * that a drop there would make, one after another. */
int  arrange_track_of_row(const Arrange *a, int row);
int  arrange_row_of_track(const Arrange *a, int track);
void arrange_draw(Arrange *a, Fb *fb, Rect window, const ArrangeView *view, int mouse_x);
ArrangeEvent arrange_mouse_down(Arrange *a, const Song *song, int x, int y, int mods);
/* Pointer moved with the button down: updates a drag, and returns AR_LOCATORS while dragging along the ruler. */
ArrangeEvent arrange_mouse_move(Arrange *a, const Song *song, int x, int y);
/* The pointer's shape over Arrange at (x, y): the arrow, or, over the right end of a part, the trim cursor (the lower
 * half: drag to change the part's length) or the loop cursor (the upper half: drag to repeat it). While such a drag is
 * under way it keeps its cursor wherever the pointer goes. There are no handles drawn on a part: this is how they show. */
enum { ARR_CURSOR_ARROW = 0, ARR_CURSOR_TRIM, ARR_CURSOR_LOOP, ARR_CURSOR_VSIZE, ARR_CURSOR_PENCIL, ARR_CURSOR_ERASER, ARR_CURSOR_SCISSORS, ARR_CURSOR_FADE, ARR_CURSOR_GLUE, ARR_CURSOR_MUTE, ARR_CURSOR_ZOOM, ARR_CURSOR_BRUSH, ARR_CURSORS };
int arrange_cursor(const Arrange *a, const Song *song, int x, int y);
/* Where a file dropped at (x, y) would go: the track whose row is under the point (-1: none) and the song position under it, to the Snap setting (-1: the point is
 * not over the time area). 0 if the point is outside Arrange altogether. */
int arrange_drop_at(const Arrange *a, const Song *song, int x, int y, int *track, int *tick);
/* Is (x, y) in the bar ruler? If so, the song position it means (a marker tag's own tick if it is on one, else the point to the Snap setting), for a right-click. */
int arrange_ruler_at(const Arrange *a, const Song *song, int x, int y, int *tick);
/* Returns AR_MOVE_PARTS, AR_RESIZE_PARTS or AR_LOOP_PARTS when a drag of parts is dropped somewhere new. */
ArrangeEvent arrange_mouse_up(Arrange *a, int mods);
/* While a drag is held near an edge of the parts area, scroll the view by a step and keep the drag following
 * the pointer (which has not moved). Called each frame while the button is down; 1 if the view moved. */
int  arrange_autoscroll(Arrange *a, const Song *song, int x, int y);
/* dx, dy: wheel clicks (dy > 0 scrolls up, dx > 0 scrolls left). */
void arrange_wheel(Arrange *a, const Song *song, int dx, int dy);

/* The selected parts: the primary one and the rest, valid and without repeats. Returns how many fit in `out`. */
int  arrange_selection(const Arrange *a, const Song *song, PartRef *out, int max);
int  arrange_is_selected(const Arrange *a, int track, int part);
void arrange_select_none(Arrange *a);                  /* no parts selected (the record track stays) */
void arrange_select(Arrange *a, const PartRef *refs, int n);   /* exactly these; the record track follows the first */
void arrange_song_replaced(Arrange *a);                /* undo, redo, a new document: indices mean nothing now */
/* The tempo changes selected in the lane (indices, ascending): how many, up to max. */
int  arrange_tempo_selected(const Arrange *a, int *out, int max);
void arrange_tempo_deselect(Arrange *a);
/* Select the previous / next track (delta -1 / +1), keeping it in view. */
void arrange_step_track(Arrange *a, const Song *song, int delta);
/* Select the previous / next part of the record track by start time. */
void arrange_step_part(Arrange *a, const Song *song, int delta);
void arrange_show_track(Arrange *a, int track);        /* scroll so it is visible */
/* Taller (delta > 0) or shorter (delta < 0) tracks by one step; 0 changes nothing. Returns 1 if the height changed. */
int  arrange_set_row_height(Arrange *a, int delta);
/* Zoom in (delta > 0) or out (delta < 0) along time by one step, keeping what is in the middle of the view there.
 * Returns 1 if the zoom changed. */
int  arrange_zoom_time(Arrange *a, int delta);
/* The automation view on or off. Turning it on makes the tracks taller (48 pixels, unless they are already) so the envelopes have room and each audio track has a line for its parameter box; turning it off puts the height back
 * if the view is what changed it. */
void arrange_set_auto_view(Arrange *a, int on);
/* The same, keeping the tick under screen x where it is (the wheel zooms about the pointer); a negative x is the middle of the view. */
int  arrange_zoom_time_at(Arrange *a, int delta, int x);
/* Taller or shorter tracks by a step, the track under screen y staying under it (negative y: the top stays). 1 if the height changed. */
int  arrange_zoom_rows_at(Arrange *a, const Song *song, int delta, int y);
/* The closest zoom at which the whole song (and a bar of room) fits the window, scrolled to the start. 1 if the zoom changed. */
int  arrange_zoom_fit(Arrange *a, const Song *song);
/* 1 if a step that way exists (for dimming the menu). */
int  arrange_can_zoom_time(const Arrange *a, int delta);
/* The current time zoom in pixels per tick, and setting it to the step nearest `ppt` (for preferences). */
double arrange_zoom_value(const Arrange *a);
void   arrange_restore_zoom(Arrange *a, double ppt);

#endif
