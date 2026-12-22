# Building Trak92

Trak92 is plain C11 with one library, SDL2. The steps are the same on every system: install a C compiler and
SDL2, then type `make` in this folder. The Makefile works out which system it is on.

The tests need neither SDL2 nor a window, so they run anywhere, including on a machine with no screen, sound
card or MIDI gear. The few tests that need hardware print SKIPPED and pass.

## What you need

| System | What to install |
|---|---|
| **macOS** | The Xcode command-line tools (`xcode-select --install`) and SDL2 (`brew install sdl2`) |
| **Linux** | A compiler and make (`sudo apt-get install build-essential`), then `libsdl2-dev` and `libasound2-dev`. SDL2 must be 2.0.10 or newer. |
| **Windows** | [MSYS2](https://www.msys2.org/). In its shell: `pacman -S make python mingw-w64-x86_64-gcc mingw-w64-x86_64-SDL2`. Build in the **MINGW64** shell. |

Python 3 is needed only for the user manual (`make manual`) and for the test of the tool that builds it.

## Build and run

    make

The program is then at:

| System | Where |
|---|---|
| macOS | `./build/trak92` |
| Linux | `./build/linux/trak92` |
| Windows | `build/windows/trak92.exe`. It needs `SDL2.dll` beside it; copy it there from `C:\msys64\mingw64\bin`. |

To run it:

    ./build/trak92                  # starts with a short demo song
    ./build/trak92 song.mtk         # opens a song (.mtk) or a MIDI file (.mid)
    ./build/trak92 --list-midi      # lists the MIDI destinations and sources
    ./build/trak92 --midi NAME      # plays to the destination whose name matches NAME
    ./build/trak92 --midi-in NAME   # records from the source whose name matches NAME

On macOS and Linux the program makes two virtual MIDI ports for other programs on the same computer: an output
called "Trak92" and an input called "Trak92 in" (and "Trak92 sync" for a clock to arrive on). Do not connect the
output back into the input, or what you play will feed back on itself. Windows has no virtual MIDI ports, so there
the program uses the first MIDI output and input devices instead.

## Make targets

| Command | What it does |
|---|---|
| `make` | Builds the program |
| `make test` | Runs every test |
| `make SAN=1 test` | Runs the tests under AddressSanitizer and UBSan |
| `make clean` | Deletes `build/` |
| `make manual` | Builds `build/Trak92-Manual.html`, the user manual as one page |
| `make manual-pdf` | Also makes a PDF of the manual, if Chrome, Brave, Edge or Chromium is installed |
| `make app` | Builds `build/Trak92.app`, a double-clickable app for Intel and Apple Silicon Macs, with SDL2 inside it |
| `make dmg` | Builds `build/Trak92-<version>.dmg` from that app |

Things to know:

- **Run `make clean` after switching `SAN` on or off.** Make does not notice that the compiler flags changed,
  and a mix of sanitized and ordinary object files fails to link.
- **AddressSanitizer is linked into the tests only, never into the program.** With it, SDL2's initializer aborts
  at load time on macOS, before `main()` runs. The program gets UBSan alone.
- **`make app` and `make dmg` need the network the first time.** `make app` downloads the official SDL2 framework
  (checking its SHA-256) into `build/sdl2`; `make dmg` installs `dmgbuild` into `build/dmgenv`. Both are under
  `build/`, so `make clean` removes them and they are fetched again next time. On macOS before 10.13, `make app`
  instead builds a native single-architecture bundle with the installed SDL2 dylib copied inside it (no download
  needed, but `sdl2-config`/the dylib must be installed, for example from MacPorts).
- **The app and the disk image are not signed for distribution.** `make app` signs the bundle ad hoc, which is
  enough to run it on the Mac that built it. To give it to other people it needs a Developer ID signature and
  notarisation (see NOTES.md).

## Tests

    make test
    make SAN=1 test

There is one small test program for each area of the program. A change is done when `make SAN=1 test` passes
with no compiler warnings. The timing-sensitive suites (the scheduler, the player, the app and the MIDI output)
depend on the machine being reasonably free, so run them more than once before trusting a change to them.

**If a CoreMIDI test prints SKIPPED.** macOS's MIDI server starts on demand and exits when idle. A few times
during development `MIDIClientCreate` returned -304 at once, even for a bare 20-line probe program, and it
cleared by itself minutes later; the cause was never found. The CoreMIDI tests therefore try the raw API first
(`tests/coremidi_probe.c`). If the system itself refuses, they print SKIPPED and pass. If the raw API works and
Trak92's code does not, that is a real failure. The program itself retries for two seconds and then carries on
with the message "CoreMIDI error -304; playing silently".

## What the CI does

`.github/workflows/test.yml` builds Trak92 and runs the tests on Linux, macOS and Windows on every push and
every pull request. Each job uses that system's own compiler and its own MIDI and audio interfaces; nothing is
cross-compiled.

## Checking Windows and Linux from a Mac

- **Windows.** With [Zig](https://ziglang.org/) and [Wine](https://www.winehq.org/), the program and its tests
  can be built with `zig cc -target x86_64-windows-gnu` and run. You also need the official SDL2 MinGW
  development package (`SDL2-devel-<version>-mingw.tar.gz`). The flags are
  `-D_USE_MATH_DEFINES -lwinmm -lole32 -luuid -lshell32 -lpthread`, plus SDL's
  `-lmingw32 -lSDL2main -lSDL2 -lgdi32 -lsetupapi -limm32 -lversion -loleaut32`. The MIDI loopback tests skip
  themselves (Windows has no virtual MIDI ports); everything else should pass under Wine.
- **Linux.** `tools/linux/run.sh` builds and tests everything in a Docker container. The container has no sound
  card, so the audio device test runs on ALSA's null device and the MIDI loopback test skips itself.

Neither check covers what only real hardware shows: MIDI devices, audio timing and latency, and the system
Trash. If you have a Windows or Linux machine, please try Trak92 on it and report what happens.

## Making a release

A release is a git tag:

    git tag v1.2.3
    git push --tags

Pushing the tag runs `.github/workflows/build.yml`. It first runs the tests on all three systems, and only if
they pass does it build the three packages and attach them to a **draft** GitHub release, to look over and
publish by hand:

| File | Made by |
|---|---|
| `Trak92-macos.dmg` | `make app` and `make dmg` |
| `Trak92-linux.AppImage` | The AppImage tool, with the program, SDL2 and the manual inside |
| `Trak92-Setup.exe` | [Inno Setup](https://jrsoftware.org/isinfo.php), from `assets/windows/Trak92.iss` |

The version is the tag. `tools/version.sh` finds the nearest `v1.2.3` tag and removes the v, and the Makefile
passes the result to the compiler as `TRAK92_VERSION`; without a tag the program shows the default in `src/app.h`.
So do not write a version number into the code.

Publishing the draft also runs `homebrew-tap.yml`, which bumps only the version and sha256 lines of
`Casks/trak92.rb` in [martincurkovic/homebrew-tap](https://github.com/martincurkovic/homebrew-tap) — the cask
itself, caveats included, lives in the tap repo — so `brew install --cask martincurkovic/tap/trak92` gets the
release. It pushes with a fine-grained PAT with Contents read/write on only the tap repo, kept as the
`TAP_REPO_TOKEN` secret of this repository.

## Tools for working on the program

    ./build/trak92 --shot out.bmp 640x480
    ./build/trak92 --shot out.bmp 640x480 key drum list
    ./build/trak92 --bench

`--shot` draws one frame to a BMP without opening a window, which is how the manual's pictures are made. Words
after the size choose what is open: `key`, `drum` and `list` for the editors; `open`, `save`, `ask`, `metro` and
`prefs` for dialogs; a number for a menu; and `hover=X,Y` to rest the pointer somewhere. The full list is in
`src/main.c`, and `tools/make_manual_images.sh` shows the ones the manual uses. `--bench` times drawing,
presenting and live resizing.

## The user manual

The manual is `docs/MANUAL.md`. `make manual` turns it into a single page, `build/Trak92-Manual.html`, with
`tools/md2html.py`, and `make app` puts that page inside the app, where the diamond menu's **User Manual** opens
it. The manual's pictures are in `docs/images` and are kept in the repository, so a fresh clone can build the
manual without building the program first.

When you add or change something a user does, describe it in the manual. Its pictures are made by
`tools/make_manual_images.sh` (from `--shot`, enlarged by `tools/bmp2png.py`); run it again when a screen changes.
