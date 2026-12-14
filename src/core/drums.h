/* General MIDI drum names, short enough to fit in a label column. */
#ifndef CORE_DRUMS_H
#define CORE_DRUMS_H

/* What an empty part shows: the core kit, kick through ride. */
#define DRUMS_FIRST 36
#define DRUMS_COUNT 16

/* The name, or "Note N" for a pitch with no name. `buf` backs the fallback and
 * must hold 16 bytes; the result is valid until the next call with the same buf. */
const char *drums_name_for(int pitch, char *buf, int size);

#endif
