"""The transport strip.

Bottom of the arrange window, laid out like the original: transport buttons on
the left, then a click button, then labelled data fields. Symbols are drawn as
shapes so no font can break them.
"""

from __future__ import annotations

import pygame

from ui import chrome

HEIGHT = 52
BUTTON_W = 30
BUTTON_H = 24

# (action, label for tests)
BUTTONS = (
    ("rr", "return to zero"),
    ("rew", "rewind a bar"),
    ("fwd", "forward a bar"),
    ("stop", "stop"),
    ("play", "play"),
    ("rec", "record"),
    ("metro", "click"),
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
        target.fill(chrome.FACE, self.rect)
        pygame.draw.line(target, chrome.BLACK, (self.rect.x, self.rect.y),
                         (self.rect.right - 1, self.rect.y))

        y = self.rect.y + 9
        self._hits = []
        x = self.rect.x + 8
        for action, _ in BUTTONS[:-1]:
            box = pygame.Rect(x, y, BUTTON_W, BUTTON_H)
            self._draw_symbol_button(target, box, action, app)
            self._hits.append((box, action))
            x += BUTTON_W + 3

        click = pygame.Rect(x + 6, y, 46, BUTTON_H)
        chrome.button(target, app.small, click, "Click", active=app.metronome)
        self._hits.append((click, "metro"))
        x = click.right + 18

        cell = font.width("0") + 1

        self._tempo_rect, x = self._labelled_field(
            target, font, app.small, x, y, "Tempo",
            self.buffer + "_" if self.editing else "%.1f" % app.song.tempos[0].bpm,
            cell * 5 + 14, cell)

        bar, beat, tick = app.bar_beat_tick(app.playhead)
        _, x = self._labelled_field(target, font, app.small, x, y, "Song Position",
                                    "%03d.%02d.%03d" % (bar, beat, tick),
                                    cell * 11 + 14, cell)
        self._labelled_field(target, font, app.small, x, y, "Signature", "4/4",
                             cell * 3 + 14, cell)

        if app.armed or app.recording:
            state = "REC" if app.recording else "ARM"
            track = app.record_track + 1
            app.small.draw(target, "%s %02d" % (state, track),
                           self.rect.right - 150, self.rect.y + 12, chrome.BLACK)
            app.small.draw(target, app.record_mode.upper(),
                           self.rect.right - 150, self.rect.y + 25, chrome.BLACK)

        return self._hits

    def _labelled_field(self, target, font, small, x, y, label, value, width, cell):
        box = chrome.field(target, pygame.Rect(x, y, width, BUTTON_H))
        # Labels sit under their field, centred, as on the reference.
        small.draw(target, label, box.centerx - small.width(label) // 2,
                   box.bottom + 3, chrome.BLACK)
        text_y = box.y + (box.height - font.height()) // 2
        self._fixed_text(target, font, value, box.x + 7, text_y, cell)
        return box, box.right + 18

    def _draw_symbol_button(self, target, rect, action, app):
        active = {
            "play": app.playing,
            "rec": app.armed or app.recording,
            "metro": app.metronome,
        }.get(action, False)

        if active:
            target.fill(chrome.BLACK, rect)
            colour = chrome.WHITE
        else:
            target.fill(chrome.WHITE, rect)
            pygame.draw.rect(target, chrome.BLACK, rect, 1)
            colour = chrome.BLACK
        self._symbol(target, rect, action, colour)

    def _symbol(self, target, rect, action, colour):
        cx, cy = rect.center
        if action == "play":
            pygame.draw.polygon(target, colour, [
                (cx - 4, cy - 6), (cx - 4, cy + 6), (cx + 6, cy)])
        elif action == "stop":
            target.fill(colour, (cx - 4, cy - 4, 9, 9))
        elif action == "rec":
            pygame.draw.circle(target, colour, (cx, cy), 5)
        elif action == "rr":
            target.fill(colour, (cx - 7, cy - 6, 2, 13))
            pygame.draw.polygon(target, colour, [
                (cx + 5, cy - 6), (cx + 5, cy + 6), (cx - 4, cy)])
        elif action == "rew":
            pygame.draw.polygon(target, colour, [
                (cx + 1, cy - 6), (cx + 1, cy + 6), (cx - 6, cy)])
            pygame.draw.polygon(target, colour, [
                (cx + 7, cy - 6), (cx + 7, cy + 6), (cx, cy)])
        elif action == "fwd":
            pygame.draw.polygon(target, colour, [
                (cx - 1, cy - 6), (cx - 1, cy + 6), (cx + 6, cy)])
            pygame.draw.polygon(target, colour, [
                (cx - 7, cy - 6), (cx - 7, cy + 6), (cx, cy)])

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
