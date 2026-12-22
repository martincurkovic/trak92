# Plain C11 + SDL2. `make` builds, `make test` runs the tests, `make SAN=1` adds
# sanitizers (use it while developing).
#
# AddressSanitizer is applied to the tests only. Linked into the SDL app it makes
# libSDL2's own initializer abort at load time on macOS, before main() runs, so
# the app gets UBSan alone.
CC      ?= cc
CFLAGS  += -std=c11 -Wall -Wextra -Wpedantic -O2 -g
# The version: the nearest tag v1.2.3 (without the v), else the default in src/app.h (tools/version.sh). (No comment after the assignment: its spaces would be part of the value.)
TRAK92_VERSION := $(shell tools/version.sh)
CFLAGS  += -DTRAK92_VERSION='"$(TRAK92_VERSION)"'
SDL_CFLAGS := $(shell sdl2-config --cflags)
SDL_LIBS   := $(shell sdl2-config --libs)
BUILD := build
# for the tests that link libSDL2 and so cannot have AddressSanitizer (see test_beep)
TEST_UBSAN := -fsanitize=undefined
# Apple LLVM 6 (Xcode 6, macOS 10.9) has no sanitizer runtimes; ask the compiler rather than guessing its version.
HAVE_SANITIZERS := $(shell printf 'int main(void){return 0;}\n' | $(CC) -x c -fsyntax-only -fsanitize=undefined - >/dev/null 2>&1 && echo 1)
ifeq ($(HAVE_SANITIZERS),)
TEST_UBSAN :=
endif

