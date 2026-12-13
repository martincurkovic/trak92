import pygame

from ui import chrome
from ui.wm import Panel, WindowManager


class Recorder(Panel):
    def __init__(self, rect, title="Rec", closable=True):
        super().__init__(rect, title, closable=closable)
        self.clicks = []
        self.keys = []

    def mouse_down(self, position, app):
        self.clicks.append(position)
        return True

    def key_down(self, event, app):
        self.keys.append(event.key)
        return True


class FakeApp:
    pass


def test_content_size_matches_the_frame_geometry():
    panel = Recorder((10, 20, 300, 200))
    assert panel.surface.get_size() == chrome.content_rect(panel.rect).size


def test_click_inside_routes_local_coordinates_to_the_panel():
    wm = WindowManager()
    panel = wm.add(Recorder((10, 20, 300, 200)))
    content = chrome.content_rect(panel.rect)

    wm.mouse_down((content.x + 5, content.y + 7), FakeApp())
    assert panel.clicks == [(5, 7)]


def test_title_bar_drag_moves_the_panel():
    wm = WindowManager()
    panel = wm.add(Recorder((10, 20, 300, 200)))
    app = FakeApp()

    wm.mouse_down((100, 30), app)
    wm.mouse_move((150, 60), (0, 0), (1, 0, 0), app)
    wm.mouse_up((150, 60), app)

    assert panel.rect.topleft == (60, 50)
    assert panel.clicks == []


def test_close_box_removes_the_panel():
    wm = WindowManager()
    panel = wm.add(Recorder((10, 20, 300, 200)))

    wm.mouse_down(chrome.close_box_rect(panel.rect).center, FakeApp())
    assert wm.panels == []


def test_unclosable_panel_ignores_its_close_box_area():
    wm = WindowManager()
    panel = wm.add(Recorder((10, 20, 300, 200), closable=False))

    wm.mouse_down(chrome.close_box_rect(panel.rect).center, FakeApp())
    assert wm.panels == [panel]


def test_click_brings_to_front_and_keys_go_to_the_top_panel():
    wm = WindowManager()
    first = wm.add(Recorder((10, 10, 200, 150), "one"))
    second = wm.add(Recorder((40, 40, 200, 150), "two"))
    app = FakeApp()
    assert wm.top() is second

    content = chrome.content_rect(first.rect)
    wm.mouse_down((content.x + 2, content.y + 2), app)
    assert wm.top() is first

    event = pygame.event.Event(pygame.KEYDOWN, key=pygame.K_a)
    assert wm.key_down(event, app) is True
    assert first.keys == [pygame.K_a]
    assert second.keys == []


def test_prune_drops_panels_that_are_no_longer_valid():
    class Temporary(Panel):
        def valid(self):
            return False

    wm = WindowManager()
    surviving = wm.add(Recorder((0, 0, 100, 100)))
    wm.add(Temporary((0, 0, 100, 100)))
    wm.prune()
    assert wm.panels == [surviving]
