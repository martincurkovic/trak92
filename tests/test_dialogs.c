/* The alert and the file dialog, on their own: real folders in a temp directory,
 * driven through the window manager the way the app drives them. */
#include <SDL_keycode.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "app.h"            /* MOD_CMD, MOD_SHIFT (only the constants are used) */
#include "check.h"
#include "chrome.h"
#include "dialogs.h"

static char g_root[256];

static void touch(const char *rel) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", g_root, rel);
    FILE *f = fopen(path, "w");
    if (f) fclose(f);
}

/* Windows makes no symlinks here (check.h), so the listings there have no "link". */
#ifdef _WIN32
#define LINKS 0
#define LINK_ENTRY
#else
#define LINKS 1
#define LINK_ENTRY "link",
#endif

static void make_dir(const char *rel) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", g_root, rel);
    mkdir(path, 0755);
}

static void build_tree(void) {
    snprintf(g_root, sizeof g_root, "%s/trak92-dialogs-XXXXXX", test_tmp());
    if (!mkdtemp(g_root)) { perror("mkdtemp"); exit(2); }
    char clean[PATH_MAX];
    if (realpath(g_root, clean)) snprintf(g_root, sizeof g_root, "%s", clean);   /* no "//" from a TMPDIR with a trailing slash */
    touch("a.mid"); touch("B.MID"); touch("c.midi"); touch("notes.txt"); touch(".hidden.mid");
    touch("noext"); touch("song.mid.bak"); touch("song.mtk"); touch("Zed.MTK"); touch("old.mtk.bak");
    make_dir("sub"); make_dir("zdir"); make_dir(".hiddendir");
    touch("sub/x.mid");
    char target[512], link[512];
    snprintf(target, sizeof target, "%s/sub", g_root);
    snprintf(link, sizeof link, "%s/link", g_root);
    if (symlink(target, link) != 0) perror("symlink");       /* a link to a folder behaves as a folder */
    snprintf(link, sizeof link, "%s/broken.mid", g_root);
    if (symlink("/nonexistent/nowhere", link) != 0) perror("symlink");   /* a link to nothing is not listed */
    make_dir("many");
    for (int i = 0; i < 60; i++) {
        char name[64];
        snprintf(name, sizeof name, "many/f%02d.mid", i);
        touch(name);
    }
}

static void remove_tree(void) {
    if (!test_remove_tree(g_root)) printf("could not remove %s\n", g_root);
}

/* -- helpers ---------------------------------------------------------------- */

static int index_of(const Panel *p, const char *name) {
    for (int i = 0; i < filedialog_count(p); i++)
        if (strcmp(filedialog_entry(p, i, NULL), name) == 0) return i;
    return -1;
}

static Panel *open_dialog(Wm *wm, int mode, const char *dir, const char *name) {
    wm_init(wm);
    return wm_add(wm, filedialog_new(640, 480, mode, dir, name));
}

static void press(Wm *wm, int key, int mods) { wm_key_down(wm, NULL, key, mods); }

/* Content-relative geometry, mirrored from filedialog.c. */
static void click(Wm *wm, Panel *p, int x, int y) {
    Rect c = chrome_content(p->rect);
    wm_mouse_down(wm, NULL, c.x + x, c.y + y);
    wm_mouse_up(wm, NULL, c.x + x, c.y + y);
}
static Rect content_of(const Panel *p) { return chrome_content(p->rect); }
static int ok_x(const Panel *p) { return content_of(p).w - 12 - 40; }
static int ok_y(const Panel *p) { return content_of(p).h - 12 - 11; }
static int cancel_x(const Panel *p) { return content_of(p).w - 12 - 80 - 20 - 40; }
static int row_y(int row) { return 34 + 1 + row * 14 + 5; }

/* -- tests --------------------------------------------------------------------- */

static void test_listing(void) {
    Wm wm;
    Panel *p = open_dialog(&wm, FILE_OPEN, g_root, NULL);
    CHECK(p && p->modal && !p->closable);
    CHECK(strcmp(filedialog_dir(p), g_root) == 0);

    /* ".." first, then folders, then songs and MIDI files, each alphabetical ignoring case */
    const char *want[] = {"..", LINK_ENTRY "many", "sub", "zdir", "a.mid", "B.MID", "c.midi", "song.mtk", "Zed.MTK"};
    int n = (int)(sizeof want / sizeof *want);
    CHECK(filedialog_count(p) == n);
    for (int i = 0; i < n && i < filedialog_count(p); i++) CHECK(strcmp(filedialog_entry(p, i, NULL), want[i]) == 0);
    int is_dir = 0;
#if LINKS
    filedialog_entry(p, index_of(p, "link"), &is_dir);
    CHECK(is_dir);                                           /* a symlink to a folder is a folder */
#endif
    filedialog_entry(p, index_of(p, "a.mid"), &is_dir);
    CHECK(!is_dir);
    CHECK(index_of(p, "notes.txt") < 0 && index_of(p, ".hidden.mid") < 0 && index_of(p, ".hiddendir") < 0);
    CHECK(index_of(p, "noext") < 0 && index_of(p, "song.mid.bak") < 0 && index_of(p, "broken.mid") < 0);
    CHECK(filedialog_selected(p) == -1);
    wm_free(&wm);

    /* a trailing slash is tidied; a folder that cannot be read falls back to "/" */
    char slashed[300];
    snprintf(slashed, sizeof slashed, "%s/", g_root);
    p = open_dialog(&wm, FILE_OPEN, slashed, NULL);
    CHECK(strcmp(filedialog_dir(p), g_root) == 0);
    wm_free(&wm);
    p = open_dialog(&wm, FILE_OPEN, "/nonexistent/folder", NULL);
    CHECK(p && strcmp(filedialog_dir(p), "/") == 0);
    CHECK(index_of(p, "..") < 0);                            /* the root has no parent entry */
    wm_free(&wm);
    p = open_dialog(&wm, FILE_OPEN, NULL, NULL);
    CHECK(p && filedialog_dir(p)[0] == '/');
    wm_free(&wm);

    CHECK(filedialog_is_song_name("a.mtk") && filedialog_is_song_name("A.MTK") && filedialog_is_song_name("x.y.Mtk"));
    CHECK(!filedialog_is_song_name("a.mid") && !filedialog_is_song_name("mtk") && !filedialog_is_song_name("a.mtk.bak"));
    CHECK(filedialog_is_midi_name("a.mid") && filedialog_is_midi_name("a.MIDI") && filedialog_is_midi_name("x.y.Mid"));
    CHECK(!filedialog_is_midi_name("a.mid.txt") && !filedialog_is_midi_name("mid") && !filedialog_is_midi_name(".midx"));
    char joined[64];
    filedialog_join(joined, sizeof joined, "/", "a");
    CHECK(strcmp(joined, "/a") == 0);
    filedialog_join(joined, sizeof joined, "/x/y", "a");
    CHECK(strcmp(joined, "/x/y/a") == 0);
}

