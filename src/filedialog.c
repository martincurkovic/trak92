/* The Open / Save As dialog: a folder listing in the System 7 manner, drawn with
 * the same chrome as everything else, so it needs no toolkit.
 *
 * Shows folders and song files (.mtk, and MIDI files to open or export). Click selects, double-click (or Return) opens;
 * Cmd+Up goes to the enclosing folder, Cmd+Down enters the selected one. In Open
 * mode typing a letter jumps to the next entry starting with it; in Save mode
 * typing edits the name. It only reports an answer: the app reads it with
 * filedialog_result and does the actual loading or saving. */
#include <ctype.h>
#include <dirent.h>
#ifdef _WIN32
#define DT_UNKNOWN 0                                  /* (Windows' dirent has no type: every entry is asked of stat) */
#define DT_DIR 4
#define DT_LNK 10
#define DT_REG 8
#define ENTRY_TYPE(de) DT_UNKNOWN
#else
#define ENTRY_TYPE(de) ((de)->d_type)
#endif
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "app.h"                 /* MOD_CMD, MOD_SHIFT */
#include "chrome.h"
#include "core/scheduler.h"      /* clock_now, for double-click timing */
#include "dialogs.h"
#include "menu.h"

#define WIDTH 420
#define HEIGHT 330
#define ROW_H 14
#define BAR_W 15
#define BUTTON_W 80
#define BUTTON_H 22
#define DOUBLE_CLICK_S 0.4
#define MAX_ENTRIES 20000
#define NAME_MAX_CHARS 63

typedef struct { char name[256]; int is_dir; } Entry;

typedef struct {
    int mode;
    char dir[1024];
    Entry *entries;
    int n, cap;
    int selected, first;
    char name[NAME_MAX_CHARS + 1];     /* the file name being typed (Save) */
    int fresh;                         /* it is as offered (shown highlighted): the first key replaces it all */
    int result;                        /* 0 open, 1 chosen, -1 cancelled */
    char path[1100];
    int pressed;                       /* 1 Cancel, 2 the OK button; 0 none */
    int inside;
    double last_click;
    int last_row;
    int unreadable;                    /* the folder could not be listed */
} FileDialog;

enum { BTN_NONE = 0, BTN_CANCEL, BTN_OK };

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

/* -- names ----------------------------------------------------------------- */

int filedialog_is_midi_name(const char *name) {
    const char *dot = strrchr(name, '.');
    return dot && (strcasecmp(dot, ".mid") == 0 || strcasecmp(dot, ".midi") == 0);
}

int filedialog_is_wav_name(const char *name) {
    const char *dot = strrchr(name, '.');
    return dot && (strcasecmp(dot, ".wav") == 0 || strcasecmp(dot, ".wave") == 0);
}

int filedialog_is_song_name(const char *name) {
    const char *dot = strrchr(name, '.');
    return dot && strcasecmp(dot, ".mtk") == 0;
}

/* What each kind of dialog lists, and what it adds to a typed name that lacks the extension. */
static int is_save(const FileDialog *f) { return f->mode == FILE_SAVE || f->mode == FILE_EXPORT || f->mode == FILE_EXPORT_WAV; }
static int listed(const FileDialog *f, const char *name) {
    if (f->mode == FILE_SAVE) return filedialog_is_song_name(name);
    if (f->mode == FILE_EXPORT) return filedialog_is_midi_name(name);
    if (f->mode == FILE_AUDIO || f->mode == FILE_EXPORT_WAV) return filedialog_is_wav_name(name);
    return filedialog_is_song_name(name) || filedialog_is_midi_name(name);
}

void filedialog_join(char *out, size_t size, const char *dir, const char *name) {
    size_t n = strlen(dir);
    snprintf(out, size, "%s%s%s", dir, (n && dir[n - 1] == '/') ? "" : "/", name);
}

static void parent_of(char *dir) {
    char *slash = strrchr(dir, '/');
    if (!slash || slash == dir) strcpy(dir, "/");
    else *slash = 0;
#ifdef _WIN32
    if (dir[0] && dir[1] == ':' && dir[2] == 0) { dir[2] = '/'; dir[3] = 0; }          /* "C:" alone means the folder current on that drive: the drive's root is "C:/" */
#endif
}

/* -- the listing ----------------------------------------------------------- */

