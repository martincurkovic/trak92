"""System 7 chrome.

The reference screenshots are 8-bit greys, not pure black and white: a grey
window body, white data fields, black 1px rules, no gradients and no
anti-aliasing. That is what this module draws.
"""

from __future__ import annotations

import pygame

BLACK = (0, 0, 0)
WHITE = (255, 255, 255)
FACE = (170, 170, 170)

TITLE_H = 20
CLOSE_SIZE = 11

_PATTERN = None


def _pattern(size):
    global _PATTERN
    if _PATTERN is None or _PATTERN.get_size() != size:
        surface = pygame.Surface(size)
        surface.fill(WHITE)
        for y in range(size[1]):
            for x in range(y & 1, size[0], 2):
                surface.set_at((x, y), BLACK)
        _PATTERN = surface
    return _PATTERN


def dither(target: pygame.Surface, rect) -> None:
    """50% checkerboard: the System 7 way of saying 'grey' or 'inactive'."""
    clipped = pygame.Rect(rect).clip(target.get_rect())
    if clipped.width <= 0 or clipped.height <= 0:
        return
    pattern = _pattern(target.get_size())
    target.blit(pattern, clipped, area=clipped)


def frame(target: pygame.Surface, rect, thickness: int = 1) -> None:
    pygame.draw.rect(target, BLACK, pygame.Rect(rect), thickness)


def content_rect(rect, title_height: int = TITLE_H) -> pygame.Rect:
    """The area of a window inside its frame and title bar."""
    rect = pygame.Rect(rect)
    return pygame.Rect(rect.x + 1, rect.y + title_height + 2,
                       max(1, rect.width - 2), max(1, rect.height - title_height - 3))


def close_box_rect(rect, title_height: int = TITLE_H) -> pygame.Rect:
    rect = pygame.Rect(rect)
    return pygame.Rect(rect.x + 4, rect.y + (title_height - CLOSE_SIZE) // 2 + 1,
                       CLOSE_SIZE, CLOSE_SIZE)


def field(target: pygame.Surface, rect) -> pygame.Rect:
    """A white inset data field on the grey face."""
    rect = pygame.Rect(rect)
    target.fill(WHITE, rect)
    pygame.draw.rect(target, BLACK, rect, 1)
    return rect


