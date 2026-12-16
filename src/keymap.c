#include "keymap.h"

#include <SDL_keycode.h>
#include <stdio.h>
#include <string.h>

#include "app.h"       /* the A_ actions */

static const Command COMMANDS[] = {
    {"new", "New", A_NEW}, {"open", "Open...", A_OPEN}, {"save", "Save", A_SAVE}, {"save-as", "Save As...", A_SAVE_AS}, {"quit", "Quit", A_QUIT},
    {"undo", "Undo", A_UNDO}, {"redo", "Redo", A_REDO}, {"cut", "Cut", A_CUT}, {"copy", "Copy", A_COPY}, {"paste", "Paste", A_PASTE},
    {"select-all", "Select All", A_SELECT_ALL},
    {"zoom-in", "Zoom In", A_ZOOM_IN}, {"zoom-out", "Zoom Out", A_ZOOM_OUT}, {"taller", "Taller Tracks", A_TALLER}, {"shorter", "Shorter Tracks", A_SHORTER},
    {"zoom-fit", "Zoom to Fit", A_ZOOM_FIT}, {"window-1x", "Window Zoom 1x", A_ZOOM1}, {"window-2x", "Window Zoom 2x", A_ZOOM2}, {"window-3x", "Window Zoom 3x", A_ZOOM3},
    {"track-info", "Track Info Pane", A_TRACK_INFO}, {"tempo-lane", "Tempo Lane", A_TEMPO_LANE},
    {"drum-edit", "Drum Edit", A_DRUM_EDIT}, {"list-edit", "List Edit", A_LIST_EDIT}, {"master", "Master Track", A_MASTER}, {"part-info", "Part Info...", A_PART_INFO},
    {"new-track", "New Track", A_NEW_TRACK}, {"duplicate-track", "Duplicate Track", A_DUPLICATE_TRACK}, {"delete-track", "Delete Track", A_DELETE_TRACK},
    {"new-folder", "New Folder", A_NEW_FOLDER}, {"new-part", "New Part", A_NEW_PART}, {"repeat", "Repeat Parts...", A_REPEAT}, {"split", "Split at Song Position", A_SPLIT},
    {"glue", "Glue Parts", A_GLUE}, {"mute-parts", "Mute Parts", A_PART_MUTE}, {"solo", "Solo Track", A_SOLO}, {"mute-track", "Mute Track", A_MUTE_TRACK},
    {"play-stop", "Play / Stop", A_PLAY_STOP}, {"play", "Play", A_PLAY}, {"stop", "Stop", A_STOP}, {"rewind", "Stop and Rewind", A_REWIND},
    {"arm", "Record Arm", A_ARM}, {"metronome", "Metronome", A_METRO}, {"cycle", "Cycle", A_CYCLE}, {"punch-in", "Punch In", A_PUNCH_IN},
    {"punch-out", "Punch Out", A_PUNCH_OUT}, {"set-left", "Set Left Locator", A_SET_LEFT}, {"set-right", "Set Right Locator", A_SET_RIGHT},
    {"quantize", "Over Quantize", A_OVER_QUANTIZE}, {"quantize-note-on", "Note-On Quantize", A_NOTE_ON_QUANTIZE}, {"quantize-iterative", "Iterative Quantize", A_ITERATIVE_QUANTIZE},
    {"undo-quantize", "Undo Quantize", A_UNDO_QUANTIZE}, {"typing", "Musical Typing", A_TYPING}, {"step-input", "Step Input", A_STEP_INPUT},
    {"tool-menu", "Tool Palette", A_TOOL_MENU}, {"automation", "Show Automation", A_AUTO_VIEW}, {"preferences", "Preferences...", A_PREFS}, {"mixer", "Mixer", A_MIXER},
};
#define NCOMMANDS ((int)(sizeof COMMANDS / sizeof *COMMANDS))
_Static_assert(NCOMMANDS <= KM_MAX_COMMANDS, "KM_MAX_COMMANDS is too small");
_Static_assert((int)KM_CMD == (int)MOD_CMD && (int)KM_SHIFT == (int)MOD_SHIFT && (int)KM_ALT == (int)MOD_ALT, "the chord bits are the app's");

int keymap_count(void) { return NCOMMANDS; }
const Command *keymap_command(int i) { return i >= 0 && i < NCOMMANDS ? &COMMANDS[i] : NULL; }
int keymap_index_of(const char *id) {
    for (int i = 0; i < NCOMMANDS; i++) if (strcmp(COMMANDS[i].id, id) == 0) return i;
    return -1;
}
int keymap_index_of_action(int action) {
    for (int i = 0; i < NCOMMANDS; i++) if (COMMANDS[i].action == action) return i;
    return -1;
}

