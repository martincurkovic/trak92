/* Arrange-page operations: tracks and parts as containers. Pure, like editing.c: they change the
 * Song in place and the caller snapshots it first (history_push), so undo is a copy.
 *
 * Parts are addressed by (track, part) index. An index is only good until parts are removed from
 * that track, so operations that take several PartRefs say what they do to the indices. Notes and
 * events live inside a part at ticks relative to it, so moving a part never touches them.
 *
 * Out-of-memory leaves the song valid but possibly partly changed, and is reported by a 0 / -1. */
#ifndef CORE_ARRANGEMENT_H
#define CORE_ARRANGEMENT_H

#include "model.h"

typedef struct { int track, part; } PartRef;

/* -- tracks ------------------------------------------------------------------------ */

/* Make sure there are at least `n` tracks, naming new ones "Track N" on channel (N-1) % 16, but
 * skipping channel 10 (the drums) unless it is the only choice. 1 on success. */
int  arr_ensure_tracks(Song *s, int n);
/* Remove a track; a folder takes what is inside it with it. */
int  arr_delete_track(Song *s, int track);
/* Move a track so it ends at index `to` (the others shift). Returns `to`, or -1 if out of range. */
/* Make every duck's source a track that exists and is not its own (anything else turns it off): after loading a file or merging. */
void arr_fix_ducks(Song *s);
int  arr_move_track(Song *s, int from, int to);
/* A copy, with its parts, inserted right after the original. Returns its index, or -1. */
int  arr_duplicate_track(Song *s, int track);
/* -- folders ---------------------------------------------------------------------------- */

/* Tracks are a flat list; a folder is a track with `folder` set, and what is inside it is the run of tracks after it that are deeper than it.
 * The rule that keeps that meaningful: a track is never more than one deeper than the track above it, and only a folder may have anything
 * deeper than itself right below it. */
int  arr_parent(const Song *s, int track);              /* the folder a track is inside, or -1 */
int  arr_subtree_end(const Song *s, int track);         /* the index just past the track and everything inside it */
int  arr_visible(const Song *s, int track);             /* 0 if a collapsed folder around it hides it */
/* A new folder above `at`, around that track (and what is inside it), which moves one level deeper. at == ntracks adds an empty one at the end.
 * Returns the folder's index, or -1. */
int  arr_new_folder(Song *s, int at);
/* Move the track (and what is inside it) one level deeper (delta +1: into the folder or sibling above, if that is allowed) or shallower
 * (-1: out of its folder, to just after it only if it is the last thing in it). Returns 1 if it changed. */
int  arr_shift_depth(Song *s, int track, int delta);
/* Take a folder away and leave what was in it where it is, one level shallower. Returns 1 if there was a folder. */
int  arr_ungroup_folder(Song *s, int folder);
/* The block of a track and what is inside it moved so that it starts at index `to` (a place in the list as it is now, before the track
 * there; ntracks is the end), at depth `depth`, the block's own depths shifting together. A move into itself does nothing. Returns the
 * index it starts at, or -1. */
int  arr_move_block(Song *s, int from, int to, int depth);
/* What a track dropped right after track `above` (-1: at the very top) should be deeper than: inside an open folder, beside anything else. */
int  arr_depth_below(const Song *s, int above);
/* Put depths right after loading or merging: never deeper than the rule allows. */
void arr_fix_depths(Song *s);

/* The track's channel (0-15), applied to every note and every channel message in it, as Cubase does. */
void arr_set_track_channel(Track *t, int channel);

/* Append a copy of every track of `src` (with its parts, notes and events) below dst's tracks. dst's tempo
 * map is kept; src's is ignored. If the two songs have different resolutions (ppqn) src's ticks are scaled so
 * the music keeps its timing. Returns the number of tracks added, or -1 on out-of-memory (dst is then as it was). */
int  arr_merge_song(Song *dst, const Song *src);

/* -- parts ---------------------------------------------------------------------------- */

/* A new empty part at [start, start + length). Returns its index in the track, or -1. */
int  arr_new_part(Track *t, int start, int length, const char *name);
/* Make an audio track's row empty from tick `from` to tick `to`: a region that runs across either edge is cut there (the part inside begins further into its file, as in a split), and a region
 * wholly inside goes. A looped region is not cut (it is only removed if it is wholly inside). What a "replace" take does to the audio under it. Returns how many regions were cut or removed (0: nothing was there). */
int  arr_clear_audio_range(Song *s, int track, int from, int to);
/* Remove the listed parts (any order, duplicates ignored). Returns how many were removed. */
int  arr_delete_parts(Song *s, const PartRef *refs, int n);
/* Move (or, with copy, duplicate) parts by `dtick` and `dtrack`. The group is clamped so that nothing
 * starts before tick 0 or lands on a track before the first; tracks beyond the last are created.
 * Moving removes the originals, so existing indices in those tracks are no longer valid: `out`
 * (n entries, may be NULL) receives where each part ended up. Returns how many were placed. */
int  arr_move_parts(Song *s, const PartRef *refs, int n, int dtick, int dtrack, int copy, PartRef *out);
/* Change each part's end by `dlength` ticks (the start stays), never below one tick. What the part held past its new
 * end is hidden, not lost: lengthen it again and it is back. A loop is kept only while it still repeats.
 * Returns how many parts changed length. */
