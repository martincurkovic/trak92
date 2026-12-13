"""General MIDI drum names, short enough to fit in a label column."""

NAMES = {
    35: "Kick 2",
    36: "Kick",
    37: "Rim",
    38: "Snare",
    39: "Clap",
    40: "E.Snare",
    41: "Low Tom",
    42: "Closed HH",
    43: "Floor Tom",
    44: "Pedal HH",
    45: "Low Tom 2",
    46: "Open HH",
    47: "Mid Tom",
    48: "Hi-Mid Tom",
    49: "Crash",
    50: "High Tom",
    51: "Ride",
    52: "China",
    53: "Ride Bell",
    54: "Tambourine",
    55: "Splash",
    56: "Cowbell",
    57: "Crash 2",
    58: "Vibra Slap",
    59: "Ride 2",
    60: "Hi Bongo",
    61: "Lo Bongo",
    62: "Mute Conga",
    63: "Open Conga",
    64: "Lo Conga",
    65: "Hi Timbale",
    66: "Lo Timbale",
    67: "Hi Agogo",
    68: "Lo Agogo",
    69: "Cabasa",
    70: "Maracas",
    71: "Whistle S",
    72: "Whistle L",
    73: "Guiro S",
    74: "Guiro L",
    75: "Claves",
    76: "Wood Hi",
    77: "Wood Lo",
    78: "Cuica Mute",
    79: "Cuica Open",
    80: "Tri Mute",
    81: "Tri Open",
}

# What an empty part shows: the core kit, kick through ride.
DEFAULT = tuple(range(36, 52))


def name_for(pitch: int) -> str:
    return NAMES.get(pitch, "Note %d" % pitch)
