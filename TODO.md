# TODO

What to build next, taken from *The Complete Cubase Handbook* (Weyers, 1992; the
Atari and Mac editions, the Mac version is chapter 20). Section numbers or titles in
brackets point into the book. Size is a guess: **S** an afternoon, **M** a day or
two, **L** a week.

Tick a box when the feature works *and* has a test. Keep the handbook as a behavioural
reference only: describe what Cubase does, write our own code.

## Next up (suggested, in this order)

1. **The Metronome dialog**: a typed dialog for the MIDI click's channel, accent and other-beat notes and velocities
   (the prompt dialog only has two fields: make it take up to six). The click is currently fixed at channel 10, notes
   76 / 77, velocities 112 / 72 (`schedule_add_clicks`, `schedule_add_precount`), and `beep_click_sink` decides "accent"
   by note 76, so the dispatcher should hand the beep a canonical accent / normal message instead. **S**
2. **Key Edit zoom** (time and pitch rows), the same stepped way as Arrange's, and scrolling when a drag reaches the
   edge of a view (Arrange and Key Edit). **S**
3. **Transport keys** from the book's keypad table, **auto save + recent files**, **preferences** (and make the
   Arrange zoom and tips-on/off part of them). **S** each
4. **Drum Map** and Drum Edit's info line / per-hit velocity. **M**
5. Then the bigger ones: tempo and time-signature changes over time, punch in / out, Inspector play parameters.

## Suggested order (history)

1. ~~Count-in, locators and cycle recording~~ (done; Mix cycle and Punch cycle remain).
2. ~~Snap value + the quantize family~~ (done; Analytic / Match / Groove remain).
3. ~~Track and part handling in Arrange~~ (done, including resize, looping and part mute; merge, the toolbox and the Inspector remain).
4. ~~Key Edit completeness~~ (done: scrolling, multi-select, resize, clipboard; velocity / controller display remain).
5. ~~Chase events and live mute/solo~~ (done).

## Done

