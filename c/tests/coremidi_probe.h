/* Is the operating system itself willing to give us a CoreMIDI client right now?
 *
 * macOS's MIDI server is started on demand and exits when idle, and now and then
 * it refuses new clients (-304) for a while. That is the OS, not our code. Tests
 * that need CoreMIDI ask this first with the raw API, so an OS outage is reported
 * as a loud SKIP, while a failure of OUR code on a working system stays a FAIL.
 *
 * Kept in its own .c file: CoreMIDI's headers define a `Rect` that clashes with ours. */
#ifndef COREMIDI_PROBE_H
#define COREMIDI_PROBE_H

/* 1 if a client and a virtual source can be created within `seconds`; otherwise
 * prints a SKIPPED notice and returns 0. */
int coremidi_works(int seconds);

#endif
