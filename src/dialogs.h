/* The two modal windows: an alert (a message and up to three buttons) and the file
 * dialog (Open and Save As). Both are ordinary panels that never touch the app:
 * they record an answer, and the app reads it with *_result and removes them. */
#ifndef DIALOGS_H
#define DIALOGS_H

#include <stddef.h>

#include "core/model.h"
#include "chrome.h"
#include "wm.h"

enum { PANEL_FILE = 10, PANEL_ALERT = 11, PANEL_PROMPT = 12, PANEL_PREFS = 13, PANEL_PARTINFO = 14, PANEL_PICKER = 15, PANEL_KEYS = 16, PANEL_DUCK = 17, PANEL_SIG = 18, PANEL_FADES = 19, PANEL_PROGRESS = 20, PANEL_UPDATE = 21 };

/* The OK and Cancel buttons every dialog has in its lower right corner (OK at the right edge, Cancel to its left), as `which` (DLG_CANCEL or DLG_OK) of a dialog `w` by `h` pixels with buttons `bw`
 * wide, and which of them a point is on: they were written out in each of the six dialogs. */
enum { DLG_NONE = 0, DLG_CANCEL, DLG_OK };
#define DIALOG_BUTTON_H 22
static inline Rect dialog_button_rect(int which, int w, int h, int bw) {
    int y = h - 12 - DIALOG_BUTTON_H;
    return which == DLG_OK ? rect_make(w - 12 - bw, y, bw, DIALOG_BUTTON_H) : rect_make(w - 12 - bw - 18 - bw, y, bw, DIALOG_BUTTON_H);
}
static inline int dialog_button_at(const Panel *p, int bw, int x, int y) {
    Rect c = chrome_content(p->rect);
    for (int b = DLG_CANCEL; b <= DLG_OK; b++) if (rect_contains(dialog_button_rect(b, c.w, c.h, bw), x, y)) return b;
    return DLG_NONE;
}

/* The character a key types in a text field, or 0: letters (shifted for capitals), digits, space and a few
 * safe symbols (. - _ ( ) # + '), never '/' or ':'. The keyboard is assumed US, as SDL keycodes are. */
int dialog_typed_char(int key, int mods);

/* -- Prompt: typed fields and OK / Cancel ------------------------------------------------ */

/* The most fields a prompt takes: more than two are laid out two to a row. */
#define PROMPT_MAX_FIELDS 8

/* One field: its label, its starting text (the first thing typed replaces it) and its length limit. */
typedef struct { const char *label; const char *initial; int maxlen; } PromptField;

/* `initial` starts in the field; the first thing typed replaces it. numeric: digits only. At most maxlen characters. */
Panel *prompt_new(int canvas_w, int canvas_h, const char *title, const char *label, const char *initial,
                  int maxlen, int numeric);
int    prompt_result(const Panel *p, char *out, size_t size);   /* 0 while open, 1 OK (text in out), -1 cancelled */
/* The same with two numeric fields (Tab moves between them); each needs something in it for OK to work. */
Panel *prompt2_new(int canvas_w, int canvas_h, const char *title, const char *label1, const char *initial1, int maxlen1,
                   const char *label2, const char *initial2, int maxlen2);
int    prompt2_result(const Panel *p, char *out1, size_t size1, char *out2, size_t size2);
/* A prompt with up to PROMPT_MAX_FIELDS fields; Tab, Up and Down move between them (Tab wraps, Shift-Tab goes back).
 * numeric applies to every field. NULL if nfields is out of range. */
Panel *prompt_fields_new(int canvas_w, int canvas_h, const char *title, const PromptField *fields, int nfields,
                         int numeric);
/* An answered prompt's text: field `index` in out. The answer is 0 while open, 1 for OK, -1 for Cancel. */
int    prompt_field_result(const Panel *p, int index, char *out, size_t size);

/* -- Picker: choose one of a list -------------------------------------------------------- */

