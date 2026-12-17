# Trak92 User Manual

Trak92 is a linear MIDI and audio sequencer in the spirit of Cubase 1.x and 2.x (the Atari ST and early Mac programs of
1989-1993), drawn in the style of the System 7 Macintosh. You record and edit MIDI on tracks, put audio on audio tracks
beside them, and play the lot back together from one transport. It is small, quick to learn, and does not have plugins,
notation or a virtual-instrument host: your synths, drum machines and interface do the sounding.

This manual is for someone sitting at the program. It goes from "what is on the screen" through the everyday jobs
(recording, editing, arranging) to the less common ones (sync, audio routing, automation). The last chapters are
reference: every keyboard shortcut, and what to try when something does not sound. If you want to know *why*
something works the way it does, `NOTES.md` in the source has the reasons.

Throughout, **Cmd** is the Command key on a Mac and the Ctrl key on Linux and Windows.

## Contents

1. Getting started
2. A tour of the window
3. Your first song in ten minutes
4. The transport
5. Tracks and parts
6. Recording MIDI
7. Editing notes
8. Snap, Quantize, Swing and Track Delay
9. Tempo, time signature, markers and locators
10. Play parameters, Part Info and Track Duck
11. Audio tracks
12. Automation, tools and fades
13. MIDI ports, clock and sync
14. Files, import and export
15. Preferences and the keyboard
16. Keyboard shortcuts
17. Troubleshooting
18. What is not there (yet)

---

## 1. Getting started

### Installing

**macOS.** Open the disk image (`Trak92-<version>.dmg`) and drag Trak92 to Applications. It runs on Apple Silicon
(macOS 11 and later) and on Intel Macs (macOS 10.13 and later). Because the app is not yet signed and notarised by
Apple, the first launch needs one extra step: right-click (or Control-click) the app, choose **Open**, and confirm. After
that it opens like any other.

**Linux.** Trak92 is built from source against SDL2 and ALSA; see `BUILDING.md` in the source for the two or three commands. The Linux
version is newer and has been tested far less than the Mac one (see chapter 17).

**Windows.** Trak92 comes as an installer, `Trak92-Setup.exe` (from the project's releases; it can also be built from source with
MSYS2, see `BUILDING.md` in the source). It is the newest of the three and has not yet been tried on a real PC. Windows has
no virtual MIDI ports, so MIDI goes to the first output device (the built-in GS Wavetable Synth, which makes sound at
once) and comes from the first input; choose another device by name in a track's Output and Input boxes, and install a
loopback driver such as loopMIDI if you want to send MIDI to another program. Where this manual says Cmd, use Ctrl.

### The first launch

Trak92 opens with a short four-bar demo song so that there is something to play. It also creates two virtual MIDI
ports for other programs: an output called **Trak92** (point a software synth at it) and an input called
**Trak92 in**. Do not connect one back to the other, or what you play will loop round on itself.

If you have a hardware synth or interface connected, choose where the sound should go: **MIDI > Output...** picks the
destination for playback and **MIDI > Input...** picks where recording comes from. Both are remembered.

The first time an audio track listens to an audio input, macOS asks whether Trak92 may use the microphone. This is
how the system names *all* audio inputs, not just microphones. Say yes. If you said no by mistake, it is in System
Settings > Privacy & Security > Microphone.

### Window size

Everything draws at a fixed size and is scaled up to your window. **Options > Zoom 1x / 2x / 3x** (Cmd+1, 2, 3) picks
the scale, and the window can be dragged to any larger shape (there is a minimum, 640 x 448 pixels before scaling, so that the controls always fit). The
Key, Drum and List Edit windows have a **grow box** in their lower right corner, and each kind of window comes back at the
size you last left it.

### Getting help while you work

Rest the pointer on almost anything for half a second and a small box explains it, in the style of System 7's Balloon
Help. **Options > Hover Help** turns it off and on. The box goes away when you click, press a key or move out of the
control.

The diamond menu at the far left of the menu bar also has the **User Manual** (the page this text is built into) and
**Check for Updates**, which looks for a newer release on GitHub. Trak92 looks by itself, too, once a day at startup:
when there is a newer release, a small window says so, shows what changed in it — and, if you are more than one
release behind, in every release since yours, newest first — and links to the release's page for the download.
**Skip This Version** keeps it quiet about that one until a newer one than it appears; the automatic check never says
anything when there is nothing to show, or when the network fails.

---

## 2. A tour of the window

![The Arrange window with an audio track selected: the menu bar, the info strip and ruler, the track list and parts, the global lanes, the Track Info pane on the left and the transport bar along the bottom.](images/window.png)

The main window is the **Arrange** window. From top to bottom:

- **The menu bar.** The diamond at the far left is the About menu, as in System 7: **About Trak92**, **User Manual**
  and **Check for Updates** (see "Getting help while you work"). Then File, Edit, View, Options,
  Transport, Snap, Quantize, Structure, Tracks and MIDI.
- **The info strip** along the top of the window. It shows the record mode (**Rec**), the **Snap** and **Quantize**
  values, what the song position is, and the song position as SMPTE time (`hh:mm:ss:ff`). The Rec, Snap and Quantize fields
  are pop-up menus: click one and its choices drop down, so you do not need to go to the menu bar for them.
- **The ruler**, with bar numbers, the locator flags (which mark a stretch of the song), the song start and end flags, the
  cue-point flags, and the marker tags. The playhead is the black line that runs down through the tracks.
- **The Track Info pane** on the left: the settings of the selected track (name, input, output, channel, type, swing,
  delay, duck, and for an audio track its fader, pan, meter and routing). A small button at the top of the pane folds it
  away to a tab (View > Track Info brings it back).
- **The track list and the parts.** One row per track, with its name, an **A** box (arm for recording), an **M** box
  (mute) and, for a MIDI track, its channel. To the right of the names are the **parts**: white blocks that hold the
  music (and, on audio tracks, **regions** that hold the sound).
- **The global lanes** under the tracks, pinned there while the tracks scroll: the **tempo lane** and the **signature
  lane** (chapter 9).
- **The transport bar** along the bottom: the buttons, the position, the tempo and signature, the punch buttons, and two
  small lamps, **IN** and **OUT**, that flash when MIDI arrives or leaves, so you can see that the keyboard and the synth
  are connected.

Other windows open on top of Arrange when you need them: the **Key Edit** piano roll, **Drum Edit**, **List Edit**, the
**Inspector**, the **Master Track** list, and dialogs for files and settings. A dialog is modal: until you answer it
(Return for the heavy-outlined button, Esc to cancel) the rest of the program is out of reach.

### Selecting, dragging and undoing

- Click to select; **Shift-click** adds to or removes from a selection; dragging across empty space draws a **rubber
  band** that selects what it touches.
- Dragging moves things to the **Snap** grid. Hold **Shift** while dragging to move without snapping.
- Every edit is one **undo** step: Cmd+Z undoes and Shift+Cmd+Z redoes, as far back as you like.
- Dialogs offer a field's text highlighted when you start: type to replace all of it, or press an arrow key to edit it.
  Tab moves between fields, and in a dialog Tab and the arrow keys move the highlighted button.

---

## 3. Your first song in ten minutes

1. **Choose where the sound goes.** MIDI > Output..., pick your synth (or the virtual Trak92 port if you use a software
   one).
2. **Make a track.** Structure > New Track (Cmd+T). Click its name in the list to select it. In the Track Info pane,
   set its **Channel** to the one your instrument listens on.
3. **Turn the metronome on** with the **Click** button in the transport bar (or press M). Set the tempo by clicking the
   tempo field, typing a number between 20 and 300 and pressing Return.
4. **Arm the track** by clicking its **A** box, then press the red **Record** button (or R).
5. **Press Space and play.** If you set a count-in (Transport > Count-in), the click plays first. Press Space again to
   stop. A new part appears on the track with what you played.
6. **Listen back.** Press Home to return to the start, then Space.
7. **Fix what you played.** Double-click the part to open **Key Edit**. Select the notes (or none, for the whole part)
   and press **Q** to quantize them onto the grid.
8. **Loop it.** Drag the upper half of the part's right end out to the right: the part repeats.
9. **Save.** Cmd+S asks for a name and makes a **project folder** (chapter 14).

---

## 4. The transport