static int compare(const void *pa, const void *pb) {
    const Entry *a = pa, *b = pb;
    if (strcmp(a->name, "..") == 0) return -1;            /* ".." always first */
    if (strcmp(b->name, "..") == 0) return 1;
    if (a->is_dir != b->is_dir) return b->is_dir - a->is_dir;
    int c = strcasecmp(a->name, b->name);
    return c ? c : strcmp(a->name, b->name);
}

static int add_entry(FileDialog *f, const char *name, int is_dir) {
    if (f->n >= MAX_ENTRIES) return 0;
    if (f->n == f->cap) {
        int cap = f->cap ? f->cap * 2 : 64;
        Entry *p = realloc(f->entries, (size_t)cap * sizeof *p);
        if (!p) return 0;
        f->entries = p;
        f->cap = cap;
    }
    Entry *e = &f->entries[f->n++];
    snprintf(e->name, sizeof e->name, "%s", name);
    e->is_dir = is_dir;
    return 1;
}

/* Lists `dir` into the dialog. 0 (and the old listing kept) if it cannot be read. */
static int list_dir(FileDialog *f, const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    f->n = 0;
    if (strcmp(dir, "/") != 0) add_entry(f, "..", 1);
    struct dirent *de;
    while ((de = readdir(d))) {
        if (de->d_name[0] == '.') continue;                /* hidden files, ".", ".." */
        int is_dir = ENTRY_TYPE(de) == DT_DIR;
        if (ENTRY_TYPE(de) == DT_LNK || ENTRY_TYPE(de) == DT_UNKNOWN) {   /* a link may point at a folder */
            char full[1400];
            struct stat st;
            filedialog_join(full, sizeof full, dir, de->d_name);
            if (stat(full, &st) != 0) continue;
            is_dir = S_ISDIR(st.st_mode);
            if (!is_dir && !S_ISREG(st.st_mode)) continue;
        } else if (!is_dir && ENTRY_TYPE(de) != DT_REG) continue;
        if (!is_dir && !listed(f, de->d_name)) continue;
        if (!add_entry(f, de->d_name, is_dir)) break;
    }
    closedir(d);
    qsort(f->entries, (size_t)f->n, sizeof *f->entries, compare);
    snprintf(f->dir, sizeof f->dir, "%s", dir);
    size_t len = strlen(f->dir);
    while (len > 1 && f->dir[len - 1] == '/' && !(len == 3 && f->dir[1] == ':')) f->dir[--len] = 0;      /* "/a/b/" is "/a/b" */
    f->selected = -1;
    f->first = 0;
    return 1;
}

static void ensure_visible(FileDialog *f, int rows) {
    if (f->selected < 0) return;
    if (f->selected < f->first) f->first = f->selected;
    if (f->selected >= f->first + rows) f->first = f->selected - rows + 1;
}

static void clamp_first(FileDialog *f, int rows) {
    f->first = imax(0, imin(f->first, f->n - rows));
}

static void change_dir(FileDialog *f, const char *dir, const char *came_from, int rows) {
    if (!list_dir(f, dir)) { f->unreadable = 1; return; }
    f->unreadable = 0;
    if (came_from)
        for (int i = 0; i < f->n; i++)
            if (strcmp(f->entries[i].name, came_from) == 0) { f->selected = i; break; }
    ensure_visible(f, rows);
}

/* -- layout ---------------------------------------------------------------- */

static char g_alias_real[512], g_alias_shown[128];
void filedialog_alias(const char *real, const char *shown) {
    snprintf(g_alias_real, sizeof g_alias_real, "%s", real ? real : "");
    snprintf(g_alias_shown, sizeof g_alias_shown, "%s", shown ? shown : "");
}

typedef struct { Rect path, list, bar, name, cancel, ok; int rows; } Layout;

static Layout layout(const FileDialog *f, int w, int h) {
    Layout l;
    l.path = rect_make(8, 8, w - 16, 18);
    l.ok = rect_make(w - 12 - BUTTON_W, h - 12 - BUTTON_H, BUTTON_W, BUTTON_H);
    l.cancel = rect_make(l.ok.x - 20 - BUTTON_W, l.ok.y, BUTTON_W, BUTTON_H);
    l.name = rect_make(60, l.ok.y - 10 - 18, w - 8 - 60, 18);
    int bottom = (is_save(f) ? l.name.y : l.ok.y) - 12;
    l.list = rect_make(8, 34, w - 16, bottom - 34);
    l.bar = rect_make(rect_right(l.list) - BAR_W, l.list.y, BAR_W, l.list.h);
    l.rows = imax(1, (l.list.h - 2) / ROW_H);
    return l;
}

