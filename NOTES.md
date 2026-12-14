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

## Direction (read this first)

The project is being **rewritten in plain C11 + SDL2, macOS only, in `c/`** (see
`c/README.md`). Python is the behavioural reference until the C version matches
it, then it goes. ThinkPad / Linux support is deliberately parked ("get it working
on the Mac first"), not dropped: nothing in the C engine prevents it, but the only
MIDI backend is CoreMIDI. Port order: 1 window/chrome (done), 2 engine + playback
(done), 3 tempo editing + recording + record modes (done), 4 Key/Drum/List edit (done),
5 file dialogs + unsaved-changes prompts + cleanup (done; the font was reviewed glyph by glyph
and left alone). Reason for the rewrite: footprint and
startup (the original Cubase was 1.44 MB on a 68k Mac), not speed: a Python
repaint was 1.2 ms. The sections below describe the Python version.

## Status

Arrange page with transport bar, Key Edit, Drum Edit, List Edit, MIDI recording
with metronome and three record modes, working menus, SMF load/save, snapshot
undo. 94 tests.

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
3. Cycle/loop recording, so takes can stack over a fixed range.
4. Tempo changes over time (the model supports them; the UI edits only the first).
5. MIDI clock sync, and a count-in before recording starts.

## Visual reference

Matched against a screenshot of MIDI-only Cubase on System 7:

- grey window body, white data fields, black 1px rules; no gradients
- 16px track rows, not 24; 18px header band with A / M / TRACK and bar numbers
- transport strip along the bottom, not the top: buttons, Click, then labelled
  fields for Tempo / Song Position / Signature
- clock at the right end of the menu bar, then the application-menu diamond;
  the menu bar itself is white, not grey
- active windows have the ruled title bar and white title label; inactive ones
  are plain white with bare text. Windows carry a 1px black drop shadow
- Arrange: info strip under the title bar (Mouse, Rec), white column-header band,
  track list with A / M / C / Track / Chn columns ruled vertically, no row
  rules, selected (record) track drawn inverse, scroll bars on the right and
  bottom. The scroll bars are drawn from real state but are not interactive yet
- transport field labels sit *under* their fields
- Chn shows the channel the track's notes use ("Mix" if they differ); channels
  live on notes, `Track.channel` is only the default for an empty track
- not done: bundled Chicago font, left/right locators, Time Position, Master /
  Sync buttons, the separate floating transport window

## Display scaling

`ui/canvas.py`. Rules live in the pure `fit()` / `window_for()` (tested in
`tests/test_canvas.py`):

- canvas = window // zoom, anchored top-left; the sub-zoom remainder strip shows
  the desktop colour. Zoom drops automatically if the window can't hold 320x240.
- A resize event only re-reads the display surface. **Never call `set_mode()`
  from a resize handler**; it fights the window manager.
- Choosing a zoom resizes the window to canvas x zoom, clamped to the desktop.
  `Screen._wish` remembers the canvas the user chose so a clamped zoom is
  reversible.
- Scaling is still software (`transform.scale` straight into the window
  surface, no per-frame allocation). `pygame._sdl2` Window/Renderer would give
  GPU scaling, but it is experimental and misbehaved under the dummy driver, so
  it was not used. Revisit if the ThinkPad can't keep up.
- **Live redraw while dragging an edge** (`ui/livesize.py`). On macOS and
  Windows the OS runs a modal loop for the whole drag, freezing our main loop;
  the window only repainted on release. SDL still calls event watchers in that
  loop, so `LiveResize` registers one through ctypes on the SDL library pygame
  already loaded and repaints from it. Not installed on Linux/X11 (not needed).
  Best effort: any failure leaves it off. Two things that bit us, so don't
  "simplify" them away: the callback object must stay referenced for as long as
  SDL holds it (a freed callback segfaults on the next window event; ctypes
  callbacks are unhashable, hence the id-keyed dict), and `App.close()` must
  unregister it (tests create many Apps). Our own `set_mode` (zoom) pauses it.
  Verified only by tests that simulate a resize; the real drag needs a human.
- Not handled: HiDPI. Without the high-DPI flag macOS upscales the window, so
  1-bit text can look soft on Retina.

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
- **The MIDI thread only enqueues.** `ports.MidiIn` pushes `(host_time, bytes)`
  into a `queue.Queue`; the UI thread drains it in `update()` and converts
  timestamps to ticks using the transport's own origin. That keeps recording in
  the same timebase as playback, and keeps the song off the callback thread.
- **Where a take goes is a user setting**, not a policy baked into the recorder.
  `seqcore/overdub.py` owns what each mode means (new / merge / replace) and
  `App.record_mode` owns the choice. Replace erases by range, so an empty take
  is meaningful; that is why `_finish_recording` takes the stop position.
- **rtmidi teardown is dangerous on macOS.** Destroying a `MidiIn` that still
  has a callback registered aborts the process inside CoreMIDI (-304). Always
  `cancel_callback()` before `close_port()`. This cost an afternoon; it is in
  `ports.MidiIn.close()` now.