# The platform: CoreMIDI and CoreAudio on macOS, ALSA (the sequencer for MIDI, PCM for audio) on Linux. Everything outside src/core/*_macos.c / *_linux.c is portable.
UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
PLAT_MIDIOUT := src/core/midiout_macos.c
PLAT_MIDIIN  := src/core/midiin_macos.c
PLAT_AUDIO   := src/core/audiodev_macos.c
PLAT_PROBE   := tests/coremidi_probe.c
PLAT_TRASH   := src/core/trash_macos.m
PLAT_TRASH_LIBS := -framework Foundation
PLAT_PINCH   := src/pinch_macos.m
PLAT_DRAG    := src/dragpreview_macos.m
PLAT_FETCH   := src/fetch_posix.c
PLAT_PINCH_LIBS := -framework Cocoa
PLAT_MIDI_TESTS := $(BUILD)/test_midiin $(BUILD)/test_midiout
PLAT_LIBS       := -framework CoreMIDI -framework CoreAudio -framework AudioToolbox -framework AudioUnit -framework CoreFoundation
PLAT_MIDI_LIBS  := -framework CoreMIDI -framework CoreFoundation
PLAT_AUDIO_LIBS := -framework AudioToolbox -framework AudioUnit -framework CoreAudio -framework CoreFoundation
# Before macOS 10.13 (Darwin 17) `make app` makes a native bundle with the installed SDL2 dylib (see tools/make_app_legacy.sh).
MACOS_PRE_10_13 := $(shell test `uname -r | cut -d. -f1` -lt 17 2>/dev/null && echo 1)
LIBM :=
else ifneq (,$(or $(findstring MINGW,$(UNAME_S)),$(findstring MSYS,$(UNAME_S)),$(findstring Windows,$(OS))))
# Windows, built with MSYS2's MinGW-w64 (gcc, make, SDL2 from its repositories): WinMM for MIDI, WASAPI for audio, the Recycle Bin for the trash. See .github/workflows/test.yml.
BUILD := build/windows
CFLAGS  += -D_USE_MATH_DEFINES -D__USE_MINGW_ANSI_STDIO=1 -D_DEFAULT_SOURCE -Wno-format-truncation
PLAT_MIDIOUT := src/core/midiout_win.c
PLAT_MIDIIN  := src/core/midiin_win.c
PLAT_AUDIO   := src/core/audiodev_win.c
PLAT_PROBE   := tests/winmm_probe.c
PLAT_TRASH   := src/core/trash_win.c
PLAT_TRASH_LIBS := -lshell32
PLAT_FETCH   := src/fetch_win.c
# the program's icon, linked into the .exe (windres, from MinGW)
PLAT_RES     := $(BUILD)/trak92_res.o
# (MinGW's gcc comes without the UBSan runtime, so asking for it fails at the link)
TEST_UBSAN :=
PLAT_PINCH   := src/pinch_other.c
PLAT_DRAG    := src/dragpreview_other.c
PLAT_PINCH_LIBS :=
PLAT_MIDI_TESTS :=
PLAT_LIBS       := -lwinmm -lole32 -luuid -lshell32 -lm -lpthread
PLAT_MIDI_LIBS  := -lwinmm -lm -lpthread
PLAT_AUDIO_LIBS := -lwinmm -lole32 -luuid -lm -lpthread
# (scheduler.c sets the system timer with winmm, so every test with the engine in it needs that library)
LIBM := -lwinmm -lm -lpthread
else
BUILD := build/linux
CFLAGS  += -D_DEFAULT_SOURCE -Wno-format-truncation      # (gcc warns of every snprintf into a name field that could in theory be cut; they are all meant to cut)
PLAT_MIDIOUT := src/core/midiout_linux.c
PLAT_MIDIIN  := src/core/midiin_linux.c
PLAT_AUDIO   := src/core/audiodev_linux.c
PLAT_PROBE   := tests/alsa_probe.c
PLAT_TRASH   := src/core/trash_linux.c
PLAT_TRASH_LIBS :=
PLAT_PINCH   := src/pinch_other.c
PLAT_DRAG    := src/dragpreview_other.c
PLAT_FETCH   := src/fetch_posix.c
PLAT_PINCH_LIBS :=
PLAT_MIDI_TESTS := $(BUILD)/test_midiin
PLAT_LIBS       := -lasound -lm -lpthread
PLAT_MIDI_LIBS  := -lasound -lm -lpthread
PLAT_AUDIO_LIBS := -lasound -lm -lpthread
LIBM := -lm -lpthread
endif
# UNIVERSAL=1 (what `make app` does): arm64 and x86_64 in one binary for macOS 10.13 (Intel; Apple Silicon starts at 11) and later, against the official SDL2 framework
# that tools/fetch_sdl.sh puts in build/sdl2 rather than Homebrew's (which is arm64 only, and built for the newest macOS).
ifdef UNIVERSAL
BUILD := build/universal
CFLAGS  += -arch arm64 -arch x86_64 -mmacosx-version-min=10.13
LDFLAGS += -arch arm64 -arch x86_64 -mmacosx-version-min=10.13 -Wl,-rpath,@executable_path/../Frameworks
SDL_CFLAGS := -Fbuild/sdl2 -Ibuild/sdl2/SDL2.framework/Headers
SDL_LIBS   := -Fbuild/sdl2 -framework SDL2
endif
ifdef SAN
ifeq ($(HAVE_SANITIZERS),1)
CFLAGS  += -fsanitize=undefined -fno-omit-frame-pointer
LDFLAGS += -fsanitize=undefined
TEST_SAN := -fsanitize=address
endif
endif

CORE_ALL := src/core/portable.c src/core/model.c src/core/fileio.c src/core/smf.c src/core/mtk.c src/core/scheduler.c src/core/history.c src/core/player.c \
            src/core/recording.c src/core/overdub.c src/core/inbox.c \
            src/core/editing.c src/core/logical.c src/core/drums.c src/core/drummap.c src/core/bars.c src/core/playparams.c src/core/eventlist.c src/core/quantize.c src/core/lanes.c src/core/clocksync.c src/core/arrangement.c src/core/duck.c src/core/swing.c src/core/wav.c src/core/peaks.c src/core/mixer.c src/core/audiofiles.c src/core/audioplan.c src/core/audioengine.c src/core/audiorec.c src/core/audioexport.c \
            $(PLAT_MIDIOUT) $(PLAT_MIDIIN) $(PLAT_AUDIO) $(PLAT_TRASH)
