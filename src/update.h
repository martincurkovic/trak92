/* Checking GitHub for a newer release of the program, and the notice that
 * offers it.
 *
 * The app asks the platform to run a check (App.check_update, which main.c
 * implements with a thread of its own, so startup never waits for the network).
 * The thread fetches GitHub's list of recent releases and leaves the JSON in
 * App.update, exactly the way the MIDI driver's thread fills the inbox;
 * app_update reads it, parses it with update_find and, when a newer release is
 * there, shows the dialog update_dialog_new makes. "View Release" opens the
 * release's page in the browser: the download is the user's own click, since
 * the packages are not signed and anything downloaded for them would meet the
 * same Gatekeeper or SmartScreen question anyway.
 *
 * The parts here are deliberately plain and separate, so they can be tested
 * without a network: update_find works on any byte string (its reader is
 * bounds-checked, like the song file reader), and the dialog is an ordinary
 * panel that records an answer for the app's pump to act on. */
#ifndef UPDATE_H
#define UPDATE_H

#include <stddef.h>

#include "dialogs.h"

#define UPDATE_REPO "martincurkovic/trak92"
/* The 30 most recent releases are asked for: more than anyone is behind by.
 * Drafts and pre-releases do not count, matching how the release workflow
 * publishes them. */
#define UPDATE_PER_PAGE 30
/* The answer is read whole into memory. It is a few hundred KB at most; a
 * bigger one is refused (a run of 30 releases with all of their assets). */
#define UPDATE_JSON_MAX (1024 * 1024)
/* The most one release's notes may be, and what every newer release's notes
 * together are cut at: enough for any real notes, small enough that a hostile
 * answer cannot balloon the memory. */
#define UPDATE_BODY_MAX (64 * 1024)
#define UPDATE_NOTES_MAX (256 * 1024)
/* Seconds between the automatic checks at startup. */
#define UPDATE_CHECK_PERIOD (24 * 60 * 60)

/* Where the releases list is asked for: the GitHub repository above, unless
 * TRAK92_UPDATE_URL says otherwise (a test, or a check against another copy
 * of the project). */
const char *update_releases_url(void);

typedef struct {
    char version[16];    /* "1.3.0", as the tag has it without the v */
    char tag[24];         /* the tag as GitHub has it: "v1.3.0" */
    char name[80];        /* the release's title, the heading when more than one is shown */
    char url[256];        /* the release's page: where "View Release" goes */
    char *notes;          /* malloc'd plain text: every newer release's notes, newest first; NULL when none has any */
} UpdateInfo;

void update_info_free(UpdateInfo *info);

/* Reads GitHub's answer in `json` and fills `out` with the newest release
 * newer than `current` (a clean "1.2.3"; a build whose version is anything
 * else has nothing to compare against). Drafts, pre-releases and tags that are
 * not a plain vX.Y.Z are ignored. Returns 1 when there is one, 0 when there is
 * none, and -1 with a reason in `err` when the answer is not a list of
 * releases (a captive portal's HTML, a rate-limit notice, a truncated file). */
int update_find(const char *json, size_t len, const char *current, UpdateInfo *out, char *err, size_t err_n);

/* The thread main.c hands SDL: fetches the list and leaves it in app->update
 * for app_update. Plain code inside (no SDL call), so tests can call it too. */
int update_thread_fn(void *app);

/* The notice: modal, and it only records the answer, as every dialog does. */
Panel *update_dialog_new(int canvas_w, int canvas_h, const UpdateInfo *info, const char *current_version);
/* -1 until a button answers: 0 Remind Me Later, 1 Skip This Version, 2 View Release. */
int  update_dialog_result(const Panel *p);
Rect update_dialog_button_rect(const Panel *p, int index);   /* on the screen, as it is drawn now (for tests); index 0 is the leftmost */
Rect update_dialog_url_rect(const Panel *p);                /* the same, of the spelled-out release page */
/* What the answered dialog was about: the version "Skip This Version" skips, and the
 * page "View Release" opens. */
void update_dialog_values(const Panel *p, char *version, size_t version_n, char *url, size_t url_n);

#endif
