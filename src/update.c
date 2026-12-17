/* Checking GitHub for a newer release, and the notice that offers it. See
 * update.h for how the parts fit together; NOTES.md "The update check" says
 * why they are this shape. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"                    /* TRAK92_VERSION, App (the thread leaves its answer there) */
#include "chrome.h"
#include "core/mathutil.h"
#include "dialogs.h"
#include "fetch.h"
#include "update.h"

/* -- where the list comes from --------------------------------------------------- */

const char *update_releases_url(void) {
    const char *override = getenv("TRAK92_UPDATE_URL");       /* a test, or another copy of the project */
    if (override && override[0]) return override;
    static char url[256];
    if (!url[0])
        snprintf(url, sizeof url, "https://api.github.com/repos/%s/releases?per_page=%d",
                 UPDATE_REPO, UPDATE_PER_PAGE);
    return url;
}

/* -- versions --------------------------------------------------------------------- */

/* "1.2.3" (an optional v) → {major, minor, patch}. A released version only:
 * anything else (a suffix, an empty string) is not a version to compare against. */
static int parse_version(const char *s, int out[3]) {
    if (*s == 'v' || *s == 'V') s++;
    int v[3] = {0, 0, 0};
    for (int part = 0; part < 3; part++) {
        int digits = 0;
        while (*s >= '0' && *s <= '9') {
            if (v[part] < 100000) v[part] = v[part] * 10 + (*s - '0');
            digits++;
            s++;
        }
        if (digits == 0 || digits > 6) return 0;
        if (part < 2 && *s++ != '.') return 0;
    }
    if (*s) return 0;
    for (int i = 0; i < 3; i++) out[i] = v[i];
    return 1;
}

