/* The few places the POSIX calls the program uses differ on Windows (MinGW). Include this where one of them is called; everywhere else the code is the same on all three systems.
 * Paths keep their forward slashes: Windows' C runtime takes them. */
#ifndef CORE_PORTABLE_H
#define CORE_PORTABLE_H

#include <stdio.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <process.h>
#define mkdir(path, mode) _mkdir(path)
#define setenv(name, value, overwrite) _putenv_s(name, value)
/* rename() fails on Windows when the target exists; MoveFileEx replaces it (declared here so that <windows.h> and its many macros stay out of the headers). */
__declspec(dllimport) int __stdcall MoveFileExA(const char *from, const char *to, unsigned long flags);
static inline int portable_rename(const char *from, const char *to) { return MoveFileExA(from, to, 1 | 8) ? 0 : -1; }   /* MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH */
#else
#include <unistd.h>
static inline int portable_rename(const char *from, const char *to) { return rename(from, to); }
/* Does `hay` contain `needle`, in any case (ASCII)? An empty needle is in everything. How every backend matches a port or a device by the name it was asked for. */
int portable_contains_nocase(const char *hay, const char *needle);

#endif

/* The user's home folder (HOME, or USERPROFILE on Windows), or NULL. */
const char *portable_home(void);
/* The folder for temporary files (TMPDIR, or TEMP on Windows, else /tmp), without a trailing slash problem: callers add their own "/". */
const char *portable_tmp(void);

/* Does `hay` contain `needle`, in any case (ASCII)? An empty needle is in everything. How every backend matches a port or a device by the name it was asked for. */
int portable_contains_nocase(const char *hay, const char *needle);

#endif