def button(target: pygame.Surface, font, rect, label: str = "",
           active: bool = False) -> pygame.Rect:
    rect = pygame.Rect(rect)
    if active:
        target.fill(BLACK, rect)
    else:
        target.fill(WHITE, rect)
        pygame.draw.rect(target, BLACK, rect, 1)
    if label:
        colour = WHITE if active else BLACK
        surface = font.render(label, colour)
        target.blit(surface, (rect.centerx - surface.get_width() // 2,
                              rect.centery - surface.get_height() // 2))
    return rect


def window(target: pygame.Surface, font, rect, title: str, title_height: int = TITLE_H,
           active: bool = True, grow: bool = True, close_box: bool = False,
           shadow: bool = True):
    """Draw a window frame and title bar. Returns the content rect.

    Active windows have the ruled title bar with the title in a white label;
    inactive ones are plain white with bare text, as in System 7.
    """
    rect = pygame.Rect(rect)
    if shadow:
        target.fill(BLACK, rect.move(1, 1))
    target.fill(FACE, rect)
    frame(target, rect)

    bar = pygame.Rect(rect.x + 1, rect.y + 1, rect.width - 2, title_height)
    target.fill(WHITE, bar)
    if active:
        for y in range(bar.y + 3, bar.bottom - 2, 2):
            pygame.draw.line(target, BLACK, (bar.x + 1, y), (bar.right - 2, y))

    if close_box:
        box = close_box_rect(rect, title_height)
        target.fill(WHITE, box)
        frame(target, box)

    label = font.render(title, BLACK)
    if active:
        label_box = pygame.Rect(0, 0, label.get_width() + 12, label.get_height() + 3)
        label_box.center = bar.center
        target.fill(WHITE, label_box)
        target.blit(label, (label_box.x + 6, label_box.y + 1))
    else:
        target.blit(label, (bar.centerx - label.get_width() // 2,
                            bar.centery - label.get_height() // 2))

    pygame.draw.line(target, BLACK, (bar.x, bar.bottom), (bar.right - 1, bar.bottom))

    if grow:
        _grow_box(target, (rect.right - 14, rect.bottom - 14))

    return content_rect(rect, title_height)


def _grow_box(target: pygame.Surface, position) -> None:
    x, y = position
    pygame.draw.rect(target, BLACK, (x, y, 13, 13), 1)
    for offset in (3, 6, 9):
        pygame.draw.line(target, BLACK, (x + 13 - offset, y + 12), (x + 12, y + offset))


def vscrollbar(target: pygame.Surface, rect, first: float = 0.0,
               visible: float = 0.3) -> None:
    rect = pygame.Rect(rect)
    target.fill(FACE, rect)
    frame(target, rect)
    arrow = min(11, rect.width - 2)
    pygame.draw.rect(target, BLACK, (rect.x + 1, rect.y + 1, rect.width - 2, arrow), 1)
    pygame.draw.rect(target, BLACK, (rect.x + 1, rect.bottom - arrow - 1,
                                     rect.width - 2, arrow), 1)
    track_top = rect.y + arrow + 2
    track_height = rect.height - 2 * arrow - 4
    thumb_height = max(14, int(track_height * visible))
    thumb_y = track_top + int((track_height - thumb_height) * max(0.0, min(1.0, first)))
    thumb = pygame.Rect(rect.x + 2, thumb_y, rect.width - 4, thumb_height)
    target.fill(WHITE, thumb)
    frame(target, thumb)
    for y in range(thumb.y + 3, thumb.bottom - 2, 2):
        pygame.draw.line(target, BLACK, (thumb.x + 3, y), (thumb.right - 4, y))


def hscrollbar(target: pygame.Surface, rect, first: float = 0.0,
               visible: float = 0.3) -> None:
    """Horizontal scroll bar: a ruled thumb between two arrow boxes."""
    rect = pygame.Rect(rect)
    target.fill(WHITE, rect)
    pygame.draw.line(target, BLACK, (rect.x, rect.y), (rect.right - 1, rect.y))
    arrow = rect.height - 1
    left = pygame.Rect(rect.x, rect.y, arrow + 1, rect.height)
    right = pygame.Rect(rect.right - arrow - 1, rect.y, arrow + 1, rect.height)
    for box, direction in ((left, -1), (right, 1)):
        target.fill(WHITE, box)
        frame(target, box)
        cx, cy = box.centerx, box.centery + 1
        pygame.draw.polygon(target, BLACK, [
            (cx - 2 * direction, cy), (cx + 2 * direction, cy - 4),
            (cx + 2 * direction, cy + 4)])
    track = pygame.Rect(left.right - 1, rect.y, right.x - left.right + 2, rect.height)
    dither(target, track.inflate(-2, -2).move(0, 1))
    thumb_width = max(14, int((track.width - 2) * min(1.0, visible)))
    thumb_x = track.x + 1 + int((track.width - 2 - thumb_width) * max(0.0, min(1.0, first)))
    thumb = pygame.Rect(thumb_x, rect.y, thumb_width, rect.height)
    target.fill(WHITE, thumb)
    frame(target, thumb)


def note_glyph(target: pygame.Surface, x: int, y: int, colour=BLACK) -> None:
    """The small eighth-note icon the C (type) column uses. 7x9, top-left at x, y."""
    pygame.draw.rect(target, colour, (x, y + 6, 3, 3))
    pygame.draw.line(target, colour, (x + 2, y), (x + 2, y + 6))
    pygame.draw.line(target, colour, (x + 2, y), (x + 5, y + 2))
