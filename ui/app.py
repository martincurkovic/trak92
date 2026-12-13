"""The app: a menu bar, a window manager, and the Arrange page."""

from __future__ import annotations

import argparse
import sys
import time

import pygame

from seqcore import ports, smf
from seqcore.history import History
from seqcore.model import Note, Part, Song, Track
from seqcore.scheduler import Dispatcher, build_schedule

from ui import chrome, menu
from ui.canvas import Screen
from ui.font import Font
from ui.keyedit import KeyEditPanel
from ui.listedit import ListEditPanel
from ui.wm import Panel, WindowManager

MENU_H = 20
RULER_H = 20
ROW_H = 24
NAME_W = 184
STATUS_H = 20
PX_PER_TICK = 0.04


def demo_song() -> Song:
    """Four bars of something, so that playback does something."""
    ppqn = 480
    bar = ppqn * 4
    song = Song(ppqn=ppqn)
    chords = [(60, 64, 67), (57, 60, 64), (53, 57, 60), (55, 59, 62)]
    roots = [48, 45, 41, 43]

    piano = []
    for index, notes in enumerate(chords):
        for note in notes:
            piano.append(Note(index * bar, bar - 60, note, 80, 0))

    bass = []
    for index, note in enumerate(roots):
        for beat in range(4):
            bass.append(Note(index * bar + beat * ppqn, ppqn // 2, note, 96, 1))

    strings = []
    for index, notes in enumerate(chords):
        for note in notes:
            strings.append(Note(index * bar, bar - 1, note + 12, 60, 2))

    drums = []
    for index in range(4):
        for beat, note in enumerate((36, 42, 38, 42)):
            drums.append(Note(index * bar + beat * ppqn, 30, note, 100, 9))

    for name, notes in (("Piano", piano), ("Bass", bass),
                        ("Strings", strings), ("Drums", drums)):
        song.tracks.append(Track(name=name, parts=[Part(0, bar * 4, name, notes=notes)]))
    return song


class ArrangePanel(Panel):
    def __init__(self, app, rect):
        super().__init__(rect, "Untitled \u2014 Arrange", closable=False)
        self.app = app
        self.scroll = 0
        self.selection = None
        self._last_click = (0.0, None)

    # -- layout ------------------------------------------------------------

    def _layout(self):
        width, height = self.surface.get_size()
        ruler = pygame.Rect(0, 0, width, RULER_H)
        status = pygame.Rect(0, height - STATUS_H, width, STATUS_H)
        rows = pygame.Rect(0, ruler.bottom, width, status.y - ruler.bottom)
        return ruler, status, rows

    def _part_rect(self, row: int, part) -> pygame.Rect:
        _, _, rows = self._layout()
        x = NAME_W + int(part.start * PX_PER_TICK) - int(self.scroll * PX_PER_TICK)
        return pygame.Rect(x, rows.y + row * ROW_H + 3,
                           max(6, int(part.length * PX_PER_TICK)), ROW_H - 7)

    def _hit(self, position):
        for track_index, track in enumerate(self.app.song.tracks):
            for part_index, part in enumerate(track.parts):
                if self._part_rect(track_index, part).collidepoint(position):
                    return (track_index, part_index)
        return None

    # -- drawing -----------------------------------------------------------

    def draw(self, app) -> None:
        surface = self.surface
        width, height = surface.get_size()
        surface.fill(chrome.WHITE)
        ruler, status, rows = self._layout()
        scroll_px = int(self.scroll * PX_PER_TICK)

        bar_width = app.song.ppqn * 4 * PX_PER_TICK
        bar = 0
        while True:
            x = NAME_W + int(bar * bar_width) - scroll_px
            if x >= width:
                break
            if x >= NAME_W:
                pygame.draw.line(surface, chrome.BLACK, (x, 2), (x, ruler.bottom - 1))
                app.small.draw(surface, str(bar + 1), x + 3, 2, chrome.BLACK)
            bar += 1

        beat_width = app.song.ppqn * PX_PER_TICK
        for beat in range((bar + 1) * 4):
            x = NAME_W + int(beat * beat_width) - scroll_px
            if x >= width:
                break
            if x >= NAME_W:
                pygame.draw.line(surface, chrome.BLACK, (x, ruler.bottom - 5),
                                 (x, ruler.bottom - 1))

        pygame.draw.line(surface, chrome.BLACK, (0, ruler.bottom - 1),
                         (width - 1, ruler.bottom - 1))
        pygame.draw.line(surface, chrome.BLACK, (NAME_W, 0), (NAME_W, rows.bottom - 1))

        visible = max(1, rows.height // ROW_H)
        for index in range(visible):
            y = rows.y + index * ROW_H
            pygame.draw.line(surface, chrome.BLACK, (0, y + ROW_H - 1),
                             (width - 1, y + ROW_H - 1))
            if index >= len(app.song.tracks):
                continue
            track = app.song.tracks[index]
            app.font.draw(surface, "%02d  %s" % (index + 1, track.name), 8, y + 4,
                          chrome.BLACK)
            for part_index, part in enumerate(track.parts):
                block = self._part_rect(index, part)
                if block.right < NAME_W or block.x > width:
                    continue
                surface.fill(chrome.WHITE, block)
                chrome.frame(surface, block)
                chrome.frame(surface, block.inflate(-2, -2))
                if self.selection == (index, part_index):
                    chrome.frame(surface, block, 2)
                app.small.draw(surface, part.name, block.x + 5, block.y + 2, chrome.BLACK)

        playhead_x = NAME_W + int(app.playhead * PX_PER_TICK) - scroll_px
        if NAME_W <= playhead_x < width:
            pygame.draw.line(surface, chrome.BLACK, (playhead_x, 0),
                             (playhead_x, rows.bottom - 1))

        pygame.draw.line(surface, chrome.BLACK, (0, status.y), (width - 1, status.y))
        bar, beat = app.bar_beat(app.playhead)
        app.small.draw(
            surface,
            "TEMPO %.1f    BAR %d.%d    TICK %d"
            % (app.song.tempos[0].bpm, bar, beat, int(app.playhead)),
            8, status.y + 3, chrome.BLACK,
        )
        app.small.draw(surface, "PLAY" if app.playing else "STOP",
                       width - 56, status.y + 3, chrome.BLACK)

    # -- events ------------------------------------------------------------

    def mouse_down(self, position, app) -> bool:
        hit = self._hit(position)
        now = time.perf_counter()
        if hit is not None:
            previous, when = self._last_click
            self.selection = hit
            if previous == hit and now - when < 0.4:
                app.open_key_edit(*hit)
            self._last_click = (hit, now)
        else:
            self.selection = None
        return hit is not None


class App:
    def __init__(self, midi_port=None):
        self.screen = Screen(title="midi-sequencer")
        self.font = Font(12)
        self.small = Font(10)
        self.song = demo_song()
        self.history = History()
        self.playhead = 0.0
        self.playing = False
        self.running = True
        self.dirty = False
        self._origin = 0.0
        self._start_seconds = 0.0
        self._start_tick = 0
        self.dispatcher = Dispatcher(self.send)
        self.menus = menu.default_menus()
        self.open_menu = None
        self.mouse = (0, 0)
        self._menu_rects = []
        self._dropdown_rects = []

        self.wm = WindowManager()
        self.arrange = self.wm.add(ArrangePanel(self, (0, MENU_H, 1024, 768 - MENU_H)))
        self.midi = self._open_midi(midi_port)

    def _open_midi(self, midi_port):
        try:
            if midi_port is not None:
                return ports.MidiOut(midi_port)
            return ports.MidiOut(virtual=True)
        except Exception as error:  # no MIDI stack, no hardware, no problem
            print("MIDI unavailable (%s); playing silently" % error, file=sys.stderr)
            return None

    def changed(self) -> None:
        self.dirty = True

    def open_list_edit(self) -> None:
        for panel in self.wm.panels:
            if isinstance(panel, ListEditPanel):
                self.wm.bring_to_front(panel)
                return
        panel = ListEditPanel(self)
        offset = 16 * (len(self.wm.panels) - 1)
        panel.rect.topleft = (70 + offset, 68 + offset)
        self.wm.add(panel)

    def open_key_edit(self, track_index: int, part_index: int) -> None:
        for panel in self.wm.panels:
            if isinstance(panel, KeyEditPanel) and \
                    (panel.track_index, panel.part_index) == (track_index, part_index):
                self.wm.bring_to_front(panel)
                return
        panel = KeyEditPanel(self, track_index, part_index)
        offset = 18 * (len(self.wm.panels) - 1)
        panel.rect.topleft = (120 + offset, 92 + offset)
        self.wm.add(panel)

    # -- transport ---------------------------------------------------------

    def send(self, message):
        if self.midi is not None:
            self.midi.send(message)

    def play(self):
        self._start_tick = int(self.playhead)
        schedule = build_schedule(self.song, self._start_tick)
        if not schedule:
            return
        self._origin = time.perf_counter()
        self._start_seconds = self.song.tempo_map.seconds_at(self._start_tick)
        self.dispatcher.start(schedule, self._origin)
        self.playing = True

    def stop(self, rewind=False):
        position = self.position() if self.playing else self.playhead
        self.dispatcher.stop()
        self.dispatcher.join(0.25)
        for message in ports.panic():
            self.send(message)
        self.playing = False
        self.playhead = 0.0 if rewind else position

    def toggle_play(self):
        self.stop() if self.playing else self.play()

    def position(self):
        if not self.playing:
            return self.playhead
        elapsed = time.perf_counter() - self._origin
        return self.song.tempo_map.tick_at(self._start_seconds + elapsed)

    def bar_beat(self, tick):
        ppqn = self.song.ppqn
        bar, rest = divmod(max(0, int(tick)), ppqn * 4)
        return bar + 1, rest // ppqn + 1

    def update(self):
        if not self.playing:
            return
        position = self.position()
        if position >= self.song.length_ticks:
            self.stop(rewind=True)
        else:
            self.playhead = position

    # -- files -------------------------------------------------------------

    def open_file(self):
        path = _ask_path(open_file=True)
        if not path:
            return
        try:
            self.song = smf.load(path)
        except Exception as error:
            print("could not open %s: %s" % (path, error), file=sys.stderr)
            return
        self.history = History()
        self.playhead = 0.0
        self.wm.panels = [self.arrange]
        self.arrange.selection = None

    def save_file(self):
        path = _ask_path(open_file=False)
        if not path:
            return
        try:
            smf.save(self.song, path)
        except Exception as error:
            print("could not save %s: %s" % (path, error), file=sys.stderr)

    # -- loop --------------------------------------------------------------

    def draw(self):
        surface = self.screen.logical
        width, height = surface.get_size()
        surface.fill(chrome.WHITE)

        self._menu_rects = menu.draw_bar(surface, self.font, width, MENU_H,
                                         self.menus, self.open_menu)

        self.arrange.set_rect((0, MENU_H, width, height - MENU_H))
        self.wm.prune()
        self.wm.draw(surface, self.font, self)

        # Drawn last: a pull-down menu hangs over the windows below it.
        self._dropdown_rects = []
        if self.open_menu is not None:
            title_rect, _ = self._menu_rects[self.open_menu]
            self._dropdown_rects = menu.draw_dropdown(
                surface, self.font, (title_rect.x, MENU_H), self.open_menu,
                self.menus, self.mouse)

    def handle(self, event):
        if event.type == pygame.QUIT:
            self.running = False
        elif event.type == pygame.VIDEORESIZE:
            self.screen.handle_resize((event.w, event.h))
        elif event.type == pygame.KEYDOWN:
            self.on_key(event)
        elif event.type == pygame.MOUSEMOTION:
            self.mouse = self.screen.to_logical(event.pos)
            self.wm.mouse_move(self.mouse, event.rel, event.buttons, self)
        elif event.type == pygame.MOUSEBUTTONDOWN and event.button == 1:
            position = self.screen.to_logical(event.pos)
            self.mouse = position
            if not self._click_menu(position):
                self.wm.mouse_down(position, self)
        elif event.type == pygame.MOUSEBUTTONUP and event.button == 1:
            self.wm.mouse_up(self.screen.to_logical(event.pos), self)

    # -- menus -------------------------------------------------------------

    def _click_menu(self, position) -> bool:
        if position[1] < MENU_H:
            for rect, index in self._menu_rects:
                if rect.collidepoint(position):
                    self.open_menu = None if self.open_menu == index else index
                    return True
            self.open_menu = None
            return True
        if self.open_menu is not None:
            for rect, index in self._dropdown_rects:
                if rect.collidepoint(position):
                    item = self.menus[self.open_menu].items[index]
                    self.open_menu = None
                    self.run_action(item.action)
                    return True
            self.open_menu = None
            return True
        return False

    def run_action(self, action) -> None:
        if action is None:
            return
        if action == "open":
            self.open_file()
        elif action == "save":
            self.save_file()
        elif action == "quit":
            self.running = False
        elif action == "undo":
            self.undo()
        elif action == "redo":
            self.redo()
        elif action == "key_edit":
            self.open_key_edit(*(self.arrange.selection or (0, 0)))
        elif action == "list_edit":
            self.open_list_edit()
        elif action.startswith("zoom"):
            self.screen.set_zoom(int(action[-1]))

    def undo(self) -> None:
        restored = self.history.undo(self.song)
        if restored is not None:
            self.song = restored
            self.wm.prune()

    def redo(self) -> None:
        restored = self.history.redo(self.song)
        if restored is not None:
            self.song = restored
            self.wm.prune()

    def on_key(self, event):
        if self.open_menu is not None:
            self.open_menu = None
            if event.key == pygame.K_ESCAPE:
                return
        if self.wm.key_down(event, self):
            return
        mods = pygame.key.get_mods()
        accel = mods & (pygame.KMOD_CTRL | pygame.KMOD_META)
        shift = mods & pygame.KMOD_SHIFT

        if event.key == pygame.K_SPACE:
            self.toggle_play()
        elif event.key == pygame.K_ESCAPE:
            self.stop()
        elif event.key == pygame.K_HOME:
            self.stop()
            self.playhead = 0.0
        elif accel and event.key == pygame.K_z:
            self.redo() if shift else self.undo()
        elif accel and event.key == pygame.K_l:
            self.open_list_edit()
        elif accel and event.key in (pygame.K_1, pygame.K_2, pygame.K_3):
            self.screen.set_zoom(event.key - pygame.K_0)
        elif accel and event.key == pygame.K_o:
            self.open_file()
        elif accel and event.key == pygame.K_s:
            self.save_file()
        elif accel and event.key == pygame.K_q:
            self.running = False

    def run(self):
        clock = pygame.time.Clock()
        try:
            while self.running:
                for event in pygame.event.get():
                    self.handle(event)
                self.update()
                self.draw()
                self.screen.present()
                clock.tick(60)
        finally:
            self.stop()
            pygame.quit()


def _ask_path(open_file: bool):
    """tkinter is stdlib, so this costs nothing unless a dialog is opened."""
    try:
        import tkinter
        from tkinter import filedialog
    except Exception:
        return None
    root = tkinter.Tk()
    root.withdraw()
    try:
        if open_file:
            return filedialog.askopenfilename(
                filetypes=[("MIDI files", "*.mid *.midi"), ("All files", "*")]) or None
        return filedialog.asksaveasfilename(
            defaultextension=".mid", filetypes=[("MIDI files", "*.mid")]) or None
    finally:
        root.destroy()


def main(argv=None):
    parser = argparse.ArgumentParser(description="A MIDI-only linear sequencer.")
    parser.add_argument("--midi", metavar="PORT", help="output port name or index")
    parser.add_argument("--list", action="store_true", help="list MIDI outputs and exit")
    arguments = parser.parse_args(argv)
    if arguments.list:
        for index, name in enumerate(ports.list_outputs()):
            print(index, name)
        return 0
    App(midi_port=arguments.midi).run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