![The transport bar: the IN and OUT lamps, the buttons, Punch In and Out, the tempo and its bend arrows, the song position, the signature and the locators.](images/transport.png)

The transport bar runs along the bottom of the window. In a window too narrow for one row of everything (under about 980
pixels, counting the zoom) it is laid out in two rows, as Cubase's own was: the buttons in two rows of three (to the start,
back, forward; stop, play, record), Click over Cycle, the locators Left over Right, Song Position over the Punch In and Out
buttons, and Signature over Tempo with its bend arrows, each field with its small label underneath. The bar is the same
height either way.

| Control | What it does |
|---|---|
| Return to zero | stops and goes back to the beginning, or to the song start flag |
| Back / Forward one bar | steps the song position by a bar |
| Stop | stops |
| Play | plays from the song position |
| Record | arms recording (see chapter 6) |
| Click | the metronome on or off |
| Cycle | loops between the two locators |
| Punch In / Punch Out | automatic recording between the locators |
| Tempo | click and type a new tempo (20-300). Two arrow buttons beside it **bend** the tempo |
| Signature | click to add a time-signature change at the current bar |

### Keys

| Key | Does |
|---|---|
| Space | play / stop |
| Return | play |
| Esc | stop (also closes a menu) |
| Home | stop and return to the start |
| R | arm for recording |
| M | metronome on / off |
| C | cycle on / off |
| I / O | punch in / punch out on / off |
| `[` / `]` | set the left / right locator to the song position |
| `,` / `.` | slow down / speed up the tempo (bend) while held |

### The numeric keypad

If your keyboard has a keypad and no editor window is in front, it follows the Cubase handbook's transport table:
`*` starts a take where the song is and, while playing, punches in and out; Enter plays; `0` stops (press again to go to
the left locator and then to bar 1); `1` and `2` go to the left and right locators (with Shift they *set* them); `3` to
`8` go to cue points 3 to 8; `9` goes to where the song last stopped; `/` turns cycle on or off.

### Where playing starts

Play normally starts from the song position. Two Preferences change that (chapter 15): **Play starts from the last start
position** goes back to where playing last began, and **Play starts from the selection** goes to the start of the selected
part. Transport > **Play from Last Start** and **Play from Selection** do the same, once, whatever the preferences say.

### Cycle

Press **C** or the Cycle button to loop between the left and right locators. The loop is made by the program's timing
thread, so it does not stutter and cannot drift. Press play before the loop and it plays up to it, then goes round; press
play inside the loop and it carries on and wraps; press play after the loop and it just plays on. A note held across the
loop end is released at it.

### Locators and cue points

The **locators** are two flags on the ruler that mark a stretch of the song. Drag along the ruler to set both to the beats
you cover, or drag one flag by itself. The **Left** and **Right** fields in the transport bar show them; `[` and `]` set
them to the song position.

**Cue points** are nine numbered flags at the foot of the ruler. With no editor in front, **Shift+1 to Shift+9** stores
the song position as a cue point, and the plain digit **1 to 9** jumps to it (playing goes on if the song is playing).

### The song position

Click the ruler to move the song position, or take hold of the playhead and drag it (it follows the pointer, snapped to a
sixteenth, playing or not). While the song plays, the view follows it.

### Song start and end

![The song start and end flags (S and E) on the ruler, with a dotted line down through the tracks.](images/markers.png)

Transport > **Set Song Start** and **Set Song End** put the song's own boundaries at the song position. They show as
black **S** and **E** flags with dotted lines down through the tracks. Stop goes back to the start flag, playing stops by
itself at the end flag, and **Export Audio Mix** of the whole song covers just the start to the end. **Clear Song
Start/End** removes both. With neither set, the song starts at 0 and ends where its last part ends.

---

## 5. Tracks and parts

A **track** is a row: a channel on an output, with its own settings. A **part** is a white block on a track that holds
notes and controllers. Everything you play, import or draw lives in parts.

### Making and arranging tracks

Structure > **New Track** (Cmd+T) adds one at the bottom and selects it. The Structure menu also has Duplicate Track,
Delete Track, Move Track Up / Down, and Rename, Channel, Output, Swing and Delay for the selected track. In the list you
can:

- **Drag a track by its name** up or down to move it (a bar shows where it will land; the list scrolls at its edges).
  Hold **Alt** as you let go to make a copy, with its parts.
- **Double-click a name** to rename it; **double-click the channel** to change it (every note on the track moves to that
  channel).
- Click **A** to arm it, **M** to mute it. **S** (or Structure > Solo Track) solos the selected track; while anything is
  soloed only the soloed tracks sound, and a muted track stays silent even if it is soloed. Mute and solo take effect at
  once while the song plays.

### The track type

A track is a **MIDI** track, a **Drum** track or an **Audio** track. Change it from the type column of the track list (the
small column between the mute box and the name), or, for a MIDI or drum track, the Type field of the Track Info pane. (An audio
track's pane has an Auto row where the Type field is, so its type is changed from the track list; a track must have no parts on it
to become an audio track. Audio tracks are covered in chapter 11.) Drum tracks are covered in chapter 7.

### Folders

![Two tracks inside a folder.](images/folders.png)

A **folder** is a row with a triangle: the tracks under it, indented, are inside it. Tracks > **New Folder** makes one
around the selected track. **Move Into Folder** and **Move Out of Folder** change how deep a track is, and **Ungroup
Folder** removes the folder and leaves its tracks. Click the triangle to close a folder; its parts show as a strip of
grey blocks on the folder's row so you can still see where the music is. Mute on a folder silences everything inside it;
Solo lets only what is inside it sound. Deleting a folder deletes what is in it too (Cmd+Z brings it back).

### The Track Info pane

![The Track Info pane of a MIDI track.](images/track-info.png)

Select a track and the pane at the left shows:

- **Name**, **Input** (the MIDI input it records from; "Default" is the one chosen in the MIDI menu, and "None" means
  nothing reaches it), **Output** (where it plays; "None" means nowhere) and **Channel**.
