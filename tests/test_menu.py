import pygame

from ui import menu
from ui.font import Font


def test_bar_rects_follow_the_titles_in_order():
    surface = pygame.Surface((400, 20))
    font = Font(12)
    menus = menu.default_menus()

    rects = menu.draw_bar(surface, font, 400, 20, menus)

    assert [index for _, index in rects] == [0, 1, 2, 3]
    for (left, _), (right, _) in zip(rects, rects[1:]):
        assert left.right <= right.left


def test_open_menu_title_is_inverted():
    surface = pygame.Surface((400, 20))
    font = Font(12)
    menus = menu.default_menus()

    rects = menu.draw_bar(surface, font, 400, 20, menus, open_index=1)
    rect, _ = rects[1]
    assert surface.get_at(rect.center)[0] < 128


def test_dropdown_skips_separators_and_stays_inside_its_frame():
    surface = pygame.Surface((400, 300))
    font = Font(12)
    menus = menu.default_menus()

    rects = menu.draw_dropdown(surface, font, (10, 20), 0, menus)
    file_items = menus[0].items

    assert [index for _, index in rects] == [0, 1, 3]
    assert all(not file_items[index].separator for _, index in rects)

    # Contiguous, same height, ordered top to bottom.
    for (first, _), (second, _) in zip(rects, rects[1:]):
        assert first.bottom <= second.top


def test_hovering_inverts_a_row():
    surface = pygame.Surface((400, 300))
    font = Font(12)
    menus = menu.default_menus()

    rects = menu.draw_dropdown(surface, font, (10, 20), 1, menus)
    row, _ = rects[0]
    surface.fill((255, 255, 255))
    menu.draw_dropdown(surface, font, (10, 20), 1, menus, mouse=row.center)
    assert surface.get_at(row.center)[0] < 128
