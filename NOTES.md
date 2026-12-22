# Trak92

Working title: Trak92. The name may still change.

## Goal

A linear MIDI and audio sequencer in the spirit of Cubase 1.x/2.x and Cubase Audio (Atari ST / 68k Mac,
1989-1994), with a Mac System 7 look. No plugins, no score editor. Intended to be used, not just
demoed, and released as open source. See `README.md` for what it is, `BUILDING.md` for how to build and run it,
`docs/MANUAL.md` for how to use it, and `TODO.md` for what is next.

## Decisions

*The build plans for the audio tracks and for the duck (`AUDIO_PLAN.md`, `DUCK_PLAN.md`) were deleted once built: what they decided is in the entries below, and the plans themselves are in git (`git show f7b48ef:AUDIO_PLAN.md`).*

- **Plain C11 + SDL2, on macOS, Linux and Windows** (it began macOS only). The project started as a Python/pygame
  prototype and was rewritten in C (the Python is gone; it is in git history).
  The reason was footprint and startup (the original Cubase was 1.44 MB on a 68k
  Mac), not speed: a Python repaint was 1.2 ms. "Simple is best."
- **Aesthetic:** Mac System 6/7, 1-bit, not GEM. Resizable windows were the
  deciding factor (Cubase on the ST used fixed full-screen pages).
- **Logical resolution:** the canvas is window / zoom logical pixels, anchored
  top-left, drawn at an exact integer multiple with nearest-neighbour. The window
  minimum is 640x448 x zoom, so zoom is never silently lowered. Rules live in the
  pure `geometry.c`.
- **Widget kit** lives in the repo (`chrome.c`, `wm.c`, `menu.c`); everything is
  hand-drawn into a software framebuffer.
- **Engine/UI split:** `src/core/` must not include SDL or UI headers. MIDI
  reaches the engine only through a `SinkFn`.
- **Out of scope (probably forever):** plugins (VST and the like), notation, MTC. Audio is a plain multitrack: recording, regions, fades,
  volume, pan and automation, a duck, WAV in and out, but no effects and no sample editor. The program makes its own sound only for the
  metronome's beep (through SDL audio) and the audio tracks (the platform's own device); there is no General MIDI synth for monitoring
  (on macOS it would be Apple's own, elsewhere it would need a soundfont engine).
- **Linux and Windows are supported, but only the Mac is tried on real hardware.** The platform lives in a few files (see "The Linux port"
  and "The Windows port" below). The original target was old ThinkPads (X200/T400 era: 2-4 GB RAM, GMA graphics, 1024x768 panels), which is
  why memory use and drawing cost still matter. Not verified on that hardware.
- **`reference/` is local only** (gitignored): a PDF of The Complete Cubase Handbook, with the screenshots and
  diagrams the epub text lacks. It is copyrighted, so it is never committed or redistributed.
- **Do not decompile or derive code from a Cubase disk image** (copyright, and
  this is meant to be open source). The Cubase handbook and screenshots are fine as
  behavioural references.

## Visual reference

Matched against a screenshot of MIDI-only Cubase on System 7:

- grey window body, white data fields, black 1px rules; no gradients
- 16px track rows; 18px header band with A / M / TRACK and bar numbers
- transport strip along the bottom: buttons, Click, then labelled fields for
  Tempo / Song Position / Signature, with the labels *under* the fields
- clock at the right end of the menu bar, then the application-menu diamond;
  the menu bar itself is white
- active windows have the ruled title bar and a white title label; inactive ones
  are plain white with bare text. Windows carry a 1px black drop shadow
- Arrange: info strip under the title bar (Mouse, Rec), white column-header band,
  track list with A / M / C / Track / Chn columns ruled vertically, no row rules,
  selected (record) track drawn inverse, scroll bars on the right and bottom
  (drawn from real state, not interactive yet)
- a grid behind the parts, from faint to firm (1-bit, so by pattern, not by grey): a dotted line (every other pixel)
  under each track, a dotted line on each beat (a dot every 4 px, only while a beat is at least 6 px wide), and a solid
  line at each bar the ruler labels; the parts are drawn over it
- Chn shows the channel the track's notes use ("Mix" if they differ); channels
  live on notes, `Track.channel` is only the default for an empty track
- not done: Time Position, Master / Sync buttons, the separate floating transport window

## Design decisions worth remembering

- **The manual is Markdown, shown as HTML in the user's browser.** `docs/MANUAL.md` is the one source. Drawing Markdown inside the app would mean a layout
  engine for a bitmap font with no scrolling text, links or search, to do worse than any browser does for free; a PDF needs a typesetter that
  is not on most machines. So `tools/md2html.py` (about 150 lines of standard-library Python, tested by `tests/test_md2html.py`) writes one HTML page with its
  style inside it (light and dark, and a print sheet that starts each chapter on a new page), the diamond menu's User Manual hands its `file://`
  address to `SDL_OpenURL` (`src/manual.c` finds it; `App.open_url` is a hook so tests record the address instead of launching a browser), and a PDF is
  an optional extra (`make manual-pdf`, through any Chromium-based browser) rather than a dependency of the build. The pictures are screenshots of the program itself (`--shot`, so they cannot drift from what it draws), kept as 2x PNGs in `docs/images` and embedded in the page as data addresses: committed rather than made at build time, because making them needs the built program and a Mac-only image tool is not needed (`tools/bmp2png.py` is plain Python), and a clone should be able to make the manual with Python alone. `test_md2html` checks that every picture the text names is there and every file there is named.
- **Snap and Quantize are two settings**, each a `NoteValue` (division + triplet/dotted), as in
  Cubase: Snap is for the mouse, Quantize is for Q. Grids are computed from the song's ppqn, never a
  fixed tick count. The quantize family lives in `core/quantize.c` and is pure (a Part in, a Part
  changed, returning how many notes moved so the app can drop an empty undo step).
- **Arrange selection is a primary part plus a list.** `selected` (the record track) with `selected_part`
  is the part last clicked; `sel[]` holds the rest. Both are by index, so any structural edit, undo or new
  document drops or remaps them (`arrange_song_replaced`), and Key / Drum Edit windows, which find their part
  by position, are closed by a structural edit instead of being left pointing at a different part. The
  operations themselves are pure (`core/arrangement.c`, tested in `test_arrangement`); Arrange only reports
  that a drag was dropped, and the app applies it in one undo step.
- **Hover help is registered while drawing**, not looked up separately: each panel adds (region, text) to a table
  as it draws, later regions are on top, and a window or open menu "blocks" what is under it, so a tip can never
  describe something that is covered, and the text always matches what is on screen. Time is passed in, so it is
  tested without waiting. The main loop wakes every 60 ms only while a tip is about to appear. The wording lives in
  `src/tips.def` (an X-macro list, so an ID and its text are one line and cannot drift apart).
- **Disabled text is a solid grey, not a 1-bit dither.** A checkerboard drops half the pixels of a glyph and is
  unreadable; `fb_text_dim` blends the ink toward whatever background is already on screen, so it reads on white
  and on the window grey alike (`test_gfx` checks the contrast). Enabled text is plain black. (Enabled menu items
  used to be "bold", the 5x7 glyphs drawn twice one pixel apart, which at 1x only made them run together; the
  Chicago-style face is heavy enough that the two states differ by weight and tone without it.)
- **Two typefaces.** The main one is ChiKareGo2 (Giles Booth, a Chicago 12 recreation, CC BY): 2 px strokes, 9 px
  capitals, 3 px descenders, proportional. It is a TrueType outline of a pixel font, so `tools/gen_font.py` samples the
  middle of each 64-unit pixel once and writes `src/font.c` (13 rows of 16 bits per glyph, plus advance and ink width);
  the program has no font library and needs neither the script nor the .ttf at run time, which are kept so the table can
  be regenerated and the credit stays with the source (`tools/ChiKareGo2.txt`). It is proportional, so nothing may
  measure text as characters times a constant: `text_width` (the ink, so centred text is centred), `text_fit` and
  `font_advance` exist for that. Text is placed by the top of its capitals. Apple's Chicago is not used. The second
  face is the original 5x7 (`font_small.c`, `fb_text_small`), kept for text that should stay small: part names (a
  part is 14 px tall), ruler and cue numbers, the piano's note names and Drum Edit's bar numbers. A character neither
  has is drawn as `?` in the main face.
- **Notes are first class**, not derived from events. Events hold raw bytes for
  controllers and everything else. `part_messages` merges both at playback and
  save time.
- **Undo is a deep copy of the song.** A few thousand events copy in well under a
  millisecond, and it removes every bug class that command-based undo brings.
  "Unsaved" is `history.edits != saved_edits`, a counter bumped by every push, undo
  and redo, so there is no dirty flag to forget to set.
- **Panels address parts by track/part index, never by pointer.** Undo replaces the
  whole song, so a held pointer would go stale.
- **Panels only report.** Arrange returns `ArrangeEvent`s; dialogs expose a result
  that `pump` in `app.c` reads. The app is the only thing that mutates the song, so
  undo lives in one place and a panel never frees itself from inside its own callback.
- **The MIDI thread only enqueues** into a lock-free SPSC `Inbox`; the UI thread
  drains it and converts mach timestamps to ticks using the transport's own origin,
  so recording shares playback's timebase and the song stays off the callback thread.
- **The dispatcher thread is real-time** (`THREAD_TIME_CONSTRAINT_POLICY` and
  `mach_wait_until`). Measured p99 <= 0.007 ms against 0.2-7 ms at ordinary priority.
  Do not remove it as "unneeded complexity".
- **Where a take goes is a user setting.** `overdub.c` owns what each mode means
  (new / merge / replace) and the app owns the choice. Replace erases by range, so an
  empty take is meaningful.
- **SMF input is untrusted** (and so is `.mtk`, see below). Every read is bounds-checked and `test_smf` feeds the
  reader ~20,000 mutated files under AddressSanitizer.
- **macOS quirks that cost time:** (1) the OS freezes the main loop during a window
  edge drag, so an SDL event watch repaints from inside it (`screen.c`); (2) do not
  link AddressSanitizer into the SDL app, libSDL2's initializer aborts at load, so the
  Makefile uses UBSan for the app and ASan for the tests; (3) CoreMIDI sometimes refuses
  a client with -304 for minutes at a time (BUILDING.md, "Tests").

- **The click is a setting, not song data.** `ClickSettings` (channel, accent note and velocity, other note and
  velocity) lives in the app, is copied to the `Player` when play begins, takes no undo step and is not saved with the
  song, the same way the record mode and the grids work. The Metronome dialog edits it; the prompt behind it is the
  ordinary one, taught to take up to six fields (two to a row) instead of only two. The dispatcher always hands the
  beep the canonical click (note 76 on the first beat of a bar, 77 on the others), so the beep's two pitches do not
  depend on the notes the MIDI click was given.
- **Part length and loops.** A part plays only what lies between its start and its end (`part_messages` clips), so
  shortening a part hides content instead of deleting it. `Part.loop_len` makes it repeat: content is only `[0, loop_len)`,
  replayed until the end (`part_is_looped` says whether it really repeats). Everything that plays or saves goes through
  `part_messages`, so loops need no special case there; operations that move notes between parts (split, glue) call
  `part_flatten` first. A looped part is capped at 65536 repeats. Loops are not stored in a MIDI file (it has no parts), so
  they are written as the notes they play and a reload gives one long part.
- **Part mute is playback only.** `song_events_tagged` skips muted parts; `part_messages` (what a saved file is made
  from) does not, so saving never loses a muted part's notes, but a MIDI file cannot hold the mute, so reloading unmutes.
  Muting while playing restarts the schedule from the current position (unlike a track mute, which is live).
- **The Track Info pane is in the small face (`pane_box`, `pane_label`, `PANE_H` = 15).** Its labels and values are the 5x7 face (`font_small.c`), not the Chicago-style one: a fixed 6 px a character, shorter and narrower, so a long port or device name, "Inputs 3-4" or a Duck setting is cut much later, and each row is 15 px instead of 17, which leaves the audio pane's fader room at short windows. Only "Track Info" (the title) and the knob and fader readings stay in Chicago. `text_fit_small` is the cut.
- **Performance, as measured (Dec 2026, an M-series Mac).** A heavy song (40 MIDI tracks of 2,500 notes and 8 audio tracks with automation and fades) drew in 0.2 ms a frame at 640x400, 0.5 ms at 1024x640 and 0.9 ms at 1440x900 (only the rows on screen are drawn); mixing it offline ran at about 300 times real time, so the audio callback is well under 1% of a core; the program is 9-11 MB resident, 58 MB with the window and CoreAudio's own memory. A frame while the song plays costs about 2 ms of processor time (0.9 drawing, the rest SDL's upload and present), which is 12% of a core at 60 frames a second; so the main loop keeps a running average of that processor time (`thread_cpu_ms`, not the wait for the display) and drops to 30 frames a second when it is over `SLOW_FRAME_MS` (6 ms): a slow machine shows a coarser playhead rather than a busy one. Uploading only the changed tiles of the frame was tried (`frame_diff`) and made no difference (the cost is in the present, not the copy), so it was taken out. Idle, it is about 2-4% of a core (it varies from run to run, a little more while the window is not in front), and it is spread thin: no thread of the process is above about 1%, the program's own work is a fraction of that, and the rest is the system's audio, graphics and event threads. Two ideas for it were tried and did not help, so they are not in the code: pausing the metronome's audio device after 30 quiet seconds saved 0.15% of a core, and waking the loop every 500 ms instead of every 40 ms made no difference (the measurements are noisy to about a percent). Undo keeps up to 64 whole copies of the song: 1.3 MB each for 100,000 notes (83 MB for 64), 0.1 ms each to take; past 256 MB together (`HISTORY_BYTES`, counted by `song_bytes`) the oldest steps are dropped, though the last 8 always stay. `--bench` prints the draw and present times and the processor time of a playing frame.
- **Zoom is in steps, per view, and the View menu follows the front window.** Arrange's time zoom (`px_per_tick`) and
  track height (`row_h`) are one of a few fixed values, so nothing is ever drawn at a fractional size and the ruler labels
  stay readable (it labels every 2nd, 4th... bar when bars get narrow); Key Edit's time zoom and pitch row height are the
  same kind of stepped list (`keyedit_zoom`), keeping the middle tick or pitch in place (the wheel, `keyedit_zoom_at` / `arrange_zoom_time_at`, keeps the one under the pointer instead). Option+wheel zooms time, Shift+Option+wheel the heights (Cmd+wheel as before), Shift+wheel scrolls sideways: `app_wheel` treats a turn with Shift as one amount whichever axis the OS reported it on, since a mouse wheel with Shift held often arrives as sideways. A trackpad pinch goes to `app_pinch`, which adds up the spread changes until they make a step (0.05) and clears the sum on a wheel turn, since a two-finger scroll sends tiny ones too. **SDL 2 never reports a pinch on a Mac**: it presents the trackpad as a mouse (touch events need `SDL_TRACKPAD_IS_TOUCH_ONLY`, which gives up the mouse), so `SDL_MULTIGESTURE` does not fire there (the first version relied on it, and did nothing). `pinch_macos.m` listens to AppKit's magnify events with a local event monitor (`NSEventMaskMagnify`) and adds `magnification` to a sum that the main loop takes each pass (`pinch_take`), a magnify waking the loop with an SDL user event; `SDL_MULTIGESTURE` is still handled in `main.c` for a real touch device elsewhere. Only the sum is tested (`test_pinch`); the listener needs a real trackpad. The zoom sliders (`chrome_zoom_slider`, one tick per step; Arrange and Key Edit each carve one out of the scroll bar's row or column when there is room) set a step directly, and Arrange tells the app on release (`AR_ZOOMED`) so the remembered zoom is saved once. Cmd+ + / Cmd+ - (time) and Shift+Cmd+ + / Shift+Cmd+ - (height)
  act on whichever view is in front, and each editor window starts at the defaults. Window zoom (`Zoom 1x..3x`) is
  separate: it scales everything, including text.
