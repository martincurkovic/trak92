"""Turning a burst of timestamped MIDI into notes and events.

Pure, so it can be tested without a port, a clock or a window. The caller does
the timestamp arithmetic; this only pairs note-ons with note-offs.
"""

from __future__ import annotations

from typing import Dict, Iterable, List, Tuple

from .model import Event, Note

Message = Tuple[int, ...]


def build(messages: Iterable[Tuple[int, Message]], start_tick: int):
    """`messages` are (absolute tick, bytes) in arrival order.

    Returns (notes, events) with ticks relative to `start_tick`.
    """
    items = list(messages)
    if not items:
        return [], []

    notes: List[Note] = []
    events: List[Event] = []
    held: Dict[Tuple[int, int], Tuple[int, int]] = {}
    last_tick = start_tick

    def close(channel: int, pitch: int, when: int) -> None:
        started = held.pop((channel, pitch), None)
        if started is not None:
            notes.append(Note(started[0] - start_tick, max(1, when - started[0]),
                              pitch, started[1], channel))

    for tick, message in items:
        if not message:
            continue
        last_tick = tick
        status = message[0]
        high = status & 0xF0
        channel = status & 0x0F

        if high == 0x90 and len(message) >= 3 and message[2] > 0:
            close(channel, message[1], tick)  # retrigger of a held note
            held[(channel, message[1])] = (tick, message[2])
        elif high == 0x80 or (high == 0x90 and len(message) >= 3 and message[2] == 0):
            close(channel, message[1], tick)
        elif len(message) >= 2:
            events.append(Event(max(0, tick - start_tick), tuple(message)))

    # Anything still held when the transport stops ends there.
    for channel, pitch in list(held):
        close(channel, pitch, last_tick)

    return notes, events
