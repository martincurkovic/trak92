from seqcore.history import History
from seqcore.model import Note, Part, Song, Track


def _song(pitch=60):
    song = Song()
    song.tracks = [Track(name="t", parts=[Part(0, 480, "p", notes=[Note(0, 240, pitch)])])]
    return song


def test_undo_and_redo_restore_state():
    song = _song()
    history = History()

    history.push(song)
    song.tracks[0].parts[0].notes[0].pitch = 72

    restored = history.undo(song)
    assert restored is not None
    assert restored.tracks[0].parts[0].notes[0].pitch == 60

    again = history.redo(restored)
    assert again is not None
    assert again.tracks[0].parts[0].notes[0].pitch == 72


def test_undo_on_empty_stack_is_a_no_op():
    assert History().undo(_song()) is None
    assert History().redo(_song()) is None


def test_push_clears_redo_and_keeps_the_limit():
    history = History(limit=2)
    song = _song()
    for pitch in (61, 62, 63):
        history.push(song)
        song.tracks[0].parts[0].notes[0].pitch = pitch

    assert len(history._past) == 2

    history.undo(song)
    assert history.can_redo
    history.push(song)
    assert not history.can_redo
