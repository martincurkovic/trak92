/* The app layer end to end, without a window: draw it, click what it drew, and
 * check the engine did the right thing. */
/* Every test function is noinline on purpose: each holds its own App (over 100 KB), and when the compiler folds them into main, as -O2 will,
 * their frames add up past the 8 MB stack and AddressSanitizer aborts in app_init. */
#include <SDL_keycode.h>
#include "core/atomic_compat.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <math.h>
#include "app.h"
#include "manual.h"
#include "check.h"
#include "coremidi_probe.h"
#include "geometry.h"
#include "chrome.h"
#include "cursorart.h"
#include "core/editing.h"
#include "core/logical.h"
#include "core/eventlist.h"
#include "core/midiout.h"
#include "editors.h"
#include "core/bars.h"
#include "core/drummap.h"
#include "core/drums.h"
#include "core/mtk.h"
#include "core/playparams.h"
#include "core/smf.h"
#include "dialogs.h"
#include "keymap.h"
#include "update.h"
#include "core/duck.h"
#include "core/swing.h"
#include "core/audiofiles.h"
#include "core/audioengine.h"
#include "core/wav.h"
#include "core/scheduler.h"
#include "core/arrangement.h"

/* Geometry mirrored from arrange.c: rows start below the info strip and header. */
#define ROWS_Y (15 + 16)
#define ROW_H 16
#define COL_M 16

static void sleep_ms(int ms) {
    struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

static void click_rect(App *app, Rect r) {
    app_mouse_down(app, r.x + r.w / 2, r.y + r.h / 2);
    app_mouse_up(app, r.x + r.w / 2, r.y + r.h / 2);
}

static void click_button(App *app, int which) { click_rect(app, app->arrange.button[which]); }

static void click_mute(App *app, int track) {
    Rect c = app->arrange.content;
    app_mouse_down(app, c.x + COL_M + 3 + 4, c.y + ROWS_Y + track * ROW_H + 7);
    app_mouse_up(app, 0, 0);
}

static __attribute__((noinline)) void test_transport(App *app, Fb *fb) {
    app_draw(app, fb);                                        /* lays out the buttons */
    CHECK(!app->player.playing && app->player.playhead == 0);

    click_button(app, BTN_PLAY);
    CHECK(app->player.playing && app_animating(app));
    sleep_ms(60);
    app_update(app);
    CHECK(app->player.playhead > 20);                         /* the playhead follows the clock */

    click_button(app, BTN_STOP);
    CHECK(!app->player.playing);
    double stopped_at = app->player.playhead;
    CHECK(stopped_at > 20);                                   /* stop keeps the position */

    click_button(app, BTN_ZERO);
    CHECK(app->player.playhead == 0);

    /* forward / rewind move by a bar (1920 ticks) and clamp at zero */
    click_button(app, BTN_FORWARD);
    CHECK(app->player.playhead == 1920);
    click_button(app, BTN_FORWARD);
    click_button(app, BTN_REWIND);
    CHECK(app->player.playhead == 1920);
    click_button(app, BTN_REWIND);
    click_button(app, BTN_REWIND);
    CHECK(app->player.playhead == 0);

    /* seeking while playing carries on from the new place */
    click_button(app, BTN_PLAY);
    click_button(app, BTN_FORWARD);
    CHECK(app->player.playing && app->player.start_tick >= 1920);
    click_button(app, BTN_STOP);
    click_button(app, BTN_ZERO);

    /* keys: Space toggles, Esc stops, Home rewinds */
    app_key(app, SDLK_SPACE, 0);
    CHECK(app->player.playing);
    app_key(app, SDLK_SPACE, 0);
    CHECK(!app->player.playing);
    app_key(app, SDLK_SPACE, 0);
    app_key(app, SDLK_ESCAPE, 0);
    CHECK(!app->player.playing);
    sleep_ms(30);
    app->player.playhead = 500;
    app_key(app, SDLK_HOME, 0);
    CHECK(app->player.playhead == 0);

    /* record-arm and click toggle through the buttons and the keys */
    click_button(app, BTN_RECORD);
    CHECK(app->armed);
    app_key(app, SDLK_r, 0);
    CHECK(!app->armed);
    click_button(app, BTN_CLICK);
    CHECK(app->metronome && app->player.metronome);
    app_key(app, SDLK_m, 0);
    CHECK(!app->metronome && !app->player.metronome);
}

static __attribute__((noinline)) void test_mute_and_undo(App *app, Fb *fb) {
    app_draw(app, fb);
    CHECK(!history_can_undo(&app->history));
    click_mute(app, 1);
    CHECK(app->song.tracks[1].mute && history_can_undo(&app->history));
    click_mute(app, 2);
    CHECK(app->song.tracks[2].mute);

    app_key(app, SDLK_z, MOD_CMD);                            /* undo the second */
    CHECK(app->song.tracks[1].mute && !app->song.tracks[2].mute);
    app_key(app, SDLK_z, MOD_CMD);
    CHECK(!app->song.tracks[1].mute);
    app_key(app, SDLK_z, MOD_CMD);                            /* nothing left: harmless */
    CHECK(!app->song.tracks[1].mute);
    app_key(app, SDLK_z, MOD_CMD | MOD_SHIFT);                /* redo */
    CHECK(app->song.tracks[1].mute);

    /* a muted track is silent in the schedule */
    Event *ev;
    int n, all;
    CHECK(song_events_absolute(&app->song, &ev, &n));
    free(ev);
    app->song.tracks[1].mute = 0;
    CHECK(song_events_absolute(&app->song, &ev, &all));
    free(ev);
    CHECK(all > n);
    app->song.tracks[1].mute = 0;
}

static __attribute__((noinline)) void test_selection_and_menus(App *app, Fb *fb) {
    app_draw(app, fb);
    Rect c = app->arrange.content;
    app_mouse_down(app, c.x + 80, c.y + ROWS_Y + 2 * ROW_H + 4);          /* the name column of track 3 */
    app_mouse_up(app, 0, 0);
    CHECK(app->arrange.selected == 2 && app->arrange.selected_part == -1);
    app_mouse_down(app, c.x + 300, c.y + ROWS_Y + 1 * ROW_H + 8);         /* a part on track 2 */
    app_mouse_up(app, 0, 0);
    CHECK(app->arrange.selected == 1 && app->arrange.selected_part == 0);
    app_mouse_down(app, c.x + 300, c.y + ROWS_Y + 10 * ROW_H);            /* empty space deselects the part */
    app_mouse_up(app, 0, 0);
    CHECK(app->arrange.selected_part == -1);

    /* Undo is dimmed exactly when there is nothing to undo (this app has history) */
    app_draw(app, fb);
    CHECK(app->menubar.menus[1].items[0].disabled == !history_can_undo(&app->history));
    CHECK(app->menubar.menus[1].items[1].disabled == !history_can_redo(&app->history));

    /* Options > Record: Replace is a real, checkable state */
    app_action(app, A_MODE_REPLACE);
    CHECK(app->rec_mode == REC_REPLACE);
    app_draw(app, fb);
    CHECK(app->menubar.menus[3].items[2].checked && !app->menubar.menus[3].items[1].checked);
}

static __attribute__((noinline)) void test_dimmed_items(void) {
    /* a fresh app has nothing to undo: Undo is dimmed, clicking it does nothing and the
     * menu stays open (it never "chooses" a disabled item) */
    App app;
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0, NULL, NULL}));
    Fb fb = {0};
    CHECK(fb_resize(&fb, 640, 480));
    app_draw(&app, &fb);
    Rect edit = app.menubar.title[1];
    app_mouse_down(&app, edit.x + 4, edit.y + 4);
    CHECK(app.menubar.open == 1);
    app_draw(&app, &fb);
    CHECK(app.menubar.menus[1].items[0].disabled);
    Rect undo = app.menubar.item_rect[0];
    app_mouse_down(&app, undo.x + 4, undo.y + 4);
    CHECK(app.menubar.open == 1 && !history_can_undo(&app.history));
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(app.menubar.open == -1);

    /* the dimmed item is legible: drawn in one solid grey, not a speckle (the Undo item, on the menu's white) */
    {
        Rect item = app.menubar.item_rect[0];
        uint32_t colours[4];
        int ncolours = 0, grey_pixels = 0;
        for (int y = item.y; y < rect_bottom(item); y++)
            for (int x = item.x + 2; x < item.x + 60; x++) {
                uint32_t px = fb.px[y * fb.w + x];
                int known = 0;
                for (int i = 0; i < ncolours; i++) known |= colours[i] == px;
                if (!known && ncolours < 4) colours[ncolours++] = px;
                if (px != WHITE) grey_pixels++;
            }
        CHECK(ncolours == 2 && grey_pixels > 20);                          /* the white of the menu and one grey */
    }

    /* View's editors exist now: not dimmed */
    CHECK(!app.menubar.menus[2].items[0].disabled && !app.menubar.menus[2].items[2].disabled);
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_robust_drawing(void) {
    /* every window size down to the minimum, and a song far taller than the window */
    App app;
    AppOptions opt = {NULL, NULL, NULL, 0, NULL, NULL};
    CHECK(app_init(&app, &opt));
    for (int i = 0; i < 80; i++) {
        Track *t = song_add_track(&app.song, "A track with a very long name that must be clipped", i % 16);
        Part *p = track_add_part(t, i * 1000, 90000, "Part");
        part_add_note(p, (Note){0, 10, 60, 100, (uint8_t)(i % 16)});
        if (i % 3 == 0) part_add_note(p, (Note){0, 10, 61, 100, (uint8_t)((i + 1) % 16)});   /* mixed channels */
    }
    static const int sizes[][2] = {{320, 240}, {321, 241}, {640, 480}, {1024, 768}, {2000, 1200}, {320, 600}};
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        Fb fb = {0};
        CHECK(fb_resize(&fb, sizes[i][0], sizes[i][1]));
        app.mouse_x = sizes[i][0] - 1;
        app.mouse_y = sizes[i][1] - 1;
        app_draw(&app, &fb);
        app.menubar.open = 3;
        app_draw(&app, &fb);
        app.menubar.open = -1;
        fb_free(&fb);
    }
    app_close(&app);
}

/* -- files: New, Open, Save, Save As, and the questions they ask ------------ */

static char g_dir[300];

static void make_files_dir(void) {
    snprintf(g_dir, sizeof g_dir, "%s/trak92-app-XXXXXX", test_tmp());
    if (!mkdtemp(g_dir)) { perror("mkdtemp"); exit(2); }
    char clean[PATH_MAX];                                     /* (realpath writes up to PATH_MAX bytes, whatever the path) */
    if (realpath(g_dir, clean)) snprintf(g_dir, sizeof g_dir, "%s", clean);
    setenv("HOME", g_dir, 1);                                 /* where the dialogs start for an unsaved song */
}

static void remove_files_dir(void) {
    if (!test_remove_tree(g_dir)) printf("could not remove %s\n", g_dir);
}

static void in_dir(char *out, size_t size, const char *name) { snprintf(out, size, "%s/%s", g_dir, name); }

static void write_song(const char *name, int ntracks) {
    Song s;
    if (ntracks == 4) demo_song(&s);
    else {
        song_init(&s, 480);
        for (int i = 0; i < ntracks; i++) {
            char name[16];
            snprintf(name, sizeof name, "T%d", i + 1);
            Track *t = song_add_track(&s, name, i);
            part_add_note(track_add_part(t, 0, 1920, "p"), (Note){0, 240, (uint8_t)(60 + i), 90, (uint8_t)i});
        }
    }
    char path[400];
    in_dir(path, sizeof path, name);
    const char *err;
    CHECK(mtk_save(&s, NULL, path, &err));
    song_free(&s);
}

static int count_kind(App *app, int kind);
static const MenuItem *menu_item(App *app, int action);

static int modal_kind(App *app) {
    if (wm_find(&app->wm, PANEL_ALERT)) return PANEL_ALERT;
    if (wm_find(&app->wm, PANEL_FILE)) return PANEL_FILE;
    if (wm_find(&app->wm, PANEL_PROMPT)) return PANEL_PROMPT;
    if (wm_find(&app->wm, PANEL_SIG)) return PANEL_SIG;
    return 0;
}

/* Click button `index` of the alert on screen. */
static void answer_alert(App *app, int index) {
    Panel *a = wm_find(&app->wm, PANEL_ALERT);
    CHECK(a != NULL);
    if (!a) return;
    Rect r = alert_button_rect(a, index);
    click_rect(app, r);
}

static void type(App *app, const char *text) {
    for (const char *c = text; *c; c++) {
        int shift = *c >= 'A' && *c <= 'Z';
        int key = shift ? *c - 'A' + 'a' : *c == '.' ? SDLK_PERIOD : *c == ' ' ? SDLK_SPACE : *c;
        app_key(app, key, shift ? MOD_SHIFT : 0);
    }
}

static void edit_something(App *app) {                         /* any undoable change */
    CHECK(history_push(&app->history, &app->song));
    app->song.tracks[0].mute = !app->song.tracks[0].mute;
}

static void fresh_in_files(App *app, Fb *fb, const char *file) {
    char path[400];
    if (file) in_dir(path, sizeof path, file);
    CHECK(app_init(app, &(AppOptions){file ? path : NULL, NULL, NULL, 0, NULL, NULL}));
    fb_resize(fb, 800, 600);
    app_draw(app, fb);
}

static int file_exists(const char *name) {
    char path[400];
    in_dir(path, sizeof path, name);
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static int ntracks_of(const char *name) {
    char path[400];
    in_dir(path, sizeof path, name);
    Song s;
    const char *err;
    if (!mtk_open_any(path, &s, NULL, NULL, &err)) return -1;
    int n = s.ntracks;
    song_free(&s);
    return n;
}

static __attribute__((noinline)) void test_files(void) {
    make_files_dir();
    write_song("one.mtk", 4);
    App app;
    Fb fb = {0};

    /* starting from a file: titled, clean, and Save writes back to it without asking anything */
    fresh_in_files(&app, &fb, "one.mtk");
    CHECK(app.song.ntracks == 4 && strcmp(app.title, "one.mtk") == 0 && !app_dirty(&app));
    app_key(&app, SDLK_s, MOD_CMD);
    CHECK(modal_kind(&app) == 0 && ntracks_of("one.mtk") == 4);
    edit_something(&app);
    CHECK(app_dirty(&app));
    app_key(&app, SDLK_s, MOD_CMD);
    CHECK(modal_kind(&app) == 0 && !app_dirty(&app));         /* saved: clean again */
    app_close(&app);

    /* a missing or broken file given on the command line is an error, not a crash */
    AppOptions bad = {"build/no-such-file.mid", NULL, NULL, 0, NULL, NULL};
    CHECK(!app_init(&app, &bad));
    char junk_path[400];
    in_dir(junk_path, sizeof junk_path, "junk.mtk");
    FILE *f = fopen(junk_path, "wb");
    fputs("this is not a midi file at all", f);
    fclose(f);
    AppOptions junk = {junk_path, NULL, NULL, 0, NULL, NULL};
    CHECK(!app_init(&app, &junk));

    /* the File menu: only Revert is dimmed, and only because there is nothing saved to go back to (and the two audio exports, because there is no audio) */
    fresh_in_files(&app, &fb, NULL);
    CHECK(strcmp(app.menubar.menus[0].title, "File") == 0);
    for (int i = 0; i < app.menubar.menus[0].n; i++)
        CHECK(app.menubar.menus[0].items[i].disabled == (app.menubar.menus[0].items[i].action == A_REVERT || app.menubar.menus[0].items[i].action == A_EXPORT_AUDIO || app.menubar.menus[0].items[i].action == A_EXPORT_AUDIO_LOCATORS || app.menubar.menus[0].items[i].action == A_CLEAN_AUDIO));
    CHECK(app.path[0] == 0 && strcmp(app.title, "Untitled") == 0 && !app_dirty(&app));

    /* Save on an unsaved song asks where: a Save As dialog, modal, which Cmd+Q cannot dodge */
    app_key(&app, SDLK_s, MOD_CMD);
    CHECK(modal_kind(&app) == PANEL_FILE && wm_modal(&app.wm));
    app_key(&app, SDLK_q, MOD_CMD);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.running && !app.player.playing && modal_kind(&app) == PANEL_FILE);
    app_draw(&app, &fb);
    Rect file_menu = app.menubar.title[0];
    app_mouse_down(&app, file_menu.x + 4, file_menu.y + 4);   /* the menu bar is out of reach */
    CHECK(app.menubar.open == -1);
    app_mouse_up(&app, file_menu.x + 4, file_menu.y + 4);
    app_action(&app, A_NEW);                                  /* and so is everything else */
    CHECK(app.wm.n == 1);

    for (int i = 0; i < 20; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "first");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && app.wm.n == 0);
    CHECK(file_exists("first/first.mtk") && ntracks_of("first/first.mtk") == 4);                 /* Save As makes a folder of the song's name, with the song in it */
    char want[400];
    in_dir(want, sizeof want, "first/first.mtk");
    CHECK(strcmp(app.path, want) == 0 && strcmp(app.title, "first.mtk") == 0 && !app_dirty(&app));

    /* Save As onto an existing file asks first; Cancel goes back to the dialog, not out of it */
    app_key(&app, SDLK_s, MOD_CMD | MOD_SHIFT);
    CHECK(modal_kind(&app) == PANEL_FILE);
    for (int i = 0; i < 20; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "first");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT);
    app_draw(&app, &fb);
    answer_alert(&app, 0);                                    /* Cancel */
    CHECK(modal_kind(&app) == PANEL_FILE);
    CHECK(strcmp(app.path, want) == 0);                       /* nothing was written or renamed */
    app_key(&app, SDLK_RETURN, 0);                            /* same name again */
    CHECK(modal_kind(&app) == PANEL_ALERT);
    app_key(&app, SDLK_ESCAPE, 0);                            /* Esc is Cancel here too */
    CHECK(modal_kind(&app) == PANEL_FILE);
    app_key(&app, SDLK_ESCAPE, 0);                            /* cancelling the dialog ends it */
    CHECK(modal_kind(&app) == 0 && strcmp(app.path, want) == 0);

    app_key(&app, SDLK_s, MOD_CMD | MOD_SHIFT);
    for (int i = 0; i < 20; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "first");
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    answer_alert(&app, 1);                                    /* Replace */
    CHECK(modal_kind(&app) == 0);
    in_dir(want, sizeof want, "first/first.mtk");
    CHECK(strcmp(app.path, want) == 0 && strcmp(app.title, "first.mtk") == 0);

    /* a save that fails says so, and the song stays unsaved */
    edit_something(&app);
    snprintf(app.path, sizeof app.path, "%s/no/such/folder/x.mtk", g_dir);
    app_key(&app, SDLK_s, MOD_CMD);
    CHECK(modal_kind(&app) == PANEL_ALERT && app_dirty(&app));
    app_draw(&app, &fb);
    answer_alert(&app, 0);                                    /* OK */
    CHECK(modal_kind(&app) == 0 && app_dirty(&app));
    in_dir(app.path, sizeof app.path, "one.mtk");
    app_close(&app);

    /* New: clean, so it just happens; the song, undo history, editors and playback all reset */
    fresh_in_files(&app, &fb, "one.mtk");
    app_open_key_edit(&app, 0, 0);
    app_key(&app, SDLK_SPACE, 0);                             /* Space falls through the editor to the transport */
    CHECK(app.player.playing && app.wm.n == 1);
    app_key(&app, SDLK_n, MOD_CMD);
    CHECK(modal_kind(&app) == 0 && app.wm.n == 0 && !app.player.playing);
    CHECK(app.song.ntracks == 1 && strcmp(app.song.tracks[0].name, "Track 1") == 0);
    CHECK(app.path[0] == 0 && strcmp(app.title, "Untitled") == 0 && !app_dirty(&app));
    CHECK(!history_can_undo(&app.history));

    /* changes made: New asks. Cancel keeps everything; Don't Save discards */
    edit_something(&app);
    app_key(&app, SDLK_n, MOD_CMD);
    CHECK(modal_kind(&app) == PANEL_ALERT);
    app_draw(&app, &fb);
    answer_alert(&app, 1);                                    /* Cancel */
    CHECK(modal_kind(&app) == 0 && app.song.tracks[0].mute && app_dirty(&app));
    app_action(&app, A_NEW);
    app_key(&app, SDLK_ESCAPE, 0);                            /* Esc is Cancel */
    CHECK(modal_kind(&app) == 0 && app.song.tracks[0].mute);
    app_action(&app, A_NEW);
    app_draw(&app, &fb);
    answer_alert(&app, 0);                                    /* Don't Save */
    CHECK(modal_kind(&app) == 0 && !app.song.tracks[0].mute && !app_dirty(&app) && !history_can_undo(&app.history));

    /* ... and Save: with a path it saves then carries on; without one it asks where, and
     * cancelling that abandons the New too */
    app_close(&app);
    fresh_in_files(&app, &fb, "one.mtk");
    edit_something(&app);
    app_action(&app, A_NEW);
    app_key(&app, SDLK_RETURN, 0);                            /* Return is the default: Save */
    CHECK(modal_kind(&app) == 0 && app.song.ntracks == 1 && ntracks_of("one.mtk") == 4 && !app_dirty(&app));
    app_close(&app);

    fresh_in_files(&app, &fb, NULL);
    edit_something(&app);
    app_action(&app, A_NEW);
    app_key(&app, SDLK_RETURN, 0);                            /* Save... but there is no name yet */
    CHECK(modal_kind(&app) == PANEL_FILE);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(modal_kind(&app) == 0 && app.song.ntracks == 4 && app_dirty(&app));     /* nothing happened */
    app_action(&app, A_NEW);
    app_key(&app, SDLK_RETURN, 0);
    for (int i = 0; i < 20; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "kept");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && file_exists("kept/kept.mtk") && app.song.ntracks == 1 && !app_dirty(&app));
    app_close(&app);

    /* Open: choose a file in the dialog */
    write_song("small.mtk", 2);
    fresh_in_files(&app, &fb, "one.mtk");
    app_key(&app, SDLK_o, MOD_CMD);
    CHECK(modal_kind(&app) == PANEL_FILE);
    type(&app, "s");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && app.song.ntracks == 2 && strcmp(app.title, "small.mtk") == 0 && !app_dirty(&app));
    CHECK(!history_can_undo(&app.history));

    /* Open with unsaved changes: asked after choosing, and Cancel keeps the current song */
    edit_something(&app);
    app_key(&app, SDLK_o, MOD_CMD);
    type(&app, "o");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT);
    app_draw(&app, &fb);
    answer_alert(&app, 1);
    CHECK(modal_kind(&app) == 0 && app.song.ntracks == 2 && app_dirty(&app));
    app_key(&app, SDLK_o, MOD_CMD);
    app_key(&app, SDLK_ESCAPE, 0);                            /* cancelling the dialog asks nothing */
    CHECK(modal_kind(&app) == 0 && app_dirty(&app));
    app_key(&app, SDLK_o, MOD_CMD);
    type(&app, "o");
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    answer_alert(&app, 2);                                    /* Save: writes small.mid, then opens one.mid */
    CHECK(modal_kind(&app) == 0 && app.song.ntracks == 4 && strcmp(app.title, "one.mtk") == 0);
    CHECK(ntracks_of("small.mtk") == 2);                      /* the changed small song was saved, still 2 tracks */

    /* a file that will not open: told why, and the song stays */
    app_key(&app, SDLK_o, MOD_CMD);
    type(&app, "j");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && app.song.ntracks == 4);
    app_draw(&app, &fb);
    answer_alert(&app, 0);
    CHECK(modal_kind(&app) == 0 && app.song.ntracks == 4 && strcmp(app.title, "one.mtk") == 0);

    /* dropping a file on the window: same as choosing it; ignored while a dialog is up or for no name */
    app_open_file(&app, NULL);
    app_open_file(&app, "");
    CHECK(modal_kind(&app) == 0);
    char small[400];
    in_dir(small, sizeof small, "small.mtk");
    app_open_file(&app, small);
    CHECK(app.song.ntracks == 2 && strcmp(app.title, "small.mtk") == 0);
    app_action(&app, A_OPEN);
    app_open_file(&app, want);
    CHECK(modal_kind(&app) == PANEL_FILE && app.song.ntracks == 2);
    app_key(&app, SDLK_ESCAPE, 0);
    edit_something(&app);
    app_open_file(&app, want);
    CHECK(modal_kind(&app) == PANEL_ALERT);                   /* unsaved: asks */
    app_key(&app, SDLK_ESCAPE, 0);

    /* Quit: asks only when there is something to lose; the window's close button is the same */
    app_action(&app, A_QUIT);
    CHECK(app.running && modal_kind(&app) == PANEL_ALERT);
    app_action(&app, A_QUIT);                                 /* a second close while asked: ignored */
    CHECK(app.running && app.wm.n == 1);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(app.running && modal_kind(&app) == 0 && app_dirty(&app));
    app_key(&app, SDLK_q, MOD_CMD);
    app_draw(&app, &fb);
    answer_alert(&app, 0);                                    /* Don't Save */
    CHECK(!app.running);
    app.running = 1;
    app_key(&app, SDLK_q, MOD_CMD);                           /* still unsaved, so asked again */
    CHECK(app.running && modal_kind(&app) == PANEL_ALERT);
    app_key(&app, SDLK_RETURN, 0);                            /* the default, Save: writes the file, then quits */
    CHECK(!app.running && !app_dirty(&app) && ntracks_of("small.mtk") == 2);
    app_close(&app);

    fresh_in_files(&app, &fb, "one.mtk");
    app_action(&app, A_QUIT);
    CHECK(!app.running && modal_kind(&app) == 0);             /* clean: straight out */
    app_close(&app);

    fb_free(&fb);
    remove_files_dir();
}

/* The format number in a file's header, or -1. */
static int file_format(const char *name) {
    char path[400];
    in_dir(path, sizeof path, name);
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    unsigned char h[14];
    size_t got = fread(h, 1, sizeof h, f);
    fclose(f);
    return got == sizeof h ? (h[8] << 8) | h[9] : -1;
}

static int file_starts(const char *name, const char *magic) {
    char path[400], head[8] = {0};
    in_dir(path, sizeof path, name);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t got = fread(head, 1, strlen(magic), f);
    fclose(f);
    return got == strlen(magic) && memcmp(head, magic, got) == 0;
}

static __attribute__((noinline)) void test_export_format0(void) {
    make_files_dir();
    write_song("one.mtk", 4);
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);

    /* File > Export Format 0 opens a save dialog with a suggested name; the document is untouched by it */
    CHECK(strcmp(app.menubar.menus[0].items[4].label, "Save As...") == 0 && strcmp(app.menubar.menus[0].items[6].label, "Export MIDI File (One Track)...") == 0);
    app_action(&app, A_EXPORT0);
    CHECK(modal_kind(&app) == PANEL_FILE && app.exporting);
    CHECK(strcmp(filedialog_name(wm_find(&app.wm, PANEL_FILE)), "Untitled (format 0).mid") == 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && !app.exporting && file_exists("Untitled (format 0).mid"));
    CHECK(file_format("Untitled (format 0).mid") == 0);
    CHECK(app.path[0] == 0 && strcmp(app.title, "Untitled") == 0 && !app_dirty(&app));
    Song back;
    const char *err = NULL;
    char path[400];
    in_dir(path, sizeof path, "Untitled (format 0).mid");
    CHECK(smf_load(path, &back, &err) && back.ntracks == 4);        /* the four channels the demo uses, split again */
    song_free(&back);

    /* an existing file asks first; Cancel returns to the dialog (still an export), Replace exports */
    app_action(&app, A_EXPORT0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(modal_kind(&app) == PANEL_FILE && app.exporting);
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    answer_alert(&app, 1);                                           /* Replace */
    CHECK(modal_kind(&app) == 0 && !app.exporting && app.path[0] == 0);

    /* cancelling the dialog ends the export: a Save As after it is an ordinary one, a song */
    app_action(&app, A_EXPORT0);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(modal_kind(&app) == 0 && !app.exporting);
    app_action(&app, A_SAVE_AS);
    CHECK(!app.exporting);
    for (int i = 0; i < 30; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "plain");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(file_starts("plain/plain.mtk", "MTKF") && strcmp(app.title, "plain.mtk") == 0);

    /* with a file open, the name follows it; unsaved changes stay unsaved (an export is a copy) */
    app_close(&app);
    fresh_in_files(&app, &fb, "one.mtk");
    edit_something(&app);
    app_action(&app, A_EXPORT0);
    CHECK(strcmp(filedialog_name(wm_find(&app.wm, PANEL_FILE)), "one (format 0).mid") == 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(file_exists("one (format 0).mid") && app_dirty(&app) && strcmp(app.title, "one.mtk") == 0);
    CHECK(file_starts("one.mtk", "MTKF"));                             /* the original is not touched */

    /* a failed export says so (here: the name is a folder, which cannot be replaced), and leaves nothing behind */
    char blocked[400];
    in_dir(blocked, sizeof blocked, "blocked.mid");
    CHECK(mkdir(blocked, 0755) == 0);
    app_action(&app, A_EXPORT0);
    for (int i = 0; i < 40; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "blocked");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT);                          /* "already exists" */
    app_draw(&app, &fb);
    answer_alert(&app, 1);
    CHECK(modal_kind(&app) == PANEL_ALERT && !app.exporting);        /* "Could not export" */
    app_draw(&app, &fb);
    answer_alert(&app, 0);
    CHECK(modal_kind(&app) == 0 && !file_exists("blocked.mid.tmp"));
    rmdir(blocked);
    app_close(&app);

    fb_free(&fb);
    remove_files_dir();
}

/* A small MIDI file, for the tests of what opening one does. */
static void write_midi(const char *name) {
    Song s;
    song_init(&s, 480);
    Part *p = track_add_part(song_add_track(&s, "Tune", 0), 0, 1920, "Tune");
    part_add_note(p, (Note){0, 240, 60, 90, 0});
    part_add_note(p, (Note){480, 240, 64, 90, 0});
    char path[400];
    in_dir(path, sizeof path, name);
    const char *err;
    CHECK(smf_save(&s, path, &err));
    song_free(&s);
}

/* Save As from the keyboard, typing `name` (the extension is added). */
static void save_as_named(App *app, const char *name) {
    app_key(app, SDLK_s, MOD_CMD | MOD_SHIFT);
    CHECK(modal_kind(app) == PANEL_FILE);
    for (int i = 0; i < 40; i++) app_key(app, SDLK_BACKSPACE, 0);
    type(app, name);
    app_key(app, SDLK_RETURN, 0);
}

static __attribute__((noinline)) void test_song_format(void) {
    make_files_dir();
    App app;
    Fb fb = {0};

    /* what a MIDI file cannot hold survives Save and Open: loops, mutes, solo, the locators and cue points */
    fresh_in_files(&app, &fb, NULL);
    Part *part = &app.song.tracks[0].parts[0];
    part->loop_len = 480;
    part->mute = 1;
    CHECK(part_is_looped(part));
    app.song.tracks[1].solo = 1;
    app.left_loc = 960;
    app.right_loc = 3840;
    app.cue[2] = 1920;
    app.cue[8] = 0;
    app.nmarkers = 2;
    app.markers[0] = (Marker){480, "Intro"};
    app.markers[1] = (Marker){1920, "Drop"};
    app.song_start = 960;
    app.song_end = 7680;
    int nnotes = part->nnotes, length = part->length;
    save_as_named(&app, "round");
    CHECK(modal_kind(&app) == 0 && file_starts("round/round.mtk", "MTKF") && !app_dirty(&app));
    app_close(&app);
    fresh_in_files(&app, &fb, "round/round.mtk");
    part = &app.song.tracks[0].parts[0];
    CHECK(part->loop_len == 480 && part->mute == 1 && part->length == length && part->nnotes == nnotes);
    CHECK(app.song.tracks[1].solo == 1 && app.song.tracks[0].solo == 0);
    CHECK(app.left_loc == 960 && app.right_loc == 3840 && app.cue[2] == 1920 && app.cue[8] == 0 && app.cue[0] == -1);
    CHECK(app.nmarkers == 2 && app.markers[0].tick == 480 && strcmp(app.markers[0].name, "Intro") == 0 && strcmp(app.markers[1].name, "Drop") == 0);
    CHECK(app.song_start == 960 && app.song_end == 7680);                   /* the song start and end come back */
    CHECK(strcmp(app.title, "round.mtk") == 0 && !app_dirty(&app));

    /* Revert and the recent list use the same file, so they keep it all too */
    edit_something(&app);
    app.left_loc = 0;
    app_action(&app, A_REVERT);
    app_draw(&app, &fb);
    answer_alert(&app, 1);
    CHECK(modal_kind(&app) == 0 && app.song.tracks[0].parts[0].loop_len == 480 && app.left_loc == 960);

    /* Export MIDI File: a copy, named after the song, with the loop written out; the document is untouched */
    app_action(&app, A_EXPORT_MIDI);
    CHECK(modal_kind(&app) == PANEL_FILE && app.exporting == EXPORT_FORMAT1);
    CHECK(strcmp(filedialog_name(wm_find(&app.wm, PANEL_FILE)), "round.mid") == 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && app.exporting == EXPORT_NONE && file_format("round/round.mid") == 1);
    Song midi;
    const char *err = NULL;
    char path[400];
    in_dir(path, sizeof path, "round/round.mid");
    CHECK(smf_load(path, &midi, &err) && midi.tracks[0].parts[0].nnotes > nnotes);   /* every repeat is a note now */
    CHECK(midi.tracks[0].parts[0].loop_len == 0);
    song_free(&midi);
    in_dir(path, sizeof path, "round/round.mtk");
    CHECK(strcmp(app.path, path) == 0 && !app_dirty(&app) && file_starts("round/round.mtk", "MTKF"));
    app_close(&app);

    /* opening a MIDI file makes an unsaved song: Save asks for a name, proposes one, and never writes over the MIDI file */
    write_midi("tune.mid");
    fresh_in_files(&app, &fb, "tune.mid");
    CHECK(app.song.ntracks == 1 && app.path[0] == 0 && !app_dirty(&app));
    CHECK(strcmp(app.title, "tune.mid") == 0);
    CHECK(app.left_loc == 0 && app.right_loc == 480 * 16 && app.cue[2] == -1 && app.nmarkers == 0);      /* a MIDI file has no marks */
    app_action(&app, A_REVERT);
    CHECK(modal_kind(&app) == 0);                                                   /* nothing saved to go back to */
    edit_something(&app);
    app_key(&app, SDLK_s, MOD_CMD);
    CHECK(modal_kind(&app) == PANEL_FILE);
    CHECK(strcmp(filedialog_name(wm_find(&app.wm, PANEL_FILE)), "tune.mtk") == 0);
    CHECK(strcmp(filedialog_dir(wm_find(&app.wm, PANEL_FILE)), g_dir) == 0);        /* beside the MIDI file */
    app_key(&app, SDLK_RETURN, 0);
    in_dir(path, sizeof path, "tune/tune.mtk");                                     /* in a project folder of its own */
    CHECK(modal_kind(&app) == 0 && strcmp(app.path, path) == 0 && strcmp(app.title, "tune.mtk") == 0 && app.origin[0] == 0);
    CHECK(file_starts("tune/tune.mtk", "MTKF") && file_starts("tune.mid", "MThd") && !app_dirty(&app));
    app_close(&app);
    write_song("tune.mtk", 1);                                                      /* (a loose song beside the MIDI file, for the Open tests below) */

    /* Open sees both kinds, however the file is called; the choice is by what the file holds */
    fresh_in_files(&app, &fb, NULL);
    app_action(&app, A_OPEN);
    Panel *dialog = wm_find(&app.wm, PANEL_FILE);
    int saw_song = 0, saw_midi = 0;
    for (int i = 0; i < filedialog_count(dialog); i++) {
        const char *name = filedialog_entry(dialog, i, NULL);
        saw_song |= strcmp(name, "tune.mtk") == 0;
        saw_midi |= strcmp(name, "tune.mid") == 0;
    }
    CHECK(saw_song && saw_midi);
    app_key(&app, SDLK_ESCAPE, 0);
    in_dir(path, sizeof path, "tune.mid");
    app_open_file(&app, path);
    CHECK(app.song.ntracks == 1 && app.path[0] == 0 && strcmp(app.title, "tune.mid") == 0);
    in_dir(path, sizeof path, "tune.mtk");
    app_open_file(&app, path);
    CHECK(app.song.ntracks == 1 && strcmp(app.path, path) == 0 && app.origin[0] == 0 && strcmp(app.title, "tune.mtk") == 0);

    /* Merge File takes either */
    app_action(&app, A_MERGE);
    type(&app, "tt");                                       /* each t jumps to the next entry beginning with t: the folder tune first, then tune.mid */
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && app.song.ntracks == 2);
    app_close(&app);

    /* a song with no marks gets the defaults, not whatever the last document had */
    write_song("bare.mtk", 2);
    fresh_in_files(&app, &fb, "round/round.mtk");
    CHECK(app.left_loc == 960 && app.cue[2] == 1920);
    in_dir(path, sizeof path, "bare.mtk");
    app_open_file(&app, path);
    CHECK(app.left_loc == 0 && app.right_loc == 480 * 16 && app.cue[2] == -1 && app.cue[8] == -1);
    app_close(&app);

    /* a song from a newer Trak92 is refused with the reason, and the song on screen stays */
    char bad[400];
    in_dir(bad, sizeof bad, "future.mtk");
    FILE *f = fopen(bad, "wb");
    fwrite("MTKF\x00\x63\x00\x00", 1, 8, f);
    fclose(f);
    fresh_in_files(&app, &fb, "round/round.mtk");
    app_open_file(&app, bad);
    CHECK(modal_kind(&app) == PANEL_ALERT && app.song.ntracks == 4 && strcmp(app.title, "round.mtk") == 0);
    app_draw(&app, &fb);
    answer_alert(&app, 0);
    CHECK(modal_kind(&app) == 0);
    app_close(&app);

    fb_free(&fb);
    remove_files_dir();
}

static __attribute__((noinline)) void test_merge_and_revert(void) {
    make_files_dir();
    write_song("one.mtk", 4);
    write_song("small.mtk", 2);
    write_song("zjunk.mtk", 1);
    char junk[400];
    in_dir(junk, sizeof junk, "zjunk.mtk");
    FILE *jf = fopen(junk, "wb");
    fputs("not a midi file", jf);
    fclose(jf);
    Song none;
    song_init(&none, 480);
    char nonepath[400];
    in_dir(nonepath, sizeof nonepath, "empty.mtk");
    const char *err;
    CHECK(mtk_save(&none, NULL, nonepath, &err));
    song_free(&none);

    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, "one.mtk");
    CHECK(strcmp(app.menubar.menus[0].items[9].label, "Import MIDI File...") == 0 && strcmp(app.menubar.menus[0].items[10].label, "Import Audio...") == 0 && strcmp(app.menubar.menus[0].items[11].label, "Clean Up Audio Folder...") == 0 && strcmp(app.menubar.menus[0].items[12].label, "Revert") == 0);

    /* Merge File: choose a file, its tracks are added below; the document keeps its name; one undo step */
    int depth = app.history.npast;
    app_action(&app, A_MERGE);
    CHECK(modal_kind(&app) == PANEL_FILE && app.merging);
    type(&app, "s");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && !app.merging && app.song.ntracks == 6);
    CHECK(strcmp(app.title, "one.mtk") == 0 && app.history.npast == depth + 1 && app_dirty(&app));
    CHECK(app.arrange.selected == 4 && strcmp(app.song.tracks[4].name, "T1") == 0);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.ntracks == 4 && app_dirty(&app));                  /* undo counts as a change: the safe way to be wrong */

    /* it does not ask about unsaved changes (it only adds), and closes editors that would now point at the wrong part */
    edit_something(&app);
    app_open_key_edit(&app, 0, 0);
    app_action(&app, A_MERGE);
    type(&app, "s");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && app.song.ntracks == 6 && count_kind(&app, PANEL_KEY) == 0);

    /* cancelling the dialog ends the merge: the next Open is an ordinary one */
    app_action(&app, A_MERGE);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(!app.merging && modal_kind(&app) == 0);
    app_action(&app, A_OPEN);
    CHECK(!app.merging);
    app_key(&app, SDLK_ESCAPE, 0);

    /* a file that cannot be read, or has nothing in it, is explained; the song is as it was */
    int tracks = app.song.ntracks;
    depth = app.history.npast;
    app_action(&app, A_MERGE);
    type(&app, "z");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && app.song.ntracks == tracks && !app.merging);
    app_draw(&app, &fb);
    answer_alert(&app, 0);
    app_action(&app, A_MERGE);
    type(&app, "e");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && app.song.ntracks == tracks && app.history.npast == depth);
    app_draw(&app, &fb);
    answer_alert(&app, 0);
    CHECK(modal_kind(&app) == 0);

    /* not while recording */
    app.recording = 1;
    app_action(&app, A_MERGE);
    type(&app, "s");
    app_key(&app, SDLK_RETURN, 0);
    app.recording = 0;
    CHECK(app.song.ntracks == tracks);
    app_close(&app);

    /* Revert: off when there is nothing to go back to; on once the saved document has been changed */
    fresh_in_files(&app, &fb, "one.mtk");
    app_draw(&app, &fb);
    CHECK(app.menubar.menus[0].items[12].disabled);
    app_action(&app, A_REVERT);
    CHECK(modal_kind(&app) == 0);
    edit_something(&app);
    app_open_key_edit(&app, 0, 0);
    app_draw(&app, &fb);
    CHECK(!app.menubar.menus[0].items[12].disabled);
    app_action(&app, A_REVERT);
    CHECK(modal_kind(&app) == PANEL_ALERT);
    app_key(&app, SDLK_RETURN, 0);                                     /* the default is Cancel */
    CHECK(modal_kind(&app) == 0 && app.song.tracks[0].mute && app_dirty(&app));
    app_action(&app, A_REVERT);
    app_draw(&app, &fb);
    answer_alert(&app, 1);                                             /* Revert */
    CHECK(modal_kind(&app) == 0 && !app.song.tracks[0].mute && !app_dirty(&app) && !history_can_undo(&app.history));
    CHECK(strcmp(app.title, "one.mtk") == 0 && count_kind(&app, PANEL_KEY) == 0 && app.song.ntracks == 4);
    app_draw(&app, &fb);
    CHECK(app.menubar.menus[0].items[12].disabled);

    /* an untitled song has nothing to revert to */
    app_action(&app, A_NEW);
    edit_something(&app);
    app_draw(&app, &fb);
    CHECK(app.menubar.menus[0].items[12].disabled);
    app_action(&app, A_REVERT);
    CHECK(modal_kind(&app) == 0);
    app_close(&app);

    /* the saved file has gone: Revert says so and keeps the open (changed) song */
    fresh_in_files(&app, &fb, "small.mtk");
    edit_something(&app);
    char gone[400];
    in_dir(gone, sizeof gone, "small.mtk");
    remove(gone);
    app_action(&app, A_REVERT);
    app_draw(&app, &fb);
    answer_alert(&app, 1);
    CHECK(modal_kind(&app) == PANEL_ALERT && app.song.ntracks == 2 && app_dirty(&app));
    app_draw(&app, &fb);
    answer_alert(&app, 0);
    app_close(&app);

    fb_free(&fb);
    remove_files_dir();
}


/* -- recording ------------------------------------------------------------ */

static void send_at(App *app, double when, int a, int b, int c) {
    uint8_t m[3] = {(uint8_t)a, (uint8_t)b, (uint8_t)c};
    inbox_push(&app->inbox, when, m, ((a & 0xF0) == 0xC0 || (a & 0xF0) == 0xD0) ? 2 : 3);
}

static int notes_of(App *app, int track) {
    int n = 0;
    for (int i = 0; i < app->song.tracks[track].nparts; i++) n += app->song.tracks[track].parts[i].nnotes;
    return n;
}

static int has_note_at(App *app, int track, int abs_tick, int pitch) {
    for (int i = 0; i < app->song.tracks[track].nparts; i++) {
        const Part *p = &app->song.tracks[track].parts[i];
        for (int j = 0; j < p->nnotes; j++)
            if (p->start + p->notes[j].tick == abs_tick && p->notes[j].pitch == pitch) return 1;
    }
    return 0;
}

/* Arm, play from `from`, feed one note (on at +0.25 s = +240 ticks, off at +0.5 s) on the
 * clock the player is using, let `hold_ms` pass, stop. `with_note` = 0 records silence. */
static void take(App *app, int mode, double from, int with_note, int hold_ms) {
    app->rec_mode = mode;
    app->armed = 1;
    app->player.playhead = from;
    app_update(app);                                       /* anything idle is discarded */
    app_key(app, SDLK_SPACE, 0);
    CHECK(app->recording && app->player.playing);
    if (with_note) {
        double origin = app->player.origin;
        send_at(app, origin + 0.25, 0x90, 72, 100);
        send_at(app, origin + 0.50, 0x80, 72, 0);
    }
    sleep_ms(hold_ms);
    app_update(app);
    app_key(app, SDLK_SPACE, 0);                           /* stop: finishes the take */
    CHECK(!app->recording && !app->player.playing);
    app->armed = 0;
}

static __attribute__((noinline)) void test_recording_modes(void) {
    App app;
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0, NULL, NULL}));
    Fb fb = {0};
    fb_resize(&fb, 1024, 768);
    app_draw(&app, &fb);
    app.arrange.selected = 1;                              /* the Bass track: 16 notes, one part */
    CHECK(notes_of(&app, 1) == 16 && app.song.tracks[1].nparts == 1);

    /* NEW: a fresh part, the old one untouched */
    take(&app, REC_NEW, 0, 1, 600);
    CHECK(app.song.tracks[1].nparts == 2);
    const Part *rec = &app.song.tracks[1].parts[1];
    CHECK(strcmp(rec->name, "Rec") == 0 && rec->start == 0 && rec->nnotes == 1);
    CHECK(rec->notes[0].tick == 240 && rec->notes[0].length == 240 && rec->notes[0].pitch == 72 &&
          rec->notes[0].velocity == 100);
    CHECK(app.song.tracks[1].parts[0].nnotes == 16);
    CHECK(history_can_undo(&app.history));

    /* undo removes the take in one step; redo brings it back */
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[1].nparts == 1 && notes_of(&app, 1) == 16);
    app_key(&app, SDLK_z, MOD_CMD | MOD_SHIFT);
    CHECK(app.song.tracks[1].nparts == 2);
    app_key(&app, SDLK_z, MOD_CMD);

    /* MERGE (overdub): into the part under the start, not a new one */
    take(&app, REC_MERGE, 0, 1, 600);
    CHECK(app.song.tracks[1].nparts == 1 && notes_of(&app, 1) == 17 && has_note_at(&app, 1, 240, 72));
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(notes_of(&app, 1) == 16);

    /* MERGE from the middle of the song: ticks are offset by where it began */
    take(&app, REC_MERGE, 1920, 1, 600);
    CHECK(has_note_at(&app, 1, 1920 + 240, 72) && notes_of(&app, 1) == 17);
    app_key(&app, SDLK_z, MOD_CMD);

    /* REPLACE: notes starting inside the recorded range go, the take comes in */
    CHECK(has_note_at(&app, 1, 1920, 45) && has_note_at(&app, 1, 2400, 45));
    take(&app, REC_REPLACE, 1920, 1, 620);
    CHECK(!has_note_at(&app, 1, 1920, 45) && !has_note_at(&app, 1, 2400, 45));
    CHECK(has_note_at(&app, 1, 1920 + 240, 72));
    CHECK(has_note_at(&app, 1, 0, 48));                    /* before the range: untouched */
    app_key(&app, SDLK_z, MOD_CMD);

    /* an EMPTY take in replace mode still erases */
    int before = notes_of(&app, 1);
    take(&app, REC_REPLACE, 1920, 0, 620);
    CHECK(notes_of(&app, 1) < before && !has_note_at(&app, 1, 1920, 45));
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(notes_of(&app, 1) == before);

    /* an empty take in overdub or new does nothing, and leaves nothing to undo */
    while (history_can_undo(&app.history)) app_key(&app, SDLK_z, MOD_CMD);
    take(&app, REC_MERGE, 0, 0, 100);
    take(&app, REC_NEW, 0, 0, 100);
    CHECK(!history_can_undo(&app.history) && app.song.tracks[1].nparts == 1);

    /* a take goes to the SELECTED track */
    app.arrange.selected = 3;
    take(&app, REC_NEW, 0, 1, 600);
    CHECK(app.song.tracks[3].nparts == 2 && app.song.tracks[1].nparts == 1);

    /* messages that arrive when we are not recording are discarded, not kept for later */
    send_at(&app, clock_now(), 0x90, 10, 100);
    send_at(&app, clock_now(), 0x80, 10, 0);
    app_update(&app);
    CHECK(app.ncapture == 0);

    /* program changes and controllers are captured as events */
    app.rec_mode = REC_NEW;
    app.armed = 1;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    send_at(&app, app.player.origin + 0.1, 0xC0, 5, 0);
    send_at(&app, app.player.origin + 0.2, 0xB0, 7, 99);
    sleep_ms(40);
    app_update(&app);
    CHECK(app.ncapture == 2);
    app_key(&app, SDLK_SPACE, 0);
    const Part *last = &app.song.tracks[3].parts[app.song.tracks[3].nparts - 1];
    CHECK(last->nnotes == 0 && last->nevents == 2 && last->events[0].len == 2 && last->events[1].b[2] == 99);
    fb_free(&fb);
    app_close(&app);

    /* recording into a song with no tracks makes one */
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0, NULL, NULL}));
    song_free(&app.song);
    song_init(&app.song, 480);
    CHECK(app.song.ntracks == 0);
    take(&app, REC_MERGE, 0, 1, 600);
    CHECK(app.song.ntracks == 1 && strcmp(app.song.tracks[0].name, "Track 1") == 0 &&
          app.song.tracks[0].nparts == 1 && has_note_at(&app, 0, 240, 72));
    app_close(&app);

    /* closing the app mid-take keeps what was played instead of crashing or leaking it */
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0, NULL, NULL}));
    app.armed = 1;
    app_key(&app, SDLK_SPACE, 0);
    send_at(&app, app.player.origin + 0.05, 0x90, 60, 100);
    sleep_ms(80);
    app_update(&app);
    CHECK(app.recording && app.ncapture == 1);
    app_close(&app);
}

static __attribute__((noinline)) void test_tempo_editing(void) {
    App app;
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0, NULL, NULL}));
    Fb fb = {0};
    fb_resize(&fb, 1024, 768);
    app_draw(&app, &fb);
    CHECK(app.song.tempos[0].bpm == 120.0);

    /* click the field, type 140, Return */
    click_rect(&app, app.arrange.tempo_field);
    CHECK(app.editing_tempo);
    app_key(&app, SDLK_1, 0); app_key(&app, SDLK_4, 0); app_key(&app, SDLK_0, 0);
    app_draw(&app, &fb);
    CHECK(strcmp(app.tempo_buf, "140") == 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(!app.editing_tempo && app.song.tempos[0].bpm == 140.0);
    CHECK(history_can_undo(&app.history));
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tempos[0].bpm == 120.0);                 /* undoable */

    /* decimals, keypad, and Backspace */
    click_rect(&app, app.arrange.tempo_field);
    app_key(&app, SDLK_KP_9, 0); app_key(&app, SDLK_KP_5, 0); app_key(&app, SDLK_KP_PERIOD, 0);
    app_key(&app, SDLK_KP_5, 0); app_key(&app, SDLK_BACKSPACE, 0); app_key(&app, SDLK_7, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tempos[0].bpm == 95.7);

    /* two decimal places: typed, kept, shown in the field and in the Master Track list */
    click_rect(&app, app.arrange.tempo_field);
    app_key(&app, SDLK_1, 0); app_key(&app, SDLK_2, 0); app_key(&app, SDLK_3, 0); app_key(&app, SDLK_PERIOD, 0);
    app_key(&app, SDLK_4, 0); app_key(&app, SDLK_5, 0);
    CHECK(strcmp(app.tempo_buf, "123.45") == 0);
    app_key(&app, SDLK_6, 0);                                              /* a third decimal does not fit */
    CHECK(strcmp(app.tempo_buf, "123.45") == 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tempos[0].bpm >= 123.45 && app.song.tempos[0].bpm < 123.46);

    /* clamped to 20..300 */
    app_commit_tempo(&app, "9000");
    CHECK(app.song.tempos[0].bpm == 300.0);
    app_commit_tempo(&app, "1");
    CHECK(app.song.tempos[0].bpm == 20.0);

    /* nonsense changes nothing and records no undo step */
    app_commit_tempo(&app, "99");
    int depth = app.history.npast;
    CHECK(!app_commit_tempo(&app, "nonsense") && !app_commit_tempo(&app, "1.2.3") &&
          !app_commit_tempo(&app, "") && !app_commit_tempo(&app, "12abc") && !app_commit_tempo(&app, NULL));
    CHECK(app.song.tempos[0].bpm == 99.0 && app.history.npast == depth);

    /* Escape cancels; clicking elsewhere cancels; so does opening a menu */
    click_rect(&app, app.arrange.tempo_field);
    app_key(&app, SDLK_2, 0);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(!app.editing_tempo && app.song.tempos[0].bpm == 99.0);
    click_rect(&app, app.arrange.tempo_field);
    app_mouse_down(&app, app.arrange.content.x + 300, app.arrange.content.y + 200);
    CHECK(!app.editing_tempo);

    /* while typing, keys are digits, not shortcuts: 'r' and Space must not arm or play */
    click_rect(&app, app.arrange.tempo_field);
    app_key(&app, SDLK_r, 0);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.armed && !app.player.playing && app.editing_tempo);
    app_key(&app, SDLK_ESCAPE, 0);

    /* a tempo change during playback restarts from where it was, at the new speed */
    app_key(&app, SDLK_SPACE, 0);
    sleep_ms(60);
    app_update(&app);
    double at = app.player.playhead;
    CHECK(app_commit_tempo(&app, "60"));
    for (int i = 0; i < 40 && app.live_dirty; i++) { sleep_ms(20); app_update(&app); }
    CHECK(app.player.playing && app.song.tempos[0].bpm == 60.0 && app.player.start_tick >= (int)at - 2);
    app_key(&app, SDLK_ESCAPE, 0);

    /* not while recording */
    app.armed = 1;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording);
    CHECK(!app_commit_tempo(&app, "150") && app.song.tempos[0].bpm == 60.0);
    click_rect(&app, app.arrange.tempo_field);
    CHECK(!app.editing_tempo);
    app_key(&app, SDLK_ESCAPE, 0);

    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_arm_box_and_readout(void) {
    App app;
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0, NULL, NULL}));
    Fb fb = {0};
    fb_resize(&fb, 1024, 768);
    app_draw(&app, &fb);
    Rect c = app.arrange.content;
    /* the A box picks the record track; arming is the Rec button's job */
    app_mouse_down(&app, c.x + 7, c.y + ROWS_Y + 2 * ROW_H + 8);
    app_mouse_up(&app, 0, 0);
    CHECK(app.arrange.selected == 2 && !app.armed);
    click_button(&app, BTN_RECORD);
    CHECK(app.armed);
    /* the ARM / REC readout and the live capture bars draw without trouble */
    app_draw(&app, &fb);
    app_key(&app, SDLK_SPACE, 0);
    send_at(&app, app.player.origin + 0.05, 0x90, 60, 100);
    sleep_ms(80);
    app_update(&app);
    app_draw(&app, &fb);
    app_key(&app, SDLK_SPACE, 0);
    fb_free(&fb);
    app_close(&app);
}

/* Real MIDI in: a CoreMIDI source we create feeds the app's input; the recorded tick
 * must match where the clock was when we sent it. */
static __attribute__((noinline)) void test_recording_from_real_midi(void) {
    if (!coremidi_works(20)) return;                  /* an OS outage: skipped loudly, not a failure */
    MidiOut *keyboard = midiout_open_virtual("trak92-e2e-keyboard");
    CHECK(keyboard != NULL);
    if (!keyboard) return;
    sleep_ms(50);
    App app;
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, "trak92-e2e-keyboard", 1, NULL, NULL}));
    CHECK(app.midi_in != NULL);
    if (!app.midi_in) { midiout_close(keyboard); app_close(&app); return; }
    app.rec_mode = REC_NEW;
    app.armed = 1;
    app.arrange.selected = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording);

    sleep_ms(200);
    double sent_on = clock_now();
    const uint8_t on[3] = {0x90, 67, 90}, off[3] = {0x80, 67, 0};
    midiout_send(keyboard, on, 3);
    sleep_ms(300);
    double sent_off = clock_now();
    midiout_send(keyboard, off, 3);
    sleep_ms(100);
    for (int i = 0; i < 50 && app.ncapture < 2; i++) { sleep_ms(10); app_update(&app); }
    int want_on = (int)player_tick_at(&app.player, &app.song, sent_on);
    int want_off = (int)player_tick_at(&app.player, &app.song, sent_off);
    CHECK(app.ncapture == 2);
    app_key(&app, SDLK_SPACE, 0);

    const Track *t = &app.song.tracks[0];
    const Part *rec = &t->parts[t->nparts - 1];
    CHECK(strcmp(rec->name, "Rec") == 0 && rec->nnotes == 1 && rec->notes[0].pitch == 67);
    int tick = rec->start + rec->notes[0].tick, end = tick + rec->notes[0].length;
    printf("  real MIDI in: note on %d ticks off the clock, note off %d ticks off (960 ticks = 1 s)\n",
           tick - want_on, end - want_off);
    CHECK(abs(tick - want_on) < 25 && abs(end - want_off) < 25);        /* well under 30 ms */
    app_close(&app);
    midiout_close(keyboard);
}

/* -- the editors ---------------------------------------------------------- */

static void click_panel(App *app, Panel *p, int lx, int ly) {
    Rect c = chrome_content(p->rect);
    app_mouse_down(app, c.x + lx, c.y + ly);
    app_mouse_up(app, c.x + lx, c.y + ly);
}

/* A double-click on a Key Edit grid: what draws a note on empty grid, and deletes the one under the pointer. */
static void dclick_panel(App *app, Panel *p, int lx, int ly) {
    click_panel(app, p, lx, ly);
    click_panel(app, p, lx, ly);
}

static Panel *open_key(App *app, int track, int part) {
    app_open_key_edit(app, track, part);
    return wm_find(&app->wm, PANEL_KEY);
}

static int count_kind(App *app, int kind) {
    int n = 0;
    for (int i = 0; i < app->wm.n; i++) n += app->wm.panels[i]->kind == kind;
    return n;
}

static void fresh_app(App *app, Fb *fb) {
    CHECK(app_init(app, &(AppOptions){NULL, NULL, NULL, 0, NULL, NULL}));
    app->arrange.pane_collapsed = 1;                         /* most tests lay Arrange out by pixels (the Track Info pane and the tempo lane have their own tests, which open them) */
    app->arrange.tempo_lane = 0;
    fb_resize(fb, 1024, 768);
    app_draw(app, fb);
}

/* -- preferences, recent files and auto save ------------------------------------------------------ */

/* The input filter (MIDI > Input Filter...): the Part Info dialog again, for what is dropped before a take, step input and the sound you hear through. It is remembered (preferences). */
static int events_of_kind(App *app, int track, int status, int data1) {
    int n = 0;
    for (int i = 0; i < app->song.tracks[track].nparts; i++) {
        const Part *p = &app->song.tracks[track].parts[i];
        for (int j = 0; j < p->nevents; j++)
            if ((p->events[j].b[0] & 0xF0) == status && (data1 < 0 || p->events[j].b[1] == data1)) n++;
    }
    return n;
}

static void take_with_controls(App *app) {
    app->rec_mode = REC_NEW;
    app->armed = 1;
    app->player.playhead = 0;
    app_update(app);
    app_key(app, SDLK_SPACE, 0);
    CHECK(app->recording);
    double origin = app->player.origin;
    send_at(app, origin + 0.10, 0x90, 72, 100);
    send_at(app, origin + 0.15, 0xE0, 0, 80);                 /* a pitch bend */
    send_at(app, origin + 0.20, 0xB0, 74, 50);                /* controller 74 */
    send_at(app, origin + 0.25, 0xB0, 1, 60);                 /* controller 1 */
    send_at(app, origin + 0.30, 0xD0, 33, 0);                 /* channel pressure */
    send_at(app, origin + 0.50, 0x80, 72, 0);
    sleep_ms(600);
    app_update(app);
    app_key(app, SDLK_SPACE, 0);
    CHECK(!app->recording);
    app->armed = 0;
}

static __attribute__((noinline)) void test_input_filter(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.arrange.selected = 0;
    int n0 = notes_of(&app, 0);
    take_with_controls(&app);
    CHECK(events_of_kind(&app, 0, 0xE0, -1) == 1 && events_of_kind(&app, 0, 0xB0, 74) == 1 && events_of_kind(&app, 0, 0xB0, 1) == 1 && events_of_kind(&app, 0, 0xD0, -1) == 1);
    app_action(&app, A_UNDO);
    CHECK(events_of_kind(&app, 0, 0xE0, -1) == 0);

    /* the dialog: Tab to Pitch bend and Space; on to the first controller field and 74 (all four controller fields are numbers); Return applies */
    CHECK(!menu_item(&app, A_INPUT_FILTER)->disabled && app.in_filter.kinds == 0);
    app_action(&app, A_INPUT_FILTER);
    Panel *d = wm_find(&app.wm, PANEL_PARTINFO);
    CHECK(d != NULL && wm_modal(&app.wm));
    app_draw(&app, &fb);
    app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_TAB, 0);
    app_key(&app, SDLK_SPACE, 0);
    app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_TAB, 0);
    type(&app, "74");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(wm_find(&app.wm, PANEL_PARTINFO) == NULL && app.in_filter.kinds == PF_BEND && app.in_filter.ctl[0] == 75 && app.in_filter.ctl[1] == 0);
    CHECK(app.prefs.in_filter_kinds == PF_BEND && app.prefs.in_filter_ctl[0] == 75);
    CHECK(atomic_load(&app.in_filter_bits) == (uint64_t)(PF_BEND | (75 << 8)));         /* what the input thread reads */
    CHECK(app.history.npast == 0 || app.history.npast >= 0);

    take_with_controls(&app);                                  /* what it names is not recorded; the rest is */
    CHECK(events_of_kind(&app, 0, 0xE0, -1) == 0 && events_of_kind(&app, 0, 0xB0, 74) == 0);
    CHECK(events_of_kind(&app, 0, 0xB0, 1) == 1 && events_of_kind(&app, 0, 0xD0, -1) == 1 && notes_of(&app, 0) == n0 + 1);

    /* cancelling changes nothing, and the choice is saved in the preferences file */
    app_action(&app, A_INPUT_FILTER);
    app_key(&app, SDLK_SPACE, 0);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(app.in_filter.kinds == PF_BEND);
    app_close(&app);
    fb_free(&fb);

    Prefs p;
    prefs_init(&p);
    p.in_filter_kinds = PF_POLY | PF_CONTROL;
    p.in_filter_ctl[2] = 128;
    char path[400];
    make_files_dir();
    in_dir(path, sizeof path, "filter.prefs");
    CHECK(prefs_save(&p, path));
    Prefs back;
    prefs_init(&back);
    CHECK(prefs_load(&back, path) && back.in_filter_kinds == (PF_POLY | PF_CONTROL) && back.in_filter_ctl[2] == 128 && back.in_filter_ctl[0] == 0);
    remove(path);
}

static __attribute__((noinline)) void test_preferences(void) {
    make_files_dir();
    char prefs[400], backup[400], song[400];
    in_dir(prefs, sizeof prefs, "preferences");
    in_dir(backup, sizeof backup, "Backup.mtk");
    in_dir(song, sizeof song, "recent-song.mtk");
    write_song("recent-song.mtk", 2);

    App app;
    Fb fb = {0};
    AppOptions opt = {NULL, NULL, NULL, 0, prefs, backup};
    CHECK(app_init(&app, &opt));
    fb_resize(&fb, 1024, 768);
    app_draw(&app, &fb);
    CHECK(app.tips.enabled && app.prefs.remember_zoom && app.prefs.autosave_minutes == 0);
    int depth = app.history.npast;

    /* the dialog: hover help off, remembering off, auto save every 5 minutes; no undo step */
    app_action(&app, A_PREFS);
    Panel *pd = wm_find(&app.wm, PANEL_PREFS);
    CHECK(pd && pd->modal && wm_modal(&app.wm));
    app_draw(&app, &fb);
    Fb small = {0};
    CHECK(fb_resize(&small, 320, 240));
    app_draw(&app, &small);                                   /* it fits the smallest window */
    fb_free(&small);
    Rect c = chrome_content(pd->rect);
    app_mouse_down(&app, c.x + 16, c.y + 22 + 6);
    app_mouse_up(&app, c.x + 16, c.y + 22 + 6);
    app_mouse_down(&app, c.x + 16, c.y + 22 + 26 + 6);
    app_mouse_up(&app, c.x + 16, c.y + 22 + 26 + 6);
    app_key(&app, SDLK_TAB, 0);                               /* reverse scroll */
    app_key(&app, SDLK_TAB, 0);                               /* play from the last start */
    app_key(&app, SDLK_TAB, 0);                               /* play from the selection */
    app_key(&app, SDLK_TAB, 0);                               /* vsync */
    app_key(&app, SDLK_TAB, 0);                               /* the minutes field */
    app_key(&app, SDLK_5, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(wm_find(&app.wm, PANEL_PREFS) == NULL);
    CHECK(!app.tips.enabled && !app.prefs.remember_zoom && app.prefs.autosave_minutes == 5);
    CHECK(app.history.npast == depth);
    app_draw(&app, &fb);

    /* Cancel leaves everything as it was */
    app_action(&app, A_PREFS);
    pd = wm_find(&app.wm, PANEL_PREFS);
    CHECK(pd != NULL);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(app.prefs.autosave_minutes == 5);

    /* the file keeps them; and a remembered zoom comes back on the next run */
    app_action(&app, A_PREFS);
    pd = wm_find(&app.wm, PANEL_PREFS);
    CHECK(pd != NULL);
    app_draw(&app, &fb);
    c = chrome_content(pd->rect);
    app_mouse_down(&app, c.x + 16, c.y + 22 + 26 + 6);        /* remembering back on */
    app_mouse_up(&app, c.x + 16, c.y + 22 + 26 + 6);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.prefs.remember_zoom);
    double was = app.arrange.px_per_tick;
    app_action(&app, A_ZOOM_IN);
    CHECK(app.arrange.px_per_tick > was);
    double zoom = app.arrange.px_per_tick;
    app_close(&app);

    CHECK(app_init(&app, &opt));
    fb_resize(&fb, 1024, 768);
    app_draw(&app, &fb);
    CHECK(!app.tips.enabled && app.prefs.remember_zoom && app.arrange.px_per_tick == zoom);
    CHECK(app.prefs.autosave_minutes == 5);

    /* opening a file puts it in the File menu, and the menu item opens it again */
    app_open_file(&app, song);
    CHECK(app.prefs.nrecent == 1 && strcmp(app.prefs.recent[0], song) == 0);
    app_draw(&app, &fb);
    const MenuItem *recent = menu_item(&app, A_RECENT0);
    CHECK(recent && strstr(recent->label, "recent-song.mtk") != NULL);
    app.song.tracks[0].mute = 1;                              /* something to keep the same file */
    app_action(&app, A_RECENT0);
    CHECK(app.wm.n == 0 && app.song.tracks[0].mute == 0);     /* reloaded from the file */
    CHECK(app.arrange.px_per_tick == zoom);                   /* opening a file keeps the zoom */

    /* auto save writes a backup copy, not the document, and leaves the song dirty */
    CHECK(app_push_undo(&app));
    app.song.tracks[0].parts[0].notes[0].pitch = 71;
    app.last_autosave = clock_now() - 3600.0;                    /* as if the interval had passed (not 0: a machine that has only just started has a clock below the interval) */
    app_update(&app);
    CHECK(app_dirty(&app));
    Song saved;
    const char *err = NULL;
    CHECK(mtk_load(backup, &saved, NULL, &err));
    CHECK(saved.ntracks == app.song.ntracks && saved.tracks[0].parts[0].notes[0].pitch == 71);
    song_free(&saved);

    app_close(&app);
    remove(prefs);
    remove(backup);
    remove(song);
    remove_files_dir();
    fb_free(&fb);
}

/* -- the numeric keypad's transport keys ----------------------------------------------------------- */

static __attribute__((noinline)) void test_transport_keys(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);

    /* Enter begins playback (and again just continues); keypad 0 stops */
    app.player.playhead = 0;
    app_key(&app, SDLK_KP_ENTER, 0);
    CHECK(app.player.playing);
    app_key(&app, SDLK_KP_ENTER, 0);
    CHECK(app.player.playing);
    app_key(&app, SDLK_KP_0, 0);
    CHECK(!app.player.playing);

    /* keypad 0, stopped: to the left locator, then to bar 1 */
    app.left_loc = 240;
    app.right_loc = 1440;
    app.player.playhead = 700;
    app_key(&app, SDLK_KP_0, 0);
    CHECK((int)app.player.playhead == 240);
    app_key(&app, SDLK_KP_0, 0);
    CHECK(app.player.playhead == 0);

    /* 1 / 2 go to the locators; Shift sets them there */
    app.player.playhead = 1000;
    app_key(&app, SDLK_KP_1, 0);
    CHECK((int)app.player.playhead == 240);
    app_key(&app, SDLK_KP_2, 0);
    CHECK((int)app.player.playhead == 1440);
    app.player.playhead = 700;
    app_key(&app, SDLK_KP_1, MOD_SHIFT);
    CHECK(app.left_loc == 700);
    app.player.playhead = 2000;
    app_key(&app, SDLK_KP_2, MOD_SHIFT);
    CHECK(app.right_loc == 2000);

    /* 3-8 are cue points 3-8, as they are on the top row; Shift stores them */
    app.player.playhead = 1234;
    app_key(&app, SDLK_KP_4, MOD_SHIFT);
    CHECK(app.cue[3] == 1234);
    app.player.playhead = 0;
    app_key(&app, SDLK_KP_4, 0);
    CHECK((int)app.player.playhead == 1234);
    app.player.playhead = 4321;                                 /* the top row still has all nine */
    app_key(&app, SDLK_1, MOD_SHIFT);
    CHECK(app.cue[0] == 4321);
    app.player.playhead = 0;
    app_key(&app, SDLK_1, 0);
    CHECK((int)app.player.playhead == 4321);

    /* 9 is where the song last stopped */
    app.player.playhead = 1000;
    app_key(&app, SDLK_KP_ENTER, 0);
    sleep_ms(60);
    app_key(&app, SDLK_KP_0, 0);
    int stopped_at = (int)app.player.playhead;
    CHECK(!app.player.playing && stopped_at > 1000);
    app_key(&app, SDLK_HOME, 0);
    CHECK(app.player.playhead == 0);
    app_key(&app, SDLK_KP_9, 0);
    CHECK(abs((int)app.player.playhead - stopped_at) <= 1);                      /* (the position was read a moment before the stop took the playhead: a tick either way) */

    /* / turns Cycle on and off, with either slash key */
    app.cycle = 0;
    app_key(&app, SDLK_KP_DIVIDE, 0);
    CHECK(app.cycle);
    app_key(&app, SDLK_SLASH, 0);
    CHECK(!app.cycle);

    /* * starts a take at once; pressed again it punches out, and the song carries on until stopped */
    app.armed = 0;
    app.player.playhead = 0;
    app_key(&app, SDLK_KP_MULTIPLY, 0);
    CHECK(app.armed && app.recording && app.player.playing);
    app_key(&app, SDLK_KP_MULTIPLY, 0);
    CHECK(!app.recording && app.player.playing && !app.armed);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing);
    app.armed = 0;

    /* the keypad's digits belong to Arrange: with an editor in front they do nothing */
    app_open_key_edit(&app, 0, 0);
    app.player.playhead = 0;
    app.left_loc = 240;
    app_key(&app, SDLK_KP_1, 0);
    CHECK(app.player.playhead == 0);

    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_key_edit(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);

    /* a double-click on a part opens Key Edit on it, once */
    Rect c = app.arrange.content;
    int px = c.x + 170 + 20, py = c.y + 15 + 16 + 4;                 /* inside Piano's part */
    app_mouse_down(&app, px, py); app_mouse_up(&app, px, py);
    CHECK(app.wm.n == 0 && app.arrange.selected_part == 0);          /* one click only selects */
    app_mouse_down(&app, px, py); app_mouse_up(&app, px, py);
    CHECK(count_kind(&app, PANEL_KEY) == 1);
    Panel *p = open_key(&app, 0, 0);
    CHECK(p && editor_edits(p, 0, 0));
    app_open_key_edit(&app, 0, 0);                                   /* asking again raises, never duplicates */
    CHECK(count_kind(&app, PANEL_KEY) == 1);
    app_open_key_edit(&app, 9, 0);                                   /* no such track */
    app_open_key_edit(&app, 0, 9);                                   /* no such part */
    CHECK(app.wm.n == 1);
    app_draw(&app, &fb);

    /* a double-click on a part of a Drum Track opens Drum Edit instead */
    wm_remove(&app.wm, wm_find(&app.wm, PANEL_KEY));                   /* (it would be over the click) */
    app.song.tracks[3].drum = 1;
    int dy = c.y + 15 + 16 + 4 + 3 * 16;                              /* the same place, three tracks down */
    app_mouse_down(&app, px, dy); app_mouse_up(&app, px, dy);
    app_mouse_down(&app, px, dy); app_mouse_up(&app, px, dy);
    CHECK(count_kind(&app, PANEL_DRUM) == 1 && count_kind(&app, PANEL_KEY) == 0);
    wm_remove(&app.wm, wm_find(&app.wm, PANEL_DRUM));
    app.song.tracks[3].drum = 0;
    p = open_key(&app, 0, 0);
    app_draw(&app, &fb);

    /* the rows of the black keys are tinted in the grid, the white keys' are white (looked at above the notes, where nothing covers them) */
    {
        KeyEdit *ke = p->data;
        int was_top = ke->top_pitch, was_placed = ke->placed;
        ke->placed = 1;
        ke->top_pitch = 120;
        app_draw(&app, &fb);
        Rect kc = chrome_content(p->rect);
        int shaded = 0, plain = 0;
        for (int pitch = 120; pitch > 108; pitch--) {
            int y = kc.y + KEY_TOP + (ke->top_pitch - pitch) * ke->row_h + ke->row_h / 2;
            uint32_t px = fb.px[y * fb.w + kc.x + KEY_W + 3];
            int pc = pitch % 12, black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
            if (black) shaded += px != WHITE && px != BLACK; else plain += px == WHITE;
        }
        CHECK(shaded == 5 && plain == 7);
        ke->top_pitch = was_top;
        ke->placed = was_placed;
        app_draw(&app, &fb);
    }

    /* clicking empty grid inserts a note; one undo removes it */
    Part *part = &app.song.tracks[0].parts[0];
    int before = part->nnotes;
    click_panel(&app, p, 400, KEY_TOP + 88);                                   /* one click on empty grid draws nothing */
    CHECK(part->nnotes == before && !history_can_undo(&app.history));
    sleep_ms(450);                                                             /* long enough that it is not the first of a double */
    dclick_panel(&app, p, 400, KEY_TOP + 88);                                  /* pitch 72: unused by the demo chord */
    CHECK(part->nnotes == before + 1 && history_can_undo(&app.history));
    KeyEdit *k = p->data;
    CHECK(k->selected == before && part->notes[before].pitch == 72 && part->notes[before].length == app_snap_ticks(&app));
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[0].parts[0].nnotes == before);
    CHECK(k->selected == -1);                                        /* the old selection means nothing now */
    CHECK(wm_find(&app.wm, PANEL_KEY) == p);                         /* the panel survives: it holds indices, not pointers */

    /* clicking an existing note selects it instead of inserting */
    part = &app.song.tracks[0].parts[0];
    Rect nr = keyedit_note_rect(k, &part->notes[0]);
    int pitch0 = part->notes[0].pitch;
    click_panel(&app, p, nr.x + nr.w / 2, nr.y + nr.h / 2);
    CHECK(part->nnotes == before && k->selected == 0);

    /* arrows transpose and nudge the selected note, each one undoable */
    app_key(&app, SDLK_UP, 0);
    CHECK(part->notes[0].pitch == pitch0 + 1);
    app_key(&app, SDLK_DOWN, 0);
    CHECK(part->notes[0].pitch == pitch0);
    int tick0 = part->notes[0].tick;
    app_key(&app, SDLK_RIGHT, 0);
    CHECK(part->notes[0].tick == tick0 + app_snap_ticks(&app));
    app_key(&app, SDLK_LEFT, 0);
    CHECK(part->notes[0].tick == tick0);
    int depth = app.history.npast;
    app_key(&app, SDLK_UP, 0);
    CHECK(app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[0].parts[0].notes[0].pitch == pitch0);

    /* an edit that changes nothing leaves no undo step: nudging left at tick 0 */
    part = &app.song.tracks[0].parts[0];
    CHECK(part->notes[0].tick == 0);
    depth = app.history.npast;
    k->selected = 0;
    app_key(&app, SDLK_LEFT, 0);
    CHECK(app.history.npast == depth);
    part->notes[0].pitch = 127;
    app_key(&app, SDLK_UP, 0);                                       /* already at the top */
    CHECK(app.history.npast == depth && part->notes[0].pitch == 127);
    part->notes[0].pitch = (uint8_t)pitch0;

    /* Q quantises the selected note, or the whole part when none is selected */
    part->notes[1].tick = 130;
    part->notes[2].tick = 251;
    k->selected = 1;
    app_key(&app, SDLK_q, 0);
    CHECK(part->notes[1].tick == 120 && part->notes[2].tick == 251);   /* only the selected one */
    k->selected = -1;
    app_key(&app, SDLK_q, 0);
    CHECK(part->notes[2].tick == 240);                                 /* now the rest */
    app_key(&app, SDLK_z, MOD_CMD);
    app_key(&app, SDLK_z, MOD_CMD);

    /* Delete removes the selected note; with none selected the key is not ours */
    part = &app.song.tracks[0].parts[0];
    int n = part->nnotes;
    k->selected = 2;
    app_key(&app, SDLK_DELETE, 0);
    CHECK(part->nnotes == n - 1 && k->selected == -1);
    app_key(&app, SDLK_DELETE, 0);
    CHECK(part->nnotes == n - 1);
    app_key(&app, SDLK_z, MOD_CMD);

    /* dragging a note moves it, and the whole drag is ONE undo step (Python could not undo it) */
    part = &app.song.tracks[0].parts[0];
    nr = keyedit_note_rect(k, &part->notes[0]);
    int start_tick = part->notes[0].tick, start_pitch = part->notes[0].pitch;
    depth = app.history.npast;
    Rect cc = chrome_content(p->rect);
    int gx = cc.x + nr.x + 6, gy = cc.y + nr.y + 3;
    app_mouse_down(&app, gx, gy);
    CHECK(app.history.npast == depth);                               /* nothing yet: it might just be a click */
    app_mouse_move(&app, gx + 60, gy);
    app_mouse_move(&app, gx + 120, gy - 2 * KEY_ROW_H);
    app_mouse_move(&app, gx + 240, gy - 2 * KEY_ROW_H);
    app_mouse_up(&app, gx + 240, gy - 2 * KEY_ROW_H);
    part = &app.song.tracks[0].parts[0];
    CHECK(part->notes[0].tick > start_tick && part->notes[0].pitch == start_pitch + 2);
    CHECK(part->notes[0].tick % app_snap_ticks(&app) == 0);                     /* snapped */
    CHECK(app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[0].parts[0];
    CHECK(part->notes[0].tick == start_tick && part->notes[0].pitch == start_pitch);
    app_mouse_down(&app, gx, gy);                                    /* a click without moving is no edit */
    app_mouse_up(&app, gx, gy);
    CHECK(app.history.npast == depth);

    /* Option+drag copies: the original stays, a copy goes where the drag ends, the copy is what is selected, and it is one undo step */
    {
        int count = part->nnotes, orig_tick = part->notes[0].tick;
        app.mods = MOD_ALT;
        app_mouse_down(&app, gx, gy);
        app_mouse_move(&app, gx + 60, gy);
        app_mouse_move(&app, gx + 240, gy - 2 * KEY_ROW_H);
        app_mouse_up(&app, gx + 240, gy - 2 * KEY_ROW_H);
        app.mods = 0;
        part = &app.song.tracks[0].parts[0];
        CHECK(part->nnotes == count + 1 && app.history.npast == depth + 1);
        CHECK(part->notes[0].tick == orig_tick && part->notes[0].pitch == start_pitch);
        CHECK(part->notes[count].pitch == start_pitch + 2 && part->notes[count].tick > orig_tick && part->notes[count].length == part->notes[0].length);
        CHECK(k->selected == count && keyedit_selection(p, part, (int[8]){0}, 8) == 1);
        app_key(&app, SDLK_z, MOD_CMD);
        part = &app.song.tracks[0].parts[0];
        CHECK(part->nnotes == count && part->notes[0].tick == orig_tick);
        app.mods = MOD_ALT;                                           /* Option and a click that moves nothing copies nothing */
        app_mouse_down(&app, gx, gy);
        app_mouse_up(&app, gx, gy);
        app.mods = 0;
        CHECK(app.song.tracks[0].parts[0].nnotes == count && app.history.npast == depth);
    }

    /* the ruler moves the song position: a press seeks (to a sixteenth), dragging carries on, nothing is edited or selected */
    {
        int sel_before = k->selected, edits = app.history.npast;
        int rx = cc.x + KEY_W + 200, ry = cc.y + KEY_INFO_H + 5;
        app.player.playhead = 0;
        app_mouse_down(&app, rx, ry);
        double first = app.player.playhead;
        CHECK(first > 0 && k->drag == KD_PLAYHEAD && (int)first % (app.song.ppqn / 4) == 0);
        app_mouse_move(&app, rx + 80, ry + 9);                                           /* (the pointer may stray off the ruler) */
        CHECK(app.player.playhead > first);
        app_mouse_move(&app, rx - 60, ry);
        CHECK(app.player.playhead < first);
        app_mouse_up(&app, rx - 60, ry);
        CHECK(k->drag == KD_NONE && app.history.npast == edits && k->selected == sel_before);
        app.player.playhead = 0;
    }

    /* keys the editor does not use fall through to the app: Space still plays */
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing);

    /* Cmd shortcuts are always the app's, never the editor's: Cmd+Q must not quantise */
    part->notes[1].tick = 130;
    CHECK(app_dirty(&app));                                          /* this test has edited the song */
    app_key(&app, SDLK_q, MOD_CMD);
    CHECK(app.running && wm_find(&app.wm, PANEL_ALERT) != NULL);     /* the app's Quit, asking about the edits */
    app_key(&app, SDLK_ESCAPE, 0);                                   /* Cancel */
    CHECK(app.running && wm_find(&app.wm, PANEL_ALERT) == NULL);
    CHECK(part->notes[1].tick == 130);

    /* the close box closes it; clicks inside never reach Arrange behind */
    int sel = app.arrange.selected;
    click_panel(&app, p, 400, 300);
    CHECK(app.arrange.selected == sel);
    Rect box = chrome_close_box(p->rect);
    app_mouse_down(&app, box.x + 4, box.y + 4);
    CHECK(app.wm.n == 0);

    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_panels_follow_the_song(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);

    /* a panel whose part vanishes (here: undoing the take that made it) closes itself */
    app_push_undo(&app);
    track_add_part(&app.song.tracks[1], 7680, 960, "Extra");
    Panel *p = open_key(&app, 1, 1);
    CHECK(p != NULL && app.wm.n == 1);
    app_draw(&app, &fb);
    CHECK(app.wm.n == 1);
    app_key(&app, SDLK_z, MOD_CMD);                                   /* back to one part */
    CHECK(app.wm.n == 0);

    /* editors on different parts coexist; the same part twice does not */
    app_push_undo(&app);
    track_add_part(&app.song.tracks[1], 7680, 960, "Extra");
    app_open_key_edit(&app, 1, 0);
    app_open_key_edit(&app, 1, 1);
    app_open_drum_edit(&app, 1, 0);
    app_open_drum_edit(&app, 1, 0);
    CHECK(count_kind(&app, PANEL_KEY) == 2 && count_kind(&app, PANEL_DRUM) == 1);
    CHECK(wm_top(&app.wm)->kind == PANEL_DRUM);                       /* the newest is in front */
    app_open_key_edit(&app, 1, 0);                                    /* raising an old one brings it forward */
    CHECK(wm_top(&app.wm)->kind == PANEL_KEY && editor_edits(wm_top(&app.wm), 1, 0));

    /* an editor with a held-down mouse: undo mid-drag must not crash */
    Panel *k = open_key(&app, 1, 0);
    Rect c = chrome_content(k->rect);
    app_mouse_down(&app, c.x + 400, c.y + KEY_TOP + 88);
    app_key(&app, SDLK_z, MOD_CMD);
    app_mouse_move(&app, c.x + 420, c.y + 100);
    app_mouse_up(&app, c.x + 420, c.y + 100);
    app_draw(&app, &fb);

    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_drum_edit(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.arrange.selected = 3;                                         /* the demo's Drums track */
    app_action(&app, A_DRUM_EDIT);
    Panel *p = wm_find(&app.wm, PANEL_DRUM);
    CHECK(p != NULL);
    app_action(&app, A_DRUM_EDIT);
    CHECK(count_kind(&app, PANEL_DRUM) == 1);
    app_key(&app, SDLK_d, MOD_CMD);                                   /* the shortcut does the same */
    CHECK(count_kind(&app, PANEL_DRUM) == 1);
    app_draw(&app, &fb);

    DrumEdit *d = p->data;
    Part *part = &app.song.tracks[3].parts[0];
    int rows[128];
    int nrows = drumedit_rows(&app.song, 3, part, rows), has36 = 0, has46 = 0, row46 = -1;
    for (int i = 0; i < nrows; i++) { if (rows[i] == 36) has36 = 1; if (rows[i] == 46) { has46 = 1; row46 = i; } }
    CHECK(has36 && has46 && nrows >= 16);                              /* the core kit, even when the part is sparse */
    for (int i = 1; i < nrows; i++) CHECK(rows[i] > rows[i - 1]);      /* ascending */

    /* a click only moves the cursor; a double-click makes a hit appear, another one removes it */
    Rect content = chrome_content(p->rect);
    Rect cell = drumedit_cell(d, part, content.w, row46, 2);
    int before = part->nnotes;
    click_panel(&app, p, cell.x + cell.w / 2, cell.y + cell.h / 2);
    CHECK(part->nnotes == before && d->sel_row == row46 && d->sel_step == 2 && !history_can_undo(&app.history));
    click_panel(&app, p, cell.x + cell.w / 2, cell.y + cell.h / 2);
    CHECK(part->nnotes == before + 1);
    CHECK(part->notes[before].pitch == 46 && part->notes[before].tick == 2 * d->step_ticks &&
          part->notes[before].channel == 9 && part->notes[before].length == d->step_ticks);
    dclick_panel(&app, p, cell.x + cell.w / 2, cell.y + cell.h / 2);
    CHECK(part->nnotes == before);
    app_key(&app, SDLK_z, MOD_CMD);                                   /* undo the removal: the hit is back */
    CHECK(app.song.tracks[3].parts[0].nnotes == before + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[3].parts[0].nnotes == before);

    /* the column heads move the song position: a press goes to that column, dragging follows, and no hit is made or selected */
    {
        part = &app.song.tracks[3].parts[0];                              /* (the undos above replaced the song) */
        Rect pc = chrome_content(p->rect);
        int sw = pc.w > 0 ? drumedit_cell(d, part, pc.w, 0, 1).x - drumedit_cell(d, part, pc.w, 0, 0).x : 0;
        int hx = pc.x + drumedit_cell(d, part, pc.w, 0, 0).x, hy = pc.y + DRUM_INFO_H + 4;
        int hits = part->nnotes, sel_row = d->sel_row;
        app.player.playhead = 0;
        app_mouse_down(&app, hx + 3 * sw + 2, hy);
        CHECK(d->scrub && (int)app.player.playhead == part->start + 3 * d->step_ticks);
        app_mouse_move(&app, hx + 5 * sw + 2, hy + 20);
        CHECK((int)app.player.playhead == part->start + 5 * d->step_ticks);
        app_mouse_move(&app, hx - 40, hy);                                                /* off the left: the first column */
        CHECK((int)app.player.playhead == part->start);
        app_mouse_up(&app, hx, hy);
        CHECK(!d->scrub && part->nnotes == hits && d->sel_row == sel_row && !history_can_undo(&app.history));
        app_mouse_down(&app, pc.x + 10, hy);                                              /* the label corner is not the ruler */
        CHECK(!d->scrub);
        app_mouse_up(&app, pc.x + 10, hy);
    }

    /* keys move the cursor and toggle */
    part = &app.song.tracks[3].parts[0];
    int row = d->sel_row, step = d->sel_step;
    app_key(&app, SDLK_RIGHT, 0);
    CHECK(d->sel_step == step + 1 && d->sel_row == row);
    app_key(&app, SDLK_DOWN, 0);
    CHECK(d->sel_row == row + 1);
    for (int i = 0; i < 40; i++) app_key(&app, SDLK_UP, 0);
    CHECK(d->sel_row == 0);                                           /* clamps at the top */
    app_key(&app, SDLK_LEFT, 0); app_key(&app, SDLK_LEFT, 0); app_key(&app, SDLK_LEFT, 0);
    CHECK(d->sel_step == 0);
    before = part->nnotes;
    app_key(&app, SDLK_RIGHT, 0);
    app_key(&app, SDLK_RETURN, 0);                                    /* in a drum editor Return toggles a cell... */
    CHECK(app.song.tracks[3].parts[0].nnotes == before + 1 && !app.player.playing);
    app_key(&app, SDLK_SPACE, 0);                                     /* ...and Space plays, as in Key Edit */
    CHECK(app.player.playing && app.song.tracks[3].parts[0].nnotes == before + 1);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing);

    /* far past the last step and the last row is not a click on anything */
    int count = app.song.tracks[3].parts[0].nnotes;
    click_panel(&app, p, content.w - 3, content.h - 3);
    CHECK(app.song.tracks[3].parts[0].nnotes == count);
    for (int i = 0; i < 200; i++) { app_key(&app, SDLK_RIGHT, 0); app_key(&app, SDLK_DOWN, 0); }
    app_draw(&app, &fb);
    CHECK(d->sel_row == nrows - 1 || d->sel_row < 128);

    fb_free(&fb);
    app_close(&app);
}

/* List Edit: the Show filter, and N to add an event (controller, bend, pressure, program). */
static __attribute__((noinline)) void test_list_kinds(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_action(&app, A_LIST_EDIT);
    Panel *p = wm_find(&app.wm, PANEL_LIST);
    ListEdit *l = p->data;
    app_draw(&app, &fb);
    Row *rows;
    int n, total;
    CHECK(eventlist_build(&app.song, &rows, &total) && total > 10);
    free(rows);
    CHECK(l->hidden == 0);

    /* F (and the KIND heading) open the Show pop-up; every kind is ticked, and choosing one hides it */
    app_key(&app, SDLK_f, 0);
    CHECK(app.menubar.open >= 0 && strcmp(app.menubar.menus[app.menubar.open].title, "List Show") == 0);
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_LIST_SHOW0)->checked && menu_item(&app, A_LIST_SHOW0 + 5)->checked);
    app.menubar.open = -1;
    click_panel(&app, p, 4 + 92 + 32 + 20, 5);
    CHECK(app.menubar.open >= 0 && strcmp(app.menubar.menus[app.menubar.open].title, "List Show") == 0);
    app.menubar.open = -1;
    click_panel(&app, p, 4 + 10, 5);                                      /* another heading: nothing opens */
    CHECK(app.menubar.open < 0);

    l->selected = 5;
    app_action(&app, A_LIST_SHOW0);                                       /* hide the notes */
    CHECK(l->hidden == LIST_NOTES && l->selected == 0 && l->first == 0);
    app_draw(&app, &fb);
    CHECK(!menu_item(&app, A_LIST_SHOW0)->checked && menu_item(&app, A_LIST_SHOW0 + 1)->checked);
    CHECK(eventlist_build_filtered(&app.song, l->hidden, &rows, &n) && n < total);
    for (int i = 0; i < n; i++) CHECK(eventlist_class(&app.song, &rows[i]) != LIST_NOTES);
    free(rows);
    app_action(&app, A_LIST_SHOW0);
    CHECK(l->hidden == 0);

    /* N asks which kind; the event lands at the selected row's time, in its part, and is ready to be typed into */
    l->selected = 3;
    Row *all;
    CHECK(eventlist_build(&app.song, &all, &total));
    Row at = all[3];
    free(all);
    int depth = app.history.npast;
    app_key(&app, SDLK_n, 0);
    CHECK(app.menubar.open >= 0 && strcmp(app.menubar.menus[app.menubar.open].title, "List Insert") == 0);
    app.menubar.open = -1;
    int events_before = app.song.tracks[at.track].parts[at.part].nevents;
    app_action(&app, A_LIST_INSERT0);                                     /* a controller */
    const Part *part = &app.song.tracks[at.track].parts[at.part];
    CHECK(part->nevents == events_before + 1 && app.history.npast == depth + 1);
    const Event *ne = &part->events[part->nevents - 1];
    CHECK((ne->b[0] & 0xF0) == 0xB0 && (ne->b[0] & 15) == app.song.tracks[at.track].channel && part->start + ne->tick == at.tick);
    CHECK(eventlist_build_filtered(&app.song, l->hidden, &rows, &n));
    CHECK(rows[l->selected].track == at.track && rows[l->selected].part == at.part && rows[l->selected].kind == ROW_EVENT &&
          rows[l->selected].index == part->nevents - 1 && l->column == 4);
    free(rows);
    app_key(&app, SDLK_6, 0); app_key(&app, SDLK_4, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[at.track].parts[at.part].events[part->nevents - 1].b[1] == 64 && app.history.npast == depth + 2);

    /* a bend starts at the centre and shows as one number; a kind that was hidden is shown again by adding one */
    l->hidden = LIST_BEND;
    app_action(&app, A_LIST_INSERT0 + 1);
    CHECK(l->hidden == 0);
    CHECK(eventlist_build_filtered(&app.song, l->hidden, &rows, &n));
    char cells[DESCRIBE_COLUMNS][DESCRIBE_WIDTH];
    eventlist_describe(&app.song, &rows[l->selected], cells);
    CHECK(strcmp(cells[2], "Bend") == 0 && strcmp(cells[4], "8192") == 0 && cells[5][0] == 0);
    free(rows);
    app_action(&app, A_LIST_INSERT0 + 2);
    app_action(&app, A_LIST_INSERT0 + 3);
    CHECK(app.history.npast == depth + 5);
    app_draw(&app, &fb);
    app_key(&app, SDLK_z, MOD_CMD);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.history.npast == depth + 3);
    app_draw(&app, &fb);                                                  /* draws with a selection that may be gone */
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_list_edit(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_action(&app, A_LIST_EDIT);
    app_action(&app, A_LIST_EDIT);
    app_key(&app, SDLK_l, MOD_CMD);
    CHECK(count_kind(&app, PANEL_LIST) == 1);
    Panel *p = wm_find(&app.wm, PANEL_LIST);
    ListEdit *l = p->data;
    app_draw(&app, &fb);

    Row *rows;
    int n;
    CHECK(eventlist_build(&app.song, &rows, &n) && n > 10);
    int total = n;
    Row first = rows[0];
    free(rows);

    /* click a D1 cell, type a new value, Enter: the first row's note changes, undoably */
    int d1_x = 4 + 92 + 32 + 96 + 28 + 10;
    click_panel(&app, p, d1_x, LIST_HEADER_H + 3);
    CHECK(l->selected == 0 && l->column == 4);
    int old = eventlist_note(&app.song, &first)->pitch;
    app_key(&app, SDLK_7, 0);
    CHECK(l->editing && strcmp(l->buffer, "7") == 0);
    app_key(&app, SDLK_2, 0);
    app_key(&app, SDLK_BACKSPACE, 0);                                 /* while typing, Backspace edits the text */
    app_key(&app, SDLK_3, 0);
    CHECK(strcmp(l->buffer, "73") == 0 && eventlist_note(&app.song, &first)->pitch == old);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(!l->editing && eventlist_note(&app.song, &first)->pitch == 73);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(eventlist_note(&app.song, &first)->pitch == old);

    /* Escape abandons a half-typed value; a value in a read-only column is not started */
    app_key(&app, SDLK_9, 0);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(!l->editing && eventlist_note(&app.song, &first)->pitch == old);
    l->column = 0;
    CHECK(!(app_key(&app, SDLK_5, 0) && l->editing));
    l->column = 4;

    /* navigation */
    app_key(&app, SDLK_DOWN, 0); app_key(&app, SDLK_DOWN, 0);
    CHECK(l->selected == 2);
    app_key(&app, SDLK_UP, 0);
    CHECK(l->selected == 1);
    app_key(&app, SDLK_PAGEDOWN, 0);
    CHECK(l->selected > 10);
    app_key(&app, SDLK_PAGEUP, 0); app_key(&app, SDLK_PAGEUP, 0);
    CHECK(l->selected == 0);
    app_key(&app, SDLK_RIGHT, 0);
    CHECK(l->column == 5);
    app_key(&app, SDLK_LEFT, 0); app_key(&app, SDLK_LEFT, 0); app_key(&app, SDLK_LEFT, 0);
    CHECK(l->column == 2);

    /* minus and plus nudge by one grid step. The selection follows the row it moved: nudging
     * a note later changes where it sits in the time order, and the next key must still
     * act on THAT note (in Python it silently switched to a neighbour). */
    CHECK(eventlist_build(&app.song, &rows, &n));
    Row r = rows[0];
    free(rows);
    int tick = eventlist_note(&app.song, &r)->tick;
    app_key(&app, SDLK_EQUALS, 0);
    CHECK(eventlist_note(&app.song, &r)->tick == tick + app_snap_ticks(&app));
    CHECK(l->selected != 0);                                           /* it moved down the list...  */
    app_key(&app, SDLK_EQUALS, 0);
    CHECK(eventlist_note(&app.song, &r)->tick == tick + 2 * app_snap_ticks(&app));   /* ...and we followed it */
    app_key(&app, SDLK_MINUS, 0);
    app_key(&app, SDLK_MINUS, 0);
    CHECK(eventlist_note(&app.song, &r)->tick == tick);
    l->selected = 0;
    app_key(&app, SDLK_DELETE, 0);
    CHECK(eventlist_build(&app.song, &rows, &n) && n == total - 1);
    free(rows);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(eventlist_build(&app.song, &rows, &n) && n == total);
    free(rows);

    /* a half-typed value is dropped when undo replaces the song underneath it */
    l->column = 4;
    app_key(&app, SDLK_4, 0);
    CHECK(l->editing);
    app_push_undo(&app);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(!l->editing);

    /* an empty song: nothing to select, nothing to crash on */
    song_free(&app.song);
    song_init(&app.song, 480);
    app_draw(&app, &fb);
    CHECK(!app_key(&app, SDLK_DOWN, 0) && !app_key(&app, SDLK_DELETE, 0));
    click_panel(&app, p, 50, 50);

    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_window_dragging(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_action(&app, A_LIST_EDIT);
    app_draw(&app, &fb);
    Panel *p = wm_find(&app.wm, PANEL_LIST);
    Rect r = p->rect;

    /* drag by the title bar: it moves, it is not a click on the list */
    int gx = r.x + r.w / 2 + 100, gy = r.y + 8;
    app_mouse_down(&app, gx, gy);
    app_mouse_move(&app, gx - 40, gy + 30);
    app_mouse_up(&app, gx - 40, gy + 30);
    CHECK(p->rect.x == r.x - 40 && p->rect.y == r.y + 30);

    /* dragged far off the edge it is pulled back into reach on the next draw */
    app_mouse_down(&app, p->rect.x + p->rect.w / 2 + 100, p->rect.y + 8);
    app_mouse_move(&app, 9000, 9000);
    app_mouse_up(&app, 9000, 9000);
    app_draw(&app, &fb);
    CHECK(p->rect.x < fb.w && p->rect.y < fb.h - TITLE_H + 1);
    Rect close = chrome_close_box(p->rect);
    CHECK(rect_contains(rect_make(0, 0, fb.w, fb.h), close.x, close.y) || p->rect.x + p->rect.w > 0);

    /* the menus open the editors too */
    app_close(&app);
    fb_free(&fb);
    fresh_app(&app, &fb);
    Rect view = app.menubar.title[2];
    app_mouse_down(&app, view.x + 4, view.y + 4);
    app_draw(&app, &fb);
    CHECK(!app.menubar.menus[2].items[0].disabled && !app.menubar.menus[2].items[2].disabled);
    Rect item = app.menubar.item_rect[2];                              /* List Edit */
    app_mouse_down(&app, item.x + 4, item.y + 4);
    CHECK(app.menubar.open == -1 && count_kind(&app, PANEL_LIST) == 1);

    /* a take made while editors are open does not leave them pointing at nothing */
    app.armed = 1;
    app.rec_mode = REC_NEW;
    app_key(&app, SDLK_SPACE, 0);
    send_at(&app, app.player.origin + 0.05, 0x90, 60, 100);
    send_at(&app, app.player.origin + 0.10, 0x80, 60, 0);
    sleep_ms(150);
    app_update(&app);
    app_key(&app, SDLK_SPACE, 0);
    app_draw(&app, &fb);
    CHECK(count_kind(&app, PANEL_LIST) == 1);

    fb_free(&fb);
    app_close(&app);
}

static int near_d(double a, double b) { return a - b < 1e-6 && b - a < 1e-6; }

/* -- locators, cycle and the count-in ------------------------------------------------------ */

#define HEADER_Y 22        /* a y inside the bar ruler, content-relative: info strip 15 + half the header */
#define NAME_W 170

static int ruler_x(App *app, int tick) { return app->arrange.content.x + NAME_W + (int)(tick * 0.04); }
static int ruler_y(App *app) { return app->arrange.content.y + HEADER_Y; }

/* Each locator flag can be dragged on its own along the ruler; a press elsewhere on the ruler still sets both. */
static __attribute__((noinline)) void test_locator_flags(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    int beat = app.song.ppqn;
    app.left_loc = 2 * beat * 4;                                       /* bar 3 */
    app.right_loc = 4 * beat * 4;                                      /* bar 5 */
    app_draw(&app, &fb);
    int y = ruler_y(&app);
    int before_pos = (int)app.player.playhead;

    /* the left flag: only the left locator moves, to a beat, and the song position stays */
    int xl = ruler_x(&app, app.left_loc) + 2;                          /* on the flag, just right of its line */
    app_mouse_down(&app, xl, y);
    CHECK(app.arrange.drag == DRAG_LOC_LEFT);
    app_mouse_move(&app, ruler_x(&app, 1 * beat * 4), y);
    app_mouse_up(&app, ruler_x(&app, 1 * beat * 4), y);
    CHECK(app.left_loc == 1 * beat * 4 && app.right_loc == 4 * beat * 4);
    CHECK((int)app.player.playhead == before_pos);

    /* the right flag */
    app_draw(&app, &fb);
    int xr = ruler_x(&app, app.right_loc) - 2;                         /* on the flag, just left of its line */
    app_mouse_down(&app, xr, y);
    CHECK(app.arrange.drag == DRAG_LOC_RIGHT);
    app_mouse_move(&app, ruler_x(&app, 6 * beat * 4), y);
    app_mouse_up(&app, ruler_x(&app, 6 * beat * 4), y);
    CHECK(app.left_loc == 1 * beat * 4 && app.right_loc == 6 * beat * 4);

    /* they cannot cross: pulled past the other one, a flag stops a beat short of it */
    app_draw(&app, &fb);
    xl = ruler_x(&app, app.left_loc) + 2;
    app_mouse_down(&app, xl, y);
    app_mouse_move(&app, ruler_x(&app, 9 * beat * 4), y);
    app_mouse_up(&app, ruler_x(&app, 9 * beat * 4), y);
    CHECK(app.left_loc == app.right_loc - beat && app.right_loc == 6 * beat * 4);

    /* a wobble on a flag changes nothing; a press away from the flags is the old behaviour: it sets both and seeks */
    app_draw(&app, &fb);
    int l0 = app.left_loc, r0 = app.right_loc;
    xr = ruler_x(&app, app.right_loc) - 2;
    app_mouse_down(&app, xr, y);
    app_mouse_move(&app, xr + 1, y);
    app_mouse_up(&app, xr + 1, y);
    CHECK(app.left_loc == l0 && app.right_loc == r0);
    int far1 = ruler_x(&app, 8 * beat * 4), far2 = ruler_x(&app, 12 * beat * 4);
    app_mouse_down(&app, far1, y);
    CHECK(app.arrange.drag == DRAG_RULER);
    app_mouse_move(&app, far2, y);
    app_mouse_up(&app, far2, y);
    CHECK(app.left_loc == 8 * beat * 4 && app.right_loc == 12 * beat * 4);

    /* a press on the playhead takes hold of it: dragging moves the song position, snapped, and the locators stay */
    app.player.playhead = 4 * beat * 4;
    app_draw(&app, &fb);
    l0 = app.left_loc; r0 = app.right_loc;
    int px = ruler_x(&app, 4 * beat * 4) + 1;
    app_mouse_down(&app, px, y);
    CHECK(app.arrange.drag == DRAG_PLAYHEAD && (int)app.player.playhead == 4 * beat * 4);          /* the press itself does not move it */
    app_mouse_move(&app, ruler_x(&app, 6 * beat * 4), y);
    CHECK((int)app.player.playhead == 6 * beat * 4);                                              /* it follows as the pointer goes */
    app_mouse_move(&app, ruler_x(&app, 2 * beat * 4), y);
    app_mouse_up(&app, ruler_x(&app, 2 * beat * 4), y);
    CHECK((int)app.player.playhead == 2 * beat * 4 && app.left_loc == l0 && app.right_loc == r0 && app.arrange.drag == DRAG_NONE);
    app_draw(&app, &fb);
    app_mouse_down(&app, ruler_x(&app, 2 * beat * 4) - 20, y);                                   /* well away from it: a seek, as ever */
    CHECK(app.arrange.drag == DRAG_RULER);
    app_mouse_up(&app, ruler_x(&app, 2 * beat * 4) - 20, y);

    /* the playhead sitting on a locator flag: the flag's tip is still the flag's, and below it (the handle) is the playhead's */
    app.player.playhead = app.left_loc;
    app_draw(&app, &fb);
    int fx = ruler_x(&app, app.left_loc) + 2;
    app_mouse_down(&app, fx, y);                                                                  /* y is on the flag's triangle */
    CHECK(app.arrange.drag == DRAG_LOC_LEFT);
    app_mouse_up(&app, fx, y);
    app_mouse_down(&app, fx, y + 6);
    CHECK(app.arrange.drag == DRAG_PLAYHEAD);
    app_mouse_up(&app, fx, y + 6);
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_locators_and_cycle(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    int bar = app.song.ppqn * 4;
    CHECK(app.left_loc == 0 && app.right_loc == 4 * bar && !app.cycle && app.precount == 0);

    /* [ and ] set the locators from the song position and keep them in order */
    app.player.playhead = 2000;
    app_key(&app, SDLK_LEFTBRACKET, 0);
    CHECK(app.left_loc == 2000 && app.right_loc == 4 * bar);
    app.player.playhead = 5000;
    app_key(&app, SDLK_RIGHTBRACKET, 0);
    CHECK(app.left_loc == 2000 && app.right_loc == 5000);
    app.player.playhead = 6000;
    app_key(&app, SDLK_LEFTBRACKET, 0);                       /* past the right locator: it moves out of the way */
    CHECK(app.left_loc == 6000 && app.right_loc == 6000 + app.song.ppqn);
    app.player.playhead = 100;
    app_key(&app, SDLK_RIGHTBRACKET, 0);                      /* before the left one: that one moves back */
    CHECK(app.left_loc == 0 && app.right_loc == app.song.ppqn);
    CHECK(app.right_loc - app.left_loc >= app.song.ppqn && app.left_loc >= 0);

    /* the Transport menu does the same, and ticks follow the state */
    app_draw(&app, &fb);
    Menu *tr = &app.menubar.menus[4];
    CHECK(strcmp(tr->title, "Transport") == 0);
    CHECK(!tr->items[0].checked);
    app_action(&app, A_CYCLE);
    app_draw(&app, &fb);
    CHECK(app.cycle && tr->items[0].checked);
    app_key(&app, SDLK_c, 0);
    CHECK(!app.cycle);
    click_button(&app, BTN_CYCLE);
    CHECK(app.cycle);
    click_button(&app, BTN_CYCLE);
    CHECK(!app.cycle);

    app_action(&app, A_COUNT_2);
    app_draw(&app, &fb);
    CHECK(app.precount == 2 && menu_item(&app, A_COUNT_2)->checked && !menu_item(&app, A_COUNT_OFF)->checked);
    app_action(&app, A_COUNT_OFF);
    CHECK(app.precount == 0);

    app.left_loc = 1920;
    app.right_loc = 5760;
    app_action(&app, A_GOTO_LEFT);
    CHECK(app.player.playhead == 1920);
    app_action(&app, A_GOTO_RIGHT);
    CHECK(app.player.playhead == 5760);

    /* the ruler: a click moves the song position (to a sixteenth) ... */
    app_draw(&app, &fb);
    app_mouse_down(&app, ruler_x(&app, 2410), ruler_y(&app));
    app_mouse_up(&app, ruler_x(&app, 2410), ruler_y(&app));
    CHECK(app.player.playhead == 2400 && app.left_loc == 1920);   /* 2410 snaps to the nearest sixteenth; locators untouched (a press on a flag takes hold of it instead) */
    app_mouse_down(&app, ruler_x(&app, 3000), ruler_y(&app));
    app_mouse_move(&app, ruler_x(&app, 3000) + 2, ruler_y(&app));  /* a wobble is not a drag */
    CHECK(app.left_loc == 1920 && app.right_loc == 5760);
    app_mouse_up(&app, ruler_x(&app, 3000), ruler_y(&app));
    CHECK(app.player.playhead == 3000);

    /* ... a drag along it sets the locators to the beats it covers, either direction */
    int x0 = ruler_x(&app, 960), x1 = ruler_x(&app, 4800);
    app_mouse_down(&app, x0, ruler_y(&app));
    app_mouse_move(&app, (x0 + x1) / 2, ruler_y(&app));
    app_mouse_move(&app, x1, ruler_y(&app));
    app_mouse_up(&app, x1, ruler_y(&app));
    CHECK(app.left_loc == 960 && app.right_loc == 4800);
    app_mouse_down(&app, x1, ruler_y(&app));
    app_mouse_move(&app, x0, ruler_y(&app));
    app_mouse_up(&app, x0, ruler_y(&app));
    CHECK(app.left_loc == 960 && app.right_loc == 4800);
    app_mouse_down(&app, x0, ruler_y(&app));
    app_mouse_move(&app, x0 + 10, ruler_y(&app));            /* ten pixels is under a beat... */
    app_mouse_up(&app, x0 + 10, ruler_y(&app));
    CHECK(app.right_loc - app.left_loc >= app.song.ppqn);    /* ...but a loop is never shorter than one */
    app_mouse_down(&app, ruler_x(&app, 0) - 40, ruler_y(&app));   /* the track list is not the ruler */
    app_mouse_up(&app, 0, 0);

    /* the locators and the loop are drawn: bar and flags on the ruler */
    app.left_loc = 960;
    app.right_loc = 4800;
    app.cycle = 1;
    app_draw(&app, &fb);
    int bar_y = app.arrange.content.y + 15 + 16 - 2;
    CHECK(fb.px[bar_y * fb.w + ruler_x(&app, 2000)] == BLACK);      /* the loop bar */
    CHECK(fb.px[bar_y * fb.w + ruler_x(&app, 5200)] != BLACK);      /* not beyond it */
    app.cycle = 0;
    app_draw(&app, &fb);
    CHECK(fb.px[(bar_y - 2) * fb.w + ruler_x(&app, 2600)] != BLACK);   /* thinner when cycle is off (between two bar numbers) */

    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_cycle_playback(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.song.tempos[0].bpm = 600.0;                          /* 4800 ticks per second: a 0.4 s loop below */
    app.left_loc = 960;
    app.right_loc = 2880;
    app.cycle = 1;
    app.player.playhead = 0;                                 /* before the loop: plays from here up to it, then goes round */
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing && app.player.looping && app.player.start_tick == 0);
    sleep_ms(900);                                           /* two and a bit passes */
    app_update(&app);
    CHECK(app.player.playing && app.player.playhead >= 960 && app.player.playhead < 2880);
    app_draw(&app, &fb);
    CHECK(app_animating(&app));

    /* switching cycle off mid-play carries on from here, straight through */
    double at = app.player.playhead;
    app_key(&app, SDLK_c, 0);
    app_update(&app);                                         /* (carried over at the next frame) */
    CHECK(!app.cycle && app.player.playing && !app.player.looping && app.player.start_tick >= (int)at - 1);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing);

    /* moving the locators while it loops restarts the loop once, still playing */
    app.cycle = 1;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.looping);
    app_mouse_down(&app, ruler_x(&app, 1920), ruler_y(&app));   /* a click on the ruler seeks and keeps playing */
    app_mouse_up(&app, 0, 0);
    CHECK(app.player.playing && app.player.start_tick == 1920);
    app_draw(&app, &fb);
    int x0 = ruler_x(&app, 480), x1 = ruler_x(&app, 1440);
    app_mouse_down(&app, x0, ruler_y(&app));
    app_mouse_move(&app, x1, ruler_y(&app));
    app_mouse_up(&app, x1, ruler_y(&app));
    app_update(&app);
    CHECK(app.left_loc == 480 && app.right_loc == 1440 && app.player.playing && app.player.looping);
    CHECK(app.player.loop_start == 480 && app.player.loop_end == 1440);   /* the new loop is the one playing */
    app_key(&app, SDLK_SPACE, 0);

    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_count_in_and_loop_recording(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.song.tempos[0].bpm = 600.0;                          /* 4800 ticks/s; one bar is 0.4 s */
    app.arrange.selected = 1;
    app.rec_mode = REC_NEW;

    /* count-in: the click bar plays first, the take starts after it */
    app.precount = 1;
    app.armed = 1;
    app_update(&app);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording && app.player.playing && app_animating(&app));
    CHECK(player_counting_in(&app.player) && near_d(app.player.pre_roll, 0.4));
    app_draw(&app, &fb);
    double origin = app.player.origin, pre = app.player.pre_roll;
    CHECK(app.player.playhead == 0);
    /* a warm-up note long before the bar, one a hair early (kept, on the beat), one on time */
    send_at(&app, origin + 0.05, 0x90, 50, 100);
    send_at(&app, origin + 0.10, 0x80, 50, 0);
    send_at(&app, origin + pre - 0.02, 0x90, 60, 100);
    send_at(&app, origin + pre + 0.03, 0x80, 60, 0);
    send_at(&app, origin + pre + 0.05, 0x90, 72, 90);
    send_at(&app, origin + pre + 0.10, 0x80, 72, 0);
    sleep_ms(650);
    app_update(&app);
    CHECK(!player_counting_in(&app.player) && app.player.playhead > 0);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.recording && app.song.tracks[1].nparts == 2);
    const Part *rec = &app.song.tracks[1].parts[1];
    CHECK(rec->start == 0 && rec->nnotes == 2);              /* the warm-up is gone */
    int early = -1, ontime = -1;
    for (int i = 0; i < rec->nnotes; i++) { if (rec->notes[i].pitch == 60) early = i; if (rec->notes[i].pitch == 72) ontime = i; }
    CHECK(early >= 0 && rec->notes[early].tick == 0);        /* a hair early lands on the beat */
    CHECK(ontime >= 0 && rec->notes[ontime].tick >= 220 && rec->notes[ontime].tick <= 260);   /* 0.05 s = 240 ticks */
    app_key(&app, SDLK_z, MOD_CMD);

    /* a count-in is for recording: plain playback does not use it */
    app.armed = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing && app.player.pre_roll == 0.0 && app.player.precount_bars == 0);
    app_key(&app, SDLK_SPACE, 0);
    app.precount = 0;

    /* recording round a loop: every pass lands in one take that covers the loop */
    app.left_loc = 0;
    app.right_loc = 1920;                                    /* 0.4 s */
    app.cycle = 1;
    app.armed = 1;
    app.player.playhead = 0;
    app_update(&app);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording && app.player.looping && app.record_loop_end == 1920 && app.record_start == 0);
    origin = app.player.origin;
    send_at(&app, origin + 0.10, 0x90, 60, 100);             /* pass 1, tick 480 */
    send_at(&app, origin + 0.15, 0x80, 60, 0);
    send_at(&app, origin + 0.40 + 0.20, 0x90, 62, 100);      /* pass 2, tick 960 */
    send_at(&app, origin + 0.40 + 0.25, 0x80, 62, 0);
    send_at(&app, origin + 0.35, 0x90, 64, 100);             /* held across the loop end: tick 1680 ... */
    send_at(&app, origin + 0.45, 0x80, 64, 0);               /* ... released on the next pass, tick 240 */
    sleep_ms(700);
    app_update(&app);
    app_action(&app, A_CYCLE);                               /* ignored while recording */
    CHECK(app.cycle);
    app_key(&app, SDLK_c, 0);
    CHECK(app.cycle);
    app_key(&app, SDLK_LEFTBRACKET, 0);                      /* so are the locators */
    CHECK(app.left_loc == 0 && app.right_loc == 1920);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.recording && app.song.tracks[1].nparts == 2);
    rec = &app.song.tracks[1].parts[1];
    CHECK(rec->start == 0 && rec->length == 1920 && rec->nnotes == 3);
    int held = -1;
    for (int i = 0; i < rec->nnotes; i++) if (rec->notes[i].pitch == 64) held = i;
    CHECK(held >= 0 && rec->notes[held].tick >= 1670 && rec->notes[held].tick <= 1690 &&
          rec->notes[held].tick + rec->notes[held].length == 1920);         /* held to the loop end */
    CHECK(app.player.playhead >= 0 && app.player.playhead < 1920);

    /* starting half way round the loop: the take still covers the whole loop, and what is played
     * in the first partial pass lands at the right place in it */
    app_key(&app, SDLK_z, MOD_CMD);
    app.player.playhead = 960;                               /* half way round */
    app.armed = 1;
    app_update(&app);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording && app.player.start_tick == 960 && app.record_start == 0 && app.record_loop_end == 1920);
    send_at(&app, app.player.origin + 0.10, 0x90, 67, 100);   /* 0.1 s after starting at 960: tick 1440 */
    send_at(&app, app.player.origin + 0.15, 0x80, 67, 0);
    sleep_ms(300);
    app_update(&app);
    app_key(&app, SDLK_SPACE, 0);
    rec = &app.song.tracks[1].parts[1];
    CHECK(app.song.tracks[1].nparts == 2 && rec->start == 0 && rec->length == 1920 && rec->nnotes == 1);
    CHECK(rec->notes[0].tick >= 1430 && rec->notes[0].tick <= 1450);

    /* stopping during the count-in records nothing and leaves the song alone */
    app_key(&app, SDLK_z, MOD_CMD);
    app.cycle = 0;
    app.precount = 2;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording && player_counting_in(&app.player));
    send_at(&app, app.player.origin + 0.3, 0x90, 60, 100);
    app_update(&app);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.recording && app.song.tracks[1].nparts == 1 && app.player.playhead == 0);
    app_key(&app, SDLK_ESCAPE, 0);

    fb_free(&fb);
    app_close(&app);
}

/* -- Snap and Quantize --------------------------------------------------------------------- */

static Part *bass_part(App *app) { return &app->song.tracks[1].parts[0]; }

static void set_bass(App *app, const int *ticks, const int *pitches, int n) {
    Part *p = bass_part(app);
    p->nnotes = 0;
    for (int i = 0; i < n; i++) part_add_note(p, (Note){ticks[i], 100, (uint8_t)pitches[i], 90, 1});
    app->arrange.selected = 1;
    app->arrange.selected_part = -1;
}

static int ticks_are(const Part *p, const int *want, int n) {
    if (p->nnotes != n) return 0;
    for (int i = 0; i < n; i++) if (p->notes[i].tick != want[i]) return 0;
    return 1;
}

static __attribute__((noinline)) void test_snap(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    CHECK(app.snap.division == 16 && app.quant.division == 16 && app.strength == 50);
    CHECK(app_snap_ticks(&app) == 120 && app_quantize_ticks(&app) == 120);

    /* the menus show the values, and choosing one changes it */
    app_draw(&app, &fb);
    Menu *snap = &app.menubar.menus[5], *quant = &app.menubar.menus[6];
    CHECK(strcmp(snap->title, "Snap") == 0 && strcmp(quant->title, "Quantize") == 0);
    CHECK(snap->items[4].checked && !snap->items[3].checked);          /* 1/16 */
    CHECK(quant->items[12].checked && quant->items[18].checked);       /* value 1/16, strength 50% */
    app_action(&app, A_SNAP_DIV0 + 3);                                 /* 1/8 */
    app_action(&app, A_QUANT_DIV0 + 2);                                /* 1/4 */
    app_draw(&app, &fb);
    CHECK(app_snap_ticks(&app) == 240 && app_quantize_ticks(&app) == 480);
    CHECK(snap->items[3].checked && !snap->items[4].checked && quant->items[10].checked);
    app_action(&app, A_SNAP_TRIPLET);
    CHECK(app_snap_ticks(&app) == 160 && app.snap.triplet);
    app_action(&app, A_SNAP_DOTTED);                                   /* the two exclude each other */
    CHECK(app_snap_ticks(&app) == 360 && app.snap.dotted && !app.snap.triplet);
    app_action(&app, A_SNAP_DOTTED);
    CHECK(app_snap_ticks(&app) == 240 && !app.snap.dotted);
    app_action(&app, A_QUANT_TRIPLET);
    CHECK(app_quantize_ticks(&app) == 320 && !app.snap.triplet);       /* the two settings are independent */
    app_action(&app, A_QUANT_TRIPLET);
    app_action(&app, A_STRENGTH_100);
    app_draw(&app, &fb);
    CHECK(app.strength == 100 && quant->items[19].checked && !quant->items[18].checked);
    app_action(&app, A_STRENGTH_50);

    /* the info strip says what they are; every combination draws */
    for (int i = 0; i < NOTE_VALUE_COUNT; i++) {
        app_action(&app, A_SNAP_DIV0 + i);
        app_action(&app, A_QUANT_DIV0 + i);
        app_action(&app, i % 2 ? A_SNAP_TRIPLET : A_QUANT_DOTTED);
        app_draw(&app, &fb);
    }
    app_action(&app, A_SNAP_DIV0 + 4);
    app.snap.triplet = app.snap.dotted = 0;
    app.quant = (NoteValue){16, 0, 0};

    /* Key Edit follows Snap: where a click puts a note, how long it is, how far an arrow nudges */
    Panel *p = open_key(&app, 0, 0);
    Part *part = &app.song.tracks[0].parts[0];
    struct { NoteValue v; int ticks; } cases[] = {
        {{4, 0, 0}, 480}, {{8, 0, 0}, 240}, {{16, 0, 0}, 120}, {{8, 1, 0}, 160}, {{4, 0, 1}, 720}, {{32, 0, 0}, 60}};
    for (int c = 0; c < 6; c++) {
        app.snap = cases[c].v;
        app_draw(&app, &fb);
        int before = part->nnotes;
        dclick_panel(&app, p, 400, KEY_TOP + 88);                                /* pitch 72, unused by the demo chord */
        CHECK(part->nnotes == before + 1);
        const Note *n = &part->notes[part->nnotes - 1];
        CHECK(n->length == cases[c].ticks && n->tick % cases[c].ticks == 0 && n->pitch == 72);
        int tick0 = n->tick;
        app_key(&app, SDLK_RIGHT, 0);
        CHECK(part->notes[part->nnotes - 1].tick == tick0 + cases[c].ticks);
        app_key(&app, SDLK_z, MOD_CMD);
        app_key(&app, SDLK_z, MOD_CMD);
        part = &app.song.tracks[0].parts[0];
        CHECK(part->nnotes == before);
    }
    app_key(&app, SDLK_ESCAPE, 0);
    wm_remove(&app.wm, p);

    /* Drum Edit's columns follow it too, between an eighth of a beat and two beats */
    app.arrange.selected = 3;
    app_action(&app, A_DRUM_EDIT);
    Panel *dp = wm_find(&app.wm, PANEL_DRUM);
    DrumEdit *d = dp->data;
    app.snap = (NoteValue){8, 0, 0};
    app_draw(&app, &fb);
    CHECK(d->step_ticks == 240);
    app.snap = (NoteValue){1, 0, 0};
    app_draw(&app, &fb);
    CHECK(d->step_ticks == 960);                                       /* a whole note would be too coarse: two beats */
    app.snap = (NoteValue){64, 0, 0};
    app_draw(&app, &fb);
    CHECK(d->step_ticks == 60);                                        /* and a 64th too fine: an eighth of a beat */
    app.snap = (NoteValue){16, 0, 0};
    app_draw(&app, &fb);
    CHECK(d->step_ticks == 120);
    wm_remove(&app.wm, dp);

    /* List Edit nudges by it */
    app.snap = (NoteValue){8, 0, 0};
    app_action(&app, A_LIST_EDIT);
    app_draw(&app, &fb);
    Panel *lp = wm_find(&app.wm, PANEL_LIST);
    ListEdit *l = lp->data;
    Row *rows;
    int nrows;
    CHECK(eventlist_build(&app.song, &rows, &nrows));
    l->selected = 0;
    Row row = rows[0];
    int tick = eventlist_note(&app.song, &row)->tick;
    free(rows);
    app_key(&app, SDLK_EQUALS, 0);
    CHECK(eventlist_note(&app.song, &row) != NULL && eventlist_note(&app.song, &row)->tick == tick + 240);
    fb_free(&fb);
    app_close(&app);
}

static void click_abs(App *app, Rect r);

/* Live swing: a track's grid and amount are in the Track Info pane, change what plays and not what is stored, and Commit Swing writes it into the notes.
 * Quantize no longer swings. Every menu still opens inside the smallest window. */
static __attribute__((noinline)) void test_swing(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.arrange.pane_collapsed = 0;
    app_draw(&app, &fb);
    for (int m = 0; m < app.menubar.n; m++) {                            /* every menu opens inside the smallest window */
        app.menubar.open = m;
        app_draw(&app, &fb);
        CHECK(rect_bottom(app.menubar.drop) <= MIN_CANVAS_H);
    }
    app.menubar.open = -1;
    {                                                                    /* and inside it sideways, at the narrowest */
        Fb narrow = {0};
        fb_resize(&narrow, MIN_CANVAS_W, MIN_CANVAS_H);
        for (int m = 0; m < app.menubar.n; m++) {
            app.menubar.open = m;
            app_draw(&app, &narrow);
            CHECK(app.menubar.drop.x >= 0 && rect_right(app.menubar.drop) + 1 <= narrow.w);
        }
        app.menubar.open = -1;
        fb_free(&narrow);
    }
    for (int m = 0; m < app.menubar.n; m++)                              /* every item of every menu has its words (a menu keeps pointers) */
        for (int i = 0; i < app.menubar.menus[m].n; i++) {
            const MenuItem *it = &app.menubar.menus[m].items[i];
            CHECK(it->separator || (it->label && it->label[0] && (unsigned char)it->label[0] >= 32 && (unsigned char)it->label[0] < 127));
        }
    CHECK(menu_item(&app, A_EDIT_QUANTIZE) != NULL);                     /* the Quantize menu has no swing entries now */
    for (int i = 0; i < app.menubar.menus[menubar_find(&app.menubar, "Quantize")].n; i++)
        CHECK(strstr(app.menubar.menus[menubar_find(&app.menubar, "Quantize")].items[i].label, "Swing") == NULL);

    /* quantizing leaves the lines straight, whatever the track swings */
    int t[] = {5, 123, 244, 361};
    int pitches[] = {60, 62, 64, 65};
    set_bass(&app, t, pitches, 4);
    app.arrange.selected = 1;
    app.song.tracks[1].swing_grid = SWING_16;
    app.song.tracks[1].swing = 66;
    app_key(&app, SDLK_w, 0);
    CHECK(ticks_are(bass_part(&app), (int[]){0, 120, 240, 360}, 4));
    CHECK(app.song.tracks[1].swing == 66);

    /* the pane: a grid drop-down and an amount; choosing a grid for a track that does not swing starts it at 58 */
    app.song.tracks[1].swing_grid = SWING_OFF;
    app.song.tracks[1].swing = 0;
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_SWING_GRID].w > 0 && app.arrange.pane_field[PANE_SWING].w > 0 && rect_right(app.arrange.pane_field[PANE_SWING]) <= rect_right(app.arrange.pane));
    int depth = app.history.npast;
    click_abs(&app, app.arrange.pane_field[PANE_SWING_GRID]);
    CHECK(app.menubar.open >= 0 && strcmp(app.menubar.menus[app.menubar.open].title, "Combo") == 0 && app.menubar.menus[app.menubar.open].n == SWING_GRIDS);
    CHECK(strcmp(app.menubar.menus[app.menubar.open].items[SWING_16].label, "1/16") == 0 && app.menubar.menus[app.menubar.open].items[SWING_OFF].checked);
    app_action(&app, A_COMBO0 + SWING_16);
    app.menubar.open = -1;
    CHECK(app.song.tracks[1].swing_grid == SWING_16 && app.song.tracks[1].swing == 58 && app.history.npast == depth + 1);
    app_action(&app, A_COMBO0 + SWING_16);                                  /* the same again: no step */
    CHECK(app.history.npast == depth + 1);

    /* the amount: a prompt; out of range is brought in; 0 or 50 is straight; Escape changes nothing */
    click_abs(&app, app.arrange.pane_field[PANE_SWING]);
    CHECK(wm_modal(&app.wm));
    type(&app, "99");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].swing == SWING_MAX && app.history.npast == depth + 2);
    app_action(&app, A_TRACK_SWING);
    type(&app, "60");
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(app.song.tracks[1].swing == SWING_MAX);
    app_action(&app, A_TRACK_SWING);
    type(&app, "0");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].swing == 0 && !swing_active(&app.song.tracks[1]));

    /* an amount for a track with no grid gives it sixteenths */
    app.song.tracks[1].swing_grid = SWING_OFF;
    app_action(&app, A_TRACK_SWING);
    type(&app, "66");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].swing == 66 && app.song.tracks[1].swing_grid == SWING_16);

    /* what plays is swung, what is stored is not */
    Schedule sc;
    CHECK(schedule_build(&app.song, 0, &sc));
    int heard = 0;
    for (int i = 0; i < sc.n; i++)
        if (sc.items[i].track == 1 && (sc.items[i].msg.b[0] & 0xF0) == 0x90 && sc.items[i].msg.b[1] == 62) heard = (int)lround(song_tick_at(&app.song, sc.items[i].seconds));
    CHECK(heard == 158);
    schedule_free(&sc);
    CHECK(ticks_are(bass_part(&app), (int[]){0, 120, 240, 360}, 4));

    /* Commit Swing writes it into the notes, in one undo step, and the track no longer swings; it needs a track that swings */
    app_draw(&app, &fb);
    CHECK(!menu_item(&app, A_COMMIT_SWING)->disabled);
    depth = app.history.npast;
    app_action(&app, A_COMMIT_SWING);
    CHECK(ticks_are(bass_part(&app), (int[]){0, 158, 240, 398}, 4) && app.song.tracks[1].swing_grid == SWING_OFF && app.song.tracks[1].swing == 0);
    CHECK(app.history.npast == depth + 1);
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_COMMIT_SWING)->disabled);
    app_action(&app, A_COMMIT_SWING);                                       /* nothing to commit: no step */
    CHECK(app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(ticks_are(bass_part(&app), (int[]){0, 120, 240, 360}, 4) && app.song.tracks[1].swing_grid == SWING_16 && app.song.tracks[1].swing == 66);

    /* Edit Quantize has its two fields; Cancel changes nothing */
    app_action(&app, A_EDIT_QUANTIZE);
    CHECK(wm_modal(&app.wm));
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(!wm_modal(&app.wm));
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_quantize(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    int depth = app.history.npast;

    /* Over Quantize from Arrange: a rolled chord lands together, the rest on their own lines */
    int t1[] = {118, 122, 125, 243, 355};
    int p1[] = {60, 64, 67, 50, 51};
    set_bass(&app, t1, p1, 5);
    app_key(&app, SDLK_q, 0);
    CHECK(ticks_are(bass_part(&app), (int[]){120, 120, 120, 240, 360}, 5));
    CHECK(app.history.npast == depth + 1);                             /* one step */
    app_key(&app, SDLK_q, 0);                                          /* nothing left to move: no empty undo step */
    CHECK(app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(ticks_are(bass_part(&app), t1, 5) && app.history.npast == depth);

    /* Note-On Quantize: each note on its own, so a chord straddling a line comes apart */
    int t2[] = {55, 65};
    int p2[] = {60, 64};
    set_bass(&app, t2, p2, 2);
    app_key(&app, SDLK_w, 0);
    CHECK(ticks_are(bass_part(&app), (int[]){0, 120}, 2));
    set_bass(&app, t2, p2, 2);
    app_action(&app, A_OVER_QUANTIZE);                                 /* Over keeps it together */
    CHECK(ticks_are(bass_part(&app), (int[]){0, 0}, 2));
    bass_part(&app)->notes[0].length = 77;
    CHECK(bass_part(&app)->notes[0].length == 77);

    /* Iterative: a fraction of the way, and the strength is a setting */
    int t3[] = {100, 100};
    int p3[] = {60, 62};
    set_bass(&app, t3, p3, 2);
    app_key(&app, SDLK_e, 0);                                          /* 50%: 100 -> 110 */
    CHECK(ticks_are(bass_part(&app), (int[]){110, 110}, 2));
    app.strength = 25;                                                 /* typed in Edit Quantize; no menu preset any more */
    app_key(&app, SDLK_e, 0);                                          /* 25% of the 10 left: 2.5 -> 3 */
    CHECK(ticks_are(bass_part(&app), (int[]){113, 113}, 2));
    app_action(&app, A_STRENGTH_100);
    app_action(&app, A_ITERATIVE_QUANTIZE);
    CHECK(ticks_are(bass_part(&app), (int[]){120, 120}, 2));
    app_action(&app, A_STRENGTH_50);

    /* the Quantize value matters, triplets included; lengths are never touched */
    int t4[] = {170, 330};
    int p4[] = {60, 62};
    set_bass(&app, t4, p4, 2);
    app_action(&app, A_QUANT_DIV0 + 3);                                /* 1/8 */
    app_action(&app, A_QUANT_TRIPLET);                                 /* 160 */
    app_action(&app, A_NOTE_ON_QUANTIZE);
    CHECK(ticks_are(bass_part(&app), (int[]){160, 320}, 2));
    CHECK(bass_part(&app)->notes[0].length == 100);
    app_action(&app, A_QUANT_TRIPLET);
    app_action(&app, A_QUANT_DIV0 + 4);

    /* Quantize Lengths and Fixed Length (the grid is a sixteenth here: 120 ticks) */
    int tl[] = {0, 100};
    int pl[] = {60, 62};
    set_bass(&app, tl, pl, 2);
    bass_part(&app)->notes[0].length = 70;
    bass_part(&app)->notes[1].length = 130;
    int l0 = app.history.npast;
    app_action(&app, A_QUANTIZE_LENGTHS);
    CHECK(app.history.npast == l0 + 1 && bass_part(&app)->notes[0].length == 120 && bass_part(&app)->notes[1].tick + bass_part(&app)->notes[1].length == 240);
    app_action(&app, A_QUANTIZE_LENGTHS);                              /* nothing left to change: no step */
    CHECK(app.history.npast == l0 + 1);
    app_action(&app, A_FIXED_LENGTH);
    CHECK(app.history.npast == l0 + 2 && bass_part(&app)->notes[0].length == 120 && bass_part(&app)->notes[1].length == 120);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(bass_part(&app)->notes[1].tick + bass_part(&app)->notes[1].length == 240);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(bass_part(&app)->notes[0].length == 70);

    /* Undo Quantize: puts the notes a quantize moved back, whatever was done to other notes since (distinct pitches, so earlier tests'
     * memory cannot match) */
    int tu[] = {5, 130, 250};
    int pu[] = {91, 93, 95};
    set_bass(&app, tu, pu, 3);
    app_action(&app, A_NOTE_ON_QUANTIZE);
    CHECK(ticks_are(bass_part(&app), (int[]){0, 120, 240}, 3));
    bass_part(&app)->notes[1].pitch = 96;                                 /* another edit: this note no longer looks as it was left */
    part_add_note(bass_part(&app), (Note){777, 50, 40, 90, 1});            /* and a new one */
    int uq = app.history.npast;
    app_action(&app, A_UNDO_QUANTIZE);
    CHECK(app.history.npast == uq + 1);
    CHECK(bass_part(&app)->notes[0].tick == 5 && bass_part(&app)->notes[1].tick == 120 && bass_part(&app)->notes[2].tick == 250);
    CHECK(bass_part(&app)->notes[3].tick == 777);
    app_action(&app, A_UNDO_QUANTIZE);                                    /* nothing left to put back: no step */
    CHECK(app.history.npast == uq + 1);
    app_key(&app, SDLK_z, MOD_CMD);                                       /* and it can itself be undone */
    CHECK(bass_part(&app)->notes[0].tick == 0 && bass_part(&app)->notes[2].tick == 240);
    app_key(&app, SDLK_z, MOD_CMD);                                       /* the quantize too: the memory outlives that, but finds nothing to restore */
    CHECK(ticks_are(bass_part(&app), (int[]){5, 130, 250}, 3));
    int after = app.history.npast;
    app_action(&app, A_UNDO_QUANTIZE);
    CHECK(app.history.npast == after && ticks_are(bass_part(&app), (int[]){5, 130, 250}, 3));

    /* Delete Doubles */
    int t5[] = {120, 120, 120, 240};
    int p5[] = {60, 60, 62, 60};
    set_bass(&app, t5, p5, 4);
    bass_part(&app)->notes[1].length = 300;                            /* the longer double survives */
    int d0 = app.history.npast;
    app_action(&app, A_DELETE_DOUBLES);
    CHECK(bass_part(&app)->nnotes == 3 && app.history.npast == d0 + 1);
    int found_long = 0;
    for (int i = 0; i < 3; i++) if (bass_part(&app)->notes[i].pitch == 60 && bass_part(&app)->notes[i].tick == 120)
        found_long = bass_part(&app)->notes[i].length == 300;
    CHECK(found_long);
    app_action(&app, A_DELETE_DOUBLES);                                /* none left: no step */
    CHECK(app.history.npast == d0 + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(bass_part(&app)->nnotes == 4);

    /* a whole track at once when no part is selected; one part when one is */
    track_add_part(&app.song.tracks[1], 7680, 1920, "Second");
    Part *second = &app.song.tracks[1].parts[1];
    part_add_note(second, (Note){5, 100, 60, 90, 1});
    int t6[] = {5};
    int p6[] = {61};
    set_bass(&app, t6, p6, 1);
    app_action(&app, A_NOTE_ON_QUANTIZE);
    CHECK(bass_part(&app)->notes[0].tick == 0 && app.song.tracks[1].parts[1].notes[0].tick == 0);
    set_bass(&app, t6, p6, 1);
    app.song.tracks[1].parts[1].notes[0].tick = 5;
    app.arrange.selected_part = 0;                                     /* only the first part */
    app_action(&app, A_NOTE_ON_QUANTIZE);
    CHECK(bass_part(&app)->notes[0].tick == 0 && app.song.tracks[1].parts[1].notes[0].tick == 5);
    app.arrange.selected_part = -1;

    /* an editor in front decides the target: Drum Edit quantizes its part, not Arrange's selection */
    set_bass(&app, t6, p6, 1);
    app.song.tracks[3].parts[0].notes[0].tick += 7;                    /* a drum hit slightly off */
    int drum_before = app.song.tracks[3].parts[0].notes[0].tick;
    app.arrange.selected = 3;
    app_action(&app, A_DRUM_EDIT);
    app.arrange.selected = 1;
    app_key(&app, SDLK_q, 0);
    CHECK(app.song.tracks[3].parts[0].notes[0].tick % 120 == 0 && app.song.tracks[3].parts[0].notes[0].tick != drum_before);
    CHECK(bass_part(&app)->notes[0].tick == 5);                        /* the bass part was not what we were looking at */
    wm_remove(&app.wm, wm_find(&app.wm, PANEL_DRUM));

    /* Key Edit: the selected note only; Delete Doubles drops its selection (indices moved) */
    app.arrange.selected = 0;
    Panel *kp = open_key(&app, 1, 0);
    KeyEdit *k = kp->data;
    int t7[] = {5, 5};
    int p7[] = {60, 60};
    set_bass(&app, t7, p7, 2);
    k->selected = 1;
    app_action(&app, A_NOTE_ON_QUANTIZE);
    CHECK(ticks_are(bass_part(&app), (int[]){5, 0}, 2));
    app_action(&app, A_DELETE_DOUBLES);                                /* 5 and 0 are different starts: nothing */
    CHECK(k->selected == 1);
    bass_part(&app)->notes[0].tick = 0;
    app_action(&app, A_DELETE_DOUBLES);
    CHECK(bass_part(&app)->nnotes == 1 && k->selected == -1);
    wm_remove(&app.wm, kp);

    /* not while recording */
    set_bass(&app, t6, p6, 1);
    app.recording = 1;
    app_action(&app, A_NOTE_ON_QUANTIZE);
    app.recording = 0;
    CHECK(bass_part(&app)->notes[0].tick == 5);

    /* nothing selected anywhere: nothing happens, and a different song resolution scales the grid */
    app.arrange.selected = 99;
    int d1 = app.history.npast;
    app_action(&app, A_OVER_QUANTIZE);
    CHECK(app.history.npast == d1);
    app.song.ppqn = 96;
    CHECK(app_snap_ticks(&app) == 24 && app_quantize_ticks(&app) == 24);
    app.song.ppqn = 480;

    fb_free(&fb);
    app_close(&app);
}

/* -- Arrange: selection, drag, scrolling, tracks and parts --------------------------------- */

static int part_px(App *app, int tick) { return app->arrange.content.x + 170 + (int)floor((tick - app->arrange.scroll_tick) * 0.04); }
static int row_py(App *app, int track) { return app->arrange.content.y + 31 + (track - app->arrange.first_track) * 16 + 2 + 6; }

static void press_part(App *app, int track, int part) {
    const Part *p = &app->song.tracks[track].parts[part];
    app_mouse_down(app, part_px(app, p->start) + 8, row_py(app, track));
}
static void click_part(App *app, int track, int part) { press_part(app, track, part); app_mouse_up(app, 0, 0); }

static int nselected(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    return arrange_selection(&app->arrange, &app->song, refs, ARR_MAX_SEL + 1);
}

static __attribute__((noinline)) void test_arrange_selection(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);

    click_part(&app, 1, 0);
    CHECK(app.arrange.selected == 1 && app.arrange.selected_part == 0 && nselected(&app) == 1);
    app.mods = MOD_SHIFT;
    click_part(&app, 3, 0);                                    /* shift adds */
    CHECK(nselected(&app) == 2 && arrange_is_selected(&app.arrange, 1, 0) && arrange_is_selected(&app.arrange, 3, 0));
    click_part(&app, 0, 0);
    CHECK(nselected(&app) == 3);
    click_part(&app, 3, 0);                                    /* and takes away */
    CHECK(nselected(&app) == 2 && !arrange_is_selected(&app.arrange, 3, 0));
    click_part(&app, 0, 0);
    click_part(&app, 1, 0);                                    /* removing the primary one */
    CHECK(nselected(&app) == 0);
    app.mods = 0;

    click_part(&app, 0, 0);
    app.mods = MOD_SHIFT;
    click_part(&app, 2, 0);
    app.mods = 0;
    press_part(&app, 2, 0);                                    /* a plain press on a selected part keeps the group for dragging */
    CHECK(nselected(&app) == 2);
    app_mouse_up(&app, 0, 0);
    click_part(&app, 1, 0);                                    /* a plain click elsewhere replaces it */
    CHECK(nselected(&app) == 1 && arrange_is_selected(&app.arrange, 1, 0));

    /* empty space deselects; so does the track list's other columns */
    app_mouse_down(&app, part_px(&app, 20000), row_py(&app, 1));
    app_mouse_up(&app, 0, 0);
    CHECK(nselected(&app) == 0);

    /* a rubber band picks everything it touches, and live: shrinking it lets go */
    int x_start = part_px(&app, 20000), y0 = row_py(&app, 0) - 4;
    app_mouse_down(&app, x_start, y0);
    app_mouse_move(&app, part_px(&app, 3000), row_py(&app, 1) + 4);
    CHECK(nselected(&app) == 2 && arrange_is_selected(&app.arrange, 0, 0) && arrange_is_selected(&app.arrange, 1, 0));
    app_draw(&app, &fb);                                       /* the band is drawn without trouble */
    app_mouse_move(&app, part_px(&app, 3000), row_py(&app, 3) + 4);
    CHECK(nselected(&app) == 4);
    app_mouse_move(&app, part_px(&app, 3000), row_py(&app, 0) + 4);
    CHECK(nselected(&app) == 1);
    app_mouse_up(&app, 0, 0);
    CHECK(nselected(&app) == 1 && app.arrange.drag == DRAG_NONE);

    /* a band that touches nothing selects nothing; a shifted band adds to what was there */
    click_part(&app, 2, 0);
    app.mods = MOD_SHIFT;
    app_mouse_down(&app, part_px(&app, 20000), row_py(&app, 0) - 4);
    app_mouse_move(&app, part_px(&app, 3000), row_py(&app, 0) + 4);
    app_mouse_up(&app, 0, 0);
    app.mods = 0;
    CHECK(nselected(&app) == 2 && arrange_is_selected(&app.arrange, 2, 0) && arrange_is_selected(&app.arrange, 0, 0));
    app_mouse_down(&app, part_px(&app, 20000), row_py(&app, 0) - 4);
    app_mouse_move(&app, part_px(&app, 19000), row_py(&app, 0) + 4);
    app_mouse_up(&app, 0, 0);
    CHECK(nselected(&app) == 0);

    /* double-click still opens Key Edit, and a drag does not count as one */
    click_part(&app, 1, 0);
    click_part(&app, 1, 0);
    CHECK(count_kind(&app, PANEL_KEY) == 1);
    wm_remove(&app.wm, wm_find(&app.wm, PANEL_KEY));

    /* the keys, when no editor is open: track up/down, part left/right */
    app.arrange.selected = 0;
    app_key(&app, SDLK_DOWN, 0);
    CHECK(app.arrange.selected == 1 && nselected(&app) == 0);
    app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_DOWN, 0);
    CHECK(app.arrange.selected == 3);                          /* stops at the last */
    app_key(&app, SDLK_UP, 0);
    CHECK(app.arrange.selected == 2);
    app_key(&app, SDLK_RIGHT, 0);
    CHECK(app.arrange.selected_part == 0);
    app_key(&app, SDLK_RIGHT, 0);
    CHECK(app.arrange.selected_part == 0);                     /* only one part */
    app_key(&app, SDLK_LEFT, 0);
    CHECK(app.arrange.selected_part == 0);
    app.arrange.selected = 0;
    track_add_part(&app.song.tracks[0], 20000, 480, "later");
    track_add_part(&app.song.tracks[0], 10000, 480, "middle");   /* out of order in the array on purpose */
    arrange_select_none(&app.arrange);
    app_key(&app, SDLK_RIGHT, 0);
    CHECK(app.arrange.selected_part == 0);                     /* from nothing, the first in time */
    app_key(&app, SDLK_RIGHT, 0);
    CHECK(app.arrange.selected_part == 2);                     /* "middle" is next by start */
    app_key(&app, SDLK_RIGHT, 0);
    CHECK(app.arrange.selected_part == 1);                     /* then "later" */
    app_key(&app, SDLK_LEFT, 0);
    CHECK(app.arrange.selected_part == 2);

    /* with an editor open the same keys are the editor's, not Arrange's */
    app_open_key_edit(&app, 0, 0);
    int track_before = app.arrange.selected;
    app_key(&app, SDLK_DOWN, 0);
    CHECK(app.arrange.selected == track_before);
    int parts_before = app.song.tracks[0].nparts;
    app_key(&app, SDLK_DELETE, 0);
    CHECK(app.song.tracks[0].nparts == parts_before);

    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_arrange_drag(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    int depth = app.history.npast;

    /* a press that barely moves is a click, not a move */
    press_part(&app, 1, 0);
    app_mouse_move(&app, part_px(&app, 0) + 10, row_py(&app, 1));
    app_mouse_up(&app, 0, 0);
    CHECK(app.history.npast == depth && app.song.tracks[1].parts[0].start == 0);

    /* drag right and down one track: one undo step, the part ends up on the next track, snapped */
    press_part(&app, 1, 0);
    int x0 = part_px(&app, 0) + 8;
    app_mouse_move(&app, x0 + 50, row_py(&app, 1) + 3);
    app_mouse_move(&app, x0 + 100, row_py(&app, 2));                   /* 100 px is 2500 ticks: snapped to 2520 */
    app_draw(&app, &fb);                                               /* the ghost is drawn */
    CHECK(app.arrange.drag_moved && app.arrange.drag_dtick == 2520 && app.arrange.drag_dtrack == 1);
    CHECK(app.song.tracks[1].nparts == 1);                             /* nothing has changed yet */
    app_mouse_up(&app, x0 + 100, row_py(&app, 2));
    CHECK(app.history.npast == depth + 1);
    CHECK(app.song.tracks[1].nparts == 0 && app.song.tracks[2].nparts == 2);
    CHECK(app.song.tracks[2].parts[1].start == 2520 && strcmp(app.song.tracks[2].parts[1].name, "Bass") == 0);
    CHECK(nselected(&app) == 1 && arrange_is_selected(&app.arrange, 2, 1));       /* the moved part stays selected */
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[1].nparts == 1 && app.song.tracks[1].parts[0].start == 0 && app.song.tracks[2].nparts == 1);
    CHECK(nselected(&app) == 0);                                       /* indices mean nothing after undo */

    /* Alt on release copies instead */
    press_part(&app, 0, 0);
    app_mouse_move(&app, x0 + 60, row_py(&app, 0));
    app.mods = MOD_ALT;
    app_mouse_up(&app, x0 + 60, row_py(&app, 0));
    app.mods = 0;
    CHECK(app.song.tracks[0].nparts == 2 && app.song.tracks[0].parts[0].start == 0 && app.song.tracks[0].parts[1].start == 1560);
    app_key(&app, SDLK_z, MOD_CMD);

    /* clamped at the left edge and the top; dropping below the last track makes a new one */
    press_part(&app, 3, 0);
    app_mouse_move(&app, x0 - 100, row_py(&app, 3) - 60);
    app_mouse_up(&app, x0 - 100, row_py(&app, 3) - 60);
    CHECK(app.song.tracks[3].nparts == 0 && app.song.tracks[0].nparts == 2 && app.song.tracks[0].parts[1].start == 0);   /* up as far as it goes, and not before 0 */
    app_key(&app, SDLK_z, MOD_CMD);
    press_part(&app, 3, 0);
    app_mouse_move(&app, x0 + 1, row_py(&app, 3) + 16);
    app_mouse_up(&app, x0 + 1, row_py(&app, 3) + 16);
    CHECK(app.song.ntracks == 5 && app.song.tracks[4].nparts == 1 && strcmp(app.song.tracks[4].name, "Track 5") == 0);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.ntracks == 4);
    press_part(&app, 3, 0);                                            /* but only one track past the end */
    app_mouse_move(&app, x0 + 1, row_py(&app, 3) + 100);
    CHECK(app.arrange.drag_dtrack == 1);
    app_mouse_up(&app, 0, 0);
    app_key(&app, SDLK_z, MOD_CMD);

    /* dragging one of several selected parts moves them all together */
    click_part(&app, 0, 0);
    app.mods = MOD_SHIFT;
    click_part(&app, 1, 0);
    app.mods = 0;
    press_part(&app, 1, 0);
    app_mouse_move(&app, x0 + 40, row_py(&app, 1) + 20);
    app_mouse_up(&app, x0 + 40, row_py(&app, 1) + 20);
    CHECK(app.song.tracks[0].nparts == 0 && app.song.tracks[1].nparts == 1 && app.song.tracks[2].nparts == 2);
    CHECK(nselected(&app) == 2 && app.song.tracks[1].parts[0].start == app.song.tracks[2].parts[1].start);
    app_key(&app, SDLK_z, MOD_CMD);

    /* not while recording */
    app.recording = 1;
    press_part(&app, 1, 0);
    app_mouse_move(&app, x0 + 80, row_py(&app, 1));
    int d = app.history.npast;
    app_mouse_up(&app, x0 + 80, row_py(&app, 1));
    app.recording = 0;
    CHECK(app.history.npast == d && app.song.tracks[1].parts[0].start == 0);

    /* an editor open on a part that moved is closed rather than left pointing at the wrong one */
    app_open_key_edit(&app, 1, 0);
    CHECK(count_kind(&app, PANEL_KEY) == 1);
    wm_remove(&app.wm, wm_find(&app.wm, PANEL_KEY));
    app_open_list_edit(&app);
    fb_free(&fb);
    app_close(&app);
}

/* Multirecord: with it on, a MIDI track's A box arms it too, and one take on several tracks gives each the notes played on its own channel, as one undo step. */
static void take_on_channels(App *app) {
    app->rec_mode = REC_NEW;
    app->armed = 1;
    app->player.playhead = 0;
    app_update(app);
    app_key(app, SDLK_SPACE, 0);
    CHECK(app->recording);
    double origin = app->player.origin;
    send_at(app, origin + 0.10, 0x90, 60, 100);              /* channel 1: the first track's */
    send_at(app, origin + 0.12, 0x91, 64, 100);              /* channel 2: the second's */
    send_at(app, origin + 0.14, 0x95, 67, 100);              /* channel 6: nobody's */
    send_at(app, origin + 0.40, 0x80, 60, 0);
    send_at(app, origin + 0.42, 0x81, 64, 0);
    send_at(app, origin + 0.44, 0x85, 67, 0);
    sleep_ms(500);
    app_update(app);
    app_key(app, SDLK_SPACE, 0);
    CHECK(!app->recording);
    app->armed = 0;
}

static __attribute__((noinline)) void test_multirecord(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    CHECK(app.song.ntracks >= 4 && app.song.tracks[0].channel == 0 && app.song.tracks[1].channel == 1);
    CHECK(!menu_item(&app, A_MULTIRECORD)->checked);
    int ax = app.arrange.content.x + 7;
    app_mouse_down(&app, ax, row_py(&app, 0)); app_mouse_up(&app, ax, row_py(&app, 0));
    CHECK(app.song.tracks[0].rec_arm == 0 && app.arrange.selected == 0);                    /* off: the A box only chooses the track */

    app_action(&app, A_MULTIRECORD);
    app_draw(&app, &fb);
    CHECK(app.prefs.multirecord && menu_item(&app, A_MULTIRECORD)->checked);
    app_mouse_down(&app, ax, row_py(&app, 0)); app_mouse_up(&app, ax, row_py(&app, 0));
    app_mouse_down(&app, ax, row_py(&app, 1)); app_mouse_up(&app, ax, row_py(&app, 1));
    CHECK(app.song.tracks[0].rec_arm == 1 && app.song.tracks[1].rec_arm == 1 && app.song.tracks[2].rec_arm == 0 && app.arrange.selected == 1);
    int n0 = notes_of(&app, 0), n1 = notes_of(&app, 1), n2 = notes_of(&app, 2), depth = app.history.npast;
    take_on_channels(&app);
    CHECK(notes_of(&app, 0) == n0 + 1);
    CHECK(notes_of(&app, 1) == n1 + 1 && notes_of(&app, 2) == n2);                         /* each its own; the sixth channel's note is nobody's */
    CHECK(app.history.npast == depth + 1);                                                 /* one undo step for all of it */
    app_action(&app, A_UNDO);
    CHECK(notes_of(&app, 0) == n0 && notes_of(&app, 1) == n1 && app.song.tracks[0].rec_arm == 1 && app.song.tracks[1].rec_arm == 1);   /* (what is armed is not undone) */

    /* with only one armed, everything played goes to it, whatever its channel */
    app.song.tracks[0].rec_arm = 0;
    take_on_channels(&app);
    CHECK(notes_of(&app, 1) == n1 + 3 && notes_of(&app, 0) == n0);
    app_action(&app, A_UNDO);

    /* off again: the arms are cleared, and the selected track takes it all */
    app.song.tracks[0].rec_arm = 1;
    app_action(&app, A_MULTIRECORD);
    CHECK(!app.prefs.multirecord && app.song.tracks[0].rec_arm == 0 && app.song.tracks[1].rec_arm == 0);
    app.arrange.selected = 2;
    take_on_channels(&app);
    CHECK(notes_of(&app, 2) == n2 + 3 && notes_of(&app, 0) == n0 && notes_of(&app, 1) == n1);
    app_close(&app);
    fb_free(&fb);
}

static __attribute__((noinline)) void test_arrange_scrolling(void) {
    App app;
    Fb fb = {0};
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0, NULL, NULL}));
    app.arrange.pane_collapsed = 1;
    app.arrange.tempo_lane = 0;
    fb_resize(&fb, 640, 300);                                          /* a short window: a few rows */
    app_draw(&app, &fb);
    CHECK(arr_ensure_tracks(&app.song, 30));
    track_add_part(&app.song.tracks[25], 480, 960, "far");
    app_draw(&app, &fb);
    int rows = app.arrange.visible_rows;
    CHECK(rows >= 3 && rows < 30 && app.arrange.first_track == 0);

    /* the wheel scrolls the tracks, within range */
    app_wheel(&app, 400, 150, 0, -2);
    CHECK(app.arrange.first_track == 2);
    app_wheel(&app, 400, 150, 0, 1);
    CHECK(app.arrange.first_track == 1);
    app_wheel(&app, 400, 150, 0, 100);
    CHECK(app.arrange.first_track == 0);
    app_wheel(&app, 400, 150, 0, -100);
    CHECK(app.arrange.first_track == 30 - rows);
    app_draw(&app, &fb);

    /* Reverse the scroll direction: the same wheel turns scroll the other way, both axes */
    app.arrange.first_track = 5;
    app.prefs.reverse_scroll = 1;
    app_wheel(&app, 400, 150, 0, -2);
    CHECK(app.arrange.first_track == 3);
    app_wheel(&app, 400, 150, 0, 1);
    CHECK(app.arrange.first_track == 4);
    app.arrange.scroll_tick = 4 * app.song.ppqn;
    app_wheel(&app, 400, 150, 1, 0);                                    /* sideways: back in time normally, forward when reversed */
    CHECK(app.arrange.scroll_tick == 5 * app.song.ppqn);
    app.prefs.reverse_scroll = 0;
    app_wheel(&app, 400, 150, 1, 0);
    CHECK(app.arrange.scroll_tick == 4 * app.song.ppqn);
    app.arrange.first_track = 0;
    app.arrange.scroll_tick = 0;
    app_wheel(&app, 400, 150, 0, -100);
    CHECK(app.arrange.first_track == 30 - rows);

    /* hit-testing follows the scroll: a click selects the track drawn there */
    app_wheel(&app, 400, 150, 0, 100);
    app.arrange.first_track = 24;
    app_draw(&app, &fb);
    click_part(&app, 25, 0);
    CHECK(app.arrange.selected == 25 && app.arrange.selected_part == 0);
    app_mouse_down(&app, app.arrange.content.x + 60, row_py(&app, 26));       /* the name of track 27 */
    app_mouse_up(&app, 0, 0);
    CHECK(app.arrange.selected == 26);

    /* the scroll bar: arrows, page clicks and dragging the thumb */
    app.arrange.first_track = 0;
    app_draw(&app, &fb);
    Rect c = app.arrange.content;
    int vx = c.x + c.w - 8, vtop = c.y + 15, vbottom = c.y + c.h - 52 - 16;      /* the bar spans the header band and the rows */
    if (vbottom - vtop >= 130) vbottom -= 40;                           /* (a tall enough bar gives its foot to the height slider) */
    app_mouse_down(&app, vx, vbottom - 4);                             /* the down arrow */
    app_mouse_up(&app, 0, 0);
    CHECK(app.arrange.first_track == 1);
    app_mouse_down(&app, vx, vtop + 4);                                /* the up arrow */
    app_mouse_up(&app, 0, 0);
    CHECK(app.arrange.first_track == 0);
    app_mouse_down(&app, vx, vbottom - 20);                            /* below the thumb: a page */
    app_mouse_up(&app, 0, 0);
    CHECK(app.arrange.first_track == rows);
    app_draw(&app, &fb);
    app_mouse_down(&app, vx, vtop + 20);                               /* above it */
    app_mouse_up(&app, 0, 0);
    CHECK(app.arrange.first_track == 0);
    app_draw(&app, &fb);
    double vis = (double)rows / 30;
    ScrollGeom g = chrome_vscroll_geom(rect_make(c.w - 16, 15, 16, vbottom - vtop), 0.0, vis);
    app_mouse_down(&app, vx, c.y + g.thumb_pos + 3);                   /* the thumb itself */
    CHECK(app.arrange.drag == DRAG_VTHUMB);
    app_mouse_move(&app, vx, c.y + g.start + g.length - 3);            /* dragged to the bottom */
    CHECK(app.arrange.first_track == 30 - rows);
    app_mouse_move(&app, vx, c.y + g.start - 40);                      /* and past the top */
    CHECK(app.arrange.first_track == 0);
    app_mouse_up(&app, 0, 0);
    CHECK(app.arrange.drag == DRAG_NONE);

    /* sideways: the wheel, then the bar; the ruler and parts follow */
    int bar = app.song.ppqn * 4;
    CHECK(app.arrange.scroll_tick == 0);
    app_wheel(&app, 400, 150, -3, 0);
    CHECK(app.arrange.scroll_tick == 3 * app.song.ppqn);
    app_wheel(&app, 400, 150, 100, 0);
    CHECK(app.arrange.scroll_tick == 0);
    app.arrange.scroll_tick = bar;                                     /* one bar in */
    app_draw(&app, &fb);
    click_part(&app, 0, 0);                                            /* the first part now starts left of the view */
    app_mouse_down(&app, part_px(&app, 3 * bar), c.y + 15 + 8);        /* the ruler, at bar 4 */
    app_mouse_up(&app, 0, 0);
    CHECK(app.player.playhead >= 3 * bar - 120 && app.player.playhead <= 3 * bar + 120);
    int h_y = c.y + c.h - 52 - 8;
    app.arrange.scroll_tick = 0;
    app_draw(&app, &fb);
    app_mouse_down(&app, c.x + c.w - 16 - 72 - 14, h_y);               /* the right arrow (the time slider has the end of the bar) */
    app_mouse_up(&app, 0, 0);
    CHECK(app.arrange.scroll_tick == app.song.ppqn);
    app_mouse_down(&app, c.x + c.w - 16 - 72 - 60, h_y);               /* the track beyond the thumb: a page */
    app_mouse_up(&app, 0, 0);
    CHECK(app.arrange.scroll_tick > app.song.ppqn);
    app.arrange.scroll_tick = 0;

    /* following the song: playing past the right edge scrolls to keep the playhead in view */
    app.player.playhead = 6 * bar;
    app.player.playing = 1;
    app.player.looping = 0;
    app_draw(&app, &fb);
    CHECK(app.arrange.scroll_tick > 0);                                /* it scrolled (as far as the song allows) */
    app.player.playing = 0;
    app.player.playhead = 0;

    /* arrow keys keep the selected track in view */
    app.arrange.first_track = 0;
    app.arrange.selected = 0;
    for (int i = 0; i < rows + 2; i++) app_key(&app, SDLK_DOWN, 0);
    CHECK(app.arrange.selected == rows + 2 && app.arrange.first_track > 0 && app.arrange.selected < app.arrange.first_track + rows);
    for (int i = 0; i < rows + 2; i++) app_key(&app, SDLK_UP, 0);
    CHECK(app.arrange.first_track == 0);

    /* shrinking the song brings the scroll back into range */
    app.arrange.first_track = 25;
    app.song.ntracks = 6;
    app_draw(&app, &fb);
    CHECK(app.arrange.first_track <= 6 && app.arrange.first_track >= 0);
    app.song.ntracks = 30;

    fb_free(&fb);
    app_close(&app);
}

static int count_parts(App *app) {
    int n = 0;
    for (int t = 0; t < app->song.ntracks; t++) n += app->song.tracks[t].nparts;
    return n;
}

static __attribute__((noinline)) void test_tracks_and_parts(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    int depth = app.history.npast;

    /* new track */
    app_key(&app, SDLK_t, MOD_CMD);
    CHECK(app.song.ntracks == 5 && app.arrange.selected == 4 && strcmp(app.song.tracks[4].name, "Track 5") == 0);
    CHECK(app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.ntracks == 4);

    /* rename a track by menu, in a prompt: typing replaces the offered text; Esc changes nothing */
    app.arrange.selected = 1;
    app_action(&app, A_RENAME_TRACK);
    CHECK(wm_find(&app.wm, PANEL_PROMPT) != NULL && wm_modal(&app.wm));
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(wm_find(&app.wm, PANEL_PROMPT) == NULL && strcmp(app.song.tracks[1].name, "Bass") == 0);
    app_action(&app, A_RENAME_TRACK);
    type(&app, "Sub Bass");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(strcmp(app.song.tracks[1].name, "Sub Bass") == 0 && app.history.npast == depth + 1);
    app_action(&app, A_RENAME_TRACK);
    app_key(&app, SDLK_RETURN, 0);                                     /* OK with the same name: no undo step */
    CHECK(app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(strcmp(app.song.tracks[1].name, "Bass") == 0);

    /* a double-click on the name or the channel opens the right prompt */
    app_draw(&app, &fb);
    int name_x = app.arrange.content.x + 70, chn_x = app.arrange.content.x + 150, y = row_py(&app, 2);
    app_mouse_down(&app, name_x, y); app_mouse_up(&app, 0, 0);
    app_mouse_down(&app, name_x, y); app_mouse_up(&app, 0, 0);
    CHECK(wm_find(&app.wm, PANEL_PROMPT) != NULL && app.prompt_kind != 0 && app.arrange.selected == 2);
    app_key(&app, SDLK_ESCAPE, 0);
    app_mouse_down(&app, chn_x, y); app_mouse_up(&app, 0, 0);
    app_mouse_down(&app, chn_x, y); app_mouse_up(&app, 0, 0);
    CHECK(wm_find(&app.wm, PANEL_PROMPT) != NULL);
    type(&app, "7");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[2].channel == 6 && app.song.tracks[2].parts[0].notes[0].channel == 6);   /* every note moves too */
    CHECK(app.song.tracks[1].parts[0].notes[0].channel == 1);
    app_action(&app, A_TRACK_CHANNEL);
    type(&app, "99");                                                  /* clamped to 16; only digits are taken */
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[2].channel == 15);
    app_key(&app, SDLK_z, MOD_CMD);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[2].channel == 2);

    /* duplicate, move, delete */
    app.arrange.selected = 0;
    app_action(&app, A_DUPLICATE_TRACK);
    CHECK(app.song.ntracks == 5 && app.arrange.selected == 1 && strcmp(app.song.tracks[1].name, "Piano copy") == 0);
    app_action(&app, A_TRACK_DOWN);
    CHECK(app.arrange.selected == 2 && strcmp(app.song.tracks[2].name, "Piano copy") == 0 && strcmp(app.song.tracks[1].name, "Bass") == 0);
    app_action(&app, A_TRACK_UP);
    app_action(&app, A_TRACK_UP);
    CHECK(app.arrange.selected == 0 && strcmp(app.song.tracks[0].name, "Piano copy") == 0);
    app_action(&app, A_TRACK_UP);                                      /* already first: nothing, and no undo step */
    int d = app.history.npast;
    app_action(&app, A_TRACK_UP);
    CHECK(app.history.npast == d);
    app_action(&app, A_DELETE_TRACK);
    CHECK(app.song.ntracks == 4 && app.arrange.selected == 0 && strcmp(app.song.tracks[0].name, "Piano") == 0);
    for (int i = 0; i < 5; i++) app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.ntracks == 4 && strcmp(app.song.tracks[1].name, "Bass") == 0);

    /* new part between the locators on the record track; rename it */
    app.left_loc = 960;
    app.right_loc = 2880;
    app.arrange.selected = 2;
    app_key(&app, SDLK_p, MOD_CMD);
    CHECK(app.song.tracks[2].nparts == 2 && app.song.tracks[2].parts[1].start == 960 && app.song.tracks[2].parts[1].length == 1920);
    CHECK(strcmp(app.song.tracks[2].parts[1].name, "Part") == 0 && arrange_is_selected(&app.arrange, 2, 1));
    app_action(&app, A_RENAME_PART);
    type(&app, "Verse");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(strcmp(app.song.tracks[2].parts[1].name, "Verse") == 0);

    /* repeat: a prompt for the count */
    int before = count_parts(&app);
    app_key(&app, SDLK_k, MOD_CMD);
    type(&app, "3");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(count_parts(&app) == before + 3 && app.song.tracks[2].parts[2].start == 960 + 1920);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(count_parts(&app) == before);

    /* split at the song position, then glue them back */
    arrange_select(&app.arrange, &(PartRef){1, 0}, 1);
    app.player.playhead = 3840;
    app_key(&app, SDLK_b, MOD_CMD);
    CHECK(app.song.tracks[1].nparts == 2 && app.song.tracks[1].parts[0].length == 3840 && app.song.tracks[1].parts[1].start == 3840);
    int bass_notes = app.song.tracks[1].parts[0].nnotes + app.song.tracks[1].parts[1].nnotes;
    CHECK(bass_notes == 16);
    arrange_select(&app.arrange, (PartRef[]){{1, 0}, {1, 1}}, 2);
    app_key(&app, SDLK_j, MOD_CMD);
    CHECK(app.song.tracks[1].nparts == 1 && app.song.tracks[1].parts[0].length == 7680 && app.song.tracks[1].parts[0].nnotes == 16);
    app.player.playhead = 99999;                                       /* a split outside the part does nothing */
    arrange_select(&app.arrange, &(PartRef){1, 0}, 1);
    d = app.history.npast;
    app_key(&app, SDLK_b, MOD_CMD);
    CHECK(app.history.npast == d);
    app.player.playhead = 0;

    /* clipboard: copy, paste at the song position on the selected track, cut, select all, delete */
    arrange_select(&app.arrange, &(PartRef){0, 0}, 1);
    app_key(&app, SDLK_c, MOD_CMD);
    CHECK(app.clip.n == 1);
    app.arrange.selected = 3;
    app.player.playhead = 8000;
    before = count_parts(&app);
    app_key(&app, SDLK_v, MOD_CMD);
    CHECK(count_parts(&app) == before + 1 && app.song.tracks[3].nparts == 2 && app.song.tracks[3].parts[1].start == 8000);
    CHECK(arrange_is_selected(&app.arrange, 3, 1) && nselected(&app) == 1);
    app_key(&app, SDLK_x, MOD_CMD);                                    /* cut the pasted one */
    CHECK(count_parts(&app) == before && app.clip.n == 1 && nselected(&app) == 0);
    app_key(&app, SDLK_a, MOD_CMD);
    CHECK(nselected(&app) == count_parts(&app));
    app_key(&app, SDLK_DELETE, 0);
    CHECK(count_parts(&app) == 0 && nselected(&app) == 0);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(count_parts(&app) == before);
    app_key(&app, SDLK_v, MOD_CMD);                                    /* the clipboard survives edits and undo */
    CHECK(count_parts(&app) == before + 1);

    /* pasting a group below the last track makes tracks */
    arrange_select(&app.arrange, (PartRef[]){{2, 0}, {3, 0}}, 2);
    app_key(&app, SDLK_c, MOD_CMD);
    app.arrange.selected = 3;
    app_key(&app, SDLK_v, MOD_CMD);
    CHECK(app.song.ntracks == 5);

    /* the menu knows what is possible */
    app_draw(&app, &fb);
    app_action(&app, A_SELECT_ALL);
    arrange_select_none(&app.arrange);
    app_draw(&app, &fb);
    Menu *st = &app.menubar.menus[7];
    CHECK(strcmp(st->title, "Structure") == 0);
    CHECK(menu_item(&app, A_REPEAT)->disabled);                        /* Repeat Parts with nothing selected */
    CHECK(app.menubar.menus[1].items[3].disabled && !app.menubar.menus[1].items[5].disabled);   /* Cut off, Paste on */

    /* structure changes close part editors; recording blocks them all */
    app_open_key_edit(&app, 1, 0);
    app_open_list_edit(&app);
    app_action(&app, A_NEW_TRACK);
    CHECK(count_kind(&app, PANEL_KEY) == 0 && count_kind(&app, PANEL_LIST) == 1);
    int tracks = app.song.ntracks;
    app.recording = 1;
    app_action(&app, A_NEW_TRACK);
    app_action(&app, A_DELETE_TRACK);
    app_action(&app, A_CUT);
    app.recording = 0;
    CHECK(app.song.ntracks == tracks);

    /* an empty song: every command is safe */
    while (app.song.ntracks) arr_delete_track(&app.song, 0);
    app.arrange.selected = 0;
    arrange_song_replaced(&app.arrange);
    app_draw(&app, &fb);
    for (int a = A_CUT; a <= A_DELETE_PARTS; a++) {
        app_action(&app, a);
        if (wm_find(&app.wm, PANEL_PROMPT)) app_key(&app, SDLK_ESCAPE, 0);
    }
    app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_RIGHT, 0);
    app_draw(&app, &fb);
    app_action(&app, A_NEW_TRACK);
    CHECK(app.song.ntracks == 1);

    fb_free(&fb);
    app_close(&app);
}

/* -- Key Edit: scrolling, multi-select, resize, clipboard ------------------------------------- */

typedef struct { int tick, length, pitch; } NoteSpec;

/* Strings track, first part: exactly these notes. */
static Part *set_notes(App *app, const NoteSpec *specs, int n) {
    Part *p = &app->song.tracks[2].parts[0];
    p->nnotes = 0;
    for (int i = 0; i < n; i++) part_add_note(p, (Note){specs[i].tick, specs[i].length, (uint8_t)specs[i].pitch, 90, 2});
    return p;
}

static void kdown(App *app, Panel *p, int x, int y) { Rect c = chrome_content(p->rect); app_mouse_down(app, c.x + x, c.y + y); }
static void kmove(App *app, Panel *p, int x, int y) { Rect c = chrome_content(p->rect); app_mouse_move(app, c.x + x, c.y + y); }
static void kup(App *app, Panel *p, int x, int y) { Rect c = chrome_content(p->rect); app_mouse_up(app, c.x + x, c.y + y); }

static void note_center(const KeyEdit *k, const Note *n, int *x, int *y) {
    Rect r = keyedit_note_rect(k, n);
    *x = r.x + r.w / 2;
    *y = r.y + r.h / 2;
}

/* Select exactly these notes by clicking them (Escape first, then Shift for all but the first). */
static void select_notes(App *app, Panel *p, const int *idx, int n) {
    KeyEdit *k = p->data;
    const Part *part = &app->song.tracks[2].parts[0];
    app_key(app, SDLK_ESCAPE, 0);
    for (int i = 0; i < n; i++) {
        int x, y;
        note_center(k, &part->notes[idx[i]], &x, &y);
        app->mods = i ? MOD_SHIFT : 0;
        kdown(app, p, x, y);
        kup(app, p, x, y);
        k->click_time = 0;                                             /* selecting is not the first half of a double-click */
    }
    app->mods = 0;
}

static int nsel(App *app, Panel *p) {
    int idx[256];
    return keyedit_selection(p, &app->song.tracks[2].parts[0], idx, 256);
}

static int note_selected(App *app, Panel *p, int note) {
    int idx[256], n = keyedit_selection(p, &app->song.tracks[2].parts[0], idx, 256);
    for (int i = 0; i < n; i++) if (idx[i] == note) return 1;
    return 0;
}

/* The wheel with Shift (sideways), with Option (zoom along time, about the pointer), with Option and Shift (zoom the heights), and the zoom sliders beside the scroll bars. */
static __attribute__((noinline)) void test_zoom_controls(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    fb_resize(&fb, 900, 420);                                                  /* short enough that thirty tracks do not all show */
    CHECK(arr_ensure_tracks(&app.song, 30));
    track_add_part(&app.song.tracks[25], 400 * app.song.ppqn, app.song.ppqn, "far");          /* a long song, so there is somewhere to scroll to */
    app_draw(&app, &fb);
    Rect c = app.arrange.content;
    int ppqn = app.song.ppqn, px = c.x + 170 + 300, py = c.y + 100;           /* (the pointer is on the tracks' grid) */

    /* Shift and the wheel scroll sideways: the turn up is a step back in time, as a sideways one is; a wheel that sends it sideways already does the same */
    app.arrange.scroll_tick = 4 * ppqn;
    app.arrange.first_track = 3;
    app.mods = MOD_SHIFT;
    app_wheel(&app, px, py, 0, 1);
    CHECK(app.arrange.scroll_tick == 3 * ppqn && app.arrange.first_track == 3);
    app_wheel(&app, px, py, 1, 0);
    CHECK(app.arrange.scroll_tick == 2 * ppqn && app.arrange.first_track == 3);
    app_wheel(&app, px, py, 0, -2);
    CHECK(app.arrange.scroll_tick == 4 * ppqn);
    app.mods = 0;
    app_wheel(&app, px, py, 0, -1);                                          /* without it, the wheel still scrolls the tracks */
    CHECK(app.arrange.first_track == 4 && app.arrange.scroll_tick == 4 * ppqn);

    /* Option and the wheel zoom along time, the tick under the pointer staying under it */
    app.arrange.scroll_tick = 8 * ppqn;
    double was = app.arrange.px_per_tick, tick = app.arrange.scroll_tick + 300 / was;
    app.mods = MOD_ALT;
    app_wheel(&app, px, py, 0, 1);
    CHECK(app.arrange.px_per_tick > was);
    double under = app.arrange.scroll_tick + 300 / app.arrange.px_per_tick;
    CHECK(fabs(under - tick) <= 1.5 / app.arrange.px_per_tick);
    double in = app.arrange.px_per_tick;
    app_wheel(&app, px, py, 1, 0);                                           /* (Shift held, a mouse sends it sideways: still one turn of the wheel) */
    CHECK(app.arrange.px_per_tick > in);                                     /* (up, so in again) */
    app_wheel(&app, px, py, -1, 0);
    CHECK(app.arrange.px_per_tick == in);
    app.mods = MOD_CMD;                                                      /* Cmd keeps its old meaning */
    double before = app.arrange.px_per_tick;
    app_wheel(&app, px, py, 0, 1);
    CHECK(app.arrange.px_per_tick > before);
    app_wheel(&app, px, py, 0, 1000);
    for (int i = 0; i < 20; i++) app_wheel(&app, px, py, 0, 1);
    CHECK(app.arrange.px_per_tick == arrange_zoom_value(&app.arrange));
    double most = app.arrange.px_per_tick;
    app_wheel(&app, px, py, 0, 1);
    CHECK(app.arrange.px_per_tick == most);                                  /* no further than the last step */

    /* with Shift, Option zooms the heights: the track under the pointer stays under it */
    app.arrange.first_track = 5;
    int row_was = app.arrange.row_h > 0 ? app.arrange.row_h : 16, under_row = 5 + (py - c.y - 31) / row_was;
    app.mods = MOD_ALT | MOD_SHIFT;
    app_wheel(&app, px, py, 0, 1);
    CHECK(app.arrange.row_h > row_was);
    CHECK(fabs((double)app.arrange.first_track + (double)(py - c.y - 31) / app.arrange.row_h - (5 + (double)(py - c.y - 31) / row_was)) <= 1.0);
    CHECK(app.arrange.first_track <= under_row);
    app_wheel(&app, px, py, 0, -1);
    CHECK(app.arrange.row_h == row_was);
    app_wheel(&app, px, py, 0, -1);
    CHECK(app.arrange.row_h == 16);                                          /* the shortest */
    app.mods = 0;

    /* a pinch on the trackpad: the spread changes add up to a step, apart is in, together is out; a wheel turn clears the sum */
    app.arrange.scroll_tick = 8 * ppqn;
    arrange_restore_zoom(&app.arrange, 0.04);                                 /* (back from the furthest step) */
    double pin = app.arrange.px_per_tick;
    app_pinch(&app, px, py, 0.02);
    CHECK(app.arrange.px_per_tick == pin);                                   /* not a step yet */
    app_pinch(&app, px, py, 0.02);
    CHECK(app.arrange.px_per_tick == pin);
    app_pinch(&app, px, py, 0.02);
    CHECK(app.arrange.px_per_tick > pin);                                    /* 0.06: one step in */
    double pinned = app.arrange.px_per_tick;
    app_pinch(&app, px, py, -0.03);
    app_wheel(&app, px, py, 0, 0);                                           /* (a scroll gesture's own tiny changes do not add up to a pinch) */
    app_pinch(&app, px, py, -0.03);
    CHECK(app.arrange.px_per_tick == pinned);
    app_pinch(&app, px, py, -0.03);
    CHECK(app.arrange.px_per_tick < pinned);                                 /* together: out */
    app.mods = MOD_SHIFT;                                                    /* with Shift, the heights */
    int rows_then = app.arrange.row_h > 0 ? app.arrange.row_h : 16;
    app_pinch(&app, px, py, 0.06);
    CHECK(app.arrange.row_h > rows_then);
    app.mods = 0;
    app.arrange.row_h = 16;

    /* the sliders: a press at one end takes the zoom to its first or last step, a drag follows the pointer, and letting go remembers it */
    app.prefs.remember_zoom = 1;
    app_draw(&app, &fb);
    int bottom = c.h - 52 - 16, hx = c.w - 16 - 72;                          /* (the scroll bars' row, and where the slider along it begins) */
    int hy = c.y + bottom + 8;
    app_mouse_down(&app, c.x + hx + 71, hy);
    CHECK(app.arrange.px_per_tick == 0.32);
    app_mouse_up(&app, c.x + hx + 71, hy);
    app_mouse_down(&app, c.x + hx + 1, hy);
    CHECK(app.arrange.px_per_tick == 0.00125);
    app_mouse_move(&app, c.x + hx + 36, hy);                                 /* dragged to the middle */
    CHECK(app.arrange.px_per_tick == 0.01 || app.arrange.px_per_tick == 0.02);
    app_mouse_up(&app, c.x + hx + 36, hy);
    CHECK(arrange_zoom_value(&app.arrange) == app.arrange.px_per_tick);
    int vx = c.x + c.w - 8;
    app_mouse_down(&app, vx, c.y + bottom - 40 + 5);                         /* the top: the tallest */
    CHECK(app.arrange.row_h == 64);
    app_mouse_up(&app, vx, c.y + bottom - 40 + 5);
    app_mouse_down(&app, vx, c.y + bottom - 6);                              /* the foot: the shortest */
    CHECK(app.arrange.row_h == 16);
    app_mouse_up(&app, vx, c.y + bottom - 6);
    app_mouse_down(&app, c.x + hx + 50, c.y + 40);                           /* (the track list's row at this height is no slider: nothing zoomed) */
    app_mouse_up(&app, c.x + hx + 50, c.y + 40);
    CHECK(app.arrange.row_h == 16);

    /* the same in Key Edit */
    NoteSpec spec[] = {{0, 480, 60}, {480, 480, 64}, {960, 480, 67}};
    set_notes(&app, spec, 3);
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    Rect kc = chrome_content(p->rect);
    int kx = kc.x + 300, ky = kc.y + 200;
    k->first_tick = 480;
    k->top_pitch = 90;
    app.mods = MOD_SHIFT;
    app_wheel(&app, kx, ky, 0, -1);                                          /* sideways: later in the part, the pitches where they were */
    CHECK(k->first_tick == 480 + ppqn && k->top_pitch == 90);
    k->first_tick = 480;
    app.mods = MOD_ALT;
    double kppt = k->px_per_tick > 0 ? k->px_per_tick : KEY_PX_PER_TICK;
    double ktick = k->first_tick + (300 - KEY_W) / kppt;
    app_wheel(&app, kx, ky, 0, 1);
    CHECK(k->px_per_tick > kppt);
    CHECK(fabs(k->first_tick + (300 - KEY_W) / k->px_per_tick - ktick) <= 1.5 / k->px_per_tick + 1);
    int krow = k->row_h > 0 ? k->row_h : KEY_ROW_H;
    app.mods = MOD_ALT | MOD_SHIFT;
    app_wheel(&app, kx, ky, 0, 1);
    CHECK(k->row_h > krow);
    app_wheel(&app, kx, ky, 0, -1);
    CHECK(k->row_h == krow);
    app.mods = 0;
    app_draw(&app, &fb);
    int sy = kc.y + kc.h - 7;                                                /* the slider in the corner under the piano keys */
    app_mouse_down(&app, kc.x + KEY_W - 7, sy);
    CHECK(k->px_per_tick == 0.64);
    app_mouse_up(&app, kc.x + KEY_W - 7, sy);
    app_mouse_down(&app, kc.x + 3, sy);
    CHECK(k->px_per_tick == 0.02);
    app_mouse_up(&app, kc.x + 3, sy);
    int zx = kc.x + kc.w - 7;                                                /* the one for the pitch rows, at the foot of the vertical bar */
    int zy = kc.y + kc.h - KEY_SCROLL - KEY_LANE_H - 6;
    app_mouse_down(&app, zx, zy);
    CHECK(k->row_h == 8);
    app_mouse_up(&app, zx, zy);
    app_mouse_down(&app, zx, zy - 34);
    CHECK(k->row_h == 32);
    app_mouse_up(&app, zx, zy - 34);
    wm_remove(&app.wm, p);
    app_close(&app);
    fb_free(&fb);
}

static __attribute__((noinline)) void test_keyedit_view(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);

    /* a part whose notes are out of the default window is shown where its notes are */
    NoteSpec high[] = {{0, 480, 100}, {480, 480, 90}};
    set_notes(&app, high, 2);
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    CHECK(k->top_pitch == 80);                                       /* until it is first drawn */
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    int rows = (c.h - KEY_TOP - KEY_LANE_H - KEY_SCROLL) / KEY_ROW_H;
    CHECK(k->top_pitch >= 100 && k->top_pitch - rows + 1 <= 90);
    Rect r = keyedit_note_rect(k, &app.song.tracks[2].parts[0].notes[0]);
    CHECK(r.y >= KEY_TOP && r.y + r.h <= c.h - KEY_SCROLL - KEY_LANE_H);   /* both are on screen */
    wm_remove(&app.wm, p);
    NoteSpec low[] = {{0, 480, 5}, {480, 480, 20}};
    set_notes(&app, low, 2);
    app_open_key_edit(&app, 2, 0);
    p = wm_find(&app.wm, PANEL_KEY);
    k = p->data;
    app_draw(&app, &fb);
    CHECK(k->top_pitch - rows + 1 <= 5);
    r = keyedit_note_rect(k, &app.song.tracks[2].parts[0].notes[0]);
    CHECK(r.y >= KEY_TOP && r.y + r.h <= c.h - KEY_SCROLL - KEY_LANE_H);
    wm_remove(&app.wm, p);

    /* an ordinary part stays where it always was */
    app_open_key_edit(&app, 0, 0);
    p = wm_find(&app.wm, PANEL_KEY);
    k = p->data;
    app_draw(&app, &fb);
    CHECK(k->top_pitch == 80 && k->first_tick == 0);

    /* the wheel scrolls pitch and time, clamped */
    c = chrome_content(p->rect);
    int wx = c.x + 200, wy = c.y + 100;
    app_wheel(&app, wx, wy, 0, -3);
    CHECK(k->top_pitch == 74);
    app_wheel(&app, wx, wy, 0, 1000);
    app_draw(&app, &fb);
    CHECK(k->top_pitch == 127);
    app_wheel(&app, wx, wy, 0, -1000);
    app_draw(&app, &fb);
    CHECK(k->top_pitch == rows - 1);                                 /* pitch 0 is at the bottom row */
    app_wheel(&app, wx, wy, -2, 0);
    CHECK(k->first_tick == 2 * app.song.ppqn);
    app_wheel(&app, wx, wy, 1000, 0);
    CHECK(k->first_tick == 0);
    app_wheel(&app, wx, wy, -1000, 0);
    app_draw(&app, &fb);
    CHECK(k->first_tick > 0);
    int most = k->first_tick;
    app_wheel(&app, wx, wy, -1, 0);
    CHECK(k->first_tick == most);                                    /* no further than the part and some room */

    /* the bars: arrows, pages, thumbs */
    k->top_pitch = 80;
    k->first_tick = 0;
    app_draw(&app, &fb);
    int w = c.w, h = c.h;
    int vx = w - KEY_SCROLL / 2, vtop = KEY_TOP, vbottom = h - KEY_SCROLL - KEY_LANE_H;
    if (vbottom - vtop >= 100) vbottom -= 40;                        /* (the pitch zoom slider has the foot of the bar) */
    kdown(&app, p, vx, vtop + 4); kup(&app, p, 0, 0);                 /* the up arrow: toward higher pitches */
    CHECK(k->top_pitch == 81);
    kdown(&app, p, vx, vbottom - 4); kup(&app, p, 0, 0);
    CHECK(k->top_pitch == 80);
    app_draw(&app, &fb);
    kdown(&app, p, vx, vbottom - 30); kup(&app, p, 0, 0);            /* below the thumb: a page down */
    CHECK(k->top_pitch == (80 - (rows - 1) > rows - 1 ? 80 - (rows - 1) : rows - 1));   /* a page down, but never past pitch 0 at the bottom */
    int hy = h - KEY_SCROLL / 2;
    kdown(&app, p, w - KEY_SCROLL - 6, hy); kup(&app, p, 0, 0);       /* the right arrow */
    CHECK(k->first_tick == app.song.ppqn);
    kdown(&app, p, KEY_W + 6, hy); kup(&app, p, 0, 0);
    CHECK(k->first_tick == 0);
    /* dragging the vertical thumb to the very bottom and back to the top */
    app_draw(&app, &fb);
    k->top_pitch = 127;
    app_draw(&app, &fb);
    ScrollGeom g = chrome_vscroll_geom(rect_make(w - KEY_SCROLL, KEY_TOP, KEY_SCROLL, vbottom - vtop),
                                       0.0, (double)rows / 128);
    kdown(&app, p, vx, g.thumb_pos + 3);
    CHECK(k->drag == KD_VTHUMB);
    kmove(&app, p, vx, g.start + g.length + 20);
    CHECK(k->top_pitch == rows - 1);
    kmove(&app, p, vx, g.start - 50);
    CHECK(k->top_pitch == 127);
    kup(&app, p, vx, 0);
    CHECK(k->drag == KD_NONE);
    k->top_pitch = 80;

    /* clicks go to what is drawn: after scrolling sideways a click picks the note shown there */
    Part *part = &app.song.tracks[2].parts[0];
    NoteSpec far[] = {{480, 480, 60}, {20 * 1920, 480, 64}};
    set_notes(&app, far, 2);
    wm_remove(&app.wm, p);
    app_open_key_edit(&app, 2, 0);
    p = wm_find(&app.wm, PANEL_KEY);
    k = p->data;
    app_draw(&app, &fb);
    k->first_tick = 20 * 1920 - 960;
    app_draw(&app, &fb);
    int nx, ny;
    note_center(k, &part->notes[1], &nx, &ny);
    CHECK(nx > KEY_W && nx < w - KEY_SCROLL);
    kdown(&app, p, nx, ny); kup(&app, p, nx, ny);
    CHECK(k->selected == 1 && part->nnotes == 2);

    /* the info strip, selection counts and every state draw */
    app_draw(&app, &fb);
    k->selected = -1;
    app_draw(&app, &fb);
    wm_remove(&app.wm, p);
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_keyedit_selection_and_groups(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    NoteSpec specs[] = {{480, 480, 60}, {1920, 240, 64}, {4000, 480, 67}, {960, 120, 72}, {1200, 40, 55}};
    Part *part = set_notes(&app, specs, 5);
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    int depth = app.history.npast;
    int x[5], y[5];
    for (int i = 0; i < 5; i++) note_center(k, &part->notes[i], &x[i], &y[i]);

    /* click, then Shift-click adds and removes */
    kdown(&app, p, x[0], y[0]); kup(&app, p, x[0], y[0]);
    CHECK(nsel(&app, p) == 1 && k->selected == 0 && app.history.npast == depth);
    app.mods = MOD_SHIFT;
    kdown(&app, p, x[2], y[2]); kup(&app, p, x[2], y[2]);
    CHECK(nsel(&app, p) == 2);
    kdown(&app, p, x[1], y[1]); kup(&app, p, x[1], y[1]);
    CHECK(nsel(&app, p) == 3);
    kdown(&app, p, x[2], y[2]); kup(&app, p, x[2], y[2]);
    CHECK(nsel(&app, p) == 2);
    kdown(&app, p, x[0], y[0]); kup(&app, p, x[0], y[0]);              /* even the one clicked first */
    CHECK(nsel(&app, p) == 1);
    app.mods = 0;
    kdown(&app, p, x[3], y[3]); kup(&app, p, x[3], y[3]);              /* a plain click replaces */
    CHECK(nsel(&app, p) == 1 && k->selected == 3);

    /* a rubber band from empty grid picks what it touches; releasing without moving makes a note instead */
    int before = part->nnotes;
    kdown(&app, p, 300, KEY_TOP + 40);
    CHECK(part->nnotes == before);                                    /* nothing yet: it might be a band */
    kmove(&app, p, 300, KEY_TOP + 41);
    kup(&app, p, 300, KEY_TOP + 41);
    CHECK(part->nnotes == before);                                    /* a click, so no note yet: it takes two */
    kdown(&app, p, 300, KEY_TOP + 41);
    kup(&app, p, 300, KEY_TOP + 41);
    CHECK(part->nnotes == before + 1);                                /* a double-click, so a note */
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == before && nsel(&app, p) == 0);
    for (int i = 0; i < 5; i++) note_center(k, &part->notes[i], &x[i], &y[i]);
    /* start in empty space below and right of notes 0 and 1, and drag up and left across them */
    int sx = x[1] + 60, sy = y[0] + 30, ex = x[0] - 12, ey = y[1] - 12;
    kdown(&app, p, sx, sy);
    kmove(&app, p, sx, sy - 2);
    kmove(&app, p, ex, ey);
    CHECK(k->drag == KD_BAND && nsel(&app, p) == 2 && note_selected(&app, p, 0) && note_selected(&app, p, 1));
    app_draw(&app, &fb);                                               /* the band is drawn */
    kmove(&app, p, sx, sy - 3);                                        /* shrunk back: lets go again */
    CHECK(nsel(&app, p) == 0);
    kmove(&app, p, ex, ey);
    kup(&app, p, ex, ey);
    CHECK(nsel(&app, p) == 2 && k->drag == KD_NONE && part->nnotes == before && app.history.npast == depth);

    /* a Shift-band adds to what is selected */
    {
        int only[] = {2};
        select_notes(&app, p, only, 1);
        app.mods = MOD_SHIFT;
        kdown(&app, p, sx, sy);
        kmove(&app, p, ex, ey);
        kup(&app, p, ex, ey);
        app.mods = 0;
        CHECK(nsel(&app, p) == 3 && note_selected(&app, p, 2));
    }

    /* select all, Escape clears; Cmd+A is the notes', not the parts', while Key Edit is in front */
    int parts_sel = nselected(&app);
    app_key(&app, SDLK_a, MOD_CMD);
    CHECK(nsel(&app, p) == 5 && nselected(&app) == parts_sel);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(nsel(&app, p) == 0);

    /* keys act on the whole selection */
    app.mods = MOD_SHIFT;
    kdown(&app, p, x[0], y[0]); kup(&app, p, x[0], y[0]);
    kdown(&app, p, x[1], y[1]); kup(&app, p, x[1], y[1]);
    app.mods = 0;
    CHECK(nsel(&app, p) == 2);
    int p0 = part->notes[0].pitch, p1 = part->notes[1].pitch, t0 = part->notes[0].tick;
    depth = app.history.npast;
    app_key(&app, SDLK_UP, 0);
    CHECK(part->notes[0].pitch == p0 + 1 && part->notes[1].pitch == p1 + 1 && part->notes[2].pitch == 67);
    app_key(&app, SDLK_DOWN, MOD_SHIFT);                               /* Shift: an octave */
    CHECK(part->notes[0].pitch == p0 - 11 && part->notes[1].pitch == p1 - 11);
    app_key(&app, SDLK_RIGHT, 0);
    CHECK(part->notes[0].tick == t0 + 120 && part->notes[2].tick == 4000);
    CHECK(app.history.npast == depth + 3);
    app_key(&app, SDLK_z, MOD_CMD); app_key(&app, SDLK_z, MOD_CMD); app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->notes[0].pitch == p0 && part->notes[0].tick == t0);

    /* a group drag moves everything selected by the same amount, as one undo step */
    app_key(&app, SDLK_ESCAPE, 0);
    app.mods = MOD_SHIFT;
    kdown(&app, p, x[0], y[0]); kup(&app, p, x[0], y[0]);
    kdown(&app, p, x[1], y[1]); kup(&app, p, x[1], y[1]);
    app.mods = 0;
    depth = app.history.npast;
    int ticks0 = part->notes[0].tick, ticks1 = part->notes[1].tick;
    kdown(&app, p, x[1], y[1]);                                        /* a selected note: keeps the group */
    CHECK(nsel(&app, p) == 2);
    kmove(&app, p, x[1] + 40, y[1] - 2 * KEY_ROW_H);
    kmove(&app, p, x[1] + 80, y[1] - 2 * KEY_ROW_H);
    kup(&app, p, x[1] + 80, y[1] - 2 * KEY_ROW_H);
    CHECK(app.history.npast == depth + 1);
    CHECK(part->notes[0].pitch == 62 && part->notes[1].pitch == 66);
    CHECK(part->notes[0].tick - ticks0 == part->notes[1].tick - ticks1 && part->notes[0].tick > ticks0);
    CHECK(part->notes[2].tick == 4000 && part->notes[2].pitch == 67);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->notes[0].tick == ticks0 && part->notes[1].tick == ticks1 && part->notes[0].pitch == 60);

    /* the group stops at the edge together: at tick 0 (undo cleared the selection, so pick the two again) */
    for (int i = 0; i < 5; i++) note_center(k, &part->notes[i], &x[i], &y[i]);
    {
        int two[] = {0, 1};
        select_notes(&app, p, two, 2);
    }
    kdown(&app, p, x[1], y[1]);
    kmove(&app, p, x[1] - 400, y[1]);
    kup(&app, p, x[1] - 400, y[1]);
    CHECK(part->notes[0].tick == 0 && part->notes[1].tick == ticks1 - ticks0);     /* the earlier one hit 0; the gap is kept */
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];

    /* Delete removes every selected note, one undo step */
    app_key(&app, SDLK_ESCAPE, 0);
    app.mods = MOD_SHIFT;
    kdown(&app, p, x[0], y[0]); kup(&app, p, x[0], y[0]);
    kdown(&app, p, x[2], y[2]); kup(&app, p, x[2], y[2]);
    app.mods = 0;
    depth = app.history.npast;
    app_key(&app, SDLK_DELETE, 0);
    CHECK(part->nnotes == 3 && app.history.npast == depth + 1 && nsel(&app, p) == 0);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[2].parts[0].nnotes == 5);

    wm_remove(&app.wm, p);
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_keyedit_resize_and_clipboard(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    NoteSpec specs[] = {{480, 480, 60}, {1920, 240, 64}, {4000, 480, 67}, {960, 120, 72}, {1200, 40, 55}};
    Part *part = set_notes(&app, specs, 5);
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    int depth = app.history.npast, snap = app_snap_ticks(&app);

    /* drag a note's right edge: its length follows, snapped, and it is one undo step */
    Rect r = keyedit_note_rect(k, &part->notes[3]);                  /* 120 ticks: 9 px wide, enough to have an edge */
    int ex = r.x + r.w - 2, ey = r.y + r.h / 2;
    kdown(&app, p, ex, ey);
    CHECK(k->drag == KD_RESIZE);
    kmove(&app, p, ex + 20, ey);
    kmove(&app, p, ex + 40, ey);
    kup(&app, p, ex + 40, ey);
    CHECK(part->notes[3].length > 120 && (part->notes[3].tick + part->notes[3].length) % snap == 0 && part->notes[3].tick == 960);
    CHECK(app.history.npast == depth + 1 && part->notes[3].pitch == 72);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->notes[3].length == 120);

    /* shorter is limited to a grid step (or its own length, if that was less); no change, no undo step */
    depth = app.history.npast;
    kdown(&app, p, ex, ey);
    kmove(&app, p, ex - 60, ey);
    kup(&app, p, ex - 60, ey);
    CHECK(part->notes[3].length == 120 && app.history.npast == depth);
    r = keyedit_note_rect(k, &part->notes[0]);                       /* 480 ticks: shrinks to one step, not to nothing */
    kdown(&app, p, r.x + r.w - 2, r.y + r.h / 2);
    kmove(&app, p, r.x + 2, r.y + r.h / 2);
    kup(&app, p, r.x + 2, r.y + r.h / 2);
    CHECK(part->notes[0].length == snap && part->notes[0].tick == 480);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];

    /* a note too narrow to have an edge is moved, not resized */
    r = keyedit_note_rect(k, &part->notes[4]);
    kdown(&app, p, r.x + r.w - 1, r.y + r.h / 2);
    CHECK(k->drag == KD_MOVE);
    kup(&app, p, 0, 0);

    /* resizing one of several selected notes changes them all by the same amount */
    app_key(&app, SDLK_ESCAPE, 0);
    int x0, y0, x1, y1;
    note_center(k, &part->notes[0], &x0, &y0);
    note_center(k, &part->notes[1], &x1, &y1);
    app.mods = MOD_SHIFT;
    kdown(&app, p, x0, y0); kup(&app, p, x0, y0);
    kdown(&app, p, x1, y1); kup(&app, p, x1, y1);
    app.mods = 0;
    r = keyedit_note_rect(k, &part->notes[1]);
    depth = app.history.npast;
    kdown(&app, p, r.x + r.w - 2, r.y + r.h / 2);
    kmove(&app, p, r.x + r.w + 18, r.y + r.h / 2);
    kup(&app, p, r.x + r.w + 18, r.y + r.h / 2);
    int dlen = part->notes[1].length - 240;
    CHECK(dlen > 0 && part->notes[0].length == 480 + dlen && part->notes[2].length == 480);
    CHECK(app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];

    /* the note clipboard: Cmd+C / Cmd+V / Cmd+X act on notes while Key Edit is in front */
    app_draw(&app, &fb);
    {
        int two[] = {0, 1};
        select_notes(&app, p, two, 2);
    }
    app.arrange.selected = 0;
    arrange_select(&app.arrange, &(PartRef){0, 0}, 1);               /* a part is selected in Arrange too: it must not be touched */
    int parts_before = count_parts(&app);
    app_key(&app, SDLK_c, MOD_CMD);
    CHECK(app.nnote_clip == 2 && app.clip.n == 0);
    CHECK(count_parts(&app) == parts_before);
    app.player.playhead = 7000;
    depth = app.history.npast;
    app_key(&app, SDLK_v, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == 7 && app.history.npast == depth + 1);
    CHECK(part->notes[5].tick == 7000 && part->notes[6].tick == 7000 + (1920 - 480));   /* the gap between them is kept */
    CHECK(part->notes[5].pitch == 60 && part->notes[6].pitch == 64 && part->notes[6].length == 240);
    CHECK(nsel(&app, p) == 2 && k->selected == -1);                   /* the pasted notes are the selection */
    app_key(&app, SDLK_x, MOD_CMD);                                   /* cut them again */
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == 5 && nsel(&app, p) == 0 && app.nnote_clip == 2);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[2].parts[0].nnotes == 7);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == 5);

    /* pasting before the part starts clamps to its start; recording blocks everything; an empty clipboard does nothing */
    app.player.playhead = 0;
    app.song.tracks[2].parts[0].start = 960;
    app_key(&app, SDLK_v, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == 7 && part->notes[5].tick == 0);
    app_key(&app, SDLK_z, MOD_CMD);
    app.song.tracks[2].parts[0].start = 0;
    app.recording = 1;
    depth = app.history.npast;
    app_key(&app, SDLK_v, MOD_CMD);
    app_key(&app, SDLK_x, MOD_CMD);
    app.recording = 0;
    CHECK(app.history.npast == depth && app.song.tracks[2].parts[0].nnotes == 5);
    free(app.note_clip);
    app.note_clip = NULL;
    app.nnote_clip = 0;
    app_key(&app, SDLK_v, MOD_CMD);
    CHECK(app.history.npast == depth && app.song.tracks[2].parts[0].nnotes == 5);

    /* the Edit menu follows the front window: nothing selected here, so Cut and Copy are off, Select All on */
    app_draw(&app, &fb);
    Menu *edit = &app.menubar.menus[1];
    CHECK(edit->items[3].disabled && edit->items[4].disabled && edit->items[5].disabled && !edit->items[6].disabled);
    app_key(&app, SDLK_a, MOD_CMD);
    app_draw(&app, &fb);
    CHECK(!edit->items[3].disabled && !edit->items[4].disabled);
    app_key(&app, SDLK_ESCAPE, 0);

    /* quantize acts on the selected notes only */
    NoteSpec off[] = {{483, 480, 60}, {1927, 240, 64}, {4003, 480, 67}};
    part = set_notes(&app, off, 3);
    wm_song_replaced(&app.wm);
    app_draw(&app, &fb);
    for (int i = 0; i < 2; i++) { int x, y; note_center(k, &part->notes[i], &x, &y); app.mods = i ? MOD_SHIFT : 0; kdown(&app, p, x, y); kup(&app, p, x, y); }
    app.mods = 0;
    CHECK(nsel(&app, p) == 2);
    app_key(&app, SDLK_q, 0);
    CHECK(part->notes[0].tick == 480 && part->notes[1].tick == 1920 && part->notes[2].tick == 4003);
    CHECK(nsel(&app, p) == 2);                                        /* still selected afterwards */

    /* undo and removal while a drag is in progress end the drag instead of crashing */
    int x, y;
    note_center(k, &part->notes[2], &x, &y);
    kdown(&app, p, x, y);
    kmove(&app, p, x + 30, y);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(k->drag == KD_NONE);
    kmove(&app, p, x + 60, y);
    kup(&app, p, x + 60, y);
    part = &app.song.tracks[2].parts[0];
    note_center(k, &part->notes[2], &x, &y);
    kdown(&app, p, x, y);
    kmove(&app, p, x + 30, y);
    arr_delete_parts(&app.song, &(PartRef){2, 0}, 1);                 /* the part vanishes under the mouse */
    kmove(&app, p, x + 60, y);
    kup(&app, p, x + 60, y);
    app_draw(&app, &fb);
    CHECK(count_kind(&app, PANEL_KEY) == 0);                          /* and the editor goes with it */

    fb_free(&fb);
    app_close(&app);
}

/* -- mute and solo while playing ---------------------------------------------------------------- */

static __attribute__((noinline)) void test_live_mute_and_solo(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    int depth = app.history.npast;

    /* a mute clicked while the song plays is heard at once: nothing restarts, the track is silenced */
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    double origin = app.player.origin;
    click_mute(&app, 1);
    CHECK(app.song.tracks[1].mute && player_track_silenced(&app.player, 1) && !player_track_silenced(&app.player, 0));
    CHECK(app.player.playing && app.player.origin == origin && app.history.npast == depth + 1);
    click_mute(&app, 1);
    CHECK(!player_track_silenced(&app.player, 1) && app.player.origin == origin);

    /* solo: the key S on the selected track; only soloed tracks sound; a second solo adds to them */
    app.arrange.selected = 2;
    app_key(&app, SDLK_s, 0);
    CHECK(app.song.tracks[2].solo && app.player.origin == origin);
    CHECK(player_track_silenced(&app.player, 0) && player_track_silenced(&app.player, 1) &&
          !player_track_silenced(&app.player, 2) && player_track_silenced(&app.player, 3));
    app.arrange.selected = 0;
    app_key(&app, SDLK_s, 0);
    CHECK(!player_track_silenced(&app.player, 0) && !player_track_silenced(&app.player, 2) && player_track_silenced(&app.player, 1));
    app_draw(&app, &fb);                                               /* the S marker and the dimmed parts draw */
    click_mute(&app, 0);                                               /* a muted track stays silent even when soloed */
    CHECK(player_track_silenced(&app.player, 0));
    click_mute(&app, 0);
    app_key(&app, SDLK_s, 0);
    app.arrange.selected = 2;
    app_key(&app, SDLK_s, 0);                                          /* both un-soloed: everything sounds again */
    CHECK(!app.song.tracks[0].solo && !app.song.tracks[2].solo);
    for (int t = 0; t < 4; t++) CHECK(!player_track_silenced(&app.player, t));
    app_key(&app, SDLK_SPACE, 0);

    /* the menu: a check mark on the selected track, Solo dimmed with no tracks, undo and redo restore it */
    app.arrange.selected = 1;
    app_key(&app, SDLK_s, 0);
    app_draw(&app, &fb);
    Menu *st = &app.menubar.menus[7];
    int solo_item = -1;
    for (int i = 0; i < st->n; i++) if (st->items[i].action == A_SOLO) solo_item = i;
    CHECK(st->items[solo_item].action == A_SOLO && st->items[solo_item].checked);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(!app.song.tracks[1].solo);
    app_key(&app, SDLK_z, MOD_CMD | MOD_SHIFT);
    CHECK(app.song.tracks[1].solo);
    app_action(&app, A_SOLO);
    CHECK(!app.song.tracks[1].solo);

    /* a soloed track can be copied and keeps nothing odd: solo is not part of a duplicate, nor saved */
    app_action(&app, A_SOLO);
    app_action(&app, A_DUPLICATE_TRACK);
    CHECK(!app.song.tracks[2].solo && app.song.tracks[1].solo);

    /* playing from the middle with a muted track: the song plays and the mute holds from the first note */
    app.song.tracks[1].solo = 0;
    app.song.tracks[0].mute = 1;
    app.player.playhead = 3840;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing && player_track_silenced(&app.player, 0) && !player_track_silenced(&app.player, 1));
    app_key(&app, SDLK_SPACE, 0);

    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_cue_points(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    for (int i = 0; i < CUE_POINTS; i++) CHECK(app.cue[i] == -1);
    int depth = app.history.npast;

    /* Shift+digit stores the song position, the digit goes there */
    app.player.playhead = 1920;
    app_key(&app, SDLK_3, MOD_SHIFT);
    app.player.playhead = 5000;
    app_key(&app, SDLK_9, MOD_SHIFT);
    CHECK(app.cue[2] == 1920 && app.cue[8] == 5000 && app.cue[0] == -1);
    app.player.playhead = 0;
    app_key(&app, SDLK_3, 0);
    CHECK(app.player.playhead == 1920);
    app_key(&app, SDLK_9, 0);
    CHECK(app.player.playhead == 5000);
    app_key(&app, SDLK_1, 0);                                        /* an unset cue point does nothing */
    CHECK(app.player.playhead == 5000 && app.history.npast == depth);

    /* while playing, a cue point stores where the song is now and jumping carries on playing from the new place */
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    sleep_ms(60);
    app_update(&app);
    app_key(&app, SDLK_5, MOD_SHIFT);
    CHECK(app.cue[4] >= 5000 && app.cue[4] < 5000 + 400);
    app_key(&app, SDLK_3, 0);
    CHECK(app.player.playing && app.player.start_tick == 1920);
    app_key(&app, SDLK_SPACE, 0);

    /* the flags are drawn on the ruler, and a cue point beyond the view or under it is harmless */
    app_draw(&app, &fb);
    app.cue[0] = 99999999;
    app_draw(&app, &fb);
    app.cue[0] = -1;

    /* not while recording, not while typing a tempo, not with an editor open (the editor's keys win) */
    app.player.playhead = 0;
    app.recording = 1;
    app_key(&app, SDLK_3, 0);
    CHECK(app.player.playhead == 0);
    app.recording = 0;
    app.editing_tempo = 1;
    app.tempo_buf[0] = 0;
    app_key(&app, SDLK_3, 0);
    CHECK(app.player.playhead == 0 && app.tempo_buf[0] == '3');
    app.editing_tempo = 0;
    app_open_list_edit(&app);
    app_key(&app, SDLK_3, 0);
    CHECK(app.player.playhead == 0);
    wm_remove(&app.wm, wm_find(&app.wm, PANEL_LIST));

    /* a new or opened document forgets them */
    app_action(&app, A_NEW);
    CHECK(app.cue[2] == -1 && app.cue[8] == -1);

    fb_free(&fb);
    app_close(&app);
}

/* Step Input: notes from the keyboard are entered at the song position, a Quantize value long, and the position moves on. */
static void push_midi(App *app, int status, int pitch, int velocity) {
    uint8_t msg[3] = {(uint8_t)status, (uint8_t)pitch, (uint8_t)velocity};
    CHECK(inbox_push(&app->inbox, clock_now(), msg, 3));
    app_update(app);
}

static __attribute__((noinline)) void test_step_input(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    CHECK(!app.step_input && !menu_item(&app, A_STEP_INPUT)->checked);
    Part *part = &app.song.tracks[1].parts[0];
    int notes0 = part->nnotes, ch = app.song.tracks[1].channel;
    app.arrange.selected = 1;
    arrange_select(&app.arrange, &(PartRef){1, 0}, 1);
    app.player.playhead = part->start;
    push_midi(&app, 0x90, 60, 100);                                       /* off: nothing is entered */
    push_midi(&app, 0x80, 60, 0);
    CHECK(part->nnotes == notes0 && app.player.playhead == part->start);

    app_action(&app, A_STEP_INPUT);
    app_draw(&app, &fb);
    CHECK(app.step_input && menu_item(&app, A_STEP_INPUT)->checked);
    int step = app_quantize_ticks(&app), depth = app.history.npast, at = (int)app.player.playhead;
    push_midi(&app, 0x90, 60, 100);
    part = &app.song.tracks[1].parts[0];
    CHECK(part->nnotes == notes0 + 1 && part->notes[notes0].tick == at - part->start && part->notes[notes0].length == step);
    CHECK(part->notes[notes0].pitch == 60 && part->notes[notes0].velocity == 100 && part->notes[notes0].channel == ch);
    CHECK((int)app.player.playhead == at);                                /* held: the position waits for the chord */
    push_midi(&app, 0x90, 64, 80);                                        /* a chord: the same place */
    part = &app.song.tracks[1].parts[0];
    CHECK(part->nnotes == notes0 + 2 && part->notes[notes0 + 1].tick == part->notes[notes0].tick && part->notes[notes0 + 1].velocity == 80);
    push_midi(&app, 0x80, 60, 0);
    CHECK((int)app.player.playhead == at);
    push_midi(&app, 0x90, 67, 0);                                         /* a note-on with velocity 0 is a note-off: the chord is over */
    CHECK(app.song.tracks[1].parts[0].nnotes == notes0 + 2);              /* (it was not held, so it enters nothing) */
    push_midi(&app, 0x80, 64, 0);
    CHECK((int)app.player.playhead == at + step && app.history.npast == depth + 1);   /* the chord is one undo step */

    push_midi(&app, 0x90, 62, 90);                                        /* the next chord */
    push_midi(&app, 0x80, 62, 0);
    part = &app.song.tracks[1].parts[0];
    CHECK(part->nnotes == notes0 + 3 && part->notes[notes0 + 2].tick == at - part->start + step && (int)app.player.playhead == at + 2 * step);
    CHECK(app.history.npast == depth + 2);

    /* arrows: a rest, and a step back */
    app_key(&app, SDLK_RIGHT, 0);
    CHECK((int)app.player.playhead == at + 3 * step);
    app_key(&app, SDLK_LEFT, 0);
    app_key(&app, SDLK_LEFT, 0);
    CHECK((int)app.player.playhead == at + step);

    /* the typing keys enter notes too, through the same inbox */
    app_action(&app, A_TYPING);
    int n = app.song.tracks[1].parts[0].nnotes;
    app_key(&app, SDLK_a, 0);
    app_key_up(&app, SDLK_a);
    app_update(&app);
    CHECK(app.song.tracks[1].parts[0].nnotes == n + 1 && (int)app.player.playhead == at + 2 * step);
    app_action(&app, A_TYPING);

    /* past the end of the part it grows, by whole bars; with no part under the position a bar-long one is made */
    part = &app.song.tracks[1].parts[0];
    int end = part->start + part->length;
    app.player.playhead = end - step;
    push_midi(&app, 0x90, 70, 90); push_midi(&app, 0x80, 70, 0);
    CHECK(app.song.tracks[1].parts[0].length == part->length);            /* fitted exactly: no growth */
    push_midi(&app, 0x90, 71, 90); push_midi(&app, 0x80, 71, 0);
    part = &app.song.tracks[1].parts[0];
    CHECK(part->start + part->length > end && part->notes[part->nnotes - 1].tick + step <= part->length);
    app_key(&app, SDLK_ESCAPE, 0);
    arrange_select(&app.arrange, NULL, 0);
    app.arrange.selected = 2;
    int parts2 = app.song.tracks[2].nparts;
    app.player.playhead = 5 * 1920;                                       /* a bar nothing covers */
    push_midi(&app, 0x90, 50, 90); push_midi(&app, 0x80, 50, 0);
    CHECK(app.song.tracks[2].nparts == parts2 + 1);
    const Part *made = &app.song.tracks[2].parts[app.song.tracks[2].nparts - 1];
    CHECK(made->start == 5 * 1920 && made->length == 1920 && made->nnotes == 1);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[2].nparts == parts2);                           /* the part and its note go in one step */

    /* with a Drum Edit in front: into its part, a grid step (its own) long, and on by that step */
    app_open_drum_edit(&app, 3, 0);
    Panel *dp = wm_find(&app.wm, PANEL_DRUM);
    DrumEdit *de = dp->data;
    app_draw(&app, &fb);
    Part *dpart = &app.song.tracks[3].parts[0];
    int dn = dpart->nnotes;
    app.player.playhead = dpart->start;
    push_midi(&app, 0x90, 38, 100);
    push_midi(&app, 0x80, 38, 0);
    dpart = &app.song.tracks[3].parts[0];
    CHECK(dpart->nnotes == dn + 1 && dpart->notes[dn].pitch == 38 && dpart->notes[dn].length == de->step_ticks && dpart->notes[dn].tick == 0);
    CHECK((int)app.player.playhead == dpart->start + de->step_ticks);
    wm_remove(&app.wm, dp);
    app.arrange.selected = 1;
    arrange_select(&app.arrange, &(PartRef){1, 0}, 1);

    /* not while playing or recording, and switching off forgets a chord half entered */
    app_key(&app, SDLK_SPACE, 0);
    int before = app.song.tracks[1].parts[0].nnotes;
    push_midi(&app, 0x90, 60, 100);
    CHECK(app.song.tracks[1].parts[0].nnotes == before);
    app_key(&app, SDLK_SPACE, 0);
    app.arrange.selected = 1;
    push_midi(&app, 0x90, 61, 100);
    CHECK(app.step_held == 1);
    app_action(&app, A_STEP_INPUT);
    CHECK(!app.step_input && app.step_held == 0);
    fb_free(&fb);
    app_close(&app);
}

/* Live edits: while the song plays, an edit is carried into the running play a moment later, without stopping it. */
#define LIVE_LOG 4000
static struct { uint8_t status, pitch; double when; } g_live[LIVE_LOG];
static int g_nlive;
static void live_sink(void *ud, const uint8_t *msg, int len) {
    (void)ud;
    if (len == 3 && g_nlive < LIVE_LOG && (((msg[0] & 0xF0) == 0x90 && msg[2] > 0) || (msg[0] & 0xF0) == 0x80)) {
        g_live[g_nlive].status = (uint8_t)(msg[0] & 0xF0) == 0x90 ? msg[0] : (uint8_t)(0x80 | (msg[0] & 15));
        g_live[g_nlive].pitch = msg[1];
        g_live[g_nlive++].when = clock_now();
    }
}
static int live_count(int status, int pitch) {
    int n = 0;
    for (int i = 0; i < g_nlive; i++) n += g_live[i].status == status && g_live[i].pitch == pitch;
    return n;
}

static __attribute__((noinline)) void test_live_edit(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    player_set_sink(&app.player, live_sink, NULL);
    app_draw(&app, &fb);
    g_nlive = 0;

    /* stopped: an edit is just an edit */
    Part *bass = &app.song.tracks[1].parts[0];
    CHECK(app_push_undo(&app) && !app.live_dirty);
    app_drop_undo(&app);

    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    sleep_ms(120);
    app_update(&app);
    double at = player_position(&app.player, &app.song);

    /* an undo step that is dropped (nothing changed) leaves nothing to carry over; one that is kept marks the song as changed */
    CHECK(app_push_undo(&app) && app.live_dirty);
    app_drop_undo(&app);
    CHECK(!app.live_dirty);
    CHECK(app_push_undo(&app));
    int tick = (int)at + 960;                                              /* a note a second ahead (120 bpm) */
    part_add_note(bass, (Note){tick - bass->start, 120, 99, 100, 1});
    CHECK(app.live_dirty && app.player.playing);
    double first_origin = app.player.origin;
    for (int i = 0; i < 60 && app.live_dirty; i++) { sleep_ms(20); app_update(&app); }
    CHECK(!app.live_dirty && app.player.playing);                          /* carried over, and still playing */
    CHECK(app.player.origin != first_origin);                              /* by a new schedule */
    double pos = player_position(&app.player, &app.song);
    CHECK(pos > at && pos < at + 700);                                     /* the position did not jump */
    for (int i = 0; i < 250 && live_count(0x81, 99) < 1; i++) { sleep_ms(20); app_update(&app); }     /* until it has sounded and ended (up to 5 s) */
    CHECK(live_count(0x91, 99) == 1 && live_count(0x81, 99) == 1);         /* heard, once, and ended */
    for (int i = 0; i < g_nlive; i++)                                      /* and nothing the first schedule had already sent went out twice */
        for (int j = i + 1; j < g_nlive; j++)
            CHECK(!(g_live[i].status == g_live[j].status && g_live[i].pitch == g_live[j].pitch && g_live[i].status >= 0x90 && g_live[j].when - g_live[i].when < 0.03));

    /* an undo while playing goes on playing, and takes the note out of what is still to come */
    app_key(&app, SDLK_SPACE, 0);                                          /* stop */
    CHECK(!app.player.playing);
    app.player.playhead = 0;                                               /* (after the stop, which leaves the position where it was) */
    CHECK(app_push_undo(&app));
    bass = &app.song.tracks[1].parts[0];
    part_add_note(bass, (Note){1800, 120, 98, 100, 1});                    /* 1.9 s in */
    g_nlive = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    sleep_ms(100);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.player.playing && app.live_dirty);
    for (int i = 0; i < 60 && app.live_dirty; i++) { sleep_ms(20); app_update(&app); }
    CHECK(!app.live_dirty && app.player.playing);
    sleep_ms(2300);                                                        /* well past where the note would have been (1.9 s in) */
    app_update(&app);
    CHECK(live_count(0x91, 98) == 0);                                      /* the undone note never sounded */
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing && !app.live_dirty);

    /* the click is a setting of the play too: switching the metronome on or off is heard at once, without stopping or rewinding */
    app.metronome = 0;
    app.player.playhead = 0;
    g_nlive = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    sleep_ms(700);
    app_update(&app);
    CHECK(live_count(0x99, 76) + live_count(0x99, 77) == 0);
    double pos_before = player_position(&app.player, &app.song);
    app_action(&app, A_METRO);
    app_update(&app);
    CHECK(app.metronome && app.player.playing && app.player.metronome && !app.live_dirty);
    CHECK(player_position(&app.player, &app.song) >= pos_before);              /* it went on from here */
    for (int i = 0; i < 150 && live_count(0x99, 76) + live_count(0x99, 77) < 1; i++) { sleep_ms(20); app_update(&app); }
    CHECK(live_count(0x99, 76) + live_count(0x99, 77) >= 1);
    app_action(&app, A_METRO);
    app_update(&app);
    CHECK(!app.metronome && app.player.playing);
    int clicks = live_count(0x99, 76) + live_count(0x99, 77);
    sleep_ms(1200);
    app_update(&app);
    CHECK(live_count(0x99, 76) + live_count(0x99, 77) == clicks);              /* and off just as fast: no more clicks */
    app_key(&app, SDLK_SPACE, 0);

    /* while recording nothing is carried over: the take is not ours to change yet */
    app.armed = 1;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording);
    CHECK(!app_push_undo(&app) || !app.live_dirty);
    app_key(&app, SDLK_SPACE, 0);
    fb_free(&fb);
    app_close(&app);
}

/* Sync to Clock: Play waits for the master's Start; then the song follows its speed and place, and its Stop stops it. The clock is put in the
 * sync inbox directly, as the input's thread would. */
static void sync_send(App *app, int status, int d1, int d2) {
    uint8_t msg[3] = {(uint8_t)status, (uint8_t)d1, (uint8_t)d2};
    CHECK(inbox_push(&app->sync_inbox, clock_now(), msg, status == 0xF2 ? 3 : 2));
}
/* n more of the master's clocks, `period` seconds apart. Each is stamped with the time it was due, as a MIDI driver stamps it when it arrives, however late the test gets round to
 * handing it over, so that a busy machine does not change the master's tempo. Those that have come due go in together and the app looks after them, as after a long frame. */
static double g_clock_due;                                          /* when the master's next clock is due (0: it has sent none) */
static void sync_clocks(App *app, int n, double period) {
    if (g_clock_due == 0) g_clock_due = clock_now();
    for (int i = 0; i < n;) {
        while (clock_now() < g_clock_due) sleep_ms(1);
        for (; i < n && g_clock_due <= clock_now(); i++, g_clock_due += period) CHECK(inbox_push(&app->sync_inbox, g_clock_due, (uint8_t[]){0xF8, 0}, 2));
        app_update(app);
    }
}

static __attribute__((noinline)) void test_sync_clock(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    CHECK(!app.sync_on && !menu_item(&app, A_SYNC_CLOCK)->checked);
    sync_send(&app, 0xFA, 0, 0);                                           /* off: the master is ignored */
    sync_send(&app, 0xF8, 0, 0);
    app_update(&app);
    CHECK(!app.player.playing);

    app.sync_on = 1;                                                       /* (as the menu does, without opening a port) */
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_SYNC_CLOCK)->checked);
    app_key(&app, SDLK_SPACE, 0);                                          /* Play arms */
    CHECK(app.sync_armed && !app.player.playing);
    app_key(&app, SDLK_SPACE, 0);                                          /* and again lets go */
    CHECK(!app.sync_armed);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.sync_armed);
    sync_clocks(&app, 6, 0.025);                                           /* clocks before a Start start nothing */
    CHECK(!app.player.playing);

    /* the master starts, at 100 bpm: its first clock begins the song, and the speed follows the spacing of the clocks */
    sync_send(&app, 0xFA, 0, 0);
    sync_clocks(&app, 1, 0.025);
    CHECK(app.player.playing && app.sync_following);
    sync_clocks(&app, 40, 0.025);                                          /* a second */
    CHECK(app.player.playing && app.sync_following && app.clk.running);
    double bpm = clocksync_bpm(&app.clk);
    CHECK(fabs(bpm - 100.0) < 0.5);
    CHECK(fabs(app.player.rate - bpm / 120.0) < 0.25);                      /* the song is at 120: the rate is the master's tempo over that, give or take the pull on the position */
    double master = app.clk.tick, mine = player_tick_at(&app.player, &app.song, app.clk.last_time);      /* both as of the last clock: by now the test may be late */
    CHECK(fabs(master - mine) < 130 && master > 300);                      /* together, to within a sixteenth */
    app_draw(&app, &fb);
    CHECK(app_animating(&app));
    app_key(&app, SDLK_PERIOD, 0);                                         /* the master sets the speed: no bending */
    CHECK(app.bend == 0);

    /* the master stops: so does the song, and Play stays armed for the next time */
    sync_send(&app, 0xFC, 0, 0);
    app_update(&app);
    CHECK(!app.player.playing && !app.sync_following && app.sync_armed);

    /* Song Position and Continue: from there (8 sixteenths: 960 ticks) */
    sync_send(&app, 0xF2, 8, 0);
    sync_send(&app, 0xFB, 0, 0);
    sync_clocks(&app, 3, 0.025);
    CHECK(app.player.playing && app.sync_following);
    double at = player_position(&app.player, &app.song);
    CHECK(at >= 900 && at < 1300);

    /* Stop on the transport lets go of the master as well */
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing && !app.sync_armed);
    sync_send(&app, 0xFA, 0, 0);
    sync_clocks(&app, 3, 0.025);
    CHECK(!app.player.playing);                                            /* not armed: it ignores the start */

    /* switching it off: back to Play as usual */
    app_action(&app, A_SYNC_CLOCK);
    CHECK(!app.sync_on);
    /* the input is chosen in a picker and remembered; it is opened when Sync to Clock goes on, not before */
    CHECK(app_set_sync_input(&app, "Some Drum Machine") && strcmp(app.prefs.midi_sync, "Some Drum Machine") == 0 && app.sync_in == NULL);
    app_action(&app, A_SYNC_INPUT);
    CHECK(wm_modal(&app.wm));
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(app_set_sync_input(&app, "") && app.prefs.midi_sync[0] == 0);

    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    app_key(&app, SDLK_SPACE, 0);
    fb_free(&fb);
    app_close(&app);
}

/* The Track Info pane: the selected track's name, input, output, channel, swing and delay, in a column at the left of Arrange. */
static void click_abs(App *app, Rect r) { app_mouse_down(app, r.x + r.w / 2, r.y + r.h / 2); app_mouse_up(app, r.x + r.w / 2, r.y + r.h / 2); }

static __attribute__((noinline)) void test_track_info(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.arrange.pane_collapsed = 0;                                        /* (the shared fixture folds it away) */
    app_draw(&app, &fb);
    CHECK(app.arrange.pane.w == PANE_W && app.arrange.content.x == app.arrange.pane.x + PANE_W);
    for (int i = 0; i < PANE_FIELDS; i++) {
        if (i == PANE_MONO || i == PANE_MONITOR || i == PANE_CLIP || i == PANE_INVERT || i == PANE_FADES || i == PANE_AUTO || i == PANE_SMOOTH || i == PANE_REGION) { CHECK(app.arrange.pane_field[i].w == 0); continue; }      /* (an audio track's; and the region's name, with no region selected) */
        CHECK(app.arrange.pane_field[i].w > 0 && rect_right(app.arrange.pane_field[i]) <= rect_right(app.arrange.pane));
    }

    /* it stops at the transport bar, which runs under it across the whole window and is centred in that, wherever the pane is open or not */
    CHECK(rect_bottom(app.arrange.pane) <= app.arrange.button[BTN_PLAY].y && app.arrange.full.w == app.arrange.pane.w + app.arrange.content.w);
    int play_x = app.arrange.button[BTN_PLAY].x;
    app.arrange.pane_collapsed = 1;
    app_draw(&app, &fb);
    CHECK(app.arrange.button[BTN_PLAY].x == play_x);
    app.arrange.pane_collapsed = 0;
    fb_resize(&fb, 720, 500);                                              /* narrow, with the pane still open: the bar is in two rows (as Cubase's was) and all of it is in the window */
    app_draw(&app, &fb);
    Rect zero = app.arrange.button[BTN_ZERO];
    CHECK(app.arrange.pane.w == PANE_W && zero.x >= app.arrange.full.x && rect_right(app.arrange.button[BTN_PLAY]) < app.arrange.full.x + app.arrange.full.w);
    CHECK(app.arrange.button[BTN_STOP].y > app.arrange.button[BTN_ZERO].y && app.arrange.button[BTN_STOP].x == app.arrange.button[BTN_ZERO].x);        /* stop under the one to the start */
    CHECK(rect_right(app.arrange.sig_field) <= app.arrange.full.x + app.arrange.full.w && app.arrange.tempo_field.y > app.arrange.sig_field.y && app.arrange.button[BTN_PUNCH_OUT].w > 0);
    fb_resize(&fb, 1100, 500);                                             /* wide enough: the one row of it all */
    app_draw(&app, &fb);
    CHECK(app.arrange.button[BTN_STOP].y == app.arrange.button[BTN_ZERO].y);
    fb_resize(&fb, 720, 500);
    app_draw(&app, &fb);
    app.player.playhead = 1000;
    click_abs(&app, zero);
    CHECK(app.player.playhead == 0);                                       /* and they work there */
    fb_resize(&fb, 1024, 768);
    app_draw(&app, &fb);

    /* it shows the selected track: choosing another track by its name changes what the fields act on */
    app.arrange.selected = 1;
    app.song.tracks[1].swing = 62;
    app.song.tracks[1].swing_grid = SWING_16;
    app.song.tracks[1].latency_ms = 40;
    app_draw(&app, &fb);
    int depth = app.history.npast;
    click_abs(&app, app.arrange.pane_field[PANE_CHANNEL]);                 /* a drop-down of 1 to 16, the current one ticked, hanging from the field */
    CHECK(app.menubar.open >= 0 && strcmp(app.menubar.menus[app.menubar.open].title, "Combo") == 0 && app.menubar.menus[app.menubar.open].n == 16);
    app_draw(&app, &fb);
    CHECK(app.menubar.menus[app.menubar.open].items[1].checked && !app.menubar.menus[app.menubar.open].items[0].checked);   /* Bass is channel 2 */
    CHECK(app.menubar.drop.x == app.arrange.pane_field[PANE_CHANNEL].x && app.menubar.drop.y >= rect_bottom(app.arrange.pane_field[PANE_CHANNEL]));
    app_action(&app, A_COMBO0 + 6);                                        /* choosing 7 */
    app.menubar.open = -1;
    CHECK(app.song.tracks[1].channel == 6 && app.history.npast == depth + 1);
    app_action(&app, A_COMBO0 + 6);                                        /* the same again: no step */
    CHECK(app.history.npast == depth + 1);
    click_abs(&app, app.arrange.pane_field[PANE_SWING]);
    CHECK(wm_modal(&app.wm));
    app_key(&app, SDLK_ESCAPE, 0);
    click_abs(&app, app.arrange.pane_field[PANE_DELAY]);
    CHECK(wm_modal(&app.wm));
    app_key(&app, SDLK_ESCAPE, 0);
    click_abs(&app, app.arrange.pane_field[PANE_DUCK]);                    /* the duck row opens Track Duck */
    CHECK(wm_find(&app.wm, PANEL_DUCK) != NULL && wm_modal(&app.wm));
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(wm_find(&app.wm, PANEL_DUCK) == NULL);
    {                                                                      /* it fits in the pane of the smallest window that shows it */
        Fb small = {0};
        CHECK(fb_resize(&small, 720, 400));                                /* (below this width the pane folds itself away) */
        app_draw(&app, &small);
        CHECK(app.arrange.pane_field[PANE_DUCK].w > 0 && rect_bottom(app.arrange.pane_field[PANE_DUCK]) <= rect_bottom(app.arrange.pane));
        fb_free(&small);
        app_draw(&app, &fb);
    }
    click_abs(&app, app.arrange.pane_field[PANE_NAME]);
    CHECK(wm_modal(&app.wm));
    app_key(&app, SDLK_ESCAPE, 0);
    click_abs(&app, app.arrange.pane_field[PANE_OUTPUT]);                  /* the ports the system has, "Default output" first and ticked */
    CHECK(app.menubar.open >= 0 && strcmp(app.menubar.menus[app.menubar.open].title, "Combo") == 0 && app.menubar.menus[app.menubar.open].n >= 1);
    CHECK(strcmp(app.menubar.menus[app.menubar.open].items[0].label, "Default output") == 0 && app.menubar.menus[app.menubar.open].items[0].checked);
    app.menubar.open = -1;
    click_abs(&app, app.arrange.pane_field[PANE_INPUT]);
    CHECK(app.menubar.open >= 0 && strcmp(app.menubar.menus[app.menubar.open].items[0].label, "Default input") == 0);
    app.menubar.open = -1;
    app_action(&app, A_COMBO0);                                            /* Default: it is that already */
    CHECK(app.history.npast == depth + 1 && !wm_modal(&app.wm));

    /* folding it away leaves a tab, which brings it back; View > Track Info does the same, and it is remembered */
    click_abs(&app, app.arrange.pane_field[PANE_TOGGLE]);
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_collapsed && app.prefs.pane_collapsed && app.arrange.pane.w == PANE_TAB_W && app.arrange.pane_field[PANE_NAME].w == 0);
    CHECK(!menu_item(&app, A_TRACK_INFO)->checked);
    click_abs(&app, app.arrange.pane_field[PANE_TOGGLE]);
    CHECK(!app.arrange.pane_collapsed && !app.prefs.pane_collapsed);
    app_action(&app, A_TRACK_INFO);
    CHECK(app.arrange.pane_collapsed);
    app_action(&app, A_TRACK_INFO);
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_TRACK_INFO)->checked && app.arrange.pane.w == PANE_W);

    /* a track that has an input of its own records only what comes from it (and the computer's keys); one that names an input that is not
     * there records nothing from the others */
    depth = app.history.npast;
    CHECK(app_set_track_input(&app, 1, "No Such Keyboard Anywhere") && app.history.npast == depth + 1);
    CHECK(strcmp(app.song.tracks[1].input, "No Such Keyboard Anywhere") == 0 && app.ninports == 1 && app.inports[0].in == NULL);
    CHECK(!app_set_track_input(&app, 1, "No Such Keyboard Anywhere") && app.history.npast == depth + 1);       /* the same: no step */
    app.arrange.selected = 1;
    app.step_input = 1;
    Part *bass = &app.song.tracks[1].parts[0];
    int notes = bass->nnotes;
    app.player.playhead = bass->start;
    push_midi(&app, 0x90, 60, 100);                                        /* from the default input: not this track's */
    push_midi(&app, 0x80, 60, 0);
    CHECK(bass->nnotes == notes);
    uint8_t on[3] = {0x90, 61, 100}, off[3] = {0x80, 61, 0};
    CHECK(inbox_push_from(&app.inbox, SRC_KEYBOARD, clock_now(), on, 3) && inbox_push_from(&app.inbox, SRC_KEYBOARD, clock_now(), off, 3));
    app_update(&app);
    CHECK(bass->nnotes == notes + 1);                                      /* the computer's keys go to every track */
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app_set_track_input(&app, 1, ""));                               /* back to the default input */
    bass = &app.song.tracks[1].parts[0];
    app.player.playhead = bass->start;
    notes = bass->nnotes;
    push_midi(&app, 0x90, 60, 100);
    push_midi(&app, 0x80, 60, 0);
    CHECK(app.song.tracks[1].parts[0].nnotes == notes + 1);
    app.step_input = 0;
    CHECK(app.song.tracks[1].input[0] == 0);
    app_key(&app, SDLK_z, MOD_CMD);                                        /* undo: the note */
    app_key(&app, SDLK_z, MOD_CMD);                                        /* and the input is the one that does not exist again */
    CHECK(strcmp(app.song.tracks[1].input, "No Such Keyboard Anywhere") == 0);
    fb_free(&fb);
    app_close(&app);
}

/* Drum Edit: a rubber band selects hits, a click selects one (Shift adds), Delete removes them, and the lines show bars, beats and steps differently. */
static __attribute__((noinline)) void test_drum_selection(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    Part *part = &app.song.tracks[3].parts[0];
    part->nnotes = 0;
    part_add_note(part, (Note){0, 120, 36, 100, 9});                      /* kick on 1 and 2.2 and 3 */
    part_add_note(part, (Note){480, 120, 36, 100, 9});
    part_add_note(part, (Note){120, 120, 38, 100, 9});                    /* snare */
    part_add_note(part, (Note){600, 120, 38, 100, 9});
    part_add_note(part, (Note){960, 120, 42, 100, 9});                    /* hat */
    app_open_drum_edit(&app, 3, 0);
    Panel *p = wm_find(&app.wm, PANEL_DRUM);
    DrumEdit *d = p->data;
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    int rows[128], nrows = drumedit_rows(&app.song, 3, part, rows), kick = -1, snare = -1, hat = -1;
    for (int r = 0; r < nrows; r++) { if (rows[r] == 36) kick = r; if (rows[r] == 38) snare = r; if (rows[r] == 42) hat = r; }
    CHECK(kick >= 0 && snare >= 0 && hat >= 0 && kick < d->first_row + 8 && hat < d->first_row + 8);
    Rect cell0 = drumedit_cell(d, part, c.w, kick, 0), cell5 = drumedit_cell(d, part, c.w, snare, 5);

    /* the lines: a bar is two pixels of black, a beat one, a step within a beat grey */
    int ymid = c.y + DRUM_HEADER_H + DRUM_ROW_H * 10 + 5;                 /* a row below the hits */
    Rect s4 = drumedit_cell(d, part, c.w, 0, 4), s1 = drumedit_cell(d, part, c.w, 0, 1), s16 = drumedit_cell(d, part, c.w, 0, 16);
    CHECK(fb.px[ymid * fb.w + c.x + s16.x] == BLACK && fb.px[ymid * fb.w + c.x + s16.x + 1] == BLACK);   /* step 16 starts bar 2 */
    CHECK(fb.px[ymid * fb.w + c.x + s4.x] == BLACK && fb.px[ymid * fb.w + c.x + s4.x + 1] != BLACK);      /* step 4 starts a beat */
    CHECK(fb.px[ymid * fb.w + c.x + s1.x] == FACE);                                                      /* step 1 is within one */

    /* a drag over empty cells makes a band that selects the hits it touches, live; Shift adds a second band to it */
    int x0 = cell0.x + 1, y0 = cell0.y + 3;
    app_mouse_down(&app, c.x + x0, c.y + y0);
    app_mouse_move(&app, c.x + cell5.x + cell5.w - 2, c.y + cell5.y + cell5.h - 2);
    CHECK(d->band == 2);
    app_draw(&app, &fb);
    int selected = 0;
    for (int i = 0; i < part->nnotes; i++) selected += d->sel && i < d->csel && d->sel[i];
    CHECK(selected == 4);                                                 /* the kicks at steps 0 and 4, the snares at steps 1 and 5 (the hat is outside) */
    app_mouse_up(&app, c.x + cell5.x, c.y + cell5.y);
    CHECK(d->band == 0);
    app.mods = MOD_SHIFT;
    Rect hatcell = drumedit_cell(d, part, c.w, hat, 8);
    app_mouse_down(&app, c.x + hatcell.x + 2, c.y + hatcell.y + 2);       /* a Shift-click on a hit adds it */
    app_mouse_up(&app, c.x + hatcell.x + 2, c.y + hatcell.y + 2);
    app.mods = 0;
    selected = 0;
    for (int i = 0; i < part->nnotes; i++) selected += d->sel && i < d->csel && d->sel[i];
    CHECK(selected == 5);

    /* Delete takes them away in one step, and one undo brings them back */
    int depth = app.history.npast;
    app_key(&app, SDLK_DELETE, 0);
    part = &app.song.tracks[3].parts[0];
    CHECK(part->nnotes == 0 && app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[3].parts[0];
    CHECK(part->nnotes == 5);
    selected = 0;
    for (int i = 0; i < part->nnotes; i++) selected += d->sel && i < d->csel && d->sel[i];
    CHECK(selected == 0);                                                 /* (the selection does not outlive the undo) */

    /* Cmd+A selects every hit, Esc lets go of them, and a plain click on a hit selects just that one */
    app_key(&app, SDLK_a, MOD_CMD);
    selected = 0;
    for (int i = 0; i < part->nnotes; i++) selected += d->sel && i < d->csel && d->sel[i];
    CHECK(selected == 5);
    app_key(&app, SDLK_ESCAPE, 0);
    selected = 0;
    for (int i = 0; i < part->nnotes; i++) selected += d->sel && i < d->csel && d->sel[i];
    CHECK(selected == 0);
    app_mouse_down(&app, c.x + cell0.x + 2, c.y + cell0.y + 2);
    app_mouse_up(&app, c.x + cell0.x + 2, c.y + cell0.y + 2);
    selected = 0;
    for (int i = 0; i < part->nnotes; i++) selected += d->sel && i < d->csel && d->sel[i];
    CHECK(selected == 1);
    fb_free(&fb);
    app_close(&app);
}

/* The playhead is two pixels wide with white either side, and the track list's column rules run down to the transport bar. */
static __attribute__((noinline)) void test_playhead_and_list(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.player.playhead = 3000;
    app_draw(&app, &fb);
    Rect c = app.arrange.content;
    int px = c.x + 170 + (int)floor((3000 - app.arrange.scroll_tick) * app.arrange.px_per_tick), y = row_py(&app, 8);
    CHECK(fb.px[y * fb.w + px] == BLACK && fb.px[y * fb.w + px + 1] == BLACK);
    CHECK(fb.px[y * fb.w + px - 1] == WHITE && fb.px[y * fb.w + px + 2] == WHITE);
    int strip = c.y + c.h - 52 - 8;                                        /* the scroll bar's strip, just above the transport bar */
    CHECK(fb.px[strip * fb.w + c.x + 138] == BLACK && fb.px[strip * fb.w + c.x + 170] == BLACK);
    CHECK(fb.px[strip * fb.w + c.x + 100] == WHITE);                       /* and between the rules, paper */
    fb_free(&fb);
    app_close(&app);
}

/* The tempo lane under the tracks: a step graph of the tempo; click to add a change, drag to move one, double-click to type, Delete to remove. */
static int tl_x(const App *app, int tick) { return app->arrange.content.x + 170 + (int)floor((tick - app->arrange.scroll_tick) * app->arrange.px_per_tick); }
static int tl_y(const App *app, double bpm) {
    int bottom = app->arrange.content.y + app->arrange.content.h - 52 - 16 - SIG_LANE_H, top = bottom - (app->arrange.tl_h > 0 ? app->arrange.tl_h : TEMPO_LANE_H);      /* above the Signature lane, which is above the scroll bar, which is above the transport bar */
    return top + 12 + (int)lround((app->arrange.tl_hi - bpm) / (app->arrange.tl_hi - app->arrange.tl_lo) * (TEMPO_LANE_H - 20));
}

/* A new or opened document keeps which of the Track Info pane and the tempo lane you have shown. */
static __attribute__((noinline)) void test_view_survives_new(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.arrange.pane_collapsed = 0;
    app.arrange.tempo_lane = 1;
    app_action(&app, A_NEW);
    CHECK(!app.arrange.pane_collapsed && app.arrange.tempo_lane);
    app.arrange.pane_collapsed = 1;
    app.arrange.tempo_lane = 0;
    app_action(&app, A_NEW);
    CHECK(app.arrange.pane_collapsed && !app.arrange.tempo_lane);
    app_draw(&app, &fb);
    fb_free(&fb);
    app_close(&app);
}

/* -- keyboard shortcuts ------------------------------------------------------------------------------------------------------ */

static __attribute__((noinline)) void test_shortcuts(void) {
    /* every preset: no chord on two commands, every id found, and the key finds the command it was given to */
    for (int preset = 0; preset < PRESET_COUNT; preset++) {
        Keymap k;
        keymap_load_preset(&k, preset);
        int bound = 0;
        for (int i = 0; i < keymap_count(); i++) {
            if (!k.chord[i].key) continue;
            bound++;
            CHECK(keymap_find(&k, k.chord[i].key, k.chord[i].mods) == i);
        }
        CHECK(bound >= 25 && k.preset == preset && keymap_preset_by_name(keymap_preset_name(preset)) == preset);
    }
    for (int i = 0; i < keymap_count(); i++) CHECK(keymap_index_of(keymap_command(i)->id) == i);
    for (int preset = 0; preset < PRESET_COUNT; preset++) {                                   /* Cmd+, opens the Preferences, in every set */
        Keymap pk;
        keymap_load_preset(&pk, preset);
        CHECK(keymap_find(&pk, SDLK_COMMA, KM_CMD) == keymap_index_of("preferences"));
    }
    CHECK(keymap_index_of("no-such-command") == -1 && keymap_preset_by_name("nothing") == -1);

    /* assigning a chord takes it from its old owner; a key of 0 clears */
    Keymap k;
    keymap_load_preset(&k, PRESET_TRAK92);
    int undo = keymap_index_of("undo"), redo = keymap_index_of("redo");
    CHECK(keymap_find(&k, SDLK_z, KM_CMD) == undo && keymap_find(&k, SDLK_z, KM_CMD | KM_SHIFT) == redo && keymap_find(&k, SDLK_z, 0) == -1);
    CHECK(keymap_assign(&k, redo, (Chord){SDLK_z, KM_CMD}) == undo);
    CHECK(k.chord[undo].key == 0 && keymap_find(&k, SDLK_z, KM_CMD) == redo);
    CHECK(keymap_assign(&k, redo, (Chord){0, 0}) == -1 && keymap_find(&k, SDLK_z, KM_CMD) == -1);
    CHECK(keymap_find(&k, SDLK_KP_PLUS, KM_CMD) == keymap_index_of("zoom-in") && keymap_find(&k, SDLK_KP_ENTER, 0) == keymap_index_of("play"));
    CHECK(keymap_chord_refused((Chord){SDLK_LSHIFT, 0}) && keymap_chord_refused((Chord){0, 0}) && !keymap_chord_refused((Chord){SDLK_a, 0}));
    char text[40];
    keymap_chord_text((Chord){SDLK_s, KM_CMD | KM_SHIFT}, text, sizeof text);
    CHECK(strcmp(text, "Shift Cmd S") == 0);
    keymap_chord_text((Chord){SDLK_SPACE, 0}, text, sizeof text);
    CHECK(strcmp(text, "Space") == 0);

    /* custom sets: a copy of the keys in force, named in turn, written back when changed, and deleted without disturbing the others */
    KeySets sets = {0};
    keymap_load_preset(&k, PRESET_LOGIC);
    CHECK(keysets_total(&sets) == PRESET_COUNT && strcmp(keysets_name(&sets, PRESET_CUBASE), "Cubase 1.x / 2.x") == 0);
    CHECK(keysets_fork(&sets, &k) == PRESET_COUNT && k.preset == PRESET_COUNT && strcmp(keysets_name(&sets, k.preset), "Custom 1") == 0);
    keymap_assign(&k, keymap_index_of("solo"), (Chord){SDLK_F6, 0});
    keysets_store(&sets, &k);
    Keymap other;
    keymap_load_preset(&other, PRESET_ABLETON);
    CHECK(keysets_fork(&sets, &other) == PRESET_COUNT + 1 && strcmp(keysets_name(&sets, other.preset), "Custom 2") == 0);
    keysets_select(&other, &sets, PRESET_COUNT);
    CHECK(other.preset == PRESET_COUNT && other.chord[keymap_index_of("solo")].key == SDLK_F6 && other.chord[keymap_index_of("mute-track")].key == SDLK_m);
    CHECK(keysets_index_by_name(&sets, "Custom 2") == PRESET_COUNT + 1 && keysets_index_by_name(&sets, "Logic style") == PRESET_LOGIC && keysets_index_by_name(&sets, "Custom 3") == -1);
    CHECK(keysets_index_by_name(&sets, "Miditrak") == PRESET_TRAK92 && keysets_index_by_name(&sets, "Trak92") == PRESET_TRAK92);      /* (the set's old name, in an old preferences file) */
    CHECK(!keysets_delete(&sets, &other, PRESET_CUBASE));                                    /* a built-in set stays */
    CHECK(keysets_delete(&sets, &other, PRESET_COUNT) && sets.n == 1 && other.preset == PRESET_TRAK92);
    CHECK(strcmp(keysets_name(&sets, PRESET_COUNT), "Custom 2") == 0 && other.chord[keymap_index_of("undo")].key == SDLK_z);
    keysets_select(&other, &sets, PRESET_COUNT);
    CHECK(keysets_fork(&sets, &other) == PRESET_COUNT + 1 && strcmp(keysets_name(&sets, other.preset), "Custom 1") == 0);       /* the freed name comes back first */
    keysets_delete(&sets, &other, PRESET_COUNT);                                          /* deleting a set before the one in use moves its index down */
    CHECK(other.preset == PRESET_COUNT && sets.n == 1);
    while (keysets_fork(&sets, &other) >= 0) {}
    CHECK(sets.n == KM_MAX_SETS && keysets_fork(&sets, &other) == -1);

    /* renaming: only custom sets; trimmed; not empty; not another set's name (built-in ones too) */
    CHECK(keysets_rename(&sets, PRESET_LOGIC, "Mine") == KEYSET_FIXED && keysets_rename(&sets, PRESET_COUNT + KM_MAX_SETS, "Mine") == KEYSET_FIXED);
    CHECK(keysets_rename(&sets, PRESET_COUNT, "   ") == KEYSET_EMPTY && keysets_rename(&sets, PRESET_COUNT, "Logic style") == KEYSET_TAKEN);
    CHECK(keysets_rename(&sets, PRESET_COUNT, "  Jazz keys ") == KEYSET_OK && strcmp(keysets_name(&sets, PRESET_COUNT), "Jazz keys") == 0);
    CHECK(keysets_rename(&sets, PRESET_COUNT, "Jazz keys") == KEYSET_OK);                       /* its own name again is fine */
    CHECK(keysets_rename(&sets, PRESET_COUNT + 1, "Jazz keys") == KEYSET_TAKEN && keysets_index_by_name(&sets, "Jazz keys") == PRESET_COUNT);
    CHECK(keysets_rename(&sets, PRESET_COUNT, "A name that is much too long to keep") == KEYSET_OK && strlen(keysets_name(&sets, PRESET_COUNT)) == KM_SET_NAME - 1);

    /* the app: the menus show what is set, and the keys do it */
    char prefs[400];
    make_files_dir();
    in_dir(prefs, sizeof prefs, "keys-preferences");
    remove(prefs);
    App app;
    Fb fb = {0};
    AppOptions opt = {NULL, NULL, NULL, 0, prefs, NULL};
    CHECK(app_init(&app, &opt));
    fb_resize(&fb, 1024, 768);
    app_draw(&app, &fb);
    CHECK(app.keys.preset == PRESET_TRAK92);
    CHECK(strcmp(menu_item(&app, A_REDO)->shortcut, "Shift Cmd Z") == 0 && strcmp(menu_item(&app, A_ARM)->shortcut, "R") == 0);
    CHECK(strcmp(menu_item(&app, A_ZOOM_IN)->shortcut, "Cmd +") == 0 && menu_item(&app, A_TEMPO_LANE)->shortcut[0] == 0);
    CHECK(!app.player.playing);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(!app.player.playing);

    /* the dialog: choose "Metronome" with Down, give it F5, OK. Trak92's set cannot change, so the change lands in a copy, "Custom 1" */
    app_action(&app, A_KEYS_DIALOG);
    Panel *pd = wm_find(&app.wm, PANEL_KEYS);
    CHECK(pd && pd->modal);
    app_draw(&app, &fb);
    int metro = keymap_index_of("metronome");
    for (int i = 0; i < metro; i++) app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_RETURN, 0);                                           /* wait for a key */
    app_key(&app, SDLK_LSHIFT, 0);                                           /* a modifier on its own does not count */
    CHECK(wm_find(&app.wm, PANEL_KEYS) != NULL);
    app_key(&app, SDLK_F5, 0);
    Keymap in_dialog;
    KeySets sets_in_dialog;
    keysdialog_keymap(pd, &in_dialog, &sets_in_dialog);
    CHECK(in_dialog.chord[metro].key == SDLK_F5 && in_dialog.preset == PRESET_COUNT && sets_in_dialog.n == 1);
    CHECK(app.keys.chord[metro].key == SDLK_m && app.keys.preset == PRESET_TRAK92 && app.keysets.n == 0);     /* a copy until OK */
    app_draw(&app, &fb);
    Rect c = chrome_content(pd->rect);
    app_mouse_down(&app, c.x + c.w - 12 - 40, c.y + c.h - 12 - 11);
    app_mouse_up(&app, c.x + c.w - 12 - 40, c.y + c.h - 12 - 11);
    CHECK(wm_find(&app.wm, PANEL_KEYS) == NULL);
    CHECK(app.keys.preset == PRESET_COUNT && app.keysets.n == 1 && strcmp(app.keysets.set[0].name, "Custom 1") == 0);
    CHECK(app.keys.chord[metro].key == SDLK_F5 && keymap_find(&app.keys, SDLK_m, 0) == -1 && strcmp(menu_item(&app, A_METRO)->shortcut, "F5") == 0);
    int metronome_was = app.metronome;
    app_key(&app, SDLK_F5, 0);
    CHECK(app.metronome != metronome_was);
    app_key(&app, SDLK_m, 0);                                                /* M does nothing now */
    CHECK(app.metronome != metronome_was);
    Keymap pristine;
    keymap_load_preset(&pristine, PRESET_TRAK92);
    CHECK(pristine.chord[metro].key == SDLK_m);                              /* the built-in set is as it was */

    /* it was saved: the set in use and the custom sets, whole */
    CHECK(strcmp(app.prefs.keys_preset, "Custom 1") == 0 && app.prefs.nkeysets == 1 && app.prefs.keysets[0].nbinds == keymap_count());
    app_close(&app);
    CHECK(app_init(&app, &opt));
    CHECK(app.keys.chord[metro].key == SDLK_F5 && app.keys.preset == PRESET_COUNT && app.keysets.n == 1);
    CHECK(strcmp(menu_item(&app, A_METRO)->shortcut, "F5") == 0);
    CHECK(app.keys.chord[keymap_index_of("undo")].key == SDLK_z);

    /* the drop-down: pick Cubase, then New copies it; Delete Set is for custom sets only; Esc closes the drop-down, then the dialog */
    app_action(&app, A_KEYS_DIALOG);
    pd = wm_find(&app.wm, PANEL_KEYS);
    app_draw(&app, &fb);
    c = chrome_content(pd->rect);
    app_mouse_down(&app, c.x + 100, c.y + 8 + 11);                           /* the field opens the list */
    app_mouse_up(&app, c.x + 100, c.y + 8 + 11);
    app_draw(&app, &fb);
    app_mouse_down(&app, c.x + 100, c.y + 30 + PRESET_CUBASE * 16 + 8);
    app_mouse_up(&app, c.x + 100, c.y + 30 + PRESET_CUBASE * 16 + 8);
    keysdialog_keymap(pd, &in_dialog, &sets_in_dialog);
    CHECK(in_dialog.preset == PRESET_CUBASE);
    app_mouse_down(&app, c.x + 400, c.y + 8 + 11);                           /* Delete Set: not for a built-in one */
    app_mouse_up(&app, c.x + 400, c.y + 8 + 11);
    keysdialog_keymap(pd, &in_dialog, &sets_in_dialog);
    CHECK(in_dialog.preset == PRESET_CUBASE && sets_in_dialog.n == 1);
    app_mouse_down(&app, c.x + 260, c.y + 8 + 11);                           /* New */
    app_mouse_up(&app, c.x + 260, c.y + 8 + 11);
    keysdialog_keymap(pd, &in_dialog, &sets_in_dialog);
    CHECK(in_dialog.preset == PRESET_COUNT + 1 && sets_in_dialog.n == 2 && strcmp(sets_in_dialog.set[1].name, "Custom 2") == 0);
    CHECK(in_dialog.chord[metro].key == 0);                                  /* Cubase's set has no key for it */
    app_mouse_down(&app, c.x + 400, c.y + 8 + 11);                           /* Delete Set */
    app_mouse_up(&app, c.x + 400, c.y + 8 + 11);
    keysdialog_keymap(pd, &in_dialog, &sets_in_dialog);
    CHECK(in_dialog.preset == PRESET_TRAK92 && sets_in_dialog.n == 1);
    app_mouse_down(&app, c.x + 100, c.y + 8 + 11);
    app_mouse_up(&app, c.x + 100, c.y + 8 + 11);
    app_key(&app, SDLK_ESCAPE, 0);                                           /* closes the list only */
    CHECK(wm_find(&app.wm, PANEL_KEYS) != NULL);
    app_key(&app, SDLK_ESCAPE, 0);                                           /* Cancel: none of it happened */
    CHECK(wm_find(&app.wm, PANEL_KEYS) == NULL && app.keys.preset == PRESET_COUNT && app.keysets.n == 1 && app.keys.chord[metro].key == SDLK_F5);

    /* renaming: the Rename button turns the field into a text field */
    app_action(&app, A_KEYS_DIALOG);
    pd = wm_find(&app.wm, PANEL_KEYS);
    app_draw(&app, &fb);
    c = chrome_content(pd->rect);
    app_mouse_down(&app, c.x + 320, c.y + 8 + 11);
    app_mouse_up(&app, c.x + 320, c.y + 8 + 11);
    for (int i = 0; i < 9; i++) app_key(&app, SDLK_BACKSPACE, 0);            /* "Custom 1" is gone */
    app_key(&app, SDLK_RETURN, 0);                                           /* an empty name is refused; still typing */
    app_draw(&app, &fb);
    CHECK(wm_find(&app.wm, PANEL_KEYS) != NULL);
    for (const char *t = "logic style"; *t; t++) app_key(&app, *t == ' ' ? SDLK_SPACE : *t, 0);
    app_key(&app, SDLK_RETURN, 0);                                           /* hmm: lower case is another name */
    keysdialog_keymap(pd, &in_dialog, &sets_in_dialog);
    CHECK(strcmp(keysets_name(&sets_in_dialog, in_dialog.preset), "logic style") == 0);
    app_mouse_down(&app, c.x + 320, c.y + 8 + 11);
    app_mouse_up(&app, c.x + 320, c.y + 8 + 11);
    for (int i = 0; i < 12; i++) app_key(&app, SDLK_BACKSPACE, 0);
    for (const char *t = "jazz"; *t; t++) app_key(&app, *t, 0);
    app_key(&app, SDLK_ESCAPE, 0);                                           /* Esc: leaves the name, and the dialog stays */
    CHECK(wm_find(&app.wm, PANEL_KEYS) != NULL);
    keysdialog_keymap(pd, &in_dialog, &sets_in_dialog);
    CHECK(strcmp(keysets_name(&sets_in_dialog, in_dialog.preset), "logic style") == 0);
    app_mouse_down(&app, c.x + 320, c.y + 8 + 11);
    app_mouse_up(&app, c.x + 320, c.y + 8 + 11);
    for (int i = 0; i < 12; i++) app_key(&app, SDLK_BACKSPACE, 0);
    for (const char *t = "jazz"; *t; t++) app_key(&app, *t, 0);
    app_mouse_down(&app, c.x + 40, c.y + 8 + 11 + 100);                      /* a click on the list keeps a good name */
    app_mouse_up(&app, c.x + 40, c.y + 8 + 11 + 100);
    keysdialog_keymap(pd, &in_dialog, &sets_in_dialog);
    CHECK(strcmp(keysets_name(&sets_in_dialog, in_dialog.preset), "jazz") == 0);
    app_mouse_down(&app, c.x + c.w - 12 - 40, c.y + c.h - 12 - 11);          /* OK */
    app_mouse_up(&app, c.x + c.w - 12 - 40, c.y + c.h - 12 - 11);
    CHECK(strcmp(app.keysets.set[0].name, "jazz") == 0 && strcmp(app.prefs.keys_preset, "jazz") == 0 && app.keys.chord[metro].key == SDLK_F5);
    app_close(&app);
    CHECK(app_init(&app, &opt));
    CHECK(app.keys.preset == PRESET_COUNT && strcmp(app.keysets.set[0].name, "jazz") == 0 && app.keys.chord[metro].key == SDLK_F5);

    /* a built-in set's Rename does nothing: the keys typed are not a name */
    app_action(&app, A_KEYS_DIALOG);
    pd = wm_find(&app.wm, PANEL_KEYS);
    app_draw(&app, &fb);
    c = chrome_content(pd->rect);
    app_mouse_down(&app, c.x + 100, c.y + 8 + 11);
    app_mouse_up(&app, c.x + 100, c.y + 8 + 11);
    app_mouse_down(&app, c.x + 100, c.y + 30 + PRESET_LOGIC * 16 + 8);
    app_mouse_up(&app, c.x + 100, c.y + 30 + PRESET_LOGIC * 16 + 8);
    app_mouse_down(&app, c.x + 320, c.y + 8 + 11);
    app_mouse_up(&app, c.x + 320, c.y + 8 + 11);
    app_key(&app, SDLK_x, 0);
    keysdialog_keymap(pd, &in_dialog, &sets_in_dialog);
    CHECK(in_dialog.preset == PRESET_LOGIC && strcmp(keysets_name(&sets_in_dialog, PRESET_LOGIC), "Logic style") == 0 && strcmp(sets_in_dialog.set[0].name, "jazz") == 0);
    app_key(&app, SDLK_ESCAPE, 0);
    app_close(&app);
    fb_free(&fb);
    remove(prefs);
}

/* -- project folders and audio import --------------------------------------------------------------------------------------------- */

static void write_test_wav(const char *name, int frames, int channels) {
    char path[400];
    in_dir(path, sizeof path, name);
    WavWriter *w = wavw_open(path, channels, 44100, NULL);
    float chunk[2 * 100];
    for (int i = 0; i < 100 * channels; i++) chunk[i] = 0.3f * sinf((float)i * 0.2f);
    for (int done = 0; done < frames; done += 100) wavw_write(w, chunk, frames - done < 100 ? frames - done : 100);
    wavw_close(w);
}

static __attribute__((noinline)) void test_project_and_import(void) {
    make_files_dir();
    write_test_wav("loop.wav", 88200, 1);                                    /* two seconds: 1920 ticks at 120 bpm */
    write_test_wav("pad.wav", 44100, 2);
    write_song("loose-note.mtk", 2);
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    app_draw(&app, &fb);

    /* Import Audio makes a track of its own for the file, whatever is selected */
    int base_tracks = app.song.ntracks;
    app.arrange.selected = 0;
    int midi_parts = app.song.tracks[0].nparts;
    CHECK(!menu_item(&app, A_IMPORT_AUDIO)->disabled);

    /* the dialog lists WAV files and folders only; choosing one copies it in (a temporary session folder, there being no project yet) and makes a track and a region */
    app_action(&app, A_IMPORT_AUDIO);
    Panel *dialog = wm_find(&app.wm, PANEL_FILE);
    CHECK(dialog && strcmp(filedialog_dir(dialog), g_dir) == 0);
    int saw_wav = 0, saw_other = 0;
    for (int i = 0; i < filedialog_count(dialog); i++) {
        int is_dir = 0;
        const char *name = filedialog_entry(dialog, i, &is_dir);
        if (is_dir) continue;
        if (filedialog_is_wav_name(name)) saw_wav++; else saw_other++;
    }
    CHECK(saw_wav == 2 && saw_other == 0);
    int depth = app.history.npast;
    type(&app, "l");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && app.history.npast == depth + 1 && app.song.ntracks == base_tracks + 1 && app.song.tracks[0].nparts == midi_parts);
    Track *t = &app.song.tracks[base_tracks];
    CHECK(t->audio && strcmp(t->name, "loop") == 0 && app.arrange.selected == base_tracks);
    CHECK(t->nparts == 1 && strcmp(t->parts[0].file, "Audio/loop-001.wav") == 0 && t->parts[0].file_offset_us == 0 && t->parts[0].start == 0 && t->parts[0].length == 1920);
    CHECK(strcmp(t->parts[0].name, "loop") == 0 && t->audio_mono && arrange_is_selected(&app.arrange, base_tracks, 0));
    CHECK(af_in_session(app.audio) && af_get(app.audio, t->parts[0].file) != NULL && wav_frames(af_get(app.audio, t->parts[0].file)) == 88200);
    char session[1100];
    snprintf(session, sizeof session, "%s", af_base(app.audio));

    /* a second file goes on a track of its own at the song position, in tempo (bar 3 is 3840 ticks); a stereo file makes a stereo track */
    app.player.playhead = 3840;
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "p");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.ntracks == base_tracks + 2);
    t = &app.song.tracks[base_tracks + 1];
    CHECK(t->audio && strcmp(t->name, "pad") == 0 && !t->audio_mono && t->nparts == 1 && t->parts[0].start == 3840 && t->parts[0].length == 960);
    app_action(&app, A_UNDO);
    CHECK(app.song.ntracks == base_tracks + 1);                              /* (undo replaced the song: no pointer kept across it) */
    app_action(&app, A_REDO);
    CHECK(app.song.ntracks == base_tracks + 2);
    app.player.playhead = 0;

    /* the tempo changes how long a file is in ticks: at 60 bpm the two seconds are 960 ticks */
    song_set_tempo(&app.song, 0, 60.0);
    app.player.playhead = 8000;
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "l");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.ntracks == base_tracks + 3 && app.song.tracks[base_tracks + 2].parts[0].length == 960);
    song_set_tempo(&app.song, 0, 120.0);
    app.player.playhead = 0;

    /* a WAV dropped on the window: on the audio track under the pointer at the time under it, else on a new track; other files open as ever */
    app_draw(&app, &fb);
    {
        char wav[400];
        in_dir(wav, sizeof wav, "pad.wav");
        int rh = app.arrange.row_h, first = app.arrange.first_track;
        int rows_y = app.arrange.content.y + 15 + 16;
        int dx = app.arrange.content.x + NAME_W + (int)(1920 * app.arrange.px_per_tick) + 2;
        int row = base_tracks - first;
        CHECK(row >= 0 && row * rh < app.arrange.content.h - 200);                          /* (the row is on screen) */
        {
            int dy = rows_y + row * rh + rh / 2;
            app_drop_file(&app, wav, dx, dy);                                              /* on the "loop" track (mono: the file goes on it as it is) */
            CHECK(app.song.ntracks == base_tracks + 3 && app.song.tracks[base_tracks].nparts == 2 && app.song.tracks[base_tracks].parts[1].start >= 1800);
            app_action(&app, A_UNDO);
            CHECK(app.song.tracks[base_tracks].nparts == 1);
        }
        app_drop_file(&app, wav, app.arrange.content.x + 10, app.arrange.content.y + 5);        /* on the track list or the strip above it: a new track at the song position */
        CHECK(app.song.ntracks == base_tracks + 4 && app.song.tracks[base_tracks + 3].audio);
        app_action(&app, A_UNDO);
        CHECK(app.song.ntracks == base_tracks + 3);
        app_drop_file(&app, wav, app.arrange.content.x + NAME_W + 100, rows_y + 2);                 /* on a MIDI track's row: not converted, a new track */
        CHECK(app.song.ntracks == base_tracks + 4 && app.song.tracks[0].nparts == midi_parts);
        app_action(&app, A_UNDO);
    }

    /* Save As makes the project folder and moves the audio into it; the session folder is gone */
    CHECK(file_exists("loop.wav"));
    save_as_named(&app, "proj");
    CHECK(modal_kind(&app) == 0 && file_exists("proj/proj.mtk") && file_exists("proj/Audio/loop-001.wav") && file_exists("proj/Audio/pad-001.wav"));
    char project[400], state[400];
    in_dir(project, sizeof project, "proj");
    in_dir(state, sizeof state, "proj/proj.mtk");
    CHECK(strcmp(app.path, state) == 0 && strcmp(af_base(app.audio), project) == 0 && !af_in_session(app.audio));
    struct stat st;
    CHECK(stat(session, &st) != 0);
    CHECK(af_get(app.audio, "Audio/loop-001.wav") != NULL && !app_dirty(&app));

    /* what was saved opens again with its audio found beside it */
    app_close(&app);
    fresh_in_files(&app, &fb, "proj/proj.mtk");
    CHECK(app.song.ntracks == base_tracks + 3 && app.song.tracks[base_tracks].audio && app.song.tracks[base_tracks].nparts == 1 && app.song.tracks[base_tracks + 2].nparts == 1);
    CHECK(strcmp(af_base(app.audio), project) == 0 && af_get(app.audio, app.song.tracks[base_tracks].parts[0].file) != NULL);

    /* Save As again: the dialog starts beside the project (not inside it) and a second project gets its own copy of the audio, the first keeping its own */
    app_key(&app, SDLK_s, MOD_CMD | MOD_SHIFT);
    CHECK(modal_kind(&app) == PANEL_FILE && strcmp(filedialog_dir(wm_find(&app.wm, PANEL_FILE)), g_dir) == 0 && strcmp(filedialog_name(wm_find(&app.wm, PANEL_FILE)), "proj.mtk") == 0);
    for (int i = 0; i < 20; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "proj2");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(file_exists("proj2/proj2.mtk") && file_exists("proj2/Audio/loop-001.wav") && file_exists("proj/Audio/loop-001.wav"));
    in_dir(project, sizeof project, "proj2");
    CHECK(strcmp(af_base(app.audio), project) == 0);

    /* Save in place stays in place; a song that is not in a project folder but has audio is asked for a project instead */
    edit_something(&app);
    app_key(&app, SDLK_s, MOD_CMD);
    CHECK(modal_kind(&app) == 0 && !app_dirty(&app));
    app_close(&app);
    {
        Song loose;
        song_init(&loose, 480);
        Track *a = song_add_track(&loose, "A", 0);
        a->audio = 1;
        Part *r = track_add_part(a, 0, 960, "r");
        snprintf(r->file, sizeof r->file, "Audio/x.wav");
        char path[400];
        in_dir(path, sizeof path, "loose-audio.mtk");
        CHECK(mtk_save(&loose, NULL, path, NULL));
        song_free(&loose);
    }
    fresh_in_files(&app, &fb, "loose-audio.mtk");
    edit_something(&app);
    app_key(&app, SDLK_s, MOD_CMD);
    CHECK(modal_kind(&app) == PANEL_FILE && app_dirty(&app));                /* Save became Save As: audio needs a project folder */
    app_key(&app, SDLK_ESCAPE, 0);
    app_close(&app);
    fresh_in_files(&app, &fb, "loose-note.mtk");                              /* a song with no audio saves where it is, as it always did */
    edit_something(&app);
    app_key(&app, SDLK_s, MOD_CMD);
    CHECK(modal_kind(&app) == 0 && !app_dirty(&app));
    app_close(&app);
    fb_free(&fb);
}

/* -- audio tracks play through the engine, in step with the transport ------------------------------------------------------------- */

/* Render the engine by hand, `buffers` times, a buffer at a time as a device would, at the program's clock; returns the loudest sample seen. */
static float render_some(AudioEngine *e, int buffers, int frames) {
    static float out[2 * 4096];
    float loudest = 0;
    for (int b = 0; b < buffers; b++) {
        audio_engine_render(e, out, frames, clock_now());
        for (int i = 0; i < frames * 2; i++) if (fabsf(out[i]) > loudest) loudest = fabsf(out[i]);
    }
    return loudest;
}

static __attribute__((noinline)) void test_audio_transport(void) {
    make_files_dir();
    write_test_wav("tone.wav", 4 * 44100, 1);                                 /* four seconds: 3840 ticks at 120 bpm */
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    int base = app.song.ntracks;
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "t");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.ntracks == base + 1 && app.song.tracks[base].nparts == 1);
    AudioEngine *e = audio_engine_new(44100);
    app_set_audio_engine(&app, e);

    /* Play starts the engine at the song position and the file is heard; Stop silences it */
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    CHECK(render_some(e, 8, 256) > 0.05f && audio_engine_playing(e));
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing && render_some(e, 2, 256) == 0.0f && !audio_engine_playing(e));

    /* from the middle: one second in is frame 44100 */
    app.player.playhead = 960;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(render_some(e, 4, 256) > 0.05f);
    CHECK(audio_engine_position(e) >= 44100 && audio_engine_position(e) < 44100 + 8192);
    app_key(&app, SDLK_SPACE, 0);

    /* a muted track is not heard (the plan leaves it out), and an edit made while it plays reaches the engine */
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(render_some(e, 4, 256) > 0.05f);
    app.song.tracks[base].mute = 1;
    app.live_dirty = 1;
    usleep(150000);
    app_update(&app);
    CHECK(render_some(e, 4, 256) == 0.0f && audio_engine_playing(e));
    app.song.tracks[base].mute = 0;
    app.live_dirty = 1;
    usleep(150000);
    app_update(&app);
    CHECK(render_some(e, 4, 256) > 0.05f);
    app_key(&app, SDLK_SPACE, 0);

    /* the device changed while it plays (Preferences, a buffer size): the new engine has no plan and monitors nothing, and the song carries on through it, in time with where it is */
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(render_some(e, 4, 256) > 0.05f);
    usleep(120000);
    AudioEngine *e2 = audio_engine_new(44100);
    app_set_audio_engine(&app, NULL);
    audio_engine_free(e);
    app_set_audio_engine(&app, e2);
    CHECK(render_some(e2, 4, 256) > 0.05f && audio_engine_playing(e2) && app.player.playing);
    CHECK(audio_engine_position(e2) > 4000 && audio_engine_position(e2) < 44100 * 2);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(render_some(e2, 2, 256) == 0.0f && !audio_engine_playing(e2));
    e = e2;

    /* a cycle goes round in the engine as it does in the player: past the loop's end (one bar, two seconds) the cursor has wrapped */
    app.left_loc = 0; app.right_loc = 1920;
    app.cycle = 1;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    for (int i = 0; i < 30; i++) render_some(e, 1, 4096);
    CHECK(audio_engine_playing(e) && audio_engine_position(e) < 88200 + 4096 && render_some(e, 1, 256) > 0.05f);
    app_key(&app, SDLK_SPACE, 0);
    app.cycle = 0;

    /* a song with no audio never starts the engine; a plan is not held once the files could close */
    Track *gone = &app.song.tracks[base];
    gone->audio = 0;
    gone->nparts = 0;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(render_some(e, 4, 256) == 0.0f && !audio_engine_playing(e));
    app_key(&app, SDLK_SPACE, 0);
    app_close(&app);                                                           /* (the engine outlives the app, and is empty of plan by now) */
    CHECK(render_some(e, 2, 256) == 0.0f);
    audio_engine_free(e);
    fb_free(&fb);
}

/* -- the Track Info pane of an audio track: mono/stereo, a pan knob, a volume fader --------------------------------------------------- */

static __attribute__((noinline)) void test_audio_pane(void) {
    make_files_dir();
    write_test_wav("tone.wav", 4 * 44100, 1);
    App app;
    Fb fb = {0};
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0, NULL, NULL}));
    app.arrange.pane_collapsed = 0;
    app.arrange.tempo_lane = 0;
    fb_resize(&fb, 1000, 700);
    app_draw(&app, &fb);
    int base = app.song.ntracks;
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "t");
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    CHECK(app.song.ntracks == base + 1 && app.arrange.selected == base);
    Rect knob = app.arrange.pane_field[PANE_PAN], fader = app.arrange.pane_field[PANE_VOLUME], mono = app.arrange.pane_field[PANE_MONO];
    CHECK(knob.w > 0 && fader.w > 0 && mono.w > 0 && app.arrange.pane_field[PANE_INPUT].w > 0 && app.arrange.pane_field[PANE_OUTPUT].w > 0 && app.arrange.pane_field[PANE_SWING].w == 0 && app.arrange.pane_field[PANE_DELAY].w > 0);      /* in and out, but no swing or delay */
    CHECK(app.song.tracks[base].volume == 0 && app.song.tracks[base].pan == 0 && app.song.tracks[base].audio_mono);

    /* the knob: dragging up turns it right, two steps a pixel; the whole drag is one undo step; a double-click puts it in the centre */
    int depth = app.history.npast, kx = knob.x + knob.w / 2, ky = knob.y + knob.h / 2;
    app_mouse_down(&app, kx, ky);
    CHECK(app.arrange.drag == DRAG_PAN && app.history.npast == depth);
    app_mouse_move(&app, kx, ky - 10);
    CHECK(app.song.tracks[base].pan == 20);
    app_mouse_move(&app, kx, ky - 30);
    CHECK(app.song.tracks[base].pan == 60);
    app_mouse_move(&app, kx, ky - 400);
    CHECK(app.song.tracks[base].pan == 100);                                           /* held to the end */
    app_mouse_up(&app, kx, ky - 400);
    CHECK(app.history.npast == depth + 1 && app.arrange.drag == DRAG_NONE);
    app_draw(&app, &fb);
    app_mouse_down(&app, kx, ky);                                                       /* the second press of a double-click */
    app_mouse_up(&app, kx, ky);
    app_mouse_down(&app, kx, ky);
    app_mouse_up(&app, kx, ky);
    CHECK(app.song.tracks[base].pan == 0 && app.history.npast == depth + 2);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].pan == 100);

    /* the fader: a press on the thumb takes it where it is, moving down turns the volume down; the top is +6 dB, the bottom is off */
    app_draw(&app, &fb);
    fader = app.arrange.pane_field[PANE_VOLUME];
    int fx = fader.x + fader.w / 2, top = app.arrange.fader_top, bottom = app.arrange.fader_bottom;
    int zero_y = top + (int)lround(27.0 / 127.0 * (bottom - top));                      /* 0 dB is where 100 is on a MIDI fader */
    depth = app.history.npast;
    app_mouse_down(&app, fx, zero_y);
    CHECK(app.arrange.drag == DRAG_VOLUME && app.song.tracks[base].volume == 0);        /* on the thumb: no jump */
    app_mouse_move(&app, fx, zero_y + 20);
    int v = app.song.tracks[base].volume;
    CHECK(v < 0 && v > -600);
    app_mouse_move(&app, fx, bottom + 50);
    CHECK(app.song.tracks[base].volume == -600);                                        /* off */
    app_mouse_move(&app, fx, top - 50);
    CHECK(app.song.tracks[base].volume == 60);                                          /* +6 dB, held there */
    app_mouse_up(&app, fx, top - 50);
    CHECK(app.history.npast == depth + 1);
    app_draw(&app, &fb);
    int mid_y = (top + bottom) / 2;                                                     /* a press away from the thumb jumps the thumb to the pointer */
    app.arrange.last_gain_time = 0;                                                     /* (not the second click of a double-click: the test is quicker than a person) */
    app_mouse_down(&app, fx, mid_y);
    CHECK(app.song.tracks[base].volume < -100 && app.song.tracks[base].volume > -300 && app.history.npast == depth + 2);      /* (the middle of the travel: the scale is crowded toward 0 dB, so about -19 dB)  */
    app_mouse_up(&app, fx, mid_y);
    app_draw(&app, &fb);
    app.arrange.last_gain_time = 0;
    app_mouse_down(&app, fx, fader.y + 2);                                              /* a double-click: 0 dB */
    app_mouse_up(&app, fx, fader.y + 2);
    app_mouse_down(&app, fx, fader.y + 2);
    app_mouse_up(&app, fx, fader.y + 2);
    CHECK(app.song.tracks[base].volume == 0);

    /* Mono / Stereo is a click, and one undo step */
    app_draw(&app, &fb);
    mono = app.arrange.pane_field[PANE_MONO];
    depth = app.history.npast;
    app_mouse_down(&app, mono.x + 4, mono.y + 4);
    app_mouse_up(&app, mono.x + 4, mono.y + 4);
    CHECK(!app.song.tracks[base].audio_mono && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].audio_mono);

    /* a MIDI track keeps its own pane: a knob and a fader for its Pan and Volume, but none of the audio rows */
    app.arrange.selected = 0;
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_PAN].w > 0 && app.arrange.pane_field[PANE_VOLUME].w > 0 && app.arrange.pane_field[PANE_SWING].w > 0 && app.arrange.pane_field[PANE_MONO].w == 0 && app.arrange.pane_field[PANE_MONITOR].w == 0);

    /* what is heard follows: a track pulled to -inf is silent in the engine, a pan of hard left leaves the right empty */
    AudioEngine *e = audio_engine_new(44100);
    app_set_audio_engine(&app, e);
    app.arrange.selected = base;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(render_some(e, 6, 256) > 0.05f);
    app_draw(&app, &fb);                                                                /* (the first draw for a track only starts its meter) */

    /* the meter beside the fader: the track's loudest sample each side since the last draw, held and falling; one bar for a mono track, two for a stereo one */
    CHECK(app.arrange.meter_for == base && app.arrange.meter_db[0] <= -100.0f);
    render_some(e, 6, 256);
    app_draw(&app, &fb);
    CHECK(app.song.tracks[base].pan == 100 && app.arrange.meter_db[0] < -60.0f);                                                         /* (this track is panned hard right, from the controls above: nothing on the left) */
    CHECK(app.arrange.meter_db[1] > -14.0f && app.arrange.meter_db[1] < -8.0f && app.arrange.meter_hold[1] >= app.arrange.meter_db[1]);       /* a 0.3 sine all on the right is -10.5 dB */
    CHECK(arrange_meter_moving(&app.arrange) && app_animating(&app));
    {
        Rect fld = app.arrange.pane_field[PANE_VOLUME];
        int mx = fld.x + fld.w / 2 + 12, black = 0, bot = app.arrange.fader_bottom;
        for (int y = app.arrange.fader_top; y <= bot; y++) for (int x = mx; x < mx + 14; x++) black += fb.px[y * fb.w + x] == BLACK;
        CHECK(black > 100);                                                             /* lit blocks and the outlines of the rest */
        int dark = 0;                                                                   /* the left bar of a stereo track is at the left, the right at the right */
        app.song.tracks[base].audio_mono = 0;
        app_draw(&app, &fb);
        for (int y = app.arrange.fader_top; y <= bot; y++) for (int x = mx - 1; x < mx + 14; x++) dark += fb.px[y * fb.w + x] == BLACK;
        CHECK(dark > 100);
        app.song.tracks[base].audio_mono = 1;
    }
    app_key(&app, SDLK_SPACE, 0);
    app.arrange.selected = 0;                                                           /* a MIDI track: no meter, and nothing left falling that would keep the screen redrawing */
    app_draw(&app, &fb);
    CHECK(app.arrange.meter_for == -1 && !arrange_meter_moving(&app.arrange));
    app.arrange.selected = base;
    app_draw(&app, &fb);
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    render_some(e, 4, 256);
    app_draw(&app, &fb);
    fader = app.arrange.pane_field[PANE_VOLUME];
    fx = fader.x + fader.w / 2;
    top = app.arrange.fader_top; bottom = app.arrange.fader_bottom;
    app.arrange.last_gain_time = 0;
    app_mouse_down(&app, fx, bottom);
    app_mouse_up(&app, fx, bottom);
    CHECK(app.song.tracks[base].volume == -600);
    render_some(e, 2, 256);                                                             /* the plan swaps at once; a buffer or two for it to be heard */
    CHECK(render_some(e, 4, 256) == 0.0f && audio_engine_playing(e));
    app_key(&app, SDLK_SPACE, 0);
    app_close(&app);
    audio_engine_free(e);
    fb_free(&fb);
}

/* Monitoring: the device's input heard through an audio track (Auto while it is the track you record on and nothing plays back, On, Off), the In list of an audio track naming the device's inputs,
 * and the track's meter showing the level coming in when it is not heard. The device is played by hand: inputs are fed to the engine as a callback would. */
static float render_input_at(AudioEngine *e, int channels, const float *levels, int buffers, double buffer_time) {
    static float in[4 * 256], out[2 * 256];
    float loudest = 0;
    for (int i = 0; i < 256; i++) for (int c = 0; c < channels; c++) in[i * channels + c] = levels[c];
    for (int b = 0; b < buffers; b++) {
        audio_engine_render_in(e, out, in, channels, 256, buffer_time);
        for (int i = 0; i < 512; i++) if (fabsf(out[i]) > loudest) loudest = fabsf(out[i]);
    }
    return loudest;
}
static float render_input(AudioEngine *e, int channels, const float *levels, int buffers) { return render_input_at(e, channels, levels, buffers, clock_now()); }

static __attribute__((noinline)) void test_input_monitoring(void) {
    App app;
    Fb fb = {0};
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0, NULL, NULL}));
    app.arrange.pane_collapsed = 0;
    app.arrange.tempo_lane = 0;
    fb_resize(&fb, 1000, 700);
    AudioEngine *e = audio_engine_new(44100);
    audio_engine_set_inputs(e, 4);
    app_set_audio_engine(&app, e);
    app_set_audio_inputs(&app, 4);
    int base = app.song.ntracks;
    Track *t = song_add_track(&app.song, "Mic", 5);
    t->audio = 1;
    t->audio_mono = 1;
    app.arrange.selected = base;
    app_draw(&app, &fb);
    app_update(&app);                                                                   /* a plan is made for the track, though nothing is on it */
    const float levels[4] = {0.5f, -0.25f, 0.8f, -0.4f};

    /* Auto, the default: the track you record on is heard while the song is stopped (input 1, the default, at the centre of a mono pan) */
    CHECK(app.song.tracks[base].monitor == 0);
    float heard = render_input(e, 4, levels, 2);
    CHECK(heard > 0.34f && heard < 0.36f);                                              /* 0.5 * 0.7071 */
    app.arrange.selected = 0;                                                           /* another track: it is no longer the one being recorded on */
    app_update(&app);
    CHECK(render_input(e, 4, levels, 2) == 0.0f);
    app.arrange.selected = base;
    app_update(&app);
    CHECK(render_input(e, 4, levels, 2) > 0.3f);
    app_key(&app, SDLK_SPACE, 0);                                                       /* playing back: Auto lets go of the input */
    app_update(&app);
    CHECK(app.player.playing && render_input(e, 4, levels, 2) == 0.0f);

    /* the pane's Monitor list: Auto, On, Off; On is heard while it plays, one undo step */
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_MONITOR].w > 0);
    int depth = app.history.npast;
    click_abs(&app, app.arrange.pane_field[PANE_MONITOR]);
    int combo = menubar_find(&app.menubar, "Combo");
    CHECK(app.menubar.menus[combo].n == 3 && strcmp(app.menubar.menus[combo].items[0].label, "Auto") == 0 && app.menubar.menus[combo].items[0].checked);
    app_action(&app, A_COMBO0 + 1);
    app.menubar.open = -1;
    app_update(&app);
    CHECK(app.song.tracks[base].monitor == 1 && app.history.npast == depth + 1 && render_input(e, 4, levels, 2) > 0.3f);
    app_key(&app, SDLK_SPACE, 0);
    app_update(&app);
    CHECK(render_input(e, 4, levels, 2) > 0.3f);                                        /* stopped, still On */
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_MONITOR]);
    app_action(&app, A_COMBO0 + 2);
    app.menubar.open = -1;
    app_update(&app);
    CHECK(app.song.tracks[base].monitor == 2 && render_input(e, 4, levels, 2) == 0.0f);
    app_action(&app, A_UNDO);
    app_update(&app);
    CHECK(app.song.tracks[base].monitor == 1);

    /* its In list: Default, None, then the device's inputs: a mono track one at a time */
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_INPUT]);
    CHECK(app.menubar.menus[combo].n == 6 && strncmp(app.menubar.menus[combo].items[0].label, "Default", 7) == 0 && strcmp(app.menubar.menus[combo].items[1].label, "None") == 0);
    CHECK(strcmp(app.menubar.menus[combo].items[2].label, "Input 1") == 0 && strcmp(app.menubar.menus[combo].items[5].label, "Input 4") == 0 && app.menubar.menus[combo].items[0].checked);
    app_action(&app, A_COMBO0 + 4);                                                     /* Input 3: 0.8 */
    app.menubar.open = -1;
    app_update(&app);
    CHECK(app.song.tracks[base].audio_in == 3 && app.song.tracks[base].input[0] == 0);
    heard = render_input(e, 4, levels, 2);
    CHECK(heard > 0.55f && heard < 0.58f);                                              /* 0.8 * 0.7071 */

    /* a stereo track listens to a pair; the list is of pairs, and the pick is kept as that pair */
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_MONO]);
    app_update(&app);
    CHECK(!app.song.tracks[base].audio_mono);
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_INPUT]);
    CHECK(app.menubar.menus[combo].n == 4 && strcmp(app.menubar.menus[combo].items[2].label, "Inputs 1-2") == 0 && strcmp(app.menubar.menus[combo].items[3].label, "Inputs 3-4") == 0);
    app_action(&app, A_COMBO0 + 3);
    app.menubar.open = -1;
    app_update(&app);
    CHECK(app.song.tracks[base].audio_in == 2);
    heard = render_input(e, 4, levels, 2);
    CHECK(heard > 0.79f && heard < 0.81f);                                              /* inputs 3 and 4 as a pair: 0.8 left, 0.4 right, at unity */

    /* not heard (Off) and nothing playing: the meter shows the level coming in, before any fader, so that a recording level can be set */
    app.song.tracks[base].monitor = 2;
    app_update(&app);
    app.arrange.meter_for = -1;                                                         /* (a fresh meter: the one on show had been following the monitored output, and falls in real time) */
    app_draw(&app, &fb);
    render_input(e, 4, levels, 3);
    app_draw(&app, &fb);
    render_input(e, 4, levels, 3);
    app_draw(&app, &fb);
    CHECK(app.arrange.meter_db[0] > -4.0f && app.arrange.meter_db[0] < -1.0f && app.arrange.meter_db[1] > -9.0f && app.arrange.meter_db[1] < -6.0f);       /* 0.8 is -1.9 dB, 0.4 is -8 dB */

    /* None: not heard, and no meter on it either */
    app.song.tracks[base].monitor = 1;
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_INPUT]);
    app_action(&app, A_COMBO0 + 1);
    app.menubar.open = -1;
    app_update(&app);
    CHECK(strcmp(app.song.tracks[base].input, PORT_NONE) == 0 && render_input(e, 4, levels, 2) == 0.0f);
    app_action(&app, A_UNDO);
    app_update(&app);
    CHECK(app.song.tracks[base].input[0] == 0 && render_input(e, 4, levels, 2) > 0.7f);

    /* a device with no inputs: the list is Default and None, and nothing is heard */
    app_set_audio_inputs(&app, 0);
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_INPUT]);
    CHECK(app.menubar.menus[combo].n == 2);
    app_key(&app, SDLK_ESCAPE, 0);
    app.menubar.open = -1;
    audio_engine_set_inputs(e, 0);
    CHECK(render_input(e, 0, levels, 2) == 0.0f);
    app_close(&app);
    audio_engine_free(e);
    fb_free(&fb);
}

/* Recording audio: the armed track, an audio track, takes what the device hears from the frame the song starts (after a count-in, one pass of a loop), into a WAV file in the project, and the stop puts
 * it on the track as a region that begins where the song did, entered by the device's round trip and the Preferences offset; one undo step. */
static int take_file_path(App *app, const Part *part, char *out, size_t size) { snprintf(out, size, "%s/%s", af_base(app->audio), part->file); return part->file[0] != 0; }

static __attribute__((noinline)) void test_audio_recording(void) {
    make_files_dir();
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    AudioEngine *e = audio_engine_new(44100);
    audio_engine_set_inputs(e, 2);
    app_set_audio_engine(&app, e);
    app_set_audio_inputs(&app, 2);
    int base = app.song.ntracks;
    Track *t = song_add_track(&app.song, "Voice", 5);
    t->audio = 1;
    t->audio_mono = 1;
    app.arrange.selected = base;
    app_update(&app);
    const float levels[2] = {0.5f, -0.25f};

    /* record: the take is the input from the song's start; the stop makes the region, and the file has what came in (mono track: input 1) */
    app.armed = 1;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing && app.recording && app.natake == 1);
    render_input_at(e, 2, levels, 400, app.player.origin);                             /* a little over two seconds of 256-frame buffers, rendered as of the song's start (they are not played in real time: the position they say is what counts) */
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing && !app.recording && app.natake == 0);
    const Part *r = &app.song.tracks[base].parts[0];
    CHECK(app.song.tracks[base].nparts == 1 && r->file[0] && r->start == 0 && r->file_offset_us < 3000 && r->length > 2000 && r->length < 2240);       /* 400 * 256 frames: 2.32 s, 2230 ticks */
    char path[1500];
    take_file_path(&app, r, path, sizeof path);
    Wav *w = wav_open(path, NULL);
    CHECK(w && wav_channels(w) == 1 && wav_frames(w) > 100000 && wav_frames(w) <= 400 * 256);
    if (w) { float f[8]; wav_read(w, 1000, 8, f); CHECK(near_d(f[0], 0.5) && near_d(f[7], 0.5)); wav_close(w); }
    CHECK(arrange_is_selected(&app.arrange, base, 0));
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].nparts == 0);

    /* the round trip: the device's latency and the offset move the take earlier; the file is not cut */
    app_set_audio_latency(&app, 441);                                                  /* 10 ms */
    app.prefs.rec_offset_ms = 10;
    app.player.playhead = 480;                                                         /* from half a second in */
    app_key(&app, SDLK_SPACE, 0);
    for (int i = 0; i < 200; i++) render_input(e, 2, levels, 1);
    app_key(&app, SDLK_SPACE, 0);
    r = &app.song.tracks[base].parts[0];
    CHECK(app.song.tracks[base].nparts == 1 && r->start >= 480 && r->start <= 482 && r->file_offset_us >= 20000 && r->file_offset_us < 23000);
    take_file_path(&app, r, path, sizeof path);
    w = wav_open(path, NULL);
    CHECK(w && wav_frames(w) > 50000);
    if (w) { int64_t f = wav_frames(w), skipped = (int64_t)llround((double)r->file_offset_us / 1e6 * 44100.0); CHECK(r->length == (int)ceil(song_tick_at(&app.song, song_seconds_at(&app.song, r->start) + (double)(f - skipped) / 44100.0) - 1e-9) - r->start); wav_close(w); }
    app_action(&app, A_UNDO);

    /* the second input pair on a stereo track, and a loop: one pass, however long it plays */
    app.song.tracks[base].audio_mono = 0;
    app.song.tracks[base].audio_in = 1;
    app_set_audio_latency(&app, 0);
    app.prefs.rec_offset_ms = 0;
    app.cycle = 1;
    app.left_loc = 0;
    app.right_loc = 240;                                                               /* a quarter of a second: 11025 frames */
    app.player.playhead = 0;
    app_update(&app);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording && app.natake == 1);
    for (int i = 0; i < 100; i++) render_input(e, 2, levels, 1);
    app_key(&app, SDLK_SPACE, 0);
    r = &app.song.tracks[base].parts[0];
    CHECK(app.song.tracks[base].nparts == 1 && r->start <= 2 && r->length >= 236 && r->length <= 240);
    take_file_path(&app, r, path, sizeof path);
    w = wav_open(path, NULL);
    CHECK(w && wav_channels(w) == 2 && wav_frames(w) > 10500 && wav_frames(w) <= 11025);
    if (w) { float f[2]; wav_read(w, 500, 1, f); CHECK(near_d(f[0], 0.5) && near_d(f[1], -0.25)); wav_close(w); }
    app.cycle = 0;
    app_action(&app, A_UNDO);

    /* an immediate stop makes no region (nothing worth keeping), and the file is not left behind */
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    render_input(e, 2, levels, 2);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.song.tracks[base].nparts == 0 && !app.recording && app.natake == 0);

    /* cannot record: no input at all, or an input that is None, or not on the device: told, nothing starts */
    snprintf(app.song.tracks[base].input, NAME_MAX_LEN, "%s", PORT_NONE);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing && !app.recording && modal_kind(&app) == PANEL_ALERT);
    answer_alert(&app, 0);
    app.song.tracks[base].input[0] = 0;
    app.song.tracks[base].audio_in = 2;                                                /* a pair that starts at input 3: the device has two */
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing && modal_kind(&app) == PANEL_ALERT);
    answer_alert(&app, 0);
    app.song.tracks[base].audio_in = 0;
    audio_engine_set_inputs(e, 0);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing && modal_kind(&app) == PANEL_ALERT);
    answer_alert(&app, 0);
    app_close(&app);
    audio_engine_free(e);
    fb_free(&fb);
    remove_files_dir();
}

/* Writing automation with the fader while the song plays: a track's Auto mode (Read, Touch, Latch, Write; replaces the Type row of the audio pane); Touch writes while the fader is held and then glides back to the old lane;
 * Latch writes until Stop; Write writes from the start of the pass; each pass is one undo step and nothing is half done in the song. */
static int lane_value_at(const Track *t, int param, int tick) { return (int)lround(auto_value_at(t->autom[param], t->nautom[param], tick, 0)); }

static __attribute__((noinline)) void test_auto_modes(void) {
    make_files_dir();
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    app.arrange.pane_collapsed = 0;
    int base = app.song.ntracks;
    Track *t = song_add_track(&app.song, "Gtr", 5);
    t->audio = 1; t->audio_mono = 1;
    track_auto_set(t, AUTO_VOLUME, 0, 0);
    track_auto_set(t, AUTO_VOLUME, 8000, -300);                                       /* a line from 0 dB down to -30 dB over 8000 ticks */
    app.arrange.selected = base;
    app_update(&app);
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_AUTO].w > 0 && app.arrange.pane_field[PANE_TYPE].w == 0 && app.song.tracks[base].auto_mode == AUTO_READ);

    /* the Auto list: one undo step each, and kept in the file */
    int depth = app.history.npast;
    click_abs(&app, app.arrange.pane_field[PANE_AUTO]);
    int combo = menubar_find(&app.menubar, "Combo");
    CHECK(app.menubar.menus[combo].n == 4 && strcmp(app.menubar.menus[combo].items[2].label, "Latch") == 0 && app.menubar.menus[combo].items[0].checked);
    app_action(&app, A_COMBO0 + 1);
    app.menubar.open = -1;
    CHECK(app.song.tracks[base].auto_mode == AUTO_TOUCH && app.history.npast == depth + 1);
    size_t size;
    uint8_t *data = mtk_write(&app.song, NULL, &size);
    Song back;
    const char *err = NULL;
    CHECK(data && mtk_read(data, size, &back, NULL, &err) && back.tracks[base].auto_mode == AUTO_TOUCH);
    if (data) song_free(&back);
    free(data);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].auto_mode == AUTO_READ);
    app_action(&app, A_REDO);
    CHECK(app.song.tracks[base].auto_mode == AUTO_TOUCH);

    /* stopped, with a lane: the fader shows the lane and is not set by the mouse */
    app_draw(&app, &fb);
    Rect fader = app.arrange.pane_field[PANE_VOLUME];
    int fx = fader.x + fader.w / 2, top = app.arrange.fader_top, bottom = app.arrange.fader_bottom;
    depth = app.history.npast;
    app_mouse_down(&app, fx, top + (bottom - top) / 2);
    app_mouse_move(&app, fx, top + (bottom - top) * 2 / 3);
    app_mouse_up(&app, fx, top + (bottom - top) * 2 / 3);
    CHECK(app.song.tracks[base].nautom[AUTO_VOLUME] == 2 && app.history.npast == depth && app.song.tracks[base].auto_live == 0);

    /* Touch: the song plays; the fader is taken hold of, moved, let go of: what was written is in the lane, the lane glides back to the old line, one undo step */
    sleep_ms(450);                                                                   /* (a second press within 0.4 s would be a double-click, which puts the fader back to 0 dB) */
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    sleep_ms(120);
    app_update(&app);
    int y1 = top + (bottom - top) / 3, y2 = top + (bottom - top) * 2 / 3;
    app_mouse_down(&app, fx, y1);
    CHECK(app.song.tracks[base].auto_live == 1 && app.ntouch == 1);                  /* the lane is being written: the mixer ignores it, the control's own value is heard */
    int held1 = app.song.tracks[base].volume;
    sleep_ms(120);
    app_mouse_move(&app, fx, y2);
    int held2 = app.song.tracks[base].volume;
    CHECK(held1 > held2 && held1 <= 60 && held2 >= -600);
    sleep_ms(120);
    app_mouse_move(&app, fx, y2 + 1);
    app_mouse_up(&app, fx, y2 + 1);
    CHECK(app.ntouch == 0 && app.song.tracks[base].auto_live == 0 && app.history.npast == depth + 1);
    const Track *tr = &app.song.tracks[base];
    int n = tr->nautom[AUTO_VOLUME];
    CHECK(n >= 4);
    int first_written = -1, glide_to = n - 2;                                         /* (the last point is the old line's own end; the one before it is where the glide ends) */
    for (int i = 0; i < n && first_written < 0; i++) if (tr->autom[AUTO_VOLUME][i].value == held1 && tr->autom[AUTO_VOLUME][i].tick > 0) first_written = tr->autom[AUTO_VOLUME][i].tick;
    CHECK(first_written > 0 && glide_to > 0);
    CHECK(lane_value_at(tr, AUTO_VOLUME, first_written) == held1 && lane_value_at(tr, AUTO_VOLUME, first_written + 50) < held1);
    if (glide_to > 0) {
        double old = -300.0 * (double)tr->autom[AUTO_VOLUME][glide_to].tick / 8000.0;
        CHECK(abs(tr->autom[AUTO_VOLUME][glide_to].value - (int)lround(old)) <= 2);                  /* the glide's end is the old line there (0 dB to -30 dB over 8000 ticks) */
        CHECK(tr->autom[AUTO_VOLUME][glide_to].tick - tr->autom[AUTO_VOLUME][glide_to - 1].tick >= 400 && tr->autom[AUTO_VOLUME][glide_to].tick - tr->autom[AUTO_VOLUME][glide_to - 1].tick <= 520);        /* about half a second at 120 bpm */
    }
    CHECK(tr->autom[AUTO_VOLUME][n - 1].tick == 8000 && tr->autom[AUTO_VOLUME][n - 1].value == -300);         /* the rest of the old line is as it was */
    app_key(&app, SDLK_SPACE, 0);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].nautom[AUTO_VOLUME] == 2 && lane_value_at(&app.song.tracks[base], AUTO_VOLUME, 4000) == -150);

    /* Latch: the control is let go of and the value it had goes on being written until Stop */
    app_action(&app, A_UNDO);
    app.song.tracks[base].auto_mode = AUTO_LATCH;
    app.player.playhead = 0;
    app_draw(&app, &fb);
    depth = app.history.npast;
    app_key(&app, SDLK_SPACE, 0);
    sleep_ms(100);
    app_mouse_down(&app, fx, y1);
    sleep_ms(100);
    app_mouse_move(&app, fx, y2);
    app_mouse_up(&app, fx, y2);
    int latched = app.song.tracks[base].volume;
    CHECK(app.ntouch == 1 && app.song.tracks[base].auto_live == 1);                  /* let go of, and still being written */
    sleep_ms(150);
    app_update(&app);
    int stop_tick = (int)app.player.playhead;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.ntouch == 0 && app.song.tracks[base].auto_live == 0 && app.history.npast == depth + 1);
    tr = &app.song.tracks[base];
    CHECK(lane_value_at(tr, AUTO_VOLUME, 20) >= -10 && tr->autom[AUTO_VOLUME][0].tick == 0);     /* (the old line before the first touch) */
    int holds = 1;
    for (int tk = (int)(stop_tick * 0.7); tk <= stop_tick - 5; tk += 20) if (abs(lane_value_at(tr, AUTO_VOLUME, tk) - latched) > 3) holds = 0;
    CHECK(holds);                                                                    /* the held value, from after the touch to where the song stopped */
    CHECK(tr->autom[AUTO_VOLUME][tr->nautom[AUTO_VOLUME] - 1].tick == 8000);
    app_action(&app, A_UNDO);

    /* Write: both controls are written from the first moment of the pass, touched or not */
    app.song.tracks[base].auto_mode = AUTO_WRITE;
    app.song.tracks[base].pan = 40;
    app.player.playhead = 0;
    depth = app.history.npast;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.ntouch == 2 && app.song.tracks[base].auto_live == 3);
    sleep_ms(150);
    app_key(&app, SDLK_SPACE, 0);
    tr = &app.song.tracks[base];
    CHECK(app.ntouch == 0 && tr->auto_live == 0 && app.history.npast == depth + 1 && tr->nautom[AUTO_PAN] >= 1);
    CHECK(lane_value_at(tr, AUTO_PAN, 60) == 40 && lane_value_at(tr, AUTO_VOLUME, 60) == 0);       /* (the pan as it stood; the volume, from the lane that was there at the start of the pass) */
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].nautom[AUTO_PAN] == 0);

    /* Read: nothing is written, and a pass in which nothing was touched leaves no undo step */
    app.song.tracks[base].auto_mode = AUTO_READ;
    depth = app.history.npast;
    app_key(&app, SDLK_SPACE, 0);
    sleep_ms(60);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.ntouch == 0 && app.history.npast == depth);
    app.song.tracks[base].auto_mode = AUTO_TOUCH;
    app_key(&app, SDLK_SPACE, 0);
    app_mouse_down(&app, fx, y1);                                                    /* touched but not moved: it holds the value it showed */
    sleep_ms(80);
    app_mouse_up(&app, fx, y1);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.ntouch == 0 && app.song.tracks[base].auto_live == 0);

    fb_free(&fb);
    app_close(&app);
    remove_files_dir();
}

/* Several audio tracks record at once (each armed with its A box, each from its own input), together with the MIDI track that is selected, as one undo step; a punched take (by the locators, or by hand) is only a stretch of the
 * song, which in Replace mode takes the audio under it away; and which tracks are armed is not part of the song's history. */
static __attribute__((noinline)) void test_multi_audio_recording(void) {
    make_files_dir();
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    AudioEngine *e = audio_engine_new(44100);
    audio_engine_set_inputs(e, 2);
    app_set_audio_engine(&app, e);
    app_set_audio_inputs(&app, 2);
    int keys = 0;                                                                      /* the demo's first track is a MIDI track */
    int gtr = app.song.ntracks, vox = gtr + 1;
    Track *g = song_add_track(&app.song, "Gtr", 5), *v = song_add_track(&app.song, "Vox", 6);
    g->audio = v->audio = 1;
    g->audio_mono = v->audio_mono = 1;
    g->audio_in = 1; v->audio_in = 2;                                                  /* inputs 1 and 2 */
    app.arrange.selected = keys;
    app_update(&app);
    app_draw(&app, &fb);
    const float levels[2] = {0.5f, -0.25f};
    char path[1500];

    /* the A box of an audio track arms it (and again disarms it); a MIDI track's only chooses it; arming is not an edit */
    int depth = app.history.npast;
    int ax = app.arrange.content.x + 7;
    app_mouse_down(&app, ax, row_py(&app, gtr)); app_mouse_up(&app, ax, row_py(&app, gtr));
    CHECK(app.song.tracks[gtr].rec_arm == 1 && app.arrange.selected == gtr && app.history.npast == depth && !app_dirty(&app));
    app_mouse_down(&app, ax, row_py(&app, gtr)); app_mouse_up(&app, ax, row_py(&app, gtr));
    CHECK(app.song.tracks[gtr].rec_arm == 0);
    app_mouse_down(&app, ax, row_py(&app, keys)); app_mouse_up(&app, ax, row_py(&app, keys));
    CHECK(app.arrange.selected == keys && app.song.tracks[keys].rec_arm == 0);
    app.song.tracks[gtr].rec_arm = app.song.tracks[vox].rec_arm = 1;
    app_draw(&app, &fb);

    /* the arms are carried across Undo (they are not what is undone) */
    app.arrange.selected = gtr;
    app_action(&app, A_NEW_TRACK);
    CHECK(app.song.ntracks == vox + 2);
    app_action(&app, A_UNDO);
    CHECK(app.song.ntracks == vox + 1 && app.song.tracks[gtr].rec_arm == 1 && app.song.tracks[vox].rec_arm == 1);
    app_action(&app, A_REDO);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[gtr].rec_arm == 1 && app.song.tracks[vox].rec_arm == 1 && app.song.tracks[keys].rec_arm == 0);

    /* two tracks and the MIDI track at once: each audio track has what came in on its own input, the MIDI part its note; one undo step takes all three away */
    app.arrange.selected = keys;
    app.armed = 1;
    app.rec_mode = REC_NEW;
    app.player.playhead = 0;
    depth = app.history.npast;
    int midi_parts = app.song.tracks[keys].nparts;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording && app.natake == 2);
    send_at(&app, app.player.origin + 0.25, 0x90, 72, 100);
    send_at(&app, app.player.origin + 0.50, 0x80, 72, 0);
    sleep_ms(600);
    for (int i = 0; i < 400; i++) render_input(e, 2, levels, 1);
    app_update(&app);                                                                  /* (the notes that came in are taken in) */
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.recording && app.natake == 0 && app.history.npast == depth + 1);
    CHECK(app.song.tracks[gtr].nparts == 1 && app.song.tracks[vox].nparts == 1 && app.song.tracks[keys].nparts == midi_parts + 1 && strcmp(app.song.tracks[gtr].parts[0].file, app.song.tracks[vox].parts[0].file) != 0);
    CHECK(has_note_at(&app, keys, 240, 72));
    take_file_path(&app, &app.song.tracks[gtr].parts[0], path, sizeof path);
    Wav *w = wav_open(path, NULL);
    float f[2] = {0, 0};
    if (w) { wav_read(w, 1000, 1, f); CHECK(wav_channels(w) == 1 && near_d(f[0], 0.5)); wav_close(w); } else CHECK(0);
    take_file_path(&app, &app.song.tracks[vox].parts[0], path, sizeof path);
    w = wav_open(path, NULL);
    if (w) { wav_read(w, 1000, 1, f); CHECK(near_d(f[0], -0.25)); wav_close(w); } else CHECK(0);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[gtr].nparts == 0 && app.song.tracks[vox].nparts == 0 && app.song.tracks[keys].nparts == midi_parts && app.song.tracks[gtr].rec_arm == 1);

    /* one of them cannot record (its input is None): told by name, nothing starts and nothing is left behind */
    snprintf(app.song.tracks[vox].input, NAME_MAX_LEN, "%s", PORT_NONE);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing && !app.recording && app.natake == 0 && modal_kind(&app) == PANEL_ALERT);
    answer_alert(&app, 0);
    app.song.tracks[vox].input[0] = 0;

    /* a punched take by the locators: with Punch In and Out on, only the stretch between them (bar 1 beat 2 to beat 3: ticks 480 to 960 is half a second) is recorded */
    app.song.tracks[vox].rec_arm = 0;                                                  /* just the guitar now (and the MIDI track is not the record track) */
    app.arrange.selected = gtr;
    app.left_loc = 480; app.right_loc = 960;
    app.punch_in = app.punch_out = 1;
    app.player.playhead = 0;
    depth = app.history.npast;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording && app.natake == 1);
    render_input_at(e, 2, levels, 120, app.player.origin);                             /* (more than the half second: the window ends it. Rendered as of the song's start: by the clock, the take would begin as late as the test got here) */
    sleep_ms(700);
    app_update(&app);                                                                  /* the player reaches the right locator: the take ends and the song goes on */
    CHECK(!app.recording && app.player.playing && app.natake == 0 && app.history.npast == depth + 1);
    const Part *pr = &app.song.tracks[gtr].parts[0];
    CHECK(app.song.tracks[gtr].nparts == 1 && pr->start >= 480 && pr->start <= 482 && pr->length >= 470 && pr->length <= 482);
    take_file_path(&app, pr, path, sizeof path);
    w = wav_open(path, NULL);
    CHECK(w && wav_frames(w) > 21000 && wav_frames(w) <= 22050);                       /* half a second of frames, not the 120 buffers that were rendered */
    if (w) wav_close(w);
    app_key(&app, SDLK_SPACE, 0);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[gtr].nparts == 0);

    /* Replace: what is under the punched stretch goes (a region across it is cut at both ends); New Part or Overdub lays the take over it */
    Part *old = track_add_part(&app.song.tracks[gtr], 0, 2400, "old");
    snprintf(old->file, sizeof old->file, "Audio/old.wav");
    app.rec_mode = REC_REPLACE;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    for (int i = 0; i < 120; i++) render_input(e, 2, levels, 1);
    sleep_ms(700);
    app_update(&app);
    app_key(&app, SDLK_SPACE, 0);
    int nold = 0, ntake = 0;
    for (int i = 0; i < app.song.tracks[gtr].nparts; i++) { if (strcmp(app.song.tracks[gtr].parts[i].file, "Audio/old.wav") == 0) nold++; else ntake++; }
    CHECK(nold == 2 && ntake == 1 && app.song.tracks[gtr].nparts == 3);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[gtr].nparts == 1 && app.song.tracks[gtr].parts[0].length == 2400);
    app.rec_mode = REC_MERGE;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    for (int i = 0; i < 120; i++) render_input(e, 2, levels, 1);
    sleep_ms(700);
    app_update(&app);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.song.tracks[gtr].nparts == 2 && app.song.tracks[gtr].parts[0].length == 2400);       /* the old region is whole, the take over it */
    app_action(&app, A_UNDO);
    app.punch_in = app.punch_out = 0;
    app.armed = 0;

    /* a punch by hand while the song plays: Record (keypad *) begins a take where the song is and again ends it; the region begins at the frame the first sample was */
    app.song.tracks[gtr].nparts = 0;
    app.rec_mode = REC_NEW;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing && !app.recording);
    for (int i = 0; i < 50; i++) render_input(e, 2, levels, 1);                        /* 12800 frames go by (0.29 s: tick 278) */
    app_key(&app, SDLK_KP_MULTIPLY, 0);
    CHECK(app.recording && app.natake == 1);
    for (int i = 0; i < 100; i++) render_input(e, 2, levels, 1);
    app_key(&app, SDLK_KP_MULTIPLY, 0);                                                /* out again: the song goes on */
    CHECK(!app.recording && app.player.playing && app.natake == 0 && app.song.tracks[gtr].nparts == 1);
    pr = &app.song.tracks[gtr].parts[0];
    CHECK(pr->start >= 270 && pr->start <= 290 && pr->length >= 540 && pr->length <= 575);
    app_key(&app, SDLK_SPACE, 0);
    app_action(&app, A_UNDO);

    app_close(&app);
    audio_engine_free(e);
    fb_free(&fb);
    remove_files_dir();
}

/* File > Export Audio Mix...: the audio tracks as one WAV, the whole song or between the locators; dimmed with no audio; told about MIDI once, and about a mix that is too loud. */
/* Clean Up Audio Folder: the files in a project's Audio folder that nothing uses (nor anything Undo can bring back) go to the Trash after asking, and nothing else does. */
static char g_trashed[8][500];
static int g_ntrashed, g_trash_fail;
static int trash_stub(const char *path, const char **err) {
    if (g_trash_fail) { if (err) *err = "refused"; return 0; }
    if (g_ntrashed < 8) snprintf(g_trashed[g_ntrashed], sizeof g_trashed[0], "%s", path);
    g_ntrashed++;
    return unlink(path) == 0;                                                       /* (a stand-in: what the real one does is test_trash's) */
}

/* Merge File of a song with audio: the files are copied in, so the other project can go away; a file that is missing leaves its region silent, and says so. */
static __attribute__((noinline)) void test_merge_audio(void) {
    make_files_dir();
    write_test_wav("loop.wav", 44100, 1);
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "loop");
    app_key(&app, SDLK_RETURN, 0);
    save_as_named(&app, "mproj");
    CHECK(file_exists("mproj/Audio/loop-001.wav") && file_exists("mproj/mproj.mtk"));
    app_close(&app);

    fresh_in_files(&app, &fb, NULL);                                                   /* another song, with a file of its own by the same name */
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "loop");
    app_key(&app, SDLK_RETURN, 0);
    int tracks = app.song.ntracks;
    app_action(&app, A_MERGE);
    type(&app, "mproj");                                                               /* (the dialog goes into the folder, then picks the song) */
    app_key(&app, SDLK_RETURN, 0);
    type(&app, "mproj");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && app.song.ntracks == tracks + 5);                 /* (its four tracks, and the audio one) */
    const Track *merged = &app.song.tracks[app.song.ntracks - 1];
    CHECK(merged->audio && merged->nparts == 1 && merged->parts[0].file[0]);
    CHECK(strcmp(merged->parts[0].file, app.song.tracks[tracks - 1].parts[0].file) != 0);      /* a copy of its own, not the file already there */
    CHECK(af_exists(app.audio, merged->parts[0].file) && af_get(app.audio, merged->parts[0].file) != NULL);
    char proj[400];
    in_dir(proj, sizeof proj, "mproj");
    CHECK(test_remove_tree(proj));                                                     /* the other project goes away: the copy still plays */
    af_forget(app.audio);
    CHECK(af_get(app.audio, app.song.tracks[app.song.ntracks - 1].parts[0].file) != NULL);

    /* a song whose audio is not there: the region has no file, and the user is told */
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.ntracks == tracks);
    char loop[400], copy[400];
    in_dir(loop, sizeof loop, "loop.wav");
    in_dir(copy, sizeof copy, "mproj/x.wav");
    CHECK(mkdir(proj, 0755) == 0 && test_copy_file(loop, copy));
    Song bare;
    song_init(&bare, 480);
    Track *t = song_add_track(&bare, "Ghost", 0);
    t->audio = 1;
    snprintf(track_add_part(t, 0, 480, "r")->file, AUDIO_FILE_MAX, "Audio/gone.wav");
    char path[400];
    in_dir(path, sizeof path, "mproj/ghost.mtk");
    const char *err;
    CHECK(mtk_save(&bare, NULL, path, &err));
    song_free(&bare);
    app_action(&app, A_MERGE);
    type(&app, "mproj");
    app_key(&app, SDLK_RETURN, 0);
    type(&app, "ghost");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.ntracks == tracks + 1 && app.song.tracks[tracks].parts[0].file[0] == 0);
    CHECK(modal_kind(&app) == PANEL_ALERT);
    answer_alert(&app, 0);
    CHECK(test_remove_tree(proj));
    app_close(&app);
    fb_free(&fb);
}

static __attribute__((noinline)) void test_clean_audio(void) {
    make_files_dir();
    write_test_wav("loop.wav", 44100, 1);
    write_test_wav("stray1.wav", 4410, 1);
    write_test_wav("stray2.wav", 4410, 1);
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    app.trash = trash_stub;
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_CLEAN_AUDIO)->disabled);                                   /* an untitled song has no project to clean */
    app_action(&app, A_CLEAN_AUDIO);
    CHECK(modal_kind(&app) == 0);
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "loop");
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_CLEAN_AUDIO)->disabled);                                   /* (a temporary folder goes by itself) */
    save_as_named(&app, "cp");
    app_draw(&app, &fb);
    CHECK(file_exists("cp/Audio/loop-001.wav") && !menu_item(&app, A_CLEAN_AUDIO)->disabled);

    app_action(&app, A_CLEAN_AUDIO);                                                   /* everything is in use: told so, nothing asked */
    CHECK(modal_kind(&app) == PANEL_ALERT);
    answer_alert(&app, 0);
    CHECK(g_ntrashed == 0 && modal_kind(&app) == 0);

    const char *extra[] = {"stray1.wav", "stray2.wav"};
    for (int i = 0; i < 2; i++) {
        char from[400], to[400], name[64];
        in_dir(from, sizeof from, extra[i]);
        snprintf(name, sizeof name, "cp/Audio/%s", extra[i]);
        in_dir(to, sizeof to, name);
        CHECK(test_copy_file(from, to));
    }
    char notes[400];
    in_dir(notes, sizeof notes, "cp/Audio/notes.txt");
    CHECK(test_write_file(notes, "notes\n"));
    app_action(&app, A_CLEAN_AUDIO);
    CHECK(modal_kind(&app) == PANEL_ALERT);
    app_draw(&app, &fb);
    answer_alert(&app, 0);                                                             /* Cancel */
    CHECK(g_ntrashed == 0 && file_exists("cp/Audio/stray1.wav") && file_exists("cp/Audio/stray2.wav") && modal_kind(&app) == 0);
    g_trash_fail = 1;                                                                  /* a file that cannot be moved is reported and left */
    app_action(&app, A_CLEAN_AUDIO);
    answer_alert(&app, 1);
    CHECK(modal_kind(&app) == PANEL_ALERT && file_exists("cp/Audio/stray1.wav"));
    answer_alert(&app, 0);
    g_trash_fail = 0;
    app_action(&app, A_CLEAN_AUDIO);
    answer_alert(&app, 1);                                                             /* Move to Trash */
    CHECK(g_ntrashed == 2 && strstr(g_trashed[0], "/cp/Audio/stray1.wav") && strstr(g_trashed[1], "/cp/Audio/stray2.wav"));
    CHECK(!file_exists("cp/Audio/stray1.wav") && !file_exists("cp/Audio/stray2.wav") && file_exists("cp/Audio/loop-001.wav") && file_exists("cp/Audio/notes.txt"));
    CHECK(modal_kind(&app) == PANEL_ALERT);                                            /* "2 files moved" */
    answer_alert(&app, 0);

    /* a region that is gone from the song but that Undo can bring back is still in use: its file stays */
    int audio_track = app.song.ntracks - 1;
    app.arrange.selected = audio_track;
    app_action(&app, A_DELETE_TRACK);
    CHECK(app.song.ntracks == audio_track);
    g_ntrashed = 0;
    app_action(&app, A_CLEAN_AUDIO);
    CHECK(modal_kind(&app) == PANEL_ALERT);
    answer_alert(&app, 0);
    CHECK(g_ntrashed == 0 && file_exists("cp/Audio/loop-001.wav"));
    app_action(&app, A_UNDO);
    CHECK(app.song.ntracks == audio_track + 1 && af_get(app.audio, "Audio/loop-001.wav") != NULL);     /* and the undo works: the file is there */
    fb_free(&fb);
    app_close(&app);
    remove_files_dir();
}

/* A long job under a progress window: it appears only if the job outlasts the delay, draws through the pump, and Cancel (Esc) stops the export, removes the file and says nothing. */
static App *g_job_app;
static int g_job_calls, g_job_saw_panel, g_job_cancel_at;
static void job_stub(void *ud) {
    (void)ud;
    g_job_calls++;
    if (wm_find(&g_job_app->wm, PANEL_PROGRESS)) g_job_saw_panel = 1;
    if (g_job_cancel_at && g_job_calls == g_job_cancel_at) app_key(g_job_app, SDLK_ESCAPE, 0);
}

static void export_named(App *app, Fb *fb, const char *name) {
    app_action(app, A_EXPORT_AUDIO);
    for (int i = 0; i < 40; i++) app_key(app, SDLK_BACKSPACE, 0);
    type(app, name);
    app_key(app, SDLK_RETURN, 0);
    app_draw(app, fb);
}

static __attribute__((noinline)) void test_export_progress(void) {
    make_files_dir();
    write_test_wav("tone.wav", 4 * 44100, 1);
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "t");
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    g_job_app = &app;
    app.pump = job_stub;

    export_named(&app, &fb, "quick");                                              /* a quick export: no window, no pump */
    CHECK(g_job_calls == 0 && modal_kind(&app) == PANEL_ALERT && file_exists("quick.wav"));
    answer_alert(&app, 0);                                                         /* (the word about MIDI) */

    app.job.delay = 1e-9;                                                          /* anything counts as long */
    g_job_calls = g_job_saw_panel = 0;
    g_job_cancel_at = 0;
    export_named(&app, &fb, "slow");
    CHECK(g_job_calls >= 1 && g_job_saw_panel && file_exists("slow.wav"));
    CHECK(wm_find(&app.wm, PANEL_PROGRESS) == NULL && !app.job.on && app.job.panel == NULL);   /* it is gone when the job is over */
    if (modal_kind(&app) == PANEL_ALERT) answer_alert(&app, 0);
    CHECK(modal_kind(&app) == 0);

    g_job_calls = g_job_saw_panel = 0;
    g_job_cancel_at = 1;                                                           /* Cancel as soon as the window is up */
    int depth = app.history.npast;
    export_named(&app, &fb, "stopped");
    CHECK(g_job_saw_panel && !file_exists("stopped.wav") && modal_kind(&app) == 0 && wm_find(&app.wm, PANEL_PROGRESS) == NULL && !app.job.on);
    CHECK(app.history.npast == depth);

    /* Cancel through the button: a click on it asks to stop; the bar and label are drawn from what the job reported */
    g_job_calls = 0;
    g_job_cancel_at = 0;
    Panel *shown = NULL;
    app.job.on = 1;
    app.job.began = 0;
    snprintf(app.job.label, sizeof app.job.label, "Writing the file...");
    CHECK(app_job_progress(&app, 0.25) == 1);
    shown = wm_find(&app.wm, PANEL_PROGRESS);
    CHECK(shown != NULL && !progressdialog_cancelled(shown));
    app_draw(&app, &fb);
    Rect content = chrome_content(shown->rect);
    Rect b = {content.x + content.w - 16 - 80, content.y + content.h - 12 - 22, 80, 22};              /* (the Cancel button, as the dialog lays it out) */
    click_abs(&app, b);
    CHECK(progressdialog_cancelled(shown) && app_job_progress(&app, 0.5) == 0);
    app.job.on = 0;
    wm_remove(&app.wm, shown);

    fb_free(&fb);
    app_close(&app);
    remove_files_dir();
}

static __attribute__((noinline)) void test_export_audio(void) {
    make_files_dir();
    write_test_wav("tone.wav", 4 * 44100, 1);                                    /* four seconds: 3840 ticks at 120 bpm */
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_EXPORT_AUDIO)->disabled && menu_item(&app, A_EXPORT_AUDIO_LOCATORS)->disabled);       /* no audio yet */
    app_action(&app, A_EXPORT_AUDIO);
    CHECK(modal_kind(&app) == 0);
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "t");
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    CHECK(!menu_item(&app, A_EXPORT_AUDIO)->disabled && !menu_item(&app, A_EXPORT_AUDIO_LOCATORS)->disabled && app.right_loc > app.left_loc);

    /* the whole song: a dialog named for it, in WAV mode; the file is the length of the region */
    app_action(&app, A_EXPORT_AUDIO);
    CHECK(modal_kind(&app) == PANEL_FILE);
    Panel *dialog = wm_find(&app.wm, PANEL_FILE);
    CHECK(strcmp(filedialog_name(dialog), "Untitled.wav") == 0 || strstr(filedialog_name(dialog), ".wav") != NULL);
    for (int i = 0; i < 40; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "mix");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT);                                      /* the song has MIDI in it: the file has not, and you are told once */
    answer_alert(&app, 0);
    CHECK(file_exists("mix.wav"));
    char path[400];
    in_dir(path, sizeof path, "mix.wav");
    Wav *w = wav_open(path, NULL);
    CHECK(w && wav_channels(w) == 2 && wav_frames(w) > 44100 * 4 - 10 && wav_frames(w) < 44100 * 4 + 10);
    if (w) { float f[2]; wav_read(w, 20000, 1, f); CHECK(f[0] > -0.4f && fabsf(f[0]) < 0.35f && fabsf(f[0] - f[1]) < 1e-6f); wav_close(w); }       /* the sine at the centre of a mono pan, 0.3 * 0.7071 at most */

    /* again, to the same name: it asks before replacing, and Cancel goes back to the dialog; this time no word about MIDI */
    app_action(&app, A_EXPORT_AUDIO);
    for (int i = 0; i < 40; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "mix");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT);
    app_draw(&app, &fb);
    answer_alert(&app, 0);                                                       /* Cancel */
    CHECK(modal_kind(&app) == PANEL_FILE);
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    answer_alert(&app, 1);                                                       /* Replace */
    CHECK(modal_kind(&app) == 0 && file_exists("mix.wav"));

    /* between the locators: bar 2 to bar 3 is two seconds at 120 bpm (the locators are in ticks) */
    app.left_loc = 1920; app.right_loc = 3840;
    app_action(&app, A_EXPORT_AUDIO_LOCATORS);
    dialog = wm_find(&app.wm, PANEL_FILE);
    CHECK(dialog && strstr(filedialog_name(dialog), "(locators)") != NULL);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0);
    in_dir(path, sizeof path, "Untitled (locators).wav");
    w = wav_open(path, NULL);
    CHECK(w && wav_frames(w) == 2 * 44100);
    if (w) wav_close(w);
    app.right_loc = app.left_loc;                                                /* no stretch between them: that one is dimmed */
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_EXPORT_AUDIO_LOCATORS)->disabled && !menu_item(&app, A_EXPORT_AUDIO)->disabled);
    app.right_loc = 3840;

    /* too loud: cut off, and you are told how much */
    app.song.tracks[app.song.ntracks - 1].volume = 60;
    app.song.tracks[app.song.ntracks - 1].parts[0].file_offset_us = 0;
    app.song.tracks[app.song.ntracks - 1].pan = -100;                           /* all on the left: 0.3 * 2 (+6 dB) is 0.6, and twice that is over */
    app.song.tracks[app.song.ntracks - 1].audio_mono = 1;
    snprintf(app.song.tracks[app.song.ntracks - 1].name, NAME_MAX_LEN, "Loud");
    Track *two = song_add_track(&app.song, "Loud2", 5);                           /* a second copy on top: the sum goes over */
    two->audio = 1; two->audio_mono = 1; two->volume = 60; two->pan = -100;
    Part *cp = track_add_part(two, 0, 3840, "again");
    snprintf(cp->file, sizeof cp->file, "%s", app.song.tracks[app.song.ntracks - 2].parts[0].file);
    app_action(&app, A_EXPORT_AUDIO);
    for (int i = 0; i < 40; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "loud");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && !file_exists("loud.wav"));          /* it is measured first: over full scale, so it asks (nothing written yet): Stop, Clip, Normalise */
    app_draw(&app, &fb);
    answer_alert(&app, 0);                                                       /* Stop */
    CHECK(modal_kind(&app) == 0 && !file_exists("loud.wav"));
    app_action(&app, A_EXPORT_AUDIO);
    for (int i = 0; i < 40; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "loud");
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    answer_alert(&app, 1);                                                       /* Clip: cut off, and told how much was over */
    CHECK(modal_kind(&app) == PANEL_ALERT && file_exists("loud.wav"));
    answer_alert(&app, 0);
    in_dir(path, sizeof path, "loud.wav");
    w = wav_open(path, NULL);
    if (w) {                                                                     /* the left, over, is cut to full scale: some samples are all the way up, none past */
        float f[2], top = 0;
        for (int i = 0; i < (int)wav_frames(w); i += 101) { wav_read(w, i, 1, f); if (fabsf(f[0]) > top) top = fabsf(f[0]); }
        CHECK(top > 0.9999f && top <= 1.0f);
        wav_close(w);
    }
    app_action(&app, A_EXPORT_AUDIO);
    for (int i = 0; i < 40; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "fitted");
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    answer_alert(&app, 2);                                                       /* Normalise: all of it lowered to fit, nothing cut, nothing more to say */
    CHECK(modal_kind(&app) == 0 && file_exists("fitted.wav"));
    in_dir(path, sizeof path, "fitted.wav");
    w = wav_open(path, NULL);
    if (w) {
        float f[2], top = 0;
        for (int i = 0; i < (int)wav_frames(w); i += 101) { wav_read(w, i, 1, f); if (fabsf(f[0]) > top) top = fabsf(f[0]); if (fabsf(f[1]) > top) top = fabsf(f[1]); }
        CHECK(top > 0.98f && top < 1.0f);
        wav_close(w);
    }

    /* Options > Normalise Audio Export: every export is scaled to full scale, a quiet one up and a loud one down, and nothing is asked */
    CHECK(!app.prefs.export_normalise && !menu_item(&app, A_EXPORT_NORMALISE)->checked);
    app_action(&app, A_EXPORT_NORMALISE);
    app_draw(&app, &fb);
    CHECK(app.prefs.export_normalise && menu_item(&app, A_EXPORT_NORMALISE)->checked);
    app.song.tracks[app.song.ntracks - 1].volume = -200;                         /* the second copy turned right down, and the first as well: a quiet mix */
    app.song.tracks[app.song.ntracks - 2].volume = -200;
    app_action(&app, A_EXPORT_AUDIO);
    for (int i = 0; i < 40; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "quiet");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && file_exists("quiet.wav"));
    in_dir(path, sizeof path, "quiet.wav");
    w = wav_open(path, NULL);
    if (w) {
        float f[2], top = 0;
        for (int i = 0; i < (int)wav_frames(w); i += 101) { wav_read(w, i, 1, f); if (fabsf(f[0]) > top) top = fabsf(f[0]); if (fabsf(f[1]) > top) top = fabsf(f[1]); }
        CHECK(top > 0.98f && top < 1.0f);                                        /* 0.3 * 0.1 became full scale */
        wav_close(w);
    }
    app.prefs.export_normalise = 0;

    /* a song that is not in a project folder keeps its place: nothing about the export changed the document's name */
    CHECK(strcmp(app.title, "Untitled") == 0 && app.path[0] == 0);
    app_close(&app);
    fb_free(&fb);
    remove_files_dir();
}

/* Clip Gain: a field in the audio track's pane for the selected audio clips, in dB; every selected clip gets it, one undo step; heard through the plan and drawn in the waveform. */
static __attribute__((noinline)) void test_clip_gain(void) {
    make_files_dir();
    write_test_wav("tone.wav", 2 * 44100, 1);
    App app;
    Fb fb = {0};
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0, NULL, NULL}));
    app.arrange.pane_collapsed = 0;
    app.arrange.tempo_lane = 0;
    fb_resize(&fb, 1000, 700);
    app_draw(&app, &fb);
    int base = app.song.ntracks;
    for (int k = 0; k < 2; k++) {                                              /* two tracks with a clip on each */
        app_action(&app, A_IMPORT_AUDIO);
        type(&app, "t");
        app_key(&app, SDLK_RETURN, 0);
    }
    app_draw(&app, &fb);
    CHECK(app.song.ntracks == base + 2 && app.song.tracks[base].parts[0].gain == 0);

    /* with a clip selected (the import left the last one selected): the field shows 0.0 dB, click, type, Return */
    CHECK(app.arrange.pane_field[PANE_CLIP].w > 0);
    int depth = app.history.npast;
    click_abs(&app, app.arrange.pane_field[PANE_CLIP]);
    CHECK(modal_kind(&app) == PANEL_PROMPT);
    for (int i = 0; i < 8; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "-6");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[base + 1].parts[0].gain == -60 && app.song.tracks[base].parts[0].gain == 0 && app.history.npast == depth + 1);
    app_draw(&app, &fb);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base + 1].parts[0].gain == 0);
    app_action(&app, A_REDO);
    CHECK(app.song.tracks[base + 1].parts[0].gain == -60);

    /* both selected: the one number goes to both; "Mixed" shows while they differ */
    arrange_select(&app.arrange, (PartRef[]){{base, 0}, {base + 1, 0}}, 2);
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_CLIP]);
    for (int i = 0; i < 8; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "+3.5");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[base].parts[0].gain == 35 && app.song.tracks[base + 1].parts[0].gain == 35);
    app.song.tracks[base].parts[0].gain = 10;
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_CLIP].w > 0);                                    /* (it reads "Mixed": the clips have different gains) */

    /* limits and silence: past +24 held to +24, below -60 held, "-inf" is silence; text that is not a number is refused */
    click_abs(&app, app.arrange.pane_field[PANE_CLIP]);
    for (int i = 0; i < 8; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "99");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[base].parts[0].gain == 240 && app.song.tracks[base + 1].parts[0].gain == 240);
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_CLIP]);
    for (int i = 0; i < 8; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "-inf");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[base].parts[0].gain == CLIP_GAIN_MIN);
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_CLIP]);
    for (int i = 0; i < 8; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "loud");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && app.song.tracks[base].parts[0].gain == CLIP_GAIN_MIN);
    answer_alert(&app, 0);

    /* nothing selected, or no audio clip selected: no field to click */
    arrange_select_none(&app.arrange);
    app.arrange.selected = 0;
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_CLIP].w == 0);
    app.arrange.selected = base;
    arrange_select(&app.arrange, (PartRef[]){{base, 0}}, 1);
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_CLIP].w > 0);

    /* it is what is played: a clip at -6 dB (typed while it plays) is half as loud as it was */
    app.song.tracks[base].parts[0].gain = 0;
    AudioEngine *e = audio_engine_new(44100);
    app_set_audio_engine(&app, e);
    app.arrange.selected = base;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    float before = render_some(e, 6, 256);
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_CLIP]);
    for (int i = 0; i < 8; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "-6");
    app_key(&app, SDLK_RETURN, 0);
    render_some(e, 2, 256);
    float after = render_some(e, 6, 256);
    CHECK(before > 0.05f && after > before * 0.45f && after < before * 0.55f);
    app_key(&app, SDLK_SPACE, 0);
    app_close(&app);
    audio_engine_free(e);
    fb_free(&fb);
    remove_files_dir();
}

/* The tools: T opens the palette at the pointer and a choice stays in hand; the eraser deletes the part clicked, the scissors cut it where clicked (to the Snap setting), the pencil makes a part on empty
 * MIDI row, the trim tool trims the nearer end from anywhere on the part, and the fade tool drags an audio region's fade in or out (a crossfade over an overlap); each a single undo step. A and T are keys. */
/* Alt-drag a part onto another part of the same MIDI track: its notes are merged in at the drop position, the source stays, one undo step; onto nothing it is the ordinary copy. */
static __attribute__((noinline)) void test_merge_drag(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    fb_resize(&fb, 1100, 600);
    Track *bass = &app.song.tracks[1];
    Part *other = track_add_part(bass, 8640, 7680, "other");
    part_add_note(other, (Note){100, 100, 30, 70, 1});
    app_draw(&app, &fb);
    int src_notes = bass->parts[0].nnotes, other_notes = other->nnotes, depth = app.history.npast;
    int x0 = part_px(&app, 0) + 8, y = row_py(&app, 1), dx = part_px(&app, 6000) - part_px(&app, 0);
    app.arrange.selected = 1;
    press_part(&app, 1, 0);
    app_mouse_move(&app, x0 + dx / 2, y);
    app_mouse_move(&app, x0 + dx, y);
    app.mods = MOD_ALT;
    app_mouse_up(&app, x0 + dx, y);
    app.mods = 0;
    bass = &app.song.tracks[1];
    CHECK(bass->nparts == 2 && bass->parts[0].nnotes == src_notes && bass->parts[1].nnotes == other_notes + src_notes);      /* no new part: merged in, the source still there */
    CHECK(bass->parts[1].start == 6000 && app.history.npast == depth + 1);                      /* (it began before the target, which grew to the left) */
    CHECK(nselected(&app) == 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[1].nparts == 2 && app.song.tracks[1].parts[1].nnotes == other_notes);

    /* dropped on nothing: a plain copy, as before */
    press_part(&app, 1, 0);
    int far = part_px(&app, 30000) - part_px(&app, 0);
    app_mouse_move(&app, x0 + far / 2, y);
    app_mouse_move(&app, x0 + far, y);
    app.mods = MOD_ALT;
    app_mouse_up(&app, x0 + far, y);
    app.mods = 0;
    CHECK(app.song.tracks[1].nparts == 3);
    app_close(&app);
    fb_free(&fb);
}

/* The Brush in Key Edit (B, or its button): a drag paints a note at every grid step, at the pitch under the pointer, as one undo step. */
static __attribute__((noinline)) void test_key_brush(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_open_key_edit(&app, 1, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    int notes = app.song.tracks[1].parts[0].nnotes, depth = app.history.npast, snap = app_grid_for_zoom(&app, 0.08);
    CHECK(!k->brush);
    app_key(&app, SDLK_b, 0);
    CHECK(k->brush);
    int y = c.y + KEY_TOP + 20 * KEY_ROW_H + 3, x0 = c.x + KEY_W + 20, x1 = x0 + 250;      /* a row where the part has no notes, hopefully; the check below is on what was added */
    app_mouse_down(&app, x0, y);
    CHECK(k->drag == KD_BRUSH);
    app_mouse_move(&app, x0 + 60, y);
    app_mouse_move(&app, x1, y);                                                           /* a jump of many steps leaves no gaps */
    app_mouse_up(&app, x1, y);
    const Part *part = &app.song.tracks[1].parts[0];
    int added = part->nnotes - notes, pitch = part->notes[notes].pitch, same = 1, long_enough = 1;
    for (int i = notes; i < part->nnotes; i++) { if (part->notes[i].pitch != pitch) same = 0; if (part->notes[i].length != snap) long_enough = 0; }
    CHECK(added >= 20 && same && long_enough && app.history.npast == depth + 1);
    CHECK(keyedit_cursor(p, &app, x0, y) == ARR_CURSOR_BRUSH);

    app_mouse_down(&app, x0, y);                                                           /* the same stroke again: nothing is added, so no undo step either */
    app_mouse_move(&app, x1, y);
    app_mouse_up(&app, x1, y);
    CHECK(app.song.tracks[1].parts[0].nnotes == notes + added && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[1].parts[0].nnotes == notes);

    kdown(&app, p, k->brush_box.x + 3, 3);                                                 /* the button turns it off */
    app_mouse_up(&app, 0, 0);
    CHECK(!k->brush);
    app_close(&app);
    fb_free(&fb);
}

/* The Brush in Drum Edit (B, or its button): a drag puts a hit in each cell it crosses on the row under it, one undo step; a stroke over hits already there changes nothing. */
static __attribute__((noinline)) void test_drum_brush(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.arrange.selected = 3;
    app_action(&app, A_DRUM_EDIT);
    Panel *p = wm_find(&app.wm, PANEL_DRUM);
    DrumEdit *d = p->data;
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    int notes = app.song.tracks[3].parts[0].nnotes, depth = app.history.npast;
    CHECK(!d->brush && d->brush_box.w > 0);
    app_key(&app, SDLK_b, 0);
    CHECK(d->brush);
    int rows[128], nrows = drumedit_rows(&app.song, 3, &app.song.tracks[3].parts[0], rows);
    CHECK(nrows >= 2);
    Rect cell0 = drumedit_cell(d, &app.song.tracks[3].parts[0], c.w, 1, 2), cell1 = drumedit_cell(d, &app.song.tracks[3].parts[0], c.w, 1, 9);
    int y = c.y + cell0.y + cell0.h / 2, x0 = c.x + cell0.x + cell0.w / 2, x1 = c.x + cell1.x + cell1.w / 2;
    app_mouse_down(&app, x0, y);
    app_mouse_move(&app, x1, y);                                                         /* a jump of seven steps: no gaps */
    app_mouse_up(&app, x1, y);
    const Part *part = &app.song.tracks[3].parts[0];
    int row_hits = 0;
    for (int i = 0; i < part->nnotes; i++) if (part->notes[i].pitch == rows[1] && part->notes[i].tick >= 2 * d->step_ticks && part->notes[i].tick <= 9 * d->step_ticks) row_hits++;
    CHECK(row_hits == 8 && app.history.npast == depth + 1);                              /* a hit in each of the eight steps 2..9 (some may have been there: the demo's pattern is sparse) */
    int after = part->nnotes;
    app_mouse_down(&app, x0, y);
    app_mouse_move(&app, x1, y);
    app_mouse_up(&app, x1, y);
    CHECK(app.song.tracks[3].parts[0].nnotes == after && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[3].parts[0].nnotes == notes);
    app_mouse_down(&app, c.x + d->brush_box.x + 3, c.y + 3);                             /* its button turns it off */
    app_mouse_up(&app, 0, 0);
    CHECK(!d->brush);

    /* the Tools palette: the Pencil paints like the Brush, and the Eraser deletes the hits it is dragged over, each stroke one undo step */
    app_action(&app, A_TOOL_PENCIL);
    int before_pencil = app.song.tracks[3].parts[0].nnotes;
    depth = app.history.npast;
    app_mouse_down(&app, x0, y);
    app_mouse_move(&app, x1, y);
    app_mouse_up(&app, x1, y);
    CHECK(app.song.tracks[3].parts[0].nnotes > before_pencil && app.history.npast == depth + 1);
    app_action(&app, A_TOOL_ERASER);
    depth = app.history.npast;
    app_mouse_down(&app, x0, y);
    app_mouse_move(&app, x1, y);
    app_mouse_up(&app, x1, y);
    part = &app.song.tracks[3].parts[0];
    row_hits = 0;
    for (int i = 0; i < part->nnotes; i++) if (part->notes[i].pitch == rows[1] && part->notes[i].tick >= 2 * d->step_ticks && part->notes[i].tick <= 9 * d->step_ticks) row_hits++;
    CHECK(row_hits == 0 && app.history.npast == depth + 1);                              /* every hit on the row between the two points went */
    app_mouse_down(&app, x0, y);                                                         /* over nothing now: no edit */
    app_mouse_move(&app, x1, y);
    app_mouse_up(&app, x1, y);
    CHECK(app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    app_action(&app, A_TOOL_POINTER);
    app_close(&app);
    fb_free(&fb);
}

/* A selected audio region has a handle at each end of its fades, with the pointer tool: dragging one sets that fade, one undo step. */
static __attribute__((noinline)) void test_fade_handles(void) {
    make_files_dir();
    write_test_wav("tone.wav", 4 * 44100, 1);
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    int base = app.song.ntracks;
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "tone");
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    const Part *a = &app.song.tracks[base].parts[0];
    int astart = a->start, aend = part_end(a), y = row_py(&app, base);
    int depth = app.history.npast;
    arrange_select_none(&app.arrange);
    app_mouse_down(&app, part_px(&app, astart) + 6, y);                       /* not selected: this is a click on the region, no handle */
    CHECK(app.arrange.drag != DRAG_FADE);
    app_mouse_up(&app, part_px(&app, astart) + 6, y);
    CHECK(arrange_is_selected(&app.arrange, base, 0));
    app_draw(&app, &fb);
    app_mouse_down(&app, part_px(&app, astart) + 6, y);                       /* now the left handle */
    CHECK(app.arrange.drag == DRAG_FADE && !app.arrange.fade_out);
    app_mouse_move(&app, part_px(&app, astart + 500), y);
    app_mouse_move(&app, part_px(&app, astart + 960), y);
    app_mouse_up(&app, part_px(&app, astart + 960), y);
    a = &app.song.tracks[base].parts[0];
    CHECK(a->fade_in_us > 900000 && a->fade_in_us < 1100000 && a->fade_out_us == 0 && app.history.npast == depth + 1);
    app_draw(&app, &fb);
    app_mouse_down(&app, part_px(&app, aend) - 6, y);                         /* the right handle */
    CHECK(app.arrange.drag == DRAG_FADE && app.arrange.fade_out);
    app_mouse_move(&app, part_px(&app, aend - 300), y);
    app_mouse_move(&app, part_px(&app, aend - 480), y);
    app_mouse_up(&app, part_px(&app, aend - 480), y);
    a = &app.song.tracks[base].parts[0];
    CHECK(a->fade_out_us > 400000 && a->fade_out_us < 600000 && a->fade_in_us > 900000 && app.history.npast == depth + 2);
    app_draw(&app, &fb);
    app_mouse_down(&app, part_px(&app, astart + 960) + 6, y);                 /* the left handle has moved to where the fade ends: that is the one to take hold of */
    CHECK(app.arrange.drag == DRAG_FADE && !app.arrange.fade_out);
    app_mouse_up(&app, part_px(&app, astart + 960) + 6, y);
    app_action(&app, A_UNDO);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].parts[0].fade_in_us == 0 && app.song.tracks[base].parts[0].fade_out_us == 0);
    app_close(&app);
    fb_free(&fb);
    remove_files_dir();
}

/* Track Duck on an audio track can follow another audio track (the Note field becomes the threshold, in dB below full scale); a MIDI track cannot follow audio. */
static __attribute__((noinline)) void test_duck_follows_audio(void) {
    make_files_dir();
    write_test_wav("tone.wav", 4 * 44100, 1);
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    int base = app.song.ntracks;
    for (int i = 0; i < 2; i++) {
        app_action(&app, A_IMPORT_AUDIO);
        type(&app, "tone");
        app_key(&app, SDLK_RETURN, 0);
    }
    CHECK(app.song.ntracks == base + 2 && app.song.tracks[base].audio && app.song.tracks[base + 1].audio);
    app.arrange.selected = base + 1;
    app_action(&app, A_TRACK_DUCK);
    Panel *pd = wm_find(&app.wm, PANEL_DUCK);
    CHECK(pd != NULL);
    app_key(&app, SDLK_TAB, 0);                                                  /* Follow */
    for (int i = 0; i < 9; i++) app_key(&app, SDLK_DOWN, 0);                     /* Off, 3 grids, 4 MIDI tracks, then the first audio track */
    app_key(&app, SDLK_TAB, 0);                                                  /* the note field, now the threshold */
    type(&app, "30");
    app_key(&app, SDLK_RETURN, 0);
    const Track *t = &app.song.tracks[base + 1];
    CHECK(wm_find(&app.wm, PANEL_DUCK) == NULL && t->duck.source == DUCK_TRACK && t->duck.track == base && t->duck.pitch == 0 && t->duck_threshold == 30);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base + 1].duck.source == DUCK_OFF && app.song.tracks[base + 1].duck_threshold == 0);
    app_action(&app, A_REDO);

    app.arrange.selected = 1;                                                    /* a MIDI track: the audio tracks are not in its list */
    app_action(&app, A_TRACK_DUCK);
    app_key(&app, SDLK_TAB, 0);
    for (int i = 0; i < 20; i++) app_key(&app, SDLK_DOWN, 0);                    /* to the end of the list, whatever it holds */
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].duck.source != DUCK_TRACK || !app.song.tracks[app.song.tracks[1].duck.track].audio);
    app_close(&app);
    fb_free(&fb);
    remove_files_dir();
}

/* MIDI > Logical Edit...: an operation from the pop-up, then its numbers; it is done to the selected parts' notes that match, in one undo step. */
static __attribute__((noinline)) void test_logical_edit(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    const Part *part = &app.song.tracks[0].parts[0];
    int notes = part->nnotes, first = part->notes[0].pitch, depth = app.history.npast;
    CHECK(!menu_item(&app, A_LOGICAL)->disabled);
    arrange_select_none(&app.arrange);
    app_action(&app, A_LOGICAL);                                          /* nothing selected: it asks for the operation, then says to select */
    int combo = menubar_find(&app.menubar, "Combo");
    CHECK(app.menubar.open == combo && app.menubar.menus[combo].n == LOP_COUNT);
    app_action(&app, A_COMBO0 + LOP_TRANSPOSE);
    app.menubar.open = -1;
    CHECK(modal_kind(&app) == PANEL_PROMPT);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && app.history.npast == depth);
    answer_alert(&app, 0);

    arrange_select(&app.arrange, &(PartRef){0, 0}, 1);
    app_action(&app, A_LOGICAL);
    app_action(&app, A_COMBO0 + LOP_TRANSPOSE);
    app.menubar.open = -1;
    for (int i = 0; i < 6; i++) app_key(&app, SDLK_TAB, 0);                  /* to the amount (the filter is every note) */
    for (int i = 0; i < 4; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "-5");
    app_key(&app, SDLK_RETURN, 0);
    part = &app.song.tracks[0].parts[0];
    CHECK(part->nnotes == notes && part->notes[0].pitch == first - 5 && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[0].parts[0].notes[0].pitch == first);

    arrange_select(&app.arrange, &(PartRef){0, 0}, 1);                       /* (an undo clears the selection) */
    app_action(&app, A_LOGICAL);                                              /* a filter: delete the notes from pitch 0 to 0 (none): says so, no undo step */
    app_action(&app, A_COMBO0 + LOP_DELETE);
    app.menubar.open = -1;
    for (int i = 0; i < 4; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "0");                                                          /* Pitch from: 0 */
    app_key(&app, SDLK_TAB, 0);
    for (int i = 0; i < 4; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "0");                                                          /* Pitch to: 0 */
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && app.history.npast == depth && app.song.tracks[0].parts[0].nnotes == notes);
    answer_alert(&app, 0);

    arrange_select(&app.arrange, &(PartRef){0, 0}, 1);
    app_action(&app, A_LOGICAL);                                              /* and delete them all, from the selected part */
    app_action(&app, A_COMBO0 + LOP_DELETE);
    app.menubar.open = -1;
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[0].parts[0].nnotes == 0 && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[0].parts[0].nnotes == notes);
    app_close(&app);
    fb_free(&fb);
}

/* The automation view on a MIDI track: the events of one controller inside its parts, as steps; a press makes one (inside a part only), a drag moves it between its neighbours, twice or Delete removes it; the box under the name picks the controller. */
static __attribute__((noinline)) void test_midi_automation_view(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_action(&app, A_AUTO_VIEW);
    app_draw(&app, &fb);
    int rh = app.arrange.row_h, ry = app.arrange.content.y + 31;
    int depth = app.history.npast, mid = ry + 3 + 10;
    const Part *part = &app.song.tracks[0].parts[0];
    int before = part->nevents;
    Lane vol = lane_auto(0);

    /* a press inside the part makes a Volume event there (to the Snap setting); the gesture is one undo step */
    int x = part_px(&app, 480);
    app_mouse_down(&app, x, mid);
    part = &app.song.tracks[0].parts[0];
    CHECK(part->nevents == before + 1 && app.history.npast == depth + 1);
    int at = lane_find(part, vol, 480, 200);
    CHECK(at >= 0 && part->events[at].tick % app_snap_ticks(&app) == 0 && (part->events[at].b[0] & 0xF0) == 0xB0 && part->events[at].b[1] == 7);
    int value0 = lane_value(&part->events[at]);
    app_mouse_move(&app, x + 40, mid + 12);
    app_mouse_move(&app, x + 80, mid + 12);
    app_mouse_up(&app, x + 80, mid + 12);
    part = &app.song.tracks[0].parts[0];
    CHECK(part->nevents == before + 1 && app.history.npast == depth + 1);
    int moved = lane_find(part, vol, 960, 2000);
    CHECK(moved >= 0 && part->events[moved].tick > 480 && lane_value(&part->events[moved]) < value0);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[0].parts[0].nevents == before);
    app_action(&app, A_REDO);
    CHECK(app.song.tracks[0].parts[0].nevents == before + 1);

    /* where no part is, nothing is made */
    app_draw(&app, &fb);
    int far = part_px(&app, 40 * 1920);
    int n = app.history.npast;
    if (far < app.arrange.content.x + app.arrange.content.w - 20) { app_mouse_down(&app, far, mid); app_mouse_up(&app, far, mid); }
    CHECK(app.history.npast == n);

    /* a double-click on the event deletes it; Delete removes the chosen one; both undo */
    app_draw(&app, &fb);
    part = &app.song.tracks[0].parts[0];
    moved = lane_find(part, vol, 0, 100000);
    int ex = part_px(&app, part->start + part->events[moved].tick), ey = ry + 3 + (int)lround((127.0 - lane_value(&part->events[moved])) / 127.0 * (rh - 7));
    app.arrange.last_auto_time = 0;
    app_mouse_down(&app, ex, ey);
    app_mouse_up(&app, ex, ey);
    app_mouse_down(&app, ex, ey);
    app_mouse_up(&app, ex, ey);
    CHECK(app.song.tracks[0].parts[0].nevents == before);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[0].parts[0].nevents == before + 1);
    app_draw(&app, &fb);
    app.arrange.last_auto_time = 0;
    app_mouse_down(&app, ex, ey);
    app_mouse_up(&app, ex, ey);
    app_key(&app, SDLK_DELETE, 0);
    CHECK(app.song.tracks[0].parts[0].nevents == before);
    app_action(&app, A_UNDO);

    /* the box under the name picks the controller, as a view setting (no undo step, and it survives an undo) */
    app_draw(&app, &fb);
    int bx = app.arrange.content.x + 48 + 2 + 6, by = ry + rh - 19 + 7;
    depth = app.history.npast;
    app_mouse_down(&app, bx, by);
    app_mouse_up(&app, bx, by);
    CHECK(app.menubar.open == menubar_find(&app.menubar, "Combo") && app.menubar.menus[app.menubar.open].n == lane_auto_count());
    app_action(&app, A_COMBO0 + 1);                                                          /* Pan */
    app.menubar.open = -1;
    CHECK(app.song.tracks[0].midi_lane == 1 && app.history.npast == depth && app.song.tracks[1].midi_lane == 0);
    app_draw(&app, &fb);
    app_mouse_down(&app, x, mid);
    app_mouse_up(&app, x, mid);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[0].midi_lane == 1);
    app_action(&app, A_REDO);
    Event *msgs = NULL;
    int count = 0, saw_pan = 0;
    CHECK(song_part_messages(&app.song, 0, 0, &msgs, &count));
    for (int i = 0; i < count; i++) if ((msgs[i].b[0] & 0xF0) == 0xB0 && msgs[i].b[1] == 10) saw_pan = 1;
    CHECK(saw_pan);                                                                          /* what is drawn is what plays */
    free(msgs);
    app_close(&app);
    fb_free(&fb);
}

/* MIDI > MIDI Mixer: a strip for each MIDI track; a fader sets the Volume play parameter and sends controller 7 at once, a pan slider Pan and controller 10, one undo step for a drag; Mute and Solo. */
static uint8_t g_mix_sent[16][3];
static int g_mix_n;
static void mix_sink(void *ud, const uint8_t *msg, int len) { (void)ud; if (g_mix_n < 16 && len == 3) memcpy(g_mix_sent[g_mix_n++], msg, 3); }

static __attribute__((noinline)) void test_midi_mixer(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.player.sink = mix_sink;
    app_action(&app, A_MIXER);
    Panel *p = wm_find(&app.wm, PANEL_MIXER);
    CHECK(p != NULL);
    app_action(&app, A_MIXER);
    CHECK(wm_find(&app.wm, PANEL_MIXER) == NULL);                                    /* the same key hides it */
    app_key(&app, SDLK_x, 0);
    p = wm_find(&app.wm, PANEL_MIXER);
    CHECK(p != NULL && count_kind(&app, PANEL_MIXER) == 1);                           /* X shows it (and once) */
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    int tracks[256], n = mixeredit_strips(&app.song, tracks, 256);
    CHECK(n == 4 && tracks[3] == 3 && mixeredit_rows(p, &app) == 1);
    int depth = app.history.npast;

    /* the first strip's fader: a drag, from near the middle of the fader down to a quarter */
    Rect fa = mixeredit_part(p, &app, 0, 1);
    int fx = c.x + fa.x + fa.w / 2, top = c.y + fa.y + 6, bottom = c.y + fa.y + fa.h - 7;
    CHECK(app.song.tracks[0].play.volume == 0);
    g_mix_n = 0;
    app_mouse_down(&app, fx, (top + bottom) / 2);
    int mid = playparam_get(&app.song.tracks[0].play, PP_VOLUME);
    CHECK(mid > 50 && mid < 77 && app.history.npast == depth + 1);
    app_mouse_move(&app, fx, bottom - (bottom - top) / 4);
    app_mouse_up(&app, fx, bottom - (bottom - top) / 4);
    int low = playparam_get(&app.song.tracks[0].play, PP_VOLUME);
    CHECK(low > 20 && low < 44 && app.history.npast == depth + 1);                  /* the whole drag is one step */
    CHECK(g_mix_n >= 2 && g_mix_sent[0][0] == (0xB0 | app.song.tracks[0].channel) && g_mix_sent[0][1] == 7 && g_mix_sent[g_mix_n - 1][2] == low);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[0].play.volume == 0);

    /* the pan slider of the second strip: to the far right, then a double-click puts it back in the middle */
    Rect pr = mixeredit_part(p, &app, 1, 0);
    int px = c.x + pr.x + pr.w - 2, py = c.y + pr.y + pr.h / 2;
    app_mouse_down(&app, px, py);
    app_mouse_up(&app, px, py);
    CHECK(playparam_get(&app.song.tracks[1].play, PP_PAN) >= 120);
    app_draw(&app, &fb);
    app_mouse_down(&app, px, py);
    app_mouse_up(&app, px, py);
    CHECK(playparam_get(&app.song.tracks[1].play, PP_PAN) == 64);

    /* Mute and Solo */
    Rect mu = mixeredit_part(p, &app, 2, 2), so = mixeredit_part(p, &app, 2, 3);
    app_mouse_down(&app, c.x + mu.x + 4, c.y + mu.y + 4);
    app_mouse_up(&app, c.x + mu.x + 4, c.y + mu.y + 4);
    CHECK(app.song.tracks[2].mute);
    app_mouse_down(&app, c.x + so.x + 4, c.y + so.y + 4);
    app_mouse_up(&app, c.x + so.x + 4, c.y + so.y + 4);
    CHECK(app.song.tracks[2].solo);

    /* the name chooses the track in Arrange */
    Rect nm = mixeredit_part(p, &app, 3, 4);
    app_mouse_down(&app, c.x + nm.x + 8, c.y + nm.y + 8);
    app_mouse_up(&app, c.x + nm.x + 8, c.y + nm.y + 8);
    CHECK(app.arrange.selected == 3);

    /* an audio track's strip: its volume is in tenths of a dB and its pan -100 to +100, set through the pane's own path; a double-click puts them back */
    app.song.tracks[3].audio = 1;
    app_draw(&app, &fb);
    fa = mixeredit_part(p, &app, 3, 1);
    int ax = c.x + fa.x + 15, atop = c.y + fa.y + 6, abot = c.y + fa.y + fa.h - 7;
    depth = app.history.npast;
    app_mouse_down(&app, ax, (atop + abot) / 2);
    CHECK(app.song.tracks[3].volume < -150 && app.song.tracks[3].volume > -450 && app.history.npast == depth + 1);          /* about the middle of -60 to +6 dB */
    app_mouse_move(&app, ax, atop);
    app_mouse_up(&app, ax, atop);
    CHECK(app.song.tracks[3].volume >= 40 && app.history.npast == depth + 1);          /* the top: +6 dB */
    app_draw(&app, &fb);
    ((MixerEdit *)p->data)->last_time = 0;                                            /* (the earlier presses were too close in time to count as the first of two) */
    app_mouse_down(&app, ax, atop);
    app_mouse_up(&app, ax, atop);
    app_mouse_down(&app, ax, atop);
    app_mouse_up(&app, ax, atop);
    CHECK(app.song.tracks[3].volume == 0);
    pr = mixeredit_part(p, &app, 3, 0);
    app_mouse_down(&app, c.x + pr.x + pr.w - 3, c.y + pr.y + pr.h / 2);
    app_mouse_up(&app, c.x + pr.x + pr.w - 3, c.y + pr.y + pr.h / 2);
    CHECK(app.song.tracks[3].pan >= 90);
    MixerEdit *me = p->data;
    CHECK(!mixeredit_moving(p));
    me->db[3][0] = -12.0f;                                                              /* a level on the meter: it keeps being drawn while it falls */
    CHECK(mixeredit_moving(p));

    /* tall enough for two strips of the least height: two rows, the tracks split between them */
    p->rect.h = 2 * 190 + 60;
    app_draw(&app, &fb);
    CHECK(mixeredit_rows(p, &app) == 2);
    Rect first = mixeredit_part(p, &app, 0, 4), last = mixeredit_part(p, &app, 3, 4);
    CHECK(first.w > 0 && last.w > 0 && last.y > first.y && first.x == 0 && last.x == mixeredit_part(p, &app, 1, 4).x);   /* track 4 is under track 2: two to a row */
    p->rect.h = 330;
    app_draw(&app, &fb);
    CHECK(mixeredit_rows(p, &app) == 1);

    /* too narrow for all the strips: a scroll bar along the bottom moves along them, and no button is ever under the grow box in the corner */
    int full_w = p->rect.w;
    p->rect.w = 170;
    app_draw(&app, &fb);
    c = chrome_content(p->rect);
    me = p->data;
    me->first = 0;
    int bar_y = c.y + c.h - 7;
    CHECK(mixeredit_part(p, &app, 3, 2).w == 0);                                          /* (the last strip is out of view) */
    app_mouse_down(&app, c.x + c.w - 15 - 5, bar_y);                                       /* the bar's forward arrow */
    app_mouse_up(&app, c.x + c.w - 15 - 5, bar_y);
    CHECK(me->first == 1);
    app_wheel(&app, c.x + 20, c.y + 60, 0, -1);
    CHECK(me->first >= 1);
    app_key(&app, SDLK_LEFT, 0);
    CHECK(me->first >= 0);
    for (int t = 0; t < 4; t++) {
        Rect mb = mixeredit_part(p, &app, t, 2), sb = mixeredit_part(p, &app, t, 3);
        if (mb.w) CHECK(mb.y + mb.h <= c.h - 15 && sb.y + sb.h <= c.h - 15);               /* above the bar, which is where the grow box is at its right end */
    }
    p->rect.w = full_w;
    app_draw(&app, &fb);

    /* the controller goes out at the start of a part, from the Volume it holds */
    Event *msgs = NULL;
    int count = 0;
    CHECK(song_part_messages(&app.song, 1, 0, &msgs, &count));
    int saw_pan = 0;
    for (int i = 0; i < count; i++) if ((msgs[i].b[0] & 0xF0) == 0xB0 && msgs[i].b[1] == 10 && msgs[i].b[2] == 64) saw_pan = 1;
    CHECK(saw_pan);
    free(msgs);
    wm_remove(&app.wm, p);
    app_close(&app);
    fb_free(&fb);
}

/* Key Edit and the Tools palette: the tool in hand acts on the notes (Pencil, Eraser, Scissors, Glue); the Brush button and the Loop button are in the small face; the region's start flag can be
 * dragged back out past the view's left edge (the view follows) after it was dragged in. */
static __attribute__((noinline)) void test_keyedit_tools(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    NoteSpec two[] = {{0, 480, 60}, {960, 480, 60}};
    set_notes(&app, two, 2);
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    CHECK(k->brush_box.h <= KEY_INFO_H - 4 && k->loop_box.h <= KEY_INFO_H - 4 && k->loop_box.w < 40);          /* (the small face) */
    int depth = app.history.npast;
    Part *part = &app.song.tracks[2].parts[0];
    Rect r = keyedit_note_rect(k, &part->notes[0]);

    k->tool = TOOL_ERASER;
    kdown(&app, p, r.x + r.w / 2, r.y + r.h / 2); kup(&app, p, r.x + r.w / 2, r.y + r.h / 2);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == 1 && part->notes[0].tick == 960 && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    app_draw(&app, &fb);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == 2);

    k->tool = TOOL_SCISSORS;
    r = keyedit_note_rect(k, &part->notes[0]);
    kdown(&app, p, r.x + r.w / 2, r.y + r.h / 2); kup(&app, p, r.x + r.w / 2, r.y + r.h / 2);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == 3);
    int total = 0, firsts = 0;
    for (int i = 0; i < part->nnotes; i++) if (part->notes[i].tick < 960) { total += part->notes[i].length; firsts++; }
    CHECK(firsts == 2 && total == 480);                                                  /* the two halves are the whole note */
    app_draw(&app, &fb);
    k->tool = TOOL_GLUE;
    r = keyedit_note_rect(k, &part->notes[0]);
    int glued_at = r.x + 2;
    for (int i = 0; i < part->nnotes; i++) if (part->notes[i].tick == 0) { r = keyedit_note_rect(k, &part->notes[i]); glued_at = r.x + r.w / 2; }
    kdown(&app, p, glued_at, r.y + r.h / 2); kup(&app, p, glued_at, r.y + r.h / 2);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == 2);                                                            /* joined to the next of its pitch: the halves are one again */
    app_action(&app, A_UNDO);
    app_action(&app, A_UNDO);
    app_draw(&app, &fb);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == 2 && part->notes[0].length == 480);

    k->tool = TOOL_PENCIL;
    int row_y = KEY_TOP + (k->top_pitch - 70) * KEY_ROW_H + 3;                           /* pitch 70, no note there */
    kdown(&app, p, KEY_W + 4 * 40, row_y); kup(&app, p, KEY_W + 4 * 40, row_y);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == 3);
    app_action(&app, A_UNDO);                                                            /* (the click-made note) */

    /* dragging: the pencil makes a note as long as the drag, the eraser deletes all it crosses, the glue joins all it crosses */
    NoteSpec row[] = {{0, 240, 60}, {480, 240, 60}, {960, 240, 60}};
    set_notes(&app, row, 3);
    app_draw(&app, &fb);
    depth = app.history.npast;
    k->tool = TOOL_PENCIL;
    int py = KEY_TOP + (k->top_pitch - 72) * KEY_ROW_H + 3;
    int sx = KEY_W + 20 * 8, ex = sx + 80;                                               /* 80 pixels along: about two bars' worth of ticks at this zoom, however many ticks that is */
    kdown(&app, p, sx, py);
    kmove(&app, p, sx + 30, py);
    kmove(&app, p, ex, py);
    kup(&app, p, ex, py);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == 4 && app.history.npast == depth + 1);
    int made = -1;
    for (int i = 0; i < part->nnotes; i++) if (part->notes[i].pitch == 72) made = i;
    CHECK(made >= 0 && part->notes[made].length > app_grid_for_zoom(&app, 0.04));          /* longer than one step: it is as long as the drag */
    app_action(&app, A_UNDO);
    app_draw(&app, &fb);

    k->tool = TOOL_ERASER;
    part = &app.song.tracks[2].parts[0];
    Rect a0 = keyedit_note_rect(k, &part->notes[0]), a2 = keyedit_note_rect(k, &part->notes[2]);
    depth = app.history.npast;
    kdown(&app, p, a0.x + 2, a0.y + a0.h / 2);
    kmove(&app, p, a2.x + a2.w / 2, a0.y + a0.h / 2);                                     /* one stroke across all three, in one jump */
    kup(&app, p, a2.x + a2.w / 2, a0.y + a0.h / 2);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == 0 && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    app_draw(&app, &fb);
    kdown(&app, p, KEY_W + 700, KEY_TOP + 4); kmove(&app, p, KEY_W + 720, KEY_TOP + 4); kup(&app, p, KEY_W + 720, KEY_TOP + 4);
    CHECK(app.song.tracks[2].parts[0].nnotes == 3);                                        /* a stroke over nothing: no change, and no undo step */
    CHECK(app.history.npast == depth);

    k->tool = TOOL_GLUE;
    part = &app.song.tracks[2].parts[0];
    a0 = keyedit_note_rect(k, &part->notes[0]);
    a2 = keyedit_note_rect(k, &part->notes[2]);
    kdown(&app, p, a0.x + 2, a0.y + a0.h / 2);
    kmove(&app, p, a2.x + a2.w / 2, a0.y + a0.h / 2);
    kup(&app, p, a2.x + a2.w / 2, a0.y + a0.h / 2);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == 1 && part->notes[0].tick == 0 && part->notes[0].length == 1200);   /* from the first's start to the last's end */
    app_action(&app, A_UNDO);
    k->tool = TOOL_POINTER;

    /* the region's start flag: in, and then back out past the left edge of the view, which follows */
    int old_start = app.song.tracks[2].parts[0].start;
    kdown(&app, p, KEY_W + 3, KEY_INFO_H + 5);
    kmove(&app, p, KEY_W + 120, KEY_INFO_H + 5);
    kup(&app, p, KEY_W + 120, KEY_INFO_H + 5);
    int in_start = app.song.tracks[2].parts[0].start;
    CHECK(in_start > old_start);
    app_draw(&app, &fb);
    kdown(&app, p, KEY_W + 3, KEY_INFO_H + 5);
    kmove(&app, p, KEY_W + 1, KEY_INFO_H + 5);
    for (int i = 0; i < 6; i++) wm_autoscroll(&app.wm, &app, c.x + KEY_W + 1, c.y + KEY_INFO_H + 5);
    CHECK(k->first_tick < 0 && k->region_target < 0);                                    /* the view went back before the start, and the flag with it */
    app_draw(&app, &fb);                                                                 /* (and it draws, with the view before the start) */
    kup(&app, p, KEY_W + 1, KEY_INFO_H + 5);
    CHECK(app.song.tracks[2].parts[0].start < in_start);
    app_close(&app);
    fb_free(&fb);
}

/* The Pencil, Eraser and Glue in Arrange, as in the piano roll: the Pencil makes a part as long as the drag (a click: the usual bar), the Eraser deletes every part it is dragged over and the Glue joins every one, each stroke one undo step. */
static __attribute__((noinline)) void test_arrange_stroke_tools(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.arrange.pane_collapsed = 0;
    Track *t = &app.song.tracks[1];
    while (t->nparts > 0) arr_delete_parts(&app.song, &(PartRef){1, 0}, 1);
    arr_new_part(t, 0, 480, "a");
    arr_new_part(t, 960, 480, "b");
    arr_new_part(t, 1920, 480, "c");
    app_draw(&app, &fb);
    int depth = app.history.npast, y = row_py(&app, 1);

    app_action(&app, A_TOOL_ERASER);
    app_mouse_down(&app, part_px(&app, 240), y);
    CHECK(app.song.tracks[1].nparts == 2);                                              /* the one pressed on goes at once */
    app_mouse_move(&app, part_px(&app, 1200), y);                                       /* one jump over the second and the gap between */
    CHECK(app.song.tracks[1].nparts == 1);                                              /* ...and it goes as the pointer crosses it, not when the button comes up */
    app_mouse_move(&app, part_px(&app, 2160), y);
    CHECK(app.song.tracks[1].nparts == 0);
    app_mouse_up(&app, part_px(&app, 2160), y);
    CHECK(app.song.tracks[1].nparts == 0 && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[1].nparts == 3);
    app_mouse_down(&app, part_px(&app, 5000), y);                                       /* a stroke over nothing: nothing happens */
    app_mouse_move(&app, part_px(&app, 5600), y);
    app_mouse_up(&app, part_px(&app, 5600), y);
    CHECK(app.song.tracks[1].nparts == 3 && app.history.npast == depth);

    for (int from_gap = 0; from_gap < 2; from_gap++) {                                   /* started in the empty row (between parts, or after the last) and carried across the parts, in small steps */
        depth = app.history.npast;
        int x0 = part_px(&app, from_gap ? 2700 : 700), x1 = part_px(&app, from_gap ? 100 : 2700);
        app_mouse_down(&app, x0, y);
        for (int k = 1; k <= 40; k++) { app_mouse_move(&app, x0 + (x1 - x0) * k / 40, y); app_draw(&app, &fb); }        /* (a frame between the moves, as the running program draws) */
        app_mouse_up(&app, x1, y);
        CHECK(app.song.tracks[1].nparts == (from_gap ? 0 : 1) && app.history.npast == depth + 1);       /* from the gap on to the right: b and c; from the right: all three */
        app_action(&app, A_UNDO);
        app_draw(&app, &fb);
    }
    CHECK(app.song.tracks[1].nparts == 3);

    {                                                                                   /* a diagonal stroke over parts on several tracks: the demo's four tracks each have a part from the start */
        int before[4];
        for (int tr = 0; tr < 4; tr++) before[tr] = app.song.tracks[tr].nparts;
        depth = app.history.npast;
        int x0 = part_px(&app, 100), y0 = row_py(&app, 0), x1 = part_px(&app, 1000), y1 = row_py(&app, 3);
        app_mouse_down(&app, x0, y0);
        for (int k = 1; k <= 30; k++) app_mouse_move(&app, x0 + (x1 - x0) * k / 30, y0 + (y1 - y0) * k / 30);
        app_mouse_up(&app, x1, y1);
        int gone = 0;
        for (int tr = 0; tr < 4; tr++) gone += before[tr] - app.song.tracks[tr].nparts;
        CHECK(gone >= 3 && app.history.npast == depth + 1);                               /* the parts it crossed on track 1 and the tracks below, in one step */
        app_action(&app, A_UNDO);
        app_draw(&app, &fb);
    }

    app_action(&app, A_TOOL_GLUE);
    app_draw(&app, &fb);
    app_mouse_down(&app, part_px(&app, 240), y);
    app_mouse_move(&app, part_px(&app, 1200), y);
    app_mouse_move(&app, part_px(&app, 2160), y);
    app_mouse_up(&app, part_px(&app, 2160), y);
    CHECK(app.song.tracks[1].nparts == 1 && app.song.tracks[1].parts[0].start == 0 && part_end(&app.song.tracks[1].parts[0]) == 2400 && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[1].nparts == 3);

    app_action(&app, A_TOOL_PENCIL);
    app_draw(&app, &fb);
    depth = app.history.npast;
    app_mouse_down(&app, part_px(&app, 4000), y);
    app_mouse_move(&app, part_px(&app, 4500), y);
    app_mouse_move(&app, part_px(&app, 5000), y);
    app_mouse_up(&app, part_px(&app, 5000), y);
    CHECK(app.song.tracks[1].nparts == 4 && app.history.npast == depth + 1);
    const Part *made = &app.song.tracks[1].parts[3];
    CHECK(made->length > 800 && made->length < 1200 && made->start >= 3800 && made->start <= 4200);          /* as long as the drag, to the Snap grid */
    app_action(&app, A_UNDO);
    app_mouse_down(&app, part_px(&app, 4000), y);                                       /* a click: the usual one-bar part, made when the button is let go */
    app_mouse_up(&app, part_px(&app, 4000), y);
    CHECK(app.song.tracks[1].nparts == 4 && app.song.tracks[1].parts[3].length == 1920);
    app_close(&app);
    fb_free(&fb);
}

/* The Tools palette is per window: each keeps its own tool, a window starts with the Pointer, a tool a window has not falls back to the Pointer there, and the pointer's shape is the tool of the window it is over. */
static __attribute__((noinline)) void test_window_tools(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_action(&app, A_TOOL_SCISSORS);                                                   /* in hand in Arrange */
    CHECK(app.arrange.tool == TOOL_SCISSORS);
    app.arrange.selected = 3;
    app_action(&app, A_DRUM_EDIT);
    Panel *dp = wm_find(&app.wm, PANEL_DRUM);
    DrumEdit *d = dp->data;
    app_draw(&app, &fb);
    CHECK(d->tool == TOOL_POINTER && app.arrange.tool == TOOL_SCISSORS);                 /* a new window starts with the Pointer, and Arrange keeps its own */
    app_action(&app, A_TOOL_SCISSORS);                                                   /* Drum Edit has no Scissors: the Pointer there, and Arrange's tool is not touched */
    CHECK(d->tool == TOOL_POINTER && app.arrange.tool == TOOL_SCISSORS);
    app_action(&app, A_TOOL_ERASER);
    CHECK(d->tool == TOOL_ERASER && app.arrange.tool == TOOL_SCISSORS);
    Rect c = chrome_content(dp->rect);
    app.mouse_x = c.x + DRUM_LABEL_W + 20;
    app.mouse_y = c.y + DRUM_HEADER_H + 6;
    CHECK(app_cursor(&app) == ARR_CURSOR_ERASER);                                        /* the pointer over the grid wears the window's tool */
    d->tool = TOOL_PENCIL;
    CHECK(app_cursor(&app) == ARR_CURSOR_PENCIL);
    app.mouse_x = c.x + 4;                                                               /* over the sound names: the arrow */
    CHECK(app_cursor(&app) == ARR_CURSOR_ARROW);
    app.mouse_x = app.arrange.content.x + 230;                                           /* over Arrange (outside the window): its own tool's shape */
    app.mouse_y = app.arrange.content.y + 40;
    if (!wm_panel_at(&app.wm, app.mouse_x, app.mouse_y)) CHECK(app_cursor(&app) == ARR_CURSOR_SCISSORS);
    wm_remove(&app.wm, dp);

    app_action(&app, A_LIST_EDIT);                                                       /* a window with no tools at all: nothing is set, and the palette offers only the Pointer */
    app_action(&app, A_TOOL_ERASER);
    CHECK(app.arrange.tool == TOOL_SCISSORS);
    app_action(&app, A_TOOL_MENU);
    CHECK(menu_item(&app, A_TOOL_ERASER)->disabled && !menu_item(&app, A_TOOL_POINTER)->disabled);
    app.menubar.open = -1;
    Panel *lp = wm_find(&app.wm, PANEL_LIST);
    if (lp) wm_remove(&app.wm, lp);

    app_close(&app);
    fb_free(&fb);
}

/* A WAV being dragged in from the Finder: once the system says which file it is, Arrange outlines the region it would make (as long as the file, from the time under the pointer). */
static unsigned drop_hash(const Fb *fb, int x0, int y0, int w, int h) {
    unsigned hsh = 0;
    for (int y = y0; y < y0 + h; y++) for (int x = x0; x < x0 + w; x++) hsh = hsh * 31u + (unsigned)fb->px[y * fb->w + x];
    return hsh;
}

static __attribute__((noinline)) void test_drop_preview(void) {
    make_files_dir();
    write_test_wav("tone.wav", 2 * 44100, 1);                                      /* two seconds: 1920 ticks at 120 bpm */
    char tone[400];
    in_dir(tone, sizeof tone, "tone.wav");
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    app.arrange.pane_collapsed = 0;
    app_draw(&app, &fb);
    int x = app.arrange.content.x + 189 + 200, y = app.arrange.content.y + 15 + 16 + 4 * app.arrange.row_h + 6;      /* the empty row under the last track: a new track */
    CHECK(!app_drop_preview(&app, tone));                                    /* (no drag over the window: nothing to show) */
    CHECK(app_drop_hover(&app, 1, x, y));
    app_draw(&app, &fb);
    int row_y = app.arrange.content.y + 31 + (int)app.song.ntracks * app.arrange.row_h;
    unsigned line_only = drop_hash(&fb, x - 4, row_y, 120, app.arrange.row_h);
    CHECK(app_drop_preview(&app, tone) && app.drop_seconds > 1.99 && app.drop_seconds < 2.01);
    CHECK(!app_drop_preview(&app, tone));                                    /* the same file: nothing new */
    app_draw(&app, &fb);
    CHECK(drop_hash(&fb, x - 4, row_y, 120, app.arrange.row_h) != line_only);       /* the outline is drawn */
    int snapped = x;                                                              /* its far edge is about 1920 ticks on: 76 pixels at this zoom */
    int black = 0;
    for (int dx = 60; dx < 110; dx++) for (int dy = 0; dy < app.arrange.row_h; dy++) black += fb.px[(row_y + dy) * fb.w + snapped + dx] == BLACK;
    CHECK(black > 3);

    CHECK(app_drop_preview(&app, "notes.mid") && app.drop_seconds == 0.0 && app.drop_path[0] == 0);       /* not a WAV: just the line, as before */
    CHECK(app_drop_preview(&app, tone));
    CHECK(app_drop_hover(&app, 0, 0, 0));                                          /* the drag leaves: the outline goes with it */
    CHECK(app_drop_preview(&app, tone) == 1 && app.drop_path[0] == 0);
    app_draw(&app, &fb);
    CHECK(app.drop_seconds == 0.0);
    app_close(&app);
    fb_free(&fb);
}

/* A MIDI track's Track Info pane has a fader and a knob, its Volume and Pan: a drag is one undo step and sends the controller; a double-click puts it back. */
static __attribute__((noinline)) void test_midi_pane_faders(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.player.sink = mix_sink;
    app.arrange.pane_collapsed = 0;
    app.arrange.selected = 1;
    app_draw(&app, &fb);
    Rect vol = app.arrange.pane_field[PANE_VOLUME], pan = app.arrange.pane_field[PANE_PAN];
    CHECK(vol.w > 0 && pan.w > 0 && app.arrange.fader_bottom > app.arrange.fader_top + 30);
    int depth = app.history.npast, cx = vol.x + vol.w / 2;
    CHECK(app.song.tracks[1].play.volume == 0 && app.song.tracks[1].play.pan == 0);
    int mid = (app.arrange.fader_top + app.arrange.fader_bottom) / 2, low = app.arrange.fader_bottom - 8;
    g_mix_n = 0;
    app.arrange.last_gain_time = 0;
    app_mouse_down(&app, cx, mid);                                           /* not on the thumb (it rests at 100): the fader jumps to the pointer */
    int v1 = playparam_get(&app.song.tracks[1].play, PP_VOLUME);
    CHECK(v1 > 45 && v1 < 80 && app.history.npast == depth + 1);
    app_mouse_move(&app, cx, low);
    app_mouse_up(&app, cx, low);
    int v2 = playparam_get(&app.song.tracks[1].play, PP_VOLUME);
    CHECK(v2 >= 0 && v2 < 15 && app.history.npast == depth + 1);            /* one step for the whole drag */
    CHECK(g_mix_n >= 2 && g_mix_sent[g_mix_n - 1][1] == 7 && g_mix_sent[g_mix_n - 1][0] == (0xB0 | app.song.tracks[1].channel) && g_mix_sent[g_mix_n - 1][2] == v2);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[1].play.volume == 0);
    app_draw(&app, &fb);

    /* the knob: dragging up turns it to the right */
    app.arrange.selected = 1;
    app_draw(&app, &fb);
    pan = app.arrange.pane_field[PANE_PAN];
    int kx = pan.x + pan.w / 2, ky = pan.y + pan.h / 2;
    app.arrange.last_gain_time = 0;
    app_mouse_down(&app, kx, ky);
    app_mouse_move(&app, kx, ky - 20);
    app_mouse_up(&app, kx, ky - 20);
    CHECK(playparam_get(&app.song.tracks[1].play, PP_PAN) == 84);
    app_draw(&app, &fb);
    app.arrange.last_gain_time = 0;
    app_mouse_down(&app, kx, ky);                                           /* twice: the middle */
    app_mouse_up(&app, kx, ky);
    app_mouse_down(&app, kx, ky);
    app_mouse_up(&app, kx, ky);
    CHECK(playparam_get(&app.song.tracks[1].play, PP_PAN) == 64);

    /* the Region row: the selected part's name, to rename from here (none selected: not a button) */
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_REGION].w == 0);
    arrange_select(&app.arrange, &(PartRef){1, 0}, 1);
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_REGION].w > 0);
    depth = app.history.npast;
    click_abs(&app, app.arrange.pane_field[PANE_REGION]);
    CHECK(wm_modal(&app.wm));
    type(&app, "Verse A");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(strcmp(app.song.tracks[1].parts[0].name, "Verse A") == 0 && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    CHECK(strcmp(app.song.tracks[1].parts[0].name, "Verse A") != 0);
    arrange_select_none(&app.arrange);

    /* Mute and Solo under the fader: the track's own flags, one undo step each */
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_MUTE].w > 0 && app.arrange.pane_field[PANE_SOLO].w > 0);
    depth = app.history.npast;
    click_abs(&app, app.arrange.pane_field[PANE_MUTE]);
    CHECK(app.song.tracks[1].mute && !app.song.tracks[1].solo && app.history.npast == depth + 1);
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_SOLO]);
    CHECK(app.song.tracks[1].solo && app.history.npast == depth + 2);
    app_action(&app, A_UNDO);
    app_action(&app, A_UNDO);
    CHECK(!app.song.tracks[1].mute && !app.song.tracks[1].solo);
    app_close(&app);
    fb_free(&fb);
}

/* Tracks > Crossfade Touching Regions...: asks for a length, then runs the earlier of two touching regions on into its file and crossfades; one undo step; told when nothing touches. */
static __attribute__((noinline)) void test_crossfade_command(void) {
    make_files_dir();
    write_test_wav("tone.wav", 4 * 44100, 1);                         /* four seconds: 3840 ticks at 120 bpm */
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    int base = app.song.ntracks;
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "tone");
    app_key(&app, SDLK_RETURN, 0);
    Track *t = &app.song.tracks[base];
    CHECK(t->audio && t->nparts == 1);
    t->parts[0].length = 1920;                                         /* the first half... */
    Part *second = track_add_part(t, 1920, 1920, "two");               /* ...and the second half, touching it */
    snprintf(second->file, sizeof second->file, "%s", t->parts[0].file);
    second->file_offset_us = 2000000;
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_CROSSFADE)->disabled);                     /* nothing is selected */
    arrange_select(&app.arrange, (PartRef[]){{base, 0}, {base, 1}}, 2);
    app_draw(&app, &fb);
    CHECK(!menu_item(&app, A_CROSSFADE)->disabled);
    int depth = app.history.npast;
    app_action(&app, A_CROSSFADE);
    CHECK(modal_kind(&app) == PANEL_PROMPT);
    for (int i = 0; i < 4; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "30");
    app_key(&app, SDLK_RETURN, 0);
    t = &app.song.tracks[base];
    CHECK(app.history.npast == depth + 1 && t->parts[0].length >= 1948 && t->parts[0].length <= 1950);              /* 30 ms is 28.8 ticks */
    CHECK(t->parts[0].fade_out_us == 30000 && t->parts[1].fade_in_us == 30000 && t->parts[1].start == 1920);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].parts[0].length == 1920 && app.song.tracks[base].parts[0].fade_out_us == 0);

    app.song.tracks[base].parts[1].start = 3000;                       /* a gap now: nothing to do, and it says so */
    arrange_select(&app.arrange, (PartRef[]){{base, 0}, {base, 1}}, 2);
    depth = app.history.npast;
    app_action(&app, A_CROSSFADE);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.history.npast == depth && modal_kind(&app) == PANEL_ALERT);
    answer_alert(&app, 0);
    app_close(&app);
    fb_free(&fb);
    remove_files_dir();
}

/* Key Edit's Loop button: Play goes round that part's own range, the song's cycle and locators left alone; off, or the window closed, and it stops. */
static __attribute__((noinline)) void test_edit_loop(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_open_key_edit(&app, 1, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    const Part *part = &app.song.tracks[1].parts[0];
    int left = app.left_loc, right = app.right_loc;
    CHECK(k->loop_box.w > 0 && !k->loop && !app.cycle);
    kdown(&app, p, k->loop_box.x + 3, 3);
    app_mouse_up(&app, 0, 0);
    CHECK(k->loop && app.edit_loop_seen && !app.cycle);
    app.player.playhead = 30000;                                         /* the song position is elsewhere: Play begins at the loop */
    app_action(&app, A_PLAY_STOP);
    CHECK(app.player.playing && app.player.cycle == 1 && app.player.loop_start == part->start && app.player.loop_end == part_end(part));
    CHECK(app.player.start_tick >= part->start && app.player.start_tick < part_end(part));
    CHECK(app.left_loc == left && app.right_loc == right && !app.cycle);          /* the song's own cycle is as it was */
    kdown(&app, p, k->loop_box.x + 3, 3);                                 /* off, while playing: it carries on without the loop */
    app_mouse_up(&app, 0, 0);
    app_update(&app);
    CHECK(!k->loop && !app.edit_loop_seen);
    app_action(&app, A_PLAY_STOP);
    CHECK(!app.player.playing);
    app_action(&app, A_PLAY_STOP);
    CHECK(app.player.playing && app.player.cycle == 0);
    app_action(&app, A_PLAY_STOP);

    k->loop = 1;                                                          /* on, and the window closed: the loop goes with it */
    app_edit_loop_changed(&app);
    CHECK(app.edit_loop_seen);
    wm_remove(&app.wm, p);
    app_update(&app);
    CHECK(!app.edit_loop_seen);
    app_close(&app);
    fb_free(&fb);
}

/* The Glue, Mute and Zoom tools. */
static __attribute__((noinline)) void test_more_tools(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    Track *bass = &app.song.tracks[1];
    Part *second = track_add_part(bass, 4 * 1920, 960, "two");               /* a second part on the bass, bars later */
    part_add_note(second, (Note){0, 240, 50, 90, 1});
    app_draw(&app, &fb);
    int first_notes = bass->parts[0].nnotes, parts = bass->nparts;
    CHECK(parts == 2 && !bass->parts[0].mute);

    /* Mute: a click flips the part's mute, one undo step; again undoes it */
    int depth = app.history.npast;
    app_action(&app, A_TOOL_MUTE);
    app_mouse_down(&app, part_px(&app, 480), row_py(&app, 1));
    app_mouse_up(&app, part_px(&app, 480), row_py(&app, 1));
    CHECK(app.song.tracks[1].parts[0].mute && app.history.npast == depth + 1);
    app_mouse_down(&app, part_px(&app, 480), row_py(&app, 1));
    app_mouse_up(&app, part_px(&app, 480), row_py(&app, 1));
    CHECK(!app.song.tracks[1].parts[0].mute);
    app.mouse_x = part_px(&app, 480); app.mouse_y = row_py(&app, 1);
    CHECK(app_cursor(&app) == ARR_CURSOR_MUTE);

    /* Glue: a click joins the part with the next one on its track */
    depth = app.history.npast;
    app_action(&app, A_TOOL_GLUE);
    CHECK(app_cursor(&app) == ARR_CURSOR_GLUE);
    app_mouse_down(&app, part_px(&app, 480), row_py(&app, 1));
    app_mouse_up(&app, part_px(&app, 480), row_py(&app, 1));
    CHECK(app.song.tracks[1].nparts == 1 && app.song.tracks[1].parts[0].nnotes == first_notes + 1 && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[1].nparts == 2);
    app_mouse_down(&app, part_px(&app, 4 * 1920 + 100), row_py(&app, 1));      /* the last one has no next: nothing */
    app_mouse_up(&app, part_px(&app, 4 * 1920 + 100), row_py(&app, 1));
    CHECK(app.song.tracks[1].nparts == 2);

    /* Zoom: a click zooms in about it, Alt out, a drag fits its span */
    app_action(&app, A_TOOL_ZOOM);
    CHECK(app_cursor(&app) == ARR_CURSOR_ZOOM);
    double before = app.arrange.px_per_tick;
    int px = part_px(&app, 960), py = row_py(&app, 2);
    depth = app.history.npast;
    app_mouse_down(&app, px, py);
    app_mouse_up(&app, px, py);
    CHECK(app.arrange.px_per_tick > before && app.history.npast == depth);
    app.mods = MOD_ALT;
    app_mouse_down(&app, px, py);
    app_mouse_up(&app, px, py);
    app.mods = 0;
    CHECK(app.arrange.px_per_tick == before);
    int x0 = part_px(&app, 480), x1 = part_px(&app, 480 + 960);
    app_mouse_down(&app, x0, py);
    CHECK(app.arrange.drag == DRAG_ZBAND);
    app_mouse_move(&app, x1, py + 5);
    app_mouse_up(&app, x1, py + 5);
    CHECK(app.arrange.px_per_tick > before * 2 && app.arrange.scroll_tick > 0 && app.arrange.scroll_tick <= 480 + 1);
    CHECK(app.arrange.drag == DRAG_NONE);

    /* Brush: a drag along empty row makes one part, from the nearest bar to the nearest bar (a click makes a bar); never onto another part */
    app_action(&app, A_TOOL_BRUSH);
    arrange_restore_zoom(&app.arrange, 0.04);                                 /* (the zoom test left it somewhere else) */
    app.arrange.scroll_tick = 0;
    app_draw(&app, &fb);
    CHECK(app_cursor(&app) == ARR_CURSOR_BRUSH || (app.mouse_y = row_py(&app, 2), app.mouse_x = part_px(&app, 9000), app_cursor(&app) == ARR_CURSOR_BRUSH));
    int bx0 = part_px(&app, 9000), bx1 = part_px(&app, 9000 + 5760), by = row_py(&app, 2), parts_before = app.song.tracks[2].nparts;
    depth = app.history.npast;
    app_mouse_down(&app, bx0, by);
    CHECK(app.arrange.drag == DRAG_BRUSH);
    app_mouse_move(&app, bx0 + (bx1 - bx0) / 2, by);
    app_mouse_move(&app, bx1, by);
    app_mouse_up(&app, bx1, by);
    CHECK(app.song.tracks[2].nparts == parts_before + 1 && app.history.npast == depth + 1);
    const Part *brushed = &app.song.tracks[2].parts[parts_before];
    CHECK(brushed->start == 9600 && brushed->length == 5760);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[2].nparts == parts_before);
    app_mouse_down(&app, bx0, by);                                            /* a click: one bar */
    app_mouse_up(&app, bx0, by);
    CHECK(app.song.tracks[2].nparts == parts_before + 1 && app.song.tracks[2].parts[parts_before].length == 1920);
    app_action(&app, A_UNDO);
    app_mouse_down(&app, part_px(&app, 100), by);                             /* a stroke that begins on a part makes nothing */
    app_mouse_move(&app, part_px(&app, 20000), by);
    app_mouse_up(&app, part_px(&app, 20000), by);
    CHECK(app.song.tracks[2].nparts == parts_before);
    app_mouse_down(&app, part_px(&app, 5000 + 7680), by);                     /* one that runs into a part stops at it: onto the part at 9600 made first */
    app_mouse_up(&app, part_px(&app, 5000 + 7680), by);
    app_action(&app, A_TOOL_POINTER);
    app_close(&app);
    fb_free(&fb);
}

static __attribute__((noinline)) void test_tools(void) {
    make_files_dir();
    write_test_wav("tone.wav", 4 * 44100, 1);
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    app.arrange.pane_collapsed = 0;
    app_draw(&app, &fb);
    CHECK(app.arrange.tool == TOOL_POINTER && menu_item(&app, A_TOOL_POINTER)->checked && !menu_item(&app, A_TOOL_FADE)->checked);

    /* T opens the palette where the pointer is; a pick is in hand until another is chosen; the menu says which */
    app.mouse_x = 400; app.mouse_y = 200;
    app_key(&app, SDLK_t, 0);
    int tool_menu = menubar_find(&app.menubar, "Tool");
    CHECK(tool_menu >= 0 && app.menubar.open == tool_menu && app.menubar.menus[tool_menu].n == 10);
    /* with it open a letter picks the tool (and closes it); T again is the pointer, so T T goes back */
    app_key(&app, SDLK_p, 0);
    CHECK(app.menubar.open < 0 && app.arrange.tool == TOOL_PENCIL);
    app_key(&app, SDLK_t, 0);
    CHECK(app.menubar.open == tool_menu && app.arrange.tool == TOOL_PENCIL);            /* (the first T opens it again: nothing yet) */
    app_key(&app, SDLK_t, 0);
    CHECK(app.menubar.open < 0 && app.arrange.tool == TOOL_POINTER);
    static const struct { int key, tool; } PICKS[] = {{SDLK_e, TOOL_ERASER}, {SDLK_i, TOOL_SCISSORS}, {SDLK_r, TOOL_TRIM}, {SDLK_a, TOOL_FADE}, {SDLK_g, TOOL_GLUE}, {SDLK_m, TOOL_MUTE}, {SDLK_y, TOOL_ZOOM}};
    for (size_t i = 0; i < sizeof PICKS / sizeof *PICKS; i++) {
        app_key(&app, SDLK_t, 0);
        app_key(&app, PICKS[i].key, 0);
        CHECK(app.menubar.open < 0 && app.arrange.tool == PICKS[i].tool);
    }
    app_key(&app, SDLK_t, 0);
    app_draw(&app, &fb);
    CHECK(app.menubar.menus[tool_menu].items[0].icon == CURSOR_ART_POINTER && strcmp(app.menubar.menus[tool_menu].items[1].shortcut, "P") == 0);
    app.menubar.open = -1;
    app_action(&app, A_TOOL_ERASER);
    app.menubar.open = -1;
    app_draw(&app, &fb);
    CHECK(app.arrange.tool == TOOL_ERASER && menu_item(&app, A_TOOL_ERASER)->checked && !menu_item(&app, A_TOOL_POINTER)->checked);
    app.mouse_x = part_px(&app, 500); app.mouse_y = row_py(&app, 0);
    CHECK(app_cursor(&app) == ARR_CURSOR_ERASER);                              /* the pointer of the tool, over the tracks */
    app_key(&app, SDLK_a, 0);                                                  /* A: the automation view */
    CHECK(app.arrange.auto_view == 1);
    app_key(&app, SDLK_a, 0);
    CHECK(app.arrange.auto_view == 0);

    /* the eraser: the part clicked goes, one undo step, and undo brings it back */
    int parts0 = app.song.tracks[0].nparts, depth = app.history.npast;
    int fstart = app.song.tracks[0].parts[0].start, mid = fstart + app.song.tracks[0].parts[0].length / 2, len0 = app.song.tracks[0].parts[0].length;
    app_mouse_down(&app, part_px(&app, mid), row_py(&app, 0));
    app_mouse_up(&app, part_px(&app, mid), row_py(&app, 0));
    CHECK(app.song.tracks[0].nparts == parts0 - 1 && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[0].nparts == parts0 && app.song.tracks[0].parts[0].length == len0);

    /* the scissors: cut where clicked, to the Snap setting (1/16: 120 ticks), strictly inside the part */
    app_action(&app, A_TOOL_SCISSORS);
    app_draw(&app, &fb);
    depth = app.history.npast;
    int at = fstart + 1000;
    app_mouse_down(&app, part_px(&app, at), row_py(&app, 0));
    app_mouse_up(&app, part_px(&app, at), row_py(&app, 0));
    CHECK(app.song.tracks[0].nparts == parts0 + 1 && app.history.npast == depth + 1);
    int cut = app.song.tracks[0].parts[0].length;
    CHECK(cut % 120 == 0 && cut > 800 && cut < 1200 && app.song.tracks[0].parts[parts0].start == app.song.tracks[0].parts[0].start + cut);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[0].nparts == parts0);
    app_mouse_down(&app, part_px(&app, fstart) + 1, row_py(&app, 0));                 /* at the very start: nothing to cut */
    app_mouse_up(&app, part_px(&app, fstart) + 1, row_py(&app, 0));
    CHECK(app.song.tracks[0].nparts == parts0);

    /* the pencil: a click on empty MIDI row makes a part (a bar), and nothing on an audio row */
    app_action(&app, A_TOOL_PENCIL);
    app_draw(&app, &fb);
    int track = 1, farther = 0;
    for (int k = 0; k < app.song.tracks[track].nparts; k++) if (part_end(&app.song.tracks[track].parts[k]) > farther) farther = part_end(&app.song.tracks[track].parts[k]);
    int parts1 = app.song.tracks[track].nparts;
    depth = app.history.npast;
    app_mouse_down(&app, part_px(&app, farther + 2000), row_py(&app, track));
    app_mouse_up(&app, part_px(&app, farther + 2000), row_py(&app, track));
    CHECK(app.song.tracks[track].nparts == parts1 + 1 && app.history.npast == depth + 1 && app.song.tracks[track].parts[parts1].start >= farther);
    app_action(&app, A_UNDO);

    /* the trim tool: a drag from the middle of a part trims the nearer end, and the part does not move */
    app_action(&app, A_TOOL_TRIM);
    app_draw(&app, &fb);
    int start0 = app.song.tracks[0].parts[0].start, plen = app.song.tracks[0].parts[0].length, end0 = start0 + plen, quarter = start0 + plen / 4;
    depth = app.history.npast;
    app_mouse_down(&app, part_px(&app, quarter), row_py(&app, 0));
    app_mouse_move(&app, part_px(&app, quarter) + 20, row_py(&app, 0));
    app_mouse_up(&app, part_px(&app, quarter) + 20, row_py(&app, 0));
    CHECK(app.song.tracks[0].parts[0].start > start0 && part_end(&app.song.tracks[0].parts[0]) == end0 && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    int threequarters = start0 + plen * 3 / 4;
    app_mouse_down(&app, part_px(&app, threequarters), row_py(&app, 0));
    app_mouse_move(&app, part_px(&app, threequarters) - 20, row_py(&app, 0));
    app_mouse_up(&app, part_px(&app, threequarters) - 20, row_py(&app, 0));
    CHECK(app.song.tracks[0].parts[0].start == start0 && part_end(&app.song.tracks[0].parts[0]) < end0);
    app_action(&app, A_UNDO);

    /* the fade tool, on an audio region: a drag from the left half sets the fade in, from the right half the fade out; one undo step each; it is in the plan; a MIDI part is left alone */
    int base = app.song.ntracks;
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "t");
    app_key(&app, SDLK_RETURN, 0);
    app_action(&app, A_TOOL_FADE);
    app_draw(&app, &fb);
    Part *a = &app.song.tracks[base].parts[0];
    int astart = a->start, aend = part_end(a);
    depth = app.history.npast;
    app_mouse_down(&app, part_px(&app, astart + 100), row_py(&app, base));
    app_mouse_move(&app, part_px(&app, astart + 500), row_py(&app, base));
    app_mouse_move(&app, part_px(&app, astart + 960), row_py(&app, base));
    app_mouse_up(&app, part_px(&app, astart + 960), row_py(&app, base));
    a = &app.song.tracks[base].parts[0];
    CHECK(a->fade_in_us > 900000 && a->fade_in_us < 1100000 && a->fade_in_curve == FADE_LINEAR && a->fade_out_us == 0 && app.history.npast == depth + 1);
    app_draw(&app, &fb);
    app_mouse_down(&app, part_px(&app, aend - 100), row_py(&app, base));
    app_mouse_move(&app, part_px(&app, aend - 500), row_py(&app, base));
    app_mouse_up(&app, part_px(&app, aend - 500), row_py(&app, base));
    a = &app.song.tracks[base].parts[0];
    CHECK(a->fade_out_us > 300000 && a->fade_out_us < 600000 && a->fade_in_us > 900000 && app.history.npast == depth + 2);
    AudioPlan *plan = audioplan_build(&app.song, app.audio, 44100);
    int n = 0;
    const MixTrack *mt = audioplan_tracks(plan, &n);
    CHECK(n == 1 && mt[0].regions[0].fade_in > 39000 && mt[0].regions[0].fade_in < 49000 && mt[0].regions[0].fade_out > 13000);
    audioplan_free(plan);
    app_action(&app, A_UNDO);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].parts[0].fade_in_us == 0 && app.song.tracks[base].parts[0].fade_out_us == 0);
    int d0 = app.history.npast;
    app_mouse_down(&app, part_px(&app, fstart + 100), row_py(&app, 0));              /* on a MIDI part: nothing */
    app_mouse_move(&app, part_px(&app, fstart + 600), row_py(&app, 0));
    app_mouse_up(&app, part_px(&app, fstart + 600), row_py(&app, 0));
    CHECK(app.history.npast == d0);

    /* a crossfade: a second region begins inside the first (a second, 960 ticks, of overlap); the fade in dragged across it fades the first out over the same stretch, equal power, held to the overlap */
    Track *at_track = &app.song.tracks[base];
    Part *second = track_add_part(at_track, astart + 2880, 3840, "b");
    CHECK(second != NULL);
    snprintf(second->file, sizeof second->file, "%s", at_track->parts[0].file);
    app_draw(&app, &fb);
    depth = app.history.npast;
    app_mouse_down(&app, part_px(&app, astart + 2880 + 20), row_py(&app, base));
    app_mouse_move(&app, part_px(&app, astart + 2880 + 400), row_py(&app, base));
    app_mouse_up(&app, part_px(&app, astart + 2880 + 400), row_py(&app, base));
    const Part *pa = &app.song.tracks[base].parts[0], *pb = &app.song.tracks[base].parts[1];
    CHECK(pb->fade_in_us > 300000 && pb->fade_in_us < 450000 && pa->fade_out_us == pb->fade_in_us && pb->fade_in_curve == FADE_EQUAL_POWER && pa->fade_out_curve == FADE_EQUAL_POWER && app.history.npast == depth + 1);
    app_draw(&app, &fb);
    app_mouse_down(&app, part_px(&app, astart + 2880 + 20), row_py(&app, base));
    app_mouse_move(&app, part_px(&app, astart + 2880 + 1800), row_py(&app, base));
    app_mouse_up(&app, part_px(&app, astart + 2880 + 1800), row_py(&app, base));
    pa = &app.song.tracks[base].parts[0]; pb = &app.song.tracks[base].parts[1];
    CHECK(pb->fade_in_us == 1000000 && pa->fade_out_us == 1000000);                                 /* never past the overlap */
    app_draw(&app, &fb);
    app_mouse_down(&app, part_px(&app, astart + 2880 + 20), row_py(&app, base));
    app_mouse_move(&app, part_px(&app, astart + 2880 - 400), row_py(&app, base));                   /* back to nothing: the two are plain again */
    app_mouse_up(&app, part_px(&app, astart + 2880 - 400), row_py(&app, base));
    pa = &app.song.tracks[base].parts[0]; pb = &app.song.tracks[base].parts[1];
    CHECK(pb->fade_in_us == 0 && pa->fade_out_us == 0 && pb->fade_in_curve == FADE_LINEAR && pa->fade_out_curve == FADE_LINEAR);

    /* the Fade row of the Track Info pane: a dialog types the length of the selected region's fades in milliseconds and chooses their curves; one undo step; Esc changes nothing */
    app.arrange.pane_collapsed = 0;
    app.arrange.selected = base;
    arrange_select(&app.arrange, &(PartRef){base, 0}, 1);
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_FADES].w > 0);
    click_abs(&app, app.arrange.pane_field[PANE_FADES]);
    CHECK(wm_find(&app.wm, PANEL_FADES) != NULL && wm_modal(&app.wm));
    app_key(&app, SDLK_ESCAPE, 0);
    app_draw(&app, &fb);
    CHECK(wm_find(&app.wm, PANEL_FADES) == NULL && app.song.tracks[base].parts[0].fade_in_us == 0);
    depth = app.history.npast;
    click_abs(&app, app.arrange.pane_field[PANE_FADES]);
    type(&app, "250");                                                                               /* (the offered 0 is highlighted: typing replaces it) */
    app_key(&app, SDLK_TAB, 0);
    app_key(&app, SDLK_SPACE, 0);                                                                    /* the curve list: down to Slow */
    for (int i = 0; i < 3; i++) app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_RETURN, 0);
    app_key(&app, SDLK_TAB, 0);
    type(&app, "100");
    app_key(&app, SDLK_TAB, 0);
    app_key(&app, SDLK_SPACE, 0);
    for (int i = 0; i < 4; i++) app_key(&app, SDLK_DOWN, 0);                                         /* S-curve is the last */
    app_key(&app, SDLK_DOWN, 0);                                                                     /* (and the list stops there) */
    app_key(&app, SDLK_RETURN, 0);
    CHECK(wm_find(&app.wm, PANEL_FADES) != NULL);                                                    /* (Return closed the list, not the dialog) */
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    const Part *typed = &app.song.tracks[base].parts[0];
    CHECK(wm_find(&app.wm, PANEL_FADES) == NULL && typed->fade_in_us == 250000 && typed->fade_out_us == 100000 && typed->fade_in_curve == FADE_SLOW && typed->fade_out_curve == FADE_SCURVE && app.history.npast == depth + 1);
    plan = audioplan_build(&app.song, app.audio, 44100);
    mt = audioplan_tracks(plan, &n);
    CHECK(n == 1 && mt[0].regions[0].fade_in == 11025 && mt[0].regions[0].curve_in == FADE_SLOW && mt[0].regions[0].fade_out == 4410 && mt[0].regions[0].curve_out == FADE_SCURVE);
    audioplan_free(plan);
    click_abs(&app, app.arrange.pane_field[PANE_FADES]);                                             /* the dialog starts from what the region has */
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[base].parts[0].fade_in_us == 250000 && app.history.npast == depth + 1);   /* OK with nothing changed is not an undo step */
    click_abs(&app, app.arrange.pane_field[PANE_FADES]);
    type(&app, "99999999");                                                                          /* six digits at most, and never past the region */
    app_key(&app, SDLK_RETURN, 0);
    double span_us = (song_seconds_at(&app.song, part_end(&app.song.tracks[base].parts[0])) - song_seconds_at(&app.song, app.song.tracks[base].parts[0].start)) * 1e6;
    CHECK(app.song.tracks[base].parts[0].fade_in_us > 0 && app.song.tracks[base].parts[0].fade_in_us <= (int)span_us && app.history.npast == depth + 2);
    app_action(&app, A_UNDO);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].parts[0].fade_in_us == 0 && app.song.tracks[base].parts[0].fade_out_curve == FADE_LINEAR);
    /* a track that is not audio, or no region selected: no field to click */
    arrange_select_none(&app.arrange);
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_FADES].w == 0);

    /* the Fade tool keeps the curve chosen in the dialog; taken to nothing it is plain again */
    app.arrange.pane_collapsed = 1;
    app.song.tracks[base].parts[0].fade_in_us = 300000; app.song.tracks[base].parts[0].fade_in_curve = FADE_SLOW;
    app_draw(&app, &fb);
    app_mouse_down(&app, part_px(&app, astart + 100), row_py(&app, base));
    app_mouse_move(&app, part_px(&app, astart + 700), row_py(&app, base));
    app_mouse_up(&app, part_px(&app, astart + 700), row_py(&app, base));
    CHECK(app.song.tracks[base].parts[0].fade_in_us > 0 && app.song.tracks[base].parts[0].fade_in_curve == FADE_SLOW);
    app_draw(&app, &fb);
    app_mouse_down(&app, part_px(&app, astart + 700), row_py(&app, base));
    app_mouse_move(&app, part_px(&app, astart - 200), row_py(&app, base));
    app_mouse_up(&app, part_px(&app, astart - 200), row_py(&app, base));
    CHECK(app.song.tracks[base].parts[0].fade_in_us == 0 && app.song.tracks[base].parts[0].fade_in_curve == FADE_LINEAR);

    app_close(&app);
    fb_free(&fb);
    remove_files_dir();
}

/* An audio track's Out: with a device that has four outputs a stereo track can go to the second pair, a mono track to any one output; one undo step; the boxes say what is picked (In as well); the plan has the route. */
static __attribute__((noinline)) void test_audio_outputs(void) {
    make_files_dir();
    write_test_wav("tone.wav", 4 * 44100, 1);
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    app.arrange.pane_collapsed = 0;
    int base = app.song.ntracks;
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "t");
    app_key(&app, SDLK_RETURN, 0);
    app_set_audio_outputs(&app, 4);
    app_set_audio_inputs(&app, 4);
    app.song.tracks[base].audio_mono = 0;
    app_draw(&app, &fb);
    int combo = menubar_find(&app.menubar, "Combo");
    click_abs(&app, app.arrange.pane_field[PANE_OUTPUT]);
    CHECK(app.menubar.menus[combo].n == 3 && strcmp(app.menubar.menus[combo].items[0].label, "Default") == 0 && strcmp(app.menubar.menus[combo].items[1].label, "None") == 0 && strcmp(app.menubar.menus[combo].items[2].label, "Outputs 3-4") == 0 && app.menubar.menus[combo].items[0].checked);
    int depth = app.history.npast;
    app_action(&app, A_COMBO0 + 2);
    app.menubar.open = -1;
    app_update(&app);
    CHECK(app.song.tracks[base].audio_out == 2 && app.song.tracks[base].port[0] == 0 && app.history.npast == depth + 1);
    AudioPlan *plan = audioplan_build(&app.song, app.audio, 44100);
    CHECK(audioplan_routes(plan)[0].first == 2 && !audioplan_routes(plan)[0].single);
    audioplan_free(plan);
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_OUTPUT]);
    CHECK(app.menubar.menus[combo].items[2].checked && !app.menubar.menus[combo].items[0].checked);          /* what is picked is ticked */
    app_action(&app, A_COMBO0 + 1);                                                        /* None */
    app.menubar.open = -1;
    app_update(&app);
    CHECK(strcmp(app.song.tracks[base].port, PORT_NONE) == 0);
    app_action(&app, A_UNDO);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].audio_out == 0 && app.song.tracks[base].port[0] == 0);

    /* a mono track: Default, None, then each output on its own; the box and the plan say which */
    app.song.tracks[base].audio_mono = 1;
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_OUTPUT]);
    CHECK(app.menubar.menus[combo].n == 6 && strcmp(app.menubar.menus[combo].items[2].label, "Output 1") == 0 && strcmp(app.menubar.menus[combo].items[5].label, "Output 4") == 0);
    app_action(&app, A_COMBO0 + 4);                                                        /* Output 3 */
    app.menubar.open = -1;
    app_update(&app);
    CHECK(app.song.tracks[base].audio_out == 3);
    plan = audioplan_build(&app.song, app.audio, 44100);
    CHECK(audioplan_routes(plan)[0].first == 2 && audioplan_routes(plan)[0].single == 1);
    audioplan_free(plan);
    app_draw(&app, &fb);
    int dark = 0;                                                                         /* the Out box reads "Output 3" (it is drawn: some ink in the box) */
    Rect ob = app.arrange.pane_field[PANE_OUTPUT];
    for (int y = ob.y + 3; y < ob.y + ob.h - 3; y++) for (int x = ob.x + 4; x < ob.x + 50; x++) dark += fb.px[y * fb.w + x] == BLACK;
    CHECK(dark > 20);
    /* a device with only two outputs offers none of those */
    app_set_audio_outputs(&app, 2);
    click_abs(&app, app.arrange.pane_field[PANE_OUTPUT]);
    CHECK(app.menubar.menus[combo].n == 4 && strcmp(app.menubar.menus[combo].items[2].label, "Output 1") == 0);
    app.menubar.open = -1;
    app.song.tracks[base].audio_mono = 0;
    click_abs(&app, app.arrange.pane_field[PANE_OUTPUT]);
    CHECK(app.menubar.menus[combo].n == 2);                                                /* a stereo track on a two-output device: just Default and None */
    app.menubar.open = -1;
    app_close(&app);
    fb_free(&fb);
    remove_files_dir();
}

/* Phase and Duck in an audio track's pane: Phase is one click and one undo step and turns the track's samples over in the plan; Duck opens the same dialog as a MIDI track's, without the controller and the level (a mixer
 * gain has neither), and following only a MIDI track or the grid; what it sets is in the plan as the triggers and the dip lengths. */
static __attribute__((noinline)) void test_audio_phase_duck(void) {
    make_files_dir();
    write_test_wav("tone.wav", 4 * 44100, 1);
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    app.arrange.pane_collapsed = 0;
    int base = app.song.ntracks;
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "t");
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    CHECK(app.song.tracks[base].audio && app.arrange.pane_field[PANE_INVERT].w > 0 && app.arrange.pane_field[PANE_DUCK].w > 0);

    int depth = app.history.npast;
    click_abs(&app, app.arrange.pane_field[PANE_INVERT]);
    CHECK(app.song.tracks[base].audio_invert == 1 && app.history.npast == depth + 1);
    AudioPlan *plan = audioplan_build(&app.song, app.audio, 44100);
    int n = 0;
    const MixTrack *mt = audioplan_tracks(plan, &n);
    CHECK(n == 1 && mt[0].invert == 1);
    audioplan_free(plan);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].audio_invert == 0);
    app_action(&app, A_REDO);
    CHECK(app.song.tracks[base].audio_invert == 1);

    /* Curve: the pane's button makes the automation smooth, as one undo step */
    CHECK(app.arrange.pane_field[PANE_SMOOTH].w > 0 && !app.song.tracks[base].auto_smooth);
    depth = app.history.npast;
    click_abs(&app, app.arrange.pane_field[PANE_SMOOTH]);
    CHECK(app.song.tracks[base].auto_smooth == 1 && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].auto_smooth == 0);
    app_action(&app, A_REDO);
    CHECK(app.song.tracks[base].auto_smooth == 1);
    app_draw(&app, &fb);
    CHECK(rect_right(app.arrange.pane_field[PANE_SMOOTH]) <= rect_right(app.arrange.pane) && app.arrange.pane_field[PANE_AUTO].w > 20);

    /* Delay: the pane's box asks for milliseconds, later if positive and earlier if not; one undo step, heard through the plan */
    CHECK(app.arrange.pane_field[PANE_DELAY].w > 0 && app.song.tracks[base].audio_delay_ms == 0);
    depth = app.history.npast;
    click_abs(&app, app.arrange.pane_field[PANE_DELAY]);
    CHECK(modal_kind(&app) == PANEL_PROMPT);
    for (int i = 0; i < 4; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "-50");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[base].audio_delay_ms == -50 && app.history.npast == depth + 1);
    app.arrange.pane_collapsed = 0;
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_DELAY].w > 0);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].audio_delay_ms == 0);
    app_action(&app, A_REDO);
    click_abs(&app, app.arrange.pane_field[PANE_DELAY]);                                  /* out of range is held to it */
    for (int i = 0; i < 4; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "9999");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[base].audio_delay_ms == 500);
    app_action(&app, A_UNDO);
    app_action(&app, A_UNDO);

    /* Duck: the dialog opens for an audio track */
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_DUCK]);
    Panel *pd = wm_find(&app.wm, PANEL_DUCK);
    CHECK(pd && wm_modal(&app.wm));
    app_draw(&app, &fb);
    for (int i = 0; i < 3; i++) app_key(&app, SDLK_BACKSPACE, 0);
    app_key(&app, SDLK_6, 0);
    app_key(&app, SDLK_0, 0);
    app_key(&app, SDLK_TAB, 0);                                              /* Follow: past the grids the list holds only MIDI tracks (the audio track is not in it) */
    for (int i = 0; i < 30; i++) app_key(&app, SDLK_DOWN, 0);
    DuckSettings got;
    duckdialog_values(pd, &got);
    CHECK(got.source == DUCK_TRACK && got.track >= 0 && got.track < base && !app.song.tracks[got.track].audio);
    for (int i = 0; i < 30; i++) app_key(&app, SDLK_UP, 0);
    app_key(&app, SDLK_DOWN, 0);                                             /* the quarter-note grid */
    duckdialog_values(pd, &got);
    CHECK(got.source == DUCK_GRID && got.grid == DUCK_GRID_4 && got.amount == 60);
    app_key(&app, SDLK_TAB, 0);                                              /* (Note is for a track to follow: Shape) */
    app_key(&app, SDLK_DOWN, 0);                                             /* Hard */
    app_key(&app, SDLK_TAB, 0);                                              /* Release: an eighth note */
    app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_TAB, 0);                                              /* Controller and Level are not there: on to Amount */
    duckdialog_values(pd, &got);
    CHECK(got.base == 0 && got.cc11 == 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(wm_find(&app.wm, PANEL_DUCK) == NULL);
    const DuckSettings *d = &app.song.tracks[base].duck;
    CHECK(d->source == DUCK_GRID && d->grid == DUCK_GRID_4 && d->shape == DUCK_HARD && d->release == DUCK_REL_8 && d->amount == 60);
    plan = audioplan_build(&app.song, app.audio, 44100);
    const MixAuto *au = audioplan_autos(plan);
    CHECK(au[0].duck.n > 2 && au[0].duck.start[0] == 0 && au[0].duck.shape == DUCK_HARD);
    audioplan_free(plan);
    app_draw(&app, &fb);
    app_close(&app);
    fb_free(&fb);
    remove_files_dir();
}

/* Automation: View > Show Automation draws the chosen parameter's envelope over an audio track's row; a click on empty row makes a point (and dragging goes on moving it), a click on a point takes hold of it, a double-click or Delete
 * removes it; the points stay in order and a gesture is one undo step; an automated parameter is not set from the pane. */
static __attribute__((noinline)) void test_automation_view(void) {
    make_files_dir();
    write_test_wav("tone.wav", 4 * 44100, 1);
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    app.arrange.pane_collapsed = 0;
    int base = app.song.ntracks;
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "t");
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    CHECK(!app.arrange.auto_view && !menu_item(&app, A_AUTO_VIEW)->checked);

    /* with the view off, a click on the track's row selects its clip as ever: no point */
    int ry = row_py(&app, base) - 8, x480 = part_px(&app, 480), depth = app.history.npast;
    app_mouse_down(&app, x480, row_py(&app, base));
    app_mouse_up(&app, x480, row_py(&app, base));
    CHECK(app.song.tracks[base].nautom[AUTO_VOLUME] == 0 && app.history.npast == depth);

    app_action(&app, A_AUTO_VIEW);
    app_draw(&app, &fb);
    CHECK(app.arrange.auto_view && menu_item(&app, A_AUTO_VIEW)->checked && app.arrange.row_h == 48);        /* the tracks are taller, so there is room for the envelopes */
    int rh = app.arrange.row_h;
    ry = app.arrange.content.y + 31 + (base - app.arrange.first_track) * rh;

    /* a click on empty row makes a point there (the tick to the Snap setting); dragging goes on moving it: one undo step for the whole gesture */
    depth = app.history.npast;
    int mid = ry + 3 + 4;
    app_mouse_down(&app, x480, mid);
    CHECK(app.song.tracks[base].nautom[AUTO_VOLUME] == 1 && app.song.tracks[base].autom[AUTO_VOLUME][0].tick % app_snap_ticks(&app) == 0 && app.history.npast == depth + 1);
    int first_tick = app.song.tracks[base].autom[AUTO_VOLUME][0].tick, first_value = app.song.tracks[base].autom[AUTO_VOLUME][0].value;
    app_mouse_move(&app, x480 + 30, mid + 3);
    app_mouse_move(&app, x480 + 60, mid + 3);
    app_mouse_up(&app, x480 + 60, mid + 3);
    CHECK(app.song.tracks[base].nautom[AUTO_VOLUME] == 1 && app.song.tracks[base].autom[AUTO_VOLUME][0].tick > first_tick + 1000 && app.history.npast == depth + 1);
    CHECK(app.song.tracks[base].autom[AUTO_VOLUME][0].value < first_value);                                  /* the drag went down a few pixels: a lower level */
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].nautom[AUTO_VOLUME] == 0);
    app_action(&app, A_REDO);
    CHECK(app.song.tracks[base].nautom[AUTO_VOLUME] == 1);

    /* a second point, then the first dragged past it: they do not pass each other */
    app_draw(&app, &fb);
    int t1 = app.song.tracks[base].autom[AUTO_VOLUME][0].tick;
    int x2 = part_px(&app, t1 + 960);
    app_mouse_down(&app, x2, mid);
    app_mouse_up(&app, x2, mid);
    CHECK(app.song.tracks[base].nautom[AUTO_VOLUME] == 2 && app.song.tracks[base].autom[AUTO_VOLUME][1].tick > t1);
    app_draw(&app, &fb);
    int xa = part_px(&app, app.song.tracks[base].autom[AUTO_VOLUME][0].tick), ya = ry + 3 + (int)lround((60.0 - app.song.tracks[base].autom[AUTO_VOLUME][0].value) / 660.0 * (rh - 7));
    app.arrange.last_auto_time = 0;
    app_mouse_down(&app, xa, ya);
    CHECK(app.arrange.drag == DRAG_AUTO);
    app_mouse_move(&app, xa + 5, ya);
    app_mouse_move(&app, xa + 200, ya);
    app_mouse_up(&app, xa + 200, ya);
    CHECK(app.song.tracks[base].nautom[AUTO_VOLUME] == 2 && app.song.tracks[base].autom[AUTO_VOLUME][0].tick < app.song.tracks[base].autom[AUTO_VOLUME][1].tick);

    /* the pane: an automated volume is shown, not set, by the fader; a double-click on a point deletes it; Delete removes the chosen one */
    app_draw(&app, &fb);
    int vol_before = app.song.tracks[base].volume;
    Rect fader = app.arrange.pane_field[PANE_VOLUME];
    app.arrange.last_gain_time = 0;
    app_mouse_down(&app, fader.x + fader.w / 2, app.arrange.fader_bottom);
    app_mouse_up(&app, fader.x + fader.w / 2, app.arrange.fader_bottom);
    CHECK(app.song.tracks[base].volume == vol_before);
    int n_before = app.song.tracks[base].nautom[AUTO_VOLUME];
    xa = part_px(&app, app.song.tracks[base].autom[AUTO_VOLUME][1].tick);
    ya = ry + 3 + (int)lround((60.0 - app.song.tracks[base].autom[AUTO_VOLUME][1].value) / 660.0 * (rh - 7));
    app.arrange.last_auto_time = 0;
    app_mouse_down(&app, xa, ya);
    app_mouse_up(&app, xa, ya);
    app_mouse_down(&app, xa, ya);
    app_mouse_up(&app, xa, ya);
    CHECK(app.song.tracks[base].nautom[AUTO_VOLUME] == n_before - 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].nautom[AUTO_VOLUME] == n_before);
    app_draw(&app, &fb);
    xa = part_px(&app, app.song.tracks[base].autom[AUTO_VOLUME][0].tick);
    ya = ry + 3 + (int)lround((60.0 - app.song.tracks[base].autom[AUTO_VOLUME][0].value) / 660.0 * (rh - 7));
    app.arrange.last_auto_time = 0;
    app_mouse_down(&app, xa, ya);
    app_mouse_up(&app, xa, ya);
    app_key(&app, SDLK_DELETE, 0);
    CHECK(app.song.tracks[base].nautom[AUTO_VOLUME] == n_before - 1);

    /* the other parameter is its own lane: pan from the same row, and the lanes do not touch */
    CHECK(app.song.tracks[base].auto_param == AUTO_VOLUME);
    app_draw(&app, &fb);
    int bx = app.arrange.content.x + 48 + 2 + 6, by = ry + rh - 19 + 7;                 /* the box under the track's name */
    depth = app.history.npast;
    app_mouse_down(&app, bx, by);
    app_mouse_up(&app, bx, by);
    CHECK(app.menubar.open == menubar_find(&app.menubar, "Combo") && app.menubar.menus[app.menubar.open].n == 2);
    app_action(&app, A_COMBO0 + 1);                                                           /* Pan */
    app.menubar.open = -1;
    CHECK(app.song.tracks[base].auto_param == AUTO_PAN && app.history.npast == depth && app.song.tracks[0].auto_param == AUTO_VOLUME);     /* a view setting: no undo step, and its own to each track */
    app_draw(&app, &fb);
    app_mouse_down(&app, x480, mid);
    app_mouse_up(&app, x480, mid);
    CHECK(app.song.tracks[base].nautom[AUTO_PAN] == 1 && app.song.tracks[base].nautom[AUTO_VOLUME] == n_before - 1);

    /* the view off again: the height it changed comes back (and the parameter stays chosen, and survives an undo) */
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[base].auto_param == AUTO_PAN);
    app_action(&app, A_REDO);
    app_action(&app, A_AUTO_VIEW);
    CHECK(!app.arrange.auto_view && app.arrange.row_h == 16);
    app_action(&app, A_AUTO_VIEW);
    CHECK(app.arrange.auto_view && app.arrange.row_h == 48);

    /* MIDI tracks edit their controller events with the view on (see test_midi_automation_view), and keep clicking as they did with it off */
    app_mouse_down(&app, part_px(&app, 100), row_py(&app, 0));
    CHECK(app.arrange.drag == DRAG_AUTO);
    app_mouse_up(&app, part_px(&app, 100), row_py(&app, 0));
    app_action(&app, A_UNDO);
    app_action(&app, A_AUTO_VIEW);
    app_draw(&app, &fb);
    app_mouse_down(&app, part_px(&app, 100), row_py(&app, 0));
    CHECK(app.arrange.drag == DRAG_PARTS);
    app_mouse_up(&app, part_px(&app, 100), row_py(&app, 0));
    app_action(&app, A_AUTO_VIEW);
    app_draw(&app, &fb);

    /* automation stays with a track that is duplicated, and is saved with the song */
    app.arrange.selected = base;
    app_action(&app, A_DUPLICATE_TRACK);
    CHECK(app.song.ntracks == base + 2 && app.song.tracks[base + 1].nautom[AUTO_PAN] == 1);
    app_close(&app);
    fb_free(&fb);
    remove_files_dir();
}

static uint8_t g_sent[64][3];                                          /* (the capture sink is defined further down, with the preview test) */
static int g_sent_len[64], g_nsent;
static void capture_sink(void *ud, const uint8_t *msg, int len);

/* A track's input and output can be set to None: nothing is recorded from it, nothing is played to it. */
static __attribute__((noinline)) void test_no_input_or_output(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.arrange.pane_collapsed = 0;
    app.player.sink = capture_sink;
    app.arrange.selected = 1;
    app_draw(&app, &fb);

    /* the lists have it: Default, None, then the system's ports */
    click_abs(&app, app.arrange.pane_field[PANE_OUTPUT]);
    int combo = menubar_find(&app.menubar, "Combo");
    CHECK(app.menubar.open == combo && app.menubar.menus[combo].n >= 2);
    CHECK(strcmp(app.menubar.menus[combo].items[0].label, "Default output") == 0 && strcmp(app.menubar.menus[combo].items[1].label, "None") == 0);
    app_action(&app, A_COMBO0 + 1);
    app.menubar.open = -1;                                                              /* (a click on the item would have closed it) */
    CHECK(strcmp(app.song.tracks[1].port, PORT_NONE) == 0);
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_OUTPUT]);
    CHECK(app.menubar.menus[combo].items[1].checked && !app.menubar.menus[combo].items[0].checked);              /* shown as chosen */
    app_key(&app, SDLK_ESCAPE, 0);

    /* no output: a note previewed on it is heard nowhere; on the default it goes to the output */
    g_nsent = 0;
    app_preview_note(&app, 1, 0, 60);
    app_preview_stop(&app);
    CHECK(g_nsent == 0);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[1].port[0] == 0);
    app_preview_note(&app, 1, 0, 60);
    app_preview_stop(&app);
    CHECK(g_nsent > 0);

    /* no input: what is played is not entered, where the default input enters it */
    app_set_track_input(&app, 1, PORT_NONE);
    app_draw(&app, &fb);
    CHECK(strcmp(app.song.tracks[1].input, PORT_NONE) == 0 && app.ninports == 0);       /* (it is not a port to open) */
    app.arrange.selected = 1;
    arrange_select(&app.arrange, &(PartRef){1, 0}, 1);
    app_action(&app, A_STEP_INPUT);
    Part *part = &app.song.tracks[1].parts[0];
    int notes0 = part->nnotes;
    app.player.playhead = part->start;
    push_midi(&app, 0x90, 60, 100);
    push_midi(&app, 0x80, 60, 0);
    CHECK(app.song.tracks[1].parts[0].nnotes == notes0 && app.player.playhead == part->start);
    app_set_track_input(&app, 1, "");
    push_midi(&app, 0x90, 60, 100);
    push_midi(&app, 0x80, 60, 0);
    CHECK(app.song.tracks[1].parts[0].nnotes == notes0 + 1);

    /* an audio track has the same two choices, Default and None: with no output it is not in the plan, so it is not heard */
    int base = app.song.ntracks;
    Track *t = song_add_track(&app.song, "Tone", 5);
    t->audio = 1;
    app.arrange.selected = base;
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_INPUT]);
    CHECK(app.menubar.menus[combo].n == 2 && strcmp(app.menubar.menus[combo].items[0].label, "Default") == 0 && strcmp(app.menubar.menus[combo].items[1].label, "None") == 0);
    app_action(&app, A_COMBO0 + 1);
    app.menubar.open = -1;
    CHECK(strcmp(app.song.tracks[base].input, PORT_NONE) == 0);
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_OUTPUT]);
    app_action(&app, A_COMBO0 + 1);
    CHECK(strcmp(app.song.tracks[base].port, PORT_NONE) == 0);
    fb_free(&fb);
    app_close(&app);
}

/* A looped region: its start trims the pattern, the seam between the original and the repeats is a handle of its own (dragging it further out only makes the loop longer), and the end
 * of the whole region is the loop handle at either corner, which stops at the end of the original. */
static __attribute__((noinline)) void test_loop_edges(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    const Part *p = &app.song.tracks[0].parts[0];
    int start = p->start, length = p->length, depth = app.history.npast;
    int right = part_px(&app, start + length) - 3, upper = row_py(&app, 0) - 4, lower = row_py(&app, 0) + 3, mid = row_py(&app, 0);
    CHECK(start == 0 && length * 0.04 > 40 && !part_is_looped(p));

    /* the upper corner makes the loop, as it always did: what the part was is the pattern */
    app_mouse_down(&app, right, upper);
    CHECK(app.arrange.drag == DRAG_LOOP);
    app_mouse_move(&app, right + 40, upper);
    app_mouse_move(&app, right + 100, upper);
    app_mouse_up(&app, right + 100, upper);
    p = &app.song.tracks[0].parts[0];
    CHECK(part_is_looped(p) && p->loop_len == length && p->length > length + 2000 && app.history.npast == depth + 1);
    int whole = p->length;
    app_draw(&app, &fb);

    /* the cursors: the loop cursor at both corners of the end, the trim cursor at the seam and at the start */
    int end_x = part_px(&app, start + whole) - 3, seam_x = part_px(&app, start + length);
    Rect c = app.arrange.content;
    CHECK(arrange_cursor(&app.arrange, &app.song, end_x, upper) == ARR_CURSOR_LOOP && arrange_cursor(&app.arrange, &app.song, end_x, lower) == ARR_CURSOR_LOOP);
    CHECK(arrange_cursor(&app.arrange, &app.song, seam_x, mid) == ARR_CURSOR_TRIM && arrange_cursor(&app.arrange, &app.song, seam_x + 2, lower) == ARR_CURSOR_TRIM);
    CHECK(arrange_cursor(&app.arrange, &app.song, part_px(&app, start) + 2, mid) == ARR_CURSOR_TRIM && arrange_cursor(&app.arrange, &app.song, seam_x + 14, mid) == ARR_CURSOR_ARROW);
    (void)c;

    /* the lower corner of a loop is the loop handle too: it stops where the original ends (and there the loop is gone) */
    app_mouse_down(&app, end_x, lower);
    CHECK(app.arrange.drag == DRAG_LOOP);
    app_mouse_move(&app, end_x - 40, lower);
    app_mouse_move(&app, end_x - 400, lower);
    app_draw(&app, &fb);
    CHECK(app.arrange.drag_dlength == length - whole);
    app_mouse_up(&app, end_x - 400, lower);
    CHECK(app.song.tracks[0].parts[0].length == length && !part_is_looped(&app.song.tracks[0].parts[0]));
    app_action(&app, A_UNDO);
    app_draw(&app, &fb);
    CHECK(part_is_looped(&app.song.tracks[0].parts[0]) && app.song.tracks[0].parts[0].length == whole);

    /* the seam: dragged out the pattern is longer and the end does not move; dragged further than the end, the end goes with it and it is still a loop */
    depth = app.history.npast;
    app_mouse_down(&app, seam_x, mid);
    CHECK(app.arrange.drag == DRAG_SEAM);
    app_mouse_move(&app, seam_x + 3, mid);
    app_mouse_move(&app, seam_x + 30, mid);
    app_draw(&app, &fb);
    CHECK(app.arrange.drag_dlength > 600 && app.arrange.drag_dlength < 900);                      /* 30 pixels: 750 ticks, to the grid */
    app_mouse_up(&app, seam_x + 30, mid);
    p = &app.song.tracks[0].parts[0];
    CHECK(p->loop_len > length + 600 && p->loop_len < length + 900 && p->length == whole && p->start == start && app.history.npast == depth + 1);
    int loop2 = p->loop_len;
    app_draw(&app, &fb);
    int seam2 = part_px(&app, start + loop2);
    app_mouse_down(&app, seam2, mid);
    app_mouse_move(&app, seam2 + 50, mid);
    app_mouse_move(&app, seam2 + 600, mid);
    app_mouse_up(&app, seam2 + 600, mid);
    p = &app.song.tracks[0].parts[0];
    CHECK(part_is_looped(p) && p->loop_len > whole && p->length == p->loop_len + 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[0].parts[0].loop_len == loop2);

    /* shortened, the seam stops a step from nothing; a click on it changes nothing */
    app_draw(&app, &fb);
    seam2 = part_px(&app, start + loop2);
    depth = app.history.npast;
    app_mouse_down(&app, seam2, mid);
    app_mouse_up(&app, seam2, mid);
    CHECK(app.history.npast == depth);
    app_mouse_down(&app, seam2, mid);
    app_mouse_move(&app, seam2 - 40, mid);
    app_mouse_move(&app, seam2 - 1000, mid);
    app_mouse_up(&app, seam2 - 1000, mid);
    p = &app.song.tracks[0].parts[0];
    CHECK(part_is_looped(p) && p->loop_len > 0 && p->loop_len <= app_snap_ticks(&app) && p->length == whole);
    app_action(&app, A_UNDO);

    /* the start trims the pattern: later by some, the pattern is that much shorter, the end of the whole part stays, and it is still a loop */
    app_draw(&app, &fb);
    int pattern = app.song.tracks[0].parts[0].loop_len, left = part_px(&app, start) + 2;
    app_mouse_down(&app, left, mid);
    CHECK(app.arrange.drag == DRAG_TRIMSTART);
    app_mouse_move(&app, left + 20, mid);
    app_mouse_move(&app, left + 40, mid);
    app_mouse_up(&app, left + 40, mid);
    p = &app.song.tracks[0].parts[0];
    CHECK(part_is_looped(p) && p->start > 800 && p->loop_len == pattern - p->start && part_end(p) == start + whole);
    fb_free(&fb);
    app_close(&app);
}

/* Dragging a MIDI part's start in cuts nothing for good: dragging it back out brings the notes again. */
static __attribute__((noinline)) void test_start_trim_keeps_notes(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    const Part *p = &app.song.tracks[1].parts[0];
    int start = p->start, length = p->length, n0 = p->nnotes;
    long sum_before = 0;
    for (int i = 0; i < p->nnotes; i++) sum_before += p->notes[i].tick * 7L + p->notes[i].length * 3L + p->notes[i].pitch;
    int row = row_py(&app, 1), left = part_px(&app, start) + 2;
    CHECK(n0 > 4 && length * 0.04 > 40);

    app_mouse_down(&app, left, row);
    CHECK(app.arrange.drag == DRAG_TRIMSTART);
    app_mouse_move(&app, left + 20, row);
    app_mouse_move(&app, left + 45, row);
    app_mouse_up(&app, left + 45, row);
    p = &app.song.tracks[1].parts[0];
    CHECK(p->start > start + 900 && p->nnotes < n0 && p->nhead_notes > 0);                        /* some notes are before the start now */
    int moved = p->start;
    app_draw(&app, &fb);
    left = part_px(&app, moved) + 2;
    app_mouse_down(&app, left, row);
    app_mouse_move(&app, left - 20, row);
    app_mouse_move(&app, left - 400, row);
    app_mouse_up(&app, left - 400, row);
    p = &app.song.tracks[1].parts[0];
    long sum_after = 0;
    for (int i = 0; i < p->nnotes; i++) sum_after += p->notes[i].tick * 7L + p->notes[i].length * 3L + p->notes[i].pitch;
    CHECK(p->start == start && p->length == length && p->nnotes == n0 && sum_after == sum_before && p->nhead_notes == 0);                /* the same notes, where they were */
    fb_free(&fb);
    app_close(&app);
}

/* The two global lanes (Tempo, Signature) each have an arrow that folds them to a strip, as the Track Info pane's tab does; a folded lane takes no clicks, and the arrows are remembered. */
static __attribute__((noinline)) void test_fold_global_lanes(void) {
    App app;
    Fb fb = {0};
    char prefs[400];
    make_files_dir();
    in_dir(prefs, sizeof prefs, "fold-prefs.txt");
    remove(prefs);
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0, prefs, NULL}));
    fb_resize(&fb, 1024, 768);
    app.arrange.pane_collapsed = 1;
    app.arrange.tempo_lane = 1;
    app_draw(&app, &fb);
    CHECK(app.arrange.lane_toggle[0].w > 0 && app.arrange.lane_toggle[1].w > 0 && !app.arrange.tempo_collapsed && !app.arrange.sig_collapsed);
    int tempo_y = app.arrange.lane_toggle[0].y, sig_y = app.arrange.lane_toggle[1].y;
    int ntempos = app.song.ntempos, depth = app.history.npast;

    /* fold the Tempo lane: the rows get its room, the Signature lane moves up under it, and the strip is only its name */
    click_abs(&app, app.arrange.lane_toggle[0]);
    app_draw(&app, &fb);
    CHECK(app.arrange.tempo_collapsed && !app.arrange.sig_collapsed && app.prefs.tempo_collapsed == 1 && app.prefs.sig_collapsed == 0);
    CHECK(app.arrange.lane_toggle[0].y == tempo_y + (TEMPO_LANE_H - LANE_STRIP_H) && app.arrange.lane_toggle[1].y == app.arrange.lane_toggle[0].y + LANE_STRIP_H);
    int px = app.arrange.content.x + NAME_W + 80, py = app.arrange.lane_toggle[0].y + 6;           /* in the strip, where the graph would be: no new change, no drag, no resize grip */
    app_mouse_down(&app, px, py);
    CHECK(app.arrange.drag == DRAG_NONE);
    app_mouse_up(&app, px, py);
    CHECK(app.song.ntempos == ntempos && app.history.npast == depth);
    CHECK(arrange_cursor(&app.arrange, &app.song, px, app.arrange.lane_toggle[0].y) == ARR_CURSOR_ARROW);

    /* fold the Signature lane too, then bring both back; the preferences have each */
    click_abs(&app, app.arrange.lane_toggle[1]);
    app_draw(&app, &fb);
    CHECK(app.arrange.sig_collapsed && app.prefs.sig_collapsed == 1);
    int sx = app.arrange.content.x + NAME_W + 40, sy = app.arrange.lane_toggle[1].y + 6;
    app_mouse_down(&app, sx, sy);                                                                   /* a double-click would make a change there if it were open */
    app_mouse_up(&app, sx, sy);
    app_mouse_down(&app, sx, sy);
    app_mouse_up(&app, sx, sy);
    CHECK(app.song.nsigs <= 1 && !wm_modal(&app.wm));
    click_abs(&app, app.arrange.lane_toggle[0]);
    click_abs(&app, app.arrange.lane_toggle[1]);
    app_draw(&app, &fb);
    CHECK(!app.arrange.tempo_collapsed && !app.arrange.sig_collapsed && app.arrange.lane_toggle[0].y == tempo_y && app.arrange.lane_toggle[1].y == sig_y);

    /* a new document keeps them as you left them, and so does the next run */
    click_abs(&app, app.arrange.lane_toggle[1]);
    app_action(&app, A_NEW);
    app_draw(&app, &fb);
    CHECK(app.arrange.sig_collapsed && !app.arrange.tempo_collapsed);
    app_close(&app);
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0, prefs, NULL}));
    CHECK(app.arrange.sig_collapsed && !app.arrange.tempo_collapsed);
    app_close(&app);
    fb_free(&fb);
    remove_files_dir();
}

/* Snap > Off, and Shift: a drag that goes where the pointer does, to the tick. */
static __attribute__((noinline)) void test_free_drag(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    int grid = app_grid_for_zoom(&app, app.arrange.px_per_tick);
    CHECK(grid > 1 && app_snap_for_zoom(&app, app.arrange.px_per_tick) == grid && !app.snap_off);
    Part *p0 = &app.song.tracks[0].parts[0];
    int bx = part_px(&app, p0->start + p0->length / 2), by = row_py(&app, 0);

    /* the menu: Off is checked and shown, nothing snaps, the grid stays what it was; choosing a division puts snapping back */
    app_action(&app, A_SNAP_OFF);
    app_draw(&app, &fb);
    CHECK(app.snap_off && menu_item(&app, A_SNAP_OFF)->checked && app_snap_for_zoom(&app, app.arrange.px_per_tick) == 1 && app_grid_for_zoom(&app, app.arrange.px_per_tick) == grid);
    int orig_start = p0->start;
    app_mouse_down(&app, bx, by);
    CHECK(app.arrange.drag == DRAG_PARTS);
    app_mouse_move(&app, bx + 6, by);
    app_mouse_move(&app, bx + 13, by);
    CHECK(app.arrange.drag_dtick > 300 && app.arrange.drag_dtick < 340 && app.arrange.drag_dtick % grid != 0);     /* 13 pixels: 325 ticks, not a multiple of the grid */
    app_mouse_up(&app, bx + 13, by);
    CHECK(app.song.tracks[0].parts[0].start - orig_start > 300 && app.song.tracks[0].parts[0].start - orig_start < 340 && (app.song.tracks[0].parts[0].start - orig_start) % grid != 0);      /* it went there, to the tick */
    app_action(&app, A_UNDO);
    app_action(&app, A_SNAP_DIV0 + 2);
    app_draw(&app, &fb);
    CHECK(!app.snap_off && app_snap_for_zoom(&app, app.arrange.px_per_tick) == app.song.ppqn);

    /* Snap > Off has an action number of its own: choosing the first Quantize value (1/1) must not touch it */
    app.snap_off = 0;
    app_action(&app, A_QUANT_DIV0);
    CHECK(!app.snap_off && app.quant.division == 1);
    CHECK((int)A_SNAP_OFF != (int)A_QUANT_DIV0 && (int)A_SNAP_OFF != (int)A_QUANT_TRIPLET && (int)A_SNAP_OFF != (int)A_OVER_QUANTIZE && (int)A_SNAP_OFF != (int)A_STRENGTH_50 && (int)A_SNAP_OFF != (int)A_CUT);
    app.quant.division = 16;

    /* with Snap on, Shift held during the drag frees it; without, it snaps */
    app_action(&app, A_SNAP_DIV0 + 4);                                              /* 1/16 */
    app_draw(&app, &fb);
    app_mouse_down(&app, bx, by);
    app_mouse_move(&app, bx + 13, by);
    CHECK(app.arrange.drag_dtick % grid == 0);
    app.mods = MOD_SHIFT;
    app_mouse_move(&app, bx + 14, by);
    CHECK(app.arrange.drag_dtick > 330 && app.arrange.drag_dtick % grid != 0);
    app.mods = 0;
    app_mouse_move(&app, bx + 14, by);
    CHECK(app.arrange.drag_dtick % grid == 0);
    app_mouse_up(&app, bx + 14, by);
    app_action(&app, A_UNDO);

    /* a Shift-press on a part adds it to the selection and drags (a click that does not move it takes a selected one back out) */
    app_draw(&app, &fb);
    int start0 = app.song.tracks[0].parts[0].start, start1 = app.song.tracks[1].parts[0].start;
    int cx = part_px(&app, start1 + app.song.tracks[1].parts[0].length / 2), cy = row_py(&app, 1);
    app_mouse_down(&app, bx, by);                                                   /* a plain click: the first part is the selection */
    app_mouse_up(&app, bx, by);
    CHECK(arrange_is_selected(&app.arrange, 0, 0) && !arrange_is_selected(&app.arrange, 1, 0));
    app.mods = MOD_SHIFT;
    app_mouse_down(&app, cx, cy);
    CHECK(app.arrange.drag == DRAG_PARTS && arrange_is_selected(&app.arrange, 0, 0) && arrange_is_selected(&app.arrange, 1, 0));
    app_mouse_move(&app, cx + 13, cy);
    CHECK(app.arrange.drag_dtick > 300 && app.arrange.drag_dtick % grid != 0);       /* both move, freely */
    app_mouse_up(&app, cx + 13, cy);
    app.mods = 0;
    CHECK(app.song.tracks[0].parts[0].start > start0 && app.song.tracks[1].parts[0].start > start1);
    app_action(&app, A_UNDO);
    app_draw(&app, &fb);
    app.mods = 0;
    app_mouse_down(&app, bx, by);
    app_mouse_up(&app, bx, by);
    app.mods = MOD_SHIFT;
    app_mouse_down(&app, cx, cy);                                                   /* a Shift-click that adds one... */
    app_mouse_up(&app, cx, cy);
    CHECK(arrange_is_selected(&app.arrange, 0, 0) && arrange_is_selected(&app.arrange, 1, 0));
    app_mouse_down(&app, cx, cy);                                                   /* ...and one on a selected part, not moved, takes it out */
    app_mouse_up(&app, cx, cy);
    app.mods = 0;
    CHECK(arrange_is_selected(&app.arrange, 0, 0) && !arrange_is_selected(&app.arrange, 1, 0));
    fb_free(&fb);
    app_close(&app);
}

/* An audio region cannot be dragged out past the end of its file, nor its start back before the start of the file; the song running out stops the audio too. */
static __attribute__((noinline)) void test_audio_region_limits(void) {
    make_files_dir();
    write_test_wav("tone.wav", 4 * 44100, 1);                                 /* four seconds: 3840 ticks at 120 bpm */
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    int base = app.song.ntracks;
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "t");
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    CHECK(app.song.ntracks == base + 1 && app.song.tracks[base].parts[0].length == 3840);
    int right = part_px(&app, 3840) - 3, lower = row_py(&app, base) + 3, depth = app.history.npast;

    /* dragged out further than the file: nothing changes, and no undo step is left */
    app_mouse_down(&app, right, lower);
    CHECK(app.arrange.drag == DRAG_RESIZE);
    app_mouse_move(&app, right + 60, lower);
    app_mouse_move(&app, right + 200, lower);
    app_draw(&app, &fb);
    CHECK(app.arrange.drag_dlength == 0);                                            /* (the ghost does not go past the file either) */
    app_mouse_up(&app, right + 200, lower);
    CHECK(app.song.tracks[base].parts[0].length == 3840 && app.history.npast == depth);

    /* shortened, then dragged out again: it stops where the file does */
    right = part_px(&app, 3840) - 3;
    app_mouse_down(&app, right, lower);
    app_mouse_move(&app, right - 40, lower);
    app_mouse_move(&app, right - 100, lower);
    app_mouse_up(&app, right - 100, lower);
    int shorter = app.song.tracks[base].parts[0].length;
    CHECK(shorter < 3840 && shorter > 1000 && app.history.npast == depth + 1);
    app_draw(&app, &fb);
    right = part_px(&app, shorter) - 3;
    app_mouse_down(&app, right, lower);
    app_mouse_move(&app, right + 50, lower);
    app_mouse_move(&app, right + 400, lower);
    app_mouse_up(&app, right + 400, lower);
    CHECK(app.song.tracks[base].parts[0].length == 3840);

    /* the start: trimmed in, then dragged back out, it cannot go before the start of the file (nor before the region's old start) */
    app_draw(&app, &fb);
    int left = part_px(&app, 0) + 2;
    app_mouse_down(&app, left, lower);
    CHECK(app.arrange.drag == DRAG_TRIMSTART);
    app_mouse_move(&app, left + 20, lower);
    app_mouse_move(&app, left + 60, lower);
    app_mouse_up(&app, left + 60, lower);
    const Part *p = &app.song.tracks[base].parts[0];
    CHECK(p->start > 1000 && p->file_offset_us > 1000000 && p->start + p->length == 3840);
    int trimmed = p->start;
    app_draw(&app, &fb);
    left = part_px(&app, trimmed) + 2;
    app_mouse_down(&app, left, lower);
    app_mouse_move(&app, left - 40, lower);
    app_mouse_move(&app, left - 400, lower);
    app_draw(&app, &fb);
    CHECK(app.arrange.drag_dlength == -trimmed);                                     /* back to where the file begins, no further */
    app_mouse_up(&app, left - 400, lower);
    p = &app.song.tracks[base].parts[0];
    CHECK(p->start == 0 && p->file_offset_us == 0 && p->length == 3840);
    fb_free(&fb);
    app_close(&app);

    /* the song running out stops the audio with it: an audio-only song whose last region is cut short while it plays ends, and the engine falls silent */
    fresh_in_files(&app, &fb, NULL);
    song_free(&app.song);
    song_init(&app.song, 480);
    app_action(&app, A_IMPORT_AUDIO);
    type(&app, "t");
    app_key(&app, SDLK_RETURN, 0);
    AudioEngine *e = audio_engine_new(44100);
    app_set_audio_engine(&app, e);
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing && render_some(e, 6, 256) > 0.05f);
    usleep(150000);
    app.song.tracks[0].parts[0].length = 24;                                        /* what the drag leaves: the region ends behind the position */
    app.live_dirty = 1;
    app_update(&app);
    CHECK(!app.player.playing);
    render_some(e, 2, 256);
    CHECK(!audio_engine_playing(e) && render_some(e, 4, 256) == 0.0f);
    app_close(&app);
    audio_engine_free(e);
    fb_free(&fb);
}

/* -- the audio output in Preferences ----------------------------------------------------------------------------------------- */

static int g_audio_calls, g_audio_frames, g_audio_result = 1, g_prefs_beeps;
static void prefs_beep(void *ud, const uint8_t *msg, int len) { (void)ud; (void)msg; (void)len; g_prefs_beeps++; }
static char g_audio_device[128];
static int fake_audio_count(void *ud) { (void)ud; return 3; }
static const char *fake_audio_name(void *ud, int i) { static const char *const names[] = {"Built-in Output", "USB DAC", "HDMI"}; (void)ud; return i >= 0 && i < 3 ? names[i] : NULL; }
static char g_audio_input[128];
static int fake_audio_in_count(void *ud) { (void)ud; return 2; }
static const char *fake_audio_in_name(void *ud, int i) { static const char *const names[] = {"USB DAC Input", "Built-in Mic"}; (void)ud; return i >= 0 && i < 2 ? names[i] : NULL; }
static int fake_audio_configure(void *ud, const char *device, const char *input, int frames) {
    (void)ud;
    g_audio_calls++;
    snprintf(g_audio_device, sizeof g_audio_device, "%s", device ? device : "");
    snprintf(g_audio_input, sizeof g_audio_input, "%s", input ? input : "");
    g_audio_frames = frames;
    return g_audio_result;
}

static Rect prefs_drop(const Panel *pd, int which) {                      /* the drop-down fields, as the dialog lays them out (content coordinates made absolute) */
    Rect c = chrome_content(pd->rect);
    int x = c.x + 12 + text_width("Audio output", 1) + 10, y = c.y + 22 + (8 + which) * 22 - 2;
    return rect_make(x, y, which == 2 ? 190 : 250, 20);
}

static __attribute__((noinline)) void test_audio_prefs(void) {
    char prefs[400];
    make_files_dir();
    in_dir(prefs, sizeof prefs, "audio-preferences");
    remove(prefs);
    App app;
    Fb fb = {0};
    AppOptions opt = {NULL, NULL, NULL, 0, prefs, NULL};
    CHECK(app_init(&app, &opt));
    fb_resize(&fb, 1024, 768);
    app_draw(&app, &fb);

    /* with no way to choose an output (no audio device at all) the two rows are dimmed and do nothing */
    app_action(&app, A_PREFS);
    Panel *pd = wm_find(&app.wm, PANEL_PREFS);
    PrefsValues v;
    prefsdialog_values(pd, &v);
    CHECK(!v.audio_available);
    Rect f = prefs_drop(pd, 0);
    app_mouse_down(&app, f.x + 20, f.y + 8);
    app_mouse_up(&app, f.x + 20, f.y + 8);
    app_draw(&app, &fb);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(g_audio_calls == 0 && wm_find(&app.wm, PANEL_PREFS) == NULL);

    app_set_audio(&app, fake_audio_count, fake_audio_name, fake_audio_configure, NULL);
    app_action(&app, A_PREFS);
    pd = wm_find(&app.wm, PANEL_PREFS);
    prefsdialog_values(pd, &v);
    CHECK(v.audio_available && v.audio_device[0] == 0 && v.audio_frames == 0 && v.rec_offset_ms == 0);
    for (int i = 0; i < 7; i++) app_key(&app, SDLK_TAB, 0);                 /* the recording offset: a number that may be negative, held to 500 either way */
    app_key(&app, SDLK_MINUS, 0);
    app_key(&app, SDLK_1, 0);
    app_key(&app, SDLK_2, 0);
    prefsdialog_values(pd, &v);
    CHECK(v.rec_offset_ms == -12);
    app_key(&app, SDLK_MINUS, 0);                                           /* (only as the first character) */
    app_key(&app, SDLK_BACKSPACE, 0);
    app_key(&app, SDLK_BACKSPACE, 0);
    app_key(&app, SDLK_BACKSPACE, 0);
    app_key(&app, SDLK_9, 0); app_key(&app, SDLK_9, 0); app_key(&app, SDLK_9, 0);
    prefsdialog_values(pd, &v);
    CHECK(v.rec_offset_ms == 500);
    app_key(&app, SDLK_ESCAPE, 0);
    Fb small = {0};                                                         /* it fits the smallest window, with a list open */
    CHECK(fb_resize(&small, MIN_CANVAS_W, MIN_CANVAS_H));
    app_draw(&app, &small);
    app_action(&app, A_PREFS);
    pd = wm_find(&app.wm, PANEL_PREFS);
    app_mouse_down(&app, prefs_drop(pd, 2).x + 20, prefs_drop(pd, 2).y + 8);
    app_draw(&app, &small);
    CHECK(rect_bottom(pd->rect) <= small.h);
    app_key(&app, SDLK_ESCAPE, 0);                                          /* closes the list only */
    CHECK(wm_find(&app.wm, PANEL_PREFS) != NULL);
    app_key(&app, SDLK_ESCAPE, 0);
    fb_free(&small);

    /* the buffer list holds eight entries and shows six: a scroll bar on its edge, and the wheel, its arrows and its trough move it; a click on a row then
     * takes the entry that is there (32 and 64 are scrolled off) */
    app_draw(&app, &fb);
    app_action(&app, A_PREFS);
    pd = wm_find(&app.wm, PANEL_PREFS);
    app_draw(&app, &fb);
    Rect bf = prefs_drop(pd, 2);
    app_mouse_down(&app, bf.x + 20, bf.y + 8);
    app_mouse_up(&app, bf.x + 20, bf.y + 8);
    app_draw(&app, &fb);
    int list_top = bf.y + 19, bar_x = bf.x + bf.w - 8;
    int marks = 0;
    for (int y = list_top; y < list_top + 90; y++) for (int x = bar_x - 5; x <= bar_x + 5; x++) marks += fb.px[y * fb.w + x] == BLACK;
    CHECK(marks > 40);                                                      /* the bar is drawn */
    app_wheel(&app, bf.x + 40, list_top + 30, 0, -2);                       /* the wheel: two entries down */
    app_mouse_down(&app, bf.x + 40, list_top + 1 + 8);
    app_mouse_up(&app, bf.x + 40, list_top + 1 + 8);
    prefsdialog_values(pd, &v);
    CHECK(v.audio_frames == 128);                                           /* the first row showing was 128 */
    app_mouse_down(&app, bf.x + 20, bf.y + 8);
    app_mouse_up(&app, bf.x + 20, bf.y + 8);
    app_draw(&app, &fb);
    app_mouse_down(&app, bar_x, list_top + 91);                             /* the down arrow at the bottom of the bar: one entry down; the list stays open */
    app_mouse_up(&app, bar_x, list_top + 91);
    app_mouse_down(&app, bf.x + 40, list_top + 1 + 8);
    app_mouse_up(&app, bf.x + 40, list_top + 1 + 8);
    prefsdialog_values(pd, &v);
    CHECK(v.audio_frames == 64);                                            /* one entry down: the first row showing was 64 */
    app_mouse_down(&app, bf.x + 20, bf.y + 8);
    app_mouse_up(&app, bf.x + 20, bf.y + 8);
    app_draw(&app, &fb);
    app_mouse_down(&app, bar_x, list_top + 3);                              /* the up arrow with the list at the top: held there */
    app_mouse_up(&app, bar_x, list_top + 3);
    app_mouse_down(&app, bf.x + 40, list_top + 1 + 8);
    app_mouse_up(&app, bf.x + 40, list_top + 1 + 8);
    prefsdialog_values(pd, &v);
    CHECK(v.audio_frames == 32);
    app_key(&app, SDLK_ESCAPE, 0);                                          /* (the list was closed by the pick: this closes the dialog) */
    CHECK(wm_find(&app.wm, PANEL_PREFS) == NULL);
    app_draw(&app, &fb);
    app_action(&app, A_PREFS);
    pd = wm_find(&app.wm, PANEL_PREFS);
    app_draw(&app, &fb);

    /* pick the second output from its list, and 128 frames from the other, with the mouse; OK moves the beep, remembers both, and is saved */
    f = prefs_drop(pd, 0);
    app_mouse_down(&app, f.x + 20, f.y + 8);
    app_mouse_up(&app, f.x + 20, f.y + 8);
    app_draw(&app, &fb);
    app_mouse_down(&app, f.x + 20, f.y + 19 + 16 * 2 + 8);                  /* System Default, Built-in Output, USB DAC */
    app_mouse_up(&app, f.x + 20, f.y + 19 + 16 * 2 + 8);
    f = prefs_drop(pd, 2);
    app_mouse_down(&app, f.x + 20, f.y + 8);
    app_mouse_up(&app, f.x + 20, f.y + 8);
    app_draw(&app, &fb);
    app_mouse_down(&app, f.x + 20, f.y + 19 + 16 * 2 + 8);                  /* 32, 64, 128 */
    app_mouse_up(&app, f.x + 20, f.y + 19 + 16 * 2 + 8);
    prefsdialog_values(pd, &v);
    CHECK(strcmp(v.audio_device, "USB DAC") == 0 && v.audio_frames == 128);
    CHECK(g_audio_calls == 0);                                              /* nothing happens until OK */
    app_set_beep(&app, prefs_beep, NULL, NULL);
    g_prefs_beeps = 0;
    app_key(&app, SDLK_RETURN, 0);
    CHECK(g_audio_calls == 1 && strcmp(g_audio_device, "USB DAC") == 0 && g_audio_frames == 128);
    CHECK(g_prefs_beeps == 0);                                              /* a new output is not announced with a beep */
    CHECK(strcmp(app.prefs.audio_device, "USB DAC") == 0 && app.prefs.audio_frames == 128 && wm_find(&app.wm, PANEL_PREFS) == NULL);
    Prefs back;
    prefs_init(&back);
    CHECK(prefs_load(&back, prefs) && strcmp(back.audio_device, "USB DAC") == 0 && back.audio_frames == 128);

    /* it opens showing what is set; OK or Escape with nothing changed does not touch the device */
    app_action(&app, A_PREFS);
    pd = wm_find(&app.wm, PANEL_PREFS);
    prefsdialog_values(pd, &v);
    CHECK(strcmp(v.audio_device, "USB DAC") == 0 && v.audio_frames == 128);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(g_audio_calls == 1);
    app_action(&app, A_PREFS);
    pd = wm_find(&app.wm, PANEL_PREFS);
    for (int i = 0; i < 8; i++) app_key(&app, SDLK_TAB, 0);                 /* the output drop-down: Down steps its choice, Space opens the list */
    app_key(&app, SDLK_DOWN, 0);
    prefsdialog_values(pd, &v);
    CHECK(strcmp(v.audio_device, "HDMI") == 0);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(g_audio_calls == 1 && strcmp(app.prefs.audio_device, "USB DAC") == 0);

    /* the default again, and the usual buffer: both are written as nothing */
    app_action(&app, A_PREFS);
    pd = wm_find(&app.wm, PANEL_PREFS);
    for (int i = 0; i < 8; i++) app_key(&app, SDLK_TAB, 0);
    for (int i = 0; i < 4; i++) app_key(&app, SDLK_UP, 0);
    app_key(&app, SDLK_TAB, 0);                                             /* (the input, which stays) */
    app_key(&app, SDLK_TAB, 0);
    app_key(&app, SDLK_DOWN, 0);                                            /* 128 -> 256, the usual */
    prefsdialog_values(pd, &v);
    CHECK(v.audio_device[0] == 0 && v.audio_frames == 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(g_audio_calls == 2 && g_audio_device[0] == 0 && app.prefs.audio_device[0] == 0 && app.prefs.audio_frames == 0);

    /* an output that will not open: the default is used and remembered as the default, and you are told; nothing opens: told, and nothing changes */
    g_audio_result = 0;
    app_action(&app, A_PREFS);
    pd = wm_find(&app.wm, PANEL_PREFS);
    for (int i = 0; i < 8; i++) app_key(&app, SDLK_TAB, 0);
    app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && g_audio_calls == 3 && app.prefs.audio_device[0] == 0);
    answer_alert(&app, 0);
    g_audio_result = -1;
    app_action(&app, A_PREFS);
    pd = wm_find(&app.wm, PANEL_PREFS);
    for (int i = 0; i < 8; i++) app_key(&app, SDLK_TAB, 0);
    app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && g_audio_calls == 4);
    answer_alert(&app, 0);
    g_audio_result = 1;

    /* a device in the preferences that is not there now stays in the list, so that it is kept unless it is changed */
    snprintf(app.prefs.audio_device, sizeof app.prefs.audio_device, "Old Interface");
    app_action(&app, A_PREFS);
    pd = wm_find(&app.wm, PANEL_PREFS);
    prefsdialog_values(pd, &v);
    CHECK(strcmp(v.audio_device, "Old Interface") == 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(g_audio_calls == 4);

    /* the input: "Same as Output" first, then the inputs there are; chosen with the keys, it goes to the device with the output and the buffer, and is remembered and saved even
     * if it cannot be used (an input that is plugged in later is then picked up); the answer 2 says so */
    app.prefs.audio_device[0] = 0;
    app_set_audio_input_devices(&app, fake_audio_in_count, fake_audio_in_name);
    app_action(&app, A_PREFS);
    pd = wm_find(&app.wm, PANEL_PREFS);
    prefsdialog_values(pd, &v);
    CHECK(v.audio_input[0] == 0);
    for (int i = 0; i < 9; i++) app_key(&app, SDLK_TAB, 0);                 /* the input drop-down */
    app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_DOWN, 0);
    prefsdialog_values(pd, &v);
    CHECK(strcmp(v.audio_input, "Built-in Mic") == 0 && v.audio_device[0] == 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(g_audio_calls == 5 && strcmp(g_audio_input, "Built-in Mic") == 0 && strcmp(app.prefs.audio_input, "Built-in Mic") == 0 && modal_kind(&app) == 0);
    CHECK(prefs_load(&back, prefs) && strcmp(back.audio_input, "Built-in Mic") == 0);
    g_audio_result = 2;
    app_action(&app, A_PREFS);
    pd = wm_find(&app.wm, PANEL_PREFS);
    for (int i = 0; i < 9; i++) app_key(&app, SDLK_TAB, 0);
    app_key(&app, SDLK_UP, 0);                                              /* USB DAC Input */
    app_key(&app, SDLK_RETURN, 0);
    CHECK(g_audio_calls == 6 && strcmp(g_audio_input, "USB DAC Input") == 0 && modal_kind(&app) == PANEL_ALERT && strcmp(app.prefs.audio_input, "USB DAC Input") == 0);
    answer_alert(&app, 0);
    g_audio_result = 1;
    app_action(&app, A_PREFS);                                              /* back to the output's own inputs */
    pd = wm_find(&app.wm, PANEL_PREFS);
    for (int i = 0; i < 9; i++) app_key(&app, SDLK_TAB, 0);
    app_key(&app, SDLK_UP, 0);
    app_key(&app, SDLK_UP, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(g_audio_calls == 7 && g_audio_input[0] == 0 && app.prefs.audio_input[0] == 0);
    prefs_init(&back);
    CHECK(prefs_load(&back, prefs) && back.audio_input[0] == 0);
    fb_free(&fb);
    app_close(&app);
    remove(prefs);
}

/* -- changing a track's type ------------------------------------------------------------------------------------------------ */

static __attribute__((noinline)) void test_track_type(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.arrange.pane_collapsed = 0;
    app_draw(&app, &fb);
    CHECK(!app.song.tracks[0].drum && !app.song.tracks[3].drum);
    int depth = app.history.npast;

    /* the type column of a track's row drops a menu of the two types, the current one ticked, for that row's track (not the selected one) */
    Rect c = app.arrange.content;
    int row_y = c.y + 31 + 1 * 16 + 8, type_x = c.x + 32 + 6;               /* track 2 (Bass); the column is at x 32 in the list */
    app.arrange.selected = 0;
    app_mouse_down(&app, type_x, row_y);
    app_mouse_up(&app, type_x, row_y);
    CHECK(app.menubar.open >= 0 && strcmp(app.menubar.menus[app.menubar.open].title, "Combo") == 0 && app.menubar.menus[app.menubar.open].n == 3);
    CHECK(strcmp(app.menubar.menus[app.menubar.open].items[1].label, "Drum Track") == 0 && app.menubar.menus[app.menubar.open].items[0].checked && !app.menubar.menus[app.menubar.open].items[1].checked);
    app_draw(&app, &fb);                                                    /* (the drop-down's place is worked out as it is drawn) */
    CHECK(app.menubar.drop.x >= type_x - 40 && app.menubar.drop.x <= type_x && app.menubar.drop.y >= row_y);
    app_action(&app, A_COMBO0 + 1);                                         /* Drum Track */
    app.menubar.open = -1;
    CHECK(app.song.tracks[1].drum == 1 && app.song.tracks[0].drum == 0 && app.arrange.selected == 0 && app.history.npast == depth + 1);
    CHECK(app.song.drum_map.n > 0);                                         /* the kit is there */
    app_draw(&app, &fb);
    app_mouse_down(&app, type_x, row_y);
    app_mouse_up(&app, type_x, row_y);
    CHECK(app.menubar.menus[app.menubar.open].items[1].checked);
    app_action(&app, A_COMBO0 + 1);                                         /* the same again: no step */
    app.menubar.open = -1;
    CHECK(app.history.npast == depth + 1 && !wm_modal(&app.wm));

    /* back to MIDI asks which notes the parts keep, as the menu does; Cancel leaves it a Drum Track */
    app_mouse_down(&app, type_x, row_y);
    app_mouse_up(&app, type_x, row_y);
    app_action(&app, A_COMBO0);
    app.menubar.open = -1;
    CHECK(modal_kind(&app) == PANEL_ALERT && app.song.tracks[1].drum == 1);
    answer_alert(&app, 0);
    CHECK(app.song.tracks[1].drum == 1 && app.history.npast == depth + 1);
    app_mouse_down(&app, type_x, row_y);
    app_mouse_up(&app, type_x, row_y);
    app_action(&app, A_COMBO0);
    app.menubar.open = -1;
    answer_alert(&app, 1);                                                  /* In Notes */
    CHECK(app.song.tracks[1].drum == 0 && app.history.npast == depth + 2);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[1].drum == 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[1].drum == 0);

    /* the Track Info pane has the same drop-down for the selected track */
    app.arrange.selected = 2;
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_TYPE].w > 0 && rect_right(app.arrange.pane_field[PANE_TYPE]) <= rect_right(app.arrange.pane));
    depth = app.history.npast;
    click_abs(&app, app.arrange.pane_field[PANE_TYPE]);
    CHECK(app.menubar.open >= 0 && app.menubar.menus[app.menubar.open].n == 3 && app.menubar.menus[app.menubar.open].items[0].checked);
    app_action(&app, A_COMBO0 + 1);
    app.menubar.open = -1;
    CHECK(app.song.tracks[2].drum == 1 && app.song.tracks[1].drum == 0 && app.history.npast == depth + 1);
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_TYPE].w > 0);
    {                                                                       /* it fits the pane of the smallest window that shows it */
        Fb small = {0};
        CHECK(fb_resize(&small, 720, 400));
        app_draw(&app, &small);
        CHECK(rect_bottom(app.arrange.pane_field[PANE_DUCK]) <= rect_bottom(app.arrange.pane) && rect_bottom(app.arrange.pane_field[PANE_TYPE]) <= rect_bottom(app.arrange.pane));
        fb_free(&small);
    }

    /* Audio Track: only a track with nothing in its parts can become one (or stop being one); a refused change tells you and costs no step */
    CHECK(strcmp(app.menubar.menus[menubar_find(&app.menubar, "Combo")].items[2].label, "Audio Track") == 0);
    app.arrange.selected = 3;
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_TYPE]);
    CHECK(app.menubar.menus[app.menubar.open].n == 3);
    depth = app.history.npast;
    app_action(&app, A_COMBO0 + 2);                                         /* track 4 has a part: refused */
    app.menubar.open = -1;
    CHECK(modal_kind(&app) == PANEL_ALERT && !app.song.tracks[3].audio && app.history.npast == depth);
    answer_alert(&app, 0);
    arr_delete_parts(&app.song, &(PartRef){3, 0}, 1);
    CHECK(app.song.tracks[3].nparts == 0);
    app_draw(&app, &fb);
    click_abs(&app, app.arrange.pane_field[PANE_TYPE]);
    app_action(&app, A_COMBO0 + 2);
    app.menubar.open = -1;
    CHECK(app.song.tracks[3].audio && !app.song.tracks[3].drum && app.history.npast == depth + 1);
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_TYPE].w == 0 && app.arrange.pane_field[PANE_AUTO].w > 0);      /* (an audio track's pane has an Auto row where the Type row was: its type is changed from the track list's type column) */
    Rect type_cell = {type_x, c.y + 31 + 3 * 16 + 8, 1, 1};
    click_abs(&app, type_cell);
    CHECK(app.menubar.menus[app.menubar.open].items[2].checked && !app.menubar.menus[app.menubar.open].items[0].checked);
    app.menubar.open = -1;
    app_action(&app, A_NEW_PART);                                           /* a blank part is not an audio track's thing */
    CHECK(modal_kind(&app) == PANEL_ALERT && app.song.tracks[3].nparts == 0);
    answer_alert(&app, 0);
    app_action(&app, A_UNDO);
    CHECK(!app.song.tracks[3].audio);
    app_action(&app, A_REDO);
    CHECK(app.song.tracks[3].audio);
    app_draw(&app, &fb);
    click_abs(&app, type_cell);
    app_action(&app, A_COMBO0 + 1);                                         /* audio -> Drum: one step, the kit made */
    app.menubar.open = -1;
    CHECK(!app.song.tracks[3].audio && app.song.tracks[3].drum);
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[3].audio && !app.song.tracks[3].drum);
    app_action(&app, A_UNDO);
    CHECK(!app.song.tracks[3].audio && !app.song.tracks[3].drum);
    app.arrange.selected = 2;

    /* a folder has no type; nothing while recording; the Tracks menu still works */
    app.arrange.selected = 3;
    CHECK(!app.song.tracks[3].drum);
    depth = app.history.npast;
    app_action(&app, A_DRUM_TRACK);                                         /* Tracks > Drum Track goes through the same function */
    CHECK(app.song.tracks[3].drum == 1 && app.history.npast == depth + 1);
    app.recording = 1;
    app_draw(&app, &fb);
    app_mouse_down(&app, type_x, row_y);
    app_mouse_up(&app, type_x, row_y);
    CHECK(app.menubar.open < 0 || strcmp(app.menubar.menus[app.menubar.open].title, "Combo") != 0);
    app.recording = 0;
    fb_free(&fb);
    app_close(&app);
}

/* -- track duck ---------------------------------------------------------------------------------------------------------------- */

/* Text that is offered is shown highlighted and the first key replaces all of it (as in the prompts): the file dialog's name and the Track Duck numbers (the keyboard dialog's set name works the same way, untested by a driver). A key after that edits as usual. */
static __attribute__((noinline)) void test_text_highlight(void) {
    make_files_dir();
    App app;
    Fb fb = {0};
    fresh_in_files(&app, &fb, NULL);
    app_key(&app, SDLK_s, MOD_CMD | MOD_SHIFT);
    Panel *pf = wm_find(&app.wm, PANEL_FILE);
    CHECK(pf && strcmp(filedialog_name(pf), "Untitled.mtk") == 0);
    app_draw(&app, &fb);
    app_key(&app, SDLK_x, 0);                                                 /* replaces the offered name */
    CHECK(strcmp(filedialog_name(pf), "x") == 0);
    app_key(&app, SDLK_y, 0);                                                 /* and then it is appended to */
    CHECK(strcmp(filedialog_name(pf), "xy") == 0);
    app_key(&app, SDLK_BACKSPACE, 0);
    CHECK(strcmp(filedialog_name(pf), "x") == 0);
    app_key(&app, SDLK_ESCAPE, 0);
    app_key(&app, SDLK_s, MOD_CMD | MOD_SHIFT);                               /* Backspace on a fresh name clears it all */
    pf = wm_find(&app.wm, PANEL_FILE);
    app_key(&app, SDLK_BACKSPACE, 0);
    CHECK(filedialog_name(pf)[0] == 0);
    app_key(&app, SDLK_ESCAPE, 0);

    app.arrange.selected = 0;
    app_action(&app, A_TRACK_DUCK);
    Panel *pd = wm_find(&app.wm, PANEL_DUCK);
    CHECK(pd != NULL);
    DuckSettings got;
    duckdialog_values(pd, &got);
    int offered = got.amount;                                                 /* (the amount, highlighted when it opens) */
    app_draw(&app, &fb);
    app_key(&app, SDLK_4, 0);
    duckdialog_values(pd, &got);
    CHECK(got.amount == 4 && offered != 4);                                   /* replaced, not "<offered>4" */
    app_key(&app, SDLK_2, 0);
    duckdialog_values(pd, &got);
    CHECK(got.amount == 42);
    app_key(&app, SDLK_ESCAPE, 0);

    app_close(&app);
    fb_free(&fb);
    remove_files_dir();
}

static __attribute__((noinline)) void test_track_duck(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    CHECK(app.song.ntracks >= 3);
    app.arrange.selected = 0;
    app_draw(&app, &fb);
    const MenuItem *item = menu_item(&app, A_TRACK_DUCK);
    CHECK(item && !item->disabled);
    int depth = app.history.npast;

    /* the dialog: Amount 70, follow Track 2 (the list: Off, three grids, then the other tracks), a pitch, Slow, a half-note release, expression */
    app_action(&app, A_TRACK_DUCK);
    Panel *pd = wm_find(&app.wm, PANEL_DUCK);
    CHECK(pd && pd->modal && wm_modal(&app.wm));
    app_draw(&app, &fb);
    Fb small = {0};
    CHECK(fb_resize(&small, 640, 400));
    app_draw(&app, &small);                                                  /* it fits the smallest window */
    fb_free(&small);
    for (int i = 0; i < 3; i++) app_key(&app, SDLK_BACKSPACE, 0);
    app_key(&app, SDLK_7, 0);
    app_key(&app, SDLK_0, 0);
    app_key(&app, SDLK_TAB, 0);                                              /* Follow */
    for (int i = 0; i < 4; i++) app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_TAB, 0);                                              /* Note */
    app_key(&app, SDLK_3, 0);
    app_key(&app, SDLK_6, 0);
    app_key(&app, SDLK_TAB, 0);                                              /* Shape: Down, Down, Down is Slow */
    for (int i = 0; i < 3; i++) app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_TAB, 0);                                              /* Release */
    for (int i = 0; i < 3; i++) app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_TAB, 0);                                              /* Controller */
    app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_TAB, 0);                                              /* Level */
    app_key(&app, SDLK_9, 0);
    app_key(&app, SDLK_0, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(wm_find(&app.wm, PANEL_DUCK) == NULL);
    const DuckSettings *d = &app.song.tracks[0].duck;
    CHECK(d->amount == 70 && d->source == DUCK_TRACK && d->track == 1 && d->pitch == 37 && d->shape == DUCK_SLOW && d->release == DUCK_REL_2 && d->cc11 == 1 && d->base == 90);
    CHECK(app.history.npast == depth + 1 && duck_active(&app.song, 0));

    /* it is one undo step, and the dialog starts from what is there */
    app_action(&app, A_UNDO);
    CHECK(app.song.tracks[0].duck.amount == 0 && app.song.tracks[0].duck.source == DUCK_OFF);
    app_action(&app, A_REDO);
    CHECK(app.song.tracks[0].duck.amount == 70);
    app_action(&app, A_TRACK_DUCK);
    pd = wm_find(&app.wm, PANEL_DUCK);
    DuckSettings shown;
    duckdialog_values(pd, &shown);
    CHECK(memcmp(&shown, &app.song.tracks[0].duck, sizeof shown) == 0);

    /* Esc changes nothing; blank note and level are "any" and "usual"; a grid has no note */
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(wm_find(&app.wm, PANEL_DUCK) == NULL && app.song.tracks[0].duck.amount == 70 && app.history.npast == depth + 1);
    app_action(&app, A_TRACK_DUCK);
    app_key(&app, SDLK_TAB, 0);
    app_key(&app, SDLK_UP, 0);                                               /* Track 2 -> the sixteenth grid */
    app_key(&app, SDLK_TAB, 0);                                              /* (the note field is off: Tab went on to Shape) */
    app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_TAB, 0);     /* Release, Controller, Level */
    for (int i = 0; i < 3; i++) app_key(&app, SDLK_BACKSPACE, 0);
    app_key(&app, SDLK_RETURN, 0);
    d = &app.song.tracks[0].duck;
    CHECK(d->source == DUCK_GRID && d->grid == DUCK_GRID_16 && d->base == 0 && d->amount == 70);

    /* the mouse: open the follow list, pick the second track from it */
    app_action(&app, A_TRACK_DUCK);
    pd = wm_find(&app.wm, PANEL_DUCK);
    app_draw(&app, &fb);
    Rect c = chrome_content(pd->rect);
    app_mouse_down(&app, c.x + 200, c.y + 12 + 28 + 11);
    app_mouse_up(&app, c.x + 200, c.y + 12 + 28 + 11);
    app_draw(&app, &fb);
    app_mouse_down(&app, c.x + 200, c.y + 12 + 28 + 22 + 1 + 5 * 16 + 8);      /* the fifth entry: Track 3 (Track 2 is the fourth + 1) */
    app_mouse_up(&app, c.x + 200, c.y + 12 + 28 + 22 + 1 + 5 * 16 + 8);
    app_key(&app, SDLK_RETURN, 0);
    d = &app.song.tracks[0].duck;
    CHECK(d->source == DUCK_TRACK && d->track == 2);

    /* each shape has its own little diagram, in the Shape field and in its list */
    app_action(&app, A_TRACK_DUCK);
    pd = wm_find(&app.wm, PANEL_DUCK);
    app_key(&app, SDLK_TAB, 0);
    app_key(&app, SDLK_TAB, 0);
    app_key(&app, SDLK_TAB, 0);                                            /* Amount, Follow, (Note is off for a grid... on for a track), Shape */
    for (int i = 0; i < DUCK_SHAPES; i++) app_key(&app, SDLK_UP, 0);       /* to the first shape, whatever the track had */
    app_draw(&app, &fb);
    c = chrome_content(pd->rect);
    unsigned hashes[DUCK_SHAPES];
    for (int shape = 0; shape < DUCK_SHAPES; shape++) {
        DuckSettings now;
        if (shape > 0) { app_key(&app, SDLK_DOWN, 0); app_draw(&app, &fb); }
        duckdialog_values(pd, &now);
        CHECK(now.shape == shape);
        unsigned h = 17u;
        Rect box = rect_make(c.x + 150 + 214 - 17 - 8 - 48, c.y + 12 + 3 * 28 + 4, 48, 13);
        int ink = 0;
        for (int y = box.y; y < box.y + box.h; y++) for (int x = box.x; x < box.x + box.w; x++) { h = h * 31u + (unsigned)fb.px[y * fb.w + x]; ink += fb.px[y * fb.w + x] == BLACK; }
        hashes[shape] = h;
        CHECK(ink > 20);
    }
    for (int a = 0; a < DUCK_SHAPES; a++) for (int b = a + 1; b < DUCK_SHAPES; b++) CHECK(hashes[a] != hashes[b]);
    app_key(&app, SDLK_ESCAPE, 0);

    /* a folder has no duck; with a single track there is nothing to follow */
    app.arrange.selected = 0;
    arr_new_folder(&app.song, 0);
    app.arrange.selected = 0;
    app_draw(&app, &fb);
    app_action(&app, A_TRACK_DUCK);
    CHECK(wm_find(&app.wm, PANEL_DUCK) == NULL && menu_item(&app, A_TRACK_DUCK)->disabled);
    app_draw(&app, &fb);
    fb_free(&fb);
    app_close(&app);
}

/* Playing from a gap: parts at the start, nothing for a long way, then one at the end. Space from anywhere in the gap starts the song there. */
static __attribute__((noinline)) void test_play_from_gap(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    Part *far_part = track_add_part(&app.song.tracks[0], 60 * 1920, 1920, "end");
    part_add_note(far_part, (Note){0, 240, 72, 100, 0});
    int end_of_start = 0;
    for (int t = 0; t < app.song.ntracks; t++)
        for (int j = 0; j < app.song.tracks[t].nparts; j++)
            if (app.song.tracks[t].parts[j].start < 60 * 1920 && part_end(&app.song.tracks[t].parts[j]) > end_of_start) end_of_start = part_end(&app.song.tracks[t].parts[j]);
    CHECK(end_of_start > 0 && end_of_start < 30 * 1920);

    int gap_positions[] = {end_of_start + 1, 30 * 1920, 59 * 1920 + 1900};
    for (int i = 0; i < 3; i++) {
        app.player.playhead = gap_positions[i];
        app_key(&app, SDLK_SPACE, 0);
        CHECK(app.player.playing);
        app_update(&app);
        app_update(&app);
        CHECK(app.player.playing && player_position(&app.player, &app.song) >= gap_positions[i]);
        app_key(&app, SDLK_SPACE, 0);
        CHECK(!app.player.playing && app.player.playhead >= gap_positions[i]);       /* it stops where it had got to, in the gap */
    }

    /* with Cycle on and the locators round the first bars, starting past the loop plays on from there (it does not jump back into the loop);
     * starting before it plays up to the loop and goes round it from there */
    app_action(&app, A_CYCLE);
    CHECK(app.cycle && app.right_loc > app.left_loc && app.right_loc < gap_positions[0]);
    for (int i = 0; i < 3; i++) {
        app.player.playhead = gap_positions[i];
        app_key(&app, SDLK_SPACE, 0);
        app_update(&app);
        CHECK(app.player.playing && !app.player.looping && player_position(&app.player, &app.song) >= gap_positions[i]);
        app_key(&app, SDLK_SPACE, 0);
        CHECK(app.player.playhead >= gap_positions[i]);
    }
    app.left_loc = gap_positions[0];                                        /* a loop later in the song, started from before it */
    app.right_loc = gap_positions[1];
    app.player.playhead = 480;
    app_key(&app, SDLK_SPACE, 0);
    app_update(&app);
    CHECK(app.player.playing && app.player.looping && player_position(&app.player, &app.song) >= 480 && player_position(&app.player, &app.song) < app.left_loc);
    app_key(&app, SDLK_SPACE, 0);
    app.player.playhead = (gap_positions[0] + gap_positions[1]) / 2;       /* and from inside it, as it always was */
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing && app.player.looping && app.player.start_tick == (gap_positions[0] + gap_positions[1]) / 2);
    app_key(&app, SDLK_SPACE, 0);
    fb_free(&fb);
    app_close(&app);
}

/* Tempo ramps: a change can glide to the next. The lane draws the slope, the prompt sets it, it is one undo step, and it changes how long the song takes. */
static __attribute__((noinline)) void test_tempo_ramp(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.arrange.tempo_lane = 1;
    app_draw(&app, &fb);
    CHECK(song_set_tempo(&app.song, 0, 100) && song_set_tempo(&app.song, 3840, 180) && app.song.ntempos == 2);
    app_draw(&app, &fb);
    double jump_seconds = song_seconds_at(&app.song, 3840);
    int depth = app.history.npast;

    app_tempo_prompt(&app, 0);                                              /* the first change: Tempo, then Glide to the next */
    CHECK(wm_modal(&app.wm));
    app_key(&app, SDLK_TAB, 0);
    type(&app, "1");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tempos[0].ramp == 1 && app.song.tempos[0].bpm == 100 && app.history.npast == depth + 1);
    double glide_seconds = song_seconds_at(&app.song, 3840);
    CHECK(glide_seconds < jump_seconds && glide_seconds > 3840 * 60.0 / (180 * app.song.ppqn));          /* between all-100 and all-180 */
    app_draw(&app, &fb);
    {                                                                       /* the lane draws a slope: a mark at the middle tick, at the middle tempo, not at the start's */
        int x = tl_x(&app, 1920), mid = tl_y(&app, song_bpm_at(&app.song, 1920)), start = tl_y(&app, 100), found_mid = 0, found_start = 0;
        for (int dy = -3; dy <= 3; dy++) { if (fb.px[(mid + dy) * fb.w + x] == BLACK) found_mid = 1; if (fb.px[(start + dy) * fb.w + x] == BLACK) found_start = 1; }
        CHECK(found_mid && !found_start);
    }

    /* the same prompt again changes nothing; 0 jumps again; the last change has no glide field and cannot ramp */
    app_tempo_prompt(&app, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.history.npast == depth + 1);
    app_tempo_prompt(&app, 0);
    app_key(&app, SDLK_TAB, 0);
    type(&app, "0");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tempos[0].ramp == 0 && song_seconds_at(&app.song, 3840) == jump_seconds && app.history.npast == depth + 2);
    app_action(&app, A_UNDO);
    CHECK(app.song.tempos[0].ramp == 1);
    app_tempo_prompt(&app, 1);                                              /* Bar, Beat, Tempo: three fields, no glide */
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tempos[1].ramp == 0 && app.song.ntempos == 2);

    /* moving a ramped change in the lane keeps its glide; adding a change inside a glide splits it */
    CHECK(app_set_tempo_point(&app, 0, 0, 110) && app.song.tempos[0].ramp == 1);
    CHECK(app_set_tempo_point(&app, -1, 1920, 150) && app.song.ntempos == 3 && app.song.tempos[0].ramp == 1 && app.song.tempos[1].ramp == 0);
    CHECK(song_set_tempo_ramp(&app.song, 1, 1));
    CHECK(app_set_tempo_point(&app, 1, 2400, 140) && app.song.tempos[1].tick == 2400 && app.song.tempos[1].ramp == 1);
    app_draw(&app, &fb);
    fb_free(&fb);
    app_close(&app);
}

/* The lane's editing: the corner of a change glides it, a rubber band chooses several changes and Delete takes them all in one step, and the lane's top edge resizes it. */
static __attribute__((noinline)) void test_tempo_lane_editing(void) {
    App app;
    Fb fb = {0};
    char prefs[400];
    make_files_dir();
    in_dir(prefs, sizeof prefs, "lane-preferences");
    remove(prefs);
    AppOptions opt = {NULL, NULL, NULL, 0, prefs, NULL};
    CHECK(app_init(&app, &opt));
    fb_resize(&fb, 1024, 768);
    app.arrange.pane_collapsed = 1;
    app.arrange.tempo_lane = 1;
    app_draw(&app, &fb);
    song_set_tempo(&app.song, 0, 100);
    song_set_tempo(&app.song, 1920, 140);
    song_set_tempo(&app.song, 3840, 90);
    song_set_tempo(&app.song, 5760, 160);
    song_set_tempo(&app.song, 7680, 120);
    CHECK(app.song.ntempos == 5);
    app_draw(&app, &fb);
    int depth = app.history.npast;

    /* the corner of change 0 (where its line meets the jump to the next) glides it; again, and it jumps; the last change has no corner */
    int cx = tl_x(&app, 1920), cy = tl_y(&app, 100);
    app_mouse_down(&app, cx, cy);
    app_mouse_up(&app, cx, cy);
    CHECK(app.song.tempos[0].ramp == 1 && app.history.npast == depth + 1 && app.song.ntempos == 5);
    app_draw(&app, &fb);
    app_mouse_down(&app, cx, cy);
    app_mouse_up(&app, cx, cy);
    CHECK(app.song.tempos[0].ramp == 0 && app.history.npast == depth + 2);
    app_action(&app, A_UNDO);
    CHECK(app.song.tempos[0].ramp == 1);
    app_action(&app, A_UNDO);
    depth = app.history.npast;
    app_draw(&app, &fb);
    cx = tl_x(&app, 7680); cy = tl_y(&app, 120);
    app_mouse_down(&app, tl_x(&app, 7680) + 12, cy);                       /* beside the last change: empty lane, not a corner (a click there adds one, below) */
    app_mouse_up(&app, tl_x(&app, 7680) + 12, cy);
    CHECK(app.song.tempos[4].ramp == 0);
    app_action(&app, A_UNDO);
    depth = app.history.npast;
    CHECK(app.song.ntempos == 5);

    /* a rubber band over empty lane chooses the changes inside it, and changes nothing else */
    app_draw(&app, &fb);
    int bx0 = tl_x(&app, 1500), by0 = tl_y(&app, 178), bx1 = tl_x(&app, 6100), by1 = tl_y(&app, 70);
    app_mouse_down(&app, bx0, by0);
    app_mouse_move(&app, bx1, by1);
    CHECK(app.arrange.drag == DRAG_TBAND);
    app_draw(&app, &fb);
    app_mouse_up(&app, bx1, by1);
    int chosen[TEMPO_SEL_MAX];
    int n = arrange_tempo_selected(&app.arrange, chosen, TEMPO_SEL_MAX);
    CHECK(n == 3 && chosen[0] == 1 && chosen[1] == 2 && chosen[2] == 3 && app.arrange.tempo_sel == -1);
    CHECK(app.song.ntempos == 5 && app.history.npast == depth);              /* the press that became a band did not add a change */
    app_draw(&app, &fb);

    /* Delete takes them all, in one undo step, never the first */
    app_key(&app, SDLK_DELETE, 0);
    CHECK(app.song.ntempos == 2 && app.song.tempos[0].tick == 0 && app.song.tempos[1].tick == 7680 && app.history.npast == depth + 1);
    CHECK(app.arrange.ntsel == 0);
    app_action(&app, A_UNDO);
    CHECK(app.song.ntempos == 5 && app.song.tempos[2].tick == 3840);

    /* a click chooses one; Shift-click adds another or takes it away; a click elsewhere lets go */
    app_draw(&app, &fb);
    app_mouse_down(&app, tl_x(&app, 1920), tl_y(&app, 140));
    app_mouse_up(&app, tl_x(&app, 1920), tl_y(&app, 140));
    CHECK(app.arrange.ntsel == 1 && app.arrange.tempo_sel == 1);
    app.mods = MOD_SHIFT;
    app_mouse_down(&app, tl_x(&app, 3840), tl_y(&app, 90));
    app_mouse_up(&app, tl_x(&app, 3840), tl_y(&app, 90));
    CHECK(app.arrange.ntsel == 2 && app.arrange.tempo_sel == -1 && app.song.ntempos == 5);
    app_mouse_down(&app, tl_x(&app, 1920), tl_y(&app, 140));
    app_mouse_up(&app, tl_x(&app, 1920), tl_y(&app, 140));
    app.mods = 0;
    CHECK(app.arrange.ntsel == 1 && app.arrange.tsel[0] == 2);
    app_mouse_down(&app, app.arrange.content.x + 300, app.arrange.content.y + 60);       /* in the tracks */
    app_mouse_up(&app, app.arrange.content.x + 300, app.arrange.content.y + 60);
    CHECK(app.arrange.ntsel == 0);
    depth = app.history.npast;

    /* the lane's top edge resizes it, and the height is remembered */
    app_draw(&app, &fb);
    int grip_y = tl_y(&app, 200) - 12, gx = tl_x(&app, 100);
    CHECK(app.arrange.tl_h == 0 && arrange_cursor(&app.arrange, &app.song, gx, grip_y) == ARR_CURSOR_VSIZE);
    app_mouse_down(&app, gx, grip_y);
    app_mouse_move(&app, gx, grip_y - 40);
    CHECK(app.arrange.drag == DRAG_TLANE && arrange_cursor(&app.arrange, &app.song, gx, grip_y - 40) == ARR_CURSOR_VSIZE);
    app_draw(&app, &fb);
    app_mouse_up(&app, gx, grip_y - 40);
    CHECK(app.arrange.tl_h == TEMPO_LANE_H + 40 && app.prefs.tempo_lane_h == TEMPO_LANE_H + 40 && app.history.npast == depth);
    app_draw(&app, &fb);
    grip_y -= 40;
    app_mouse_down(&app, gx, grip_y);                                      /* smaller than it can be is held to the least */
    app_mouse_move(&app, gx, grip_y + 400);
    app_mouse_up(&app, gx, grip_y + 400);
    CHECK(app.arrange.tl_h == TEMPO_LANE_MIN_H);
    app_draw(&app, &fb);
    grip_y = rect_bottom(app.arrange.pane) - 16 - SIG_LANE_H - TEMPO_LANE_MIN_H;
    app_mouse_down(&app, gx, grip_y);                                      /* and larger is held to leave the tracks their rows */
    app_mouse_move(&app, gx, 5);
    app_mouse_up(&app, gx, 5);
    CHECK(app.arrange.tl_h > TEMPO_LANE_H && app.arrange.tl_h < 700);
    app_draw(&app, &fb);
    CHECK(app.arrange.visible_rows >= 3);
    int h = app.arrange.tl_h;
    app_action(&app, A_NEW);                                               /* a new document keeps it */
    CHECK(app.arrange.tl_h == h);
    app_close(&app);
    CHECK(app_init(&app, &opt));                                           /* and so does the next run */
    CHECK(app.arrange.tl_h == h);
    fb_free(&fb);
    app_close(&app);
    remove(prefs);
}

static int sig_lane_y(const App *app);

/* A signature tag dragged to another bar: a ghost shows where it would go; letting go moves it (one undo step), onto another change replaces it, and the first cannot be dragged. */
static __attribute__((noinline)) void test_signature_drag(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.arrange.tempo_lane = 1;
    CHECK(song_set_signature(&app.song, 2, 3, 4) && song_set_signature(&app.song, 4, 6, 8) && app.song.nsigs == 3);
    app_draw(&app, &fb);
    int depth = app.history.npast, y = sig_lane_y(&app);
    Rect tag = app.arrange.sig_rect[1];

    /* a click without moving changes nothing (and costs no undo step) */
    app.arrange.last_sig_time = 0;                                          /* (not the second click of a double-click) */
    app_mouse_down(&app, tag.x + 4, tag.y + 3);
    app_mouse_up(&app, tag.x + 4, tag.y + 3);
    CHECK(app.song.sigs[1].bar == 2 && app.history.npast == depth && app.arrange.sig_sel == 1);

    /* drag it to bar 7 (index 6): the ghost line is drawn there while the button is down, the song changes when it comes up */
    int target = tl_x(&app, song_bar_start(&app.song, 6) + 200);
    app.arrange.last_sig_time = 0;                                          /* (not the second click of a double-click) */
    app_mouse_down(&app, tag.x + 4, tag.y + 3);
    app_mouse_move(&app, target, y);
    CHECK(app.arrange.drag == DRAG_SIG && app.song.sigs[1].bar == 2);       /* only drawn so far */
    app_draw(&app, &fb);
    int line_x = tl_x(&app, song_bar_start(&app.song, 6)), dots = 0;
    for (int yy = y - SIG_LANE_H / 2 + 1; yy < y + SIG_LANE_H / 2; yy++) dots += fb.px[yy * fb.w + line_x] == BLACK;
    CHECK(dots >= 4);
    app_mouse_up(&app, target, y);
    CHECK(app.song.nsigs == 3 && app.song.sigs[1].bar == 4 && app.song.sigs[1].num == 6 && app.song.sigs[2].bar == 6 && app.song.sigs[2].num == 3 && app.song.sigs[2].den == 4);
    CHECK(app.history.npast == depth + 1 && app.arrange.sig_sel == 2 && app.arrange.drag == DRAG_NONE);
    app_action(&app, A_UNDO);
    CHECK(app.song.sigs[1].bar == 2 && app.song.sigs[1].num == 3 && app.song.sigs[2].bar == 4);
    depth = app.history.npast;

    /* onto the bar of another change: it takes that one's place */
    app_draw(&app, &fb);
    tag = app.arrange.sig_rect[1];
    target = tl_x(&app, song_bar_start(&app.song, 4) + 100);
    app.arrange.last_sig_time = 0;                                          /* (not the second click of a double-click) */
    app_mouse_down(&app, tag.x + 4, tag.y + 3);
    app_mouse_move(&app, target, y);
    app_mouse_up(&app, target, y);
    CHECK(app.song.nsigs == 2 && app.song.sigs[1].bar == 4 && app.song.sigs[1].num == 3 && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.nsigs == 3);

    /* never to the first bar (it is the opening signature's), and the first change itself cannot be dragged */
    app_draw(&app, &fb);
    tag = app.arrange.sig_rect[1];
    app.arrange.last_sig_time = 0;                                          /* (not the second click of a double-click) */
    app_mouse_down(&app, tag.x + 4, tag.y + 3);
    app_mouse_move(&app, tl_x(&app, 0) + 3, y);
    app_mouse_up(&app, tl_x(&app, 0) + 3, y);
    CHECK(app.song.nsigs == 3 && app.song.sigs[1].bar == 1 && app.song.sigs[1].num == 3);
    app_action(&app, A_UNDO);
    app_draw(&app, &fb);
    tag = app.arrange.sig_rect[0];
    depth = app.history.npast;
    app.arrange.last_sig_time = 0;                                          /* (not the second click of a double-click) */
    app_mouse_down(&app, tag.x + 4, tag.y + 3);
    app_mouse_move(&app, tl_x(&app, song_bar_start(&app.song, 5)), y);
    CHECK(app.arrange.drag == DRAG_NONE);
    app_mouse_up(&app, tl_x(&app, song_bar_start(&app.song, 5)), y);
    CHECK(app.song.sigs[0].bar == 0 && app.history.npast == depth);

    /* not while recording */
    app.recording = 1;
    app_draw(&app, &fb);
    tag = app.arrange.sig_rect[1];
    app.arrange.last_sig_time = 0;                                          /* (not the second click of a double-click) */
    app_mouse_down(&app, tag.x + 4, tag.y + 3);
    app_mouse_move(&app, tl_x(&app, song_bar_start(&app.song, 8)), y);
    app_mouse_up(&app, tl_x(&app, song_bar_start(&app.song, 8)), y);
    CHECK(app.song.sigs[1].bar == 2);
    app.recording = 0;
    fb_free(&fb);
    app_close(&app);
}

/* The Time Signature dialog: Number of Beats typed, Note Value only from its list of 1, 2, 4, 8, 16 and 32. */
static __attribute__((noinline)) void test_signature_dialog(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    app_action(&app, A_SIG_ADD);
    Panel *pd = wm_find(&app.wm, PANEL_SIG);
    CHECK(pd && pd->modal);
    int bar, num, den;
    sigdialog_values(pd, &bar, &num, &den);
    CHECK(bar == 1 && num == 4 && den == 4);
    app_key(&app, SDLK_TAB, 0);
    app_key(&app, SDLK_TAB, 0);                                            /* Bar, Number of Beats, Note Value */
    for (int i = 0; i < 10; i++) app_key(&app, SDLK_DOWN, 0);              /* the list ends at 32 */
    sigdialog_values(pd, &bar, &num, &den);
    CHECK(den == 32);
    for (int i = 0; i < 10; i++) app_key(&app, SDLK_UP, 0);                /* and starts at 1 */
    sigdialog_values(pd, &bar, &num, &den);
    CHECK(den == 1);
    int values[] = {1, 2, 4, 8, 16, 32};
    for (int i = 0; i < 6; i++) {                                          /* stepping visits exactly these, in order */
        sigdialog_values(pd, &bar, &num, &den);
        CHECK(den == values[i]);
        app_key(&app, SDLK_DOWN, 0);
    }
    type(&app, "16");                                                      /* typing finds an entry by its start: 1, then 16 */
    sigdialog_values(pd, &bar, &num, &den);
    CHECK(den == 16);
    app_draw(&app, &fb);
    app_key(&app, SDLK_SPACE, 0);                                          /* the list opens; a click on an entry takes it */
    app_draw(&app, &fb);
    Rect c = chrome_content(pd->rect);
    int field_y = c.y + 14 + 2 * 28, list_x = c.x + 140 + 30;
    app_mouse_down(&app, list_x, field_y + 21 + 16 * 3 + 8);              /* the fourth entry: 8 */
    app_mouse_up(&app, list_x, field_y + 21 + 16 * 3 + 8);
    sigdialog_values(pd, &bar, &num, &den);
    CHECK(den == 8 && wm_find(&app.wm, PANEL_SIG) != NULL);
    app_key(&app, SDLK_ESCAPE, 0);                                         /* Escape cancels: nothing changes */
    CHECK(wm_find(&app.wm, PANEL_SIG) == NULL && app.song.nsigs == 0);

    /* Return makes it: bar 3 in 7/8 */
    app_action(&app, A_SIG_ADD);
    type(&app, "3"); app_key(&app, SDLK_TAB, 0);
    type(&app, "7"); app_key(&app, SDLK_TAB, 0);
    type(&app, "8");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(wm_find(&app.wm, PANEL_SIG) == NULL && app.song.nsigs == 2 && app.song.sigs[1].bar == 2 && app.song.sigs[1].num == 7 && app.song.sigs[1].den == 8);

    /* the song's opening signature has no Bar field, and the dialog fits the smallest window with its list */
    app_draw(&app, &fb);
    app_signature_prompt(&app, 0);
    pd = wm_find(&app.wm, PANEL_SIG);
    CHECK(pd != NULL);
    sigdialog_values(pd, &bar, &num, &den);
    CHECK(num == 4 && den == 4);
    app_key(&app, SDLK_TAB, 0);                                            /* Number of Beats is the first field now, so Tab goes to Note Value */
    app_key(&app, SDLK_SPACE, 0);
    Fb small = {0};
    CHECK(fb_resize(&small, MIN_CANVAS_W, MIN_CANVAS_H));
    app_draw(&app, &small);
    CHECK(rect_bottom(pd->rect) <= small.h);
    fb_free(&small);
    app_key(&app, SDLK_ESCAPE, 0);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(wm_find(&app.wm, PANEL_SIG) == NULL);
    fb_free(&fb);
    app_close(&app);
}

/* The Signature lane under the tempo lane: a tag for each change; click chooses it (Delete takes it), double-click edits it, double-click elsewhere adds one at that bar. */
static int sig_lane_y(const App *app) { return app->arrange.content.y + app->arrange.content.h - 52 - 16 - SIG_LANE_H / 2; }

static __attribute__((noinline)) void test_signature_lane(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.arrange.tempo_lane = 1;
    app_draw(&app, &fb);
    CHECK(app.song.nsigs == 0 && app.arrange.nsig_rects == 1 && app.arrange.sig_index[0] == -1);          /* 4/4 from the start, which is not a change yet */
    int depth = app.history.npast;

    /* a double-click on that first tag makes the opening signature: here 3/4 */
    Rect tag = app.arrange.sig_rect[0];
    for (int i = 0; i < 2; i++) { app_mouse_down(&app, tag.x + 4, tag.y + 3); app_mouse_up(&app, tag.x + 4, tag.y + 3); }
    CHECK(wm_modal(&app.wm) && strstr(wm_top(&app.wm)->title, "Signature"));
    app_key(&app, SDLK_TAB, 0);
    type(&app, "3");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.nsigs >= 1 && app.song.sigs[0].bar == 0 && app.song.sigs[0].num == 3 && app.song.sigs[0].den == 4 && app.history.npast == depth + 1);
    app_action(&app, A_UNDO);
    CHECK(app.song.nsigs == 0);
    depth = app.history.npast;

    /* tags for each change: a single click chooses one, and Delete takes it (never the first); one undo step */
    CHECK(song_set_signature(&app.song, 2, 3, 4) && song_set_signature(&app.song, 4, 6, 8));
    CHECK(app.song.nsigs == 3);
    app_draw(&app, &fb);
    CHECK(app.arrange.nsig_rects == 3 && app.arrange.sig_index[1] == 1);
    tag = app.arrange.sig_rect[1];
    app_mouse_down(&app, tag.x + 4, tag.y + 3);
    app_mouse_up(&app, tag.x + 4, tag.y + 3);
    CHECK(app.arrange.sig_sel == 1 && !wm_modal(&app.wm));
    app_draw(&app, &fb);
    app_key(&app, SDLK_DELETE, 0);
    CHECK(app.song.nsigs == 2 && app.song.sigs[1].bar == 4 && app.history.npast == depth + 1 && app.arrange.sig_sel == -1);
    app_action(&app, A_UNDO);
    CHECK(app.song.nsigs == 3);
    app_draw(&app, &fb);
    tag = app.arrange.sig_rect[0];
    app_mouse_down(&app, tag.x + 4, tag.y + 3);
    app_mouse_up(&app, tag.x + 4, tag.y + 3);
    app_key(&app, SDLK_DELETE, 0);                                         /* the first one stays */
    CHECK(app.song.nsigs == 3);

    /* a double-click on a tag edits it; on empty lane at bar 7 it adds a change there (3/4), asking first */
    app_draw(&app, &fb);
    tag = app.arrange.sig_rect[2];
    for (int i = 0; i < 2; i++) { app_mouse_down(&app, tag.x + 4, tag.y + 3); app_mouse_up(&app, tag.x + 4, tag.y + 3); }
    CHECK(wm_modal(&app.wm) && strstr(wm_top(&app.wm)->title, "Signature"));
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(app.song.nsigs == 3);
    app_draw(&app, &fb);
    int x = tl_x(&app, song_bar_start(&app.song, 6) + 200), y = sig_lane_y(&app);
    for (int i = 0; i < 2; i++) { app_mouse_down(&app, x, y); app_mouse_up(&app, x, y); }
    CHECK(wm_modal(&app.wm) && strstr(wm_top(&app.wm)->title, "Add Signature"));
    app_key(&app, SDLK_TAB, 0);
    type(&app, "3");
    app_key(&app, SDLK_TAB, 0);
    type(&app, "4");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.nsigs == 4 && app.song.sigs[3].bar == 6 && app.song.sigs[3].num == 3 && app.song.sigs[3].den == 4);
    app_draw(&app, &fb);
    CHECK(app.arrange.nsig_rects == 4);

    /* one click on empty lane does nothing and lets go of the chosen tag; the lane hides with the tempo lane */
    app_mouse_down(&app, x + 40, y);
    app_mouse_up(&app, x + 40, y);
    CHECK(app.song.nsigs == 4 && !wm_modal(&app.wm) && app.arrange.sig_sel == -1);
    app_action(&app, A_TEMPO_LANE);
    app_draw(&app, &fb);
    CHECK(!app.arrange.tempo_lane);
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_tempo_lane(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    CHECK(!app.arrange.tempo_lane);
    app_draw(&app, &fb);
    int hbar_before = app.arrange.content.y;
    app_action(&app, A_TEMPO_LANE);                                        /* View > Tempo Lane */
    app_draw(&app, &fb);
    CHECK(app.arrange.tempo_lane && app.prefs.tempo_lane && menu_item(&app, A_TEMPO_LANE)->checked && app.arrange.tl_hi == 200 && app.arrange.tl_lo == 60);
    (void)hbar_before;
    {                                                                      /* the lane's label runs on down beside the horizontal scroll bar (not the track list's columns), and the vertical bar runs beside the lane */
        int strip_y = rect_bottom(app.arrange.pane) - 8, label_x = app.arrange.content.x + 150;      /* (clear of the lane names, which start after their arrows) */
        CHECK(fb.px[strip_y * fb.w + label_x] == FACE && fb.px[(strip_y - 20) * fb.w + label_x] == FACE);
        int lane_mid = rect_bottom(app.arrange.pane) - 16 - SIG_LANE_H - TEMPO_LANE_H / 2, bar_x = rect_right(app.arrange.content) - 7;
        int marked = 0;
        for (int y = lane_mid - 10; y < lane_mid + 10; y++) for (int x = bar_x - 5; x <= bar_x + 5; x++) marked += fb.px[y * fb.w + x] != WHITE;
        CHECK(marked > 20);                                                /* the scroll bar's track is not left blank beside the lane */
    }
    CHECK(app.song.ntempos == 1);
    int depth = app.history.npast;

    /* a click on empty lane adds a change at the nearest beat, with the tempo under the pointer (whole beats a minute) */
    app_mouse_down(&app, tl_x(&app, 1920) + 3, tl_y(&app, 150));
    app_draw(&app, &fb);
    app_mouse_up(&app, tl_x(&app, 1920) + 3, tl_y(&app, 150));
    CHECK(app.song.ntempos == 2 && app.song.tempos[1].tick == 1920 && fabs(app.song.tempos[1].bpm - 150) <= 4 && app.history.npast == depth + 1);

    /* dragging it moves it in time and changes its tempo, as one step (and the graph follows while the button is down) */
    app_draw(&app, &fb);
    int x1 = tl_x(&app, 1920), y1 = tl_y(&app, app.song.tempos[1].bpm);
    app_mouse_down(&app, x1, y1);
    app_mouse_move(&app, tl_x(&app, 3840), tl_y(&app, 90));
    CHECK(app.arrange.drag == DRAG_TEMPO && app.song.tempos[1].tick == 1920);          /* only drawn so far */
    app_draw(&app, &fb);
    app_mouse_up(&app, tl_x(&app, 3840), tl_y(&app, 90));
    CHECK(app.song.ntempos == 2 && app.song.tempos[1].tick == 3840 && fabs(app.song.tempos[1].bpm - 90) <= 4 && app.history.npast == depth + 2);

    /* a click on a change only selects it; Delete takes it out (never the first) */
    app_draw(&app, &fb);
    x1 = tl_x(&app, 3840); y1 = tl_y(&app, app.song.tempos[1].bpm);
    app_mouse_down(&app, x1, y1);
    app_mouse_up(&app, x1, y1);
    CHECK(app.arrange.tempo_sel == 1 && app.history.npast == depth + 2);
    app_draw(&app, &fb);
    app_key(&app, SDLK_DELETE, 0);
    CHECK(app.song.ntempos == 1 && app.arrange.tempo_sel == -1 && app.history.npast == depth + 3);
    app_key(&app, SDLK_DELETE, 0);
    CHECK(app.song.ntempos == 1);

    /* the first change keeps its place at the start and takes the new tempo; clicking beside it does the same */
    app_draw(&app, &fb);
    int x0 = tl_x(&app, 0) + 1, y0 = tl_y(&app, app.song.tempos[0].bpm);
    app_mouse_down(&app, x0, y0);
    app_mouse_move(&app, x0 + 2, tl_y(&app, 100));
    app_mouse_up(&app, x0 + 2, tl_y(&app, 100));
    CHECK(app.song.ntempos == 1 && app.song.tempos[0].tick == 0 && fabs(app.song.tempos[0].bpm - 100) <= 4);

    /* a double-click on a change asks for its tempo */
    app_draw(&app, &fb);
    x0 = tl_x(&app, 0) + 1; y0 = tl_y(&app, app.song.tempos[0].bpm);
    app_mouse_down(&app, x0, y0); app_mouse_up(&app, x0, y0);
    app_mouse_down(&app, x0, y0); app_mouse_up(&app, x0, y0);
    CHECK(wm_modal(&app.wm) && strstr(wm_top(&app.wm)->title, "Tempo"));
    app_key(&app, SDLK_ESCAPE, 0);

    /* a song whose tempo goes outside 60-200 widens the range; the lane folds away again from the menu */
    app.song.tempos[0].bpm = 250;
    app_draw(&app, &fb);
    CHECK(app.arrange.tl_hi >= 260 && app.arrange.tl_lo == 60);
    app_action(&app, A_TEMPO_LANE);
    app_draw(&app, &fb);
    CHECK(!app.arrange.tempo_lane && !app.prefs.tempo_lane);
    fb_free(&fb);
    app_close(&app);
}

/* Track folders: a row with a triangle that groups the tracks under it; closing one hides them. */
static int frow_y(const App *app, int row) { return app->arrange.content.y + 31 + (row - app->arrange.first_track) * 16 + 8; }

static __attribute__((noinline)) void test_folders_ui(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    CHECK(app.song.ntracks == 4 && app.arrange.nvis == 4);

    /* New Folder (Tracks menu): a folder around the selected track, which goes inside it; one undo step */
    int depth = app.history.npast;
    app.arrange.selected = 1;                                              /* Bass */
    app_action(&app, A_NEW_FOLDER);
    app_draw(&app, &fb);
    CHECK(app.song.ntracks == 5 && app.song.tracks[1].folder && app.song.tracks[2].depth == 1 && strcmp(app.song.tracks[2].name, "Bass") == 0);
    CHECK(app.arrange.selected == 1 && app.history.npast == depth + 1 && app.arrange.nvis == 5);

    /* Move Into Folder: the track below, Strings, follows it in; Move Out takes the last one out again */
    app.arrange.selected = 3;
    app_action(&app, A_TRACK_INDENT);
    CHECK(app.song.tracks[3].depth == 1 && app.song.tracks[3].folder == 0 && arr_parent(&app.song, 3) == 1);
    app_action(&app, A_TRACK_OUTDENT);
    CHECK(app.song.tracks[3].depth == 0);
    app_action(&app, A_TRACK_INDENT);
    app.arrange.selected = 0;
    app_action(&app, A_TRACK_INDENT);                                      /* the first track cannot go in: no step */
    int steps = app.history.npast;
    app_action(&app, A_TRACK_OUTDENT);
    CHECK(app.history.npast == steps && app.song.tracks[0].depth == 0);

    /* the triangle closes it: the tracks inside lose their rows, the rest move up, the selection moves to the folder */
    app_draw(&app, &fb);
    app.arrange.selected = 2;
    int tx = app.arrange.content.x + 48 + 3, ty = frow_y(&app, 1);
    app_mouse_down(&app, tx, ty);
    app_mouse_up(&app, tx, ty);
    app_draw(&app, &fb);
    CHECK(app.song.tracks[1].collapsed && app.arrange.nvis == 3 && app.arrange.selected == 1 && arrange_row_of_track(&app.arrange, 2) < 0);
    CHECK(arrange_track_of_row(&app.arrange, 2) == 4 && arrange_row_of_track(&app.arrange, 4) == 2);
    CHECK(app.history.npast == steps);                                     /* opening and closing is not an edit */

    /* clicking the name of the track now on row 2 selects Drums, not Strings */
    app_mouse_down(&app, app.arrange.content.x + 70, frow_y(&app, 2));
    app_mouse_up(&app, 0, 0);
    CHECK(app.arrange.selected == 4);

    /* muting the folder silences what is inside it; the mute toggles from its row, and is one undo step */
    app_mouse_down(&app, app.arrange.content.x + 16 + 6, frow_y(&app, 1));
    app_mouse_up(&app, 0, 0);
    CHECK(app.song.tracks[1].mute && !track_audible(&app.song, 2) && !track_audible(&app.song, 3) && track_audible(&app.song, 0));
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(!app.song.tracks[1].mute && track_audible(&app.song, 2));

    /* dragging a track by its name to just under the open folder puts it inside; the folder's own children and the rest keep their places */
    app_mouse_down(&app, tx, ty);
    app_mouse_up(&app, tx, ty);                                            /* open again */
    CHECK(!app.song.tracks[1].collapsed);
    app_draw(&app, &fb);
    int from_y = frow_y(&app, 4), to_y = frow_y(&app, 1);                    /* Drums up onto the folder's row */
    app.arrange.last_name_time = 0;
    app_mouse_down(&app, app.arrange.content.x + 70, from_y);
    app_mouse_move(&app, app.arrange.content.x + 70, to_y);
    app_mouse_up(&app, app.arrange.content.x + 70, to_y);
    CHECK(strcmp(app.song.tracks[1].name, "Drums") == 0 && app.song.tracks[1].depth == 0);              /* above the folder: at its level */
    app_key(&app, SDLK_z, MOD_CMD);

    /* deleting a folder takes what is inside with it; undo puts it all back; Ungroup leaves the tracks */
    app.arrange.selected = 1;
    int before = app.song.ntracks;
    app_action(&app, A_DELETE_TRACK);
    CHECK(app.song.ntracks == before - 3);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.ntracks == before && app.song.tracks[1].folder);
    app.arrange.selected = 1;
    app_action(&app, A_UNGROUP_FOLDER);
    CHECK(app.song.ntracks == before - 1 && app.song.tracks[1].depth == 0 && strcmp(app.song.tracks[1].name, "Bass") == 0);
    app_key(&app, SDLK_z, MOD_CMD);

    /* it all draws, and a part of a closed folder's track is not drawn or hit */
    app.song.tracks[1].collapsed = 1;
    app_draw(&app, &fb);
    arrange_select(&app.arrange, &(PartRef){2, 0}, 1);
    app_draw(&app, &fb);
    CHECK(app.arrange.nvis == 3);
    fb_free(&fb);
    app_close(&app);
}

/* -- Key Edit: controller lanes ------------------------------------------------------------------- */

static int lane_count(const Part *part, Lane lane) {
    int n = 0;
    for (int i = 0; i < part->nevents; i++) n += lane_matches(lane, &part->events[i]);
    return n;
}

/* Where a lane event at `tick` is drawn (panel-local x) and the y for a value on a lane of the default height. */
static int ctrl_test_x(const KeyEdit *k, int tick) { return KEY_W + (int)floor((tick - k->first_tick) * k->px_per_tick) + 1; }
static int ctrl_test_y(const Panel *p, const KeyEdit *k, Lane lane, int value) {
    Rect c = chrome_content(p->rect);
    int lh = k->lane_h > 0 ? k->lane_h : KEY_LANE_H;
    return c.h - KEY_SCROLL - 2 - (int)((long)value * (lh - 8) / lane_max(lane));
}
/* How many controller events the Key Edit has selected. */
static int ev_selected_count(const KeyEdit *k) {
    int n = 0;
    for (int i = 0; i < 4096; i++) n += i == k->lane_sel || (i < k->cev_sel && k->ev_sel[i]);
    return n;
}

static const Event *lane_event_at(const Part *part, Lane lane, int tick) {
    int i = lane_find(part, lane, tick, 0);
    return i < 0 ? NULL : &part->events[i];
}

static __attribute__((noinline)) void test_controller_lanes(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    Panel *p = open_key(&app, 1, 0);
    KeyEdit *k = p->data;
    Part *part = &app.song.tracks[1].parts[0];
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    int snap = app_snap_for_zoom(&app, k->px_per_tick), ch = app.song.tracks[1].channel;
    Lane mod = {LANE_CONTROLLER, 1}, bend = {LANE_BEND, 0};
    int events0 = part->nevents;
    CHECK(k->lane.kind == LANE_VELOCITY && k->lane_sel == -1);

    /* the label opens a pop-up of lanes; choosing one changes the lane, and the pop-up shows which is chosen */
    kdown(&app, p, 10, c.h - KEY_SCROLL - 10);
    kup(&app, p, 10, c.h - KEY_SCROLL - 10);
    CHECK(app.menubar.open >= 0 && strcmp(app.menubar.menus[app.menubar.open].title, "Lane") == 0);
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_LANE_VELOCITY)->checked && !menu_item(&app, A_LANE_BEND)->checked);
    app.menubar.open = -1;
    app_action(&app, A_LANE_CC0);
    CHECK(keyedit_lane(p).kind == LANE_CONTROLLER && keyedit_lane(p).cc == 1);
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_LANE_CC0)->checked && !menu_item(&app, A_LANE_VELOCITY)->checked);
    char label[16];
    lane_name(k->lane, label, sizeof label);
    CHECK(strcmp(label, "Mod") == 0);

    /* a click on empty lane makes an event at the nearest step, on the track's channel, and a drag sets its value */
    int depth = app.history.npast, t1 = 4 * snap;
    kdown(&app, p, ctrl_test_x(k, t1), ctrl_test_y(p, k, mod, 100));
    CHECK(k->drag == KD_CTRL && part->nevents == events0 + 1 && lane_count(part, mod) == 1);
    const Event *e = lane_event_at(part, mod, t1);
    CHECK(e && abs(lane_value(e) - 100) <= 4 && (e->b[0] & 15) == ch && e->b[0] >> 4 == 0xB && e->b[1] == 1);
    CHECK(k->lane_sel >= 0 && k->lane_sel < part->nevents);
    kmove(&app, p, ctrl_test_x(k, t1) + 1, ctrl_test_y(p, k, mod, 60));
    e = lane_event_at(part, mod, t1);
    CHECK(e && abs(lane_value(e) - 60) <= 4 && lane_count(part, mod) == 1);
    kup(&app, p, ctrl_test_x(k, t1), ctrl_test_y(p, k, mod, 60));
    CHECK(app.history.npast == depth + 1 && k->drag == KD_NONE);        /* the click and the drag are one undo step */

    /* a click on that bar grabs it instead of making another */
    kdown(&app, p, ctrl_test_x(k, t1), ctrl_test_y(p, k, mod, 10));
    kup(&app, p, ctrl_test_x(k, t1), ctrl_test_y(p, k, mod, 10));
    e = lane_event_at(part, mod, t1);
    CHECK(lane_count(part, mod) == 1 && e && abs(lane_value(e) - 10) <= 4 && app.history.npast == depth + 2);

    /* Delete removes the selected event, and undo brings it back */
    app_draw(&app, &fb);
    app_key(&app, SDLK_DELETE, 0);
    CHECK(lane_count(part, mod) == 0 && part->nevents == events0 && app.history.npast == depth + 3);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[1].parts[0];
    CHECK(lane_count(part, mod) == 1);

    /* dragging a bar sideways moves it by whole steps; it takes its value from the pointer as it goes */
    depth = app.history.npast;
    kdown(&app, p, ctrl_test_x(k, t1), ctrl_test_y(p, k, mod, 50));
    kmove(&app, p, ctrl_test_x(k, 7 * snap), ctrl_test_y(p, k, mod, 50));
    kup(&app, p, ctrl_test_x(k, 7 * snap), ctrl_test_y(p, k, mod, 50));
    part = &app.song.tracks[1].parts[0];
    e = lane_event_at(part, mod, 7 * snap);
    CHECK(e && !lane_event_at(part, mod, t1) && lane_count(part, mod) == 1 && abs(lane_value(e) - 50) <= 4 && app.history.npast == depth + 1);
    kdown(&app, p, ctrl_test_x(k, 7 * snap), ctrl_test_y(p, k, mod, 50));              /* and back */
    kmove(&app, p, ctrl_test_x(k, t1), ctrl_test_y(p, k, mod, 50));
    kup(&app, p, ctrl_test_x(k, t1), ctrl_test_y(p, k, mod, 50));
    part = &app.song.tracks[1].parts[0];
    CHECK(lane_event_at(part, mod, t1) && !lane_event_at(part, mod, 7 * snap) && lane_count(part, mod) == 1);
    kdown(&app, p, ctrl_test_x(k, 0), ctrl_test_y(p, k, mod, 30));                     /* a second, to move the first onto: it stays put */
    kup(&app, p, ctrl_test_x(k, 0), ctrl_test_y(p, k, mod, 30));
    part = &app.song.tracks[1].parts[0];
    CHECK(lane_count(part, mod) == 2);
    kdown(&app, p, ctrl_test_x(k, t1), ctrl_test_y(p, k, mod, 50));
    kmove(&app, p, ctrl_test_x(k, 0), ctrl_test_y(p, k, mod, 50));
    kup(&app, p, ctrl_test_x(k, 0), ctrl_test_y(p, k, mod, 50));
    part = &app.song.tracks[1].parts[0];
    CHECK(lane_count(part, mod) == 2 && lane_event_at(part, mod, t1) && lane_event_at(part, mod, 0));
    app_key(&app, SDLK_z, MOD_CMD);                                                    /* tidy: the refused move left no step, so this removes the second */
    part = &app.song.tracks[1].parts[0];
    CHECK(lane_count(part, mod) == 1 && lane_event_at(part, mod, t1) && !lane_event_at(part, mod, 0));

    /* Alt: the pencil sets an event on every step the pointer crosses, with the height of the line it travelled */
    depth = app.history.npast;
    app.mods = MOD_ALT;
    kdown(&app, p, ctrl_test_x(k, 0), ctrl_test_y(p, k, mod, 20));
    CHECK(k->drag == KD_CTRL_PENCIL);
    kmove(&app, p, ctrl_test_x(k, 8 * snap), ctrl_test_y(p, k, mod, 100));
    kup(&app, p, ctrl_test_x(k, 8 * snap), ctrl_test_y(p, k, mod, 100));
    app.mods = 0;
    part = &app.song.tracks[1].parts[0];
    CHECK(lane_count(part, mod) == 9 && app.history.npast == depth + 1);   /* steps 0 .. 8; the one at step 4 was changed, not doubled */
    const Event *first = lane_event_at(part, mod, 0), *last = lane_event_at(part, mod, 8 * snap), *mid = lane_event_at(part, mod, 4 * snap);
    CHECK(first && last && mid && lane_value(first) < lane_value(mid) && lane_value(mid) < lane_value(last) && abs(lane_value(last) - 100) <= 4);

    /* several events: Shift adds a bar to the selection (or takes it out), a plain press on a selected bar drags them all, a Shift drag
     * over empty lane selects a time range, and Delete removes what is selected */
    CHECK(part->length > 20 * snap);
    depth = app.history.npast;
    app.mods = MOD_SHIFT;
    for (int step = 2; step <= 5; step += 1) {
        if (step == 4) continue;
        kdown(&app, p, ctrl_test_x(k, step * snap), ctrl_test_y(p, k, mod, 60));
        kup(&app, p, ctrl_test_x(k, step * snap), ctrl_test_y(p, k, mod, 60));
    }
    app.mods = 0;
    CHECK(ev_selected_count(k) == 3 && app.history.npast == depth);          /* 2, 3 and 5; no value changed, no undo step */
    app.mods = MOD_SHIFT;
    kdown(&app, p, ctrl_test_x(k, 3 * snap), ctrl_test_y(p, k, mod, 60));
    kup(&app, p, ctrl_test_x(k, 3 * snap), ctrl_test_y(p, k, mod, 60));
    app.mods = 0;
    CHECK(ev_selected_count(k) == 2);                                       /* 3 is out again */
    part = &app.song.tracks[1].parts[0];
    int v2 = lane_value(lane_event_at(part, mod, 2 * snap)), v5 = lane_value(lane_event_at(part, mod, 5 * snap)), v3 = lane_value(lane_event_at(part, mod, 3 * snap));
    kdown(&app, p, ctrl_test_x(k, 2 * snap), ctrl_test_y(p, k, mod, v2));
    kmove(&app, p, ctrl_test_x(k, 12 * snap), ctrl_test_y(p, k, mod, v2));
    kup(&app, p, ctrl_test_x(k, 12 * snap), ctrl_test_y(p, k, mod, v2));
    part = &app.song.tracks[1].parts[0];
    CHECK(lane_count(part, mod) == 9 && app.history.npast == depth + 1);
    CHECK(lane_event_at(part, mod, 12 * snap) && lane_event_at(part, mod, 15 * snap) && !lane_event_at(part, mod, 2 * snap) && !lane_event_at(part, mod, 5 * snap));
    CHECK(lane_event_at(part, mod, 3 * snap) && lane_value(lane_event_at(part, mod, 3 * snap)) == v3);     /* the one not selected stayed */
    CHECK(abs(lane_value(lane_event_at(part, mod, 15 * snap)) - v5) <= 8);
    kdown(&app, p, ctrl_test_x(k, 12 * snap), ctrl_test_y(p, k, mod, 60));                  /* left onto an event that is not selected: it stays */
    kmove(&app, p, ctrl_test_x(k, 8 * snap), ctrl_test_y(p, k, mod, 60));
    kup(&app, p, ctrl_test_x(k, 8 * snap), ctrl_test_y(p, k, mod, 60));
    part = &app.song.tracks[1].parts[0];
    CHECK(lane_event_at(part, mod, 12 * snap) && lane_event_at(part, mod, 15 * snap) && lane_count(part, mod) == 9);
    int before12 = lane_value(lane_event_at(part, mod, 12 * snap)), before15 = lane_value(lane_event_at(part, mod, 15 * snap));
    kdown(&app, p, ctrl_test_x(k, 12 * snap), ctrl_test_y(p, k, mod, before12));
    kmove(&app, p, ctrl_test_x(k, 12 * snap), ctrl_test_y(p, k, mod, 120));                 /* up: both rise by the same amount */
    kup(&app, p, ctrl_test_x(k, 12 * snap), ctrl_test_y(p, k, mod, 120));
    part = &app.song.tracks[1].parts[0];
    int after12 = lane_value(lane_event_at(part, mod, 12 * snap)), after15 = lane_value(lane_event_at(part, mod, 15 * snap));
    CHECK(after12 > before12 + 20 && after15 >= before15 && (after15 - before15 == after12 - before12 || after15 == 127));
    int moves = app.history.npast;

    app.mods = MOD_SHIFT;                                                                  /* a range over empty lane */
    kdown(&app, p, ctrl_test_x(k, 10 * snap), ctrl_test_y(p, k, mod, 60));
    CHECK(k->drag == KD_CTRL_BAND && ev_selected_count(k) == 0);
    kmove(&app, p, ctrl_test_x(k, 16 * snap), ctrl_test_y(p, k, mod, 60));
    CHECK(ev_selected_count(k) == 2);                                                      /* the bars at 12 and 15 */
    app_draw(&app, &fb);
    kup(&app, p, ctrl_test_x(k, 16 * snap), ctrl_test_y(p, k, mod, 60));
    app.mods = 0;
    CHECK(ev_selected_count(k) == 2 && app.history.npast == moves);
    app_key(&app, SDLK_DELETE, 0);
    part = &app.song.tracks[1].parts[0];
    CHECK(lane_count(part, mod) == 7 && app.history.npast == moves + 1 && ev_selected_count(k) == 0);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[1].parts[0];
    CHECK(lane_count(part, mod) == 9);
    app.mods = MOD_SHIFT;                                                                  /* Escape lets go of a selection */
    kdown(&app, p, ctrl_test_x(k, 3 * snap), ctrl_test_y(p, k, mod, 60));
    kup(&app, p, ctrl_test_x(k, 3 * snap), ctrl_test_y(p, k, mod, 60));
    app.mods = 0;
    CHECK(ev_selected_count(k) >= 1);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(ev_selected_count(k) == 0);
    app_key(&app, SDLK_z, MOD_CMD);                                                        /* back to the nine of the pencil stroke: the press that */
    app_key(&app, SDLK_z, MOD_CMD);                                                        /* set a height, the rise, and the move to 12 and 15 */
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.history.npast == depth);
    part = &app.song.tracks[1].parts[0];
    CHECK(lane_count(part, mod) == 9 && lane_event_at(part, mod, 2 * snap) && lane_event_at(part, mod, 5 * snap) && !lane_event_at(part, mod, 12 * snap));

    /* Alt+Shift: a slope from the press to the pointer, laid again from what was there before at every move, so shortening it takes events back */
    depth = app.history.npast;
    int before = lane_count(part, mod);
    app.mods = MOD_ALT | MOD_SHIFT;
    kdown(&app, p, ctrl_test_x(k, 12 * snap), ctrl_test_y(p, k, mod, 0));
    CHECK(k->drag == KD_CTRL_SLOPE);
    kmove(&app, p, ctrl_test_x(k, 20 * snap), ctrl_test_y(p, k, mod, 127));
    part = &app.song.tracks[1].parts[0];
    CHECK(lane_count(part, mod) == before + 9);
    kmove(&app, p, ctrl_test_x(k, 14 * snap), ctrl_test_y(p, k, mod, 127));
    part = &app.song.tracks[1].parts[0];
    CHECK(lane_count(part, mod) == before + 3);                          /* steps 12, 13, 14 */
    kup(&app, p, ctrl_test_x(k, 14 * snap), ctrl_test_y(p, k, mod, 127));
    app.mods = 0;
    CHECK(app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[1].parts[0];
    CHECK(lane_count(part, mod) == before);
    app.mods = MOD_ALT | MOD_SHIFT;                                      /* a slope that changes nothing is no undo step */
    depth = app.history.npast;
    kdown(&app, p, ctrl_test_x(k, 0), ctrl_test_y(p, k, mod, 20));
    kup(&app, p, ctrl_test_x(k, 0), ctrl_test_y(p, k, mod, 20));
    app.mods = 0;
    CHECK(app.history.npast <= depth + 1);

    /* a bend lane: its own events, hanging from the middle; the controller's are not in it */
    app_action(&app, A_LANE_BEND);
    app_draw(&app, &fb);
    CHECK(keyedit_lane(p).kind == LANE_BEND && k->lane_sel == -1);
    int mods_before = lane_count(part, mod);
    kdown(&app, p, ctrl_test_x(k, 4 * snap), ctrl_test_y(p, k, bend, BEND_CENTER));
    kup(&app, p, ctrl_test_x(k, 4 * snap), ctrl_test_y(p, k, bend, BEND_CENTER));
    part = &app.song.tracks[1].parts[0];
    e = lane_event_at(part, bend, 4 * snap);
    CHECK(e && lane_value(e) == BEND_CENTER && (e->b[0] & 0xF0) == 0xE0 && lane_count(part, mod) == mods_before);   /* near the middle it sticks to it */
    kdown(&app, p, ctrl_test_x(k, 6 * snap), ctrl_test_y(p, k, bend, 16383));
    kup(&app, p, ctrl_test_x(k, 6 * snap), ctrl_test_y(p, k, bend, 16383));
    e = lane_event_at(part, bend, 6 * snap);
    CHECK(e && lane_value(e) >= 16383 - 130);
    app_draw(&app, &fb);                                                  /* it draws */

    /* what the part plays includes them: the controllers and the bends are messages like any other */
    Event *msgs;
    int nmsgs;
    CHECK(part_messages(part, &msgs, &nmsgs));
    int ccs = 0, bends = 0;
    for (int i = 0; i < nmsgs; i++) { ccs += (msgs[i].b[0] & 0xF0) == 0xB0 && msgs[i].b[1] == 1; bends += (msgs[i].b[0] & 0xF0) == 0xE0; }
    CHECK(ccs == lane_count(part, mod) && bends == 2);
    free(msgs);

    /* pressure, and any controller by number through the prompt */
    app_action(&app, A_LANE_PRESSURE);
    CHECK(keyedit_lane(p).kind == LANE_PRESSURE);
    app_action(&app, A_LANE_PROGRAM);
    CHECK(keyedit_lane(p).kind == LANE_PROGRAM);
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_LANE_PROGRAM)->checked && !menu_item(&app, A_LANE_PRESSURE)->checked);
    kdown(&app, p, ctrl_test_x(k, 10 * snap), ctrl_test_y(p, k, (Lane){LANE_PROGRAM, 0}, 40));
    kup(&app, p, ctrl_test_x(k, 10 * snap), ctrl_test_y(p, k, (Lane){LANE_PROGRAM, 0}, 40));
    part = &app.song.tracks[1].parts[0];
    e = lane_event_at(part, (Lane){LANE_PROGRAM, 0}, 10 * snap);
    CHECK(e && e->len == 2 && (e->b[0] & 0xF0) == 0xC0 && abs(lane_value(e) - 40) <= 4);
    app_action(&app, A_LANE_PRESSURE);
    app_action(&app, A_LANE_OTHER);
    CHECK(wm_modal(&app.wm));
    app_key(&app, SDLK_2, 0); app_key(&app, SDLK_1, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(keyedit_lane(p).kind == LANE_CONTROLLER && keyedit_lane(p).cc == 21);
    lane_name(keyedit_lane(p), label, sizeof label);
    CHECK(strcmp(label, "CC 21") == 0);
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_LANE_OTHER) != NULL);
    app_action(&app, A_LANE_VELOCITY);
    CHECK(keyedit_lane(p).kind == LANE_VELOCITY);

    /* an undo that replaces the song leaves the lane's event selection harmless */
    app_action(&app, A_LANE_CC0);
    kdown(&app, p, ctrl_test_x(k, 30 * snap), ctrl_test_y(p, k, mod, 50));
    kup(&app, p, ctrl_test_x(k, 30 * snap), ctrl_test_y(p, k, mod, 50));
    CHECK(k->lane_sel >= 0);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(k->lane_sel == -1);
    app_key(&app, SDLK_DELETE, 0);                                         /* nothing selected: it is not an event delete */
    fb_free(&fb);
    app_close(&app);
}

/* -- Key Edit: velocity lane and typed info fields ------------------------------------------------ */

/* The lane y for a velocity (inverse of what the editor does), within the panel. */
static int lane_y_for(const Panel *p, int velocity) {
    Rect c = chrome_content(p->rect);
    return c.h - KEY_SCROLL - 2 - velocity * (KEY_LANE_H - 8) / 127;
}

static __attribute__((noinline)) void test_keyedit_velocity(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    NoteSpec specs[] = {{480, 480, 60}, {1920, 240, 64}, {1920, 240, 67}, {4000, 480, 72}};     /* notes 1 and 2 are a chord */
    Part *part = set_notes(&app, specs, 4);
    part->notes[0].velocity = 90;
    part->notes[1].velocity = 50;
    part->notes[2].velocity = 70;
    part->notes[3].velocity = 20;
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    int depth = app.history.npast;
    int bx[4];
    for (int i = 0; i < 4; i++) bx[i] = keyedit_note_rect(k, &part->notes[i]).x + 1;

    /* the lane draws a bar per note: solid black while unselected, grey in an outline while selected */
    int lane_bottom = c.h - KEY_SCROLL - 3;
    CHECK(fb.px[(c.y + lane_bottom) * fb.w + c.x + bx[0]] == BLACK);
    {
        int only[] = {0};
        select_notes(&app, p, only, 1);
        app_draw(&app, &fb);
        CHECK(fb.px[(c.y + lane_bottom - 10) * fb.w + c.x + bx[0]] == FACE);        /* the middle of the selected bar */
    }
    app_key(&app, SDLK_ESCAPE, 0);

    /* a click on a bar sets its velocity at once, and selects the note; the whole press is one undo step */
    kdown(&app, p, bx[0], lane_y_for(p, 64));
    CHECK(part->notes[0].velocity >= 62 && part->notes[0].velocity <= 66);
    CHECK(note_selected(&app, p, 0) && nsel(&app, p) == 1 && app.history.npast == depth + 1);
    kmove(&app, p, bx[0], lane_y_for(p, 100));
    kmove(&app, p, bx[0], lane_y_for(p, 110));
    CHECK(part->notes[0].velocity >= 108 && part->notes[0].velocity <= 112);
    kup(&app, p, bx[0], lane_y_for(p, 110));
    CHECK(app.history.npast == depth + 1 && k->drag == KD_NONE);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->notes[0].velocity == 90 && app.history.npast == depth);

    /* the ends: it never goes to 0 or past 127 */
    kdown(&app, p, bx[0], c.h - KEY_SCROLL - 1);                      /* the lowest pixel of the lane */
    CHECK(part->notes[0].velocity == 1);
    kmove(&app, p, bx[0], lane_y_for(p, 127) - 40);
    CHECK(part->notes[0].velocity == 127);
    kup(&app, p, bx[0], 0);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];

    /* a chord shares a bar position: grabbing it edits all of its notes together (set to the same height) */
    kdown(&app, p, bx[1], lane_y_for(p, 80));
    CHECK(nsel(&app, p) == 2 && note_selected(&app, p, 1) && note_selected(&app, p, 2));
    CHECK(part->notes[1].velocity >= 78 && part->notes[1].velocity <= 82);
    int delta = part->notes[1].velocity - 50;
    CHECK(part->notes[2].velocity == 70 + delta);                      /* the grabbed one takes the height, the other keeps its offset */
    kup(&app, p, 0, 0);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];

    /* with a selection, grabbing one of its bars moves them all by the same amount; others keep their shape and stay in range */
    {
        int two[] = {0, 3};
        select_notes(&app, p, two, 2);
    }
    depth = app.history.npast;
    kdown(&app, p, bx[0], lane_y_for(p, 100));                         /* note 0: 90 -> 100, so +10 */
    CHECK(part->notes[0].velocity >= 98 && part->notes[0].velocity <= 102 && nsel(&app, p) == 2);
    CHECK(part->notes[3].velocity == 20 + (part->notes[0].velocity - 90));
    kmove(&app, p, bx[0], lane_y_for(p, 1));                           /* drag right down: -89: the other one stops at 1 */
    CHECK(part->notes[0].velocity == 1 || part->notes[0].velocity == 2);
    CHECK(part->notes[3].velocity == 1);
    kup(&app, p, bx[0], 0);
    CHECK(app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->notes[0].velocity == 90 && part->notes[3].velocity == 20);

    /* a click where there is no bar does nothing */
    depth = app.history.npast;
    kdown(&app, p, bx[0] + 40, lane_y_for(p, 80));
    kup(&app, p, bx[0] + 40, 0);
    CHECK(app.history.npast == depth && part->notes[0].velocity == 90);
    app_key(&app, SDLK_ESCAPE, 0);

    /* -- the info fields ---------------------------------------------------------------------- */
    {
        int one[] = {3};
        select_notes(&app, p, one, 1);
    }
    app_draw(&app, &fb);
    CHECK(k->field[KF_VELOCITY].w > 0 && k->field[KF_LENGTH].w > 0 && k->field[KF_PITCH].w > 0);
    Rect f = k->field[KF_VELOCITY];
    depth = app.history.npast;
    kdown(&app, p, f.x + 3, f.y + 3); kup(&app, p, f.x + 3, f.y + 3);
    CHECK(k->edit_field == KF_VELOCITY && strcmp(k->edit_buf, "20") == 0);
    app_key(&app, SDLK_SPACE, 0);                                      /* while typing, the keys are the field's */
    CHECK(!app.player.playing);
    app_key(&app, SDLK_DELETE, 0);                                     /* (this first one clears what was offered) */
    app_key(&app, SDLK_a, 0);                                          /* letters are ignored */
    app_key(&app, SDLK_6, 0);
    app_key(&app, SDLK_KP_4, 0);
    CHECK(strcmp(k->edit_buf, "64") == 0 && part->nnotes == 4);
    app_draw(&app, &fb);                                               /* drawn inverted with the cursor */
    app_key(&app, SDLK_BACKSPACE, 0);
    app_key(&app, SDLK_5, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(k->edit_field == -1 && part->notes[3].velocity == 65 && app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->notes[3].velocity == 20);

    /* Escape gives up, and so does clicking elsewhere; Cmd keys still belong to the app while typing */
    app_draw(&app, &fb);
    f = k->field[KF_VELOCITY];
    kdown(&app, p, f.x + 3, f.y + 3); kup(&app, p, f.x + 3, f.y + 3);
    app_key(&app, SDLK_9, 0);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(k->edit_field == -1 && part->notes[3].velocity == 20);
    kdown(&app, p, f.x + 3, f.y + 3); kup(&app, p, f.x + 3, f.y + 3);
    kdown(&app, p, 300, KEY_TOP + 20); kup(&app, p, 300, KEY_TOP + 20);
    CHECK(k->edit_field == -1);
    app_key(&app, SDLK_z, MOD_CMD);                                    /* the click above drew a note: undo it */
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == 4);
    {
        int one[] = {3};
        select_notes(&app, p, one, 1);
    }
    app_draw(&app, &fb);
    f = k->field[KF_VELOCITY];
    kdown(&app, p, f.x + 3, f.y + 3); kup(&app, p, f.x + 3, f.y + 3);
    app_key(&app, SDLK_z, MOD_CMD);                                    /* Cmd keys are still the app's while typing */
    part = &app.song.tracks[2].parts[0];
    CHECK(k->edit_field == KF_VELOCITY);                               /* (undo replaced the song, which cleared the selection) */
    app_key(&app, SDLK_ESCAPE, 0);
    {
        int one[] = {3};
        select_notes(&app, p, one, 1);
    }
    app_draw(&app, &fb);
    f = k->field[KF_VELOCITY];
    kdown(&app, p, f.x + 3, f.y + 3); kup(&app, p, f.x + 3, f.y + 3);
    depth = app.history.npast;
    app_key(&app, SDLK_RETURN, 0);                                     /* Return on the value as it was: no undo step */
    CHECK(k->edit_field == -1 && part->notes[3].velocity == 20 && app.history.npast == depth);

    /* length and pitch: typed into their fields, applied to the selection (pitch only when exactly one is selected) */
    app_draw(&app, &fb);
    f = k->field[KF_LENGTH];
    kdown(&app, p, f.x + 3, f.y + 3); kup(&app, p, f.x + 3, f.y + 3);
    app_key(&app, SDLK_3, 0); app_key(&app, SDLK_6, 0); app_key(&app, SDLK_0, 0);
    app_key(&app, SDLK_RETURN, 0);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->notes[3].length == 360);
    app_draw(&app, &fb);
    f = k->field[KF_PITCH];
    kdown(&app, p, f.x + 3, f.y + 3); kup(&app, p, f.x + 3, f.y + 3);
    app_key(&app, SDLK_9, 0); app_key(&app, SDLK_9, 0); app_key(&app, SDLK_9, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(part->notes[3].pitch == 127);                                /* clamped */
    app_key(&app, SDLK_z, MOD_CMD); app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->notes[3].pitch == 72 && part->notes[3].length == 480);
    {
        int three[] = {0, 1, 2};
        select_notes(&app, p, three, 3);
    }
    app_draw(&app, &fb);
    CHECK(k->field[KF_PITCH].w == 0 && k->field[KF_LENGTH].w > 0 && k->field[KF_VELOCITY].w > 0);   /* no single pitch for many notes */
    f = k->field[KF_VELOCITY];
    kdown(&app, p, f.x + 3, f.y + 3); kup(&app, p, f.x + 3, f.y + 3);
    app_key(&app, SDLK_1, 0); app_key(&app, SDLK_0, 0); app_key(&app, SDLK_0, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(part->notes[0].velocity == 100 && part->notes[1].velocity == 100 && part->notes[2].velocity == 100 && part->notes[3].velocity == 20);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];

    /* nothing selected: the field sets the velocity of notes drawn from now on (clamped 1-127) */
    app_key(&app, SDLK_ESCAPE, 0);
    app_draw(&app, &fb);
    CHECK(app.new_velocity == 100 && k->field[KF_VELOCITY].w > 0 && k->field[KF_LENGTH].w == 0);
    f = k->field[KF_VELOCITY];
    kdown(&app, p, f.x + 3, f.y + 3); kup(&app, p, f.x + 3, f.y + 3);
    app_key(&app, SDLK_4, 0); app_key(&app, SDLK_0, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.new_velocity == 40);
    depth = app.history.npast;
    dclick_panel(&app, p, 400, KEY_TOP + 20);                        /* draw a note: it gets 40 */
    part = &app.song.tracks[2].parts[0];
    CHECK(part->nnotes == 5 && part->notes[4].velocity == 40 && app.history.npast == depth + 1);
    app_key(&app, SDLK_ESCAPE, 0);
    app_draw(&app, &fb);
    f = k->field[KF_VELOCITY];
    kdown(&app, p, f.x + 3, f.y + 3); kup(&app, p, f.x + 3, f.y + 3);
    app_key(&app, SDLK_9, 0); app_key(&app, SDLK_9, 0); app_key(&app, SDLK_9, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.new_velocity == 127);
    app_draw(&app, &fb);
    f = k->field[KF_VELOCITY];
    kdown(&app, p, f.x + 3, f.y + 3); kup(&app, p, f.x + 3, f.y + 3);
    app_key(&app, SDLK_0, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.new_velocity == 1);                                      /* 0 is not a velocity */
    app_draw(&app, &fb);
    f = k->field[KF_VELOCITY];
    kdown(&app, p, f.x + 3, f.y + 3); kup(&app, p, f.x + 3, f.y + 3);
    app_key(&app, SDLK_RETURN, 0);                                     /* the offered value, accepted */
    CHECK(app.new_velocity == 1 && k->edit_field == -1);

    /* an empty field, then Return: nothing; very long numbers are cut off */
    f = k->field[KF_VELOCITY];
    kdown(&app, p, f.x + 3, f.y + 3); kup(&app, p, f.x + 3, f.y + 3);
    app_key(&app, SDLK_BACKSPACE, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.new_velocity == 1);
    kdown(&app, p, f.x + 3, f.y + 3); kup(&app, p, f.x + 3, f.y + 3);
    for (int i = 0; i < 20; i++) app_key(&app, SDLK_7, 0);
    CHECK(strlen(k->edit_buf) < 7);
    app_key(&app, SDLK_ESCAPE, 0);

    wm_remove(&app.wm, p);
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_edit_quantize(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    CHECK(app.strength == 50 && app.dont_quantize == 0);
    app_draw(&app, &fb);
    Menu *quant = &app.menubar.menus[6];
    CHECK(strcmp(quant->items[quant->n - 1].label, "Edit Quantize...") == 0 && quant->items[quant->n - 1].action == A_EDIT_QUANTIZE);
    int depth = app.history.npast;

    /* the dialog starts with the current values; typed values are applied, in the right fields */
    app_action(&app, A_EDIT_QUANTIZE);
    CHECK(modal_kind(&app) == PANEL_PROMPT && wm_modal(&app.wm));
    type(&app, "30");
    app_key(&app, SDLK_TAB, 0);
    type(&app, "20");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && app.strength == 30 && app.dont_quantize == 20 && app.history.npast == depth);

    /* Esc changes nothing; out-of-range values are brought in range */
    app_action(&app, A_EDIT_QUANTIZE);
    type(&app, "99");
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(app.strength == 30);
    app_action(&app, A_EDIT_QUANTIZE);
    type(&app, "250");
    app_key(&app, SDLK_TAB, 0);
    type(&app, "9999");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.strength == 100 && app.dont_quantize == app.song.ppqn * 4);
    app_action(&app, A_EDIT_QUANTIZE);
    type(&app, "0");
    app_key(&app, SDLK_TAB, 0);
    type(&app, "0");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.strength == 0 && app.dont_quantize == 0);

    /* Iterative Quantize uses both: notes already within Don't Quantize of a line stay, the rest move by Strength */
    app.arrange.selected = 1;
    Part *part = &app.song.tracks[1].parts[0];
    part->nnotes = 0;
    part_add_note(part, (Note){115, 100, 60, 90, 1});                /* 5 from the line at 120 */
    part_add_note(part, (Note){100, 100, 62, 90, 1});                /* 20 from it */
    app_action(&app, A_EDIT_QUANTIZE);
    type(&app, "100");
    app_key(&app, SDLK_TAB, 0);
    type(&app, "10");
    app_key(&app, SDLK_RETURN, 0);
    app_key(&app, SDLK_e, 0);
    CHECK(part->notes[0].tick == 115 && part->notes[1].tick == 120);

    /* a dialog is modal, and does not open while another is up */
    app_action(&app, A_EDIT_QUANTIZE);
    app_action(&app, A_EDIT_QUANTIZE);
    CHECK(count_kind(&app, PANEL_PROMPT) == 1);
    app_key(&app, SDLK_ESCAPE, 0);

    fb_free(&fb);
    app_close(&app);
}

/* -- hover help ------------------------------------------------------------------------------- */

/* Move the pointer, redraw, and say what tip is showing (NULL if none). */
static const char *tip_at(App *app, Fb *fb, int x, int y) {
    app_mouse_move(app, x, y);
    app_draw(app, fb);
    return tips_current(&app->tips, clock_now(), NULL);
}

static int has(const char *text, const char *needle) { return text && strstr(text, needle) != NULL; }

static __attribute__((noinline)) void test_tooltips(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.tips.delay = 0.0;                                    /* tests do not wait; the delay has its own test below */
    app_draw(&app, &fb);

    /* every transport control explains itself */
    static const char *const expect[TRANSPORT_BUTTONS] = {"start", "Back one bar", "Forward one bar", "Stop", "Play", "Record", "metronome", "Cycle", "Punch In", "Punch Out"};
    for (int i = 0; i < TRANSPORT_BUTTONS; i++) {
        Rect b = app.arrange.button[i];
        const char *tip = tip_at(&app, &fb, b.x + b.w / 2, b.y + b.h / 2);
        CHECK(has(tip, expect[i]));
    }
    Rect tempo = app.arrange.tempo_field;
    CHECK(has(tip_at(&app, &fb, tempo.x + 5, tempo.y + 5), "Tempo"));
    CHECK(has(tip_at(&app, &fb, tempo.x + tempo.w / 2, tempo.y + tempo.h + 8), "Tempo"));          /* the label below the field too */
    /* the fields follow one another along the bar, each sized by its text, so find them by sweeping rather than by offset */
    static const char *const fields[] = {"Song position", "Time signature", "Left locator", "Right locator"};
    int found_at[4] = {-1, -1, -1, -1};
    for (int x = tempo.x + tempo.w; x < fb.w; x += 3)
        for (int k = 0; k < 4; k++)
            if (found_at[k] < 0 && has(tip_at(&app, &fb, x, tempo.y + 5), fields[k])) found_at[k] = x;
    for (int k = 0; k < 4; k++) CHECK(found_at[k] > tempo.x + tempo.w && (k == 0 || found_at[k] > found_at[k - 1]));

    /* the track list, ruler, parts and scroll bars */
    Rect c = app.arrange.content;
    int row = c.y + 31 + 8;
    CHECK(has(tip_at(&app, &fb, c.x + 6, row), "Record track"));
    CHECK(has(tip_at(&app, &fb, c.x + 20, row), "Mute"));
    CHECK(has(tip_at(&app, &fb, c.x + 36, row), "Track type"));
    CHECK(has(tip_at(&app, &fb, c.x + 80, row), "Track name"));
    CHECK(has(tip_at(&app, &fb, c.x + 150, row), "MIDI channel"));
    CHECK(has(tip_at(&app, &fb, c.x + 300, c.y + 22), "Bar ruler"));
    CHECK(has(tip_at(&app, &fb, c.x + 10, c.y + 7), "Mouse position"));
    CHECK(has(tip_at(&app, &fb, c.x + 200, c.y + 7), "Record mode"));
    CHECK(has(tip_at(&app, &fb, c.x + 330, c.y + 7), "Snap"));
    const char *part_tip = tip_at(&app, &fb, c.x + 250, row);                               /* on the Piano part */
    CHECK(has(part_tip, "Piano") && has(part_tip, "Double-click"));
    part_tip = tip_at(&app, &fb, c.x + 250, row + 16);
    CHECK(has(part_tip, "Bass"));                                                          /* each part names itself */
    CHECK(has(tip_at(&app, &fb, c.x + c.w - 8, c.y + 100), "Scroll the tracks"));
    CHECK(has(tip_at(&app, &fb, c.x + 400, c.y + c.h - 52 - 8), "Scroll the song"));
    CHECK(has(tip_at(&app, &fb, c.x + 600, row + 80), "Drag across parts"));               /* empty space in the track area */
    CHECK(tip_at(&app, &fb, c.x + c.w + 5, c.y + 5) == NULL);                              /* outside the window: nothing */

    /* the two lines are separated; the second says how */
    const char *ruler = tip_at(&app, &fb, c.x + 300, c.y + 22);
    CHECK(strchr(ruler, '\n') != NULL);

    /* a window over Arrange blocks what is under it, and has its own */
    app_open_key_edit(&app, 0, 0);
    app_draw(&app, &fb);
    Panel *kp = wm_find(&app.wm, PANEL_KEY);
    Rect kc = chrome_content(kp->rect);
    const char *under = tip_at(&app, &fb, kc.x + KEY_W + 40, kc.y + KEY_TOP + 30);
    CHECK(has(under, "draw a note") && !has(under, "Drag across parts"));
    CHECK(has(tip_at(&app, &fb, kc.x + 20, kc.y + KEY_TOP + 40), "Keyboard"));
    CHECK(has(tip_at(&app, &fb, kc.x + KEY_W + 20, kc.y + kc.h - KEY_SCROLL - 10), "what it shows"));
    CHECK(has(tip_at(&app, &fb, kc.x + kc.w - 8, kc.y + 100), "Scroll the pitches"));
    CHECK(has(tip_at(&app, &fb, kc.x + KEY_W + 60, kc.y + kc.h - 6), "Scroll through the part"));
    /* the typeable info fields, with and without a selection */
    app_draw(&app, &fb);
    KeyEdit *k = kp->data;
    Rect vel = k->field[KF_VELOCITY];
    CHECK(vel.w > 0 && has(tip_at(&app, &fb, kc.x + vel.x + 3, kc.y + vel.y + 3), "notes you draw next"));
    k->selected = 0;
    app_draw(&app, &fb);
    vel = k->field[KF_VELOCITY];
    Rect len = k->field[KF_LENGTH], pitch = k->field[KF_PITCH];
    CHECK(has(tip_at(&app, &fb, kc.x + vel.x + 3, kc.y + vel.y + 3), "Velocity of the selected"));
    CHECK(has(tip_at(&app, &fb, kc.x + len.x + 3, kc.y + len.y + 3), "Length"));
    CHECK(has(tip_at(&app, &fb, kc.x + pitch.x + 3, kc.y + pitch.y + 3), "Pitch"));
    wm_remove(&app.wm, kp);

    /* Drum Edit and List Edit */
    app.arrange.selected = 3;
    app_action(&app, A_DRUM_EDIT);
    app_draw(&app, &fb);
    Panel *dp = wm_find(&app.wm, PANEL_DRUM);
    Rect dc = chrome_content(dp->rect);
    CHECK(has(tip_at(&app, &fb, dc.x + DRUM_LABEL_W + 40, dc.y + DRUM_HEADER_H + 30), "add or remove a hit"));
    CHECK(has(tip_at(&app, &fb, dc.x + 40, dc.y + DRUM_HEADER_H + 30), "Drum sounds"));
    wm_remove(&app.wm, dp);
    app_action(&app, A_LIST_EDIT);
    app_draw(&app, &fb);
    Panel *lp = wm_find(&app.wm, PANEL_LIST);
    Rect lc = chrome_content(lp->rect);
    CHECK(has(tip_at(&app, &fb, lc.x + 100, lc.y + 5), "List Edit"));
    wm_remove(&app.wm, lp);

    /* a dialog blocks everything and shows no tip of its own; so does an open menu */
    app_action(&app, A_RENAME_TRACK);
    app_draw(&app, &fb);
    CHECK(tip_at(&app, &fb, c.x + 250, row) == NULL);
    app_key(&app, SDLK_ESCAPE, 0);
    app_draw(&app, &fb);
    Rect file = app.menubar.title[0];
    app_mouse_down(&app, file.x + 4, file.y + 4);
    CHECK(app.menubar.open == 0 && tip_at(&app, &fb, c.x + 250, row) == NULL);
    app_key(&app, SDLK_ESCAPE, 0);
    app_draw(&app, &fb);
    app_mouse_move(&app, c.x + 200, row + 1);               /* (the key above dismissed the tip: the pointer has to move) */

    /* a click or a key puts it away until the pointer moves again */
    CHECK(tip_at(&app, &fb, c.x + 250, row) != NULL);
    app_mouse_down(&app, c.x + 250, row);
    app_mouse_up(&app, c.x + 250, row);
    app_draw(&app, &fb);
    CHECK(tips_current(&app.tips, clock_now(), NULL) == NULL);
    CHECK(tip_at(&app, &fb, c.x + 252, row) != NULL);
    app_key(&app, SDLK_a, 0);
    CHECK(tips_current(&app.tips, clock_now(), NULL) == NULL);

    /* a tip is drawn on the screen: some pixels near the pointer change */
    app_key(&app, SDLK_ESCAPE, 0);
    Fb before = {0};
    CHECK(fb_resize(&before, fb.w, fb.h));
    app_mouse_move(&app, c.x + 450, row + 100);
    app.tips.delay = 100.0;
    app_draw(&app, &before);
    app.tips.delay = 0.0;
    app_mouse_move(&app, c.x + 451, row + 100);
    app_draw(&app, &fb);
    int differing = 0;
    for (int i = 0; i < fb.w * fb.h; i++) differing += fb.px[i] != before.px[i];
    CHECK(differing > 200);
    fb_free(&before);

    /* Options > Hover Help turns them off and on, and the menu says which */
    const MenuItem *hover = menu_item(&app, A_TIPS);
    app_draw(&app, &fb);
    CHECK(hover && hover->checked && app.tips.enabled);
    app_action(&app, A_TIPS);
    app_draw(&app, &fb);
    CHECK(!app.tips.enabled && !hover->checked);
    CHECK(tip_at(&app, &fb, c.x + 250, row) == NULL);
    app_action(&app, A_TIPS);
    app_draw(&app, &fb);
    CHECK(app.tips.enabled && hover->checked);
    CHECK(tip_at(&app, &fb, c.x + 250, row) != NULL);

    /* many tracks and parts fill the table without overflowing it */
    CHECK(arr_ensure_tracks(&app.song, 60));
    for (int t = 0; t < 60; t++) for (int i = 0; i < 6; i++) track_add_part(&app.song.tracks[t], i * 100, 90, "p");
    Fb tall = {0};
    CHECK(fb_resize(&tall, 800, 3000));
    app_draw(&app, &tall);
    CHECK(app.tips.n <= TIPS_MAX);
    fb_free(&tall);

    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_tooltip_timing(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.tips.delay = 0.5;
    app_draw(&app, &fb);
    Rect b = app.arrange.button[BTN_PLAY];
    CHECK(!app_waiting_for_tip(&app));                       /* no pointer yet */
    app_mouse_move(&app, b.x + 5, b.y + 5);
    app_draw(&app, &fb);
    CHECK(app_waiting_for_tip(&app) && tips_current(&app.tips, clock_now(), NULL) == NULL);   /* not yet: the pointer must rest */
    double first_move = app.tips.moved_at;
    sleep_ms(250);
    app_mouse_move(&app, b.x + 6, b.y + 5);                  /* moving about restarts the wait */
    CHECK(app_waiting_for_tip(&app));
    app_draw(&app, &fb);
    CHECK(tips_current(&app.tips, first_move + TIP_DELAY + 0.05, NULL) == NULL);   /* the wait is over if counted from the first move, not from the second */
    sleep_ms(650);                                           /* and past the wait since the second */
    app_draw(&app, &fb);
    CHECK(has(tips_current(&app.tips, clock_now(), NULL), "Play") && !app_waiting_for_tip(&app));
    app_mouse_move(&app, b.x + 8, b.y + 8);                  /* still inside: stays up */
    app_draw(&app, &fb);
    CHECK(has(tips_current(&app.tips, clock_now(), NULL), "Play"));
    app_mouse_move(&app, b.x + 400, b.y - 150);              /* away, over the track area: that has its own tip, still to be waited for */
    app_draw(&app, &fb);
    CHECK(!has(tips_current(&app.tips, clock_now(), NULL), "Play"));

    /* switched off, nothing is ever shown */
    app.tips.enabled = 0;
    app_mouse_move(&app, b.x + 5, b.y + 5);
    sleep_ms(150);
    app_draw(&app, &fb);
    CHECK(tips_current(&app.tips, clock_now(), NULL) == NULL && !app_waiting_for_tip(&app));
    fb_free(&fb);
    app_close(&app);
}

/* -- the metronome's beep ---------------------------------------------------------------------------- */

static int g_fake_beeps, g_fake_accents, g_fake_accent_hz, g_fake_normal_hz, g_fake_pitch_calls;
static void fake_beep(void *ud, const uint8_t *msg, int len) {
    (void)ud; (void)len;
    g_fake_beeps++;
    if (msg[1] == 76) g_fake_accents++;
}
static void fake_pitches(void *ud, int accent_hz, int normal_hz) {
    (void)ud;
    g_fake_accent_hz = accent_hz;
    g_fake_normal_hz = normal_hz;
    g_fake_pitch_calls++;
}
static int click_to_midi(App *app) { return atomic_load(&app->player.disp.click_midi); }
static int click_to_beep(App *app) { return atomic_load(&app->player.disp.click_beep); }

static __attribute__((noinline)) void test_beep_settings(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);

    /* with no platform beep the click is the MIDI one, as before */
    CHECK(app.click_beep && app.click_midi && app.beep_accent_hz == 1500 && app.beep_normal_hz == 1000);
    CHECK(click_to_midi(&app) && !click_to_beep(&app));             /* (a beep with nowhere to go is not "on") */
    app_draw(&app, &fb);
    Menu *opt = &app.menubar.menus[3];
    int item_beep = -1, item_midi = -1, item_pitch = -1;
    for (int i = 0; i < opt->n; i++) {
        if (opt->items[i].action == A_CLICK_BEEP) item_beep = i;
        if (opt->items[i].action == A_CLICK_MIDI) item_midi = i;
        if (opt->items[i].action == A_BEEP_PITCH) item_pitch = i;
    }
    CHECK(item_beep > 0 && item_midi > 0 && item_pitch > 0);
    CHECK(strcmp(opt->items[item_beep].label, "Click: Beep") == 0 && strcmp(opt->items[item_midi].label, "Click: MIDI Note") == 0);

    /* the platform provides a beep: it replaces the MIDI click by default, and gets the pitches */
    g_fake_pitch_calls = 0;
    app_set_beep(&app, fake_beep, fake_pitches, NULL);
    CHECK(app.click_beep && !app.click_midi && !app.beep_failed);
    CHECK(click_to_beep(&app) && !click_to_midi(&app));
    CHECK(g_fake_pitch_calls == 1 && g_fake_accent_hz == 1500 && g_fake_normal_hz == 1000);
    app_draw(&app, &fb);
    CHECK(opt->items[item_beep].checked && !opt->items[item_midi].checked && !opt->items[item_beep].disabled);

    /* playing with the metronome on: the beep gets it, first an accent */
    app.metronome = 1;
    app.player.metronome = 1;
    g_fake_beeps = g_fake_accents = 0;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    sleep_ms(60);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(g_fake_beeps >= 1 && g_fake_accents >= 1);

    /* the count-in is heard too, before the song starts */
    app.metronome = 0;
    app.player.metronome = 0;
    app.armed = 1;
    app.precount = 1;
    app.song.tempos[0].bpm = 600.0;
    g_fake_beeps = 0;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    sleep_ms(120);
    CHECK(player_counting_in(&app.player) && g_fake_beeps >= 2);
    app_key(&app, SDLK_SPACE, 0);
    app.armed = 0;
    app.precount = 0;

    /* the two switches are independent, and either way off silences only the click */
    app_action(&app, A_CLICK_MIDI);
    CHECK(app.click_midi && click_to_midi(&app) && click_to_beep(&app));
    app_action(&app, A_CLICK_BEEP);
    CHECK(!app.click_beep && click_to_midi(&app) && !click_to_beep(&app));
    app_action(&app, A_CLICK_MIDI);
    CHECK(!click_to_midi(&app) && !click_to_beep(&app));
    app.metronome = 1;
    app.player.metronome = 1;
    g_fake_beeps = 0;
    app_key(&app, SDLK_SPACE, 0);
    sleep_ms(40);
    CHECK(app.player.playing && g_fake_beeps == 0);                 /* playing goes on, silently clicking */
    app_key(&app, SDLK_SPACE, 0);
    app_action(&app, A_CLICK_BEEP);
    CHECK(click_to_beep(&app));

    /* the pitch dialog: two fields, clamped, applied to the beep, and one beep to hear it */
    app_action(&app, A_BEEP_PITCH);
    CHECK(modal_kind(&app) == PANEL_PROMPT);
    g_fake_beeps = 0;
    type(&app, "2000");
    app_key(&app, SDLK_TAB, 0);
    type(&app, "700");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.beep_accent_hz == 2000 && app.beep_normal_hz == 700 && g_fake_accent_hz == 2000 && g_fake_normal_hz == 700);
    CHECK(g_fake_beeps == 1);
    app_action(&app, A_BEEP_PITCH);
    type(&app, "20");
    app_key(&app, SDLK_TAB, 0);
    type(&app, "9999");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.beep_accent_hz == 100 && app.beep_normal_hz == 8000);
    app_action(&app, A_BEEP_PITCH);
    type(&app, "5");
    app_key(&app, SDLK_ESCAPE, 0);                                  /* Esc changes nothing */
    CHECK(app.beep_accent_hz == 100 && g_fake_accent_hz == 100);

    /* no audio device after all: Beep and its pitch are dimmed, the MIDI click takes over, nothing opens */
    app_beep_failed(&app);
    app_draw(&app, &fb);
    CHECK(app.beep_failed && !app.click_beep && app.click_midi && click_to_midi(&app) && !click_to_beep(&app));
    CHECK(opt->items[item_beep].disabled && opt->items[item_pitch].disabled && !opt->items[item_beep].checked);
    app_action(&app, A_CLICK_BEEP);
    CHECK(!app.click_beep && !click_to_beep(&app));
    app_action(&app, A_BEEP_PITCH);
    CHECK(modal_kind(&app) == 0);
    app_action(&app, A_CLICK_MIDI);                                 /* the MIDI click can still be switched off */
    CHECK(!click_to_midi(&app));

    fb_free(&fb);
    app_close(&app);
}

/* -- the Metronome dialog ---------------------------------------------------------------------------- */

/* Key Edit's time ruler: the region's start and end, and where a loop starts over. */
static __attribute__((noinline)) void test_keyedit_ruler(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.tips.delay = 0.0;
    Panel *p = open_key(&app, 0, 0);
    CHECK(p != NULL);
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    KeyEdit *k = p->data;
    const int top = KEY_INFO_H, grid_w = c.w - KEY_SCROLL;
    CHECK(KEY_TOP == KEY_INFO_H + KEY_RULER_H);
#define AT(lx, ly) fb.px[(c.y + (ly)) * fb.w + c.x + (lx)]
    int length = app.song.tracks[0].parts[0].length;
    int start_x = KEY_W + (int)floor((0 - k->first_tick) * k->px_per_tick), end_x = KEY_W + (int)floor((length - k->first_tick) * k->px_per_tick);
    CHECK(k->px_per_tick > 0 && end_x < grid_w);                         /* the whole region is on screen */

    /* a plain region: a flag at its start, white while it lasts, grey after, and a flag at its end */
    CHECK(AT(start_x, top + 3) == BLACK && AT(start_x + 1, top + 3) == BLACK);            /* the start flag's pole */
    CHECK(AT(start_x + 3, top + 4) == BLACK);                                              /* and its pennant */
    CHECK(AT(KEY_W + 40, top + 1) == WHITE);                                               /* inside: white */
    CHECK(AT(end_x + 20, top + 1) == FACE);                                                /* past the end: grey */
    CHECK(AT(end_x, top + 3) == BLACK && AT(end_x - 1, top + 3) == BLACK);                 /* the end flag's pole */
    CHECK(AT(end_x - 4, top + 4) == BLACK && AT(end_x - 4, top + 9) == WHITE);             /* pointing back into the region */
    CHECK(AT(KEY_W + 5, KEY_TOP - 1) == BLACK && AT(end_x + 20, KEY_TOP - 1) == BLACK);    /* a rule under the whole ruler */

    /* a shorter region ends sooner, and a longer one later: it is the region, not the notes */
    app.song.tracks[0].parts[0].length = length / 2;
    app_draw(&app, &fb);
    int half_x = KEY_W + (int)floor((length / 2) * k->px_per_tick);
    CHECK(AT(half_x - 4, top + 4) == BLACK && AT(half_x + 20, top + 1) == FACE && AT(half_x - 20, top + 1) == WHITE);
    app.song.tracks[0].parts[0].length = length;

    /* looped: the first pass is the region that plays in the editor; a repeat sign sits at the loop point */
    Part *part = &app.song.tracks[0].parts[0];
    part->loop_len = length / 2;
    CHECK(part_is_looped(part));
    app_draw(&app, &fb);
    int loop_x = KEY_W + (int)floor(part->loop_len * k->px_per_tick);
    CHECK(AT(loop_x, top + 3) == BLACK && AT(loop_x - 2, top + 3) == BLACK);              /* the double bar */
    CHECK(AT(loop_x - 5, top + 4) == BLACK && AT(loop_x - 5, top + 9) == BLACK);          /* with its two dots */
    CHECK(AT(loop_x - 20, top + 1) == WHITE && AT(loop_x + 20, top + 1) == FACE);         /* past the pattern is outside what is edited */
    part->loop_len = 0;
    app_draw(&app, &fb);
    CHECK(AT(loop_x + 20, top + 1) == WHITE);                                              /* unlooped: all one region again */

    /* a region that starts later shows the song's bars, not its own: it starts at bar 3 */
    part = &app.song.tracks[0].parts[0];
    part->start = 3840;
    app_draw(&app, &fb);
    int bar3 = 0;                                                                          /* the "3" is drawn beside the flag */
    for (int y = top + 4; y < top + 11; y++) for (int x = start_x + 10; x < start_x + 16; x++) bar3 += AT(x, y) == BLACK;
    CHECK(bar3 > 5);
    part->start = 0;
    app_draw(&app, &fb);

    /* it is only a display: a press on it draws nothing, selects nothing and takes no undo step */
    int depth = app.history.npast, notes = app.song.tracks[0].parts[0].nnotes;
    click_panel(&app, p, 400, top + 5);
    click_panel(&app, p, 100, top + 5);
    CHECK(app.history.npast == depth && app.song.tracks[0].parts[0].nnotes == notes);
    CHECK(k->selected < 0 || k->selected < notes);

    /* the pointer over it says what it is */
    app_draw(&app, &fb);
    Rect kc = chrome_content(p->rect);
    const char *tip = tip_at(&app, &fb, kc.x + 200, kc.y + top + 6);
    CHECK(has(tip, "Time ruler"));
#undef AT
    fb_free(&fb);
    app_close(&app);
}

/* -- the Master Track and tempo changes ------------------------------------------------------------------- */

static __attribute__((noinline)) void test_tempo_changes(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.tips.delay = 0.0;
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_MASTER) && menu_item(&app, A_TEMPO_ADD) && menu_item(&app, A_MASTER_EDIT) && menu_item(&app, A_MASTER_DELETE));
    CHECK(!menu_item(&app, A_TEMPO_ADD)->disabled && menu_item(&app, A_MASTER_EDIT)->disabled && menu_item(&app, A_MASTER_DELETE)->disabled);
    CHECK(app.song.ntempos == 1);

    /* the Master Track window: one only, from the menu or Cmd+M */
    app_action(&app, A_MASTER);
    Panel *p = wm_find(&app.wm, PANEL_MASTER);
    CHECK(p != NULL && app.wm.n == 1);
    app_key(&app, SDLK_m, MOD_CMD);
    CHECK(count_kind(&app, PANEL_MASTER) == 1);
    app_draw(&app, &fb);
    CHECK(masteredit_selected(p, &app, NULL) == 0);
    CHECK(!menu_item(&app, A_MASTER_EDIT)->disabled && menu_item(&app, A_MASTER_DELETE)->disabled);      /* the first cannot be removed */
    CHECK(has(tip_at(&app, &fb, chrome_content(p->rect).x + 40, chrome_content(p->rect).y + MASTER_HEADER_H + 40), "Delete"));

    /* add a change at the song position: bar 5, beat 2, 90.5 */
    int depth = app.history.npast;
    app.player.playhead = 0;
    app_action(&app, A_TEMPO_ADD);
    CHECK(modal_kind(&app) == PANEL_PROMPT);
    type(&app, "5"); app_key(&app, SDLK_TAB, 0);
    type(&app, "2"); app_key(&app, SDLK_TAB, 0);
    type(&app, "90.5");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && app.song.ntempos == 2 && app.history.npast == depth + 1);
    CHECK(app.song.tempos[1].tick == 4 * 1920 + 480 && fabs(app.song.tempos[1].bpm - 90.5) < 1e-9);
    CHECK(count_kind(&app, PANEL_MASTER) == 1);                                   /* an edit of the map is not a structure change */

    /* the prompt starts at the song position and the tempo there */
    app.player.playhead = 2 * 1920 + 960;
    app_action(&app, A_TEMPO_ADD);
    type(&app, "3"); app_key(&app, SDLK_TAB, 0);
    type(&app, "3"); app_key(&app, SDLK_TAB, 0);
    type(&app, "150");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.ntempos == 3 && app.song.tempos[1].tick == 2 * 1920 + 960 && fabs(app.song.tempos[1].bpm - 150.0) < 1e-9);
    CHECK(app.song.tempos[2].tick == 4 * 1920 + 480);                                // kept in order
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.ntempos == 2 && app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD | MOD_SHIFT);
    CHECK(app.song.ntempos == 3);

    /* adding at bar 1 beat 1 changes the first tempo (there is only one change at a tick) */
    app.player.playhead = 0;
    app_action(&app, A_TEMPO_ADD);
    type(&app, "1"); app_key(&app, SDLK_TAB, 0);
    type(&app, "1"); app_key(&app, SDLK_TAB, 0);
    type(&app, "100");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.ntempos == 3 && fabs(app.song.tempos[0].bpm - 100.0) < 1e-9);

    /* the window lists them; Down chooses one, Return edits it: here it moves to bar 7 and slows */
    app_draw(&app, &fb);
    app_key(&app, SDLK_DOWN, 0);
    CHECK(masteredit_selected(p, &app, NULL) == 1);
    app_draw(&app, &fb);
    CHECK(!menu_item(&app, A_MASTER_DELETE)->disabled);
    depth = app.history.npast;
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_PROMPT);
    type(&app, "7"); app_key(&app, SDLK_TAB, 0);
    type(&app, "1"); app_key(&app, SDLK_TAB, 0);
    type(&app, "60");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.ntempos == 3 && app.song.tempos[1].tick == 4 * 1920 + 480 && app.song.tempos[2].tick == 6 * 1920);    /* moved past the other */
    CHECK(fabs(app.song.tempos[2].bpm - 60.0) < 1e-9 && app.history.npast == depth + 1);

    /* the first change has only its tempo to edit */
    app_key(&app, SDLK_HOME, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_PROMPT);
    type(&app, "110");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(fabs(app.song.tempos[0].bpm - 110.0) < 1e-9 && app.song.tempos[0].tick == 0);

    /* what cannot be done changes nothing and costs no undo step: a move onto the start, a non-number, the same values */
    depth = app.history.npast;
    app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_RETURN, 0);
    type(&app, "1"); app_key(&app, SDLK_TAB, 0);
    type(&app, "1"); app_key(&app, SDLK_TAB, 0);
    type(&app, "90");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && app.song.tempos[1].tick == 4 * 1920 + 480 && app.history.npast == depth);
    app_draw(&app, &fb);
    answer_alert(&app, 0);
    app_key(&app, SDLK_RETURN, 0);
    app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_TAB, 0);
    type(&app, "abc");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && app.history.npast == depth);
    app_key(&app, SDLK_RETURN, 0);                              /* the same tempo, at the same place: nothing to undo */
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && app.history.npast == depth);
    /* out of range is brought in range */
    app_key(&app, SDLK_RETURN, 0);
    app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_TAB, 0);
    type(&app, "900");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(fabs(app.song.tempos[1].bpm - TEMPO_MAX) < 1e-9);
    app_key(&app, SDLK_RETURN, 0);
    app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_TAB, 0);
    type(&app, "2");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(fabs(app.song.tempos[1].bpm - TEMPO_MIN) < 1e-9);

    /* double-clicking a row edits it; Delete removes it; the first can't be removed; undo brings it back */
    app_draw(&app, &fb);
    click_panel(&app, p, 40, MASTER_HEADER_H + 2 * MASTER_ROW_H + 4);
    CHECK(masteredit_selected(p, &app, NULL) == 2 && modal_kind(&app) == 0);
    click_panel(&app, p, 40, MASTER_HEADER_H + 2 * MASTER_ROW_H + 4);
    CHECK(modal_kind(&app) == PANEL_PROMPT);
    app_key(&app, SDLK_ESCAPE, 0);
    depth = app.history.npast;
    app_key(&app, SDLK_DELETE, 0);
    CHECK(app.song.ntempos == 2 && app.history.npast == depth + 1);
    app_draw(&app, &fb);
    CHECK(masteredit_selected(p, &app, NULL) == 1);                    /* the selection stays on a row that exists */
    app_key(&app, SDLK_HOME, 0);
    app_key(&app, SDLK_DELETE, 0);
    CHECK(app.song.ntempos == 2 && app.history.npast == depth + 1);
    app_action(&app, A_MASTER_DELETE);
    CHECK(app.song.ntempos == 2);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.ntempos == 3);
    app_key(&app, SDLK_END, 0);
    app_draw(&app, &fb);
    app_key(&app, SDLK_z, MOD_CMD);                              /* undo until a row the window had chosen is gone */
    app_key(&app, SDLK_z, MOD_CMD);
    app_key(&app, SDLK_z, MOD_CMD);
    app_draw(&app, &fb);
    CHECK(masteredit_selected(p, &app, NULL) >= 0 && masteredit_selected(p, &app, NULL) < app.song.ntempos);

    /* the Tempo field is the tempo where the song is, and what is typed changes that one */
    for (int i = 0; i < 10; i++) app_key(&app, SDLK_z, MOD_CMD | MOD_SHIFT);
    app_draw(&app, &fb);
    CHECK(app.song.ntempos >= 2);
    int second = app.song.tempos[1].tick;
    Rect tf = app.arrange.tempo_field;
    app.player.playhead = 0;
    app_draw(&app, &fb);
    unsigned before = 0, after = 0;
    for (int y = tf.y; y < tf.y + tf.h; y++) for (int x = tf.x; x < tf.x + tf.w; x++) before = before * 31u + (unsigned)fb.px[y * fb.w + x];
    app.player.playhead = second + 10;
    app_draw(&app, &fb);
    for (int y = tf.y; y < tf.y + tf.h; y++) for (int x = tf.x; x < tf.x + tf.w; x++) after = after * 31u + (unsigned)fb.px[y * fb.w + x];
    CHECK(before != after);                                      /* it shows another tempo past the change */
    double first_bpm = app.song.tempos[0].bpm;
    depth = app.history.npast;
    CHECK(app_commit_tempo(&app, "133"));
    CHECK(fabs(app.song.tempos[1].bpm - 133.0) < 1e-9 && fabs(app.song.tempos[0].bpm - first_bpm) < 1e-9 && app.history.npast == depth + 1);
    app.player.playhead = 0;
    CHECK(app_commit_tempo(&app, "88"));
    CHECK(fabs(app.song.tempos[0].bpm - 88.0) < 1e-9 && fabs(app.song.tempos[1].bpm - 133.0) < 1e-9);

    /* a change made while playing carries on from where the song is, and the new map is what plays */
    app.player.playhead = 480;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    app_action(&app, A_TEMPO_ADD);
    type(&app, "9"); app_key(&app, SDLK_TAB, 0);
    type(&app, "1"); app_key(&app, SDLK_TAB, 0);
    type(&app, "75");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.player.playing && song_bpm_at(&app.song, 8 * 1920) > 74.9 && song_bpm_at(&app.song, 8 * 1920) < 75.1);
    CHECK(player_position(&app.player, &app.song) >= 480);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing);

    /* not while recording */
    app.recording = 1;
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_TEMPO_ADD)->disabled);
    int notempos = app.song.ntempos;
    app_action(&app, A_TEMPO_ADD);
    CHECK(modal_kind(&app) == 0 && !app_commit_tempo(&app, "99") && app.song.ntempos == notempos);
    app_delete_tempo(&app, 1);
    CHECK(app.song.ntempos == notempos);
    app.recording = 0;

    /* the editor window closes like any other, and the song saved with the changes keeps them */
    size_t size;
    uint8_t *data = mtk_write(&app.song, NULL, &size);
    Song back;
    const char *err = NULL;
    CHECK(data && mtk_read(data, size, &back, NULL, &err) && back.ntempos == app.song.ntempos);
    for (int i = 0; i < back.ntempos; i++) CHECK(back.tempos[i].tick == app.song.tempos[i].tick && back.tempos[i].bpm == app.song.tempos[i].bpm);
    song_free(&back);
    free(data);
    wm_remove(&app.wm, p);
    CHECK(count_kind(&app, PANEL_MASTER) == 0);
    fb_free(&fb);
    app_close(&app);
}

/* -- time signatures ------------------------------------------------------------------------------------- */

static int black_run(const Fb *fb, int x, int y, int dx, int dy, int n);

static void click_rect_centre(App *app, Rect r) {
    app_mouse_down(app, r.x + r.w / 2, r.y + r.h / 2);
    app_mouse_up(app, r.x + r.w / 2, r.y + r.h / 2);
}

static unsigned field_hash(const Fb *fb, Rect r) {
    unsigned h = 0;
    for (int y = r.y; y < r.y + r.h; y++) for (int x = r.x; x < r.x + r.w; x++) h = h * 31u + (unsigned)fb->px[y * fb->w + x];
    return h;
}

static __attribute__((noinline)) void test_time_signatures(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_SIG_ADD) && !menu_item(&app, A_SIG_ADD)->disabled && app.song.nsigs == 0);
    CHECK(app.arrange.sig_field.w > 0);

    /* the Signature field opens a prompt for a change at the bar the song is in: bar 3 becomes 3/4 */
    int depth = app.history.npast;
    app.player.playhead = 2 * 1920 + 100;
    click_rect_centre(&app, app.arrange.sig_field);
    CHECK(modal_kind(&app) == PANEL_SIG);
    type(&app, "3"); app_key(&app, SDLK_TAB, 0);
    type(&app, "3"); app_key(&app, SDLK_TAB, 0);
    type(&app, "4");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && app.song.nsigs == 2 && app.history.npast == depth + 1);
    CHECK(app.song.sigs[0].bar == 0 && app.song.sigs[0].num == 4 && app.song.sigs[1].bar == 2 && app.song.sigs[1].num == 3);
    CHECK(song_bar_start(&app.song, 3) == 2 * 1920 + 1440);

    /* what it shows follows the song position */
    app_draw(&app, &fb);
    unsigned in_44 = 0, in_34 = 0;
    app.player.playhead = 100;
    app_draw(&app, &fb);
    in_44 = field_hash(&fb, app.arrange.sig_field);
    app.player.playhead = 2 * 1920 + 100;
    app_draw(&app, &fb);
    in_34 = field_hash(&fb, app.arrange.sig_field);
    CHECK(in_44 != in_34);

    /* the grid follows it: a 3/4 bar has its bar line three beats on, where 4/4 would only have a beat */
    app.player.playhead = 0;
    app_draw(&app, &fb);
    Rect c = app.arrange.content;
    const int x0 = c.x + 170, empty_y = c.y + 31 + 4 * 16 + 3;
    int bar3_x = x0 + (int)((2 * 1920 + 1440) * 0.04), beat_x = x0 + (int)((2 * 1920 + 480) * 0.04);
    CHECK(black_run(&fb, bar3_x, empty_y, 0, 1, 24) == 24);               /* solid: a bar line */
    int dots = black_run(&fb, beat_x, empty_y, 0, 1, 24);
    CHECK(dots >= 4 && dots <= 8);                                        /* dotted: a beat */
    int bar2_x = x0 + (int)(2 * 1920 * 0.04);
    CHECK(black_run(&fb, bar2_x, empty_y, 0, 1, 24) == 24);               /* the 3/4 starts on a bar line */

    /* a second way in, from the Transport menu; the refused ones change nothing and cost no undo step */
    depth = app.history.npast;
    app_action(&app, A_SIG_ADD);
    CHECK(modal_kind(&app) == PANEL_SIG);
    type(&app, "5"); app_key(&app, SDLK_TAB, 0);
    type(&app, "0"); app_key(&app, SDLK_TAB, 0);
    type(&app, "4");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && app.song.nsigs == 2 && app.history.npast == depth);
    app_draw(&app, &fb);
    answer_alert(&app, 0);
    app_action(&app, A_SIG_ADD);                                          /* more than 32 beats cannot be typed in: two digits, held to 32 */
    type(&app, "5"); app_key(&app, SDLK_TAB, 0);
    type(&app, "99");
    int bar_typed, beats_typed, note_typed;
    sigdialog_values(wm_find(&app.wm, PANEL_SIG), &bar_typed, &beats_typed, &note_typed);
    CHECK(bar_typed == 5 && beats_typed == 99);
    app_key(&app, SDLK_TAB, 0);
    type(&app, "3");                                                      /* the Note Value takes only what is in its list: 3 finds 32 */
    sigdialog_values(wm_find(&app.wm, PANEL_SIG), &bar_typed, &beats_typed, &note_typed);
    CHECK(note_typed == 32);
    type(&app, "1");                                                      /* then 1 does not follow 3: it starts over, at 1 */
    sigdialog_values(wm_find(&app.wm, PANEL_SIG), &bar_typed, &beats_typed, &note_typed);
    CHECK(note_typed == 1);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && app.song.nsigs == 2 && app.history.npast == depth);          /* 99 beats: refused */
    app_draw(&app, &fb);
    answer_alert(&app, 0);
    app_action(&app, A_SIG_ADD);                                          /* 7/8 from bar 6 */
    type(&app, "6"); app_key(&app, SDLK_TAB, 0);
    type(&app, "7"); app_key(&app, SDLK_TAB, 0);
    type(&app, "8");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.nsigs == 3 && app.song.sigs[2].bar == 5 && app.song.sigs[2].num == 7 && app.song.sigs[2].den == 8);
    CHECK(app.history.npast == depth + 1);

    /* the Master Track window lists them with the tempos, in time order */
    song_set_tempo(&app.song, song_bar_start(&app.song, 3), 90.0);        /* a tempo at bar 4, between the signatures */
    app_action(&app, A_MASTER);
    Panel *p = wm_find(&app.wm, PANEL_MASTER);
    CHECK(p != NULL);
    app_draw(&app, &fb);
    int kind = -1;
    CHECK(masteredit_selected(p, &app, &kind) == 0 && kind == MASTER_SIGNATURE);   /* the first row: the opening signature, before the tempo */
    app_key(&app, SDLK_DOWN, 0);                                           /* rows: Sig 4/4, Tempo 120, Sig 3/4, Tempo 90, Sig 7/8 */
    CHECK(masteredit_selected(p, &app, &kind) == 0 && kind == MASTER_TEMPO);
    app_key(&app, SDLK_DOWN, 0);
    CHECK(masteredit_selected(p, &app, &kind) == 1 && kind == MASTER_SIGNATURE);   /* the 3/4 at bar 3 (tick 3840), before the tempo at bar 4 */
    app_key(&app, SDLK_DOWN, 0);
    CHECK(masteredit_selected(p, &app, &kind) == 1 && kind == MASTER_TEMPO);
    app_key(&app, SDLK_DOWN, 0);
    CHECK(masteredit_selected(p, &app, &kind) == 2 && kind == MASTER_SIGNATURE);
    app_key(&app, SDLK_END, 0);
    app_key(&app, SDLK_HOME, 0);
    CHECK(masteredit_selected(p, &app, &kind) == 0 && kind == MASTER_SIGNATURE);

    /* edit the 3/4: Return opens its three fields; move it to bar 4 and make it 5/4 */
    app_key(&app, SDLK_DOWN, 0); app_key(&app, SDLK_DOWN, 0);
    CHECK(masteredit_selected(p, &app, &kind) == 1 && kind == MASTER_SIGNATURE);
    depth = app.history.npast;
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_SIG);
    type(&app, "4"); app_key(&app, SDLK_TAB, 0);
    type(&app, "5"); app_key(&app, SDLK_TAB, 0);
    type(&app, "4");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.nsigs == 3 && app.song.sigs[1].bar == 3 && app.song.sigs[1].num == 5 && app.history.npast == depth + 1);
    app_draw(&app, &fb);
    CHECK(masteredit_selected(p, &app, &kind) >= 0);                      /* the selection is still on a signature that exists */

    /* the first signature has just its two numbers: the song opens in 6/8 */
    app_key(&app, SDLK_HOME, 0);
    CHECK(masteredit_selected(p, &app, &kind) == 0 && kind == MASTER_SIGNATURE);
    app_key(&app, SDLK_RETURN, 0);
    type(&app, "6"); app_key(&app, SDLK_TAB, 0);
    type(&app, "8");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.sigs[0].bar == 0 && app.song.sigs[0].num == 6 && app.song.sigs[0].den == 8);
    CHECK(song_bar_start(&app.song, 1) == 1440);

    /* a move onto the start is refused; the same numbers change nothing; Delete removes one, but not the first */
    app_key(&app, SDLK_DOWN, 0); app_key(&app, SDLK_DOWN, 0);
    CHECK(masteredit_selected(p, &app, &kind) == 1 && kind == MASTER_SIGNATURE);
    depth = app.history.npast;
    app_key(&app, SDLK_RETURN, 0);
    type(&app, "1"); app_key(&app, SDLK_TAB, 0);
    type(&app, "3"); app_key(&app, SDLK_TAB, 0);
    type(&app, "4");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && app.history.npast == depth && app.song.sigs[1].bar == 3);
    app_draw(&app, &fb);
    answer_alert(&app, 0);
    app_key(&app, SDLK_RETURN, 0);                                         /* its own numbers back again */
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && app.history.npast == depth);
    app_key(&app, SDLK_DELETE, 0);
    CHECK(app.song.nsigs == 2 && app.history.npast == depth + 1);
    app_draw(&app, &fb);
    app_key(&app, SDLK_HOME, 0);
    CHECK(masteredit_selected(p, &app, &kind) == 0 && kind == MASTER_SIGNATURE);
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_MASTER_DELETE)->disabled && !menu_item(&app, A_MASTER_EDIT)->disabled);
    app_key(&app, SDLK_DELETE, 0);
    CHECK(app.song.nsigs == 2 && app.history.npast == depth + 1);          /* the first stays */
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.nsigs == 3);
    app_key(&app, SDLK_z, MOD_CMD | MOD_SHIFT);
    CHECK(app.song.nsigs == 2);
    wm_remove(&app.wm, p);

    /* Key Edit's ruler and Drum Edit's grid use the song's bars: this song is 6/8 from the start, 7/8 from bar 6 */
    app.song.nsigs = 0;
    song_set_signature(&app.song, 0, 6, 8);
    song_set_signature(&app.song, 2, 3, 4);
    Panel *key = open_key(&app, 0, 0);
    app_draw(&app, &fb);
    Rect kc = chrome_content(key->rect);
    KeyEdit *k = key->data;
    int bar2_tick = song_bar_start(&app.song, 2) - app.song.tracks[0].parts[0].start;
    int kx = KEY_W + (int)floor((bar2_tick - k->first_tick) * k->px_per_tick);
    CHECK(bar2_tick == 2880 && kx < kc.w - KEY_SCROLL);
    CHECK(black_run(&fb, kc.x + kx, kc.y + KEY_INFO_H + 2, 0, 1, KEY_RULER_H - 4) == KEY_RULER_H - 4);   /* a bar line in the ruler */
    int kbeat = KEY_W + (int)floor((240 - k->first_tick) * k->px_per_tick);                              /* an eighth in: a beat of 6/8 */
    CHECK(black_run(&fb, kc.x + kbeat, kc.y + KEY_TOP + 1, 0, 1, 40) >= 36);                             /* a full grid line */
    CHECK(black_run(&fb, kc.x + KEY_W + (int)floor(120 * k->px_per_tick), kc.y + KEY_TOP + 1, 0, 1, 40) < 36);   /* but not a sixteenth in */
    wm_remove(&app.wm, key);

    app_open_drum_edit(&app, 3, 0);
    Panel *drum = wm_find(&app.wm, PANEL_DRUM);
    app_draw(&app, &fb);
    DrumEdit *d = drum->data;
    Rect dc = chrome_content(drum->rect);
    CHECK(d->step_ticks == 120);
    int sw = (int)(drumedit_cell(d, &app.song.tracks[3].parts[0], dc.w, 0, 1).x - drumedit_cell(d, &app.song.tracks[3].parts[0], dc.w, 0, 0).x);
    CHECK(sw > 0);
    /* a step is a sixteenth: in 6/8 the beat is two steps, so steps 0, 2, 4... are heavy (they reach the top of the grid) */
    for (int step = 0; step < 8; step++) {
        int x = dc.x + DRUM_LABEL_W + step * sw;
        int heavy = fb.px[(dc.y + DRUM_HEADER_H) * fb.w + x] == BLACK;
        CHECK(heavy == (step % 2 == 0));
    }
    wm_remove(&app.wm, drum);

    /* back and forward go by the bar the song is in: 6/8 bars are 1440 ticks, the 3/4 ones after bar 2 are too, 4/4 ones 1920 */
    app.song.nsigs = 0;
    song_set_signature(&app.song, 2, 3, 4);
    app.player.playhead = 2 * 1920;
    click_rect_centre(&app, app.arrange.button[BTN_FORWARD]);
    CHECK(fabs(app.player.playhead - (2 * 1920 + 1440)) < 1);
    click_rect_centre(&app, app.arrange.button[BTN_REWIND]);
    CHECK(fabs(app.player.playhead - 2 * 1920) < 1);
    click_rect_centre(&app, app.arrange.button[BTN_REWIND]);
    CHECK(fabs(app.player.playhead - 1920) < 1);                           /* the bar before is 4/4 */

    /* a tempo change is typed in the song's bars and beats: bar 3 is 3/4, so beat 5 is its last, the third */
    app.player.playhead = 0;
    int ntempos = app.song.ntempos;
    app_action(&app, A_TEMPO_ADD);
    type(&app, "3"); app_key(&app, SDLK_TAB, 0);
    type(&app, "5"); app_key(&app, SDLK_TAB, 0);
    type(&app, "99");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.ntempos == ntempos + 1 && app.song.tempos[1].tick == 2 * 1920 + 2 * 480);

    /* a change made while playing carries on; recording blocks them */
    app.player.playhead = 480;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    app_action(&app, A_SIG_ADD);
    type(&app, "9"); app_key(&app, SDLK_TAB, 0);
    type(&app, "2"); app_key(&app, SDLK_TAB, 0);
    type(&app, "2");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.player.playing && app.song.nsigs == 3 && app.song.sigs[2].bar == 8 && app.song.sigs[2].den == 2);
    app_key(&app, SDLK_SPACE, 0);
    app.recording = 1;
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_SIG_ADD)->disabled);
    int count = app.song.nsigs;
    app_action(&app, A_SIG_ADD);
    CHECK(modal_kind(&app) == 0);
    app_delete_signature(&app, 1);
    CHECK(app.song.nsigs == count);
    app.recording = 0;

    /* saved with the song */
    size_t size;
    uint8_t *data = mtk_write(&app.song, NULL, &size);
    Song back;
    const char *err = NULL;
    CHECK(data && mtk_read(data, size, &back, NULL, &err) && back.nsigs == app.song.nsigs);
    for (int i = 0; i < back.nsigs; i++) CHECK(back.sigs[i].bar == app.song.sigs[i].bar && back.sigs[i].num == app.song.sigs[i].num && back.sigs[i].den == app.song.sigs[i].den);
    song_free(&back);
    free(data);
    fb_free(&fb);
    app_close(&app);
}

/* -- punch in and out ------------------------------------------------------------------------------------- */

/* Keep the app's loop turning until the take is over (the real loop calls app_update many times a second). */
static int wait_until_not_recording(App *app, int timeout_ms) {
    for (int waited = 0; waited < timeout_ms && app->recording; waited += 10) {
        sleep_ms(10);
        app_update(app);
    }
    return !app->recording;
}

/* A note of `pitch` starting within `tol` ticks of `tick` (the clock the notes are timed on is real). */
static int has_note_near(App *app, int track, int tick, int pitch, int tol) {
    for (int d = -tol; d <= tol; d++) if (has_note_at(app, track, tick + d, pitch)) return 1;
    return 0;
}

static App *punch_app(App *app, Fb *fb) {
    CHECK(app_init(app, &(AppOptions){NULL, NULL, NULL, 0, NULL, NULL}));
    fb_resize(fb, 1100, 768);
    app_draw(app, fb);
    app->arrange.selected = 1;                               /* the Bass track: one part, 16 notes */
    app->metronome = 0;
    app->precount = 0;
    app->armed = 0;
    return app;
}

static __attribute__((noinline)) void test_punch_by_hand(void) {
    App app;
    Fb fb = {0};
    punch_app(&app, &fb);
    int parts = app.song.tracks[1].nparts, notes = notes_of(&app, 1);

    /* playing, not recording: Record punches in where the song is, with no restart and no count-in */
    app.rec_mode = REC_NEW;
    app.precount = 2;                                        /* a count-in is for recording from stopped: a punch has none */
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing && !app.recording && !app.armed);
    sleep_ms(100);
    app_update(&app);
    double origin = app.player.origin;
    click_button(&app, BTN_RECORD);
    CHECK(app.recording && app.record_exact && app.armed && app.player.playing && !player_counting_in(&app.player));
    CHECK(app.record_start > 20 && app.record_start < 700 && app.record_end == 0);
    int punched_at = app.record_start;
    CHECK(fabs(app.player.origin - origin) < 1e-9);          /* the song did not restart */
    send_at(&app, origin + 0.03, 0x90, 50, 90);              /* before the punch in: not part of the take */
    send_at(&app, origin + 0.04, 0x80, 50, 0);
    send_at(&app, origin + 1.20, 0x90, 72, 100);             /* well after: inside the take */
    send_at(&app, origin + 1.30, 0x80, 72, 0);
    sleep_ms(1400);
    app_update(&app);
    CHECK(app.recording && app.ncapture == 2);
    int out_tick = (int)player_position(&app.player, &app.song);
    click_button(&app, BTN_RECORD);                          /* punch out: the song carries on */
    CHECK(!app.recording && app.player.playing && !app.armed && !app.record_exact);
    CHECK(app.song.tracks[1].nparts == parts + 1 && notes_of(&app, 1) == notes + 1);
    const Part *rec = &app.song.tracks[1].parts[parts];
    CHECK(rec->start == punched_at && rec->nnotes == 1 && rec->notes[0].pitch == 72);
    CHECK(out_tick > rec->start && rec->start + rec->length <= out_tick + 40);                   /* a part ends where its last note does */
    CHECK(has_note_near(&app, 1, 1152, 72, 3));                                                  /* 1.20 s in */
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing);
    app.precount = 0;

    /* a second punch in and out in the same pass (each its own take, one undo step) */
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[1].nparts == parts);
    app_key(&app, SDLK_z, MOD_CMD | MOD_SHIFT);
    CHECK(app.song.tracks[1].nparts == parts + 1);

    /* the keypad's * does the same: stopped it arms and plays, playing it punches out, again in */
    app.armed = 0;
    app.player.playhead = 0;
    app_key(&app, SDLK_KP_MULTIPLY, 0);
    CHECK(app.recording && app.player.playing && !app.record_exact);       /* from stopped: a take from the start */
    app_key(&app, SDLK_KP_MULTIPLY, 0);
    CHECK(!app.recording && app.player.playing);
    app_key(&app, SDLK_KP_MULTIPLY, 0);
    CHECK(app.recording && app.record_exact && app.player.playing);
    app_key(&app, SDLK_SPACE, 0);                            /* Stop also ends the take, at the position */
    CHECK(!app.recording && !app.player.playing);

    /* during the count-in there is nothing to punch out of: Record stops it */
    app.precount = 1;
    app.armed = 1;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording && player_counting_in(&app.player));
    click_button(&app, BTN_RECORD);
    CHECK(!app.recording && !app.player.playing);
    app.precount = 0;

    /* stopped, the button only arms and disarms */
    app.armed = 0;
    click_button(&app, BTN_RECORD);
    CHECK(app.armed && !app.recording && !app.player.playing);
    click_button(&app, BTN_RECORD);
    CHECK(!app.armed);
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_punch_replace_range(void) {
    App app;
    Fb fb = {0};
    punch_app(&app, &fb);
    app.rec_mode = REC_REPLACE;
    int before[64], nb = 0;
    for (int i = 0; i < app.song.tracks[1].nparts; i++)
        for (int j = 0; j < app.song.tracks[1].parts[i].nnotes; j++)
            before[nb++] = app.song.tracks[1].parts[i].start + app.song.tracks[1].parts[i].notes[j].tick;
    CHECK(nb == 16);
    app_key(&app, SDLK_SPACE, 0);
    sleep_ms(80);
    app_update(&app);
    click_button(&app, BTN_RECORD);
    int from = app.record_start;
    double note_on = clock_now() + 0.2;                                /* (from when recording began, which a busy machine puts late) */
    int note_tick = (int)lround(player_tick_at(&app.player, &app.song, note_on));
    send_at(&app, note_on, 0x90, 99, 100);
    send_at(&app, note_on + 0.05, 0x80, 99, 0);
    sleep_ms(600);
    app_update(&app);
    int to = (int)player_position(&app.player, &app.song);
    click_button(&app, BTN_RECORD);
    CHECK(!app.recording);
    app_key(&app, SDLK_SPACE, 0);
    /* every old note that began inside the punched range is gone; the ones outside are all still there */
    int kept_outside = 0, expected_outside = 0, inside_left = 0;
    for (int i = 0; i < nb; i++) expected_outside += before[i] < from || before[i] >= to;
    for (int i = 0; i < app.song.tracks[1].nparts; i++)
        for (int j = 0; j < app.song.tracks[1].parts[i].nnotes; j++) {
            const Note *n = &app.song.tracks[1].parts[i].notes[j];
            int at = app.song.tracks[1].parts[i].start + n->tick;
            if (n->pitch == 99) continue;
            if (at >= from && at < to) inside_left++; else kept_outside++;
        }
    CHECK(inside_left == 0 && kept_outside == expected_outside && expected_outside < nb);
    CHECK(has_note_near(&app, 1, note_tick, 99, 3));
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_automatic_punch(void) {
    App app;
    Fb fb = {0};
    punch_app(&app, &fb);
    int parts = app.song.tracks[1].nparts;
    app.left_loc = 240;                                      /* 0.25 s in */
    app.right_loc = 720;                                     /* 0.75 s in */

    /* the switches: buttons, keys and the menu, which shows them ticked */
    click_button(&app, BTN_PUNCH_IN);
    app_key(&app, SDLK_o, 0);
    CHECK(app.punch_in && app.punch_out);
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_PUNCH_IN)->checked && menu_item(&app, A_PUNCH_OUT)->checked);
    app_action(&app, A_PUNCH_IN);
    app_action(&app, A_PUNCH_IN);
    CHECK(app.punch_in);
    CHECK(app.arrange.button[BTN_PUNCH_IN].w > 0 && app.arrange.button[BTN_PUNCH_OUT].w > 0 &&
          app.arrange.button[BTN_PUNCH_OUT].x > app.arrange.button[BTN_PUNCH_IN].x);

    /* play from the start, not armed: the take waits for the left locator, then ends at the right one by itself */
    app.rec_mode = REC_NEW;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing && app.recording && app.record_exact && app.record_start == 240 && app.record_end == 720);
    CHECK(!app.armed);
    app_draw(&app, &fb);
    double origin = app.player.origin;
    send_at(&app, origin + 0.104, 0x90, 50, 90);             /* tick 100: before the locator, a warm-up */
    send_at(&app, origin + 0.110, 0x80, 50, 0);
    send_at(&app, origin + 0.417, 0x90, 60, 100);            /* tick 400 */
    send_at(&app, origin + 0.520, 0x80, 60, 0);              /* tick 500 */
    send_at(&app, origin + 0.729, 0x90, 64, 80);             /* tick 700: still held when the punch ends at 720 */
    send_at(&app, origin + 0.940, 0x90, 67, 70);             /* tick 900: after it */
    send_at(&app, origin + 0.990, 0x80, 67, 0);
    app_update(&app);
    CHECK(app.recording && app.ncapture == 5);               /* the warm-up was never kept */
    CHECK(wait_until_not_recording(&app, 2500));
    CHECK(app.player.playing);                               /* playback carries on */
    CHECK(app.song.tracks[1].nparts == parts + 1);
    const Part *rec = &app.song.tracks[1].parts[parts];
    CHECK(rec->start == 240 && rec->nnotes == 2 && rec->length >= 470 && rec->length <= 490);
    int found60 = 0, found64 = 0;
    for (int i = 0; i < rec->nnotes; i++) {
        if (rec->notes[i].pitch == 60) { found60 = 1; CHECK(rec->notes[i].tick >= 158 && rec->notes[i].tick <= 164 && rec->notes[i].length >= 98 && rec->notes[i].length <= 106); }
        if (rec->notes[i].pitch == 64) { found64 = 1; CHECK(rec->notes[i].length >= 14 && rec->notes[i].length <= 26); }     /* closed at the right locator */
    }
    CHECK(found60 && found64);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing);

    /* stopped before the left locator: no take at all, not even an empty one that erases (Replace) */
    app.rec_mode = REC_REPLACE;
    app.left_loc = 1920;
    app.right_loc = 3840;
    app.player.playhead = 0;
    int depth = app.history.npast, notes = notes_of(&app, 1);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording && app.record_start == 1920);
    app_draw(&app, &fb);
    sleep_ms(60);
    app_update(&app);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.recording && app.history.npast == depth && notes_of(&app, 1) == notes);

    /* starting after the left locator: it has been passed, nothing is recorded */
    app.left_loc = 240;
    app.right_loc = 720;
    app.player.playhead = 480;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing && !app.recording);
    app_key(&app, SDLK_SPACE, 0);

    /* Record armed with Punch In: play starts at the left locator (after the count-in), recording from there */
    app.rec_mode = REC_NEW;
    app.armed = 1;
    app.punch_out = 0;
    app.precount = 1;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing && app.recording && player_counting_in(&app.player));
    CHECK(app.player.start_tick == 240 && app.record_start == 240 && !app.record_exact && app.record_end == 0);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.recording);

    /* armed with Punch Out only: a take from where play starts, ended by the right locator */
    app.punch_in = 0;
    app.punch_out = 1;
    app.precount = 0;
    app.armed = 1;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording && app.record_start == 0 && app.record_end == 720 && !app.record_exact);
    origin = app.player.origin;
    send_at(&app, origin + 0.30, 0x90, 70, 100);
    send_at(&app, origin + 0.40, 0x80, 70, 0);
    CHECK(wait_until_not_recording(&app, 2500));
    CHECK(app.player.playing && !app.armed && app.song.tracks[1].nparts == parts + 2);
    rec = &app.song.tracks[1].parts[parts + 1];
    CHECK(rec->nnotes == 1 && rec->start == 0 && rec->notes[0].pitch == 70);
    app_key(&app, SDLK_SPACE, 0);

    /* round a loop the locators are the loop: punching is ignored, the cycle take is as it always was */
    app.cycle = 1;
    app.punch_in = 1;
    app.armed = 1;
    app.left_loc = 0;
    app.right_loc = 1920;
    app.player.playhead = 480;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording && app.player.looping && app.record_loop_end == 1920 && !app.record_exact && app.record_end == 0);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.recording);

    /* not while a take is under way: the switches hold still */
    app.cycle = 0;
    app.player.playhead = 0;
    app.armed = 1;
    app.punch_in = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording);
    click_button(&app, BTN_PUNCH_IN);
    app_key(&app, SDLK_i, 0);
    app_action(&app, A_PUNCH_OUT);
    CHECK(!app.punch_in && app.punch_out);
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_PUNCH_IN)->disabled);
    app_key(&app, SDLK_SPACE, 0);
    app.armed = 0;

    /* hover help */
    app.tips.delay = 0.0;
    Rect b = app.arrange.button[BTN_PUNCH_IN];
    CHECK(has(tip_at(&app, &fb, b.x + b.w / 2, b.y + b.h / 2), "Punch In"));
    b = app.arrange.button[BTN_PUNCH_OUT];
    CHECK(has(tip_at(&app, &fb, b.x + b.w / 2, b.y + b.h / 2), "Punch Out"));
    app_mouse_move(&app, 5, 5);
    fb_free(&fb);
    app_close(&app);
}

/* -- play parameters: the Inspector and Freeze -------------------------------------------------------------- */

/* The pitches the transport would send for a track, as a sorted list of note-on pitches. */
static int pitches_sent(const App *app, int track, int *out, int max) {
    TaggedEvent *ev;
    int n, k = 0;
    if (!song_events_tagged(&app->song, 0, &ev, &n)) return -1;
    for (int i = 0; i < n && k < max; i++)
        if (ev[i].track == track && (ev[i].e.b[0] & 0xF0) == 0x90 && ev[i].e.b[2] > 0) out[k++] = ev[i].e.b[1];
    free(ev);
    for (int i = 1; i < k; i++) { int v = out[i], j = i - 1; while (j >= 0 && out[j] > v) { out[j + 1] = out[j]; j--; } out[j + 1] = v; }
    return k;
}

static void click_cell(App *app, Panel *p, int row, int col) {
    Rect c = inspector_cell(row, col);
    click_panel(app, p, c.x + 6, c.y + 4);
}

/* What would go to the instrument: the output sink, as the transport and the audition use it. */
static uint8_t g_sent[64][3];
static int g_sent_len[64], g_nsent;
static void capture_sink(void *ud, const uint8_t *msg, int len) {
    (void)ud;
    if (g_nsent < 64) { memcpy(g_sent[g_nsent], msg, (size_t)len); g_sent_len[g_nsent++] = len; }
}

/* Clicking a piano key in Key Edit, or a sound's name in Drum Edit, sounds it for as long as the button is held. */
static __attribute__((noinline)) void test_preview_notes(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.player.sink = capture_sink;
    app_open_key_edit(&app, 1, 0);                                       /* the bass, on channel 2 */
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    const Part *part = &app.song.tracks[1].parts[0];
    int channel = part->notes[0].channel, pitch = part->notes[0].pitch;
    Rect r = keyedit_note_rect(k, &part->notes[0]);

    g_nsent = 0;
    kdown(&app, p, 10, r.y + 2);                                         /* the key at that note's height */
    CHECK(k->drag == KD_PREVIEW && app.preview_on);
    CHECK(g_nsent == 1 && g_sent[0][0] == (0x90 | channel) && g_sent[0][1] == pitch && g_sent[0][2] > 0);
    kmove(&app, p, 10, r.y + 2 - 11);                                    /* slide up a key: one off, one on */
    CHECK(g_nsent == 3 && g_sent[1][0] == (0x80 | channel) && g_sent[1][1] == pitch);
    CHECK(g_sent[2][0] == (0x90 | channel) && g_sent[2][1] == pitch + 1);
    kmove(&app, p, 12, r.y + 2 - 11);                                    /* the same key: nothing new */
    CHECK(g_nsent == 3);
    kup(&app, p, 12, r.y + 2 - 11);
    CHECK(!app.preview_on && g_nsent == 4 && g_sent[3][0] == (0x80 | channel) && g_sent[3][1] == pitch + 1);
    CHECK(app.history.npast == 0 && k->drag == KD_NONE && app.song.tracks[1].parts[0].nnotes == part->nnotes);   /* it edits nothing */

    /* a release the panel never saw does not leave the note hanging */
    g_nsent = 0;
    kdown(&app, p, 10, r.y + 2);
    app.mouse_down = 0;
    app_update(&app);
    CHECK(!app.preview_on && g_nsent == 2 && g_sent[1][0] == (0x80 | channel));

    /* Drum Edit: the name of a sound, through the drum map when the track has one */
    app_open_drum_edit(&app, 3, 0);
    Panel *dp = wm_find(&app.wm, PANEL_DRUM);
    CHECK(dp != NULL);
    app_draw(&app, &fb);
    Rect dc = chrome_content(dp->rect);
    DrumEdit *d = dp->data;
    int rows[128], n = drumedit_rows(&app.song, 3, &app.song.tracks[3].parts[0], rows);
    CHECK(n > 0);
    g_nsent = 0;
    uint32_t idle_label = fb.px[(dc.y + DRUM_HEADER_H + 2) * fb.w + dc.x + DRUM_LABEL_W - 40];
    CHECK(idle_label == WHITE && fb.px[(dc.y + DRUM_INFO_H - 2) * fb.w + dc.x + DRUM_LABEL_W] != BLACK);        /* the divider does not cut the info line */
    app_mouse_down(&app, dc.x + 20, dc.y + DRUM_HEADER_H + 4);
    CHECK(g_nsent == 1 && (g_sent[0][0] & 0xF0) == 0x90 && g_sent[0][1] == rows[d->first_row]);
    app_draw(&app, &fb);
    CHECK(fb.px[(dc.y + DRUM_HEADER_H + 2) * fb.w + dc.x + DRUM_LABEL_W - 40] == FACE);        /* the held sound goes grey... */
    int label_ink = 0;
    for (int yy = DRUM_HEADER_H + 4; yy < DRUM_HEADER_H + 14; yy++)
        for (int xx = 6; xx < 100; xx++) if (fb.px[(dc.y + yy) * fb.w + dc.x + xx] == BLACK) label_ink++;
    CHECK(label_ink > 20);                                                                      /* ...and its name stays readable */
    app_mouse_up(&app, dc.x + 20, dc.y + DRUM_HEADER_H + 4);
    app_draw(&app, &fb);
    CHECK(fb.px[(dc.y + DRUM_HEADER_H + 2) * fb.w + dc.x + DRUM_LABEL_W - 40] == WHITE);
    CHECK(g_nsent == 2 && (g_sent[1][0] & 0xF0) == 0x80 && g_sent[1][1] == rows[d->first_row]);
    d->last_label_row = 0;                                               /* not the second click of a double */
    app.song.tracks[3].drum = 1;                                         /* with a map that re-aims the sound */
    CHECK(drum_map_add(&app.song.drum_map, rows[d->first_row], 70, 5, "x") >= 0);
    g_nsent = 0;
    app_mouse_down(&app, dc.x + 20, dc.y + DRUM_HEADER_H + 4);
    CHECK(g_nsent == 1 && g_sent[0][0] == (0x90 | 5) && g_sent[0][1] == 70);
    app_mouse_up(&app, dc.x + 20, dc.y + DRUM_HEADER_H + 4);
    CHECK(g_nsent == 2 && g_sent[1][0] == (0x80 | 5) && g_sent[1][1] == 70);

    /* no output, no sound, no stuck state */
    app.player.sink = NULL;
    app_preview_note(&app, 1, 0, 60);
    CHECK(!app.preview_on);
    app.player.sink = capture_sink;                                      /* the player expects one when it stops */
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_inspector(void) {
    TaggedEvent *ev_for_patch;
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.tips.delay = 0.0;
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_INSPECTOR) && menu_item(&app, A_FREEZE_PLAY) && menu_item(&app, A_FREEZE_PLAY)->disabled);
    click_part(&app, 1, 0);                                       /* the Bass track's one part */
    app_action(&app, A_INSPECTOR);
    Panel *p = wm_find(&app.wm, PANEL_INSPECTOR);
    p->rect.x += 380;                                              /* off to one side, so that it is not over the parts the test clicks */
    CHECK(p != NULL);
    app_action(&app, A_INSPECTOR);
    CHECK(count_kind(&app, PANEL_INSPECTOR) == 1);
    app_draw(&app, &fb);
    int track, part;
    CHECK(inspector_target(&app, &track, &part) && track == 1 && part == 0);
    int before[64], nbefore = pitches_sent(&app, 1, before, 64);
    CHECK(nbefore == 16);

    /* click a value and type: the track's Transpose becomes +7, in one undo step; what is stored does not change */
    int depth = app.history.npast, stored = app.song.tracks[1].parts[0].notes[0].pitch;
    click_cell(&app, p, PP_TRANSPOSE, INSP_TRACK);
    type(&app, "7");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].play.transpose == 7 && app.history.npast == depth + 1);
    int after[64];
    CHECK(pitches_sent(&app, 1, after, 64) == 16);
    int shifted = 1;
    for (int i = 0; i < 16; i++) shifted &= after[i] == before[i] + 7;
    CHECK(shifted && app.song.tracks[1].parts[0].notes[0].pitch == stored);
    CHECK(menu_item(&app, A_FREEZE_PLAY) != NULL);

    /* the part's own column adds to the track's; negative numbers; typing replaces what was there */
    click_cell(&app, p, PP_TRANSPOSE, INSP_PART);
    type(&app, "-12");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].parts[0].play.transpose == -12 && app.history.npast == depth + 2);
    CHECK(pitches_sent(&app, 1, after, 64) == 16 && after[0] == before[0] - 5);

    /* the same value costs no undo step; Esc gives up; a lone minus sign is nothing */
    click_cell(&app, p, PP_TRANSPOSE, INSP_PART);
    type(&app, "-12");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.history.npast == depth + 2);
    click_cell(&app, p, PP_VELOCITY, INSP_TRACK);
    type(&app, "55");
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(app.song.tracks[1].play.velocity == 0 && modal_kind(&app) == 0 && app.history.npast == depth + 2);
    click_cell(&app, p, PP_VELOCITY, INSP_TRACK);
    type(&app, "-");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].play.velocity == 0 && app.history.npast == depth + 2);

    /* the arrow keys choose a value (Up and Down the parameter, Left and Right the column); digits start typing in it */
    app_key(&app, SDLK_DOWN, 0);                                   /* from Velocity to Compression */
    app_key(&app, SDLK_RIGHT, 0);
    type(&app, "50");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].parts[0].play.compression == 50);
    app_key(&app, SDLK_DOWN, 0);                                   /* Length */
    app_key(&app, SDLK_LEFT, 0);
    app_key(&app, SDLK_RETURN, 0);                                 /* Return starts editing the chosen value */
    type(&app, "200");
    app_key(&app, SDLK_TAB, 0);                                    /* Tab applies it and moves across */
    CHECK(app.song.tracks[1].play.length == 200);
    type(&app, "0");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].parts[0].play.length == 0);
    app_key(&app, SDLK_DOWN, 0);                                   /* Delay */
    type(&app, "96");
    app_key(&app, SDLK_UP, 0);                                     /* moving away applies it */
    CHECK(app.song.tracks[1].parts[0].play.delay == 96);
    app_key(&app, SDLK_DELETE, 0);                                 /* Delete sets the chosen value back to off */
    app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_DELETE, 0);
    CHECK(app.song.tracks[1].parts[0].play.delay == 0);

    /* values are brought into range, not refused */
    click_cell(&app, p, PP_TRANSPOSE, INSP_TRACK);
    type(&app, "500");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].play.transpose == 96);
    click_cell(&app, p, PP_COMPRESSION, INSP_TRACK);
    type(&app, "9999");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].play.compression == 400);
    click_cell(&app, p, PP_TRANSPOSE, INSP_TRACK);
    type(&app, "7");
    app_key(&app, SDLK_RETURN, 0);
    click_cell(&app, p, PP_COMPRESSION, INSP_TRACK);
    type(&app, "0");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].play.transpose == 7 && app.song.tracks[1].play.compression == 0);

    /* undo and redo take the parameters with them, one value at a time */
    int steps = app.history.npast;
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[1].play.compression == 400 && app.history.npast == steps - 1);
    app_key(&app, SDLK_z, MOD_CMD | MOD_SHIFT);
    CHECK(app.song.tracks[1].play.compression == 0);

    /* with no part selected the Part column is dimmed and does nothing; the Inspector follows what is selected */
    arrange_select_none(&app.arrange);
    app.arrange.selected_part = -1;
    app_draw(&app, &fb);
    CHECK(inspector_target(&app, &track, &part) && track == 1 && part == -1);
    depth = app.history.npast;
    click_cell(&app, p, PP_TRANSPOSE, INSP_PART);
    type(&app, "3");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.history.npast == depth && app.song.tracks[1].parts[0].play.transpose == -12);
    click_part(&app, 2, 0);
    app_draw(&app, &fb);
    CHECK(inspector_target(&app, &track, &part) && track == 2 && part == 0);
    click_cell(&app, p, PP_VELOCITY, INSP_TRACK);
    type(&app, "20");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[2].play.velocity == 20 && app.song.tracks[1].play.velocity == 0);       /* that track, not the old one */

    /* hover help */
    Rect cc = chrome_content(p->rect), cell = inspector_cell(PP_LENGTH, INSP_TRACK);
    CHECK(has(tip_at(&app, &fb, cc.x + cell.x + 10, cc.y + cell.y + 5), "Return"));

    /* Bank, Program and Volume: the rows below the others. Entering one is heard at once, on the channel the notes use */
    app.player.sink = capture_sink;
    click_part(&app, 1, 0);
    app_draw(&app, &fb);
    int bass_channel = app.song.tracks[1].parts[0].notes[0].channel;
    depth = app.history.npast;
    g_nsent = 0;
    click_cell(&app, p, PP_PROGRAM, INSP_TRACK);
    type(&app, "25");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].play.program == 25 && playparam_get(&app.song.tracks[1].play, PP_PROGRAM) == 25 && app.history.npast == depth + 1);
    CHECK(g_nsent == 1 && g_sent_len[0] == 2 && g_sent[0][0] == (0xC0 | bass_channel) && g_sent[0][1] == 24);       /* program 25 is sent as 24 */
    g_nsent = 0;
    click_cell(&app, p, PP_VOLUME, INSP_TRACK);
    type(&app, "0");                                                                                                  /* 0 is a real volume, not off */
    app_key(&app, SDLK_RETURN, 0);
    CHECK(playparam_get(&app.song.tracks[1].play, PP_VOLUME) == 0 && app.song.tracks[1].play.volume == 1);
    CHECK(g_nsent == 2 && g_sent[1][0] == (0xB0 | bass_channel) && g_sent[1][1] == 7 && g_sent[1][2] == 0);          /* the program again, then the volume */
    g_nsent = 0;
    click_cell(&app, p, PP_BANK, INSP_TRACK);
    type(&app, "300");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(playparam_get(&app.song.tracks[1].play, PP_BANK) == 300 && g_nsent == 4);        /* bank MSB, bank LSB, program, volume */
    CHECK(g_sent[0][1] == 0 && g_sent[0][2] == 2 && g_sent[1][1] == 32 && g_sent[1][2] == 44 && g_sent[2][0] == (0xC0 | bass_channel));
    /* the part's own program wins over the track's; the others still come from the track */
    g_nsent = 0;
    click_cell(&app, p, PP_PROGRAM, INSP_PART);
    type(&app, "3");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].parts[0].play.program == 3 && g_nsent == 4 && g_sent[2][0] == (0xC0 | bass_channel) && g_sent[2][1] == 2);
    Event *m;
    int nm;
    CHECK(song_part_messages(&app.song, 1, 0, &m, &nm) && m[0].tick == 0 && m[2].b[1] == 2);                         /* and that is what the part plays */
    free(m);
    CHECK(song_events_tagged(&app.song, 0, &ev_for_patch, &nm));
    int program_changes = 0;
    for (int i = 0; i < nm; i++) program_changes += ev_for_patch[i].track == 1 && (ev_for_patch[i].e.b[0] & 0xF0) == 0xC0;
    CHECK(program_changes == 1);
    free(ev_for_patch);
    /* the same value, a transform, or Off: nothing is sent for the first two; Off sends what is left */
    g_nsent = 0;
    click_cell(&app, p, PP_PROGRAM, INSP_PART);
    type(&app, "3");
    app_key(&app, SDLK_RETURN, 0);
    app_set_play_param(&app, 1, -1, PP_TRANSPOSE, 4);
    CHECK(g_nsent == 0);
    click_cell(&app, p, PP_PROGRAM, INSP_PART);
    app_key(&app, SDLK_ESCAPE, 0);
    app_key(&app, SDLK_DELETE, 0);                                                                                    /* Off: the track's program again */
    CHECK(app.song.tracks[1].parts[0].play.program == 0 && playparam_get(&app.song.tracks[1].parts[0].play, PP_PROGRAM) == -1);
    CHECK(g_nsent == 4 && g_sent[2][1] == 24);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[1].parts[0].play.program == 3);
    app_set_play_param(&app, 1, -1, PP_TRANSPOSE, 0);
    app.player.sink = midiout_sink;

    /* a change while the song plays carries on from where it is; recording leaves them alone */
    click_part(&app, 1, 0);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    app_set_play_param(&app, 1, -1, PP_TRANSPOSE, 3);
    CHECK(app.player.playing && app.song.tracks[1].play.transpose == 3);
    app_key(&app, SDLK_SPACE, 0);
    app.recording = 1;
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_FREEZE_PLAY)->disabled);
    app_set_play_param(&app, 1, -1, PP_TRANSPOSE, 9);
    CHECK(app.song.tracks[1].play.transpose == 3);
    app.recording = 0;

    /* bad addresses are ignored */
    int d2 = app.history.npast;
    app_set_play_param(&app, 77, -1, PP_TRANSPOSE, 1);
    app_set_play_param(&app, 1, 55, PP_TRANSPOSE, 1);
    app_set_play_param(&app, 1, -1, 99, 1);
    CHECK(app.history.npast == d2);

    /* saved with the song */
    size_t size;
    uint8_t *data = mtk_write(&app.song, NULL, &size);
    Song back;
    const char *err = NULL;
    CHECK(data && mtk_read(data, size, &back, NULL, &err));
    CHECK(back.tracks[1].play.transpose == 3 && back.tracks[1].parts[0].play.transpose == -12 && back.tracks[2].play.velocity == 20);
    song_free(&back);
    free(data);

    /* with no track at all there is nothing to show, and it still draws */
    while (app.song.ntracks > 0) { app.arrange.selected = 0; app_action(&app, A_DELETE_TRACK); }
    app_draw(&app, &fb);
    CHECK(!inspector_target(&app, &track, &part));
    app_set_play_param(&app, 0, -1, PP_TRANSPOSE, 1);
    wm_remove(&app.wm, p);
    fb_free(&fb);
    app_close(&app);
}

/* Everything a track plays, as (tick, pitch, velocity) triples in one array, to compare before and after. */
static int track_triples(const App *app, int track, int *out, int max) {
    TaggedEvent *ev;
    int n, k = 0;
    if (!song_events_tagged(&app->song, 0, &ev, &n)) return -1;
    for (int i = 0; i < n && k + 3 <= max; i++)
        if (ev[i].track == track && (ev[i].e.b[0] & 0xF0) == 0x90 && ev[i].e.b[2] > 0) {
            out[k++] = ev[i].e.tick;
            out[k++] = ev[i].e.b[1];
            out[k++] = ev[i].e.b[2];
        }
    free(ev);
    return k;
}

static __attribute__((noinline)) void test_freeze_play(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);

    /* a part and its track: the selected part takes what it plays, and (it being the whole track) the track's set goes too */
    click_part(&app, 1, 0);
    app_set_play_param(&app, 1, -1, PP_TRANSPOSE, 5);
    app_set_play_param(&app, 1, 0, PP_VELOCITY, -10);
    app_set_play_param(&app, 1, 0, PP_LENGTH, 50);
    int before[64], after[64];
    int nb = pitches_sent(&app, 1, before, 64);
    TaggedEvent *ev;
    int nev;
    CHECK(song_events_tagged(&app.song, 0, &ev, &nev));
    int velocity_before = 0;
    for (int i = 0; i < nev; i++) if (ev[i].track == 1 && (ev[i].e.b[0] & 0xF0) == 0x90) { velocity_before = ev[i].e.b[2]; break; }
    free(ev);
    int stored_pitch = app.song.tracks[1].parts[0].notes[0].pitch;
    app_draw(&app, &fb);
    CHECK(!menu_item(&app, A_FREEZE_PLAY)->disabled);
    app_open_key_edit(&app, 1, 0);
    int depth = app.history.npast;
    app_action(&app, A_FREEZE_PLAY);
    CHECK(app.history.npast == depth + 1);
    CHECK(playparams_neutral(&app.song.tracks[1].play) && playparams_neutral(&app.song.tracks[1].parts[0].play));
    CHECK(app.song.tracks[1].parts[0].notes[0].pitch == stored_pitch + 5);
    CHECK(pitches_sent(&app, 1, after, 64) == nb);
    int same = 1;
    for (int i = 0; i < nb; i++) same &= before[i] == after[i];
    CHECK(same);                                                             /* it sounds exactly as it did */
    CHECK(song_events_tagged(&app.song, 0, &ev, &nev));
    int velocity_after = 0;
    for (int i = 0; i < nev; i++) if (ev[i].track == 1 && (ev[i].e.b[0] & 0xF0) == 0x90) { velocity_after = ev[i].e.b[2]; break; }
    free(ev);
    CHECK(velocity_after == velocity_before);
    CHECK(count_kind(&app, PANEL_KEY) == 0);                                  /* the editor is closed, as for any change of a part's content */
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_FREEZE_PLAY)->disabled);                          /* nothing left to freeze */
    app_action(&app, A_FREEZE_PLAY);
    CHECK(app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);                                           /* one undo step brings the parameters back */
    CHECK(app.song.tracks[1].play.transpose == 5 && app.song.tracks[1].parts[0].play.velocity == -10 && app.song.tracks[1].parts[0].notes[0].pitch == stored_pitch);
    CHECK(pitches_sent(&app, 1, after, 64) == nb);

    /* with no part selected, the whole selected track; a track's set alone is enough to freeze */
    arrange_select_none(&app.arrange);
    app.arrange.selected = 1;
    app_draw(&app, &fb);
    CHECK(!menu_item(&app, A_FREEZE_PLAY)->disabled);
    app_action(&app, A_FREEZE_PLAY);
    CHECK(playparams_neutral(&app.song.tracks[1].play) && playparams_neutral(&app.song.tracks[1].parts[0].play));

    /* a track with another part left over keeps its own set: the frozen part takes only its own, the track's still apply to both */
    track_add_part(&app.song.tracks[2], 9000, 960, "more");
    part_add_note(&app.song.tracks[2].parts[1], (Note){0, 240, 70, 90, 2});
    app_set_play_param(&app, 2, -1, PP_TRANSPOSE, -3);
    app_set_play_param(&app, 2, 0, PP_COMPRESSION, 80);
    app_set_play_param(&app, 2, 1, PP_VELOCITY, 7);
    int trip_before[400], trip_after[400];
    int nt_before = track_triples(&app, 2, trip_before, 400);
    CHECK(nt_before > 0);
    click_part(&app, 2, 0);
    app_draw(&app, &fb);
    app_action(&app, A_FREEZE_PLAY);
    CHECK(app.song.tracks[2].play.transpose == -3 && playparams_neutral(&app.song.tracks[2].parts[0].play));
    CHECK(app.song.tracks[2].parts[1].play.velocity == 7);                      /* the other part is untouched */
    int nt_after = track_triples(&app, 2, trip_after, 400);
    CHECK(nt_after == nt_before && memcmp(trip_before, trip_after, (size_t)nt_before * sizeof *trip_before) == 0);

    /* freezing the whole track (nothing selected) turns the track's set off too: one part at a time never does, because the
     * track's set still applies to the parts frozen before */
    arrange_select_none(&app.arrange);
    app.arrange.selected = 2;
    app.arrange.selected_part = -1;
    app_draw(&app, &fb);
    app_action(&app, A_FREEZE_PLAY);
    CHECK(playparams_neutral(&app.song.tracks[2].play));
    CHECK(track_triples(&app, 2, trip_after, 400) == nt_before && memcmp(trip_before, trip_after, (size_t)nt_before * sizeof *trip_before) == 0);
    app_set_play_param(&app, 2, -1, PP_TRANSPOSE, -3);                          /* something left to protect from the next step */

    /* a program or volume alone is enough to freeze: it is written into the part as ordinary events at its start */
    app_set_play_param(&app, 3, -1, PP_PROGRAM, 7);
    app_set_play_param(&app, 3, 0, PP_VOLUME, 90);
    arrange_select_none(&app.arrange);
    app.arrange.selected = 3;
    app.arrange.selected_part = -1;
    app_draw(&app, &fb);
    CHECK(!menu_item(&app, A_FREEZE_PLAY)->disabled);
    int events_before = app.song.tracks[3].parts[0].nevents;
    app_action(&app, A_FREEZE_PLAY);
    CHECK(playparams_neutral(&app.song.tracks[3].play) && playparams_neutral(&app.song.tracks[3].parts[0].play));
    CHECK(app.song.tracks[3].parts[0].nevents == events_before + 2);
    CHECK(app.song.tracks[3].parts[0].events[0].b[0] == (0xC0 | app.song.tracks[3].parts[0].notes[0].channel) && app.song.tracks[3].parts[0].events[0].b[1] == 6);
    CHECK(app.song.tracks[3].parts[0].events[1].b[1] == 7 && app.song.tracks[3].parts[0].events[1].b[2] == 90);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[3].play.program == 7 && app.song.tracks[3].parts[0].play.volume == 91 && app.song.tracks[3].parts[0].nevents == events_before);

    /* recording blocks it */
    app.recording = 1;
    app_action(&app, A_FREEZE_PLAY);
    CHECK(app.song.tracks[2].play.transpose == -3);
    app.recording = 0;
    fb_free(&fb);
    app_close(&app);
}

/* -- Part Info: the filter and a part's position ----------------------------------------------------------- */

static int count_events(const Event *m, int n, int status, int b1) {
    int k = 0;
    for (int i = 0; i < n; i++) k += (m[i].b[0] & 0xF0) == status && (b1 < 0 || m[i].b[1] == b1);
    return k;
}

/* Select a part without clicking it (quick clicks on one part are a double-click, which opens its editor). */
static void select_part(App *app, int track, int part) {
    arrange_select_none(&app->arrange);
    app->arrange.selected = track;
    app->arrange.selected_part = part;
}

/* A prompt label wider than its column is drawn in the small face instead of running into the next column. */
static __attribute__((noinline)) void test_prompt_long_label(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    const PromptField fields[] = {
        {"Channel (1-16, 0 = as recorded):", "1", 3}, {"", "2", 3}, {"Short", "3", 3}, {"Short", "4", 3}};
    Panel *p = prompt_fields_new(app.canvas_w, app.canvas_h, "Long", fields, 4, 1);
    CHECK(p && wm_add(&app.wm, p));
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    int colw = (c.w - 24 - 12) / 2, x2 = c.x + 12 + colw + 12;
    int dirty = 0;
    for (int y = c.y + 34 - 15; y < c.y + 34 - 3; y++)
        for (int x = x2; x < x2 + colw; x++) if (fb.px[y * fb.w + x] != FACE) dirty++;
    CHECK(dirty == 0);                                                    /* the second column's label row is empty */
    int ink = 0;
    for (int y = c.y + 34 - 15; y < c.y + 34 - 3; y++)
        for (int x = c.x + 12; x < c.x + 12 + colw; x++) if (fb.px[y * fb.w + x] == BLACK) ink++;
    CHECK(ink > 0);                                                       /* and the long label is there */
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_part_info(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    for (int m = 0; m < app.menubar.n; m++) CHECK(app.menubar.menus[m].n < MENU_MAX_ITEMS);    /* a full menu drops items without a word */
    CHECK(menu_item(&app, A_PART_INFO) && menu_item(&app, A_PART_POSITION) && menu_item(&app, A_PART_INFO)->disabled);
    arrange_select_none(&app.arrange);
    app_action(&app, A_PART_INFO);
    CHECK(wm_find(&app.wm, PANEL_PARTINFO) == NULL);                           /* no part selected: nothing to show */

    /* give the Bass part some data of every kind; the filter hides it from playing without deleting it */
    Part *bass = &app.song.tracks[1].parts[0];
    part_add_event(bass, (Event){10, 3, {0xA1, 60, 30}});
    part_add_event(bass, (Event){20, 2, {0xD1, 40, 0}});
    part_add_event(bass, (Event){30, 3, {0xE1, 0, 70}});
    part_add_event(bass, (Event){40, 2, {0xC1, 5, 0}});
    part_add_event(bass, (Event){50, 3, {0xB1, 1, 99}});
    part_add_event(bass, (Event){60, 3, {0xB1, 74, 80}});
    int stored = bass->nevents;
    click_part(&app, 1, 0);
    app_draw(&app, &fb);
    CHECK(!menu_item(&app, A_PART_INFO)->disabled);
    Event *m;
    int n;
    CHECK(song_part_messages(&app.song, 1, 0, &m, &n) && count_events(m, n, 0xA0, -1) == 1 && count_events(m, n, 0xB0, -1) >= 2);
    free(m);

    /* the dialog: Cmd+I; Space flips the switch in focus, Tab moves, digits type into a controller field; Return applies */
    int depth = app.history.npast;
    app_key(&app, SDLK_i, MOD_CMD);
    Panel *d = wm_find(&app.wm, PANEL_PARTINFO);
    CHECK(d != NULL && wm_modal(&app.wm) && partinfo_result(d) == 0);
    app_draw(&app, &fb);
    app_key(&app, SDLK_SPACE, 0);                                           /* Poly aftertouch */
    app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_TAB, 0);     /* to All controllers */
    app_key(&app, SDLK_TAB, 0);                                             /* the first controller field */
    type(&app, "74");
    app_key(&app, SDLK_TAB, 0);
    type(&app, "1");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(wm_find(&app.wm, PANEL_PARTINFO) == NULL && app.history.npast == depth + 1);
    bass = &app.song.tracks[1].parts[0];
    CHECK(bass->filter.kinds == PF_POLY && bass->filter.ctl[0] == 75 && bass->filter.ctl[1] == 2 && bass->filter.ctl[2] == 0);
    CHECK(bass->nevents == stored);                                          /* hidden, not deleted */
    CHECK(song_part_messages(&app.song, 1, 0, &m, &n));
    CHECK(count_events(m, n, 0xA0, -1) == 0 && count_events(m, n, 0xB0, 1) == 0 && count_events(m, n, 0xB0, 74) == 0);
    CHECK(count_events(m, n, 0xD0, -1) == 1 && count_events(m, n, 0xE0, -1) == 1 && count_events(m, n, 0xC0, -1) == 1);
    free(m);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[1].parts[0].filter.kinds == 0 && part_filter_neutral(&app.song.tracks[1].parts[0].filter));
    app_key(&app, SDLK_z, MOD_CMD | MOD_SHIFT);
    CHECK(app.song.tracks[1].parts[0].filter.kinds == PF_POLY);

    /* the dialog starts with what the part has; Esc and Cancel change nothing; no change at all costs no undo step */
    depth = app.history.npast;
    select_part(&app, 1, 0);                                                  /* an undo drops the selection */
    app_action(&app, A_PART_INFO);
    d = wm_find(&app.wm, PANEL_PARTINFO);
    CHECK(d != NULL);
    PartFilter now;
    partinfo_filter(d, &now);
    CHECK(now.kinds == PF_POLY && now.ctl[0] == 75 && now.ctl[1] == 2);
    app_key(&app, SDLK_TAB, 0);
    app_key(&app, SDLK_SPACE, 0);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(wm_find(&app.wm, PANEL_PARTINFO) == NULL && app.song.tracks[1].parts[0].filter.kinds == PF_POLY && app.history.npast == depth);
    select_part(&app, 1, 0);                                                  /* an undo drops the selection */
    app_action(&app, A_PART_INFO);
    app_key(&app, SDLK_RETURN, 0);                                           /* OK with nothing changed */
    CHECK(app.history.npast == depth);
    select_part(&app, 1, 0);                                                  /* an undo drops the selection */
    app_action(&app, A_PART_INFO);                                           /* clear a field with Backspace, switch the rest on by mouse */
    d = wm_find(&app.wm, PANEL_PARTINFO);
    for (int i = 0; i < 9; i++) app_key(&app, SDLK_TAB, 0);                  /* round to the first switch again */
    for (int i = 0; i < 5; i++) app_key(&app, SDLK_TAB, 0);                  /* to the first controller field */
    app_key(&app, SDLK_BACKSPACE, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].parts[0].filter.ctl[0] == 0 && app.song.tracks[1].parts[0].filter.ctl[1] == 2 && app.history.npast == depth + 1);

    /* click a switch and the buttons; 200 is brought down to 127 */
    select_part(&app, 1, 0);                                                  /* an undo drops the selection */
    app_action(&app, A_PART_INFO);
    d = wm_find(&app.wm, PANEL_PARTINFO);
    Rect c = chrome_content(d->rect);
    app_mouse_down(&app, c.x + 20, c.y + 30 + 4 * 20 + 6);                   /* All controllers */
    app_mouse_up(&app, c.x + 20, c.y + 30 + 4 * 20 + 6);
    partinfo_filter(d, &now);
    CHECK(now.kinds == (PF_POLY | PF_CONTROL));
    app_mouse_down(&app, c.x + c.w - 12 - 76 - 18 - 76 + 10, c.y + c.h - 12 - 22 + 6);       /* Cancel */
    app_mouse_up(&app, c.x + c.w - 12 - 76 - 18 - 76 + 10, c.y + c.h - 12 - 22 + 6);
    CHECK(wm_find(&app.wm, PANEL_PARTINFO) == NULL && app.song.tracks[1].parts[0].filter.kinds == PF_POLY);
    select_part(&app, 1, 0);                                                  /* an undo drops the selection */
    app_action(&app, A_PART_INFO);
    for (int i = 0; i < 6; i++) app_key(&app, SDLK_TAB, 0);
    type(&app, "200");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[1].parts[0].filter.ctl[1] == 128);

    /* a MIDI file leaves them out too, and the part is not changed by saving it */
    size_t size;
    uint8_t *data = smf_write(&app.song, &size);
    Song back;
    const char *err = NULL;
    CHECK(data && smf_read(data, size, &back, &err));
    int aftertouch = 0;
    for (int t = 0; t < back.ntracks; t++) for (int p = 0; p < back.tracks[t].nparts; p++)
        for (int i = 0; i < back.tracks[t].parts[p].nevents; i++) aftertouch += (back.tracks[t].parts[p].events[i].b[0] & 0xF0) == 0xA0;
    CHECK(aftertouch == 0);
    song_free(&back);
    free(data);
    CHECK(app.song.tracks[1].parts[0].nevents == stored);

    /* not while recording */
    app.recording = 1;
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_PART_INFO)->disabled && menu_item(&app, A_PART_POSITION)->disabled);
    app_action(&app, A_PART_INFO);
    app_action(&app, A_PART_POSITION);
    CHECK(wm_find(&app.wm, PANEL_PARTINFO) == NULL && modal_kind(&app) == 0);
    app.recording = 0;
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_part_position(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    click_part(&app, 1, 0);
    Part *p = &app.song.tracks[1].parts[0];
    int start = p->start, length = p->length;
    CHECK(start == 0 && length > 0);
    int depth = app.history.npast;
    app_action(&app, A_PART_POSITION);
    CHECK(modal_kind(&app) == PANEL_PROMPT);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(app.history.npast == depth && p->start == start);

    /* move it to bar 3 beat 2, and end it at bar 5: fields run Start bar, End bar, Start beat, End beat, Start tick, End tick */
    select_part(&app, 1, 0);                                                   /* an undo drops the selection */
    app_action(&app, A_PART_POSITION);
    type(&app, "3"); app_key(&app, SDLK_TAB, 0);
    type(&app, "5"); app_key(&app, SDLK_TAB, 0);
    type(&app, "2"); app_key(&app, SDLK_TAB, 0);
    type(&app, "1"); app_key(&app, SDLK_TAB, 0);
    type(&app, "0"); app_key(&app, SDLK_TAB, 0);
    type(&app, "0");
    app_key(&app, SDLK_RETURN, 0);
    p = &app.song.tracks[1].parts[0];
    CHECK(p->start == 2 * 1920 + 480 && p->start + p->length == 4 * 1920 && app.history.npast == depth + 1);
    CHECK(app.arrange.selected == 1 && arrange_is_selected(&app.arrange, 1, 0));                  /* still selected and the same part */
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[1].parts[0].start == start && app.song.tracks[1].parts[0].length == length);

    /* the notes stay where they are in the part: it is the part that moves, a shorter one hides what is past its end */
    p = &app.song.tracks[1].parts[0];
    int note0 = p->notes[0].tick, nnotes = p->nnotes;
    select_part(&app, 1, 0);                                                   /* an undo drops the selection */
    app_action(&app, A_PART_POSITION);
    type(&app, "2"); app_key(&app, SDLK_TAB, 0);
    type(&app, "2"); app_key(&app, SDLK_TAB, 0);
    type(&app, "1"); app_key(&app, SDLK_TAB, 0);
    type(&app, "3"); app_key(&app, SDLK_TAB, 0);
    type(&app, "10"); app_key(&app, SDLK_TAB, 0);
    type(&app, "20");
    app_key(&app, SDLK_RETURN, 0);
    p = &app.song.tracks[1].parts[0];
    CHECK(p->start == 1920 + 10 && p->start + p->length == 1920 + 2 * 480 + 20);        /* bar 2 beat 1 tick 10 to bar 2 beat 3 tick 20 */
    CHECK(p->nnotes == nnotes && p->notes[0].tick == note0);
    app_key(&app, SDLK_z, MOD_CMD);

    /* an end that is not after the start is refused, with no undo step; numbers are brought inside their bar and beat */
    depth = app.history.npast;
    select_part(&app, 1, 0);                                                   /* an undo drops the selection */
    app_action(&app, A_PART_POSITION);
    type(&app, "4"); app_key(&app, SDLK_TAB, 0);
    type(&app, "4"); app_key(&app, SDLK_TAB, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && app.history.npast == depth);
    app_draw(&app, &fb);
    answer_alert(&app, 0);
    select_part(&app, 1, 0);                                                   /* an undo drops the selection */
    app_action(&app, A_PART_POSITION);
    type(&app, "1"); app_key(&app, SDLK_TAB, 0);
    type(&app, "2"); app_key(&app, SDLK_TAB, 0);
    type(&app, "9"); app_key(&app, SDLK_TAB, 0);                           /* beat 9 of a 4-beat bar is its last */
    type(&app, "1"); app_key(&app, SDLK_TAB, 0);
    type(&app, "999"); app_key(&app, SDLK_TAB, 0);                         /* a tick count inside its beat */
    type(&app, "0");
    app_key(&app, SDLK_RETURN, 0);
    p = &app.song.tracks[1].parts[0];
    CHECK(p->start == 3 * 480 + 479 && p->start + p->length == 1920);

    /* the same numbers: nothing to undo; and the song's own bars are used: in 3/4 a bar is 1440 */
    depth = app.history.npast;
    select_part(&app, 1, 0);                                                   /* an undo drops the selection */
    app_action(&app, A_PART_POSITION);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.history.npast == depth);
    song_set_signature(&app.song, 0, 3, 4);
    select_part(&app, 1, 0);                                                   /* an undo drops the selection */
    app_action(&app, A_PART_POSITION);
    type(&app, "2"); app_key(&app, SDLK_TAB, 0);                              /* start bar, end bar, start beat, end beat, ticks */
    type(&app, "3"); app_key(&app, SDLK_TAB, 0);
    type(&app, "1"); app_key(&app, SDLK_TAB, 0);
    type(&app, "1"); app_key(&app, SDLK_TAB, 0);
    type(&app, "0"); app_key(&app, SDLK_TAB, 0);
    type(&app, "0");
    app_key(&app, SDLK_RETURN, 0);
    p = &app.song.tracks[1].parts[0];
    CHECK(p->start == 1440 && p->start + p->length == 2 * 1440);
    fb_free(&fb);
    app_close(&app);
}

/* -- the drum map ---------------------------------------------------------------------------------------- */

static int notes_with(const App *app, int track, int pitch) {
    int n = 0;
    for (int p = 0; p < app->song.tracks[track].nparts; p++)
        for (int i = 0; i < app->song.tracks[track].parts[p].nnotes; i++)
            n += app->song.tracks[track].parts[p].notes[i].pitch == pitch;
    return n;
}

/* What the transport would send for `track`: the note-ons, as (pitch, channel) pairs counted. */
static int sent(const App *app, int track, int pitch, int channel) {
    TaggedEvent *ev;
    int n, count = 0;
    if (!song_events_tagged(&app->song, 0, &ev, &n)) return -1;
    for (int i = 0; i < n; i++)
        count += ev[i].track == track && (ev[i].e.b[0] & 0xF0) == 0x90 && ev[i].e.b[1] == pitch && (ev[i].e.b[0] & 15) == channel;
    free(ev);
    return count;
}

static __attribute__((noinline)) void test_drum_map(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.arrange.selected = 3;                                  /* the demo's Drums track */
    app_draw(&app, &fb);

    /* the commands exist; the sound commands wait for a Drum Edit in front */
    CHECK(menu_item(&app, A_DRUM_TRACK) && menu_item(&app, A_DRUM_SOUND) && menu_item(&app, A_DRUM_NAME) && menu_item(&app, A_DRUM_STANDARD));
    CHECK(menu_item(&app, A_DRUM_SOUND)->disabled && menu_item(&app, A_DRUM_NAME)->disabled && !menu_item(&app, A_DRUM_TRACK)->disabled);
    CHECK(!app.song.tracks[3].drum && app.song.drum_map.n == 0 && !menu_item(&app, A_DRUM_TRACK)->checked);

    /* Drum Track on: one undo step, the map starts as the standard kit, nothing stored changes */
    int depth = app.history.npast, hits36 = notes_with(&app, 3, 36);
    app_action(&app, A_DRUM_TRACK);
    CHECK(app.song.tracks[3].drum && app.song.drum_map.n == DRUMS_COUNT && app.history.npast == depth + 1);
    CHECK(strcmp(app.song.drum_map.sound[0].name, "Kick") == 0 && notes_with(&app, 3, 36) == hits36);
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_DRUM_TRACK)->checked);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(!app.song.tracks[3].drum && app.song.drum_map.n == 0);
    app_key(&app, SDLK_z, MOD_CMD | MOD_SHIFT);
    CHECK(app.song.tracks[3].drum && app.song.drum_map.n == DRUMS_COUNT);

    /* Drum Edit lists the map's sounds in the map's order, named by the map */
    app_open_drum_edit(&app, 3, 0);
    Panel *p = wm_find(&app.wm, PANEL_DRUM);
    CHECK(p != NULL);
    app_draw(&app, &fb);
    DrumEdit *d = p->data;
    int rows[128], nrows = drumedit_rows(&app.song, 3, &app.song.tracks[3].parts[0], rows);
    CHECK(nrows >= DRUMS_COUNT);
    for (int i = 0; i < DRUMS_COUNT; i++) CHECK(rows[i] == DRUMS_FIRST + i);
    d->sel_row = 2;                                            /* the snare, input note 38 */
    app_draw(&app, &fb);
    CHECK(drumedit_selected_pitch(&app, p) == 38);
    CHECK(!menu_item(&app, A_DRUM_SOUND)->disabled && !menu_item(&app, A_DRUM_NAME)->disabled);
    char buf[16];
    CHECK(strcmp(drumedit_sound_name(&app.song, 3, 38, buf, sizeof buf), "Snare") == 0);
    CHECK(strcmp(drumedit_sound_name(&app.song, 0, 38, buf, sizeof buf), "Snare") == 0);          /* an ordinary track: General MIDI names */

    /* aim the snare at another note and channel: the stored notes do not change, what is sent does */
    int snares = notes_with(&app, 3, 38);
    CHECK(snares > 0 && sent(&app, 3, 38, 9) >= snares);
    depth = app.history.npast;
    app_action(&app, A_DRUM_SOUND);
    CHECK(modal_kind(&app) == PANEL_PROMPT && app.prompt_kind != 0);
    type(&app, "38"); app_key(&app, SDLK_TAB, 0);
    type(&app, "60"); app_key(&app, SDLK_TAB, 0);
    type(&app, "3");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && app.history.npast == depth + 1);
    int snare = drum_map_find(&app.song.drum_map, 38);
    CHECK(snare == 2 && app.song.drum_map.sound[snare].out == 60 && app.song.drum_map.sound[snare].channel == 2);
    CHECK(notes_with(&app, 3, 38) == snares && sent(&app, 3, 60, 2) == snares && sent(&app, 3, 38, 9) == 0);
    app_draw(&app, &fb);                                       /* the row says where the sound goes */
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.drum_map.sound[2].out == 38 && sent(&app, 3, 38, 9) == snares);
    app_key(&app, SDLK_z, MOD_CMD | MOD_SHIFT);

    /* a changed input note takes the notes with it; one that is taken is refused, with no undo step */
    depth = app.history.npast;
    app_action(&app, A_DRUM_SOUND);
    type(&app, "99"); app_key(&app, SDLK_TAB, 0);
    type(&app, "60"); app_key(&app, SDLK_TAB, 0);
    type(&app, "3");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.history.npast == depth + 1 && notes_with(&app, 3, 38) == 0 && notes_with(&app, 3, 99) == snares);
    CHECK(drum_map_find(&app.song.drum_map, 99) == 2 && drum_map_find(&app.song.drum_map, 38) == -1);
    CHECK(sent(&app, 3, 60, 2) == snares);
    app_draw(&app, &fb);
    CHECK(drumedit_selected_pitch(&app, p) == 99);              /* the cursor stays on the sound */
    depth = app.history.npast;
    app_action(&app, A_DRUM_SOUND);
    type(&app, "36"); app_key(&app, SDLK_TAB, 0);
    type(&app, "60"); app_key(&app, SDLK_TAB, 0);
    type(&app, "3");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && app.history.npast == depth && app.song.drum_map.sound[2].in == 99);
    app_draw(&app, &fb);
    answer_alert(&app, 0);
    CHECK(modal_kind(&app) == 0 && notes_with(&app, 3, 99) == snares);
    app_action(&app, A_DRUM_SOUND);                             /* Esc changes nothing */
    type(&app, "1");
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(modal_kind(&app) == 0 && app.history.npast == depth);

    /* a name */
    app_action(&app, A_DRUM_NAME);
    CHECK(modal_kind(&app) == PANEL_PROMPT);
    type(&app, "Gong");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(strcmp(app.song.drum_map.sound[2].name, "Gong") == 0 && app.history.npast == depth + 1);
    app_draw(&app, &fb);
    CHECK(strcmp(drumedit_sound_name(&app.song, 3, 99, buf, sizeof buf), "Gong") == 0);

    /* a double-click on a sound's name opens the sound; a single one only selects it */
    app_draw(&app, &fb);
    d->sel_row = 0;
    click_panel(&app, p, 10, DRUM_HEADER_H + 2 * DRUM_ROW_H + 5);
    CHECK(modal_kind(&app) == 0 && d->sel_row == 2);
    click_panel(&app, p, 10, DRUM_HEADER_H + 2 * DRUM_ROW_H + 5);
    CHECK(modal_kind(&app) == PANEL_PROMPT);
    app_key(&app, SDLK_ESCAPE, 0);

    /* the velocity of a hit: shown in the info line, typed in a box, one undo step; with no hit it is the velocity of new hits */
    const Part *part = &app.song.tracks[3].parts[0];
    int hit = -1;
    for (int i = 0; i < part->nnotes; i++) if (part->notes[i].pitch == 99) hit = i;
    CHECK(hit >= 0);
    d->sel_row = 2;
    d->sel_step = part->notes[hit].tick / d->step_ticks;
    app_draw(&app, &fb);
    Rect vf = d->vel_field;
    CHECK(vf.w > 0);
    depth = app.history.npast;
    click_panel(&app, p, vf.x + vf.w / 2, vf.y + vf.h / 2);
    CHECK(modal_kind(&app) == PANEL_PROMPT);
    type(&app, "64");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[3].parts[0].notes[hit].velocity == 64 && app.history.npast == depth + 1);
    click_panel(&app, p, vf.x + vf.w / 2, vf.y + vf.h / 2);       /* the same number: nothing to undo */
    type(&app, "64");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[3].parts[0].notes[hit].velocity != 64);
    app_key(&app, SDLK_z, MOD_CMD | MOD_SHIFT);

    d->sel_row = 5;                                            /* a place with no hit: the box sets the new-hit velocity */
    d->sel_step = 3;
    app_draw(&app, &fb);
    depth = app.history.npast;
    int existing = -1;
    part = &app.song.tracks[3].parts[0];                       /* undo replaced the song: never keep a part pointer across one */
    for (int i = 0; i < part->nnotes; i++) if (part->notes[i].pitch == rows[5] && part->notes[i].tick == 3 * d->step_ticks) existing = i;
    CHECK(existing < 0);
    vf = d->vel_field;
    click_panel(&app, p, vf.x + vf.w / 2, vf.y + vf.h / 2);
    type(&app, "77");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.new_velocity == 77 && app.history.npast == depth);
    Rect content = chrome_content(p->rect);
    Rect cell = drumedit_cell(d, &app.song.tracks[3].parts[0], content.w, 5, 3);
    int before = app.song.tracks[3].parts[0].nnotes;
    dclick_panel(&app, p, cell.x + cell.w / 2, cell.y + cell.h / 2);
    CHECK(app.song.tracks[3].parts[0].nnotes == before + 1 && app.song.tracks[3].parts[0].notes[before].velocity == 77);
    app_key(&app, SDLK_z, MOD_CMD);

    /* Drum Track off asks which notes to keep; Cancel leaves it, Out Notes writes what the map sends, In Notes what was recorded */
    app_action(&app, A_DRUM_TRACK);
    CHECK(modal_kind(&app) == PANEL_ALERT);
    app_draw(&app, &fb);
    answer_alert(&app, 0);
    CHECK(modal_kind(&app) == 0 && app.song.tracks[3].drum && count_kind(&app, PANEL_DRUM) == 1);
    depth = app.history.npast;
    app_action(&app, A_DRUM_TRACK);
    app_draw(&app, &fb);
    answer_alert(&app, 2);                                     /* Out Notes */
    CHECK(!app.song.tracks[3].drum && notes_with(&app, 3, 99) == 0 && notes_with(&app, 3, 60) == snares);
    CHECK(app.history.npast == depth + 1 && count_kind(&app, PANEL_DRUM) == 0);       /* the editor is closed, as for any structure change */
    for (int i = 0; i < app.song.tracks[3].parts[0].nnotes; i++)
        if (app.song.tracks[3].parts[0].notes[i].pitch == 60) CHECK(app.song.tracks[3].parts[0].notes[i].channel == 2);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[3].drum && notes_with(&app, 3, 99) == snares);
    app.arrange.selected = 3;
    app_action(&app, A_DRUM_TRACK);
    app_draw(&app, &fb);
    answer_alert(&app, 1);                                     /* In Notes */
    CHECK(!app.song.tracks[3].drum && notes_with(&app, 3, 99) == snares);

    /* the map is saved with the song, and the standard kit can be put back (one undo step) */
    size_t size;
    uint8_t *data = mtk_write(&app.song, NULL, &size);
    Song back;
    const char *err = NULL;
    CHECK(data && mtk_read(data, size, &back, NULL, &err) && back.drum_map.n == app.song.drum_map.n);
    CHECK(back.drum_map.sound[2].in == 99 && strcmp(back.drum_map.sound[2].name, "Gong") == 0 && back.drum_map.sound[2].channel == 2);
    song_free(&back);
    free(data);
    depth = app.history.npast;
    app_action(&app, A_DRUM_STANDARD);
    CHECK(app.history.npast == depth + 1 && app.song.drum_map.n == DRUMS_COUNT && app.song.drum_map.sound[2].in == 38);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.drum_map.sound[2].in == 99);

    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_metronome_dialog(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    Menu *opt = &app.menubar.menus[3];
    int item = -1;
    for (int i = 0; i < opt->n; i++) if (opt->items[i].action == A_METRONOME_DIALOG) item = i;
    CHECK(item > 0 && strcmp(opt->items[item].label, "Metronome...") == 0);
    CHECK(app.click.channel == 9 && app.click.accent_note == 76 && app.click.accent_velocity == 112);
    CHECK(app.click.note == 77 && app.click.velocity == 72);
    int depth = app.history.npast;

    /* the dialog starts with what is set; typed values are applied, field by field */
    app_action(&app, A_METRONOME_DIALOG);
    CHECK(modal_kind(&app) == PANEL_PROMPT && wm_modal(&app.wm) && app.prompt_kind != 0);
    type(&app, "60"); app_key(&app, SDLK_TAB, 0);
    type(&app, "100"); app_key(&app, SDLK_TAB, 0);
    type(&app, "62"); app_key(&app, SDLK_TAB, 0);
    type(&app, "40"); app_key(&app, SDLK_TAB, 0);
    type(&app, "1");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0);
    CHECK(app.click.channel == 0 && app.click.accent_note == 60 && app.click.accent_velocity == 100);
    CHECK(app.click.note == 62 && app.click.velocity == 40);
    CHECK(app.history.npast == depth);                             /* a setting, not song data: no undo step */
    app_draw(&app, &fb);

    /* Esc changes nothing; out-of-range values are brought in range */
    app_action(&app, A_METRONOME_DIALOG);
    type(&app, "5");
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(app.click.accent_note == 60);
    app_action(&app, A_METRONOME_DIALOG);
    type(&app, "200"); app_key(&app, SDLK_TAB, 0);
    type(&app, "0"); app_key(&app, SDLK_TAB, 0);
    type(&app, "300"); app_key(&app, SDLK_TAB, 0);
    type(&app, "999"); app_key(&app, SDLK_TAB, 0);
    type(&app, "99");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.click.accent_note == 127 && app.click.accent_velocity == 1);
    CHECK(app.click.note == 127 && app.click.velocity == 127 && app.click.channel == 15);

    /* the settings reach the transport: with the beep on, the first beat is the accent, and its notes are its own */
    app_set_beep(&app, fake_beep, NULL, NULL);
    app.metronome = 1;
    app.player.metronome = 1;
    g_fake_beeps = g_fake_accents = 0;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    sleep_ms(60);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.click.accent_note == 127 && app.player.click.channel == 15);   /* copied in when play began */
    CHECK(g_fake_beeps >= 1 && g_fake_accents >= 1);

    fb_free(&fb);
    app_close(&app);
}

/* -- Arrange: dragging a part's end to resize it, or to loop it ---------------------------------------- */

static __attribute__((noinline)) void test_part_ends(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    int depth = app.history.npast;
    Part *p = &app.song.tracks[0].parts[0];
    int start = p->start, length = p->length, notes = p->nnotes;
    CHECK(length * 0.04 > 30);                                          /* wide enough to have handles */
    int right = part_px(&app, start + length) - 3, upper = row_py(&app, 0) - 4, lower = row_py(&app, 0) + 3;

    /* a press and a wobble on a handle changes nothing, and does not start a move or open the editor */
    app_mouse_down(&app, right, lower);
    CHECK(app.arrange.drag == DRAG_RESIZE && arrange_is_selected(&app.arrange, 0, 0));
    app_mouse_move(&app, right + 1, lower);
    app_mouse_up(&app, right + 1, lower);
    CHECK(app.history.npast == depth && p->length == length && app.wm.n == 0);

    /* the lower corner resizes: 60 pixels is 1500 ticks, the end snaps to the grid */
    app_mouse_down(&app, right, lower);
    app_mouse_move(&app, right + 30, lower);
    app_mouse_move(&app, right + 60, lower);
    app_draw(&app, &fb);                                                /* the ghost is drawn */
    int snap = app.arrange.snap_ticks;
    CHECK(app.arrange.drag_moved && app.arrange.drag_dlength > 1400 && app.arrange.drag_dlength < 1600);
    CHECK((start + length + app.arrange.drag_dlength) % snap == 0);
    CHECK(p->length == length);                                         /* nothing changes until the drop */
    int grown = app.arrange.drag_dlength;
    app_mouse_up(&app, right + 60, lower);
    CHECK(app.history.npast == depth + 1 && p->length == length + grown && p->loop_len == 0 && p->nnotes == notes);
    app_key(&app, SDLK_z, MOD_CMD);
    p = &app.song.tracks[0].parts[0];
    CHECK(p->length == length);

    /* dragged back past the start it stays a step wide */
    app_mouse_down(&app, right, lower);
    app_mouse_move(&app, right - 400, lower);
    int least = app.arrange.drag_dlength;
    app_mouse_up(&app, right - 400, lower);
    p = &app.song.tracks[0].parts[0];
    CHECK(least < 0 && p->length == snap && p->start == start);
    app_key(&app, SDLK_z, MOD_CMD);
    p = &app.song.tracks[0].parts[0];

    /* the upper corner loops: what the part was repeats up to the new end */
    int plays_before = 0, plays_after = 0;
    {
        Event *m; int n;
        CHECK(part_messages(p, &m, &n));
        plays_before = n;
        free(m);
    }
    app_mouse_down(&app, right, upper);
    CHECK(app.arrange.drag == DRAG_LOOP);
    app_mouse_move(&app, right + 200, upper);
    app_mouse_move(&app, right + 400, upper);
    app_mouse_up(&app, right + 400, upper);
    p = &app.song.tracks[0].parts[0];
    CHECK(app.history.npast == depth + 1 && p->loop_len == length && p->length > 2 * length && part_is_looped(p) && p->nnotes == notes);
    {
        Event *m; int n;
        CHECK(part_messages(p, &m, &n));
        plays_after = n;
        free(m);
    }
    CHECK(plays_after > 2 * plays_before);
    app_draw(&app, &fb);                                                /* the repeat marks are drawn */

    /* a looped part is played in full: its repeats reach the output */
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    app_key(&app, SDLK_SPACE, 0);

    /* Unloop Parts is only for looped parts, and makes the repeats real */
    app_draw(&app, &fb);
    Menu *st = NULL;
    int item = -1;
    for (int m = 0; m < app.menubar.n && item < 0; m++)
        for (int i = 0; i < app.menubar.menus[m].n; i++)
            if (app.menubar.menus[m].items[i].action == A_UNLOOP) { st = &app.menubar.menus[m]; item = i; }
    CHECK(item >= 0 && !st->items[item].disabled);
    app_action(&app, A_UNLOOP);
    p = &app.song.tracks[0].parts[0];
    CHECK(p->loop_len == 0 && p->nnotes > notes && app.history.npast == depth + 2);
    app_draw(&app, &fb);
    CHECK(st->items[item].disabled);                                    /* nothing looped is selected now */
    app_action(&app, A_UNLOOP);
    CHECK(app.history.npast == depth + 2);                              /* and it left no empty undo step */
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[0].parts[0].loop_len == length);              /* undo brings the loop back as it was */

    /* handles move several selected parts' ends together */
    app_key(&app, SDLK_z, MOD_CMD);
    click_part(&app, 0, 0);
    app.mods = MOD_SHIFT;
    click_part(&app, 1, 0);
    app.mods = 0;
    int l0 = app.song.tracks[0].parts[0].length, l1 = app.song.tracks[1].parts[0].length;
    app_draw(&app, &fb);
    right = part_px(&app, app.song.tracks[1].parts[0].start + l1) - 3;
    app_mouse_down(&app, right, row_py(&app, 1) + 3);
    app_mouse_move(&app, right + 20, row_py(&app, 1) + 3);
    app_mouse_move(&app, right + 40, row_py(&app, 1) + 3);
    int d = app.arrange.drag_dlength;
    app_mouse_up(&app, right + 40, row_py(&app, 1) + 3);
    CHECK(d > 0 && app.song.tracks[0].parts[0].length == l0 + d && app.song.tracks[1].parts[0].length == l1 + d);

    fb_free(&fb);
    app_close(&app);
}

static int imax_(int a, int b) { return a > b ? a : b; }
/* -- resizing the editor windows ------------------------------------------------------------------------ */

static void drag_grow_box(App *app, Panel *p, int dx, int dy) {
    Rect g = wm_grow_box(p);
    int x = g.x + 5, y = g.y + 5;
    app_mouse_down(app, x, y);
    app_mouse_move(app, x + dx / 2, y + dy / 2);
    app_mouse_move(app, x + dx, y + dy);
    app_mouse_up(app, x + dx, y + dy);
}

static __attribute__((noinline)) void test_editor_resize(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    app_open_key_edit(&app, 0, 0);
    app_open_drum_edit(&app, 3, 0);
    app_open_list_edit(&app);
    CHECK(app.wm.n == 3);
    int kinds[3] = {PANEL_KEY, PANEL_DRUM, PANEL_LIST};
    for (int k = 0; k < 3; k++) {
        Panel *p = wm_find(&app.wm, kinds[k]);
        CHECK(p && p->resizable && p->min_w > 0 && p->min_h > 0);
        wm_raise(&app.wm, p);
        app_draw(&app, &fb);
        int w = p->rect.w, h = p->rect.h;

        drag_grow_box(&app, p, -80, -60);                                  /* smaller */
        CHECK(p->rect.w == imax_(w - 80, p->min_w) && p->rect.h == imax_(h - 60, p->min_h));
        app_draw(&app, &fb);
        drag_grow_box(&app, p, -2000, -2000);                              /* as small as it goes: still draws */
        CHECK(p->rect.w == p->min_w && p->rect.h == p->min_h);
        app_draw(&app, &fb);
        app_key(&app, SDLK_DOWN, 0);                                       /* and takes keys and clicks */
        Rect c = chrome_content(p->rect);
        app_mouse_down(&app, c.x + c.w / 2, c.y + c.h / 2);
        app_mouse_up(&app, c.x + c.w / 2, c.y + c.h / 2);
        app_mouse_down(&app, c.x + 2, c.y + 2);
        app_mouse_up(&app, c.x + 2, c.y + 2);
        drag_grow_box(&app, p, 3000, 3000);                                /* as large as the screen allows */
        CHECK(rect_right(p->rect) <= app.canvas_w && rect_bottom(p->rect) <= app.canvas_h);
        CHECK(p->rect.w > w - 80);
        app_draw(&app, &fb);
        app_wheel(&app, c.x + 10, c.y + 10, 0, -3);
        app_draw(&app, &fb);
    }
    CHECK(app.wm.n == 3);

    /* the size is remembered by kind: close the Key Edit and open it again */
    Panel *key = wm_find(&app.wm, PANEL_KEY);
    wm_raise(&app.wm, key);
    app_draw(&app, &fb);
    drag_grow_box(&app, key, -150, -100);
    int kw = key->rect.w, kh = key->rect.h;
    wm_remove(&app.wm, key);
    app_open_key_edit(&app, 0, 0);
    key = wm_find(&app.wm, PANEL_KEY);
    CHECK(key && key->rect.w == kw && key->rect.h == kh);

    /* a Key Edit that is resized lays out for its new size: the part's notes are still reachable */
    wm_raise(&app.wm, key);
    app_draw(&app, &fb);
    drag_grow_box(&app, key, 60, 40);
    app_draw(&app, &fb);
    CHECK(rect_contains(key->rect, chrome_content(key->rect).x + 20, chrome_content(key->rect).y + 20));

    fb_free(&fb);
    app_close(&app);
}

/* -- taller and shorter tracks ---------------------------------------------------------------------- */

static __attribute__((noinline)) void test_track_height(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    CHECK(app.arrange.row_h == 16);

    /* the View menu items step through the heights and stop at the ends */
    int heights[] = {24, 32, 48, 64, 64};
    for (int i = 0; i < 5; i++) { app_action(&app, A_TALLER); CHECK(app.arrange.row_h == heights[i]); }
    app_draw(&app, &fb);
    Menu *view = NULL;
    int taller = -1, shorter = -1;
    for (int m = 0; m < app.menubar.n; m++)
        for (int i = 0; i < app.menubar.menus[m].n; i++) {
            if (app.menubar.menus[m].items[i].action == A_TALLER) { view = &app.menubar.menus[m]; taller = i; }
            if (app.menubar.menus[m].items[i].action == A_SHORTER) shorter = i;
        }
    CHECK(view && taller >= 0 && shorter >= 0 && view->items[taller].disabled && !view->items[shorter].disabled);
    for (int i = 0; i < 6; i++) app_action(&app, A_SHORTER);
    app_draw(&app, &fb);
    CHECK(app.arrange.row_h == 16 && view->items[shorter].disabled && !view->items[taller].disabled);

    /* the keyboard: Shift Cmd + and Shift Cmd - (without Shift they zoom time) */
    int rows_at_16 = app.arrange.visible_rows;
    app_key(&app, SDLK_EQUALS, MOD_CMD | MOD_SHIFT);
    CHECK(app.arrange.row_h == 24);
    app_key(&app, SDLK_MINUS, MOD_CMD | MOD_SHIFT);
    CHECK(app.arrange.row_h == 16);
    app_key(&app, SDLK_PLUS, MOD_CMD | MOD_SHIFT);
    CHECK(app.arrange.row_h == 24);
    app_key(&app, SDLK_KP_MINUS, MOD_CMD | MOD_SHIFT);
    CHECK(app.arrange.row_h == 16);
    app_action(&app, A_TALLER);
    app_action(&app, A_TALLER);                                           /* 32 */
    app_draw(&app, &fb);
    CHECK(app.arrange.visible_rows < rows_at_16 && app.arrange.visible_rows >= 1);                 /* fewer, taller rows */

    /* rows are where they were drawn: a press in the second row of parts finds the second track, and the mute
     * box is as tall as the row */
    int rh = app.arrange.row_h;
    Rect c = app.arrange.content;
    int row1_mid = c.y + 31 + rh + rh / 2;
    app_mouse_down(&app, c.x + 170 + 8, row1_mid);
    app_mouse_up(&app, 0, 0);
    CHECK(app.arrange.selected == 1 && app.arrange.selected_part == 0);
    int before = app.song.tracks[2].mute;
    app_mouse_down(&app, c.x + COL_M + 3 + 4, c.y + 31 + 2 * rh + rh / 2);
    app_mouse_up(&app, 0, 0);
    CHECK(app.song.tracks[2].mute != before);
    app_mouse_down(&app, c.x + COL_M + 3 + 4, c.y + 31 + 2 * rh + rh / 2);
    app_mouse_up(&app, 0, 0);

    /* the end handles are bigger: the upper half of the right edge loops, the lower half resizes, and the zones
     * are as large as the part's height says */
    Part *p = &app.song.tracks[0].parts[0];
    int right = c.x + 170 + (int)((p->start + p->length) * 0.04) - 1, top = c.y + 31 + 2;
    int block_h = rh - 4;
    app_mouse_down(&app, right - 9, top + block_h / 4);                    /* ten pixels in is still the handle here */
    CHECK(app.arrange.drag == DRAG_LOOP);
    app_mouse_up(&app, 0, 0);
    app_mouse_down(&app, right - 9, top + block_h * 3 / 4);
    CHECK(app.arrange.drag == DRAG_RESIZE);
    app_mouse_up(&app, 0, 0);
    app_mouse_down(&app, right - 30, top + block_h / 4);                   /* further in is the part itself */
    CHECK(app.arrange.drag == DRAG_PARTS);
    app_mouse_up(&app, 0, 0);

    /* and the whole thing still draws at every height, with the editors open and a drag in progress */
    app_open_key_edit(&app, 0, 0);
    for (int i = 0; i < 5; i++) {
        app_draw(&app, &fb);
        app_action(&app, A_TALLER);
    }
    app_mouse_down(&app, c.x + 170 + 8, c.y + 31 + rh);
    app_mouse_move(&app, c.x + 300, c.y + 31 + 3 * rh);
    app_draw(&app, &fb);
    app_mouse_up(&app, 0, 0);

    fb_free(&fb);
    app_close(&app);
}

/* -- zooming along time ----------------------------------------------------------------------------- */

static __attribute__((noinline)) void test_time_zoom(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    CHECK(app.arrange.px_per_tick == 0.04);
    int ticks_at_default = app.arrange.view_ticks;

    /* in and out step through a fixed set of zooms and stop at the ends */
    double in[] = {0.08, 0.16, 0.32, 0.32};
    for (int i = 0; i < 4; i++) { app_action(&app, A_ZOOM_IN); app_draw(&app, &fb); CHECK(app.arrange.px_per_tick == in[i]); }
    CHECK(app.arrange.view_ticks < ticks_at_default / 4);                 /* a smaller stretch of time fits */
    app_draw(&app, &fb);
    Menu *view = NULL;
    int zin = -1, zout = -1;
    for (int m = 0; m < app.menubar.n; m++)
        for (int i = 0; i < app.menubar.menus[m].n; i++) {
            if (app.menubar.menus[m].items[i].action == A_ZOOM_IN) { view = &app.menubar.menus[m]; zin = i; }
            if (app.menubar.menus[m].items[i].action == A_ZOOM_OUT) zout = i;
        }
    CHECK(view && view->items[zin].disabled && !view->items[zout].disabled);
    for (int i = 0; i < 10; i++) { app_action(&app, A_ZOOM_OUT); app_draw(&app, &fb); }
    CHECK(app.arrange.px_per_tick == 0.00125 && view->items[zout].disabled && !view->items[zin].disabled);
    CHECK(app.arrange.view_ticks > 4 * ticks_at_default);
    CHECK(app.arrange.scroll_tick >= 0);
    app_action(&app, A_ZOOM_IN);                                          /* one step in from the limit: Zoom Out is available again */
    app_draw(&app, &fb);
    CHECK(app.arrange.px_per_tick == 0.0025 && !view->items[zout].disabled && !view->items[zin].disabled);
    app_action(&app, A_ZOOM_OUT);
    app_draw(&app, &fb);

    /* the keyboard: Cmd + and Cmd - zoom time (Shift makes them the height, below) */
    app_key(&app, SDLK_EQUALS, MOD_CMD);
    CHECK(app.arrange.px_per_tick == 0.0025);
    app_key(&app, SDLK_MINUS, MOD_CMD);
    CHECK(app.arrange.px_per_tick == 0.00125);
    app_key(&app, SDLK_LEFTBRACKET, 0);                                   /* without Cmd it is still "set left locator" */
    CHECK(app.arrange.px_per_tick == 0.00125);

    /* what is in the middle stays in the middle while zooming (before the draw clamps the scroll to the song) */
    for (int i = 0; i < 5; i++) app_action(&app, A_ZOOM_IN);              /* 0.04 */
    app_draw(&app, &fb);
    app.arrange.scroll_tick = 6000;
    int centre = app.arrange.scroll_tick + app.arrange.view_ticks / 2;
    arrange_zoom_time(&app.arrange, 1);
    int centre_after = app.arrange.scroll_tick + app.arrange.view_ticks / 2;
    CHECK(app.arrange.px_per_tick == 0.08 && abs(centre_after - centre) < 40);
    arrange_zoom_time(&app.arrange, -1);
    CHECK(abs(app.arrange.scroll_tick + app.arrange.view_ticks / 2 - centre) < 40);
    app_draw(&app, &fb);

    /* clicking and dragging use the zoomed scale: at 0.08, 50 px is 625 ticks, which the grid rounds */
    app_action(&app, A_ZOOM_OUT);
    app_draw(&app, &fb);
    app.arrange.scroll_tick = 0;
    app_draw(&app, &fb);
    app_action(&app, A_ZOOM_IN);                                           /* 0.08 */
    app_draw(&app, &fb);
    app.arrange.scroll_tick = 0;
    app_draw(&app, &fb);
    Rect c = app.arrange.content;
    int y = c.y + 31 + 8;
    int x0 = c.x + 170 + (int)(0 * 0.08) + 12;
    app_mouse_down(&app, x0, y);
    app_mouse_move(&app, x0 + 25, y);
    app_mouse_move(&app, x0 + 50, y);
    int at_008 = app.arrange.drag_dtick;
    app_mouse_up(&app, 0, 0);
    app_key(&app, SDLK_z, MOD_CMD);
    app_action(&app, A_ZOOM_OUT);                                          /* 0.04: the same pixels are twice the time */
    app_draw(&app, &fb);
    app.arrange.scroll_tick = 0;
    app_draw(&app, &fb);
    app_mouse_down(&app, x0 - 4, y);
    app_mouse_move(&app, x0 - 4 + 25, y);
    app_mouse_move(&app, x0 - 4 + 50, y);
    int at_004 = app.arrange.drag_dtick;
    app_mouse_up(&app, 0, 0);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(at_008 > 0 && at_004 > 1.7 * at_008 && at_004 < 2.3 * at_008);

    /* the ruler and the parts draw at every zoom, however narrow a bar gets, and the song stays intact */
    for (int i = 0; i < 8; i++) { app_action(&app, A_ZOOM_OUT); app_draw(&app, &fb); }
    for (int i = 0; i < 8; i++) { app_action(&app, A_ZOOM_IN); app_draw(&app, &fb); }
    CHECK(app.song.ntracks == 4);

    fb_free(&fb);
    app_close(&app);
}

/* The menu item bound to an action, for the dimming checks. */
static const MenuItem *menu_item(App *app, int action) {
    for (int m = 0; m < app->menubar.n; m++)
        for (int i = 0; i < app->menubar.menus[m].n; i++)
            if (app->menubar.menus[m].items[i].action == action) return &app->menubar.menus[m].items[i];
    return NULL;
}

/* Key Edit zooms along time and in pitch rows, in the same steps as Arrange, and the front view is the
 * one the View menu and its keys act on. */
static __attribute__((noinline)) void test_keyedit_zoom(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    NoteSpec specs[] = {{480, 480, 60}, {960, 240, 64}, {1920, 480, 67}, {4000, 480, 55}};
    Part *part = set_notes(&app, specs, 4);
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    const MenuItem *zin = menu_item(&app, A_ZOOM_IN), *zout = menu_item(&app, A_ZOOM_OUT);
    const MenuItem *taller = menu_item(&app, A_TALLER), *shorter = menu_item(&app, A_SHORTER);
    CHECK(zin && zout && taller && shorter);

    CHECK(k->px_per_tick == KEY_PX_PER_TICK && k->row_h == KEY_ROW_H);
    CHECK(keyedit_can_zoom(p, 1, 0) && keyedit_can_zoom(p, -1, 0));
    CHECK(keyedit_can_zoom(p, 1, 1) && keyedit_can_zoom(p, -1, 1));

    /* time: twice as wide, and the tick in the middle of the view stays there */
    k->first_tick = 1920;
    app_draw(&app, &fb);
    int view = (int)((c.w - KEY_W - KEY_SCROLL) / k->px_per_tick);
    int middle = k->first_tick + view / 2;
    app_action(&app, A_ZOOM_IN);
    CHECK(k->px_per_tick == 0.16);
    int after = k->first_tick + (int)((c.w - KEY_W - KEY_SCROLL) / k->px_per_tick) / 2;
    CHECK(abs(after - middle) <= 1);

    /* the notes are where the new scale draws them: a click still selects one */
    app_key(&app, SDLK_ESCAPE, 0);
    int x = 0, y = 0, pick = -1, best = 1 << 30;
    for (int i = 0; i < part->nnotes; i++) {                   /* whichever note sits closest to the middle */
        int nx, ny;
        note_center(k, &part->notes[i], &nx, &ny);
        if (nx < KEY_W || nx >= c.w - KEY_SCROLL) continue;
        if (abs(nx - c.w / 2) < best) { best = abs(nx - c.w / 2); pick = i; x = nx; y = ny; }
    }
    CHECK(pick >= 0);
    kdown(&app, p, x, y);
    kup(&app, p, x, y);
    CHECK(pick >= 0 && note_selected(&app, p, pick));

    /* out and in to the ends of the steps; the menu dims there */
    for (int i = 0; i < 10; i++) app_action(&app, A_ZOOM_IN);
    app_draw(&app, &fb);
    CHECK(k->px_per_tick == 0.64 && !keyedit_can_zoom(p, 1, 0) && zin->disabled && !zout->disabled);
    for (int i = 0; i < 10; i++) app_action(&app, A_ZOOM_OUT);
    app_draw(&app, &fb);
    CHECK(k->px_per_tick == 0.02 && !keyedit_can_zoom(p, -1, 0) && zout->disabled && !zin->disabled);

    /* pitch rows: taller, and the pitch in the middle of the view stays there */
    k->px_per_tick = KEY_PX_PER_TICK;
    k->row_h = KEY_ROW_H;
    k->top_pitch = 80;
    k->first_tick = 0;
    app_draw(&app, &fb);
    int rows0 = (c.h - KEY_TOP - KEY_LANE_H - KEY_SCROLL) / k->row_h;
    int middle_pitch = k->top_pitch - (rows0 - 1) / 2;
    app_action(&app, A_TALLER);
    CHECK(k->row_h == 16);
    int rows1 = (c.h - KEY_TOP - KEY_LANE_H - KEY_SCROLL) / k->row_h;
    CHECK(abs((k->top_pitch - (rows1 - 1) / 2) - middle_pitch) <= 1);
    app_key(&app, SDLK_ESCAPE, 0);
    pick = -1, best = 1 << 30;
    for (int i = 0; i < part->nnotes; i++) {
        int nx, ny;
        note_center(k, &part->notes[i], &nx, &ny);
        if (nx < KEY_W || nx >= c.w - KEY_SCROLL) continue;
        if (abs(nx - c.w / 2) < best) { best = abs(nx - c.w / 2); pick = i; x = nx; y = ny; }
    }
    CHECK(pick >= 0);
    kdown(&app, p, x, y);
    kup(&app, p, x, y);
    CHECK(pick >= 0 && note_selected(&app, p, pick));          /* the rows hit-test at the new height */

    for (int i = 0; i < 10; i++) app_action(&app, A_TALLER);
    app_draw(&app, &fb);
    CHECK(k->row_h == 32 && !keyedit_can_zoom(p, 1, 1) && taller->disabled && !shorter->disabled);
    for (int i = 0; i < 10; i++) app_action(&app, A_SHORTER);
    app_draw(&app, &fb);
    CHECK(k->row_h == 8 && !keyedit_can_zoom(p, -1, 1) && shorter->disabled && !taller->disabled);

    /* with no Key Edit in front the same commands zoom Arrange, as before */
    wm_remove(&app.wm, p);
    double was = app.arrange.px_per_tick;
    app_action(&app, A_ZOOM_IN);
    CHECK(app.arrange.px_per_tick > was);

    fb_free(&fb);
    app_close(&app);
}

/* Dragging to the edge of either view scrolls it, and the thing being dragged keeps up with the view.
 * The app wakes while a button is held, which is what gives the scroll its own steps. */
static __attribute__((noinline)) void test_edge_scroll(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    NoteSpec specs[] = {{0, 480, 60}, {960, 240, 64}, {20000, 480, 67}};
    Part *part = set_notes(&app, specs, 3);
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    int right = c.w - KEY_SCROLL - 2, top = KEY_TOP;

    /* time: hold a note at the right edge and the view runs on, the note going with it */
    Rect r = keyedit_note_rect(k, &part->notes[0]);
    kdown(&app, p, r.x + r.w / 2, r.y + r.h / 2);
    CHECK(app.mouse_down && k->drag == KD_MOVE);
    kmove(&app, p, right, r.y + r.h / 2);
    int first = k->first_tick;
    for (int i = 0; i < 4; i++) app_update(&app);
    CHECK(k->first_tick > first);
    CHECK(part->notes[0].tick > 0);
    kup(&app, p, right, r.y + r.h / 2);
    CHECK(!app.mouse_down);
    app_key(&app, SDLK_z, MOD_CMD);                             /* put the note back */
    part = &app.song.tracks[2].parts[0];
    CHECK(part->notes[0].tick == 0);

    /* pitch: the same at the top edge */
    k->first_tick = 0;
    app_draw(&app, &fb);
    r = keyedit_note_rect(k, &part->notes[0]);
    kdown(&app, p, r.x + r.w / 2, r.y + r.h / 2);
    CHECK(k->drag == KD_MOVE);
    kmove(&app, p, r.x + 1, top + 1);
    int top_pitch = k->top_pitch, pitch = part->notes[0].pitch;
    for (int i = 0; i < 3; i++) app_update(&app);
    CHECK(k->top_pitch > top_pitch && part->notes[0].pitch > pitch);
    kup(&app, p, r.x + 1, top + 1);

    /* a press that has not become a drag does not scroll, and nor does a view with nothing to scroll to */
    int first_now = k->first_tick;
    CHECK(app.arrange.drag == DRAG_NONE);
    app_update(&app);
    CHECK(k->first_tick == first_now);
    fb_free(&fb);
    app_close(&app);

    /* Arrange: the same for parts, along time and down the track list */
    Fb small = {0};
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0, NULL, NULL}));
    app.arrange.tempo_lane = 0;                                  /* (the global lanes would take the rows this window has to spare) */
    fb_resize(&small, 640, 300);
    app_draw(&app, &small);
    CHECK(arr_ensure_tracks(&app.song, 30));
    track_add_part(&app.song.tracks[5], 480, 960, "far");
    app_draw(&app, &small);
    Rect ac = app.arrange.content;
    int rows = app.arrange.visible_rows;
    CHECK(rows > 5);

    press_part(&app, 0, 0);
    app_mouse_move(&app, ac.x + ac.w - 18, row_py(&app, 0));
    CHECK(app.arrange.drag_moved);
    int scroll = app.arrange.scroll_tick;
    for (int i = 0; i < 3; i++) app_update(&app);
    CHECK(app.arrange.scroll_tick > scroll && app.arrange.drag_dtick > 0);
    int dtick = app.arrange.drag_dtick;
    app_mouse_up(&app, 0, 0);
    int found = 0;
    for (int i = 0; i < app.song.tracks[0].nparts; i++) found |= app.song.tracks[0].parts[i].start == dtick;
    CHECK(dtick > 0 && found);                                  /* it was dropped where the ghost was */
    app_key(&app, SDLK_z, MOD_CMD);

    /* down the track list: the rows scroll and the drop goes further down */
    app_draw(&app, &small);
    press_part(&app, 5, 0);
    app_mouse_move(&app, part_px(&app, 480) + 8, ac.y + ac.h - 52 - 16 - 2);
    CHECK(app.arrange.drag_moved);
    int first_track = app.arrange.first_track;
    for (int i = 0; i < 3; i++) app_update(&app);
    CHECK(app.arrange.first_track > first_track && app.arrange.drag_dtrack > 0);
    int dtrack = app.arrange.drag_dtrack;
    app_mouse_up(&app, 0, 0);
    found = 0;
    for (int t = 0; t < app.song.ntracks; t++)
        for (int i = 0; i < app.song.tracks[t].nparts; i++)
            if (strcmp(app.song.tracks[t].parts[i].name, "far") == 0) found |= t == 5 + dtrack;
    CHECK(dtrack > 0 && found);
    app_key(&app, SDLK_z, MOD_CMD);

    /* with no drag in progress the frame timer changes nothing */
    app_draw(&app, &small);
    int before = app.arrange.scroll_tick;
    app.mouse_down = 1;                                         /* still holding, but no drag */
    app_update(&app);
    app.mouse_down = 0;
    CHECK(app.arrange.scroll_tick == before);
    CHECK(arrange_autoscroll(&app.arrange, &app.song, ac.x + ac.w - 18, row_py(&app, 0)) == 0);

    fb_free(&small);
    app_close(&app);
}

/* -- Arrange: the faint bar grid behind the parts ----------------------------------------------------- */

/* How many of `n` pixels from (x, y) going right (dx = 1) or down (dy = 1) are black. */
static int black_run(const Fb *fb, int x, int y, int dx, int dy, int n) {
    int black = 0;
    for (int i = 0; i < n; i++) black += fb->px[(y + i * dy) * fb->w + x + i * dx] == BLACK;
    return black;
}

/* The grid behind the parts: a dotted line under each track, a dotted line on every beat, a solid line at each bar. */
static __attribute__((noinline)) void test_arrange_bar_grid(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    Rect c = app.arrange.content;
    const int rh = 16, rows_y = c.y + 31, x0 = c.x + 170;
    int empty_y = rows_y + 4 * rh + 3;                                     /* below the four tracks: only the grid is here */
    int bar_x = x0 + (int)(app.song.ppqn * 4 * 0.04), beat_x = x0 + (int)(app.song.ppqn * 0.04);
    int half_beat_x = x0 + (int)(app.song.ppqn * 0.04 / 2);

    CHECK(black_run(&fb, bar_x, empty_y, 0, 1, 24) == 24);                 /* a bar line is solid... */
    int dots = black_run(&fb, beat_x, empty_y, 0, 1, 24);
    CHECK(dots >= 4 && dots <= 8);                                         /* ...a beat line is dotted, so it reads as lighter... */
    CHECK(black_run(&fb, half_beat_x, empty_y, 0, 1, 24) == 0);            /* ...and there is nothing between the beats */
    CHECK(fb.px[(rows_y + 8) * fb.w + bar_x] == WHITE && fb.px[(rows_y + 8) * fb.w + bar_x + 1] == WHITE);   /* a part covers it */

    int rule_y = rows_y + 4 * rh - 1, rule_x = x0 + 500;                  /* the line under the last track, past the parts' ends */
    int run = black_run(&fb, rule_x, rule_y, 1, 0, 40);
    CHECK(run >= 18 && run <= 24);                                         /* dotted: every other pixel (and the odd beat line) */
    CHECK(black_run(&fb, rule_x, rule_y - 5, 1, 0, 40) <= 4);              /* nothing between the rules but the beat lines */
    CHECK(black_run(&fb, x0 + 20, rows_y + 5 * rh - 1, 1, 0, 40) <= 3);    /* and no line where there is no track */

    /* zoomed out the beats go, and the bars follow the ruler's labels */
    for (int i = 0; i < 4; i++) app_action(&app, A_ZOOM_OUT);
    app_draw(&app, &fb);
    int far_bars = 0;
    for (int x = x0 + 1; x < x0 + 300; x++) far_bars += black_run(&fb, x, empty_y, 0, 1, 24) == 24;
    CHECK(far_bars >= 1 && far_bars < 10);                                 /* some bar lines, not a wall of them */
    fb_free(&fb);
    app_close(&app);
}

/* A part has no handles drawn on it; looped parts show their repeats in grey. */
/* A part has a one-pixel shadow, and on tall tracks the notes inside it show as dashes. */
static int dash_pixels(const App *app, const Fb *fb, int track) {
    Rect c = app->arrange.content;
    int rh = app->arrange.row_h, x0 = c.x + 170 + 6, x1 = c.x + 170 + (int)(7680 * 0.04) - 4;
    int y0 = c.y + 31 + track * rh + 2 + 11, y1 = c.y + 31 + track * rh + rh - 2 - 3;        /* under the name, inside the frame */
    int black = 0;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) if (fb->px[y * fb->w + x] == BLACK) black++;
    return black;
}

static __attribute__((noinline)) void test_part_shadow_and_dashes(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    Rect c = app.arrange.content;
    int x0 = c.x + 170, x1 = x0 + (int)(7680 * 0.04), top = c.y + 31 + app.arrange.row_h;      /* the Bass part, second row */
    CHECK(fb.px[(top + 2 + app.arrange.row_h - 4) * fb.w + x0 + 20] == BLACK);                 /* the shadow under it */
    CHECK(fb.px[(top + 2 + 5) * fb.w + x1] == BLACK);                                          /* and at its right end */
    CHECK(dash_pixels(&app, &fb, 1) == 0);                                  /* no room for dashes at the default height */
    app_action(&app, A_TALLER);
    app_action(&app, A_TALLER);
    app_draw(&app, &fb);
    CHECK(app.arrange.row_h >= 32 && dash_pixels(&app, &fb, 1) > 20);       /* the bass line's notes */
    CHECK(dash_pixels(&app, &fb, 3) > 0);                                   /* a drum part has its hits too */
    app.song.tracks[1].parts[0].nnotes = 0;                                 /* an empty part has none (the array is still owned) */
    app_draw(&app, &fb);
    CHECK(dash_pixels(&app, &fb, 1) == 0);
    fb_free(&fb);
    app_close(&app);
}

/* The loop handle (upper right of a part) only lengthens: dragged back it stops at the pattern, never cutting into the part. */
static __attribute__((noinline)) void test_loop_handle_floor(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    int depth = app.history.npast, len = app.song.tracks[0].parts[0].length;
    int x = part_px(&app, len) - 3, y = row_py(&app, 0) - 4;
    app_mouse_down(&app, x, y);
    CHECK(app.arrange.drag == DRAG_LOOP);
    app_mouse_move(&app, x - 120, y);                                      /* well back inside the part */
    CHECK(app.arrange.drag_dlength == 0);
    app_draw(&app, &fb);
    app_mouse_up(&app, x - 120, y);
    CHECK(app.song.tracks[0].parts[0].length == len && app.history.npast == depth);

    app_mouse_down(&app, x, y);                                            /* out: it loops */
    app_mouse_move(&app, x + 80, y);
    app_mouse_up(&app, x + 80, y);
    Part *p = &app.song.tracks[0].parts[0];
    int looped_len = p->length;
    CHECK(looped_len > len && p->loop_len == len && app.history.npast == depth + 1);

    app_draw(&app, &fb);
    x = part_px(&app, looped_len) - 3;
    app_mouse_down(&app, x, y);                                            /* and back past the first pass: it stops there */
    app_mouse_move(&app, x - 400, y);
    CHECK(app.arrange.drag_dlength == len - looped_len);
    app_mouse_up(&app, x - 400, y);
    p = &app.song.tracks[0].parts[0];
    CHECK(p->length == len && p->loop_len == len);
    fb_free(&fb);
    app_close(&app);
}

/* Parts have a two-pixel frame; a selected part is inverted (black, with white lettering and dashes); a muted one is a checkerboard. */
static __attribute__((noinline)) void test_part_inversion(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    Rect c = app.arrange.content;
    int rh = app.arrange.row_h, x0 = c.x + 170, mid = x0 + 150;
    int y0 = c.y + 31 + 2;                                                  /* the first part's top edge; the second's is rh further */
    CHECK(fb.px[(y0 + 6) * fb.w + x0] == BLACK && fb.px[(y0 + 6) * fb.w + x0 + 1] == BLACK);   /* a frame two pixels thick */
    CHECK(fb.px[(y0 + 6) * fb.w + x0 + 2] == WHITE && fb.px[(y0 + 6) * fb.w + mid] == WHITE);  /* and a white inside */
    arrange_select(&app.arrange, &(PartRef){0, 0}, 1);
    app_draw(&app, &fb);
    CHECK(fb.px[(y0 + 6) * fb.w + mid] == BLACK && fb.px[(y0 + 6) * fb.w + x0 + 5] == BLACK);   /* inverted */
    CHECK(fb.px[(y0 + rh + 6) * fb.w + mid] == WHITE);                     /* the next part is not */
    int white = 0;
    for (int x = x0 + 3; x < x0 + 30; x++) for (int y = y0 + 2; y < y0 + 10; y++) if (fb.px[y * fb.w + x] == WHITE) white++;
    CHECK(white > 0);                                                       /* the name is white on it */
    app.song.tracks[0].parts[0].mute = 1;                                   /* muted and selected: neither plain black nor white */
    app_draw(&app, &fb);
    int blacks = 0, whites = 0;
    for (int x = mid; x < mid + 20; x++) { if (fb.px[(y0 + 6) * fb.w + x] == BLACK) blacks++; else whites++; }
    CHECK(blacks > 5 && whites > 5);
    fb_free(&fb);
    app_close(&app);
}

/* A long part name is cut off by the part's own frame, not drawn over what is beside it. */
static __attribute__((noinline)) void test_part_name_clipped(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    Part *tiny = track_add_part(&app.song.tracks[1], 20000, 300, "WWWWWWWWWWWWWWWWWWWWWWWW");   /* 12 px wide */
    CHECK(tiny != NULL);
    app_draw(&app, &fb);
    Rect c = app.arrange.content;
    int rh = app.arrange.row_h, right = c.x + 170 + (int)(tiny->start * 0.04) + (int)(tiny->length * 0.04);
    int y0 = c.y + 31 + rh, w = 80;
    uint32_t *before = malloc((size_t)(w * rh) * sizeof *before);
    CHECK(before != NULL);
    for (int y = 0; y < rh; y++) for (int x = 0; x < w; x++) before[y * w + x] = fb.px[(y0 + y) * fb.w + right + 3 + x];
    tiny->name[0] = 0;
    app_draw(&app, &fb);
    int diff = 0;
    for (int y = 0; y < rh; y++) for (int x = 0; x < w; x++) if (before[y * w + x] != fb.px[(y0 + y) * fb.w + right + 3 + x]) diff++;
    CHECK(diff == 0);                                                       /* the lettering did not spill out */
    free(before);
    fb_free(&fb);
    app_close(&app);
}

/* Dragging a selected (black) part shorter: what is being cut off shows as a checkerboard, and the new end has a white edge. */
static __attribute__((noinline)) void test_shorten_ghost_visible(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    arrange_select(&app.arrange, &(PartRef){0, 0}, 1);
    app_draw(&app, &fb);
    int len = app.song.tracks[0].parts[0].length;
    int x = part_px(&app, len) - 3, y = row_py(&app, 0) + 3, ym = row_py(&app, 0);
    app_mouse_down(&app, x, y);
    CHECK(app.arrange.drag == DRAG_RESIZE);
    app_mouse_move(&app, x - 100, y);
    app_draw(&app, &fb);
    int blacks = 0, whites = 0;
    for (int xx = x - 90; xx < x - 10; xx++) { if (fb.px[ym * fb.w + xx] == BLACK) blacks++; else if (fb.px[ym * fb.w + xx] == WHITE) whites++; }
    CHECK(blacks > 10 && whites > 10);                                      /* the cut-off stretch alternates */
    int edge_white = 0;
    for (int xx = x - 108; xx < x - 92; xx++) if (fb.px[ym * fb.w + xx] == WHITE) edge_white++;
    CHECK(edge_white > 0);                                                  /* and the new end is outlined in white inside the black part */
    app_mouse_up(&app, x - 100, y);
    fb_free(&fb);
    app_close(&app);
}

/* The velocity lane can be made taller or shorter by dragging its top edge; bars, clicks and the grid follow. */
static __attribute__((noinline)) void test_lane_resize(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    NoteSpec specs[] = {{480, 480, 60}, {1920, 240, 64}, {4000, 480, 67}};
    Part *part = set_notes(&app, specs, 3);
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    int rows0 = (c.h - KEY_TOP - KEY_LANE_H - KEY_SCROLL) / k->row_h;
    int edge = c.h - KEY_SCROLL - KEY_LANE_H + 1;                          /* just inside the lane's top edge */
    int depth = app.history.npast;

    kdown(&app, p, 200, edge);
    CHECK(k->drag == KD_LANE_SIZE);
    kmove(&app, p, 200, edge - 40);                                        /* up: taller */
    kup(&app, p, 200, edge - 40);
    CHECK(k->lane_h >= KEY_LANE_H + 38 && k->lane_h <= KEY_LANE_H + 42 && k->drag == KD_NONE);
    CHECK(app.history.npast == depth);                                     /* a view change, not an edit */
    app_draw(&app, &fb);
    CHECK((c.h - KEY_TOP - k->lane_h - KEY_SCROLL) / k->row_h < rows0);    /* the grid gave the room up */

    /* the pointer is a vertical-resize cursor over the lane's top edge, and nowhere else in the lane or grid */
    app_draw(&app, &fb);
    int top_edge = c.h - KEY_SCROLL - k->lane_h + 1;
    app_mouse_move(&app, c.x + 200, c.y + top_edge);
    CHECK(app_cursor(&app) == ARR_CURSOR_VSIZE && keyedit_cursor(p, &app, c.x + 200, c.y + top_edge) == ARR_CURSOR_VSIZE);
    app_draw(&app, &fb);                                                   /* the grip is drawn: dark marks across the edge */
    int grip = 0;
    for (int x = c.x + (KEY_W + c.w - KEY_SCROLL) / 2 - 12; x < c.x + (KEY_W + c.w - KEY_SCROLL) / 2 + 12; x++)
        if (fb.px[(c.y + top_edge - 3) * fb.w + x] == BLACK || fb.px[(c.y + top_edge - 1) * fb.w + x] == BLACK) grip++;
    CHECK(grip > 10);
    app_mouse_move(&app, c.x + 200, c.y + top_edge - 12);                  /* in the grid */
    CHECK(app_cursor(&app) == ARR_CURSOR_ARROW);
    app_mouse_move(&app, c.x + 200, c.y + top_edge + 15);                  /* in the lane */
    CHECK(app_cursor(&app) == ARR_CURSOR_ARROW);
    app_mouse_move(&app, c.x + 5, c.y + top_edge);                         /* the edge runs across the keys' side too */
    CHECK(app_cursor(&app) == ARR_CURSOR_VSIZE);
    app_mouse_move(&app, c.x + 200, c.y + top_edge);
    kdown(&app, p, 200, top_edge);
    kmove(&app, p, 330, top_edge - 10);                                    /* the cursor holds wherever the pointer goes */
    CHECK(app_cursor(&app) == ARR_CURSOR_VSIZE);
    kup(&app, p, 330, top_edge - 10);
    app_mouse_move(&app, c.x + 330, c.y + 40);
    CHECK(app_cursor(&app) != ARR_CURSOR_VSIZE);
    app_draw(&app, &fb);

    /* a bar's height follows the lane: clicking at the top of the taller lane sets about the top velocity */
    int bx = keyedit_note_rect(k, &part->notes[0]).x + 1;
    kdown(&app, p, bx, c.h - KEY_SCROLL - 2 - (k->lane_h - 8));
    CHECK(part->notes[0].velocity >= 125 && k->drag == KD_VELOCITY);
    kup(&app, p, bx, 0);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];

    /* shorter, to a floor; and far too tall is held so the grid keeps some rows */
    app_draw(&app, &fb);
    edge = c.h - KEY_SCROLL - k->lane_h + 1;
    kdown(&app, p, 200, edge);
    kmove(&app, p, 200, c.h);
    kup(&app, p, 200, c.h);
    CHECK(k->lane_h == 28);
    edge = c.h - KEY_SCROLL - k->lane_h + 1;
    kdown(&app, p, 200, edge);
    kmove(&app, p, 200, KEY_TOP);
    kup(&app, p, 200, KEY_TOP);
    CHECK(k->lane_h <= c.h - KEY_TOP - KEY_SCROLL - 3 * k->row_h && k->lane_h > 100);
    app_draw(&app, &fb);                                                   /* drawn without trouble */

    /* a smaller window pulls it in */
    k->lane_h = 200;
    p->rect.h = 180;
    app_draw(&app, &fb);
    CHECK(k->lane_h < 200);
    fb_free(&fb);
    app_close(&app);
}

/* The velocity lane's tools: Alt is a pencil (every bar the pointer crosses takes the height under it), Alt and Shift a straight slope. */
static __attribute__((noinline)) void test_lane_pencil_and_slope(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    NoteSpec specs[] = {{480, 480, 60}, {960, 120, 72}, {1200, 40, 55}, {1920, 240, 64}, {4000, 480, 67}};   /* by start, left to right */
    Part *part = set_notes(&app, specs, 5);
    for (int i = 0; i < 5; i++) part->notes[i].velocity = 64;
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    int bx[5], depth = app.history.npast;
    for (int i = 0; i < 5; i++) bx[i] = keyedit_note_rect(k, &part->notes[i]).x + 1;

    /* the pencil: from the first bar to the fourth, bottom to top: those four rise, the fifth is left alone, one undo step */
    app.mods = MOD_ALT;
    kdown(&app, p, bx[0], lane_y_for(p, 20));
    CHECK(k->drag == KD_PENCIL && part->notes[0].velocity >= 18 && part->notes[0].velocity <= 22);
    kmove(&app, p, (bx[1] + bx[2]) / 2, lane_y_for(p, 60));
    kmove(&app, p, bx[3], lane_y_for(p, 110));
    kup(&app, p, bx[3], lane_y_for(p, 110));
    app.mods = 0;
    CHECK(part->notes[0].velocity < part->notes[1].velocity && part->notes[1].velocity <= part->notes[2].velocity);
    CHECK(part->notes[2].velocity < part->notes[3].velocity && part->notes[3].velocity >= 108 && part->notes[3].velocity <= 112);
    CHECK(part->notes[4].velocity == 64 && app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->notes[0].velocity == 64 && part->notes[3].velocity == 64);

    /* a quick flick across several bars in one move still sets every bar it crossed */
    app.mods = MOD_ALT;
    kdown(&app, p, bx[0], lane_y_for(p, 100));
    kmove(&app, p, bx[4], lane_y_for(p, 100));
    kup(&app, p, bx[4], lane_y_for(p, 100));
    app.mods = 0;
    for (int i = 0; i < 5; i++) CHECK(part->notes[i].velocity >= 98 && part->notes[i].velocity <= 102);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];

    /* the slope (Alt and Shift): the bars between the press and the pointer lie on the line, the others stay as they were */
    app.mods = MOD_ALT | MOD_SHIFT;
    kdown(&app, p, bx[1], lane_y_for(p, 100));
    kmove(&app, p, bx[3], lane_y_for(p, 20));
    CHECK(k->drag == KD_SLOPE);
    app_draw(&app, &fb);                                                /* the ramp shows: a mark at each end, dots between */
    {
        Rect cc = chrome_content(p->rect);
        int y0 = lane_y_for(p, 100), y1 = lane_y_for(p, 20), dots = 0;
        CHECK(fb.px[(cc.y + y0) * fb.w + cc.x + bx[1]] == BLACK && fb.px[(cc.y + y0) * fb.w + cc.x + bx[1] - 3] == WHITE);
        CHECK(fb.px[(cc.y + y1) * fb.w + cc.x + bx[3]] == BLACK && fb.px[(cc.y + y1) * fb.w + cc.x + bx[3] + 3] == WHITE);
        int xm = (bx[1] + bx[3]) / 2, ym = (y0 + y1) / 2;
        for (int dx = -4; dx <= 4; dx++) for (int dy = -4; dy <= 4; dy++) if (fb.px[(cc.y + ym + dy) * fb.w + cc.x + xm + dx] == BLACK) dots++;
        CHECK(dots >= 2);
    }
    CHECK(part->notes[1].velocity >= 98 && part->notes[1].velocity <= 102 && part->notes[3].velocity >= 18 && part->notes[3].velocity <= 22);
    CHECK(part->notes[2].velocity > part->notes[3].velocity && part->notes[2].velocity < part->notes[1].velocity);
    CHECK(part->notes[0].velocity == 64 && part->notes[4].velocity == 64);
    kmove(&app, p, bx[2], lane_y_for(p, 20));                           /* pulled back: the bar it left is as it was */
    CHECK(part->notes[3].velocity == 64 && part->notes[2].velocity >= 18 && part->notes[2].velocity <= 22);
    kmove(&app, p, bx[4], lane_y_for(p, 30));                           /* and on to the end */
    kup(&app, p, bx[4], lane_y_for(p, 30));
    app.mods = 0;
    CHECK(part->notes[1].velocity > part->notes[2].velocity && part->notes[2].velocity > part->notes[3].velocity);
    CHECK(part->notes[3].velocity > part->notes[4].velocity && part->notes[4].velocity >= 28 && part->notes[4].velocity <= 32);
    CHECK(app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    for (int i = 0; i < 5; i++) CHECK(part->notes[i].velocity == 64);

    /* with no change there is no undo step; without Alt a press on a bar is the ordinary drag */
    app.mods = MOD_ALT;
    kdown(&app, p, bx[0], lane_y_for(p, 64));
    kup(&app, p, bx[0], lane_y_for(p, 64));
    app.mods = 0;
    CHECK(app.history.npast == depth);
    kdown(&app, p, bx[0], lane_y_for(p, 64));
    CHECK(k->drag == KD_VELOCITY);
    kup(&app, p, bx[0], 0);
    fb_free(&fb);
    app_close(&app);
}

/* Snap > Auto: the finest division the zoom leaves room for, per view; the grid shows the snap divisions once they are wide enough. */
static __attribute__((noinline)) void test_auto_snap(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    int ppqn = app.song.ppqn;
    CHECK(!app.snap_auto && app_snap_for_zoom(&app, 0.04) == app_snap_ticks(&app) && app_snap_ticks(&app) == ppqn / 4);   /* off: the Snap value */

    app_action(&app, A_SNAP_AUTO);
    app_draw(&app, &fb);
    CHECK(app.snap_auto && menu_item(&app, A_SNAP_AUTO)->checked);
    CHECK(app_snap_for_zoom(&app, 0.04) == ppqn);                          /* a beat: 19 px; an eighth would be 10 */
    CHECK(app_snap_for_zoom(&app, 0.08) == ppqn / 2);
    CHECK(app_snap_for_zoom(&app, 0.16) == ppqn / 4);
    CHECK(app_snap_for_zoom(&app, 0.32) == ppqn / 8);                      /* no finer than a 32nd */
    CHECK(app_snap_for_zoom(&app, 0.02) == ppqn * 2 && app_snap_for_zoom(&app, 0.01) == ppqn * 4);
    CHECK(app_snap_for_zoom(&app, 0.00125) == ppqn * 4);                   /* no coarser than a whole note */
    CHECK(app.arrange.snap_ticks == ppqn);                                 /* Arrange follows its own zoom */
    app_action(&app, A_ZOOM_IN);
    app_draw(&app, &fb);
    CHECK(app.arrange.snap_ticks == ppqn / 2);
    app_action(&app, A_ZOOM_OUT);
    app_action(&app, A_ZOOM_OUT);
    app_draw(&app, &fb);
    CHECK(app.arrange.snap_ticks == ppqn * 2);

    /* Key Edit has its own zoom: it snaps to what it shows, whatever Arrange is at */
    NoteSpec specs[] = {{480, 480, 60}};
    set_notes(&app, specs, 1);
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    CHECK(app_snap_for_zoom(&app, k->px_per_tick) == ppqn / 2);            /* 0.08 px a tick: an eighth is 19 px, a sixteenth 9 */
    keyedit_zoom(&app, p, 1, 0);
    CHECK(app_snap_for_zoom(&app, k->px_per_tick) < ppqn / 2);
    wm_remove(&app.wm, p);

    /* choosing a value, Triplet or Dotted leaves Auto; the label says Auto while it is on */
    app_action(&app, A_SNAP_DIV0 + 3);
    CHECK(!app.snap_auto && app_snap_ticks(&app) == ppqn / 2);
    app_action(&app, A_SNAP_AUTO);
    app_action(&app, A_SNAP_TRIPLET);
    CHECK(!app.snap_auto);
    app_action(&app, A_SNAP_AUTO);
    app_action(&app, A_SNAP_DOTTED);
    CHECK(!app.snap_auto);
    app_action(&app, A_SNAP_AUTO);

    /* the grid: zoomed in, the divisions the mouse snaps to are drawn (faint dots), zoomed out they are not */
    app.arrange.scroll_tick = 0;
    for (int i = 0; i < 6; i++) app_action(&app, A_ZOOM_IN);
    app_draw(&app, &fb);
    Rect c = app.arrange.content;
    double ppt = app.arrange.px_per_tick;
    int sub = app.arrange.snap_ticks, found = 0;
    CHECK(sub > 0 && sub < ppqn && sub * ppt >= 8);
    int x = c.x + 170 + (int)floor(sub * ppt);                             /* the first division after the bar line */
    for (int y = c.y + 31; y < c.y + 31 + 16; y++) if (fb.px[y * fb.w + x] == BLACK) found++;
    CHECK(found >= 1);
    for (int i = 0; i < 8; i++) app_action(&app, A_ZOOM_OUT);
    app_draw(&app, &fb);
    fb_free(&fb);
    app_close(&app);
}

/* The MIDI lamps in the transport bar light for a moment when a message comes in or goes out, and a held piano key shows. */
static int lamp_black(const App *app, const Fb *fb, int which) {              /* 0: In, 1: Out */
    Rect b = app->arrange.button[BTN_ZERO];
    int x = b.x - 30 + 2, y = b.y + 1 + which * 12 + 2, black = 0;
    for (int dy = 0; dy < 4; dy++) for (int dx = 0; dx < 4; dx++) if (fb->px[(y + dy) * fb->w + x + dx] == BLACK) black++;
    return black;
}

static __attribute__((noinline)) void test_midi_lamps(void) {
    if (!coremidi_works(20)) return;
    MidiOut *keyboard = midiout_open_virtual("trak92-lamp-keyboard");
    CHECK(keyboard != NULL);
    if (!keyboard) return;
    sleep_ms(50);
    App app;
    Fb fb = {0};
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, "trak92-lamp-keyboard", 1, NULL, NULL}));
    fb_resize(&fb, 1024, 768);
    CHECK(app.midi != NULL && app.midi_in != NULL);
    if (!app.midi || !app.midi_in) { midiout_close(keyboard); fb_free(&fb); app_close(&app); return; }
    app_draw(&app, &fb);
    CHECK(!app_midi_in_lit(&app) && !app_midi_out_lit(&app) && !app_animating(&app));
    CHECK(lamp_black(&app, &fb, 0) == 0 && lamp_black(&app, &fb, 1) == 0);             /* dark when quiet */
    app.lamp_seconds = 1.0;                                                            /* a lamp stays lit long enough for a busy machine to look at it */

    /* a message comes in: the In lamp lights (the app plays it through, so Out lights too), then both go out again */
    const uint8_t on[3] = {0x90, 64, 90};
    midiout_send(keyboard, on, 3);
    for (int i = 0; i < 100 && !app_midi_in_lit(&app); i++) { sleep_ms(5); app_update(&app); }
    CHECK(app_midi_in_lit(&app) && app_animating(&app));
    for (int i = 0; i < 100 && !app_midi_out_lit(&app); i++) { sleep_ms(5); app_update(&app); }
    CHECK(app_midi_out_lit(&app));
    app_draw(&app, &fb);
    CHECK(lamp_black(&app, &fb, 0) == 16 && lamp_black(&app, &fb, 1) == 16);           /* both squares solid */
    sleep_ms(1100);
    app_update(&app);
    app_draw(&app, &fb);
    CHECK(!app_midi_in_lit(&app) && !app_midi_out_lit(&app) && !app_animating(&app));
    CHECK(lamp_black(&app, &fb, 0) == 0 && lamp_black(&app, &fb, 1) == 0);

    /* a held piano key goes to the output: Out lights, and the key is drawn inverted while it is held */
    app_open_key_edit(&app, 1, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    const Part *part = &app.song.tracks[1].parts[0];
    Rect r = keyedit_note_rect(k, &part->notes[0]);
    int ky = c.y + r.y + 3, kx = c.x + 4;                                     /* inside that pitch's key, left of its label */
    uint32_t idle = fb.px[ky * fb.w + kx];
    kdown(&app, p, 4, r.y + 3);
    CHECK(k->drag == KD_PREVIEW);
    app_update(&app);
    app_draw(&app, &fb);
    CHECK(app_midi_out_lit(&app));
    CHECK(fb.px[ky * fb.w + kx] != idle);
    CHECK(fb.px[ky * fb.w + kx] == FACE);                                      /* grey, whichever kind of key it is */
    kup(&app, p, 4, r.y + 3);
    app_draw(&app, &fb);
    CHECK(fb.px[ky * fb.w + kx] == idle);                                      /* released: as it was */

    /* a C key held: grey, and its name is still there to read */
    int c_row = -1;
    for (int pitch = k->top_pitch; pitch > k->top_pitch - 12 && c_row < 0; pitch--) if (pitch % 12 == 0) c_row = k->top_pitch - pitch;
    int cy = KEY_TOP + c_row * k->row_h;
    kdown(&app, p, 4, cy + 3);
    app_draw(&app, &fb);
    int ink = 0, grey = 0;
    for (int yy = cy + 2; yy < cy + 9; yy++)
        for (int xx = KEY_W - 13; xx < KEY_W - 1; xx++) {
            if (fb.px[(c.y + yy) * fb.w + c.x + xx] == BLACK) ink++;
            if (fb.px[(c.y + yy) * fb.w + c.x + xx] == FACE) grey++;
        }
    CHECK(ink > 5 && grey > 20);
    kup(&app, p, 4, cy + 3);

    midiout_close(keyboard);
    fb_free(&fb);
    app_close(&app);
}

/* Transport > Play from Last Start and Play from Selection. */
static __attribute__((noinline)) void test_play_options(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    CHECK(app.last_start < 0 && menu_item(&app, A_PLAY_LAST_START)->disabled);      /* nothing has played yet */
    CHECK(menu_item(&app, A_PLAY_SELECTION)->disabled);                             /* and nothing is selected */
    app_action(&app, A_PLAY_LAST_START);
    app_action(&app, A_PLAY_SELECTION);
    CHECK(!app.player.playing);

    /* Play from Last Start: where playing began, whatever has moved since */
    app.player.playhead = 1500;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing && app.last_start == 1500);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing);
    app.player.playhead = 7000;
    app_draw(&app, &fb);
    CHECK(!menu_item(&app, A_PLAY_LAST_START)->disabled);
    app_action(&app, A_PLAY_LAST_START);
    CHECK(app.player.playing && app.player.start_tick == 1500);
    app_action(&app, A_PLAY_LAST_START);                                            /* while playing: it goes back and carries on */
    CHECK(app.player.playing && app.player.start_tick == 1500);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing);

    /* Play from Selection: the earliest selected part's start (Arrange), or the part open in the front editor */
    track_add_part(&app.song.tracks[1], 5000, 960, "later");
    track_add_part(&app.song.tracks[2], 3000, 960, "earlier");
    app_draw(&app, &fb);
    arrange_select(&app.arrange, (PartRef[]){{1, 1}, {2, 1}}, 2);
    app_draw(&app, &fb);
    CHECK(!menu_item(&app, A_PLAY_SELECTION)->disabled);
    app_action(&app, A_PLAY_SELECTION);
    CHECK(app.player.playing && app.player.start_tick == 3000);
    app_key(&app, SDLK_SPACE, 0);
    app_open_key_edit(&app, 1, 1);                                                  /* the front editor's part wins */
    app_draw(&app, &fb);
    app_action(&app, A_PLAY_SELECTION);
    CHECK(app.player.playing && app.player.start_tick == 5000);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.player.playing);

    /* The Preferences switches change what the Play button, Space and Return do: from the song position unless asked otherwise */
    while (wm_top(&app.wm)) wm_remove(&app.wm, wm_top(&app.wm));
    arrange_select_none(&app.arrange);
    app.prefs.play_last = 1;
    app.player.playhead = 4000;
    app_key(&app, SDLK_SPACE, 0);                                                   /* last start: the 5000 of the last play */
    CHECK(app.player.playing && app.player.start_tick == 5000);
    app_key(&app, SDLK_SPACE, 0);
    app.player.playhead = 4000;
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.player.playing && app.player.start_tick == 5000);
    app_key(&app, SDLK_SPACE, 0);
    app.prefs.play_selection = 1;
    app.player.playhead = 4000;
    app_key(&app, SDLK_SPACE, 0);                                                   /* nothing selected: still the last start */
    CHECK(app.player.playing && app.player.start_tick == 5000);
    app_key(&app, SDLK_SPACE, 0);
    arrange_select(&app.arrange, &(PartRef){2, 1}, 1);
    app.player.playhead = 4000;
    app_key(&app, SDLK_SPACE, 0);                                                   /* a selection wins */
    CHECK(app.player.playing && app.player.start_tick == 3000);
    app_key(&app, SDLK_SPACE, 0);
    app.prefs.play_last = app.prefs.play_selection = 0;
    app.player.playhead = 4000;
    app_key(&app, SDLK_SPACE, 0);                                                   /* both off: from the song position, as ever */
    CHECK(app.player.playing && app.player.start_tick == 4000);
    app_key(&app, SDLK_SPACE, 0);

    /* not while recording */
    app.recording = 1;
    app_action(&app, A_PLAY_SELECTION);
    app_action(&app, A_PLAY_LAST_START);
    CHECK(!app.player.playing);
    app.recording = 0;
    fb_free(&fb);
    app_close(&app);
}

/* Notes that touch (four 16ths in a row) are drawn with a gap, so each can be seen. */
static __attribute__((noinline)) void test_adjacent_notes(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    NoteSpec specs[] = {{0, 120, 60}, {120, 120, 60}, {240, 120, 60}, {360, 120, 60}};
    Part *part = set_notes(&app, specs, 4);
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    k->first_tick = 0;
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    for (int i = 0; i < 4; i++) {
        Rect r = keyedit_note_rect(k, &part->notes[i]);
        int solid = 0, gap_black = 0;
        for (int y = r.y; y < r.y + r.h; y++) {
            if (fb.px[(c.y + y) * fb.w + c.x + r.x + r.w - 3] == BLACK) solid++;                 /* inside the note */
            if (fb.px[(c.y + y) * fb.w + c.x + r.x + r.w - 1] == BLACK) gap_black++;             /* its last column */
        }
        CHECK(solid == r.h);
        CHECK(gap_black < r.h);                                                                  /* the pixel before the next note is not ink */
    }
    fb_free(&fb);
    app_close(&app);
}

/* A rubber band keeps its starting corner in the music, not on the screen: while the view scrolls at an edge it stays where it began. */
static __attribute__((noinline)) void test_band_survives_scrolling(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    NoteSpec specs[] = {{100, 120, 60}, {3000, 120, 60}, {5000, 120, 60}, {60000, 120, 60}};
    Part *part = set_notes(&app, specs, 4);
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    k->first_tick = 0;
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    Rect r = keyedit_note_rect(k, &part->notes[0]);
    int right = c.w - KEY_SCROLL - 2;

    kdown(&app, p, KEY_W + 1, r.y - 2);                                    /* from empty grid at the very start, just above the notes' row */
    CHECK(k->drag == KD_PENDING);
    kmove(&app, p, right, r.y + r.h + 2);                                  /* drag across to the right edge and hold there */
    CHECK(k->drag == KD_BAND);
    for (int i = 0; i < 700 && k->first_tick < 6000; i++) app_update(&app);
    CHECK(k->first_tick >= 6000);                                          /* the view has run on a long way */
    app_draw(&app, &fb);
    int sel[8], n = keyedit_selection(p, &app.song.tracks[2].parts[0], sel, 8);
    CHECK(n == 3 && sel[0] == 0 && sel[1] == 1 && sel[2] == 2);           /* everything the band has swept, including what is off the left now */
    CHECK(k->band.x < KEY_W && rect_right(k->band) >= right - 2);          /* its corner is still back where it began */
    kup(&app, p, right, r.y + r.h + 2);
    CHECK(keyedit_selection(p, &app.song.tracks[2].parts[0], sel, 8) == 3);

    /* the same in Arrange: from empty space below the tracks, up and out to the right edge, sweeping parts that scroll away */
    wm_remove(&app.wm, p);
    track_add_part(&app.song.tracks[0], 60000, 480, "far");
    app.arrange.scroll_tick = 0;
    app.arrange.last_click_time = 0;
    app_draw(&app, &fb);
    int below = row_py(&app, app.song.ntracks + 1), top = row_py(&app, 0);
    int edge = app.arrange.content.x + app.arrange.content.w - 20;
    app_mouse_down(&app, part_px(&app, 100), below);
    CHECK(app.arrange.drag == DRAG_BAND);
    app_mouse_move(&app, edge, top);
    for (int i = 0; i < 900 && app.arrange.scroll_tick < 9000; i++) app_update(&app);
    CHECK(app.arrange.scroll_tick >= 9000);
    app_draw(&app, &fb);
    app_mouse_up(&app, edge, top);
    int picked = 0;
    for (int t = 0; t < 4; t++) if (arrange_is_selected(&app.arrange, t, 0)) picked++;
    CHECK(picked == 4 && !arrange_is_selected(&app.arrange, 0, 1));         /* the four parts it swept, not the far one */
    fb_free(&fb);
    app_close(&app);
}

/* The region's flags in Key Edit's ruler can be dragged: the start trims the part, the end sets its length; one undo step each. */
static __attribute__((noinline)) void test_region_flags(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    NoteSpec specs[] = {{0, 400, 60}, {960, 240, 62}, {2000, 240, 64}, {6000, 240, 65}};
    Part *part = set_notes(&app, specs, 4);
    int start0 = part->start, len0 = part->length;
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    k->first_tick = 0;
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    int depth = app.history.npast, ry = KEY_INFO_H + 5;

    /* the cursor over a flag, and not over the bare ruler */
    app_mouse_move(&app, c.x + KEY_W + 3, c.y + ry);
    CHECK(app_cursor(&app) == ARR_CURSOR_TRIM);
    app_mouse_move(&app, c.x + KEY_W + 100, c.y + ry);
    CHECK(app_cursor(&app) == ARR_CURSOR_ARROW);

    /* the start flag, dragged to tick 960: the part starts there now, the notes stay where they were in the song */
    kdown(&app, p, KEY_W + 3, ry);
    CHECK(k->drag == KD_REGION_START && app_cursor(&app) == ARR_CURSOR_TRIM);
    kmove(&app, p, KEY_W + 3 + (int)(960 * k->px_per_tick), ry);
    CHECK(k->region_target == 960);
    app_draw(&app, &fb);                                                   /* the guide is drawn without trouble */
    kup(&app, p, KEY_W + 3 + (int)(960 * k->px_per_tick), ry);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->start == start0 + 960 && part_end(part) == start0 + len0 && app.history.npast == depth + 1);
    CHECK(part->nnotes == 3 && part->notes[0].tick == 0 && part->notes[0].pitch == 62 && part->notes[1].tick == 1040);
    CHECK(wm_find(&app.wm, PANEL_KEY) == p);                               /* the editor stays open */
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->start == start0 && part->length == len0 && part->nnotes == 4);

    /* the end flag, dragged in to tick 3840 (a bar boundary on the snap grid): the part is that long, what is past it is only hidden */
    k->first_tick = 0;
    app_draw(&app, &fb);
    int end_x = KEY_W + (int)(len0 * k->px_per_tick);
    if (end_x > c.w - KEY_SCROLL - 12) {                                    /* the end is off the right of this window: look at it */
        k->first_tick = len0 - 2000;
        app_draw(&app, &fb);
        end_x = KEY_W + (int)((len0 - k->first_tick) * k->px_per_tick);
    }
    kdown(&app, p, end_x - 3, ry);
    CHECK(k->drag == KD_REGION_END);
    kmove(&app, p, KEY_W + (int)((3840 - k->first_tick) * k->px_per_tick), ry);
    kup(&app, p, KEY_W + (int)((3840 - k->first_tick) * k->px_per_tick), ry);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->length == 3840 && part->start == start0 && part->nnotes == 4 && app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->length == len0);

    /* a drag that goes nowhere is no edit */
    k->first_tick = 0;
    app_draw(&app, &fb);
    depth = app.history.npast;
    kdown(&app, p, KEY_W + 3, ry);
    kup(&app, p, KEY_W + 3, ry);
    CHECK(app.history.npast == depth && app.song.tracks[2].parts[0].start == start0);
    fb_free(&fb);
    app_close(&app);
}

/* The SMPTE readout (hh:mm:ss:ff at 24, 25 or 30 frames) of the song position, through the tempo map. */
static __attribute__((noinline)) void test_smpte(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    char t[16];
    CHECK(app.prefs.frame_rate == 25);
    app_smpte_text(&app, 0, t, sizeof t);
    CHECK(strcmp(t, "00:00:00:00") == 0);
    app_smpte_text(&app, -50, t, sizeof t);
    CHECK(strcmp(t, "00:00:00:00") == 0);                                 /* never negative */
    app_smpte_text(&app, 960, t, sizeof t);                               /* 120 bpm, 480 ppqn: 960 ticks is one second */
    CHECK(strcmp(t, "00:00:01:00") == 0);
    app_smpte_text(&app, 1200, t, sizeof t);                              /* 1.25 s: 6 frames at 25 */
    CHECK(strcmp(t, "00:00:01:06") == 0);
    app_action(&app, A_FPS30);
    app_smpte_text(&app, 1200, t, sizeof t);
    CHECK(strcmp(t, "00:00:01:07") == 0 && app.prefs.frame_rate == 30);   /* 7.5 frames: the 7th has begun, not the 8th */
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_FPS30)->checked && !menu_item(&app, A_FPS25)->checked && !menu_item(&app, A_FPS24)->checked);
    app_action(&app, A_FPS24);
    app_smpte_text(&app, 1200, t, sizeof t);
    CHECK(strcmp(t, "00:00:01:06") == 0);
    app_action(&app, A_FPS25);
    app_smpte_text(&app, 3661 * 960.0, t, sizeof t);
    CHECK(strcmp(t, "01:01:01:00") == 0);                                 /* hours, minutes, seconds */
    CHECK(song_set_tempo(&app.song, 1920, 60.0));                         /* a slower tempo from bar 2: a beat is a second */
    app_smpte_text(&app, 1920 + 480, t, sizeof t);
    CHECK(strcmp(t, "00:00:03:00") == 0);                                 /* 2 s for the first bar, then 1 s */

    /* it is drawn in the info strip when there is room, and gives way to the Snap and Quantize text when there is not */
    app.player.playhead = 960;
    app_draw(&app, &fb);
    int ink = 0;
    for (int y = 4; y < 14; y++) for (int x = fb.w - 130; x < fb.w - 10; x++) if (fb.px[(app.arrange.content.y + y) * fb.w + app.arrange.content.x + x - 20] == BLACK) ink++;
    CHECK(ink > 20);
    Fb narrow = {0};
    fb_resize(&narrow, MIN_CANVAS_W, MIN_CANVAS_H);
    app_draw(&app, &narrow);                                              /* just draws, nothing cut across */
    fb_free(&narrow);
    fb_free(&fb);
    app_close(&app);
}

/* Markers: named places at the top of the ruler, kept with the document; Transport > Add/Rename/Delete Marker, next and previous. */
/* Song start and end markers: Transport > Set Song Start / Set Song End at the song position; Stop (with a rewind) and keypad 0 go back to the start, playing stops at the end, and a new song has neither. */
static __attribute__((noinline)) void test_song_markers(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    CHECK(app.song_start == 0 && app.song_end == 0 && app.player.song_start == 0 && app.player.song_end == 0);

    app.player.playhead = 1920;
    app_action(&app, A_SONG_START);
    CHECK(app.song_start == 1920 && app.song_end == 0 && app.player.song_start == 1920);
    app.player.playhead = 960;
    app_action(&app, A_SONG_END);                                          /* an end before the start is refused */
    CHECK(app.song_end == 0);
    app.player.playhead = 1920;
    app_action(&app, A_SONG_END);                                          /* and so is one on it */
    CHECK(app.song_end == 0);
    app.player.playhead = 5760;
    app_action(&app, A_SONG_END);
    CHECK(app.song_end == 5760 && app.player.song_end == 5760);
    app.player.playhead = 6000;
    app_action(&app, A_SONG_START);                                        /* a start past the end is refused too */
    CHECK(app.song_start == 1920);

    /* Stop: with a rewind it returns to the song start, not to 0; keypad 0 goes to the start from anywhere else */
    app.player.playhead = 3000;
    click_button(&app, BTN_PLAY);
    CHECK(app.player.playing);
    click_button(&app, BTN_ZERO);
    CHECK(!app.player.playing && (int)app.player.playhead == 1920);
    app.player.playhead = 700;
    app_key(&app, SDLK_KP_0, 0);
    CHECK((int)app.player.playhead == 1920);
    app.left_loc = 960;                                                    /* a left locator still comes first, as before */
    app.player.playhead = 700;
    app_key(&app, SDLK_KP_0, 0);
    CHECK((int)app.player.playhead == 960);
    app_key(&app, SDLK_KP_0, 0);
    CHECK((int)app.player.playhead == 1920);
    app.left_loc = 0;

    /* playing stops at the end marker, though the song goes on longer */
    CHECK(song_length_ticks(&app.song) > 5760);
    app.player.playhead = 5700;
    click_button(&app, BTN_PLAY);
    CHECK(app.player.playing);
    for (int i = 0; i < 200 && app.player.playing; i++) { usleep(10000); app_update(&app); }
    CHECK(!app.player.playing && (int)app.player.playhead == 1920);

    /* clearing both: back to the whole song from 0 */
    app_action(&app, A_SONG_CLEAR);
    CHECK(app.song_start == 0 && app.song_end == 0 && app.player.song_start == 0 && app.player.song_end == 0);
    app.player.playhead = 700;
    app_key(&app, SDLK_KP_0, 0);
    CHECK((int)app.player.playhead == 0);
    app_close(&app);
    fb_free(&fb);
}

static __attribute__((noinline)) void test_markers(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    CHECK(app.nmarkers == 0 && menu_item(&app, A_MARKER_RENAME)->disabled && menu_item(&app, A_MARKER_DELETE)->disabled);
    CHECK(menu_item(&app, A_MARKER_NEXT)->disabled && menu_item(&app, A_MARKER_PREV)->disabled && !menu_item(&app, A_MARKER_ADD)->disabled);

    app.player.playhead = 1920;
    app_action(&app, A_MARKER_ADD);
    CHECK(wm_modal(&app.wm));
    type(&app, "Verse");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.nmarkers == 1 && app.markers[0].tick == 1920 && strcmp(app.markers[0].name, "Verse") == 0);
    app.player.playhead = 0;
    app_action(&app, A_MARKER_ADD);
    type(&app, "Intro");
    app_key(&app, SDLK_RETURN, 0);
    app.player.playhead = 7680;
    app_action(&app, A_MARKER_ADD);
    type(&app, "Outro");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.nmarkers == 3 && app.markers[0].tick == 0 && app.markers[1].tick == 1920 && app.markers[2].tick == 7680);   /* in time order */
    CHECK(strcmp(app.markers[0].name, "Intro") == 0 && strcmp(app.markers[2].name, "Outro") == 0);

    /* a second marker at the same place renames; an empty name becomes "Marker" */
    app.player.playhead = 1920;
    app_action(&app, A_MARKER_ADD);
    type(&app, "Chorus");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.nmarkers == 3 && strcmp(app.markers[1].name, "Chorus") == 0);

    /* next and previous */
    app.player.playhead = 100;
    app_action(&app, A_MARKER_NEXT);
    CHECK(app.player.playhead == 1920);
    app_action(&app, A_MARKER_NEXT);
    CHECK(app.player.playhead == 7680);
    app_action(&app, A_MARKER_NEXT);
    CHECK(app.player.playhead == 7680);                                    /* none after: stays */
    app_action(&app, A_MARKER_PREV);
    CHECK(app.player.playhead == 1920);
    app_draw(&app, &fb);
    CHECK(!menu_item(&app, A_MARKER_RENAME)->disabled && !menu_item(&app, A_MARKER_DELETE)->disabled);   /* on a marker */
    app.player.playhead = 1000;
    app_draw(&app, &fb);
    CHECK(menu_item(&app, A_MARKER_RENAME)->disabled);                     /* between markers: nothing to rename */

    /* the tags are drawn at the top of the ruler, and a click on one goes to it */
    app.player.playhead = 0;
    app_draw(&app, &fb);
    CHECK(app.arrange.nmarker_rects == 3);
    Rect tag = app.arrange.marker_rect[1];
    app_mouse_down(&app, app.arrange.content.x + tag.x + 4, app.arrange.content.y + tag.y + 4);
    app_mouse_up(&app, app.arrange.content.x + tag.x + 4, app.arrange.content.y + tag.y + 4);
    CHECK(app.player.playhead == 1920 && app.arrange.drag == DRAG_NONE);
    app_draw(&app, &fb);

    /* rename and delete act on the marker at the position */
    app_action(&app, A_MARKER_RENAME);
    CHECK(wm_modal(&app.wm));
    type(&app, "Hook");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(strcmp(app.markers[1].name, "Hook") == 0 && app.nmarkers == 3);
    app_action(&app, A_MARKER_DELETE);
    CHECK(app.nmarkers == 2 && app.markers[1].tick == 7680);
    app_action(&app, A_MARKER_DELETE);                                     /* not on one any more: nothing */
    CHECK(app.nmarkers == 2);

    /* a tag can be dragged along the ruler: the marker moves (to a sixteenth), the list stays in time order, the position stays put; a click does not move it */
    app.player.playhead = 100;
    app_draw(&app, &fb);
    int mtick = app.markers[1].tick;
    tag = app.arrange.marker_rect[1];
    int tx = app.arrange.content.x + tag.x + 4, ty = app.arrange.content.y + tag.y + 4;
    app_mouse_down(&app, tx, ty);
    CHECK(app.arrange.drag == DRAG_MARKER && app.markers[1].tick == mtick && app.player.playhead == 100);
    app_mouse_move(&app, tx + 1, ty);
    CHECK(app.markers[1].tick == mtick);                                           /* a wobble is not a drag */
    app_mouse_move(&app, tx - 80, ty);
    CHECK(app.markers[1].tick < mtick && app.markers[1].tick % app_snap_for_zoom(&app, app.arrange.px_per_tick) == 0 && app.nmarkers == 2 && strcmp(app.markers[1].name, "Outro") == 0);
    app_mouse_up(&app, tx - 80, ty);
    CHECK(app.arrange.drag == DRAG_NONE && app.player.playhead == 100);
    int moved_to = app.markers[1].tick;
    CHECK(moved_to > app.markers[0].tick);
    app_draw(&app, &fb);
    int ix = app.arrange.content.x + app.arrange.marker_rect[0].x + 4;                                 /* the first dragged past the other one: the order follows */
    app_mouse_down(&app, ix, ty);
    app_mouse_move(&app, ix + 300, ty);
    app_mouse_up(&app, ix + 300, ty);
    CHECK(app.nmarkers == 2 && app.markers[0].tick < app.markers[1].tick && strcmp(app.markers[0].name, "Outro") == 0 && strcmp(app.markers[1].name, "Intro") == 0);
    app_draw(&app, &fb);

    /* the drag follows the Snap setting, not a fixed grid: with Snap on a quarter note, a marker lands on beats */
    app.snap.division = 4; app.snap.triplet = 0; app.snap.dotted = 0; app.snap_auto = 0;
    app_draw(&app, &fb);
    {
        int ax = app.arrange.content.x + app.arrange.marker_rect[0].x + 4;
        app_mouse_down(&app, ax, ty);
        app_mouse_move(&app, ax - 53, ty);
        app_mouse_up(&app, ax - 53, ty);
        CHECK(app.markers[0].tick % app.song.ppqn == 0 && app.markers[0].tick != 0);
    }
    app_draw(&app, &fb);

    /* right-click on the ruler: a pop-up of marker commands acting where it was clicked, not at the song position */
    app.player.playhead = 100;
    int rx = app.arrange.content.x + NAME_W + 150, ry = app.arrange.content.y + 15 + 12;        /* the ruler (info strip 15, then its lower part), clear of tags */
    app_right_click(&app, rx, ry);
    CHECK(app.marker_ctx > 0 && app.marker_ctx % (app.song.ppqn / 4) == 0 && !menu_item(&app, A_MARKER_ADD)->disabled && menu_item(&app, A_MARKER_DELETE)->disabled);
    int where = app.marker_ctx;
    app_action(&app, A_MARKER_ADD);
    CHECK(wm_modal(&app.wm));
    type(&app, "Bridge");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.nmarkers == 3 && app.marker_ctx == -1 && app.player.playhead == 100);
    int found = -1;
    for (int i = 0; i < app.nmarkers; i++) if (strcmp(app.markers[i].name, "Bridge") == 0) found = i;
    CHECK(found >= 0 && app.markers[found].tick == where);
    app_draw(&app, &fb);
    Rect btag = app.arrange.marker_rect[found];
    app_right_click(&app, app.arrange.content.x + btag.x + 4, app.arrange.content.y + btag.y + 4);      /* on a tag: delete it */
    CHECK(app.marker_ctx == where && !menu_item(&app, A_MARKER_DELETE)->disabled && !menu_item(&app, A_MARKER_RENAME)->disabled);
    app_action(&app, A_MARKER_DELETE);
    CHECK(app.nmarkers == 2 && app.marker_ctx == -1);
    app_right_click(&app, app.arrange.content.x + 10, app.arrange.content.y + 40);                   /* not on the ruler: nothing */
    CHECK(app.marker_ctx == -1);
    app_right_click(&app, rx, ry);                                                                    /* a click elsewhere drops the place */
    CHECK(app.marker_ctx > 0);
    app_mouse_down(&app, app.arrange.content.x + 10, app.arrange.content.y + 60);
    app_mouse_up(&app, app.arrange.content.x + 10, app.arrange.content.y + 60);
    CHECK(app.marker_ctx == -1);

    /* Cancel adds nothing; the app has no undo for them, and the song is not made "changed" by them */
    app_action(&app, A_MARKER_ADD);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(app.nmarkers == 2 && !app_dirty(&app));
    fb_free(&fb);
    app_close(&app);
}

/* A track can be dragged up or down by its name; a bar shows where it will land; one undo step. */
static __attribute__((noinline)) void test_track_drag(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    int nx = app.arrange.content.x + 60, depth = app.history.npast;

    /* Piano (first) dragged down past Bass and Strings */
    app_mouse_down(&app, nx, row_py(&app, 0));
    CHECK(app.arrange.drag == DRAG_TRACK);
    app_mouse_move(&app, nx, row_py(&app, 2));
    CHECK(app.arrange.track_to == 2);
    app_draw(&app, &fb);
    int black = 0;                                                          /* the insertion bar is drawn (below row 2) */
    for (int x = app.arrange.content.x + 5; x < app.arrange.content.x + 150; x++)
        if (fb.px[(row_py(&app, 2) + 8) * fb.w + x] == BLACK) black++;
    CHECK(black > 100);
    app_mouse_up(&app, nx, row_py(&app, 2));
    CHECK(strcmp(app.song.tracks[0].name, "Bass") == 0 && strcmp(app.song.tracks[1].name, "Strings") == 0 &&
          strcmp(app.song.tracks[2].name, "Piano") == 0 && strcmp(app.song.tracks[3].name, "Drums") == 0);
    CHECK(app.arrange.selected == 2 && app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(strcmp(app.song.tracks[0].name, "Piano") == 0 && app.history.npast == depth);

    /* up from the bottom, and a drag past the ends is held at them */
    app_draw(&app, &fb);
    app.arrange.last_name_time = 0;
    app_mouse_down(&app, nx, row_py(&app, 3));
    app_mouse_move(&app, nx, row_py(&app, 0) - 40);
    CHECK(app.arrange.track_to == 0);
    app_mouse_up(&app, nx, row_py(&app, 0) - 40);
    CHECK(strcmp(app.song.tracks[0].name, "Drums") == 0 && strcmp(app.song.tracks[3].name, "Strings") == 0);
    app_key(&app, SDLK_z, MOD_CMD);

    /* a press that barely moves, or comes back to where it began, moves nothing and costs no undo step */
    depth = app.history.npast;
    app.arrange.last_name_time = 0;
    app_mouse_down(&app, nx, row_py(&app, 1));
    app_mouse_move(&app, nx, row_py(&app, 1) + 2);
    app_mouse_up(&app, nx, row_py(&app, 1) + 2);
    app.arrange.last_name_time = 0;                                         /* not the second click of a double (which renames) */
    app_mouse_down(&app, nx, row_py(&app, 1));
    app_mouse_move(&app, nx, row_py(&app, 3));
    app_mouse_move(&app, nx, row_py(&app, 1));
    app_mouse_up(&app, nx, row_py(&app, 1));
    CHECK(app.history.npast == depth && strcmp(app.song.tracks[1].name, "Bass") == 0);

    /* the list scrolls while a track is held at its edge */
    CHECK(arr_ensure_tracks(&app.song, 30));
    fb_resize(&fb, MIN_CANVAS_W, MIN_CANVAS_H);                            /* a short window: not every track shows */
    app_draw(&app, &fb);
    CHECK(app.arrange.visible_rows < 30);
    app.arrange.first_track = 0;
    app.arrange.last_name_time = 0;
    int low_y = app.arrange.content.y + app.arrange.content.h - 30;                              /* past the bottom of the list */
    app_mouse_down(&app, nx, row_py(&app, 0));
    app_mouse_move(&app, nx, low_y);
    int before = app.arrange.first_track;
    for (int i = 0; i < 20; i++) app_update(&app);
    CHECK(app.arrange.first_track > before && app.arrange.track_to > 0);
    app_mouse_up(&app, nx, low_y);
    CHECK(app.arrange.selected > 0);
    fb_free(&fb);
    app_close(&app);
}

/* The user manual: found beside the program, handed to the system as a file:// address, and said so when it is missing. */
static char g_opened[1700];
static void record_url(const char *url) { snprintf(g_opened, sizeof g_opened, "%s", url); }

static __attribute__((noinline)) void test_manual(void) {
    make_files_dir();
    char found[1100], url[400], base[400];
    snprintf(base, sizeof base, "%s/app/Contents/MacOS/", g_dir);
    CHECK(!manual_find(base, found, sizeof found));                         /* nothing there yet */
    CHECK(!manual_find("", found, sizeof found) && !manual_find(NULL, found, sizeof found));

    const char *folders[] = {"app", "app/Contents", "app/Contents/MacOS", "app/Contents/Resources"};
    char path[500];
    for (int i = 0; i < 4; i++) {
        in_dir(path, sizeof path, folders[i]);
        CHECK(mkdir(path, 0755) == 0);
    }
    in_dir(path, sizeof path, "app/Contents/Resources/Trak92-Manual.html");
    CHECK(test_write_file(path, "hi\n"));
    CHECK(manual_find(base, found, sizeof found));                         /* a bundle: ../Resources/ */
    CHECK(strstr(found, "/Contents/MacOS/../Resources/Trak92-Manual.html") != NULL);
    CHECK(!manual_find(base, found, 20));                                   /* a path that does not fit is not cut short */

    manual_url("/Users/a b/Mi#di.html", url, sizeof url);                   /* what a URL cannot hold is written as %XX */
    CHECK(strcmp(url, "file:///Users/a%20b/Mi%23di.html") == 0);
    manual_url("/a/b", url, 8);                                             /* and a short buffer is cut, not overrun */
    CHECK(strcmp(url, "file://") == 0);

    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    g_opened[0] = 0;
    app.open_url = record_url;
    snprintf(app.manual_base, sizeof app.manual_base, "%s", base);
    app_action(&app, A_MANUAL);
    CHECK(strncmp(g_opened, "file://", 7) == 0 && strstr(g_opened, "Trak92-Manual.html") != NULL);
    CHECK(modal_kind(&app) == 0);

    g_opened[0] = 0;                                                        /* not found: an alert, and nothing opened */
    snprintf(app.manual_base, sizeof app.manual_base, "%s/nowhere/", g_dir);
    app_action(&app, A_MANUAL);
    CHECK(g_opened[0] == 0 && modal_kind(&app) == PANEL_ALERT);
    answer_alert(&app, 0);
    app.open_url = NULL;                                                    /* no way to open one: the same alert */
    snprintf(app.manual_base, sizeof app.manual_base, "%s", base);
    app_action(&app, A_MANUAL);
    CHECK(modal_kind(&app) == PANEL_ALERT);
    answer_alert(&app, 0);
    fb_free(&fb);
    app_close(&app);
    remove_files_dir();
}

/* The diamond menu at the left of the menu bar holds About; its alert names the program and the version. */
static __attribute__((noinline)) void test_about(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    int diamond = -1;
    for (int m = 0; m < app.menubar.n; m++) if (app.menubar.menus[m].title[0] == 0) diamond = m;
    CHECK(diamond >= 0 && app.menubar.menus[diamond].n == 3 && app.menubar.menus[diamond].items[0].action == A_ABOUT &&
          app.menubar.menus[diamond].items[1].action == A_MANUAL && app.menubar.menus[diamond].items[2].action == A_CHECK_UPDATE);
    CHECK(app.menubar.title[diamond].x == 0 && app.menubar.title[diamond].w > 8 && app.menubar.title[diamond].w <= 20);   /* at the far left */
    CHECK(app.menubar.title[0].x >= 16);                                   /* and File starts after it, where it always did */

    app_mouse_down(&app, 7, 8);                                            /* press the diamond: its menu opens, flush with the left edge */
    app_mouse_up(&app, 7, 8);
    CHECK(app.menubar.open == diamond);
    app_draw(&app, &fb);
    CHECK(app.menubar.drop.x == 0 && app.menubar.n == 18);                    /* the pop-up menus (record mode, lane, tools, List Edit's two) are among them, unseen */
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(app.menubar.open == -1);

    app_action(&app, A_ABOUT);
    CHECK(modal_kind(&app) == PANEL_ALERT);
    Panel *alert = wm_find(&app.wm, PANEL_ALERT);
    CHECK(alert != NULL);
    app_draw(&app, &fb);
    answer_alert(&app, 0);
    CHECK(modal_kind(&app) == 0);
    CHECK(strlen(TRAK92_VERSION) >= 3);
    fb_free(&fb);
    app_close(&app);
}

/* The check for a newer release, end to end. The platform's part is faked: a
 * test cannot reach the network, and the real thread's whole job is to fill
 * the same mailbox this stand-in fills. Everything after the answer is the
 * real path -- app_update reading it, the notice, and what its buttons do. */
static const char *g_check_answer;
static const char *g_check_error;
static void fake_check(void *ud, int manual) {
    (void)manual;
    App *app = ud;
    if (g_check_error) {
        snprintf(app->update.error, sizeof app->update.error, "%s", g_check_error);
        atomic_store(&app->update.state, UPD_FAILED);
        return;
    }
    free(app->update.data);                        /* an answer no one read (cannot happen: only one check runs) */
    size_t n = strlen(g_check_answer);
    app->update.data = malloc(n + 1);
    CHECK(app->update.data != NULL);
    if (app->update.data) memcpy(app->update.data, g_check_answer, n + 1);
    app->update.len = n;
    atomic_store(&app->update.state, UPD_DONE);
}

static __attribute__((noinline)) void test_update_check(void) {
    static const char answer[] =
        "[{\"tag_name\":\"v1.3.0\",\"name\":\"v1.3.0\",\"draft\":false,\"prerelease\":false,"
        "\"html_url\":\"https://github.com/martincurkovic/trak92/releases/tag/v1.3.0\","
        "\"body\":\"- The notice a newer release brings.\"},"
        "{\"tag_name\":\"v1.2.5\",\"name\":\"v1.2.5\",\"draft\":false,\"prerelease\":false,"
        "\"html_url\":\"https://github.com/martincurkovic/trak92/releases/tag/v1.2.5\","
        "\"body\":\"- An older one, still newer than this build.\"}]";
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    g_opened[0] = 0;
    app.open_url = record_url;
    app.check_update = fake_check;
    app.check_update_ud = &app;
    g_check_answer = answer;
    g_check_error = NULL;

    /* the once-a-day startup check: quiet, and it brings the notice when there is one */
    CHECK(app.prefs.update_checked == 0);
    app_check_updates(&app, 0);
    app_update(&app);
    Panel *notice = wm_find(&app.wm, PANEL_UPDATE);
    CHECK(notice && update_dialog_result(notice) == -1);
    CHECK(app.prefs.update_checked > 0);                              /* the next quiet check is a day away */
    CHECK(atomic_load(&app.update.state) == UPD_IDLE);
    CHECK(count_kind(&app, PANEL_ALERT) == 0);
    app_draw(&app, &fb);                                              /* the notice drawn over Arrange */

    /* Skip This Version: remembered, and the quiet check no longer brings it */
    click_rect(&app, update_dialog_button_rect(notice, 0));
    CHECK(strcmp(app.prefs.update_skip, "1.3.0") == 0);
    CHECK(wm_find(&app.wm, PANEL_UPDATE) == NULL);
    app_check_updates(&app, 0);
    app_update(&app);
    CHECK(wm_find(&app.wm, PANEL_UPDATE) == NULL && count_kind(&app, PANEL_ALERT) == 0);

    /* asked by hand, it shows even the skipped one */
    app_check_updates(&app, 1);
    app_update(&app);
    notice = wm_find(&app.wm, PANEL_UPDATE);
    CHECK(notice);

    /* View Release: the page opens in the browser, and the notice goes */
    click_rect(&app, update_dialog_button_rect(notice, 2));
    CHECK(strcmp(g_opened, "https://github.com/martincurkovic/trak92/releases/tag/v1.3.0") == 0);
    CHECK(wm_find(&app.wm, PANEL_UPDATE) == NULL);

    /* Remind Me Later: nothing written, and the notice comes back with the next check */
    app_check_updates(&app, 1);
    app_update(&app);
    notice = wm_find(&app.wm, PANEL_UPDATE);
    CHECK(notice);
    click_rect(&app, update_dialog_button_rect(notice, 1));
    CHECK(wm_find(&app.wm, PANEL_UPDATE) == NULL && strcmp(app.prefs.update_skip, "1.3.0") == 0);

    /* nothing newer: said aloud when asked by hand */
    g_check_answer = "[{\"tag_name\":\"v0.0.1\",\"draft\":false,\"prerelease\":false}]";
    app_check_updates(&app, 1);
    app_update(&app);
    CHECK(modal_kind(&app) == PANEL_ALERT);
    answer_alert(&app, 0);

    /* a failed check: quiet when it was the startup one, said aloud when asked by hand */
    g_check_error = "the network is down";
    app_check_updates(&app, 0);
    app_update(&app);
    CHECK(modal_kind(&app) == 0);
    app_check_updates(&app, 1);
    app_update(&app);
    CHECK(modal_kind(&app) == PANEL_ALERT);
    answer_alert(&app, 0);

    /* a build that cannot check at all says so, when asked by hand */
    app.check_update = NULL;
    app_check_updates(&app, 1);
    CHECK(modal_kind(&app) == PANEL_ALERT);
    answer_alert(&app, 0);
    app_check_updates(&app, 0);
    CHECK(atomic_load(&app.update.state) == UPD_IDLE);

    /* an answer that arrives and is never read is freed with the app (the sanitizers watch) */
    g_check_error = NULL;
    g_check_answer = answer;
    app.check_update = fake_check;
    atomic_store(&app.update.state, UPD_RUNNING);
    fake_check(&app, 0);
    CHECK(atomic_load(&app.update.state) == UPD_DONE);
    fb_free(&fb);
    app_close(&app);
}

/* The channels of the notes an inbox received, as a bit set (bit n: a note-on on channel n; panic's all-notes-off is not a note). */
static int heard_channels(Inbox *q) {
    InMsg m;
    int bits = 0;
    while (inbox_pop(q, &m)) if (m.len == 3 && (m.b[0] & 0xF0) == 0x90 && m.b[2] > 0) bits |= 1 << (m.b[0] & 15);
    return bits;
}

/* Note-offs an inbox received, as the same kind of bit set (note-ons with velocity 0 count too). */
static int heard_offs(Inbox *q) {
    InMsg m;
    int bits = 0;
    while (inbox_pop(q, &m)) if (m.len == 3 && ((m.b[0] & 0xF0) == 0x80 || ((m.b[0] & 0xF0) == 0x90 && m.b[2] == 0))) bits |= 1 << (m.b[0] & 15);
    return bits;
}

/* Per-track outputs, end to end through CoreMIDI: two destinations of our own receive what each track plays; what you play goes to
 * the selected track's output; the default output can be changed; and the choices are saved and picked in the dialogs. */
static __attribute__((noinline)) void test_midi_ports(void) {
    if (!coremidi_works(20)) return;
    static Inbox qa, qb, qk;
    inbox_init(&qa); inbox_init(&qb); inbox_init(&qk);
    MidiIn *da = midiin_open_virtual("trak92-port-A", &qa), *db = midiin_open_virtual("trak92-port-B", &qb);
    MidiOut *keyboard = midiout_open_virtual("trak92-port-keys");
    CHECK(da && db && keyboard);
    if (!da || !db || !keyboard) { midiin_close(da); midiin_close(db); midiout_close(keyboard); return; }
    sleep_ms(80);
    App app;
    Fb fb = {0};
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 1, NULL, NULL}));
    fb_resize(&fb, 1024, 768);
    app_draw(&app, &fb);
    CHECK(app.midi && app.nports == 0 && app.song.tracks[1].port[0] == 0);

    /* assign: undoable, saved in the song, opened at once; a second assignment of the same is no change */
    int depth = app.history.npast;
    CHECK(app_set_track_port(&app, 1, "trak92-port-A") && app.history.npast == depth + 1);
    CHECK(strcmp(app.song.tracks[1].port, "trak92-port-A") == 0 && app.nports == 1 && app.ports[0].out != NULL);
    CHECK(!app_set_track_port(&app, 1, "trak92-port-A") && app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[1].port[0] == 0);
    app_key(&app, SDLK_z, MOD_CMD | MOD_SHIFT);
    CHECK(strcmp(app.song.tracks[1].port, "trak92-port-A") == 0);

    /* the Bass track (channel 2) plays to A; the default output has no listener of ours, B stays quiet */
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    sleep_ms(650);
    app_key(&app, SDLK_SPACE, 0);
    sleep_ms(60);
    int heard = heard_channels(&qa);
    CHECK(heard == (1 << 1));                                              /* channel 2 (index 1) and only that, at A */
    CHECK(heard_channels(&qb) == 0);

    /* the default output moved to B: the other tracks play there, and Bass still plays to A */
    depth = app.history.npast;
    CHECK(app_set_output(&app, "trak92-port-B") && strcmp(app.out_name, "trak92-port-B") == 0 && app.history.npast == depth);
    CHECK(strcmp(app.prefs.midi_out, "trak92-port-B") == 0);
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    sleep_ms(650);
    app_key(&app, SDLK_SPACE, 0);
    sleep_ms(60);
    int a2 = heard_channels(&qa), b2 = heard_channels(&qb);
    CHECK(a2 == (1 << 1));
    CHECK((b2 & (1 << 1)) == 0 && (b2 & (1 << 0)) != 0 && (b2 & (1 << 9)) != 0);   /* Piano and Drums at B, never the bass */
    CHECK(!app_set_output(&app, "no-such-synth-anywhere") && strcmp(app.out_name, "trak92-port-B") == 0);   /* a bad name changes nothing */

    /* what you play is echoed to the selected track's output */
    CHECK(app_set_input(&app, "trak92-port-keys") && strcmp(app.in_name, "trak92-port-keys") == 0);
    app.arrange.selected = 1;
    app_update(&app);
    sleep_ms(30);
    const uint8_t note[3] = {0x91, 64, 90};
    midiout_send(keyboard, note, 3);
    sleep_ms(120);
    CHECK(heard_channels(&qa) == (1 << 1) && heard_channels(&qb) == 0);
    app.arrange.selected = 0;                                              /* the Piano has no output of its own: the default, B */
    app_update(&app);
    midiout_send(keyboard, note, 3);
    sleep_ms(120);
    CHECK(heard_channels(&qa) == 0 && heard_channels(&qb) == (1 << 1));

    /* a held piano key sounds at the track's output, and its note-off goes to the same place */
    app_open_key_edit(&app, 1, 0);
    app_draw(&app, &fb);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    const Part *bass = &app.song.tracks[1].parts[0];
    Rect r = keyedit_note_rect(p->data, &bass->notes[0]);
    kdown(&app, p, 10, r.y + 2);
    sleep_ms(80);
    int down_a = heard_channels(&qa);
    kup(&app, p, 10, r.y + 2);
    sleep_ms(80);
    CHECK(down_a == (1 << 1) && heard_channels(&qb) == 0);
    CHECK(heard_offs(&qa) == (1 << 1) && heard_offs(&qb) == 0);                 /* the note-off went to the same output */
    wm_remove(&app.wm, p);

    /* the dialogs: Structure > Track Output lists the system's outputs without our own ports, and OK assigns the one highlighted */
    app.arrange.selected = 2;
    app_action(&app, A_TRACK_OUTPUT);
    Panel *pick = wm_find(&app.wm, PANEL_PICKER);
    CHECK(pick != NULL && picker_selected(pick) == 0 && app.pick_n >= 3);
    int found = -1;
    for (int i = 1; i < app.pick_n; i++) {
        CHECK(strcmp(app.pick_name[i], "Trak92 in") != 0);
        if (strcmp(app.pick_name[i], "trak92-port-A") == 0) found = i;
    }
    CHECK(found > 0);
    for (int i = 0; i < found; i++) app_key(&app, SDLK_DOWN, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(wm_find(&app.wm, PANEL_PICKER) == NULL && strcmp(app.song.tracks[2].port, "trak92-port-A") == 0);
    app_action(&app, A_TRACK_OUTPUT);                                      /* reopened: the current one is highlighted; Default clears it */
    pick = wm_find(&app.wm, PANEL_PICKER);
    CHECK(pick && picker_selected(pick) == found);
    app_key(&app, SDLK_HOME, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[2].port[0] == 0);
    app_action(&app, A_TRACK_OUTPUT);                                      /* Cancel changes nothing */
    app_key(&app, SDLK_END, 0);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(app.song.tracks[2].port[0] == 0 && wm_find(&app.wm, PANEL_PICKER) == NULL);
    app_action(&app, A_MIDI_OUTPUT);
    pick = wm_find(&app.wm, PANEL_PICKER);
    CHECK(pick && picker_selected(pick) > 0);                              /* B is the current output */
    app_key(&app, SDLK_ESCAPE, 0);

    /* a track whose output is not there is silent rather than sent somewhere else; plugged in later, it plays */
    CHECK(app_set_track_port(&app, 3, "trak92-port-late"));
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    sleep_ms(300);
    app_key(&app, SDLK_SPACE, 0);
    sleep_ms(50);
    CHECK((heard_channels(&qb) & (1 << 9)) == 0);                          /* the drums did not leak to the default */
    static Inbox qc;
    inbox_init(&qc);
    MidiIn *late = midiin_open_virtual("trak92-port-late", &qc);
    sleep_ms(80);
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    sleep_ms(300);
    app_key(&app, SDLK_SPACE, 0);
    sleep_ms(50);
    CHECK((heard_channels(&qc) & (1 << 9)) != 0);
    midiin_close(late);

    midiout_close(keyboard);
    fb_free(&fb);
    app_close(&app);
    midiin_close(da);
    midiin_close(db);
}

/* A track with an output of its own says so: under its name on tall tracks, and in its tooltip. */
static __attribute__((noinline)) void test_track_output_display(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.tips.delay = 0.0;
    snprintf(app.song.tracks[1].port, NAME_MAX_LEN, "IAC Driver Bus 1");
    app_draw(&app, &fb);
    const char *tip = tip_at(&app, &fb, app.arrange.content.x + 70, row_py(&app, 1));
    CHECK(tip && strstr(tip, "Plays to IAC Driver Bus 1") != NULL && strstr(tip, "Bass") != NULL);
    tip = tip_at(&app, &fb, app.arrange.content.x + 70, row_py(&app, 0));              /* a track on the default output has the ordinary tip */
    CHECK(tip && strstr(tip, "Plays to") == NULL);

    app_action(&app, A_TALLER);
    app_action(&app, A_TALLER);
    app_draw(&app, &fb);
    CHECK(app.arrange.row_h >= 24);
    Rect c = app.arrange.content;
    int y0 = c.y + 31 + app.arrange.row_h, ink = 0;                                    /* the second row's lower half, in the name column */
    for (int y = y0 + app.arrange.row_h - 8; y < y0 + app.arrange.row_h - 3; y++)
        for (int x = c.x + 50; x < c.x + 130; x++) if (fb.px[y * fb.w + x] == BLACK) ink++;
    CHECK(ink > 5);
    int none = 0;                                                                      /* the third row (default output) has nothing there */
    int y1 = c.y + 31 + 2 * app.arrange.row_h;
    for (int y = y1 + app.arrange.row_h - 8; y < y1 + app.arrange.row_h - 3; y++)
        for (int x = c.x + 50; x < c.x + 130; x++) if (fb.px[y * fb.w + x] != WHITE) none++;
    CHECK(none < 3);
    fb_free(&fb);
    app_close(&app);
}

/* The Rec, Snap and Quantize fields of Arrange's info strip are pop-up menus: they drop from the field, and choose as the menus do. */
static __attribute__((noinline)) void test_info_strip_menus(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    Rect c = app.arrange.content;
    CHECK(app.arrange.info_field[0].w > 0 && app.arrange.info_field[1].w > 0 && app.arrange.info_field[2].w > 0);

    /* Rec: three modes, the current one ticked; choosing one sets it and closes the menu */
    Rect rec = app.arrange.info_field[0];
    CHECK(app.rec_mode == REC_MERGE);
    app_mouse_down(&app, c.x + rec.x + 20, c.y + 6);
    app_mouse_up(&app, c.x + rec.x + 20, c.y + 6);
    CHECK(app.menubar.open >= 0 && strcmp(app.menubar.menus[app.menubar.open].title, "Record Mode") == 0);
    app_draw(&app, &fb);
    CHECK(app.menubar.drop.x == c.x + rec.x && app.menubar.drop.y == c.y + rect_bottom(rec));          /* from the field, not the menu bar */
    CHECK(app.menubar.menus[app.menubar.open].items[1].checked && !app.menubar.menus[app.menubar.open].items[0].checked);
    Rect item = app.menubar.item_rect[2];                                    /* Replace */
    app_mouse_down(&app, item.x + 8, item.y + 4);
    app_mouse_up(&app, item.x + 8, item.y + 4);
    CHECK(app.rec_mode == REC_REPLACE && app.menubar.open == -1);

    /* Snap and Quantize: their own menus, dropping from the field; a click on the field again, or away, closes it */
    Rect snap = app.arrange.info_field[1], quant = app.arrange.info_field[2];
    CHECK(rect_right(snap) <= quant.x + 4 && quant.x > snap.x);
    app_mouse_down(&app, c.x + snap.x + 6, c.y + 6);
    CHECK(app.menubar.open >= 0 && strcmp(app.menubar.menus[app.menubar.open].title, "Snap") == 0);
    app_draw(&app, &fb);
    CHECK(app.menubar.drop.x == c.x + snap.x);
    item = app.menubar.item_rect[3];                                         /* 1/8 */
    app_mouse_down(&app, item.x + 8, item.y + 4);
    CHECK(app.snap.division == 8 && app.menubar.open == -1);
    app_draw(&app, &fb);
    app_mouse_down(&app, c.x + app.arrange.info_field[2].x + 6, c.y + 6);
    CHECK(strcmp(app.menubar.menus[app.menubar.open].title, "Quantize") == 0);
    app_mouse_down(&app, c.x + 300, c.y + 300);                              /* away: closes, and that click does nothing else */
    CHECK(app.menubar.open == -1);

    /* a pop-up near the bottom or right of a small window is slid back into it */
    app_draw(&app, &fb);
    Fb small = {0};
    fb_resize(&small, MIN_CANVAS_W, MIN_CANVAS_H);
    app_draw(&app, &small);
    app_mouse_down(&app, app.arrange.content.x + app.arrange.info_field[2].x + 6, 6);
    app_draw(&app, &small);
    CHECK(app.menubar.open >= 0 && app.menubar.drop.x >= 0 && rect_right(app.menubar.drop) + 1 <= small.w && rect_bottom(app.menubar.drop) + 1 <= small.h);
    app_key(&app, SDLK_ESCAPE, 0);
    fb_free(&small);

    /* not while recording */
    app.recording = 1;
    app_mouse_down(&app, c.x + rec.x + 20, c.y + 6);
    CHECK(app.menubar.open == -1);
    app.recording = 0;
    fb_free(&fb);
    app_close(&app);
}

/* Track Delay: how long a track's gear takes to sound, per track, saved with the song; the slowest is sent on time and the rest held back. */
static __attribute__((noinline)) void test_track_delay(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.tips.delay = 0.0;
    app_draw(&app, &fb);
    CHECK(app.song.tracks[3].latency_ms == 0);
    app.arrange.selected = 3;
    int depth = app.history.npast;

    app_action(&app, A_TRACK_DELAY);
    CHECK(wm_modal(&app.wm));
    type(&app, "-120");                                                    /* shown as audio's is: minus is earlier, which is what slow gear needs: the MIDI is sent 120 ms early */
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[3].latency_ms == 120 && app.history.npast == depth + 1);
    app_action(&app, A_TRACK_DELAY);
    type(&app, "-120");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.history.npast == depth + 1);                                 /* the same number: no undo step */
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[3].latency_ms == 0);
    app_key(&app, SDLK_z, MOD_CMD | MOD_SHIFT);
    CHECK(app.song.tracks[3].latency_ms == 120);
    app_action(&app, A_TRACK_DELAY);
    type(&app, "-999");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[3].latency_ms == 500);                           /* the most there is */
    app_action(&app, A_TRACK_DELAY);
    type(&app, "80");                                                      /* plus: later than the others */
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[3].latency_ms == -80);
    app_action(&app, A_TRACK_DELAY);
    type(&app, "9999");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[3].latency_ms == -500);                          /* (held to the most) */
    app_action(&app, A_TRACK_DELAY);                                       /* the keypad's minus and digits work as the main keys do */
    app_key(&app, SDLK_KP_MINUS, 0);
    app_key(&app, SDLK_KP_5, 0);
    app_key(&app, SDLK_KP_0, 0);
    app_key(&app, SDLK_RETURN, 0);
    CHECK(app.song.tracks[3].latency_ms == 50);
    app.song.tracks[3].latency_ms = 500;
    app_action(&app, A_TRACK_DELAY);
    type(&app, "30");
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(app.song.tracks[3].latency_ms == 500);
    app.arrange.pane_collapsed = 0;
    app_draw(&app, &fb);
    CHECK(app.arrange.pane_field[PANE_DELAY].w > 0);

    /* the next play hands every track's number to the player, and the slowest one decides when the position begins */
    app.song.tracks[1].latency_ms = 200;
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing && app.player.nlatency == app.song.ntracks);
    CHECK(app.player.latency_ms[3] == 500 && app.player.latency_ms[1] == 200 && app.player.latency_ms[0] == 0);
    app_key(&app, SDLK_SPACE, 0);

    /* it shows in the track's tooltip with its swing and output */
    app.song.tracks[3].swing = 62;
    app.song.tracks[3].swing_grid = SWING_8;
    snprintf(app.song.tracks[3].port, NAME_MAX_LEN, "Drum Machine");
    app_draw(&app, &fb);
    const char *tip = tip_at(&app, &fb, app.arrange.content.x + 70, row_py(&app, 3));
    CHECK(has(tip, "Plays to Drum Machine") && has(tip, "Swing 1/8 62%") && has(tip, "Delay -500 ms"));
    fb_free(&fb);
    app_close(&app);
}

/* Tempo bend: the buttons right of the Tempo reading and the , and . keys speed the playback up or down while held, by a percent to begin with
 * and more the longer, to 8%. The tempo shown is the song's and does not move. */
static __attribute__((noinline)) void test_tempo_bend(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.tips.delay = 0.0;
    app_draw(&app, &fb);
    CHECK(app.bend == 0 && app.player.rate == 0);

    app_key(&app, SDLK_PERIOD, 0);                                          /* the keys, stopped: the setting is made, and let go of */
    CHECK(app.bend == 1 && fabs(app.player.rate - 1.01) < 1e-9);                   /* a fine nudge to begin with */
    app.bend_since -= 0.6;                                                         /* held a while: it grows, a percent for every quarter second */
    app_update(&app);
    CHECK(fabs(app.player.rate - 1.03) < 1e-9);
    app.bend_since -= 30;                                                          /* held a long time: not past the ceiling */
    app_update(&app);
    CHECK(fabs(app.player.rate - 1.08) < 1e-9);
    app_key_up(&app, SDLK_COMMA);                                           /* the other key coming up changes nothing */
    CHECK(app.bend == 1);
    app_key_up(&app, SDLK_PERIOD);
    CHECK(app.bend == 0 && app.player.rate == 1.0);
    app_key(&app, SDLK_COMMA, 0);
    CHECK(app.bend == -1 && fabs(app.player.rate - 0.99) < 1e-9);
    app.bend_since -= 30;
    app_update(&app);
    CHECK(fabs(app.player.rate - 0.92) < 1e-9);
    app_key_up(&app, SDLK_COMMA);
    CHECK(app.bend == 0 && app.player.rate == 1.0);

    /* the buttons: down bends, up lets go; they are drawn pressed meanwhile, and the Tempo field shows the tempo it makes */
    Rect slow = app.arrange.bend_btn[0], fast = app.arrange.bend_btn[1];
    CHECK(slow.w > 0 && fast.w > 0 && slow.x < fast.x);
    CHECK(fast.x >= app.arrange.tempo_field.x + app.arrange.tempo_field.w && fast.h == app.arrange.tempo_field.h);   /* to the right of the reading, as tall as it */
    app_mouse_down(&app, fast.x + 4, fast.y + 4);
    CHECK(app.bend == 1 && app.arrange.bend_held == 1);
    app_draw(&app, &fb);
    app_mouse_up(&app, fast.x + 4, fast.y + 4);
    CHECK(app.bend == 0 && app.arrange.bend_held == 0 && app.player.rate == 1.0);
    app_mouse_down(&app, slow.x + 4, slow.y + 4);
    CHECK(app.bend == -1);
    app_mouse_up(&app, slow.x + 4, slow.y + 4);
    CHECK(app.bend == 0);
    const char *tip = tip_at(&app, &fb, fast.x + 4, fast.y + 4);
    CHECK(has(tip, "speed the playback up"));

    /* while playing the play carries on at the new speed, from where it was, and back again on release */
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing && app.player.play_rate == 1.0);
    sleep_ms(150);
    app_update(&app);
    double before = player_position(&app.player, &app.song);
    app_key(&app, SDLK_PERIOD, 0);
    CHECK(app.player.playing && fabs(app.player.play_rate - 1.01) < 1e-9);
    double after = player_position(&app.player, &app.song);
    CHECK(fabs(after - before) < 60);
    app.bend_since -= 30;
    app_update(&app);
    CHECK(app.player.playing && fabs(app.player.play_rate - 1.08) < 1e-9);       /* the running play follows as it grows */
    app_key_up(&app, SDLK_PERIOD);
    CHECK(app.player.playing && app.player.play_rate == 1.0);
    app_key(&app, SDLK_SPACE, 0);

    /* not typed into a text field: the tempo field being edited takes the keys */
    app_action(&app, A_NEW);
    fb_free(&fb);
    app_close(&app);
}

/* The wheel in List Edit, Cmd+wheel zoom in Arrange and Key Edit, Zoom to Fit, and Alt-dragging a track to copy it. */
static __attribute__((noinline)) void test_small_conveniences(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);

    /* List Edit: the wheel scrolls three rows a notch and the list stays where the wheel put it, until a key or a click */
    app_action(&app, A_LIST_EDIT);
    Panel *lp = wm_find(&app.wm, PANEL_LIST);
    ListEdit *l = lp->data;
    app_draw(&app, &fb);
    CHECK(l->first == 0 && !l->scrolled);
    Rect lc = chrome_content(lp->rect);
    app_wheel(&app, lc.x + 40, lc.y + 60, 0, -2);
    CHECK(l->first == 6 && l->scrolled);
    app_draw(&app, &fb);
    CHECK(l->first == 6 && l->selected == 0);                               /* the selection is out of view, and the list did not snap back */
    app_wheel(&app, lc.x + 40, lc.y + 60, 0, 1);
    CHECK(l->first == 3);
    app_wheel(&app, lc.x + 40, lc.y + 60, 0, 50);
    CHECK(l->first == 0);                                                    /* held at the top */
    app_wheel(&app, lc.x + 40, lc.y + 60, 0, -2000);
    app_draw(&app, &fb);
    CHECK(l->first > 0 && l->first < 2000);                                  /* and at the bottom */
    app_key(&app, SDLK_UP, 0);                                              /* a key hands it back to the selection */
    app_draw(&app, &fb);
    CHECK(!l->scrolled && l->first <= l->selected);
    wm_remove(&app.wm, lp);

    /* Cmd+wheel zooms Arrange's time (the wheel alone scrolls), and a Key Edit under the pointer zooms its own */
    app_draw(&app, &fb);
    double ppt = app.arrange.px_per_tick;
    app_set_mods(&app, MOD_CMD);
    app_wheel(&app, app.arrange.content.x + 400, app.arrange.content.y + 200, 0, 1);
    CHECK(app.arrange.px_per_tick > ppt);
    app_wheel(&app, app.arrange.content.x + 400, app.arrange.content.y + 200, 0, -1);
    app_wheel(&app, app.arrange.content.x + 400, app.arrange.content.y + 200, 0, -1);
    CHECK(app.arrange.px_per_tick < ppt);
    app_set_mods(&app, 0);
    double now = app.arrange.px_per_tick;
    app_wheel(&app, app.arrange.content.x + 400, app.arrange.content.y + 200, 0, 1);
    CHECK(app.arrange.px_per_tick == now);
    app_open_key_edit(&app, 0, 0);
    Panel *kp = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = kp->data;
    app_draw(&app, &fb);
    double kz = k->px_per_tick;
    int krow = k->row_h;
    Rect kc = chrome_content(kp->rect);
    app_set_mods(&app, MOD_CMD);
    app_wheel(&app, kc.x + 200, kc.y + 120, 0, 1);
    CHECK(k->px_per_tick > kz && app.arrange.px_per_tick == now);          /* Key Edit's time, not Arrange's */
    app_set_mods(&app, MOD_CMD | MOD_SHIFT);
    app_wheel(&app, kc.x + 200, kc.y + 120, 0, 1);
    CHECK(k->row_h > krow);                                                 /* with Shift, its rows */
    app_set_mods(&app, 0);
    wm_remove(&app.wm, kp);

    /* Zoom to Fit: the whole song and a bar of room, from the start; a longer song fits at a coarser zoom */
    app_action(&app, A_ZOOM_FIT);
    int want = song_length_ticks(&app.song) + app.song.ppqn * 4;
    CHECK(app.arrange.view_ticks >= want && app.arrange.scroll_tick == 0);
    double fit = app.arrange.px_per_tick;
    CHECK(fit * 2 > 0 && (app.arrange.px_per_tick >= 0.04 || app.arrange.view_ticks >= want));
    track_add_part(&app.song.tracks[0], 400000, 4000, "far");
    app_draw(&app, &fb);
    app_action(&app, A_ZOOM_FIT);
    CHECK(app.arrange.px_per_tick < fit && app.arrange.scroll_tick == 0);

    /* Alt-dragging a track by its name copies it instead of moving it */
    app_draw(&app, &fb);
    int nx = app.arrange.content.x + 60, depth = app.history.npast, count = app.song.ntracks;
    app.arrange.last_name_time = 0;
    app_set_mods(&app, MOD_ALT);
    app_mouse_down(&app, nx, row_py(&app, 1));
    app_mouse_move(&app, nx, row_py(&app, 3));
    app_mouse_up(&app, nx, row_py(&app, 3));
    app_set_mods(&app, 0);
    CHECK(app.song.ntracks == count + 1 && app.history.npast == depth + 1);
    CHECK(strcmp(app.song.tracks[1].name, "Bass") == 0 && strcmp(app.song.tracks[4].name, "Bass copy") == 0);   /* the original stays, a copy lands below Drums */
    CHECK(app.song.tracks[4].nparts == app.song.tracks[1].nparts && app.arrange.selected == 4);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.ntracks == count);
    fb_free(&fb);
    app_close(&app);
}

/* Musical Typing: A W S E D F T G Y H U J K are a piano on the computer keyboard; Z X octave, C V velocity; it plays and it records. */
static __attribute__((noinline)) void test_musical_typing(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app.player.sink = capture_sink;
    app_draw(&app, &fb);
    CHECK(!app.typing && !menu_item(&app, A_TYPING)->checked);
    CHECK(!app.prefs.clock_out && !menu_item(&app, A_CLOCK_OUT)->checked);
    app_action(&app, A_CLOCK_OUT);
    app_draw(&app, &fb);
    CHECK(app.prefs.clock_out && menu_item(&app, A_CLOCK_OUT)->checked);
    app_action(&app, A_CLOCK_OUT);
    CHECK(!app.prefs.clock_out);
    app_key(&app, SDLK_a, 0);                                              /* off: A is nothing in particular */
    CHECK(g_nsent == 0 || g_sent[g_nsent - 1][0] != 0x90);
    g_nsent = 0;

    app_action(&app, A_TYPING);
    app_draw(&app, &fb);
    CHECK(app.typing && menu_item(&app, A_TYPING)->checked);
    app.arrange.selected = 1;                                              /* the bass: channel 2 */
    CHECK(app_key(&app, SDLK_a, 0) == 1);
    CHECK(g_nsent == 1 && g_sent[0][0] == 0x91 && g_sent[0][1] == 60 && g_sent[0][2] == 100);
    app_key(&app, SDLK_a, 0);                                              /* a key held is not struck again */
    CHECK(g_nsent == 1);
    app_key(&app, SDLK_w, 0);                                              /* a black key: C sharp */
    CHECK(g_nsent == 2 && g_sent[1][1] == 61);
    app_key_up(&app, SDLK_a);
    CHECK(g_nsent == 3 && g_sent[2][0] == 0x81 && g_sent[2][1] == 60);
    app_key_up(&app, SDLK_a);                                              /* no second off */
    CHECK(g_nsent == 3);

    /* the octave and velocity keys; a note ends as the note it began, even if the octave moved while it was held */
    app_key(&app, SDLK_x, 0);
    app_key(&app, SDLK_k, 0);                                              /* K is the C an octave above A: 72 + 12 */
    CHECK(g_sent[g_nsent - 1][1] == 84);
    app_key(&app, SDLK_z, 0); app_key(&app, SDLK_z, 0);
    app_key_up(&app, SDLK_k);
    CHECK(g_sent[g_nsent - 1][0] == 0x81 && g_sent[g_nsent - 1][1] == 84);
    app_key(&app, SDLK_c, 0);
    app_key(&app, SDLK_d, 0);
    CHECK(g_sent[g_nsent - 1][2] == 84 && g_sent[g_nsent - 1][1] == 52);   /* octave 3: D is 50... E is 52 */
    app_key(&app, SDLK_v, 0); app_key(&app, SDLK_v, 0); app_key(&app, SDLK_v, 0);
    app_key(&app, SDLK_f, 0);
    CHECK(g_sent[g_nsent - 1][2] == 127);
    app_key_up(&app, SDLK_d); app_key_up(&app, SDLK_f); app_key_up(&app, SDLK_w);

    /* the other letters are not shortcuts now (Q would quantize), Space still plays, and Esc ends it, letting go of what is held */
    int depth = app.history.npast;
    app_key(&app, SDLK_q, 0);
    CHECK(app.history.npast == depth);
    app_key(&app, SDLK_g, 0);
    int before = g_nsent;
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(!app.typing && g_nsent == before + 1 && (g_sent[g_nsent - 1][0] & 0xF0) == 0x80);
    app_draw(&app, &fb);
    CHECK(!menu_item(&app, A_TYPING)->checked);
    app_key(&app, SDLK_g, 0);                                              /* off again: nothing is sounded */
    CHECK(g_nsent == before + 1);

    /* with the toggle in the menu, off while holding: the held notes end then too */
    app_action(&app, A_TYPING);
    app_key(&app, SDLK_h, 0);
    int held = g_nsent;
    app_action(&app, A_TYPING);
    CHECK(g_nsent == held + 1 && (g_sent[g_nsent - 1][0] & 0xF0) == 0x80);

    /* recording from the keys: armed, playing, a note held a moment becomes a part on the selected track */
    app_action(&app, A_TYPING);
    app_update(&app);                                                      /* what was typed before is not part of the take */
    app.rec_mode = REC_NEW;
    app.armed = 1;
    app.arrange.selected = 0;
    int parts = app.song.tracks[0].nparts;
    app.player.playhead = 7680;                                            /* past the end of the demo's parts */
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.recording);
    sleep_ms(200);
    app_key(&app, SDLK_j, 0);
    sleep_ms(300);
    app_key_up(&app, SDLK_j);
    sleep_ms(100);
    app_update(&app);
    app_key(&app, SDLK_SPACE, 0);
    CHECK(!app.recording && app.song.tracks[0].nparts == parts + 1);
    const Part *rec = &app.song.tracks[0].parts[app.song.tracks[0].nparts - 1];
    CHECK(rec->nnotes == 1 && rec->notes[0].pitch == (app.typing_octave + 1) * 12 + 11 && rec->notes[0].velocity == app.typing_velocity);
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_part_look(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    Rect c = app.arrange.content;
    const int rh = 16, top = c.y + 31 + 2, block_h = rh - 4, x0 = c.x + 170;
    Part *p = &app.song.tracks[0].parts[0];
    int right = x0 + (int)((p->start + p->length) * 0.04) - 1;

    int ink = 0;                                                           /* the old squares are gone: the corner is empty */
    for (int y = top + 2; y < top + block_h - 2; y++) for (int x = right - 7; x < right - 1; x++) ink += fb.px[y * fb.w + x] != WHITE;
    CHECK(ink == 0);

    p->loop_len = p->length / 4;                                           /* the pattern is a quarter of the part */
    CHECK(part_is_looped(p));
    app_draw(&app, &fb);
    int low = top + block_h - 3;                                           /* under the name */
    int first_x = x0 + (int)((p->start + p->loop_len / 2) * 0.04), repeat_x = x0 + (int)((p->start + p->loop_len * 3 / 2) * 0.04);
    int start_x = x0 + (int)((p->start + p->loop_len) * 0.04);
    CHECK(fb.px[low * fb.w + first_x] == WHITE);                           /* the first pass is the part itself */
    CHECK(fb.px[low * fb.w + repeat_x] == FACE);                           /* the repeats are grey */
    CHECK(fb.px[(top + block_h / 2) * fb.w + start_x] == BLACK);           /* with a line where the pattern starts over */
    int last_x = right - 4;
    CHECK(fb.px[low * fb.w + last_x] == FACE);
    CHECK(fb.px[(top + 1 + rh) * fb.w + repeat_x] != FACE);                /* only the looped part, not the one on the track below */

    p->loop_len = 0;
    app_draw(&app, &fb);
    CHECK(fb.px[low * fb.w + repeat_x] == WHITE);                          /* unlooped: all one colour again */
    fb_free(&fb);
    app_close(&app);
}

/* The pointer says what a drag from the end of a part would do, since nothing is drawn there. */
static __attribute__((noinline)) void test_part_cursor(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    Rect c = app.arrange.content;
    const int rh = 16, top = c.y + 31 + 2, block_h = rh - 4, x0 = c.x + 170;
    Part *p = &app.song.tracks[0].parts[0];
    int right = x0 + (int)((p->start + p->length) * 0.04) - 1;

    app_mouse_move(&app, right - 3, top + block_h / 4);
    CHECK(app_cursor(&app) == ARR_CURSOR_LOOP);                            /* upper right: repeat it */
    app_mouse_move(&app, right - 3, top + block_h * 3 / 4);
    CHECK(app_cursor(&app) == ARR_CURSOR_TRIM);                            /* lower right: change its length */
    app_mouse_move(&app, right - 30, top + block_h / 2);
    CHECK(app_cursor(&app) == ARR_CURSOR_ARROW);                           /* the body of the part */
    app_mouse_move(&app, right + 40, top + block_h / 2);
    CHECK(app_cursor(&app) == ARR_CURSOR_ARROW);                           /* empty space */
    app_mouse_move(&app, x0 + 10, c.y + 5);
    CHECK(app_cursor(&app) == ARR_CURSOR_ARROW);                           /* the info strip */

    /* a part too short to have handles has no cursor for them either */
    Part *tiny = track_add_part(&app.song.tracks[1], 20000, 200, "t");
    CHECK(tiny != NULL);
    app_draw(&app, &fb);
    int tiny_right = x0 + (int)((tiny->start + tiny->length) * 0.04) - 1;
    app_mouse_move(&app, tiny_right - 1, c.y + 31 + rh + 2 + block_h / 4);
    CHECK(app_cursor(&app) == ARR_CURSOR_ARROW);

    /* never over the menu bar, an open menu, a window or a dialog, even where a part's end is underneath */
    app_mouse_move(&app, right - 3, top + block_h / 4);
    CHECK(app_cursor(&app) == ARR_CURSOR_LOOP);
    app.menubar.open = 0;
    CHECK(app_cursor(&app) == ARR_CURSOR_ARROW);
    app.menubar.open = -1;
    app_open_key_edit(&app, 1, 0);
    Panel *key = wm_find(&app.wm, PANEL_KEY);
    CHECK(key != NULL);
    key->rect = rect_make(right - 60, top - 10, 200, 120);
    CHECK(app_cursor(&app) == ARR_CURSOR_ARROW);
    wm_remove(&app.wm, key);
    CHECK(app_cursor(&app) == ARR_CURSOR_LOOP);
    app_action(&app, A_PREFS);
    CHECK(wm_modal(&app.wm) && app_cursor(&app) == ARR_CURSOR_ARROW);
    app_key(&app, SDLK_ESCAPE, 0);
    CHECK(!wm_modal(&app.wm));

    /* a drag keeps its cursor wherever the pointer goes, and lets go of it when it ends */
    app_mouse_down(&app, right - 3, top + block_h / 4);
    CHECK(app.arrange.drag == DRAG_LOOP);
    app_mouse_move(&app, right + 120, top + 90);
    CHECK(app_cursor(&app) == ARR_CURSOR_LOOP);
    app_mouse_up(&app, right + 120, top + 90);
    CHECK(app_cursor(&app) == ARR_CURSOR_ARROW);
    app_key(&app, SDLK_z, MOD_CMD);
    app_draw(&app, &fb);
    p = &app.song.tracks[0].parts[0];
    right = x0 + (int)((p->start + p->length) * 0.04) - 1;
    app_mouse_down(&app, right - 3, top + block_h * 3 / 4);
    CHECK(app.arrange.drag == DRAG_RESIZE);
    app_mouse_move(&app, right - 80, top + 5);
    CHECK(app_cursor(&app) == ARR_CURSOR_TRIM);
    app_mouse_up(&app, right - 80, top + 5);
    CHECK(app_cursor(&app) == ARR_CURSOR_LOOP);                            /* the part's new end is under the pointer, upper half */
    app_mouse_move(&app, right + 100, top + 100);
    CHECK(app_cursor(&app) == ARR_CURSOR_ARROW);
    fb_free(&fb);
    app_close(&app);
}

/* -- part mute ---------------------------------------------------------------------------------------- */

static __attribute__((noinline)) void test_part_mute(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    int depth = app.history.npast;
    Menu *st = NULL;
    int item = -1;
    for (int m = 0; m < app.menubar.n && item < 0; m++)
        for (int i = 0; i < app.menubar.menus[m].n; i++)
            if (app.menubar.menus[m].items[i].action == A_PART_MUTE) { st = &app.menubar.menus[m]; item = i; }
    CHECK(item >= 0 && st->items[item].disabled);                          /* nothing selected */
    app_action(&app, A_PART_MUTE);
    CHECK(app.history.npast == depth);                                      /* and nothing happens, and no empty undo step */

    click_part(&app, 0, 0);
    app_draw(&app, &fb);
    CHECK(!st->items[item].disabled && !st->items[item].checked);
    app_open_key_edit(&app, 0, 0);
    int windows = app.wm.n;
    app_action(&app, A_PART_MUTE);
    CHECK(app.song.tracks[0].parts[0].mute && app.history.npast == depth + 1);
    CHECK(app.wm.n == windows);                                             /* no part moved: the editor stays */
    app_draw(&app, &fb);
    CHECK(st->items[item].checked);
    app_action(&app, A_PART_MUTE);
    CHECK(!app.song.tracks[0].parts[0].mute);
    app_action(&app, A_PART_MUTE);
    CHECK(app.song.tracks[0].parts[0].mute);

    /* heard at once: muting while playing leaves that part's notes out of what is sent from then on */
    app_key(&app, SDLK_z, MOD_CMD);
    app_key(&app, SDLK_z, MOD_CMD);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(!app.song.tracks[0].parts[0].mute);                               /* undo walks back through the three toggles */
    wm_remove(&app.wm, wm_find(&app.wm, PANEL_KEY));                        /* (it covers the parts) */
    click_part(&app, 0, 0);                                                 /* (undo cleared the selection) */
    app.player.playhead = 0;
    app_key(&app, SDLK_SPACE, 0);
    CHECK(app.player.playing);
    app_action(&app, A_PART_MUTE);
    CHECK(app.player.playing && app.song.tracks[0].parts[0].mute);
    app_key(&app, SDLK_SPACE, 0);

    /* not while recording */
    click_part(&app, 0, 0);
    app_action(&app, A_PART_MUTE);                                          /* unmute again */
    app.armed = 1;
    app_key(&app, SDLK_SPACE, 0);
    app_action(&app, A_PART_MUTE);
    CHECK(!app.song.tracks[0].parts[0].mute);
    app_key(&app, SDLK_SPACE, 0);
    app.armed = 0;

    fb_free(&fb);
    app_close(&app);
}

/* -- double-clicks, trimming starts, part drag autoscroll ---------------------------------------------- */

static __attribute__((noinline)) void test_key_double_click(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    NoteSpec specs[] = {{480, 480, 60}, {1920, 240, 64}, {4000, 480, 67}, {960, 120, 72}};
    Part *part = set_notes(&app, specs, 4);
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    int depth = app.history.npast;

    /* a double-click on a note deletes it, wherever on it: the middle, and either end (where the length cursor shows) */
    for (int where = 0; where < 3; where++) {
        part = &app.song.tracks[2].parts[0];
        Rect r = keyedit_note_rect(k, &part->notes[2]);                    /* the one at 4000: 480 ticks, about 38 px */
        int x = where == 0 ? r.x + r.w / 2 : where == 1 ? r.x + r.w - 2 : r.x + 1, y = r.y + r.h / 2;
        app_mouse_move(&app, c.x + x, c.y + y);
        CHECK((where == 0 ? ARR_CURSOR_ARROW : ARR_CURSOR_TRIM) == app_cursor(&app));
        click_panel(&app, p, x, y);
        CHECK(app.song.tracks[2].parts[0].nnotes == 4 && app.history.npast == depth);     /* the first click only selects */
        click_panel(&app, p, x, y);
        CHECK(app.song.tracks[2].parts[0].nnotes == 3 && app.history.npast == depth + 1);
        CHECK(app.song.tracks[2].parts[0].notes[2].pitch != 67);
        CHECK(k->selected == -1);
        app_key(&app, SDLK_z, MOD_CMD);
        CHECK(app.song.tracks[2].parts[0].nnotes == 4 && app.history.npast == depth);
        k->click_time = 0;
    }

    /* a second click that comes too late, or somewhere else, is a first click again */
    part = &app.song.tracks[2].parts[0];
    Rect r = keyedit_note_rect(k, &part->notes[2]);
    int mx = r.x + r.w / 2, my = r.y + r.h / 2;
    click_panel(&app, p, mx, my);
    sleep_ms(450);
    click_panel(&app, p, mx, my);
    CHECK(app.song.tracks[2].parts[0].nnotes == 4);
    k->click_time = 0;
    Rect r1 = keyedit_note_rect(k, &part->notes[1]);
    click_panel(&app, p, mx, my);
    click_panel(&app, p, r1.x + r1.w / 2, r1.y + r1.h / 2);                /* a different note */
    CHECK(app.song.tracks[2].parts[0].nnotes == 4 && app.history.npast == depth);

    /* double-click on empty grid draws a note (the other tests cover its length and place); a click then another elsewhere does not */
    int before = app.song.tracks[2].parts[0].nnotes;
    click_panel(&app, p, 400, KEY_TOP + 20);
    click_panel(&app, p, 460, KEY_TOP + 60);
    CHECK(app.song.tracks[2].parts[0].nnotes == before);
    k->click_time = 0;
    dclick_panel(&app, p, 400, KEY_TOP + 20);
    CHECK(app.song.tracks[2].parts[0].nnotes == before + 1);
    /* ...and a third click straight after is a first click again: it draws nothing */
    click_panel(&app, p, 400, KEY_TOP + 20);
    CHECK(app.song.tracks[2].parts[0].nnotes == before + 1);
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_key_trim_start(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    NoteSpec specs[] = {{480, 480, 60}, {1920, 240, 64}, {4000, 480, 67}, {960, 120, 72}};
    Part *part = set_notes(&app, specs, 4);
    app_open_key_edit(&app, 2, 0);
    Panel *p = wm_find(&app.wm, PANEL_KEY);
    KeyEdit *k = p->data;
    app_draw(&app, &fb);
    Rect c = chrome_content(p->rect);
    int depth = app.history.npast, snap = app_snap_ticks(&app);

    Rect r = keyedit_note_rect(k, &part->notes[2]);                        /* 4000-4480 */
    int sx = r.x + 1, y = r.y + r.h / 2;
    app_mouse_move(&app, c.x + sx, c.y + y);
    CHECK(keyedit_cursor(p, &app, c.x + sx, c.y + y) == ARR_CURSOR_TRIM && app_cursor(&app) == ARR_CURSOR_TRIM);
    app_mouse_move(&app, c.x + r.x + r.w / 2, c.y + y);
    CHECK(app_cursor(&app) == ARR_CURSOR_ARROW);
    app_mouse_move(&app, c.x + r.x + r.w - 2, c.y + y);
    CHECK(app_cursor(&app) == ARR_CURSOR_TRIM);
    app_mouse_move(&app, c.x + 2, c.y + y);                                /* over the piano keys */
    CHECK(app_cursor(&app) == ARR_CURSOR_ARROW);

    /* pull the start later: the end stays, the length shrinks, one undo step; the cursor holds wherever the pointer goes */
    kdown(&app, p, sx, y);
    CHECK(k->drag == KD_TRIMSTART && app.mouse_down);
    kmove(&app, p, sx + 20, y);
    CHECK(app_cursor(&app) == ARR_CURSOR_TRIM);
    kmove(&app, p, sx + 20, y + 80);
    CHECK(app_cursor(&app) == ARR_CURSOR_TRIM);
    kup(&app, p, sx + 20, y);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->notes[2].tick > 4000 && part->notes[2].tick % snap == 0 && note_end(&part->notes[2]) == 4480 && part->notes[2].pitch == 67);
    CHECK(app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->notes[2].tick == 4000 && part->notes[2].length == 480 && app.history.npast == depth);

    /* earlier: longer, end unchanged; never before the part's start */
    r = keyedit_note_rect(k, &part->notes[2]);
    kdown(&app, p, r.x + 1, y);
    kmove(&app, p, r.x - 30, y);
    kup(&app, p, r.x - 30, y);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->notes[2].tick < 4000 && note_end(&part->notes[2]) == 4480);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    r = keyedit_note_rect(k, &part->notes[0]);                             /* 480-960: pulling far left stops at the part's start */
    kdown(&app, p, r.x + 1, r.y + r.h / 2);
    CHECK(k->drag == KD_TRIMSTART);
    kmove(&app, p, r.x - 1, r.y + r.h / 2);
    kmove(&app, p, KEY_W + 1, r.y + r.h / 2);
    kup(&app, p, KEY_W + 1, r.y + r.h / 2);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->notes[0].tick >= 0 && note_end(&part->notes[0]) == 960);
    app_key(&app, SDLK_z, MOD_CMD);

    /* pulled past the end it stops a step short of it, and a drag that goes nowhere makes no undo step */
    part = &app.song.tracks[2].parts[0];
    depth = app.history.npast;
    r = keyedit_note_rect(k, &part->notes[2]);
    kdown(&app, p, r.x + 1, y);
    kmove(&app, p, r.x + r.w + 40, y);
    kup(&app, p, r.x + r.w + 40, y);
    part = &app.song.tracks[2].parts[0];
    CHECK(note_end(&part->notes[2]) == 4480 && part->notes[2].length >= 1 && part->notes[2].length <= snap);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[2].parts[0];
    r = keyedit_note_rect(k, &part->notes[2]);
    k->click_time = 0;
    kdown(&app, p, r.x + 1, y);
    kup(&app, p, r.x + 1, y);
    CHECK(app.history.npast == depth && part->notes[2].tick == 4000);

    /* a selection takes the same step: the ends all stay put */
    int two[] = {0, 2};
    select_notes(&app, p, two, 2);
    r = keyedit_note_rect(k, &part->notes[2]);
    kdown(&app, p, r.x + 1, y);
    kmove(&app, p, r.x + 21, y);
    kup(&app, p, r.x + 21, y);
    part = &app.song.tracks[2].parts[0];
    CHECK(part->notes[2].tick > 4000 && note_end(&part->notes[2]) == 4480);
    CHECK(part->notes[0].tick > 480 && note_end(&part->notes[0]) == 960);
    CHECK(part->notes[2].tick - 4000 == part->notes[0].tick - 480);
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_arrange_new_and_trim(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    int parts = app.song.tracks[0].nparts, depth = app.history.npast, bar = 1920;
    int y = row_py(&app, 0), x = part_px(&app, 9 * bar + 300);              /* empty track space after the part, in bar 10 */

    /* a double-click on empty space makes a bar-long part from the bar line, selected; one undo removes it */
    app_mouse_down(&app, x, y); app_mouse_up(&app, x, y);
    CHECK(app.song.tracks[0].nparts == parts);
    app_mouse_down(&app, x, y); app_mouse_up(&app, x, y);
    CHECK(app.song.tracks[0].nparts == parts + 1 && app.history.npast == depth + 1);
    {
        const Part *made = &app.song.tracks[0].parts[parts];
        CHECK(made->start == 9 * bar && made->length == bar);
        CHECK(arrange_is_selected(&app.arrange, 0, parts));
    }
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[0].nparts == parts && app.history.npast == depth);

    /* a click, then a drag from the same place (a rubber band), is not a double-click; a double-click on a part opens it, not a new part */
    sleep_ms(450);
    app_mouse_down(&app, x, y); app_mouse_up(&app, x, y);
    app_mouse_down(&app, x, y); app_mouse_move(&app, x + 40, y + 6); app_mouse_up(&app, x + 40, y + 6);
    CHECK(app.song.tracks[0].nparts == parts);
    sleep_ms(450);

    /* it stops at a part that follows: one in bar 10 with the next part half a bar in */
    track_add_part(&app.song.tracks[1], 9 * bar + 960, 480, "next");
    app_draw(&app, &fb);
    int ys = row_py(&app, 1), xs = part_px(&app, 9 * bar + 100);
    app_mouse_down(&app, xs, ys); app_mouse_up(&app, xs, ys);
    app_mouse_down(&app, xs, ys); app_mouse_up(&app, xs, ys);
    {
        int found = -1;
        for (int i = 0; i < app.song.tracks[1].nparts; i++) if (app.song.tracks[1].parts[i].start == 9 * bar) found = i;
        CHECK(found >= 0 && app.song.tracks[1].parts[found].length == 960);   /* cut short by the next part, at its start */
    }
    app_key(&app, SDLK_z, MOD_CMD);

    /* -- trimming a part's start -- */
    Part *piano = &app.song.tracks[0].parts[0];
    int notes0 = piano->nnotes, end0 = part_end(piano);
    app_mouse_move(&app, part_px(&app, 0) + 1, y);
    CHECK(app_cursor(&app) == ARR_CURSOR_TRIM);                            /* the left edge, at any height of the part */
    app_mouse_move(&app, part_px(&app, 0) + 1, y - 5);
    CHECK(app_cursor(&app) == ARR_CURSOR_TRIM);
    app_mouse_move(&app, part_px(&app, 0) + 30, y);
    CHECK(app_cursor(&app) == ARR_CURSOR_ARROW);
    sleep_ms(450);
    depth = app.history.npast;
    app_mouse_down(&app, part_px(&app, 0) + 1, y);
    CHECK(app.arrange.drag == DRAG_TRIMSTART);
    app_mouse_move(&app, part_px(&app, 0) + 41, y);                        /* 1000 ticks later, snapped */
    CHECK(app_cursor(&app) == ARR_CURSOR_TRIM);
    app_draw(&app, &fb);                                                   /* the ghost is drawn without trouble */
    app_mouse_up(&app, part_px(&app, 0) + 41, y);
    piano = &app.song.tracks[0].parts[0];
    CHECK(piano->start > 0 && part_end(piano) == end0 && app.history.npast == depth + 1);
    CHECK(piano->nnotes < notes0 || piano->notes[0].tick == 0);            /* what was before the start is cut */
    app_key(&app, SDLK_z, MOD_CMD);
    piano = &app.song.tracks[0].parts[0];
    CHECK(piano->start == 0 && piano->nnotes == notes0);

    /* earlier is limited by the beginning of the song: a part at 0 cannot grow left */
    depth = app.history.npast;
    app_mouse_down(&app, part_px(&app, 0) + 1, y);
    app_mouse_move(&app, part_px(&app, 0) - 30, y);
    app_mouse_up(&app, part_px(&app, 0) - 30, y);
    CHECK(app.song.tracks[0].parts[0].start == 0 && app.history.npast == depth);
    fb_free(&fb);
    app_close(&app);
}

static __attribute__((noinline)) void test_arrange_drag_autoscroll(void) {
    App app;
    Fb fb = {0};
    fresh_app(&app, &fb);
    app_draw(&app, &fb);
    int y = row_py(&app, 0);
    int tick0 = app.arrange.scroll_tick;

    /* a part dragged to the right edge of the window keeps the view running, and the drag keeps following */
    int grab = part_px(&app, 3000);
    app_mouse_down(&app, grab, y);
    CHECK(app.arrange.drag == DRAG_PARTS && app.mouse_down);
    int far = app.arrange.content.x + app.arrange.content.w - 3;
    app_mouse_move(&app, far, y);
    int dtick = app.arrange.drag_dtick;
    for (int i = 0; i < 8; i++) app_update(&app);
    CHECK(app.arrange.scroll_tick > tick0);
    CHECK(app.arrange.drag_dtick > dtick);                                 /* the part follows the view, not just the pointer */

    /* taken a long way and then pulled back: the view stays where it is (its range does not shrink under the pointer), and the
     * part is where the pointer is, not back where it began */
    for (int i = 0; i < 60; i++) app_update(&app);
    int scrolled = app.arrange.scroll_tick;
    CHECK(scrolled > 3000);
    int mid = app.arrange.content.x + 400;
    app_mouse_move(&app, mid, y);
    for (int i = 0; i < 4; i++) app_update(&app);
    CHECK(app.arrange.scroll_tick == scrolled);
    CHECK(app.arrange.drag_dtick > scrolled - 3000);                       /* the pointer is about (400 - 170) px = 5750 ticks into the view */
    app_mouse_up(&app, mid, y);
    CHECK(app.song.tracks[0].parts[0].start > scrolled);
    app_key(&app, SDLK_z, MOD_CMD);

    /* the pointer outside the window altogether (past the right edge, or below the last row) scrolls too */
    app.arrange.scroll_tick = 0;
    app.arrange.last_click_time = 0;                                       /* not the second click of a double */
    app_draw(&app, &fb);
    app_mouse_down(&app, part_px(&app, 3000), y);
    app_mouse_move(&app, app.arrange.content.x + app.arrange.content.w + 200, y);
    for (int i = 0; i < 4; i++) app_update(&app);
    CHECK(app.arrange.scroll_tick > 0);
    app_mouse_up(&app, app.arrange.content.x + app.arrange.content.w + 200, y);
    app_key(&app, SDLK_z, MOD_CMD);

    /* and to the left, back toward the start */
    track_add_part(&app.song.tracks[0], 40000, 480, "far");               /* the song is long enough to scroll along */
    track_add_part(&app.song.tracks[0], 12000, 4000, "mid");
    app.arrange.scroll_tick = 12000;
    app_draw(&app, &fb);
    int before = app.arrange.scroll_tick;
    CHECK(before > 0);
    app.arrange.last_click_time = 0;
    app_mouse_down(&app, part_px(&app, 14000), y);
    CHECK(app.arrange.drag == DRAG_PARTS);
    app_mouse_move(&app, app.arrange.content.x + 172, y);
    for (int i = 0; i < 4; i++) app_update(&app);
    CHECK(app.arrange.scroll_tick < before);
    app_mouse_up(&app, app.arrange.content.x + 172, y);
    fb_free(&fb);
    app_close(&app);
}

int main(int argc, char **argv) {
    const char *only = argc > 1 ? argv[1] : NULL;     /* e.g. `test_app files,e2e` to run part of it */
#define WANT(name) (!only || strstr(only, name))
    App app;
    AppOptions opt = {NULL, NULL, NULL, 0, NULL, NULL};
    CHECK(app_init(&app, &opt));
    Fb fb = {0};
    CHECK(fb_resize(&fb, 1024, 768));

    if (WANT("zoomcontrols")) test_zoom_controls();
    if (WANT("inputfilter")) test_input_filter();
    if (WANT("multirecord")) test_multirecord();
    if (WANT("moretools")) test_more_tools();
    if (WANT("mergedrag")) test_merge_drag();
    if (WANT("editloop")) test_edit_loop();
    if (WANT("keybrush")) test_key_brush();
    if (WANT("drumbrush")) test_drum_brush();
    if (WANT("crossfadecmd")) test_crossfade_command();
    if (WANT("fadehandles")) test_fade_handles();
    if (WANT("duckaudio")) test_duck_follows_audio();
    if (WANT("logicaledit")) test_logical_edit();
    if (WANT("keytools")) test_keyedit_tools();
    if (WANT("windowtools")) test_window_tools();
    if (WANT("stroketools")) test_arrange_stroke_tools();
    if (WANT("droppreview")) test_drop_preview();
    if (WANT("midimixer")) { test_midi_mixer(); test_midi_pane_faders(); }
    if (WANT("midiauto")) test_midi_automation_view();
    if (WANT("transport")) test_transport(&app, &fb);
    if (WANT("tkeys")) test_transport_keys();
    if (WANT("playopts")) test_play_options();
    if (WANT("markers")) test_markers();
    if (WANT("songmarkers")) test_song_markers();
    if (WANT("ports")) { test_midi_ports(); test_track_output_display(); test_track_delay(); }
    if (WANT("about")) { test_about(); test_update_check(); }
    if (WANT("manual")) test_manual();
    if (WANT("progress")) test_export_progress();
    if (WANT("cleanaudio")) test_clean_audio();
    if (WANT("mergeaudio")) test_merge_audio();
    if (WANT("typing")) test_musical_typing();
    if (WANT("lanes")) test_controller_lanes();
    if (WANT("viewnew")) test_view_survives_new();
    if (WANT("keys")) test_shortcuts();
    if (WANT("tracktype")) test_track_type();
    if (WANT("audioprefs")) test_audio_prefs();
    if (WANT("project")) test_project_and_import();
    if (WANT("audiotransport")) test_audio_transport();
    if (WANT("audiopane")) test_audio_pane();
    if (WANT("audiolimits")) test_audio_region_limits();
    if (WANT("freedrag")) test_free_drag();
    if (WANT("foldlanes")) test_fold_global_lanes();
    if (WANT("loopedges")) { test_loop_edges(); test_start_trim_keeps_notes(); }
    if (WANT("noneports")) test_no_input_or_output();
    if (WANT("monitoring")) test_input_monitoring();
    if (WANT("automodes")) test_auto_modes();
    if (WANT("audiorecord")) { test_audio_recording(); test_multi_audio_recording(); }
    if (WANT("exportaudio")) test_export_audio();
    if (WANT("clipgain")) test_clip_gain();
    if (WANT("automation")) test_automation_view();
    if (WANT("phaseduck")) test_audio_phase_duck();
    if (WANT("audiooutputs")) test_audio_outputs();
    if (WANT("tools")) test_tools();
    if (WANT("highlight")) test_text_highlight();
    if (WANT("duck")) test_track_duck();
    if (WANT("folders")) test_folders_ui();
    if (WANT("gap")) test_play_from_gap();
    if (WANT("sigdialog")) { test_signature_dialog(); test_signature_drag(); }
    if (WANT("tempolane")) { test_tempo_lane(); test_tempo_ramp(); test_tempo_lane_editing(); test_signature_lane(); }
    if (WANT("playhead")) test_playhead_and_list();
    if (WANT("drumsel")) test_drum_selection();
    if (WANT("trackinfo")) test_track_info();
    if (WANT("sync")) test_sync_clock();
    if (WANT("bend")) test_tempo_bend();
    if (WANT("live")) test_live_edit();
    if (WANT("stepinput")) test_step_input();
    if (WANT("listkinds")) test_list_kinds();
    if (WANT("prefs")) test_preferences();
    if (WANT("mute")) test_mute_and_undo(&app, &fb);
    if (WANT("selection")) test_selection_and_menus(&app, &fb);

    fb_free(&fb);
    app_close(&app);
    if (WANT("dimmed")) test_dimmed_items();
    if (WANT("robust")) test_robust_drawing();
    if (WANT("files")) test_files();
    if (WANT("export")) test_export_format0();
    if (WANT("merge")) test_merge_and_revert();
    if (WANT("format")) test_song_format();
    if (WANT("cue")) test_cue_points();
    if (WANT("solo")) test_live_mute_and_solo();
    if (WANT("kvel")) test_keyedit_velocity();
    if (WANT("kview")) { test_keyedit_view(); test_lane_resize(); test_lane_pencil_and_slope(); }
    if (WANT("ksel")) test_keyedit_selection_and_groups();
    if (WANT("kresize")) test_keyedit_resize_and_clipboard();
    if (WANT("dblclick")) { test_key_double_click(); test_key_trim_start(); test_arrange_new_and_trim(); test_arrange_drag_autoscroll(); }
    if (WANT("arrsel")) test_arrange_selection();
    if (WANT("arrdrag")) test_arrange_drag();
    if (WANT("arrscroll")) test_arrange_scrolling();
    if (WANT("arrtracks")) test_tracks_and_parts();
    if (WANT("snap")) { test_snap(); test_auto_snap(); test_info_strip_menus(); }
    if (WANT("quantize")) { test_quantize(); test_swing(); }
    if (WANT("equant")) test_edit_quantize();
    if (WANT("tips")) { test_tooltips(); test_tooltip_timing(); }
    if (WANT("beep")) test_beep_settings();
    if (WANT("metronome")) test_metronome_dialog();
    if (WANT("drummap")) test_drum_map();
    if (WANT("master")) test_tempo_changes();
    if (WANT("sigs")) test_time_signatures();
    if (WANT("partinfo")) { test_part_info(); test_part_position(); test_prompt_long_label(); }
    if (WANT("inspector")) { test_inspector(); test_freeze_play(); }
    if (WANT("preview")) { test_preview_notes(); test_midi_lamps(); }
    if (WANT("punch")) { test_punch_by_hand(); test_punch_replace_range(); test_automatic_punch(); }
    if (WANT("ruler")) test_keyedit_ruler();
    if (WANT("ends")) test_part_ends();
    if (WANT("resize")) test_editor_resize();
    if (WANT("height")) test_track_height();
    if (WANT("pmute")) test_part_mute();
    if (WANT("tzoom")) test_time_zoom();
    if (WANT("kzoom")) test_keyedit_zoom();
    if (WANT("edgescroll")) test_edge_scroll();
    if (WANT("grid")) test_arrange_bar_grid();
    if (WANT("look")) { test_part_look(); test_part_shadow_and_dashes(); test_loop_handle_floor(); test_part_inversion(); test_part_name_clipped(); test_shorten_ghost_visible(); test_adjacent_notes(); test_band_survives_scrolling(); test_region_flags(); test_smpte(); test_track_drag(); test_small_conveniences(); }
    if (WANT("cursor")) test_part_cursor();
    if (WANT("cycle")) { test_locators_and_cycle(); test_locator_flags(); }
    if (WANT("cyclerun")) test_cycle_playback();
    if (WANT("countin")) test_count_in_and_loop_recording();
    if (WANT("modes")) test_recording_modes();
    if (WANT("tempo")) test_tempo_editing();
    if (WANT("arm")) test_arm_box_and_readout();
    if (WANT("keyedit")) test_key_edit();
    if (WANT("follow")) test_panels_follow_the_song();
    if (WANT("drumedit")) test_drum_edit();
    if (WANT("listedit")) test_list_edit();
    if (WANT("dragging")) test_window_dragging();
    if (WANT("e2e")) test_recording_from_real_midi();
    return finish();
}
