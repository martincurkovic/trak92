#include "portable.h"

#include <stdlib.h>

const char *portable_home(void) {
    const char *h = getenv("HOME");
#ifdef _WIN32
    if (!h || !h[0]) h = getenv("USERPROFILE");
#endif
    return h && h[0] ? h : NULL;
}

const char *portable_tmp(void) {
    const char *t = getenv("TMPDIR");
#ifdef _WIN32
    if (!t || !t[0]) t = getenv("TEMP");
    if (!t || !t[0]) t = getenv("TMP");
#endif
    return t && t[0] ? t : "/tmp";
}
