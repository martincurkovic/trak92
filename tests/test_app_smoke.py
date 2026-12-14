"""End-to-end smoke tests: the paths a mouse actually takes."""

import pygame
import pytest

from seqcore import eventlist
from seqcore.model import Note, Part

from ui.app import App, ArrangePanel
from ui.keyedit import KeyEditPanel
from ui.drumedit import DrumEditPanel
from ui.listedit import ListEditPanel


class StubInput:
    """Stands in for ports.MidiIn so tests never touch a real MIDI stack."""

    def __init__(self, *args, **kwargs):
        self.handler = None

    def start(self, handler):
        self.handler = handler

    def close(self):
        pass


@pytest.fixture
def app(monkeypatch):
    monkeypatch.setattr("ui.app.ports.MidiOut", lambda *args, **kwargs: None)
    monkeypatch.setattr("ui.app.ports.MidiIn", StubInput)
    application = App()
    application.draw()  # lays out the arrange panel
    yield application
    application.stop()
    application.close()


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
    list_item = next(rect for rect, index in app._dropdown_rects
                     if app.menus[2].items[index].action == "list_edit")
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


def test_recording_captures_a_note_into_a_new_part(app):
    app.record_mode = "new"
    app.armed = True
    app.play()
    assert app.recording

    origin = app._origin
    app.inbox.put((origin + 0.02, (0x90, 60, 100)))
    app.inbox.put((origin + 0.27, (0x80, 60, 0)))
    app.update()
    app.stop()

    part = app.song.tracks[0].parts[-1]
    assert part.name == "Rec"
    assert len(part.notes) == 1

    note = part.notes[0]
    assert note.pitch == 60
    assert note.velocity == 100
    # 0.25 s at 120 bpm and 480 ppqn is 240 ticks.
    assert 220 <= note.length <= 260


def test_input_is_ignored_when_not_armed(app):
    app.play()
    app.inbox.put((app._origin, (0x90, 60, 100)))
    app.update()
    app.stop()

    assert all(part.name != "Rec"
               for track in app.song.tracks for part in track.parts)


def test_record_arm_and_metronome_actions_toggle(app):
    assert app.armed is False
    assert app.metronome is False

    app.run_action("arm")
    app.run_action("metronome")

    assert app.armed is True
    assert app.metronome is True


def test_metronome_makes_one_click_per_beat(app):
    ppqn = app.song.ppqn
    clicks = app._clicks(0, ppqn * 5)

    assert len(clicks) == 5
    assert all(message[0] == 0x99 for _, message in clicks)
    # First click of a bar is accented.
    assert clicks[0][1][2] > clicks[1][1][2]


def _transport_button(app, action):
    return next(rect for rect, name in app.arrange.transport._hits if name == action)


def test_transport_play_button_starts_and_stops(app):
    app.draw()
    app.arrange.mouse_down(_transport_button(app, "play").center, app)
    assert app.playing

    app.arrange.mouse_down(_transport_button(app, "stop").center, app)
    assert not app.playing


def test_transport_record_button_arms_and_disarms(app):
    app.draw()
    app.arrange.mouse_down(_transport_button(app, "rec").center, app)
    assert app.armed

    app.arrange.mouse_down(_transport_button(app, "rec").center, app)
    assert not app.armed


def test_transport_rewind_and_forward_move_a_bar(app):
    app.draw()
    app.playhead = app.song.ppqn * 4
    app.arrange.mouse_down(_transport_button(app, "rew").center, app)
    assert app.playhead == 0

    app.arrange.mouse_down(_transport_button(app, "fwd").center, app)
    assert app.playhead == app.song.ppqn * 4


def test_return_to_zero_stops_and_rewinds(app):
    app.draw()
    app.playhead = 5000
    app.arrange.mouse_down(_transport_button(app, "rr").center, app)
    assert app.playhead == 0
    assert not app.playing


def test_tempo_can_be_typed_into_the_transport_and_undone(app):
    app.arrange.transport.begin_tempo(app)
    for key in (pygame.K_1, pygame.K_4, pygame.K_0):
        assert app.arrange.key_down(press(key), app) is True
    app.arrange.key_down(press(pygame.K_RETURN), app)

    assert abs(app.song.tempos[0].bpm - 140.0) < 1e-9
    assert not app.arrange.transport.editing

    restored = app.history.undo(app.song)
    assert restored is not None
    assert abs(restored.tempos[0].bpm - 120.0) < 1e-9


