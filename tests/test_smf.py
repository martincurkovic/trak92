from seqcore import smf
from seqcore.model import Event, Note, Part, Song, Tempo, Track


def _song():
    song = Song(ppqn=480, tempos=[Tempo(0, 90.0)])
    part = Part(start=0, length=1920, name="Lead", notes=[
        Note(0, 480, 60, 100, 0),
        Note(960, 480, 67, 90, 0),
    ], events=[Event(1920, (0xB0, 7, 100))])
    song.tracks = [Track(name="Lead", parts=[part])]
    return song


def test_vlq_roundtrip():
    for value in (0, 1, 127, 128, 300, 8192, 0x0FFFFFFF):
        encoded = smf._write_vlq(value)
        assert smf._read_vlq(encoded, 0) == (value, len(encoded))


def test_roundtrip_keeps_notes_events_tempo_and_name():
    again = smf.read(smf.write(_song()))
    part = again.tracks[0].parts[0]

    assert again.ppqn == 480
    assert abs(again.tempos[0].bpm - 90.0) < 0.01
    assert again.tracks[0].name == "Lead"

    assert [(n.tick, n.length, n.pitch, n.velocity) for n in part.notes] == [
        (0, 480, 60, 100), (960, 480, 67, 90)]
    assert [(e.tick, e.message) for e in part.events] == [(1920, (0xB0, 7, 100))]


def test_part_offset_survives_roundtrip():
    song = _song()
    song.tracks[0].parts[0].start = 1920
    again = smf.read(smf.write(song))
    assert [n.tick for n in again.tracks[0].parts[0].notes] == [1920, 2880]


def test_note_off_without_note_on_is_kept_as_event():
    from seqcore import smf as smf_module

    body = b"\x00\x80\x3c\x40" + b"\x00\xff\x2f\x00"
    data = (b"MThd" + (6).to_bytes(4, "big") + (0).to_bytes(2, "big")
            + (1).to_bytes(2, "big") + (480).to_bytes(2, "big")
            + b"MTrk" + len(body).to_bytes(4, "big") + body)
    song = smf_module.read(data)
    part = song.tracks[0].parts[0]
    assert part.notes == []
    assert part.events[0].message == (0x80, 0x3C, 0x40)
