/* The OS window and the path from framebuffer to screen.
 *
 * The canvas (Fb) is window/zoom logical pixels. It is uploaded to a texture
 * and drawn at an exact integer multiple, nearest-neighbour, so every logical
 * pixel is a crisp square, on Retina too.
 *
 * During a window-edge drag macOS runs its own loop and our main loop stalls;
 * SDL still calls event watchers, so we repaint from one. */
#ifndef SCREEN_H
#define SCREEN_H

#include <SDL.h>

#include "gfx.h"

typedef struct Screen {
    SDL_Window *win;
    SDL_Renderer *ren;
    SDL_Texture *tex;
    int tex_w, tex_h;
    Fb fb;
    int zoom;
    int dpi;                 /* physical pixels per window point (1 or 2) */
    int wish_w, wish_h;      /* canvas size the user chose; zooming starts from it */
    int own_w, own_h;        /* window size we set ourselves, to ignore its echo */
    int busy;                /* no repaint from the watcher while we resize/paint */
    void (*redraw)(void *ud, Fb *fb);
    void *redraw_ud;
} Screen;

int  screen_init(Screen *s, const char *title, int zoom);
void screen_close(Screen *s);
void screen_set_vsync(Screen *s, int on);   /* switch vsync on or off while running */
void screen_refit(Screen *s);            /* re-read the window, resize the canvas */
void screen_handle_resize(Screen *s);    /* a size-changed event reached the queue */
void screen_set_zoom(Screen *s, int zoom);
void screen_present(Screen *s);
void screen_to_logical(const Screen *s, int x, int y, int *lx, int *ly);

#endif
