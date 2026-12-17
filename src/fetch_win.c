/* Windows: curl.exe, which is in System32 on Windows 10 (1803) and later. The
 * process is made directly rather than through a shell: popen would flash a
 * console window (this program has none of its own), and there is no wget to
 * fall back to (it is rarer than curl here). stdout comes back on a pipe; the
 * window, if one were to appear, is hidden, and CREATE_NO_WINDOW keeps none
 * from being made. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <stdio.h>
#include <string.h>

#include "fetch.h"

int fetch_url(const char *url, const char *user_agent, char *buf, size_t size, char *err, size_t err_n) {
    if (size < 2) { snprintf(err, err_n, "no room for the answer"); return -1; }
    /* CreateProcess takes the command line apart by quotes, so neither the URL
     * (this program's own constant, or an environment override for testing) nor
     * the user agent may hold one. */
    if (strchr(url, '\'') || strchr(user_agent, '\'') ||
        strchr(url, '"') || strchr(user_agent, '"') ||
        strlen(url) + strlen(user_agent) > 1200) {
        snprintf(err, err_n, "the address will not fit a command line"); return -1;
    }
    char cmd[1600];
    snprintf(cmd, sizeof cmd,
             "curl -sS -m 6 --connect-timeout 3"
             " -H \"Accept: application/vnd.github+json\" -H \"User-Agent: %s\" \"%s\"",
             user_agent, url);

    SECURITY_ATTRIBUTES inherit = { sizeof inherit, NULL, TRUE };
    HANDLE read_end = NULL, write_end = NULL;
    if (!CreatePipe(&read_end, &write_end, &inherit, 0)) { snprintf(err, err_n, "could not make a pipe"); return -1; }
    SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);        /* the parent's end is the parent's alone */

    STARTUPINFOA si;
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = INVALID_HANDLE_VALUE;
    si.hStdOutput = write_end;
    si.hStdError = INVALID_HANDLE_VALUE;                           /* (-sS errors are ours to report, not the console's) */
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof pi);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        DWORD why = GetLastError();
        CloseHandle(read_end);
        CloseHandle(write_end);
        snprintf(err, err_n, why == ERROR_FILE_NOT_FOUND
                  ? "curl is not installed (Windows 10 and later have it)"
                  : "could not run curl (error %lu)", (unsigned long)why);
        return -1;
    }
    CloseHandle(write_end);                    /* the parent's copy: without this the read below never sees the end */

    size_t at = 0;
    int too_big = 0;
    while (at + 1 < size) {
        DWORD n = 0;
        if (!ReadFile(read_end, buf + at, (DWORD)(size - 1 - at), &n, NULL) || n == 0) break;
        at += n;
    }
    if (at + 1 >= size) {                      /* more than fits: drain the rest so it exits cleanly, then refuse */
        char scratch[4096];
        DWORD n = 0;
        while (ReadFile(read_end, scratch, sizeof scratch, &n, NULL) && n > 0) {}
        too_big = 1;
    }
    /* curl gives up by itself (-m 6); the wait is only so the exit status is
     * read after a process that is really done, and to not leave one behind if
     * it ever hangs. */
    if (WaitForSingleObject(pi.hProcess, 10000) == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, 1);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(read_end);
    if (too_big) { snprintf(err, err_n, "the answer was unexpectedly large"); return -1; }
    buf[at] = 0;
    if (code != 0) { fetch_curl_reason((int)code, err, err_n); return -1; }
    return (int)at;
}
