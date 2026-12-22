/* The update check, without a network: reading GitHub's answer into an
 * UpdateInfo (the reader is bounds-checked the way the song reader is, so
 * malformed and hostile answers are as interesting as well-formed ones), and
 * the notice itself, driven through the window manager as the app drives it. */
#include <SDL_keycode.h>
#include "core/atomic_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"            /* a zeroed App is all the dialog's callbacks need */
#include "check.h"
#include "dialogs.h"
#include "update.h"

/* A shaped answer, like the ones GitHub really gives: two published releases
 * newer than 1.2.0, with a draft, a pre-release and a tag that is not a version
 * that must not count, Markdown in the notes, nested objects and arrays that
 * must be stepped over, and the fields in no particular order. */
static const char JSON[] =
    "[{"
    "\"url\":\"https://api.github.com/repos/martincurkovic/trak92/releases/9\","
    "\"html_url\":\"https://github.com/martincurkovic/trak92/releases/tag/v1.3.0\","
    "\"author\":{\"login\":\"github-actions[bot]\",\"site_admin\":false},"
    "\"assets\":[{\"name\":\"Trak92.dmg\",\"size\":65221953},{\"name\":\"Trak92.zip\"}],"
    "\"body\":\"# Trak92 v1.3.0\\r\\n\\r\\n## New\\r\\n\\r\\n"
    "- **Audio export of the locators.** The tail of the song's last chord is written now, "
    "not cut at the right locator.\\r\\n"
    "- Fixed a crash [when a part's loop seam was dragged](https://github.com/martincurkovic/trak92/issues/12).\\r\\n\","
    "\"draft\":false,\"prerelease\":false,"
    "\"name\":\"v1.3.0\",\"tag_name\":\"v1.3.0\""
    "},"
    "{\"tag_name\":\"v1.4.0\",\"name\":\"v1.4.0\",\"draft\":true,\"prerelease\":false,"
    "\"html_url\":\"https://github.com/martincurkovic/trak92/releases/tag/v1.4.0\","
    "\"body\":\"The one being written right now.\"},"
    "{\"tag_name\":\"v1.3.5-beta\",\"name\":\"v1.3.5-beta\",\"draft\":false,\"prerelease\":true,"
    "\"html_url\":\"https://github.com/martincurkovic/trak92/releases/tag/v1.3.5-beta\","
    "\"body\":\"A test build.\"},"
    "{\"tag_name\":\"nightly\",\"name\":\"nightly\",\"draft\":false,\"prerelease\":false,"
    "\"html_url\":\"https://github.com/martincurkovic/trak92/releases/tag/nightly\","
    "\"body\":\"Not a version number.\"},"
    "{\"tag_name\":\"v1.2.5\",\"name\":\"v1.2.5\",\"draft\":false,\"prerelease\":false,"
    "\"html_url\":\"https://github.com/martincurkovic/trak92/releases/tag/v1.2.5\","
    "\"body\":\"- The metronome's beep follows the Preferences buffer size again.\\r\\n\"},"
    "{\"tag_name\":\"v1.1.0\",\"name\":\"v1.1.0\",\"draft\":false,\"prerelease\":false,"
    "\"html_url\":\"https://github.com/martincurkovic/trak92/releases/tag/v1.1.0\","
    "\"body\":\"Older, and so not shown.\"}"
    "]";

