"""MIDI in and out.

python-rtmidi is imported lazily so that the engine, the tests and the jitter
report all work on a machine with no MIDI stack configured (headless boxes,
servers, CI).
"""

from __future__ import annotations

from typing import List, Optional, Sequence, Union

PortRef = Union[int, str, None]


def _resolve(ports: Sequence[str], reference: PortRef) -> int:
    if isinstance(reference, int):
        if not 0 <= reference < len(ports):
            raise ValueError("port index %d out of range" % reference)
        return reference
    needle = str(reference).lower()
    for index, name in enumerate(ports):
        if needle in name.lower():
            return index
    raise ValueError("no MIDI port matching %r; available: %s" % (reference, list(ports)))


def list_outputs() -> List[str]:
    import rtmidi

    return rtmidi.MidiOut().get_ports()


def list_inputs() -> List[str]:
    import rtmidi

    return rtmidi.MidiIn().get_ports()


class MidiOut:
    """A thin output. With no port given it stays unopened and sends nowhere,
    which keeps the UI usable on a machine with nothing plugged in."""

    def __init__(self, port: PortRef = None, virtual: bool = False, name: str = "midi-sequencer"):
        import rtmidi

        self._out = rtmidi.MidiOut()
        self.name = name
        if virtual:
            self._out.open_virtual_port(name)
        elif port is not None:
            index = _resolve(self._out.get_ports(), port)
            self._out.open_port(index, name)

    @property
    def open(self) -> bool:
        return bool(self._out.is_port_open())

    def send(self, message: Sequence[int]) -> None:
        if self._out.is_port_open():
            self._out.send_message(list(message))

    def close(self) -> None:
        if self._out.is_port_open():
            self._out.close_port()


def panic(channels: range = range(16)) -> List[tuple]:
    """All notes off + all sound off, for when the transport stops."""
    messages = []
    for channel in channels:
        messages.append((0xB0 | channel, 123, 0))
        messages.append((0xB0 | channel, 120, 0))
    return messages
