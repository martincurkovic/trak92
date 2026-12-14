/* Menu bar and pull-down menus. They live at the top of the screen, outside any
 * window, as on the Mac. Hit rectangles are computed while drawing and used by
 * the next mouse event. */
#ifndef MENU_H
#define MENU_H

#include "gfx.h"

#define MENU_BAR_H 20
#define MENU_MAX_ITEMS 40
#define MENU_MAX 10

typedef struct {
    const char *label;
    const char *shortcut;
    int action;
    int separator, disabled, checked;
} MenuItem;

typedef struct {
    const char *title;
    MenuItem items[MENU_MAX_ITEMS];
    int n;
} Menu;

typedef struct {
    Menu menus[MENU_MAX];
    int n;
    int open;                           /* index of the open menu, or -1 */
    Rect title[MENU_MAX];
    Rect item_rect[MENU_MAX_ITEMS];
    int item_index[MENU_MAX_ITEMS];     /* into menus[open].items */
    int item_count;
    Rect drop;
} MenuBar;

void menubar_init(MenuBar *m);
Menu *menubar_add(MenuBar *m, const char *title);
/* The label and shortcut are not copied: pass strings that outlive the menu (literals, or static tables). */
void menu_add(Menu *menu, const char *label, const char *shortcut, int action);
void menu_add_separator(Menu *menu);
/* Set the check/disabled state of every item bound to `action`. */
void menubar_set_checked(MenuBar *m, int action, int checked);
void menubar_set_disabled(MenuBar *m, int action, int disabled);

void menubar_draw_bar(MenuBar *m, Fb *fb, int width);
void menubar_draw_drop(MenuBar *m, Fb *fb, int mouse_x, int mouse_y);

/* Returns 1 if the click belonged to the menus. *action is set (nonzero) when
 * an item was chosen. */
int  menubar_press(MenuBar *m, int x, int y, int *action);
/* While a menu is open, sliding across the bar switches menus. */
void menubar_motion(MenuBar *m, int x, int y);

#endif
