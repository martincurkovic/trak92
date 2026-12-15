#ifndef MANUAL_H
#define MANUAL_H
#include <stddef.h>

/* Where the user manual is. It is a single HTML page (made from docs/MANUAL.md by tools/md2html.py) that sits beside the program:
 * in a Mac bundle's Resources, beside the binary, in ../share/doc/miditrak, or one folder up (a build/ tree). `base` is the folder
 * the program runs from (with its closing slash). Writes the file's path and returns 1, or returns 0 if it is nowhere. */
int manual_find(const char *base, char *out, size_t n);

/* The file:// address of a path, with what a URL cannot hold written as %XX. */
void manual_url(const char *path, char *out, size_t n);

#endif