- **Holding a drag at an edge scrolls that view.** While a mouse button is down the main loop wakes every 60 ms
  (`app.mouse_down`), and `app_update` asks Arrange or the front panel to take a step: the front panel gets an
  `autoscroll` hook (`wm_autoscroll`), and Arrange has `arrange_autoscroll`. The drag is then recomputed with the
  pointer where it is, so the notes or parts keep up with the view; Arrange measures its drag offset in ticks under the
  pointer (`press_tick`) rather than pixels for the same reason.
- **Transport keys are the book's numeric-keypad table**, on the keypad only, so the top-row digits remain the nine
  cue points (an addition of ours): `*` records, Enter plays, 0 stops and then steps to the left locator and bar 1,
  1 / 2 are the locators (Shift sets them), 3-8 are cue points 3-8, 9 is the last stop (`App.last_stop`, session state
  like the cue points) and `/` is Cycle. `(` and `)` are not distinct keys on a Mac keyboard (Shift+9 and Shift+0, which
  already store cue 9 and cue 0), so rewind and fast forward stay on the transport buttons.
- **Preferences are a small plain-text file under `~/Library/Application Support/Trak92`.** The app has no path of
  its own: `main.c` makes the folder and passes `preferences` and `Backup.mtk` with the options, so tests (which pass
  none) never touch a real one. The format is one `key value` line each, so it can be read and edited by hand and a
  missing file means the defaults. Auto save writes that backup copy, never the document, so the unsaved-changes state
  and undo are untouched; the recent files are rebuilt into the File menu from the list rather than kept as five fixed,
  mostly empty items.
- **Resizable windows.** A panel sets `resizable` and a minimum size; the window manager draws the grow box over the
  panel's lower right corner and does the drag. Editors lay out from their content size every draw, so they need
  nothing else. The manager remembers the size per panel kind (the first 16 kinds), not per part.
- **Songs are saved in our own format, `.mtk`; SMF is import and export.** A Standard MIDI File has no place for parts,
  loops, mutes, solo, locators or cue points, and each later feature (drum map, Inspector play parameters, ghost
  parts, mixer snapshots) would have needed another workaround; looped parts were being flattened and part mute lost on
  every save. The layout is documented at the top of `core/mtk.h`: `MTKF`, a version, then tagged length-prefixed chunks
  (`SONG`, `TEMP`, a `TRAK` holding `TINF` and `PART`s, each `PART` holding `PINF`, `NOTE`, `EVNT`; `MARK` for the locators
  and cue points), big-endian like SMF. **Growing it:** fields are only appended to a chunk and a reader takes defaults
  for what it does not find; a chunk it does not know is skipped, so a newer file opens in an older build and loses only
  what that build has no place for. The version number moves only for a change that cannot be skipped (a newer one is
  refused with a message). It is read as untrusted input: ranges, counts (4096 tracks, 100000 parts) and sizes are
  checked, and `test_mtk` mutates a file 20,000 ways under AddressSanitizer, also checking that whatever still reads
  obeys the model's invariants and writes back unchanged. The locators and cue points are the document's but not the
  song's (moving one takes no undo step, and an undo snapshot must not rewind them), so they travel beside the song in
  `MtkMarks` and the `MARK` chunk. Save and Save As write `.mtk`; Open sniffs the first bytes (`MThd` or `MTKF`), not the
  extension. A song opened from a MIDI file has no path of its own (`App.origin` remembers the file, only to title the
  window and to propose a name and folder), so Save cannot overwrite the MIDI file with a lossy copy. Auto save writes
  `Backup.mtk`. Export MIDI File / Export MIDI File (One Track) are copies, as before.
- **The drum map is applied at playback and export, never to the stored notes.** The handbook keeps drum notes in 64
  fixed internal slots and has the map translate in and out; that scheme exists only because of its own file format. Here
  a Drum Track's notes keep the pitch they were recorded with, which *is* the sound's input note (so Key and List Edit
  see ordinary notes), and `DrumMap` (in `Song`, so undo and `.mtk` carry it) says what to send: an output note and
  a channel (-1: the note's own). `song_events_tagged` applies it to the messages of tracks with `Track.drum`, so a live
  edit of the map is heard on the next play, and `smf.c` applies it when exporting, because a MIDI file has no map. Only note
  off, note on and poly aftertouch are mapped (a controller whose number happens to equal a drum note is not). The
  input note is unique per sound (`drum_map_find` relies on it, and `.mtk` rejects a file that breaks it); changing it
  goes through `drum_retarget_input`, which moves the notes of every Drum Track so none is orphaned. Switching a track back
  to a MIDI track asks, as the book does, whether to keep In or Out notes (`drum_track_to_midi`). A new Drum Track
  seeds the map with the General MIDI kit, and editing a sound seeds it too, so the rows never collapse to one.
  Drum Edit's rows are the map's order followed by any other pitch the part uses; on an ordinary track they are the
  core kit and what is used. Per-hit velocity is the note's velocity (the book's fixed LV1-4 levels per sound are not
  built): the info line edits it through a prompt, a new hit takes `App.new_velocity` (shared with Key Edit), and the
  block's height shows it.
- **A part's ends have no drawn handles; the pointer is the affordance.** The two small squares at a part's right corners
  cluttered short parts and looked like data. The zones are the same (`handle_at`: the upper half of the right end
  loops, the lower half resizes, and they grow with the track height), but `arrange_cursor` reports which one the
  pointer is over and `app_cursor` adds the rule that a menu, a window or a modal dialog covers it; during a loop or
  resize drag the cursor stays whatever the pointer does. The shapes are 1-bit bitmaps in `cursorart.c` (pure, tested
  as bits), turned into SDL cursors by `main.c`, which swaps the cursor only when the wanted one changes; with no
  custom-cursor support it falls back to the arrow. A looped part is drawn with its first pass white and its repeats
  grey (`FACE`), plus a solid line where the pattern restarts, so a loop reads as one thing with a shaded tail.
- **Tempo changes are a list in a Master Track window, and the Tempo field means "here".** `song_set_tempo` /
  `song_remove_tempo` / `song_tempo_index_at` keep the one invariant (sorted, a change at tick 0 that cannot be removed)
  and clamp to `TEMPO_MIN`..`TEMPO_MAX`; playback already converted ticks to seconds through the whole map, and both file
  formats already stored it, so this was UI. Every edit goes through `edit_tempo_map` in `app.c`: one undo step, and
  while playing it stops and restarts from the current position because the running schedule belongs to the old map
  (the same reason typing a tempo always did). The window is `masteredit.c`, a panel that only reports (Return, a
  double-click and Delete call `app_tempo_prompt` / `app_delete_tempo`), and an edit of the map is not a structure change,
  so open editors stay open. Positions are typed as bar and beat, in the song's own bars (see the signatures below). The Tempo field shows `song_bpm_at(playhead)`, and typing changes the change
  in force at the song position, which with one tempo is what it always did. A refused edit (a move onto the start, a
  non-number, nothing changed) leaves no undo step.
