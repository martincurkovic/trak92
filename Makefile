# Plain C11 + SDL2. `make` builds, `make test` runs the tests, `make SAN=1` adds
# sanitizers (use it while developing).
#
# AddressSanitizer is applied to the tests only. Linked into the SDL app it makes
# libSDL2's own initializer abort at load time on macOS, before main() runs, so
# the app gets UBSan alone.
CC      ?= cc
CFLAGS  += -std=c11 -Wall -Wextra -Wpedantic -O2 -g
SDL_CFLAGS := $(shell sdl2-config --cflags)
SDL_LIBS   := $(shell sdl2-config --libs)
BUILD := build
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
CFLAGS  += -fsanitize=undefined -fno-omit-frame-pointer
LDFLAGS += -fsanitize=undefined
TEST_SAN := -fsanitize=address
endif

CORE_ALL := src/core/model.c src/core/fileio.c src/core/smf.c src/core/mtk.c src/core/scheduler.c src/core/history.c src/core/player.c \
            src/core/recording.c src/core/overdub.c src/core/inbox.c \
            src/core/editing.c src/core/drums.c src/core/drummap.c src/core/bars.c src/core/playparams.c src/core/eventlist.c src/core/quantize.c src/core/lanes.c src/core/clocksync.c src/core/arrangement.c src/core/duck.c src/core/swing.c src/core/wav.c src/core/peaks.c src/core/mixer.c src/core/audiofiles.c src/core/audioplan.c src/core/audioengine.c src/core/audiorec.c src/core/audioexport.c \
            src/core/midiout_macos.c src/core/midiin_macos.c src/core/audiodev_macos.c
APP_SRC := src/main.c src/app.c src/demo.c src/arrange.c src/menu.c src/screen.c src/gfx.c src/font.c src/font_small.c \
           src/chrome.c src/wm.c src/keyedit.c src/drumedit.c src/listedit.c src/masteredit.c src/inspector.c \
           src/alert.c src/filedialog.c src/prompt.c src/prefs.c src/prefsdialog.c src/keysdialog.c src/duckdialog.c src/sigdialog.c src/keymap.c src/partinfo.c src/picker.c src/tips.c src/tip_text.c src/cursorart.c \
           src/beep.c src/beepvoice.c src/geometry.c $(CORE_ALL)
APP_OBJ := $(APP_SRC:src/%.c=$(BUILD)/%.o)

all: $(BUILD)/miditrak

