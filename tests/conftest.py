import os

# Must be set before pygame is imported anywhere, so tests run on a headless box.
os.environ.setdefault("SDL_VIDEODRIVER", "dummy")
os.environ.setdefault("SDL_AUDIODRIVER", "dummy")

import pygame
import pytest


@pytest.fixture(scope="session", autouse=True)
def _video():
    pygame.display.init()
    pygame.font.init()
    yield
    pygame.display.quit()
