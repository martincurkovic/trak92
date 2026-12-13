"""A flat view of the song for the List Edit window.

Rows are rebuilt from the song on demand rather than cached, because undo
replaces the whole song object. Everything here is pure: no pygame, no
panel state, so it can be tested directly.
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import List, Optional

from .model import Song

NOTE_NAMES = ("C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B")

KINDS = {
    0x80: "Off",
    0x90: "On",
    0xA0: "After",
    0xB0: "CC",
    0xC0: "Prog",
    0xD0: "ChAt",
    0xE0: "Bend",
}


def note_name(pitch: int) -> str:
    return "%s%d" % (NOTE_NAMES[pitch % 12], pitch // 12 - 1)


@dataclass
class Row:
    """Where a row came from. Indices, not references: undo replaces the song."""

    track: int
    part: int
    kind: str  # "note" or "event"
    index: int
    tick: int


def build_rows(song: Song) -> List[Row]:
    rows: List[Row] = []
    for track_index, track in enumerate(song.tracks):
        for part_index, part in enumerate(track.parts):
            for index, note in enumerate(part.notes):
                rows.append(Row(track_index, part_index, "note", index,
                                part.start + note.tick))
            for index, event in enumerate(part.events):
                rows.append(Row(track_index, part_index, "event", index,
                                part.start + event.tick))
    rows.sort(key=lambda row: (row.tick, row.track))
    return rows


def resolve(song: Song, row: Row):
    try:
        part = song.tracks[row.track].parts[row.part]
        if row.kind == "note":
            return part.notes[row.index]
        return part.events[row.index]
    except (IndexError, AttributeError):
        return None


def position_text(song: Song, tick: int) -> str:
    ppqn = song.ppqn
    bar, rest = divmod(max(0, int(tick)), ppqn * 4)
    beat, sub = divmod(rest, ppqn)
    return "%d.%d.%d" % (bar + 1, beat + 1, sub)


def kind_text(song: Song, row: Row) -> str:
    if row.kind == "note":
        return "Note"
    item = resolve(song, row)
    if item is None:
        return "?"
    status = item.message[0]
    high = status & 0xF0
    if high == 0xB0 and len(item.message) > 1:
        return "CC %d" % item.message[1]
    return KINDS.get(high, "?")


def describe(song: Song, row: Row):
    """Seven display strings: pos, track, kind, channel, data1, data2, length."""
    item = resolve(song, row)
    if item is None:
        return ("?", "", "", "", "", "", "")
    if row.kind == "note":
        return (position_text(song, row.tick), str(row.track + 1), "Note",
                str(item.channel + 1), note_name(item.pitch), str(item.velocity),
                str(item.length))
    status = item.message[0]
    data = item.message[1:]
    return (position_text(song, row.tick), str(row.track + 1), kind_text(song, row),
            str((status & 0x0F) + 1),
            str(data[0]) if len(data) > 0 else "",
            str(data[1]) if len(data) > 1 else "",
            "")


def apply_value(song: Song, row: Row, field: str, value: int) -> bool:
    item = resolve(song, row)
    if item is None:
        return False
    if row.kind == "note":
        if field == "channel":
            # The column shows 1..16, the model stores 0..15.
            item.channel = max(0, min(15, value - 1))
        elif field == "data1":
            item.pitch = max(0, min(127, value))
        elif field == "data2":
            item.velocity = max(1, min(127, value))
        elif field == "length":
            item.length = max(1, value)
        else:
            return False
        return True

    message = list(item.message)
    if field == "channel":
        message[0] = (message[0] & 0xF0) | max(0, min(15, value - 1))
    elif field == "data1" and len(message) > 1:
        message[1] = max(0, min(127, value))
    elif field == "data2" and len(message) > 2:
        message[2] = max(0, min(127, value))
    else:
        return False
    item.message = tuple(message)
    return True


def nudge(song: Song, row: Row, ticks: int) -> bool:
    item = resolve(song, row)
    if item is None:
        return False
    item.tick = max(0, item.tick + ticks)
    return True


def delete_row(song: Song, row: Row) -> bool:
    try:
        part = song.tracks[row.track].parts[row.part]
    except (IndexError, AttributeError):
        return False
    if row.kind == "note":
        if 0 <= row.index < len(part.notes):
            del part.notes[row.index]
            return True
    else:
        if 0 <= row.index < len(part.events):
            del part.events[row.index]
            return True
    return False
