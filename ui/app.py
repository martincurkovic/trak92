"""The app: a menu bar, a window manager, and the Arrange page."""

from __future__ import annotations

import argparse
import queue
import sys
import time

import pygame

from seqcore import overdub, ports, recording, smf
from seqcore.history import History
from seqcore.model import Note, Part, Song, Tempo, Track
from seqcore.scheduler import Dispatcher, build_schedule

from ui import chrome, menu
from ui.canvas import Screen
from ui.font import Font
from ui.keyedit import KeyEditPanel
from ui.listedit import ListEditPanel
from ui.drumedit import DrumEditPanel
from ui.transport import TransportBar
from ui.wm import Panel, WindowManager

MENU_H = 20
HEADER_H = 16
INFO_H = 15
SCROLL_W = 16
ROW_H = 16
# Track list columns: A, M, C (type), Track, Chn. Rules sit on these x values.
COL_M = 16
COL_C = 32
COL_NAME = 48
COL_CHN = 138
NAME_W = 170
TRANSPORT_H = 52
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


def _channel_label(track: Track) -> str:
    """Channels live on notes, not tracks, so show what the track really plays."""
    channels = {note.channel for part in track.parts for note in part.notes}
    if not channels:
        return str(track.channel + 1)
    return str(channels.pop() + 1) if len(channels) == 1 else "Mix"


