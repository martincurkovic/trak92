/* The app layer end to end, without a window: draw it, click what it drew, and
 * check the engine did the right thing. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "app.h"
#include "check.h"
#include "coremidi_probe.h"
#include "chrome.h"
#include "core/editing.h"
#include "core/eventlist.h"
#include "core/midiout.h"
#include "editors.h"
#include "core/smf.h"
#include "dialogs.h"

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

static void test_transport(App *app, Fb *fb) {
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

static void test_mute_and_undo(App *app, Fb *fb) {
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

static void test_selection_and_menus(App *app, Fb *fb) {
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

static void test_dimmed_items(void) {
    /* a fresh app has nothing to undo: Undo is dimmed, clicking it does nothing and the
     * menu stays open (it never "chooses" a disabled item) */
    App app;
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0}));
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

    /* View's editors exist now: not dimmed */
    CHECK(!app.menubar.menus[2].items[0].disabled && !app.menubar.menus[2].items[2].disabled);
    fb_free(&fb);
    app_close(&app);
}

static void test_robust_drawing(void) {
    /* every window size down to the minimum, and a song far taller than the window */
    App app;
    AppOptions opt = {NULL, NULL, NULL, 0};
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
    const char *base = getenv("TMPDIR");
    snprintf(g_dir, sizeof g_dir, "%s/mseq-app-XXXXXX", base && base[0] ? base : "/tmp");
    if (!mkdtemp(g_dir)) { perror("mkdtemp"); exit(2); }
    char clean[300];
    if (realpath(g_dir, clean)) snprintf(g_dir, sizeof g_dir, "%s", clean);
    setenv("HOME", g_dir, 1);                                 /* where the dialogs start for an unsaved song */
}

static void remove_files_dir(void) {
    char cmd[400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);
    if (system(cmd) != 0) printf("could not remove %s\n", g_dir);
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
    CHECK(smf_save(&s, path, &err));
    song_free(&s);
}

static int modal_kind(App *app) {
    if (wm_find(&app->wm, PANEL_ALERT)) return PANEL_ALERT;
    if (wm_find(&app->wm, PANEL_FILE)) return PANEL_FILE;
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
    CHECK(app_init(app, &(AppOptions){file ? path : NULL, NULL, NULL, 0}));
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
    if (!smf_load(path, &s, &err)) return -1;
    int n = s.ntracks;
    song_free(&s);
    return n;
}

