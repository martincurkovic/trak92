/* The Keyboard Shortcuts dialog: every command with its key, and a way to change them (see dialogs.h). It records an answer and the app reads it. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"          /* MOD_ */
#include "chrome.h"
#include "core/scheduler.h"   /* clock_now, for the double-click */
#include "dialogs.h"
#include "menu.h"

#define WIDTH 460
#define HEIGHT 356
#define ROW_H 16
#define ROWS 14
#define LIST_Y 40
#define BUTTON_W 80
#define BUTTON_H 22

enum { BTN_NONE = 0, BTN_SETKEY, BTN_CLEAR, BTN_CANCEL, BTN_OK, BTN_NEW, BTN_DELETE, BTN_RENAME };

typedef struct {
    Keymap km;
    KeySets sets;                    /* the custom sets, edited as a copy too */
    int dropped;                     /* the set drop-down is open */
    int renaming;                    /* the set's name is being typed (in name) */
    int fresh;                       /* ...and it is as it was (shown highlighted): typing replaces it */
    char name[KM_SET_NAME];
    int sel, first;
    int capturing;                   /* waiting for the key to give the chosen command */
    char note[96];                   /* what the last change did, under the list */
    int result;                      /* 0 open, 1 OK, -1 cancelled */
    int pressed, inside;
    double click_time;               /* the last click on a row, for the double-click */
    int click_row;
} KeysDialog;

static Rect list_rect(void) { return rect_make(12, LIST_Y, WIDTH - 24 - 14, ROWS * ROW_H); }
static Rect preset_rect(void) { return rect_make(80, 8, 150, 22); }
static Rect drop_rect(const KeysDialog *d) { Rect r = preset_rect(); return rect_make(r.x, r.y + r.h - 1, r.w, keysets_total(&d->sets) * ROW_H + 2); }
static Rect button_rect(int which, int w, int h) {                 /* Set Key, Clear on the left; Cancel, OK on the right */
    int y = h - 12 - BUTTON_H;
    switch (which) {
    case BTN_NEW: return rect_make(236, 8, 48, BUTTON_H);
    case BTN_RENAME: return rect_make(288, 8, 64, BUTTON_H);
    case BTN_DELETE: return rect_make(356, 8, 92, BUTTON_H);
    case BTN_SETKEY: return rect_make(12, y, BUTTON_W + 10, BUTTON_H);
    case BTN_CLEAR: return rect_make(12 + BUTTON_W + 18, y, BUTTON_W - 20, BUTTON_H);
    case BTN_CANCEL: return rect_make(w - 12 - BUTTON_W - 18 - BUTTON_W, y, BUTTON_W, BUTTON_H);
    default: return rect_make(w - 12 - BUTTON_W, y, BUTTON_W, BUTTON_H);
    }
}

static void show_selected(KeysDialog *d) {
    if (d->sel < d->first) d->first = d->sel;
    if (d->sel >= d->first + ROWS) d->first = d->sel - ROWS + 1;
    int most = keymap_count() - ROWS;
    if (d->first > most) d->first = most > 0 ? most : 0;
    if (d->first < 0) d->first = 0;
}

