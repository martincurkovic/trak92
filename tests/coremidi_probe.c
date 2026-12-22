#include "coremidi_probe.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreMIDI/CoreMIDI.h>
#include <Availability.h>
#include <stdio.h>
#include <time.h>

int coremidi_works(int seconds) {
    OSStatus last = 0;
    for (int i = 0; i < seconds * 4; i++) {
        MIDIClientRef c = 0;
        MIDIEndpointRef src = 0;
        OSStatus a = MIDIClientCreate(CFSTR("trak92-test-probe"), NULL, NULL, &c);
#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED >= 110000
        OSStatus b = a == noErr ? MIDISourceCreateWithProtocol(c, CFSTR("trak92-test-probe-src"),
                                                               kMIDIProtocol_1_0, &src) : a;
#else
        OSStatus b = a == noErr ? MIDISourceCreate(c, CFSTR("trak92-test-probe-src"), &src) : a;
#endif
        if (b == noErr) { MIDIEndpointDispose(src); MIDIClientDispose(c); return 1; }
        if (a == noErr) MIDIClientDispose(c);
        last = b;
        struct timespec ts = {0, 250 * 1000 * 1000};
        nanosleep(&ts, NULL);
    }
    printf("  SKIPPED: the system MIDI server would not give a client in %d s (CoreMIDI error %d).\n"
           "           That is the OS, not this code; run again in a minute.\n", seconds, (int)last);
    return 0;
}

