#include "drums.h"

#include <stdio.h>

static const char *const NAMES[] = {
    /* 35 */ "Kick 2", "Kick", "Rim", "Snare", "Clap", "E.Snare", "Low Tom", "Closed HH",
    /* 43 */ "Floor Tom", "Pedal HH", "Low Tom 2", "Open HH", "Mid Tom", "Hi-Mid Tom", "Crash",
    /* 50 */ "High Tom", "Ride", "China", "Ride Bell", "Tambourine", "Splash", "Cowbell",
    /* 57 */ "Crash 2", "Vibra Slap", "Ride 2", "Hi Bongo", "Lo Bongo", "Mute Conga", "Open Conga",
    /* 64 */ "Lo Conga", "Hi Timbale", "Lo Timbale", "Hi Agogo", "Lo Agogo", "Cabasa", "Maracas",
    /* 71 */ "Whistle S", "Whistle L", "Guiro S", "Guiro L", "Claves", "Wood Hi", "Wood Lo",
    /* 78 */ "Cuica Mute", "Cuica Open", "Tri Mute", "Tri Open",
};

#define FIRST_NAMED 35
#define NAMED (int)(sizeof NAMES / sizeof *NAMES)

const char *drums_name_for(int pitch, char *buf, int size) {
    if (pitch >= FIRST_NAMED && pitch < FIRST_NAMED + NAMED) return NAMES[pitch - FIRST_NAMED];
    snprintf(buf, (size_t)size, "Note %d", pitch);
    return buf;
}