- [x] Arrange page, transport bar, tempo typing, Click (metronome)
- [x] Recording with thru; New Part / Overdub / Replace (the book's Overdub and Replace)
- [x] Key Edit, Drum Edit, List Edit as floating windows
- [x] Standard MIDI File load/save; New / Open / Save / Save As; unsaved-change prompts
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

## Transport and recording

- [x] **Metronome beep** (SDL audio, first-beat and other-beat pitch) alongside the MIDI click.
- [x] **Count-in (Precount)** [2.6]. Still to do: the book's Metronome dialog (click while
  playing / recording / count-in only, the MIDI click's channel, notes and velocities as typed values). **S**
- [x] **Left and right locators** ["The locators"], shown in the transport bar and on the
  ruler. Still to do: type a position into the fields; locator combinations saved and recalled. **S**
- [x] **Cycle mode** [3.2]: playback loops between the locators, with no stutter.
  - [ ] *Mix cycle*: a take is recorded over the loop (done), but the earlier passes are not
    played back on the next pass the way the book describes. Needs a way to hand the
    dispatcher a new loop schedule at the wrap. **M**
  - [ ] *Punch cycle*: playing something replaces from that point to the right locator. **M**
- [ ] **Punch in / out** [2.12.6]: manual (press record while playing, again to punch
  out) then automatic between the locators. **M**
- [x] **Solo**, and mute and solo that take effect **live** while playing ["Mute and Solo"]. Still to do:
  **recording mutes** (a track muted for the take being recorded) and saved mute configurations. **S**
- [ ] **Edits take effect live** while playing (notes, parts and tracks are still heard from the next play).
  Needs the schedule rebuilt around held notes without cutting them. **M**
- [x] **Chase events** ["Chase Events"]: starting mid-song, the last program change, bank select, controllers,
  pitch bend and channel pressure are sent first. Still to do: a choice of which kinds to chase, and resetting
  controllers on stop. **S**
- [x] **Cue points** ["Cue points"]: nine, stored with Shift+digit and jumped to with the digit. Still to do: saving them
  with the song, and the book's "go to last stop position". **S**
- [x] Click the ruler to move the song position.
- [x] **Follow Song** while playing.
- [ ] Transport keys as in the book's keypad table: Enter record, 0 / Space play, 1 / 2
  rewind / fast forward, 3 / 9 left / right locator, `/` cycle, `*` record. **S**
- [ ] **MIDI clock out + Song Position Pointer**, then clock **in** to follow another
  machine [chapter 17, "Synchronization"]. **M** / **L**
- [ ] Tempo changes over time: a graphical Master Track, insert tempo and time-signature
  changes. The model already supports tempo maps; the UI edits only the first. **M** ["The Master Track"]
- [ ] Time-signature changes and a Signature field that is not static. **M**

## Arrange: tracks and parts [chapters 2-4]

- [x] **New / delete / duplicate / move / rename track**, change a track's MIDI channel, rename a part.
- [x] **Select parts**: click, Shift-click, rubber band ["Selecting Parts"].
- [x] **Move and copy parts by dragging** (Alt to copy), snapped to the Snap value; dropping below the
  last track makes a track. Still to do: the view scrolling while you drag near an edge. **S**
- [x] **Repeat parts** (Cmd+K) [3.10], **split** at the song position, **glue**, **new part** between the
  locators, **delete**.
- [x] **Clipboard**: cut / copy / paste parts [4.2.10]. Notes and events in the editors still need theirs.
- [x] **Scrolling in Arrange**, both ways, wheel / arrows / pages / thumbs, with Follow Song while playing.
  Still to do: zoom, in and out [2.4]. **S**
- [ ] **Merge parts** (drag one onto another with a modifier: notes merge at the drop position, or
  replace in Replace mode) ["Merging Parts"]. **M**
- [ ] **Toolbox** [3.13]: pencil, eraser, scissors, glue, magnifier, part-mute as clickable tools, with the
  tear-off palette as on the Mac [20.10]. (Split and glue exist as commands.) **M**
- [x] **Part resize and looping** by dragging the lower / upper right corner of a part (non-destructive; Unloop Parts).
- [x] **Part mute** (Structure > Mute Parts; a muted part is still saved in a MIDI file, the mute itself is not).
- [x] **Resizable editor windows** (grow box; each kind remembers its size) and **zoom in Arrange** (time, and track height).
- [ ] Arrange zoom: remember it in a preference, add a zoom-to-fit and zoom with the mouse wheel. **S**
- [ ] **Move and copy tracks by dragging** in the list (there are menu commands). **S**
- [ ] **Inspector** [4.1-4.2]: non-destructive *play parameters* per track and part. Each
  one applies at playback, never to the stored data:
  - [ ] Transpose, Velocity (offset), Compression (%) **S** each
  - [ ] Length (%), Delay (ticks; notes can't leave the part) **S** each
  - [ ] Program change / bank select / volume sent at the start **S**
  - [ ] "Freeze play parameters" (bake them into the data) **S**
- [ ] **Part Info** [4.2.8]: exclude event types (aftertouch, controllers...) from a
  part's playback; edit the part's start and length numerically. **S**
- [ ] Ghost parts ["Ghost Parts"]; Groups and realtime groups ["Group Tracks"]. **L**, low priority.

## Key Edit ["The Key Editor"]

- [x] **Resize a note by dragging its edge.**
- [x] **Multi-note selection**: click, Shift-click, rubber band, Cmd+A; transpose, nudge, move, resize, delete,
  quantize and copy / paste work on the whole selection.
- [x] **Scrolling** both ways, and the view opens fitted to the part's notes. Still to do: **zoom**, and
  scrolling when a drag reaches the edge of the view. **S**
- [x] **Info bar**: shows and edits length, pitch and velocity (not the position yet). **S**
- [x] **Copy / paste notes** (the note clipboard follows the front window).
- [x] **Velocity**: a velocity lane under the grid (drag the bars), typed Len / Pitch / Vel in the info strip, and a
  velocity for new notes.
- [ ] **Controller display** ["The Controller Display"]: the same lane for any controller, pitch bend and program
  change, with a menu to choose what it shows, and drawing a curve with the mouse. **L**
- [ ] **Toolbox**: pencil, eraser, scissors, glue, paintbrush (draw a run of notes). **M**
- [ ] **Step input** from the keyboard: play a note, it is entered and the cursor advances. **M**
- [ ] **Edit loop** and **realtime correction** (hear the loop while you edit). **M**
- [ ] **Auditioning**: hear a note when you click it or the piano keys. **S**

## Quantizing [chapter 15]

- [x] **Snap value** ["You've got the power - Snap!"] and a separate **Quantize value**, with
  triplet and dotted. Still to do: the book's number-key entry (1-7, T, .) and a pop-up on the info line.
- [x] **Over Quantize**, **Note-On Quantize**, **Iterative Quantize** (strength; the "Don't Quantize"
  window is in the engine but not yet in a dialog) and **Delete Doubles**.
- [x] **Edit Quantize dialog**: strength (0-100) and Don't Quantize (ticks) typed in a two-field dialog.
- [ ] **Analytic Quantize** (finds the grid for you: eighths and triplets in one part) and **Match
  Quantize** (use another part's timing as the grid), **Auto Quantize** while recording. **M** each
- [ ] **Undo Quantize** that survives other edits (ordinary undo covers the common case). **S**
- [ ] Quantize *lengths* (note ends) and a "fixed length" option. **S**
- [ ] **Groove Quantize**, "your own grooves" ["Creative Groove Quantizing"]. **L**

## List Edit and Drum Edit ["The List Editor", chapter 11 "The Drum Editor"]

- [ ] List Edit: **display filter** (hide event types), **insert** an event, and the
  event types it should know: controller, pitch bend, channel / poly pressure, program
  change, text, mute and stop events ["The event list"]. **M**
- [ ] List Edit: wheel scrolling, shift-select. **S**
- [ ] **Drum Map** [11.5]: per-sound input note, output note, channel and name, saved
  with the song; **step input**; convert between maps. **M** / **L**
- [ ] Drum Edit: **Info line** (position, velocity), per-hit velocity. **S**

## Files and housekeeping ["Data Management"]

- [x] **SMF format 0 import** (split by channel) and **export as format 0** ["Standard MIDI Files"]. Still to do:
  choosing whether to split on loading, and keeping track names (format 0 has none).
- [x] **Merge file into song** (File > Merge File...): tracks added below, scaled to this song's resolution.
- [x] **Revert** to the last saved version.
- [ ] **Auto save** and a recent-files list. **S**
- [ ] **Preferences** ["Useful: the Preferences"]: default record mode, thru on / off, mouse speeder. **S**
- [ ] **Value entry the Mac way** [20.10]: double-click a value to type; click the
  top / bottom edge to raise / lower it (there is no right mouse button on a Mac). **S**
- [ ] **About box with free events / parts** as the book describes [20.5], a nod to the
  memory-constrained original. **S**
- [ ] Bundled Chicago-style font [NOTES: Visual reference]. Needs a licence check first
  (ChicagoFLF is public domain; Apple's Chicago is not redistributable). **S**

## Input processing ["Special Functions", chapter 13]

- [ ] **Input filter** (drop aftertouch, a channel...) and **input split / layer** ["Useful: the Preferences"]. **M**
- [ ] **Multirecord** (several tracks recorded at once by channel). **M**
- [ ] **Logical editor / transformer** [chapter 13]: select events by criteria and
  transform them (transpose, scale velocity, invert, random...) with presets. **L**
- [ ] **MIDI Mixer** [chapter 12]: faders / pan / mutes that send controllers, can be
  recorded as events, with snapshots. **L**

## Polish

- [x] **Tooltips**, as above. Still to do: tips on the menu bar items and the file dialog's buttons; a preference to
  turn them off (the `enabled` flag exists); the toolbox buttons when they exist.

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
- [ ] Untested on the original target hardware (old ThinkPads / Linux): there is no
  Linux MIDI backend.