/* -- the presets ---------------------------------------------------------------------------------------------------------------- */

typedef struct { const char *id; int key, mods; } Binding;
#define CMD KM_CMD
#define SHIFT KM_SHIFT
#define ALT KM_ALT

/* Trak92's own: the Cubase handbook's Control keys as Cmd, and a letter for the switches of the transport bar. */
static const Binding TRAK92[] = {
    {"new", SDLK_n, CMD}, {"open", SDLK_o, CMD}, {"save", SDLK_s, CMD}, {"save-as", SDLK_s, CMD | SHIFT}, {"quit", SDLK_q, CMD},
    {"undo", SDLK_z, CMD}, {"redo", SDLK_z, CMD | SHIFT}, {"cut", SDLK_x, CMD}, {"copy", SDLK_c, CMD}, {"paste", SDLK_v, CMD}, {"select-all", SDLK_a, CMD},
    {"zoom-in", SDLK_EQUALS, CMD}, {"zoom-out", SDLK_MINUS, CMD}, {"taller", SDLK_EQUALS, CMD | SHIFT}, {"shorter", SDLK_MINUS, CMD | SHIFT},
    {"window-1x", SDLK_1, CMD}, {"window-2x", SDLK_2, CMD}, {"window-3x", SDLK_3, CMD}, {"preferences", SDLK_COMMA, CMD}, {"mixer", SDLK_x, 0},
    {"drum-edit", SDLK_d, CMD}, {"list-edit", SDLK_l, CMD}, {"master", SDLK_m, CMD}, {"part-info", SDLK_i, CMD},
    {"new-track", SDLK_t, CMD}, {"new-part", SDLK_p, CMD}, {"repeat", SDLK_k, CMD}, {"split", SDLK_b, CMD}, {"glue", SDLK_j, CMD}, {"solo", SDLK_s, 0},
    {"play-stop", SDLK_SPACE, 0}, {"play", SDLK_RETURN, 0}, {"stop", SDLK_ESCAPE, 0}, {"rewind", SDLK_HOME, 0},
    {"arm", SDLK_r, 0}, {"metronome", SDLK_m, 0}, {"cycle", SDLK_c, 0}, {"punch-in", SDLK_i, 0}, {"punch-out", SDLK_o, 0},
    {"set-left", SDLK_LEFTBRACKET, 0}, {"set-right", SDLK_RIGHTBRACKET, 0},
    {"quantize", SDLK_q, 0}, {"quantize-note-on", SDLK_w, 0}, {"quantize-iterative", SDLK_e, 0},
    {"tool-menu", SDLK_t, 0}, {"automation", SDLK_a, 0},
};

/* The Cubase 1.x / 2.x handbook's commands: the Control (here Cmd) keys of its menus, [S] for solo, [Q] to quantize, the Spacebar and Enter to play.
 * Not the extras Trak92 added (the single letters for record, click and the locators). */
static const Binding CUBASE[] = {
    {"new", SDLK_n, CMD}, {"open", SDLK_o, CMD}, {"save", SDLK_s, CMD}, {"save-as", SDLK_s, CMD | SHIFT}, {"quit", SDLK_q, CMD},
    {"undo", SDLK_z, CMD}, {"redo", SDLK_z, CMD | SHIFT}, {"cut", SDLK_x, CMD}, {"copy", SDLK_c, CMD}, {"paste", SDLK_v, CMD}, {"select-all", SDLK_a, CMD},
    {"zoom-in", SDLK_EQUALS, CMD}, {"zoom-out", SDLK_MINUS, CMD}, {"taller", SDLK_EQUALS, CMD | SHIFT}, {"shorter", SDLK_MINUS, CMD | SHIFT},
    {"window-1x", SDLK_1, CMD}, {"window-2x", SDLK_2, CMD}, {"window-3x", SDLK_3, CMD}, {"preferences", SDLK_COMMA, CMD}, {"mixer", SDLK_x, 0},
    {"drum-edit", SDLK_d, CMD}, {"list-edit", SDLK_l, CMD}, {"master", SDLK_m, CMD}, {"part-info", SDLK_i, CMD},
    {"new-track", SDLK_t, CMD}, {"new-part", SDLK_p, CMD}, {"repeat", SDLK_k, CMD}, {"split", SDLK_b, CMD}, {"glue", SDLK_j, CMD}, {"solo", SDLK_s, 0},
    {"play-stop", SDLK_SPACE, 0}, {"play", SDLK_RETURN, 0}, {"stop", SDLK_ESCAPE, 0}, {"rewind", SDLK_HOME, 0},
    {"quantize", SDLK_q, 0},
};