static void draw(Panel *p, void *app, Pen *pen, Rect content) {
    (void)app;
    KeysDialog *d = p->data;
    pen_fill(pen, 0, 0, content.w, content.h, FACE);
    pen_text(pen, 12, 13, "Shortcuts:", BLACK, 1);
    Rect pr = preset_rect();
    pen_fillr(pen, pr, WHITE);
    pen_frame(pen, pr, BLACK);
    if (d->renaming) {
        pen_frame(pen, rect_inflate(pr, -2, -2), BLACK);
        char shown[KM_SET_NAME + 2];
        int highlighted = d->fresh && d->name[0];
        snprintf(shown, sizeof shown, "%s%s", d->name, highlighted ? "" : "|");           /* the caret */
        if (highlighted) pen_fill(pen, pr.x + 4, pr.y + 4, text_width(d->name, 1) + 4, pr.h - 8, BLACK);
        pen_text(pen, pr.x + 6, pr.y + 7, shown, highlighted ? WHITE : BLACK, 1);
    } else {
        pen_text(pen, pr.x + 6, pr.y + 7, keysets_name(&d->sets, d->km.preset), BLACK, 1);
        for (int i = 0; i < 5; i++) pen_fill(pen, pr.x + pr.w - 17 + i, pr.y + 8 + i, 9 - 2 * i, 1, BLACK);       /* the arrow of a pop-up */
    }

    Rect lr = list_rect();
    pen_fillr(pen, lr, WHITE);
    pen_frame(pen, rect_inflate(lr, 1, 1), BLACK);
    for (int row = 0; row < ROWS; row++) {
        int i = d->first + row;
        if (i >= keymap_count()) break;
        int y = lr.y + row * ROW_H, chosen = i == d->sel;
        if (chosen) pen_fill(pen, lr.x, y, lr.w, ROW_H, BLACK);
        uint32_t ink = chosen ? WHITE : BLACK;
        pen_text(pen, lr.x + 6, y + 4, keymap_command(i)->label, ink, 1);
        char chord[40];
        if (chosen && d->capturing) snprintf(chord, sizeof chord, "press the key...");
        else keymap_chord_text(d->km.chord[i], chord, sizeof chord);
        pen_text(pen, lr.x + 250, y + 4, chord, ink, 1);
    }
    int n = keymap_count();
    chrome_vscrollbar(pen->fb, rect_make(pen->ox + lr.x + lr.w, pen->oy + lr.y, 14, lr.h), chrome_scroll_fraction(d->first, n, ROWS), n > ROWS ? (double)ROWS / n : 1.0);
    pen_text(pen, 12, lr.y + lr.h + 8, d->note[0] ? d->note : (d->renaming ? "Type a name, then Return (Esc leaves it as it was)." : d->capturing ? "Press the key or combination you want (Esc to give up)." : "Double-click a command, or choose it and Set Key."), BLACK, 1);

    for (int b = BTN_SETKEY; b <= BTN_RENAME; b++) {
        Rect r = button_rect(b, content.w, content.h);
        r.x += pen->ox; r.y += pen->oy;
        const char *label = b == BTN_SETKEY ? "Set Key..." : b == BTN_CLEAR ? "Clear" : b == BTN_CANCEL ? "Cancel" : b == BTN_NEW ? "New" : b == BTN_DELETE ? "Delete Set" : b == BTN_RENAME ? "Rename" : "OK";
        int off = (b == BTN_DELETE || b == BTN_RENAME) && d->km.preset < PRESET_COUNT;                     /* a built-in set stays */
        chrome_button(pen->fb, r, label, b == BTN_OK, d->pressed == b && d->inside && !off, off);
    }
    if (d->dropped) {                                                                  /* over everything else */
        Rect dr = drop_rect(d);
        pen_fillr(pen, dr, WHITE);
        pen_frame(pen, dr, BLACK);
        for (int i = 0; i < keysets_total(&d->sets); i++) {
            int y = dr.y + 1 + i * ROW_H, chosen = i == d->km.preset;
            if (chosen) pen_fill(pen, dr.x + 1, y, dr.w - 2, ROW_H, BLACK);
            pen_text(pen, dr.x + 8, y + 4, keysets_name(&d->sets, i), chosen ? WHITE : BLACK, 1);
        }
    }
}

static int button_at(const Panel *p, int x, int y) {
    Rect c = chrome_content(p->rect);
    for (int b = BTN_SETKEY; b <= BTN_RENAME; b++) if (rect_contains(button_rect(b, c.w, c.h), x, y)) return b;
    return BTN_NONE;
}

static void begin_capture(KeysDialog *d) { d->capturing = 1; d->note[0] = 0; }

/* Keep the typed name if it will do (1), else say why in the note (0). */
static int finish_rename(KeysDialog *d) {
    int r = keysets_rename(&d->sets, d->km.preset, d->name);
    if (r == KEYSET_OK) snprintf(d->note, sizeof d->note, "Renamed to %s.", keysets_name(&d->sets, d->km.preset));
    else if (r == KEYSET_EMPTY) snprintf(d->note, sizeof d->note, "A set needs a name.");
    else if (r == KEYSET_TAKEN) snprintf(d->note, sizeof d->note, "There is a set called %s already.", d->name);
    return r == KEYSET_OK;
}

/* Before a key changes: a built-in set is copied into a custom one, which the change then goes to. 0 if there is no room for the copy, 2 if it
 * was copied (and the note says so), else 1. */
