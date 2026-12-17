# Trak92

[![Build](https://github.com/martincurkovic/trak92/actions/workflows/build.yml/badge.svg)](https://github.com/martincurkovic/trak92/actions/workflows/build.yml)
[![Tests](https://github.com/martincurkovic/trak92/actions/workflows/test.yml/badge.svg)](https://github.com/martincurkovic/trak92/actions/workflows/test.yml)
[![Downloads](https://img.shields.io/github/downloads/martincurkovic/trak92/total?label=downloads)](https://github.com/martincurkovic/trak92/releases)
[![C11](https://img.shields.io/badge/language-C11-blue)](https://en.cppreference.com/w/c/11)
[![SDL2](https://img.shields.io/badge/SDL-2.0-orange)](https://www.libsdl.org/)
[![Platforms: macOS, Windows, Linux](https://img.shields.io/badge/platforms-macOS%20%7C%20Windows%20%7C%20Linux-lightgrey)](#what-you-need)
[![License: GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-blue)](LICENSE)

**A MIDI and audio sequencer that looks like a Mac System 7 application.**

Trak92 is modelled on Cubase 1.x and 2.x and Cubase Audio, the Atari ST and Macintosh programs of 1989-1994.
You record MIDI, edit it in a piano roll, a drum grid or a list, lay audio recordings beside it, and play the
whole song from one transport. It has no plugins and no notation: your synthesizers, drum machines and audio
interface make the sound.

It is written in plain C11 with SDL2 and runs on macOS, Windows and Linux. The program is under a megabyte and
starts quickly.

![The Trak92 Arrange window, with a menu bar, a ruler, a list of tracks and their parts, and the transport bar along the bottom](docs/images/window.png)

## What you can do

- **Record MIDI** from a keyboard, into a new part, over what is there, or replacing it. Record several tracks at
  once, with a count-in, a metronome, and punch in and out. No keyboard? Musical Typing turns the letter keys into
  a piano, and Step Input enters notes one at a time.
- **Edit notes** in Key Edit (a piano roll), Drum Edit (a grid with a drum map) or List Edit (every event on a
  row). Quantize in several ways, add swing, transpose, or pick notes out with the Logical Editor.
- **Arrange** tracks and parts: move, copy, repeat, split and glue them, loop a part by dragging its end, and
  group tracks in folders.
- **Set the tempo and time signature** as the song goes, and draw tempo changes in the tempo lane. Add markers,
  locators and cycle points.
- **Record and mix audio** on audio tracks beside the MIDI: import WAV files, fade and crossfade regions, automate
  volume and pan, duck one track under another, and export a stereo mix.
- **Shape the sound without editing the notes.** Each track and part has play parameters (transpose, velocity,
  compression, length and delay), and there is a Mixer with faders, pan, mute and solo.
- **Keep in time with other gear.** Send MIDI clock, or follow the clock of another machine. Bend the tempo while
  you play.
- **Save everything.** Trak92 has its own song format, `.mtk`, that keeps loops, mutes, locators and the rest. It
  also opens and exports Standard MIDI Files.

Everything you do can be undone, most things can be changed while the song plays, and you can rest the pointer on
any control to see what it does. The keyboard shortcuts can be changed, with sets that match Cubase, Ableton Live
and Logic.

## Getting Trak92

- **Download it.** Every release is three files on the [Releases page](https://github.com/martincurkovic/trak92/releases):
  `Trak92-<version>.dmg` for macOS, `Trak92-linux.AppImage` for Linux and `Trak92-Setup.exe` for Windows.
  The program looks there by itself: once a day at startup it quietly checks for a newer release, and when there is one
  it says so, shows the release notes and links to the page for the download (Skip This Version keeps it quiet).
- **Or build it yourself.** It takes a C compiler, SDL2 and one `make`. [BUILDING.md](BUILDING.md) has the steps
  for each system.

On macOS, drag the app from the disk image to Applications. The app is not signed yet, so the first time you
open it: right-click it, choose **Open**, and confirm. The Linux AppImage needs FUSE 2 to run, unless you extract
it first.

## What you need

| | Minimum | Comfortable |
| --- | --- | --- |
| **macOS** | 10.13 High Sierra on an Intel Mac, 11 Big Sur on Apple Silicon | A Mac from the last five years |
| **Windows** | Windows 10 or 11, 64-bit | |
| **Linux** | A 64-bit distribution with ALSA and SDL 2.0.10 or newer | PipeWire or PulseAudio, with their ALSA layer |
| **Processor** | Any 64-bit x86 or Apple silicon processor from about 2010 or later, with two cores | Any recent processor |
| **Memory** | 256 MB free | 1 GB free |
| **Disk** | 30 MB for the program | A few GB for songs with audio |
| **Screen** | 640 x 448 pixels | 1024 x 768 or larger |

Trak92 draws everything itself and is light on the machine. These figures are estimates from one M-series Mac, not
from tests on old or slow hardware. A MIDI keyboard or interface is optional. To record audio you need an audio
input; recordings are 24-bit WAV files of about 16 MB a minute for a stereo track at 44.1 kHz.

## Quick start

1. **Run it.** Trak92 opens with a short demo song. Press **Space** to play it, and again to stop.
2. **Connect your gear.** Choose **MIDI > Output...** for where the music plays and **MIDI > Input...** for where
   recording comes from. On macOS and Linux, Trak92 also makes virtual MIDI ports that other programs on the same
   computer can use.
3. **Record something.** Click the **A** box of a MIDI track to choose it, press **R** to arm recording, then
   press **Space** to start and stop. The metronome is on; **M** switches it off.
4. **Edit it.** Double-click the new part to open Key Edit. Draw and drag notes, quantize with **Q**, and undo
   anything with **Cmd+Z**.
5. **Learn the rest.** The diamond at the left of the menu bar has **User Manual**, which starts with "Your first
   song in ten minutes". Resting the pointer on a control also shows a short explanation of it.

| ![Key Edit, the piano roll](docs/images/key-edit.png) | ![Drum Edit, the step grid](docs/images/drum-edit.png) |
|---|---|
| Key Edit | Drum Edit |

## Useful keys

| Key | What it does |
| --- | --- |
| Space | Play, or stop |
| Return, Esc | Play, stop |
| Home | Rewind |
| R | Arm recording |
| M, C | Metronome on or off, Cycle on or off |
| Q, W, E | Over Quantize, Note-On Quantize, Iterative Quantize |
| Cmd+Z, Shift+Cmd+Z | Undo, redo |
| Double-click a part | Open it in Key Edit |
| T | Show the tools palette |
| A | Show or hide automation |
| X | Show or hide the Mixer |
| Cmd+I | Show Part Info |

Cmd is the Ctrl key on Windows and Linux. To change any shortcut, use **Options > Keyboard Shortcuts...** The
manual has the full list.

## macOS, Windows and Linux

Trak92 uses each system's own MIDI and audio: CoreMIDI and CoreAudio on macOS, WinMM and WASAPI on Windows, and
ALSA on Linux.

- **Windows has no virtual MIDI ports.** Trak92 sends MIDI to the first output device (the Microsoft GS Wavetable
  Synth that comes with Windows, so it makes sound at once) and listens to the first input. To use another device,
  choose it in the track's Output and Input boxes. To send MIDI to another program, install a loopback driver such
  as loopMIDI.
- **Linux needs ALSA**, with its sequencer (`snd-seq`) for MIDI.

## Status

Trak92 is working software that you can make music with. The MIDI sequencer does nearly everything in *The
Complete Cubase Handbook* (Weyers, 1992), and audio tracks can record, play, edit and export.

A few things to know before you use it:

- **Only the Mac version has been tried on real hardware.** Windows and Linux build and pass the tests, but their
  MIDI and audio timing, latency and device handling still need testing on real machines. If you have one, please
  try Trak92 on it and say what you find.
- **Some things are still to come:** Mix cycle and Punch Cycle, a mark on the ruler for the punch range, preroll,
  Match Quantize and Auto Quantize, and the rest of the list in [TODO.md](TODO.md).
- **Some things are not planned:** plugins, virtual instruments, notation, MIDI Machine Control, and a sample
  editor (audio is cut, faded and crossfaded as regions, not sample by sample).

## Licence

Trak92 is free software under the GNU General Public License, version 3 or later. The licence is in
[`LICENSE`](LICENSE).

It uses SDL2 (zlib licence) and, for its Chicago-style text, the ChiKareGo2 typeface by Giles Booth (CC BY 4.0;
the credit is in `tools/ChiKareGo2.txt` and in the About box). Trak92 is not affiliated with Apple or Steinberg.

## Documentation

| File | What it is for |
| --- | --- |
| [docs/MANUAL.md](docs/MANUAL.md) | The user manual. It is also inside the program, under the diamond menu's **User Manual**. |
| [BUILDING.md](BUILDING.md) | How to build, run, test and package Trak92 on each system. |
| [TODO.md](TODO.md) | What is done and what is next. |
| [NOTES.md](NOTES.md) | Why Trak92 is the way it is: the goals, the design decisions and a map of the source files. |
| [AGENTS.md](AGENTS.md) | The rules to follow when changing the code. It is written for AI coding assistants, but it applies to everyone. |

## For developers

- **The code has two halves.** `src/core/` is the engine: the song, the scheduler, the player and the file
  formats. It knows nothing of SDL or the screen, and MIDI leaves it only through one callback. The rest of `src/`
  is the application and its windows, drawn by hand into a framebuffer. The parts that differ between systems are
  the files ending in `_macos`, `_linux` and `_win`, and `tests/` holds one small test program per area.
- **A few rules keep it simple.** The windows never edit the song themselves: they report a click or a drag, and
  `app.c` makes the change, which is where undo lives. A separate thread with real-time priority sends the MIDI,
  so notes stay on time however busy the screen is.
- **The manual is part of a feature.** When you add or change something a user does, describe it in the manual.

## Releases

A release is a git tag, `v1.2.3`. Pushing the tag runs the tests on all three systems and, if they pass, builds a
disk image, an AppImage and a Windows installer and attaches them to a draft GitHub release, to look over and
publish by hand. [BUILDING.md](BUILDING.md) has the details.
