/* Moving a file to the system's Trash, so that what is cleared out can be had back: the Finder's Trash on a Mac, the freedesktop.org Trash ($XDG_DATA_HOME/Trash) on Linux, the Recycle Bin on Windows.
 * The one platform-specific part of clearing out unused audio (trash_macos.m, trash_linux.c, trash_win.c). No SDL, no UI. */
#ifndef CORE_TRASH_H
#define CORE_TRASH_H

/* Move the file at `path` to the Trash. 1 on success; 0 with *err saying why not (the file is then where it was). */
int trash_file(const char *path, const char **err);

#endif
