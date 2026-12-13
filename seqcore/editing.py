"""Note-level operations on a Part.

These mutate in place. The caller is expected to snapshot the song first (see
`history.History`) so that undo is a copy, not a command log.
"""

from __future__ import annotations

from typing import Iterable, List, Optional

from .model import Note, Part

GRID = 120  # ticks: a sixteenth at 480 ppqn


def clamp_pitch(pitch: int) -> int:
    return max(0, min(127, pitch))


def snap(tick: int, grid: int = GRID) -> int:
    return int(round(tick / grid)) * grid


def note_at(part: Part, tick: int, pitch: int) -> Optional[Note]:
    """The note covering this tick and pitch, latest-starting wins."""
    found = None
    for note in part.notes:
        if note.pitch == pitch and note.tick <= tick < note.end:
            if found is None or note.tick > found.tick:
                found = note
    return found


def insert_note(part: Part, tick: int, pitch: int, length: int = GRID,
                velocity: int = 100, channel: int = 0) -> Note:
    note = Note(max(0, tick), max(1, length), clamp_pitch(pitch), velocity, channel)
    part.notes.append(note)
    return note


def remove_note(part: Part, note: Note) -> bool:
    for index, candidate in enumerate(part.notes):
        if candidate is note:
            del part.notes[index]
            return True
    return False


def _targets(part: Part, notes: Optional[Iterable[Note]]) -> List[Note]:
    return list(part.notes) if notes is None else list(notes)


def transpose(part: Part, semitones: int, notes: Optional[Iterable[Note]] = None) -> int:
    changed = 0
    for note in _targets(part, notes):
        new_pitch = clamp_pitch(note.pitch + semitones)
        if new_pitch != note.pitch:
            note.pitch = new_pitch
            changed += 1
    return changed


def nudge(part: Part, ticks: int, notes: Optional[Iterable[Note]] = None) -> int:
    changed = 0
    for note in _targets(part, notes):
        new_tick = max(0, note.tick + ticks)
        if new_tick != note.tick:
            note.tick = new_tick
            changed += 1
    return changed


def quantize(part: Part, grid: int = GRID, lengths: bool = False) -> int:
    changed = 0
    for note in part.notes:
        tick = snap(note.tick, grid)
        if tick != note.tick:
            note.tick = tick
            changed += 1
        if lengths:
            length = max(grid, snap(note.length, grid))
            if length != note.length:
                note.length = length
                changed += 1
    return changed


def sort_notes(part: Part) -> None:
    part.notes.sort(key=lambda note: (note.tick, note.pitch))
