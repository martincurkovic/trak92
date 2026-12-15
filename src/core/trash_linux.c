/* The Trash on Linux, as the freedesktop.org Trash specification has it for the home Trash: the file goes to $XDG_DATA_HOME/Trash/files (default ~/.local/share/Trash/files) under a name
 * not taken yet, with a .trashinfo beside it in Trash/info saying where it came from and when, which is what file managers read to restore it. A file on another file system than the home
 * Trash cannot be renamed into it, and is left alone (the specification's per-volume Trash folders are not made). */
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "trash.h"

static int make_dirs(const char *dir) {
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s", dir);
    for (char *p = tmp + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(tmp, 0700); *p = '/'; }
    return mkdir(tmp, 0700) == 0 || errno == EEXIST;
}

/* The path as a URI path: what a URL cannot hold is written %XX. */
static void encode(const char *path, char *out, size_t n) {
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)path; *p && o + 4 < n; p++) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr("/-_.~", *p)) out[o++] = (char)*p;
        else { out[o++] = '%'; out[o++] = hex[*p >> 4]; out[o++] = hex[*p & 15]; }
    }
    out[o] = 0;
}

int trash_file(const char *path, const char **err) {
    char data[900], files[1000], info[1000], real[PATH_MAX];                      /* (realpath may write up to PATH_MAX bytes) */
    const char *xdg = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    if (xdg && xdg[0] == '/') snprintf(data, sizeof data, "%s/Trash", xdg);
    else if (home && home[0]) snprintf(data, sizeof data, "%s/.local/share/Trash", home);
    else { if (err) *err = "there is no home folder to keep a Trash in"; return 0; }
    snprintf(files, sizeof files, "%s/files", data);
    snprintf(info, sizeof info, "%s/info", data);
    if (!path || !realpath(path, real)) { if (err) *err = "the file is not there"; return 0; }
    if (!make_dirs(files) || !make_dirs(info)) { if (err) *err = "the Trash folder could not be made"; return 0; }
    const char *base = strrchr(real, '/');
    base = base ? base + 1 : real;
    char target[PATH_MAX + 1100], infopath[PATH_MAX + 1100];
    for (int n = 0; n < 1000; n++) {                                           /* a name not taken yet: name, name.2, name.3 ... */
        if (n == 0) snprintf(target, sizeof target, "%s/%s", files, base); else snprintf(target, sizeof target, "%s/%s.%d", files, base, n + 1);
        snprintf(infopath, sizeof infopath, "%s/%s.trashinfo", info, strrchr(target, '/') + 1);
        struct stat st;
        if (lstat(target, &st) == 0 || lstat(infopath, &st) == 0) continue;
        FILE *f = fopen(infopath, "w");
        if (!f) { if (err) *err = "the Trash could not be written to"; return 0; }
        char uri[3 * PATH_MAX + 1], when[32];
        encode(real, uri, sizeof uri);
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", &tm);
        fprintf(f, "[Trash Info]\nPath=%s\nDeletionDate=%s\n", uri, when);
        if (fclose(f) != 0) { remove(infopath); if (err) *err = "the Trash could not be written to"; return 0; }
        if (rename(real, target) != 0) {
            remove(infopath);
            if (err) *err = errno == EXDEV ? "the file is on another disk than the Trash" : "the file could not be moved to the Trash";
            return 0;
        }
        return 1;
    }
    if (err) *err = "the Trash has too many files of that name";
    return 0;
}
