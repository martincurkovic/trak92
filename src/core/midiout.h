/* MIDI output. One backend a system: CoreMIDI (midiout_macos.c), ALSA sequencer (midiout_linux.c), WinMM (midiout_win.c); the rest of the engine reaches it
 * through a SinkFn and never includes this. */
#ifndef CORE_MIDIOUT_H
#define CORE_MIDIOUT_H

#include <stdint.h>

typedef struct MidiOut MidiOut;

/* A virtual source other programs can connect to. NULL on failure. */
MidiOut *midiout_open_virtual(const char *name);
/* Send to the first destination whose name contains `match` (case-insensitive).
 * NULL if there is none. */
MidiOut *midiout_open_port(const char *match);
/* Channel-voice messages (2 or 3 bytes) and the real-time and system ones the clock uses (Start, Stop, Continue, Clock: 1 byte; Song
 * Position: 3). Safe to call from any thread. */
void midiout_send(MidiOut *m, const uint8_t *msg, int len);
void midiout_close(MidiOut *m);
/* Names of the available destinations, one per line on stdout. */
void midiout_print_destinations(void);
/* The same, into a list: up to `max` names of MIDI_NAME_MAX bytes. Returns how many there are (which may be more than max). */
#define MIDI_NAME_MAX 128
int  midiout_list(char names[][MIDI_NAME_MAX], int max);
/* The CoreMIDI status of the last open that failed (0 if none), for messages. */
int  midiout_last_error(void);
/* Use the packet-list CoreMIDI calls (what macOS 10.13 to 10.15 has) even where the newer ones exist: for tests. */
void midiout_force_legacy(int on);
/* How many messages have been sent: the app watches it change to light its MIDI Out lamp. */
unsigned long midiout_count(const MidiOut *m);

/* A SinkFn (see scheduler.h) that sends to a MidiOut; pass the MidiOut as ud. */
void midiout_sink(void *ud, const uint8_t *msg, int len);

#endif