static int cmp_version(const int a[3], const int b[3]) {
    for (int i = 0; i < 3; i++)
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

/* -- a very small JSON reader ------------------------------------------------------ */

/* GitHub's answer is a list of release objects, each with many fields this does
 * not care about, so the reader only walks the structure: j_skip steps over any
 * value, and the release loop picks out the six keys it wants. Everything is
 * bounds-checked; a malformed answer stops the parse (update_find reports it)
 * rather than guessing at what was meant, the way the song file reader behaves. */
typedef struct { const char *s; size_t len, at; } J;

static void j_ws(J *j) {
    while (j->at < j->len && (j->s[j->at] == ' ' || j->s[j->at] == '\t' ||
                              j->s[j->at] == '\n' || j->s[j->at] == '\r'))
        j->at++;
}
static int j_peek(const J *j) { return j->at < j->len ? (unsigned char)j->s[j->at] : -1; }
static int j_take(J *j, char c) {
    if (j_peek(j) == (unsigned char)c) { j->at++; return 1; }
    return 0;
}

/* Four hex digits at j->at. */
static int j_hex4(J *j, unsigned *out) {
    if (j->len - j->at < 4) return 0;
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = j->s[j->at + i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return 0;
    }
    j->at += 4;
    *out = v;
    return 1;
}

/* GitHub's JSON escapes anything outside ASCII as \uXXXX, and the font draws
 * printable ASCII: the typewriter-era marks a release note borrows from a word
 * processor are mapped back to what a keyboard types, and anything else becomes
 * one '?'. */
static int j_codepoint_ascii(unsigned cp) {
    switch (cp) {
    case 0x2013: case 0x2014: return '-';       /* the en and em dash */
    case 0x2018: case 0x2019: return '\'';      /* the curly apostrophe and quote */
    case 0x201C: case 0x201D: return '"';
    case 0x2022: return '-';                    /* a bullet: a dash, like the notes' own */
    case 0x2026: return '.';                    /* an ellipsis */
    case 0x00A0: return ' ';                    /* a no-break space */
    default: return cp < 0x80 ? (int)cp : '?';
    }
}

/* The JSON string at j->at (the quote is the next character): unescaped and
 * copied into `out`, cut at out_n - 1 characters. Accepts the escapes GitHub
 * writes: \\ \" \/ \b \f \n \r \t and \uXXXX (a surrogate pair as one character).
 * 1 when the string ended well, 0 when the answer is malformed. */
static int j_string(J *j, char *out, size_t out_n) {
    out[0] = 0;
    if (!j_take(j, '"')) return 0;
    size_t at = 0;
    while (j->at < j->len) {
        unsigned char c = (unsigned char)j->s[j->at++];
        if (c == '"') { out[at] = 0; return 1; }
        if (c < 0x20) return 0;                             /* a raw control character is not allowed */
        if (c != '\\') {
            if (at + 1 < out_n) out[at++] = (char)c;
            continue;
        }
        if (j->at >= j->len) return 0;                      /* an escape with nothing after it */
        unsigned char e = (unsigned char)j->s[j->at++];
        int simple = e == '"' ? '"' : e == '\\' ? '\\' : e == '/' ? '/' : e == 'b' ? '\b' :
                     e == 'f' ? '\f' : e == 'n' ? '\n' : e == 'r' ? '\r' : e == 't' ? '\t' : -1;
        if (simple >= 0) {
            if (at + 1 < out_n) out[at++] = (char)simple;
            continue;
        }
        if (e != 'u') return 0;
        unsigned cp;
        if (!j_hex4(j, &cp)) return 0;
        if (cp >= 0xD800 && cp <= 0xDBFF && j->len - j->at >= 6 &&
            j->s[j->at] == '\\' && j->s[j->at + 1] == 'u') {
            j->at += 2;                                     /* the low half of a surrogate pair */
            unsigned lo;
            if (!j_hex4(j, &lo)) return 0;
            if (lo >= 0xDC00 && lo <= 0xDFFF) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
        }
        int ch = j_codepoint_ascii(cp);
        if (ch && at + 1 < out_n) out[at++] = (char)ch;
    }
    return 0;                                               /* no closing quote before the end */
}

/* Steps over any value. 1 when it ended well, 0 when the answer is malformed. */
static int j_skip(J *j) {
    j_ws(j);
    int c = j_peek(j);
    if (c < 0) return 0;
    if (c == '"') { char scratch[8]; return j_string(j, scratch, sizeof scratch); }
    if (c == 't') { if (j->len - j->at >= 4 && memcmp(j->s + j->at, "true", 4) == 0) { j->at += 4; return 1; } return 0; }
    if (c == 'f') { if (j->len - j->at >= 5 && memcmp(j->s + j->at, "false", 5) == 0) { j->at += 5; return 1; } return 0; }
    if (c == 'n') { if (j->len - j->at >= 4 && memcmp(j->s + j->at, "null", 4) == 0) { j->at += 4; return 1; } return 0; }
    if (c == '{') {
        j->at++;
        j_ws(j);
        if (j_take(j, '}')) return 1;
        for (;;) {
            char key[16];
            if (!j_string(j, key, sizeof key)) return 0;
            j_ws(j);
            if (!j_take(j, ':')) return 0;
            if (!j_skip(j)) return 0;
            j_ws(j);
            if (j_take(j, ',')) { j_ws(j); continue; }
            return j_take(j, '}');
        }
    }
    if (c == '[') {
        j->at++;
        j_ws(j);
        if (j_take(j, ']')) return 1;
        for (;;) {
            if (!j_skip(j)) return 0;
            j_ws(j);
            if (j_take(j, ',')) { j_ws(j); continue; }
            return j_take(j, ']');
        }
    }
    /* a number */
    size_t start = j->at;
    if (j_peek(j) == '-') j->at++;
    if (j_peek(j) < '0' || j_peek(j) > '9') return 0;
    while (j_peek(j) >= '0' && j_peek(j) <= '9') j->at++;
    if (j_take(j, '.')) {
        if (j_peek(j) < '0' || j_peek(j) > '9') return 0;
        while (j_peek(j) >= '0' && j_peek(j) <= '9') j->at++;
    }
    if (j_peek(j) == 'e' || j_peek(j) == 'E') {
        j->at++;
        if (j_peek(j) == '+' || j_peek(j) == '-') j->at++;
        if (j_peek(j) < '0' || j_peek(j) > '9') return 0;
        while (j_peek(j) >= '0' && j_peek(j) <= '9') j->at++;
    }
    return j->at > start;
}

/* true or false (a null or a number counts as not there, but must still be well formed). */
static int j_bool(J *j, int *out) {
    *out = 0;
    if (j_peek(j) == 't') {
        if (j->len - j->at >= 4 && memcmp(j->s + j->at, "true", 4) == 0) { j->at += 4; *out = 1; return 1; }
        return 0;
    }
    if (j_peek(j) == 'f') {
        if (j->len - j->at >= 5 && memcmp(j->s + j->at, "false", 5) == 0) { j->at += 5; return 1; }
        return 0;
    }
    return j_skip(j);
}

/* -- the notes, as plain text ------------------------------------------------------ */

/* A growable line of text with a hard maximum: past it nothing more is added,
 * so a long-winded GitHub cannot balloon the memory. */
typedef struct { char *buf; size_t at, cap, max; int full; } Buf;

static void buf_addn(Buf *b, const char *s, size_t n) {
    if (b->full || n == 0) return;
    if (!b->buf) {
        b->cap = 256;
        if (b->cap > b->max) b->cap = b->max;
        b->buf = malloc(b->cap);
        if (!b->buf) { b->full = 1; return; }
    }
    if (b->at + n > b->max - 1) {                           /* one byte always stays for the terminating 0 */
        n = b->max - 1 - b->at;
        if (n == 0) { b->full = 1; return; }
    }
    if (b->at + n + 1 > b->cap) {
        size_t cap = b->cap;
        while (cap < b->at + n + 1) cap *= 2;
        if (cap > b->max) cap = b->max;
        char *p = realloc(b->buf, cap);
        if (!p) { b->full = 1; return; }
        b->buf = p;
        b->cap = cap;
    }
    memcpy(b->buf + b->at, s, n);
    b->at += n;
}
static void buf_add(Buf *b, const char *s) { buf_addn(b, s, strlen(s)); }

/* Release notes are written as Markdown on GitHub; the notice shows plain text,
 * so the marks a note actually uses are taken out: the #'s of headings, the
 * asterisks of bold (and stray backticks), the '>' of a quotation, and a link
 * keeps both its text and its address. Bullets keep a dash; numbered lists stay
 * as they are. */
static void demarkdown(Buf *out, const char *body) {
    const char *line = body;
    while (line && *line) {
        const char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) : strlen(line);
        if (len && line[len - 1] == '\r') len--;            /* the Windows line ending GitHub's notes arrive with */
        const char *p = line;
        size_t left = len;
        while (left && *p == '#') { p++; left--; }          /* a heading: its text alone */
        while (left && *p == ' ') { p++; left--; }
        if (left >= 2 && (*p == '-' || *p == '+' || *p == '*') && p[1] == ' ') {
            buf_add(out, "- ");
            p += 2;
            left -= 2;
        } else if (left >= 2 && *p == '>' && p[1] == ' ') {
            p += 2;
            left -= 2;
        }
        for (size_t i = 0; i < left; ) {
            char c = p[i];
            if (c == '*' || c == '`') { i++; continue; }                    /* bold, italic, code */
            if (c == '~' && i + 1 < left && p[i + 1] == '~') { i += 2; continue; }
            if (c == '!' && i + 1 < left && p[i + 1] == '[') { i++; continue; }   /* an image is a link */
            if (c == '[') {                                                 /* [text](url) → text (url) */
                size_t close = i + 1;
                while (close < left && p[close] != ']') close++;
                if (close < left && close + 1 < left && p[close + 1] == '(') {
                    size_t done = close + 2;
                    while (done < left && p[done] != ')') done++;
                    if (done < left) {
                        buf_addn(out, p + i + 1, close - i - 1);
                        buf_add(out, " (");
                        buf_addn(out, p + close + 2, done - close - 2);
                        buf_add(out, ")");
                        i = done + 1;
                        continue;
                    }
                }
            }
            buf_addn(out, p + i, 1);
            i++;
        }
        buf_add(out, "\n");
        line = end ? end + 1 : NULL;
    }
}

