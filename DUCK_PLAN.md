# Build plan: per-track LFO "duck" (sidechain-style volume pumping)

Status: **built (phases 1-5 except the Track Info pane row and the hardware listening session; see TODO.md).** Written so the work can be done in small, testable steps, each of which leaves the app working.
Read `NOTES.md` and `AGENTS.md` first; the rules there (engine/UI split, `song_events_tagged` is what plays, append-only `.mtk` fields, snapshot
undo) are assumed below.

## 1. What it is

A track can be told to **duck**: its level dips each time a trigger happens and then recovers along a chosen curve, the way a pad "pumps"
under a kick drum through a sidechain compressor. Miditrak is MIDI-only and has no audio, so the duck is a stream of **controller messages
(a CC) on the track's channel**, generated while playing. Per track:

| Setting | Meaning | Default |
|---|---|---|
| Amount | 0-100 %: how far the level falls at a trigger (100 = to silence, 0 = off) | 0 (off) |
| Source | what triggers a dip (see 3.2) | Off |
| Source pitch | for a track source: only this note (a kick inside a drum track), or any | any |
| Shape | the recovery curve: Hard, Pump, Smooth, Slow (see 3.3) | Pump |
| Release | how long the recovery takes, in note values (1/8, 1/4, 1/2...) | 1/4 |
| CC | the controller carrying the duck: 7 (volume) or 11 (expression) | 7 |
| Level | the full level the duck returns to when the track has no CC data of its own, 1-127 | 100 (CC7) / 127 (CC11) |

The duck is **computed from the song at play time and never stored as events**. That keeps it tempo-synced and correct after seeking,
cycling, rate bend, tempo changes and live edits, and it means nothing the user recorded is ever touched.

## 2. Why this is feasible here (what already exists)

Everything the duck needs is already a seam in the engine; the plan is mostly *one new generator plus one hook*.

- **`song_events_tagged` (`core/model.c`) is the single source of what plays.** Its only callers are `schedule_build_range` and
  `schedule_sounding` (`core/scheduler.c`); saving and SMF export go through `part_messages` / `song_part_messages`, never through it. So
  events generated *inside* `song_events_tagged` reach the player, resync, chase, per-track port routing, per-track latency, mute/solo and
  folder audibility for free, and can never leak into a saved or exported file.
- **Chase** (`add_chase`) already sends the last controller value of each channel when playback starts or seeks mid-song. A generated CC
  stream is chased the same way, so starting inside a dip starts at the right level.
- **Silenced tracks** already drop controllers (`send_item`: "silenced: no new notes, no controllers"), so a muted track sends no duck.
- **`player_resync`** (live edits) rebuilds the schedule from the song, so changing Amount or Source while playing works the way swing and
  delay changes do now.
- **Track Info pane / Track menu dialogs** (Swing, Delay, Output) are the model for the UI.
- **MIDI clock out** is the precedent for "a regular stream of small messages computed from tick positions" (`schedule_add_clock`), and it
  runs on the same dispatcher without trouble.

## 3. Design

### 3.1 Where the code lives

New pure-C module `src/core/duck.c/.h` (no SDL, no UI, like the rest of `core/`):

    /* The controller events a track's duck sends between two ticks, in tick order. */
    int duck_events(const Song *s, int track, int from_tick, int to_tick, Event **out, int *n);
    /* The level (0.0 ducked .. 1.0 free) a trigger list gives at a tick: the function the events are sampled from; exposed for tests. */
    double duck_level(const DuckCurve *c, const int *triggers, int ntriggers, double tick);

`song_events_tagged` calls `duck_events` once per track that has `duck_amount > 0` and a source, appends the events (tagged with that
track) before the sort, with a tie-break so that **a duck CC sorts after the notes at the same tick** (a trigger must never be held up by the
controllers sent beside it; the dip then trails its kick by the time it takes to send the notes of that tick, well under a millisecond; see R5).
*Built as planned in `core/duck.c` and `song_events_tagged`; the per-port message budget (`duck_min_gap`) and the restore on stop / live-off (`player.c`) are in.*

### 3.2 Triggers