/* `items` are copied; `selected` starts highlighted. At most 10 rows show at once, the rest scroll. */
Panel *picker_new(int canvas_w, int canvas_h, const char *title, const char *prompt, const char *const *items, int n, int selected);
int    picker_result(const Panel *p);               /* 0 while open, 1 OK, -1 cancelled */
int    picker_selected(const Panel *p);             /* the row chosen (or highlighted, while open) */

/* -- Preferences ------------------------------------------------------------- */

/* The settings the dialog edits: 1/0 for the five switches, 0-30 minutes of auto save (0 off), and the audio output (the metronome's beep and the audio tracks): a device by
 * name ("" the system's default), the device to record from (by name, "" the output's own) and a buffer size in frames (0 the usual). audio_available is 0 when the beep has no device (the two rows are then
 * dimmed); devices are the names to choose from, copied when the dialog opens. */
#define PREFS_DEVICES_MAX 16
typedef struct {
    int tips, remember_zoom, reverse_scroll, play_last, play_selection, vsync;
    int autosave_minutes;
    int rec_offset_ms;               /* audio recording: milliseconds more (or fewer, negative) than the device's own latency to move a take earlier by, -500 to 500 */
    char audio_device[128];
    char audio_input[128];           /* the input device by name ("" the output's own) */
    int audio_frames;
    int audio_available;
    int ndevices;
    char devices[PREFS_DEVICES_MAX][128];
    int ninputs;
    char inputs[PREFS_DEVICES_MAX][128];
} PrefsValues;

Panel *prefsdialog_new(int canvas_w, int canvas_h, const PrefsValues *current);
int    prefsdialog_result(const Panel *p);          /* 0 while open, 1 OK, -1 cancelled */
/* The answers, once answered (or while open), brought into range. */
void   prefsdialog_values(const Panel *p, PrefsValues *out);

/* -- Part Info ---------------------------------------------------------------- */

/* The filter of a part: switches for the kinds of data (PF_*) and four controller numbers, starting as `filter` is. */
Panel *partinfo_new(int canvas_w, int canvas_h, const char *part_name, const PartFilter *filter);   /* part_name NULL: the input filter's (what is not recorded or passed on) */
int    partinfo_result(const Panel *p);             /* 0 while open, 1 OK, -1 cancelled */
void   partinfo_filter(const Panel *p, PartFilter *out);   /* what was chosen (a controller field left empty is no controller) */

/* -- Alert ------------------------------------------------------------------ */

#define ALERT_MAX_BUTTONS 3

/* Buttons are laid out left to right, the way they read. `default_button` answers
 * Return, `cancel_button` answers Esc (-1: none). Centred on a canvas_w x canvas_h screen. */
Panel *alert_new(int canvas_w, int canvas_h, const char *title, const char *message,
                 int nbuttons, const char *const *labels, int default_button, int cancel_button);
int    alert_result(const Panel *p);              /* -1 until answered, then the button index */
Rect   alert_button_rect(const Panel *p, int index);   /* on the screen, as it is now drawn (for tests) */

/* -- File dialog -------------------------------------------------------------- */

/* Open lists songs (.mtk) and MIDI files; Save As lists songs and adds .mtk; Export lists MIDI files and adds .mid. */
enum { FILE_OPEN = 0, FILE_SAVE, FILE_EXPORT, FILE_AUDIO, FILE_EXPORT_WAV };        /* FILE_AUDIO: choose a WAV file to bring into the song (it opens like FILE_OPEN); FILE_EXPORT_WAV: name a WAV file for the mix (it saves like FILE_EXPORT) */

/* Lists folders and the files the mode calls for in `dir` (falls back to "/" if unreadable).
 * `name` is the suggested file name when saving. */
Panel *filedialog_new(int canvas_w, int canvas_h, int mode, const char *dir, const char *name);
/* For the manual's pictures: a folder whose path starts `real` is shown as if it started `shown` (a made-up home folder, not the maker's own). "" turns it off. */
void filedialog_alias(const char *real, const char *shown);
/* 0 while open, 1 once a file was chosen (path filled in), -1 if cancelled. For a
 * save, the mode's extension is added to a name that lacks it. */