static __attribute__((noinline)) void test_find(void) {
    UpdateInfo info;
    char why[UPDATE_ERR_MAX];

    CHECK(update_find(JSON, strlen(JSON), "1.2.0", &info, why, sizeof why) == 1);
    CHECK(strcmp(info.version, "1.3.0") == 0 && strcmp(info.tag, "v1.3.0") == 0);
    CHECK(strcmp(info.url, "https://github.com/martincurkovic/trak92/releases/tag/v1.3.0") == 0);
    CHECK(info.notes && info.notes[0]);
    /* Both newer releases, newest first, each under its own heading: someone
     * behind by two reads everything they missed. */
    CHECK(strstr(info.notes, "v1.3.0") && strstr(info.notes, "v1.2.5"));
    CHECK(strstr(info.notes, "v1.3.0") < strstr(info.notes, "v1.2.5"));
    /* the Markdown came out: headings bare, bold markers gone, a link keeps its
     * text and its address, a bullet a dash */
    CHECK(!strchr(info.notes, '*') && !strchr(info.notes, '`') && !strchr(info.notes, '['));
    CHECK(strstr(info.notes, "New"));
    CHECK(strstr(info.notes, "- Audio export of the locators. The tail of the song's last chord is written now"));
    CHECK(strstr(info.notes, "when a part's loop seam was dragged (https://github.com/martincurkovic/trak92/issues/12)."));
    CHECK(strstr(info.notes, "- The metronome's beep follows the Preferences buffer size again."));
    /* nothing that should not count: a draft, a pre-release, a tag that is not a version */
    CHECK(!strstr(info.notes, "1.4.0") && !strstr(info.notes, "1.3.5") && !strstr(info.notes, "nightly"));
    CHECK(!strstr(info.notes, "Older"));
    update_info_free(&info);

    /* up to date: nothing newer, the same version, or a build newer than them all */
    CHECK(update_find(JSON, strlen(JSON), "1.3.0", &info, why, sizeof why) == 0);
    CHECK(update_find(JSON, strlen(JSON), "2.0.0", &info, why, sizeof why) == 0);
    CHECK(update_find("[]", 2, "1.0.0", &info, why, sizeof why) == 0);
    CHECK(info.notes == NULL);

    /* versions are numbers, not text: 1.10.0 is newer than 1.9.0, 2.0.0 than 1.9.9 */
    const char numbers[] =
        "[{\"tag_name\":\"v1.9.0\",\"draft\":false,\"prerelease\":false,\"body\":\"nine\"},"
        "{\"tag_name\":\"v1.10.0\",\"draft\":false,\"prerelease\":false,\"body\":\"ten\"}]";
    CHECK(update_find(numbers, strlen(numbers), "1.9.0", &info, why, sizeof why) == 1);
    CHECK(strcmp(info.version, "1.10.0") == 0);
    update_info_free(&info);
    const char twodot[] =
        "[{\"tag_name\":\"v2.0.0\",\"draft\":false,\"prerelease\":false,\"body\":\"two\"},"
        "{\"tag_name\":\"v1.9.9\",\"draft\":false,\"prerelease\":false,\"body\":\"ninenine\"}]";
    CHECK(update_find(twodot, strlen(twodot), "1.9.9", &info, why, sizeof why) == 1);
    CHECK(strcmp(info.version, "2.0.0") == 0);
    update_info_free(&info);

    /* one newer release: its notes as written, with no heading added */
    const char one[] =
        "[{\"tag_name\":\"v1.3.0\",\"name\":\"v1.3.0\",\"draft\":false,\"prerelease\":false,"
        "\"html_url\":\"https://github.com/martincurkovic/trak92/releases/tag/v1.3.0\",\"body\":\"Just this.\"}]";
    CHECK(update_find(one, strlen(one), "1.2.0", &info, why, sizeof why) == 1);
    CHECK(info.notes && strcmp(info.notes, "Just this.") == 0);
    update_info_free(&info);

    /* a release with no notes: none are invented */
    const char bare[] =
        "[{\"tag_name\":\"v1.3.0\",\"draft\":false,\"prerelease\":false,"
        "\"html_url\":\"https://github.com/martincurkovic/trak92/releases/tag/v1.3.0\"}]";
    CHECK(update_find(bare, strlen(bare), "1.2.0", &info, why, sizeof why) == 1);
    CHECK(info.notes == NULL);
    update_info_free(&info);

    /* no page of its own: the list of releases will do */
    const char nourl[] = "[{\"tag_name\":\"v1.3.0\",\"draft\":false,\"prerelease\":false}]";
    CHECK(update_find(nourl, strlen(nourl), "1.2.0", &info, why, sizeof why) == 1);
    CHECK(strcmp(info.url, "https://github.com/martincurkovic/trak92/releases") == 0);
    update_info_free(&info);

    /* no title of its own: the tag is the heading */
    const char noname[] =
        "[{\"tag_name\":\"v1.3.0\",\"draft\":false,\"prerelease\":false,\"body\":\"First.\"},"
        "{\"tag_name\":\"v1.3.1\",\"draft\":false,\"prerelease\":false,\"body\":\"Second.\"}]";
    CHECK(update_find(noname, strlen(noname), "1.2.0", &info, why, sizeof why) == 1);
    CHECK(strcmp(info.version, "1.3.1") == 0);
    CHECK(strstr(info.notes, "v1.3.1") && strstr(info.notes, "v1.3.0"));
    update_info_free(&info);
}

