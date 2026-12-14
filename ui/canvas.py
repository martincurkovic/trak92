"""The window and the logical canvas.

The canvas is *not* fixed at 1024x768: it is whatever fits in the window at a
whole-number zoom, so every logical pixel is exactly zoom x zoom screen pixels.
That keeps resizing free-form like a System 7 window while keeping every pixel
on the grid.

Rules, all in `fit()` so they can be tested without a display:

  * canvas = window // zoom, anchored at the top-left. The 0..zoom-1 pixels
    left over on the right and bottom show the desktop colour; nothing is
    centred, so a panel's edge is the window's edge.
  * if the window is too small to hold the minimum canvas at the requested
    zoom, the zoom drops for as long as that is true and comes back when the
    window grows again.

Resizing never calls set_mode(): SDL has already resized the window and its
surface by the time we see the event, and creating the display again from
inside a resize fights the window manager. Only an explicit zoom change does,
because that is the one time the program decides the window size.
"""

from __future__ import annotations

import contextlib

import pygame

from ui.livesize import LiveResize

DESIGN_WIDTH = 1024
DESIGN_HEIGHT = 768
DESKTOP = (104, 104, 104)

MIN_CANVAS = (320, 240)
MAX_ZOOM = 4
# Room kept free for the OS menu bar, title bar and dock when sizing a window.
DESKTOP_MARGIN = (0, 100)


def fit(window_size, zoom: int):
    """(effective zoom, canvas size) for a window and a requested zoom."""
    width, height = window_size
    zoom = max(1, min(MAX_ZOOM, int(zoom)))
    while zoom > 1 and (width // zoom < MIN_CANVAS[0] or height // zoom < MIN_CANVAS[1]):
        zoom -= 1
    return zoom, (max(MIN_CANVAS[0], width // zoom), max(MIN_CANVAS[1], height // zoom))


def window_for(canvas_size, zoom: int, desktop_size=None):
    """The window size that shows `canvas_size` at `zoom`, clamped to the desktop.

    When the desktop is too small the window is clamped and the canvas shrinks
    to fit; the zoom is what the user asked for.
    """
    width, height = canvas_size[0] * zoom, canvas_size[1] * zoom
    if desktop_size is not None:
        width = min(width, max(MIN_CANVAS[0], desktop_size[0] - DESKTOP_MARGIN[0]))
        height = min(height, max(MIN_CANVAS[1], desktop_size[1] - DESKTOP_MARGIN[1]))
    return (width, height)


class Screen:
    def __init__(self, width: int = DESIGN_WIDTH, height: int = DESIGN_HEIGHT,
                 zoom: int = 1, title: str = "midi-sequencer"):
        # No pygame.init(): it starts the mixer, and this program has no audio.
        pygame.display.init()
        pygame.font.init()
        self.requested_zoom = max(1, min(MAX_ZOOM, zoom))
        self.zoom = self.requested_zoom
        self.window = pygame.display.set_mode(
            window_for((width, height), self.requested_zoom, self._desktop_size()),
            pygame.RESIZABLE)
        pygame.display.set_caption(title)
        self.logical = None
        self._target = None
        # The canvas size the user chose. Zooming reads it, so a zoom that the
        # desktop clamps never makes the window permanently smaller.
        self._wish = (width, height)
        self._own_size = None
        self._live = None
        self._refit()

    # -- geometry ----------------------------------------------------------

    @staticmethod
    def _desktop_size():
        try:
            return pygame.display.get_desktop_sizes()[0]
        except (pygame.error, AttributeError, IndexError):
            return None

    def _refit(self) -> None:
        """Re-read the window and rebuild whatever depends on its size."""
        self.window = pygame.display.get_surface()
        self.zoom, size = fit(self.window.get_size(), self.requested_zoom)
        if self.logical is None or self.logical.get_size() != size:
            self.logical = pygame.Surface(size)
        self._target = None

    def logical_size(self):
        return self.logical.get_size()

    def handle_resize(self, size=None) -> None:
        """The window changed size. SDL already resized the surface; just refit."""
        self._refit()
        if self.window.get_size() == self._own_size:
            return  # the echo of our own set_zoom, not the user dragging an edge
        self._own_size = None
        self._wish = self.logical.get_size()

    def enable_live_resize(self, redraw) -> bool:
        """Call `redraw()` while an edge is being dragged (macOS and Windows only).

        Returns whether it was installed; False just means the window repaints
        when the drag ends, as before.
        """
        def repaint():
            self._refit()
            redraw()

        self._live = LiveResize(repaint)
        return self._live.install()

    def close(self) -> None:
        if self._live is not None:
            self._live.remove()

    def set_zoom(self, zoom: int) -> None:
        """Change the zoom and resize the window to match, keeping the canvas.

        The one place we resize the window ourselves, because the program (not
        the user) is choosing the size.
        """
        self.requested_zoom = max(1, min(MAX_ZOOM, int(zoom)))
        size = window_for(self._wish, self.requested_zoom, self._desktop_size())
        pause = self._live.pause() if self._live else contextlib.nullcontext()
        with pause:  # our own resize is not a drag: don't repaint mid-call
            if size != self.window.get_size():
                pygame.display.set_mode(size, pygame.RESIZABLE)
        self._own_size = size
        self._refit()

    def to_logical(self, position):
        """Window coordinates to canvas coordinates."""
        return (position[0] // self.zoom, position[1] // self.zoom)

    # -- output ------------------------------------------------------------

    def present(self) -> None:
        window = pygame.display.get_surface()
        if window is not self.window or self._target is None:
            self._refit()
            window = self.window
        width, height = self.logical.get_size()
        scaled = pygame.Rect(0, 0, width * self.zoom, height * self.zoom)

        if self._target is None:
            clipped = scaled.clip(window.get_rect())
            self._target = window.subsurface(clipped)
            # Only the strips the canvas does not reach need clearing.
            window.fill(DESKTOP)

        if self.zoom == 1:
            self._target.blit(self.logical, (0, 0))
        else:
            pygame.transform.scale(self.logical, scaled.size, self._target)
        pygame.display.flip()
