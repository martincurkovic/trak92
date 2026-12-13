"""List Edit: every note and event in the song, as rows you can change.

Arrows move, digits start editing a value, Enter commits, Delete removes,
minus/plus nudge the position by one grid step.
"""

from __future__ import annotations

import pygame

from seqcore import editing, eventlist

from ui import chrome
from ui.wm import Panel

HEADER_H = 18
ROW_H = 14

# (heading, width, editable field or "")
COLUMNS = (
    ("pos", 92, ""),
    ("trk", 32, ""),
    ("kind", 96, ""),
    ("ch", 28, "channel"),
    ("d1", 88, "data1"),
    ("d2", 64, "data2"),
    ("len", 64, "length"),
)


class ListEditPanel(Panel):
    def __init__(self, app):
        super().__init__((110, 90, 780, 580), "List Edit")
        self.app = app
        self.selected = 0
        self.first = 0
        self.column = 0
        self.buffer = None

    def rows(self):
        return eventlist.build_rows(self.app.song)

    def _visible_rows(self) -> int:
        return max(1, (self.surface.get_height() - HEADER_H) // ROW_H)

    # -- drawing -----------------------------------------------------------

    def draw(self, app) -> None:
        surface = self.surface
        width, height = surface.get_size()
        surface.fill(chrome.WHITE)

        rows = self.rows()
        visible = self._visible_rows()
        if rows:
            self.selected = max(0, min(self.selected, len(rows) - 1))
        else:
            self.selected = 0
        if self.selected < self.first:
            self.first = self.selected
        if self.selected >= self.first + visible:
            self.first = self.selected - visible + 1
        self.first = max(0, min(self.first, max(0, len(rows) - visible)))

        surface.fill(chrome.FACE, (0, 0, width, HEADER_H - 2))
        x = 4
        for heading, column_width, _ in COLUMNS:
            app.small.draw(surface, heading.upper(), x, 3, chrome.BLACK)
            x += column_width
        pygame.draw.line(surface, chrome.BLACK, (0, HEADER_H - 2),
                         (width - 1, HEADER_H - 2))

        for offset in range(visible):
            index = self.first + offset
            if index >= len(rows):
                break
            values = eventlist.describe(app.song, rows[index])
            y = HEADER_H + offset * ROW_H
            chosen = index == self.selected
            if chosen:
                surface.fill(chrome.BLACK, (0, y - 1, width, ROW_H))
            colour = chrome.WHITE if chosen else chrome.BLACK
            x = 4
            for column, (_, column_width, field) in enumerate(COLUMNS):
                editing_here = chosen and column == self.column and self.buffer is not None
                text = (self.buffer or "") + "_" if editing_here else values[column]
                app.small.draw(surface, text, x, y, colour)
                x += column_width

        if rows:
            chrome.vscrollbar(surface, (width - 15, HEADER_H, 14, height - HEADER_H),
                              self.first / len(rows), visible / len(rows))

    # -- events ------------------------------------------------------------

    def mouse_down(self, position, app) -> bool:
        x, y = position
        if y < HEADER_H:
            return False
        rows = self.rows()
        index = self.first + (y - HEADER_H) // ROW_H
        if index >= len(rows):
            return False
        self.selected = index
        self.buffer = None
        cursor = 4
        for column, (_, column_width, _) in enumerate(COLUMNS):
            if cursor <= x < cursor + column_width:
                self.column = column
                break
            cursor += column_width
        return True

    def key_down(self, event, app) -> bool:
        rows = self.rows()
        if not rows:
            return False
        visible = self._visible_rows()

        if self.buffer is not None:
            if event.key == pygame.K_ESCAPE:
                self.buffer = None
            elif event.key == pygame.K_BACKSPACE:
                self.buffer = self.buffer[:-1]
            elif event.key in (pygame.K_RETURN, pygame.K_KP_ENTER):
                self._commit(app, rows)
            elif pygame.K_0 <= event.key <= pygame.K_9:
                self.buffer += chr(event.key)
            return True

        if event.key == pygame.K_UP:
            self.selected = max(0, self.selected - 1)
        elif event.key == pygame.K_DOWN:
            self.selected = min(len(rows) - 1, self.selected + 1)
        elif event.key == pygame.K_PAGEUP:
            self.selected = max(0, self.selected - visible)
        elif event.key == pygame.K_PAGEDOWN:
            self.selected = min(len(rows) - 1, self.selected + visible)
        elif event.key == pygame.K_LEFT:
            self.column = (self.column - 1) % len(COLUMNS)
        elif event.key == pygame.K_RIGHT:
            self.column = (self.column + 1) % len(COLUMNS)
        elif event.key in (pygame.K_DELETE, pygame.K_BACKSPACE):
            app.history.push(app.song)
            eventlist.delete_row(app.song, rows[self.selected])
            app.changed()
        elif event.key in (pygame.K_MINUS, pygame.K_KP_MINUS):
            app.history.push(app.song)
            eventlist.nudge(app.song, rows[self.selected], -editing.GRID)
            app.changed()
        elif event.key in (pygame.K_EQUALS, pygame.K_PLUS, pygame.K_KP_PLUS):
            app.history.push(app.song)
            eventlist.nudge(app.song, rows[self.selected], editing.GRID)
            app.changed()
        elif pygame.K_0 <= event.key <= pygame.K_9:
            if not COLUMNS[self.column][2]:
                return False
            self.buffer = chr(event.key)
        else:
            return False
        return True

    def _commit(self, app, rows) -> None:
        field = COLUMNS[self.column][2]
        text = self.buffer or ""
        self.buffer = None
        if not field or not text:
            return
        try:
            value = int(text)
        except ValueError:
            return
        app.history.push(app.song)
        if not eventlist.apply_value(app.song, rows[self.selected], field, value):
            app.history.undo(app.song)
            return
        app.changed()
