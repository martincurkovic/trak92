# Build plan: audio tracks

Status: **decisions made (section 9); phase 1 under way.** Written so the work can be done in small, testable steps. Read `NOTES.md` and `AGENTS.md`
first. The rules there (engine/UI split, snapshot undo, append-only `.mtk`, a change is done only after the full gate) apply.

## 1. What it is

Any number of **audio tracks**, alongside the MIDI ones in the same track list:

- mono or stereo (changed per track), a **volume** and a **pan** (a balance, for a stereo track), an **input** and an **output** to choose;
- **regions** (audio clips) drawn with a basic waveform and edited like MIDI parts: move, copy, trim either end, loop, split, glue, mute, delete;
- **recording** from the track's input, and **live input monitoring** (Auto / On / Off per track) through the track's volume and pan;
- no EQ, no effects, no time-stretch, no detailed audio editing; export of the audio as a WAV.

The metronome's beep moves into the same engine, so one stream carries the click, the audio tracks and the monitoring.

## 2. Architecture

    UI thread (app.c, arrange.c)        owns Song, undo, edits
         |  builds an immutable AudioPlan (regions, gains, sources) and swaps it in
         v
    core/audio*.c  (pure, no SDL, no CoreAudio)       the mixer, WAV, peaks, resampling, plan
         ^
         |  render(frames) / capture(frames)
    audio_macos.c  (CoreAudio duplex AUHAL, like midiout_macos.c)   the only platform part

Rules, in the spirit of the existing engine:

- **The audio callback never locks, allocates, reads a file it has not been given, or touches the Song.** It reads an `AudioPlan` snapshot through one
  atomic pointer (a generation counter, the old plan freed by the UI thread only after the callback has moved on). Edits while playing rebuild and swap
  the plan, as `player_resync` does for MIDI.
- **Audio data is never inside the Song** (undo replaces the whole song). A region holds a reference to an immutable audio *file* (`AudioFile`,
  reference counted, in a registry owned by the app). Recording creates a new file, so undo of a take only drops the region; unused files stay until a clean-up.
- **The mixer is pure and offline-testable:** `mix_render(plan, start_frame, frames, out)` is a function, so every behaviour (gain, pan law, loops, fades,
  resampling, monitoring sum) is tested without a sound card.
- **Position and timing.** The MIDI dispatcher keeps its `clock_now()` schedule; the engine converts a song tick to a frame with the tempo map
  (`song_seconds_at`) and starts at the same wall instant (host time), less the output latency. Each audio track has a delay (ms) like the MIDI tracks
  have, and Preferences gets an **input latency compensation** for recording.
- **WAV files are memory-mapped** (`mmap`), decoded as they are mixed (16, 24, 32-bit integer and float 32), so nothing is loaded whole and a long file costs
  no RAM. Before a play the regions' pages are touched (`madvise WILLNEED`). (If glitches show up on real use, a read-ahead thread is the next step.)
- **Sample rate.** The engine runs at the device's rate; a file at another rate is resampled (linear first). Recordings are written at the device rate.

## 3. Project folders (decision D2)

Saving creates a **project folder**, as Ableton does: `Name/Name.mtk` and `Name/Audio/`. Audio files are stored by their name relative to the `.mtk`
(`Audio/take-001.wav`).

- **Save As...** makes the folder from the name given, then writes the `.mtk` inside it and moves any audio the song has into `Audio/` (copying from the
  temporary session folder). **Save** writes in place.
- **Untitled songs** record into a temporary session folder (`$TMPDIR/miditrak-<pid>/`); the first Save As moves the audio.
- **Opening** any `.mtk` works. A song that is *not* in a project folder (an older one, or one saved loose) can have audio only after it is saved as a
  project: the first recording asks for it ("Audio needs a project folder: Save As...").
- A missing audio file opens as a region with a "missing" mark and plays silence; the song still opens. (Later: a "find file" step.)
- The `.mtk` gets an appended chunk for audio tracks and regions (file name, rate, channels, frames, offsets), append-only and hostile-input safe.

## 4. Data model (appended; MIDI songs unchanged)