static int ok_enabled(const FileDialog *f) {
    return is_save(f) ? f->name[0] != 0 : f->selected >= 0;
}

/* -- answers ---------------------------------------------------------------- */

static void finish_save(FileDialog *f) {
    char name[NAME_MAX_CHARS + 8];
    snprintf(name, sizeof name, "%s", f->name);
    if (f->mode == FILE_EXPORT_WAV ? !filedialog_is_wav_name(name) : f->mode == FILE_EXPORT ? !filedialog_is_midi_name(name) : !filedialog_is_song_name(name))
        strcat(name, f->mode == FILE_EXPORT_WAV ? ".wav" : f->mode == FILE_EXPORT ? ".mid" : ".mtk");
    filedialog_join(f->path, sizeof f->path, f->dir, name);
    f->result = 1;
}

static void open_entry(FileDialog *f, int index, int rows) {
    if (index < 0 || index >= f->n) return;
    const Entry *e = &f->entries[index];
    if (e->is_dir) {
        char dir[1024], from[256] = "";
        snprintf(dir, sizeof dir, "%s", f->dir);
        if (strcmp(e->name, "..") == 0) {
            const char *slash = strrchr(dir, '/');
            if (slash) snprintf(from, sizeof from, "%s", slash + 1);
            parent_of(dir);
        } else {
            char child[256];
            snprintf(child, sizeof child, "%s", e->name);   /* the entry array is about to be rebuilt */
            filedialog_join(dir, sizeof dir, f->dir, child);
        }
        change_dir(f, dir, from[0] ? from : NULL, rows);
        return;
    }
    if (is_save(f)) {
        snprintf(f->name, sizeof f->name, "%s", e->name);
        finish_save(f);
    } else {
        filedialog_join(f->path, sizeof f->path, f->dir, e->name);
        f->result = 1;
    }
}

/* Return, or the OK button. */
static void accept(FileDialog *f, int rows) {
    if (!ok_enabled(f)) return;
    if (is_save(f)) finish_save(f);
    else open_entry(f, f->selected, rows);
}

static void select_entry(FileDialog *f, int index, int rows) {
    if (f->n == 0) return;
    f->selected = imax(0, imin(f->n - 1, index));
    ensure_visible(f, rows);
    const Entry *e = &f->entries[f->selected];
    if (is_save(f) && !e->is_dir) { snprintf(f->name, sizeof f->name, "%s", e->name); f->fresh = 1; }
}

/* -- drawing --------------------------------------------------------------- */

static void folder_icon(Pen *pen, int x, int y, uint32_t ink) {
    pen_frame(pen, rect_make(x, y + 2, 11, 8), ink);
    pen_hline(pen, x, y + 1, 5, ink);
    pen_hline(pen, x, y, 4, ink);
}

/* Fit `s` in `max_px` by cutting the end (names) or the start (paths), with "..." where it was cut. */
static void fit_text(char *out, size_t size, const char *s, int max_px, int cut_start) {
    if (text_width(s, 1) <= max_px) { snprintf(out, size, "%s", s); return; }
    int len = (int)strlen(s);
    char tmp[1200];
    if (len > (int)sizeof tmp - 8) len = (int)sizeof tmp - 8;
    for (int keep = len - 1; keep > 0; keep--) {              /* the most characters that still fit */
        if (cut_start) snprintf(tmp, sizeof tmp, "...%s", s + strlen(s) - keep);
        else snprintf(tmp, sizeof tmp, "%.*s...", keep, s);
        if (text_width(tmp, 1) <= max_px) { snprintf(out, size, "%s", tmp); return; }
    }
    snprintf(out, size, "...");
}

