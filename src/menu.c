#include "menu.h"

#include <string.h>
#include <time.h>

#define ITEM_H 16
#define SEP_H 7

void menubar_init(MenuBar *m) {
    memset(m, 0, sizeof *m);
    m->open = -1;
    m->anchor_y = -1;
}

Menu *menubar_add(MenuBar *m, const char *title) {
    if (m->n >= MENU_MAX) return NULL;
    Menu *menu = &m->menus[m->n++];
    menu->title = title;
    return menu;
}

void menu_add(Menu *menu, const char *label, const char *shortcut, int action) {
    if (!menu || menu->n >= MENU_MAX_ITEMS) return;
    menu->items[menu->n++] = (MenuItem){label, shortcut, action, 0, 0, 0};
}

void menu_add_separator(Menu *menu) {
    if (!menu || menu->n >= MENU_MAX_ITEMS) return;
    menu->items[menu->n++] = (MenuItem){"", "", 0, 1, 0, 0};
}

void menubar_set_checked(MenuBar *m, int action, int checked) {
    for (int i = 0; i < m->n; i++)
        for (int j = 0; j < m->menus[i].n; j++)
            if (m->menus[i].items[j].action == action) m->menus[i].items[j].checked = checked;
}

void menubar_set_disabled(MenuBar *m, int action, int disabled) {
    for (int i = 0; i < m->n; i++)
        for (int j = 0; j < m->menus[i].n; j++)
            if (m->menus[i].items[j].action == action) m->menus[i].items[j].disabled = disabled;
}

static void application_icon(Fb *fb, int x, int y) {
    fb_diamond(fb, x, y, 6, 0, BLACK);
    fb_diamond(fb, x, y, 3, 0, BLACK);
}

void menubar_draw_bar(MenuBar *m, Fb *fb, int width) {
    fb_fill(fb, rect_make(0, 0, width, MENU_BAR_H), WHITE);
    fb_hline(fb, 0, MENU_BAR_H - 1, width, BLACK);
    int has_apple = 0;
    for (int i = 0; i < m->n; i++) if (m->menus[i].title[0] == 0) has_apple = 1;
    if (!has_apple) fb_diamond(fb, 7, MENU_BAR_H / 2 - 1, 3, 1, BLACK);

    int text_y = (MENU_BAR_H - FONT_CAP) / 2 - 1;

    /* The clock sits at the right end of the bar, then the application menu. */
    char clock[16];
    time_t now = time(NULL);
    strftime(clock, sizeof clock, "%I:%M %p", localtime(&now));
    const char *shown = clock[0] == '0' ? clock + 1 : clock;
    application_icon(fb, width - 14, MENU_BAR_H / 2 - 1);
    int clock_x = width - text_width(shown, 1) - 30;

    int x = 16;
    for (int i = 0; i < m->n; i++) {
        if (m->menus[i].hidden) { m->title[i] = rect_make(0, 0, 0, 0); continue; }
        if (m->menus[i].title[0] == 0) {                       /* the diamond menu, at the far left whichever place it has in the list */
            Rect r = rect_make(0, 1, 16, MENU_BAR_H - 3);
            m->title[i] = r;
            if (m->open == i) { fb_fill(fb, r, BLACK); fb_diamond(fb, 7, MENU_BAR_H / 2 - 1, 3, 1, WHITE); }
            else fb_diamond(fb, 7, MENU_BAR_H / 2 - 1, 3, 1, BLACK);
            continue;
        }
        int w = text_width(m->menus[i].title, 1) + 18;
        Rect r = rect_make(x, 1, w, MENU_BAR_H - 3);
        m->title[i] = r;
        if (m->open == i) {
            fb_fill(fb, r, BLACK);
            fb_text(fb, x + 9, text_y, m->menus[i].title, WHITE, 1);
        } else {
            fb_text(fb, x + 9, text_y, m->menus[i].title, BLACK, 1);
        }
        x += w;
    }
    if (clock_x > x + 8) fb_text(fb, clock_x, text_y, shown, BLACK, 1);     /* no room in a narrow window: no clock */
}

static void draw_check(Fb *fb, int x, int y, uint32_t c) {
    fb_line(fb, x, y - 2, x + 3, y + 1, c);
    fb_line(fb, x + 3, y + 1, x + 8, y - 5, c);
}

