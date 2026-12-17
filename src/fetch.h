/* The one network thing the program does: it runs the system's command-line
 * downloader and reads what the URL printed into `buf`, up to `size - 1`
 * bytes. On the Mac and Linux that is `curl` (wget where there is no curl:
 * see fetch_posix.c); on Windows curl.exe, with the process made directly so
 * no console window flashes (fetch_win.c). Blocking, and it can take seconds:
 * call it off the UI thread. Returns how many bytes were read (buf gets a
 * terminating 0 at that offset), or -1 with a reason in `err`. */
#ifndef FETCH_H
#define FETCH_H

#include <stdio.h>
#include <stddef.h>

int fetch_url(const char *url, const char *user_agent, char *buf, size_t size, char *err, size_t err_n);

/* What curl's exit status says, in one line: the reasons a person without a
 * working network actually meets. Anything else is shown as the number. (curl
 * uses the same codes on every system; wget's are different and stay in
 * fetch_posix.c.) In the header so both runners share the one table. */
static inline void fetch_curl_reason(int status, char *err, size_t err_n) {
    const char *why = NULL;
    switch (status) {
    case 6:  why = "could not find github.com (is there a network?)"; break;
    case 7:  why = "could not connect to github.com"; break;
    case 22: why = "github.com refused the request"; break;
    case 28: why = "timed out"; break;
    case 60: why = "the connection could not be trusted (TLS)"; break;
    default: break;
    }
    if (why) snprintf(err, err_n, "%s", why);
    else snprintf(err, err_n, "curl exited with status %d", status);
}

#endif