def test_tempo_input_is_clamped(app):
    app.commit_tempo("9000")
    assert app.song.tempos[0].bpm == 300.0

    app.commit_tempo("nonsense")
    assert app.song.tempos[0].bpm == 300.0


def test_default_record_mode_is_overdub(app):
    assert app.record_mode == "merge"


def test_new_mode_always_makes_a_part(app):
    app.record_mode = "new"
    app.song.tracks[0].parts = []
    app._record_start_tick = 0
    app.recording = True
    app.capture = [(0, (0x90, 60, 100)), (240, (0x80, 60, 0))]

    app._finish_recording(240)

    assert len(app.song.tracks[0].parts) == 1
    assert app.song.tracks[0].parts[0].notes[0].pitch == 60


def test_overdub_merges_into_the_part_under_the_playhead(app):
    part = Part(0, 3840, "P", notes=[Note(0, 120, 60, 100, 0)])
    app.song.tracks[0].parts = [part]
    app.record_mode = "merge"
    app._record_start_tick = 960
    app.recording = True
    app.capture = [(960, (0x90, 64, 100)), (1080, (0x80, 64, 0))]

    app._finish_recording(1100)

    assert len(app.song.tracks[0].parts) == 1
    assert sorted(note.pitch for note in part.notes) == [60, 64]
    assert part.notes[-1].tick == 960


def test_replace_removes_notes_starting_inside_the_range(app):
    part = Part(0, 3840, "P", notes=[Note(0, 120, 60, 100, 0),
                                     Note(960, 120, 64, 100, 0)])
    app.song.tracks[0].parts = [part]
    app.record_mode = "replace"
    app._record_start_tick = 500
    app.recording = True
    app.capture = [(600, (0x90, 66, 100)), (700, (0x80, 66, 0))]

    app._finish_recording(1500)

    assert sorted(note.pitch for note in part.notes) == [60, 66]


def test_record_mode_action_updates_the_menu_checkmark(app):
    app.run_action("mode:replace")

    assert app.record_mode == "replace"
    options = app.menus[3]
    assert [item.label for item in options.items if item.checked] == ["Record: Replace"]


def open_drum_panel(app):
    app.arrange.selection = (3, 0)  # the demo's Drums track
    app.open_drum_edit()
    return next(panel for panel in app.wm.panels
                if isinstance(panel, DrumEditPanel))


def test_drum_edit_shows_the_core_kit_even_when_the_part_is_sparse(app):
    panel = open_drum_panel(app)
    assert 36 in panel.rows()
    assert 46 in panel.rows()      # not in the demo part
    assert len(panel.rows()) >= 16


def test_drum_edit_click_adds_then_removes_a_hit(app):
    panel = open_drum_panel(app)
    part = panel.part
    cell = panel._cell(panel.rows().index(46), 2)

    panel.mouse_down(cell.center, app)
    added = [note for note in part.notes if note.pitch == 46]
    assert len(added) == 1
    assert added[0].tick == 2 * panel.step_ticks

    panel.mouse_down(cell.center, app)
    assert [note for note in part.notes if note.pitch == 46] == []


def test_drum_edit_opens_once(app):
    open_drum_panel(app)
    app.open_drum_edit()
    assert len([p for p in app.wm.panels if isinstance(p, DrumEditPanel)]) == 1


def test_drum_edit_keys_move_the_cursor_and_toggle(app):
    panel = open_drum_panel(app)
    start = panel.selected

    assert panel.key_down(press(pygame.K_RIGHT), app) is True
    assert panel.selected == (start[0], start[1] + 1)

    before = len(panel.part.notes)
    panel.key_down(press(pygame.K_SPACE), app)
    assert len(panel.part.notes) == before + 1


def test_mute_box_silences_a_track(app):
    app.draw()
    _, _, rows = app.arrange._layout()
    _, mute_box = app.arrange._row_boxes(1, rows)

    app.arrange.mouse_down(mute_box.center, app)
    assert app.song.tracks[1].mute is True

    # The demo bass is on channel 1, so nothing on that channel should play.
    messages = [message for _, message in app.song.events_absolute()]
    assert messages
    assert not any((message[0] & 0x0F) == 1 for message in messages)
