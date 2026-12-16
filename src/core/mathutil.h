/* The few integer helpers every file wants, in one place (they were copied into two dozen files). */
#ifndef CORE_MATHUTIL_H
#define CORE_MATHUTIL_H

static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline int iclamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

#endif
