# midi-sequencer

A MIDI-only linear sequencer in the spirit of Cubase 1.x/2.x (Atari ST and 68k
Mac, 1989–1993). No audio, no plugins, no notation. Fast on old hardware.

Working title. The folder is deliberately generic until the project earns a name.

## Status

Working, and usable for simple work: arrange page, Key Edit (piano roll), List
Edit (every event, editable), working menus, Standard MIDI File load/save,
transport, and snapshot undo.

Not there yet: Drum Edit, multi-note selection, resizing a note by dragging its
edge, tempo editing, MIDI clock sync, MIDI recording.

## Requirements

- Python 3.9 or newer
- `uv` (recommended) or plain pip
- Linux: SDL2 and ALSA (`libsdl2-2.0-0`, `libasound2`), usually already present
- macOS / Windows: nothing extra

## Setup and run

```sh
uv sync
uv run python -m ui.app                 # open the arrange page
uv run python -m ui.app --list          # list MIDI outputs
uv run python -m ui.app --midi IAC       # send to a named port
```

On launch it opens a virtual MIDI port called `midi-sequencer`, so you can route
it to a synth without configuring anything.

### Arrange

| Key | Action |
|---|---|
| `Space` | play / stop |
| `Esc` | stop |
| `Home` | return to zero |
| double-click a part | open it in Key Edit |
| `Ctrl/Cmd+L` | open List Edit |
| `Ctrl/Cmd+Z`, `Shift+Ctrl/Cmd+Z` | undo, redo |
| `Ctrl/Cmd+1/2/3` | zoom |
| `Ctrl/Cmd+O`, `Ctrl/Cmd+S` | open, save |
| `Ctrl/Cmd+Q` | quit |

### Key Edit

| Key | Action |
|---|---|
| click empty grid | insert a note |
| click a note | select it |
| drag a note | move it (time and pitch) |
| `Up` / `Down` | transpose the selection |
| `Left` / `Right` | nudge by one grid step |
| `Delete` | delete the selection |
| `Q` | quantise the part |

### List Edit

One row per note or event, across the whole song, in time order.

| Key | Action |
|---|---|
| `Up` / `Down`, `PgUp` / `PgDn` | move the selection |
| `Left` / `Right` | choose a column |
| digits | start editing that value, `Enter` commits |
| `Delete` | delete the row |
| `-` / `+` | nudge the position by one grid step |

## Test

```sh
uv run pytest
uv run python -m tools.jitter_report
```

`jitter_report` is the important one. It measures how tightly Python can dispatch
MIDI on the machine you are sitting at. Run it on the ThinkPad before trusting
any of this. p99 is the number that matters: how late the worst 1-in-100 notes is.

## Layout

```
seqcore/    engine. No pygame, no UI imports, no wall-clock time except TempoMap.
ui/         pygame-ce front end. All drawing in logical pixels, integer-scaled.
tools/      standalone measuring tools
tests/      engine tests, including the jitter assertion
assets/fonts/  drop a TTF/OTF here (see README in that folder)
```

## Design notes

- Logical resolution is 1024×768, the native panel size of the target hardware.
  The window is resizable; the canvas redraws at whatever size fits, in whole
  logical pixels, so nothing is ever scaled fractionally.
- Tempo changes are handled in `TempoMap`; everything else is ticks.
- The transport spins the last millisecond before each event rather than trusting
  `sleep()` granularity. That is what buys sub-millisecond timing from Python.

## Fonts

The UI looks for `assets/fonts/ChicagoFLF.ttf` or `assets/fonts/Sysfont.otf` and
falls back to pygame's bundled default. See `assets/fonts/README.txt`.

## Licence

TBD. Dependencies: pygame-ce is LGPL-2.1+, python-rtmidi is MIT. Keeping both as
ordinary dependencies (not vendored or statically linked) leaves you free to
licence this code however you like.