- **Type** (MIDI / Drum / Audio).
- **Swing** and **Delay** (chapter 8) and **Duck** (chapter 10).
- A **pan knob** and a **volume fader** (a MIDI track's Pan and Volume, controllers 10 and 7, 0-127): drag them; double-click
  for the middle and for 100. A reading in brackets, such as (100), means nothing is set yet and nothing is sent until you move it. They are the same values as the Mixer's.
- **Mute** and **Solo** buttons under the fader, on every kind of track: the same as the M box in the list and Solo Track in
  the Tracks menu.
- **Region**: the name of the selected region (a part), which you can click to rename (the same as Structure > Rename Part);
  "--" when none is selected.

Click a field to change it. Names, swing and delay ask for a value; the others are drop-down lists. A track with an input
of its own records what arrives on that input, and you hear that input through the track's output while the track is
selected. A track whose output is not connected is silent rather than sent somewhere else, and plays once the synth is
plugged in and you press Play again.

### Parts

A part is white in a two-pixel frame; a selected part is inverted (black with white lettering), and a muted part is a
checkerboard. On taller tracks (View > Taller Tracks) a part shows its notes as little dashes, as long as each note and as
high as its pitch.

- **Select:** click a part; Shift-click adds or removes; drag over empty space for a rubber band.
- **Open:** double-click a part to open it in **Key Edit** (or **Drum Edit** on a drum track).
- **Make a new part:** double-click empty space in a track (one bar long, from the bar line the click is in, cut short
  rather than overlapping a neighbour), or use Structure > **New Part** (Cmd+P), which fills the locators.
- **Move:** drag selected parts, snapped to the Snap value. Hold **Alt** when you let go to copy instead. Drop below the
  last track to make a new track. Nothing can go before bar 1.
- **Delete:** the Delete key.
- **Rename:** Structure > Rename Part...

### Resizing and looping

Nothing is drawn on a part to grab; the pointer changes instead.

- Over the **lower half** of a part's right end it becomes a bar with arrows: drag to **change the length**. What a shorter
  part loses is only hidden, and comes back if you lengthen it.
- Over the **upper half** it becomes a circular arrow: drag to make the part longer by **repeating** it. The first pass is
  drawn as the part and the repeats in grey, with a line where the pattern starts over. That line is a handle of its own:
  drag it to change the length of the loop while the end stays where it is.
- The **start** of a part can be trimmed too. Trimming a MIDI part keeps what it cuts off (it comes back if you drag
  the start out again).
- Editing a looped part in Key Edit shows one pass of the pattern; every repeat follows.
- **Unloop Parts** turns the repeats into real notes. Splitting and gluing do that first.

### Structure menu commands

| Command | Key | What it does |
|---|---|---|
| New Part | Cmd+P | on the selected track, from the left to the right locator |
| Repeat Parts... | Cmd+K | asks how many copies; each starts where the one before ends |
| Split at Song Position | Cmd+B | cuts the selected parts at the song position |
| Glue Parts | Cmd+J | joins the selected parts of each track into the earliest one |
| Tracks > Crossfade Touching Regions... | | for audio regions that end exactly where the next one starts: asks for a length (milliseconds), lets the earlier region run on into its file by that much and crossfades the overlap (equal power); with no spare material in the file, a short fade out and in instead. One undo step |
| Merge by Alt-drag | hold Alt, drag a MIDI part and drop it **onto another part of a MIDI track** | its notes and events are merged into that part at the drop position (the part the middle of the dropped one lands in), which grows to hold them; in Replace mode what the target had where the dropped part lands is replaced; the part you dragged stays where it was. Dropped on nothing, Alt-drag is the ordinary copy |
| Unloop Parts | | writes a loop's repeats out as notes |
| Mute Parts | | silences the selected parts (choose again to unmute) |
| Part Info... | Cmd+I | see chapter 10 |
| Part Position... | | type a part's start and end as bar, beat and tick |
| Delete Parts | Delete | |

Edit has Cut, Copy, Paste (the earliest copied part is pasted at the song position on the selected track) and Select All.
While a Key Edit is in front, those commands are about notes instead.

### Zooming the Arrange window

![With Taller Tracks, each part shows its notes as dashes.](images/window-tall.png)

View > **Zoom In / Zoom Out** (Cmd+ + / Cmd+ -) change how much time is shown; **Zoom to Fit** shows the whole song.
**Taller Tracks / Shorter Tracks** (Shift+Cmd+ + / -) change the track height, which also makes the zones at a part's
end bigger. With a Key Edit in front, the same commands zoom *its* time and its pitch rows. If **Remember the Arrange
zoom** is ticked in Preferences, the zoom is kept for the next run.

The mouse does it too, in Arrange and in a Key Edit:

| Do this | To get this |
|---|---|
| Option + wheel (or Cmd + wheel) | zoom time, about the pointer: what is under it stays under it |
| Shift + Option + wheel | taller or shorter tracks (pitch rows in a Key Edit) |
| Shift + wheel | scroll sideways |
| pinch on a trackpad | zoom time about the pointer (with Shift held, the heights) |
| the zoom sliders | click a step, or drag the thumb |

The **time slider** sits at the right end of the horizontal scroll bar (in a Key Edit, in the corner under the piano
keys) and the **height slider** at the foot of the vertical bar; each has a tick for every step. A window too small
for them goes without.

---

## 6. Recording MIDI

### The basic take

1. Select the track and click its **A** box (arm). Choose the track's MIDI input in the Track Info pane if it is not the
   default.
2. Press **R** or the red Record button to arm the transport.
3. Press **Space**. Play. Press **Space** again to stop.

You hear the keyboard through the track's output while you play ("thru"), and the **IN** lamp flashes as notes arrive.

### What happens to the take: the record mode

Choose it in the info strip's **Rec** field, or in the Options menu:

- **New Part**: every take becomes its own part.
- **Overdub** (the default): the take is added to the part under the playhead.
- **Replace**: notes that start inside the recorded range are removed first, then the take is added. Recording nothing
  over a range erases it, so silence is a valid take.

### Recording several MIDI tracks at once (Multirecord)

Tick **Options > Multirecord** and the **A** box of a MIDI track arms it, as an audio track's does (click again to
disarm). One take then records on every armed MIDI track, and each takes **the notes and controllers played on its own
MIDI channel** (the channel number in the track list), so a keyboard that sends the bass on channel 2 and the pad on
channel 3 fills two tracks in one pass. With one track armed it takes everything, whatever the channel; with none armed, the
selected track records as always. The whole take is **one undo step**, and the record mode (Overdub, Replace...) applies to
each track. Switching Multirecord off clears the arms. It is remembered.

### Count-in and the click

![Options > Metronome...: what the MIDI click sends.](images/metronome.png)

Transport > **Count-in** gives 1, 2 or 4 bars of click before a recording starts (it follows the tempo and signature
at that point). Plain playback has none. A note played less than a beat before the song starts is kept and lands on the
first beat.

The **click** comes from two independent sources, either, both or neither of which you can use:

- **Click: Beep** (Options) is a short tone from the computer's audio output. It needs no other setup.
- **Click: MIDI Note** sends a note on channel 10 (76 on the first beat of a bar, 77 on the others, at velocities 112
  and 72) to the default MIDI output, for a drum machine or synth.

**Options > Metronome...** changes the MIDI click's channel, notes and velocities, and **Beep Pitch...** changes the beep's
pitches (and plays one so you can hear it). The count-in uses the same notes.

### Punching in and out

![With Punch In and Punch Out switched on, the lamps in the transport bar show it.](images/punch.png)

- **By hand:** while the song plays (not recording), press **Record** (or keypad `*`) where you want to begin. A take starts
  right there with no restart. Press it again to punch out and the song keeps playing. You can punch in again as often as
  you like. The take follows the Record mode.
- **Automatically:** with the **In** and **Out** buttons (or the keys **I** and **O**) the locators decide. With *Punch In*
  on, playing from before the left locator records from the left locator onward (the info strip says PUNCH while it
  waits). With *Punch Out* on, the take ends by itself at the right locator and the song carries on. Both on, playing from
  the start records exactly between the locators. While **Cycle** is on, punching does not apply.

### Recording while cycling

Every pass of the loop goes into one take, which covers the whole loop. A note held across the loop end lasts to the end of
the loop. The take appears when you stop.

### Musical Typing and Step Input

**MIDI > Musical Typing** turns the letter keys into a piano: **A W S E D F T G Y H U J K O L P** are the notes from C
(white keys on the home row, black keys above). **Z** and **X** move the octave down and up, **C** and **V** change the
velocity. The notes play on the selected track's output and go into a recording as if they came from a keyboard. Esc or
the menu item ends it.

**MIDI > Step Input** enters notes without playing in time. With the song stopped, each note you play is written at the
song position, one Quantize value long, and the position moves forward when the last key comes up. Chords go in at one
place. The left and right arrows step back and forward (a rest). It writes into the front Key Edit's part, the front Drum
Edit's part, the selected part, or makes a new one.

---

## 7. Editing notes

### Key Edit

![Key Edit: the piano roll with its info strip, time ruler, piano keys and velocity lane.](images/key-edit.png)

Double-click a part (or choose View > Key Edit) to open its piano roll. From the top:

- **The info strip** shows the selected note's position, length, pitch and velocity. Click **Len**, **Pitch** or **Vel**
  and type a number (Return applies, Esc gives up). It applies to every selected note (Pitch only when exactly one is
  selected). With nothing selected, "New Vel" sets the velocity of notes you draw.
- **Brush** (the button beside Loop, or the **B** key) paints notes: with it on, drag across the grid and a note a grid
  step long is put in at every step you cross, at the pitch under the pointer (a quick drag leaves no gaps; notes that
  are there already are left). One stroke is one undo step. In **Drum Edit** the Brush button (at the right of the info
  line, or **B**) does the same, a hit in each cell of the sound row under the pointer.
- **Loop** (the button at the right end of the info strip) makes **Play go round this part** while it is on, so you hear
  what you edit as you edit it: Play starts at the part (if the song position is elsewhere) and repeats from its end to
  its start. The song's own Cycle and locators are not touched, and it stops looping when you turn the button off or
  close the window.
- **The time ruler** is in the song's own bars and beats. The white stretch is the part that plays. Drag the **start
  flag** to trim the part or the **end flag** to set its length. For a looped part you see one pass of the pattern.
- **The grid** is the piano roll, with the black-key rows tinted. The piano keys on the left play the note when you click
  or slide over them.
- **The lane** under the grid shows velocity (or another kind of data).

Everything is done with the mouse:

