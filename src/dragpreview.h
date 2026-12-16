/* A file being dragged in from the Finder, while it is still over the window. SDL 2 says nothing about a drag until the file is dropped, so the Mac version hooks the window's drag
 * messages (AppKit's draggingEntered / Updated / Exited, which SDL's own window delegate receives) to learn that one is coming, where the pointer is and which file it is, so the
 * program can show the clip's outline in the timeline before the drop. Elsewhere there is nothing to hook and dragpreview_get reports no drag (main.c watches the pointer instead,
 * which gives the drop line but not the file). Everything runs on the main thread. */
#ifndef DRAGPREVIEW_H
#define DRAGPREVIEW_H

typedef struct SDL_Window SDL_Window;

typedef struct {
    int active;                 /* a drag is over the window */
    double x, y;                /* where the pointer is, in the window's own points from its top left (what SDL calls window coordinates) */
    int nfiles;                 /* how many files it carries */
    char first[1024];           /* the path of the first */
} DragInfo;

void dragpreview_install(SDL_Window *win);
int  dragpreview_selftest(void);                 /* the Mac version: sends the hooked window stand-ins for a drag and checks what it makes of them (1: all right); elsewhere 1 */       /* once, after SDL has made the window; harmless if it cannot hook */
int  dragpreview_get(DragInfo *out);             /* 1 if a drag is over the window (and fills `out`), else 0 */

#endif
