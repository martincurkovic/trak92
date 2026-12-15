/* Keyboard shortcuts: which key does which command, in sets (presets) that can be changed.
 *
 * A command is a name (a stable id, for the preferences file), the menu action it runs, and a chord. The table of commands is fixed here; what is
 * variable is the chord of each, and a preset is one way of filling those in (Miditrak's own, the Cubase 1.x / 2.x handbook's, and keys in the
 * spirit of Ableton Live and of Logic). A Keymap is the chords in force. Keys that do something that is not a command (the arrows, the cue point
 * digits, the numeric keypad, the tempo bend) are not here and cannot be moved. No SDL calls: only its key codes. */
#ifndef KEYMAP_H
#define KEYMAP_H

#include <stddef.h>

enum { KM_CMD = 1, KM_SHIFT = 2, KM_ALT = 4 };          /* the same bits as the app's MOD_ */
#define KM_MAX_COMMANDS 80

typedef struct { int key, mods; } Chord;                 /* key 0: no shortcut */
typedef struct { const char *id, *label; int action; } Command;

enum { PRESET_MIDITRAK, PRESET_CUBASE, PRESET_ABLETON, PRESET_LOGIC, PRESET_COUNT };

/* The chords in force. `preset` says which set they came from: below PRESET_COUNT a built-in one, else PRESET_COUNT + the index of a custom set. */
typedef struct { int preset; Chord chord[KM_MAX_COMMANDS]; } Keymap;

/* Custom sets: the user's own, saved with the preferences. Each is a whole keymap under a name; the built-in sets cannot be edited, so changing a
 * key in one makes a custom set of it first. */
#define KM_MAX_SETS 8
#define KM_SET_NAME 24
typedef struct { char name[KM_SET_NAME]; Chord chord[KM_MAX_COMMANDS]; } KeySet;
typedef struct { KeySet set[KM_MAX_SETS]; int n; } KeySets;

int  keymap_count(void);                                 /* how many commands there are */
const Command *keymap_command(int index);
int  keymap_index_of(const char *id);                    /* by id, or -1 */
int  keymap_index_of_action(int action);                 /* the command that runs this menu action, or -1 */
const char *keymap_preset_name(int preset);
int  keymap_preset_by_name(const char *name);            /* -1 if there is none by that name */

/* Fill in a preset's chords (every command not bound by it gets none). */
void keymap_load_preset(Keymap *k, int preset);
/* The built-in sets and then the custom ones, as one list for a pop-up. */
int  keysets_total(const KeySets *s);
const char *keysets_name(const KeySets *s, int index);
int  keysets_index_by_name(const KeySets *s, const char *name);      /* -1 if there is none */
void keysets_select(Keymap *k, const KeySets *s, int index);          /* load a set from the list (an index out of range loads Miditrak's) */
/* A new custom set holding the chords of k ("Custom 1", "Custom 2"...), which k now belongs to; its index in the list, or -1 if there are
 * KM_MAX_SETS already. */
int  keysets_fork(KeySets *s, Keymap *k);
/* If k belongs to a custom set, write its chords back into it. */
void keysets_store(KeySets *s, const Keymap *k);
/* Remove a custom set (not a built-in one: returns 0). k is moved to Miditrak's if it belonged to it; to the same set if it was another. */
int  keysets_delete(KeySets *s, Keymap *k, int index);

/* Rename a custom set. The name is trimmed. KEYSET_OK, or why not: a built-in set (or no such one), nothing in it, or the name is another set's
 * (built-in ones too). Keeping a set's own name is fine. */
enum { KEYSET_OK = 0, KEYSET_FIXED, KEYSET_EMPTY, KEYSET_TAKEN };
int  keysets_rename(KeySets *s, int index, const char *name);

/* The command a key press is, or -1. Shift, Cmd and Alt must match exactly; a few keys count as others (keypad + for =, Enter for Return). */
int  keymap_find(const Keymap *k, int key, int mods);
/* Give a command a chord. Any other command that had it loses it (its index is returned, or -1). A key of 0 clears the command's shortcut. */
int  keymap_assign(Keymap *k, int command, Chord chord);
/* "Cmd Shift Z", "Space", "Return", "F1", "[": for menus and the shortcuts dialog. */
void keymap_chord_text(Chord c, char *out, size_t size);
/* 1 if the chord is one that cannot be a shortcut (a modifier key alone). */
int  keymap_chord_refused(Chord c);

#endif
