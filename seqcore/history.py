"""Snapshot undo.

Deep-copying the song on every edit is wasteful in theory and cheap in
practice: a few thousand events copy in a millisecond or two, and it removes
every class of bug that command-based undo brings with it. If a song ever gets
big enough for this to hurt, that is a good problem to have.
"""

from __future__ import annotations

import copy
from typing import List, Optional

from .model import Song

LIMIT = 64


class History:
    def __init__(self, limit: int = LIMIT):
        self.limit = limit
        self._past: List[Song] = []
        self._future: List[Song] = []

    @property
    def can_undo(self) -> bool:
        return bool(self._past)

    @property
    def can_redo(self) -> bool:
        return bool(self._future)

    def push(self, song: Song) -> None:
        """Record the state *before* a change."""
        self._past.append(copy.deepcopy(song))
        if len(self._past) > self.limit:
            del self._past[0]
        self._future.clear()

    def undo(self, song: Song) -> Optional[Song]:
        if not self._past:
            return None
        self._future.append(copy.deepcopy(song))
        return self._past.pop()

    def redo(self, song: Song) -> Optional[Song]:
        if not self._future:
            return None
        self._past.append(copy.deepcopy(song))
        return self._future.pop()