static void draw(Panel *p, void *app, Pen *pen, Rect content) {
    (void)app;
    FileDialog *f = p->data;
    Layout l = layout(f, content.w, content.h);
    pen_fill(pen, 0, 0, content.w, content.h, FACE);

    char shown[1100];
    pen_fillr(pen, l.path, WHITE);
    pen_frame(pen, l.path, BLACK);
    folder_icon(pen, l.path.x + 6, l.path.y + 4, BLACK);
    char as_shown[1100];
    size_t alias_len = strlen(g_alias_real);
    if (alias_len && strncmp(f->dir, g_alias_real, alias_len) == 0 && (f->dir[alias_len] == '/' || f->dir[alias_len] == 0)) snprintf(as_shown, sizeof as_shown, "%s%s", g_alias_shown, f->dir + alias_len);
    else snprintf(as_shown, sizeof as_shown, "%s", f->dir);
    fit_text(shown, sizeof shown, as_shown, l.path.w - 30, 1);
    pen_text(pen, l.path.x + 24, l.path.y + 6, shown, BLACK, 1);

    pen_fillr(pen, l.list, WHITE);
    pen_frame(pen, l.list, BLACK);
    clamp_first(f, l.rows);
    int text_w = l.list.w - BAR_W - 30;
    for (int off = 0; off < l.rows; off++) {
        int index = f->first + off;
        if (index >= f->n) break;
        const Entry *e = &f->entries[index];
        int y = l.list.y + 1 + off * ROW_H;
        int chosen = index == f->selected;
        uint32_t ink = chosen ? WHITE : BLACK;
        if (chosen) pen_fill(pen, l.list.x + 1, y, l.list.w - BAR_W - 2, ROW_H, BLACK);
        if (e->is_dir) folder_icon(pen, l.list.x + 6, y + 2, ink);
        fit_text(shown, sizeof shown, e->name, text_w, 0);
        pen_text(pen, l.list.x + 24, y + 3, shown, ink, 1);
    }
    if (f->n == 0 || (f->n == 1 && strcmp(f->entries[0].name, "..") == 0))
        pen_text(pen, l.list.x + 24, l.list.y + 20 + ROW_H, f->unreadable ? "(cannot read this folder)"
                                                                         : f->mode == FILE_EXPORT ? "(no MIDI files here)" : f->mode == FILE_AUDIO || f->mode == FILE_EXPORT_WAV ? "(no WAV files here)" : f->mode == FILE_AUDIO ? "(no WAV files here)" : f->mode == FILE_SAVE ? "(no songs here)" : "(no songs or MIDI files here)", BLACK, 1);
    chrome_vscrollbar(pen->fb, rect_make(pen->ox + l.bar.x, pen->oy + l.bar.y, l.bar.w, l.bar.h),
                      chrome_scroll_fraction(f->first, f->n, l.rows), f->n ? (double)l.rows / f->n : 1.0);

    if (is_save(f)) {
        pen_text(pen, 8, l.name.y + 6, f->mode == FILE_EXPORT || f->mode == FILE_EXPORT_WAV ? "Export as:" : "Save as:", BLACK, 1);
        pen_fillr(pen, l.name, WHITE);
        pen_frame(pen, l.name, BLACK);
        char typed[NAME_MAX_CHARS + 2];
        int highlighted = f->fresh && f->name[0];
        snprintf(typed, sizeof typed, "%s%s", f->name, highlighted ? "" : "_");
        if (highlighted) pen_fill(pen, l.name.x + 4, l.name.y + 3, text_width(f->name, 1) + 4, l.name.h - 6, BLACK);
        pen_text(pen, l.name.x + 6, l.name.y + 6, typed, highlighted ? WHITE : BLACK, 1);
    }

    Rect cancel = l.cancel, ok = l.ok;
    cancel.x += pen->ox; cancel.y += pen->oy;
    ok.x += pen->ox; ok.y += pen->oy;
    chrome_button(pen->fb, cancel, "Cancel", 0, f->pressed == BTN_CANCEL && f->inside, 0);
    int enabled = ok_enabled(f);
    chrome_button(pen->fb, ok, f->mode == FILE_EXPORT || f->mode == FILE_EXPORT_WAV ? "Export" : f->mode == FILE_SAVE ? "Save" : f->mode == FILE_AUDIO ? "Import" : "Open", 1,
                  f->pressed == BTN_OK && f->inside && enabled, !enabled);
}

/* -- input ----------------------------------------------------------------- */

static int button_at(const FileDialog *f, const Panel *p, int x, int y) {
    Rect c = chrome_content(p->rect);
    Layout l = layout(f, c.w, c.h);
    if (rect_contains(l.cancel, x, y)) return BTN_CANCEL;
    if (rect_contains(l.ok, x, y)) return BTN_OK;
    return BTN_NONE;
}

static int rows_of(const FileDialog *f, const Panel *p) {
    Rect c = chrome_content(p->rect);
    return layout(f, c.w, c.h).rows;
}

static void scroll_by(FileDialog *f, int rows, int delta) {
    f->first += delta;
    clamp_first(f, rows);
}