APP_SRC := src/main.c src/app.c src/app_audio.c src/app_drums.c src/app_jobs.c src/app_song.c src/app_ports.c src/app_parts.c src/demo.c src/arrange.c src/menu.c src/screen.c src/gfx.c src/font.c src/font_small.c \
           src/chrome.c src/wm.c src/keyedit.c src/drumedit.c src/listedit.c src/masteredit.c src/mixeredit.c src/inspector.c \
           src/alert.c src/filedialog.c src/prompt.c src/prefs.c src/prefsdialog.c src/keysdialog.c src/duckdialog.c src/fadedialog.c src/progressdialog.c src/sigdialog.c src/keymap.c src/partinfo.c src/picker.c src/tips.c src/tip_text.c src/cursorart.c \
           src/beep.c src/beepvoice.c src/geometry.c src/manual.c src/update.c $(PLAT_PINCH) $(PLAT_DRAG) $(PLAT_FETCH) $(CORE_ALL)
APP_OBJ := $(patsubst src/%.m,$(BUILD)/%.o,$(patsubst src/%.c,$(BUILD)/%.o,$(APP_SRC)))

all: $(BUILD)/trak92

$(BUILD)/trak92: $(APP_OBJ) $(PLAT_RES)
	$(CC) $(LDFLAGS) -o $@ $^ $(SDL_LIBS) $(PLAT_LIBS) $(PLAT_TRASH_LIBS) $(PLAT_PINCH_LIBS)

$(BUILD)/trak92_res.o: assets/windows/trak92.rc assets/windows/trak92.ico | $(BUILD)
	windres -O coff -o $@ assets/windows/trak92.rc

