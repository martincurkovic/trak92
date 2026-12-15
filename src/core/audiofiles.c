#include "audiofiles.h"

#include <dirent.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "model.h"        /* AUDIO_FILE_MAX */

typedef struct { char name[AUDIO_FILE_MAX]; Wav *wav; Peaks *peaks; } Entry;

struct AudioFiles {
    char base[1024];
    int session;                     /* base is a temporary folder this made */
    Entry *e;
    int n, cap;
};

AudioFiles *af_new(void) { return calloc(1, sizeof(AudioFiles)); }

static void close_all(AudioFiles *af) {
    for (int i = 0; i < af->n; i++) { peaks_free(af->e[i].peaks); wav_close(af->e[i].wav); }
    af->n = 0;
}

/* Remove what a session made: the files in its Audio folder, the folder, and the session folder. Nothing deeper is touched. */
static void remove_session(const char *base) {
    char audio[1100];
    snprintf(audio, sizeof audio, "%s/Audio", base);
    DIR *d = opendir(audio);
    if (d) {
        struct dirent *ent;
        while ((ent = readdir(d))) {
            if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) continue;
            char f[1400];
            snprintf(f, sizeof f, "%s/%s", audio, ent->d_name);
            unlink(f);
        }
        closedir(d);
    }
    rmdir(audio);
    rmdir(base);
}

void af_free(AudioFiles *af) {
    if (!af) return;
    close_all(af);
    if (af->session && af->base[0]) remove_session(af->base);
    free(af->e);
    free(af);
}

void af_set_base(AudioFiles *af, const char *dir) {
    close_all(af);
    if (af->session && af->base[0]) remove_session(af->base);
    af->session = 0;
    snprintf(af->base, sizeof af->base, "%s", dir ? dir : "");
}

const char *af_base(const AudioFiles *af) { return af->base; }
int af_in_session(const AudioFiles *af) { return af->session; }

int af_name_ok(const char *s) {
    if (!s || !s[0] || strlen(s) >= AUDIO_FILE_MAX || s[0] == '/' || s[0] == '\\') return 0;
    for (const char *p = s; *p; p++) {
        if ((unsigned char)*p < 32 || *p == '\\' || *p == ':') return 0;
        if (p[0] == '.' && p[1] == '.' && (p == s || p[-1] == '/') && (p[2] == '/' || p[2] == 0)) return 0;
    }
    return 1;
}

/* mkdir -p for the folders of `path` (everything before the last slash), or all of `path` if as_dir. */
static int make_dirs(const char *path, int as_dir) {
    char tmp[1400];
    snprintf(tmp, sizeof tmp, "%s", path);
    size_t n = strlen(tmp);
    if (!as_dir) { char *slash = strrchr(tmp, '/'); if (!slash) return 1; *slash = 0; n = strlen(tmp); }
    for (size_t i = 1; i <= n; i++)
        if (tmp[i] == '/' || tmp[i] == 0) {
            char save = tmp[i];
            tmp[i] = 0;
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return 0;
            tmp[i] = save;
        }
    return 1;
}

/* Make the temporary folder of a song with no project, if there is no base yet. */
static int ensure_base(AudioFiles *af) {
    if (af->base[0]) return 1;
    static int counter;
    const char *tmp = getenv("TMPDIR");
    snprintf(af->base, sizeof af->base, "%s%smiditrak-session-%d-%d", tmp && tmp[0] ? tmp : "/tmp", tmp && tmp[0] && tmp[strlen(tmp) - 1] == '/' ? "" : "/", (int)getpid(), ++counter);
    if (!make_dirs(af->base, 1)) { af->base[0] = 0; return 0; }
    af->session = 1;
    return 1;
}

static void full_path(const AudioFiles *af, const char *name, char *out, size_t size) { snprintf(out, size, "%s/%s", af->base, name); }

