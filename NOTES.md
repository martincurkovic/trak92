# midi-sequencer

Working title only — name TBD. Generic folder name on purpose.

## Goal

A MIDI-only linear sequencer in the spirit of Cubase 1.x/2.x (Atari ST / 68k Mac,
1989–1993). No audio, no plugins, no score editor. Intended to be used, not just
demoed, and released as open source.

## Decisions so far

- **Aesthetic:** Mac System 6/7, 1-bit, not GEM. Resizable windows were the
  deciding factor (GEM *could* resize via the SIZER control bit, but Cubase on
  the ST used fixed full-screen pages).
- **Logical resolution:** 1024×768. Conveniently the native panel size of the
  target hardware (XGA on T4x/X3x ThinkPads). The window is resizable; the
  canvas is whatever fits at whole multiples, never a fractional scale.
- **Widget kit:** lives in this repo (`ui/chrome.py`), not a separate package.
- **Engine/UI split:** `seqcore/` must not import the UI toolkit. Model, SMF,
  transport, ports, undo.
- **Stack:** Python 3.9+, pygame-ce (SDL2), python-rtmidi, tkinter (stdlib,
  lazily imported) for file dialogs only. Chosen over PySide6 because Qt 6 is
  64-bit only, needs glibc 2.28+, and costs ~200 MB RSS on a 2 GB machine.
  Because every widget is hand-drawn anyway, a toolkit buys little here.
- **Out of scope (probably forever):** audio, VST, notation, MTC.

## Target hardware

Old ThinkPads running Linux, 2010-era or earlier — X200/T400 (2008) through
X201/T410 (2010), possibly back to T60/X60 (2006). Assume:

- 64-bit Core 2 Duo or Arrandale, but **2–4 GB RAM** and often a spinning disk
- GMA 950 / GMA 4500 class graphics — OpenGL 1.4–2.1, no shaders
- 1024×768 or 1280×800 panels
- No expectation of 32-bit support, but nothing may make it impossible

## Status

Arrange page, Key Edit with note editing, SMF load/save, transport, snapshot
undo. 31 tests.

Measured on an M-series Mac, 3000 events at 1 ms spacing:

    offset  -0.299 ms   (deliberate, see EARLY in scheduler.py)
    p99      0.011 ms
    max      0.741 ms
    cpu      0.69 ms per event (~3.5% of a core at 50 events/s)

Reproduced independently on an M1 MacBook Air: p99 0.001 ms, max 0.366 ms.
Still unverified on the actual target hardware.

## Next

1. Run `tools/jitter_report.py` on the ThinkPad; tune `EARLY`/`SPIN`.
2. Note length by dragging an edge; multi-note selection.
3. List Edit (every event, editable) — the other half of the Cubase feel.
4. Tempo editing, MIDI clock sync, MIDI recording.
5. `git init` when the name is settled.

## Design decisions worth remembering

- **Notes are first class**, not derived from events. Events hold raw bytes for
  controllers and everything else. `Part.messages()` merges both at playback and
  save time.
- **Undo is a deep copy of the song.** A few thousand events copy in a
  millisecond, and it removes every bug class that command-based undo brings.
- **Panels address parts by index, not by object.** Undo replaces the whole song
  object, so a held reference would go stale.
- **Each panel owns a surface** the size of its content area, so clipping is
  free and panels never need to know where they are on screen.


