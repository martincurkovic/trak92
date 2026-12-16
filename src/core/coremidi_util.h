/* Two little helpers both CoreMIDI files (midiin_macos.c, midiout_macos.c) need: a CFString from a C string, and the pause between the retries of a call CoreMIDI refuses spuriously (-304). */
#ifndef CORE_COREMIDI_UTIL_H
#define CORE_COREMIDI_UTIL_H

#include <CoreFoundation/CoreFoundation.h>
#include <time.h>

static inline void retry_pause(void) {
    struct timespec ts = {0, 100 * 1000 * 1000};
    nanosleep(&ts, NULL);
}

static inline CFStringRef cfstr(const char *s) { return CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8); }

#endif