- **Key Edit's ruler is the song's time, the region's ends are flags.** The grid starts at `KEY_TOP` (info strip plus the
  ruler); bar and beat numbers are absolute (a part at bar 3 reads 3), the stretch that plays is white and the rest of
  the ruler grey, because the editor shows one pass of a looped pattern (`part_pattern_len`), so for a loop the white ends
  at the loop point, drawn as a repeat sign. The start and end are flags like Arrange's locators. The ruler is display
  only.
- **Bars come from one place: `core/bars.c`.** A song has `sigs[]` (at most 256, embedded in `Song` like the drum map so
  undo copies it for free), each saying "from bar N on, `num` beats of 1/`den`"; none means 4/4. They are stored by
  *bar*, not by tick, so a signature always starts at a bar line and editing one moves the later bar lines, never a note
  (notes, parts, tempo changes and locators are all ticks). `song_bar_at` (tick to bar / beat / tick-in-beat, plus the bar's
  start and lengths), `song_bar_start`, `song_bar_floor`, `song_pos_text` and the setters walk the list, which is short.
  A beat is `ppqn * 4 / den` ticks, so the click in 6/8 is every eighth and the accent is the first beat. No view may
  compute a bar as `ppqn * 4` any more: Arrange's ruler and grid, Key Edit's ruler and beat lines, Drum Edit's bar numbers
  and heavy lines (a beat starts within the step), List Edit and the Master window's positions, the transport's rewind
  and forward (by the length of the bar the song is in) and the scheduler's clicks and count-in all go through it; what
  is left (the "four beats" limit of Don't Quantize, the minimum take length) is deliberate. The Master Track window
  lists tempo and signature changes together in time order (the signature first at one position); its selection is
  remembered as (kind, index), not as a row, so an edit does not move it, and an undo that removes it moves it to the
  nearest change of that kind. SMF: written as `FF 58` events in the conductor track (format 0: merged in), read from any
  track, put in time order, and a signature that is not on a bar line takes effect from its bar's first beat; the `.mtk`
  has a `SIGN` chunk.
- **A punched take is an exact range; the Record key means "here" while the song plays.** A take has a start
  (`record_start`), an optional end (`record_end`) and a flag, `record_exact`, for one that begins at a chosen tick rather
  than where play started. `drain_input` throws away anything before an exact start (the ordinary take keeps a warm-up note
  up to a beat early and clamps it onto the start), and `finish_recording` builds a punched take with
  `recording_build_range`, which keeps only [start, end] and closes a held note at the end, then hands the range to
  `overdub_apply`, so Replace erases exactly the punched stretch. Punching out at the right locator is a check in
  `app_update` against the real position, but the *capture* is gated by tick, so a note played just past the locator while
  the check waits for its frame is ignored and one played just after the left locator is never lost. Waiting for a punch in
  is a take that exists from Play (`recording` is on, so edits are blocked, and the Info says PUNCH) but whose start is in the
  future; stopping before it discards it entirely (an empty Replace take would otherwise erase a tick). `punch_by_hand` is
  shared by the Record button and keypad `*`: playing and not recording punches in (it does not restart the transport, so
  there is no count-in and no click), recording punches out and disarms, during a count-in it stops, and round a loop it is
  the old cycle recording (the locators are the loop then, so the Punch switches are ignored there). Stopped, the button
  still only arms. The switches are settings like the click mode: not in the song and not undoable.
- **Play parameters are applied to what a part plays, in one place, and everything that plays or saves goes there.** A track
  and a part each have a `PlayParams` (five integers where 0 is always "off", so a zeroed struct does nothing and old files
  and fresh parts need no setup); `play_effect` combines the two (add transpose, velocity and delay; multiply the percentages)
  into a `PlayEffect` with real values (100 means unchanged). `played_content` in `model.c` already turns a part into what it
  plays (loops expanded, the part's end respected); the effect is applied right after that, so a delay moves every repeat of a
  loop and notes stay inside the part. Order inside a note: length (a share of its own), velocity (compression, then offset,
  clamped 1-127), pitch (off the keyboard: dropped), then delay (outside the part: dropped, a note's end cut at the part's).
  `song_events_tagged` (playing) and `smf.c` (export) both call `song_part_messages`, never `part_messages` directly (which
  is the raw part, for tests and the editors); the drum map is applied after, on the messages, so a Drum Track's transposed
  pitch is what looks up its sound. An exported MIDI file holds what plays because it cannot hold the parameters, the same
  reasoning as the drum map; the .mtk holds the parameters (`TPLY` in a track, `PPLY` in a part, five i32s, each range-checked,
  a shorter list from an older writer leaving the rest off). Freeze (`playparams_freeze`) is `part_bake`, which is
  `part_flatten` with the effect, done on copies first so running out of memory cannot leave half the parts baked and the track's
  set still on (which would play it twice); freezing a subset bakes only the parts' own sets, because baking the track's in as well
  would apply it twice, and the track's set goes off only when every part is frozen in the same command. The Inspector is a floating
  panel that follows the Arrange selection; it reports typed values to `app_set_play_param`, which goes through the same
  `edit_map` wrapper as tempo and signature changes (one undo step, restart from the song position if playing).
- **Bank, Program and Volume are three more play parameters, stored as "sent plus one".** They live in the same `PlayParams`
  (so the track/part pair, the undo, the Inspector rows, Freeze and the `TPLY` / `PPLY` chunks come for free; the chunks just grew
  three trailing numbers, the append-only rule, and an older five-number list leaves them off) but their zero must mean "off" while
  0 is a real bank, program (as sent) and volume, so each is kept as the number sent plus one and `playparam_get` / `_set` convert,
  with -1 as off in the Inspector's numbers (`playparam_off`). Program is shown from 1, as instruments number them. The messages are
  built in one place, `song_patch_events` (bank MSB and LSB on controllers 0 and 32, program change, controller 7, in that order,
  once for each channel the part's notes or events use, else the track's channel): for each of the three the part's value if it has
  one, else the track's. `song_part_messages` puts them first in the part's messages, at its tick 0, after the parameters have
  done their work (so Delay does not move them and nothing precedes them), even for a part with no notes: that is what makes a blank
  part a patch change. Because they are ordinary events in the stream, chase from the middle of a song needs no new code (it
  already takes the latest program change and each controller below 120 before the start, in stream order, so bank comes before
  program), a muted part sends nothing, a looped part sends once, and the exported MIDI file carries them. Entering a value in the
  Inspector also sends what the part (or track) sends, straight to the output sink (`audition_patch`), because the point of choosing
  a program is hearing it. Freeze (`bake_patch`) writes the part's effective values in as events at its start; with a subset frozen it
  writes only the parts' own and leaves the track's in force, which sends the track's default first and the baked value after it, so
  the part's own wins there too. The drum map does not touch these (they are not note messages), so a Drum Track's patch goes out on
  the channel its notes are recorded on, not on the output channel its map may send them to.

**Part Info's filter** (`PartFilter`: a bit set for poly aftertouch, channel pressure, pitch bend, program change and all
controllers, plus four single controller numbers) is applied where a part's messages are made for playing or export
(`played_content` with `filtered`), never when notes are moved between parts (`part_flatten` / `part_bake`), so unticking a box
brings the data back. The one
conflict is Freeze: it writes the Inspector's bank, program and volume in as ordinary events, which a filter could then hide, so
Freeze skips a part whose filter would hide its patch rather than quietly changing what it plays. The chunk is `PFLT`, with
short bodies accepted by the reader, as always. `MENU_MAX_ITEMS` went from 24 to 40 when Part Info's items arrived: `menu_add`
drops an item when its menu is full, and there is a test that no menu is.

**Double-clicks.** A double-click in Key Edit and in Arrange's empty space is detected where the second press comes (within 0.4 s
and 4 px of a plain click that did not drag, on the same note or the same track), and acted on when the button comes up, so a
second press that turns into a drag is still a rubber band. A single click on empty grid therefore no longer draws a note (it
only deselects). A first click that began a drag, or a third click, does not count as the first of another double. Double-click on
a note deletes it, on its ends too, where a drag would have trimmed it. The trim cursor shows over a note's ends (`keyedit_cursor`)
and a part's left and right edges, and a drag keeps it wherever the pointer goes.

**Snap > Auto** is `app_snap_for_zoom(app, px_per_tick)`: not a stored value but a function of the view's zoom, so Arrange and each Key Edit get their own and nothing is saved or undone. It is off by default (the old behaviour); the finest division is 12 px apart on screen, between a 32nd and a whole note. `app_snap_ticks` stays the plain Snap value, which Drum Edit's step width and List Edit's nudge use because their layouts must not move with Arrange's zoom.