1. **Grid**: every 1/4, 1/8 or 1/16 note from the song's bar structure (use `core/bars.h`, never `ppqn * 4`: signatures change).
2. **Track**: the note-ons of another track, optionally one pitch only. This is the real sidechain case; a kick lives in a drum track with
   hi-hats and snares, so the **pitch filter is required, not optional**. Compare against the pitch the track *plays* (after play parameters
   and the drum map: take it from `song_part_messages` of the source, not the raw part).
   - A **muted** source still triggers (that is how sidechain works and it lets a hidden kick drive a pad). Decided (D3).
   - Looped and flattened parts are handled for free by `song_part_messages`.

### 3.3 The level function and the curve

For a trigger at tick `t0`, the dip is `1 - amount * env(beats_since / release_beats)`, where `env` goes 1 -> 0 over the release and is one of
four fixed tables (Hard: instant, linear; Pump: instant, exponential-ish; Smooth: raised cosine; Slow: long linear). Several triggers
overlapping take the **deepest** (the minimum level), as a compressor does, rather than adding. The level is a pure function of tick
and the trigger list, so it is sampled, never stepped through, and a seek costs nothing.

The curve is expressed in **beats (ticks), not seconds**, so it follows tempo changes; only the *message rate cap* (3.4) works in seconds.

### 3.4 Sampling and the message budget (the hardware risk)

Over a USB or virtual port this is free. On a 5-pin DIN cable a 3-byte message takes about 1 ms, so a duck can crowd out notes. The
generator therefore:

- samples the curve on a grid of `ppqn/32` ticks and emits a CC **only when the 7-bit value changes by at least 2** (the ear cannot tell);
- enforces a **minimum gap of 10 ms** between a track's duck CCs (computed with `song_seconds_at`, so it holds when tempo changes);
- always emits the **first** point of a dip (the drop) and the **last** (back to full), whatever the cap says;
- targets 30-60 messages/second while a duck is active and none otherwise.

The cap is per track in the first version. The wire is shared per **port**, so Phase 5 adds an accounting pass per port (tracks sharing
an output) and measures the real effect (see section 6).

### 3.5 Channel, CC, and multiplying the track's own level

- Channel: the channel(s) of the track's own notes; if it has none, `Track.channel`.
- **The duck multiplies the track's own CC data (decision D2).** For the chosen CC the track has a base value over time: the last value of
  that CC on that channel set by the track's own parts (after play parameters), or `Level` before it sets one. The track sends
  `round(base(tick) * level(tick))`, where `level` is the duck of 3.3.
- So for a ducked track `song_events_tagged` **replaces** the track's own events of that CC (on the channels it uses) with the combined
  stream. The stream is sampled on the duck grid and **also has a point at every tick where the base changes**, so a volume ride the user
  drew or recorded still comes through, scaled, and ducks within a ride are exact. Equal consecutive values are dropped (3.4).
  Recorded data is never altered or deleted; with the duck off, the track plays as before.
- Chase needs no special case: the combined stream is in the event list, so starting anywhere sends the right scaled value.
- Edge: with CC7 (the default) a synth that is set to a quiet volume by hand will jump to `Level` (100) the moment the duck is on, because MIDI cannot
  read the synth's setting. That is what `Level` is for; the dialog says so.
- **Stop, pause and leaving a ducked range** must put the level back, or a pad stays quiet. `player_panic` only sends CC 120/123 today.
  Add a small "restore" list (track, channel, CC, base value at that moment) that the player sends through the same per-track routes on
  stop, and when Amount is switched to 0 live.

### 3.6 Data model and file format

`Track` gets: `duck_amount`, `duck_source` (0 off, 1 grid, 2 track), `duck_grid`, `duck_track`, `duck_pitch` (-1 any), `duck_shape`,
`duck_release`, `duck_cc`, `duck_base` (Level). In `.mtk`, **append** these to `TINF` (the reader already tolerates short chunks; bounds-check every value and
clamp on read; extend the fuzz test). Defaults zero = off, so old files are unchanged.

