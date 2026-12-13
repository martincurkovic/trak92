from seqcore import editing
from seqcore.model import Note, Part


def _part():
    return Part(0, 3840, "p", notes=[
        Note(100, 200, 60, 100, 0),
        Note(1000, 200, 64, 100, 0),
    ])


def test_snap_rounds_to_nearest_grid_line():
    assert editing.snap(0) == 0
    assert editing.snap(59) == 0
    assert editing.snap(61) == 120
    assert editing.snap(180) == 240


def test_note_at_uses_a_half_open_window():
    part = _part()
    assert editing.note_at(part, 150, 60) is part.notes[0]
    assert editing.note_at(part, 300, 60) is None       # exactly at the end
    assert editing.note_at(part, 150, 61) is None


def test_insert_clamps_and_remove_is_identity_based():
    part = _part()
    note = editing.insert_note(part, -50, 200, 60)
    assert note.tick == 0
    assert note.pitch == 127
    assert editing.remove_note(part, note) is True
    assert editing.remove_note(part, note) is False

    # A structurally identical note is not the same note.
    clone = Note(0, 240, 60, 100, 0)
    part.notes.append(clone)
    assert editing.remove_note(part, Note(0, 240, 60, 100, 0)) is False


def test_transpose_clamps_at_the_edges():
    part = _part()
    editing.transpose(part, 100)
    assert [n.pitch for n in part.notes] == [127, 127]
    editing.transpose(part, -100)
    assert [n.pitch for n in part.notes] == [27, 27]


def test_quantize_snaps_starts():
    part = _part()
    assert editing.quantize(part) == 2
    assert [n.tick for n in part.notes] == [120, 960]


def test_nudge_does_not_go_negative():
    part = _part()
    editing.nudge(part, -240, [part.notes[0]])
    assert part.notes[0].tick == 0
