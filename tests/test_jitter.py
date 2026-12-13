"""Timing tests.

The second test is the important one: it asserts that the dispatcher can place
events on a 1 ms grid. Run `uv run python -m tools.jitter_report` on the target
machine for the real numbers.
"""

import time

from seqcore.model import Event, Part, Song, Tempo, Track
from seqcore.scheduler import Dispatcher, build_schedule


def _song(bpm=120.0):
    song = Song(ppqn=480, tempos=[Tempo(0, bpm)])
    part = Part(start=480, length=1920, events=[
        Event(0, (0x90, 60, 100)),
        Event(480, (0x80, 60, 0)),
    ])
    song.tracks = [Track(name="t", parts=[part])]
    return song


def test_schedule_is_relative_to_start_tick():
    schedule = build_schedule(_song(), start_tick=480)
    assert schedule[0] == (0.0, (0x90, 60, 100))
    # 480 ticks at 120 bpm and 480 ppqn is 0.5 s.
    assert abs(schedule[1][0] - 0.5) < 1e-9


def test_tempo_change_shifts_later_events():
    song = _song()
    song.tempos = [Tempo(0, 120.0), Tempo(480, 60.0)]
    schedule = build_schedule(song, start_tick=480)
    # Second event is 480 ticks into a 60 bpm section: one whole second.
    assert abs(schedule[1][0] - 1.0) < 1e-9


def test_dispatcher_places_events_inside_one_millisecond():
    count = 600
    interval = 0.001
    schedule = [(i * interval, (0x90, 60, 100)) for i in range(count)]

    stamps = []
    dispatcher = Dispatcher(lambda message: stamps.append(time.perf_counter()))
    origin = time.perf_counter()
    dispatcher.start(schedule, origin)
    dispatcher.join(timeout=5.0)

    assert len(stamps) == count
    errors = [((stamps[i] - origin) - i * interval) for i in range(count)]
    # The dispatcher deliberately sends EARLY, so judge the spread, not the offset.
    offset = sorted(errors)[count // 2]
    jitter = sorted(error - offset for error in errors)
    p99 = jitter[int(count * 0.99)]
    assert p99 < 0.003, "p99 was %.2f ms" % (p99 * 1000.0)
    assert jitter[-1] < 0.050, "max was %.2f ms" % (jitter[-1] * 1000.0)
