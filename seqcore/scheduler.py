"""Turning a song into timed messages, and getting them out on time.

This is the part that has to be right. Two rules:

* Never schedule from the UI thread. One dispatcher thread, monotonic clock.
* Do not trust `sleep()` to land you on time. Sleep to just before the target,
  then spin the last millisecond. That is the difference between "about right"
  and "tight" in an interpreted language, and it costs ~1% CPU at usable
  event rates.
"""

from __future__ import annotations

import threading
import time
from typing import Callable, List, Optional, Tuple

from .model import Message, Song

# Send a message this long before it is due, absorbing sleep overshoot.
EARLY = 0.0003
# Stop sleeping this far from the target and spin the rest of the way.
SPIN = 0.0008

Sink = Callable[[Message], None]


def build_schedule(song: Song, start_tick: int = 0) -> List[Tuple[float, Message]]:
    """Return (seconds relative to start_tick, message), sorted by time."""
    tempo_map = song.tempo_map
    origin = tempo_map.seconds_at(start_tick)
    schedule = [
        (tempo_map.seconds_at(tick) - origin, message)
        for tick, message in song.events_absolute()
        if tick >= start_tick
    ]
    schedule.sort(key=lambda item: item[0])
    return schedule


class Dispatcher:
    """Runs a schedule on its own thread and hands messages to `sink`."""

    def __init__(self, sink: Sink, clock: Callable[[], float] = time.perf_counter):
        self._sink = sink
        self._clock = clock
        self._thread = None  # type: threading.Thread | None
        self._stop = threading.Event()

    @property
    def running(self) -> bool:
        return self._thread is not None and self._thread.is_alive()

    def start(self, schedule: List[Tuple[float, Message]], origin: Optional[float] = None) -> None:
        if self.running:
            raise RuntimeError("dispatcher already running")
        self._stop.clear()
        started = self._clock() if origin is None else origin
        self._thread = threading.Thread(
            target=self._run, args=(schedule, started), name="midi-dispatch", daemon=True
        )
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()

    def join(self, timeout: Optional[float] = None) -> None:
        if self._thread is not None:
            self._thread.join(timeout)

    def _run(self, schedule: List[Tuple[float, Message]], origin: float) -> None:
        sink = self._sink
        clock = self._clock
        stop = self._stop
        index = 0
        count = len(schedule)
        while index < count and not stop.is_set():
            due = origin + schedule[index][0]
            now = clock()
            if now >= due - EARLY:
                sink(schedule[index][1])
                index += 1
                continue
            wait = due - now - EARLY - SPIN
            if wait > 0:
                stop.wait(wait)
            else:
                while clock() < due - EARLY and not stop.is_set():
                    pass