| To | Do |
|---|---|
| Draw a note | double-click empty grid (it is made when you let go of the second click) |
| Select | click; Shift-click adds or removes; drag on empty grid for a rubber band; Cmd+A selects all; Esc clears |
| Move | drag (everything selected moves together, snapped to the grid) |
| Copy | hold **Option** (Alt) as you start dragging |
| Change length | drag either end of a note |
| Delete | double-click a note, or press Delete |
| Transpose / nudge | arrow keys (Shift: an octave) |
| Cut / copy / paste | Cmd+X / C / V (pasted at the song position) |
| Quantize | Q / W / E (selected notes, or the whole part if none) |

The view scrolls with the wheel, sideways wheel, arrows, page areas and thumbs; a drag held at an edge scrolls it; the
view follows the song while it plays.

#### Velocity and controller lanes

The lane under the grid starts as **Velocity**: one bar per note, as tall as its velocity. Click a bar to set the
velocity at that height; the other selected notes change by the same amount. Hold **Alt** and drag along the lane to draw
with a pencil; **Alt+Shift** draws a straight slope from where you pressed to the pointer. Drag the strip's top edge to
make the lane taller or shorter.

Click the lane's name (with the small arrow) to choose what it shows: **Pitch Bend**, **Channel Pressure**, **Program
Change**, a named controller (Mod Wheel, Breath, Volume, Pan, Expression, Sustain, Reverb, Chorus) or **Other
Controller...** by number. Click empty lane to make an event at the nearest snap step, drag to set its value, click a bar
to grab it, **Shift**-click to select several, drag any selected bar to move them all, Delete to remove. **Alt** draws
freehand and **Alt+Shift** lays a straight ramp. These are ordinary events in the part: they play, are saved with the
song and appear in an exported MIDI file.

#### The Tools palette in Key Edit

Key Edit has its own tool (see "The tool palette" below: the palette opened over Key Edit sets Key Edit's), which works on the notes: the **Pencil** makes a note where you press (to the grid), and dragging along makes it as long as the drag; the **Eraser**
deletes the notes you press on, and dragging it deletes everything in its path; the **Scissors** cut the note you click at the pointer
(to the grid); the **Glue** joins a note you click to the next note of its pitch, and dragged across several notes it joins those of each pitch
into one, from the first one's start to the last one's end; the **Zoom** zooms in on the point you click (Alt-click zooms out); and the **Brush** paints notes along a
drag, as the Brush button does. Each stroke is one undo step. The Pointer, Trim, Fade and Mute tools leave Key Edit working as usual.

### Drum tracks and Drum Edit

![Drum Edit: one row per sound, one column per step.](images/drum-edit.png)

Tracks > **Drum Track** marks the selected track as a drum track (a **D** appears in its channel column). Its parts then
play through the song's **drum map**: a list of sounds, each with an *input note* (how the track stores it, and the
sound's row in Drum Edit), an *output note* and *channel* (what is actually sent), and a *name*. A new drum map is the
standard General MIDI kit (**Standard Drum Map** puts it back). To move a kit to another instrument, change the output
notes alone; the recorded notes are never touched.

Double-click a part of a drum track (or choose View > Drum Edit, Cmd+D) to open **Drum Edit**: one row per sound, one
column per step.

| To | Do |
|---|---|
| Add or remove a hit | double-click the cell (or Return at the cursor) |
| Select hits | click a hit; Shift adds; drag for a rubber band; Cmd+A selects all |
| Delete selected hits | Delete |
| Move the cursor | arrow keys |
| Hear a sound | click its name (held down) |
| Change a sound's numbers | double-click its name, or Tracks > **Drum Sound...** |
| Name a sound | Tracks > **Name Sound...** |

Vertical lines tell the grid apart: bars (black, two pixels), beats (black) and steps inside a beat (grey). A hit's block
is as tall as its velocity; click the velocity in the info line to type one.

Turning Drum Track off asks whether the parts should keep the notes they were recorded with (**In Notes**) or the notes
the map sends (**Out Notes**).

### List Edit

![List Edit: every event of a part as a row.](images/list-edit.png)

View > **List Edit** (Cmd+L) shows every event of a part in a table: time, kind, channel and values. Scroll with the
wheel; arrows move; a digit starts editing the column (Return commits, Esc cancels); Delete removes a row; `-` and `+`
nudge it one grid step; **N** adds an event (a pop-up asks which kind); **F**, or a click on the KIND heading, chooses
which kinds of row to show.

---

### Logical Edit

**MIDI > Logical Edit...** changes many notes at once by a rule. A pop-up first asks *what to do* (Delete, Transpose,
Add to Velocity, Set Velocity, Scale Velocity, Scale Length, Set Length), then a dialog asks *which notes* (a range of
pitch, of velocity and of length: the defaults are every note) and, where the operation needs one, the amount (a
minus sign is allowed for Transpose and Add to Velocity). It works on the notes of the **selected parts**, or of the
part in the **Key Edit** in front. If no note matches, you are told and nothing changes; otherwise it is one undo
step. Values are kept in range (pitch 0-127, velocity 1-127, length at least 1 tick).

## 8. Snap, Quantize, Swing and Track Delay

### Snap

**Snap** (the Snap menu) is the grid the mouse puts things on: where parts and notes land, the length of a note you draw,
the size of a nudge. Choose a note value from 1/1 to 1/64, with **Triplet** or **Dotted**.

- **Auto (Follows Zoom)** picks the finest division that is still at least 12 pixels wide in the view you are using, so
  zooming in gives finer snapping and zooming out coarser.
- **Off** stops snapping altogether.
- **Hold Shift while you drag** to move without snapping, whatever the setting.

### Quantize

![The Quantize pop-up, opened from the info strip.](images/quantize-menu.png)

**Quantize** (the Quantize menu) moves notes onto the grid of the Quantize value. It acts on the selected notes in Key
Edit (or the whole part if none is selected), the part in Drum Edit, or otherwise the selected parts in Arrange (every part of
the track if none is selected).

| Function | Key | What it does |
|---|---|---|
| Over Quantize | Q | every start to its nearest line; a chord moves as one |
| Note-On Quantize | W | each start to its own nearest line; a chord can be pulled apart |
| Iterative Quantize | E | each start moves a percentage of the way (the Strength), so repeating it closes in |
| Quantize Lengths | | every note's end to the nearest line |
| Fixed Length | | every note exactly one Quantize value long |
| Undo Quantize | | puts back the notes a quantize moved, even after other edits |
| Delete Doubles | | of notes with the same pitch, channel and start, keep the longest |

**Edit Quantize...** types the Iterative Strength (0-100 %) and "Don't Quantize" (notes already within that many ticks of a
line are left alone).

### Swing

Swing is live and **per track**. In the Track Info pane, choose a **Swing** grid (No swing, 1/8, 1/16 or 1/32) and an
amount from 50 to 74 % (50 is straight, 58 a light shuffle, 66 the triplet feel). While the song plays, every second step
of the grid is pushed later. The notes themselves do not move, so your editors show the straight grid. Swing affects
playback only: recording, step input, the metronome and an exported MIDI file stay straight. Tracks > **Commit Swing**
writes the swing into the notes when you want it permanent.

### Track Delay

Structure > **Track Delay...** (also in the Track Info pane) plays a track later or earlier by up to 500 milliseconds,
on a MIDI track just as on an audio track: **plus is later, minus is earlier**. Minus is what a slow synth needs (its notes
are sent that much early so that they sound on time); plus holds a track back, for example one whose gear is quicker than
the rest. Trak92 holds every other track back to match the earliest one, so everything is heard together, and the song
position runs from when the earliest sounds. (Songs saved by an earlier version, which only had "send early by 0-500", play
exactly as before; their number is shown with a minus sign.)

---

## 9. Tempo, time signature, markers and locators

### The Master Track

![The Master Track window lists the tempo and signature changes.](images/master-track.png)

View > **Master Track** (Cmd+M) lists every tempo and time-signature change in order. Choose a row with the arrows;
Return or double-click edits it; Delete removes it. The first of each kind is the song's own start and cannot be removed.
**View > Add Tempo Change...** and **Add Signature Change...** add one at the song position. Tempos are typed as a bar, a
beat and a value (20-300). A signature is the number of beats (1-32) and the note a beat is (1, 2, 4, 8, 16, 32): 3/4 is 3
and 4, 6/8 is 6 and 8. A signature starts at a bar line, so changing one moves the bar lines after it and never a note.

Everything follows the signatures: the rulers, the grids in all editors, the transport's bar buttons, and the metronome
and count-in.

### The tempo lane

![The tempo lane and the signature lane under the tracks.](images/global-lanes.png)

Under the tracks the first global lane draws the tempo as a graph (60 to 200 beats a minute, wider if the song goes
outside that). Click empty lane to add a change at the nearest beat; drag a change to move it in time and tempo; click
one and press Delete to remove it (never the first); double-click for a dialog. Drag a rubber band to choose several.

A change can **glide** to the next instead of jumping: click the small square at its corner (it is solid while it
glides). The tempo then moves in a straight line to the next change. A MIDI file export writes a glide as a tempo every
sixteenth note.

Drag the lane's **top edge** to make it taller; click the **arrow** at the left of a lane's name to fold it.

### The signature lane

![The dialog for a time signature change.](images/time-signature.png)

Under the tempo lane, a tag for every time signature change. Double-click a tag for the dialog, or double-click empty lane
to make a change at that bar. Click a tag and press Delete to remove it. Drag a tag sideways to move it to another bar.

### Tempo bend

The two small arrow buttons beside the tempo, and the **,** and **.** keys, slow down or speed up the playback for as long
as you hold them, to line the beat up with a drummer or another machine. It starts as a 1% nudge and grows by a percent
every quarter second up to 8%. Let go and the song's tempo returns. The click, the position, MIDI clock out and what you
record all follow the bent speed, and the tempo map itself is never changed.

### Markers

Transport > **Add Marker...** names a marker at the song position. It shows as a tag at the top of the ruler. Click a tag
to go there; drag it to move the marker; **right-click** the ruler for a pop-up that adds a marker where you clicked or
renames or deletes the one you clicked on. Go to Next / Previous Marker steps through them. There can be 64. Markers are
kept with the song (not in a MIDI file).

### SMPTE time

The info strip shows the song position as SMPTE time, worked out through the tempo map. Options > SMPTE: 24, 25 or 30
fps chooses the frame rate.

---

## 10. Play parameters, Part Info and Track Duck

### The Inspector: play parameters

![The Inspector: play parameters for the selected track and part.](images/inspector.png)

View > **Inspector** opens a window of parameters for the selected track and (beside them) the selected part. They change
what is *played*, never what is stored, so you can always take them off again. Zero is Off.

| Parameter | What it does |
|---|---|
| Transpose | semitones, added to every note |
| Velocity | added to each note's velocity |
| Compression | a percentage of each velocity (50 halves, 200 doubles) |
| Length | a percentage of each note's length |
| Delay | in ticks; negative pushes earlier |

A track's value and a part's value add (transpose, velocity, delay) or multiply (the percentages). Click a value and type
(Return applies, Esc gives up, Tab moves across, Delete turns it off). **Structure > Freeze Play Parameters** makes them
permanent: the selected parts are rewritten as what they play.

Below those, the Inspector has **Bank**, **Program**, **Volume** and **Pan**: what a part sends to the instrument as it
starts (Volume is controller 7, Pan controller 10), so a part (even an empty one) can change the patch and the level. A
part's own value replaces the track's for that part. Entering a value sends it at once so you can hear it. In these
four, 0 is a real value, and Delete turns one Off.

### The Mixer

![The Mixer: a strip for every track, with a pan slider, a volume fader, Mute and Solo, and a level meter on the audio tracks.](images/midi-mixer.png)

Press **X** (or View > **Mixer**) to show the Mixer; press it again to hide it. It has a strip for **every track** that is not a
folder: its number and name (click it to choose the track in Arrange), a pan slider, a volume fader with its reading, and **M**ute
and **S**olo buttons. On an **audio track** the fader is in dB (-inf to +6, a mark every 6 dB, double-click for 0 dB), the pan runs
from -100 (left) to +100 (right), and a **level meter** beside the fader shows what the track puts out (one bar for a mono track,
two for a stereo one, with the peak held for a moment). They are the same controls as in the Track Info pane, so the automation modes
apply: a track whose automation is on Read shows the envelope's value (with an "A") and cannot be dragged. On a **MIDI or drum track** the fader is the
track's **Volume** and the slider its **Pan** (controllers 7 and 10, 0-127: the same values as the Inspector's rows), sent at once on the track's output and
channel and again at the start of each part; double-click for 100 and the middle, and a reading in brackets, such as (100), means nothing is set yet and nothing is sent until you move it. A drag is one undo
step. Moving a fader during playback is heard at once but a MIDI fader is not recorded as events (draw the controller in the automation view).