int af_exists(const AudioFiles *af, const char *name) {
    if (!af->base[0] || !af_name_ok(name)) return 0;
    char path[1400];
    full_path(af, name, path, sizeof path);
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

const Wav *af_get(AudioFiles *af, const char *name) {
    if (!af->base[0] || !af_name_ok(name)) return NULL;
    for (int i = 0; i < af->n; i++) if (strcmp(af->e[i].name, name) == 0) return af->e[i].wav;
    char path[1400];
    full_path(af, name, path, sizeof path);
    Wav *w = wav_open(path, NULL);
    if (!w) return NULL;                                           /* (not kept: a file that turns up later is found next time) */
    if (af->n == af->cap) {
        int cap = af->cap ? af->cap * 2 : 16;
        Entry *g = realloc(af->e, (size_t)cap * sizeof *g);
        if (!g) { wav_close(w); return NULL; }
        af->e = g;
        af->cap = cap;
    }
    snprintf(af->e[af->n].name, sizeof af->e[0].name, "%s", name);
    af->e[af->n].wav = w;
    af->e[af->n].peaks = NULL;
    af->n++;
    return w;
}

void af_forget(AudioFiles *af) { close_all(af); }

static int by_name(const void *a, const void *b) { return strcmp(((const AudioFileInfo *)a)->name, ((const AudioFileInfo *)b)->name); }

int af_list(const AudioFiles *af, AudioFileInfo **out) {
    *out = NULL;
    if (!af->base[0] || af->session) return 0;
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/Audio", af->base);
    DIR *d = opendir(dir);
    if (!d) return 0;
    AudioFileInfo *list = NULL;
    int n = 0, cap = 0;
    struct dirent *ent;
    while ((ent = readdir(d))) {
        size_t len = strlen(ent->d_name);
        if (len < 5 || len + 7 >= AUDIO_FILE_MAX || strcasecmp(ent->d_name + len - 4, ".wav") != 0) continue;
        char path[1400];
        snprintf(path, sizeof path, "%s/%s", dir, ent->d_name);
        struct stat st;
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        if (n == cap) {
            AudioFileInfo *bigger = realloc(list, (size_t)(cap ? cap * 2 : 16) * sizeof *list);
            if (!bigger) { free(list); closedir(d); return 0; }
            list = bigger;
            cap = cap ? cap * 2 : 16;
        }
        snprintf(list[n].name, sizeof list[n].name, "Audio/%s", ent->d_name);
        list[n].bytes = (long long)st.st_size;
        n++;
    }
    closedir(d);
    if (n > 1) qsort(list, (size_t)n, sizeof *list, by_name);
    *out = list;
    return n;
}

const Peaks *af_peaks(AudioFiles *af, const char *name) {
    if (!af_get(af, name)) return NULL;
    for (int i = 0; i < af->n; i++)
        if (strcmp(af->e[i].name, name) == 0) {
            if (!af->e[i].peaks) af->e[i].peaks = peaks_build(af->e[i].wav, 256);          /* once: it reads the file through */
            return af->e[i].peaks;
        }
    return NULL;
}

static void clean_stem(const char *in, char *out, size_t size) {
    size_t k = 0;
    for (const char *p = in; *p && k + 1 < size && k < 40; p++) out[k++] = (isalnum((unsigned char)*p) || *p == ' ' || *p == '-' || *p == '_') ? *p : '-';
    while (k && out[k - 1] == ' ') k--;
    if (k == 0) { snprintf(out, size, "Audio"); return; }
    out[k] = 0;
}

int af_new_name(AudioFiles *af, const char *stem, char *name, size_t name_size, char *path, size_t path_size) {
    if (!ensure_base(af)) return 0;
    char s[64], audio[1200];
    clean_stem(stem && stem[0] ? stem : "Audio", s, sizeof s);
    snprintf(audio, sizeof audio, "%s/Audio", af->base);
    if (!make_dirs(audio, 1)) return 0;
    for (int n = 1; n < 10000; n++) {
        char candidate[AUDIO_FILE_MAX];
        snprintf(candidate, sizeof candidate, "Audio/%s-%03d.wav", s, n);
        if (af_exists(af, candidate)) continue;
        if (name) snprintf(name, name_size, "%s", candidate);
        if (path) full_path(af, candidate, path, path_size);
        return 1;
    }
    return 0;
}

static int copy_file(const char *from, const char *to) {
    FILE *in = fopen(from, "rb"), *out = in ? fopen(to, "wb") : NULL;
    if (!in || !out) { if (in) fclose(in); return 0; }
    char buf[65536];
    size_t got;
    int ok = 1;
    while ((got = fread(buf, 1, sizeof buf, in)) > 0) if (fwrite(buf, 1, got, out) != got) { ok = 0; break; }
    if (ferror(in)) ok = 0;
    fclose(in);
    if (fclose(out) != 0) ok = 0;
    if (!ok) unlink(to);
    return ok;
}

int af_import(AudioFiles *af, const char *source, char *name, size_t name_size, const char **err) {
    const char *dummy;
    if (!err) err = &dummy;
    Wav *w = wav_open(source, err);
    if (!w) return 0;
    wav_close(w);
    const char *base = strrchr(source, '/');
    char stem[64];
    snprintf(stem, sizeof stem, "%s", base ? base + 1 : source);
    char *dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    char path[1400];
    if (!af_new_name(af, stem, name, name_size, path, sizeof path)) { *err = "the project's Audio folder could not be made"; return 0; }
    if (!copy_file(source, path)) { *err = "the file could not be copied into the project"; return 0; }
    return 1;
}

int af_relocate(AudioFiles *af, const char *new_base, const char *const *names, int n) {
    if (!new_base || !new_base[0]) return 0;
    if (strcmp(af->base, new_base) == 0) return 1;
    char audio[1200];
    snprintf(audio, sizeof audio, "%s/Audio", new_base);
    if (!make_dirs(audio, 1)) return 0;
    for (int i = 0; i < n; i++) {
        if (!af_name_ok(names[i]) || !af->base[0]) continue;
        char from[1400], to[1400];
        full_path(af, names[i], from, sizeof from);
        snprintf(to, sizeof to, "%s/%s", new_base, names[i]);
        struct stat st;
        if (stat(from, &st) != 0) continue;                        /* missing: stays missing */
        if (!make_dirs(to, 0) || !copy_file(from, to)) return 0;
    }
    af_set_base(af, new_base);
    return 1;
}
