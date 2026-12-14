/* A flat view of the song for List Edit.
 *
 * Rows are rebuilt from the song on demand rather than cached, because undo
 * replaces the whole song. A Row says where it came from by index, never by
 * pointer, for the same reason. Pure: no UI, so it is tested directly. */
#ifndef CORE_EVENTLIST_H
#define CORE_EVENTLIST_H

#include "model.h"

enum { ROW_NOTE, ROW_EVENT };
typedef struct { int track, part, kind, index, tick; } Row;

enum { FIELD_CHANNEL, FIELD_DATA1, FIELD_DATA2, FIELD_LENGTH, FIELD_NONE };

#define DESCRIBE_COLUMNS 7
#define DESCRIBE_WIDTH 16

/* The kinds of row, for hiding some (List Edit's display filter). */
enum { LIST_NOTES = 1, LIST_CONTROLLERS = 2, LIST_BEND = 4, LIST_PRESSURE = 8, LIST_PROGRAM = 16, LIST_OTHER = 32, LIST_ALL_KINDS = 63 };
/* Which kind a row is (one LIST_ bit; 0 if the row points at nothing). Pressure covers channel and polyphonic pressure. */
int  eventlist_class(const Song *song, const Row *row);

/* Every note and event, ordered by absolute tick then track. Caller frees *out. */
int  eventlist_build(const Song *song, Row **out, int *n);
/* The same without the kinds in `hidden` (a set of LIST_ bits). */
int  eventlist_build_filtered(const Song *song, int hidden, Row **out, int *n);
/* Add an event of `kind` (LIST_CONTROLLERS: controller 1 at 0; LIST_BEND: centre; LIST_PRESSURE: channel pressure 0; LIST_PROGRAM:
 * program 0) to a part at the absolute tick, on the track's channel (the tick is held inside the part's start). Returns the new
 * event's index in the part, or -1. */
int  eventlist_insert(Song *song, int track, int part, int tick, int kind);
/* NULL if the row no longer points at anything (after an undo, say). */
const Note  *eventlist_note(const Song *song, const Row *row);
const Event *eventlist_event(const Song *song, const Row *row);

void eventlist_note_name(int pitch, char *out, int size);                 /* "C4" */
void eventlist_position_text(const Song *song, int tick, char *out, int size);   /* bar.beat.tick */
/* Seven display strings: pos, track, kind, channel, data1, data2, length. */
void eventlist_describe(const Song *song, const Row *row, char out[DESCRIBE_COLUMNS][DESCRIBE_WIDTH]);

/* Set a field, clamped to what the model allows. 0 if the row is gone or the
 * field does not apply. Note channel is shown 1..16 and stored 0..15. */
int  eventlist_apply_value(Song *song, const Row *row, int field, int value);
int  eventlist_nudge(Song *song, const Row *row, int ticks);
int  eventlist_delete(Song *song, const Row *row);

#endif