/* What the JSON escapes turn into, and that a hostile answer cannot walk off
 * the end of anything. */
static __attribute__((noinline)) void test_read(void) {
    UpdateInfo info;
    char why[UPDATE_ERR_MAX];

    const char escapes[] =
        "[{\"tag_name\":\"v2.0.0\",\"draft\":false,\"prerelease\":false,"
        "\"body\":\"dash \\u2014 quote \\u2019 caps \\\"quoted\\\" back\\\\slash "
        "line\\nbreak \\u00e9 cafe \\uD83D\\uDE00\"}]";
    CHECK(update_find(escapes, strlen(escapes), "1.0.0", &info, why, sizeof why) == 1);
    /* the typewriter marks a note borrows come back as what a keyboard types;
     * anything else the font cannot draw is one '?' (a surrogate pair one '?') */
    CHECK(info.notes && strcmp(info.notes,
          "dash - quote ' caps \"quoted\" back\\slash line\nbreak ? cafe ?") == 0);
    update_info_free(&info);

    /* what a broken answer looks like: a rate-limit notice (an object, not a
     * list), a captive portal's HTML, a truncated download, elements that are
     * not releases, junk after the list */
    CHECK(update_find("{\"message\":\"API rate limit exceeded\"}", 30, "1.0.0", &info, why, sizeof why) == -1);
    CHECK(why[0]);
    CHECK(update_find("<html><body>Sign in to the network</body></html>", 43, "1.0.0", &info, why, sizeof why) == -1);
    CHECK(update_find("[{\"tag_name\":\"v1.3.0\",\"draft\":false", 30, "1.0.0", &info, why, sizeof why) == -1);
    CHECK(update_find("[1,2,3]", 7, "1.0.0", &info, why, sizeof why) == -1);
    CHECK(update_find("[{\"tag_name\":\"v1.3.0\"}] trailing", 27, "1.0.0", &info, why, sizeof why) == -1);
    CHECK(update_find("", 0, "1.0.0", &info, why, sizeof why) == -1);
    CHECK(update_find("[", 1, "1.0.0", &info, why, sizeof why) == -1);
    CHECK(update_find("[{]", 3, "1.0.0", &info, why, sizeof why) == -1);
    CHECK(update_find("[\"unclosed", 10, "1.0.0", &info, why, sizeof why) == -1);
    CHECK(update_find("[{\"tag_name\":\"v1.3.0\",\"draft\":tru}],", 34, "1.0.0", &info, why, sizeof why) == -1);

    /* a build whose own version is not a released number has nothing to compare against */
    CHECK(update_find(JSON, strlen(JSON), "1.2.0-dev", &info, why, sizeof why) == -1);
    CHECK(update_find(JSON, strlen(JSON), "", &info, why, sizeof why) == -1);

    /* a note longer than the cap is cut, and the release still counts */
    static char big[UPDATE_BODY_MAX + 64 + 128];
    int at = snprintf(big, sizeof big, "[{\"tag_name\":\"v1.3.0\",\"draft\":false,\"prerelease\":false,\"body\":\"");
    for (int i = 0; i < UPDATE_BODY_MAX + 32; i++) at += snprintf(big + at, sizeof big - at, "x");
    at += snprintf(big + at, sizeof big - at, "\"}]");
    CHECK(update_find(big, (size_t)at, "1.2.0", &info, why, sizeof why) == 1);
    CHECK(info.notes && strlen(info.notes) == UPDATE_BODY_MAX);
    update_info_free(&info);

    /* hostile bytes: every offset of a few, and shaped garbage from a fixed
     * seed, must come back as -1 or 0 and not crash (the sanitizers watch) */
    static const char garbage[] = "[{\"tag_name\":\"v1\\u\",\"draft\\\":null,\"body\":\"\\uD800\\u";
    for (size_t cut = 0; cut < sizeof garbage; cut++) {
        int r = update_find(garbage, cut, "1.0.0", &info, why, sizeof why);
        CHECK(r == -1 || r == 0);
        if (r == 1) update_info_free(&info);
    }
    unsigned seed = 1;
    char noise[256];
    for (int round = 0; round < 200; round++) {
        for (size_t i = 0; i < sizeof noise - 1; i++) {
            seed = seed * 1103515245 + 12345;
            noise[i] = (char)("\"{[},:]ab01 \\/u"[seed >> 16 & 15]);
        }
        noise[sizeof noise - 1] = 0;
        int r = update_find(noise, sizeof noise - 1, "1.0.0", &info, why, sizeof why);
        CHECK(r == -1 || r == 0);
        if (r == 1) update_info_free(&info);
    }
}