static void test_files(void) {
    make_files_dir();
    write_song("one.mid", 4);
    App app;
    Fb fb = {0};

    /* starting from a file: titled, clean, and Save writes back to it without asking anything */
    fresh_in_files(&app, &fb, "one.mid");
    CHECK(app.song.ntracks == 4 && strcmp(app.title, "one.mid") == 0 && !app_dirty(&app));
    app_key(&app, SDLK_s, MOD_CMD);
    CHECK(modal_kind(&app) == 0 && ntracks_of("one.mid") == 4);
    edit_something(&app);
    CHECK(app_dirty(&app));
    app_key(&app, SDLK_s, MOD_CMD);
    CHECK(modal_kind(&app) == 0 && !app_dirty(&app));         /* saved: clean again */
    app_close(&app);

    /* a missing or broken file given on the command line is an error, not a crash */
    AppOptions bad = {"build/no-such-file.mid", NULL, NULL, 0};
    CHECK(!app_init(&app, &bad));
    char junk_path[400];
    in_dir(junk_path, sizeof junk_path, "junk.mid");
    FILE *f = fopen(junk_path, "wb");
    fputs("this is not a midi file at all", f);
    fclose(f);
    AppOptions junk = {junk_path, NULL, NULL, 0};
    CHECK(!app_init(&app, &junk));

    /* the File menu: nothing is dimmed any more */
    fresh_in_files(&app, &fb, NULL);
    CHECK(strcmp(app.menubar.menus[0].title, "File") == 0);
    for (int i = 0; i < app.menubar.menus[0].n; i++) CHECK(!app.menubar.menus[0].items[i].disabled);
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
    CHECK(file_exists("first.mid") && ntracks_of("first.mid") == 4);
    char want[400];
    in_dir(want, sizeof want, "first.mid");
    CHECK(strcmp(app.path, want) == 0 && strcmp(app.title, "first.mid") == 0 && !app_dirty(&app));

    /* Save As onto an existing file asks first; Cancel goes back to the dialog, not out of it */
    app_key(&app, SDLK_s, MOD_CMD | MOD_SHIFT);
    CHECK(modal_kind(&app) == PANEL_FILE);
    for (int i = 0; i < 20; i++) app_key(&app, SDLK_BACKSPACE, 0);
    type(&app, "one");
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
    type(&app, "one");
    app_key(&app, SDLK_RETURN, 0);
    app_draw(&app, &fb);
    answer_alert(&app, 1);                                    /* Replace */
    CHECK(modal_kind(&app) == 0);
    in_dir(want, sizeof want, "one.mid");
    CHECK(strcmp(app.path, want) == 0 && strcmp(app.title, "one.mid") == 0);

    /* a save that fails says so, and the song stays unsaved */
    edit_something(&app);
    snprintf(app.path, sizeof app.path, "%s/no/such/folder/x.mid", g_dir);
    app_key(&app, SDLK_s, MOD_CMD);
    CHECK(modal_kind(&app) == PANEL_ALERT && app_dirty(&app));
    app_draw(&app, &fb);
    answer_alert(&app, 0);                                    /* OK */
    CHECK(modal_kind(&app) == 0 && app_dirty(&app));
    in_dir(app.path, sizeof app.path, "one.mid");
    app_close(&app);

    /* New: clean, so it just happens; the song, undo history, editors and playback all reset */
    fresh_in_files(&app, &fb, "one.mid");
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
    fresh_in_files(&app, &fb, "one.mid");
    edit_something(&app);
    app_action(&app, A_NEW);
    app_key(&app, SDLK_RETURN, 0);                            /* Return is the default: Save */
    CHECK(modal_kind(&app) == 0 && app.song.ntracks == 1 && ntracks_of("one.mid") == 4 && !app_dirty(&app));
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
    CHECK(modal_kind(&app) == 0 && file_exists("kept.mid") && app.song.ntracks == 1 && !app_dirty(&app));
    app_close(&app);

    /* Open: choose a file in the dialog */
    write_song("small.mid", 2);
    fresh_in_files(&app, &fb, "one.mid");
    app_key(&app, SDLK_o, MOD_CMD);
    CHECK(modal_kind(&app) == PANEL_FILE);
    type(&app, "s");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == 0 && app.song.ntracks == 2 && strcmp(app.title, "small.mid") == 0 && !app_dirty(&app));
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
    CHECK(modal_kind(&app) == 0 && app.song.ntracks == 4 && strcmp(app.title, "one.mid") == 0);
    CHECK(ntracks_of("small.mid") == 2);                      /* the changed small song was saved, still 2 tracks */

    /* a file that will not open: told why, and the song stays */
    app_key(&app, SDLK_o, MOD_CMD);
    type(&app, "j");
    app_key(&app, SDLK_RETURN, 0);
    CHECK(modal_kind(&app) == PANEL_ALERT && app.song.ntracks == 4);
    app_draw(&app, &fb);
    answer_alert(&app, 0);
    CHECK(modal_kind(&app) == 0 && app.song.ntracks == 4 && strcmp(app.title, "one.mid") == 0);

    /* dropping a file on the window: same as choosing it; ignored while a dialog is up or for no name */
    app_open_file(&app, NULL);
    app_open_file(&app, "");
    CHECK(modal_kind(&app) == 0);
    char small[400];
    in_dir(small, sizeof small, "small.mid");
    app_open_file(&app, small);
    CHECK(app.song.ntracks == 2 && strcmp(app.title, "small.mid") == 0);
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
    CHECK(!app.running && !app_dirty(&app) && ntracks_of("small.mid") == 2);
    app_close(&app);

    fresh_in_files(&app, &fb, "one.mid");
    app_action(&app, A_QUIT);
    CHECK(!app.running && modal_kind(&app) == 0);             /* clean: straight out */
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

static void test_recording_modes(void) {
    App app;
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0}));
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
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0}));
    song_free(&app.song);
    song_init(&app.song, 480);
    CHECK(app.song.ntracks == 0);
    take(&app, REC_MERGE, 0, 1, 600);
    CHECK(app.song.ntracks == 1 && strcmp(app.song.tracks[0].name, "Track 1") == 0 &&
          app.song.tracks[0].nparts == 1 && has_note_at(&app, 0, 240, 72));
    app_close(&app);

    /* closing the app mid-take keeps what was played instead of crashing or leaking it */
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0}));
    app.armed = 1;
    app_key(&app, SDLK_SPACE, 0);
    send_at(&app, app.player.origin + 0.05, 0x90, 60, 100);
    sleep_ms(80);
    app_update(&app);
    CHECK(app.recording && app.ncapture == 1);
    app_close(&app);
}

static void test_tempo_editing(void) {
    App app;
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0}));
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

static void test_arm_box_and_readout(void) {
    App app;
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, NULL, 0}));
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
static void test_recording_from_real_midi(void) {
    if (!coremidi_works(20)) return;                  /* an OS outage: skipped loudly, not a failure */
    MidiOut *keyboard = midiout_open_virtual("mseq-e2e-keyboard");
    CHECK(keyboard != NULL);
    if (!keyboard) return;
    sleep_ms(50);
    App app;
    CHECK(app_init(&app, &(AppOptions){NULL, NULL, "mseq-e2e-keyboard", 1}));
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
    CHECK(app_init(app, &(AppOptions){NULL, NULL, NULL, 0}));
    fb_resize(fb, 1024, 768);
    app_draw(app, fb);
}

