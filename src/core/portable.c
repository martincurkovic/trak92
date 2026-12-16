#include "portable.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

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

int portable_contains_nocase(const char *hay, const char *needle) {
    size_t n = strlen(needle);
    if (!n) return 1;
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < n && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == n) return 1;
    }
    return 0;
}
