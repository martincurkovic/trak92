"""Window / canvas geometry: whole multiples, no fighting the window manager."""

import pygame
import pytest

from ui import canvas
from ui.canvas import Screen, fit, window_for


def test_canvas_is_window_over_zoom_rounded_down():
    assert fit((1024, 768), 1) == (1, (1024, 768))
    assert fit((1025, 769), 2) == (2, (512, 384))
    assert fit((1027, 771), 3) == (3, (342, 257))


def test_every_logical_pixel_is_a_whole_zoom_square():
    for width in range(700, 760):
        zoom, (cw, ch) = fit((width, 600), 2)
        assert cw * zoom <= width and width - cw * zoom < zoom


def test_zoom_drops_when_the_window_cannot_hold_the_minimum_canvas():
    zoom, size = fit((700, 500), 3)  # 700 // 3 = 233 < 320
    assert zoom == 2 and size == (350, 250)
    zoom, size = fit((1024, 768), 3)  # fits: no drop
    assert zoom == 3


def test_zoom_is_clamped():
    assert fit((1024, 768), 0)[0] == 1
    assert fit((4000, 3000), 9)[0] == canvas.MAX_ZOOM


def test_window_for_scales_the_canvas_and_clamps_to_the_desktop():
    assert window_for((400, 300), 2) == (800, 600)
    assert window_for((1024, 768), 3, (1440, 900)) == (1440, 800)
    # The clamp never goes below the minimum canvas.
    assert window_for((1024, 768), 1, (100, 100)) == canvas.MIN_CANVAS


@pytest.fixture
def screen():
    return Screen(640, 480)


def test_resize_event_refits_without_recreating_the_display(screen, monkeypatch):
    calls = []
    monkeypatch.setattr(pygame.display, "set_mode",
                        lambda *a, **k: calls.append(a) or pygame.display.get_surface())
    screen.handle_resize((800, 600))
    assert calls == []


@pytest.fixture
def big_desktop(monkeypatch):
    monkeypatch.setattr(Screen, "_desktop_size", staticmethod(lambda: (1920, 1080)))


def test_zoom_resizes_the_window_and_keeps_the_canvas(screen, big_desktop):
    screen.set_zoom(2)
    assert screen.zoom == 2
    assert screen.window.get_size() == (1280, 960)
    assert screen.logical.get_size() == (640, 480)


def test_zoom_roundtrip_returns_to_the_same_window(screen, big_desktop):
    start = screen.window.get_size()
    screen.set_zoom(2)
    screen.set_zoom(1)
    assert screen.window.get_size() == start


def test_a_clamped_zoom_does_not_forget_the_canvas(screen, monkeypatch):
    monkeypatch.setattr(Screen, "_desktop_size", staticmethod(lambda: (900, 700)))
    start = screen.window.get_size()
    screen.set_zoom(2)  # 1280x960 does not fit: clamped to 900x600
    assert screen.window.get_size() == (900, 600)
    screen.handle_resize()  # the echo of our own resize must not become the wish
    screen.set_zoom(1)
    assert screen.window.get_size() == start


def test_a_user_resize_becomes_the_canvas_the_next_zoom_starts_from(screen, big_desktop):
    pygame.display.set_mode((700, 450), pygame.RESIZABLE)  # stands in for a drag
    screen.handle_resize()
    screen.set_zoom(2)
    assert screen.window.get_size() == (1400, 900)


def test_mouse_coordinates_divide_by_the_effective_zoom(screen, big_desktop):
    screen.set_zoom(2)
    assert screen.to_logical((101, 55)) == (50, 27)


def test_present_runs_at_every_zoom(screen, big_desktop):
    for zoom in (1, 2, 1):
        screen.set_zoom(zoom)
        screen.logical.fill((255, 255, 255))
        screen.present()


# -- live resize (macOS / Windows only) -----------------------------------

import sys

from ui import livesize

needs_watch = pytest.mark.skipif(not livesize.needed(),
                                 reason="the OS only blocks the loop on macOS and Windows")


@needs_watch
def test_live_resize_repaints_with_the_new_size_before_the_drag_ends(screen):
    seen = []
    assert screen.enable_live_resize(lambda: seen.append(screen.logical.get_size()))
    pygame.display.set_mode((500, 350), pygame.RESIZABLE)  # stands in for a drag step
    assert seen and seen[-1] == (500, 350)
    screen.close()


@needs_watch
def test_our_own_zoom_does_not_trigger_a_repaint(screen, big_desktop):
    seen = []
    screen.enable_live_resize(lambda: seen.append(1))
    screen.set_zoom(2)
    assert seen == []
    screen.close()


@needs_watch
def test_a_failing_repaint_switches_live_resize_off_instead_of_crashing(screen, capsys):
    def boom():
        raise RuntimeError("nope")
    screen.enable_live_resize(boom)
    pygame.display.set_mode((520, 360), pygame.RESIZABLE)
    assert not screen._live.enabled
    assert "live resize disabled" in capsys.readouterr().err
    screen.close()


def test_live_resize_is_not_installed_where_it_is_not_needed(screen, monkeypatch):
    monkeypatch.setattr(livesize, "needed", lambda: False)
    assert screen.enable_live_resize(lambda: None) is False


@needs_watch
def test_a_registered_callback_is_kept_alive_until_removed(screen):
    """SDL holds a raw pointer; if Python freed the callback, the next window
    event would crash the process (this happened)."""
    screen.enable_live_resize(lambda: None)
    callback = screen._live._callback
    assert livesize._REGISTERED.get(id(callback)) is callback
    screen.close()
    assert id(callback) not in livesize._REGISTERED
    pygame.display.set_mode((530, 370), pygame.RESIZABLE)  # must not call into it


@needs_watch
def test_closing_the_app_unregisters_its_watcher():
    before = len(livesize._REGISTERED)
    from ui.app import App
    app = App()
    assert len(livesize._REGISTERED) == before + 1
    app.stop()
    app.close()
    assert len(livesize._REGISTERED) == before
