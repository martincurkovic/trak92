"""Menu bar and pull-down menus.

Menus live at the top of the screen, outside the window manager: that is where
they were in System 7, and it keeps them out of the panel z-order problem.
"""

from __future__ import annotations

import time
from dataclasses import dataclass, field
from typing import List, Optional

import pygame

from seqcore import overdub

from ui import chrome

ITEM_H = 18
SEPARATOR_H = 7

@dataclass
class Item:
    label: str = ""
    action: Optional[str] = None
    shortcut: str = ""
    separator: bool = False
    checked: bool = False


@dataclass
class Menu:
    title: str
    items: List[Item] = field(default_factory=list)


def default_menus(record_mode: str = "merge") -> List[Menu]:
    return [
        Menu("File", [
            Item("Open...", "open", "Ctrl O"),
            Item("Save...", "save", "Ctrl S"),
            Item(separator=True),
            Item("Quit", "quit", "Ctrl Q"),
        ]),
        Menu("Edit", [
            Item("Undo", "undo", "Ctrl Z"),
            Item("Redo", "redo", "Shift Ctrl Z"),
        ]),
        Menu("View", [
            Item("Key Edit", "key_edit"),
            Item("Drum Edit", "drum_edit", "Ctrl D"),
            Item("List Edit", "list_edit", "Ctrl L"),
        ]),
        Menu("Options", [
            Item(overdub.LABELS[overdub.NEW], "mode:" + overdub.NEW,
                 checked=record_mode == overdub.NEW),
            Item(overdub.LABELS[overdub.MERGE], "mode:" + overdub.MERGE,
                 checked=record_mode == overdub.MERGE),
            Item(overdub.LABELS[overdub.REPLACE], "mode:" + overdub.REPLACE,
                 checked=record_mode == overdub.REPLACE),
            Item(separator=True),
            Item("Record Arm", "arm", "R"),
            Item("Metronome", "metronome", "M"),
            Item(separator=True),
            Item("Zoom 1x", "zoom1"),
            Item("Zoom 2x", "zoom2"),
            Item("Zoom 3x", "zoom3"),
        ]),
    ]


def _apple(target, x: int, y: int) -> None:
    radius = 3
    pygame.draw.polygon(target, chrome.BLACK, [
        (x, y - radius), (x + radius, y), (x, y + radius), (x - radius, y)])


def _application_icon(target, x: int, y: int) -> None:
    pygame.draw.polygon(target, chrome.BLACK, [
        (x, y - 6), (x + 6, y), (x, y + 6), (x - 6, y)], 1)
    pygame.draw.polygon(target, chrome.BLACK, [
        (x, y - 3), (x + 3, y), (x, y + 3), (x - 3, y)], 1)


def draw_bar(target: pygame.Surface, font, width: int, height: int,
             menus: List[Menu], open_index: Optional[int] = None):
    """Returns [(rect, menu_index)]."""
    target.fill(chrome.WHITE, (0, 0, width, height))
    pygame.draw.line(target, chrome.BLACK, (0, height - 1), (width - 1, height - 1))
    _apple(target, 7, height // 2 - 1)

    centre_y = (height - font.height()) // 2

    # System 7 put the clock at the right-hand end of the menu bar, with the
    # application menu (an outlined diamond here) after it.
    _application_icon(target, width - 14, height // 2 - 1)
    clock = time.strftime("%I:%M %p").lstrip("0")
    font.draw(target, clock, width - font.width(clock) - 30, centre_y, chrome.BLACK)
    rects = []
    x = 16
    for index, menu in enumerate(menus):
        item_width = font.width(menu.title) + 18
        rect = pygame.Rect(x, 1, item_width, height - 3)
        if open_index == index:
            target.fill(chrome.BLACK, rect)
            font.draw(target, menu.title, x + 9, centre_y, chrome.WHITE)
        else:
            font.draw(target, menu.title, x + 9, centre_y, chrome.BLACK)
        rects.append((rect, index))
        x += item_width
    return rects


def _check(target, x: int, y: int, colour) -> None:
    pygame.draw.lines(target, colour, False,
                      [(x, y - 2), (x + 3, y + 1), (x + 8, y - 5)], 1)


def draw_dropdown(target: pygame.Surface, font, origin, menu_index: int,
                  menus: List[Menu], mouse=None):
    """Draw the open menu below `origin`; returns [(rect, item_index)]."""
    menu = menus[menu_index]
    labels = [item for item in menu.items if not item.separator]
    width = max([font.width(item.label) + font.width(item.shortcut) + 52
                 for item in labels] + [120])
    height = sum(SEPARATOR_H if item.separator else ITEM_H for item in menu.items) + 2

    rect = pygame.Rect(origin[0], origin[1], width, height)
    target.fill(chrome.WHITE, rect)
    chrome.frame(target, rect)

    has_checks = any(item.checked for item in menu.items)

    rects = []
    y = rect.y + 1
    for index, item in enumerate(menu.items):
        if item.separator:
            pygame.draw.line(target, chrome.BLACK, (rect.x + 2, y + 3),
                             (rect.right - 3, y + 3))
            y += SEPARATOR_H
            continue
        row = pygame.Rect(rect.x + 1, y, rect.width - 2, ITEM_H)
        hovered = bool(mouse and row.collidepoint(mouse))
        if hovered:
            target.fill(chrome.BLACK, row)
        colour = chrome.WHITE if hovered else chrome.BLACK
        if item.checked:
            _check(target, row.x + 8, row.y + 8, colour)
        font.draw(target, item.label, row.x + (26 if has_checks else 10),
                  row.y + 2, colour)
        if item.shortcut:
            shortcut_width = font.width(item.shortcut)
            font.draw(target, item.shortcut, row.right - shortcut_width - 10,
                      row.y + 2, colour)
        rects.append((row, index))
        y += ITEM_H
    return rects
