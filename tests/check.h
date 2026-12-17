/* Tiny test harness: CHECK(cond) prints and counts failures; finish() exits. */
#ifndef CHECK_H
#define CHECK_H
#include <stdio.h>

#ifdef _WIN32
/* The POSIX calls the tests use, for MinGW: just enough that the suites build and run there. */
#include <direct.h>
#include <io.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifndef PATH_MAX
#define PATH_MAX 260
#endif
#define mkdir(path, mode) _mkdir(path)
#define lstat(path, st) stat(path, st)
#ifndef setenv
#define setenv(name, value, overwrite) _putenv_s(name, value)
#endif
#define symlink(target, link) (-1)                      /* (no links to make: the tests that need one see it fail and carry on, as they do where it is not allowed) */
__attribute__((unused)) static char *realpath(const char *path, char *out) {
    if (!_fullpath(out, path, PATH_MAX)) return NULL;
    for (char *c = out; *c; c++) if (*c == '\\') *c = '/';
    return out;
}
#define mkdtemp test_mkdtemp                        /* (some MinGW headers have one, some do not: ours has its own name) */
__attribute__((unused)) static char *test_mkdtemp(char *pattern) {                    /* "...XXXXXX" made into a folder that did not exist */
    size_t n = strlen(pattern);
    if (n < 6) return NULL;
    static unsigned counter;
    for (int tries = 0; tries < 100; tries++) {
        unsigned v = (unsigned)time(NULL) * 2654435761u + (unsigned)_getpid() * 40503u + ++counter * 977u;
        for (int i = 0; i < 6; i++) { pattern[n - 6 + i] = "abcdefghijklmnopqrstuvwxyz0123456789"[v % 36]; v /= 36; v += (unsigned)i * 7u; }
        if (_mkdir(pattern) == 0) return pattern;
    }
    return NULL;
}
#endif

#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* What the tests would otherwise ask a shell for: system() is cmd.exe on Windows, which has no "mkdir -p" and no quoting with ''. */

/* The folder for temporary files, with forward slashes and no slash at the end. TEMP is Windows' own: there may be no /tmp there. */
__attribute__((unused)) static const char *test_tmp(void) {
    static char dir[260];
    const char *t = getenv("TMPDIR");
#ifdef _WIN32
    if (!t || !t[0]) t = getenv("TEMP");
#endif
    snprintf(dir, sizeof dir, "%s", t && t[0] ? t : "/tmp");
    for (char *c = dir; *c; c++) if (*c == '\\') *c = '/';
    size_t n = strlen(dir);
    if (n > 1 && dir[n - 1] == '/') dir[n - 1] = 0;
    return dir;
}

/* `path` and everything in it (a link is removed, not followed). 1 if it is gone. */
__attribute__((unused)) static int test_remove_tree(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return 1;
    if (!S_ISDIR(st.st_mode)) return unlink(path) == 0;
    DIR *d = opendir(path);
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char inside[1024];
        snprintf(inside, sizeof inside, "%s/%s", path, e->d_name);
        test_remove_tree(inside);
    }
    closedir(d);
    return rmdir(path) == 0;
}

__attribute__((unused)) static int test_write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    int ok = fputs(text, f) >= 0;
    return fclose(f) == 0 && ok;
}

__attribute__((unused)) static int test_copy_file(const char *from, const char *to) {
    FILE *in = fopen(from, "rb");
    if (!in) return 0;
    FILE *out = fopen(to, "wb");
    if (!out) { fclose(in); return 0; }
    char buf[4096];
    size_t n;
    int ok = 1;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) if (fwrite(buf, 1, n, out) != n) ok = 0;
    if (ferror(in)) ok = 0;
    fclose(in);
    return fclose(out) == 0 && ok;
}

static int g_checks, g_fails;
#define CHECK(cond) do { g_checks++; if (!(cond)) { g_fails++; \
    printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
static int finish(void) {
    printf("  %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
#endif