static void test_open_by_keyboard(void) {
    Wm wm;
    Panel *p = open_dialog(&wm, FILE_OPEN, g_root, NULL);
    char path[1100];

    press(&wm, SDLK_RETURN, 0);                              /* nothing selected: Open does nothing */
    CHECK(filedialog_result(p, path, sizeof path) == 0);

    press(&wm, SDLK_UP, 0);                                  /* Up with no selection starts from the bottom */
    CHECK(filedialog_selected(p) == filedialog_count(p) - 1);
    press(&wm, SDLK_HOME, 0);
    CHECK(filedialog_selected(p) == 0);
    press(&wm, SDLK_UP, 0);
    CHECK(filedialog_selected(p) == 0);                      /* clamps at the top */
    press(&wm, SDLK_END, 0);
    CHECK(filedialog_selected(p) == filedialog_count(p) - 1);
    press(&wm, SDLK_DOWN, 0);
    CHECK(filedialog_selected(p) == filedialog_count(p) - 1);

    /* type-to-select, cycling: 'b' finds B.MID; 's' finds the song after it, and again wraps to the folder sub */
    press(&wm, SDLK_b, 0);
    CHECK(strcmp(filedialog_entry(p, filedialog_selected(p), NULL), "B.MID") == 0);
    press(&wm, SDLK_s, 0);
    CHECK(strcmp(filedialog_entry(p, filedialog_selected(p), NULL), "song.mtk") == 0);
    press(&wm, SDLK_s, 0);
    CHECK(strcmp(filedialog_entry(p, filedialog_selected(p), NULL), "sub") == 0);

    /* Return on a folder goes in; Cmd+Up comes back out with the folder selected */
    press(&wm, SDLK_RETURN, 0);
    char inside[300];
    snprintf(inside, sizeof inside, "%s/sub", g_root);
    CHECK(strcmp(filedialog_dir(p), inside) == 0);
    CHECK(filedialog_count(p) == 2 && index_of(p, "x.mid") == 1);
    CHECK(filedialog_selected(p) == -1);
    press(&wm, SDLK_UP, MOD_CMD);
    CHECK(strcmp(filedialog_dir(p), g_root) == 0);
    CHECK(strcmp(filedialog_entry(p, filedialog_selected(p), NULL), "sub") == 0);

    /* Cmd+Down enters the selected folder, and does nothing on a file */
    press(&wm, SDLK_DOWN, MOD_CMD);
    CHECK(strcmp(filedialog_dir(p), inside) == 0);
    press(&wm, SDLK_BACKSPACE, 0);                           /* Backspace goes up in Open mode */
    CHECK(strcmp(filedialog_dir(p), g_root) == 0);
    press(&wm, SDLK_a, 0);
    CHECK(strcmp(filedialog_entry(p, filedialog_selected(p), NULL), "a.mid") == 0);
    press(&wm, SDLK_DOWN, MOD_CMD);
    CHECK(strcmp(filedialog_dir(p), g_root) == 0);

    /* ".." goes to the parent; Return on a file chooses it */
    press(&wm, SDLK_HOME, 0);
    press(&wm, SDLK_RETURN, 0);
    char parent[300];
    snprintf(parent, sizeof parent, "%s", g_root);
    *strrchr(parent, '/') = 0;
    CHECK(strcmp(filedialog_dir(p), parent[0] ? parent : "/") == 0);
    CHECK(strcmp(filedialog_entry(p, filedialog_selected(p), NULL), strrchr(g_root, '/') + 1) == 0);
    press(&wm, SDLK_RETURN, 0);
    press(&wm, SDLK_a, 0);                                   /* any letter must not crash, found or not */
    press(&wm, SDLK_PAGEDOWN, 0);
    press(&wm, SDLK_PAGEUP, 0);
    CHECK(filedialog_result(p, path, sizeof path) == 0);
    press(&wm, SDLK_UP, MOD_CMD);
    press(&wm, SDLK_UP, MOD_CMD);
    press(&wm, SDLK_UP, MOD_CMD);
    press(&wm, SDLK_UP, MOD_CMD);
    wm_free(&wm);

    p = open_dialog(&wm, FILE_OPEN, g_root, NULL);
    press(&wm, SDLK_a, 0);
    press(&wm, SDLK_RETURN, 0);
    char want[400];
    snprintf(want, sizeof want, "%s/a.mid", g_root);
    CHECK(filedialog_result(p, path, sizeof path) == 1 && strcmp(path, want) == 0);
    wm_free(&wm);

    p = open_dialog(&wm, FILE_OPEN, g_root, NULL);
    press(&wm, SDLK_ESCAPE, 0);
    CHECK(filedialog_result(p, path, sizeof path) == -1);
    wm_free(&wm);

    /* a modal dialog owns every key: nothing it does not use leaks, and Cmd+Q is not an exit */
    p = open_dialog(&wm, FILE_OPEN, g_root, NULL);
    press(&wm, SDLK_q, MOD_CMD);
    press(&wm, SDLK_SPACE, 0);
    CHECK(filedialog_result(p, path, sizeof path) == 0);
    wm_free(&wm);
}