/* -- update_find ------------------------------------------------------------------- */

/* What one release is, as far as this cares. */
typedef struct {
    char tag[24], name[80], url[256];
    char *body;                /* malloc'd (UPDATE_BODY_MAX at most), or NULL */
    int draft, prerelease;
    int ver[3];
} Rel;

/* The most releases one answer may hold: 30 are asked for; more than this are ignored. */
#define RELS_MAX 64

void update_info_free(UpdateInfo *info) {
    if (!info) return;
    free(info->notes);
    info->notes = NULL;
}

int update_find(const char *json, size_t len, const char *current, UpdateInfo *out, char *err, size_t err_n) {
    memset(out, 0, sizeof *out);
    err[0] = 0;
    int cur[3];
    if (!parse_version(current, cur)) {
        snprintf(err, err_n, "this build's own version (\"%s\") is not a released one", current);
        return -1;
    }
    J j = { json, len, 0 };
    j_ws(&j);
    if (!j_take(&j, '[')) {
        snprintf(err, err_n, "GitHub's answer was not a list of releases");
        return -1;
    }

    Rel rels[RELS_MAX];
    int nrels = 0;
    char *scratch = malloc(UPDATE_BODY_MAX + 1);            /* one release's notes at a time */
    Rel r;
    memset(&r, 0, sizeof r);
    if (!scratch) { snprintf(err, err_n, "out of memory"); return -1; }
    j_ws(&j);
    if (!j_take(&j, ']')) {                                /* an empty list is a list: nothing newer */
        for (;;) {
            memset(&r, 0, sizeof r);
            j_ws(&j);
            if (!j_take(&j, '{') || j_peek(&j) < 0) goto malformed;
            j_ws(&j);
            if (j_peek(&j) == '}') j.at++;
            else for (;;) {
                char key[24];
                j_ws(&j);
                if (!j_string(&j, key, sizeof key)) goto malformed;
                j_ws(&j);
                if (!j_take(&j, ':')) goto malformed;
                j_ws(&j);
                if (strcmp(key, "tag_name") == 0) { if (!j_string(&j, r.tag, sizeof r.tag)) goto malformed; }
                else if (strcmp(key, "name") == 0) { if (!j_string(&j, r.name, sizeof r.name)) goto malformed; }
                else if (strcmp(key, "html_url") == 0) { if (!j_string(&j, r.url, sizeof r.url)) goto malformed; }
                else if (strcmp(key, "body") == 0) {
                    if (!j_string(&j, scratch, UPDATE_BODY_MAX + 1)) goto malformed;
                    free(r.body);
                    r.body = malloc(strlen(scratch) + 1);
                    if (r.body) memcpy(r.body, scratch, strlen(scratch) + 1);
                }
                else if (strcmp(key, "draft") == 0) { if (!j_bool(&j, &r.draft)) goto malformed; }
                else if (strcmp(key, "prerelease") == 0) { if (!j_bool(&j, &r.prerelease)) goto malformed; }
                else if (!j_skip(&j)) goto malformed;
                j_ws(&j);
                if (j_take(&j, ',')) { j_ws(&j); continue; }
                if (j_take(&j, '}')) break;
                goto malformed;
            }
            j_ws(&j);
            if (r.draft || r.prerelease || !parse_version(r.tag, r.ver))
                free(r.body);                              /* a draft, a pre-release, or a tag that is not vX.Y.Z */
            else if (nrels == RELS_MAX)
                free(r.body);
            else
                rels[nrels++] = r;
            if (j_take(&j, ',')) continue;
            if (j_take(&j, ']')) break;
            goto malformed;
        }
    }
    j_ws(&j);
    if (j.at != j.len) goto malformed;                      /* something after the list */
    free(scratch);

    /* The releases newer than this build, newest first: GitHub lists by date,
     * and the newest by version is the update. */
    int newer[RELS_MAX], nnewer = 0;
    for (int i = 0; i < nrels; i++)
        if (cmp_version(rels[i].ver, cur) > 0) newer[nnewer++] = i;
    if (nnewer == 0) {
        for (int i = 0; i < nrels; i++) free(rels[i].body);   /* the notes were only borrowed */
        return 0;
    }
    for (int i = 1; i < nnewer; i++) {                      /* by version, descending */
        int k = newer[i];
        int at = i;
        while (at > 0 && cmp_version(rels[newer[at - 1]].ver, rels[k].ver) < 0) {
            newer[at] = newer[at - 1];
            at--;
        }
        newer[at] = k;
    }

    const Rel *top = &rels[newer[0]];
    snprintf(out->version, sizeof out->version, "%d.%d.%d", top->ver[0], top->ver[1], top->ver[2]);
    snprintf(out->tag, sizeof out->tag, "%s", top->tag);
    snprintf(out->name, sizeof out->name, "%s", top->name);
    snprintf(out->url, sizeof out->url, "%s",
             top->url[0] ? top->url : "https://github.com/" UPDATE_REPO "/releases");

    /* The notes: one release's, as written; several, each under a heading of
     * its own with a rule between, so someone several versions behind reads
     * everything they missed, newest first. */
    Buf notes = {0};
    notes.max = UPDATE_NOTES_MAX;
    for (int i = 0; i < nnewer; i++) {
        const Rel *one = &rels[newer[i]];
        if (i > 0) buf_add(&notes, "\n\n----------------------------------------\n\n");
        if (nnewer > 1) {
            buf_add(&notes, one->name[0] ? one->name : one->tag);
            buf_add(&notes, "\n\n");
        }
        if (one->body) demarkdown(&notes, one->body);
    }
    for (int i = 0; i < nrels; i++) free(rels[i].body);      /* newer and older alike: the notes hold their own copy */
    if (notes.buf && notes.at) {
        while (notes.at > 0 && (notes.buf[notes.at - 1] == '\n' || notes.buf[notes.at - 1] == ' ')) notes.at--;
        size_t from = 0;
        while (from < notes.at && (notes.buf[from] == '\n' || notes.buf[from] == ' ')) from++;
        notes.buf[notes.at] = 0;
        if (notes.at > from) {
            out->notes = malloc(notes.at - from + 1);
            if (out->notes) memcpy(out->notes, notes.buf + from, notes.at - from + 1);
        }
    }
    free(notes.buf);
    return 1;

malformed:
    free(scratch);
    free(r.body);
    for (int i = 0; i < nrels; i++) free(rels[i].body);
    if (!err[0]) snprintf(err, err_n, "GitHub's answer was not a list of releases");
    return -1;
}

