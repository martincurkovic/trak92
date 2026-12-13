from seqcore import drums


def test_known_pitches_have_short_names():
    assert drums.name_for(36) == "Kick"
    assert drums.name_for(38) == "Snare"
    assert drums.name_for(42) == "Closed HH"
    assert drums.name_for(51) == "Ride"


def test_unknown_pitches_fall_back_to_the_number():
    assert drums.name_for(12) == "Note 12"
    assert drums.name_for(120) == "Note 120"


def test_default_kit_is_kick_through_ride():
    assert drums.DEFAULT[0] == 36
    assert drums.DEFAULT[-1] == 51
    assert len(drums.DEFAULT) == 16