static int mouse_down(Panel *p, void *app, int x, int y) {
    (void)app;
    FileDialog *f = p->data;
    Rect c = chrome_content(p->rect);
    Layout l = layout(f, c.w, c.h);

    int b = button_at(f, p, x, y);
    if (b != BTN_NONE) {
        if (b == BTN_OK && !ok_enabled(f)) return 1;
        f->pressed = b;
        f->inside = 1;
        return 1;
    }
    if (rect_contains(l.bar, x, y)) {
        double visible = f->n ? (double)l.rows / f->n : 1.0;
        ScrollGeom g = chrome_vscroll_geom(l.bar, chrome_scroll_fraction(f->first, f->n, l.rows), visible);
        switch (chrome_scroll_hit(g, l.bar, 1, x, y)) {
        case SB_BACK: scroll_by(f, l.rows, -1); break;
        case SB_FORWARD: scroll_by(f, l.rows, 1); break;
        case SB_PAGE_BACK: scroll_by(f, l.rows, -l.rows); break;
        case SB_PAGE_FORWARD: scroll_by(f, l.rows, l.rows); break;
        default: break;
        }
        return 1;
    }
    if (rect_contains(l.list, x, y) && x < l.bar.x) {
        int index = f->first + (y - l.list.y - 1) / ROW_H;
        if (index < 0 || index >= f->n) return 1;
        double now = clock_now();
        int again = index == f->last_row && now - f->last_click < DOUBLE_CLICK_S;
        select_entry(f, index, l.rows);
        f->last_row = index;
        f->last_click = again ? 0 : now;
        if (again) open_entry(f, index, l.rows);
        return 1;
    }
    return 0;
}

static void mouse_move(Panel *p, void *app, int x, int y) {
    (void)app;
    FileDialog *f = p->data;
    if (f->pressed) f->inside = button_at(f, p, x, y) == f->pressed;
}

static void mouse_up(Panel *p, void *app, int x, int y) {
    (void)app;
    FileDialog *f = p->data;
    int was = f->pressed;
    f->pressed = BTN_NONE;
    if (!was || button_at(f, p, x, y) != was) return;
    if (was == BTN_CANCEL) f->result = -1;
    else accept(f, rows_of(f, p));
}

static void wheel(Panel *p, void *app, int x, int y, int dx, int dy) {
    (void)app; (void)x; (void)y; (void)dx;
    FileDialog *f = p->data;
    scroll_by(f, rows_of(f, p), -3 * dy);
}

int dialog_typed_char(int key, int mods) {
    int shift = (mods & MOD_SHIFT) != 0;
    if (key >= SDLK_a && key <= SDLK_z) return shift ? toupper(key) : key;
    if (key >= SDLK_0 && key <= SDLK_9) {
        if (!shift) return key;
        return key == SDLK_9 ? '(' : key == SDLK_0 ? ')' : key == SDLK_3 ? '#' : 0;
    }
    if (key >= SDLK_KP_1 && key <= SDLK_KP_9) return '1' + (key - SDLK_KP_1);
    if (key == SDLK_KP_0) return '0';
    if (key == SDLK_SPACE) return ' ';
    if (key == SDLK_PERIOD || key == SDLK_KP_PERIOD) return '.';
    if (key == SDLK_MINUS) return shift ? '_' : '-';
    if (key == SDLK_KP_MINUS) return '-';                    /* (the keypad's own: SDL reports it as a different key) */
    if (key == SDLK_KP_PLUS) return '+';
    if (key == SDLK_EQUALS) return shift ? '+' : 0;
    if (key == SDLK_QUOTE && !shift) return '\'';
    return 0;
}

static void jump_to_letter(FileDialog *f, int ch, int rows) {
    for (int step = 1; step <= f->n; step++) {
        int i = (f->selected + step + f->n) % f->n;
        if (tolower((unsigned char)f->entries[i].name[0]) == tolower(ch) && strcmp(f->entries[i].name, "..") != 0) {
            select_entry(f, i, rows);
            return;
        }
    }
}