static void test_open_by_mouse(void) {
    Wm wm;
    Panel *p = open_dialog(&wm, FILE_OPEN, g_root, NULL);
    char path[1100];
    int ay = index_of(p, "a.mid");
    CHECK(ay == 4 + LINKS);

    click(&wm, p, 100, row_y(ay));                           /* a single click selects */
    CHECK(filedialog_selected(p) == ay && filedialog_result(p, path, sizeof path) == 0);
    click(&wm, p, 100, row_y(ay));                           /* the second click, at once: opens */
    char want[400];
    snprintf(want, sizeof want, "%s/a.mid", g_root);
    CHECK(filedialog_result(p, path, sizeof path) == 1 && strcmp(path, want) == 0);
    wm_free(&wm);

    /* double-clicking a folder enters it instead */
    p = open_dialog(&wm, FILE_OPEN, g_root, NULL);
    click(&wm, p, 100, row_y(index_of(p, "sub")));
    click(&wm, p, 100, row_y(index_of(p, "sub")));
    char inside[300];
    snprintf(inside, sizeof inside, "%s/sub", g_root);
    CHECK(strcmp(filedialog_dir(p), inside) == 0 && filedialog_result(p, path, sizeof path) == 0);

    /* two clicks on different rows are not a double-click */
    click(&wm, p, 100, row_y(0));
    CHECK(strcmp(filedialog_dir(p), inside) == 0 || filedialog_selected(p) == 0);
    wm_free(&wm);

    /* the Open button: dimmed without a selection, live with one */
    p = open_dialog(&wm, FILE_OPEN, g_root, NULL);
    click(&wm, p, ok_x(p), ok_y(p));
    CHECK(filedialog_result(p, path, sizeof path) == 0);
    click(&wm, p, 100, row_y(index_of(p, "B.MID")));
    click(&wm, p, ok_x(p), ok_y(p));
    snprintf(want, sizeof want, "%s/B.MID", g_root);
    CHECK(filedialog_result(p, path, sizeof path) == 1 && strcmp(path, want) == 0);
    wm_free(&wm);

    /* Cancel cancels; pressing a button and sliding off before release does not fire it */
    p = open_dialog(&wm, FILE_OPEN, g_root, NULL);
    Rect c = content_of(p);
    wm_mouse_down(&wm, NULL, c.x + cancel_x(p), c.y + ok_y(p));
    wm_mouse_move(&wm, NULL, c.x + 10, c.y + 10);
    wm_mouse_up(&wm, NULL, c.x + 10, c.y + 10);
    CHECK(filedialog_result(p, path, sizeof path) == 0);
    click(&wm, p, cancel_x(p), ok_y(p));
    CHECK(filedialog_result(p, path, sizeof path) == -1);
    wm_free(&wm);

    /* clicking outside the dialog does nothing; it is modal */
    p = open_dialog(&wm, FILE_OPEN, g_root, NULL);
    CHECK(wm_mouse_down(&wm, NULL, 2, 2) == 1);
    wm_mouse_up(&wm, NULL, 2, 2);
    CHECK(filedialog_result(p, path, sizeof path) == 0 && wm.n == 1);
    wm_free(&wm);
}

static void test_export(void) {
    Wm wm;
    char path[1100], want[400];
    Panel *p = open_dialog(&wm, FILE_EXPORT, g_root, "Untitled.mid");
    CHECK(strcmp(filedialog_name(p), "Untitled.mid") == 0);

    /* typing edits the name; '/' and other unsafe characters are ignored */
    for (int i = 0; i < 20; i++) press(&wm, SDLK_BACKSPACE, 0);
    CHECK(filedialog_name(p)[0] == 0);
    press(&wm, SDLK_RETURN, 0);                              /* an empty name cannot be saved */
    CHECK(filedialog_result(p, path, sizeof path) == 0);
    press(&wm, SDLK_s, MOD_SHIFT);
    press(&wm, SDLK_o, 0);
    press(&wm, SDLK_n, 0);
    press(&wm, SDLK_g, 0);
    press(&wm, SDLK_SLASH, 0);
    press(&wm, SDLK_SEMICOLON, 0);
    press(&wm, SDLK_SPACE, 0);
    press(&wm, SDLK_2, 0);
    press(&wm, SDLK_MINUS, MOD_SHIFT);
    press(&wm, SDLK_KP_3, 0);
    press(&wm, SDLK_MINUS, 0);
    press(&wm, SDLK_1, MOD_SHIFT);                           /* shift+1 is '!': not a file name character */
    CHECK(strcmp(filedialog_name(p), "Song 2_3-") == 0);
    press(&wm, SDLK_BACKSPACE, 0);
    press(&wm, SDLK_BACKSPACE, 0);
    press(&wm, SDLK_RETURN, 0);
    snprintf(want, sizeof want, "%s/Song 2_.mid", g_root);     /* ".mid" is added */
    CHECK(filedialog_result(p, path, sizeof path) == 1 && strcmp(path, want) == 0);
    wm_free(&wm);

    /* a name that already has a MIDI extension is kept as typed */
    p = open_dialog(&wm, FILE_EXPORT, g_root, "Take.MIDI");
    press(&wm, SDLK_RETURN, 0);
    snprintf(want, sizeof want, "%s/Take.MIDI", g_root);
    CHECK(filedialog_result(p, path, sizeof path) == 1 && strcmp(path, want) == 0);
    wm_free(&wm);

    /* the name has a limit, and does not run past its buffer */
    p = open_dialog(&wm, FILE_EXPORT, g_root, "");
    for (int i = 0; i < 100; i++) press(&wm, SDLK_x, 0);
    CHECK(strlen(filedialog_name(p)) == 63);
    wm_free(&wm);

    /* selecting a file copies its name into the field; selecting a folder does not */
    p = open_dialog(&wm, FILE_EXPORT, g_root, "Mine.mid");
    click(&wm, p, 100, row_y(index_of(p, "sub")));
    CHECK(strcmp(filedialog_name(p), "Mine.mid") == 0);
    click(&wm, p, 100, row_y(index_of(p, "c.midi")));
    CHECK(strcmp(filedialog_name(p), "c.midi") == 0);
    click(&wm, p, ok_x(p), ok_y(p));                         /* the Export button */
    snprintf(want, sizeof want, "%s/c.midi", g_root);
    CHECK(filedialog_result(p, path, sizeof path) == 1 && strcmp(path, want) == 0);
    wm_free(&wm);

    /* double-clicking a file in Save mode picks it; double-clicking a folder enters it */
    p = open_dialog(&wm, FILE_EXPORT, g_root, "Mine.mid");
    click(&wm, p, 100, row_y(index_of(p, "zdir")));
    click(&wm, p, 100, row_y(index_of(p, "zdir")));
    char inside[300];
    snprintf(inside, sizeof inside, "%s/zdir", g_root);
    CHECK(strcmp(filedialog_dir(p), inside) == 0 && filedialog_result(p, path, sizeof path) == 0);
    press(&wm, SDLK_RETURN, 0);                              /* Return saves into the folder you are in */
    snprintf(want, sizeof want, "%s/zdir/Mine.mid", g_root);
    CHECK(filedialog_result(p, path, sizeof path) == 1 && strcmp(path, want) == 0);
    wm_free(&wm);

    /* in the root there is no doubled slash */
    p = open_dialog(&wm, FILE_EXPORT, "/", "r.mid");
    press(&wm, SDLK_RETURN, 0);
    CHECK(filedialog_result(p, path, sizeof path) == 1 && strcmp(path, "/r.mid") == 0);
    wm_free(&wm);
}