/* -- the thread main.c hands SDL --------------------------------------------------- */

int update_thread_fn(void *ud) {
    App *app = ud;
    char err[UPDATE_ERR_MAX] = "the check could not run";
    char ua[48];
    snprintf(ua, sizeof ua, "Trak92/%s", TRAK92_VERSION);
    char *buf = malloc(UPDATE_JSON_MAX);
    int n = buf ? fetch_url(update_releases_url(), ua, buf, UPDATE_JSON_MAX, err, sizeof err) : -1;
    if (!buf) snprintf(err, sizeof err, "out of memory");
    if (n < 0) {
        free(buf);
        snprintf(app->update.error, sizeof app->update.error, "%s", err);
        atomic_store(&app->update.state, UPD_FAILED);
    } else {
        app->update.len = (size_t)n;                        /* the UI thread frees the buffer, once it has read the answer */
        app->update.data = buf;
        atomic_store(&app->update.state, UPD_DONE);
    }
    return 0;
}

/* -- the notice --------------------------------------------------------------------- */

#define UPD_WIDTH 424
#define UPD_MARGIN 14
#define UPD_LINE_H 15
#define UPD_URL_H 12               /* the address's line, in the small face */
#define UPD_TEXT_ROWS 9            /* the most lines of notes that show at once; more scroll */
#define UPD_BUTTON_H 22
#define UPD_BUTTON_GAP 14
#define UPD_MIN_BUTTON_W 64
#define UPD_LINE_CHARS 72          /* one wrapped line holds at most this many characters (the face is proportional) */
#define UPD_NOTES_MAX_LINES 400    /* the most lines kept: plenty for any real notes, small enough to be safe */