The strips go side by side, as many as the window's width allows (the wheel and the Left and Right arrows move along). A strip is as tall as the
window up to a limit: once the window is tall enough for two strips of the least height (about 380 pixels), the strips go in **two rows**, the tracks split
between them, and a still taller window makes both rows taller.

### Part Info

![Structure > Part Info...: what the part should not send.](images/part-info.png)

Structure > **Part Info...** (Cmd+I) lists kinds of data the selected parts should *not* send when they play: poly
aftertouch, channel pressure, pitch bend, program change, every controller, and up to four single controllers by
number. Nothing is deleted; the part still holds them and they come back when the box is unticked.

### Track Duck

![Tracks > Track Duck...: the dialog, with the Follow list open.](images/duck.png)

Tracks > **Track Duck...** makes a track's level pump the way a pad does under a kick through a sidechain compressor.
Choose:

- **Amount**: how far the level falls (100 is to silence).
- **Follows**: a grid (every quarter, eighth or sixteenth note) or another track's notes, with an optional **Note** so
  that only the kick of a drum track triggers it. An **audio** track can also follow another **audio** track: it dips
  each time that track gets loud (rises past the **Threshold**, in dB below full scale: 24 if you leave it blank; the
  other track's clip gain counts, not its fader), and not again within 50 ms. A muted source still triggers.
- **Shape** of the recovery (Pump, Hard, Smooth, Slow) and its **Release** length (a note value, so it follows the tempo).
- **Controller** (volume CC 7, or expression CC 11) and **Level** (what it returns to).

On a MIDI track the duck is a controller sent on the track's channels while it plays; it multiplies whatever level the
track already has. On an audio track the duck is done in the mixer (chapter 11). Stopping, or switching it off, puts the
level back. Ducks are made while the song plays and are never stored as events, so a MIDI file export does not contain them.

---

## 11. Audio tracks

Trak92 can play audio files alongside the MIDI, record from your audio interface, and render the audio tracks to a WAV
file. Audio and MIDI start on the same instant.

### Choosing the audio device

![Options > Preferences...: the audio output, input and buffer size, and the other settings.](images/preferences.png)

Options > **Preferences...** (Cmd+,) has three drop-down lists:

- **Audio output**: the device used for the click and for audio tracks (System Default first).
- **Audio input**: the device audio tracks record and monitor from. **Same as Output** uses the output device's own
  inputs (none, on a pair of speakers). You can choose a different device: for example a MacBook playing through its
  speakers and recording from a USB interface. The two are joined into one private device with the output as the clock,
  so they do not need to share a clock.
- **Buffer size**: 32 to 4096 frames, with what that is in milliseconds. 256 frames (about 6 ms) is a good start;
  smaller is less delay but more risk of a dropout.

Changes take effect at once. If the output will not open, the default is used and you are told. If the input cannot be
used, the output's own inputs are used and you are told. A device that is not connected at launch stays in the list and the
default is used meanwhile.

### Making an audio track

- **File > Import Audio...** lists WAV files (16, 24 and 32-bit and float, mono or stereo, any sample rate). The file is
  copied into the project's Audio folder and put on a new audio track, at the song position.
- **Drag a WAV from Finder onto the window.** Dropped on an audio track's row, it goes on that track at the time under the
  pointer; anywhere else it makes a new track. A dotted line shows where it will start while you drag; on a Mac, where the system
  says which file it is, the region it would make is outlined too, as long as the file, with its name in it.
- Or change a track's type to Audio (the track must have no parts) and record onto it.

### Regions

An audio **region** draws its waveform. You can move, copy, split, trim and loop regions as you do parts. A region
cannot be dragged out past the end of its file, nor its start back before the file's start (a looped region can repeat for
as long as you like).

