#include "app.h"

/* Four bars of something, so that playback does something. */
void demo_song(Song *song) {
    song_init(song, 480);
    const int ppqn = 480, bar = ppqn * 4;
    static const int chords[4][3] = {{60, 64, 67}, {57, 60, 64}, {53, 57, 60}, {55, 59, 62}};
    static const int roots[4] = {48, 45, 41, 43};
    static const int drum_notes[4] = {36, 42, 38, 42};

    Track *piano = song_add_track(song, "Piano", 0);
    Part *p = track_add_part(piano, 0, bar * 4, "Piano");
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 3; k++) part_add_note(p, (Note){i * bar, bar - 60, (uint8_t)chords[i][k], 80, 0});

    Track *bass = song_add_track(song, "Bass", 1);
    p = track_add_part(bass, 0, bar * 4, "Bass");
    for (int i = 0; i < 4; i++)
        for (int beat = 0; beat < 4; beat++)
            part_add_note(p, (Note){i * bar + beat * ppqn, ppqn / 2, (uint8_t)roots[i], 96, 1});

    Track *strings = song_add_track(song, "Strings", 2);
    p = track_add_part(strings, 0, bar * 4, "Strings");
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 3; k++) part_add_note(p, (Note){i * bar, bar - 1, (uint8_t)(chords[i][k] + 12), 60, 2});

    Track *drums = song_add_track(song, "Drums", 9);
    p = track_add_part(drums, 0, bar * 4, "Drums");
    for (int i = 0; i < 4; i++)
        for (int beat = 0; beat < 4; beat++)
            part_add_note(p, (Note){i * bar + beat * ppqn, 30, (uint8_t)drum_notes[beat], 100, 9});
}