/* The notice deliberately offers no download of its own: the packages are not
 * signed, so anything fetched for the user would meet the same Gatekeeper or
 * SmartScreen click-through when run. It points at the release's page instead,
 * and the address is spelled out for the times a click does nothing. */
typedef struct {
    char version[16], current[16], url[256];
    char (*lines)[UPD_LINE_CHARS];    /* the notes, wrapped; NULL when the release has none */
    int nlines, first;
    Rect url_rect, notes_rect;
    int pressed, inside;               /* a button held down, and whether the pointer is still on it */
    int default_button;               /* the button Return answers */
    int dragging;                      /* the scroll bar's thumb */
    int grab;
    int result;                        /* -1 until answered: 0 Later, 1 Skip This Version, 2 View Release */
} UpdateDialog;

static const char *const upd_labels[3] = {"Skip This Version", "Later", "View Release..."};
/* The buttons read left to right; the answers are numbered by what they mean
 * (update.h): 0 Remind Me Later, 1 Skip This Version, 2 View Release. */
static const int upd_result_of[3] = {1, 0, 2};

static int upd_button_w(int i) { return imax(UPD_MIN_BUTTON_W, text_width(upd_labels[i], 1) + 28); }

/* Right-aligned, in the order they read. */
static Rect upd_button_rect(int content_w, int content_h, int i) {
    int x = content_w - UPD_MARGIN;
    for (int j = 2; j >= i; j--) x -= upd_button_w(j) + (j == 2 ? 0 : UPD_BUTTON_GAP);
    return rect_make(x, content_h - UPD_MARGIN - UPD_BUTTON_H + 6, upd_button_w(i), UPD_BUTTON_H);
}

