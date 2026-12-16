/* MIDI input. One backend a system: CoreMIDI (midiin_macos.c), ALSA sequencer (midiin_linux.c), WinMM (midiin_win.c).
 *
 * The driver calls us on its own thread. That thread does two things and no
 * more: it timestamps each channel-voice message and pushes it into an Inbox
 * for the UI thread, and (optionally) echoes it straight to a sink so you hear
 * what you play ("thru"). It never touches the song. */
#ifndef CORE_MIDIIN_H
#define CORE_MIDIIN_H

#include "inbox.h"
#include "scheduler.h"      /* SinkFn */

typedef struct MidiIn MidiIn;

/* A virtual destination other programs can send to. NULL on failure. */
MidiIn *midiin_open_virtual(const char *name, Inbox *inbox);
/* Listen to the first source whose name contains `match` (case-insensitive). */
MidiIn *midiin_open_port(const char *match, Inbox *inbox);
/* The same, but for the timing of another machine: only MIDI clock reaches the inbox, and no note or controller does. Each Timing Clock (0xF8), Start
 * (0xFA), Continue (0xFB) and Stop (0xFC) arrives as a two-byte message {status, 0} (the inbox holds two or three), a Song Position Pointer (0xF2)
 * as {0xF2, lsb, msb}. Times are when the message was sent, as for notes. */
MidiIn *midiin_open_virtual_sync(const char *name, Inbox *inbox);
MidiIn *midiin_open_port_sync(const char *match, Inbox *inbox);
/* Echo every incoming message to sink as well. Pass NULL to turn thru off. */
void midiin_set_thru(MidiIn *m, SinkFn sink, void *ud);
/* Mark what this input delivers as coming from source `src` (InMsg.src), so that what several inputs send into one inbox can be told apart. */
void midiin_set_source(MidiIn *m, int src);
void midiin_close(MidiIn *m);
void midiin_print_sources(void);
/* The same, into a list of up to `max` names of MIDI_NAME_MAX bytes (see midiout.h). Returns how many there are. */
#ifndef MIDI_NAME_MAX
#define MIDI_NAME_MAX 128
#endif
int  midiin_list(char names[][MIDI_NAME_MAX], int max);
int  midiin_last_error(void);
/* Use the packet-list CoreMIDI calls (what macOS 10.13 to 10.15 has) even where the newer ones exist: for tests. */
void midiin_force_legacy(int on);
/* How many messages have arrived: the app watches it change to light its MIDI In lamp. */
unsigned long midiin_count(const MidiIn *m);       /* CoreMIDI status of the last failed open, 0 if none */

#endif
