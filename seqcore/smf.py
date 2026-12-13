"""Standard MIDI File reading and writing (formats 0 and 1).

Deliberately small: channel messages and tempo/name meta events. SysEx, SMPTE
time division and format 2 are rejected or skipped rather than guessed at.

Reading pairs note-on/note-off into `Note` objects, because that is what the
editor works on. A note-off with no matching note-on is kept as a raw event
rather than silently dropped.
"""

from __future__ import annotations

import os
from typing import Dict, List, Tuple

from .model import Event, Note, Part, Song, Tempo, Track


def _read_vlq(buf: bytes, pos: int) -> Tuple[int, int]:
    value = 0
    while True:
        if pos >= len(buf):
            raise ValueError("truncated variable-length quantity")
        byte = buf[pos]
        pos += 1
        value = (value << 7) | (byte & 0x7F)
        if not byte & 0x80:
            return value, pos


def _write_vlq(value: int) -> bytes:
    if value < 0:
        raise ValueError("negative delta time")
    out = bytearray([value & 0x7F])
    value >>= 7
    while value:
        out.append((value & 0x7F) | 0x80)
        value >>= 7
    return bytes(reversed(out))


def _read_track(body: bytes, tempos: List[Tempo]):
    pos = 0
    tick = 0
    running = None
    name = ""
    events: List[Event] = []
    notes: List[Note] = []
    playing: Dict[Tuple[int, int], Tuple[int, int]] = {}

    def close(channel: int, pitch: int, when: int) -> None:
        started = playing.pop((channel, pitch), None)
        if started is not None:
            notes.append(Note(started[0], max(1, when - started[0]), pitch,
                              started[1], channel))

    while pos < len(body):
        delta, pos = _read_vlq(body, pos)
        tick += delta
        status = body[pos]
        if status < 0x80:
            if running is None:
                raise ValueError("running status with no preceding status byte")
            status = running
        else:
            pos += 1
            if status < 0xF0:
                running = status

        if status == 0xFF:
            meta_type = body[pos]
            pos += 1
            length, pos = _read_vlq(body, pos)
            payload = body[pos : pos + length]
            pos += length
            if meta_type == 0x2F:
                break
            if meta_type == 0x51 and len(payload) >= 3:
                microseconds = int.from_bytes(payload[:3], "big")
                if microseconds:
                    tempos.append(Tempo(tick, 60_000_000.0 / microseconds))
            elif meta_type == 0x03:
                name = payload.decode("latin-1", "replace")
            continue

        if status in (0xF0, 0xF7):
            length, pos = _read_vlq(body, pos)
            pos += length
            continue
        if status >= 0xF0:
            continue

        high = status & 0xF0
        data_len = 1 if high in (0xC0, 0xD0) else 2
        data = body[pos : pos + data_len]
        pos += data_len
        channel = status & 0x0F

        if high == 0x90 and data[1] > 0:
            close(channel, data[0], tick)
            playing[(channel, data[0])] = (tick, data[1])
        elif high == 0x80 or (high == 0x90 and data[1] == 0):
            if (channel, data[0]) in playing:
                close(channel, data[0], tick)
            else:
                events.append(Event(tick, (status,) + tuple(data)))
        else:
            events.append(Event(tick, (status,) + tuple(data)))

    # Anything still held down at the end of the track stops there.
    for channel, pitch in list(playing):
        close(channel, pitch, tick)

    return name, notes, events, tick


def read(data: bytes) -> Song:
    if len(data) < 14 or data[0:4] != b"MThd":
        raise ValueError("not a Standard MIDI File")
    header_len = int.from_bytes(data[4:8], "big")
    track_count = int.from_bytes(data[10:12], "big")
    division = int.from_bytes(data[12:14], "big")
    if division & 0x8000:
        raise ValueError("SMPTE time division is not supported")

    pos = 8 + header_len
    tempos: List[Tempo] = []
    tracks: List[Track] = []
    for _ in range(track_count):
        if data[pos : pos + 4] != b"MTrk":
            raise ValueError("expected MTrk at offset %d" % pos)
        length = int.from_bytes(data[pos + 4 : pos + 8], "big")
        body = data[pos + 8 : pos + 8 + length]
        pos += 8 + length
        name, notes, events, end = _read_track(body, tempos)
        if not notes and not events:
            # A conductor track: tempo only. Not a track in this model.
            continue
        length_ticks = max([end] + [n.end for n in notes] + [e.tick for e in events])
        tracks.append(Track(name=name, parts=[
            Part(start=0, length=length_ticks, name=name, events=events, notes=notes)
        ]))
    return Song(ppqn=division, tracks=tracks, tempos=tempos or [Tempo(0)])


def write(song: Song) -> bytes:
    """Write format 1: a conductor track for tempo, then one track per Track."""
    out = bytearray()
    out += b"MThd"
    out += (6).to_bytes(4, "big")
    out += (1).to_bytes(2, "big")
    out += (len(song.tracks) + 1).to_bytes(2, "big")
    out += song.ppqn.to_bytes(2, "big")

    conductor = bytearray()
    last = 0
    for tempo in sorted(song.tempos, key=lambda t: t.tick):
        conductor += _write_vlq(max(0, tempo.tick - last))
        last = tempo.tick
        microseconds = int(60_000_000.0 / tempo.bpm)
        conductor += b"\xff\x51\x03" + microseconds.to_bytes(3, "big")
    conductor += b"\x00\xff\x2f\x00"
    out += b"MTrk" + len(conductor).to_bytes(4, "big") + conductor

    for track in song.tracks:
        body = bytearray()
        if track.name:
            escaped = track.name.encode("latin-1", "replace")[:127]
            body += b"\x00\xff\x03" + _write_vlq(len(escaped)) + escaped
        merged: List[Tuple[int, Tuple[int, ...]]] = []
        for part in track.parts:
            for tick, message in part.messages():
                merged.append((part.start + tick, message))
        merged.sort(key=lambda item: item[0])
        last = 0
        for tick, message in merged:
            tick = max(tick, last)
            body += _write_vlq(tick - last)
            last = tick
            body += bytes(message)
        body += b"\x00\xff\x2f\x00"
        out += b"MTrk" + len(body).to_bytes(4, "big") + body

    return bytes(out)


def load(path: str) -> Song:
    with open(path, "rb") as handle:
        return read(handle.read())


def save(song: Song, path: str) -> None:
    data = write(song)
    tmp = path + ".tmp"
    with open(tmp, "wb") as handle:
        handle.write(data)
    os.replace(tmp, path)