/* Keys in the spirit of Ableton Live: Cmd+E splits, Cmd+D duplicates, Cmd+J consolidates, Cmd+L loops, Cmd+U quantizes; Space plays. */
static const Binding ABLETON[] = {
    {"new", SDLK_n, CMD}, {"open", SDLK_o, CMD}, {"save", SDLK_s, CMD}, {"save-as", SDLK_s, CMD | SHIFT}, {"quit", SDLK_q, CMD},
    {"undo", SDLK_z, CMD}, {"redo", SDLK_z, CMD | SHIFT}, {"cut", SDLK_x, CMD}, {"copy", SDLK_c, CMD}, {"paste", SDLK_v, CMD}, {"select-all", SDLK_a, CMD},
    {"zoom-in", SDLK_EQUALS, CMD}, {"zoom-out", SDLK_MINUS, CMD}, {"taller", SDLK_EQUALS, CMD | SHIFT}, {"shorter", SDLK_MINUS, CMD | SHIFT},
    {"window-1x", SDLK_1, CMD}, {"window-2x", SDLK_2, CMD}, {"window-3x", SDLK_3, CMD}, {"preferences", SDLK_COMMA, CMD}, {"mixer", SDLK_x, 0},
    {"new-track", SDLK_t, CMD | SHIFT}, {"duplicate-track", SDLK_d, CMD | SHIFT}, {"repeat", SDLK_d, CMD}, {"split", SDLK_e, CMD}, {"glue", SDLK_j, CMD},
    {"new-part", SDLK_m, CMD | SHIFT}, {"mute-track", SDLK_0, 0}, {"solo", SDLK_s, ALT}, {"list-edit", SDLK_l, CMD | SHIFT}, {"drum-edit", SDLK_d, CMD | ALT},
    {"play-stop", SDLK_SPACE, 0}, {"play", SDLK_RETURN, 0}, {"stop", SDLK_ESCAPE, 0}, {"rewind", SDLK_HOME, 0},
    {"arm", SDLK_F9, 0}, {"metronome", SDLK_o, 0}, {"cycle", SDLK_l, CMD}, {"set-left", SDLK_LEFTBRACKET, 0}, {"set-right", SDLK_RIGHTBRACKET, 0},
    {"quantize", SDLK_u, CMD}, {"quantize-iterative", SDLK_u, CMD | SHIFT}, {"undo-quantize", SDLK_u, CMD | ALT},
    {"tempo-lane", SDLK_t, CMD | ALT}, {"typing", SDLK_k, CMD},
};

/* Keys in the spirit of Logic: R records, C is the cycle, K the click, S solos and M mutes the track, I and O set the locators, Q quantizes. */
static const Binding LOGIC[] = {
    {"new", SDLK_n, CMD}, {"open", SDLK_o, CMD}, {"save", SDLK_s, CMD}, {"save-as", SDLK_s, CMD | SHIFT}, {"quit", SDLK_q, CMD},
    {"undo", SDLK_z, CMD}, {"redo", SDLK_z, CMD | SHIFT}, {"cut", SDLK_x, CMD}, {"copy", SDLK_c, CMD}, {"paste", SDLK_v, CMD}, {"select-all", SDLK_a, CMD},
    {"zoom-in", SDLK_EQUALS, CMD}, {"zoom-out", SDLK_MINUS, CMD}, {"taller", SDLK_EQUALS, CMD | SHIFT}, {"shorter", SDLK_MINUS, CMD | SHIFT},
    {"window-1x", SDLK_1, CMD}, {"window-2x", SDLK_2, CMD}, {"window-3x", SDLK_3, CMD}, {"preferences", SDLK_COMMA, CMD}, {"mixer", SDLK_x, 0},
    {"new-track", SDLK_n, CMD | ALT}, {"duplicate-track", SDLK_d, CMD}, {"delete-track", SDLK_BACKSPACE, CMD}, {"split", SDLK_t, CMD}, {"glue", SDLK_j, CMD},
    {"repeat", SDLK_r, CMD}, {"drum-edit", SDLK_d, CMD | ALT}, {"list-edit", SDLK_l, CMD | ALT}, {"master", SDLK_m, CMD | ALT},
    {"play-stop", SDLK_SPACE, 0}, {"play", SDLK_RETURN, 0}, {"stop", SDLK_0, 0}, {"rewind", SDLK_HOME, 0},
    {"arm", SDLK_r, 0}, {"cycle", SDLK_c, 0}, {"metronome", SDLK_k, 0}, {"solo", SDLK_s, 0}, {"mute-track", SDLK_m, 0},
    {"punch-in", SDLK_i, 0}, {"punch-out", SDLK_o, 0}, {"set-left", SDLK_LEFTBRACKET, 0}, {"set-right", SDLK_RIGHTBRACKET, 0},
    {"quantize", SDLK_q, 0}, {"quantize-iterative", SDLK_q, SHIFT}, {"undo-quantize", SDLK_q, ALT},
    {"tool-menu", SDLK_t, 0}, {"automation", SDLK_a, 0},
};

