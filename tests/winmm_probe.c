#include <stdio.h>

#include "coremidi_probe.h"

/* The Windows half of coremidi_probe.c: the tests that use it send MIDI out of virtual ports of their own and take it in again through others, and Windows has no virtual MIDI ports (a loopback
 * driver such as loopMIDI is needed, and a runner has none), so they skip. (The name is the macOS one's, which the tests call.) */
int coremidi_works(int seconds) {
    (void)seconds;
    printf("  SKIPPED: Windows has no virtual MIDI ports for the loopback tests to use.\n           That is the system, not this code.\n");
    return 0;
}
