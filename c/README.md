# midi-sequencer (C)

Plain C11 + SDL2, macOS only for now. A rewrite of the Python prototype in the
repo root; the Python stays as the behavioural reference until this matches it.

    make              build ./build/mseq
    make test         engine + pure-logic + app tests; no window needed
    make SAN=1        UBSan on the app, AddressSanitizer on the tests
    make clean        do this after switching SAN on or off: make does not
                      track flags, and mixed objects fail to link

    ./build/mseq                         run
    ./build/mseq --shot out.bmp 640x480  render one frame to a BMP, no window
    ./build/mseq --shot out.bmp 640x480 3   ... with menu 3 (Options) open
    ./build/mseq --shot out.bmp 640x480 key drum list open save ask
                                         ... with windows open: editors, the Open and
                                         Save As dialogs, the unsaved-changes alert
    ./build/mseq --bench                 time draw / present / live-resize steps

    ./build/mseq song.mid                open a file
    ./build/mseq --midi NAME             send to the MIDI destination matching NAME
    ./build/mseq --midi-in NAME          record from the source matching NAME
    ./build/mseq --list-midi             list destinations and sources

Files (File menu): New (Cmd+N), Open (Cmd+O), Save (Cmd+S), Save As (Shift+Cmd+S).
  The dialogs are drawn by the app, in the same System 7 style as everything else.
  Click selects, double-click opens a folder or file; Return answers the heavy-outlined
  button, Esc cancels. Cmd+Up goes to the enclosing folder, Cmd+Down enters the selected
  one. Open: type a letter to jump to a file, Backspace goes up a folder. Save As: type the
  name (".mid" is added if you leave it off); choosing an existing file asks before replacing.
  Folders, and .mid/.midi files only, are listed; the mouse wheel scrolls.
  Anything that would throw away unsaved changes (New, Open, Quit, a file dropped on the
  window) asks first: Save / Don't Save / Cancel. While a dialog is up it is modal: the menu
  bar, Arrange and every key but the dialog's are out of reach. Dropping a .mid on the
  window opens it. Undoing back to the saved state still counts as changed (the safe way to be wrong).

Editors (View menu, or double-click a part for Key Edit):
  Key Edit   click empty grid to draw a note, drag to move, arrows transpose/nudge,
             Delete removes, Q quantises (all notes)
  Drum Edit  click a cell to toggle a hit; arrows move the cursor, Space/Return toggles
  List Edit  arrows move, a digit starts editing the column (Return commits, Esc cancels),
             Delete removes the row, - / + nudge it one grid step
  Cmd+D and Cmd+L open Drum Edit and List Edit; every edit is one undo step.

Recording: arm with R or the red button (the A box picks the track), press Space,
play, press Space again. Where the take goes is Options > Record: New Part /
Overdub / Replace. Click the tempo field and type to change the tempo (20-300).
With no --midi-in, the app offers a virtual input called "midi-sequencer in".

Keys: Space play/stop, Esc stop, Home rewind, R arm, M metronome, Cmd+Z / Shift+Cmd+Z
undo/redo, Cmd+N/O/S new/open/save, Cmd+1/2/3 zoom, Cmd+Q quit. Esc also closes a menu.

## Layout

    src/core/        THE ENGINE. No SDL, no UI includes.
      model.c          Song / Track / Part / Note / Event, tempo map
      smf.c            Standard MIDI File read + write (bounds-checked)
      scheduler.c      schedule building, metronome, the dispatcher thread
      player.c         the transport: play / stop / position, via a SinkFn
      history.c        snapshot undo
      editing.c        note edits: snap, insert, remove, transpose, nudge, quantize
      drums.c          General MIDI drum names
      eventlist.c      the flat event view List Edit shows, and editing a row
      recording.c      pairs incoming note-ons/offs into a take (pure)
      overdub.c        where a take goes: new part / overdub / replace (pure)
      inbox.c          lock-free queue from the MIDI thread to the UI thread
      midiout_macos.c  CoreMIDI output (virtual port or a named destination)
      midiin_macos.c   CoreMIDI input: timestamps, queues, and echoes (thru)
    src/geometry.c   window <-> canvas <-> zoom rules (pure, tested)
    src/gfx.c        framebuffer + primitives + 5x7 bitmap text (pure, tested)
    src/font.c       the font, one ASCII-art line per glyph
    src/screen.c     SDL window, texture, zoom, live-resize repaint
    src/menu.c       menu bar and pull-downs
    src/chrome.c     window frame, title bar, scroll bars, and the Pen (draw relative to a window)
    src/wm.c         floating windows: z-order, drag, close, modal; knows nothing about the app
    src/alert.c      the modal alert: a message and up to three buttons
    src/filedialog.c the Open / Save As dialog; reports an answer, the app acts on it
    src/keyedit.c    Key Edit: piano roll
    src/drumedit.c   Drum Edit: step grid
    src/listedit.c   List Edit: every event as a row
    src/arrange.c    the Arrange window: a view over a Song; reports clicks as events
    src/app.c        song + history + transport + menus; draws into an Fb
    src/demo.c       the built-in four-bar song
    src/main.c       event loop, CLI, --shot, --bench

