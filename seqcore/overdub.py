"""Where a recorded take goes.

The user picks the mode; this module owns what each mode actually means. Pure,
so the rules can be tested without a transport or a window.

    new      always a fresh part, leaving everything else alone
    merge    add the take to the part under the playhead (overdub)
    replace  remove notes starting inside the recorded range, then add the take
"""

from __future__ import annotations

from typing import List, Optional

from .model import Event, Note, Part, Track

NEW = "new"
MERGE = "merge"
REPLACE = "replace"

MODES = (NEW, MERGE, REPLACE)

LABELS = {
    NEW: "Record: New Part",
    MERGE: "Record: Overdub",
    REPLACE: "Record: Replace",
}

SHORT = {NEW: "NEW", MERGE: "OVERDUB", REPLACE: "REPLACE"}


def take_length(notes: List[Note], events: List[Event]) -> int:
    end = 0
    for note in notes:
        end = max(end, note.end)
    for event in events:
        end = max(end, event.tick + 1)
    return max(1, end)


def containing_part(track: Track, tick: int) -> Optional[Part]:
    """The innermost part covering `tick`, so nested parts record into the right one."""
    best = None
    for part in track.parts:
        if part.start <= tick < part.end:
            if best is None or part.start > best.start:
                best = part
    return best


def apply(track: Track, start_tick: int, notes: List[Note], events: List[Event],
          mode: str = MERGE, end_tick: Optional[int] = None,
          name: str = "Rec") -> Optional[Part]:
    """Place a take on `track`. Returns the part it went into, if any."""
    length = take_length(notes, events)
    if end_tick is None:
        end_tick = start_tick + length
    end_tick = max(end_tick, start_tick + 1)

    if mode == NEW:
        part = Part(start=start_tick, length=length, name=name,
                    notes=list(notes), events=list(events))
        track.parts.append(part)
        return part

    part = containing_part(track, start_tick)
    if part is None:
        # A silent take over empty space should not leave an empty part behind.
        if not notes and not events:
            return None
        part = Part(start=start_tick, length=length, name=name)
        track.parts.append(part)

    offset = start_tick - part.start

    if mode == REPLACE:
        part.notes = [
            note for note in part.notes
            if not (start_tick <= part.start + note.tick < end_tick)
        ]

    for note in notes:
        part.notes.append(Note(note.tick + offset, note.length, note.pitch,
                               note.velocity, note.channel))
    for event in events:
        part.events.append(Event(event.tick + offset, event.message))

    part.length = max(part.length, offset + length)
    return part
