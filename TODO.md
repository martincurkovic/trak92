# TODO

What to build next, taken from *The Complete Cubase Handbook* (Weyers, 1992; the
Atari and Mac editions, the Mac version is chapter 20). Section numbers or titles in
brackets point into the book. Size is a guess: **S** an afternoon, **M** a day or
two, **L** a week.

Tick a box when the feature works *and* has a test. Keep the handbook as a behavioural
reference only: describe what Cubase does, write our own code.

## Next up (suggested, in this order)

In progress, in this order:

1. ~~Tempo / signature lane~~ (done).
2. ~~Track folders~~ (done).
3. ~~Remappable keyboard shortcuts~~ (done).

In progress: **audio tracks** (phase 1, the pure core, is done: WAV, peaks, mixer; phase 2 (model, saved file, region operations, project folder, file registry, import) is done; phases 3a-3c done: plan, engine, CoreAudio output, and playing in step with Play / Stop / Cycle / mute and solo. Still to do in phase 3: fold the beep into the engine and list the CoreAudio devices in Preferences, a per-track audio delay, and a listening session on real hardware to check the alignment with the MIDI) (any number, mono/stereo, volume, pan, input/output, waveform regions with the MIDI parts' editing, recording and live monitoring); the plan,
the decisions and the phases are in `AUDIO_PLAN.md`.

Done: the **per-track LFO duck** (Tracks > Track Duck...; the plan and what was decided are in `DUCK_PLAN.md`). The Track Info pane has a Duck row. Still to do for it: a hardware listening session on DIN gear (the loopback test only covers a virtual port), "Bake Duck to Part", an editable curve.

After those, the largest open items are Merge parts and the Toolbox, Mix / Punch cycle, Analytic / Match / Groove Quantize, input filters,
the Logical Editor and the MIDI Mixer (sections below), and the non-code decisions in `bugs.md` (licence, name, icon, Linux, Windows).

## Suggested order (history)

1. ~~Count-in, locators and cycle recording~~ (done; Mix cycle and Punch cycle remain).
2. ~~Snap value + the quantize family~~ (done; Analytic / Match / Groove remain).
3. ~~Track and part handling in Arrange~~ (done, including resize, looping and part mute; merge, the toolbox and the Inspector remain).
4. ~~Key Edit completeness~~ (done: scrolling, multi-select, resize, clipboard, velocity and controller lanes).
5. ~~Chase events and live mute/solo~~ (done).

## Done

- [x] Arrange page, transport bar, tempo typing, Click (metronome)
- [x] Recording with thru; New Part / Overdub / Replace (the book's Overdub and Replace)
- [x] Key Edit, Drum Edit, List Edit as floating windows
- [x] Standard MIDI File import / export; New / Open / Save / Save As; unsaved-change prompts
- [x] Snapshot undo; window drag/raise/modal; zoom 1-3x
- [x] Snap value and Quantize value (1/1-1/64, triplet, dotted); Over, Note-On and Iterative
  Quantize; Delete Doubles
- [x] Key Edit: scrolling, multi-note selection, group move, resize, note clipboard, info strip, velocity lane
- [x] Arrange: tracks and parts (select, drag, copy, repeat, split, glue, clipboard), scrolling
- [x] Chase events; mute and solo that change live while playing
- [x] Hover help (tooltips) on the controls of Arrange, Key, Drum and List Edit
- [x] Metronome beep through SDL audio (and the MIDI click, independently); bold enabled menu items
- [x] Part resize and looping (drag the lower / upper right corner), Unloop Parts, Mute Parts
- [x] Resizable Key / Drum / List Edit windows; Arrange zoom along time and in track height
- [x] Count-in (Off / 1 / 2 / 4 bars), left/right locators, cycle playback and cycle recording
  (one take covering the loop), click-the-ruler to move the song position
- [x] The Metronome dialog: the MIDI click's channel, notes and velocities as typed values; the prompt takes up to
  six fields, and the beep is told which beat is an accent instead of guessing from note 76
- [x] Key Edit zoom along time and in pitch rows (the front view takes the View menu's zoom), and a drag held at
  the edge of Arrange or Key Edit scrolls the view
- [x] A grid behind the parts in Arrange: dotted track lines and beats, solid bars
- [x] No drawn handles on a part: the pointer shows loop and trim over the right end; looped parts are grey after the first pass
- [x] The book's transport keys on the numeric keypad, and the last stop position on its 9
- [x] A Preferences dialog (hover help, remembered Arrange zoom, auto save), a preferences file, a backup copy on
  auto save, and the File menu's recent files
- [x] **Our own song format, `.mtk`** (chunked, versioned, forward-compatible, tested against corrupted files): Save and
  Auto save write it, Open reads it or a MIDI file by content, and Export MIDI File / Export MIDI File (One Track) write SMF. It
  holds loops, part / track mute and solo, and the locators and cue points
- [x] The drum map and Drum Tracks (Drum Edit shows the map's sounds, names and where they go), and Drum Edit's info line
  with per-hit velocity; see the List and Drum Edit section

## Transport and recording

- [x] **Metronome beep** (SDL audio, first-beat and other-beat pitch) alongside the MIDI click.
- [x] **Count-in (Precount)** [2.6]. Still to do: the book's "click while playing / recording /
  count-in only" choice. **S**
- [x] **Left and right locators** ["The locators"], shown in the transport bar and on the
  ruler. Still to do: type a position into the fields; locator combinations saved and recalled. **S**
- [x] **Cycle mode** [3.2]: playback loops between the locators, with no stutter.
  - [ ] *Mix cycle*: a take is recorded over the loop (done), but the earlier passes are not
    played back on the next pass the way the book describes. Needs a way to hand the
    dispatcher a new loop schedule at the wrap. **M**
  - [ ] *Punch cycle*: playing something replaces from that point to the right locator. **M**
- [x] **Punch in / out** [2.12.6-7]: manual (Record while playing punches in, again punches out, the song carries on)
  and automatic (the In / Out switches use the locators; Record armed with Punch In starts at the left locator).
  Still to do: the book's **Preroll** (play some bars before the punch without a click), a mark for the punch range on
  the ruler. **S**
- [x] **Solo**, and mute and solo that take effect **live** while playing ["Mute and Solo"]. Still to do:
  **recording mutes** (a track muted for the take being recorded) and saved mute configurations. **S**
- [x] **Edits take effect live** while playing: the schedule is rebuilt from the first thing not yet sent and swapped in, around the notes
  that are sounding (see NOTES). The click, cycle and locators, MIDI clock, part mute and output / delay changes carry on the same way.
- [x] **Chase events** ["Chase Events"]: starting mid-song, the last program change, bank select, controllers,
  pitch bend and channel pressure are sent first. Still to do: a choice of which kinds to chase, and resetting
  controllers on stop. **S**
- [x] **Cue points** ["Cue points"]: nine, stored with Shift+digit and jumped to with the digit, plus the
  keypad's 9 for the last stop position, and saved with the song (.mtk).
- [x] Click the ruler to move the song position.
- [x] **Follow Song** while playing.
- [x] Transport keys on the numeric keypad, from the book's table: `*` record, Enter play, 0 stop then left
  locator then bar 1, 1 / 2 locators (Shift sets), 3-8 cue points (Shift stores), 9 last stop, `/` cycle.
  The top-row digits stay the nine cue points. `(` / `)` are Shift+9/0 on a Mac keyboard, so rewind and
  fast forward remain on the transport buttons.
- [x] **MIDI clock out + Song Position Pointer** (MIDI > Clock Out; Start / Continue / Stop too).
- [x] Tempo bend (hold-to-bend buttons right of the Tempo reading, the , and . keys): the playback rate, 1% growing to 8% while held.
- [x] MIDI clock **in**, to follow another machine [chapter 17, "Synchronization"]: MIDI > Sync Input... and Sync to Clock; Play waits for the master's Start / Continue.
  Still to do: a Cubase-style choice of what happens when the master is already running (SMPTE / MTC stay out of scope).
- [x] Musical Typing: the letter keys as a piano (MIDI menu). Still to do: key-up length shown while recording.
- [x] **Tempo changes over time** ["The Master Track"]: the Master Track window lists them (add at the song position,
  edit, move, delete), the Tempo field follows the song position, all undoable and saved in the .mtk. Still to do: the book's
  Master on/off switch. **S**
- [x] **Tempo / signature lane**: a pinned lane under the tracks in Arrange (View > Tempo Lane) showing the tempo as a step graph with the
  signature changes marked, edited in place (click to add, drag to move, double-click to type, Delete). Still to do: a drag that also
  snaps to the Snap value rather than always to the beat, tempo ramps (curves between changes).
- [x] **Time-signature changes** and a live Signature field: `core/bars.c` is the one place that knows bars and beats
  (Arrange, Key / Drum / List Edit, the transport, metronome and count-in all use it), signatures are stored by bar in
  the song, saved in a `SIGN` chunk of the .mtk and as MIDI time-signature events, and edited in the Master Track window
  and from the Signature field. Still to do: markers for the changes (the tempo / signature lane, above, will show them). **S**

## Arrange: tracks and parts [chapters 2-4]

- [x] **New / delete / duplicate / move / rename track**, change a track's MIDI channel, rename a part.
- [x] **Select parts**: click, Shift-click, rubber band ["Selecting Parts"].
- [x] **Move and copy parts by dragging** (Alt to copy), snapped to the Snap value; dropping below the
  last track makes a track, and a drag held at an edge scrolls the view.
- [x] **Repeat parts** (Cmd+K) [3.10], **split** at the song position, **glue**, **new part** between the
  locators, **delete**.
- [x] **Clipboard**: cut / copy / paste parts [4.2.10]. Notes and events in the editors still need theirs.
- [x] **Scrolling in Arrange**, both ways, wheel / arrows / pages / thumbs, with Follow Song while playing,
  and while a part is dragged to an edge. **Zoom** in and out is in the View menu [2.4].
- [x] **Merge parts** (Alt-drag one onto another: notes merge at the drop position, or replace in Replace mode) ["Merging Parts"]. **M**
- [x] **Toolbox** [3.13]: pencil, eraser, scissors, trim, fade, glue, mute and zoom as clickable tools in a palette at the pointer (T), each with its picture as the cursor. Still to do: a tear-off palette as on the Mac [20.10].
- [x] **Part resize and looping** by dragging the lower / upper right corner of a part (non-destructive; Unloop Parts).
- [x] **Part mute** (Structure > Mute Parts; a muted part is still saved in a MIDI file, the mute itself is not).
- [x] **Resizable editor windows** (grow box; each kind remembers its size) and **zoom in Arrange** (time, and track height).
- [x] Arrange zoom: Zoom to Fit and Cmd+wheel (remembered in the preferences). **S**
- [x] Zoom sliders beside the scroll bars of Arrange and Key Edit; Option+wheel zooms time about the pointer, Shift+Option+wheel the heights, Shift+wheel scrolls sideways. **S**
- [x] **Move and copy tracks by dragging** in the list (Alt copies). **S**
- [x] **Inspector** [4.1-4.2]: non-destructive *play parameters* per track and part, applied at playback (and to an
  exported MIDI file), never to the stored data: Transpose, Velocity (offset), Compression (%), Length (%) and Delay
  (ticks; notes can't leave the part), typed in a floating Inspector window that follows the Arrange selection, saved
  in the .mtk, and **Freeze Play Parameters** (Structure menu) to bake them in.
  - [x] Bank select / program change / volume sent at the start of each part (the track's as a default, a part's own
    winning; heard as entered; written into the part by Freeze).
  - [x] Changes are heard live while the song plays (live edits).
  - [ ] The play parameters as part of the Track Info pane beside the track list, as in the book (the pane has the track's name, input,
    output, channel, swing and delay), and a mark in Arrange on tracks and parts that have parameters. **S** / **M**
- [x] **Merge File with audio tracks** copies the files into this project, and re-measures each region in seconds under this song's tempo.
- [x] **Audio output and buffer size** in Preferences (device by name, 32-4096 frames). The audio tracks share the output, and **Audio input** picks another device to record from (joined to the output as a private aggregate with drift correction). Still to do: more than one input device at once; the joined device is checked without streaming but not yet with a real second interface.
- [x] **Track type** changed from the type column of the track list (click it) or the Track Info pane (Type drop-down), as well as Tracks > Drum Track; going back to MIDI asks which notes to keep.
- [x] **Signature lane** under the tempo lane (tags, drag to move, Delete, double-click to edit or add), replacing the marks in the tempo lane; the View item is now Global Lanes.
- [x] **Tempo ramps**: a tempo change can glide to the next (a per-change flag, set in the tempo box or by clicking the corner handle in the lane);
  the lane draws the slope; a rubber band and Shift-click choose several changes (Delete takes them), and the lane's top edge resizes it.
- [x] **Live swing**: per track, a grid (1/8, 1/16, 1/32) and an amount in the Track Info pane; applied as the song plays, the notes stay on the grid;
  Tracks > Commit Swing writes it in. Replaced quantize-time swing. Still to do: a ghost mark in Key Edit where a swung note sounds, swing for the
  metronome and recorded thru if wanted.
- [x] **Track Info pane**: the selected track's name, input, output, channel, swing (grid and amount) and delay in a collapsible column at the left of the
  Arrange window; the transport bar runs under it, centred. Tracks have an input of their own, saved in the .mtk.
- [x] **Track folders**: collapsible groups of tracks, nested to any depth; mute and solo on a folder apply to what is in it; dragging by name moves the block. Still to do: keyboard shortcuts for in / out of a folder, closing all folders at once, folders in the Master / Inspector views.
- [x] **Part Info** [4.2.8]: kinds of events a part does not play (Cmd+I; the numeric start and end are Part Position...,
  a second menu item rather than half of one dialog).
- [x] Double-click empty Arrange space to make a part; trim a part's start by its left edge; a part dragged to the edge of
  the window scrolls the view past the end of the song.
- [ ] Ghost parts ["Ghost Parts"]; Groups and realtime groups ["Group Tracks"]. **L**, low priority.

## Key Edit ["The Key Editor"]

- [x] **Resize a note by dragging its edge.**
- [x] **Multi-note selection**: click, Shift-click, rubber band, Cmd+A; transpose, nudge, move, resize, delete,
  quantize and copy / paste work on the whole selection.
- [x] **Scrolling** both ways, and the view opens fitted to the part's notes; **zoom** along time and in pitch
  rows, and a drag at an edge scrolls the view.
- [x] **Info bar**: shows and edits length, pitch and velocity (not the position yet). **S**
- [x] **Copy / paste notes** (the note clipboard follows the front window).
- [x] **Time ruler** under the info strip: song bars and beats, the region's start and end, and loop points
- [x] **Velocity**: a velocity lane under the grid (drag the bars), typed Len / Pitch / Vel in the info strip, and a
  velocity for new notes.
- [x] **Controller display** ["The Controller Display"]: the lane shows velocity, pitch bend, channel pressure or any controller, with a pop-up
  to choose, click / drag / pencil / slope / delete. Program change, moving an event in time and selecting several are in too.
- [x] **Paintbrush**: in Key Edit and Drum Edit a stroke paints a note at every grid step; in the Arrange palette it drags out a part from bar to bar. **M**
- [x] **Tool icons as the cursors, and a key for each tool** (after Logic's toolbox): each tool's icon is drawn in the palette and is the pointer's shape while it is in hand (`cursorart.c`); with the palette open a letter picks a tool (T Pointer, P Pencil, E Eraser, I Scissors, A Fade...) and **T, T** in quick succession goes back to the Pointer. Glue, Mute and Zoom are in the palette too. **M**
- [x] **Step input** from the keyboard: play a note, it is entered and the position advances (MIDI > Step Input). Drum Edit takes it too. Still to do: entering a note length other than the Quantize value.
- [x] **Edit loop**: a Loop button in Key Edit makes Play go round that part. (Edits are already heard live while the song plays.) **M**
- [x] **Auditioning**: hear a sound when you press a piano key or a drum name. **S**
- [x] The rows of the black keys are tinted in the grid.

## Quantizing [chapter 15]

- [x] **Snap value** ["You've got the power - Snap!"] and a separate **Quantize value**, with
  triplet and dotted. Still to do: the book's number-key entry (1-7, T, .) and a pop-up on the info line.
- [x] **Over Quantize**, **Note-On Quantize**, **Iterative Quantize** (strength; the "Don't Quantize"
  window is in the engine but not yet in a dialog) and **Delete Doubles**.
- [x] **Edit Quantize dialog**: strength (0-100) and Don't Quantize (ticks) typed in a two-field dialog.
- [ ] **Analytic Quantize** (finds the grid for you: eighths and triplets in one part) and **Match
  Quantize** (use another part's timing as the grid), **Auto Quantize** while recording. **M** each
- [x] **Undo Quantize** that survives other edits (Quantize > Undo Quantize; Cmd+Z still undoes the step itself).
- [x] Quantize *lengths* (note ends) and a "fixed length" option.
- [ ] **Groove Quantize**, "your own grooves" ["Creative Groove Quantizing"]. **L**

## List Edit and Drum Edit ["The List Editor", chapter 11 "The Drum Editor"]

- [x] List Edit: **display filter** (hide event types), **insert** an event (controller, bend, pressure, program), and the
  event types it knows: controller, pitch bend (as one value), channel / poly pressure, program change. Still to do: text,
  mute and stop events, which the model does not hold ["The event list"]; shift-select.
- [x] List Edit: wheel scrolling. Still to do: shift-select. **S**
- [x] **Drum Map** [11.5]: per-sound input note, output note, channel and name, saved with the song (.mtk); a Drum
  Track flag; the map applied at play and export; converting a Drum Track back to MIDI (In / Out notes).
  - [x] **Step input** from the keyboard into the front Drum Edit (done, see Key Edit).
  - [ ] MIDI-in assignment of a sound's notes (the book's MIDI In / Ear icons). **M**
  - [ ] Per-sound quantize, the four fixed levels (LV1-4) per sound, reordering sounds by dragging, saving and
    loading a drum map on its own (a `.drm`-like file), more than one map. **S** each
- [x] Drum Edit: **info line** (sound, position, velocity) and per-hit velocity (typed in the info line; shown as the
  height of the hit); rubber-band and Shift selection of hits, Delete, Cmd+A; bars, beats and steps drawn differently; Space plays.

## Files and housekeeping ["Data Management"]

- [x] **SMF format 0 import** (split by channel) and **export as format 0** ["Standard MIDI Files"]. Still to do:
  choosing whether to split on loading, and keeping track names (format 0 has none).
- [x] **Merge file into song** (File > Import MIDI File...): a song or MIDI file's tracks added below, scaled to this song's resolution.
- [x] **Revert** to the last saved version.
- [x] **Auto save** (a backup copy every 2-30 minutes, never the document) and a recent-files list in the File menu.
- [x] **Preferences** ["Useful: the Preferences"]: a dialog for hover help, remembering the Arrange zoom and auto
  save, kept in `~/Library/Application Support/Trak92/preferences`. Still to do: default record mode, thru on / off,
  mouse speeder. **S**
- [ ] **Value entry the Mac way** [20.10]: double-click a value to type; click the
  top / bottom edge to raise / lower it (there is no right mouse button on a Mac). **S**
- [ ] **About box with free events / parts** as the book describes [20.5], a nod to the
  memory-constrained original. **S**
- [x] Chicago-style font: ChiKareGo2 (CC BY) drawn into the program as a bitmap table, the original 5x7 kept for small
  text. Still to do: non-ASCII characters (accents) in either face. **S**

## Input processing ["Special Functions", chapter 13]

- [x] **Input filter** (MIDI > Input Filter...: drop kinds of data and up to four controllers on the way in, remembered). Still to do: dropping a channel, and **input split / layer** ["Useful: the Preferences"]. **M**
- [x] **Multirecord** (Options > Multirecord: MIDI tracks arm with their A box, and one take gives each the notes of its own channel; one undo step). **M**
- [x] **Logical editor / transformer** [chapter 13] in its simplest form (MIDI > Logical Edit...: a filter by pitch, velocity and length, and one operation on the notes that match). Still to do: events other than notes, filters by position, invert and random, and presets. **L**
- [x] **MIDI Mixer** [chapter 12], first form: MIDI > MIDI Mixer, a volume fader, pan slider, Mute and Solo for each MIDI track, sent as controllers 7 and 10 and kept as the track's Volume and Pan. Still to do: recording fader moves as events, snapshots, more controllers. **L**

## Polish

- [x] **Tooltips**, as above. Still to do: tips on the menu bar items and the file dialog's buttons; the toolbox
  buttons when they exist. Options > Hover Help turns them off and on.

- [x] **Live edits**, **Undo Quantize**, **tempo bend**, **MIDI clock in and out**, **step input**, **musical typing**, controller
  lanes, List Edit's filter and insert: see their entries above.
- [x] **Remappable keyboard shortcuts**: Options > Keyboard Shortcuts... (a drop-down of Trak92, Cubase 1.x / 2.x, Ableton style and Logic style, then your own custom sets). Custom sets can be renamed and deleted. Still to do: shortcuts for more commands (folder in / out, the Key Edit tools), importing and exporting a set as a file.
- [x] **A macOS app bundle**: `make app` (universal arm64 + x86_64, macOS 10.13+ on Intel and 11+ on Apple Silicon, official SDL2
  inside, ad hoc signed, temporary icon; the older CoreMIDI calls are used where the newer ones do not exist). Still to do: a real
  icon (drop a 1024x1024 `tools/icon.png`), a Developer ID signature and notarisation (`make dmg` makes an unsigned `.dmg` of the app); trying it on a real 10.13-10.15 Mac.

## Out of scope

Chosen not to build, because they do not fit a MIDI-only, no-notation, simple tool:

- Score editor, notation, page layout and printing [chapter 16]
- SMPTE / MIDI Time Code / VITC / MIDEX synchronisation and the dongle / copy-protection
  chapters [chapters 17, 19, 20.4]
- M*ROS, the MIDI Processor and the Interactive Phrase Synthesizer (IPS) [chapters 18, 19]
- Atari-specific hardware and the Switcher; Macintosh MIDI Manager [chapters 19, 20]
- Audio, plug-ins

## Known bugs / rough edges

- [ ] A CoreMIDI `-304` can refuse a client for minutes at a time (OS behaviour; see
  README). The app retries for 2 s and then carries on silently with a message.
- [ ] The manual (`docs/MANUAL.md`) was written from the README and the menus, not from sitting at every screen: read it through at the program and correct what is wrong. (Its pictures are made by `tools/make_manual_images.sh`; run it again when a screen changes.)
- [ ] Untested on the original target hardware (old ThinkPads / Linux). There is now a Linux backend (ALSA sequencer, PCM) that builds and passes the suite in a container (`tools/linux/run.sh`); what is left is trying it on a real machine: the sequencer, a real card, PipeWire / PulseAudio, a second interface as input, and real-time priority.
- [x] **Drag preview for files from Finder** (built, but only the parts that can be tested without a real drag are: see NOTES.md "The drag preview"): show the clip's outline in the timeline while a WAV is dragged over the window, before the drop. SDL2 only reports a drop on release, so this needs a small Objective-C drag destination on the window (draggingEntered/Updated reading the file URL and its length) feeding the app.
- [x] **Audio track Input, Output and Monitor in the Track Info pane** (channel pairs for a stereo track, single channels for a mono one) and a level meter. A per-track audio delay is in the pane too (Delay row, +/-500 ms).
- [ ] **Audio, still to do:** check the monitoring and recording latency compensation against real hardware; a way to tell when macOS has refused the audio input.
- [ ] **Automation, still to do:** MIDI controller lanes in Arrange are in (the events stay in the parts); not yet drawing ramps by dragging a line, or writing them from the MIDI Mixer while playing.
- [x] **Audio ducking from audio:** a real sidechain: an audio track's duck can follow another audio track, dipping where that track gets loud (a threshold in the dialog). It was to be triggered by another audio track's level (an envelope follower) instead of a MIDI track's notes or a grid.
- [ ] **Fades, still to do:** fade handles drawn on a selected region, crossfading regions that only touch, and fades on MIDI-free "automation" of a track's volume at a region edge. More pointer shapes (the tools use the ones drawn in `cursorart.c`).