### The audio Track Info pane

![The Track Info pane of an audio track that is armed to record and in Touch mode: its input and output, Auto mode, channels, phase, monitoring, duck, clip gain, fades, pan knob and volume fader.](images/track-info-audio.png)

| Control | What it does |
|---|---|
| Auto | what the fader and knob do to the automation while the song plays: Read, Touch, Latch or Write (below). It is where the Type row was; a track's type is changed from the type column of the track list. The small **S-curve button** beside it makes the automation a smooth curve instead of straight lines |
| Chan | Mono or Stereo (click to change). A stereo file on a mono track is mixed to one channel |
| Inv | inverts the track's phase (polarity), for a microphone that fights another. Black while on |
| Pan | a knob: drag up and down, double-click for centre. Mono sources pan at constant power; stereo ones as a balance |
| Volume | a fader from -inf to +6 dB: drag the thumb or click anywhere on it; double-click for 0 dB |
| Meter | the loudest sample each side after the fader and pan; the peak is held for a moment and a lamp lights at full scale |
| In | the audio input: Default, None, and the device's inputs (one at a time on a mono track, pairs on a stereo one) |
| Mon | input monitoring: Auto, On or Off |
| Delay | plays the track later (positive) or earlier (negative) by up to 500 ms, to line it up with the others: click and type the milliseconds (also Structure > Track Delay...) |
| Out | the output: Default, None, or a specific output or pair (see below) |
| Duck | the same dialog as a MIDI track (chapter 10), done as gain in the mixer |
| Clip | the selected clips' own gain, typed in dB |
| Fade | the selected clips' fade in and fade out (in / out, milliseconds): click for the Region Fades dialog |

**Monitoring:** On always sends the input through the track's fader and pan; Off never does; Auto does it for the track
you are recording on (the selected one) while the song is not playing back. When the input is not being heard and nothing is
playing, the meter shows what is coming in, so you can set a recording level.

![The level meter beside the fader: one bar for a mono track, two for a stereo one, with the peak held and a lamp above.](images/meter.png)

### Output channels

The audio device is opened with all its output channels (up to 32). For a **stereo** track the Out list offers
**Default** (the first two outputs), **None**, then each further pair (**Outputs 3-4**, 5-6...). For a **mono** track it
offers each output on its own (**Output 1**, 2, 3...), which plays the signal as it is with no pan. A track set to an output
the current device does not have plays on the first two, so a song moves between interfaces.

### Recording audio

1. Select an audio track, choose its **In** (and Mon), and arm it.
2. Arm Record and press Space. The track records from the instant the song position starts to move (after the count-in).
3. Press Space to stop. The take is written as a 24-bit WAV in the project's Audio folder (a temporary one for an
   untitled song, moved in at Save As) and put on the track as a region.

Recording is written by a thread of its own so the sound never waits for the disk. A dotted block grows along the track
while it records. The region starts at where the song did, entered by the **device's round-trip latency plus the Recording
offset** in Preferences, so what you played in time lands in time. The front of the file is kept, and the region's start
can be dragged back out to see it. If the disk could not keep up, you are told how much is missing.

**Several tracks at once.** Click the **A** box of an audio track to arm it (a small dot; it fills when the Record button is armed),
and click it again to disarm. Every armed audio track records on one press of Record, each from its own input, into its own file
and region. If no audio track is armed, the selected audio track records. A MIDI track that is selected records at the same time,
so a synth part and a guitar can be played together; the whole take, MIDI and audio, is **one undo step**. Which tracks are armed
is not part of the song: it is not saved, it is not undone, and Undo leaves it as it was.

**Punching in and out** works for audio as it does for MIDI (chapter 6): with **Punch In** and **Punch Out** on, only the stretch
between the locators is kept; or, with the song playing, press Record (or keypad `*`) where you want a take to begin and again
where it should end, as often as you like. A punched take is just that stretch of the song, as a region that begins where the first
sample was taken. What happens to audio already under it follows the **Rec** mode: **Replace** takes it away (a region that runs
across either edge is cut there, and what lies wholly inside goes), while **New Part** and **Overdub** lay the take over it, and the
older region keeps playing underneath.

### Exporting the audio mix

![A long export shows a progress window with a Cancel button.](images/progress.png)

File > **Export Audio Mix...** renders the audio tracks to one stereo 24-bit WAV (the whole song, from the song start to
the song end, or to the end of the last region). **Export Audio Mix Between Locators...** renders only between the locators.
It is the same mixer as playback, run offline as fast as it goes, at the audio device's sample rate. What you hear is what
you get: muted tracks, solo, faders, pans, fades, automation, phase and ducks are all in. MIDI tracks are not in the file.

A long export shows a **progress window** (a bar and a **Cancel** button; Esc does the same). It appears only if the render takes
more than a moment, and Cancel stops it, removes the half-written file and says nothing more.

The mix is measured first. If it goes over full scale you are asked: **Stop**, **Clip** (what is over is cut off) or
**Normalise** (all of it is lowered just enough to fit). **Options > Normalise Audio Export**, when ticked, instead scales
every export so its loudest sample is at full scale and asks nothing.

---

## 12. Automation, tools and fades

### The tool palette

![The tool palette that T opens at the pointer.](images/tool-palette.png)

Press **T** (or choose View > Tool Palette) to open a small palette at the pointer. Pick a tool and it stays in hand,
shows as the pointer's shape over the tracks, and is ticked in the palette until you pick another. **Pointer** puts the
ordinary behaviour back.

Each tool has its picture in the palette, and that picture is the pointer over the tracks. **With the palette open, a
letter picks the tool** and closes it, so **T** then a letter is two quick key presses, and **T, T** goes back to the
Pointer. (The letters mean something else with the palette closed, so they work only while it is open.)

| Tool | Key | What it does |
|---|---|---|
| Pointer | T | the ordinary behaviour |
| Pencil | P | click empty row of a MIDI track to make a part there (a bar, as a double-click does); **drag** along it to make one as long as the drag, to the Snap setting |
| Eraser | E | click a part to delete it; **drag** across several to delete every one in its path (they show selected until you let go) |
| Scissors | I | click a part to cut it there, to the Snap setting (Shift for free) |
| Trim | R | drag from anywhere on a part to trim its nearer end: the left half the start, the right half the end |
| Fade | A | on an audio region, drag from the left half to set its fade in, from the right half its fade out |
| Glue | G | click a part to join it with the next part on its track (MIDI parts); **drag** across several to join all the ones in its path |
| Mute | M | click a part to mute it, or unmute it |
| Zoom | Y | click to zoom in about the pointer (Alt-click: out); drag across the tracks to zoom to fit what you drag over |
| Brush | B | drag along an empty stretch of a MIDI track to make one part as long as the drag, from the nearest bar to the nearest bar (a click makes one bar; it stops at the next part) |

**Each window has its own tool.** The palette sets the tool of the window it was opened over (opened from the menu bar, of the window in front), and a new
window starts with the Pointer. Key Edit has the Pointer, Pencil, Eraser, Scissors, Glue, Zoom and Brush; Drum Edit the Pointer, Pencil, Eraser and Brush; the other windows only the
Pointer; the palette greys out what the window has not, and choosing a tool a window has not (with its letter) gives that window the Pointer. The pointer's shape over a window is the tool of that window.

When several regions are under the pointer, a tool takes the one on top (the later one). Each action, and each stroke of the Pencil, Eraser or Glue, is one undo step. The Pencil, Eraser and Glue work the same way in Key Edit on notes (and in Drum Edit on hits: the Pencil paints them, the Eraser deletes the ones it crosses; a hit is one cell, so there is nothing to glue).

### Fades and crossfades

![An audio region with a fade in and a fade out drawn across it.](images/fades.png)

An audio region has its own **fade in** and **fade out**, on top of the 2 ms click guard it always has. Drag with the
Fade tool, snapped to the Snap setting. A fade is a length of time, so a tempo change leaves it alone, and is never longer
than the region. A fade shows as a line across the region (curved unless it is linear).

A selected audio region also shows a small white **handle** at each end of its fades, at the top of the region; with the ordinary pointer, drag the left one to set the fade in and the right one to set the fade out, as with the Fade tool (the handle sits where the fade ends, at the corner if there is none).