class ArrangePanel(Panel):
    def __init__(self, app, rect):
        super().__init__(rect, "Arrange - Untitled", closable=False)
        self.app = app
        self.scroll = 0
        self.selection = None
        self.transport = TransportBar()
        self._last_click = (0.0, None)

    # -- layout ------------------------------------------------------------

    def _layout(self):
        """(header, transport, rows). The rows stop short of the scroll bars."""
        width, height = self.surface.get_size()
        header = pygame.Rect(0, INFO_H, width - SCROLL_W, HEADER_H)
        transport = pygame.Rect(0, height - TRANSPORT_H, width, TRANSPORT_H)
        rows = pygame.Rect(0, header.bottom, width - SCROLL_W,
                           transport.y - SCROLL_W - header.bottom)
        return header, transport, rows

    def _bars(self):
        """(info strip, vertical scroll bar, horizontal scroll bar, corner)."""
        width, _ = self.surface.get_size()
        header, transport, rows = self._layout()
        info = pygame.Rect(0, 0, width, INFO_H)
        vbar = pygame.Rect(width - SCROLL_W, header.y, SCROLL_W,
                           rows.bottom - header.y)
        hbar = pygame.Rect(NAME_W, rows.bottom, width - SCROLL_W - NAME_W, SCROLL_W)
        corner = pygame.Rect(width - SCROLL_W, rows.bottom, SCROLL_W, SCROLL_W)
        return info, vbar, hbar, corner

    def _part_rect(self, row: int, part) -> pygame.Rect:
        _, _, rows = self._layout()
        x = NAME_W + int(part.start * PX_PER_TICK) - int(self.scroll * PX_PER_TICK)
        return pygame.Rect(x, rows.y + row * ROW_H + 2,
                           max(6, int(part.length * PX_PER_TICK)), ROW_H - 4)

    @staticmethod
    def _row_boxes(index: int, rows) -> tuple:
        y = rows.y + index * ROW_H + (ROW_H - 9) // 2
        return pygame.Rect(3, y, 9, 9), pygame.Rect(COL_M + 3, y, 9, 9)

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
        header, transport, rows = self._layout()
        info, vbar, hbar, corner = self._bars()
        view_w = rows.width
        scroll_px = int(self.scroll * PX_PER_TICK)

        self._draw_info(surface, app, info)
        self._draw_header(surface, app, header, view_w, scroll_px)

        # Column rules run the full height of the list, as in the reference;
        # rows themselves are not ruled.
        for x in (COL_M, COL_C, COL_NAME - 3, COL_CHN, NAME_W):
            pygame.draw.line(surface, chrome.BLACK, (x, header.y), (x, rows.bottom - 1))

        target = app.record_track
        armed = app.armed or app.recording
        visible = max(1, rows.height // ROW_H)

        for index in range(min(visible, len(app.song.tracks))):
            y = rows.y + index * ROW_H
            track = app.song.tracks[index]
            selected = index == target

            if selected:
                surface.fill(chrome.BLACK, (1, y, NAME_W - 1, ROW_H))
            ink = chrome.WHITE if selected else chrome.BLACK

            arm_box, mute_box = self._row_boxes(index, rows)
            pygame.draw.rect(surface, ink, arm_box, 1)
            if armed and selected:
                surface.fill(ink, arm_box.inflate(-4, -4))
            pygame.draw.rect(surface, ink, mute_box, 1)
            if track.mute:
                surface.fill(ink, mute_box.inflate(-2, -2))

            chrome.note_glyph(surface, COL_C + 5, y + 3, ink)
            app.small.draw(surface, "%02d  %s" % (index + 1, track.name),
                           COL_NAME, y + 3, ink)
            app.small.draw(surface, _channel_label(track), COL_CHN + 3, y + 3, ink)

            for part_index, part in enumerate(track.parts):
                block = self._part_rect(index, part)
                if block.right < NAME_W or block.x > view_w:
                    continue
                surface.fill(chrome.WHITE, block)
                if track.mute:
                    chrome.dither(surface, block.inflate(-2, -2))
                chrome.frame(surface, block)
                if self.selection == (index, part_index):
                    chrome.frame(surface, block, 2)
                app.small.draw(surface, part.name, block.x + 4, block.y + 1, chrome.BLACK)

            # Live feedback: notes appear as they arrive, before the part exists.
            if app.recording and index == app.record_track:
                for tick, message in app.capture:
                    if (message[0] & 0xF0) == 0x90 and len(message) >= 3 and message[2] > 0:
                        x = NAME_W + int(tick * PX_PER_TICK) - scroll_px
                        if NAME_W <= x < view_w:
                            surface.fill(chrome.BLACK, (x, y + 2, 3, ROW_H - 4))

        playhead_x = NAME_W + int(app.playhead * PX_PER_TICK) - scroll_px
        if NAME_W <= playhead_x < view_w:
            pygame.draw.line(surface, chrome.BLACK, (playhead_x, header.y + 1),
                             (playhead_x, rows.bottom - 1))

        self._draw_scrollbars(surface, app, vbar, hbar, corner, view_w, rows)
        self.transport.draw(surface, app.display, app, transport)

    def _draw_info(self, surface, app, info) -> None:
        """The strip of status cells under the title bar: Mouse and Rec."""
        surface.fill(chrome.WHITE, info)
        pygame.draw.line(surface, chrome.BLACK, (info.x, info.bottom - 1),
                         (info.right - 1, info.bottom - 1))

        origin = chrome.content_rect(self.rect).topleft
        tick = (app.mouse[0] - origin[0] - NAME_W) / PX_PER_TICK + self.scroll
        text_y = info.y + 3

        cells = [("Mouse", "%d.%d" % app.bar_beat(tick) if tick >= 0 else "",
                  NAME_W),
                 ("Rec", overdub.LABELS[app.record_mode].split(": ")[1], 150)]
        x = 0
        for label, value, width in cells:
            cell = pygame.Rect(x, info.y, width, info.height)
            pygame.draw.line(surface, chrome.BLACK, (cell.right - 1, cell.y),
                             (cell.right - 1, cell.bottom - 1))
            app.small.draw(surface, label, x + 4, text_y, chrome.BLACK)
            app.small.draw(surface, value, x + 6 + app.small.width(label) + 8,
                           text_y, chrome.BLACK)
            x += width

    def _draw_header(self, surface, app, header, view_w, scroll_px) -> None:
        """Column titles over the track list, bar ruler over the parts."""
        surface.fill(chrome.WHITE, header)
        pygame.draw.line(surface, chrome.BLACK, (0, header.bottom - 1),
                         (header.right - 1, header.bottom - 1))
        for label, x in (("A", 4), ("M", COL_M + 3), ("C", COL_C + 4),
                         ("Track", COL_NAME), ("Chn", COL_CHN + 3)):
            app.small.draw(surface, label, x, header.y + 3, chrome.BLACK)

        bar_width = app.song.ppqn * 4 * PX_PER_TICK
        bar = 0
        while True:
            x = NAME_W + int(bar * bar_width) - scroll_px
            if x >= view_w:
                break
            if x >= NAME_W:
                pygame.draw.line(surface, chrome.BLACK, (x, header.y + 1),
                                 (x, header.bottom - 1))
                app.small.draw(surface, str(bar + 1), x + 3, header.y + 2, chrome.BLACK)
            bar += 1

        beat_width = app.song.ppqn * PX_PER_TICK
        for beat in range((bar + 1) * 4):
            x = NAME_W + int(beat * beat_width) - scroll_px
            if x >= view_w:
                break
            if x >= NAME_W and beat % 4:
                pygame.draw.line(surface, chrome.BLACK, (x, header.bottom - 4),
                                 (x, header.bottom - 1))

    def _draw_scrollbars(self, surface, app, vbar, hbar, corner, view_w, rows) -> None:
        """Drawn from real state, but not yet interactive: nothing scrolls."""
        song_px = app.song.length_ticks * PX_PER_TICK
        visible_px = max(1, view_w - NAME_W)
        extent = max(song_px, visible_px)
        chrome.hscrollbar(surface, hbar,
                          first=(self.scroll * PX_PER_TICK) / extent,
                          visible=visible_px / extent)

        chrome.vscrollbar(surface, vbar, first=0.0,
                          visible=min(1.0, rows.height / (len(app.song.tracks) * ROW_H)
                                      if app.song.tracks else 1.0))
        surface.fill(chrome.FACE, corner)
        chrome.frame(surface, corner)

    # -- events ------------------------------------------------------------

    def mouse_down(self, position, app) -> bool:
        if self.transport.rect.collidepoint(position):
            action = self.transport.hit(position)
            if action == "tempo":
                self.transport.begin_tempo(app)
            elif action is not None:
                app.run_action(action)
            return True

        _, _, rows = self._layout()
        visible = max(1, rows.height // ROW_H)
        for index in range(min(visible, len(app.song.tracks))):
            arm_box, mute_box = self._row_boxes(index, rows)
            if mute_box.collidepoint(position):
                app.toggle_mute(index)
                return True
            if arm_box.collidepoint(position):
                app.set_record_track(index)
                return True

        hit = self._hit(position)
        now = time.perf_counter()
        if hit is not None:
            previous, when = self._last_click
            self.selection = hit
            app.record_track = hit[0]
            if previous == hit and now - when < 0.4:
                app.open_key_edit(*hit)
            self._last_click = (hit, now)
        else:
            self.selection = None
        return hit is not None

    def key_down(self, event, app) -> bool:
        if not self.transport.editing:
            return False
        if event.key == pygame.K_ESCAPE:
            self.transport.cancel()
        elif event.key == pygame.K_BACKSPACE:
            self.transport.buffer = self.transport.buffer[:-1]
        elif event.key in (pygame.K_RETURN, pygame.K_KP_ENTER):
            app.commit_tempo(self.transport.buffer)
            self.transport.cancel()
        elif pygame.K_0 <= event.key <= pygame.K_9:
            self.transport.buffer += chr(event.key)
        elif event.key == pygame.K_PERIOD:
            self.transport.buffer += "."
        else:
            return False
        return True


class App:
    def __init__(self, midi_port=None, midi_in_port=None):
        self.screen = Screen(title="midi-sequencer")
        self.font = Font(12)
        self.small = Font(10)
        self.display = Font(16)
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

        # Recording. The MIDI thread only ever puts into this queue.
        self.inbox = queue.Queue()
        self.armed = False
        self.recording = False
        self.capture = []
        self.record_track = 0
        self._record_start_tick = 0
        self.metronome = False
        self.thru = True
        self.record_mode = overdub.MERGE

        self.menus = menu.default_menus(self.record_mode)
        self.open_menu = None
        self.mouse = (0, 0)
        self._menu_rects = []
        self._dropdown_rects = []

        self.wm = WindowManager()
        self.arrange = self.wm.add(ArrangePanel(self, (0, MENU_H, 1024, 768 - MENU_H)))
        self.midi = self._open_midi(midi_port)
        self.midi_in = self._open_midi_in(midi_in_port)

        # Last, so an early window event never repaints a half-built app.
        # Repaints during a window-edge drag, when the main loop is frozen.
        self.screen.enable_live_resize(self._repaint)

    def _open_midi(self, midi_port):
        try:
            if midi_port is not None:
                return ports.MidiOut(midi_port)
            return ports.MidiOut(virtual=True)
        except Exception as error:  # no MIDI stack, no hardware, no problem
            print("MIDI unavailable (%s); playing silently" % error, file=sys.stderr)
            return None

    def _open_midi_in(self, midi_in_port):
        try:
            midi_in = ports.MidiIn(midi_in_port, virtual=midi_in_port is None)
            midi_in.start(self._on_midi_in)
            return midi_in
        except Exception as error:
            print("MIDI input unavailable (%s); recording disabled" % error,
                  file=sys.stderr)
            return None

    def _on_midi_in(self, host_time, message):
        """Runs on the MIDI thread. Queue, echo, and get out."""
        self.inbox.put((host_time, message))
        if self.thru:
            try:
                self.send(message)
            except Exception:
                pass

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

    def toggle_mute(self, index: int) -> None:
        if not 0 <= index < len(self.song.tracks):
            return
        self.history.push(self.song)
        self.song.tracks[index].mute = not self.song.tracks[index].mute
        self.changed()

    def set_record_track(self, index: int) -> None:
        if not 0 <= index < len(self.song.tracks):
            return
        self.record_track = index
        if self.song.tracks[index].parts:
            self.arrange.selection = (index, 0)

    def open_drum_edit(self) -> None:
        track_index, part_index = self.arrange.selection or (0, 0)
        for panel in self.wm.panels:
            if isinstance(panel, DrumEditPanel) and \
                    (panel.track_index, panel.part_index) == (track_index, part_index):
                self.wm.bring_to_front(panel)
                return
        if not (0 <= track_index < len(self.song.tracks)
                and self.song.tracks[track_index].parts):
            return
        panel = DrumEditPanel(self, track_index, part_index)
        offset = 16 * (len(self.wm.panels) - 1)
        panel.rect.topleft = (90 + offset, 80 + offset)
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
        if self.metronome:
            horizon = max(self.song.length_ticks,
                          self._start_tick + self.song.ppqn * 4 * 8)
            schedule.extend(self._clicks(self._start_tick, horizon))
            schedule.sort(key=lambda item: item[0])
        if not schedule and not self.armed:
            return
        self._origin = time.perf_counter()
        self._start_seconds = self.song.tempo_map.seconds_at(self._start_tick)
        self.dispatcher.start(schedule, self._origin)
        self.playing = True
        if self.armed:
            self._begin_recording()

    def _clicks(self, start_tick, end_tick):
        ppqn = self.song.ppqn
        tempo_map = self.song.tempo_map
        origin = tempo_map.seconds_at(start_tick)
        clicks = []
        tick = (start_tick // ppqn) * ppqn
        while tick < end_tick:
            if tick >= start_tick:
                accent = tick % (ppqn * 4) == 0
                clicks.append((tempo_map.seconds_at(tick) - origin,
                               (0x99, 76 if accent else 77,
                                112 if accent else 72)))
            tick += ppqn
        return clicks

    def stop(self, rewind=False):
        position = self.position() if self.playing else self.playhead
        self.dispatcher.stop()
        self.dispatcher.join(0.25)
        if self.recording:
            self._finish_recording(position)
        for message in ports.panic():
            self.send(message)
        self.playing = False
        self.playhead = 0.0 if rewind else position

    def toggle_play(self):
        self.stop() if self.playing else self.play()

    def tick_at_time(self, host_time):
        """A wall-clock instant to a song tick, using the transport's own origin."""
        return self.song.tempo_map.tick_at(
            self._start_seconds + (host_time - self._origin))

    def position(self):
        if not self.playing:
            return self.playhead
        return self.tick_at_time(time.perf_counter())

    # -- recording ---------------------------------------------------------

    def _begin_recording(self):
        self.capture = []
        self.recording = True
        self._record_start_tick = self._start_tick
        self.record_track = min(self.record_track, max(0, len(self.song.tracks) - 1))

    def _drain_input(self):
        while True:
            try:
                host_time, message = self.inbox.get_nowait()
            except queue.Empty:
                return
            if self.recording:
                tick = int(self.tick_at_time(host_time))
                self.capture.append((max(self._record_start_tick, tick), message))

    def _finish_recording(self, end_position):
        self.recording = False
        captured, self.capture = self.capture, []
        start = self._record_start_tick
        notes, events = recording.build(captured, start)

        # An empty take still means something in replace mode: it erases.
        if not notes and not events and self.record_mode != overdub.REPLACE:
            return

        if not self.song.tracks:
            self.song.tracks.append(Track(name="Track 1"))
        index = min(self.record_track, len(self.song.tracks) - 1)
        end_tick = max(int(end_position), start + 1)

        self.history.push(self.song)
        if overdub.apply(self.song.tracks[index], start, notes, events,
                         self.record_mode, end_tick) is not None:
            self.changed()

    def bar_beat_tick(self, tick):
        ppqn = self.song.ppqn
        bar, rest = divmod(max(0, int(tick)), ppqn * 4)
        beat, sub = divmod(rest, ppqn)
        return bar + 1, beat + 1, sub

    def bar_beat(self, tick):
        bar, beat, _ = self.bar_beat_tick(tick)
        return bar, beat

    def commit_tempo(self, text):
        try:
            bpm = float(text)
        except (TypeError, ValueError):
            return
        bpm = max(20.0, min(300.0, bpm))
        self.history.push(self.song)
        rest = [tempo for tempo in self.song.tempos if tempo.tick != 0]
        self.song.tempos = sorted([Tempo(0, bpm)] + rest, key=lambda t: t.tick)
        self.changed()

    def update(self):
        self._drain_input()
        if not self.playing:
            return
        position = self.position()
        # While recording, keep going past the end of the song: that is how an
        # empty song gets its first part.
        if not self.recording and position >= self.song.length_ticks:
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

    def _repaint(self) -> None:
        self.draw()
        self.screen.present()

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
        elif action == "drum_edit":
            self.open_drum_edit()
        elif action in ("rec", "arm"):
            self.armed = not self.armed
        elif action in ("metro", "metronome"):
            self.metronome = not self.metronome
        elif action == "rr":
            self.stop()
            self.playhead = 0.0
        elif action == "rew":
            self.playhead = max(0.0, self.playhead - self.song.ppqn * 4)
        elif action == "fwd":
            self.playhead += self.song.ppqn * 4
        elif action == "stop":
            self.stop()
        elif action == "play":
            self.toggle_play()
        elif action.startswith("mode:"):
            self.set_record_mode(action.split(":", 1)[1])
        elif action.startswith("zoom"):
            self.screen.set_zoom(int(action[-1]))

    def set_record_mode(self, mode) -> None:
        if mode not in overdub.MODES:
            return
        self.record_mode = mode
        self.menus = menu.default_menus(mode)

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
        elif event.key == pygame.K_r:
            self.armed = not self.armed
        elif event.key == pygame.K_m:
            self.metronome = not self.metronome
        elif event.key == pygame.K_ESCAPE:
            self.stop()
        elif event.key == pygame.K_HOME:
            self.stop()
            self.playhead = 0.0
        elif accel and event.key == pygame.K_z:
            self.redo() if shift else self.undo()
        elif accel and event.key == pygame.K_l:
            self.open_list_edit()
        elif accel and event.key == pygame.K_d:
            self.open_drum_edit()
        elif accel and event.key in (pygame.K_1, pygame.K_2, pygame.K_3):
            self.screen.set_zoom(event.key - pygame.K_0)
        elif accel and event.key == pygame.K_o:
            self.open_file()
        elif accel and event.key == pygame.K_s:
            self.save_file()
        elif accel and event.key == pygame.K_q:
            self.running = False

    def close(self) -> None:
        self.screen.close()
        if self.midi_in is not None:
            try:
                self.midi_in.close()
            except Exception:
                pass
            self.midi_in = None
        if self.midi is not None:
            try:
                self.midi.close()
            except Exception:
                pass
            self.midi = None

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
            self.close()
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
    parser.add_argument("--midi-in", metavar="PORT", help="input port name or index")
    parser.add_argument("--list", action="store_true", help="list MIDI outputs and exit")
    arguments = parser.parse_args(argv)
    if arguments.list:
        for index, name in enumerate(ports.list_outputs()):
            print(index, name)
        return 0
    App(midi_port=arguments.midi, midi_in_port=arguments.midi_in).run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
