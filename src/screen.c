#include "screen.h"

#include <stdio.h>
#include <stdlib.h>

#include "geometry.h"

#define DESIGN_W 1024
#define DESIGN_H 768
#define TITLEBAR_FALLBACK 30

static void usable_bounds(SDL_Window *win, SDL_Rect *r) {
    int display = win ? SDL_GetWindowDisplayIndex(win) : 0;
    if (display < 0 || SDL_GetDisplayUsableBounds(display, r) != 0) {
        r->x = r->y = 0;
        r->w = 1280;
        r->h = 800;
    }
}

static int titlebar_height(SDL_Window *win) {
    int top = 0, left, bottom, right;
    if (win && SDL_GetWindowBordersSize(win, &top, &left, &bottom, &right) == 0 && top > 0)
        return top;
    return TITLEBAR_FALLBACK;
}

static void ensure_texture(Screen *s) {
    if (s->tex && s->tex_w == s->fb.w && s->tex_h == s->fb.h) return;
    if (s->tex) SDL_DestroyTexture(s->tex);
    s->tex = SDL_CreateTexture(s->ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                               s->fb.w, s->fb.h);
    s->tex_w = s->fb.w;
    s->tex_h = s->fb.h;
}

void screen_refit(Screen *s) {
    int ww, wh, cw, ch, pw, ph;
    SDL_GetWindowSize(s->win, &ww, &wh);
    SDL_GetRendererOutputSize(s->ren, &pw, &ph);
    s->dpi = ww > 0 && pw >= ww ? pw / ww : 1;
    geo_canvas(ww, wh, s->zoom, &cw, &ch);
    fb_resize(&s->fb, cw, ch);
    ensure_texture(s);
}

void screen_present(Screen *s) {
    ensure_texture(s);
    SDL_SetRenderDrawColor(s->ren, 0x68, 0x68, 0x68, 255);
    SDL_RenderClear(s->ren);
    SDL_UpdateTexture(s->tex, NULL, s->fb.px, s->fb.w * (int)sizeof(uint32_t));
    int scale = s->zoom * s->dpi;
    SDL_Rect dst = {0, 0, s->fb.w * scale, s->fb.h * scale};
    SDL_RenderCopy(s->ren, s->tex, NULL, &dst);
    SDL_RenderPresent(s->ren);
}

/* Called by SDL for every event, including from inside the OS resize loop. */
static int watch(void *ud, SDL_Event *e) {
    Screen *s = ud;
    if (e->type != SDL_WINDOWEVENT || e->window.event != SDL_WINDOWEVENT_SIZE_CHANGED) return 0;
    if (s->busy || !s->redraw) return 0;
    s->busy = 1;
    screen_refit(s);
    s->redraw(s->redraw_ud, &s->fb);
    screen_present(s);
    s->busy = 0;
    return 0;
}

int screen_init(Screen *s, const char *title, int zoom) {
    *s = (Screen){0};
    s->zoom = geo_clamp_zoom(zoom);
    s->wish_w = DESIGN_W;
    s->wish_h = DESIGN_H;

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");   /* nearest: no blur, ever */

    SDL_Rect desk;
    usable_bounds(NULL, &desk);
    int w, h;
    geo_window_for(s->wish_w, s->wish_h, s->zoom, desk.w, desk.h - TITLEBAR_FALLBACK, &w, &h);

    s->win = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h,
                              SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!s->win) {
        fprintf(stderr, "window: %s\n", SDL_GetError());
        return 0;
    }
    /* Vsync, so that a frame is shown whole: without it a fast drag of a window across the screen tore (the top of the picture of one frame and the bottom of the last). It was left off
     * at first, because with it each step of a drag waits for a refresh (16.4 ms against 8.6 ms on an M1); but a step is then one a refresh, which is as often as the screen can show
     * one, and the loop draws only the latest state however many events came while it waited. TRAK92_NOVSYNC=1 turns it off again. */
    int sync = getenv("TRAK92_NOVSYNC") == NULL;
    s->ren = SDL_CreateRenderer(s->win, -1, SDL_RENDERER_ACCELERATED | (sync ? SDL_RENDERER_PRESENTVSYNC : 0));
    if (!s->ren && sync) s->ren = SDL_CreateRenderer(s->win, -1, SDL_RENDERER_ACCELERATED);
    if (!s->ren) s->ren = SDL_CreateRenderer(s->win, -1, SDL_RENDERER_SOFTWARE);
    if (!s->ren) {
        fprintf(stderr, "renderer: %s\n", SDL_GetError());
        return 0;
    }
    SDL_SetWindowMinimumSize(s->win, MIN_CANVAS_W * s->zoom, MIN_CANVAS_H * s->zoom);
    s->own_w = w;
    s->own_h = h;
    screen_refit(s);
    SDL_AddEventWatch(watch, s);
    return 1;
}

void screen_close(Screen *s) {
    if (s->win) SDL_DelEventWatch(watch, s);
    if (s->tex) SDL_DestroyTexture(s->tex);
    if (s->ren) SDL_DestroyRenderer(s->ren);
    if (s->win) SDL_DestroyWindow(s->win);
    fb_free(&s->fb);
    *s = (Screen){0};
}

void screen_handle_resize(Screen *s) {
    screen_refit(s);
    int ww, wh;
    SDL_GetWindowSize(s->win, &ww, &wh);
    if (ww == s->own_w && wh == s->own_h) return;   /* echo of our own set_zoom */
    s->wish_w = s->fb.w;
    s->wish_h = s->fb.h;
}

void screen_set_zoom(Screen *s, int zoom) {
    SDL_Rect desk;
    usable_bounds(s->win, &desk);
    int margin = titlebar_height(s->win);
    zoom = geo_clamp_zoom(zoom);
    int max_zoom = geo_max_zoom(desk.w, desk.h - margin);
    if (zoom > max_zoom) zoom = max_zoom;
    s->zoom = zoom;

    int w, h;
    geo_window_for(s->wish_w, s->wish_h, zoom, desk.w, desk.h - margin, &w, &h);
    s->busy = 1;                       /* our resize is not a drag: don't repaint mid-call */
    SDL_SetWindowMinimumSize(s->win, MIN_CANVAS_W * zoom, MIN_CANVAS_H * zoom);
    s->own_w = w;
    s->own_h = h;
    SDL_SetWindowSize(s->win, w, h);

    /* A bigger window must not hang off the bottom or right of the screen. */
    int x, y;
    SDL_GetWindowPosition(s->win, &x, &y);
    if (x + w > desk.x + desk.w) x = desk.x + desk.w - w;
    if (y + h + margin > desk.y + desk.h) y = desk.y + desk.h - h - margin;
    if (x < desk.x) x = desk.x;
    if (y < desk.y + margin) y = desk.y + margin;
    SDL_SetWindowPosition(s->win, x, y);

    screen_refit(s);
    s->busy = 0;
}

void screen_to_logical(const Screen *s, int x, int y, int *lx, int *ly) {
    *lx = x / s->zoom;
    *ly = y / s->zoom;
}

/* Vsync on or off without restarting: the renderer takes it at once (SDL 2.0.18 and later; with an older one nothing changes). TRAK92_NOVSYNC in the environment keeps it off whatever is asked. */
void screen_set_vsync(Screen *s, int on) {
#if SDL_VERSION_ATLEAST(2, 0, 18)
    if (s->ren) SDL_RenderSetVSync(s->ren, on && getenv("TRAK92_NOVSYNC") == NULL);
#else
    (void)s; (void)on;
#endif
}