int    filedialog_result(const Panel *p, char *path, size_t size);

/* What the dialog is showing, for tests. */
const char *filedialog_dir(const Panel *p);
int         filedialog_count(const Panel *p);
const char *filedialog_entry(const Panel *p, int index, int *is_dir);
int         filedialog_selected(const Panel *p);
const char *filedialog_name(const Panel *p);          /* the text typed in the Save field */
int    filedialog_is_midi_name(const char *name);
int    filedialog_is_wav_name(const char *name);
int    filedialog_is_song_name(const char *name);       /* ends in .mtk */
void   filedialog_join(char *out, size_t size, const char *dir, const char *name);

/* -- Keyboard shortcuts --------------------------------------------------------------- */

#include "keymap.h"

/* A list of every command with its shortcut. Click a row to choose it, double-click it (or press Return) and then the key you want: it becomes the
 * shortcut, taken from any command that had it (Esc gives up; Delete or Backspace clears the chosen one). The drop-down at the top lists the
 * built-in sets and the user's own; New copies the set shown into a custom one, and changing a key in a built-in set does that first. The
 * dialog works on a copy: only OK hands it back. */
Panel *keysdialog_new(int canvas_w, int canvas_h, const Keymap *current, const KeySets *sets);
int    keysdialog_result(const Panel *p);           /* 0 while open, 1 OK, -1 cancelled */
void   keysdialog_keymap(const Panel *p, Keymap *out, KeySets *out_sets);

/* -- Track Duck ----------------------------------------------------------------------- */

#include "core/duck.h"

/* The settings of track `track`'s duck, in a dialog: Amount, what it follows (off, a grid, another track), the note, shape, release, controller and
 * level. OK hands back every setting, whether the track follows something or not. */
Panel *duckdialog_new(int canvas_w, int canvas_h, const Song *song, int track);
int    duckdialog_result(const Panel *p);           /* 0 while open, 1 OK, -1 cancelled */
void   duckdialog_values(const Panel *p, DuckSettings *out);
int    duckdialog_threshold(const Panel *p);        /* following an audio track: the level (dB below full scale, 1-60) that makes it duck, 0: the usual */

/* -- Time Signature ------------------------------------------------------------------------- */

/* Bar (only if with_bar), Number of Beats (1-32, typed) and Note Value (a list of 1, 2, 4, 8, 16 and 32, the only values a beat can have) as a dialog;
 * Number of Beats is directly above Note Value. `title` must outlive the dialog (a literal). */
Panel *sigdialog_new(int canvas_w, int canvas_h, const char *title, int with_bar, int bar, int num, int den);
int    sigdialog_result(const Panel *p);            /* 0 while open, 1 OK, -1 cancelled */
void   sigdialog_values(const Panel *p, int *bar, int *num, int *den);     /* bar: 1-based as typed; 1 when there is no Bar field */

/* -- Region fades -------------------------------------------------------------------------------- */

/* The fade in and fade out of the selected audio regions: a length typed in milliseconds (0 is none) and a curve from a list (Linear, Equal power, Fast, Slow, S-curve,
 * each drawn as a little picture). `in_us` and the rest are the values to start from. OK hands back every value. */
typedef struct { int in_us, out_us, in_curve, out_curve; } FadeValues;
Panel *fadedialog_new(int canvas_w, int canvas_h, const FadeValues *start);
int    fadedialog_result(const Panel *p);           /* 0 while open, 1 OK, -1 cancelled */
void   fadedialog_values(const Panel *p, FadeValues *out);

/* -- Progress ------------------------------------------------------------------------------------ */

/* A modal window for a job that takes a while: a line of text, a bar (0 to 1) and Cancel (or Esc), which only sets a flag the job looks at. */
Panel *progressdialog_new(int canvas_w, int canvas_h, const char *title);
void   progressdialog_set(Panel *p, const char *label, double fraction);
int    progressdialog_cancelled(const Panel *p);

#endif
