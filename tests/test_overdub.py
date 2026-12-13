from seqcore import overdub
from seqcore.model import Event, Note, Part, Track


def _track(notes=None, events=None, start=0, length=3840):
    return Track(name="t", parts=[Part(start, length, "P",
                                       events=events or [], notes=notes or [])])


def test_take_length_uses_the_last_note_or_event_end():
    assert overdub.take_length([Note(0, 480, 60)], []) == 480
    assert overdub.take_length([], [Event(200, (0xB0, 7, 1))]) == 201
    assert overdub.take_length([], []) == 1


def test_containing_part_prefers_the_innermost():
    track = Track(parts=[Part(0, 4000, "outer"), Part(1000, 500, "inner")])
    assert overdub.containing_part(track, 1200).name == "inner"
    assert overdub.containing_part(track, 200).name == "outer"
    assert overdub.containing_part(track, 5000) is None


def test_new_mode_keeps_the_take_intact():
    track = _track()
    part = overdub.apply(track, 960, [Note(0, 240, 60)], [], overdub.NEW, 1200)
    assert part.start == 960
    assert part.notes == [Note(0, 240, 60)]


def test_merge_offsets_notes_into_the_part():
    track = _track(notes=[Note(0, 120, 60)])
    part = overdub.apply(track, 1920, [Note(0, 240, 64)], [], overdub.MERGE, 2200)
    assert [note.tick for note in part.notes] == [0, 1920]
    assert part.length == 3840


def test_merge_extends_a_part_that_is_too_short():
    track = _track(length=1000)
    part = overdub.apply(track, 900, [Note(0, 480, 64)], [], overdub.MERGE, 1400)
    assert part.length == 1380


def test_merge_creates_a_part_when_nothing_covers_the_start():
    track = _track(length=480)
    part = overdub.apply(track, 1920, [Note(0, 240, 60)], [], overdub.MERGE, 2200)
    assert len(track.parts) == 2
    assert part.start == 1920


def test_silent_merge_over_empty_space_leaves_no_part():
    track = Track(parts=[])
    assert overdub.apply(track, 0, [], [], overdub.MERGE, 960) is None
    assert track.parts == []


def test_replace_removes_only_notes_starting_inside_the_range():
    track = _track(notes=[Note(0, 120, 60), Note(480, 120, 62), Note(1440, 120, 64)])
    part = overdub.apply(track, 400, [], [], overdub.REPLACE, 1400)
    assert [note.pitch for note in part.notes] == [60, 64]


def test_replace_leaves_controllers_alone():
    track = _track(events=[Event(500, (0xB0, 7, 90))])
    part = overdub.apply(track, 400, [], [], overdub.REPLACE, 1400)
    assert part.events == [Event(500, (0xB0, 7, 90))]


def test_replace_adds_the_take_after_erasing():
    track = _track(notes=[Note(480, 120, 62)])
    part = overdub.apply(track, 400, [Note(0, 240, 67)], [], overdub.REPLACE, 1000)
    assert [note.pitch for note in part.notes] == [67]
    assert part.notes[0].tick == 400
