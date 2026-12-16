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

static const char *const PENCIL[CURSOR_SIZE] = {    /* the pencil tool: a pencil, its tip at the lower left */
    "................",
    "................",
    "...........#....",
    "..........#.#...",
    ".........#...#..",
    "........#...#...",
    ".......#...#....",
    "......#...#.....",
    ".....#...#......",
    "....#...#.......",
    "...#.#.#........",
    "...#..#.........",
    "..#.##..........",
    "..##............",
    "................",
    "................",
};

static const char *const ERASER[CURSOR_SIZE] = {    /* the eraser tool: a tilted rubber */
    "................",
    "................",
    "........#.......",
    ".......#.#......",
    "......#...#.....",
    ".....#.....#....",
    "....#.#.....#...",
    "...#...#.....#..",
    "....#...#...#...",
    ".....#...#.#....",
    "......#...#.....",
    ".......#.#......",
    "........#.......",
    "................",
    "................",
    "................",
};

static const char *const SCISSORS[CURSOR_SIZE] = {  /* the scissors tool: blades crossed, a handle each */
    "................",
    "................",
    "....#......#....",
    ".....#....#.....",
    "......#..#......",
    ".......##.......",
    ".......##.......",
    "......#..#......",
    ".....#....#.....",
    "....###..###....",
    "...##.####.##...",
    "...#...##...#...",
    "...##.####.##...",
    "....###..###....",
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

static const char *const POINTER[CURSOR_SIZE] = {   /* the pointer tool: the arrow (the system draws it over the tracks; this is its picture in the palette) */
    "#...............",
    "##..............",
    "###.............",
    "####............",
    "#####...........",
    "######..........",
    "#######.........",
    "########........",
    "#########.......",
    "######..........",
    "##.###..........",
    "#...###.........",
    ".....###........",
    "......###.......",
    ".......###......",
    "................",
};

static const char *const GLUE[CURSOR_SIZE] = {      /* the glue tool: two parts joined */
    "................",
    "................",
    "................",
    "................",
    "..####....####..",
    "..#..#.#..#..#..",
    "..#..#..#.#..#..",
    "..#..######..#..",
    "..#..######..#..",
    "..#..#..#.#..#..",
    "..#..#.#..#..#..",
    "..####....####..",
    "................",
    "................",
    "................",
    "................",
};

static const char *const MUTE[CURSOR_SIZE] = {      /* the mute tool: an M */
    "................",
    "................",
    "................",
    "..############..",
    "..#..........#..",
    "..#.#......#.#..",
    "..#.##....##.#..",
    "..#.#.#..#.#.#..",
    "..#.#..##..#.#..",
    "..#.#......#.#..",
    "..#.#......#.#..",
    "..#..........#..",
    "..############..",
    "................",
    "................",
    "................",
};

static const char *const ZOOM[CURSOR_SIZE] = {      /* the zoom tool: a magnifier */
    "................",
    "................",
    "....#####.......",
    "...#######......",
    "..###...###.....",
    "..##.....##.....",
    "..##.....##.....",
    "..##.....##.....",
    "..###...###.....",
    "...########.....",
    "....#####.##....",
    "...........##...",
    "............##..",
    ".............#..",
    "................",
    "................",
};

static const char *const BRUSH[CURSOR_SIZE] = {          /* the brush tool: a paintbrush, its bristles at the lower left */
    "................",
    "................",
    "............#...",
    "...........#.#..",
    "..........#.#...",
    ".........#.#....",
    "......#.#.#.....",
    ".......#.#......",
    ".....##.#.......",
    "....####.#......",
    "...#####........",
    "...####.........",
    "....##..........",
    "...##...........",
    "................",
    "................",
};

static int black(const char *const *art, int x, int y) {
    return x >= 0 && y >= 0 && x < CURSOR_SIZE && y < CURSOR_SIZE && art[y][x] == '#';
}

int cursor_art(int kind, uint8_t data[CURSOR_BYTES], uint8_t mask[CURSOR_BYTES], int *hot_x, int *hot_y) {
    const char *const *art = kind == CURSOR_ART_TRIM ? TRIM : kind == CURSOR_ART_LOOP ? LOOP : kind == CURSOR_ART_VSIZE ? VSIZE :
                             kind == CURSOR_ART_PENCIL ? PENCIL : kind == CURSOR_ART_ERASER ? ERASER : kind == CURSOR_ART_SCISSORS ? SCISSORS : kind == CURSOR_ART_FADE ? FADE :
                             kind == CURSOR_ART_GLUE ? GLUE : kind == CURSOR_ART_MUTE ? MUTE : kind == CURSOR_ART_ZOOM ? ZOOM : kind == CURSOR_ART_POINTER ? POINTER : kind == CURSOR_ART_BRUSH ? BRUSH : NULL;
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
    static const struct { int kind, x, y; } HOT[] = {{CURSOR_ART_PENCIL, 2, 13}, {CURSOR_ART_FADE, 8, 9}, {CURSOR_ART_LOOP, 7, 8}, {CURSOR_ART_SCISSORS, 8, 6}, {CURSOR_ART_ZOOM, 6, 6}, {CURSOR_ART_BRUSH, 3, 13}, {CURSOR_ART_POINTER, 0, 0}};
    *hot_x = *hot_y = 7;                                        /* the middle, but for these */
    for (size_t i = 0; i < sizeof HOT / sizeof *HOT; i++) if (HOT[i].kind == kind) { *hot_x = HOT[i].x; *hot_y = HOT[i].y; }
    return 1;
}
