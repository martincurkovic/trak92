"""Key Edit: the piano roll for one part.

Notes are the unit of editing here, which is why the model keeps them separate
from raw events. Click empty grid to draw a note, drag to move, arrow keys to
transpose and nudge, Q to quantise.
"""

from __future__ import annotations

import pygame

from seqcore import editing

from ui import chrome
from ui.wm import Panel

KEY_W = 46
ROW_H = 11
TOP_PITCH = 80
PX_PER_TICK = 0.08


class KeyEditPanel(Panel):
    def __init__(self, app, track_index: int, part_index: int):
        super().__init__((150, 110, 700, 520), "Key Edit")
        self.app = app
        self.track_index = track_index
        self.part_index = part_index
        self._selected = None
        self._drag = None

    # -- model -------------------------------------------------------------

    @property
    def part(self):
        try:
            return self.app.song.tracks[self.track_index].parts[self.part_index]
        except (IndexError, AttributeError):
            return None

    def valid(self) -> bool:
        return self.part is not None

    def selected(self):
        note = self._selected
        if note is None:
            return None
        part = self.part
        if part is not None and any(candidate is note for candidate in part.notes):
            return note
        self._selected = None
        return None

    # -- coordinates -------------------------------------------------------

    def _note_rect(self, note):
        row = TOP_PITCH - note.pitch
        return pygame.Rect(KEY_W + int(note.tick * PX_PER_TICK), row * ROW_H + 1,
                           max(3, int(note.length * PX_PER_TICK)), ROW_H - 3)

    def _tick_at(self, x: int) -> int:
        return max(0, int((x - KEY_W) / PX_PER_TICK))

    def _pitch_at(self, y: int) -> int:
        return editing.clamp_pitch(TOP_PITCH - y // ROW_H)

    # -- drawing -----------------------------------------------------------

    def draw(self, app) -> None:
        surface = self.surface
        width, height = surface.get_size()
        surface.fill(chrome.WHITE)
        part = self.part
        if part is None:
            return

        for row in range(height // ROW_H):
            pitch = TOP_PITCH - row
            if pitch < 0:
                break
            y = row * ROW_H
            if pitch % 12 in (1, 3, 6, 8, 10):
                surface.fill(chrome.BLACK, (0, y, KEY_W - 14, ROW_H - 1))
            pygame.draw.line(surface, chrome.BLACK, (0, y + ROW_H - 1),
                             (width - 1, y + ROW_H - 1))
            if pitch % 12 == 0:
                app.small.draw(surface, "C%d" % (pitch // 12 - 1), KEY_W - 13, y,
                               chrome.BLACK)

        pygame.draw.line(surface, chrome.BLACK, (KEY_W, 0), (KEY_W, height - 1))

        tick = 0
        while True:
            x = KEY_W + int(tick * PX_PER_TICK)
            if x >= width:
                break
            pygame.draw.line(surface, chrome.BLACK, (x, 0), (x, height - 1))
            tick += app.song.ppqn

        selected = self.selected()
        for note in part.notes:
            rect = self._note_rect(note)
            if rect.right < KEY_W or rect.x > width:
                continue
            if note is selected:
                surface.fill(chrome.WHITE, rect)
                chrome.frame(surface, rect)
                chrome.frame(surface, rect.inflate(-2, -2))
            else:
                surface.fill(chrome.BLACK, rect)

        # A dithered column reads on top of both black notes and white grid.
        x = KEY_W + int(app.playhead * PX_PER_TICK)
        if KEY_W <= x < width:
            for y in range(0, height, 2):
                surface.set_at((x, y), chrome.BLACK)

    # -- events ------------------------------------------------------------

    def mouse_down(self, position, app) -> bool:
        x, y = position
        if x < KEY_W:
            return False
        part = self.part
        if part is None:
            return False
        tick = editing.snap(self._tick_at(x))
        pitch = self._pitch_at(y)
        hit = editing.note_at(part, tick, pitch)
        if hit is not None:
            self._selected = hit
            self._drag = (hit, tick - hit.tick, pitch - hit.pitch)
            return True
        app.history.push(app.song)
        self._selected = editing.insert_note(part, tick, pitch, editing.GRID)
        app.changed()
        return True

    def mouse_move(self, position, relative, buttons, app) -> None:
        if self._drag is None:
            return
        note, grab_tick, grab_pitch = self._drag
        x, y = position
        note.tick = max(0, editing.snap(self._tick_at(x) - grab_tick))
        note.pitch = editing.clamp_pitch(self._pitch_at(y) - grab_pitch)

    def mouse_up(self, position, app) -> None:
        self._drag = None

    def key_down(self, event, app) -> bool:
        part = self.part
        note = self.selected()
        if part is None:
            return False

        if event.key in (pygame.K_DELETE, pygame.K_BACKSPACE):
            if note is None:
                return False
            app.history.push(app.song)
            editing.remove_note(part, note)
            self._selected = None
            app.changed()
            return True
        if event.key in (pygame.K_UP, pygame.K_DOWN):
            if note is None:
                return False
            app.history.push(app.song)
            editing.transpose(part, 1 if event.key == pygame.K_UP else -1, [note])
            app.changed()
            return True
        if event.key in (pygame.K_LEFT, pygame.K_RIGHT):
            if note is None:
                return False
            step = editing.GRID if event.key == pygame.K_RIGHT else -editing.GRID
            app.history.push(app.song)
            editing.nudge(part, step, [note])
            app.changed()
            return True
        if event.key == pygame.K_q:
            app.history.push(app.song)
            editing.quantize(part)
            app.changed()
            return True
        return False