static void test_key_edit(void) {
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

    /* clicking empty grid inserts a note; one undo removes it */
    Part *part = &app.song.tracks[0].parts[0];
    int before = part->nnotes;
    click_panel(&app, p, 400, 88);                                   /* pitch 72: unused by the demo chord */
    CHECK(part->nnotes == before + 1 && history_can_undo(&app.history));
    KeyEdit *k = p->data;
    CHECK(k->selected == before && part->notes[before].pitch == 72 && part->notes[before].length == EDIT_GRID);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[0].parts[0].nnotes == before);
    CHECK(k->selected == -1);                                        /* the old selection means nothing now */
    CHECK(wm_find(&app.wm, PANEL_KEY) == p);                         /* the panel survives: it holds indices, not pointers */

    /* clicking an existing note selects it instead of inserting */
    part = &app.song.tracks[0].parts[0];
    Rect nr = keyedit_note_rect(&part->notes[0]);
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
    CHECK(part->notes[0].tick == tick0 + EDIT_GRID);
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

    /* Q quantises */
    part->notes[1].tick = 130;
    app_key(&app, SDLK_q, 0);
    CHECK(part->notes[1].tick == 120);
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
    nr = keyedit_note_rect(&part->notes[0]);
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
    CHECK(part->notes[0].tick % EDIT_GRID == 0);                     /* snapped */
    CHECK(app.history.npast == depth + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    part = &app.song.tracks[0].parts[0];
    CHECK(part->notes[0].tick == start_tick && part->notes[0].pitch == start_pitch);
    app_mouse_down(&app, gx, gy);                                    /* a click without moving is no edit */
    app_mouse_up(&app, gx, gy);
    CHECK(app.history.npast == depth);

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

static void test_panels_follow_the_song(void) {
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
    app_mouse_down(&app, c.x + 400, c.y + 88);
    app_key(&app, SDLK_z, MOD_CMD);
    app_mouse_move(&app, c.x + 420, c.y + 100);
    app_mouse_up(&app, c.x + 420, c.y + 100);
    app_draw(&app, &fb);

    fb_free(&fb);
    app_close(&app);
}

static void test_drum_edit(void) {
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
    int nrows = drumedit_rows(part, rows), has36 = 0, has46 = 0, row46 = -1;
    for (int i = 0; i < nrows; i++) { if (rows[i] == 36) has36 = 1; if (rows[i] == 46) { has46 = 1; row46 = i; } }
    CHECK(has36 && has46 && nrows >= 16);                              /* the core kit, even when the part is sparse */
    for (int i = 1; i < nrows; i++) CHECK(rows[i] > rows[i - 1]);      /* ascending */

    /* click a cell: a hit appears, click again: it goes */
    Rect content = chrome_content(p->rect);
    Rect cell = drumedit_cell(d, part, content.w, row46, 2);
    int before = part->nnotes;
    click_panel(&app, p, cell.x + cell.w / 2, cell.y + cell.h / 2);
    CHECK(part->nnotes == before + 1);
    CHECK(part->notes[before].pitch == 46 && part->notes[before].tick == 2 * d->step_ticks &&
          part->notes[before].channel == 9 && part->notes[before].length == d->step_ticks);
    click_panel(&app, p, cell.x + cell.w / 2, cell.y + cell.h / 2);
    CHECK(part->nnotes == before);
    app_key(&app, SDLK_z, MOD_CMD);                                   /* undo the removal: the hit is back */
    CHECK(app.song.tracks[3].parts[0].nnotes == before + 1);
    app_key(&app, SDLK_z, MOD_CMD);
    CHECK(app.song.tracks[3].parts[0].nnotes == before);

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
    app_key(&app, SDLK_SPACE, 0);                                     /* in a drum editor Space toggles a cell */
    CHECK(app.song.tracks[3].parts[0].nnotes == before + 1 && !app.player.playing);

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

static void test_list_edit(void) {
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
    CHECK(eventlist_note(&app.song, &r)->tick == tick + EDIT_GRID);
    CHECK(l->selected != 0);                                           /* it moved down the list...  */
    app_key(&app, SDLK_EQUALS, 0);
    CHECK(eventlist_note(&app.song, &r)->tick == tick + 2 * EDIT_GRID);   /* ...and we followed it */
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

static void test_window_dragging(void) {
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

int main(int argc, char **argv) {
    const char *only = argc > 1 ? argv[1] : NULL;     /* e.g. `test_app files,e2e` to run part of it */
#define WANT(name) (!only || strstr(only, name))
    App app;
    AppOptions opt = {NULL, NULL, NULL, 0};
    CHECK(app_init(&app, &opt));
    Fb fb = {0};
    CHECK(fb_resize(&fb, 1024, 768));

    if (WANT("transport")) test_transport(&app, &fb);
    if (WANT("mute")) test_mute_and_undo(&app, &fb);
    if (WANT("selection")) test_selection_and_menus(&app, &fb);

    fb_free(&fb);
    app_close(&app);
    if (WANT("dimmed")) test_dimmed_items();
    if (WANT("robust")) test_robust_drawing();
    if (WANT("files")) test_files();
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
