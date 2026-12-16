/* No pinch to listen to on this platform (see pinch.h): the sum only ever holds what a test feeds it. */
#include "pinch.h"

static double g_sum;

void pinch_init(void (*wake)(void)) { (void)wake; }
void pinch_feed(double delta) { g_sum += delta; }

double pinch_take(void) {
    double was = g_sum;
    g_sum = 0.0;
    return was;
}
