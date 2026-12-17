/* curl through a pipe, and wget where there is no curl: a Debian or Ubuntu
 * without curl usually does have wget (curl is an optional package there,
 * wget a standard one). On the Mac curl is always there, so the fallback
 * matters for Linux more than anywhere. curl is tried first and wget only when
 * the shell says there is no curl (status 127); a curl that ran and failed is
 * reported, not retried with wget, because it would fail the same way.
 *
 * Both are told to keep their complaints off stderr (2>/dev/null): the check
 * runs at startup, and an offline launch should not print to the console. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

#include "fetch.h"

/* Runs `cmd`, reading everything it prints on stdout into `buf` (draining
 * whatever does not fit, so the command is never left waiting to write).
 * Returns the count (buf gets its 0 at that offset), or -1 with a reason.
 * `status` is the command's exit status when it ran. */
static int read_command(const char *cmd, char *buf, size_t size, char *err, size_t err_n, int *status) {
    *status = 0;
    FILE *p = popen(cmd, "r");
    if (!p) { snprintf(err, err_n, "could not run the downloader"); return -1; }
    size_t at = 0;
    while (at + 1 < size) {
        size_t n = fread(buf + at, 1, size - 1 - at, p);
        if (n == 0) break;
        at += n;
    }
    if (at + 1 >= size) {                                    /* more than fits: drain the rest so it exits cleanly, then refuse */
        char scratch[4096];
        while (fread(scratch, 1, sizeof scratch, p) > 0) {}
        pclose(p);
        snprintf(err, err_n, "the answer was unexpectedly large");
        return -1;
    }
    int failed = ferror(p);
    int st = pclose(p);
    if (failed) { snprintf(err, err_n, "reading the downloader's answer failed"); return -1; }
    *status = WIFEXITED(st) ? WEXITSTATUS(st) : -1;         /* -1: it died to a signal, not a status */
    buf[at] = 0;
    return (int)at;
}

/* wget's exit statuses are not curl's. */
static void wget_reason(int status, char *err, size_t err_n) {
    const char *why = status == 4 ? "the network failed" :
                      status == 5 ? "the connection could not be trusted (TLS)" :
                      status == 8 ? "github.com gave no answer" : NULL;
    if (why) snprintf(err, err_n, "%s", why);
    else snprintf(err, err_n, "wget exited with status %d", status);
}

int fetch_url(const char *url, const char *user_agent, char *buf, size_t size, char *err, size_t err_n) {
    if (size < 2) { snprintf(err, err_n, "no room for the answer"); return -1; }
    /* The URL is this program's own constant, unless someone points it elsewhere
     * with an environment variable for testing: neither it nor the user agent
     * may hold a quote, so nothing can be smuggled out of the single-quoted
     * arguments. */
    if (strchr(url, '\'') || strchr(user_agent, '\'') ||
        strlen(url) + strlen(user_agent) > 1200) {
        snprintf(err, err_n, "the address will not fit a command line"); return -1;
    }
    char cmd[1600];
    snprintf(cmd, sizeof cmd,
             "curl -sS -m 6 --connect-timeout 3"
             " -H 'Accept: application/vnd.github+json' -H 'User-Agent: %s' '%s' 2>/dev/null",
             user_agent, url);
    int status = 0;
    int n = read_command(cmd, buf, size, err, err_n, &status);
    if (n >= 0 && status == 0) return n;
    if (status != 127) {                                     /* curl ran and failed: wget would not do better */
        if (n < 0) return -1;                                /* (the reason is already in err) */
        fetch_curl_reason(status, err, err_n);
        return -1;
    }
    snprintf(cmd, sizeof cmd,
             "wget -q -O - -T 6 -t 1"
             " --header='Accept: application/vnd.github+json' --header='User-Agent: %s' '%s' 2>/dev/null",
             user_agent, url);
    n = read_command(cmd, buf, size, err, err_n, &status);
    if (n >= 0 && status == 0) return n;
    if (n < 0) return -1;
    if (status == 127) snprintf(err, err_n, "neither curl nor wget is installed");
    else wget_reason(status, err, err_n);
    return -1;
}