To type a length and choose a curve, select the region and click the **Fade** row of the Track Info pane. The **Region Fades**
dialog sets the fade in and fade out of every selected audio region: a length in milliseconds (0 is none) and a curve for each.

| Curve | What it sounds like |
|---|---|
| Linear | a straight line from silence to full level |
| Equal power | a quarter sine: the level that keeps loudness steady in a crossfade |
| Fast | loud early: a fade in jumps up then eases, a fade out holds and drops away at the end |
| Slow | the other way about: a fade in lingers then rises, a fade out drops quickly then tails off |
| S-curve | gentle at both ends, quickest in the middle |

A fade out is the same curve run backwards. The Fade tool keeps the curve you chose when you drag a length.

![The Region Fades dialog with the Curve list open.](images/region-fades.png)

When a region begins inside an earlier one, dragging the **Fade** tool on the later region's start makes a **crossfade**:
the two get the same length, held to the overlap, and an equal-power curve that keeps the loudness constant while one comes
up and the other goes away. Drag it back to nothing and they are plain again. A split region keeps the fade in on its first
half and the fade out on its second.

### Automation of a MIDI track's controllers

With the automation view on (**A**), a MIDI track's row also grows taller and gets a **box under its name**: Volume,
Pan, Mod Wheel, Expression, Sustain, Pitch Bend, Pressure, Reverb or Chorus. The row then draws that controller's events
over the track's parts as **steps** (a controller holds its value until the next one), each event a small square. They
are ordinary events stored in the part, so Key Edit's lane shows the same ones, and they play, save and export like any
other. Click inside a part to make an event (its time snapped, its height the value; a value is 0 to 127, pitch bend a
centre in the middle); where there is no part nothing is made. Drag an event to move it (it stays inside its part and does
not pass its neighbours), double-click it or press Delete to remove it. A new event goes on the track's channel; a moved
one keeps its own. The choice of controller is a view setting, not an undo step.

### Automation of volume and pan

![The automation view: a volume envelope and a pan envelope over an audio track's row.](images/automation.png)

Press **A** (or View > **Show Automation**) to draw, over every audio track's row, the envelope of a parameter. The tracks
grow taller (to 48 pixels) to give the envelopes room, and each audio track gets a **box under its name** that says
**Volume** or **Pan**: click it to choose which envelope that track shows. Press **A** again and the tracks go back to the
height they had. While it is on, a click on an audio track's row edits the
envelope instead of its clips:

- Click empty row to **make a point** (its time snapped, Shift to leave it free; its height is the value: volume from
  +6 dB at the top to off at the bottom, pan from right at the top to left at the bottom). Drag to carry on moving it.
- Click a point to **take hold of it**. It cannot pass its neighbours.
- **Double-click a point, or press Delete,** to remove it.

Between points the value goes in a straight line (volume in dB); before the first and after the last it holds. The small **S-curve button** beside the Auto field in the Track Info pane (it turns black) joins the points with a smooth curve instead: it still passes through every point and never overshoots the two it runs between. Points are
tied to song time, so they follow tempo changes, and are saved with the song. Playback, the meter and the export all follow
the envelope. While a parameter has points, the fader or knob shows the envelope's value at the playhead (with an "A") and
cannot be dragged: delete the points to hand it back.

**Automation goes with its region.** The volume and pan points under an audio region move with it when you drag it (and are copied when you Alt-drag, copy and paste, or repeat it); what the place it lands on had in that stretch is replaced. Deleting or cutting a region removes the points under it. (A region you only resize, trim or split leaves the points where they are.)

### Writing automation with the fader and knob

Instead of drawing points you can **play** the automation. Choose the track's **Auto** mode in its Track Info pane:

| Mode | What it does |
|---|---|
| Read | the fader and knob follow the automation (and cannot be moved while it has points) |
| Touch | while the song plays, holding the fader or knob writes what you do; when you let go it glides back over about half a second to what was there before |
| Latch | the first touch starts writing, and it goes on writing the value you left until the song stops |
| Write | writes from the very start of the pass, touched or not, with the value the controls show, until the song stops |

Press play, then move the fader (volume) or the knob (pan) as the song plays; you hear the change as you make it. Touch only
writes while you hold the control, and even holding it still writes the value it showed. Each pass is **one undo step**, and a pass
in which you touched nothing leaves none. The points you write are thinned (a point that lies on the straight line between its
neighbours is not kept). With the song stopped, a track that has automation shows the envelope and the fader is not set by the mouse
in any mode.

---

## 13. MIDI ports, clock and sync

### Outputs and inputs

**MIDI > Output...** chooses where Play goes (a list of the system's destinations, or the virtual **Trak92** port).
**MIDI > Input Filter...** opens a small dialog, the twin of Part Info, to drop kinds of MIDI data *as they come in*: poly
aftertouch, channel pressure, pitch bend, program change, all controllers, or up to four controller numbers on their own.
What is dropped is not recorded, does not enter notes in Step Input and is not heard through the track's output; notes are
never dropped. It applies to every input and is remembered.

**MIDI > Input...** chooses where recording comes from. Both are remembered. Each track can also have an output and an input
of its own in the Track Info pane (stored in the song by name), so one song can play to several synths or interfaces. If a
track's output is not connected, it is silent rather than sent somewhere else. Stopping sends a panic to every output in
use.

### MIDI clock out

**MIDI > Clock Out** (off to begin with) makes Trak92 the master for gear that follows a clock: while the song plays it
sends timing clock (24 pulses per quarter note, through the tempo map), Start or Song Position and Continue, and Stop.

### Following a clock

**MIDI > Sync Input...** chooses where another machine's clock arrives (a list of the system's sources, or a virtual port
called "Trak92 sync" for software to send to). **MIDI > Sync to Clock** switches following on. Then **Play waits for the
master**: press Play and the info strip says "Clock: waiting"; when the master sends Start, the song starts from the
beginning, and with Song Position and Continue it starts from there. The song runs at the master's speed (the tempo bend is
off), and the master's Stop stops it, leaving Play armed. The Stop button, Space or Esc stops and disarms. Only the clock is
listened to on this input, never notes.

### Live edits

The song need not be stopped to change it. Edits made while it plays (moving a note, dragging a part, drawing a controller,
quantizing, undoing...) are carried into the play within a tenth of a second: what has been sent stays sent, sounding notes
end where the edited song says, and everything after this moment is the new song. The same goes for mute, solo, the
click, the cycle and the locators. Edits to the song do not apply while recording.

---

## 14. Files, import and export

### The song format

A song is saved as **.mtk**, Trak92's own format, which keeps everything a MIDI file cannot: loops, mute and solo state,
the locators and cue points, markers, folders, per-track outputs and swing, automation, audio regions. Standard MIDI Files
are for import and export only. **Open** reads both by what the file contains, not by its name.

A MIDI file opens as an unsaved song: its name is shown in the title, and Save asks for a name (proposing the same one with
.mtk) and never writes over the MIDI file.

### Project folders

**Save As** makes a **folder** of the song's name and saves the song inside it: naming a song `Tune` in `Music` writes
`Music/Tune/Tune.mtk`, with its audio files in `Music/Tune/Audio/`. Audio is stored by its name relative to the project, so
**the folder can be moved or copied as a whole**. An untitled song keeps its audio in a temporary folder that Save As moves
into the new project (and that is removed if you quit without saving).

### Clearing out unused audio

