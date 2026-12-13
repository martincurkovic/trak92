"""The transport strip.

Buttons, tempo and position, drawn in the System 7 idiom: 1px frames, symbols
rather than glyphs (a font may not have a play triangle), and numbers laid out
in fixed cells so the position readout does not shuffle as it counts.
"""

from __future__ import annotations

import pygame

from ui import chrome

BUTTON_W = 26
BUTTON_H = 20
BUTTON_GAP = 2

BUTTONS = (
    ("rr", "return to zero"),
    ("rew", "rewind a bar"),
    ("fwd", "forward a bar"),
    ("stop", "stop"),
    ("play", "play"),
    ("rec", "record"),
    ("metro", "metronome"),
)


class TransportBar:
    """Draws into a rect and reports what was clicked. All state lives in App."""

    def __init__(self):
        self.rect = pygame.Rect(0, 0, 0, 0)
        self.editing = False
        self.buffer = ""
        self._hits = []
        self._tempo_rect = pygame.Rect(0, 0, 0, 0)

    # -- drawing -----------------------------------------------------------

    def draw(self, target, font, app, rect):
        self.rect = pygame.Rect(rect)
        target.fill(chrome.WHITE, self.rect)
        pygame.draw.line(target, chrome.BLACK, (self.rect.x, self.rect.bottom - 1),
                         (self.rect.right - 1, self.rect.bottom - 1))

        y = self.rect.y + (self.rect.height - BUTTON_H) // 2
        self._hits = []
        x = self.rect.x + 6
        for action, _ in BUTTONS:
            button = pygame.Rect(x, y, BUTTON_W, BUTTON_H)
            self._draw_button(target, button, action, app)
            self._hits.append((button, action))
            x += BUTTON_W + BUTTON_GAP

        cell = font.width("0") + 1
        x += 16
        app.small.draw(target, "TEMPO", x, y + 5, chrome.BLACK)
        x += app.small.width("TEMPO") + 6

        self._tempo_rect = pygame.Rect(x, y, cell * 5 + 12, BUTTON_H)
        if self.editing:
            text = self.buffer + "_"
        else:
            text = "%.1f" % app.song.tempos[0].bpm
        self._field(target, font, self._tempo_rect, text, cell)

        x = self._tempo_rect.right + 24
        app.small.draw(target, "POSITION", x, y + 5, chrome.BLACK)
        x += app.small.width("POSITION") + 8

        bar, beat, tick = app.bar_beat_tick(app.playhead)
        self._fixed_text(target, font, "%03d.%02d.%03d" % (bar, beat, tick), x, y, cell)
        return self._hits

    def _draw_button(self, target, rect, action, app):
        active = {
            "play": app.playing,
            "rec": app.armed or app.recording,
            "metro": app.metronome,
        }.get(action, False)

        target.fill(chrome.WHITE, rect)
        chrome.frame(target, rect)
        if active:
            target.fill(chrome.BLACK, rect.inflate(-2, -2))
        self._symbol(target, rect, action, chrome.WHITE if active else chrome.BLACK)

    def _symbol(self, target, rect, action, colour):
        cx, cy = rect.center
        if action == "play":
            pygame.draw.polygon(target, colour, [
                (cx - 4, cy - 5), (cx - 4, cy + 5), (cx + 5, cy)])
        elif action == "stop":
            target.fill(colour, (cx - 4, cy - 4, 8, 8))
        elif action == "rec":
            pygame.draw.circle(target, colour, (cx, cy), 4)
        elif action == "rr":
            target.fill(colour, (cx - 6, cy - 5, 2, 10))
            pygame.draw.polygon(target, colour, [
                (cx + 4, cy - 5), (cx + 4, cy + 5), (cx - 3, cy)])
        elif action == "rew":
            pygame.draw.polygon(target, colour, [
                (cx + 1, cy - 5), (cx + 1, cy + 5), (cx - 5, cy)])
            pygame.draw.polygon(target, colour, [
                (cx + 6, cy - 5), (cx + 6, cy + 5), (cx, cy)])
        elif action == "fwd":
            pygame.draw.polygon(target, colour, [
                (cx - 1, cy - 5), (cx - 1, cy + 5), (cx + 5, cy)])
            pygame.draw.polygon(target, colour, [
                (cx - 6, cy - 5), (cx - 6, cy + 5), (cx, cy)])
        elif action == "metro":
            pygame.draw.polygon(target, colour, [
                (cx, cy - 6), (cx + 5, cy + 4), (cx - 5, cy + 4)], 1)
            pygame.draw.line(target, colour, (cx, cy - 1), (cx + 4, cy - 6))

    def _field(self, target, font, rect, text, cell):
        target.fill(chrome.WHITE, rect)
        pygame.draw.rect(target, chrome.BLACK, rect, 1)
        y = rect.y + (rect.height - font.height()) // 2
        self._fixed_text(target, font, text, rect.x + 6, y, cell)

    def _fixed_text(self, target, font, text, x, y, cell):
        for index, character in enumerate(text):
            target.blit(font.render(character, chrome.BLACK), (x + index * cell, y))

    # -- interaction -------------------------------------------------------

    def hit(self, position):
        for rect, action in self._hits:
            if rect.collidepoint(position):
                return action
        if self._tempo_rect.collidepoint(position):
            return "tempo"
        return None

    def begin_tempo(self, app):
        self.editing = True
        self.buffer = ""

    def cancel(self):
        self.editing = False
        self.buffer = ""
