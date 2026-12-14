# Miditrak: notes for agents

A MIDI-only linear sequencer in the spirit of Cubase 1.x/2.x, with a Mac System 7 look. Plain C11 + SDL2, macOS only
for now (CoreMIDI), intended to be open source. "Simple is best." Read `NOTES.md` for why things are the way they are,
`README.md` for features and layout, `TODO.md` for what is next.

## Build and test

    make                 # build/miditrak, zero warnings expected
    make SAN=1 test      # all suites; AddressSanitizer on the tests only
    ./build/test_app beep    # one suite, and some take a filter word (see WANT(...) in tests/test_app.c)
    ./build/miditrak --shot out.bmp 640x300 [key] [drum] [list] [hover=X,Y]    # headless screenshot, to look at a change

A change is done when: no compiler warnings, `make SAN=1 test` passes, `leaks --atExit` is clean on the suites you
touched, timing-sensitive suites (scheduler, player, app, midiout) pass several runs in a row, and the release build
launches. Add tests with the change, and update README / TODO / NOTES where they describe it.

## Rules that are not obvious

- `src/core/` (the engine) must not include SDL or UI headers. MIDI leaves it only through a `SinkFn`. The one
  platform-specific part is CoreMIDI (`midiout_macos.c`, `midiin_macos.c`); keep everything else portable.
- Do not link AddressSanitizer into the SDL app (libSDL2's initializer aborts). Tests that need SDL use UBSan only.
- The dispatcher thread is real-time on purpose: do not "simplify" it away. Anything it touches from the UI thread is
  atomic (mute flags, click mode).
- The UI never edits the song itself: a click or drag comes back as an event and `app.c` applies it, so undo lives in
  one place (snapshot undo: `begin_edit`, change, `end_edit`). Panels address parts by (track, part) index, never by
  pointer, because undo replaces the whole song.
- A part plays only between its start and end, and `Part.loop_len` repeats it. Everything that plays or saves goes
  through `part_messages`; operations that move notes between parts call `part_flatten` first.
- Songs are saved as `.mtk` (`src/core/mtk.c`; layout in `mtk.h`, reasons in NOTES.md); SMF is import and export only.
  A new feature that is song data gets a chunk or appended fields there, with a round-trip test, never a MIDI
  workaround. Only ever append fields to a chunk; keep the reader bounds-checked (`test_mtk` fuzzes it).
- Modal dialogs only record an answer; `pump()` in `app.c` reads it and acts.
- All hover-help text lives in `src/tips.def` (an X-macro list), nowhere else, so it can be reviewed in one place.
- Disabled menu text is a solid blended grey, enabled labels are bold. Do not go back to a dither.

## Habits that have bitten before

- zsh does not word-split variables: use `bash -c` for loops over file lists.
- Never open a file for writing before reading it in a script (it truncated `app.c` once).
- Tests: do not keep a part pointer across an undo; do not write vacuous checks (`|| 1`); zero-initialised state must
  not mean "editing field 0".
- CoreMIDI can return `-304` spuriously: tests probe and retry rather than fail.
- The Cubase handbook PDF is at `reference/` and is gitignored. Do not commit it.

## Working with the user

The user works through `TODO.md` one item or batch at a time, and says "commit this and continue". Suggest a commit
message when a batch is done; commit only when asked. Explain a design choice briefly and recommend rather than
listing every option.
