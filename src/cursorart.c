#include "cursorart.h"

#include <string.h>

/* '#' is black. The white outline round it is added when the bits are made, so the shapes are drawn as plain strokes. */
static const char *const TRIM[CURSOR_SIZE] = {          /* a bar with an arrow either side: drag the end of the part */
    "................",
    "................",
    "................",
    ".......##.......",
    ".......##.......",
    "....#..##..#....",
    "...##..##..##...",
    "..############..",
    "..############..",
    "...##..##..##...",
    "....#..##..#....",
    ".......##.......",
    ".......##.......",
    "................",
    "................",
    "................",
};

static const char *const LOOP[CURSOR_SIZE] = {          /* a circular arrow: drag to repeat the part */
    "................",
    "................",
    "...........#....",
    "......##..###...",
    "....####.#####..",
    "...##......##...",
    "...#.......#....",
    "..##.......#....",
    "..##.......##...",
    "..##.......##...",
    "...#.......#....",
    "...##.....##....",
    "....#######.....",
    "......###.......",
    "................",
    "................",
};

static const char *const VSIZE[CURSOR_SIZE] = {         /* a bar with an arrow above and below: drag an edge up or down */
    "................",
    "................",
    ".......##.......",
    "......####......",
    ".....######.....",
    ".......##.......",
    "................",
    "..############..",
    "..############..",
    "................",
    ".......##.......",
    ".....######.....",
    "......####......",
    ".......##.......",
    "................",
    "................",
};

static const char *const PENCIL[CURSOR_SIZE] = {        /* the pencil tool: a slanted pencil, its tip at the lower left */
    "................",
    "................",
    "...........##...",
    "..........###...",
    ".........###....",
    "........###.....",
    ".......###......",
    "......###.......",
    ".....###........",
    "....###.........",
    "...###..........",
    "..####..........",
    "..###...........",
    "..#.............",
    "................",
    "................",
};

static const char *const ERASER[CURSOR_SIZE] = {        /* the eraser tool: a rubber */
    "................",
    "................",
    "................",
    "................",
    "....########....",
    "...#........#...",
    "...#.######.#...",
    "...#.#....#.#...",
    "...#.#....#.#...",
    "...#.######.#...",
    "...#........#...",
    "....########....",
    "................",
    "................",
    "................",
    "................",
};

static const char *const SCISSORS[CURSOR_SIZE] = {      /* the scissors tool: two blades crossed */
    "................",
    "................",
    "..##........##..",
    "...##......##...",
    "....##....##....",
    ".....##..##.....",
    "......####......",
    ".......##.......",
    "......####......",
    ".....##..##.....",
    "....##....##....",
    "...##......##...",
    "..##........##..",
    "..#..........#..",
    "................",
    "................",
};

static const char *const FADE[CURSOR_SIZE] = {          /* the fade tool: a ramp */
    "................",
    "................",
    "................",
    "............#...",
    "...........##...",
    "..........###...",
    ".........####...",
    "........#####...",
    ".......######...",
    "......#######...",
    ".....########...",
    "....#########...",
    "...##########...",
    "..###########...",
    "................",
    "................",
};

static int black(const char *const *art, int x, int y) {
    return x >= 0 && y >= 0 && x < CURSOR_SIZE && y < CURSOR_SIZE && art[y][x] == '#';
}

int cursor_art(int kind, uint8_t data[CURSOR_BYTES], uint8_t mask[CURSOR_BYTES], int *hot_x, int *hot_y) {
    const char *const *art = kind == CURSOR_ART_TRIM ? TRIM : kind == CURSOR_ART_LOOP ? LOOP : kind == CURSOR_ART_VSIZE ? VSIZE :
                             kind == CURSOR_ART_PENCIL ? PENCIL : kind == CURSOR_ART_ERASER ? ERASER : kind == CURSOR_ART_SCISSORS ? SCISSORS : kind == CURSOR_ART_FADE ? FADE : NULL;
    if (!art) return 0;
    memset(data, 0, CURSOR_BYTES);
    memset(mask, 0, CURSOR_BYTES);
    for (int y = 0; y < CURSOR_SIZE; y++)
        for (int x = 0; x < CURSOR_SIZE; x++) {
            int ink = black(art, x, y), outline = 0;
            for (int dy = -1; dy <= 1 && !ink && !outline; dy++)
                for (int dx = -1; dx <= 1; dx++) if (black(art, x + dx, y + dy)) { outline = 1; break; }
            if (!ink && !outline) continue;
            int at = y * (CURSOR_SIZE / 8) + x / 8, bit = 0x80 >> (x % 8);
            mask[at] |= (uint8_t)bit;                           /* opaque... */
            if (ink) data[at] |= (uint8_t)bit;                  /* ...and black, or else white */
        }
    *hot_x = kind == CURSOR_ART_PENCIL ? 2 : kind == CURSOR_ART_FADE ? 8 : 7;
    *hot_y = kind == CURSOR_ART_LOOP ? 8 : kind == CURSOR_ART_PENCIL ? 13 : kind == CURSOR_ART_FADE ? 9 : 7;
    return 1;
}