int  arr_resize_parts(Song *s, const PartRef *refs, int n, int dlength);
/* Change each part's start by `dstart` ticks (positive: later, so shorter; negative: earlier, so longer) with the end and what
 * the part holds staying where they are in the song, so the notes move within the part. Clamped so that a part never starts
 * before tick 0 and is never shorter than a tick. What the part held before its new start is cut (a note across it is
 * shortened). A looped part keeps its loop: its start is the pattern's, so the pattern (loop_len) is that much shorter or longer too, and the repeats follow. Returns how many parts changed. */
int  arr_trim_parts(Song *s, const PartRef *refs, int n, int dstart);
/* The same, but lengthening repeats the part: what the part was becomes the pattern (loop_len), played again
 * until the new end. Dragging a looped part's end changes how many repeats there are. Shortening stops at the
 * pattern (a looped part's loop_len, else the part's own length); going shorter than that is what arr_resize_parts, the
 * lower handle, is for. Returns how many parts changed length. */
int  arr_loop_parts(Song *s, const PartRef *refs, int n, int dlength);
/* The seam of a looped part (where its pattern ends and the first repeat begins) moves by `dloop` ticks: the pattern is that much longer or shorter (never under a tick), and the part's
 * end stays where it is unless the seam would pass it, when the end goes on with it (a tick beyond) so that the part is still a loop. Parts that do not loop are left alone. Returns how many changed. */
int  arr_set_loop_len(Song *s, const PartRef *refs, int n, int dloop);
/* Turn loops into real notes and events (as part_flatten); parts that are not looped are left alone. Returns how
 * many were unlooped, or -1 on out-of-memory (some may have been). */
int  arr_unloop_parts(Song *s, const PartRef *refs, int n);
/* Mute (mode 1) or unmute (0) the parts; mode -1 toggles: if every listed part is muted they are all unmuted,
 * otherwise they are all muted. Returns how many parts changed. */
int  arr_mute_parts(Song *s, const PartRef *refs, int n, int mode);
/* `copies` consecutive copies after each part (each starts where the one before it ends). The
 * originals keep their indices. Returns how many parts were added. */
int  arr_repeat_parts(Song *s, const PartRef *refs, int n, int copies);
/* Cut every listed part that contains `tick` strictly inside it into two. Notes and events starting
 * before the cut stay in the left part, the rest go to the right one (a note held across keeps its
 * length). The right part is appended to the track, so no index moves. Returns how many were split. */
int  arr_split_parts(Song *s, const PartRef *refs, int n, int tick);
/* Join the listed parts, per track, into the earliest of each track; the others are removed.
 * Returns how many parts were absorbed (0 if no track had two or more listed). */
int  arr_glue_parts(Song *s, const PartRef *refs, int n);
/* Merge: copy the notes and events of part `src` into part `dst_part` of track `dst_track` as if the source stood `dtick` ticks from where it is (the source stays where it is). The target grows to
 * hold them, to the left too. With `replace` the target's own notes and events in the range the source covers are removed first. Both are made real (loops flattened). MIDI parts only, not the
 * same part; 1 if it was done. */
/* Crossfade audio regions that only touch (one ends where the next begins) among the listed ones, per track: the earlier region is let run on into its file for `us` microseconds (as far as the
 * file has material: `file_seconds(ud, name)` is its length, 0 if unknown) so the two overlap, and the overlap gets an equal-power fade out on the earlier and fade in on the later. Where the
 * file has nothing more, the pair gets short linear fades only (a dip, not a crossfade). Returns how many pairs were done. */
int  arr_crossfade_touching(Song *s, const PartRef *refs, int n, int us, double (*file_seconds)(void *ud, const char *name), void *ud);
int  arr_merge_part(Song *s, PartRef src, int dst_track, int dst_part, int dtick, int replace);
/* The part of track `track` that a part from `src` dropped `dtick` ticks along would be merged into: the one holding the middle of where it lands (not `src` itself), or -1 for none. */
int  arr_merge_target(const Song *s, PartRef src, int track, int dtick);

/* -- clipboard ------------------------------------------------------------------------ */

/* The volume and pan points under an audio region, which travel with it (move, copy, duplicate, cut and paste); `p[k]` is lane k's points, ticks as they were. */
typedef struct { AutoPoint *p[AUTO_PARAMS]; int n[AUTO_PARAMS]; } AutoSlice;
typedef struct { int track; Part part; AutoSlice autom; } ClipItem;      /* part.start is as copied; track is the source track; autom: its automation (audio regions only) */
typedef struct { ClipItem *items; int n; int min_track, min_start; } Clip;

void clip_free(Clip *c);
/* Copy parts into the clipboard (replacing what it held). 1 on success. */
int  clip_copy(Clip *c, const Song *s, const PartRef *refs, int n);
/* Paste so that the earliest part starts at `tick` and the first track's parts go to `track`, others
 * keeping their relative track and time offsets. Tracks are created as needed. Returns how many
 * parts were pasted; `out` (c->n entries, may be NULL) receives where. */
int  clip_paste(const Clip *c, Song *s, int tick, int track, PartRef *out);

#endif