/* Save As is for songs: only .mtk is listed, and ".mtk" is what a typed name gets. */
static void test_save_song(void) {
    Wm wm;
    char path[1100], want[400];
    Panel *p = open_dialog(&wm, FILE_SAVE, g_root, "Untitled.mtk");
    CHECK(strcmp(filedialog_name(p), "Untitled.mtk") == 0);
    const char *list[] = {"..", LINK_ENTRY "many", "sub", "zdir", "song.mtk", "Zed.MTK"};   /* no MIDI files */
    int n = (int)(sizeof list / sizeof *list);
    CHECK(filedialog_count(p) == n);
    for (int i = 0; i < n && i < filedialog_count(p); i++) CHECK(strcmp(filedialog_entry(p, i, NULL), list[i]) == 0);
    press(&wm, SDLK_RETURN, 0);
    snprintf(want, sizeof want, "%s/Untitled.mtk", g_root);        /* kept as typed */
    CHECK(filedialog_result(p, path, sizeof path) == 1 && strcmp(path, want) == 0);
    wm_free(&wm);

    p = open_dialog(&wm, FILE_SAVE, g_root, "Tune");
    press(&wm, SDLK_RETURN, 0);
    snprintf(want, sizeof want, "%s/Tune.mtk", g_root);            /* added */
    CHECK(filedialog_result(p, path, sizeof path) == 1 && strcmp(path, want) == 0);
    wm_free(&wm);

    p = open_dialog(&wm, FILE_SAVE, g_root, "take.mid");           /* a MIDI name is not turned into a song's name */
    press(&wm, SDLK_RETURN, 0);
    snprintf(want, sizeof want, "%s/take.mid.mtk", g_root);
    CHECK(filedialog_result(p, path, sizeof path) == 1 && strcmp(path, want) == 0);
    wm_free(&wm);

    p = open_dialog(&wm, FILE_SAVE, g_root, "x.mtk");              /* picking an existing song copies its name */
    click(&wm, p, 100, row_y(index_of(p, "Zed.MTK")));
    CHECK(strcmp(filedialog_name(p), "Zed.MTK") == 0);
    wm_free(&wm);

    /* Export lists MIDI files only */
    p = open_dialog(&wm, FILE_EXPORT, g_root, "x.mid");
    CHECK(index_of(p, "a.mid") >= 0 && index_of(p, "song.mtk") < 0 && index_of(p, "Zed.MTK") < 0);
    wm_free(&wm);
}

static void test_scrolling_and_drawing(void) {
    char many[400];
    snprintf(many, sizeof many, "%s/many", g_root);
    Wm wm;
    Panel *p = open_dialog(&wm, FILE_OPEN, many, NULL);
    CHECK(filedialog_count(p) == 61);                        /* 60 files and ".." */
    Fb fb = {0};
    CHECK(fb_resize(&fb, 640, 480));
    Rect screen = rect_make(0, 20, 640, 460);
    wm_draw(&wm, NULL, &fb, screen);

    press(&wm, SDLK_END, 0);
    CHECK(filedialog_selected(p) == 60);
    wm_draw(&wm, NULL, &fb, screen);
    int bottom_px = 0;                                       /* the last row is on screen: a dark selection bar is drawn */
    for (int y = 0; y < fb.h; y++) for (int x = 100; x < 140; x++) if (fb.px[y * fb.w + x] == BLACK) bottom_px++;
    CHECK(bottom_px > 0);

    Rect c = content_of(p);
    wm_wheel(&wm, NULL, c.x + 100, c.y + 100, 0, 5);            /* up: toward the top */
    wm_draw(&wm, NULL, &fb, screen);
    wm_wheel(&wm, NULL, c.x + 100, c.y + 100, 0, -100);         /* far past the end: clamped */
    wm_draw(&wm, NULL, &fb, screen);
    wm_wheel(&wm, NULL, c.x + 100, c.y + 100, 0, 100);
    wm_draw(&wm, NULL, &fb, screen);

    /* the scroll bar: arrows, and the track above/below the thumb */
    int bar_x = c.w - 8 - 15 + 7;
    click(&wm, p, bar_x, 34 + 5);
    click(&wm, p, bar_x, 34 + 330 / 2);
    click(&wm, p, bar_x, 34 + 5);
    wm_draw(&wm, NULL, &fb, screen);

    /* every size from tiny to large draws without touching memory it should not */
    int sizes[][2] = {{320, 240}, {200, 150}, {1024, 768}, {120, 90}};
    for (int s = 0; s < 4; s++) {
        wm_free(&wm);
        Fb small = {0};
        CHECK(fb_resize(&small, sizes[s][0], sizes[s][1]));
        p = open_dialog(&wm, FILE_SAVE, many, "x.mid");
        wm_draw(&wm, NULL, &small, rect_make(0, 20, small.w, small.h - 20));
        press(&wm, SDLK_END, 0);
        wm_draw(&wm, NULL, &small, rect_make(0, 20, small.w, small.h - 20));
        fb_free(&small);
    }
    wm_free(&wm);
    fb_free(&fb);

    /* a folder with nothing in it says so */
    char empty[400];
    snprintf(empty, sizeof empty, "%s/zdir", g_root);
    p = open_dialog(&wm, FILE_OPEN, empty, NULL);
    CHECK(filedialog_count(p) == 1);
    CHECK(fb_resize(&fb, 640, 480));
    wm_draw(&wm, NULL, &fb, screen);
    fb_free(&fb);
    wm_free(&wm);
}