static int upd_rows(const UpdateDialog *d) { return imin(d->nlines, UPD_TEXT_ROWS); }

static Rect upd_bar(const UpdateDialog *d) {
    return rect_make(d->notes_rect.x + d->notes_rect.w - LIST_BAR_W, d->notes_rect.y, LIST_BAR_W, d->notes_rect.h);
}

static void upd_scroll(UpdateDialog *d, int delta) {
    if (!d->lines) return;
    d->first += delta;
    d->first = imax(0, imin(d->first, d->nlines - upd_rows(d)));
}

static void upd_draw(Panel *p, void *app, Pen *pen, Rect content) {
    (void)app;
    UpdateDialog *d = p->data;
    pen_fill(pen, 0, 0, content.w, content.h, FACE);

    char line[96];
    snprintf(line, sizeof line, "Trak92 v%s is available", d->version);
    pen_text(pen, (content.w - text_width(line, 1)) / 2, UPD_MARGIN, line, BLACK, 1);
    snprintf(line, sizeof line, "You have v%s.", d->current);
    pen_text(pen, (content.w - text_width(line, 1)) / 2, UPD_MARGIN + UPD_LINE_H, line, BLACK, 1);

    /* The release's page, underlined as a link is: a click opens it, and it is
     * still there to be read and typed when opening it does nothing. */
    pen_text_small(pen, d->url_rect.x, d->url_rect.y, d->url, BLACK);
    pen_hline(pen, d->url_rect.x, d->url_rect.y + SMALL_CAP, imin(d->url_rect.w, text_width_small(d->url)), BLACK);

    if (d->lines) {
        Rect r = d->notes_rect;
        pen_fillr(pen, r, WHITE);
        Rect clip = pen->fb->clip;
        fb_set_clip(pen->fb, rect_make(pen->ox + r.x, pen->oy + r.y, r.w, r.h));
        for (int i = 0; i < upd_rows(d) && d->first + i < d->nlines; i++)
            pen_text(pen, r.x + 4, r.y + 4 + i * UPD_LINE_H, d->lines[d->first + i], BLACK, 1);
        pen->fb->clip = clip;
        pen_frame(pen, r, BLACK);
        if (d->nlines > UPD_TEXT_ROWS) {
            Rect bar = upd_bar(d);
            chrome_vscrollbar(pen->fb, rect_make(pen->ox + bar.x, pen->oy + bar.y, bar.w, bar.h),
                              chrome_scroll_fraction(d->first, d->nlines, upd_rows(d)),
                              (double)upd_rows(d) / d->nlines);
        }
    }

    for (int i = 0; i < 3; i++) {
        Rect b = upd_button_rect(content.w, content.h, i);
        b.x += pen->ox;
        b.y += pen->oy;
        chrome_button(pen->fb, b, upd_labels[i], i == d->default_button,
                      d->pressed == i + 1 && d->inside, 0);
    }
}