/* -- the notice ------------------------------------------------------------------ */

static App g_app;                       /* the dialog's callbacks look at no more than open_url */
static char g_opened[256];
static int g_nopened;
static void record_open(const char *url) {
    g_nopened++;
    snprintf(g_opened, sizeof g_opened, "%s", url);
}

static void click(Wm *wm, Rect r) {
    wm_mouse_down(wm, &g_app, r.x + r.w / 2, r.y + r.h / 2);
    wm_mouse_up(wm, &g_app, r.x + r.w / 2, r.y + r.h / 2);
}

static __attribute__((noinline)) void test_dialog(void) {
    Fb fb = {0};
    CHECK(fb_resize(&fb, 640, 300));
    Wm wm;
    wm_init(&wm);
    memset(&g_app, 0, sizeof g_app);
    g_app.open_url = record_open;

    UpdateInfo info = {0};
    snprintf(info.version, sizeof info.version, "1.3.0");
    snprintf(info.tag, sizeof info.tag, "v1.3.0");
    snprintf(info.name, sizeof info.name, "v1.3.0");
    snprintf(info.url, sizeof info.url, "https://github.com/martincurkovic/trak92/releases/tag/v1.3.0");
    info.notes = malloc(UPDATE_NOTES_MAX);            /* longer than the box: it scrolls */
    CHECK(info.notes);
    int lines = 0;
    if (info.notes) {
        int at = 0;
        while (at < UPDATE_NOTES_MAX - 40 && lines < 60) {
            at += snprintf(info.notes + at, UPDATE_NOTES_MAX - at, "%s", lines % 2 ? "" : "- A line of release notes, number %d.\n");
            lines++;
        }
    }

    Panel *p = update_dialog_new(640, 300, &info, "1.2.0");
    CHECK(p && p->modal && update_dialog_result(p) == -1);
    int tall = p->rect.h;                             /* with the notes box: taller than without */
    CHECK(wm_add(&wm, p) == p);
    wm_draw(&wm, &g_app, &fb, rect_make(0, 20, 640, 280));

    char version[16], url[256];
    update_dialog_values(p, version, sizeof version, url, sizeof url);
    CHECK(strcmp(version, "1.3.0") == 0);
    CHECK(strcmp(url, "https://github.com/martincurkovic/trak92/releases/tag/v1.3.0") == 0);

    /* the buttons answer, and only when the mouse lets go on the one it pressed */
    Rect skip = update_dialog_button_rect(p, 0), later = update_dialog_button_rect(p, 1), view = update_dialog_button_rect(p, 2);
    CHECK(skip.w > 0 && later.w > 0 && view.w > 0 && skip.x < later.x && later.x < view.x);
    wm_mouse_down(&wm, &g_app, view.x + view.w / 2, view.y + view.h / 2);
    wm_mouse_move(&wm, &g_app, later.x + later.w / 2, later.y + later.h / 2);
    CHECK(update_dialog_result(p) == -1);
    wm_mouse_up(&wm, &g_app, later.x + later.w / 2, later.y + later.h / 2);
    CHECK(update_dialog_result(p) == -1);             /* let go elsewhere: no answer */
    click(&wm, skip);
    CHECK(update_dialog_result(p) == 1);

    /* the wheel and the scroll bar of the notes (more lines than show), and a
     * click on the page's address, which opens it and closes nothing */
    wm_wheel(&wm, &g_app, p->rect.x + p->rect.w / 2, p->rect.y + p->rect.h / 2, 0, -1);
    wm_mouse_down(&wm, &g_app, p->rect.x + p->rect.w - 20, p->rect.y + 40);
    wm_mouse_up(&wm, &g_app, p->rect.x + p->rect.w - 20, p->rect.y + 40);
    CHECK(update_dialog_result(p) == 1);              /* unchanged by scrolling */
    wm_remove(&wm, p);

    p = update_dialog_new(640, 300, &info, "1.2.0");
    CHECK(p && wm_add(&wm, p) == p);
    wm_draw(&wm, &g_app, &fb, rect_make(0, 20, 640, 280));
    /* the address is spelled out in the dialog: click it and the browser has it */
    Rect link = update_dialog_url_rect(p);
    CHECK(link.w > 0);
    click(&wm, link);
    CHECK(g_nopened == 1 && strcmp(g_opened, "https://github.com/martincurkovic/trak92/releases/tag/v1.3.0") == 0);
    CHECK(update_dialog_result(p) == -1);             /* clicking the link is not answering the dialog */

    /* Return answers the default (View Release), Tab moves it, Esc is Later */
    wm_key_down(&wm, &g_app, SDLK_RETURN, 0);
    CHECK(update_dialog_result(p) == 2);
    wm_remove(&wm, p);

    p = update_dialog_new(640, 300, &info, "1.2.0");
    CHECK(p && wm_add(&wm, p) == p);
    wm_key_down(&wm, &g_app, SDLK_TAB, 0);            /* Skip This Version */
    wm_key_down(&wm, &g_app, SDLK_TAB, 0);           /* Later */
    wm_key_down(&wm, &g_app, SDLK_SPACE, 0);
    CHECK(update_dialog_result(p) == 0);
    wm_key_down(&wm, &g_app, SDLK_ESCAPE, 0);
    CHECK(update_dialog_result(p) == 0);
    wm_remove(&wm, p);

    p = update_dialog_new(640, 300, &info, "1.2.0");
    CHECK(p && wm_add(&wm, p) == p);
    wm_key_down(&wm, &g_app, SDLK_LEFT, 0);          /* backwards: View Release → Later */
    wm_key_down(&wm, &g_app, SDLK_RETURN, 0);
    CHECK(update_dialog_result(p) == 0);
    wm_remove(&wm, p);

    /* no notes at all: no box, and the window is the shorter for it */
    UpdateInfo bare = {0};
    snprintf(bare.version, sizeof bare.version, "1.3.0");
    snprintf(bare.url, sizeof bare.url, "https://github.com/martincurkovic/trak92/releases/tag/v1.3.0");
    Panel *shorter = update_dialog_new(640, 300, &bare, "1.2.0");
    CHECK(shorter && shorter->rect.h < tall);
    CHECK(wm_add(&wm, shorter) == shorter);
    wm_draw(&wm, &g_app, &fb, rect_make(0, 20, 640, 280));
    wm_remove(&wm, shorter);

    /* a window too small for the dialog: it narrows to the canvas, and the
     * window manager keeps it reachable (as any tall dialog is on a short one) */
    Panel *tiny = update_dialog_new(240, 160, &info, "1.2.0");
    CHECK(tiny && tiny->rect.w <= 240);
    CHECK(wm_add(&wm, tiny) == tiny);
    wm_remove(&wm, tiny);

    free(info.notes);
    fb_free(&fb);
}

int main(void) {
    printf("reading GitHub's answer\n");
    test_find();
    printf("malformed and hostile answers\n");
    test_read();
    printf("the notice\n");
    test_dialog();
    return finish();
}
