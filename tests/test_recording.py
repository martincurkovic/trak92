from seqcore import recording
from seqcore.model import Note


def test_a_simple_note_pair():
    notes, events = recording.build(
        [(0, (0x90, 60, 100)), (480, (0x80, 60, 0))], 0)
    assert notes == [Note(0, 480, 60, 100, 0)]
    assert events == []


def test_ticks_are_relative_to_the_start_tick():
    notes, _ = recording.build(
        [(1920, (0x90, 60, 100)), (2400, (0x80, 60, 0))], 1920)
    assert notes[0].tick == 0
    assert notes[0].length == 480


def test_note_on_with_zero_velocity_closes_the_note():
    notes, _ = recording.build(
        [(0, (0x90, 60, 100)), (240, (0x90, 60, 0))], 0)
    assert notes[0].length == 240


def test_retrigger_closes_the_previous_note():
    notes, _ = recording.build([
        (0, (0x90, 60, 100)),
        (120, (0x90, 60, 90)),
        (360, (0x80, 60, 0)),
    ], 0)
    assert [(n.tick, n.length, n.velocity) for n in notes] == [
        (0, 120, 100), (120, 240, 90)]


def test_a_note_still_held_at_the_end_is_closed_at_the_last_tick():
    notes, _ = recording.build([(0, (0x90, 60, 100))], 0)
    assert notes[0].length == 1


def test_controllers_become_events():
    notes, events = recording.build(
        [(100, (0xB0, 7, 90)), (200, (0xB0, 7, 100))], 0)
    assert notes == []
    assert [event.tick for event in events] == [100, 200]
    assert events[0].message == (0xB0, 7, 90)


def test_notes_and_controllers_interleaved():
    notes, events = recording.build([
        (0, (0x90, 60, 100)),
        (50, (0xB0, 64, 127)),
        (400, (0x80, 60, 0)),
    ], 0)
    assert len(notes) == 1
    assert len(events) == 1


def test_unmatched_note_off_is_ignored():
    notes, events = recording.build([(10, (0x80, 60, 0))], 0)
    assert notes == []
    assert events == []


def test_empty_input():
    assert recording.build([], 0) == ([], [])
