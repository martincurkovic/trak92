/* The fetch backends against the real curl, using a file so no network is
 * needed, and (on a Unix) the wget fallback with a stand-in wget on a private
 * PATH. Without either downloader the suite passes and says it skipped: that
 * is the machine, not the code. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "fetch.h"

static char g_dir[256], g_path[512], g_url[600];

static int fetch(char *buf, size_t size, char *err, size_t err_n) {
    return fetch_url(g_url, "Trak92-test/1.2.3", buf, size, err, err_n);
}

int main(void) {
    static const char want[] = "{\"tag_name\":\"v1.3.0\",\"draft\":false,\"prerelease\":false,"
                               "\"body\":\"A release in a file.\"}";
    snprintf(g_dir, sizeof g_dir, "%s/trak92-fetch-XXXXXX", test_tmp());
    if (!mkdtemp(g_dir)) { perror("mkdtemp"); return 2; }
    snprintf(g_path, sizeof g_path, "%s/answer.json", g_dir);
    if (!test_write_file(g_path, want)) { perror("write"); return 2; }
    snprintf(g_url, sizeof g_url, "file://%s", g_path);

    char buf[8192], err[160];
    int n = fetch(buf, sizeof buf, err, sizeof err);
    if (n < 0 && strstr(err, "installed")) {
        printf("  SKIP: no curl on this machine (nor wget)\n");
        return 0;                                     /* a container with neither: not a failure */
    }
    CHECK(n == (int)strlen(want));
    CHECK(n >= 0 && strcmp(buf, want) == 0);

    /* an answer bigger than the room is refused, not cut */
    static char big[2 * sizeof buf];
    memset(big, 'x', sizeof big - 1);
    big[sizeof big - 1] = 0;
    snprintf(g_path, sizeof g_path, "%s/big.json", g_dir);
    CHECK(test_write_file(g_path, big));
    snprintf(g_url, sizeof g_url, "file://%s", g_path);
    n = fetch(buf, sizeof buf, err, sizeof err);
    CHECK(n < 0 && strstr(err, "large"));

    /* an address a command line cannot hold */
    n = fetch_url("file:///x'y", "Trak92-test", buf, sizeof buf, err, sizeof err);
    CHECK(n < 0 && strstr(err, "command line"));
    n = fetch_url(g_url, "Trak92'test", buf, sizeof buf, err, sizeof err);
    CHECK(n < 0 && strstr(err, "command line"));

    snprintf(g_path, sizeof g_path, "%s/answer.json", g_dir);
    snprintf(g_url, sizeof g_url, "file://%s", g_path);

#ifndef _WIN32
    /* The wget fallback: a private PATH with a stand-in wget and no curl at
     * all. popen's /bin/sh is an absolute path and the stand-in cats by an
     * absolute path too, so PATH can hold only the one directory. */
    char bin[512], wget[600];
    snprintf(bin, sizeof bin, "%s/bin", g_dir);
    CHECK(mkdir(bin, 0755) == 0);
    snprintf(wget, sizeof wget, "%s/wget", bin);
    {
        FILE *f = fopen(wget, "w");
        CHECK(f && fprintf(f, "#!/bin/sh\nexec /bin/cat '%s'\n", g_path) > 0);
        if (f) CHECK(fclose(f) == 0);
    }
    CHECK(chmod(wget, 0755) == 0);
    const char *saved = getenv("PATH");
    setenv("PATH", bin, 1);
    n = fetch(buf, sizeof buf, err, sizeof err);
    CHECK(n == (int)strlen(want));
    CHECK(n >= 0 && strcmp(buf, want) == 0);          /* curl is not there; wget answered */

    /* neither downloader: said so, not a crash */
    setenv("PATH", "", 1);
    n = fetch(buf, sizeof buf, err, sizeof err);
    CHECK(n < 0 && strstr(err, "neither curl nor wget is installed"));

    if (saved) setenv("PATH", saved, 1);
    else unsetenv("PATH");
#endif

    test_remove_tree(g_dir);
    return finish();
}