static const struct { const char *name; const Binding *b; int n; } PRESETS[PRESET_COUNT] = {
    {"Trak92", TRAK92, (int)(sizeof TRAK92 / sizeof *TRAK92)},
    {"Cubase 1.x / 2.x", CUBASE, (int)(sizeof CUBASE / sizeof *CUBASE)},
    {"Ableton style", ABLETON, (int)(sizeof ABLETON / sizeof *ABLETON)},
    {"Logic style", LOGIC, (int)(sizeof LOGIC / sizeof *LOGIC)},
};

const char *keymap_preset_name(int preset) { return preset >= 0 && preset < PRESET_COUNT ? PRESETS[preset].name : ""; }
int keymap_preset_by_name(const char *name) {
    for (int i = 0; i < PRESET_COUNT; i++) if (strcmp(PRESETS[i].name, name) == 0) return i;
    return -1;
}

void keymap_load_preset(Keymap *k, int preset) {
    memset(k, 0, sizeof *k);
    if (preset < 0 || preset >= PRESET_COUNT) preset = PRESET_TRAK92;
    k->preset = preset;
    for (int i = 0; i < PRESETS[preset].n; i++) {
        int c = keymap_index_of(PRESETS[preset].b[i].id);
        if (c >= 0) k->chord[c] = (Chord){PRESETS[preset].b[i].key, PRESETS[preset].b[i].mods};
    }
}

/* -- using it ----------------------------------------------------------------------------------------------------------------- */

static int normal_key(int key) {
    switch (key) {
    case SDLK_PLUS: case SDLK_KP_PLUS: return SDLK_EQUALS;
    case SDLK_KP_MINUS: return SDLK_MINUS;
    case SDLK_KP_ENTER: return SDLK_RETURN;
    case SDLK_KP_DIVIDE: return SDLK_SLASH;
    default: return key;
    }
}

int keymap_find(const Keymap *k, int key, int mods) {
    key = normal_key(key);
    mods &= KM_CMD | KM_SHIFT | KM_ALT;
    for (int i = 0; i < NCOMMANDS; i++)
        if (k->chord[i].key && normal_key(k->chord[i].key) == key && k->chord[i].mods == mods) return i;
    return -1;
}

int keymap_assign(Keymap *k, int command, Chord chord) {
    if (command < 0 || command >= NCOMMANDS) return -1;
    int taken = -1;
    if (chord.key) {
        chord.key = normal_key(chord.key);
        chord.mods &= KM_CMD | KM_SHIFT | KM_ALT;
        for (int i = 0; i < NCOMMANDS; i++)
            if (i != command && k->chord[i].key && normal_key(k->chord[i].key) == chord.key && k->chord[i].mods == chord.mods) { k->chord[i] = (Chord){0, 0}; taken = i; }
    }
    k->chord[command] = chord;
    return taken;
}

int keymap_chord_refused(Chord c) {
    switch (c.key) {
    case 0: case SDLK_LSHIFT: case SDLK_RSHIFT: case SDLK_LGUI: case SDLK_RGUI: case SDLK_LALT: case SDLK_RALT: case SDLK_LCTRL: case SDLK_RCTRL: case SDLK_CAPSLOCK:
        return 1;
    default: return 0;
    }
}

