"""Redraw while the user is dragging a window edge.

On macOS and Windows the OS runs its own modal loop for the whole drag, so our
`while running:` loop is frozen and the window shows stale or stretched
pixels until the mouse is released. SDL *does* keep calling event watchers
during that loop, but pygame does not expose them, so this reaches the SDL
library that pygame already loaded (through ctypes) and registers one.

On Linux/X11 the main loop keeps running during a drag, so this is not needed
and is not installed.

Everything here is best effort: if the library cannot be found, or anything
raises, live redraw is silently off and the window behaves as it did before.
"""

from __future__ import annotations

import ctypes
import glob
import os
import sys

import pygame

SDL_WINDOWEVENT = 0x200
SDL_WINDOWEVENT_EXPOSED = 3
SDL_WINDOWEVENT_RESIZED = 5
SDL_WINDOWEVENT_SIZE_CHANGED = 6
# One repaint per size change. SDL sends SIZE_CHANGED for every change (RESIZED
# only for user drags, EXPOSED as a side effect), and presenting a window
# surface on macOS costs ~5 ms at 1024x768, so reacting to all three doubled
# the cost of every step of a drag.
WANTED = (SDL_WINDOWEVENT_SIZE_CHANGED,)


class _WindowEvent(ctypes.Structure):
    # The leading fields shared by every SDL_Event, plus SDL_WindowEvent.event.
    _fields_ = [("type", ctypes.c_uint32), ("timestamp", ctypes.c_uint32),
                ("windowID", ctypes.c_uint32), ("event", ctypes.c_uint8)]


_FILTER = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.POINTER(_WindowEvent))

# SDL keeps a raw pointer to each callback. If one were garbage collected while
# still registered, the next window event would jump into freed memory and
# crash the process. So a registered callback is referenced from here until
# remove() unregisters it, whatever happens to its LiveResize.
_REGISTERED = {}  # id(callback) -> callback; ctypes callbacks are not hashable


def needed() -> bool:
    return sys.platform in ("darwin", "win32")


def _find_library():
    root = os.path.dirname(pygame.__file__)
    if sys.platform == "darwin":
        found = glob.glob(os.path.join(root, ".dylibs", "libSDL2-*.dylib"))
        return ctypes.CDLL(found[0]) if found else None
    if sys.platform == "win32":
        path = os.path.join(root, "SDL2.dll")
        return ctypes.WinDLL(path) if os.path.exists(path) else None
    return None


class LiveResize:
    """Calls `redraw()` whenever SDL reports the window changed size or needs
    repainting, including from inside the OS resize loop."""

    def __init__(self, redraw):
        self._redraw = redraw
        self._lib = None
        self._callback = None
        self._busy = False
        self.enabled = False

    def install(self) -> bool:
        if self.enabled or not needed():
            return self.enabled
        try:
            lib = _find_library()
            if lib is None:
                return False
            lib.SDL_AddEventWatch.argtypes = [_FILTER, ctypes.c_void_p]
            lib.SDL_DelEventWatch.argtypes = [_FILTER, ctypes.c_void_p]
            callback = _FILTER(self._on_event)
            # Keep the callback alive *before* SDL can call it, and for as long
            # as SDL holds it, whatever else happens below.
            _REGISTERED[id(callback)] = callback
            self._lib, self._callback = lib, callback
            lib.SDL_AddEventWatch(callback, None)
            self.enabled = True
        except Exception as error:
            print("live resize unavailable: %s" % error, file=sys.stderr)
            self.remove()
        return self.enabled

    def remove(self) -> None:
        callback = self._callback
        if callback is not None and id(callback) in _REGISTERED:
            try:
                self._lib.SDL_DelEventWatch(callback, None)
            except Exception:
                pass
            del _REGISTERED[id(callback)]
        self._callback = None
        self.enabled = False

    def pause(self):
        """Context manager: no redraws while the program resizes the window."""
        return _Pause(self)

    def _on_event(self, _userdata, event) -> int:
        try:
            ev = event.contents
            if (self.enabled and ev.type == SDL_WINDOWEVENT and ev.event in WANTED
                    and not self._busy):
                self._busy = True
                try:
                    self._redraw()
                finally:
                    self._busy = False
        except Exception as error:  # never let an exception cross into SDL
            print("live resize disabled: %s" % error, file=sys.stderr)
            self.enabled = False
        return 0


class _Pause:
    def __init__(self, owner):
        self.owner = owner

    def __enter__(self):
        self.was = self.owner._busy
        self.owner._busy = True

    def __exit__(self, *exc):
        self.owner._busy = self.was
