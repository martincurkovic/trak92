"""End-to-end smoke tests: the paths a mouse actually takes."""

import pygame
import pytest

from seqcore import eventlist

from ui.app import App, ArrangePanel
from ui.keyedit import KeyEditPanel
from ui.listedit import ListEditPanel


@pytest.fixture
def app(monkeypatch):
    monkeypatch.setattr("ui.app.ports.MidiOut", lambda *args, **kwargs: None)
    application = App()
    application.draw()  # lays out the arrange panel
    yield application
    application.stop()


EMPTY = (400, 88)  # y=88 is pitch 72: no demo chord uses it


def key_edit(app):
    return [panel for panel in app.wm.panels if isinstance(panel, KeyEditPanel)][0]


def press(key):
    return pygame.event.Event(pygame.KEYDOWN, key=key)


def test_double_click_on_a_part_opens_key_edit(app):
    part_rect = app.arrange._part_rect(0, app.song.tracks[0].parts[0])
    position = (part_rect.x + 5, part_rect.y + 5)

    app.arrange.mouse_down(position, app)
    app.arrange.mouse_down(position, app)

    opened = [panel for panel in app.wm.panels if isinstance(panel, KeyEditPanel)]
    assert len(opened) == 1
    assert opened[0].part is app.song.tracks[0].parts[0]


def test_opening_the_same_part_twice_does_not_duplicate_the_window(app):
    app.open_key_edit(0, 0)
    app.open_key_edit(0, 0)
    assert len([p for p in app.wm.panels if isinstance(p, KeyEditPanel)]) == 1


def test_clicking_empty_grid_inserts_a_note_and_undo_removes_it(app):
    app.open_key_edit(0, 0)
    panel = key_edit(app)
    before = len(panel.part.notes)

    panel.mouse_down(EMPTY, app)

    assert len(panel.part.notes) == before + 1
    assert app.history.can_undo

    restored = app.history.undo(app.song)
    assert restored is not None
    assert len(restored.tracks[0].parts[0].notes) == before


def test_clicking_an_existing_note_selects_it_instead_of_inserting(app):
    app.open_key_edit(0, 0)
    panel = key_edit(app)
    note = panel.part.notes[0]
    before = len(panel.part.notes)

    panel.mouse_down(panel._note_rect(note).center, app)

    assert len(panel.part.notes) == before
    assert panel.selected() is note


def test_delete_removes_the_selected_note(app):
    app.open_key_edit(0, 0)
    panel = key_edit(app)
    note = panel.part.notes[0]
    before = len(panel.part.notes)

    panel.mouse_down(panel._note_rect(note).center, app)
    assert panel.key_down(press(pygame.K_DELETE), app) is True

    assert len(panel.part.notes) == before - 1


def test_arrow_key_transposes_the_selected_note(app):
    app.open_key_edit(0, 0)
    panel = key_edit(app)
    note = panel.part.notes[0]

    panel.mouse_down(panel._note_rect(note).center, app)
    panel.key_down(press(pygame.K_UP), app)

    assert note.pitch == 61


def test_panels_survive_undo_because_they_address_parts_by_index(app):
    app.open_key_edit(0, 0)
    panel = key_edit(app)
    panel.mouse_down(EMPTY, app)

    restored = app.history.undo(app.song)
    assert restored is not None
    app.song = restored
    app.wm.prune()

    assert panel.valid()
    assert panel.part is app.song.tracks[0].parts[0]


def test_arrange_panel_is_the_document_and_cannot_be_closed(app):
    assert isinstance(app.arrange, ArrangePanel)
    assert app.arrange.closable is False


def test_menu_click_opens_list_edit(app):
    view_rect = next(rect for rect, index in app._menu_rects if index == 2)
    assert app._click_menu(view_rect.center) is True
    assert app.open_menu == 2

    app.draw()  # lays out the dropdown
    list_item = next(rect for rect, index in app._dropdown_rects if index == 1)
    assert app._click_menu(list_item.center) is True

    assert app.open_menu is None
    assert any(isinstance(panel, ListEditPanel) for panel in app.wm.panels)


def test_clicking_away_closes_an_open_menu_without_reaching_the_panels(app):
    view_rect = next(rect for rect, index in app._menu_rects if index == 2)
    app._click_menu(view_rect.center)
    assert app.open_menu == 2

    assert app._click_menu((600, 400)) is True
    assert app.open_menu is None
    assert app.arrange.selection is None


def test_list_edit_opens_once_and_can_be_edited(app):
    app.run_action("list_edit")
    app.run_action("list_edit")
    panels = [p for p in app.wm.panels if isinstance(p, ListEditPanel)]
    assert len(panels) == 1

    panel = panels[0]
    rows = panel.rows()
    assert rows
    assert eventlist.describe(app.song, rows[0])[2] in ("Note", "CC 7", "Prog")
