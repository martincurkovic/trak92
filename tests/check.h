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

static int g_checks, g_fails;
#define CHECK(cond) do { g_checks++; if (!(cond)) { g_fails++; \
    printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
static int finish(void) {
    printf("  %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
#endif