static int make_editable(KeysDialog *d) {
    if (d->km.preset >= PRESET_COUNT) return 1;
    char was[KM_SET_NAME];
    snprintf(was, sizeof was, "%s", keymap_preset_name(d->km.preset));
    if (keysets_fork(&d->sets, &d->km) < 0) {
        snprintf(d->note, sizeof d->note, "%s cannot be changed; delete a custom set to make room.", was);
        return 0;
    }
    snprintf(d->note, sizeof d->note, "%s stays as it was; your changes go in %s.", was, keysets_name(&d->sets, d->km.preset));
    return 2;
}

/* Set or clear the chosen command's key, in a custom set. */
static void change_key(KeysDialog *d, Chord chord) {
    int editable = make_editable(d);
    if (!editable) return;
    int taken = keymap_assign(&d->km, d->sel, chord);
    keysets_store(&d->sets, &d->km);
    if (editable == 2) return;                                     /* the note about the copy is the news */
    char text[40];
    keymap_chord_text(d->km.chord[d->sel], text, sizeof text);
    if (!chord.key) snprintf(d->note, sizeof d->note, "%s has no shortcut now.", keymap_command(d->sel)->label);
    else if (taken >= 0) snprintf(d->note, sizeof d->note, "%s is now %s's; %s has none.", text, keymap_command(d->sel)->label, keymap_command(taken)->label);
    else snprintf(d->note, sizeof d->note, "%s: %s.", keymap_command(d->sel)->label, text);
}

static int mouse_down(Panel *p, void *app, int x, int y) {
    (void)app;
    KeysDialog *d = p->data;
    d->capturing = 0;
    if (d->renaming) { d->renaming = 0; finish_rename(d); }          /* a click elsewhere keeps the name if it is good, else drops it */
    if (d->dropped) {                                              /* the drop-down takes the click, wherever it lands */
        Rect dr = drop_rect(d);
        d->dropped = 0;
        if (rect_contains(dr, x, y)) {
            int i = (y - dr.y - 1) / ROW_H;
            if (i >= 0 && i < keysets_total(&d->sets)) {
                keysets_select(&d->km, &d->sets, i);
                snprintf(d->note, sizeof d->note, "The %s set.", keysets_name(&d->sets, i));
            }
        }
        return 1;
    }
    if (rect_contains(preset_rect(), x, y)) { d->dropped = 1; return 1; }
    Rect lr = list_rect();
    if (rect_contains(lr, x, y)) {
        int row = d->first + (y - lr.y) / ROW_H;
        if (row < keymap_count()) {
            double now = clock_now();
            d->sel = row;
            d->note[0] = 0;
            if (d->click_row == row + 1 && now - d->click_time < 0.4) { d->click_row = 0; begin_capture(d); }
            else { d->click_row = row + 1; d->click_time = now; }     /* +1: zero-initialised state must not mean "row 0" */
        }
        return 1;
    }
    int b = button_at(p, x, y);
    d->pressed = b;
    d->inside = b != BTN_NONE;
    return 1;
}

static void mouse_move(Panel *p, void *app, int x, int y) {
    (void)app;
    KeysDialog *d = p->data;
    if (d->pressed) d->inside = button_at(p, x, y) == d->pressed;
}

static void mouse_up(Panel *p, void *app, int x, int y) {
    (void)app;
    KeysDialog *d = p->data;
    int was = d->pressed;
    d->pressed = BTN_NONE;
    if (!was || button_at(p, x, y) != was) return;
    switch (was) {
    case BTN_SETKEY: begin_capture(d); break;
    case BTN_CLEAR: change_key(d, (Chord){0, 0}); break;
    case BTN_NEW:
        if (keysets_fork(&d->sets, &d->km) < 0) snprintf(d->note, sizeof d->note, "There are %d custom sets already; delete one first.", KM_MAX_SETS);
        else snprintf(d->note, sizeof d->note, "%s: a copy to change as you like.", keysets_name(&d->sets, d->km.preset));
        break;
    case BTN_RENAME:
        if (d->km.preset >= PRESET_COUNT) {
            snprintf(d->name, sizeof d->name, "%s", keysets_name(&d->sets, d->km.preset));
            d->renaming = 1;
            d->fresh = 1;
            d->note[0] = 0;
        }
        break;
    case BTN_DELETE:
        if (keysets_delete(&d->sets, &d->km, d->km.preset)) snprintf(d->note, sizeof d->note, "Deleted. Back to %s.", keysets_name(&d->sets, d->km.preset));
        break;
    case BTN_CANCEL: d->result = -1; break;
    case BTN_OK: d->result = 1; break;
    default: break;
    }
}

