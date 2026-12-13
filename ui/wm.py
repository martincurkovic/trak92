"""A very small window manager.

Each panel owns a surface the size of its content area, so drawing is clipped
for free and panels never have to know where they are on screen. The manager
draws frames, keeps z-order, drags by the title bar and routes events.

That is enough for Arrange, Key Edit, List Edit and dialogs, and it avoids
putting a toolkit back in through the side door.
"""

from __future__ import annotations

from typing import List, Optional

import pygame

from ui import chrome

TITLE_H = chrome.TITLE_H


class Panel:
    def __init__(self, rect, title: str = "Window", closable: bool = True):
        self.rect = pygame.Rect(rect)
        self.title = title
        self.closable = closable
        self.surface = pygame.Surface(self.content_size())
        self._drag_note = None

    # -- geometry ----------------------------------------------------------

    def content_size(self):
        rect = chrome.content_rect(self.rect)
        return (rect.width, rect.height)

    def set_rect(self, rect) -> None:
        rect = pygame.Rect(rect)
        if rect == self.rect:
            return
        self.rect = rect
        self.surface = pygame.Surface(self.content_size())

    def valid(self) -> bool:
        return True

    # -- overridables ------------------------------------------------------

    def draw(self, app) -> None:
        self.surface.fill(chrome.WHITE)

    def mouse_down(self, position, app) -> bool:
        return False

    def mouse_move(self, position, relative, buttons, app) -> None:
        pass

    def mouse_up(self, position, app) -> None:
        pass

    def key_down(self, event, app) -> bool:
        return False


class WindowManager:
    def __init__(self):
        self.panels: List[Panel] = []
        self._drag = None

    def add(self, panel: Panel) -> Panel:
        self.panels.append(panel)
        return panel

    def remove(self, panel: Panel) -> None:
        if panel in self.panels:
            self.panels.remove(panel)

    def top(self) -> Optional[Panel]:
        return self.panels[-1] if self.panels else None

    def bring_to_front(self, panel: Panel) -> None:
        if panel in self.panels:
            self.panels.remove(panel)
            self.panels.append(panel)

    def prune(self) -> None:
        self.panels = [panel for panel in self.panels if panel.valid()]

    # -- drawing -----------------------------------------------------------

    def draw(self, target: pygame.Surface, font, app) -> None:
        for panel in self.panels:
            panel.draw(app)
            active = panel is self.top()
            chrome.window(target, font, panel.rect, panel.title, active=active,
                          close_box=panel.closable)
            target.blit(panel.surface, chrome.content_rect(panel.rect).topleft)

    # -- events ------------------------------------------------------------

    def _local(self, panel: Panel, position):
        rect = chrome.content_rect(panel.rect)
        return (position[0] - rect.x, position[1] - rect.y)

    def mouse_down(self, position, app) -> bool:
        for panel in reversed(self.panels):
            if not panel.rect.collidepoint(position):
                continue
            self.bring_to_front(panel)
            if panel.closable and chrome.close_box_rect(panel.rect).collidepoint(position):
                self.remove(panel)
                return True
            if position[1] < panel.rect.y + TITLE_H + 2:
                self._drag = (panel, position[0] - panel.rect.x,
                              position[1] - panel.rect.y)
                return True
            return panel.mouse_down(self._local(panel, position), app)
        return False

    def mouse_move(self, position, relative, buttons, app) -> bool:
        if self._drag is not None:
            panel, offset_x, offset_y = self._drag
            panel.rect.topleft = (position[0] - offset_x, position[1] - offset_y)
            return True
        panel = self.top()
        if panel is not None:
            panel.mouse_move(self._local(panel, position), relative, buttons, app)
        return False

    def mouse_up(self, position, app) -> bool:
        if self._drag is not None:
            self._drag = None
            return True
        panel = self.top()
        if panel is not None:
            panel.mouse_up(self._local(panel, position), app)
        return False

    def key_down(self, event, app) -> bool:
        panel = self.top()
        return bool(panel and panel.key_down(event, app))
