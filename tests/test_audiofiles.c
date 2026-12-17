#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "core/audiofiles.h"
#include "core/model.h"

static char g_root[512];

static int exists(const char *path) { struct stat st; return stat(path, &st) == 0; }

/* A real WAV file of `frames` frames at `path`. */
static void write_wav(const char *path, int frames, int channels) {
    WavWriter *w = wavw_open(path, channels, 44100, NULL);
    float chunk[2 * 100];
    for (int i = 0; i < 100 * channels; i++) chunk[i] = 0.25f * sinf((float)i * 0.1f);
    for (int done = 0; done < frames; done += 100) wavw_write(w, chunk, frames - done < 100 ? frames - done : 100);
    wavw_close(w);
}

static void test_session_and_names(void) {
    AudioFiles *af = af_new();
    CHECK(af_base(af)[0] == 0 && !af_in_session(af) && af_get(af, "Audio/x.wav") == NULL && !af_exists(af, "Audio/x.wav"));
    char name[AUDIO_FILE_MAX], path[1400];
    CHECK(af_new_name(af, "Vocal", name, sizeof name, path, sizeof path));
    CHECK(strcmp(name, "Audio/Vocal-001.wav") == 0 && af_in_session(af) && strstr(path, "trak92-session-") != NULL);
    char session[1024];
    snprintf(session, sizeof session, "%s", af_base(af));
    CHECK(exists(session));
    write_wav(path, 500, 2);                                                  /* a take is written there, and the next name is the next number */
    CHECK(af_exists(af, name));
    char name2[AUDIO_FILE_MAX], path2[1400];
    CHECK(af_new_name(af, "Vocal", name2, sizeof name2, path2, sizeof path2) && strcmp(name2, "Audio/Vocal-002.wav") == 0);
    CHECK(af_new_name(af, "../evil/..", name2, sizeof name2, NULL, 0) && strncmp(name2, "Audio/", 6) == 0 && strstr(name2, "..") == NULL && strchr(name2 + 6, '/') == NULL);
    CHECK(af_new_name(af, "", name2, sizeof name2, NULL, 0) && strcmp(name2, "Audio/Audio-001.wav") == 0);

    const Wav *w = af_get(af, name);
    CHECK(w != NULL && wav_frames(w) == 500 && wav_channels(w) == 2 && af_get(af, name) == w);            /* opened once, then kept */
    CHECK(af_get(af, "../x.wav") == NULL && af_get(af, "/etc/passwd") == NULL && af_get(af, "Audio/none.wav") == NULL && af_get(af, "") == NULL && af_get(af, NULL) == NULL);
    CHECK(!af_name_ok("Audio/../x") && !af_name_ok("..") && !af_name_ok("a\\b") && !af_name_ok("a:b") && !af_name_ok("/a") && !af_name_ok("a\nb") && af_name_ok("Audio/a..b/c.wav") && af_name_ok("x.wav"));
    write_wav(path2, 100, 1);                                                                             /* a file that was missing turns up: found at the next ask */
    CHECK(af_get(af, name2) == NULL);
    snprintf(path2, sizeof path2, "%s/%s", af_base(af), "Audio/Vocal-002.wav");
    write_wav(path2, 100, 1);
    CHECK(af_get(af, "Audio/Vocal-002.wav") != NULL);
    af_forget(af);
    CHECK(af_get(af, name) != NULL);
    af_free(af);
    CHECK(!exists(session));                                                                              /* the session folder goes with it */
    af_free(NULL);
}

static void test_import(void) {
    char src[600], text[600];
    snprintf(src, sizeof src, "%s/My Loop (v2).wav", g_root);
    snprintf(text, sizeof text, "%s/notes.txt", g_root);
    write_wav(src, 3000, 1);
    FILE *f = fopen(text, "w");
    fputs("not a wav file at all, but long enough to look at", f);
    fclose(f);
    AudioFiles *af = af_new();
    char name[AUDIO_FILE_MAX];
    const char *err = NULL;
    CHECK(af_import(af, src, name, sizeof name, &err) && strcmp(name, "Audio/My Loop -v2--001.wav") == 0);
    const Wav *w = af_get(af, name);
    CHECK(w && wav_frames(w) == 3000 && wav_channels(w) == 1);
    char again[AUDIO_FILE_MAX];
    CHECK(af_import(af, src, again, sizeof again, &err) && strcmp(again, name) != 0 && af_get(af, again) != NULL);              /* a second copy has a name of its own */
    CHECK(!af_import(af, text, again, sizeof again, &err) && err && !af_import(af, "/no/such/file.wav", again, sizeof again, &err) && err);
    CHECK(af_new_name(af, "x", NULL, 0, NULL, 0));
    af_free(af);
    unlink(src);
    unlink(text);
}