static void test_alert(void) {
    Wm wm;
    wm_init(&wm);
    const char *const three[] = {"Don't Save", "Cancel", "Save"};
    Panel *p = wm_add(&wm, alert_new(640, 480, "Trak92", "Save changes to \"Untitled\" before quitting?", 3, three, 2, 1));
    CHECK(p && p->modal && alert_result(p) == -1);
    Fb fb = {0};
    CHECK(fb_resize(&fb, 640, 480));
    wm_draw(&wm, NULL, &fb, rect_make(0, 20, 640, 460));

    press(&wm, SDLK_a, 0);                                   /* unrelated keys are swallowed */
    press(&wm, SDLK_q, MOD_CMD);
    CHECK(alert_result(p) == -1);
    press(&wm, SDLK_RETURN, 0);
    CHECK(alert_result(p) == 2);                             /* Return: the default */
    wm_free(&wm);

    /* Tab and the arrows move the highlighted button, wrapping round; Return or Space then presses it */
    p = wm_add(&wm, alert_new(640, 480, "t", "msg", 3, three, 2, 1));
    press(&wm, SDLK_TAB, 0);                                 /* past the last: back to the first */
    press(&wm, SDLK_RIGHT, 0);
    press(&wm, SDLK_TAB, MOD_SHIFT);                         /* and back */
    press(&wm, SDLK_LEFT, 0);                                /* before the first: the last */
    CHECK(alert_result(p) == -1);
    press(&wm, SDLK_LEFT, 0);
    press(&wm, SDLK_SPACE, 0);
    CHECK(alert_result(p) == 1);
    wm_free(&wm);
    p = wm_add(&wm, alert_new(640, 480, "t", "msg", 3, three, 2, 1));
    press(&wm, SDLK_TAB, 0);
    press(&wm, SDLK_RETURN, 0);
    CHECK(alert_result(p) == 0);
    wm_free(&wm);
    p = wm_add(&wm, alert_new(640, 480, "t", "msg", 1, (const char *const[]){"OK"}, 0, -1));
    press(&wm, SDLK_TAB, 0);                                 /* one button: nowhere to go */
    CHECK(alert_result(p) == -1);
    press(&wm, SDLK_RETURN, 0);
    CHECK(alert_result(p) == 0);
    wm_free(&wm);

    p = wm_add(&wm, alert_new(640, 480, "t", "msg", 3, three, 2, 1));
    press(&wm, SDLK_ESCAPE, 0);
    CHECK(alert_result(p) == 1);                             /* Esc: the cancel button */
    wm_free(&wm);

    const char *const one[] = {"OK"};
    p = wm_add(&wm, alert_new(640, 480, "t", "msg", 1, one, 0, -1));
    press(&wm, SDLK_ESCAPE, 0);
    CHECK(alert_result(p) == -1);                            /* no cancel button: Esc does nothing */
    press(&wm, SDLK_KP_ENTER, 0);
    CHECK(alert_result(p) == 0);
    wm_free(&wm);

    /* clicking: a button answers when released over it, not when pressed */
    for (int want = 0; want < 3; want++) {
        p = wm_add(&wm, alert_new(640, 480, "t", "msg", 3, three, 2, 1));
        Rect r = alert_button_rect(p, want);
        wm_mouse_down(&wm, NULL, r.x + r.w / 2, r.y + r.h / 2);
        CHECK(alert_result(p) == -1);
        wm_mouse_up(&wm, NULL, r.x + r.w / 2, r.y + r.h / 2);
        CHECK(alert_result(p) == want);
        wm_free(&wm);
    }

    /* press one button, release over another: nothing happens */
    p = wm_add(&wm, alert_new(640, 480, "t", "msg", 3, three, 2, 1));
    Rect r2 = alert_button_rect(p, 2), r1 = alert_button_rect(p, 1);
    CHECK(r1.x + r1.w < r2.x && r1.y == r2.y);               /* left to right, side by side */
    wm_mouse_down(&wm, NULL, r2.x + 5, r2.y + 5);
    wm_mouse_up(&wm, NULL, r1.x + 5, r1.y + 5);
    CHECK(alert_result(p) == -1);
    Rect c = content_of(p);
    wm_mouse_down(&wm, NULL, c.x + 8, c.y + 8);              /* on the text: nothing */
    wm_mouse_up(&wm, NULL, c.x + 8, c.y + 8);
    CHECK(alert_result(p) == -1 && wm.n == 1);
    wm_free(&wm);

    /* a long message wraps and is cut at 8 lines, never overflowing; a long word is broken */
    char big[2000];
    memset(big, 'w', sizeof big - 1);
    big[sizeof big - 1] = 0;
    p = wm_add(&wm, alert_new(640, 480, "t", big, 1, one, 0, 0));
    CHECK(p != NULL);
    wm_draw(&wm, NULL, &fb, rect_make(0, 20, 640, 460));
    wm_free(&wm);
    char words[2000] = "";
    for (int i = 0; i < 300; i++) strcat(words, "word ");
    p = wm_add(&wm, alert_new(640, 480, "t", words, 2, three, 1, 0));
    wm_draw(&wm, NULL, &fb, rect_make(0, 20, 640, 460));
    wm_free(&wm);

    /* the empty message, and a canvas narrower than the alert */
    p = wm_add(&wm, alert_new(200, 150, "t", "", 1, one, 0, 0));
    CHECK(p != NULL);
    wm_draw(&wm, NULL, &fb, rect_make(0, 20, 200, 130));
    wm_free(&wm);

    CHECK(alert_new(640, 480, "t", "x", 0, one, 0, 0) == NULL);
    CHECK(alert_new(640, 480, "t", "x", 4, three, 0, 0) == NULL);
    fb_free(&fb);
}

