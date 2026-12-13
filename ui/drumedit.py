"""Drum Edit: one row per sound, one column per step.

The same part the Key Edit shows, transposed: pitches down the side, time
across, and a cell per step. Click a cell to put a hit there, click again to
take it away.
"""

from __future__ import annotations

import pygame

from seqcore import drums, editing

from ui import chrome
from ui.wm import Panel

LABEL_W = 132
ROW_H = 18
HEADER_H = 18


class DrumEditPanel(Panel):
    def __init__(self, app, track_index: int, part_index: int):
        super().__init__((100, 80, 840, 560), "Drum Edit")
        self.app = app
        self.track_index = track_index
        self.part_index = part_index
        self.step_ticks = editing.GRID
        self.selected = (0, 0)  # (row, step)
        self.first_row = 0

    # -- model -------------------------------------------------------------

    @property
    def part(self):
        try:
            return self.app.song.tracks[self.track_index].parts[self.part_index]
        except (IndexError, AttributeError):
            return None

    def valid(self) -> bool:
        return self.part is not None

    def rows(self):
        """The core kit, plus anything else this part already uses."""
        part = self.part
        used = {note.pitch for note in part.notes}
        return sorted(used | set(drums.DEFAULT))

    def channel(self) -> int:
        part = self.part
        for note in part.notes:
            return note.channel
        return 9

    def steps(self) -> int:
        part = self.part
        return max(1, (part.length + self.step_ticks - 1) // self.step_ticks)

    def geometry(self):
        width, height = self.surface.get_size()
        steps = self.steps()
        grid_width = max(1, width - LABEL_W - 14)
        step_width = max(6, min(22, grid_width // steps))
        return width, height, steps, step_width

    def visible_rows(self) -> int:
        return max(1, (self.surface.get_height() - HEADER_H) // ROW_H)

    def _cell(self, row: int, step: int) -> pygame.Rect:
        _, _, _, step_width = self.geometry()
        return pygame.Rect(LABEL_W + step * step_width,
                           HEADER_H + (row - self.first_row) * ROW_H,
                           step_width, ROW_H)

    # -- drawing -----------------------------------------------------------

    def draw(self, app) -> None:
        surface = self.surface
        width, height, steps, step_width = self.geometry()
        surface.fill(chrome.WHITE)

        rows = self.rows()
        visible = self.visible_rows()
        if self.selected[0] < self.first_row:
            self.first_row = self.selected[0]
        if self.selected[0] >= self.first_row + visible:
            self.first_row = self.selected[0] - visible + 1
        self.first_row = max(0, min(self.first_row, max(0, len(rows) - visible)))

        header = pygame.Rect(0, 0, width, HEADER_H)
        surface.fill(chrome.FACE, header)
        app.small.draw(surface, "SOUND", 6, header.y + 4, chrome.BLACK)
        pygame.draw.line(surface, chrome.BLACK, (0, header.bottom - 1),
                         (width - 1, header.bottom - 1))

        # bar numbers, one per sixteen steps
        for step in range(steps):
            if step % 16:
                continue
            x = LABEL_W + step * step_width
            app.small.draw(surface, str(step // 16 + 1), x + 2, header.y + 4,
                           chrome.BLACK)

        pygame.draw.line(surface, chrome.BLACK, (LABEL_W, header.y),
                         (LABEL_W, height - 1))

        for position in range(visible):
            y = HEADER_H + position * ROW_H
            pygame.draw.line(surface, chrome.BLACK, (0, y + ROW_H - 1),
                             (width - 1, y + ROW_H - 1))
            index = self.first_row + position
            if index >= len(rows):
                continue
            pitch = rows[index]
            app.small.draw(surface, "%d  %s" % (pitch, drums.name_for(pitch)), 6, y + 4,
                           chrome.BLACK)

        # vertical rules: every step, heavier every beat
        for step in range(steps + 1):
            x = LABEL_W + step * step_width
            if x >= width:
                break
            if step % 4 == 0:
                pygame.draw.line(surface, chrome.BLACK, (x, HEADER_H), (x, height - 1))
            else:
                pygame.draw.line(surface, chrome.BLACK, (x, HEADER_H + 2),
                                 (x, height - 3))

        part = self.part
        for note in part.notes:
            index = rows.index(note.pitch) if note.pitch in rows else None
            if index is None:
                continue
            step = note.tick // self.step_ticks
            cell = self._cell(index, step)
            if cell.right < LABEL_W or cell.y > height:
                continue
            surface.fill(chrome.BLACK, cell.inflate(-3, -3))

        cursor_row, cursor_step = self.selected
        if self.first_row <= cursor_row < self.first_row + visible and cursor_step < steps:
            cell = self._cell(cursor_row, cursor_step)
            chrome.frame(surface, cell.inflate(-1, -1), 2)

        current = int(app.playhead) // self.step_ticks
        if current < steps:
            x = LABEL_W + current * step_width
            for y in range(HEADER_H, height, 2):
                surface.set_at((x, y), chrome.BLACK)

    # -- events ------------------------------------------------------------

    def mouse_down(self, position, app) -> bool:
        x, y = position
        if x < LABEL_W or y < HEADER_H:
            return False
        _, _, steps, step_width = self.geometry()
        rows = self.rows()
        step = (x - LABEL_W) // step_width
        row = self.first_row + (y - HEADER_H) // ROW_H
        if step >= steps or row >= len(rows):
            return False
        self.selected = (row, step)
        self._toggle(app)
        return True

    def _toggle(self, app) -> None:
        part = self.part
        row, step = self.selected
        pitch = self.rows()[row]
        tick = step * self.step_ticks
        existing = next((note for note in part.notes
                         if note.pitch == pitch and note.tick == tick), None)

        app.history.push(app.song)
        if existing is not None:
            editing.remove_note(part, existing)
        else:
            editing.insert_note(part, tick, pitch, self.step_ticks, 100, self.channel())
        app.changed()

    def key_down(self, event, app) -> bool:
        rows = self.rows()
        _, _, steps, _ = self.geometry()
        row, step = self.selected

        if event.key == pygame.K_UP:
            self.selected = (max(0, row - 1), step)
        elif event.key == pygame.K_DOWN:
            self.selected = (min(len(rows) - 1, row + 1), step)
        elif event.key == pygame.K_LEFT:
            self.selected = (row, max(0, step - 1))
        elif event.key == pygame.K_RIGHT:
            self.selected = (row, min(steps - 1, step + 1))
        elif event.key in (pygame.K_SPACE, pygame.K_RETURN, pygame.K_KP_ENTER):
            self._toggle(app)
        else:
            return False
        return True