static void test_relocate(void) {
    AudioFiles *af = af_new();
    char a[AUDIO_FILE_MAX], b[AUDIO_FILE_MAX], pa[1400], pb[1400];
    CHECK(af_new_name(af, "A", a, sizeof a, pa, sizeof pa));
    write_wav(pa, 800, 2);
    CHECK(af_new_name(af, "B", b, sizeof b, pb, sizeof pb));
    write_wav(pb, 200, 1);
    char session[1024];
    snprintf(session, sizeof session, "%s", af_base(af));
    char project[600], second[600];
    snprintf(project, sizeof project, "%s/Song", g_root);
    snprintf(second, sizeof second, "%s/Other", g_root);
    const char *names[3] = {a, b, "Audio/not-there.wav"};
    CHECK(af_relocate(af, project, names, 3));                                                            /* a file that is not there is skipped */
    CHECK(strcmp(af_base(af), project) == 0 && !af_in_session(af) && !exists(session));
    char check[700];
    snprintf(check, sizeof check, "%s/%s", project, a);
    CHECK(exists(check));
    const Wav *w = af_get(af, a);
    CHECK(w && wav_frames(w) == 800 && af_get(af, b) && wav_frames(af_get(af, b)) == 200 && af_get(af, "Audio/not-there.wav") == NULL);
    CHECK(af_relocate(af, project, names, 3));                                                            /* the same place: nothing to do */

    /* moving a project copies; the first keeps its files */
    const char *two[2] = {a, b};
    CHECK(af_relocate(af, second, two, 2) && strcmp(af_base(af), second) == 0);
    snprintf(check, sizeof check, "%s/%s", second, b);
    CHECK(exists(check));
    snprintf(check, sizeof check, "%s/%s", project, b);
    CHECK(exists(check));
    char impossible[700];
    snprintf(impossible, sizeof impossible, "%s/%s/impossible", project, a);                              /* a folder inside a file: no system makes one (there is no /dev/null on Windows) */
    CHECK(!af_relocate(af, impossible, two, 2) && strcmp(af_base(af), second) == 0 && af_get(af, a) != NULL);     /* a failure leaves things as they were */
    CHECK(!af_relocate(af, "", two, 2) && !af_relocate(af, NULL, two, 2));
    af_free(af);

    /* the real folders stay after af_free: they were the user's */
    snprintf(check, sizeof check, "%s/%s", project, a);
    CHECK(exists(check));
    char p[800];
    const char *sub[] = {"Song/Audio", "Song", "Other/Audio", "Other"};
    snprintf(p, sizeof p, "%s/Song/%s", g_root, a);
    unlink(p);
    snprintf(p, sizeof p, "%s/Song/%s", g_root, b);
    unlink(p);
    snprintf(p, sizeof p, "%s/Other/%s", g_root, a);
    unlink(p);
    snprintf(p, sizeof p, "%s/Other/%s", g_root, b);
    unlink(p);
    for (int i = 0; i < 4; i++) { snprintf(p, sizeof p, "%s/%s", g_root, sub[i]); rmdir(p); }
}

/* What is in a project's Audio folder: the WAV files, by name, with their sizes; nothing else, and nothing for a song with no project. */
static void test_list(void) {
    AudioFiles *af = af_new();
    AudioFileInfo *list = (AudioFileInfo *)1;
    CHECK(af_list(af, &list) == 0 && list == NULL);                                 /* no base yet */
    char proj[600], audio[700], p[900];
    snprintf(proj, sizeof proj, "%s/Listed", g_root);
    snprintf(audio, sizeof audio, "%s/Audio", proj);
    mkdir(proj, 0755);
    mkdir(audio, 0755);
    af_set_base(af, proj);
    CHECK(af_list(af, &list) == 0 && list == NULL);                                 /* an empty folder */
    const char *wavs[] = {"zebra.wav", "alpha.WAV", "beta.wav"};
    for (int i = 0; i < 3; i++) { snprintf(p, sizeof p, "%s/%s", audio, wavs[i]); write_wav(p, 100 * (i + 1), 1); }
    snprintf(p, sizeof p, "%s/notes.txt", audio);
    FILE *f = fopen(p, "w");
    if (f) { fputs("not audio", f); fclose(f); }
    snprintf(p, sizeof p, "%s/folder.wav", audio);
    mkdir(p, 0755);                                                                 /* (a folder with a WAV's name is not a file) */
    int n = af_list(af, &list);
    CHECK(n == 3 && list != NULL);
    if (n == 3) {
        CHECK(strcmp(list[0].name, "Audio/alpha.WAV") == 0 && strcmp(list[1].name, "Audio/beta.wav") == 0 && strcmp(list[2].name, "Audio/zebra.wav") == 0);
        CHECK(list[2].bytes > 44 && list[2].bytes < list[0].bytes && list[0].bytes < list[1].bytes);          /* (zebra has 100 frames, alpha 200, beta 300: the sizes follow the files) */
    }
    free(list);
    snprintf(p, sizeof p, "%s/folder.wav", audio);
    rmdir(p);
    for (int i = 0; i < 3; i++) { snprintf(p, sizeof p, "%s/%s", audio, wavs[i]); unlink(p); }
    snprintf(p, sizeof p, "%s/notes.txt", audio);
    unlink(p);
    rmdir(audio);
    rmdir(proj);
    af_free(af);
    af = af_new();                                                                  /* an untitled song: its temporary folder is not listed */
    char name[AUDIO_FILE_MAX], path[1400];
    CHECK(af_new_name(af, "T", name, sizeof name, path, sizeof path) && af_in_session(af));
    write_wav(path, 100, 1);
    CHECK(af_list(af, &list) == 0 && list == NULL);
    af_free(af);
}

int main(void) {
    snprintf(g_root, sizeof g_root, "%s/trak92-af-XXXXXX", test_tmp());
    if (!mkdtemp(g_root)) { perror("mkdtemp"); return 2; }
    test_session_and_names();
    test_import();
    test_relocate();
    test_list();
    rmdir(g_root);
    return finish();
}