static void test_prompt(void) {
    Wm wm;
    wm_init(&wm);
    char out[80];
    Panel *p = wm_add(&wm, prompt_new(640, 480, "Rename Track", "Track name:", "Bass", 10, 0));
    CHECK(p && p->modal && prompt_result(p, out, sizeof out) == 0);
    Fb fb = {0};
    CHECK(fb_resize(&fb, 640, 480));
    wm_draw(&wm, NULL, &fb, rect_make(0, 20, 640, 460));

    /* the offered text is replaced by the first thing typed; the rest appends */
    press(&wm, SDLK_s, MOD_SHIFT);
    press(&wm, SDLK_u, 0);
    press(&wm, SDLK_b, 0);
    press(&wm, SDLK_SLASH, 0);                                     /* not a name character */
    press(&wm, SDLK_9, MOD_SHIFT);
    press(&wm, SDLK_2, 0);
    press(&wm, SDLK_0, MOD_SHIFT);
    press(&wm, SDLK_q, MOD_CMD);                                   /* no shortcuts while it is up */
    CHECK(prompt_result(p, out, sizeof out) == 0);
    press(&wm, SDLK_BACKSPACE, 0);
    press(&wm, SDLK_RETURN, 0);
    CHECK(prompt_result(p, out, sizeof out) == 1 && strcmp(out, "Sub(2") == 0);
    wm_free(&wm);

    /* Backspace on the offered text clears it all, and an empty name cannot be accepted */
    p = wm_add(&wm, prompt_new(640, 480, "t", "l", "Piano", 63, 0));
    press(&wm, SDLK_BACKSPACE, 0);
    press(&wm, SDLK_RETURN, 0);
    CHECK(prompt_result(p, out, sizeof out) == 0);
    Rect c = chrome_content(p->rect);
    wm_mouse_down(&wm, NULL, c.x + c.w - 12 - 40, c.y + c.h - 12 - 11);      /* the OK button: dimmed */
    wm_mouse_up(&wm, NULL, c.x + c.w - 12 - 40, c.y + c.h - 12 - 11);
    CHECK(prompt_result(p, out, sizeof out) == 0);
    press(&wm, SDLK_a, 0);
    press(&wm, SDLK_ESCAPE, 0);
    CHECK(prompt_result(p, out, sizeof out) == -1);
    wm_free(&wm);

    /* numeric: digits only, and a length limit */
    p = wm_add(&wm, prompt_new(640, 480, "t", "Channel:", "1", 2, 1));
    press(&wm, SDLK_a, 0);
    press(&wm, SDLK_KP_5, 0);
    press(&wm, SDLK_1, 0);
    press(&wm, SDLK_2, 0);                                         /* a third digit: over the limit */
    press(&wm, SDLK_RETURN, 0);
    CHECK(prompt_result(p, out, sizeof out) == 1 && strcmp(out, "51") == 0);
    wm_free(&wm);

    /* the buttons, and sliding off one before releasing */
    p = wm_add(&wm, prompt_new(640, 480, "t", "l", "x", 10, 0));
    c = chrome_content(p->rect);
    int ok_x = c.x + c.w - 12 - 38, cancel_x = c.x + c.w - 12 - 76 - 18 - 38, by = c.y + c.h - 12 - 11;
    wm_mouse_down(&wm, NULL, ok_x, by);
    wm_mouse_move(&wm, NULL, c.x + 5, c.y + 5);
    wm_mouse_up(&wm, NULL, c.x + 5, c.y + 5);
    CHECK(prompt_result(p, out, sizeof out) == 0);
    wm_mouse_down(&wm, NULL, ok_x, by);
    wm_draw(&wm, NULL, &fb, rect_make(0, 20, 640, 460));            /* drawn pressed */
    wm_mouse_up(&wm, NULL, ok_x, by);
    CHECK(prompt_result(p, out, sizeof out) == 1 && strcmp(out, "x") == 0);
    wm_free(&wm);
    p = wm_add(&wm, prompt_new(640, 480, "t", "l", "x", 10, 0));
    wm_mouse_down(&wm, NULL, cancel_x, by);
    wm_mouse_up(&wm, NULL, cancel_x, by);
    CHECK(prompt_result(p, out, sizeof out) == -1);
    wm_free(&wm);

    /* small canvases and long labels and text do not overflow */
    p = wm_add(&wm, prompt_new(200, 150, "t", "a very long label that cannot possibly fit in a small window at all", "", 63, 0));
    for (int i = 0; i < 70; i++) press(&wm, SDLK_w, 0);
    Fb small = {0};
    CHECK(fb_resize(&small, 200, 150));
    wm_draw(&wm, NULL, &small, rect_make(0, 20, 200, 130));
    press(&wm, SDLK_RETURN, 0);
    CHECK(prompt_result(p, out, sizeof out) == 1 && strlen(out) == 63);
    fb_free(&small);
    wm_free(&wm);
    CHECK(prompt_result(NULL, out, sizeof out) == 0);
    fb_free(&fb);
}

static void test_prompt2(void) {
    Wm wm;
    wm_init(&wm);
    char a[40], b[40];
    Panel *p = wm_add(&wm, prompt2_new(640, 480, "Edit Quantize", "Strength:", "50", 3, "Don't quantize:", "0", 4));
    CHECK(p && p->modal && prompt2_result(p, a, sizeof a, b, sizeof b) == 0);
    Fb fb = {0};
    CHECK(fb_resize(&fb, 640, 480));
    wm_draw(&wm, NULL, &fb, rect_make(0, 20, 640, 460));

    /* typing goes to the first field (replacing what was offered); Tab moves to the second; letters are ignored */
    press(&wm, SDLK_7, 0);
    press(&wm, SDLK_a, 0);
    press(&wm, SDLK_5, 0);
    press(&wm, SDLK_TAB, 0);
    press(&wm, SDLK_1, 0);
    press(&wm, SDLK_2, 0);
    press(&wm, SDLK_KP_0, 0);
    press(&wm, SDLK_RETURN, 0);
    CHECK(prompt2_result(p, a, sizeof a, b, sizeof b) == 1 && strcmp(a, "75") == 0 && strcmp(b, "120") == 0);
    wm_free(&wm);

    /* both need something in them; Up and Down choose a field; each has its own length limit */
    p = wm_add(&wm, prompt2_new(640, 480, "t", "one", "1", 3, "two", "2", 2));
    press(&wm, SDLK_DOWN, 0);
    press(&wm, SDLK_BACKSPACE, 0);                                  /* clears the offered second value */
    press(&wm, SDLK_RETURN, 0);
    CHECK(prompt2_result(p, a, sizeof a, b, sizeof b) == 0);        /* OK is not available with a field empty */
    press(&wm, SDLK_8, 0); press(&wm, SDLK_8, 0); press(&wm, SDLK_8, 0);
    press(&wm, SDLK_UP, 0);
    press(&wm, SDLK_9, 0); press(&wm, SDLK_9, 0); press(&wm, SDLK_9, 0); press(&wm, SDLK_9, 0);
    press(&wm, SDLK_RETURN, 0);
    CHECK(prompt2_result(p, a, sizeof a, b, sizeof b) == 1 && strcmp(a, "999") == 0 && strcmp(b, "88") == 0);
    wm_free(&wm);

    /* clicking a field focuses it; the buttons and Esc work as in the one-field prompt */
    p = wm_add(&wm, prompt2_new(640, 480, "t", "one", "1", 3, "two", "2", 3));
    Rect c = chrome_content(p->rect);
    wm_mouse_down(&wm, NULL, c.x + 50, c.y + 34 + 40 + 9);
    wm_mouse_up(&wm, NULL, c.x + 50, c.y + 34 + 40 + 9);
    press(&wm, SDLK_6, 0);
    wm_draw(&wm, NULL, &fb, rect_make(0, 20, 640, 460));
    int ok_x = c.x + c.w - 12 - 38, by = c.y + c.h - 12 - 11;
    wm_mouse_down(&wm, NULL, ok_x, by);
    wm_mouse_up(&wm, NULL, ok_x, by);
    CHECK(prompt2_result(p, a, sizeof a, b, sizeof b) == 1 && strcmp(a, "1") == 0 && strcmp(b, "6") == 0);
    wm_free(&wm);
    p = wm_add(&wm, prompt2_new(640, 480, "t", "one", "1", 3, "two", "2", 3));
    press(&wm, SDLK_ESCAPE, 0);
    CHECK(prompt2_result(p, a, sizeof a, b, sizeof b) == -1);
    wm_free(&wm);

    /* the one-field prompt is unchanged, and still answers prompt2_result */
    p = wm_add(&wm, prompt_new(640, 480, "t", "l", "ab", 10, 0));
    press(&wm, SDLK_RETURN, 0);
    b[0] = 0;
    CHECK(prompt2_result(p, a, sizeof a, b, sizeof b) == 1 && strcmp(a, "ab") == 0 && b[0] == 0);
    wm_free(&wm);
    fb_free(&fb);
}