**Trimming a part's start** (`arr_trim_parts`) keeps the end and the content where they are in the song, so the notes move
within the part by the same amount: what is before the new start is cut (a note across it is shortened), which is the one trim that
loses data, and it is undoable like everything else; the right end only hides. Looped parts are made real first. Dragging a part
to the edge of the Arrange window scrolls it, and while parts are being dragged the scroll range includes where they would land
and one row below the last track (they are not in the song until dropped, so the song's own length would otherwise stop it). That range is a high-water mark for the drag (`drag_reach`), not the part's current end: if it followed the pointer back, pulling a part back would shrink the range, clamp the view and move the part under the pointer to where it began. Edge-scroll speed stops growing 40 px past the edge.

**The app bundle** (`make app`, `tools/fetch_sdl.sh`, `tools/make_app.sh`) is a universal binary (arm64 and x86_64) built with
`make UNIVERSAL=1` into `build/universal` against the official SDL2 framework, which `fetch_sdl.sh` downloads once into `build/sdl2`
(release 2.32.10, checked against a pinned SHA-256; bump both together). The floor is macOS 10.13 on Intel (SDL's own x86_64 slice goes
to 10.11) and 11.0 on Apple Silicon, which is where it starts. The everyday `make` still uses Homebrew's SDL, which is arm64 only and
built for the newest macOS, so it could not be used for a portable bundle. The script copies the binary and the framework into
`build/Trak92.app` (the binary finds it through the rpath `@executable_path/../Frameworks`), writes `Info.plist` (bundle id
`org.trak92.Trak92`, document types for .mtk and .mid, which reach the app as SDL drop-file events), makes an `.icns` from
`tools/icon.png` (a temporary one drawn by `tools/gen_icon.py` while there is none) and signs it ad hoc, which runs on the machine that
built it. Not done: a Developer ID signature with the hardened runtime and notarisation (`xcrun notarytool`), which handing it to
anyone else needs; a real icon (`make dmg`, `tools/make_dmg.sh`, makes `build/Trak92-<version>.dmg` from the app with a link to /Applications, unsigned: the window layout (size, icon positions, a hidden hi-DPI background, the volume icon) is written by dmgbuild, pure Python with no Finder or AppleScript, from `tools/dmg_settings.py`, installed on first use into `build/dmgenv`; the background, a title and an arrow in the program's own type, is drawn by `trak92 --shot ... dmgbg` (`dmg_background` in main.c) at 1x and 2x and joined into one TIFF by `tiffutil`, so its size and the icon positions must match the settings file. Done the way the AKAISDS app does it). `CFBundleVersion` is the git description, the version string comes from `VERSION=`.

**Old macOS (10.13 to 10.15).** CoreMIDI's protocol API (`MIDISourceCreateWithProtocol`, event lists, `MIDIInputPortCreateWithProtocol`)
is macOS 11 and later, so `midiout_macos.c` and `midiin_macos.c` pick at run time with `__builtin_available(macOS 11.0, *)` and fall
back to the packet-list calls (`MIDISourceCreate`, `MIDIReceived`, `MIDISend`, `MIDIDestinationCreate`, `MIDIInputPortCreate`), which are
deprecated but present. Nothing changes where the new API exists. `midiout_force_legacy` / `midiin_force_legacy` make that path run on a
new Mac, and `test_midiin` runs its loopback with both APIs at each end and mixed. Checked: every source compiles with no availability
warning at a 10.13 target, and both slices launch (x86_64 under Rosetta). Not checked: a real Mac running 10.13 to 10.15. PowerPC
would be a separate port: no current compiler targets it, the code is C11 (`_Static_assert`, atomics in the real-time thread), and
SDL2 on PPC is community-patched.

**The MIDI lamps** are driven by counters, not events: `midiout_count` / `midiin_count` are atomic message counts in the CoreMIDI layer,
and `poll_midi` (in `app_update`) lights a lamp for 0.07 s whenever its count has changed, so the dispatcher and the CoreMIDI callback
do nothing extra. `app_animating` is true while a lamp is lit so it is repainted and turned off again, and while a MIDI port is open
the main loop wakes every 40 ms (it repaints only on activity, or every half second as before) so the lamp comes on with the message.
Messages sent to a sink the app was not given by the platform (tests' capture sinks) are not counted.

**Rubber bands** (Arrange's and Key Edit's) hold the corner where the press began as a place in the music (a tick, and a track or
pitch with a fraction), not as pixels, and turn it into pixels each time (`band_tick` / `band_row`, `band_tick` / `band_pitch`).
That is what lets the view scroll under a band at the edge of a window: with the corner in pixels it stayed on the screen while the
music moved, so what had been swept (and was now off the edge) fell out of the selection. The band is drawn clipped to the grid
but selects against the unclipped rectangle.

**Named markers** are the document's, like the locators and cue points: they have no undo, do not make the song "changed", and live in
the `MARK` chunk, appended after the cue points (a count, then each marker's tick and name), which is how an older reader simply
stops before them and a newer one reads an older file as having none. After the markers come two more numbers in the same chunk, the **song start and end** (`MtkMarks.song_start / song_end`; an end of 0 means "where the last part ends", which is also what a file without them reads as). The player takes them as `Player.song_start / song_end` from `configure_player`: a rewinding stop goes to the start, `player_update` and the scheduler horizon use the end when it is set. Audio export of "the whole song" is from the start to the end. `Marker` is in `core/model.h`; the reader range-checks
the count (64), every tick and every name length. The tags are drawn over the top of Arrange's ruler, over whatever is there, and
their rectangles are kept from the draw for hit testing. The Master Track's items (Add Tempo Change... and the rest) moved from
Transport to View to make room for the Markers items: with them Transport no longer fit the smallest window.

**Outputs per track.** The engine still only sends through a `SinkFn`: `Track.port` is the output's *name*, saved at the end of the
track's TINF chunk (older files have none, and one longer than what is left is refused), and the dispatcher keeps a copy of
`SinkRoute`s (a sink and its user data per track, made by the app from the names before each play: `build_routes`, `player_set_routes`)
exactly as it keeps the mutes, so nothing on the dispatcher thread ever reads the song. Held notes of a silenced track are released at the
track's own output, and panic goes to every route as well as the default sink. The app opens the extra outputs lazily and keeps them
until it quits (a route may be in use by the dispatcher thread), and a name that cannot be opened becomes a route to `null_sink`, not to
the default: the wrong synth sounding is worse than none. Thru is the exception that needs care: the input callback runs on CoreMIDI's
thread, so it only reads an atomic pointer to an already-open output (`thru_out`), which the UI thread points at the selected
track's output each frame. Changing the default output stops playing, mutes thru while the old one is closed (and waits 5 ms for a message
in flight), then reopens. Exact names are matched before substrings, so "Bus 1" does not catch "Bus 10". The menus' own virtual
ports ("Trak92 in" as a destination, "Trak92" as a source) are left out of the pickers.

**Output delay compensation** is per track (`Track.latency_ms`, 0-500, the last field appended to TINF as a big-endian u16), because every
piece of gear has its own: the track with the slowest is sent on time and every other track is *held back* by the difference
(`dispatcher_prepare_delays`: a small ordered list of held messages, flushed by the dispatcher thread in its wait loop, so
the schedule, loops and mutes are untouched; what a muted track had waiting is dropped, a stop drops what is waiting and the end of a
song waits for it). The song position is a clock that starts the slowest latency *after* the first message, so what is heard lines up
with the position and with what is recorded against it; the MIDI click is held by that much too (it is on the default output, which has no
latency of its own to make up). The app hands the numbers to the player before each play (`build_latencies`). Swing is per track in the
same way (`Track.swing` and `Track.swing_grid`; see below).

**Pop-up menus** are the ordinary menus opened from somewhere other than their title: `menubar_popup` sets an anchor, and the dropdown drawn from it
slides back inside the window at its right and bottom edges. The record mode has no menu of its own in the bar, so its three actions live in a
`hidden` menu ("Record Mode"), which is nowhere in the bar and only ever opened this way; its items share the actions, so the checkmarks
follow for free. The info strip keeps the rectangles of its three fields from the draw, as the marker tags do. Track swing is the last byte
appended to the track's TINF (after the output name; 0 is "the Quantize menu's", a value outside 50-74 is refused).


- **MIDI clock is scheduled, not generated on the side.** The pulses go into the same `Schedule` as the notes (tagged `CLOCK_TRACK`),
  so the tempo map places them and they stay on the dispatcher's clock; they bypass mutes, routes and the per-track delay, and
  go to the default output. Per-track delay does not shift the clock: with delay compensation a device is told "now" while its
  neighbours sound a little later, which is what a clock slave would see from any sequencer.
- **Musical Typing sends through the same paths as real input**: the sounding note goes out via the selected track's route, and the same
  bytes are pushed into the input inbox so recording needs no second way in. A key's note is remembered per key, so an octave
  change while it is held still ends the right note.
- **Controller lanes are views of Part.events, not a new data type.** A `Lane` (core/lanes.c) says which events count (kind and
  controller number, any channel) and how to read and write a value; nothing is stored beyond the events themselves, so playback, Part
  Info's filter, the .mtk and SMF needed no change. A lane edit adds, changes or removes ordinary events, and "no change" must
  not leave an undo step (`ctrl_apply` checks first; the slope pushes up front and drops the step if the events came back equal).
  The selected event is an index into `events`, valid only while that event still matches the lane (checked on use, cleared when
  the song is replaced).
- **Undo Quantize finds notes by how they look, not by identity.** Notes have no ids, and indices shift, so a part's QuantMemory keeps each
  moved note as the quantize left it (tick, pitch, channel, length, velocity) with its earlier tick, and restoring puts back any note that
  still matches exactly. A note edited since simply is not found, which is the right answer. It lives in the App (by track and part), is
  dropped when the structure changes or another song opens, and is never saved. Cmd+Z of the quantize itself leaves the entries, which then
  match nothing.
- **Live edits swap the schedule, they do not restart the play.** `player_resync` stops the dispatcher thread without panicking, asks it how far
  it got (the tick and due time of the last message sent and of the next one waiting, which it records as it goes), and starts a new thread on
  a schedule rebuilt from the first tick not yet sent, timed to carry on from the old one without a gap or a repeat. The dispatcher's record of
  held notes is kept (`dispatcher_keep_held`): notes the edited song still has sounding at that tick go on and end by the new schedule's note-off,
  and the others are ended at once. Whatever delay compensation was holding back is sent first, so nothing is lost. If the number of tracks
  changed the held record cannot be trusted and everything is ended. The app sets `live_dirty` whenever an undo step is taken while playing
  (a dropped step takes it back) and `live_sync` swaps at most every 0.1 s, so a drag is heard as it goes.
- **Playback rate is a multiplier on the schedule, not a tempo edit.** `Player.rate` divides every time the schedule holds (notes, click, clock,
  pre-roll, loop lengths) and multiplies the position maths, so the tempo map is untouched and a rate change is a `player_resync` with the new
  number. `play_rate` is the one the running schedule was built with. Tempo bend uses it now, and following an external clock will.
- **Following a clock is a rate controller on the same resync machinery.** `core/clocksync.c` is pure: it turns the clock input's messages (Timing
  Clock, Start, Continue, Stop, Song Position, with their arrival times) into the master's tempo and an interpolated position. The app arms on Play
  (nothing starts by itself), starts the song when the master's first clock arrives (at the Song Position, or 0 after Start), and then, every 0.2 s,
  sets `Player.rate` to the master's tempo over the song's, nudged up to 5% to close the gap in position (a gap over a sixteenth starts again from
  the master's place). The clock input is a second MidiIn that delivers only clock messages (two-byte `{status, 0}` for the real-time ones, so the
  inbox needs no one-byte case), separate from the notes input.
- **The Track Info pane is carved off the Arrange window, not part of its layout.** `arrange_draw` takes the window's content, gives the left
  PANE_W pixels to the pane, and draws everything else exactly as before in what is left (`a->content` is that remainder, so every hit test and
  coordinate in arrange.c is unchanged). The pane reports a click as an AR_PANE event and the app runs the command the menus already had, so
  there is one place each setting is changed (and undone). Tests fold it away in `fresh_app` because most lay Arrange out by pixels.
- **Per-track input is a filter on a shared inbox.** Every input pushes into the one inbox, marked with a source number (0: the default input,
  1 and up: the inputs tracks name, opened on demand like the outputs, SRC_KEYBOARD: the computer's keys). The app keeps the messages whose
  source is the selected track's (and the keys'), so recording and Step Input take one input each; thru is switched on only for that input.
- **The tempo lane edits the song's tempo list, nothing more.** It draws `Song.tempos` and `Song.sigs` (a point is a tempo change, a step line its
  tempo until the next) and reports a click or a finished drag as one event (AR_TEMPO_POINT: change, tick, hundredths of a bpm) that the app
  turns into the same TE_ADD / TE_EDIT the Master Track window uses, so there is one place tempo changes are made and undone. While a drag is
  held the lane draws a copy of the list with the dragged change moved; the song is touched once, on release.
- **Project folders and the audio registry (`core/audiofiles.c`).** `AudioFiles` knows the folder names are relative to, opens each WAV once, makes unused
  names for recordings and imports ("Audio/<stem>-001.wav") and copies files. Save As turns the name typed into `<dir>/<name>/<name>.mtk` (unless it is already in a folder of
  that name), `save_to` makes the folder and relocates the audio first (`af_relocate`: copy the files the regions name, then switch), so a failure leaves the song as it was; a song with no
  project yet has a temporary base (`trak92-session-<pid>-<n>` in the temp folder) that is removed when the base changes or the app closes. `in_project` is simply "the folder has
  the file's stem as its name". Open and New set the base (the folder of the file, or none). Merge File copies the audio it brings (`merge_audio`: `af_import` per file, the regions renamed, a failed copy clears the name so a same-named file here is never played by mistake), and `arr_merge_song` re-measures an audio region by seconds under the new tempo map.
- **An audio region is a `Part` with a file name, not a new kind of object (phase 2 of the audio work).** `Part.file` (relative to the project folder; empty for MIDI) and `file_offset_us`
  (where in the file it begins, in microseconds so it does not depend on the file's rate) are all it adds, and an audio track (`Track.audio`) holds only such parts. So selection,
  drag, copy, repeat, resize, loop, mute, delete, undo and the saved file's part list all work on regions as they are; the few operations that touch content know the
  difference: a move may not cross between audio and other tracks, trimming a region's start and splitting it move through the file by the tempo map's seconds (never before the
  file's start; a looped region is left alone), glue skips audio, and a blank part cannot be made on an audio track. A saved file name is checked on load (relative, no "..", no
  control characters) so a song cannot point outside its folder.
- **A scroll bar on a long drop-down list (`chrome_list_bar`).** A list that holds more than its six or eight visible rows draws the standard scroll bar down its edge, with arrows, a
  trough and a thumb, so it is plain more is there; the dialogs' wheel handlers and arrow keys scroll it too. One helper serves Preferences and Track Duck.
- **The beep's audio device is chosen in Preferences and reopened in place (`beep_reopen`).** The `Beep` pointer the app and the dispatcher hold stays the same: the
  device is closed (SDL waits for the callback), reopened by name with a buffer of 32-4096 frames (a power of two), and the voice re-initialised at the rate granted. A
  device that will not open falls back to the default (return 0), nothing opening is -1 and leaves the beep silent but valid. The app knows nothing of SDL audio: it is
  handed `count`, `name` and `configure` callbacks (`app_set_audio`), which is also how the tests use fake devices. The preferences hold the device by name
  and the frames (0 = 256). Any future audio track should share this device and buffer rather than open its own.
- **The Time Signature dialog is its own panel (`sigdialog.c`), not a prompt**, so Note Value can be a list of the six legal values (a prompt only takes text and
  had to refuse a 3). Number of Beats sits directly above it; Bar shows only when it is a new change or not the first. It is as tall as its open list needs.
- **Where a play starts is the song position, whatever Cycle says (`player_play`).** It used to pull a start outside the loop back to the loop's left end, and
  to refuse to start at all when the range it was to play (the loop, say) held no events, so a loop round a gap, or a play from past the loop, seemed not to start. Now
  a start before the loop is a first pass up to the loop and then the rounds (`first_seconds`), a start past it just plays (`looping` is cleared for that
  play), and only a song with no events anywhere is refused (`song_has_events`). The app moves a recording's start to the loop (`play()`), since a cycle take is the loop.
- **A tempo ramp is a property of the change it leaves from (`Tempo.ramp`), and the maths is exact (`model.c: span_seconds`).** Between two changes the tempo is
  linear in ticks, so the seconds a span takes are `60/ppqn * ln(bpm_end/bpm_start) / k` and the inverse (`song_tick_at`) is an exponential; every
  conversion in the app (schedule times, clock out, the playhead, cycles, the click) goes through `song_seconds_at` / `song_tick_at` / `song_bpm_at`, so
  none needed to know. Saved as an appended `TRMP` chunk (one byte a tempo); the SMF writer steps a ramp as a tempo every sixteenth (`add_conductor`)
  and a file read back has plain jumps. The last change, or two at one tick, cannot ramp.
- **A folder is a flat-list convention, not a tree.** Tracks stay one array; a folder is a track with `folder` set and what is inside it is the run
  after it that is deeper (`depth`). One rule keeps that meaningful (never deeper than the track above unless that is a folder: `arr_fix_depths`
  enforces it after loading and merging, so a hostile or edited file cannot break the list). Closing a folder is a view state (`collapsed`) saved
  with the song, and Arrange works in *rows*: `arrange_refresh` makes `vis[row] = track`, and `first_track`, drag distances and the scroll
  bar are in rows; with no closed folder a row is a track, which is what the older code and tests assume. `track_audible` looks up the
  folders around a track for mute and solo.
- **Shortcuts are a table of commands with chords, not a switch.** `keymap.c` holds a fixed list of commands (a stable string id, a label, the
  menu action it runs) and four built-in sets that fill in a chord for each; `handle_key` asks `keymap_find` first and only what cannot be moved is
  left in its switch (the keypad, `/`, and `,` `.` for the bend, which needs to know when the key comes up). The menus read their shortcut text from
  the table (`sync_shortcut_text`), so a menu item can never say a key that is not its. Built-in sets are read-only: changing a key in one copies it
  into a custom set ("Custom 1"...), so a later release can improve a preset without overwriting anyone's choices. A custom set is saved whole
  (`keyset <name>` and a `bind <id> <key> <mods>` line for every command, by id, so adding a command later leaves old sets valid, with none for it);
  the one in use is `keys_preset`. The dialog works on a copy of the keys and the custom sets, and only OK hands them back.
- **The duck is generated, never stored (`core/duck.c`).** `song_events_tagged` asks `duck_events` for each ducked track and swaps
  the track's own events of the duck's controller for one combined stream (`round(own value * level)`, sampled along each dip, plus a point wherever the
  own value changes). Because that is the one function that builds what plays, mute/solo, per-track ports and latency, chase on a mid-song start,
  `player_resync` and cycles all work with no special case, and saving and SMF export (which use `part_messages`) never see it. A duck refers to its
  source track by index, so every change of the track list (`remove_one`, `move_one`, `arr_move_block`, merge, load) rewrites it (`remap_ducks`,
  `arr_fix_ducks`). Controllers are sent after the notes of the same tick (a trigger is never delayed by them); the player remembers which tracks it
  ducked (`Player.ducked`) so a stop, or a resync that no longer ducks one, sends the level back (`duck_restore`). Measured here: four ducked pads at
  1/16 sent 296 messages in two seconds and moved the worst note timing over a virtual port from about 0.3 ms to 0.8-1.7 ms (the loopback test in
  `test_midiout`); a 4-minute song with four 1/16 ducks takes about 27 ms to build against 8 ms without, which a live edit pays while the dispatcher waits.
- **Swing is a warp of time applied when the schedule is built (`core/swing.c`), not an edit of notes.** `song_events_tagged` maps each event of a swinging
  track through `swing_warp` (before the duck is made, so a duck follows what is heard), and the stored notes never move, so every editor stays on the
  straight grid. The warp stretches the first step of each pair of grid steps and shrinks the second, so it is continuous and monotone: a note between
  lines, a note's end, a controller, all move consistently, and note-offs cannot overtake their note-ons (ties keep their original order). Pairs start
  at the bar line; an odd last step is left alone. It replaced quantize-time swing (`quantize_swing`, `app->swing`, the Quantize menu entries), so there
  is one place swing lives and no way to swing twice. Commit Swing (`swing_commit`) flattens the track's parts and applies the same warp to the notes
  (start and end separately) and events once. Old files: a `.mtk` with a swing above 50 and no grid byte swings sixteenths.
- **Audio tracks, phase 1: the pure core (`wav.c`, `peaks.c`, `mixer.c`).** A WAV is memory-mapped and decoded as it is mixed, so a file costs no RAM and the
  reader is the only code that sees file bytes (hostile-input safe: every size checked, a data length that is zero or too long runs to the end of the file, so a take cut short by a
  crash still plays). The mixer is a function of (tracks, engine frame, frame count) to a stereo buffer, with the block size not mattering (tested by rendering a mix in awkward
  pieces and comparing). Mono sources use a constant-power pan law (-3 dB each side at the centre); stereo sources use a balance (centre is unity). Regions are in *engine frames*
  here; turning song ticks into frames through the tempo map is the playback phase's job, which keeps the mixer ignorant of the Song. Nothing in it allocates, locks or reads
  outside what it is given, because the audio callback will call it.
- **The audio plan and engine (phase 3a, `core/audioplan.c`, `core/audioengine.c`): the whole of playback except the device.** Engine frames count from song time zero, so a seek, a cycle and a start in the middle
  are only a different cursor into one plan, and the plan never needs the start position. `audioplan_build` turns the audible audio tracks into `MixTrack`s (frames by the tempo map, so a region
  lasts as long as its ticks take whatever the tempo; file offsets in microseconds become frames at the file's own rate; a looped region repeats its pattern's seconds of the file; a missing file or
  a muted part is left out; volume tenths of dB become a gain). `AudioEngine` is what an audio callback does with it: a request (play from a frame to sound at an instant, with an optional loop; stop)
  handed over in a seqlock, a cursor, and `audio_engine_render(out, frames, buffer_time)`, which puts silence before the start instant (or, if it is already late, moves the cursor on by what has passed),
  wraps the cursor at the loop end, and mixes. The plan is swapped by an atomic pointer and the old one freed only when no callback is running, so the callback never looks at the Song and never
  allocates or locks. Times are `clock_now()` seconds, the same clock the MIDI dispatcher uses, so one wall-clock start instant can drive both.
- **The audio device (phase 3b, `core/audiodev_macos.c`).** One HAL output AudioUnit, stereo float32, at the device's own nominal rate (the engine is created at that rate, owned by the device). The
  render callback hands the engine its buffer and the time it will be *heard* as a `clock_now()` value: the unit's mach host time (which does not count sleep) is moved onto CLOCK_MONOTONIC by
  differencing the two clocks each callback, then pushed on by the device latency and safety offset, so `audio_engine_play(at_time)` means "audible at". The buffer size is asked of the device
  (a power of two, 32-4096) and read back. A device named in Preferences that is not there falls back to the default and `audiodev_as_asked` says so. `test_audiodev` opens the real default output,
  plays nothing, and checks that the cursor runs at the device rate against the program's clock and that a start 200 ms ahead lands there; it skips itself on a machine with no output.
- **Audio in the transport (phase 3c, in `app.c`).** `app_set_audio_engine` gives the app the engine (main passes the device's, a test passes one it renders by hand). `play` builds a plan and tells the engine to
  start at the player's `origin + pre_roll` (the instant the song position is "heard", so a count-in is waited through and the MIDI latency compensation applies), from the frame of the start tick, looping
  if the player does. `stop` stops it. An edit while playing (`live_sync`, mute, solo) rebuilds the plan and swaps it; the cursor is moved only if the edit changed where it should be (a tempo
  change), by more than 10 ms. The plan points into memory-mapped files, so the plan is taken away (`audio_drop`) before anything closes a file: opening or replacing a song, the Save As relocation (which then
  restarts the audio where it was), changing the audio device, and quitting. The engine keeps its own clock (frames), so audio plays at 1x whatever `player_set_rate` says: bend and chase-sync speed changes
  are MIDI only for now. `player_play` counts an audio region as something to play, so an audio-only song starts.
- **Importing, dropping and waveforms (phase 4a).** `import_audio_at(track, tick)` is the one entry for File > Import Audio (a new track, at the song position) and a dropped WAV (`app_drop_file`: SDL
  does not say where a drop was, so main asks for the global pointer and the window position; `arrange_drop_at` gives the audio track row and snapped tick under it, else a new track). The waveform is
  drawn straight from `peaks_columns`, one call per pixel column, with the column's time found through the tempo map so a region across a tempo change is true; a looped region's columns wrap by the
  loop's seconds. The registry builds a file's peaks the first time Arrange draws it (a whole-file read, 256-frame blocks) and drops them with the file. SDL 2.32 reports a drag only on release, so
  there is no outline while hovering (see TODO: an Objective-C drag destination).
- **The audio pane (phase 4b).** `draw_audio_pane` replaces the MIDI rows for an audio track. The knob and fader are Arrange drags (`DRAG_PAN`, `DRAG_VOLUME`) that send `AR_TRACK_GAIN` with the first change of a drag
  marked, so the app takes one undo step (`history_push`) and then edits the track in place; `audio_refresh` rebuilds only the audio plan, so the MIDI is not resynced for a fader move. A double-click (0.4 s,
  tracked with the 1-based field so that zero means none) puts the value back. The fader is linear in dB between -60 and +6 with ticks every 6 dB; its height takes what the pane has under the knob (36-120 px).
  A mono track (`MixTrack.mono`) mixes a stereo file's two channels down by half each and pans it as a mono source. The Input / Output / Monitor rows wait for the input side of the device (phase 5).
- **None for a track's input and output; free drags (phase 4c).** `PORT_NONE` ("(none)") in `Track.input` / `Track.port` means no input / no output, for MIDI and audio tracks alike, so the file format did not change; every place that
  names a port or a source (`track_source` returns `SRC_NONE`, `build_routes`, `send_on_track`, `update_thru`, `inports_sync`, the audio plan) checks for it before treating the string as a device. Snap has two values now:
  `app_grid_for_zoom` is the grid the setting names (what is drawn, what a new note is as long as, lane pencils), `app_snap_for_zoom` is what a drag snaps to, which is 1 tick while Snap is Off or Shift is held (`app->mods`,
  now refreshed on every mouse move; Arrange gets it as `snap_shift`). A Shift-press on a part or note adds it to the selection and starts the drag; if it was already selected and is let go unmoved it is taken out (`shift_unselect`).
  An audio region's longest length is `audio_part_max_length` (the file's remaining seconds through the tempo map); Arrange clamps the ghost and the app clamps the edit, and the song running out stops the engine too
  (`app_update` stops it when the player has stopped itself). While another program is in front and the pointer is over the window with the button down, main treats it as a file being dragged in and Arrange draws the drop line.
- **Editing a loop (phase 4d).** A looped part's `loop_len` is the pattern, from `start`. `arr_trim_parts` no longer flattens a loop: the start moves by `d` and `loop_len` by `-d` (the pattern keeps a tick), notes and events shift as for any trim
  (hidden notes past the pattern shift with them), and an audio loop moves `file_offset_us` as a plain region does. `arr_set_loop_len` is the seam: `loop_len` changes, the part's end stays unless the seam would reach it, when `length` becomes
  `loop_len + 1` (still a loop, by `part_is_looped`'s rule). In Arrange the seam is a drag zone (`seam_at`, `DRAG_SEAM`, `AR_LOOP_SEAM`), ghosted as a bar with the span it covers dithered, and both right-hand corners of a looped part are the
  loop handle (`DRAG_LOOP`, whose least length is the pattern: at that length the loop is simply gone); `audio_part_file_ticks` is the most an audio pattern can be.
- **A start trim is not destructive (the part's head).** `Part.head_notes` / `head_events` hold what a start trim cut, with ticks before the part's start (negative, relative to the start as it is now); they are never played, drawn, edited, quantized or exported,
  because they live outside `notes` / `events` (negative ticks in `notes` would have reached Quantize, which clamps them to 0, and the editors, which index by tick). `trim_content` (arrangement.c) moves notes and events to the head when the start goes in
  (a note cut across is kept whole there, flagged `HEAD_SPLIT` in its channel byte, its tail staying visible) and back when it goes out: a whole note returns as it was, replacing its visible tail if the tail still matches (same pitch and channel and end;
  the tail's velocity wins), else only the part before the old start returns. Cutting a tail again does not add a second head note for it. `part_clone` copies the head (so undo keeps it), a split gives the right half none, and `.mtk` has
  `PHDN` / `PHDE` chunks for it (negative ticks, the reader refuses non-negative ones). Audio regions never needed one: their start moves `file_offset_us` through the file.
- **Folding the global lanes.** `tempo_collapsed` / `sig_collapsed` (kept in the preferences, and across New/Open like the pane's state) make `layout` give each lane `LANE_STRIP_H` (14 px) instead of its height; `draw_tempo_lane` / `draw_sig_lane` draw
  only the strip (an arrow from `disclosure`, the name, and the tempo where the song is, for Tempo), set `lane_toggle[i]` for the arrow cell, and the mouse code skips the lane's grip, points and tags while it is folded. The click comes back as `AR_LANE_TOGGLE`
  so the app can save the preferences, as for the pane's tab.
- **Level meters.** `mix_tracks_peaks` mixes each track on its own in 512-frame blocks and then adds it to the mix (the same sum, per sample, whatever the block size) and reports each track's peak per side; the engine keeps, per song track
  (the plan's `ids`), the loudest peak since last read as an atomic fixed-point max (`audio_engine_meter` reads and resets it: the UI thread's call). The app reads the selected audio track's once per draw and hands it to Arrange
  (`meter_l/r`), which keeps the displayed level in dB with a fall of 30 dB/s, a hold of 1.2 s and a clip lamp of 3 s, forgets all of it when the meter is not on show (so nothing keeps the screen redrawing), and asks to be redrawn
  while it is not at rest (`arrange_meter_moving`, part of `app_animating`). Playback only so far: input monitoring will feed the same meter.
- **Input and monitoring (phase 5a).** The HAL unit opens its input side (bus 1) on a device that has input channels, as interleaved float at the device's rate, and `render_cb` pulls it with `AudioUnitRender` for the same buffer before calling
  `audio_engine_render_in`. The engine measures every input channel (`audio_engine_input_peak`) and, for the tracks the app has flagged (`audio_engine_set_monitor`), mixes the input channels their plan entry names (`MonitorSource`, built for every
  audible audio track whose input is not None: a mono track one channel, `audio_in - 1` or 0; a stereo track a pair, `2 * (audio_in - 1)`) through `mix_monitor` with the track's gain and pan, and into that track's meter. The app keeps the plan present
  while stopped (`audio_sync`, every update: rebuilt when an audio track's settings change, from a hash of them) and sets the flags from `monitor_active`: On always, Off never, Auto for the selected track while the song is not playing back (or is recording).
  `Track.audio_in`: 0 default, k the k-th input or pair; None is `PORT_NONE` in `Track.input`, as for MIDI. The input is the same device as the output (one duplex unit); the app bundle's plist has `NSMicrophoneUsageDescription`. Output channel
  pairs (a track to outputs 3-4) are not done: the unit is a stereo output.
- **Recording audio (phase 5b).** `AudioRec` (`core/audiorec.c`) is a single-producer ring (atomic head and tail, frames counted for ever) that the audio callback fills and a writer thread drains into a `WavWriter`; a full ring counts the frames that did not fit
  (`audiorec_dropped`) and never waits. The engine takes a recorder with `audio_engine_record_attach(first_channel, channels)` and feeds it, inside the same chunk loop that mixes, the input frames of every chunk the song position advances through (so after a count-in's
  lead, and `rec_wrapped` ends the take at the first loop wrap); a missing channel is silence, so the file stays the take's length. The app opens the file and attaches it in `play()` after the player started and before `audio_start`, so no frame is missed; `finish_recording` closes it
  and `audio_record_finish` puts a region on the track: start at the tick the song began, `file_offset_us` = the round trip (`audiodev_latency_frames + audiodev_input_latency_frames`, and the Preferences `rec_offset_ms`) in microseconds, length from the usable frames through the tempo map.
  Nothing is cut from the file. The MIDI capture of an audio take is dropped. Not done: punch in/out for audio, recording several armed tracks at once, a take going on across a device change (it is ended and kept).
- **Exporting the mix (`core/audioexport.c`).** `audio_export` builds the same `AudioPlan` playback uses (so audibility, gains, pans, mono, fades and missing files all come out as they do on the way to the speakers) and runs `mix_tracks` over it in 4096-frame
  blocks, from `audio_frame_at_tick(from)` to the end of the last region or `audio_frame_at_tick(to)`, writing through `WavWriter` (24-bit, which clamps) and counting the samples that were past full scale and the pre-clip peak. A stretch with no region in it, a file that
  cannot be made and a cancelled run (the callback may return 0) all remove the file. The app runs it on the UI thread, at the engine's rate (44100 with none): a song takes seconds, and a progress dialog is a later nicety. Action numbers are the menu's identity:
  `A_SNAP_OFF` had been given 110, which is `A_QUANT_DIV0` (it was moved to 136; a test now keeps the two apart). `FILE_FIXED` counts the File menu's fixed items.
- **Export gain and clipping choices.** `audio_export` takes a `gain` and a NULL path measures (peak, clipped samples at that gain, frames) without writing. The app measures first; with `prefs.export_normalise` it exports at `0.9999 / peak` (a hair under full scale so that rounding to
  24 bits cannot cut), else at 1.0 if the peak is within full scale, else asks (`ASK_EXPORT_CLIP`: Stop, Clip, Normalise, the path, the locator flag and the peak kept in `App.export_*` until the answer). A silent mix has peak 0 and is exported as it is.
- **Changing the buffer size left the audio dead (fixed).** `start()` in `audiodev_macos.c` used to set `kAudioDevicePropertyBufferFrameSize` after the HAL unit had been given the device. A unit remembers the buffer size the device had when it took it, so when the size was
  then made larger (and only then: smaller was fine) the unit started and was never called, silently, about half the time a size was changed in Preferences. The size is now set on the device before any unit exists (`test_audiodev` cycles sizes up and down and checks the
  callbacks run each time; the stress run before the fix: 19 of 40 reopens silent, after: 0). Two safety nets: `app_set_audio_engine` gives a new engine a clean start (no plan, no monitors, `audio_plan_ok = 0`) and, if the song is playing, carries on through it; and main's
  `audio_watchdog` reopens the device from the preferences if it is not open, or its callback count has not moved for 1.5 s, at most every 2 s.
- **Automation of volume and pan.** `Track.autom[AUTO_VOLUME / AUTO_PAN]` hold `AutoPoint {tick, value}` in time order, one to a tick (`track_auto_set` replaces or inserts, clamps, and stops at `AUTO_MAX`); volume values are tenths of a dB, pan -100..100.
  `auto_value_at` is linear between points and holds outside them. They are copied with a track (`song_clone`, `append_copy`, merge, where the ticks are scaled to this song's resolution) and saved as `TAUV` / `TAUP` chunks inside the track (the reader refuses
  out-of-range values and negative ticks). `audioplan_build` converts them to frames through the tempo map (`MixAuto` per plan track) and `mix_tracks_auto` mixes an automated track's regions in 32-frame slices on a grid of the song's own frames (the lane is
  read at the middle of each grid cell, so no block size changes the result): the lane's value replaces the track's fader (volume, as dB, converted per slice) or pan. The engine and `audio_export` both go through `mix_tracks_auto`. In Arrange the view is `auto_view` / `auto_param`;
  `auto_press` and `auto_drag` turn mouse input into `AR_AUTO_EDIT` with the details in `Arrange.auto_edit` (an event carries too few numbers), and the app's `auto_edit` makes the one undo step (`first`) and edits in place. The pane's controls read
  `auto_value_at` at the playhead and refuse drags while their lane has points.
- **A separate input device (`audiodev_open(output, input, frames)`).** A HAL unit binds to one device, so an input that is not the output's own is joined to it as a *private aggregate device* made with `AudioHardwareCreateAggregateDevice` (`make_aggregate`): the output is the master sub-device (it is the clock), the input is a drift-compensated sub-device listed first, so the aggregate's first input channels are the chosen device's own. The unit is then bound to the aggregate and everything else (the render callback, the engine, recording, monitoring) is unchanged. Our aggregate is named "Trak92 Input + Output" and filtered out of the lists, and `shut` destroys it. Input latency is read from the input device itself, not the aggregate. If the aggregate cannot be made, or the unit will not start on it, `audiodev_open` tries again with the output alone and `audiodev_input_as_asked` says 0 (the app then tells the user, and still remembers the name so that the device is used when it is plugged in). The preference is `audio_input`. `test_audiodev` never opens a real separate input (it would open a microphone and start a stream); the joining was checked by making the aggregate from a speaker and a microphone and reading its channels without starting it.
- **Phase invert and the audio duck.** `Track.audio_invert` is bit 2 of the audio-flags byte of `TINF` (older readers ignore it) and `MixTrack.invert` makes the mixer negate the track's gain after automation and ducking, so every path (play, meters, export) turns it over; the monitor sources carry the sign too. The duck reuses `Track.duck` (it is saved in `TINF` for every track already) and the pure `duck_envelope`: `audioplan_build` turns `duck_triggers` (ticks as they are heard, swing included) into `MixDuck` (start frames and dip lengths in frames, each through the tempo map, so a tempo change inside a dip stretches only that dip) and `mix_tracks_auto` multiplies the gain by `duck_level_at` per 32-frame slice, evaluated at the middle of the grid cell like automation, so no block size changes the result. A source that is an audio track gives no triggers and is left out of the dialog's Follow list; the dialog greys Controller and Level (`field_off`) for an audio track. Edits of the source track's notes rebuild the plan through `structure_changed`, as every edit does.
- **Tools and fades.** `Arrange.tool` (`TOOL_*`) is a mode of the mouse in Arrange only: `arrange_mouse_down` hands a press on a part to `tool_press` first (the last part under the pointer, so the one drawn on top), which returns `AR_TOOL_ERASE`, `AR_TOOL_SPLIT` (a snapped tick strictly inside the part) or starts `DRAG_FADE`; the trim tool is the pointer's own `DRAG_TRIMSTART` / `DRAG_RESIZE` with the handle chosen by half; the pencil makes `AR_NEW_PART_AT` on a press. The app does the editing (`tool_erase`, `tool_split`, `fade_edit`), so undo is the usual one step, and `T` is `A_TOOL_MENU`, which pops the hidden "Tool" menu up at `mouse_x/y`, as the Markers pop-up is. A fade is `Part.fade_in_us / fade_out_us` (+ `*_curve`, `FADE_LINEAR` / `FADE_EQUAL_POWER`), appended to `PAUD` after the gain; `audioplan_build` makes them `MixRegion.fade_in / fade_out` in frames (clamped to the region) and `mix_region` multiplies the envelope that already carries the click guard, so block size changes nothing. `fade_edit` does the crossfade rule: it looks for the region the fade runs into on the same track, gives both the same length held to the overlap and `FADE_EQUAL_POWER`, so no crossfade object exists, only two matching fades over regions that overlap (the mixer sums overlapping regions anyway).
- **The drag preview** (`dragpreview.h`, `dragpreview_macos.m`, `dragpreview_other.c`). SDL 2 tells the program of a Finder drag only when the file is dropped, so the Mac build wraps (or adds) the `draggingEntered:` / `draggingUpdated:` / `draggingExited:` / `performDragOperation:` of the window's class (SDL's own NSWindow subclass, `SDLWindow` in SDL 2.32.10 and `SDL3Window` in Homebrew's SDL2-on-SDL3; the KVO subclass AppKit puts in front of it is skipped) with `imp_implementationWithBlock`, each noting the pointer and the first file URL in a `DragInfo` and then doing what SDL did, so the drop still arrives as `SDL_DROPFILE`. `main.c` feeds it to `app_drop_hover` and `app_drop_preview`, which reads the WAV's header for its length; `arrange_draw` outlines the region (dotted, with the file name) from the time under the pointer, on the audio track's row or the empty row where a new track would go. Anywhere else, or if the hook finds nothing as expected, it is the older polling of the pointer (the drop line only). What is tested: everything but AppKit's own delivery (`test_drop_preview`, `--shot dropline`), and the hooks themselves: `TRAK92_DRAG_SELFTEST=1 build/trak92` sends the real window stand-ins for a drag (a pointer position and a pasteboard with a file URL) and checks what `dragpreview_get` says (`TRAK92_DEBUG_DRAG=1` prints which of the four methods the window's class had). **A real drag from the Finder has not been tried.** If SDL changes the class that takes the drag, those two variables show where to look.
- **Versions and releases.** The version is the nearest git tag `v1.2.3` (`tools/version.sh`; the default in `app.h` without one), passed to the compiler as `TRAK92_VERSION` and shown as `v1.2.3`; `build/version.txt` makes `app.c` and `main.c` rebuild when it changes. `build.yml` makes a draft release from a tag, after `test.yml` passes (README, "Releases"); the Inno Setup installer takes `/DMyAppVersion` from the same script. Publishing that draft runs `homebrew-tap.yml`, which bumps only the version and sha256 lines of `Casks/trak92.rb` in the tap repo (the cask itself, caveats included, lives there; the workflow is AKAISDS's) and pushes with a fine-grained PAT with Contents read/write on only that repo, kept as `TAP_REPO_TOKEN`.
- **The update check** (`update.h` / `update.c`, the fetch backends `fetch_posix.c` / `fetch_win.c`). At startup, once a day (`UPDATE_CHECK_PERIOD`; `update_checked` in the preferences), and by hand from the diamond menu's **Check for Updates**, GitHub's 30 most recent `/releases` are fetched and the newest published one above this build's version is the update; drafts and pre-releases do not count, matching exactly how `build.yml` publishes. The fetch is the system's command-line downloader, run in a thread of its own so nothing waits on the network: plain C has no TLS and the project has no dependencies, so `curl` answers through a pipe (wget as the fallback where a Debian or Ubuntu has no curl; on Windows `curl.exe` from System32, the process made directly with `CREATE_NO_WINDOW` because popen would flash a console). The thread writes its answer into `App.update` and sets the state last, the way the MIDI driver's thread fills the inbox, and `app_update` reads it — until the state says it arrived, the buffer is the thread's alone. **The notice offers no download of its own** (the packages are unsigned; a downloaded file would meet the same Gatekeeper or SmartScreen click-through), only the release's page, spelled out because a click that does nothing still leaves an address to read. Its notes are every release newer than the installed one, newest first, each under a heading with a rule between (one: as written); the Markdown comes out (headings' `#`s, bold, backticks; a link keeps its text and address; bullets keep a dash), and what the font cannot draw becomes one `?`. The reader of GitHub's answer is bounds-checked like the song reader: a malformed answer (a rate-limit notice, a captive portal's HTML, a truncated download) is refused, not guessed at (`test_update` fuzzes it); `test_fetch` runs the real curl against a file and the wget fallback against a stand-in `wget` on a private `PATH`, and passes with a SKIP where there is neither downloader (the CI container). `TRAK92_UPDATE_URL` points the check somewhere else for trying it by hand. What is untested: nothing of the code, but no release exists to receive yet — the first real answer arrives when `v1.0.0` is tagged — and the Windows fetch has not been run outside a build.
- **The Windows port.** Five files again (`midiout_win.c`, `midiin_win.c` on WinMM, `audiodev_win.c` on WASAPI shared mode with an event, `trash_win.c`, `fetch_win.c`) and `portable.h/.c` for the POSIX calls that differ; the Makefile picks them when `uname` says MINGW/MSYS and builds in `build/windows/`. Windows has no virtual MIDI ports, so `*_open_virtual` opens device 0 (output) or device 0 (input) rather than failing, and the sync one fails. `wav.c` maps files with `CreateFileMapping`, `fileio.c` renames with `MoveFileEx` (rename does not replace there). Paths keep forward slashes (the C runtime takes them); the file dialog treats `C:/` as a root. It can be built and run without Windows: `zig cc -target x86_64-windows-gnu` with the official SDL2 mingw development package (`SDL2-devel-VERSION-mingw.tar.gz`) and `wine`, which runs every portable suite, `test_audiodev` (Wine's WASAPI) and `--shot` (the shell scripts in the scratchpad of the session that made it are not kept; the flags are `-D_USE_MATH_DEFINES -lwinmm -lole32 -luuid -lshell32 -lpthread` plus SDL's `-lmingw32 -lSDL2main -lSDL2 -lgdi32 -lsetupapi -limm32 -lversion -loleaut32`). Under Wine the CoreMIDI-style loopbacks skip and the rest passes. `tests/check.h` carries the few POSIX shims the tests use, and helpers for what they would otherwise ask a shell for: `system()` is `cmd.exe` there, so no test calls it. Temporary files go under `test_tmp()` (there may be no `/tmp` on Windows). The dispatcher spins for the last 2 ms before a message there (0.5 ms elsewhere): a Windows sleep counts whole milliseconds and overruns, and with the shorter margin CI measured messages 0.5-1.5 ms late. `KSDATAFORMAT_SUBTYPE_IEEE_FLOAT` is defined in `audiodev_win.c` because MinGW's `ksmedia.h` only declares the KS GUIDs for `INITGUID`.
- **The Linux port.** The platform lives in three files each (`midiout_`, `midiin_`, `audiodev_` + `macos` / `linux`) and `tests/coremidi_probe.c` / `alsa_probe.c` (same function, `coremidi_works`); the Makefile chooses them from `uname` (`PLAT_*`) and puts Linux objects in `build/linux/`, `-D_DEFAULT_SOURCE` for the POSIX things macOS gives by default (`M_PI`, `DT_*`, `madvise`). `alsaseq.h` is the shared port enumeration (a port is named by its own name, or "Client Port" when that does not start with the client's); MIDI input is stamped by an ALSA real-time queue, mapped onto `clock_now()` once, so a late thread does not blur timing. The audio thread renders a period, tells the engine when it will be heard (now + what is still queued, from `snd_pcm_avail_update`), and writes it (blocking is the clock); a device that takes sixteen periods in under 40% of their time is judged not to block and the loop keeps time itself (that is how ALSA's null plug-in, a container's whole sound system, works). The "own inputs" of an output are opened only on `sysdefault:` / `plughw:` cards, never through the sound server, so that starting the program does not light the microphone. Things the Linux build found that macOS had let through (fixed): `dir_of` copying a string onto itself (glibc empties it), a `realpath` buffer under `PATH_MAX`, comparing structs with `memcmp` across padding. `tools/linux/` has the Dockerfile and `run.sh`.
- **Old macOS (checked on 10.13+ and run on 10.9.5).** `make app` builds a fat binary (x86_64 for 10.13, arm64 for 11) and the compiler's availability warnings are clean (the gate greps for them). The binary check: `vtool -arch x86_64 -show-build build/Trak92.app/Contents/MacOS/trak92` says 10.13, and `nm -m -arch x86_64` lists the only newer symbols as *weak* (the CoreMIDI event-list calls, behind `__builtin_available(macOS 11.0, *)`; before that the packet-list ones are used, and `midiout_force_legacy` tests them on a new Mac). A plain `make` also builds and passes its tests on Mac OS X 10.9.5 with Xcode 6's Apple LLVM 6 and MacPorts SDL2: `src/core/atomic_compat.h` supplies `<stdatomic.h>` from clang's atomics builtins; `clock_now` and the CPU timer use `mach_absolute_time`/`thread_info` before 10.12; QoS is skipped; CoreMIDI's UMP path is behind `TRAK92_HAVE_MIDI_UMP`; and 10.9's CoreAudio has no `AudioHardwareCreateAggregateDevice` export, so `audiodev_macos.c` creates and destroys aggregate devices through the HAL plug-in properties instead. `tests/coremidi_probe.c` and `tests/test_midiout.c` use the packet-list API on old SDKs, and the Makefile probes the compiler for sanitizer support (Xcode 6's clang has none). It has not been run on an actual 10.13-10.15 machine.
- **Output routing.** `Track.audio_out` (already in `TINF`) is a pair for a stereo track and one output for a mono one, 0 the first two; `route_of` in `audioplan.c` makes it a `MixRoute {first, single}` per plan track (and per `MonitorSource`), `mix_tracks_route` adds each track's two sides to its channels of an interleaved `out_channels` buffer (a single route adds `(l + r) * 0.7071` with the pan forced to 0, which for a centred mono track is exactly the signal), and a route that does not fit falls back to the first two at mix time, so the plan does not depend on the device. The engine takes the device's width with `audio_engine_set_outputs` and `audio_engine_render_out` (`render_in` is that with 2); the export still uses `mix_tracks_auto`, which is `mix_tracks_route` with no routes into two channels. The macOS unit's output format is all the device's channels (so the callback checks `d->out_channels`); the aggregate lists the output device first (its outputs come first, the input device's after) and a unit `kAudioOutputUnitProperty_ChannelMap` on the input bus picks the input device's channels past the output device's own. That order was wrong in the first aggregate (the input device first), which would have sent the output to an input device's own outputs.
- **Drawing and input timing.** Vsync is a Preferences switch ("Smooth screen updates (vsync)", on to begin with) and applies at once, with no restart. A frame is drawn only when something changed, or twice a second when idle, so there is no loop to pace; with vsync a drag step takes a whole refresh (16 ms against 9 ms on an M1), which is as often as the screen can show one, and the processor time per frame is unchanged (`--bench`). While a mouse button is held, the frame is drawn late in the refresh, about 5 ms before the vblank (`present_end` / `refresh` in `main.c`; `TRAK92_NOLATCH=1` turns that off), so that what is dragged is where the pointer is then and not where it was a refresh ago: the system draws the pointer itself with no delay, which is what made a dragged window feel behind it.
- **Measured (M1 MacBook Air, Retina, a 1024x768 canvas = 2048x1536 pixels).** A frame takes 0.4 ms to draw and 5.2 ms to present; a live-resize step 8.2 ms. MIDI dispatch jitter (600 events on a 1 ms grid): p99 <= 0.007 ms, max <= 0.035 ms. Player -> CoreMIDI -> input callback, end to end: worst error ~0.2 ms. (While the Python prototype still existed, its writer and this one produced byte-identical files for the demo song.)
- **The source layout.** (This map was in the README until the README was rewritten for users.) `src/core/` is the engine: it includes no SDL and no UI header, and MIDI leaves it only through a `SinkFn`.
  - *The song:* `model.c` Song / Track / Part / Note / Event, the tempo map (set, remove, look up); `bars.c` bars and beats through the time signatures (every view asks here, never ppqn * 4); `playparams.c` the Inspector's five play parameters: limits, setting, Freeze; `drummap.c` the drum map: input / output notes, channel, name; applied at play and export; `drums.c` General MIDI drum names; `arrangement.c` tracks and parts as containers: move, copy, repeat, split, glue, the clipboard; `editing.c` note edits: snap, insert, remove, transpose, nudge; `quantize.c` note values (the grids) and Over / Note-On / Iterative Quantize, Delete Doubles; `swing.c` live swing: every second step of a grid plays later, and the notes stay where they were put; `lanes.c` controller lanes: which events a lane shows, and setting, removing and ramping them; `eventlist.c` the flat event view List Edit shows, and editing a row; `logical.c` the Logical Editor: the notes of a part that match a filter, and one operation done to them.
  - *Playing it:* `scheduler.c` schedule building, metronome, the dispatcher thread; `player.c` the transport: play / stop / position, via a SinkFn; `clocksync.c` following another machine's MIDI clock: messages with their arrival times in, an estimate of where the master is out; `history.c` snapshot undo; `recording.c` pairs incoming note-ons/offs into a take (pure); `overdub.c` where a take goes: new part / overdub / replace (pure); `inbox.c` lock-free queue from the MIDI thread to the UI thread.
  - *Files:* `smf.c` Standard MIDI File read + write (bounds-checked); `mtk.c` the song format (.mtk): chunked, versioned, bounds-checked; opens either kind by content; `fileio.c` read a whole file, replace one atomically; `wav.c` WAV files: reading (memory-mapped) and writing (24-bit PCM); `audiofiles.c` the audio files of a song: the folder they live in, the open WAV for each name a region refers to, new names for recordings and imports, copying a file in.
  - *Audio:* `audioengine.c` what an audio callback does: the current plan, a cursor and a transport, filling a buffer (no locks and no allocation in render); `audioplan.c` the song's audio tracks turned into what the mixer plays, at the engine's sample rate, handed to the engine as one immutable object; `mixer.c` the mixer, pure arithmetic: gain, pan, fades, automation and duck over the plan; `peaks.c` waveform peaks for drawing audio regions (the smallest and largest sample of each block of a file); `duck.c` the duck: a track's level dips at each trigger and recovers along a curve; `audiorec.c` recording audio to disk without the audio thread touching the disk (a lock-free ring, drained by a writer thread into a 24-bit WAV); `audioexport.c` the audio tracks rendered to a WAV file offline, with the same mixer as playback.
  - *The platform parts,* one of each chosen by the Makefile: `midiout_macos.c` / `midiout_linux.c` / `midiout_win.c` MIDI output (CoreMIDI, the ALSA sequencer, WinMM: a virtual port or a named destination), `midiin_*` MIDI input: timestamps, queues, and echoes (thru), `audiodev_macos.c` / `audiodev_linux.c` / `audiodev_win.c` the audio device (CoreAudio, ALSA, WASAPI), `trash_macos.m` / `trash_linux.c` / `trash_win.c` the system Trash or Recycle Bin, and `portable.h` / `portable.c` the few POSIX calls that differ on Windows.
  - `src/` is the application and its windows, drawn by hand into a framebuffer. *The drawing kit:* `geometry.c` window <-> canvas <-> zoom rules (pure, tested); `gfx.c` framebuffer + primitives + bitmap text in two faces (pure, tested); `font.c` the Chicago-style face (generated by tools/gen_font.py from ChiKareGo2); `font_small.c` the original 5x7 face, for small text, one ASCII-art line per glyph; `screen.c` SDL window, texture, zoom, live-resize repaint; `menu.c` menu bar and pull-downs; `chrome.c` window frame, title bar, scroll bars, and the Pen (draw relative to a window); `wm.c` floating windows: z-order, drag, close, modal; knows nothing about the app; `alert.c` the modal alert: a message and up to three buttons; `prompt.c` the modal text prompt: one to six fields, typed values; `picker.c` a list of choices with OK and Cancel; `filedialog.c` the Open / Save As / Export dialog; reports an answer, the app acts on it; `cursorart.c` the pointer's shapes and the tools' pictures; `tips.c` hover help: regions registered while drawing, shown after the pointer rests; `tips.def` every tooltip's text, one line each (`tip_text.c` / `tip_text.h` turn it into a table and IDs); `beep.c` the metronome's beep: SDL audio device (the audio tracks use the platform's own device instead); `beepvoice.c` the beep's synthesis: pure, tested without a sound card; `pinch_macos.m` / `pinch_other.c` the trackpad pinch; `dragpreview_macos.m` / `dragpreview_other.c` the Finder drag preview; `manual.c` finds and opens the user manual; `update.c` the release check: GitHub's answer read (bounds-checked, as the song reader is) and the notice it brings; `fetch_posix.c` / `fetch_win.c` the one network thing: the system's curl (wget where there is none) run, and its answer read. *The windows:* `arrange.c` the Arrange window: a view over a Song (scrolling, selection, drag); reports clicks as events; `keyedit.c` Key Edit: piano roll; `drumedit.c` Drum Edit: step grid; `listedit.c` List Edit: every event as a row; `masteredit.c` Master Track: the tempo and signature changes as a list; `inspector.c` Inspector: play parameters of the selected track and part; `mixeredit.c` the Mixer; `partinfo.c` the Part Info dialog; `duckdialog.c` the Track Duck dialog; `fadedialog.c` the Region Fades dialog; `sigdialog.c` the Time Signature box; `prefs.c` the preferences file (pure, tested); `prefsdialog.c` the Preferences dialog; `keymap.c` the sets of keyboard shortcuts and which command each key is; `keysdialog.c` the Keyboard Shortcuts dialog; `progressdialog.c` a progress window for a long job. *The App:* `app.c` song + history + transport + menus + the dialog answers and the event handlers; draws into an Fb; `app_audio.c` the audio tracks in the App: the engine's plan, recording takes, writing automation with the fader; `app_parts.c` tracks, parts and the clipboard: make, delete, move, copy, glue, split, the Tools palette's actions, the Brush; `app_ports.c` choosing MIDI outputs and inputs and audio channels from the pop-up lists; `app_song.c` tempo changes, play parameters, Part Info and time signature changes; `app_drums.c` the drum map's sounds, names and velocities; `app_jobs.c` long jobs with a progress window (exports) and clearing out unused audio; `app_internal.h` what those files share (the types, the prompt and pick kinds, the functions that cross from one to another); private to the App; `demo.c` the built-in four-bar song; `main.c` event loop, CLI, --shot, --bench.
  - `tests/` has one small C program per area (`tests/check.h` is the whole harness). `tools/` has the scripts: `gen_font.py`, `md2html.py` (the manual), `fetch_sdl.sh`, `make_app.sh`, `make_dmg.sh` and `dmg_settings.py`, `make_ico.py`, `make_manual_images.sh` and `bmp2png.py`, `manual_pdf.sh`, `version.sh`, and `linux/` (the Docker check). `assets/` has the Windows icon and installer script and the Linux desktop file and icon. `docs/` has the user manual and its pictures.

