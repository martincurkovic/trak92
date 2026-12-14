/* Standard MIDI File reading and writing (formats 0 and 1).
 *
 * Deliberately small: channel messages and tempo/name meta events. SysEx, SMPTE
 * time division and format 2 are rejected or skipped rather than guessed at.
 *
 * Reading pairs note-on/note-off into Note, because that is what the editor
 * works on. A note-off with no matching note-on is kept as a raw event rather
 * than silently dropped.
 *
 * Input is untrusted: every read is bounds-checked, and a bad file yields an
 * error string, never a crash or an out-of-bounds read. */
#ifndef CORE_SMF_H
#define CORE_SMF_H

#include <stddef.h>
#include <stdint.h>

#include "model.h"

/* 1 on success (out is an initialised Song the caller must song_free), 0 on
 * failure with *err set to a static message. */
int smf_read(const uint8_t *data, size_t size, Song *out, const char **err);
/* Reading a format 0 file (everything in one track) that uses more than one channel gives one track per
 * channel ("Channel 3", and "Drums" for channel 10), the way sequencers load one. Format 1 tracks are kept
 * as they are, whatever channels they mix.
 *
 * Returns a malloc'd buffer (caller frees) or NULL on out-of-memory. smf_write makes a format 1 file (a tempo
 * track and a track per song track); smf_write_format0 puts the tempo map and every track's messages, in time
 * order, in a single track, which is what some hardware players and older software want. Mute and the
 * track boundaries are not stored in a format 0 file. */
uint8_t *smf_write(const Song *song, size_t *size);
uint8_t *smf_write_format0(const Song *song, size_t *size);

int smf_load(const char *path, Song *out, const char **err);
/* Writes to path.tmp then renames, so a failed save never destroys the old file. */
int smf_save(const Song *song, const char *path, const char **err);
int smf_save_format0(const Song *song, const char *path, const char **err);

/* Exposed for tests. */
size_t smf_write_vlq(uint32_t value, uint8_t out[5]);
int    smf_read_vlq(const uint8_t *buf, size_t size, size_t *pos, uint32_t *value);

#endif