static void test_prompt_fields(void) {
    Wm wm;
    wm_init(&wm);
    char out[40];
    const PromptField fields[] = {
        {"Accent note (0-127):", "76", 3},
        {"Accent velocity (1-127):", "112", 3},
        {"Other note (0-127):", "77", 3},
        {"Other velocity (1-127):", "72", 3},
        {"MIDI channel (1-16):", "10", 2},
    };
    Panel *p = wm_add(&wm, prompt_fields_new(640, 480, "Metronome", fields, 5, 1));
    CHECK(p && p->modal);
    CHECK(prompt_field_result(p, 0, out, sizeof out) == 0);          /* nothing to read while it is open */
    CHECK(prompt_field_result(p, 99, out, sizeof out) == 0);
    Fb fb = {0};
    CHECK(fb_resize(&fb, 640, 480));
    wm_draw(&wm, NULL, &fb, rect_make(0, 20, 640, 460));

    /* five fields, two to a row: typing replaces each offered value, Tab walks them in order */
    press(&wm, SDLK_a, 0);                                          /* numbers only */
    press(&wm, SDLK_6, 0); press(&wm, SDLK_0, 0);                   /* accent note */
    press(&wm, SDLK_TAB, 0);
    press(&wm, SDLK_1, 0); press(&wm, SDLK_0, 0); press(&wm, SDLK_0, 0);
    press(&wm, SDLK_TAB, 0);
    press(&wm, SDLK_6, 0); press(&wm, SDLK_2, 0);
    press(&wm, SDLK_TAB, 0);
    press(&wm, SDLK_4, 0); press(&wm, SDLK_0, 0);
    press(&wm, SDLK_TAB, 0);
    press(&wm, SDLK_1, 0);
    press(&wm, SDLK_RETURN, 0);
    const char *want[] = {"60", "100", "62", "40", "1"};
    for (int i = 0; i < 5; i++)
        CHECK(prompt_field_result(p, i, out, sizeof out) == 1 && strcmp(out, want[i]) == 0);
    wm_free(&wm);

    /* Up and Shift-Tab go back, wrapping; a click chooses a field */
    p = wm_add(&wm, prompt_fields_new(640, 480, "t", fields, 5, 1));
    press(&wm, SDLK_UP, 0);                                         /* from the first field back to the last */
    press(&wm, SDLK_9, 0);
    press(&wm, SDLK_RETURN, 0);
    CHECK(prompt_field_result(p, 4, out, sizeof out) == 1 && strcmp(out, "9") == 0);
    CHECK(prompt_field_result(p, 0, out, sizeof out) == 1 && strcmp(out, "76") == 0);
    wm_free(&wm);

    p = wm_add(&wm, prompt_fields_new(640, 480, "t", fields, 5, 1));
    Rect c = chrome_content(p->rect);
    int colw = (c.w - 24 - 12) / 2;
    wm_mouse_down(&wm, NULL, c.x + 12 + colw + 12 + 5, c.y + 34 + 9);      /* the second field of the first row */
    wm_mouse_up(&wm, NULL, c.x + 12 + colw + 12 + 5, c.y + 34 + 9);
    press(&wm, SDLK_7, 0);
    press(&wm, SDLK_TAB, MOD_SHIFT);                                /* back to the first */
    press(&wm, SDLK_8, 0);
    press(&wm, SDLK_RETURN, 0);
    CHECK(prompt_field_result(p, 0, out, sizeof out) == 1 && strcmp(out, "8") == 0);
    CHECK(prompt_field_result(p, 1, out, sizeof out) == 1 && strcmp(out, "7") == 0);
    wm_free(&wm);

    /* an empty field dims OK, as with the one-line prompt; Esc gives up */
    p = wm_add(&wm, prompt_fields_new(640, 480, "t", (const PromptField[]){{"a", "", 3}}, 1, 1));
    press(&wm, SDLK_RETURN, 0);
    CHECK(prompt_field_result(p, 0, out, sizeof out) == 0);
    press(&wm, SDLK_ESCAPE, 0);
    CHECK(prompt_field_result(p, 0, out, sizeof out) == -1);
    wm_free(&wm);

    /* six fields are the most, and even six fit a 320x240 window */
    const PromptField six[] = {{"a", "1", 3}, {"b", "2", 3}, {"c", "3", 3},
                               {"d", "4", 3}, {"e", "5", 3}, {"f", "6", 3}};
    CHECK(prompt_fields_new(640, 480, "t", six, 0, 1) == NULL);
    CHECK(prompt_fields_new(640, 480, "t", NULL, 3, 1) == NULL);
    CHECK(prompt_fields_new(640, 480, "t", six, PROMPT_MAX_FIELDS + 1, 1) == NULL);
    p = wm_add(&wm, prompt_fields_new(320, 240, "t", six, 6, 1));
    CHECK(p != NULL);
    Fb small = {0};
    CHECK(fb_resize(&small, 320, 240));
    wm_draw(&wm, NULL, &small, rect_make(0, 20, 320, 220));
    press(&wm, SDLK_RETURN, 0);
    CHECK(prompt_field_result(p, 5, out, sizeof out) == 1 && strcmp(out, "6") == 0);
    fb_free(&small);
    wm_free(&wm);
    CHECK(prompt_field_result(NULL, 0, out, sizeof out) == 0);
    fb_free(&fb);
}

