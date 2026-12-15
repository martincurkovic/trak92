#include "manual.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define MANUAL_NAME "Miditrak-Manual.html"

int manual_find(const char *base, char *out, size_t n) {
    static const char *const where[] = {"../Resources/", "", "../share/doc/miditrak/", "../"};
    if (!base || !*base || n == 0) return 0;
    for (size_t i = 0; i < sizeof where / sizeof *where; i++) {
        char path[1024];
        int len = snprintf(path, sizeof path, "%s%s%s", base, where[i], MANUAL_NAME);
        struct stat st;
        if (len > 0 && (size_t)len < sizeof path && (size_t)len < n && stat(path, &st) == 0 && S_ISREG(st.st_mode)) {
            memcpy(out, path, (size_t)len + 1);
            return 1;
        }
    }
    return 0;
}

void manual_url(const char *path, char *out, size_t n) {
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    if (n == 0) return;
    const char *prefix = "file://";
    for (const char *p = prefix; *p && o + 1 < n; p++) out[o++] = *p;
    for (const unsigned char *p = (const unsigned char *)path; *p; p++) {
        int plain = (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr("/-_.~", *p) != NULL;
        if (plain) {
            if (o + 1 >= n) break;
            out[o++] = (char)*p;
        } else {
            if (o + 3 >= n) break;
            out[o++] = '%';
            out[o++] = hex[*p >> 4];
            out[o++] = hex[*p & 15];
        }
    }
    out[o] = 0;
}
