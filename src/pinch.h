/* The trackpad's pinch. SDL 2 on a Mac reports a trackpad as a mouse (its touches are not touch events unless the app gives up the mouse), so it never says "pinch"; AppKit
 * does, as a magnify event with how much the fingers' spread changed. The Mac version listens for those; elsewhere there is nothing to listen to and the sum stays 0 (SDL's own
 * SDL_MULTIGESTURE, from a real touch device, is handled in main.c). */
#ifndef PINCH_H
#define PINCH_H

void   pinch_init(void (*wake)(void));   /* start listening: once, after SDL has made its window. `wake` is called (on the main thread) as a pinch arrives, so a loop that is waiting for events can look at it at once */
double pinch_take(void);          /* the spread change since the last call (positive: fingers apart), and start the sum afresh */
void   pinch_feed(double delta);  /* add to the sum (what the listener does; for tests) */

#endif
