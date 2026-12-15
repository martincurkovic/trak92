#include <alsa/asoundlib.h>
#include <stdio.h>

#include "coremidi_probe.h"

/* The Linux half of coremidi_probe.c: is there an ALSA sequencer to use? A container or a machine with no sound system has none (no /dev/snd/seq), and the tests that
 * need one say so and skip. (The name is the macOS one's, which the tests call.) */
int coremidi_works(int seconds) {
    (void)seconds;
    snd_seq_t *seq = NULL;
    int r = snd_seq_open(&seq, "default", SND_SEQ_OPEN_DUPLEX, 0);
    if (r >= 0) { snd_seq_close(seq); return 1; }
    printf("  SKIPPED: there is no ALSA sequencer here (%s).\n           That is the machine, not this code.\n", snd_strerror(r));
    return 0;
}
