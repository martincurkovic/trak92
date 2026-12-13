"""Text drawing: non-antialiased, integer positions only.

Anything else destroys the 1-bit look. Drop a font into assets/fonts and it is
picked up automatically; otherwise pygame's bundled default is used.
"""

from __future__ import annotations

import os

import pygame

HERE = os.path.dirname(os.path.abspath(__file__))
ASSET_DIR = os.path.join(os.path.dirname(HERE), "assets", "fonts")

# ChicagoFLF (public domain) and Sysfont (SIL OFL) both read as System 7.
CANDIDATES = ("ChicagoFLF.ttf", "Sysfont.otf", "Sysfont.ttf")


class Font:
    def __init__(self, size: int = 12):
        pygame.font.init()
        self.size = size
        self._font = None
        for name in CANDIDATES:
            path = os.path.join(ASSET_DIR, name)
            if os.path.exists(path):
                self._font = pygame.font.Font(path, size)
                break
        if self._font is None:
            self._font = pygame.font.Font(None, size + 2)
        self._cache = {}

    def render(self, text: str, colour):
        key = (text, colour)
        cached = self._cache.get(key)
        if cached is None:
            cached = self._font.render(text, False, colour)
            if len(self._cache) > 512:
                self._cache.clear()
            self._cache[key] = cached
        return cached

    def draw(self, target: pygame.Surface, text: str, x: int, y: int, colour) -> None:
        target.blit(self.render(text, colour), (int(x), int(y)))

    def width(self, text: str) -> int:
        return self._font.size(text)[0]

    def height(self) -> int:
        return self._font.get_linesize()