$(BUILD)/miditrak: $(APP_OBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(SDL_LIBS) -framework CoreMIDI -framework CoreAudio -framework AudioToolbox -framework CoreFoundation

$(BUILD)/%.o: src/%.c $(wildcard src/*.h src/*.def src/core/*.h) | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(SDL_CFLAGS) -c -o $@ $<

$(BUILD):
	mkdir -p $(BUILD)

# Tests need no SDL: they cover the pure parts and the engine.
CORE_SRC := src/core/model.c src/core/fileio.c src/core/smf.c src/core/mtk.c src/core/scheduler.c src/core/history.c src/core/player.c \
            src/core/recording.c src/core/overdub.c src/core/inbox.c \
            src/core/editing.c src/core/drums.c src/core/drummap.c src/core/bars.c src/core/playparams.c src/core/eventlist.c src/core/quantize.c src/core/lanes.c src/core/clocksync.c src/core/arrangement.c src/core/duck.c src/core/swing.c src/core/wav.c src/core/peaks.c src/core/mixer.c src/core/audiofiles.c src/core/audioplan.c src/core/audioengine.c src/core/audiorec.c src/core/audioexport.c
TESTS := $(BUILD)/test_geometry $(BUILD)/test_gfx $(BUILD)/test_model $(BUILD)/test_playparams $(BUILD)/test_bars $(BUILD)/test_drummap $(BUILD)/test_smf $(BUILD)/test_mtk \
         $(BUILD)/test_prefs $(BUILD)/test_cursorart \
         $(BUILD)/test_scheduler $(BUILD)/test_history $(BUILD)/test_player $(BUILD)/test_midiout \
         $(BUILD)/test_app $(BUILD)/test_recording $(BUILD)/test_overdub $(BUILD)/test_inbox \
         $(BUILD)/test_midiin $(BUILD)/test_editing $(BUILD)/test_wm $(BUILD)/test_dialogs $(BUILD)/test_quantize $(BUILD)/test_lanes $(BUILD)/test_clocksync $(BUILD)/test_arrangement $(BUILD)/test_duck $(BUILD)/test_swing $(BUILD)/test_wav $(BUILD)/test_mixer $(BUILD)/test_audiofiles $(BUILD)/test_audioengine $(BUILD)/test_audiorec $(BUILD)/test_audioexport $(BUILD)/test_audiodev $(BUILD)/test_tips $(BUILD)/test_beepvoice $(BUILD)/test_beep
$(BUILD)/test_model $(BUILD)/test_playparams $(BUILD)/test_bars $(BUILD)/test_drummap $(BUILD)/test_smf $(BUILD)/test_mtk $(BUILD)/test_scheduler $(BUILD)/test_history $(BUILD)/test_player $(BUILD)/test_recording $(BUILD)/test_overdub $(BUILD)/test_inbox $(BUILD)/test_editing $(BUILD)/test_quantize $(BUILD)/test_lanes $(BUILD)/test_clocksync $(BUILD)/test_arrangement $(BUILD)/test_duck $(BUILD)/test_swing $(BUILD)/test_wav $(BUILD)/test_mixer $(BUILD)/test_audiofiles $(BUILD)/test_audioengine $(BUILD)/test_audiorec $(BUILD)/test_audioexport: $(BUILD)/test_%: tests/test_%.c $(CORE_SRC) $(wildcard src/core/*.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ $< $(CORE_SRC)
$(BUILD)/test_prefs: tests/test_prefs.c src/prefs.c $(wildcard src/prefs.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ tests/test_prefs.c src/prefs.c
$(BUILD)/test_cursorart: tests/test_cursorart.c src/cursorart.c $(wildcard src/cursorart.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ tests/test_cursorart.c src/cursorart.c
$(BUILD)/test_beepvoice: tests/test_beepvoice.c src/beepvoice.c $(wildcard src/beep.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ tests/test_beepvoice.c src/beepvoice.c -lm
# The audio device needs libSDL2, which cannot be linked into an AddressSanitizer binary (see above): UBSan only.
$(BUILD)/test_beep: tests/test_beep.c src/beep.c src/beepvoice.c $(wildcard src/beep.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) -fsanitize=undefined -Isrc $(SDL_CFLAGS) -o $@ tests/test_beep.c src/beep.c src/beepvoice.c $(SDL_LIBS) -lm
$(BUILD)/test_tips: tests/test_tips.c src/tips.c src/tip_text.c src/gfx.c src/font.c src/font_small.c $(wildcard src/*.h src/*.def tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ tests/test_tips.c src/tips.c src/tip_text.c src/gfx.c src/font.c src/font_small.c
$(BUILD)/test_wm: tests/test_wm.c src/wm.c src/chrome.c src/tips.c src/tip_text.c src/gfx.c src/font.c src/font_small.c $(wildcard src/*.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ tests/test_wm.c src/wm.c src/chrome.c src/tips.c src/tip_text.c src/gfx.c src/font.c src/font_small.c

$(BUILD)/test_dialogs: tests/test_dialogs.c src/alert.c src/filedialog.c src/prompt.c src/picker.c src/wm.c src/chrome.c src/tips.c src/tip_text.c src/gfx.c src/font.c src/font_small.c src/core/scheduler.c src/core/model.c src/core/drummap.c src/core/drums.c src/core/bars.c src/core/playparams.c src/core/duck.c src/core/swing.c src/core/wav.c src/core/peaks.c src/core/mixer.c src/core/audiofiles.c src/core/audioplan.c src/core/audioengine.c src/core/audiorec.c src/core/audioexport.c $(wildcard src/*.h src/core/*.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc $(SDL_CFLAGS) -o $@ tests/test_dialogs.c src/alert.c src/filedialog.c src/prompt.c src/picker.c src/wm.c src/chrome.c src/tips.c src/tip_text.c src/gfx.c src/font.c src/font_small.c src/core/scheduler.c src/core/model.c src/core/drummap.c src/core/drums.c src/core/bars.c src/core/playparams.c src/core/duck.c src/core/swing.c src/core/wav.c src/core/peaks.c src/core/mixer.c src/core/audiofiles.c src/core/audioplan.c src/core/audioengine.c src/core/audiorec.c src/core/audioexport.c

# The app layer, headless: UI + engine, no window and no screen.c.
APP_LIB := src/app.c src/demo.c src/arrange.c src/menu.c src/gfx.c src/font.c src/font_small.c \
          src/chrome.c src/wm.c src/keyedit.c src/drumedit.c src/listedit.c src/masteredit.c src/inspector.c src/alert.c src/filedialog.c src/prompt.c \
          src/prefs.c src/prefsdialog.c src/keysdialog.c src/duckdialog.c src/sigdialog.c src/keymap.c src/partinfo.c src/picker.c src/tips.c src/tip_text.c $(CORE_SRC) \
          src/core/midiout_macos.c src/core/midiin_macos.c
$(BUILD)/test_app: tests/test_app.c tests/coremidi_probe.c $(APP_LIB) $(wildcard src/*.h src/core/*.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc $(SDL_CFLAGS) -o $@ tests/test_app.c tests/coremidi_probe.c $(APP_LIB) -framework CoreMIDI -framework CoreFoundation

# The real audio device (silent): CoreAudio, macOS only. Sanitizers are fine here (no SDL).
$(BUILD)/test_audiodev: tests/test_audiodev.c src/core/audiodev_macos.c $(CORE_SRC) $(wildcard src/core/*.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ tests/test_audiodev.c src/core/audiodev_macos.c $(CORE_SRC) -framework AudioToolbox -framework CoreAudio -framework CoreFoundation

# CoreMIDI loopbacks: the real output and input paths, macOS only.
$(BUILD)/test_midiin: tests/test_midiin.c tests/coremidi_probe.c $(CORE_SRC) src/core/midiout_macos.c src/core/midiin_macos.c $(wildcard src/core/*.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_midiin.c tests/coremidi_probe.c $(CORE_SRC) src/core/midiout_macos.c src/core/midiin_macos.c -framework CoreMIDI -framework CoreFoundation

$(BUILD)/test_midiout: tests/test_midiout.c tests/coremidi_probe.c $(CORE_SRC) src/core/midiout_macos.c $(wildcard src/core/*.h tests/check.h) | $(BUILD)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_midiout.c tests/coremidi_probe.c $(CORE_SRC) src/core/midiout_macos.c -framework CoreMIDI -framework CoreFoundation

$(BUILD)/test_geometry: tests/test_geometry.c src/geometry.c | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ $^
$(BUILD)/test_gfx: tests/test_gfx.c src/gfx.c src/font.c src/font_small.c | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_SAN) -Isrc -o $@ $^

test: $(TESTS)
	@for t in $(TESTS); do echo "== $$t"; ./$$t || exit 1; done

# A double-clickable build/Miditrak.app with SDL inside it (see tools/make_app.sh).
app:
	tools/fetch_sdl.sh
	$(MAKE) UNIVERSAL=1 build/universal/miditrak
	tools/make_app.sh

clean:
	rm -rf $(BUILD)

.PHONY: all test clean app
