from seqcore import eventlist
from seqcore.model import Event, Note, Part, Song, Track


def _song():
    song = Song(ppqn=480)
    first = Part(0, 1920, "a",
                 notes=[Note(960, 240, 60, 100, 0)],
                 events=[Event(480, (0xB0, 7, 100))])
    second = Part(1920, 1920, "b", notes=[Note(120, 240, 64, 90, 1)])
    song.tracks = [Track(name="A", parts=[first]), Track(name="B", parts=[second])]
    return song


def test_rows_are_ordered_by_absolute_tick():
    rows = eventlist.build_rows(_song())
    assert [row.tick for row in rows] == [480, 960, 2040]
    assert [row.track for row in rows] == [0, 0, 1]


def test_position_text_is_bar_beat_tick():
    song = _song()
    assert eventlist.position_text(song, 0) == "1.1.0"
    assert eventlist.position_text(song, 2040) == "2.1.120"


def test_describe_notes_and_controllers():
    song = _song()
    rows = eventlist.build_rows(song)
    cc_row, note_row = rows[0], rows[1]

    assert eventlist.describe(song, note_row)[2] == "Note"
    assert eventlist.describe(song, note_row)[3] == "1"
    assert eventlist.describe(song, note_row)[4] == "C4"
    assert eventlist.describe(song, note_row)[5] == "100"

    assert eventlist.describe(song, cc_row)[2] == "CC 7"
    assert eventlist.describe(song, cc_row)[4] == "7"


def test_apply_value_clamps_notes():
    song = _song()
    note_row = eventlist.build_rows(song)[1]

    assert eventlist.apply_value(song, note_row, "data1", 200)
    assert song.tracks[0].parts[0].notes[0].pitch == 127

    assert eventlist.apply_value(song, note_row, "channel", 10)
    assert song.tracks[0].parts[0].notes[0].channel == 9

    assert eventlist.apply_value(song, note_row, "length", 0)
    assert song.tracks[0].parts[0].notes[0].length == 1

    assert eventlist.apply_value(song, note_row, "data2", 0)
    assert song.tracks[0].parts[0].notes[0].velocity == 1


def test_apply_value_rewrites_controller_bytes():
    song = _song()
    cc_row = eventlist.build_rows(song)[0]

    assert eventlist.apply_value(song, cc_row, "data1", 74)
    assert song.tracks[0].parts[0].events[0].message == (0xB0, 74, 100)

    assert eventlist.apply_value(song, cc_row, "channel", 3)
    assert song.tracks[0].parts[0].events[0].message[0] == 0xB2


def test_apply_value_rejects_read_only_fields():
    song = _song()
    note_row = eventlist.build_rows(song)[1]
    assert eventlist.apply_value(song, note_row, "kind", 1) is False


def test_nudge_and_delete():
    song = _song()
    rows = eventlist.build_rows(song)

    assert eventlist.nudge(song, rows[0], -480) is True
    assert song.tracks[0].parts[0].events[0].tick == 0

    assert eventlist.delete_row(song, rows[1]) is True
    assert song.tracks[0].parts[0].notes == []


def test_note_name_uses_scientific_pitch():
    assert eventlist.note_name(60) == "C4"
    assert eventlist.note_name(69) == "A4"
    assert eventlist.note_name(0) == "C-1"
