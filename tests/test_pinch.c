/* The pinch sum: what is fed is what is taken, once. (The listener itself needs a trackpad.) */
#include <math.h>
#include <stddef.h>

#include "check.h"
#include "pinch.h"

int main(void) {
    pinch_init(NULL);                              /* starting it twice, and with no window yet, does no harm */
    pinch_init(NULL);
    CHECK(pinch_take() == 0.0);
    pinch_feed(0.25);
    pinch_feed(-0.05);
    CHECK(fabs(pinch_take() - 0.20) < 1e-12);
    CHECK(pinch_take() == 0.0);
    return finish();
}