## Decisions

- The canvas is window / zoom logical pixels, drawn at an exact integer multiple
  with nearest-neighbour, so pixels are crisp squares on Retina too.
- Window minimum size = 320x240 x zoom, so zoom is never silently lowered.
- No vsync. We draw only when something changed, so there is no loop to pace, and
  with vsync each step of a window drag waited a whole refresh.
- macOS freezes the main loop during an edge drag; an SDL event watch repaints
  from inside it (screen.c, `watch`).
- Do not link AddressSanitizer into the SDL app: libSDL2's initializer aborts at
  load time on macOS, before main().
- **The dispatcher thread asks for real-time scheduling** (`realtime_policy` in
  scheduler.c) plus `mach_wait_until` for sleeping. Measured on a busy desktop:
  ordinary priority gave p99 0.2-7 ms; with it, p99 <= 0.007 ms, max <= 0.035 ms.
  Do not remove it as "unneeded complexity".
- The engine reaches MIDI only through a `SinkFn`, so the player is tested with a
  fake sink and the CoreMIDI path with a loopback (tests/test_midiout.c).
- Dialogs only report. `alert_result` / `filedialog_result` give an answer and the app
  (`pump` in app.c) removes the panel and acts, so a panel never frees itself from inside
  its own callback, and the file logic (New / Open / Save / the questions they ask) is
  in one place and testable without a window.
- "Unsaved" is `history.edits != saved_edits`, a counter bumped by every push, undo and
  redo. No dirty flag to forget to set at each of the places that edit the song.
- `Arrange` never edits the song. A click comes back as an `ArrangeEvent` and the
  app acts on it, so undo lives in exactly one place.
- Mute changes take effect on the next play (as in the Python version): rebuilding
  a running schedule would cut every other track's held notes.
- SMF input is untrusted: every read is bounds-checked, and test_smf.c feeds the
  reader 20,000 corrupted files under AddressSanitizer.

## Measured (M1 MacBook Air, Retina, 1024x768 canvas = 2048x1536 pixels)

    draw 0.4 ms   present 5.2 ms   live-resize step 8.2 ms
    MIDI dispatch jitter (600 events, 1 ms grid): p99 <= 0.007 ms, max <= 0.035 ms
    player -> CoreMIDI -> input callback, end to end: worst error ~0.2 ms

The C writer produces a byte-identical file to the Python writer for the demo
song, and each reads the other's files.

## Status

Step 5 of the port: file dialogs (New, Open, Save, Save As, drag and drop), unsaved-changes
prompts, wheel scrolling in the file list. Before that: the three editors and a window manager
(step 4), recording with three modes, MIDI input with thru, tempo typing, live capture
feedback and the metronome through record (step 3). Open a file with the dialog or
`./build/mseq file.mid`; point a synth at the virtual output "midi-sequencer".

Known limits:
- An edit made while the song is playing is heard from the next play (the running
  schedule was built from the old song; rebuilding it would cut held notes).
- Key Edit shows pitches 80 and below and does not scroll; Drum Edit and List Edit scroll.
- Notes cannot be resized by dragging an edge, and there is no multi-note selection.

Not yet: count-in, cycle recording, scrolling in Arrange (or the wheel in List Edit),
a "Revert" command, a recent-files list, a Desktop/Home shortcut in the dialogs, tempo changes over time (the model supports
them; the UI edits only the first), MIDI clock sync.

## CoreMIDI flakiness (read before chasing a "bug")

macOS's MIDI server starts on demand and exits when idle. Twice during development
`MIDIClientCreate` returned -304 instantly, even for a bare 20-line probe program,
and it cleared by itself minutes later. Cause not pinned down. The libraries retry
for 2 s and then report the code ("CoreMIDI error -304; playing silently"). The
CoreMIDI tests probe the raw API first (tests/coremidi_probe.c): if the OS itself
refuses, they print a loud SKIPPED and pass; if raw CoreMIDI works and ours does
not, that is a real failure.
