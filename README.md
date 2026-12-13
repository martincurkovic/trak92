# midi-sequencer

A MIDI-only linear sequencer in the spirit of Cubase 1.x/2.x (Atari ST and 68k
Mac, 1989–1993). No audio, no plugins, no notation. Fast on old hardware.

Working title. The folder is deliberately generic until the project earns a name.

## Status

Working, and usable for simple work: arrange page with transport bar, Key Edit
(piano roll), Drum Edit (step grid), List Edit (every event, editable), MIDI
recording with a metronome and three record modes, working menus, Standard MIDI
File load/save, and snapshot undo.

Not there yet: multi-note selection, resizing a note by dragging its edge,
tempo changes over time, cycle recording, MIDI clock sync.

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
| click `A` | arm that track for recording |
| click `M` | mute that track |
| `Ctrl/Cmd+L` | open List Edit |
| `Ctrl/Cmd+D` | open Drum Edit for the selected part |
| `R` | arm / disarm recording |
| `M` | metronome on / off |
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

## Transport bar

Across the top of the arrange window:

| Button | Action |
|---|---|
| `|◀` | return to zero and stop |
| `◀◀` / `▶▶` | back / forward one bar |
| `■` | stop |
| `▶` | play / stop |
| `●` | arm recording (inverts when armed) |
| metronome | click on / off (inverts when on) |

Click the tempo field and type a new tempo; `Enter` commits, `Esc` cancels.
Tempo is clamped to 20–300 bpm and the change is undoable.

## Recording

1. Click the part on the track you want to record into, to select that track.
2. Press `R`. The status bar shows `ARM 01`.
3. Press `Space`. Recording begins at the playhead and the status shows `REC 01`.
4. Play. Note marks appear on the track as they arrive.
5. `Space` or `Esc` stops. The take becomes a part called `Rec`.

`M` turns on a metronome: accented click on the first beat of each bar, plain
clicks on the other three, on channel 10.

The default input is a virtual port called `midi-sequencer in`, so another
application can send to it. `--midi-in PORT` uses a real one instead. Incoming
notes are echoed to the output while `thru` is on, so you hear yourself.

Don't route the app's own output back into its input — `thru` would feed back.

### Where a take goes

Options → Record: New Part / Record: Overdub / Record: Replace. The active mode
is ticked in the menu, and the status bar shows it while armed.

- **New Part** — every take becomes its own part, leaving everything else alone.
- **Overdub** (default) — the take is added to the part under the playhead.
- **Replace** — notes that *start* inside the recorded range are removed first,
  then the take is added. Recording nothing over a range erases it, so silence
  is a valid take.

Two deliberate limits: a note that starts before the range and sustains into it
is left alone rather than trimmed, and controllers are never erased by Replace.

### Drum Edit

One row per drum sound, one column per sixteenth. Click a cell to add a hit,
click it again to remove it. The core kit (kick through ride) is always shown,
so you can add a sound the part does not use yet.

| Key | Action |
|---|---|
| arrows | move the cell cursor |
| `Space` / `Enter` | add or remove a hit |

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