/* The picker: one of a list, chosen by keys or clicks, OK or Cancel. */
static void test_picker(void) {
    Wm wm;
    wm_init(&wm);
    const char *five[] = {"Default output", "IAC Driver Bus 1", "Synth A", "Synth B", "Synth C"};
    Panel *p = wm_add(&wm, picker_new(640, 480, "Track Output", "Output for track 1:", five, 5, 2));
    CHECK(p && p->modal && picker_selected(p) == 2 && picker_result(p) == 0);
    press(&wm, SDLK_DOWN, 0);
    CHECK(picker_selected(p) == 3);
    press(&wm, SDLK_END, 0);
    CHECK(picker_selected(p) == 4);
    press(&wm, SDLK_DOWN, 0);
    CHECK(picker_selected(p) == 4);                                   /* held at the end */
    press(&wm, SDLK_HOME, 0);
    press(&wm, SDLK_UP, 0);
    CHECK(picker_selected(p) == 0);
    press(&wm, SDLK_q, MOD_CMD);                                      /* modal: no shortcuts */
    CHECK(picker_result(p) == 0);
    press(&wm, SDLK_RETURN, 0);
    CHECK(picker_result(p) == 1 && picker_selected(p) == 0);
    wm_free(&wm);

    wm_init(&wm);
    p = wm_add(&wm, picker_new(640, 480, "t", "p", five, 5, 0));
    press(&wm, SDLK_ESCAPE, 0);
    CHECK(picker_result(p) == -1);
    wm_free(&wm);

    /* mouse: a click chooses a row, a double-click is OK, the buttons answer when released over them */
    wm_init(&wm);
    p = wm_add(&wm, picker_new(640, 480, "t", "p", five, 5, 0));
    Rect c = chrome_content(p->rect);
    click(&wm, p, 40, 30 + 2 + 2 * 16 + 4);                           /* the third row */
    CHECK(picker_selected(p) == 2 && picker_result(p) == 0);
    click(&wm, p, 40, 30 + 2 + 2 * 16 + 4);
    CHECK(picker_result(p) == 1 && picker_selected(p) == 2);          /* quickly again: OK */
    wm_free(&wm);
    wm_init(&wm);
    p = wm_add(&wm, picker_new(640, 480, "t", "p", five, 5, 1));
    c = chrome_content(p->rect);
    wm_mouse_down(&wm, NULL, c.x + c.w - 14 - 30, c.y + 30 + 5 * 16 + 4 + 14 + 8);          /* OK, pressed... */
    CHECK(picker_result(p) == 0);
    wm_mouse_up(&wm, NULL, c.x + c.w - 14 - 30, c.y + 30 + 5 * 16 + 4 + 14 + 8);
    CHECK(picker_result(p) == 1 && picker_selected(p) == 1);
    wm_free(&wm);

    /* a long list scrolls: ten rows show, the rest come with the arrows and the wheel; a very long name is cut, not spilled */
    char many[30][64];
    const char *ptrs[30];
    for (int i = 0; i < 30; i++) { snprintf(many[i], sizeof many[i], "Port number %d with a rather long name to cut", i); ptrs[i] = many[i]; }
    wm_init(&wm);
    p = wm_add(&wm, picker_new(640, 480, "t", "p", ptrs, 30, 25));
    CHECK(picker_selected(p) == 25);
    Fb fb = {0};
    fb_resize(&fb, 640, 480);
    wm_draw(&wm, NULL, &fb, rect_make(0, 0, 640, 480));
    for (int i = 0; i < 40; i++) press(&wm, SDLK_UP, 0);
    CHECK(picker_selected(p) == 0);
    wm_draw(&wm, NULL, &fb, rect_make(0, 0, 640, 480));
    wm_wheel(&wm, NULL, p->rect.x + 40, p->rect.y + 60, 0, -3);
    wm_draw(&wm, NULL, &fb, rect_make(0, 0, 640, 480));
    fb_free(&fb);
    wm_free(&wm);

    /* a tiny canvas and an empty list are survived */
    wm_init(&wm);
    CHECK(picker_new(640, 480, "t", "p", five, 0, 0) == NULL);
    p = wm_add(&wm, picker_new(200, 120, "t", "p", ptrs, 30, 0));
    CHECK(p != NULL);
    wm_free(&wm);
}

/* The scroll bar down the open list of a drop-down that holds more than it shows: drawn only then, and its arrows and trough move the list. */
static void test_list_bar(void) {
    Rect list = rect_make(10, 20, 150, 98);                                    /* 6 rows of 16 and the frame */
    Fb fb = {0};
    CHECK(fb_resize(&fb, 200, 160));
    fb_fill(&fb, rect_make(0, 0, 200, 160), WHITE);
    chrome_list_bar(&fb, list, 0, 6, 6);                                       /* everything shows: nothing drawn, nothing to hit */
    int marked = 0;
    for (int i = 0; i < 200 * 160; i++) marked += fb.px[i] != WHITE;
    CHECK(marked == 0 && chrome_list_bar_hit(list, 0, 6, 6, 150, 100) == -1 && chrome_list_bar_hit(list, 0, 3, 6, 150, 100) == -1);
    chrome_list_bar(&fb, list, 0, 20, 6);                                      /* more than shows: a bar at the right edge, inside the frame */
    int in_bar = 0, elsewhere = 0;
    for (int y = 0; y < 160; y++)
        for (int x = 0; x < 200; x++)
            if (fb.px[y * 200 + x] != WHITE) { if (x >= list.x + list.w - LIST_BAR_W - 2 && x < list.x + list.w && y >= list.y && y < list.y + list.h) in_bar++; else elsewhere++; }
    CHECK(in_bar > 100 && elsewhere == 0);
    Rect bar = rect_make(list.x + list.w - LIST_BAR_W - 1, list.y + 1, LIST_BAR_W, list.h - 2);
    int mid = bar.x + bar.w / 2;
    CHECK(chrome_list_bar_hit(list, 5, 20, 6, 20, 30) == -1 && chrome_list_bar_hit(list, 5, 20, 6, mid, list.y + list.h + 10) == -1);         /* off the bar */
    CHECK(chrome_list_bar_hit(list, 5, 20, 6, mid, bar.y + 3) == 4 && chrome_list_bar_hit(list, 0, 20, 6, mid, bar.y + 3) == 0);               /* the up arrow, held at the top */
    CHECK(chrome_list_bar_hit(list, 5, 20, 6, mid, bar.y + bar.h - 3) == 6 && chrome_list_bar_hit(list, 14, 20, 6, mid, bar.y + bar.h - 3) == 14);   /* the down arrow, held at the end (20 - 6) */
    CHECK(chrome_list_bar_hit(list, 8, 20, 6, mid, bar.y + 20) == 2);                                                                         /* the trough above the thumb: a page back */
    CHECK(chrome_list_bar_hit(list, 0, 20, 6, mid, bar.y + bar.h - 20) == 6 && chrome_list_bar_hit(list, 12, 20, 6, mid, bar.y + bar.h - 20) == 14);   /* below it: a page on, held at the end */
    fb_free(&fb);
}

int main(void) {
    test_list_bar();
    test_picker();
    build_tree();
    test_listing();
    test_open_by_keyboard();
    test_open_by_mouse();
    test_export();
    test_save_song();
    test_scrolling_and_drawing();
    test_alert();
    test_prompt();
    test_prompt2();
    test_prompt_fields();
    remove_tree();
    return finish();
}