static int upd_mouse_down(Panel *p, void *app, int x, int y) {
    UpdateDialog *d = p->data;
    Rect c = chrome_content(p->rect);
    for (int i = 0; i < 3; i++)
        if (rect_contains(upd_button_rect(c.w, c.h, i), x, y)) {
            d->pressed = i + 1;
            d->inside = 1;
            return 1;
        }
    if (rect_contains(d->url_rect, x, y)) {
        App *a = app;
        if (a->open_url && strncmp(d->url, "https://", 8) == 0) a->open_url(d->url);
        return 1;
    }
    if (d->lines && d->nlines > UPD_TEXT_ROWS) {            /* the notes' scroll bar */
        Rect bar = upd_bar(d);
        ScrollGeom g = chrome_vscroll_geom(bar, chrome_scroll_fraction(d->first, d->nlines, upd_rows(d)),
                                          (double)upd_rows(d) / d->nlines);
        switch (chrome_scroll_hit(g, bar, 1, x, y)) {
        case SB_BACK: upd_scroll(d, -1); return 1;
        case SB_FORWARD: upd_scroll(d, 1); return 1;
        case SB_PAGE_BACK: upd_scroll(d, -upd_rows(d)); return 1;
        case SB_PAGE_FORWARD: upd_scroll(d, upd_rows(d)); return 1;
        case SB_THUMB: d->dragging = 1; d->grab = y - g.thumb_pos; return 1;
        default: return 0;
        }
    }
    return 0;
}

static void upd_mouse_move(Panel *p, void *app, int x, int y) {
    (void)app;
    UpdateDialog *d = p->data;
    Rect c = chrome_content(p->rect);
    if (d->pressed) {                                       /* still on the button that was pressed? */
        int hit = -1;
        for (int i = 0; i < 3; i++)
            if (rect_contains(upd_button_rect(c.w, c.h, i), x, y)) hit = i;
        d->inside = hit == d->pressed - 1;
    }
    if (d->dragging) {                                      /* the thumb follows the pointer, as Key Edit's does */
        Rect bar = upd_bar(d);
        ScrollGeom g = chrome_vscroll_geom(bar, chrome_scroll_fraction(d->first, d->nlines, upd_rows(d)),
                                          (double)upd_rows(d) / d->nlines);
        int span = g.length - g.thumb_len;
        int range = d->nlines - upd_rows(d);
        if (span > 0 && range > 0) {
            double frac = (double)(y - d->grab - g.start) / span;
            if (frac < 0) frac = 0;
            if (frac > 1) frac = 1;
            d->first = (int)(frac * range + 0.5);
        }
    }
}

static void upd_mouse_up(Panel *p, void *app, int x, int y) {
    (void)app;
    UpdateDialog *d = p->data;
    int was = d->pressed - 1;
    d->pressed = 0;
    d->dragging = 0;
    if (was < 0) return;
    Rect c = chrome_content(p->rect);
    for (int i = 0; i < 3; i++)
        if (rect_contains(upd_button_rect(c.w, c.h, i), x, y) && was == i) d->result = upd_result_of[i];
}

static int upd_key_down(Panel *p, void *app, int key, int mods) {
    (void)app;
    UpdateDialog *d = p->data;
    /* Tab and the arrow keys move the highlighted button, the one Return answers. */
    int back = key == SDLK_LEFT || key == SDLK_UP || (key == SDLK_TAB && (mods & MOD_SHIFT));
    int forward = key == SDLK_RIGHT || key == SDLK_DOWN || (key == SDLK_TAB && !(mods & MOD_SHIFT));
    if (back || forward) d->default_button = (d->default_button + (back ? 2 : 1)) % 3;
    else if (key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_SPACE) d->result = upd_result_of[d->default_button];
    else if (key == SDLK_ESCAPE) d->result = 0;             /* Later: the notice can come back */
    return 1;                                               /* modal: nothing else gets keys */
}

static void upd_wheel(Panel *p, void *app, int x, int y, int dx, int dy) {
    (void)app; (void)x; (void)y; (void)dx;
    upd_scroll(p->data, -3 * dy);
}

static void upd_destroy(Panel *p) {
    UpdateDialog *d = p->data;
    if (d) free(d->lines);
    free(d);
    p->data = NULL;
}

/* The notes wrapped to the width of their box, on words, as the alert wraps a
 * message; anything past UPD_NOTES_MAX_LINES is cut. */
