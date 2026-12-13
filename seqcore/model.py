"""Song model.

Everything here is measured in ticks. Wall-clock time appears only in
TempoMap, and that is the only place it is allowed to appear.

Notes are first class, because notes are what a piano roll edits. Controllers,
pitch bend and everything else live in `Event` as raw bytes.
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Iterable, List, Optional, Tuple

DEFAULT_PPQN = 480
DEFAULT_BPM = 120.0

Message = Tuple[int, ...]


@dataclass
class Event:
    """A raw MIDI message at a tick offset relative to its Part."""

    tick: int
    message: Message


@dataclass
class Note:
    """A note at a tick offset relative to its Part."""

    tick: int
    length: int
    pitch: int
    velocity: int = 100
    channel: int = 0

    @property
    def end(self) -> int:
        return self.tick + self.length


@dataclass
class Part:
    """A block on the arrange page."""

    start: int
    length: int
    name: str = ""
    events: List[Event] = field(default_factory=list)
    notes: List[Note] = field(default_factory=list)

    @property
    def end(self) -> int:
        return self.start + self.length

    def messages(self) -> List[Tuple[int, Message]]:
        """Everything this part plays, as (tick, bytes), offs before ons.

        The ordering matters: a note ending where the next one starts must send
        its note-off first, or the new note never sounds.
        """
        items = []
        for event in self.events:
            items.append((event.tick, 1, event.message))
        for note in self.notes:
            items.append((note.tick, 2, (0x90 | note.channel, note.pitch, note.velocity)))
            items.append((note.end, 0, (0x80 | note.channel, note.pitch, 0)))
        items.sort(key=lambda item: (item[0], item[1]))
        return [(tick, message) for tick, _, message in items]


@dataclass
class Track:
    name: str = ""
    channel: int = 0
    mute: bool = False
    parts: List[Part] = field(default_factory=list)


@dataclass
class Tempo:
    tick: int
    bpm: float = DEFAULT_BPM


class TempoMap:
    """Converts between ticks and seconds, honouring tempo changes."""

    def __init__(self, ppqn: int = DEFAULT_PPQN, tempos: Optional[Iterable[Tempo]] = None):
        self.ppqn = ppqn
        self.tempos = sorted(list(tempos) if tempos else [Tempo(0)], key=lambda t: t.tick)
        if self.tempos[0].tick != 0:
            self.tempos.insert(0, Tempo(0, DEFAULT_BPM))

    def seconds_per_tick(self, bpm: float) -> float:
        return 60.0 / (bpm * self.ppqn)

    def seconds_at(self, tick: float) -> float:
        """Seconds from the start of the song to `tick`."""
        seconds = 0.0
        remaining = tick
        for i, tempo in enumerate(self.tempos):
            if remaining <= 0:
                break
            next_tick = self.tempos[i + 1].tick if i + 1 < len(self.tempos) else None
            span = remaining if next_tick is None else min(remaining, next_tick - tempo.tick)
            if span <= 0:
                continue
            seconds += span * self.seconds_per_tick(tempo.bpm)
            remaining -= span
        return seconds

    def tick_at(self, seconds: float) -> float:
        """Inverse of seconds_at. Returns a float tick position."""
        elapsed = 0.0
        for i, tempo in enumerate(self.tempos):
            rate = self.seconds_per_tick(tempo.bpm)
            next_tick = self.tempos[i + 1].tick if i + 1 < len(self.tempos) else None
            if next_tick is None:
                return tempo.tick + (seconds - elapsed) / rate
            span_seconds = (next_tick - tempo.tick) * rate
            if seconds < elapsed + span_seconds:
                return tempo.tick + (seconds - elapsed) / rate
            elapsed += span_seconds
        return 0.0


@dataclass
class Song:
    ppqn: int = DEFAULT_PPQN
    tracks: List[Track] = field(default_factory=list)
    tempos: List[Tempo] = field(default_factory=lambda: [Tempo(0)])

    @property
    def tempo_map(self) -> TempoMap:
        return TempoMap(self.ppqn, self.tempos)

    @property
    def length_ticks(self) -> int:
        end = 0
        for track in self.tracks:
            for part in track.parts:
                end = max(end, part.end)
        return end

    def events_absolute(self) -> List[Tuple[int, Message]]:
        """Every playable message, in absolute ticks, sorted by time."""
        out: List[Tuple[int, Message]] = []
        for track in self.tracks:
            if track.mute:
                continue
            for part in track.parts:
                for tick, message in part.messages():
                    out.append((part.start + tick, message))
        out.sort(key=lambda item: item[0])
        return out