static int key_down(Panel *p, void *app, int key, int mods) {
    (void)app;
    FileDialog *f = p->data;
    int rows = rows_of(f, p);

    if (mods & MOD_CMD) {
        if (key == SDLK_UP) {
            char dir[1024], from[256] = "";
            snprintf(dir, sizeof dir, "%s", f->dir);
            const char *slash = strrchr(dir, '/');
            if (slash && slash != dir) snprintf(from, sizeof from, "%s", slash + 1);
            parent_of(dir);
            change_dir(f, dir, from[0] ? from : NULL, rows);
        } else if (key == SDLK_DOWN && f->selected >= 0 && f->entries[f->selected].is_dir) {
            open_entry(f, f->selected, rows);
        }
        return 1;
    }

    switch (key) {
    case SDLK_ESCAPE: f->result = -1; return 1;
    case SDLK_RETURN: case SDLK_KP_ENTER: accept(f, rows); return 1;
    case SDLK_UP: select_entry(f, f->selected < 0 ? f->n - 1 : f->selected - 1, rows); return 1;
    case SDLK_DOWN: select_entry(f, f->selected < 0 ? 0 : f->selected + 1, rows); return 1;
    case SDLK_PAGEUP: select_entry(f, (f->selected < 0 ? 0 : f->selected) - rows, rows); return 1;
    case SDLK_PAGEDOWN: select_entry(f, (f->selected < 0 ? 0 : f->selected) + rows, rows); return 1;
    case SDLK_HOME: select_entry(f, 0, rows); return 1;
    case SDLK_END: select_entry(f, f->n - 1, rows); return 1;
    default: break;
    }

    if (is_save(f)) {
        size_t len = strlen(f->name);
        if (key == SDLK_BACKSPACE || key == SDLK_DELETE) {
            if (f->fresh) f->name[0] = 0;
            else if (len) f->name[len - 1] = 0;
            f->fresh = 0;
        } else {
            int ch = dialog_typed_char(key, mods);
            if (ch && f->fresh) { f->name[0] = 0; len = 0; }
            if (ch) f->fresh = 0;
            if (ch && len < NAME_MAX_CHARS) { f->name[len] = (char)ch; f->name[len + 1] = 0; }
        }
    } else {
        if (key == SDLK_BACKSPACE) {
            char dir[1024], from[256] = "";
            snprintf(dir, sizeof dir, "%s", f->dir);
            const char *slash = strrchr(dir, '/');
            if (slash && slash != dir) snprintf(from, sizeof from, "%s", slash + 1);
            parent_of(dir);
            change_dir(f, dir, from[0] ? from : NULL, rows);
        } else {
            int ch = dialog_typed_char(key, 0);
            if (ch && ch != ' ') jump_to_letter(f, ch, rows);
        }
    }
    return 1;                                            /* modal: nothing falls through to the app */
}

static void destroy(Panel *p) {
    FileDialog *f = p->data;
    if (f) free(f->entries);
    free(f);
}

Panel *filedialog_new(int canvas_w, int canvas_h, int mode, const char *dir, const char *name) {
    FileDialog *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->mode = mode;
    f->selected = -1;
    f->last_row = -1;
    if (name) snprintf(f->name, sizeof f->name, "%s", name);
    f->fresh = f->name[0] != 0;                                       /* highlighted: typing a name replaces the one offered */

    int w = imin(WIDTH, canvas_w - 8), h = imin(HEIGHT + TITLE_H + 3, canvas_h - MENU_BAR_H - 8);
    Rect rect = rect_make((canvas_w - w) / 2, imax(MENU_BAR_H + 4, (canvas_h - h) / 4), w, h);
    Panel *p = panel_new(PANEL_FILE, mode == FILE_EXPORT_WAV ? "Export Audio" : mode == FILE_EXPORT ? "Export" : mode == FILE_SAVE ? "Save As" : mode == FILE_AUDIO ? "Import Audio" : "Open", rect, 0);
    if (!p) { free(f); return NULL; }
    p->data = f;
    p->modal = 1;
    p->destroy = destroy;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->mouse_move = mouse_move;
    p->mouse_up = mouse_up;
    p->wheel = wheel;
    p->key_down = key_down;

    if (!(dir && dir[0] && list_dir(f, dir)) && !list_dir(f, "/")) { destroy(p); free(p); return NULL; }
    return p;
}

int filedialog_result(const Panel *p, char *path, size_t size) {
    if (!p) return 0;
    const FileDialog *f = p->data;
    if (f->result == 1 && path && size) snprintf(path, size, "%s", f->path);
    return f->result;
}

const char *filedialog_dir(const Panel *p) { return ((const FileDialog *)p->data)->dir; }
int filedialog_count(const Panel *p) { return ((const FileDialog *)p->data)->n; }
int filedialog_selected(const Panel *p) { return ((const FileDialog *)p->data)->selected; }
const char *filedialog_name(const Panel *p) { return ((const FileDialog *)p->data)->name; }

const char *filedialog_entry(const Panel *p, int index, int *is_dir) {
    const FileDialog *f = p->data;
    if (index < 0 || index >= f->n) return NULL;
    if (is_dir) *is_dir = f->entries[index].is_dir;
    return f->entries[index].name;
}
