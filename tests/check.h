/* Tiny test harness: CHECK(cond) prints and counts failures; finish() exits. */
#ifndef CHECK_H
#define CHECK_H
#include <stdio.h>
static int g_checks, g_fails;
#define CHECK(cond) do { g_checks++; if (!(cond)) { g_fails++; \
    printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
static int finish(void) {
    printf("  %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
#endif