Recording and importing leave files in the project's `Audio` folder, and deleting a region does not delete its file (Undo could
bring it back). **File > Clean Up Audio Folder...** finds the WAV files in that folder which nothing uses, tells you how many
and how big they are, and on your say-so moves them to the **Trash** (the Finder's Trash on a Mac, the home Trash on Linux),
so you can still get them back. A file counts as used if the song has a region that plays it, or if Undo or Redo can still bring
back a song that does, so nothing you can reach with a key press is ever removed. It is for projects (a song saved in its own
folder); an untitled song's temporary folder goes by itself.

### The File menu

| Command | What it does |
|---|---|
| New / Open... | Cmd+N / Cmd+O. Asks first if there are unsaved changes |
| Save / Save As... | Cmd+S / Shift+Cmd+S |
| Export MIDI File... | a Standard MIDI File, format 1 (a tempo track and a track per song track) |
| Export MIDI File (One Track)... | format 0, with every track merged: many hardware players want this |
| Export Audio Mix... | see chapter 11 |
| Export Audio Mix Between Locators... | |
| Import MIDI File... | adds a file's tracks below the current ones, as one undo step; the audio files of any audio tracks are copied into this project |
| Import Audio... | see chapter 11 |
| Clean Up Audio Folder... | moves the audio files that nothing uses to the Trash (see below) |
| Revert | goes back to the last saved version (after asking) |
| Recent files | the last five opened or saved |

A MIDI file export is a copy: the document keeps its name and its unsaved-changes state. Loops are written out as the notes
they play, and mute, solo, the locators and cue points are left out.

Opening a format 0 file that uses several channels makes a track per channel ("Channel 3", "Drums" for channel 10). Anything
that would throw away unsaved changes (New, Open, Quit, a file dropped on the window) asks first: **Save**, **Don't Save**,
or **Cancel**. Dropping a song or MIDI file on the window opens it.

### The file dialogs

![The Open dialog.](images/open-dialog.png)

Click selects and double-click opens. Return answers the heavy-outlined button and Esc cancels. Cmd+Up goes to the enclosing
folder and Cmd+Down enters the selected one. In Open, type a letter to jump to a file and Backspace goes up a folder. In Save As,
type the name (".mtk" is added if you leave it off); choosing an existing file asks before replacing.

### Auto save

If **Auto save** is on in Preferences, Trak92 writes a backup of a song with unsaved changes every few minutes to
`Backup.mtk` in its settings folder. It never overwrites the document and never clears its changed state. After a crash,
open it like any other song.

---

## 15. Preferences and the keyboard

### Preferences

Options > **Preferences...**:

| Setting | What it does |
|---|---|
| Hover Help | the balloon text on or off |
| Remember the Arrange zoom | the zoom is kept for the next run |
| Reverse the scroll direction | the wheel and trackpad scroll the other way |
| Smooth screen updates (vsync) | each picture is shown at the screen's refresh, so a window dragged fast does not tear; turn it off to show every picture at once (a dragged window then keeps closer to the pointer but can tear). It takes effect at once |
| Play starts from the last start position | Play goes back to where playing last began |
| Play starts from the selection | Play starts at the selected part (wins if both are on and something is selected) |
| Auto save | every 2 to 30 minutes (0 is off) |
| Audio output / Audio input / Buffer size | chapter 11 |
| Recording offset | trims where a recorded audio take lands, in milliseconds (-500 to 500) |

The settings are kept in a plain text file, `preferences`, in `~/Library/Application Support/Trak92/`, together with the
list of recent files.

### Keyboard shortcuts

![Options > Keyboard Shortcuts...: every command with its key.](images/shortcuts.png)

**Options > Keyboard Shortcuts...** lists every command with its key. Choose one and press Return (or double-click it, or
choose *Set Key...*), then press the key or combination you want; it is taken from whichever command had it. Delete or
**Clear** leaves a command with none.

The drop-down at the top picks the **set**:

- **Trak92** (the keys in chapter 16),
- **Cubase 1.x / 2.x** (the handbook's keys: Cmd where the book says Control, S solo, Q quantize, Space and Enter to play),
- **Ableton style** (Cmd+E split, Cmd+D repeat, Cmd+U quantize, Cmd+L cycle, F9 arm, 0 mute),
- **Logic style** (R arm, C cycle, K click, S solo, M mute, I / O punch, Q quantize, Cmd+R repeat, Cmd+T split),
- and then your own.

The four built-in sets cannot be changed: changing a key in one makes a copy, "Custom 1", for your changes. **New** makes a
copy by hand (up to eight), **Rename** types a new name, and **Delete Set** removes one. The menus show the keys in force,
and OK keeps them. The arrows, the cue digits, the numeric keypad and `,` `.` (tempo bend) stay where they are.

---

## 16. Keyboard shortcuts

These are the default **Trak92** set. Change them in Options > Keyboard Shortcuts.

### File and Edit

| Key | Command |
|---|---|
| Cmd+N / O / S | New, Open, Save |
| Shift+Cmd+S | Save As |
| Cmd+Q | Quit |
| Cmd+Z / Shift+Cmd+Z | Undo / Redo |
| Cmd+X / C / V | Cut / Copy / Paste |
| Cmd+A | Select All |

### Windows and view

| Key | Command |
|---|---|
| Cmd+D | Drum Edit |
| Cmd+L | List Edit |
| Cmd+M | Master Track |
| Cmd+, | Preferences |
| Cmd+I | Part Info |
| Cmd+ + / Cmd+ - | Zoom In / Out (time) |
| Shift+Cmd+ + / - | Taller / Shorter Tracks |
| Cmd+1 / 2 / 3 | Window zoom 1x / 2x / 3x |
| T | Tool palette (at the pointer) |
| A | Show / hide automation |

### Tracks and parts

| Key | Command |
|---|---|
| Cmd+T | New Track |
| Cmd+P | New Part |
| Cmd+K | Repeat Parts |
| Cmd+B | Split at Song Position |
| Cmd+J | Glue Parts |
| S | Solo Track |
| Delete | Delete the selected parts (or notes) |
| Up / Down / Left / Right | choose the track / part when no editor is open |

### Transport

| Key | Command |
|---|---|
| Space | Play / Stop |
| Return | Play |
| Esc | Stop |
| Home | Stop and rewind |
| R | Record Arm |
| M | Metronome |
| C | Cycle |
| I / O | Punch In / Punch Out |
| `[` / `]` | Set Left / Right Locator |
| `,` / `.` | Tempo bend |
| 1-9 | go to cue point 1-9 |
| Shift+1-9 | store cue point 1-9 |

### Quantize

| Key | Command |
|---|---|
| Q | Over Quantize |
| W | Note-On Quantize |
| E | Iterative Quantize |

### In Key Edit

| Key | Command |
|---|---|
| Arrows | nudge the selection (Shift: an octave) |
| Option-drag | drag copies |
| Alt-drag in a lane | draw with a pencil (Alt+Shift: a straight slope) |
| Delete | remove the selected notes |

---

## 17. Troubleshooting

**There is no sound from my synth.**
Check MIDI > Output... points at it. Check the track's **Output** in the Track Info pane (if it names an output that is not
connected, the track is silent until it is). Check the track's channel matches the instrument's. The **OUT** lamp flashes
when anything leaves; if it flashes and you hear nothing, the problem is downstream. Check the track is not muted, and that
nothing else is soloed.

**The keyboard is not being recorded.**
Check MIDI > Input... and that the **IN** lamp flashes when you play. Check the track is armed (the **A** box) and Record is
armed. A track whose Input is set to something that is not connected records nothing until it is.

**Everything is slightly late or early.**
Set **Track Delay** to a minus number for a synth that sounds late, and the **Recording offset** in Preferences for audio. The tempo field
shows the song's tempo, and the tempo bend buttons only act while held.

**The audio is crackling or dropping out.**
Raise the **Buffer size** in Preferences (Options > Preferences...). If you use two different devices for output and input,
using one interface for both is the most reliable.

**Audio recording does nothing.**
The track must be an audio track with an **In** selected (not None). macOS must have allowed Trak92 the microphone
(System Settings > Privacy & Security > Microphone). Check the meter: it shows the level coming in while nothing is
playing.

**The mix I exported is quiet or distorted.**
Check the prompt when it measures the mix: Normalise lowers the whole mix to fit; Clip cuts what is over. Turn on
**Options > Normalise Audio Export** to make every export as loud as it can be without clipping.

**Linux notes.**
The Linux version uses ALSA. The MIDI output is a virtual port named "Trak92" that you connect with `aconnect` or your
synth's own patching. It has been built and tested against a container with no sound card; it has not yet been tried
widely on real hardware. Real-time priority is asked for and quietly not had without rights for it, in which case timing is
less tight.

---

## 18. What is not there (yet)

To save you looking for them: Trak92 does not have plugins, a virtual-instrument host, notation, audio time-stretching,
audio editing beyond region and fade operations, or MIDI Machine Control. In the list of things still to come:

- A mark on the ruler for the punch range, preroll, and Punch Cycle.
- Automation of MIDI controllers.

---

*Trak92's Chicago-style text face is ChiKareGo2 by Giles Booth, licensed CC BY. SDL2 is zlib-licensed.*
