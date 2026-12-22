/* Two little helpers both CoreMIDI files (midiin_macos.c, midiout_macos.c) need: a CFString from a C string, and the pause between the retries of a call CoreMIDI refuses spuriously (-304). */
#ifndef CORE_COREMIDI_UTIL_H
#define CORE_COREMIDI_UTIL_H

#include <Availability.h>
#include <CoreFoundation/CoreFoundation.h>
#include <time.h>

/* The protocol (event list) API is macOS 11 and later. An older SDK has neither its
 * declarations nor __builtin_available; those files fall back to the packet-list API. */
#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED >= 110000
#define TRAK92_HAVE_MIDI_UMP 1
#endif

static inline void retry_pause(void) {
    struct timespec ts = {0, 100 * 1000 * 1000};
    nanosleep(&ts, NULL);
}

static inline CFStringRef cfstr(const char *s) { return CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8); }

#endif
