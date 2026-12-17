/* The preferences file: defaults, a round trip, hand-edited values and the recent-files list. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "prefs.h"

static void write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    if (!f) { perror("fopen"); exit(2); }
    fputs(text, f);
    fclose(f);
}

int main(void) {
    char dir[256], path[512], bad[600];
    snprintf(dir, sizeof dir, "%s/trak92-prefs-XXXXXX", test_tmp());
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 2; }
    snprintf(path, sizeof path, "%s/preferences", dir);
    snprintf(bad, sizeof bad, "%s/no-such-dir/preferences", dir);

    Prefs p;
    prefs_init(&p);
    CHECK(p.tips == 1 && p.remember_zoom == 1 && p.reverse_scroll == 0 && p.play_last == 0 && p.play_selection == 0 && p.frame_rate == 25 && p.clock_out == 0 && p.vsync == 1);
    CHECK(p.midi_out[0] == 0 && p.midi_in[0] == 0 && p.midi_sync[0] == 0);
    CHECK(p.arrange_zoom == 0 && p.autosave_minutes == 0 && p.nrecent == 0);

    /* a missing or unnamed file is not an error: the defaults stand */
    CHECK(!prefs_load(&p, path));
    CHECK(!prefs_load(&p, NULL) && !prefs_load(&p, ""));
    CHECK(p.tips == 1 && p.nrecent == 0);
    CHECK(!prefs_save(&p, NULL) && !prefs_save(&p, ""));

    /* a round trip keeps every setting, and recents stay newest first with spaces in the paths */
    p.tips = 0;
    p.remember_zoom = 1;
    p.reverse_scroll = 1;
    p.vsync = 0;
    p.play_last = 1;
    snprintf(p.midi_out, sizeof p.midi_out, "IAC Driver Bus 1");
    snprintf(p.midi_in, sizeof p.midi_in, "Keystation 49");
    snprintf(p.midi_sync, sizeof p.midi_sync, "Drum Machine");
    p.frame_rate = 30;
    p.clock_out = 1;
    p.play_selection = 1;
    p.arrange_zoom = 0.08;
    p.tempo_lane_h = 90;
    p.rec_offset_ms = -35;
    p.export_normalise = 1;
    p.tempo_collapsed = 1;
    p.sig_collapsed = 1;
    snprintf(p.audio_device, sizeof p.audio_device, "USB Audio Interface (2 outputs)");
    p.audio_frames = 128;
    p.autosave_minutes = 10;
    snprintf(p.update_skip, sizeof p.update_skip, "1.3.0");
    p.update_checked = 1765432100;
    prefs_add_recent(&p, "/one/song one.mid");
    prefs_add_recent(&p, "/two/song2.mid");
    CHECK(prefs_save(&p, path));
    Prefs q;
    prefs_init(&q);
    CHECK(prefs_load(&q, path) == 1);
    CHECK(q.tips == 0 && q.remember_zoom == 1 && q.reverse_scroll == 1 && q.play_last == 1 && q.play_selection == 1 && q.frame_rate == 30 && q.clock_out == 1 && q.vsync == 0);
    CHECK(strcmp(q.midi_out, "IAC Driver Bus 1") == 0 && strcmp(q.midi_in, "Keystation 49") == 0 && strcmp(q.midi_sync, "Drum Machine") == 0);
    CHECK(q.arrange_zoom == 0.08 && q.autosave_minutes == 10);
    CHECK(q.tempo_collapsed == 1 && q.sig_collapsed == 1 && q.rec_offset_ms == -35 && q.export_normalise == 1);
    CHECK(q.tempo_lane_h == 90 && strcmp(q.audio_device, "USB Audio Interface (2 outputs)") == 0 && q.audio_frames == 128);
    CHECK(q.keys_preset[0] == 0 && q.nkeysets == 0);
    CHECK(q.nrecent == 2 && strcmp(q.recent[0], "/two/song2.mid") == 0);
    CHECK(strcmp(q.recent[1], "/one/song one.mid") == 0);
    CHECK(strcmp(q.update_skip, "1.3.0") == 0 && q.update_checked == 1765432100);

    /* custom shortcut sets, whole, and the one in use; a hostile line is ignored */
    snprintf(p.keys_preset, sizeof p.keys_preset, "Custom 2");
    p.nkeysets = 2;    snprintf(p.keysets[0].name, sizeof p.keysets[0].name, "Custom 1");
    p.keysets[0].nbinds = 1;
    snprintf(p.keysets[0].binds[0].id, sizeof p.keysets[0].binds[0].id, "metronome");
    p.keysets[0].binds[0].key = 1073741886;              /* SDLK_F5 */
    snprintf(p.keysets[1].name, sizeof p.keysets[1].name, "Custom 2");
    p.keysets[1].nbinds = 2;
    snprintf(p.keysets[1].binds[0].id, sizeof p.keysets[1].binds[0].id, "save-as");
    p.keysets[1].binds[0].key = 0;                       /* cleared */
    snprintf(p.keysets[1].binds[1].id, sizeof p.keysets[1].binds[1].id, "undo");
    p.keysets[1].binds[1].key = 122;
    p.keysets[1].binds[1].mods = 1;
    CHECK(prefs_save(&p, path));
    FILE *extra = fopen(path, "a");
    CHECK(extra != NULL);
    if (extra) { fputs("bind broken\nbind x -5 1\nbind y 5 99\nbind\nkeyset\n", extra); fclose(extra); }
    prefs_init(&q);
    CHECK(prefs_load(&q, path) == 1);
    CHECK(strcmp(q.keys_preset, "Custom 2") == 0 && q.nkeysets == 2);
    CHECK(strcmp(q.keysets[0].name, "Custom 1") == 0 && q.keysets[0].nbinds == 1 && strcmp(q.keysets[0].binds[0].id, "metronome") == 0 && q.keysets[0].binds[0].key == 1073741886);
    CHECK(strcmp(q.keysets[1].name, "Custom 2") == 0 && q.keysets[1].nbinds == 2 && q.keysets[1].binds[0].key == 0 && q.keysets[1].binds[1].key == 122 && q.keysets[1].binds[1].mods == 1);
    p.keys_preset[0] = 0;
    p.nkeysets = 0;
    CHECK(prefs_save(&p, path));
    prefs_init(&q);
    prefs_load(&q, path);
    CHECK(q.keys_preset[0] == 0 && q.nkeysets == 0);
    CHECK(q.keys_preset[0] == 0 && q.nkeysets == 0);
    prefs_init(&q);
    prefs_load(&q, path);

    /* a buffer size that is not a power of two in range is ignored (the usual stays), and nothing is written for the default */
    FILE *extra2 = fopen(path, "a");
    if (extra2) { fputs("audio_frames 100\naudio_frames 8192\n", extra2); fclose(extra2); }
    prefs_init(&q);
    prefs_load(&q, path);
    CHECK(q.audio_frames == 0 && strcmp(q.audio_device, "USB Audio Interface (2 outputs)") == 0);

    /* the update check's lines: nothing written until there is something to say (a skipped
     * release, or a check that finished), a nonsense value is ignored, and a check before
     * the epoch counts as never */
    p.audio_device[0] = 0;
    p.audio_frames = 0;
    p.update_skip[0] = 0;
    p.update_checked = 0;
    CHECK(prefs_save(&p, path));
    char line[600];
    FILE *none = fopen(path, "r");
    int update_lines = 0;
    while (none && fgets(line, sizeof line, none)) if (strncmp(line, "update_", 7) == 0) update_lines++;
    if (none) fclose(none);
    CHECK(update_lines == 0);
    FILE *extra3 = fopen(path, "a");
    if (extra3) { fputs("update_skip 1.4.0\nupdate_checked junk\nupdate_checked -5\n", extra3); fclose(extra3); }
    prefs_init(&q);
    prefs_load(&q, path);
    CHECK(strcmp(q.update_skip, "1.4.0") == 0 && q.update_checked == 0);
    FILE *check = fopen(path, "r");
    int mentions = 0;
    while (check && fgets(line, sizeof line, check)) if (strncmp(line, "audio_", 6) == 0) mentions++;
    if (check) fclose(check);
    CHECK(mentions == 0);
    prefs_init(&q);
    prefs_load(&q, path);

    /* the zoom is only kept while it is being remembered */
    q.remember_zoom = 0;
    CHECK(prefs_save(&q, path));
    prefs_init(&q);
    CHECK(prefs_load(&q, path) && q.arrange_zoom == 0);

    /* recents: an old one moves to the front, empty paths are ignored, the list is capped */
    prefs_add_recent(&q, "/one/song one.mid");
    CHECK(q.nrecent == 2 && strcmp(q.recent[0], "/one/song one.mid") == 0);
    for (int i = 0; i < 8; i++) {
        char name[64];
        snprintf(name, sizeof name, "/song%d.mid", i);
        prefs_add_recent(&q, name);
    }
    CHECK(q.nrecent == PREFS_MAX_RECENT && strcmp(q.recent[0], "/song7.mid") == 0);
    prefs_add_recent(&q, "");
    prefs_add_recent(&q, NULL);
    CHECK(q.nrecent == PREFS_MAX_RECENT && strcmp(q.recent[0], "/song7.mid") == 0);

    /* a hand-written file: unknown lines skipped, a blank one too, and what is missing keeps the defaults */
    write_file(path, "tips 0\nunknown 5\n\narrange_zoom 0.16\nautosave 1\nrecent /a/b c.mid\nrecent \nremember_zoom 0\n");
    prefs_init(&q);
    CHECK(prefs_load(&q, path));
    CHECK(q.tips == 0 && q.remember_zoom == 0);
    CHECK(q.arrange_zoom == 0.16 && q.autosave_minutes == 2);        /* 1 minute becomes the book's 2 */
    CHECK(q.nrecent == 1 && strcmp(q.recent[0], "/a/b c.mid") == 0);

    /* numbers out of range are brought in, on loading and on saving */
    write_file(path, "autosave 99\narrange_zoom -2\n");
    prefs_init(&q);
    CHECK(prefs_load(&q, path) && q.autosave_minutes == 30 && q.arrange_zoom == 0);
    q.autosave_minutes = 99;
    CHECK(prefs_save(&q, path));
    prefs_init(&q);
    CHECK(prefs_load(&q, path) && q.autosave_minutes == 30);

    /* an unwritable place is not a crash */
    CHECK(!prefs_save(&p, bad));
    CHECK(!prefs_load(&p, bad));

    remove(path);
    rmdir(dir);
    return finish();
}