**The hard part: `duck_track` is a track *index*.** Tracks are reordered, deleted, duplicated, and moved as folder blocks
(`arrangement.c`); undo replaces the whole song. A bare index silently re-points. Plan: one helper in `arrangement.c`
(`arr_remap_refs`, same spirit as `arr_fix_depths`) called by delete, move, duplicate, move-block, merge and load: it rewrites every
`duck_track` through an old-to-new index map and turns references to a deleted track into "Off". Test each operation. (Alternative:
give tracks stable ids. More invasive; only if D5 says so.)

### 3.7 UI

Phase A (cheap): **Tracks > Track Duck...** a prompt dialog like Track Swing/Delay, using the existing multi-field prompt plus combos for
Source/Shape: Amount, Source (Off / Grid 1/4, 1/8, 1/16 / each track by name), Pitch, Shape, Release, CC. Undoable like the other track
settings. Tips in `src/tips.def`.
Phase B: a **Duck row in the Track Info pane** (`PANE_*`, one more field after Delay) showing e.g. `Duck 60% < Kick` and opening the same
dialog; check it still fits the 400-pixel-high minimum window (the menu-fit and layout tests catch this).

### 3.8 Live behaviour

`live_dirty` / `live_sync` already rebuild the schedule 0.1 s after a setting changes, so editing a duck while playing is heard without a
restart. `Amount -> 0` while playing must send the restore (3.5).

## 4. Phases (each ends with the full gate from `AGENTS.md`)

| Phase | Delivers | Done when |
|---|---|---|
| **0. Decisions** | Answers to D1-D6 below | the user has chosen; the plan is amended |
| **1. Generator** | `core/duck.c`, curves, trigger lists (grid and track+pitch), sampling and the rate cap; no hook, no UI | `test_duck` passes: curve exactness, overlap = minimum, thinning, tempo changes, looped/muted/transposed source, empty cases |
| **2. Playback** | hook in `song_events_tagged`, tie-break order, restore on stop and live-off, chase through a dip | player/scheduler tests: start mid-dip chases the right level; stop and live-off restore; muted track sends nothing; resync mid-play works |
| **3. Persistence** | `Track` fields, `TINF` append, `arr_remap_refs`, undo | mtk round trip and hostile-input fuzz; every track operation keeps or clears `duck_track`; SMF export has no duck CCs |
| **4. UI** | Track Duck dialog, tips, menu, then the pane row | UI tests (open, edit, undo, cancel), menu fit, pane layout at 640x400, README/TODO/NOTES |
| **5. Hardware** | per-port budget, measurements, defaults tuned | see section 6; numbers recorded in `NOTES.md` |
| **6. Optional** | **Bake Duck to Part** (writes the generated CCs into a controller lane to edit by hand: this also answers the earlier automation-lane question); editable curve; kick-follow with attack/hold; duck for more than one CC | only if wanted after using it |

Phases 1-3 are engine-only and can be done and tested before any UI exists, which is the main way this stays safe.

## 5. Test plan

**Unit (`tests/test_duck.c`, no SDL)**
- `duck_level`: 1.0 before the first trigger; `1 - amount` exactly at a trigger; back to 1.0 at the end of the release; monotone recovery for
  each shape; two triggers inside one release take the minimum; amount 0 and "no source" give no events.
- Sampling: values change by >= 2 between consecutive events; the first and last points are always present; no gap below the cap, also
  across a tempo change (a song with 60 -> 180 bpm); event ticks are sorted and within range.
- Triggers: grid follows a 3/4 -> 4/4 signature change; a track source with pitch filter ignores other pitches; a looped source part
  repeats its triggers; a transposed source triggers at the played pitch; a drum-map source uses the mapped pitch; a muted source still
  triggers; a source track with no notes gives no events.
- Multiply: with own CC data `64 -> 127` at some tick, the output is `round(base*level)` throughout and has a point exactly at the base change; with
  Amount 0 the combined stream equals the original CC events (same values, same ticks); a base set on another channel is untouched; no own
  data uses `Level`.
- Range: `duck_events(from, to)` over two halves equals the whole (a seek or a resync boundary neither loses nor doubles a point).

