"""System 7-ish chrome drawn into a logical surface.

One bit deep by design: black, white, and a 50% dither for anything that would
have been grey. No anti-aliasing, no rounded shadows, no colour.
"""

from __future__ import annotations

import pygame

BLACK = (0, 0, 0)
WHITE = (255, 255, 255)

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
    """Fill a rectangle with a 50% checkerboard. Stands in for grey."""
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


def window(target: pygame.Surface, font, rect, title: str, title_height: int = TITLE_H,
           active: bool = True, grow: bool = True, close_box: bool = False):
    """Draw a window frame and title bar. Returns the content rect."""
    rect = pygame.Rect(rect)
    target.fill(WHITE, rect)
    frame(target, rect)

    bar = pygame.Rect(rect.x + 1, rect.y + 1, rect.width - 2, title_height)
    target.fill(WHITE, bar)
    if active:
        for y in range(bar.y + 2, bar.bottom - 1, 2):
            pygame.draw.line(target, BLACK, (bar.x + 1, y), (bar.right - 2, y))

    if close_box:
        box = close_box_rect(rect, title_height)
        target.fill(WHITE, box)
        frame(target, box)

    label = font.render(title, BLACK)
    label_box = pygame.Rect(0, 0, label.get_width() + 10, label.get_height() + 3)
    label_box.center = bar.center
    target.fill(WHITE, label_box)
    frame(target, label_box)
    target.blit(label, (label_box.x + 5, label_box.y + 1))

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
    target.fill(WHITE, rect)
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


def button(target: pygame.Surface, font, rect, label: str, pressed: bool = False) -> None:
    rect = pygame.Rect(rect)
    target.fill(WHITE, rect)
    pygame.draw.rect(target, BLACK, rect, 1, border_radius=6)
    if pressed:
        pygame.draw.rect(target, BLACK, rect.move(1, 1), 1, border_radius=6)
    label_surface = font.render(label, BLACK)
    target.blit(label_surface, (rect.centerx - label_surface.get_width() // 2,
                                rect.centery - label_surface.get_height() // 2))
