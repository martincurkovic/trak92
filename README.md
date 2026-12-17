# Trak92

A linear MIDI and audio sequencer in the spirit of Cubase 1.x/2.x and Cubase Audio (Atari ST and 68k
Mac, 1989-1994), with a Mac System 7 look. No plugins, no notation.
Plain C11 + SDL2, for macOS, Linux and Windows: a binary under a megabyte, plus the system SDL library (the app bundle with SDL, the manual and its pictures is about 8 MB).

Trak92 (the working title was Miditrak; the 92 is the year Cubase Audio arrived). See `NOTES.md` for the goals and decisions, and `TODO.md` for what is next.

**Licence:** GNU General Public License, version 3 or later (`LICENSE`). It uses SDL2 (zlib licence) and, as a pixel table in `src/font.c`, the ChiKareGo2 typeface by Giles Booth (CC BY 4.0; the credit is in `tools/ChiKareGo2.txt` and the About box).

## System requirements

These are best guesses, from what the program is and what was measured on one machine (an M-series Mac), not from testing on old or slow hardware; the notes say which is which. Trak92 is software-rendered and small, so it asks for little.

| | Minimum | Comfortable |
|---|---|---|
| **macOS** | Intel: 10.13 High Sierra. Apple Silicon: 11 Big Sur. (The release is one universal build; checked by reading its load commands, run on macOS 26 only.) | any macOS from the last five years |
| **Windows** | Windows 10, 64-bit (x64; Arm PCs run it through Windows' own x64 emulation). A 32-bit Windows is refused by the installer. Not yet run on a real PC. | Windows 10 or 11 |
| **Linux** | A 64-bit distribution with ALSA (a sound card or the sound server's ALSA plug-in; the ALSA sequencer, `snd-seq`, for MIDI) and SDL 2.0.10 or newer. Built and tested in a Debian-based container only; the AppImage needs FUSE 2 (`libfuse2`) unless extracted. | PipeWire or PulseAudio with their ALSA layer |
| **Processor** | Any 64-bit x86 or Apple silicon processor of about 2010 or later, two cores, 1.5 GHz. | any recent one |
| **Memory** | 256 MB free. The program itself is 10 MB resident (about 60 MB counting the system's audio and graphics) and a heavy song (40 MIDI tracks of 2,500 notes, 8 audio tracks) added little; Undo keeps up to 64 copies of the song, capped at 256 MB in all. | 1 GB free |
| **Disk** | Under 30 MB for the program (the Mac app is 8 MB, the disk image 3 MB). Songs are small (a MIDI song is kilobytes); **audio is what takes room**: recordings are 24-bit WAV, about 16 MB a minute for a stereo track and 8 MB for a mono one at 44.1 kHz (more at 96 kHz), kept in the song's `Audio` folder. | a few GB free for audio projects |
| **Screen** | 640 x 448 pixels is the smallest window (the program will not shrink below it). A screen of 1024 x 768 or more is comfortable. At 2x zoom the window is at least 1280 x 896, at 3x 1920 x 1344: the program lowers the zoom on its own if the screen cannot hold it. Below about 980 pixels across, the transport bar is in two rows. Any colour depth; no particular graphics card (SDL's own renderer). | a 1280 x 800 or larger display, 1x or 2x |
| **Sound** | Any audio output the system offers (CoreAudio, ALSA, WASAPI). For recording, an input device. A MIDI interface or keyboard is optional (Windows has no virtual MIDI ports: see the Windows section). | an audio interface for low latency |
| **Input** | A mouse or trackpad (a scroll wheel or two-finger scroll helps; pinch to zoom on a Mac trackpad) and a keyboard. A numeric keypad is optional. | |

The processor figures are the least certain: on the M-series Mac the audio callback of the heavy song took under 1% of one core and an idle window about 2-4% of one, and the program draws at 30 frames a second instead of 60 when a frame costs it too much, so a slow machine shows a coarser playhead rather than stalling the sound. Nothing here has been measured on a machine below that.

## Build and run

Needs SDL2 (`brew install sdl2`) and the Xcode command-line tools.

    make              build ./build/trak92
    make test         engine + pure-logic + app tests; no window needed
    make SAN=1        UBSan on the app, AddressSanitizer on the tests
    make clean        do this after switching SAN on or off: make does not
                      track flags, and mixed objects fail to link

    ./build/trak92                         run, with a built-in four-bar demo song
    ./build/trak92 song.mtk                open a song (or a .mid: it is read, and Save makes a song of it)
    ./build/trak92 --midi NAME             send to the MIDI destination matching NAME
    ./build/trak92 --midi-in NAME          record from the source matching NAME
    ./build/trak92 --list-midi             list destinations and sources

    ./build/trak92 --shot out.bmp 640x480  render one frame to a BMP, no window
    ./build/trak92 --shot out.bmp 640x480 3   ... with menu 3 (Options) open
    ./build/trak92 --shot out.bmp 640x480 key drum list open save ask metro prefs
                                              ... with windows open: editors, the Open and
                                              Save As dialogs, the unsaved-changes alert, the
                                              Metronome and Preferences dialogs
    ./build/trak92 --shot out.bmp 640x480 key keyzoom
                                              ... Key Edit one step in along time and in pitch
    ./build/trak92 --bench                 time draw / present / live-resize steps
    make app                                 build/Trak92.app: a double-clickable universal bundle (arm64 + x86_64,
                                              macOS 10.13+ on Intel, 11+ on Apple Silicon) with the official
                                              SDL2 inside it; fetches SDL on first use
    make manual                              build/Trak92-Manual.html from docs/MANUAL.md (make manual-pdf: a PDF of it, if a
                                              Chromium-based browser is installed); make app puts it in the bundle
    make dmg                                 build/Trak92-<version>.dmg: that app and a link to /Applications in a
                                              disk image, with a background and an arrow from one to the other
                                              (not signed or notarised; the first run installs dmgbuild into
                                              build/dmgenv, which needs the network once)

By default the app offers a virtual MIDI output called "Trak92" (point a
synth at it) and a virtual input called "Trak92 in". Do not route the
output back into the input: thru would feed back.

**Multirecord.** *Options > Multirecord* (remembered in the preferences, `Prefs.multirecord`) lets the A box of a MIDI track arm it as an audio track's does (`Track.rec_arm`, runtime only, carried across Undo). A take then records on every armed MIDI track: `midi_record_tracks` lists them (the selected one if none is armed, or Multirecord is off), `drain_input` accepts what any of them takes from its input, and `finish_recording` sorts the captured messages by channel (the status byte's low nibble against the track's channel; system messages go to all) into one `Take` per track, applied inside the single `history_push` of the take. With one target it takes everything, whatever the channel, as before; the record mode applies to each track; turning Multirecord off clears the MIDI arms.

**MIDI controller automation.** In the automation view (A) a MIDI track gets the same taller row and parameter box as an audio track; the box picks a lane (`lane_auto()` in `core/lanes.c`: Volume, Pan, Mod, Expression, Sustain, Bend, Pressure, Reverb, Chorus; `Track.midi_lane`, runtime only like `auto_param`, carried across undo). The events are the part's own (`lane_set` / `lane_remove`, part-relative ticks), drawn as steps by `draw_midi_envelope`; `midi_press` / `midi_drag` in `arrange.c` make, move and (twice) delete them and send `AR_AUTO_EDIT` with `auto_edit.part`, which `midi_auto_edit` in `app.c` applies in one undo step per gesture.

**Mixer.** *View > Mixer*, or the X key (`src/mixeredit.c`, window `PANEL_MIXER`; the same key hides it): a strip for every track that is not a folder, with a volume fader, a pan slider, Mute and Solo, and on an audio track a level meter (the engine's peaks are read once a draw into `App.meter_peak`, which the pane and the Mixer share). An audio strip is the pane's fader and knob (`app_set_audio_gain`, so the automation modes apply); in a window two strips tall (190 px each) the strips go in two rows. The rest of this entry is the MIDI side: The fader and slider are the track's Volume (`PP_VOLUME`, controller 7) and the new Pan (`PP_PAN`, controller 10, appended to the PLAY chunk in `.mtk`) play parameters, so they are also in the Inspector and are sent at the start of each part (`emit_patch`); `app_mix_set` sends the controller at once and a drag is one undo step. It only reports; `app_mix_button` is the Mute and Solo of the track list. Recording fader moves is not done yet. A MIDI track's Track Info pane has the same fader and knob (`draw_midi_faders`, reusing the audio pane's DRAG_VOLUME / DRAG_PAN and `AR_TRACK_GAIN`, which `set_track_gain` hands to `app_mix_set` for a MIDI track). **Track Delay** is signed for MIDI too and shown as audio's is (later +, earlier -): the stored `Track.latency_ms` is still "how early the MIDI is sent", so the display is `-latency_ms`; the player holds a track back by (slowest - its own), so a negative number plays later than even the slowest, with no negative times to schedule.

**Logical Edit.** *MIDI > Logical Edit...* (`core/logical.c`, the handbook's chapter 13 in its simplest useful form): a pop-up chooses the operation (Delete, Transpose, Add to Velocity, Set Velocity, Scale Velocity, Scale Length, Set Length: `LogicalOp`), then a prompt (`prompt_fields_new`, numeric mode 2 so a number may begin with a minus) gives the filter (ranges of pitch, velocity and length: `LogicalFilter`) and the amount. `apply_logical` does it to the notes of the selected parts, or of the part in the front Key Edit, in one undo step (`logical_apply`; it holds values in range and says when nothing matched). `PROMPT_MAX_FIELDS` is 8.

**Input filter.** *MIDI > Input Filter...* opens the Part Info dialog's twin for what comes in: tick the kinds of data to **drop on the way in** (poly aftertouch, channel pressure, pitch bend, program change, all controllers) and give up to four controller numbers to drop on their own. A dropped message is not recorded, does not drive Step Input and is not heard through the track's output (`thru_send` reads the packed filter, `App.in_filter_bits`, as an atomic, since the echo runs on the input thread); notes are never dropped, and neither are the computer-keyboard notes of Musical Typing. It applies to every input and is remembered in the preferences (`in_filter_kinds`, `in_filter_ctl0-3`).

**MIDI outputs and inputs.** *MIDI > Output...* chooses where Play goes (a list of the system's destinations, or the virtual
"Trak92" port) and *MIDI > Input...* where recording comes from; both are remembered in the preferences, and the old
choice stays if the new one cannot be opened. A command-line `--midi` / `--midi-in` still wins for that run. **Structure > Track
Output...** makes the selected track play to an output of its own (or back to the default): each track can go to a different
synth or interface, with the channel it already has. The choice is part of the song (saved in the .mtk by the output's name, undoable),
a track with its own output names it under its name on tall tracks and in its tooltip, and what you play on the keyboard is
echoed to the selected track's output. If that output is not connected when the song plays the track is silent rather than sent
somewhere else, and it plays once the synth is plugged in and Play pressed again. Panic (stopping) reaches every output in use.

## Using it

**The user manual** is `docs/MANUAL.md`, written for someone at the program: a tour of the window, a first song, then each job
(recording, editing, audio, automation, sync) and a keyboard reference. The diamond menu's **User Manual** opens it in the system's
browser: `make manual` turns the Markdown into one self-contained page (`tools/md2html.py`, standard-library Python, no other tools),
`make app` puts that page in the bundle's Resources, and the program looks for it there, beside the binary, in `../share/doc/trak92/`
and in the folder above (a `build/` tree, so a development build finds it too). The page prints well, and `make manual-pdf`
(`tools/manual_pdf.sh`) makes a PDF of it with whichever Chrome, Brave, Edge or Chromium is installed. The manual has about thirty pictures, in `docs/images`: `tools/make_manual_images.sh` makes them with `--shot` (`tools/bmp2png.py` enlarges each by whole pixels and crops it) and they are kept in the repository, so the page embeds them and a fresh clone can make the manual without the program. Keep the manual in step with the
features: a change that adds or alters something a user does belongs in it as well as in this README.

**Hover help:** rest the pointer on a control for about half a second and a small box says what it is and how to use
it, in the manner of System 7's Balloon Help: the transport buttons and fields, the track list columns, the ruler,
parts, scroll bars, and the Key, Drum and List Edit controls. It stays while you move about inside the same control,
goes away when you click or press a key (until the pointer moves again), and is never shown while a menu is down or a
dialog is up, or through a window to what is underneath it. All the text is in one file, `src/tips.def`, one line per
tip, so it can be read through and edited without touching any code (`test_tips` checks it is complete and fits).
Options > **Hover Help** turns them off and on (it has a check mark when they are on).

**Keys:** Space play/stop, Esc stop, Home rewind, R arm, M metronome, C cycle, Q / W / E quantize,
`[` / `]` set the left / right locator to the song position,
Cmd+Z / Shift+Cmd+Z undo/redo (on Linux, Cmd is Ctrl), Cmd+N/O/S/Shift+S new/open/save/save as,
Cmd+1/2/3 zoom, Cmd+Q quit. Esc also closes a menu.

**Track Duck** (*Tracks > Track Duck...*) makes a track's level pump the way a pad does under a kick through a sidechain compressor. Trak92
on a MIDI track is a controller (volume, CC 7, or expression, CC 11) sent on the track's channels while it plays; on an audio track it dips the track's own level. Choose **Amount** (how far
the level falls, 100 is to silence), what it **Follows**: a grid (every quarter, eighth or sixteenth note) or another track's notes, with an optional
**Note** so that only the kick of a drum track triggers it (the pitch as it is played, after the drum map); the **Shape** of the recovery (Pump, Hard,
Smooth, Slow; each is drawn as a little picture of how it recovers, in the field and in its list) and its **Release** length (a note value, so it follows the tempo); and the **Controller**. The duck *multiplies* the track's own level:
whatever volume the track sets (its Inspector Volume, or controller 7 / 11 data you recorded) is scaled, and a ride you drew still comes through.
**Level** is what it returns to when the track sets none (100 for volume, 127 for expression; blank is that). A muted track still triggers a duck. The
duck is made from the song while it plays and is never stored as events, so it follows tempo changes, cycles, seeks and live edits, and a MIDI file
export does not contain it; stopping, or switching it off while playing, puts the level back. Ducks share a budget of about 120 controller messages a
second per output, so a 5-pin DIN cable keeps its room for notes; each track's samples are thinned to fit (a duck on its own output has more).

**Keyboard shortcuts** are yours to change: *Options > Keyboard Shortcuts...* lists every command with its key. Choose one and press Return
(or double-click it, or *Set Key...*), then press the key or combination you want; it is taken from whichever command had it. Delete or *Clear*
leaves a command with none. The drop-down at the top picks the set: **Trak92** (the keys above), **Cubase 1.x / 2.x** (the handbook's:
Cmd where the book says Control, S solo, Q quantize, Space and Enter to play), **Ableton style** (Cmd+E split, Cmd+D repeat, Cmd+U quantize,
Cmd+L cycle, F9 arm, 0 mute) and **Logic style** (R arm, C cycle, K click, S solo, M mute, I / O punch, Q quantize, Cmd+R repeat, Cmd+T split),
and then your own. Those four cannot be changed: changing a key in one makes a copy, "Custom 1", for your changes (*New* makes a copy by hand,
up to eight, *Rename* types a new name for one of yours, Return to keep it and Esc to leave it, and *Delete Set* removes one). The menus show the keys in force; OK keeps them, and they are remembered. The arrows,
the cue digits, the numeric keypad and `,` `.` (tempo bend) stay where they are.

**The numeric keypad** (with no editor in front) is the book's transport table: `*` begins a take where the song is
(it arms the track first) and, with the song going, punches in and out (see below); Enter plays; `0` stops, and pressed again goes to the left locator and then to
bar 1; `1` / `2` go to the left / right locator, and Shift+`1` / `2` set them there; `3`-`8` go to cue points 3-8
(Shift stores them); `9` goes to where the song last stopped; `/` turns Cycle on or off. The top-row digits keep all
nine cue points. On a Mac keyboard `(` and `)` are not keys of their own (they are Shift+9 and Shift+0), so rewind
and fast forward stay on the transport buttons.

**Transport bar** (along the bottom): return to zero, back and forward one bar, stop, play,
record-arm, Click (metronome). Click the tempo field and type a tempo (20-300);
Return commits, Esc cancels; it is undoable. The field shows the tempo where the song is, and what you type changes
the tempo change in force there (see **Tempo changes** below). In Arrange, click `A` to arm a track,
`M` to mute it, double-click a part to open Key Edit. Mute and solo (the S key, or Structure > Solo Track, on the
selected track) take effect at once while the song plays: a silenced track stops sounding immediately, nothing
restarts, and a restored one plays from its next event. While anything is soloed only the soloed tracks sound,
and a muted track stays silent even if soloed. Muted parts are dimmed, and a soloed track shows an S.

**Arrange: tracks and parts.** A part is a white block in a two-pixel frame with a one-pixel shadow; the selected ones are inverted (black, with white lettering and dashes), and a muted one is a checkerboard (inverted too when selected, its name on a white tab). A name too long for its part stops at the part's frame. On taller tracks (View > Taller Tracks) it shows its notes as dashes, as long as each note and as high as its pitch within the part. Click a part to select it (double-click opens Key Edit); Shift-click adds
or removes one; drag across empty space for a rubber band that picks every part it touches (Shift keeps
what was selected). Double-click empty space in a track to make a new blank part there: one bar long, from the bar line
the click is in, and cut short rather than overlap a neighbour (it is also in Structure > New Part, which uses the
locators). Drag selected parts to move them, snapped to the Snap value; hold Alt when you let go
to copy instead. Dropping below the last track makes a new one, and nothing goes before bar 1 or above
the first track. Up / Down choose the track and Left / Right the part (by start time) when no editor is
open; Delete removes the selected parts. The list scrolls: the wheel (sideways too), the arrows, the
page areas and the thumbs all work, a drag held at an edge of the parts area scrolls it (a part dragged there can be taken
past the end of the song, and one row below the last track), and while
the song plays the view follows it. A grid runs behind the parts so empty stretches still read as
time: a dotted line under each track, a dotted line on every beat and a solid line at the start of each bar (zoomed
far out the beats go, and the bars are the ones the ruler labels). Drag a track by its name up or down to move it (a bar shows where it will land, and the list scrolls at its edges); hold Alt as you let go to copy it, with its parts, instead. Double-click a track's name to rename it, or its
channel to change it (every note on the track moves to that channel).

| Command | Key | Notes |
|---|---|---|
| New Track | Cmd+T | at the bottom, and selected; also Duplicate, Delete, Move Track Up / Down, Rename, Channel |
| New Part | Cmd+P | on the selected track, from the left to the right locator |
| Repeat Parts | Cmd+K | asks how many; each copy starts where the one before it ends |
| Split at Song Position | Cmd+B | notes starting before the cut stay left; a held note keeps its length |
| Glue Parts | Cmd+J | joins the selected parts of each track into the earliest one |
| Tracks > Crossfade Touching Regions... | | audio regions that touch (one ends where the next begins): asks a length in ms, the earlier region runs on into its file by that much (as far as the file goes) and the overlap gets an equal-power fade out and in; no spare material: short linear fades. One undo step (`arr_crossfade_touching`) |
| Merge by Alt-drag | Alt-drag a MIDI part onto another part of a MIDI track | merges its notes and events into that part at the drop position (`arr_merge_target`: the part the middle of the dropped one lands in; `arr_merge_part`: the target grows to hold them, to the left too; Replace mode clears the range first); the source stays; one undo step. On nothing it is the ordinary copy |
| Unloop Parts | | turns a looped part's repeats into real notes (see below) |
| Mute Parts | | silences the selected parts (a dithered part is muted); choose it again to unmute. Takes effect at once while playing |
| Cut / Copy / Paste | Cmd+X / C / V | paste puts the earliest part at the song position, on the selected track |
| Select All | Cmd+A | |

They are in the Edit and Structure menus; items that cannot apply are dimmed. Every one is a single undo
step, and none does anything while recording. A structure change closes open Key and Drum Edit windows,
since they find their part by position; List Edit stays open.

**MIDI lamps:** two small lamps, **IN** and **OUT**, sit at the left of the transport bar. Each flashes for a fraction of a second (0.07 s) whenever a
MIDI message comes in from the input port or goes out to the output (playing, the click, a held piano key, or what you play
being passed through), however fast they come, so you can see that the keyboard and the synth connection are alive.

**Markers:** named places in the song. **Transport > Add Marker...** names one at the song position (a second one at the same place
renames it); it shows as a tag, a flag and its name, at the top of Arrange's ruler. Click a tag to go to its marker, drag it along the ruler to move the marker (to the Snap setting; the list stays in time order), right-click the ruler for a pop-up that adds a marker where you clicked or renames / deletes the one you clicked on, or use Go to
Next / Previous Marker. **Rename Marker...** and **Delete Marker** act on the marker the song position is exactly on (click its tag to
get there). There can be 64. They are kept with the song in the .mtk, like the locators and the cue points (no undo, and changing
them does not mark the song as having unsaved changes), and a MIDI file has no place for them.

**Song start and end:** **Transport > Set Song Start** and **Set Song End** put the song's own boundaries at the song position (an end can only go after the start, and the start before the end); **Clear Song Start/End** takes both away. They show on the ruler as a black **S** and **E** flag, with a dotted line down through the tracks. **Stop** (the rewind button, and keypad `0` once there is no left locator to go to) goes back to the song start instead of bar 1, playing stops by itself at the song end (the song may hold more after it), and **Export Audio Mix** of the whole song covers just the start to the end (locators still win when you export between them). With neither set the song starts at 0 and ends where its last part does, as before. They are kept in the .mtk like the locators (no undo).

**About:** the diamond at the far left of the menu bar is a menu, as in System 7; its one item, About Trak92..., names the
program and its version (`TRAK92_VERSION` in `src/app.h`, which the app bundle reads too) and credits the typeface.

**Musical Typing** (MIDI > Musical Typing) turns the letter keys into a piano: A W S E D F T G Y H U J K O L P are the notes from C (the
white ones on the home row, the black ones above, as on a keyboard), Z and X move the octave down and up, C and V the velocity. The
notes play on the selected track's output and go into a recording as if they came from a MIDI keyboard; Space and the digits still
work, the other letters do nothing (so Q does not quantize), and Esc or the menu item ends it, letting go of what is held. The
info strip shows `Keys C4 v100` while it is on.

**Track Info.** At the left of the Arrange window is a column of settings for the selected track, as in Cubase's Trackinfo: its **name**, the MIDI
**input** it records from, the **output** it plays to, its **channel**, its **type** (MIDI, Drum or Audio Track, the last only for a track with no parts in it; audio regions arrive with recording and import, which are still to come: a drop-down, the same one that drops from the type column of the track list), its own **swing**, its **delay** (how late its gear sounds, 0-500 ms;
the other tracks are held back to match) and its **duck** (Track Duck, below). Click a field to change it: the name, swing and delay ask for a value, and the duck opens its dialog; the input, output and channel are drop-down lists (the
input and output list what the system has; Default is the one chosen in the MIDI menu; the current one is ticked). Each change is one undo step and, while the song
plays, carries on into it. The small button at the top right of the column folds it away to a thin tab (the tab brings it back, as does
View > Track Info; it is remembered, and it folds itself away in a window too narrow to spare it). A track with an input of its own records
what arrives on that input, and you hear that input through the track's output while the track is selected; the computer's own keys (Musical
Typing) go to whichever track is selected. A track that names an input that is not connected records nothing until it is. The column stops at the transport bar, which runs under it
across the whole window with its controls centred. The same settings are
still in the Structure menu, and the play parameters (transpose, velocity, program ...) are in the Inspector window.

**Track folders.** A folder is a row in the track list with a triangle: the tracks under it, indented, are inside it. **Tracks > New Folder** makes
one around the selected track (which goes inside it); **Move Into Folder** and **Move Out of Folder** change how deep the selected track (and
what is inside it) is, within the rules that keep the list meaningful (a track goes in under the one above it, and only the last one in a
folder comes out); **Ungroup Folder** takes the folder away and leaves its tracks. Folders nest to any depth. Click the triangle to close a
folder, which hides what is in it (its parts show as a strip of grey blocks on the folder's row, so you can still see where the music is);
what is selected inside a folder you close becomes the folder. Opening and closing is part of the view and is not an undo step, but it is
saved with the song. Dragging a track by its name moves it with what is inside it, and where it lands decides what it is in: under an
open folder it goes in, beside a closed one or a track it is level with. Mute (the M box) on a folder silences everything inside it,
and Solo on a folder lets everything inside it sound (and nothing outside); a track soloed inside a folder sounds alone. Parts cannot
be put on a folder (dropped there, they go to the track below), nothing is recorded into one (the first track inside it is used), and
Delete Track on a folder deletes what is inside it too (Cmd+Z brings it all back); Duplicate Track copies the lot. A folder has no
channel or output: the Track Info pane shows its name and how many tracks it holds. In a MIDI file a folder is not a track.

**Tempo lane.** Under the tracks, pinned there while they scroll, are the global lanes (View > Global Lanes; on to begin with, and remembered), the first of them a lane that draws the
song's tempo as a step graph: a square for each tempo change and a line at its tempo until the next. It spans 60 to 200 beats a minute
(wider, in steps of ten, if the song goes outside that); the left of the lane says so, and what the tempo is at the song position. Click empty
lane to add a change at the nearest beat, with the tempo under the pointer (whole beats a minute; type the exact number with a double-click);
drag a change to move it in time and change its tempo, while the graph follows (it is one undo step when you let go; the first change stays at
the very start and only takes the tempo); click one to select it and Delete removes it (never the first); double-click one for the same box as
the Master Track window. A change can **glide** to the next instead of jumping: set "Glide to the next" to 1 in that box (the lane then draws a sloped line, and the
Master Track window shows `>` after its tempo). The tempo moves in a straight line (in beats a minute over ticks) from one change to the next; clicks, clock out, the playhead and cycles all follow it, and a MIDI file export writes it as a tempo
every sixteenth note (a file cannot glide). A change dragged in the lane keeps its glide. The small square at each **corner** of the graph (where a change's line meets the jump to the next one) is the
shortcut: click it to make that change glide, click it again to make it jump (it is solid while it glides). Press on empty lane and drag to draw a
**rubber band**: the changes inside it are chosen (Shift-click a change adds it to the chosen ones or takes it away), and Delete removes every chosen change in
one undo step (never the first). A plain click on empty lane still adds a change. Each of the two global tracks has an **arrow** at the left of its name (the same idea as the Track Info pane's tab): click it to fold the lane to a thin strip (the Tempo strip still shows the tempo where the song is), and again to bring it back; a folded lane takes no clicks, and which are folded is remembered like the pane's state. Drag the lane's **top edge** up or down to make it taller or shorter; the height is
remembered (and the tracks always keep three rows). Under it is the **Signature lane**: a tag for each time signature change (`3/4` where a bar of that signature begins; the song's opening 4/4 is
shown too). Click a tag to choose it and press Delete to remove it (never the first), double-click it for the dialog (Bar, Number of Beats typed, and Note
Value chosen from a list of the only values a beat can have: 1, 2, 4, 8, 16, 32; typing a digit finds one), or double-click empty lane to make a change at that bar. Drag a tag sideways to move its change to another bar (a dotted line shows where it will land;
it is one undo step, never to the first bar, and onto another change's bar it takes that one's place; the first change cannot be dragged). Both lanes show the same data as the Master Track window, which stays.

**Tempo bend.** Two small arrow buttons to the right of the Tempo reading (and the **,** and **.** keys) slow the playback down or speed it up
for as long as you hold them, to bring the beat in line with another player or a drummer; let go and it returns to the song's tempo. The bend
starts as a fine nudge (1%) and grows by one percent every quarter second you keep holding, up to 8%, so a small drift can be nudged and a big
one chased. The Tempo reading is the song's and does not move, and the song's tempo map is never changed. The click, the position, MIDI clock out
and what you record all follow the bent speed, and it carries on from the same place without a gap.

**Live edits.** The song need not be stopped to change it. An edit made while it plays (a note dragged or drawn in Key Edit, a part moved, a
controller drawn, a Quantize, Undo and Redo ...) is carried into the play within a tenth of a second: what has been sent stays sent, the
notes that were sounding go on and end where the edited song says (a note you deleted or cut short is ended at once), and everything after
this moment is the new song, at the right time. The position does not jump and the play does not stop, so you can drag a note while the loop
goes round and hear it move. Dragging is carried over about ten times a second, and the last change of a drag always arrives. Edits made
before the moment you are at, or the part of a note already gone by, are of course not played late. The same goes for the settings of the play
itself: switching the Click (metronome) on or off, changing its notes in the Metronome dialog, Cycle and the locators, MIDI Clock Out, part mute,
and where a track plays or how late it sounds (a track moved to another output lets go of its notes on the old one). Song edits do not apply
while recording; the click and the loop do.

**Step Input** (MIDI > Step Input) enters notes without playing in time: with the song stopped, each note you play on a MIDI keyboard (or the
Musical Typing keys) is written at the song position, one Quantize value long, with the velocity you played; a chord, keys held together, goes
in at one place and is one undo step, and the position moves on a step when the last key comes up. The left and right arrows step back
and forward (a rest) when no editor has anything selected. It goes into the front Key Edit's part, or the front Drum Edit's (a grid step long, and on by one grid step; the note is the one you play, which the drum map turns into a sound), else the selected part, else the
selected track's part under the position, else a new bar-long part. A part grows by whole bars to hold what runs past its end.

**Following a clock (MIDI clock in).** *MIDI > Sync Input...* chooses where another machine's clock arrives (a list of the system's sources, or a
virtual port "Trak92 sync" for software to send to); it is remembered. *MIDI > Sync to Clock* switches following on. While it is on, **Play
waits for the master**: press Play (or Space) and the info strip says "Clock: waiting"; when the master sends Start the song starts from the
beginning, and when it sends Song Position and Continue it starts from there, at once (if the master is already running when you press Play, it
joins in). The song then runs at the master's speed (the Tempo field shows it, and bending is off), a little faster or slower as needed to stay
in step, and it finds its place again if the two drift a sixteenth note apart. The master's Stop stops the song and leaves Play armed for its
next Start; the Stop button, Space or Esc stops and disarms. Record armed works too (the take starts with the master, with no count-in). The
song's own tempo map is ignored while following. Only the clock is listened to on this input, never notes.

**MIDI clock out** (MIDI > Clock Out, off to begin with) makes Trak92 the master for gear that follows a clock: while the song
plays it sends the timing clock (24 pulses a quarter note, through the tempo map), Start from the beginning, or Song Position and Continue
from anywhere else (and again each time a cycle goes round), and Stop when you stop. It goes to the default output. Receiving a clock
(following another sequencer) is not done.

**SMPTE time:** the right of Arrange's info strip shows the song position as time, `SMPTE hh:mm:ss:ff`, worked out through the
tempo map (so tempo changes count). Options > SMPTE: 24, 25 or 30 fps chooses the frame rate (25 to begin with; kept in the
preferences file). It is hidden on a window too narrow to fit it beside Snap and Quantize.

**Locators and cycle:** the locators mark a stretch of the song (bars 1-5 to begin with; they are
not saved in the file). Click the ruler to move the song position, or take hold of the playhead (the line) and drag it about (it follows the pointer, snapped to a sixteenth, playing or not); drag elsewhere along it to set the
locators to the beats you cover, or drag one flag on its own to move just that locator (to a beat, never past the
other). The Left and Right fields show them, and flags and a bar mark
them on the ruler. In Key Edit, click or drag along the time ruler to move the song position there too (to a sixteenth), and in Drum Edit the column heads do the same, a column at a time. Cycle (the button, C, or Transport > Cycle) loops between them: the
dispatcher repeats the pass by itself, so the loop does not stutter and cannot drift. Play starts where the
song position is, with Cycle on or off: before the loop it plays up to it and then goes round; inside it, it plays on and wraps; past it, it plays on
from there, without going into the loop. (Recording round a loop is the exception: a take starts at the loop's left end.) A loop round a silent stretch plays
too; only a song with nothing in it at all is refused. A note held
across the loop end is released at it. The Transport menu also has Go to Left / Right Locator, **Play from Last Start** (back to where playing last began, and on from there; handy after you have moved the song position) and **Play from Selection** (from the start of the selected part, the earliest if several, or the part in the front editor). Space and Return still play from where the song is.

**Zoom and window size.** View > **Zoom In / Zoom Out** (Cmd+ + / Cmd+ -) changes how much time Arrange shows (five steps out, down to 32 times the
default stretch of time, and three in; **Zoom to Fit** shows the whole song and a bar of room). The mouse zooms too: **Option** (or Cmd) with the wheel zooms the time
of what is under the pointer, Arrange or a Key Edit, about the pointer, and **Shift+Option** zooms the heights (the tracks, or the pitch rows of a Key Edit). There are
**zoom sliders** beside the scroll bars: one along the bottom of Arrange (and under the piano keys in a Key Edit) for time, and a short one at the foot of the vertical bar for the
heights; click a step or drag the thumb. **Shift with the wheel scrolls sideways** in Arrange and the Key Edit. On a trackpad, **pinching** zooms time about the pointer (with Shift held, the heights). In the View menu,
**Taller Tracks / Shorter Tracks** (Shift+Cmd+ + / Shift+Cmd+ -) changes the height of the tracks. A bigger track makes the zones at a part's
end bigger too, which helps when you are looping or resizing. With Key Edit in front the same two commands zoom
*its* time axis and its pitch rows (the piano keys get taller), so what you edit is what zooms. All of them step
through a few fixed sizes, keep what is in the middle of the view there, and stop (and dim) at the ends. Each
editor window starts at the default zoom; Arrange's is remembered for the next run when **Preferences > Remember the
Arrange zoom** is ticked (it is to begin with). Key, Drum and List Edit have a **grow box** in their lower right
corner: drag it to resize the window. Each kind of window comes back at the size you last left it.

**Resizing and looping parts.** Nothing is drawn on a part to grab: the pointer changes instead. Over the **lower** half
of a part's right end it becomes a bar with arrows, and dragging changes the part's length: what a shorter part loses is
only hidden, and comes back if you lengthen it again. Over the **upper** half it becomes a circular arrow, and dragging
makes the part longer by *repeating* it: what it held becomes the pattern, played over and over until the new end. The
first pass is drawn as the part itself and the repeats in grey, with a line where the pattern starts over. The cursor
stays as it is for the whole drag, and is the ordinary arrow over menus, windows and dialogs. Dragging a looped part's end changes how many repeats
there are (at either corner: the loop cursor shows, and the drag stops at the end of the first pass, where the loop is gone); **the line where the pattern starts over is a handle of its own** (the trim cursor over it): drag it to make the loop longer or shorter, the end of the whole part staying put, or further than the end, which pushes the end along (it is still a loop; notes cut off by shortening the loop are only hidden, and come back when you drag it out again; an audio loop can be no longer than its file). **Trimming the start of any MIDI part keeps what it cuts off** (the notes and controller events before the new start are held at the part's head, unheard and unseen, and come back when you drag the start out again; a note that was cut across comes back whole; the head is saved with the song, and is dropped from the right half when a part is split). **Trimming the start of a looped part trims the pattern** (the loop gets that much shorter or longer, and every repeat follows; an audio loop moves through its file); editing the part in Key or Drum Edit shows and edits one pass of the pattern, and every repeat follows.
The end snaps to the Snap grid, and all selected parts change together. Split and Glue turn a loop into real notes
first (so does **Unloop Parts**). A song (.mtk) keeps loops as they are; an exported MIDI file has none, so they are
written out there as the notes they play.

**The click (metronome).** Cubase's Metronome box had a Beep and a MIDIclick, and so does this. The **Beep** is a short
synthesised tone through the computer's speakers, so the metronome (and the count-in) is audible with nothing else set
up; it uses SDL's audio, so it works the same wherever SDL does, and nothing else in the program makes sound. **Click: MIDI
Note** sends the click as a note on channel 10 (76 on the first beat of a bar, 77 on the others) to whatever you have
connected, for a drum machine or a synth you can set the volume of. They are independent switches in the Options menu: use
either, both or neither. The beep is on by default (the MIDI click is, if no audio device can be opened), and **Beep
Pitch...** sets its pitch for the first beat and for the others (100-8000 Hz) and plays one to hear it. The beep goes
through a small audio buffer, so it can arrive a few milliseconds after a MIDI click. Which output it plays on, and how big that buffer is, are set in
**Options > Preferences**: **Audio output** (the beep and the audio tracks share it) lists the system's output devices (System Default first), **Audio input** is the device audio tracks record and monitor from (**Same as Output** first: the output device's own inputs, which is none on a pair of speakers; then every device with inputs), and **Buffer size** is 32 to 4096 frames with what that is in
milliseconds (256 frames, about 6 ms, is the usual; smaller is less delay and more risk of a dropout). Changing any of them moves the audio to it at once (silently); if the output will not open the default is used and you are told, and if the input cannot be used (it is not there, or cannot be joined to the output) the output's own inputs are used and you are told. An input on another device than the output is joined to it as one private device (the output is the clock, the input is drift-corrected to it, so the two interfaces need not share a clock), which is how a MacBook can play through its speakers and record from a USB interface; its latency is the input device's own, and **Recording offset** trims what is left. The choices are remembered by the devices' names, and a device that is not connected
at launch is kept in the list and the default is used meanwhile. The three rows are dimmed if there is no audio device at all. A drop-down list that holds more than it shows (the buffer sizes, a long list of outputs, Track Duck's Follow list)
has a scroll bar down its edge, as the Mac's own long pop-ups do: click its arrows or its trough, use the mouse wheel, or the Up and Down keys.

**Metronome...** (Options) types what the MIDI click sends: its channel and a note and velocity for the first beat of a
bar and for the others, five fields, with Cubase's own values to begin with (channel 10, 76 at 112 and 77 at 72). Tab
moves between the fields; values outside the ranges are brought inside them. It is a setting, not song data, so it does
not mark the song as changed and an undo does not touch it, and a change is heard from the next play. The count-in uses
the same notes. The beep has its own two pitches, so changing the MIDI click's notes leaves it alone.

**The Inspector and play parameters** (the handbook's chapter 4.1-4.2). **View > Inspector** opens a window with five play
parameters for the selected track and, beside them, for the selected part (it follows what you select in Arrange; with no
part selected the part column is dimmed): **Transpose** (semitones), **Velocity** (added to each note's), **Compression**
(a percentage of each velocity: 50 halves, 200 doubles), **Length** (a percentage of each note's length) and **Delay**
(ticks; negative pushes earlier). They change what is *played*, never what is stored, so you can always take them off
again: 0 is Off. Click a value and type (Return applies, Esc gives up, Tab moves across, Delete sets it to Off); the arrow
keys choose a value. A track's set and a part's add (transpose, velocity, delay) or multiply (the percentages). Notes
stay inside their part: delay one past either end and it is not played; a note transposed off the keyboard is not played;
velocities stay between 1 and 127 (compressed first, then offset) and a note is never shorter than a tick. A Drum Track
applies them before its drum map. Every change is one undo step, and made while the song plays it carries on from where
it is. A saved .mtk keeps them with the notes untouched; an exported MIDI file holds what the song plays, since it has no
play parameters of its own. **Structure > Freeze Play Parameters** makes them permanent: the selected parts (or, with none
selected, the whole selected track) are rewritten as what they play, with loops written out and anything they would not
play dropped, and the parameters are turned off; it sounds exactly the same. Freezing some parts of a track bakes in only
their own parameters and leaves the track's set in force for all of them (it turns off only when every part of the track is
frozen together).

**Part Info** (Structure > Part Info..., Cmd+I) lists kinds of data the selected parts do not send when they play: poly
aftertouch, channel pressure, pitch bend, program change, every controller, and up to four single controllers by number.
Nothing is deleted: the part still holds them and they come back when the box is unticked, and the filter is saved in the .mtk.
It applies to playing and to an exported MIDI file, not to Freeze, which skips a part whose filter would hide the patch it
bakes in. **Structure > Part Position...** types a part's start and end as bar, beat and tick (the notes stay where they are
in the part; a shorter part hides what is past its end), refusing an end that is not after the start.

Below those five, the Inspector has **Bank**, **Program** and **Volume**: what a part sends to the instrument as it starts, so
a part (even an empty one) can change the patch and the level. The track's values are the default for all its parts, and a
part's own value for any one of the three replaces the track's for that part (a part can override just the volume). They are
sent at the part's very first tick, ahead of everything else there and not delayed by Delay: Bank Select (two controllers,
0 and 32, the bank number split into its two halves, 0-16383), then Program Change (numbered 1-128 as instruments show them),
then Volume (controller 7, 0-127), on every channel the part's notes use (the track's channel for a part with no notes yet).
Start the song in the middle of a part and the program, bank and volume it should be in are sent first, as for any controller.
Entering a value sends it at once, so you can hear the patch as you pick it. Unlike the others, 0 is a real value here, so
Delete turns one Off. A saved MIDI file holds them as ordinary events, and Freeze Play Parameters writes them into the part
as events (a part keeps the track's if only some parts are frozen, with its own after them, so its own wins).

**Tempo and time signature changes.** A song can change tempo and time signature as it goes. **View > Master Track**
(Cmd+M) lists the changes in time order, one row each: its position (bar.beat.tick), what it is (Tempo or Signature) and
its value. The first of each kind is the song's own start and can be edited but not removed. Choose a row with the
arrows, Return (or a double-click) edits it, Delete removes it. **View > Add Tempo Change...** and **Add Signature
Change...** add one at the song position; clicking the **Signature** field in the transport bar adds a signature change
at the bar the song is in. A tempo is typed as a bar, a beat of that bar and the tempo (20-300); changes sit on beats, and
one more at the same place replaces it. A signature is typed as a bar, the beats in a bar (1-32) and the note a beat is
(1, 2, 4, 8, 16 or 32: 3/4 is 3 and 4, 6/8 is 6 and 8). A signature starts at a bar line, so changing one moves the bar
lines after it and never a note. The Tempo and Signature fields show what is in force where the song is, and typing a tempo
changes the one in force there. Everything follows the signatures: the ruler and grid in Arrange, the ruler and beat lines
in Key Edit, the bar numbers and beat lines in Drum Edit, the positions in List Edit, the transport's bar buttons, and the
metronome and count-in (a click on every beat of the bar's signature, accented on the first: three in 3/4, eighth-notes
in 6/8). Every change is one undo step; made while playing, it carries on from where the song is. Saved in the .mtk, and
in a MIDI file as standard tempo and time-signature events (a signature read part-way through a bar takes effect from
that bar's first beat). Not yet: a graphical tempo curve, and markers on the Arrange ruler for the changes.

**Cue points:** with no editor open, Shift+1 to Shift+9 store the song position as cue point 1-9 and the plain digit
jumps there, carrying on playing if the song is (the keypad's 3-8 do the same for cue points 3-8). They show as
numbered flags at the foot of the ruler. Like the locators they are saved with the song (a MIDI file has no place for
them, so one opened from a MIDI file, and a new document, start without any).

**Recording:** arm with R or the red button (the A box picks the track), press Space,
play, press Space again. Where the take goes is Options > Record:

- **New Part**: every take becomes its own part.
- **Overdub** (default): the take is added to the part under the playhead.
- **Replace**: notes that start inside the recorded range are removed first, then the take
  is added. Recording nothing over a range erases it, so silence is a valid take. A note
  that starts before the range and sustains into it is left alone; controllers are never erased.

Incoming notes are echoed to the output (thru), so you hear yourself.

**Count-in:** Transport > Count-in: Off / 1 / 2 / 4 bars of click before a recording starts, at the
tempo in force there (the Info shows COUNT while it runs). Plain playback has none. A note played
less than a beat before the song starts is kept and lands on the first beat; earlier ones are dropped.

**Punch in and out** (the book's chapter 2.12.6-7). *By hand:* play the song (not recording), and press **Record** (the
button, or keypad `*`) where you want to start: a take begins right there, with no restart and no count-in, and the
song keeps playing. Press Record again to punch out; the song still carries on, and you can punch in again, as often as
you like. The take is the Record mode's (New Part / Overdub / Replace) and covers exactly from where you punched in to where
you punched out (Replace erases only that stretch), and a note still held when it ends is cut there. Stop ends a take at
the song position too. *Automatically:* the **In** and **Out** buttons in the transport bar (under "Punch"; Transport >
Punch In / Punch Out; the keys `I` and `O`) use the locators. With **Punch In** on, playing from before the left locator
records from the left locator onward (the Info shows PUNCH while it waits; what you play before it is never kept, and
stopping before the locator records nothing, not even an empty Replace); with Record armed and Punch In on, play starts *at*
the left locator, after the count-in. With **Punch Out** on, a take ends by itself at the right locator and the song carries
on (Punch Out alone, with Record armed, records from where play starts to the right locator). Switch both on and playing
from the start records exactly between the locators. The switches are settings (they are not saved with the song) and hold
still while a take is under way. While **Cycle** is on, the locators are the loop and punching does not apply: recording
round a loop works as below. Not yet: the book's Preroll (hearing the song for some bars before the punch, without a
click), Punch Cycle, and a mark for the punch range on the ruler.

**Recording while cycling:** every pass goes into one take, which covers the whole loop however far
in you started. A note held across the loop end lasts to the end of the loop. Overdub, Replace and
New Part apply when you stop, as usual.

**Files** (File menu): New, Open, Save, Save As, Export. A song is saved in Trak92's own format, **.mtk**, which keeps
everything a MIDI file cannot: parts and their loops, part, track and solo state, the locators and the cue points
(and whatever is added later; see NOTES.md for the layout). **Open** reads songs and Standard MIDI Files alike, by what
the file contains, not by its name. A MIDI file opens as an unsaved song: its name is shown in the title, Save asks for
a name (proposing the same one with `.mtk`, beside the original) and never writes over the MIDI file, and Revert is
dimmed, since there is nothing saved yet to go back to.

The dialogs are drawn by the app, in the same System 7 style as everything else. Click selects, double-click opens a
folder or file; Return answers the heavy-outlined button, Esc cancels. Cmd+Up goes to the enclosing folder, Cmd+Down
enters the selected one. Open: type a letter to jump to a file, Backspace goes up a folder. Save As: type the name
(".mtk" is added if you leave it off; only songs are listed); choosing an existing file asks before replacing.
Open lists songs and MIDI files, and the wheel scrolls.

**Project folders.** Save As makes a folder of the song's name and saves the song inside it: naming a song `Tune` in `Music` writes `Music/Tune/Tune.mtk`, with
its audio files in `Music/Tune/Audio/` (a song is "in a project" when its folder has its own name; saving again with the same name, or Save, writes in place, and
Save As from inside a project proposes a place beside it, not inside it). Audio is stored by its name relative to the project, so the folder can be moved or copied whole. An
untitled song keeps its audio in a temporary folder that Save As moves into the new project (and that is removed when you quit without saving). An older song saved on its
own, outside a project folder, opens and saves as before, until it has audio: Save then becomes Save As, to give it a project folder.

**File > Clean Up Audio Folder...** (projects only) lists the WAV files in the project's Audio folder that no region uses, **nor does any snapshot in the undo history** (`unused_audio` looks through the current song and every past and future state), asks, and moves them to the system Trash: `core/trash.h`, `trash_macos.m` (NSFileManager `trashItemAtURL`, so Finder's Put Back works) and `trash_linux.c` (the freedesktop home Trash: `files/`, a `.trashinfo` in `info/`, a numbered name when one is taken; a file on another disk is left and reported). `App.trash` is the hook tests replace. **File > Import Audio...** lists WAV files (16, 24 and 32-bit and float, mono or stereo, any sample rate), copies the chosen one into the project's Audio folder and puts it on a
new audio track of its own (named after the file, mono or stereo to match it), as a region at the song position, as long as the file is in ticks at the tempo there. It is one undo
step. An audio region cannot be dragged out past the end of its file, nor its start back before the file's start (a looped one can repeat for as long as you like). **Drag a WAV from Finder onto the window** to do the same where you let go: dropped on an audio track's row it goes on that track at the time under the pointer (to the Snap
setting), anywhere else on a new track. While you drag, a dotted line in the timeline shows where it would start and the audio track it would go on is framed (no frame: a new track); SDL cannot say how long the file is until it lands, so the outline of the clip itself comes only when you let go. (A dropped song or MIDI file opens as before.) Regions draw their waveform (the quietest to the loudest sample under each pixel column); on a
short row it is the whole block with the name on a tab, and with View > Taller Tracks the name has its own line above it. The audio plays with the song, through the audio output chosen in Preferences, started on the same instant as the MIDI (Play, Stop, a start in the middle, Cycle, mute and solo all
work; a count-in is waited through). The Track Info pane of an audio track shows its Type, **Chan** (Mono or Stereo: click to change; a stereo file on a mono track is mixed down to one channel), a **pan knob** (drag up and down, two
steps a pixel; double-click for the centre; mono sources pan at constant power, stereo ones as a balance) and a **level meter** beside the fader on its scale (one bar for a mono track, left and right bars for a stereo one: the loudest sample each side, after the fader and pan, with the peak held for a moment and a lamp above that lights if it reached full scale; it falls back when the song stops) and a **volume fader** (-inf to +6 dB; drag the thumb, or click anywhere on the
fader to bring it there; double-click for 0 dB), each change one undo step and heard at once. Its **In** row lists Default, None and the audio device's inputs (one at a time on a mono track, pairs on a stereo one: "Input 3", "Inputs 3-4"); its **Mon** row sets input monitoring, Auto, On or Off: On always sends the input through the track's fader and pan, Off never does, and Auto does it for the track you record on (the selected one) while the song is not playing back. Every audio track's meter shows what it puts out; when its input is not being heard and nothing is playing it shows the level coming in instead, before any fader, so that a recording level can be set. The first time the input is used, macOS asks for permission to use the audio input (Trak92 is a built .app: System Settings > Privacy & Security > Microphone lists it). Its Out row chooses Default or None (no input: nothing records on it; no output: it is silent); the device's own channels come with recording. A MIDI track's Input and Output lists have a **None** too: with no input nothing played or typed reaches it, with no output what it plays goes nowhere. **File > Export Audio Mix...** renders the audio tracks to one stereo 24-bit WAV (the whole song, to the end of the last region), and **Export Audio Mix Between Locators...** only from the left locator to the right one. It is the same mixer as playback, run offline as fast as it goes (a few seconds for a song), at the audio device's sample rate (44.1 kHz with none), and it is what you would hear: muted tracks and tracks silenced by a solo, and tracks whose output is None, are left out, faders, pans, mono/stereo and the region fades are in. The MIDI tracks are not in the file (your instruments play those), which you are told once; The mix is measured first, before anything is written. If it goes over full scale you are asked what to do: **Stop** the export, **Clip** it (what is over is cut off, and you are told how far over it was) or **Normalise** it (all of it is lowered just enough to fit). **Options > Normalise Audio Export**, when ticked (and remembered), instead scales every export so that its loudest sample is at full scale, a quiet mix up and a loud one down, and asks nothing. Both are dimmed while there is no audio region. A render that takes more than 0.4 s shows a **progress window** (what it is doing, a bar, Cancel or Esc): the export calls `app_job_progress` from inside `audio_export`, and `main.c` gives the app a pump (`App.pump`) that draws a frame and hears events while it works (the window is modal, so only it answers; a quit request cancels the job and is put back to be heard afterwards). Cancel removes the half-written file and tells nothing; a short export never shows the window. The same two hooks (`job_begin` / `job_end`, `app_job_progress`) are there for any other long job.

**Automation of volume and pan.** **View > Show Automation** (or **A**) makes the tracks taller (48 pixels, so the envelopes have room; the height comes back when the view is turned off, `arrange_set_auto_view`) and draws, over every audio track's row, the envelope of its parameter, which each audio track chooses itself with the **box under its name** (Volume or Pan: `Track.auto_param`, a view setting that is not saved or undone, carried across Undo): a line through the points you have made, with a small box on each (a track with no points shows its own fader or pan as a dotted line). While it is on, a click on an audio track's row edits the envelope instead of its clips: a click on empty row **makes a point** there (its time to the Snap setting, Shift to leave it free; its height is the value: volume from +6 dB at the top to off at the bottom, pan from right at the top to left at the bottom), and dragging carries on moving it; a click on a point **takes hold of it** (it cannot pass its neighbours); **double-click it or press Delete** to remove it. Between points the value goes in a straight line (volume in dB), before the first and after the last it holds; the small **S-curve button** beside the Auto row of the Track Info pane (black while on; one undo step) joins the points with a **smooth curve** instead (`Track.auto_smooth`, bit 5 of the audio-flags byte; a monotone cubic, `core/autocurve.h`, so it passes through every point and never swells past the two it runs between), which the envelope view, the fader readout, playback and export all follow. Each gesture is one undo step. Points are tied to song time (ticks), so they follow tempo changes, and are saved with the song. Playback, the meter and **Export Audio Mix** all follow the envelope, and while a parameter has points the track's fader or knob shows the envelope's value at the playhead (with an "A") and is not set by dragging it: delete the points to hand it back. A duplicated track keeps its points, and **an audio region takes the points under it along**: moved, copied (Alt-drag, Copy and Paste), repeated (Repeat Parts) or cut, its volume and pan points in the span it covered go with it (`AutoSlice` in arrangement.c; what the destination had in that span is replaced), and deleting a region deletes them. **Writing it by playing:** each audio track has an **Auto** mode (Read, Touch, Latch, Write; `Track.auto_mode`, bits 3-4 of the audio-flags byte of `TINF`; it is the Auto row that replaced the Type row of the audio pane, since a track's type is also in the track list's type column). With the song playing and a mode other than Read, a fader or knob press starts a *session* (`TouchSession` in `app.c`) that keeps what is written (a point at most every tick, the latest value in a tick) apart from the song: the control sets the track's own value as usual (heard at once) and `Track.auto_live` makes the plan ignore the lane meanwhile, so no snapshot of the undo history is ever half a pass. The pass is merged into the lane as one undo step (`touch_merge`): the old points before the first touch, an anchor so the old line holds up to it, what was written, then for **Touch** (at release) a point half a second on at the old line's value and the old points after it, for **Latch** and **Write** (at Stop, `touch_finish_all`) the held value to the end of the pass and the old points after it; points on the line between their neighbours (to 0.1 dB or 1 % of pan) are dropped. **Write** sessions begin at Play for every track in that mode. Undo, Redo and a change of mode end the passes first.

**Fade handles.** A selected audio region shows a small white square at each end of its fades (`fade_handle` in arrange.c: where the fade ends, at the top of the region; the corner when there is none); with the pointer, dragging one sets that fade as the Fade tool does (`begin_fade_drag`: the same drag, the same `AR_FADE` events and undo step).

**Tools (press T).** **T** (or View > Tool Palette) opens a small palette at the pointer with ten tools, each with its picture (`cursorart.c`, drawn in the menu by `menu_add_icon` and used as the pointer's shape); the one you pick stays in hand, shows as the pointer's shape over the tracks and is ticked in the palette, until you pick another (**Pointer** puts the ordinary behaviour back). **With the palette open a letter picks the tool** (T Pointer, P Pencil, E Eraser, I Scissors, R Trim, A Fade, G Glue, M Mute, Y Zoom, B Brush: handled in `handle_key` before the keymap, so they mean this only while the palette is open), and a second **T** is the pointer: **T, T**. **Glue**: a click on a MIDI part joins it with the next part on its track (as Glue Parts does for a selection). **Mute**: a click mutes the part or unmutes it. **Zoom**: a click zooms time in about it (Alt-click out); a drag across the tracks zooms to fit the span. **Brush**: a drag along an empty stretch of a MIDI track makes one part, from the nearest bar to the nearest bar (`brush_span`; a click is one bar; it stops at the next part). In Key Edit and Drum Edit **B**, or the Brush button in the info strip, is the brush for notes: a stroke puts a note (a hit, in Drum Edit) at every grid step it crosses, at the pitch under the pointer (`KD_BRUSH`), one undo step. **Pencil**: a click on empty row of a MIDI track makes a part there (the bar, as a double-click does). **Eraser**: a click on a part deletes it. **Scissors**: a click on a part cuts it there, to the Snap setting (Shift for free), as Split does. **Trim**: a drag from anywhere on a part trims its nearer end (the left half the start, the right half the end), never moving the part or looping it. **Fade**: on an audio region, a drag from the left half sets its **fade in** and from the right half its **fade out**, to the Snap setting; a fade shows as a line across the region (straight, or curved for an equal-power one). With several regions under the pointer a tool takes the one on top (the later one). Each is one undo step. **A** shows or hides the automation view. Both keys are commands in the Keyboard Shortcuts dialog (Trak92 and Logic presets).

**Text fields.** A field that is offered with text in it (the file dialog's name, the Track Duck numbers, a keyboard set's name, as the prompts and Preferences already did) shows it highlighted when you start: the first key you type, or Backspace, replaces all of it; after that, keys edit as usual. Tab to a field highlights its text again.

**Fades and crossfades.** An audio region has its own fade in and fade out (on top of the 2 ms click guard it always has), kept as a length of time so that a tempo change leaves it alone, never longer than the region, and saved with the song. When a region begins inside an earlier one, the Fade tool dragged on the later region's start is a **crossfade**: the two get the same length, held to the overlap (so it can never be longer than the overlap), and an equal-power curve, which keeps the loudness constant while one comes up and the other goes away; dragging it back to nothing makes them plain again. The same holds for dragging the earlier region's fade out into a later one. A split region keeps the fade in on its first half and the fade out on its second. **Typed lengths and curves:** the **Fade** row of an audio track's Track Info pane (it reads `in / out` in milliseconds, for the first selected region) opens **Region Fades**: the fade in and fade out of every selected audio region, each a length typed in milliseconds (0 is none, never longer than the region) and a curve chosen from a list, each drawn as a little picture: **Linear**, **Equal power** (a quarter sine: what a crossfade uses), **Fast** (loud early: a fade in jumps up and eases, a fade out holds and drops at the end), **Slow** (the other way about) and **S-curve** (gentle at both ends). A fade out is its curve run backwards. The mixer, the export and the line drawn on the region all use the one function (`mix_fade_shape`). The Fade tool keeps the curve chosen there when it drags a length (taken to nothing the fade is plain again), and a crossfade is always equal power. One undo step; OK with nothing changed is none.

**Output channels.** The audio device is opened with all its output channels (up to 32), and an audio track's **Out** list in the Track Info pane offers what the device has: **Default** (the first two outputs, panned as before), **None**, and then, for a **stereo** track, each further pair (**Outputs 3-4**, 5-6...), and for a **mono** track each output on its own (**Output 1**, 2, 3...), which plays the signal as it is on that one output with no pan. A track set to an output the current device does not have plays on the first two (a song moves between interfaces). The In box now says what is picked too (**Input 3**, **Inputs 3-4**). Metering, **Export Audio Mix** and the Preferences are unchanged: an export is still one stereo mix of every track, whatever each is routed to. On macOS a separate Audio input device is now joined with the output's own channels first, so the output channels are the output device's. Linux opens all of a card's channels only for a card of its own (`plughw:` / `sysdefault:`), and two through a sound server.

**Phase and ducking on an audio track.** The **Inv** button beside Chan in an audio track's Track Info pane inverts its phase (polarity): every sample is turned upside down before the fader, for a microphone that fights another (it is black while on, one undo step, saved with the song, and it turns the monitored input over too). The **Duck** row opens the same Track Duck dialog as a MIDI track's, and the track's *gain* dips at each trigger and recovers along the shape and release you chose, in the mixer, so playback, the meter and the audio export all have it (it multiplies the fader or its automation). It follows a grid or a MIDI track's notes (an audio track has no notes, so it is not in the Follow list), and the Controller and Level rows, which are for MIDI, are greyed out. The dips come from the song's notes and tempo map, so they follow tempo changes. Not yet: triggering from an audio track's own level (a real sidechain).

**A sidechain from audio.** An audio track's Track Duck can follow **another audio track** (the Follow list holds the audio tracks for an audio track, and not for a MIDI one, which cannot hear audio): `audio_triggers` in audioplan.c reads the source's waveform summary (`af_peaks`) in 5 ms steps, counts a rise past the threshold (the Note field turns into **Threshold**, dB below full scale, `Track.duck_threshold`, an appended byte of `TINF`; 0 is 24) as a trigger (not again within 50 ms, the clip's gain counted, a muted source still triggers), and the dips are the existing ones: the same amount, shape and release, as frames.

**Audio track delay.** The **Delay** row of an audio track's Track Info pane (or Structure > Track Delay...) plays the track up to 500 ms later, or earlier if negative (`Track.audio_delay_ms`, an appended `i16` in the audio-flags block of `TINF`): `audioplan_build` shifts the track's regions by that many frames, so playback and Export Audio Mix both follow it, and a region that now starts before the song begins plays from the middle of its file (the mixer takes a negative start). One undo step.

**Recording:** select an audio track with an input (the Track Info pane's In row), arm Record as for MIDI (the Record button), and play: the track takes what the audio device hears, from the instant the song's position starts to move (after the count-in; with Cycle on, one pass of the loop) until Stop, into a 24-bit WAV in the project's Audio folder (a temporary one for an untitled song, moved in at Save As), written by a thread of its own so the audio callback never waits for the disk. A dotted block grows along the track while it records. Stop puts the take on the track as a region, one undo step, beginning where the song did and **entered by the device's round-trip latency plus the Recording offset in Preferences** (in milliseconds, negative to move it later), so what you played in time lands in time; the front of the file is kept, and the region's start can be dragged back out to see it. If the disk cannot keep up you are told how much is missing. **Several tracks, and punching.** The A box of an audio track **arms** it (a dot; filled once Record is armed): every armed audio track records on one press, each from its own input into its own file (the selected one if none is armed), and a selected MIDI track records at the same time, the whole take being **one undo step** (`finish_recording` builds the MIDI part and each audio region inside one `history_push`). Which tracks are armed is `Track.rec_arm`: runtime only, not saved, carried across Undo by `undo_redo`. The engine has `AUDIO_REC_SLOTS` recorders, each with a window of song frames (`audio_engine_record_attach_window`) and the frame its first sample was (`audio_engine_record_start`), so **Punch In / Out** (by the locators, or by hand while the song plays) record just that stretch for audio too, and the region starts at the next tick after that frame with the file entered by the fraction of a tick. In **Replace** mode the audio under the take goes first (`arr_clear_audio_range`: regions across the edges are cut, those inside removed); New Part and Overdub lay it over. Not yet: the metronome beep through the same stream. **Import MIDI File** (Merge File) of a song with audio tracks copies the files its regions play into this project's Audio folder
(under new names, one copy per file), so nothing depends on the other project staying where it is; a region starts at the same tick but lasts as long in seconds under this song's
tempo; a file that cannot be copied leaves its regions silent and you are told how many.

**Export MIDI File...** saves a copy as a Standard MIDI File (format 1: a tempo track and a track per song track) and
**Export MIDI File (One Track)...** as format 0 (the tempo map and every track merged, in time order, into one track), which many
hardware players want. An export asks before replacing a file like Save As does, but it is a copy: the document keeps
its name and its unsaved-changes state. A MIDI file cannot hold loops, mutes, solo, the locators or the cue points, so
loops are written as the notes they play and the rest is left out (format 0 also has no track boundaries or names).
**Format 0 on the way in:** opening one that uses several channels gives a track per channel ("Channel 3"; "Drums" for
channel 10) so you can work on them separately; format 1 tracks are read as they are, whatever channels a track mixes.

**Import MIDI File...** (a MIDI file, or a song) adds its tracks below the current ones, as one undo step: the song's own tempo map
stays, a file with a different resolution is scaled so its music keeps its timing, and nothing is asked about unsaved
changes since nothing is thrown away. **Revert** goes back to the last saved version of the open file (after asking),
and is dimmed for an untitled song or one with no changes.

Anything that would throw away unsaved changes (New, Open, Quit, a file dropped on the
window) asks first: Save / Don't Save / Cancel. A dialog is modal: the menu bar, Arrange and
every key but the dialog's are out of reach. Undoing back to the saved state still counts
as changed (the safe way to be wrong).

**Preferences...** (Options) has these settings: **Hover Help** on or off, **Remember the Arrange zoom**, **Reverse the
scroll direction** (the wheel and trackpad scroll the other way, in Arrange and in the editors), **Play starts from the last start
position** and **Play starts from the selection** (they change what the Play button, Space and Return do: back to where playing
last began, or to the start of the selected part, which wins when both are on and something is selected; recording is not
affected) and
**Auto save** every 2-30 minutes (0 turns it off). They are kept in a plain text file,
`~/Library/Application Support/Trak92/preferences`, together with the recent-file list; with no home directory
none of it is written. **Auto save** writes a backup copy of a song with unsaved changes to the same folder
(`Backup.mtk`), never the document itself and never clearing its changed state, so it can be opened like any other
song after a crash. The **File** menu lists the last five files opened or saved; choosing one asks about unsaved
changes first, as Open does.

**Snap and Quantize** are two separate settings, as in Cubase, each a note value from 1/1 to 1/64
with a triplet or dotted modifier (the two exclude each other). Both are shown in the Arrange info
strip. **Snap** (the Snap menu) is where the mouse puts things: the grid in Key Edit (drawn as dotted
lines when it is wide enough to read), the length of a note you draw, how far the arrows nudge, List
Edit's - / +, and Drum Edit's columns (kept between an eighth of a beat and two beats). Everything
scales with the file's resolution (ppqn). **Snap > Auto (Follows Zoom)** replaces the value with the finest division
(from a whole note down to a 32nd) that is still at least 12 pixels wide in the view you are using, so zooming in gives finer
snapping and zooming out coarser; Arrange and each Key Edit follow their own zoom, and Drum Edit's columns and List Edit's nudge
keep the Snap value. Picking a value, Triplet or Dotted turns Auto off. **Snap > Off** stops everything snapping (the grid is still drawn from the value chosen, and a new note is that long); **hold Shift while you drag** parts, notes or markers to move them without snapping, whatever the setting (a Shift-press on a part or note still adds it to the selection, and a Shift-click that does not move it takes a selected one back out). Whatever the snap is, Arrange draws its divisions in the
grid as faint dots once they are 8 pixels apart, so zooming in shows more of them. **Quantize** (the Quantize menu) moves notes to the Quantize
value; it works on the selected notes in Key Edit (or the whole part if none is selected), the part in
Drum Edit, or otherwise the selected part in Arrange (every part of the track if none is):

| Function | Key | What it does |
|---|---|---|
| Over Quantize | Q | every start to its nearest line; a chord (starts within about a 64th) moves as one onto the same line |
| Note-On Quantize | W | each start to its own nearest line; a chord can be pulled apart |
| Iterative Quantize | E | each start moves Strength % (50 or 100 from the menu, anything from Edit Quantize) of the way, so repeating it closes in without arriving |
| Quantize Lengths | | every note's end to its nearest line (a note never ends before it starts); starts stay put |
| Fixed Length | | every note exactly one Quantize value long |
| Undo Quantize | | puts back the notes an Over / Note-On / Iterative Quantize moved, to where they started, even after other edits (a note you have changed since is left alone; it is kept while the song is open, not saved) |
| Delete Doubles | | of notes with the same pitch, channel and start, keep the longest |

**Edit Quantize...** (Quantize menu) types the Iterative strength (0-100 %, not only the 50 and 100 presets in the menu) and
"Don't Quantize": notes already within that many ticks of a line are left alone. Tab moves
between the fields.

**From the info strip:** the **Rec**, **Snap** and **Quantize** fields along the top of Arrange are pop-up menus: click one and its
choices drop from it (record mode New Part / Overdub / Replace; the Snap menu; the Quantize menu with its values and strength), so
none of them needs a trip to the menu bar.

**Swing** is live, and per track. In the Track Info pane a track has a **Swing** grid (No swing, 1/8, 1/16 or 1/32 note) and an amount (50-74 %; 50 is
straight, 58 a light shuffle, 66 the triplet feel). As the song plays, every second step of that grid is pushed later: time inside each pair of steps is
stretched, so the second step begins at the amount you chose and the pair still ends where it did, and a note between the lines moves smoothly with it.
The pairs start at each bar line (so a bar of an odd number of steps leaves its last step alone). The notes themselves do not move: Key Edit, Arrange and
List Edit keep showing and editing the straight grid, and Quantize puts notes on straight lines. Choosing a grid for a track that does not swing starts it at
58 %; setting an amount for one with no grid gives it sixteenths. It affects playback only: recording, step input, the metronome and thru stay straight,
and an exported MIDI file has the straight notes (as it does for the Inspector's play parameters). A duck that follows a swung track dips when its notes are
heard. **Tracks > Commit Swing** (for the selected track; available while it swings) writes the swing into the notes and events (a part's repeats are
written out first, a note's start and its end both move, so a note that ends on a swung line is longer) as one undo step, and the track then plays straight.
It is saved with the song and shows in the track's tooltip. A song from before live swing keeps a track's swing as sixteenths.

**Structure > Track Delay...** sets, for the selected track, how many milliseconds (0-500) its gear takes to sound: a synth or interface that
sounds late. The track with the slowest gear is sent on time and the others are held back to match, so everything is heard together, and
the song position (the playhead, the metronome's MIDI click, and what you record against it) runs that long after the first message, so
what you hear lines up with it. It is saved with the song and undoable, and shows in the track's tooltip. 0 for all of them is no change.

**Structure > Track Swing...** types the selected track's swing amount (the Swing box in the pane does the same).
None of the quantize functions change note lengths. Each is one undo step (Cmd+Z is also the book's "Undo Quantize"), and
does nothing, and leaves no undo step, if no note would move.

**Key Edit** is a piano roll for one part, with an info strip along the top (the selected note's position, length,
pitch and velocity; a count when several are selected) and scroll bars. It opens showing the part's notes, and
scrolls in both directions (wheel, sideways wheel, arrows, page areas, thumbs; the view follows the song while it
plays).
- The wheel zooms and scrolls here as in Arrange (Option, Shift+Option, Shift), and it has the same two zoom sliders by its scroll bars.
- View > Zoom In / Zoom Out and Taller / Shorter Tracks zoom this window when it is in front: more or less time
  across, and taller or shorter pitch rows. A drag held at an edge of the grid scrolls it, in time and in pitch.
- Notes that touch (four 16ths in a row) are drawn with a one-pixel gap of grid between them, so each one can be seen.
- Double-click empty grid to draw a note; it is made when you let go of the second click, so dragging from empty grid
  draws a rubber band instead, which selects every note it touches (Shift keeps what was selected). Double-click a note,
  on its body or either end, to delete it.
- Click a note to select it; Shift-click adds or removes one; Cmd+A selects them all and Esc clears.
- Drag a note to move it, snapped to the Snap value. Everything selected moves together by the same amount
  and stops at the edges (tick 0, pitch 0 and 127). Hold Option while you start moving them to drag copies instead: the originals stay, the copies are what is selected afterwards, and it is one undo step. Drag either end of a note to change its length (the pointer becomes the trim cursor there): the right end moves the end,
  the left end moves the start with the end staying put. With several selected they all change by the same amount. Each is
  one undo step.
- Click a piano key, or slide over the keys, to hear it for as long as the button is held (on the channel the part's notes use;
  through the drum map on a Drum Track), and the same for a sound's name in Drum Edit (the held name goes grey too). The held key turns grey (its note name stays
  readable), so you can see it sounding.
- Arrows transpose (Shift: an octave) and nudge the whole selection; Delete removes it.
- Cmd+C / X / V copy, cut and paste notes (pasted at the song position, spaced as they were, and left selected).
  While Key Edit is in front the Edit menu is about notes; otherwise it is about parts.
- Q / W / E quantise the selected notes, or the whole part if none is selected.
- **Time ruler:** under the info strip, in the song's own bars and beats (a part that starts at bar 3 reads 3, 3.2, ...).
  The white stretch is the region that plays; a flag marks its start and another its end, and past the end the ruler
  goes grey. For a looped part the editor shows one pass of the pattern, so the white stretch ends at the loop point,
  marked with a repeat sign (a double bar with two dots). **Drag the start flag** to trim the part (what is before the new start is
  kept out of sight, and comes back if you drag the flag out again; the notes keep their place in the song) or **the end flag** to set its length (what is past it is only hidden), both snapped
  to the Snap value, with a dotted line showing where the flag will land. Each is one undo step and the editor stays open. Anywhere
  else the ruler only shows time.
- **Velocity lane:** under the grid, one bar per note at its start, as tall as its velocity (grey in an outline when the note is
  selected). Click a bar to set its velocity at that height and drag up and down; the other selected notes change by
  the same amount, so a selection keeps its shape (nothing goes below 1 or above 127). Notes that start together (a
  chord) share a bar position and are edited together. One press-and-drag is one undo step. Hold **Alt** and drag along the lane to draw
  with a pencil (every bar the pointer crosses takes the height under it), or **Alt+Shift** to draw a straight slope from where you
  pressed to the pointer (the bars in between lie on the line); both act on every note in reach, not just the selected ones, and
  a stroke is one undo step. Drag the strip's top edge
  up or down to make the lane taller or shorter (the grid gives up or takes back the room; it is a view setting, not an edit).
- **Black-key rows:** the rows of the black keys are tinted light grey across the grid, so the piano keys line up with it by eye. A double-click on a part of a Drum Track opens Drum Edit, not Key Edit.
- **Controller lanes:** click the lane's name (Vel, with a small arrow) to choose what it shows: **Velocity**, **Pitch Bend**, **Channel
  Pressure**, **Program Change**, a named controller (Mod Wheel, Breath, Volume, Pan, Expression, Sustain, Reverb, Chorus) or **Other Controller...** by
  number. The others show the part's events of that kind, any channel, as a bar each at the event's time (a bend's bars hang from the
  middle, which is its centre, and stick to it when you are close). Click empty lane to make an event at the nearest snap step, on the
  track's channel, and drag to set its value; click a bar (within a few pixels) to grab it instead, and drag it sideways to move it in whole snap steps (it stays put if another event is already on that step); the selected ones are grey in an
  outline and **Delete** removes them. **Shift**-click a bar to add it to the selection or take it out, **Shift**-drag over empty lane to select
  a time range, and drag any selected bar to move them all together (values by the same amount, time by whole steps; the move stays put if
  it would leave the part or land on another event); **Esc** lets go. **Alt** and drag draws freehand (an event on every snap step the pointer crosses) and **Alt+Shift**
  lays a straight ramp from the press to the pointer, which you can lengthen or shorten while you hold the button. A stroke is one undo
  step. They are ordinary events in the part: they play, are filtered by Part Info, and are saved in the .mtk and
  in a MIDI file like any other.
- **Typed values:** in the info strip, click Len, Pitch or Vel and type a number (digits, Backspace; Return applies,
  Esc or a click elsewhere gives up). It applies to every selected note; Pitch only when exactly one is selected.
  With nothing selected the Vel field reads "New Vel" and sets the velocity of the notes you draw (default 100). The **Loop** button at the right end of the strip (`KeyEdit.loop`) makes Play go round that part (`loop_bounds` in app.c: an editor's loop is 2, the cycle 1, and it wins) from the part's start, leaving the song's Cycle and the locators alone; turning it off or closing the editor ends it (`app_edit_loop_changed`).

**The drum map and Drum Tracks** (the handbook's chapter 11.5). **Tracks > Drum Track** marks the selected track (a
**D** in the track list's C column) as a Drum Track, and its parts play through the song's *drum map*: a list of
sounds, each with an **input note** (the pitch the track's notes are stored with, and the sound's row in Drum Edit), an
**output note** and **channel** (what is actually sent; the channel may be "as recorded"), and a **name**. So a kit can
be moved to another instrument by changing the output notes alone, and the recorded notes are never touched. A sound's
row shows where it goes (`>62 ch3`) when that is not where it was recorded. In Drum Edit, double-click a sound's name,
or use **Tracks > Drum Sound...**, to set its three numbers, and **Name Sound...** to name it; a new Drum Track starts
with the standard General MIDI kit, which **Standard Drum Map** puts back. Changing a sound's *input* note moves the
notes that used it on every Drum Track, so none are orphaned; two sounds cannot share an input note. Switching Drum
Track off asks whether the parts should keep the notes they were recorded with (**In Notes**) or the notes the map
sends (**Out Notes**); a saved or exported MIDI file always has what the track plays, since a MIDI file has no map.
The map and the flag are saved in the .mtk song. One map per song, as in Cubase. (Not yet: step input from the
keyboard, per-sound quantize, the book's four fixed levels per sound, reordering sounds.)

**Editors** (View menu, or double-click a part for Key Edit; every edit is one undo step):

| Editor | How |
|---|---|
| Key Edit | described above |
| Drum Edit (Cmd+D) | click a cell to move the cursor there (a click on a hit also selects it; Shift adds or takes one out), double-click it to add or remove a hit (as in Key Edit); drag over the grid for a rubber band that selects the hits it touches (Shift keeps what was selected), Cmd+A selects every hit, Esc lets go, Delete removes the selected hits in one step (selected hits are grey in an outline); arrows move the cursor, Return toggles (Space plays, as in Key Edit). The vertical lines tell bars (black, two pixels), beats (black) and steps inside a beat (grey) apart. One row per drum sound, one column per step; the core kit is always shown, or on a Drum Track the sounds of the drum map. The info line shows the sound, the position and the velocity of the hit at the cursor (click the velocity to type one); a hit's block is as tall as its velocity |
| List Edit (Cmd+L) | the wheel scrolls (three rows a notch, and the list stays where you left it until you press a key or click), arrows move, a digit starts editing the column (Return commits, Esc cancels), Delete removes the row, - / + nudge it one grid step, **N** adds an event (a pop-up asks: controller, pitch bend, channel pressure or program change; it lands at the selected row's time, in its part, on the track's channel, with its value column ready to type), **F** or a click on the KIND heading chooses which kinds of row to show (notes, controllers, pitch bend, pressure, program change, other; ticked is shown). A pitch bend's D1 is its one 14-bit value (8192 is the centre) |

## Layout

    src/core/        THE ENGINE. No SDL, no UI includes.
      model.c          Song / Track / Part / Note / Event, tempo map (set, remove, look up)
      bars.c           bars and beats through the time signatures (every view asks here, never ppqn * 4)
      playparams.c     the Inspector's five play parameters: limits, setting, Freeze
      drummap.c        the drum map: input / output notes, channel, name; applied at play and export
      smf.c            Standard MIDI File read + write (bounds-checked)
      mtk.c            the song format (.mtk): chunked, versioned, bounds-checked; opens either kind by content
      fileio.c         read a whole file, replace one atomically
      scheduler.c      schedule building, metronome, the dispatcher thread
      player.c         the transport: play / stop / position, via a SinkFn
      history.c        snapshot undo
      editing.c        note edits: snap, insert, remove, transpose, nudge
      lanes.c          controller lanes: which events a lane shows, and setting, removing and ramping them
      quantize.c       note values (the grids) and Over / Note-On / Iterative Quantize, Delete Doubles
      arrangement.c    tracks and parts as containers: move, copy, repeat, split, glue, the clipboard
      drums.c          General MIDI drum names
      eventlist.c      the flat event view List Edit shows, and editing a row
      recording.c      pairs incoming note-ons/offs into a take (pure)
      overdub.c        where a take goes: new part / overdub / replace (pure)
      inbox.c          lock-free queue from the MIDI thread to the UI thread
      midiout_macos.c  CoreMIDI output (virtual port or a named destination)
      midiin_macos.c   CoreMIDI input: timestamps, queues, and echoes (thru)
    src/geometry.c   window <-> canvas <-> zoom rules (pure, tested)
    src/gfx.c        framebuffer + primitives + bitmap text in two faces (pure, tested)
    src/font.c       the Chicago-style face (generated by tools/gen_font.py from ChiKareGo2)
    src/font_small.c the original 5x7 face, for small text, one ASCII-art line per glyph
    src/screen.c     SDL window, texture, zoom, live-resize repaint
    src/menu.c       menu bar and pull-downs
    src/beep.c       the metronome's beep: SDL audio device (needs SDL; the only audio in the program)
    src/beepvoice.c  the beep's synthesis: pure, tested without a sound card
    src/tips.c       hover help: regions registered while drawing, shown after the pointer rests
    src/tips.def     every tooltip's text, one line each (tip_text.c / tip_text.h turn it into a table and IDs)
    src/chrome.c     window frame, title bar, scroll bars, and the Pen (draw relative to a window)
    src/wm.c         floating windows: z-order, drag, close, modal; knows nothing about the app
    src/alert.c      the modal alert: a message and up to three buttons
    src/filedialog.c the Open / Save As / Export dialog; reports an answer, the app acts on it
    src/keyedit.c    Key Edit: piano roll
    src/drumedit.c   Drum Edit: step grid
    src/masteredit.c Master Track: the tempo and signature changes as a list
    src/inspector.c  Inspector: play parameters of the selected track and part
    src/listedit.c   List Edit: every event as a row
    src/arrange.c    the Arrange window: a view over a Song (scrolling, selection, drag); reports clicks as events
    src/prompt.c     the modal text prompt: one to six fields, typed values (rename, channel, repeat, Metronome)
    src/prefs.c      the preferences file: tips, zoom, auto save, recent files (pure, tested)
    src/prefsdialog.c the Preferences dialog: the switches, the auto-save interval and the beep's audio output and buffer size
    src/app.c        song + history + transport + menus + the dialog answers and the event handlers; draws into an Fb
    src/app_audio.c  the audio tracks in the App: the engine's plan, recording takes, writing automation with the fader (Touch, Latch, Write)
    src/app_parts.c  tracks, parts and the clipboard: make, delete, move, copy, glue, split, the Tools palette's actions, the Brush
    src/app_ports.c  choosing MIDI outputs and inputs and audio channels from the pop-up lists
    src/app_song.c   tempo changes, play parameters, Part Info and time signature changes
    src/app_drums.c  the drum map's sounds, names and velocities
    src/app_jobs.c   long jobs with a progress window (exports) and clearing out unused audio
    src/app_internal.h what those files share (the types, the prompt and pick kinds, the functions that cross from one to another); private to the App
    src/demo.c       the built-in four-bar song
    src/main.c       event loop, CLI, --shot, --bench
    tests/           one small C program per area (tests/check.h is the whole harness)

## Decisions

- The canvas is window / zoom logical pixels, drawn at an exact integer multiple
  with nearest-neighbour, so pixels are crisp squares on Retina too.
- Window minimum size = 640x400 x zoom (the transport bar needs about 930 to show every field; below that the last fields drop off the right), so zoom is never silently lowered.
- Vsync is on (`TRAK92_NOVSYNC=1` turns it off): a fast drag of a window tore without it. We still draw only when something changed, so there is no loop to pace; a drag
  step now takes a whole refresh (16 ms against 9 ms on an M1), which is as often as the screen can show one, and the processor time per frame is unchanged (`--bench`). While a mouse button is held the frame is drawn late in the refresh (about 5 ms before the vblank, `present_end`/`refresh` in `main.c`; `TRAK92_NOLATCH=1` turns that off), so that what is dragged is where the pointer is then and not where it was a refresh ago; the system draws the pointer itself with no delay, which is what made a dragged window feel behind it.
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
- Mute and solo are applied by the dispatcher thread as it plays, not baked into the schedule. The
  schedule holds every track's messages, each tagged with its track; a per-track flag (set from the UI
  thread) says which are silenced, and the dispatcher releases a track's sounding notes the moment it is
  silenced. So they change instantly with nothing rebuilt, and nothing else's held notes are cut.
- Playing from the middle of a song, a "chase" sends the state the synth should be in first: the latest
  program change, pitch bend, channel pressure and each controller before the start (bank select before its
  program), never notes. It is part of the schedule, so every loop pass and every locator jump gets it.
- SMF and .mtk input is untrusted: every read is bounds-checked, and test_smf.c and test_mtk.c feed the
  readers 20,000 corrupted files each under AddressSanitizer.

## Measured (M1 MacBook Air, Retina, 1024x768 canvas = 2048x1536 pixels)

    draw 0.4 ms   present 5.2 ms   live-resize step 8.2 ms
    MIDI dispatch jitter (600 events, 1 ms grid): p99 <= 0.007 ms, max <= 0.035 ms
    player -> CoreMIDI -> input callback, end to end: worst error ~0.2 ms

(While the Python prototype still existed, its writer and this one produced byte-identical
files for the demo song.)

## CoreMIDI flakiness (read before chasing a "bug")

macOS's MIDI server starts on demand and exits when idle. Twice during development
`MIDIClientCreate` returned -304 instantly, even for a bare 20-line probe program,
and it cleared by itself minutes later. Cause not pinned down. The libraries retry
for 2 s and then report the code ("CoreMIDI error -304; playing silently"). The
CoreMIDI tests probe the raw API first (tests/coremidi_probe.c): if the OS itself
refuses, they print a loud SKIPPED and pass; if raw CoreMIDI works and ours does
not, that is a real failure.

## Status

Working and usable for simple work: Arrange, the transport, recording (three modes) with
thru and a metronome, Key / Drum / List Edit, file dialogs, snapshot undo. Open a file with
the dialog or `./build/trak92 song.mtk` (or a .mid).

Known limits:
- Edits made while the song plays (notes, parts, tracks, controllers, Quantize, undo and redo) are carried into the running play a moment
  later, without stopping it (see Live edits). 
- A part's controllers that are not shown stay as they were;
  each new Key Edit window opens at the default zoom and on the Velocity lane.
- There is no merge (Cubase's Ctrl+Alt drag) or toolbox yet in Arrange.
- Recording while cycling does not play back the earlier passes on the next one (Cubase's
  "Mix cycle" does); the take appears when you stop. There is no Punch cycle mode yet.
- Tempo and time signature changes have a list (Master Track) but no graphical curve and no markers on the Arrange ruler
  yet. The count-in length and a take's minimum length are still counted in 4/4 bars in a couple of places (the
  quantize "Don't Quantize" limit is four beats).

The list of what to build next, taken from the Cubase handbook, is in `TODO.md`.

## Licence

TBD. The Chicago-style text face is **ChiKareGo2 by Giles Booth** (a recreation of the Chicago 12 bitmap font),
licensed [CC BY](https://creativecommons.org/licenses/by/4.0/): the font file is in `tools/` with its notice, and
`tools/gen_font.py` draws it into the table in `src/font.c`, which is the only way it is used. It is not Apple's
Chicago. SDL2 is zlib-licensed and linked dynamically, so it leaves you free to licence this
code however you like. CoreMIDI is part of macOS.

## Releases

`.github/workflows/test.yml` builds and tests on Linux, macOS and Windows on every push and pull request. A release is a tag: `git tag v1.2.3 && git push --tags`. `.github/workflows/build.yml` then runs those tests and, if they pass, packages the programs (`Trak92-macos.dmg`, a universal image for Intel from macOS 10.13 and Apple Silicon from 11; `Trak92-linux.AppImage`; `Trak92-Setup.exe`, an Inno Setup installer made from `assets/windows/Trak92.iss`) and makes a **draft** GitHub release with the three attached, to look over and publish by hand. The program's version is the tag: `tools/version.sh` gives the nearest `v1.2.3` tag without its v (else the default in `src/app.h`), the Makefile passes it as `TRAK92_VERSION`, and the program, the manual and the packages show it as `v1.2.3`.

## Windows (work in progress)

Trak92 builds for Windows with MSYS2's MinGW-w64 (`pacman -S make python mingw-w64-x86_64-gcc mingw-w64-x86_64-SDL2`, then `make` in the MINGW64 shell, which puts `trak92.exe` in `build/windows/`; it needs `SDL2.dll` beside it). The platform is four files: `src/core/midiout_win.c` and `midiin_win.c` (WinMM), `audiodev_win.c` (WASAPI in shared mode, event driven: the audio tracks, recording, and a separate input device kept in step by a ring that is trimmed when the two clocks drift) and `trash_win.c` (the Recycle Bin through `SHFileOperationW`); `src/core/portable.h` holds the few POSIX calls that differ (`mkdir`, a `rename` that replaces, the home and temporary folders) and `tests/winmm_probe.c` stands in for the CoreMIDI probe. Preferences and the auto-save backup live in `%APPDATA%\Trak92`. The icon is `assets/windows/trak92.ico` (made by `tools/make_ico.py`), linked in by `windres` (`assets/windows/trak92.rc`); the installer is `assets/windows/Trak92.iss`. The dispatcher thread asks for the highest priority and a 1 ms system timer.

**Windows has no virtual MIDI ports**, so where the other systems make a port called "Trak92" the program opens the first MIDI output device instead (the built-in "Microsoft GS Wavetable Synth", so that it makes sound out of the box) and records from the first MIDI input; every track can still be pointed at any device by name, and a loopback driver such as loopMIDI gives you ports to other programs. A MIDI clock input needs a real port too.

What is checked: the program and the whole test suite are cross-compiled from the Mac with `zig cc -target x86_64-windows-gnu` and run under Wine (the portable suites, the application suite, the real audio device test and a `--shot` of the window, which draws pixel for pixel as on the Mac), and `.github/workflows/test.yml` builds and tests it natively on a Windows runner on every push. What is **not** checked is anything on real Windows hardware: the MIDI devices, the WASAPI timing and latency, and the Recycle Bin. The loopback tests skip themselves (there is nothing to loop through). Timing-sensitive suites may need a wider margin on a busy runner.

## Linux (work in progress)

Trak92 builds and runs on Linux with ALSA: `src/core/midiout_linux.c` and `midiin_linux.c` (the ALSA sequencer: a virtual port called "Trak92" that `aconnect` or a synth can subscribe to, or a named port of another client) and `audiodev_linux.c` (ALSA PCM: the audio tracks, recording, and a separate input device kept in step by a ring that is trimmed when the two clocks drift). Install `build-essential libsdl2-dev libasound2-dev`, then `make` and `./build/linux/trak92`. **Cmd is Ctrl** there. The Makefile picks the platform from `uname`; everything else is the same code as the Mac's.

What is checked: the whole test suite builds and passes on Linux in a container (`tools/linux/run.sh`, which needs Docker; the container has no sound card, so the audio device test runs on ALSA's null device, which the code notices does not block and paces itself on, and the MIDI loopback test skips itself where there is no sequencer). What is **not** checked is anything on real hardware: MIDI through a real sequencer, a real card's latency and buffer sizes, PipeWire/PulseAudio behaviour, and a second interface as input. Real-time priority is asked for and quietly not had without rtprio rights. Please try it and report what it does.