**Engine**
- `schedule_build` with a duck: CCs present on the right channel, tagged with the track, sorted after the notes at the same tick.
- Chase: start inside a dip sends the dipped value at 0 s.
- Mute: silenced track sends no duck; unmuting while playing resyncs to the right level.
- Stop / live Amount -> 0: the restore messages go out through the track's own route (a track with its own port).
- `player_resync` mid-dip with a changed amount: no stuck or doubled values.
- `.mtk`: round trip; truncated TINF; out-of-range amount/shape/cc/track clamp; fuzz still clean.
- Arrangement: delete the source track -> source Off; move/duplicate/move-block keep the reference on the same *track*; undo restores it.
- SMF export of a ducked song is byte-identical to the same song with the duck off.

**App/UI**: dialog opens, fields validate, OK is one undo step, Cancel changes nothing, the pane row shows the setting, fits at 640x400.

**Leaks / timing**: `leaks --atExit` on the new suites; the timing suites (scheduler, player, app, midiout) several runs in a row, since this adds
load to `schedule_build` (see R4).

## 6. Hardware and timing verification (the part tests cannot fully prove)

1. **Loopback measurement** (extend the existing end-to-end CoreMIDI test, `test_midiin`'s player -> CoreMIDI -> input path): play a dense
   note pattern with 4 ducked tracks on one port, with and without ducks, and compare the worst note timing error. Acceptance: no more than
   1 ms worse over a virtual port.
2. **Real DIN gear** (the user has it: Phase 5 ends with a listening session on it): the same pattern to a hardware synth through a USB-MIDI interface; listen for note
   flams and zipper noise; try 1, 2 and 4 ducked tracks on one cable. Record the highest message rate that stays clean, set the
   default cap from it.
3. **Synth behaviour**: note which of the user's synths respond to CC11, which only to CC7, and which smooth or ignore either.
   A synth that ignores both cannot be ducked; this is a limit of MIDI, not something to solve in code.

## 7. Risks

- **R1 Index references** (3.6): the main correctness risk; one remap helper, tested per operation.
- **R2 Multiplying the track's CC**: the combined stream replaces the track's own CC events on that channel, so a bug here could drop or double the
  user's volume data. Mitigations: the originals are never edited; tests compare the stream with the duck at 0 % against the original events;
  `Level` makes the no-data case explicit; the dialog explains it.
- **R3 7-bit resolution and zipper noise**: steps are audible on quiet material; the >= 2 rule trades smoothness for load. May need a
  per-track "smooth/coarse" switch after hardware tests.
- **R4 Schedule size and rebuild cost**: a 4-minute song with 4 ducked tracks is on the order of 50k extra events; `song_events_tagged`
  sorts everything and live edits rebuild every 0.1 s. Measure `schedule_build` before and after; if it matters, generate duck events
  lazily only for the range being (re)built.
- **R5 Ordering at equal ticks and latency**: the dip must land with the trigger; per-track latency shifts each track separately, so the
  *audible* alignment depends on the user's delay settings (document, do not fix).
- **R6 Stuck low**: any path that stops sending without restoring (crash, device removed, port switched mid-play) leaves a pad quiet;
  the restore on every stop path is a test target, and "Stop and Rewind" should always send it.
- **R7 Scope creep**: curve editors, multiple CCs, per-port budgets and baking are real features; they are Phase 6, after the basics
  have been used.

## 8. Decisions (made with the user)

| # | Question | Decision |
|---|---|---|
| D1 | Default CC | **7 (volume)**; 11 selectable per track |
| D2 | The track's own CC7/CC11 data | **The duck multiplies it** (3.5); added `Level` for tracks with no data |
| D3 | A muted source track triggers | **Yes** |
| D4 | Source from a track has a pitch filter | **Yes, in the first version** |
| D5 | Track references | **Index + `arr_remap_refs`** (not stable ids) |
| D6 | Shapes | **The four fixed ones**; editable curve is Phase 6 |
| D7 | Where the settings live first | **The Track Duck dialog first**, the pane row second |
| D8 | Triggers in the first version | **Track notes and the grid** |
| D9 | Hardware | **Both DIN and USB / virtual**: the per-port budget (Phase 5) is in scope, with the loopback test and a listening session |
| D10 | Bake Duck to Part | **Later, if wanted** (Phase 6) |
