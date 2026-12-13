"""The window and the logical canvas.

The canvas is *not* fixed at 1024x768: it is whatever fits in the window at
whole multiples. That keeps resizing free-form like a System 7 window while
keeping every pixel on the grid.
"""

from __future__ import annotations

import pygame

DESIGN_WIDTH = 1024
DESIGN_HEIGHT = 768
DESKTOP = (104, 104, 104)


class Screen:
    def __init__(self, width: int = DESIGN_WIDTH, height: int = DESIGN_HEIGHT,
                 zoom: int = 1, title: str = "midi-sequencer"):
        # No pygame.init(): it starts the mixer, and this program has no audio.
        pygame.display.init()
        pygame.font.init()
        self.zoom = max(1, zoom)
        self.window = pygame.display.set_mode((width, height), pygame.RESIZABLE)
        pygame.display.set_caption(title)
        self.logical = pygame.Surface(self.logical_size())

    def logical_size(self):
        width, height = self.window.get_size()
        return (max(320, width // self.zoom), max(240, height // self.zoom))

    def set_zoom(self, zoom: int) -> None:
        self.zoom = max(1, min(4, zoom))
        self.logical = pygame.Surface(self.logical_size())

    def handle_resize(self, size) -> None:
        self.window = pygame.display.set_mode(size, pygame.RESIZABLE)
        self.logical = pygame.Surface(self.logical_size())

    def to_logical(self, position):
        """Window coordinates (which include zoom and letterboxing) to canvas."""
        width, height = self.logical.get_size()
        offset_x = (self.window.get_width() - width * self.zoom) // 2
        offset_y = (self.window.get_height() - height * self.zoom) // 2
        return ((position[0] - offset_x) // self.zoom,
                (position[1] - offset_y) // self.zoom)

    def present(self) -> None:
        self.window.fill(DESKTOP)
        width, height = self.logical.get_size()
        image = self.logical
        if self.zoom != 1:
            image = pygame.transform.scale(self.logical, (width * self.zoom, height * self.zoom))
        offset = (
            (self.window.get_width() - image.get_width()) // 2,
            (self.window.get_height() - image.get_height()) // 2,
        )
        self.window.blit(image, offset)
        pygame.display.flip()