static void wheel(Panel *p, void *app, int x, int y, int dx, int dy) {
    (void)app; (void)x; (void)y; (void)dx;
    KeysDialog *d = p->data;
    d->first -= dy * 3;
    int most = keymap_count() - ROWS;
    if (d->first > most) d->first = most;
    if (d->first < 0) d->first = 0;
}

static int key_down(Panel *p, void *app, int key, int mods) {
    (void)app;
    KeysDialog *d = p->data;
    if (d->renaming) {
        size_t n = strlen(d->name);
        if (mods & MOD_CMD) return 1;
        if (key == SDLK_ESCAPE) { d->renaming = 0; d->note[0] = 0; }
        else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) { if (finish_rename(d)) d->renaming = 0; }     /* a bad name stays up for another try */
        else if (key == SDLK_BACKSPACE || key == SDLK_DELETE) {
            if (d->fresh) d->name[0] = 0;
            else if (n) d->name[n - 1] = 0;
            d->fresh = 0;
        } else {
            int ch = dialog_typed_char(key, mods);
            if (ch && d->fresh) { d->name[0] = 0; n = 0; }
            if (ch) d->fresh = 0;
            if (ch && n < KM_SET_NAME - 1) { d->name[n] = (char)ch; d->name[n + 1] = 0; }
        }
        return 1;
    }
    if (d->dropped) { if (key == SDLK_ESCAPE) d->dropped = 0; return 1; }
    if (d->capturing) {
        Chord chord = {key, mods & (KM_CMD | KM_SHIFT | KM_ALT)};
        if (key == SDLK_ESCAPE && !chord.mods) { d->capturing = 0; return 1; }
        if (keymap_chord_refused(chord)) return 1;                  /* a modifier on its own: wait for the key it goes with */
        change_key(d, chord);
        d->capturing = 0;
        return 1;
    }
    int n = keymap_count();
    if (mods & MOD_CMD) return 1;                                  /* modal: no shortcuts */
    switch (key) {
    case SDLK_ESCAPE: d->result = -1; break;
    case SDLK_UP: d->sel = d->sel > 0 ? d->sel - 1 : 0; show_selected(d); break;
    case SDLK_DOWN: d->sel = d->sel < n - 1 ? d->sel + 1 : n - 1; show_selected(d); break;
    case SDLK_PAGEUP: d->sel = d->sel > ROWS ? d->sel - ROWS : 0; show_selected(d); break;
    case SDLK_PAGEDOWN: d->sel = d->sel < n - ROWS ? d->sel + ROWS : n - 1; show_selected(d); break;
    case SDLK_RETURN: case SDLK_KP_ENTER: begin_capture(d); break;
    case SDLK_DELETE: case SDLK_BACKSPACE: change_key(d, (Chord){0, 0}); break;
    default: break;
    }
    return 1;
}

Panel *keysdialog_new(int canvas_w, int canvas_h, const Keymap *current, const KeySets *sets) {
    KeysDialog *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->km = *current;
    d->sets = *sets;
    int w = WIDTH < canvas_w - 8 ? WIDTH : canvas_w - 8, h = HEIGHT < canvas_h - 40 ? HEIGHT : canvas_h - 40;
    int y = (canvas_h - h) / 3;
    Panel *p = panel_new(PANEL_KEYS, "Keyboard Shortcuts", rect_make((canvas_w - w) / 2, y > MENU_BAR_H + 8 ? y : MENU_BAR_H + 8, w, h), 0);
    if (!p) { free(d); return NULL; }
    p->data = d;
    p->modal = 1;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->mouse_move = mouse_move;
    p->mouse_up = mouse_up;
    p->wheel = wheel;
    p->key_down = key_down;
    return p;
}

int keysdialog_result(const Panel *p) { return p ? ((const KeysDialog *)p->data)->result : 0; }
void keysdialog_keymap(const Panel *p, Keymap *out, KeySets *out_sets) {
    if (!p) return;
    if (out) *out = ((const KeysDialog *)p->data)->km;
    if (out_sets) *out_sets = ((const KeysDialog *)p->data)->sets;
}