$(BUILD)/%.o: src/%.c $(wildcard src/*.h src/*.def src/core/*.h) | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(SDL_CFLAGS) -c -o $@ $<

$(BUILD)/%.o: src/%.m $(wildcard src/*.h src/core/*.h) | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(SDL_CFLAGS) -c -o $@ $<

$(BUILD):
	mkdir -p $(BUILD)

# The two files that show the version are rebuilt when it changes (a new tag), and not otherwise.
$(BUILD)/version.txt: FORCE | $(BUILD)
	@[ "`cat $@ 2>/dev/null`" = '$(TRAK92_VERSION)' ] || printf '%s\n' '$(TRAK92_VERSION)' > $@
$(BUILD)/app.o $(BUILD)/main.o $(BUILD)/update.o: $(BUILD)/version.txt
FORCE:

# Tests need no SDL: they cover the pure parts and the engine.
CORE_SRC := src/core/portable.c src/core/model.c src/core/fileio.c src/core/smf.c src/core/mtk.c src/core/scheduler.c src/core/history.c src/core/player.c \
            src/core/recording.c src/core/overdub.c src/core/inbox.c \
            src/core/editing.c src/core/logical.c src/core/drums.c src/core/drummap.c src/core/bars.c src/core/playparams.c src/core/eventlist.c src/core/quantize.c src/core/lanes.c src/core/clocksync.c src/core/arrangement.c src/core/duck.c src/core/swing.c src/core/wav.c src/core/peaks.c src/core/mixer.c src/core/audiofiles.c src/core/audioplan.c src/core/audioengine.c src/core/audiorec.c src/core/audioexport.c
TESTS := $(BUILD)/test_geometry $(BUILD)/test_gfx $(BUILD)/test_model $(BUILD)/test_playparams $(BUILD)/test_bars $(BUILD)/test_drummap $(BUILD)/test_smf $(BUILD)/test_mtk \
         $(BUILD)/test_prefs $(BUILD)/test_cursorart $(BUILD)/test_update $(BUILD)/test_fetch \
         $(BUILD)/test_scheduler $(BUILD)/test_history $(BUILD)/test_player \
         $(BUILD)/test_app $(BUILD)/test_recording $(BUILD)/test_overdub $(BUILD)/test_inbox \
         $(PLAT_MIDI_TESTS) $(BUILD)/test_editing $(BUILD)/test_logical $(BUILD)/test_wm $(BUILD)/test_dialogs $(BUILD)/test_quantize $(BUILD)/test_lanes $(BUILD)/test_clocksync $(BUILD)/test_arrangement $(BUILD)/test_duck $(BUILD)/test_swing $(BUILD)/test_wav $(BUILD)/test_mixer $(BUILD)/test_audiofiles $(BUILD)/test_audioengine $(BUILD)/test_audiorec $(BUILD)/test_audioexport $(BUILD)/test_audiodev $(BUILD)/test_trash $(BUILD)/test_pinch $(BUILD)/test_tips $(BUILD)/test_beepvoice $(BUILD)/test_beep
$(BUILD)/test_model $(BUILD)/test_playparams $(BUILD)/test_bars $(BUILD)/test_drummap $(BUILD)/test_smf $(BUILD)/test_mtk $(BUILD)/test_scheduler $(BUILD)/test_history $(BUILD)/test_player $(BUILD)/test_recording $(BUILD)/test_overdub $(BUILD)/test_inbox $(BUILD)/test_editing $(BUILD)/test_logical $(BUILD)/test_quantize $(BUILD)/test_lanes $(BUILD)/test_clocksync $(BUILD)/test_arrangement $(BUILD)/test_duck $(BUILD)/test_swing $(BUILD)/test_wav $(BUILD)/test_mixer $(BUILD)/test_audiofiles $(BUILD)/test_audioengine $(BUILD)/test_audiorec $(BUILD)/test_audioexport: $(BUILD)/test_%: tests/test_%.c $(CORE_SRC) $(wildcard src/core/*.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ $< $(CORE_SRC) $(LIBM)
$(BUILD)/test_prefs: tests/test_prefs.c src/prefs.c $(wildcard src/prefs.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ tests/test_prefs.c src/prefs.c $(LIBM)
# The update check: reading GitHub's answer (bounds-checked, as the song reader is), assembling
# the notes, and the notice itself. It links the fetch backends because the thread function is
# in update.c, but the suite never runs one: no network in the tests.
$(BUILD)/test_update: tests/test_update.c src/update.c $(PLAT_FETCH) src/gfx.c src/font.c src/font_small.c src/chrome.c src/wm.c src/tips.c src/tip_text.c $(wildcard src/*.h src/core/*.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc $(SDL_CFLAGS) -o $@ tests/test_update.c src/update.c $(PLAT_FETCH) src/gfx.c src/font.c src/font_small.c src/chrome.c src/wm.c src/tips.c src/tip_text.c $(LIBM)
# The fetch backends against the real curl (a file, so no network is needed) and, on a Unix, a
# stand-in wget on a private PATH for the fallback. Without either downloader the suite passes
# and says it skipped: that is the machine, not the code.
$(BUILD)/test_fetch: tests/test_fetch.c $(PLAT_FETCH) $(wildcard src/fetch.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ tests/test_fetch.c $(PLAT_FETCH)
$(BUILD)/test_cursorart: tests/test_cursorart.c src/cursorart.c $(wildcard src/cursorart.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ tests/test_cursorart.c src/cursorart.c $(LIBM)
$(BUILD)/test_beepvoice: tests/test_beepvoice.c src/beepvoice.c $(wildcard src/beep.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ tests/test_beepvoice.c src/beepvoice.c -lm
# The audio device needs libSDL2, which cannot be linked into an AddressSanitizer binary (see above): UBSan only.
$(BUILD)/test_beep: tests/test_beep.c src/beep.c src/beepvoice.c $(wildcard src/beep.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_UBSAN) -Isrc $(SDL_CFLAGS) -o $@ tests/test_beep.c src/beep.c src/beepvoice.c $(SDL_LIBS) $(LIBM)
$(BUILD)/test_tips: tests/test_tips.c src/tips.c src/tip_text.c src/gfx.c src/font.c src/font_small.c $(wildcard src/*.h src/*.def tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ tests/test_tips.c src/tips.c src/tip_text.c src/gfx.c src/font.c src/font_small.c $(LIBM)
$(BUILD)/test_wm: tests/test_wm.c src/wm.c src/chrome.c src/tips.c src/tip_text.c src/gfx.c src/font.c src/font_small.c $(wildcard src/*.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ tests/test_wm.c src/wm.c src/chrome.c src/tips.c src/tip_text.c src/gfx.c src/font.c src/font_small.c $(LIBM)

$(BUILD)/test_dialogs: tests/test_dialogs.c src/alert.c src/filedialog.c src/prompt.c src/picker.c src/wm.c src/chrome.c src/tips.c src/tip_text.c src/gfx.c src/font.c src/font_small.c src/core/portable.c src/core/scheduler.c src/core/model.c src/core/drummap.c src/core/drums.c src/core/bars.c src/core/playparams.c src/core/duck.c src/core/swing.c src/core/wav.c src/core/peaks.c src/core/mixer.c src/core/audiofiles.c src/core/audioplan.c src/core/audioengine.c src/core/audiorec.c src/core/audioexport.c $(wildcard src/*.h src/core/*.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc $(SDL_CFLAGS) -o $@ tests/test_dialogs.c src/alert.c src/filedialog.c src/prompt.c src/picker.c src/wm.c src/chrome.c src/tips.c src/tip_text.c src/gfx.c src/font.c src/font_small.c src/core/portable.c src/core/scheduler.c src/core/model.c src/core/drummap.c src/core/drums.c src/core/bars.c src/core/playparams.c src/core/duck.c src/core/swing.c src/core/wav.c src/core/peaks.c src/core/mixer.c src/core/audiofiles.c src/core/audioplan.c src/core/audioengine.c src/core/audiorec.c src/core/audioexport.c $(LIBM)

# The app layer, headless: UI + engine, no window and no screen.c.
APP_LIB := src/app.c src/app_audio.c src/app_drums.c src/app_jobs.c src/app_song.c src/app_ports.c src/app_parts.c src/demo.c src/arrange.c src/menu.c src/cursorart.c src/gfx.c src/font.c src/font_small.c \
          src/chrome.c src/wm.c src/keyedit.c src/drumedit.c src/listedit.c src/masteredit.c src/mixeredit.c src/inspector.c src/alert.c src/filedialog.c src/prompt.c \
          src/prefs.c src/prefsdialog.c src/keysdialog.c src/duckdialog.c src/fadedialog.c src/progressdialog.c src/sigdialog.c src/keymap.c src/partinfo.c src/picker.c src/tips.c src/tip_text.c src/manual.c src/update.c $(CORE_SRC) \
          $(PLAT_MIDIOUT) $(PLAT_MIDIIN) $(PLAT_TRASH) $(PLAT_FETCH)
$(BUILD)/test_app: tests/test_app.c $(PLAT_PROBE) $(APP_LIB) $(wildcard src/*.h src/core/*.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc $(SDL_CFLAGS) -o $@ tests/test_app.c $(PLAT_PROBE) $(APP_LIB) $(PLAT_MIDI_LIBS) $(PLAT_TRASH_LIBS) $(LIBM)

# The pinch sum (the trackpad listener itself needs a trackpad).
$(BUILD)/test_pinch: tests/test_pinch.c $(PLAT_PINCH) $(wildcard src/pinch.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ tests/test_pinch.c $(PLAT_PINCH) $(PLAT_PINCH_LIBS)

# The real audio device (silent): CoreAudio, macOS only. Sanitizers are fine here (no SDL).
$(BUILD)/test_audiodev: tests/test_audiodev.c $(PLAT_AUDIO) $(CORE_SRC) $(wildcard src/core/*.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ tests/test_audiodev.c $(PLAT_AUDIO) $(CORE_SRC) $(PLAT_AUDIO_LIBS) $(LIBM)

# Moving a file to the system Trash (the real one on a Mac, a temporary one on Linux).
$(BUILD)/test_trash: tests/test_trash.c $(PLAT_TRASH) $(wildcard src/core/trash.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ tests/test_trash.c $(PLAT_TRASH) $(PLAT_TRASH_LIBS)

# CoreMIDI loopbacks: the real output and input paths, macOS only.
$(BUILD)/test_midiin: tests/test_midiin.c $(PLAT_PROBE) $(CORE_SRC) $(PLAT_MIDIOUT) $(PLAT_MIDIIN) $(wildcard src/core/*.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_midiin.c $(PLAT_PROBE) $(CORE_SRC) $(PLAT_MIDIOUT) $(PLAT_MIDIIN) $(PLAT_MIDI_LIBS) $(LIBM)

$(BUILD)/test_midiout: tests/test_midiout.c $(PLAT_PROBE) $(CORE_SRC) $(PLAT_MIDIOUT) $(wildcard src/core/*.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_midiout.c $(PLAT_PROBE) $(CORE_SRC) $(PLAT_MIDIOUT) $(PLAT_MIDI_LIBS) $(LIBM)

$(BUILD)/test_geometry: tests/test_geometry.c src/geometry.c | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ $^ $(LIBM)
$(BUILD)/test_gfx: tests/test_gfx.c src/gfx.c src/font.c src/font_small.c | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ $^ $(LIBM)

# Every suite runs even after one has failed, so one run shows all that is wrong; the failed ones are named at the end.
test: $(TESTS)
	@failed=; for t in $(TESTS); do echo "== $$t"; ./$$t || failed="$$failed $$t"; done; \
	if command -v python3 >/dev/null 2>&1; then echo "== tests/test_md2html.py"; python3 -I -B tests/test_md2html.py || failed="$$failed tests/test_md2html.py"; fi; \
	if [ -n "$$failed" ]; then echo "FAILED:$$failed"; exit 1; fi

# The user manual: docs/MANUAL.md as one self-contained page, build/Trak92-Manual.html (what the program opens, and what `make app` puts in the bundle),
# and, if a Chromium-based browser is installed, a PDF of it (make manual-pdf).
MANUAL_VERSION := $(TRAK92_VERSION)
manual: build/Trak92-Manual.html
build/Trak92-Manual.html: docs/MANUAL.md $(wildcard docs/images/*.png) tools/md2html.py src/app.h
	@mkdir -p build
	python3 -I tools/md2html.py docs/MANUAL.md $@ $(MANUAL_VERSION)
manual-pdf: manual
	tools/manual_pdf.sh

# A double-clickable build/Trak92.app with SDL inside it (see tools/make_app.sh; on macOS before 10.13,
# tools/make_app_legacy.sh uses the installed SDL2 dylib and the native binary).
ifeq ($(MACOS_PRE_10_13),1)
app: manual $(BUILD)/trak92
	tools/make_app_legacy.sh
else
app: manual
	tools/fetch_sdl.sh
	$(MAKE) UNIVERSAL=1 build/universal/trak92
	tools/make_app.sh
endif

# A disk image of it, build/Trak92-<version>.dmg (make app first).
dmg:
	tools/make_dmg.sh

clean:
	rm -rf $(BUILD)

.PHONY: all test clean app manual manual-pdf