void menubar_draw_drop(MenuBar *m, Fb *fb, int mouse_x, int mouse_y) {
    m->item_count = 0;
    if (m->open < 0 || m->open >= m->n) return;
    Menu *menu = &m->menus[m->open];

    int widest = 120, height = 2, has_checks = 0;
    for (int i = 0; i < menu->n; i++) {
        MenuItem *it = &menu->items[i];
        if (it->separator) { height += SEP_H; continue; }
        height += ITEM_H;
        int w = text_width(it->label, 1) + text_width(it->shortcut, 1) + 52;
        if (w > widest) widest = w;
        if (it->checked) has_checks = 1;
    }
    Rect box = rect_make(m->title[m->open].x, MENU_BAR_H, widest, height);
    if (m->anchor_y >= 0 && m->anchor_menu == m->open) { box.x = m->anchor_x; box.y = m->anchor_y; }
    if (box.y + box.h + 1 > fb->h) box.y = fb->h - box.h - 1;          /* a pop-up near the bottom slides up rather than run off */
    if (box.y < MENU_BAR_H) box.y = MENU_BAR_H;
    if (box.x + box.w + 1 > fb->w) box.x = fb->w - box.w - 1;        /* a menu near the right edge slides left rather than run off */
    if (box.x < 0) box.x = 0;
    m->drop = box;

    fb_fill(fb, rect_make(box.x + 1, box.y + 1, box.w, box.h), BLACK);   /* drop shadow */
    fb_fill(fb, box, WHITE);
    fb_frame(fb, box, BLACK);

    int y = box.y + 1;
    for (int i = 0; i < menu->n; i++) {
        MenuItem *it = &menu->items[i];
        if (it->separator) {
            fb_hline(fb, box.x + 2, y + 3, box.w - 4, BLACK);
            y += SEP_H;
            continue;
        }
        Rect row = rect_make(box.x + 1, y, box.w - 2, ITEM_H);
        int hover = !it->disabled && rect_contains(row, mouse_x, mouse_y);
        if (hover) fb_fill(fb, row, BLACK);
        uint32_t ink = hover ? WHITE : BLACK;
        if (it->checked) draw_check(fb, row.x + 8, row.y + 8, ink);
        int tx = row.x + (has_checks ? 26 : 10);
        int ty = row.y + 3;                                     /* the capitals centred in the row */
        if (it->disabled) fb_text_dim(fb, tx, ty, it->label, ink);   /* the font is heavy: plain black against the grey */
        else fb_text(fb, tx, ty, it->label, ink, 1);
        if (it->shortcut[0]) {
            int sx = rect_right(row) - text_width(it->shortcut, 1) - 10;
            if (it->disabled) fb_text_dim(fb, sx, ty, it->shortcut, ink);
            else fb_text(fb, sx, ty, it->shortcut, ink, 1);
        }
        m->item_rect[m->item_count] = row;
        m->item_index[m->item_count] = i;
        m->item_count++;
        y += ITEM_H;
    }
}

int menubar_press(MenuBar *m, int x, int y, int *action) {
    *action = 0;
    if (y < MENU_BAR_H) {
        for (int i = 0; i < m->n; i++)
            if (rect_contains(m->title[i], x, y)) {
                m->open = (m->open == i && m->anchor_y < 0) ? -1 : i;
                m->anchor_y = -1;
                return 1;
            }
        if (m->open >= 0) { m->open = -1; return 1; }
        return 0;
    }
    if (m->open < 0) return 0;

    for (int i = 0; i < m->item_count; i++)
        if (rect_contains(m->item_rect[i], x, y)) {
            MenuItem *it = &m->menus[m->open].items[m->item_index[i]];
            if (it->disabled) return 1;     /* clicking a dimmed item does nothing */
            *action = it->action;
            m->open = -1;
            return 1;
        }
    if (!rect_contains(m->drop, x, y)) m->open = -1;   /* click away closes, and is consumed */
    return 1;
}

void menubar_motion(MenuBar *m, int x, int y) {
    if (m->open < 0 || y >= MENU_BAR_H) return;
    for (int i = 0; i < m->n; i++)
        if (rect_contains(m->title[i], x, y) && !m->menus[i].hidden) { m->open = i; m->anchor_y = -1; }
}

int menubar_find(const MenuBar *m, const char *title) {
    for (int i = 0; i < m->n; i++) if (strcmp(m->menus[i].title, title) == 0) return i;
    return -1;
}

void menubar_popup(MenuBar *m, int index, int x, int y) {
    if (index < 0 || index >= m->n) return;
    m->open = index;
    m->anchor_menu = index;
    m->anchor_x = x;
    m->anchor_y = y;
}
