/* The pointer shapes that are not the arrow: 16x16, black with a white outline, in the form SDL_CreateCursor takes
 * (rows of two bytes, the leftmost pixel in the top bit; `data` set where black, `mask` set where opaque). Pure, so it
 * is tested without a window; main.c turns the bits into SDL cursors. */
#ifndef CURSORART_H
#define CURSORART_H

#include <stdint.h>

#define CURSOR_SIZE 16
#define CURSOR_BYTES (CURSOR_SIZE * CURSOR_SIZE / 8)

/* The kinds, numbered like ARR_CURSOR_* in arrange.h up to the zoom tool (0 is the ordinary arrow, which the system draws); the pointer's own picture, CURSOR_ART_POINTER, is only for the palette. */
enum { CURSOR_ART_TRIM = 1, CURSOR_ART_LOOP = 2, CURSOR_ART_VSIZE = 3, CURSOR_ART_PENCIL = 4, CURSOR_ART_ERASER = 5, CURSOR_ART_SCISSORS = 6, CURSOR_ART_FADE = 7, CURSOR_ART_GLUE = 8, CURSOR_ART_MUTE = 9, CURSOR_ART_ZOOM = 10, CURSOR_ART_BRUSH = 11, CURSOR_ART_POINTER = 12 };

/* Fills data and mask and the hot spot; 0 for a kind that has no art of its own. */
int cursor_art(int kind, uint8_t data[CURSOR_BYTES], uint8_t mask[CURSOR_BYTES], int *hot_x, int *hot_y);

#endif