static void upd_wrap(UpdateDialog *d, const char *notes, int text_px) {
    d->lines = malloc((size_t)UPD_NOTES_MAX_LINES * UPD_LINE_CHARS);
    if (!d->lines) return;
    const char *at = notes;
    while (*at && d->nlines < UPD_NOTES_MAX_LINES) {
        const char *end = strchr(at, '\n');
        size_t len = end ? (size_t)(end - at) : strlen(at);
        if (len && at[len - 1] == '\r') len--;
        if (len == 0) {                                     /* an empty line: the gap between paragraphs */
            d->lines[d->nlines++][0] = 0;
            at = end ? end + 1 : at + len;
            continue;
        }
        size_t i = 0;
        while (i < len && d->nlines < UPD_NOTES_MAX_LINES) {
            while (i < len && at[i] == ' ') i++;
            int fit = text_fit(at + i, text_px);
            if (fit <= 0) fit = 1;
            if ((size_t)fit > len - i) fit = (int)(len - i);
            size_t cut = i + (size_t)fit;
            if (cut < len) {
                size_t k = cut;
                while (k > i && at[k] != ' ') k--;
                if (k > i) cut = k;
            }
            size_t n = imin(cut - i, (size_t)UPD_LINE_CHARS - 1);
            memcpy(d->lines[d->nlines], at + i, n);
            d->lines[d->nlines++][n] = 0;
            i = cut;
        }
        at = end ? end + 1 : at + len;
    }
    if (d->nlines == 0) {
        free(d->lines);
        d->lines = NULL;
    }
}

Panel *update_dialog_new(int canvas_w, int canvas_h, const UpdateInfo *info, const char *current_version) {
    UpdateDialog *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    snprintf(d->version, sizeof d->version, "%s", info->version);
    snprintf(d->current, sizeof d->current, "%s", current_version);
    snprintf(d->url, sizeof d->url, "%s", info->url);
    d->result = -1;
    d->default_button = 2;                                  /* View Release: Return goes there */

    int w = imin(UPD_WIDTH, canvas_w - 8);
    int content_w = imax(1, w - 2);

    int y = UPD_MARGIN + 2 * UPD_LINE_H + 6;                /* the two heading lines */
    d->url_rect = rect_make((content_w - text_width_small(d->url)) / 2, y, text_width_small(d->url), SMALL_H);
    y += SMALL_H + 12;
    if (info->notes && info->notes[0])
        upd_wrap(d, info->notes, content_w - 2 * UPD_MARGIN - 4 - 4 - LIST_BAR_W);
    if (d->lines) {
        d->notes_rect = rect_make(UPD_MARGIN, y, content_w - 2 * UPD_MARGIN,
                                  upd_rows(d) * UPD_LINE_H + 8);
        y = d->notes_rect.y + d->notes_rect.h + 14;
    } else
        y += 14;
    int content_h = y + UPD_BUTTON_H + 6;

    int h = content_h + TITLE_H + 3;
    Rect rect = rect_make((canvas_w - w) / 2, imax(MENU_BAR_H + 8, (canvas_h - h) / 3), w, h);
    Panel *p = panel_new(PANEL_UPDATE, "Update Available", rect, 0);
    if (!p) { free(d->lines); free(d); return NULL; }
    p->data = d;
    p->modal = 1;
    p->draw = upd_draw;
    p->mouse_down = upd_mouse_down;
    p->mouse_move = upd_mouse_move;
    p->mouse_up = upd_mouse_up;
    p->key_down = upd_key_down;
    p->wheel = upd_wheel;
    p->destroy = upd_destroy;
    return p;
}

int update_dialog_result(const Panel *p) {
    return p && p->data ? ((const UpdateDialog *)p->data)->result : -1;
}

Rect update_dialog_button_rect(const Panel *p, int index) {
    const UpdateDialog *d = p ? p->data : NULL;
    if (!d || index < 0 || index > 2) return rect_make(0, 0, 0, 0);
    Rect c = chrome_content(p->rect);
    Rect r = upd_button_rect(c.w, c.h, index);
    return rect_make(c.x + r.x, c.y + r.y, r.w, r.h);
}

Rect update_dialog_url_rect(const Panel *p) {
    const UpdateDialog *d = p ? p->data : NULL;
    if (!d) return rect_make(0, 0, 0, 0);
    Rect c = chrome_content(p->rect);
    return rect_make(c.x + d->url_rect.x, c.y + d->url_rect.y, d->url_rect.w, d->url_rect.h);
}

void update_dialog_values(const Panel *p, char *version, size_t version_n, char *url, size_t url_n) {
    const UpdateDialog *d = p ? p->data : NULL;
    if (!d) {
        if (version_n) version[0] = 0;
        if (url_n) url[0] = 0;
        return;
    }
    snprintf(version, version_n, "%s", d->version);
    snprintf(url, url_n, "%s", d->url);
}