- `Track` gains `kind` (MIDI, drum are today's flags; add `audio`), `audio_channels` (1 or 2), `volume` (dB, -inf..+6), `pan` (-100..100), `input`
  (device channel or pair), `output` (device channel pair), `monitor` (Auto, On, Off), `delay_ms`.
- Audio tracks hold `AudioRegion`s instead of `Part`s: `start` (ticks), `file`, `file_offset` (frames), `frames` (length in the file), `loop` (bool; repeats the
  region's content back to back), `end` (ticks, where it stops; its tick length follows the tempo map), `gain`, `mute`, `name`. Fades: a short fixed
  anti-click fade at region edges (no UI).
- **Anchored to ticks, not stretched (D3):** a region's start is a tick; its content plays at normal speed, so its length on screen changes with the tempo.
- Rules: regions move only between audio tracks of the same channel count (a mono region on a stereo track is fine, played to both sides), parts and
  regions never mix, and the editors, quantize, swing, duck and SMF export skip audio tracks.

## 5. The UI

- **Track list:** the type cell menu (MIDI / Drum / **Audio**); an audio track shows a waveform glyph; the record arm box arms it for audio.
- **Track Info pane** for an audio track replaces the MIDI rows: Type, **Mono/Stereo**, **Volume** and **Pan** (small sliders), **Input**, **Output**,
  **Monitor** (Auto/On/Off), Delay.
- **Arrange** draws regions with their waveform (peaks, from a cache built when a file is recorded or imported; zoom-aware), and the existing region gestures
  (move, copy, trim, loop handle, resize, split, glue, mute, delete) work on them.
- Import: File > Import Audio... (WAV) onto the selected audio track at the song position.
- Meters: a level meter for an armed track, so you can set the input level.
- Preferences: the device and buffer settings already there become the engine's; add an input device and the input latency compensation.

## 6. Phases (each ends with the full gate)

| Phase | Delivers | Done when |
|---|---|---|
| **0. Decisions** | this document | done (section 9) |
| **1. Pure core** | `core/wav.c` (read/write, mmap, 16/24/32/float, hostile-safe), `core/peaks.c` (min/max pyramid for drawing), `core/mixer.c` (gain, constant-power pan, mono/stereo, loops, trims, fades, resampling, summing, monitoring input) | unit tests pass, fuzzed WAV reader, no hardware needed |
| **2. Model and files** | `Track.audio`, `AudioRegion`, the registry, the `.mtk` chunk, project folders (Save As, temp session), arrangement operations (move, copy, trim, loop, split, glue, delete) for regions, undo, SMF skip | round-trip and hostile tests; every track operation keeps regions consistent |
| **3. Playback** | the AudioPlan and its swap, `audio_macos.c` output, the beep moved into the mixer, start in sync with the MIDI dispatcher, output latency, per-track delay, Preferences wiring | an audible, aligned play; offline tests of the plan and the sync arithmetic; a listening session |
| **4. Arrange UI** | waveform drawing, region editing gestures, the audio Track Info pane, the type menu, import | UI tests; menu and pane fit tests |
| **5. Record and monitor** | input capture, record into a new file, take placement, punch/cycle behaviour, monitoring Auto/On/Off, meters, input latency compensation | tests with a fake input; a recording session on real hardware |
| **6. Export and polish** | WAV export of the audio tracks, "find missing file", clean-up of unused files | tests |

Phases 1-2 are engine and file work with no UI or hardware, and are where the risk is cheapest to find.

## 7. Risks

- **R1 Real-time glitches** (page faults in the callback, a plan swap at the wrong moment): the plan is immutable, files are pre-touched, and the callback is
  tested offline by rendering at awkward block sizes and comparing with one big render.
- **R2 Sync drift between MIDI and audio:** both start from one wall-clock instant and the audio runs on the device clock; a long song may drift by the
  difference between the host clock and the device clock. Mitigation: the tick-to-frame mapping is recomputed from the engine's own frame counter, never
  accumulated from wall time.
- **R3 Monitoring latency** is the buffer size (set in Preferences) plus the device's. CoreAudio duplex on one device is the shortest path available to us.
- **R4 I cannot test audio hardware here.** The mixer, files and plan are covered offline; the device layer is thin, and the recording and monitoring phases each end in a
  session on your interface.
- **R5 Existing code that assumes tracks hold MIDI parts** (editors, drag and drop, quantize, merge, folders): a guard in each, and tests that audio tracks survive
  every track operation (move, duplicate, delete, folders, merge).
- **R6 Disk space and big sessions:** recordings are 24-bit WAVs at the device rate; a stereo take at 48 kHz is about 17 MB a minute.

## 8. Out of scope (for now)

Time-stretch and pitch-shift, fades with a UI, crossfades, effects and EQ, plug-ins, automation of volume and pan, bounce of the MIDI tracks, and more than two
channels per track.

## 9. Decisions (made with the user)

| # | Question | Decision |
|---|---|---|
| D1 | Backend | **CoreAudio duplex** (one unit, one device); the beep moves into the engine's mixer |
| D2 | Storage | **Project folder** beside which: `Name/Name.mtk` and `Name/Audio/`; temp session folder for untitled songs |
| D3 | Tempo | **Anchored to ticks, not stretched** |
| D4 | Monitoring | **Per track: Auto / On / Off** |
| D5 | Audio in memory | **Memory-mapped WAV**, decoded as it is mixed (proposed; revisit if real-time glitches appear) |
| D6 | Recording format | **24-bit PCM WAV at the device's rate** (proposed) |
