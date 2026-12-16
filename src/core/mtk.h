/* Trak92's own song format (.mtk): everything the program knows about a song, which a Standard MIDI File cannot
 * hold (part boundaries, loops, mutes, locators, cue points and whatever comes next). SMF stays as import and export.
 *
 * Layout, all numbers big-endian like SMF:
 *
 *   file    "MTKF"  u16 version  u16 reserved(0)  chunk...
 *   chunk   4-character tag  u32 length  body            (a chunk may hold chunks)
 *
 *   SONG    u32 ppqn
 *   TEMP    (u32 tick, f64 bpm as its 8 IEEE bytes) ...   the tempo map
 *   TRMP    u8 per tempo, in order: 1 where that change glides to the next one (left out when none does)
 *   SIGN    (u32 bar, u8 numerator, u8 denominator) ...   the time signatures: from bar `bar` (0-based) a bar has
 *           `numerator` beats of 1/`denominator` of a whole note. Left out when the song is 4/4 throughout.
 *   DRUM    (u8 input note, u8 output note, i8 channel or -1, u8 name length, name) ...   the drum map, in order;
 *           left out when the map is empty. Input notes are unique.
 *   TRAK    one per track, in order:
 *     TINF    u8 channel, u8 flags (1 mute, 2 solo, 4 Drum Track), u8 name length, name; then, each appended in turn: output name (u8 length,
 *             name), u8 swing (0 or 50-74), u16 output delay in ms (0-500), input name (u8 length, name), u8 depth (0-32), u8 flags (1 folder, 2 collapsed), then the duck: u8 amount
 *             (0-100), u8 source (0 off, 1 grid, 2 track), u8 grid (0-2), u16 source track index, u8 pitch plus one (0 any), u8 shape (0-3), u8 release (0-4),
 *             u8 flags (1: controller 11), u8 level (0-127; 0 the default), then u8 swing grid (0 off, 1 1/8, 2 1/16, 3 1/32;
 *             a file without it that has a swing above 50 swings 1/16), then an audio track's
 *             settings: u8 flags (1 audio, 2 mono, 4 invert, bits 3-4 the automation mode: 0 Read, 1 Touch, 2 Latch, 3 Write, 32 the automation runs along a smooth curve), i16 volume (tenths of a dB, -600..60), u8 pan plus 100, u8 monitor (0-2), u8 input, u8 output, i16 delay (milliseconds, -500..500), u8 duck threshold (dB below full scale, 0..60)
 *     TPLY    the track's play parameters: i32 transpose, velocity, compression, length, delay, bank, program, volume (left out when
 *             all off; the last three are the number sent plus one, 0 being off; an older, shorter list leaves the rest off)
 *     PART    one per part, in order:
 *       PINF    i32 start, i32 length, i32 loop_len, u8 flags (1 mute), u8 name length, name
 *       PAUD    an audio region (a part of an audio track): u8 file name length, the name (relative to the project folder: no "..", no leading "/"), u64 offset into the file in microseconds
 *       PPLY    the part's play parameters, as TPLY
 *       PFLT    the part's filter: u8 kinds (1 poly aftertouch, 2 channel pressure, 4 pitch bend, 8 program change, 16 every
 *               controller), then four u8 controller numbers plus one (0: none); left out when it lets everything through
 *       NOTE    (i32 tick, i32 length, u8 pitch, u8 velocity, u8 channel) ...
 *       EVNT    (i32 tick, u8 length 2 or 3, u8 b[3]) ...
 *   MARK    i32 left locator, i32 right locator, i32 cue point 1..9 (-1 where unset);
 *           appended: u32 n (at most 64) and n named markers, each i32 tick and a string (u8 length, bytes)
 *
 * Growing it: a chunk's fields are only ever appended, and a reader uses the fields it finds and takes the
 * defaults for the rest; a reader skips a chunk it does not know. So a newer file opens in an older program, losing
 * only what that program has no place for. The version number changes only for something that cannot be skipped.
 *
 * Input is untrusted, exactly as for SMF: every read is bounds-checked, numbers are range-checked, the number of
 * tracks and parts is capped, and a bad file gives an error string, never a crash. */
#ifndef CORE_MTK_H
#define CORE_MTK_H

#include <stddef.h>
#include <stdint.h>

#include "model.h"

#define MTK_VERSION 1
#define MTK_CUES 9
#define MTK_MAX_TRACKS 4096
#define MTK_MAX_PARTS 100000        /* in the whole song */

/* What belongs to the document but not to the song, so it has no undo of its own. */
typedef struct {
    int present;                    /* read: the file had them. write: save them (0 leaves the chunk out) */
    int left, right;                /* locators, ticks */
    int cue[MTK_CUES];              /* ticks, or -1 */
    int nmarkers;                   /* named markers, sorted by tick (appended to the MARK chunk) */
    Marker marker[MARKER_MAX];
    int song_start, song_end;       /* the song start and end markers (appended to the MARK chunk): where Stop and Go to Start return to, and where the song ends; 0 for the end is the end of the last part */
} MtkMarks;

/* `marks` may be NULL when the caller has none. On success `out` is an initialised Song the caller must song_free. */
int mtk_read(const uint8_t *data, size_t size, Song *out, MtkMarks *marks, const char **err);
/* A malloc'd buffer the caller frees, or NULL on out-of-memory. */
uint8_t *mtk_write(const Song *song, const MtkMarks *marks, size_t *size);

int mtk_load(const char *path, Song *out, MtkMarks *marks, const char **err);
int mtk_save(const Song *song, const MtkMarks *marks, const char *path, const char **err);

/* Opens a song in either format, by what the file starts with rather than by its name. *was_midi (if given) says
 * it was a Standard MIDI File: such a song has no marks, and is not the document of the file it came from. */
int mtk_open_any(const char *path, Song *out, MtkMarks *marks, int *was_midi, const char **err);

#endif
