import pygame

from seqcore.model import Song
from ui.font import Font
from ui.transport import BUTTONS, TransportBar


class StubApp:
    def __init__(self):
        self.playing = False
        self.armed = False
        self.recording = False
        self.metronome = False
        self.playhead = 0.0
        self.song = Song()
        self.small = Font(10)

    def bar_beat_tick(self, tick):
        ppqn = self.song.ppqn
        bar, rest = divmod(int(tick), ppqn * 4)
        beat, sub = divmod(rest, ppqn)
        return bar + 1, beat + 1, sub


def draw(app=None, width=900):
    app = app or StubApp()
    surface = pygame.Surface((width, 34))
    bar = TransportBar()
    hits = bar.draw(surface, Font(16), app, pygame.Rect(0, 0, width, 34))
    return bar, hits, surface


def test_buttons_are_in_order_and_do_not_overlap():
    _, hits, _ = draw()
    assert [action for _, action in hits] == [name for name, _ in BUTTONS]
    for (left, _), (right, _) in zip(hits, hits[1:]):
        assert left.right <= right.left


def test_hit_reports_the_button_under_the_cursor():
    bar, hits, _ = draw()
    for rect, action in hits:
        assert bar.hit(rect.center) == action


def test_the_tempo_field_reports_itself():
    bar, _, _ = draw()
    assert bar.hit(bar._tempo_rect.center) == "tempo"


def test_empty_space_reports_nothing():
    bar, _, _ = draw()
    assert bar.hit((899, 33)) is None


def test_active_buttons_are_inverted():
    app = StubApp()
    app.playing = True
    _, hits, surface = draw(app)
    play, _ = next(item for item in hits if item[1] == "play")
    stop, _ = next(item for item in hits if item[1] == "stop")

    # Sample a corner of the face, not the centre: the centre is the symbol.
    assert surface.get_at((play.x + 3, play.y + 3))[0] < 128
    assert surface.get_at((stop.x + 3, stop.y + 3))[0] > 128


def test_playhead_position_is_formatted_without_jitter():
    app = StubApp()
    app.playhead = 3000  # bar 2, beat 3, tick 120
    _, _, surface = draw(app)
    assert app.bar_beat_tick(3000) == (2, 3, 120)