void keymap_chord_text(Chord c, char *out, size_t size) {
    out[0] = 0;
    if (!c.key) return;
    char key[24];
    switch (c.key) {
    case SDLK_SPACE: snprintf(key, sizeof key, "Space"); break;
    case SDLK_RETURN: snprintf(key, sizeof key, "Return"); break;
    case SDLK_ESCAPE: snprintf(key, sizeof key, "Esc"); break;
    case SDLK_HOME: snprintf(key, sizeof key, "Home"); break;
    case SDLK_END: snprintf(key, sizeof key, "End"); break;
    case SDLK_TAB: snprintf(key, sizeof key, "Tab"); break;
    case SDLK_BACKSPACE: snprintf(key, sizeof key, "Delete"); break;
    case SDLK_DELETE: snprintf(key, sizeof key, "Del"); break;
    case SDLK_UP: snprintf(key, sizeof key, "Up"); break;
    case SDLK_DOWN: snprintf(key, sizeof key, "Down"); break;
    case SDLK_LEFT: snprintf(key, sizeof key, "Left"); break;
    case SDLK_RIGHT: snprintf(key, sizeof key, "Right"); break;
    case SDLK_EQUALS: snprintf(key, sizeof key, "+"); break;
    default:
        if (c.key >= SDLK_F1 && c.key <= SDLK_F12) snprintf(key, sizeof key, "F%d", c.key - SDLK_F1 + 1);
        else if (c.key >= 32 && c.key < 127) snprintf(key, sizeof key, "%c", c.key >= 'a' && c.key <= 'z' ? c.key - 32 : c.key);
        else snprintf(key, sizeof key, "Key %d", c.key & 0xFFFF);
    }
    snprintf(out, size, "%s%s%s%s", c.mods & KM_SHIFT ? "Shift " : "", c.mods & KM_ALT ? "Alt " : "", c.mods & KM_CMD ? "Cmd " : "", key);
}

/* -- custom sets -------------------------------------------------------------------------------------------------------------- */

int keysets_total(const KeySets *s) { return PRESET_COUNT + s->n; }

const char *keysets_name(const KeySets *s, int index) {
    if (index >= 0 && index < PRESET_COUNT) return keymap_preset_name(index);
    if (index >= PRESET_COUNT && index < PRESET_COUNT + s->n) return s->set[index - PRESET_COUNT].name;
    return "";
}

int keysets_index_by_name(const KeySets *s, const char *name) {
    if (strcmp(name, "Miditrak") == 0) name = "Trak92";                    /* the built-in set was named for the program's old name: a preferences file may still say so */
    for (int i = 0; i < keysets_total(s); i++) if (strcmp(keysets_name(s, i), name) == 0) return i;
    return -1;
}

void keysets_select(Keymap *k, const KeySets *s, int index) {
    if (index >= PRESET_COUNT && index < PRESET_COUNT + s->n) {
        memset(k, 0, sizeof *k);
        k->preset = index;
        memcpy(k->chord, s->set[index - PRESET_COUNT].chord, sizeof k->chord);
    } else keymap_load_preset(k, index >= 0 && index < PRESET_COUNT ? index : PRESET_TRAK92);
}

int keysets_fork(KeySets *s, Keymap *k) {
    if (s->n >= KM_MAX_SETS) return -1;
    char name[KM_SET_NAME];
    for (int n = 1;; n++) {                                   /* the first "Custom N" that is free */
        snprintf(name, sizeof name, "Custom %d", n);
        if (keysets_index_by_name(s, name) < 0) break;
    }
    KeySet *set = &s->set[s->n];
    memset(set, 0, sizeof *set);
    snprintf(set->name, sizeof set->name, "%s", name);
    memcpy(set->chord, k->chord, sizeof set->chord);
    k->preset = PRESET_COUNT + s->n;
    return PRESET_COUNT + s->n++;
}

void keysets_store(KeySets *s, const Keymap *k) {
    if (k->preset >= PRESET_COUNT && k->preset < PRESET_COUNT + s->n) memcpy(s->set[k->preset - PRESET_COUNT].chord, k->chord, sizeof k->chord);
}

int keysets_delete(KeySets *s, Keymap *k, int index) {
    if (index < PRESET_COUNT || index >= PRESET_COUNT + s->n) return 0;
    int at = index - PRESET_COUNT;
    for (int i = at; i < s->n - 1; i++) s->set[i] = s->set[i + 1];
    s->n--;
    if (k->preset == index) keymap_load_preset(k, PRESET_TRAK92);
    else if (k->preset > index) k->preset--;
    return 1;
}

int keysets_rename(KeySets *s, int index, const char *name) {
    if (index < PRESET_COUNT || index >= PRESET_COUNT + s->n) return KEYSET_FIXED;
    char trimmed[KM_SET_NAME];
    while (*name == ' ') name++;
    snprintf(trimmed, sizeof trimmed, "%s", name);
    size_t n = strlen(trimmed);
    while (n && trimmed[n - 1] == ' ') trimmed[--n] = 0;
    if (!n) return KEYSET_EMPTY;
    int other = keysets_index_by_name(s, trimmed);
    if (other >= 0 && other != index) return KEYSET_TAKEN;
    snprintf(s->set[index - PRESET_COUNT].name, KM_SET_NAME, "%s", trimmed);
    return KEYSET_OK;
}
