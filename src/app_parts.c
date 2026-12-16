/* Tracks, parts and the clipboard in the App: making, deleting, moving, copying, gluing and splitting them, the Tools palette's actions on them, and the Brush. */
#include "app_internal.h"

/* the functions of this file, so that each may be used before it is defined */
static int drop_track_block(App *app, int from, int to, int copy);
static void import_audio_at(App *app, const char *path, int track, int tick);
static int logical_num(const char *t, int dflt);
static void apply_logical(App *app, char text[][PROMPT_TEXT]);
static double crossfade_file_seconds(void *ud, const char *name);
static Rect window_rect(const App *app, int x, int y, int w, int h);
static int part_exists(const App *app, int track, int part);
static int raise_existing(App *app, int kind, int track, int part);


/* -- tracks, parts and the clipboard ------------------------------------------ */

/* Part editors hold (track, part) indices, which structural edits shift: close them rather than let
 * one quietly show a different part. List Edit shows the whole song, so it only drops its selection. */
void structure_changed(App *app) {
    qmem_clear(app);                                          /* the parts it was filed under may be other parts now */
    for (int i = app->wm.n - 1; i >= 0; i--) {
        Panel *p = app->wm.panels[i];
        if (p->kind == PANEL_KEY || p->kind == PANEL_DRUM) wm_remove(&app->wm, p);
    }
    wm_song_replaced(&app->wm);
}

/* Take the undo snapshot; false if recording (the song is not ours to change yet) or out of memory. */
int begin_edit(App *app) { return !app->recording && app_push_undo(app); }
void end_edit(App *app, int changed) {
    if (!changed) app_drop_undo(app);
    else structure_changed(app);
}
int selected_parts(App *app, PartRef *out, int max) { return arrange_selection(&app->arrange, &app->song, out, max); }
void select_track(App *app, int track) {
    app->arrange.selected = track;
    arrange_select_none(&app->arrange);
    arrange_show_track(&app->arrange, track);
}
void new_track(App *app) {
    if (!begin_edit(app)) return;
    int ok = arr_ensure_tracks(&app->song, app->song.ntracks + 1);
    if (ok) select_track(app, app->song.ntracks - 1);
    end_edit(app, ok);
}
void delete_track(App *app) {
    int track = app->arrange.selected;
    if (track < 0 || track >= app->song.ntracks || !begin_edit(app)) return;
    int ok = arr_delete_track(&app->song, track);
    if (ok) select_track(app, track < app->song.ntracks ? track : app->song.ntracks - 1);
    end_edit(app, ok);
}
void duplicate_track(App *app) {
    if (app->arrange.selected >= app->song.ntracks || !begin_edit(app)) return;
    int made = arr_duplicate_track(&app->song, app->arrange.selected);
    if (made >= 0) select_track(app, made);
    end_edit(app, made >= 0);
}

/* Where a track (with what is inside it) dropped on the row of track `to` goes: below it when moving down, above it when moving up, and at
 * the depth of the row it comes under (inside an open folder it follows, beside a closed one or a track it is level with it).
 * `copy` puts a copy there instead. Returns where the block starts, or -1. */
static int drop_track_block(App *app, int from, int to, int copy) {
    Song *s = &app->song;
    int end = arr_subtree_end(s, from), k = end - from;
    int p = to > from ? (s->tracks[to].folder && s->tracks[to].collapsed ? arr_subtree_end(s, to) : to + 1) : to;     /* before which track it goes */
    if (!copy && p > from && p < end) return from;                                            /* onto itself */
    int above = p - 1;
    if (!copy && above >= from && above < end) above = from - 1;                              /* (what is above it is what was above the block) */
    while (above >= 0 && !arr_visible(s, above)) above--;                                      /* a track hidden in a closed folder: the folder */
    if (above >= from && above < end && !copy) above = from - 1;
    int depth = arr_depth_below(s, above);
    if (!copy) return arr_move_block(s, from, p, depth);
    int made = arr_duplicate_track(s, from);
    if (made < 0) return -1;
    if (p > end) p += k;                                                                       /* the copy sits where the original block ends */
    return arr_move_block(s, made, p, depth);
}
void move_track_to(App *app, int from, int to) {
    if (from < 0 || from >= app->song.ntracks || to < 0 || to >= app->song.ntracks || from == to || !begin_edit(app)) return;
    int at = drop_track_block(app, from, to, 0);
    if (at >= 0) select_track(app, at);
    end_edit(app, at >= 0);
}

/* A copy of track `from` (with its parts) put where a drag to place `to` would put it: the original stays. */
void copy_track_to(App *app, int from, int to) {
    if (from < 0 || from >= app->song.ntracks || to < 0 || to >= app->song.ntracks || !begin_edit(app)) return;
    int at = drop_track_block(app, from, to, 1);
    if (at >= 0) select_track(app, at);
    end_edit(app, at >= 0);
}

/* One place up or down the list as shown (past a closed folder's contents in one step). */
void move_track(App *app, int delta) {
    arrange_refresh(&app->arrange, &app->song);
    int from = app->arrange.selected, row = arrange_row_of_track(&app->arrange, from) + delta;
    if (from < 0 || from >= app->song.ntracks || row < 0 || row >= app->arrange.nvis) return;
    move_track_to(app, from, arrange_track_of_row(&app->arrange, row));
}
void new_folder(App *app) {
    int at = app->arrange.selected;
    if (at < 0 || at >= app->song.ntracks) at = app->song.ntracks;
    if (!begin_edit(app)) return;
    int made = arr_new_folder(&app->song, at);
    if (made >= 0) select_track(app, made);
    end_edit(app, made >= 0);
}
void shift_track(App *app, int delta) {
    int t = app->arrange.selected;
    if (t < 0 || t >= app->song.ntracks || !begin_edit(app)) return;
    end_edit(app, arr_shift_depth(&app->song, t, delta));
}
void ungroup_folder(App *app) {
    int t = app->arrange.selected;
    if (t < 0 || t >= app->song.ntracks || !app->song.tracks[t].folder || !begin_edit(app)) return;
    int ok = arr_ungroup_folder(&app->song, t);
    if (ok) select_track(app, t < app->song.ntracks ? t : app->song.ntracks - 1);
    end_edit(app, ok);
}

/* Open or close a folder: part of the view, so it is not an undo step. */
void toggle_folder(App *app, int track) {
    if (track < 0 || track >= app->song.ntracks || !app->song.tracks[track].folder) return;
    app->song.tracks[track].collapsed = !app->song.tracks[track].collapsed;
    arrange_refresh(&app->arrange, &app->song);
    int sel = app->arrange.selected;                                      /* what is selected inside a closed folder is the folder now */
    if (sel >= 0 && sel < app->song.ntracks && !arr_visible(&app->song, sel)) {
        int p = arr_parent(&app->song, sel);
        while (p >= 0 && !arr_visible(&app->song, p)) p = arr_parent(&app->song, p);
        if (p >= 0) { app->arrange.selected = p; arrange_select_none(&app->arrange); }
    }
}
void new_part(App *app) {
    int track = app->arrange.selected;
    if (track < 0 || track >= app->song.ntracks) return;
    if (app->song.tracks[track].audio) { tell_user(app, "An audio track's parts are regions of recorded or imported audio, not blank parts."); return; }
    if (!begin_edit(app)) return;
    int made = arr_new_part(&app->song.tracks[track], app->left_loc, app->right_loc - app->left_loc, "Part");
    if (made >= 0) arrange_select(&app->arrange, &(PartRef){track, made}, 1);
    end_edit(app, made >= 0);
}

/* File > Import Audio: a WAV file becomes a region on the selected audio track at the song position, copied into the project's Audio folder (the song's own temporary
 * one if it has no project yet). Its length is the file's, in ticks by the tempo map there. One undo step. */
/* Put a WAV file in the song as a region: on `track` if that is an audio track (tick < 0: at the song position), else on a new audio track at the end of the list,
 * named after the file. One undo step. */
static void import_audio_at(App *app, const char *path, int track, int tick) {
    if (app->recording) return;
    char name[AUDIO_FILE_MAX];
    const char *err = NULL;
    if (!af_import(app->audio, path, name, sizeof name, &err)) { notice(app, "import", path, err); return; }
    const Wav *w = af_get(app->audio, name);
    if (!w) { notice(app, "import", path, "the file could not be read"); return; }
    if (track >= 0 && (track >= app->song.ntracks || !app->song.tracks[track].audio)) track = -1;
    int start = tick >= 0 ? tick : (int)song_position(app);
    double seconds = (double)wav_frames(w) / (double)wav_rate(w);
    int length = (int)ceil(song_tick_at(&app->song, song_seconds_at(&app->song, start) + seconds) - 1e-9) - start;
    if (length < 1) length = 1;
    char stem[NAME_MAX_LEN];
    snprintf(stem, sizeof stem, "%s", base_name(path));
    char *dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    if (!begin_edit(app)) return;
    int ok = 1;
    if (track < 0) {                                                       /* a track of its own */
        ok = arr_ensure_tracks(&app->song, app->song.ntracks + 1);
        if (ok) {
            track = app->song.ntracks - 1;
            Track *nt = &app->song.tracks[track];
            nt->audio = 1;
            snprintf(nt->name, sizeof nt->name, "%s", stem);
        }
    }
    int made = -1;
    if (ok) {
        Track *t = &app->song.tracks[track];
        if (t->nparts == 0) t->audio_mono = wav_channels(w) == 1;           /* the first file on a track sets whether it is mono or stereo */
        made = arr_new_part(t, start, length, stem);
        if (made >= 0) {
            snprintf(t->parts[made].file, sizeof t->parts[made].file, "%s", name);
            t->parts[made].file_offset_us = 0;
            select_track(app, track);
            arrange_select(&app->arrange, &(PartRef){track, made}, 1);
        }
    }
    end_edit(app, made >= 0);
}
void import_audio_file(App *app, const char *path) { import_audio_at(app, path, -1, -1); }

int app_drop_hover(App *app, int active, int x, int y) {
    if (wm_modal(&app->wm) || app->recording) active = 0;
    int changed = active != app->drop_hover || (active && (x != app->drop_x || y != app->drop_y));
    app->drop_hover = active;
    app->drop_x = x;
    app->drop_y = y;
    return changed;
}

int app_drop_preview(App *app, const char *path) {
    if (!path || !path[0] || !filedialog_is_wav_name(path) || !app->drop_hover) {
        int changed = app->drop_path[0] != 0;
        app->drop_path[0] = 0;
        app->drop_seconds = 0.0;
        return changed;
    }
    if (strcmp(app->drop_path, path) == 0) return 0;
    snprintf(app->drop_path, sizeof app->drop_path, "%s", path);
    app->drop_seconds = 0.0;
    const char *err = NULL;
    Wav *w = wav_open(path, &err);                                          /* (just its header is read: the file is mapped, not loaded) */
    if (w) {
        if (wav_rate(w) > 0) app->drop_seconds = (double)wav_frames(w) / (double)wav_rate(w);
        wav_close(w);
    }
    return 1;
}

void app_drop_file(App *app, const char *path, int x, int y) {
    app->drop_hover = 0;
    app->drop_path[0] = 0;
    app->drop_seconds = 0.0;
    if (wm_modal(&app->wm) || !path || !path[0]) return;
    if (!filedialog_is_wav_name(path)) { app_open_file(app, path); return; }
    int track = -1, tick = -1;
    if (!wm_covers(&app->wm, x, y) && !arrange_drop_at(&app->arrange, &app->song, x, y, &track, &tick)) { track = -1; tick = -1; }
    if (wm_covers(&app->wm, x, y)) { track = -1; tick = -1; }
    import_audio_at(app, path, track, tick);
}

/* A double-click on empty space in a track: a blank part of one bar, starting on the bar line the click is in, but never over
 * a neighbour (it starts where an earlier part ends, and ends where a later one starts). */
void new_part_at(App *app, int track, int tick) {
    if (app->recording || track < 0 || track >= app->song.ntracks || app->song.tracks[track].audio) return;
    BarPos bar;
    song_bar_at(&app->song, tick, &bar);
    int start = bar.bar_start, end = bar.bar_start + bar.bar_ticks;
    const Track *t = &app->song.tracks[track];
    for (int i = 0; i < t->nparts; i++) {
        const Part *q = &t->parts[i];
        if (q->start <= tick && part_end(q) > tick) return;                      /* the click is on a part after all */
        if (part_end(q) > start && part_end(q) <= tick) start = part_end(q);
        if (q->start > tick && q->start < end) end = q->start;
    }
    if (end <= start || !begin_edit(app)) return;
    int made = arr_new_part(&app->song.tracks[track], start, end - start, "Part");
    if (made >= 0) arrange_select(&app->arrange, &(PartRef){track, made}, 1);
    end_edit(app, made >= 0);
}

/* The brush: a part from `start` for `length` ticks (bar to bar, as the stroke made it) on a MIDI track, held clear of the parts there. One undo step. */
void brush_part(App *app, int track, int start, int length) {
    if (app->recording || track < 0 || track >= app->song.ntracks || app->song.tracks[track].audio || app->song.tracks[track].folder || length <= 0) return;
    const Track *t = &app->song.tracks[track];
    for (int i = 0; i < t->nparts; i++) {
        const Part *q = &t->parts[i];
        if (q->start <= start && part_end(q) > start) return;                          /* it began on a part */
        if (q->start > start && q->start < start + length) length = q->start - start;
    }
    if (length <= 0 || !begin_edit(app)) return;
    int made = arr_new_part(&app->song.tracks[track], start, length, "Part");
    if (made >= 0) arrange_select(&app->arrange, &(PartRef){track, made}, 1);
    end_edit(app, made >= 0);
}
void delete_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0 || !begin_edit(app)) return;
    int removed = arr_delete_parts(&app->song, refs, n);
    arrange_select_none(&app->arrange);
    end_edit(app, removed > 0);
}
void copy_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n > 0) clip_copy(&app->clip, &app->song, refs, n);
}
void cut_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    if (app->recording || selected_parts(app, refs, ARR_MAX_SEL + 1) == 0) return;
    copy_parts(app);
    delete_parts(app);
}
void paste_parts(App *app) {
    if (app->clip.n == 0 || app->song.ntracks == 0 || !begin_edit(app)) return;
    PartRef out[ARR_MAX_SEL];
    int n = app->clip.n < ARR_MAX_SEL ? app->clip.n : ARR_MAX_SEL;
    int placed = clip_paste(&app->clip, &app->song, song_position(app), app->arrange.selected, out);
    if (placed > 0) arrange_select(&app->arrange, out, n);
    end_edit(app, placed > 0);
}
void select_all_parts(App *app) {
    PartRef refs[ARR_MAX_SEL];
    int n = 0;
    for (int t = 0; t < app->song.ntracks; t++)
        for (int p = 0; p < app->song.tracks[t].nparts && n < ARR_MAX_SEL; p++) refs[n++] = (PartRef){t, p};
    if (n) arrange_select(&app->arrange, refs, n);
}
void split_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0 || !begin_edit(app)) return;
    end_edit(app, arr_split_parts(&app->song, refs, n, song_position(app)) > 0);
}

/* The Logical editor, step two: the numbers for the operation chosen (the filter, and what the operation needs). */
void ask_logical(App *app, int op) {
    if (op < 0 || op >= LOP_COUNT) return;
    app->logical_op = op;
    const char *amount = logical_op_amount(op);
    static char initial[7][12];
    snprintf(initial[0], sizeof initial[0], "0"); snprintf(initial[1], sizeof initial[1], "127");
    snprintf(initial[2], sizeof initial[2], "1"); snprintf(initial[3], sizeof initial[3], "127");
    snprintf(initial[4], sizeof initial[4], "0"); snprintf(initial[5], sizeof initial[5], "99999");
    snprintf(initial[6], sizeof initial[6], "%d", op == LOP_TRANSPOSE ? 12 : op == LOP_VELOCITY_ADD ? 10 : op == LOP_VELOCITY_SET ? 100 : op == LOP_LENGTH_SET ? app->song.ppqn / 4 : 100);
    PromptField fields[7] = {{"Pitch from:", initial[0], 3}, {"Pitch to:", initial[1], 3}, {"Velocity from:", initial[2], 3}, {"Velocity to:", initial[3], 3},
                             {"Length from:", initial[4], 5}, {"Length to:", initial[5], 5}, {"", initial[6], 5}};
    int n = 6;
    if (amount) { fields[6].label = amount; n = 7; }
    char title[48];
    snprintf(title, sizeof title, "Logical Edit: %s", logical_op_name(op));
    app->editing_tempo = 0;
    app->menubar.open = -1;
    if (wm_add(&app->wm, prompt_fields_new(app->canvas_w, app->canvas_h, title, fields, n, logical_op_signed(op) ? 2 : 1)))
        app->prompt_kind = PK_LOGICAL;
}

static int logical_num(const char *t, int dflt) { return t[0] ? atoi(t) : dflt; }

/* ...and step three: every note of the parts that matches the filter gets the operation, in one undo step. The parts are the one in the editor in front, or else the selected ones. */
static void apply_logical(App *app, char text[][PROMPT_TEXT]) {
    LogicalFilter f;
    f.pitch_lo = logical_num(text[0], 0); f.pitch_hi = logical_num(text[1], 127);
    f.vel_lo = logical_num(text[2], 1); f.vel_hi = logical_num(text[3], 127);
    f.len_lo = logical_num(text[4], 0); f.len_hi = logical_num(text[5], 99999);
    if (f.pitch_lo > f.pitch_hi) { int t = f.pitch_lo; f.pitch_lo = f.pitch_hi; f.pitch_hi = t; }
    if (f.vel_lo > f.vel_hi) { int t = f.vel_lo; f.vel_lo = f.vel_hi; f.vel_hi = t; }
    int op = app->logical_op, amount = logical_op_amount(op) ? atoi(text[6]) : 0;
    PartRef refs[ARR_MAX_SEL + 1];
    int n = 0;
    Panel *top = wm_top(&app->wm);
    if (top && top->kind == PANEL_KEY && top->data) {
        const KeyEdit *k = top->data;
        refs[n++] = (PartRef){k->track, k->part};
    } else n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0) { tell_user(app, "Select a part (or open it in Key Edit) first."); return; }
    if (!begin_edit(app)) return;
    int changed = 0;
    for (int i = 0; i < n; i++) {
        if (refs[i].track < 0 || refs[i].track >= app->song.ntracks || refs[i].part < 0 || refs[i].part >= app->song.tracks[refs[i].track].nparts || app->song.tracks[refs[i].track].audio) continue;
        changed += logical_apply(&app->song.tracks[refs[i].track].parts[refs[i].part], &f, (LogicalOp)op, amount);
    }
    end_edit(app, changed > 0);
    if (changed > 0) wm_song_replaced(&app->wm);                 /* (notes may have gone: the editors forget their selections) */
    else tell_user(app, "No note matched.");
}

/* How long a region's file is, in seconds (0: not there), for the crossfade command. */
static double crossfade_file_seconds(void *ud, const char *name) {
    App *app = ud;
    const Wav *w = app->audio ? af_get(app->audio, name) : NULL;
    return w && wav_rate(w) > 0 ? (double)wav_frames(w) / (double)wav_rate(w) : 0.0;
}
void glue_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n < 2 || !begin_edit(app)) return;
    int absorbed = arr_glue_parts(&app->song, refs, n);
    arrange_select_none(&app->arrange);                       /* the survivors' indices may have shifted */
    end_edit(app, absorbed > 0);
}

/* Drop of a drag on a part's end: change the length of the selected parts, or loop them. */
/* The seam of the selected loops dragged: their patterns are that much longer or shorter (an audio pattern stops at the end of its file). */
void loop_seam_selected(App *app, int dloop) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0) return;
    for (int i = 0; i < n; i++) {
        const Part *q = &app->song.tracks[refs[i].track].parts[refs[i].part];
        int room = part_is_looped(q) ? audio_part_file_ticks(&app->song, app->audio, q) : INT_MAX;
        if (room != INT_MAX && dloop > room - q->loop_len) dloop = room - q->loop_len;
    }
    if (!begin_edit(app)) return;
    int changed = arr_set_loop_len(&app->song, refs, n, dloop);
    end_edit(app, changed > 0);
    audio_refresh(app);
}
void resize_selected_parts(App *app, int dlength, int loop) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0) return;
    if (!loop)                                                       /* an audio region cannot be made longer than its file */
        for (int i = 0; i < n; i++) {
            const Part *q = &app->song.tracks[refs[i].track].parts[refs[i].part];
            int room = audio_part_max_length(&app->song, app->audio, q);
            if (room != INT_MAX && dlength > room - q->length) dlength = room - q->length;
        }
    if (!begin_edit(app)) return;
    int changed = loop ? arr_loop_parts(&app->song, refs, n, dlength) : arr_resize_parts(&app->song, refs, n, dlength);
    end_edit(app, changed > 0);
}
void trim_selected_parts(App *app, int dstart) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0 || !begin_edit(app)) return;
    end_edit(app, arr_trim_parts(&app->song, refs, n, dstart) > 0);
}

/* Part mute is not a structure change: no part moves, so the editors stay open. While playing, the new
 * schedule is built from where the song is, so the change is heard at once. */
void mute_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0 || !begin_edit(app)) return;
    if (arr_mute_parts(&app->song, refs, n, -1) <= 0) app_drop_undo(app);       /* (the undo step marks the song changed: the play carries on with it) */
}
void unloop_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0 || !begin_edit(app)) return;
    end_edit(app, arr_unloop_parts(&app->song, refs, n) > 0);
}

/* Drop of a drag in Arrange: move (or, with Alt, copy) the selected parts. */
void move_selected_parts(App *app, int dtick, int dtrack, int copy) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
    if (n == 0 || !begin_edit(app)) return;
    PartRef merged[ARR_MAX_SEL + 1], plain[ARR_MAX_SEL + 1];
    int nmerged = 0, nplain = 0, done = 0;
    if (copy) {                                                      /* an Alt-drag that lands on another part of a MIDI track: its notes are merged in (Replace mode: over what is there), the source staying */
        for (int i = 0; i < n; i++) {
            int to = refs[i].track + dtrack, target = arr_merge_target(&app->song, refs[i], to, dtick);
            if (target >= 0 && (to != refs[i].track || dtick != 0) && arr_merge_part(&app->song, refs[i], to, target, dtick, app->rec_mode == REC_REPLACE)) { merged[nmerged++] = (PartRef){to, target}; done++; }
            else plain[nplain++] = refs[i];
        }
    } else for (int i = 0; i < n; i++) plain[nplain++] = refs[i];
    int placed = 0;
    PartRef placed_at[ARR_MAX_SEL + 1];
    if (nplain > 0) placed = arr_move_parts(&app->song, plain, nplain, dtick, dtrack, copy, placed_at);
    int total = 0;
    PartRef sel[2 * ARR_MAX_SEL + 2];
    for (int i = 0; i < nmerged; i++) sel[total++] = merged[i];
    if (placed > 0) for (int i = 0; i < nplain; i++) sel[total++] = placed_at[i];
    if (total > 0) arrange_select(&app->arrange, sel, total);
    end_edit(app, placed > 0 || done > 0);
}
void ask_text(App *app, int kind, const char *title, const char *label, const char *initial, int maxlen, int numeric) {
    app->editing_tempo = 0;
    app->menubar.open = -1;
    if (wm_add(&app->wm, prompt_new(app->canvas_w, app->canvas_h, title, label, initial, maxlen, numeric)))
        app->prompt_kind = kind;
}
int primary_part(const App *app, PartRef *out) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = arrange_selection(&app->arrange, &app->song, refs, ARR_MAX_SEL + 1);
    if (n == 0) return 0;
    *out = refs[0];                                           /* the last clicked comes first */
    return 1;
}
void rename_track(App *app) {
    int track = app->arrange.selected;
    if (track < 0 || track >= app->song.ntracks) return;
    app->prompt_track = track;
    ask_text(app, PK_TRACK_NAME, "Rename Track", "Track name:", app->song.tracks[track].name, NAME_MAX_LEN - 1, 0);
}
void edit_channel(App *app) {
    int track = app->arrange.selected;
    if (track < 0 || track >= app->song.ntracks) return;
    char now[8];
    snprintf(now, sizeof now, "%d", app->song.tracks[track].channel + 1);
    app->prompt_track = track;
    ask_text(app, PK_CHANNEL, "Track Channel", "MIDI channel (1-16), for every note on the track:", now, 2, 1);
}
void rename_part(App *app) {
    PartRef ref;
    if (!primary_part(app, &ref)) return;
    app->prompt_track = ref.track;
    app->prompt_part = ref.part;
    ask_text(app, PK_PART_NAME, "Rename Part", "Part name:", app->song.tracks[ref.track].parts[ref.part].name, NAME_MAX_LEN - 1, 0);
}
void repeat_parts(App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    if (selected_parts(app, refs, ARR_MAX_SEL + 1) == 0) return;
    ask_text(app, PK_REPEAT, "Repeat Parts", "Number of copies:", "1", 2, 1);
}
void edit_quantize(App *app) {
    char strength[8], dont[8];
    snprintf(strength, sizeof strength, "%d", app->strength);
    snprintf(dont, sizeof dont, "%d", app->dont_quantize);
    app->editing_tempo = 0;
    app->menubar.open = -1;
    const PromptField fields[] = {
        {"Strength, 0-100 (%):", strength, 3},
        {"Skip notes within (ticks):", dont, 4},
    };
    if (wm_add(&app->wm, prompt_fields_new(app->canvas_w, app->canvas_h, "Edit Quantize", fields, 2, 1)))
        app->prompt_kind = PK_QUANTIZE;
}
void beep_pitch_dialog(App *app) {
    if (app->beep_failed) return;
    char accent[8], normal[8];
    snprintf(accent, sizeof accent, "%d", app->beep_accent_hz);
    snprintf(normal, sizeof normal, "%d", app->beep_normal_hz);
    app->editing_tempo = 0;
    app->menubar.open = -1;
    if (wm_add(&app->wm, prompt2_new(app->canvas_w, app->canvas_h, "Beep Pitch",
                                     "First beat of a bar (Hz, 100-8000):", accent, 4,
                                     "Other beats (Hz, 100-8000):", normal, 4)))
        app->prompt_kind = PK_BEEP;
}

/* The book's Metronome box: the MIDI click's channel and its notes and velocities. The fields are laid out
 * two to a row, the accent pair first. */
void metronome_dialog(App *app) {
    char accent_note[4], accent_vel[4], note[4], vel[4], channel[4];
    snprintf(accent_note, sizeof accent_note, "%d", app->click.accent_note);
    snprintf(accent_vel, sizeof accent_vel, "%d", app->click.accent_velocity);
    snprintf(note, sizeof note, "%d", app->click.note);
    snprintf(vel, sizeof vel, "%d", app->click.velocity);
    snprintf(channel, sizeof channel, "%d", app->click.channel + 1);
    const PromptField fields[] = {
        {"Accent note (0-127):", accent_note, 3},
        {"Accent vel (1-127):", accent_vel, 3},
        {"Other note (0-127):", note, 3},
        {"Other vel (1-127):", vel, 3},
        {"MIDI channel (1-16):", channel, 2},
    };
    app->editing_tempo = 0;
    app->menubar.open = -1;
    if (wm_add(&app->wm, prompt_fields_new(app->canvas_w, app->canvas_h, "Metronome", fields, 5, 1)))
        app->prompt_kind = PK_METRONOME;
}
void preferences_dialog(App *app) {
    app->editing_tempo = 0;
    app->menubar.open = -1;
    PrefsValues now;
    memset(&now, 0, sizeof now);
    now.tips = app->tips.enabled;
    now.remember_zoom = app->prefs.remember_zoom;
    now.reverse_scroll = app->prefs.reverse_scroll;
    now.play_last = app->prefs.play_last;
    now.play_selection = app->prefs.play_selection;
    now.vsync = app->prefs.vsync;
    now.autosave_minutes = app->prefs.autosave_minutes;
    now.rec_offset_ms = app->prefs.rec_offset_ms;
    snprintf(now.audio_device, sizeof now.audio_device, "%s", app->prefs.audio_device);
    snprintf(now.audio_input, sizeof now.audio_input, "%s", app->prefs.audio_input);
    now.audio_frames = app->prefs.audio_frames;
    now.audio_available = app->audio_configure != NULL && !app->beep_failed;
    if (now.audio_available && app->audio_count && app->audio_name) {
        int n = app->audio_count(app->audio_ud);
        for (int i = 0; i < n && now.ndevices < PREFS_DEVICES_MAX; i++) {
            const char *name = app->audio_name(app->audio_ud, i);
            if (name && name[0]) snprintf(now.devices[now.ndevices++], sizeof now.devices[0], "%s", name);
        }
    }
    if (now.audio_available && app->audio_in_count && app->audio_in_name) {
        int n = app->audio_in_count(app->audio_ud);
        for (int i = 0; i < n && now.ninputs < PREFS_DEVICES_MAX; i++) {
            const char *name = app->audio_in_name(app->audio_ud, i);
            if (name && name[0]) snprintf(now.inputs[now.ninputs++], sizeof now.inputs[0], "%s", name);
        }
    }
    wm_add(&app->wm, prefsdialog_new(app->canvas_w, app->canvas_h, &now));
}
void keys_dialog(App *app) {
    app->editing_tempo = 0;
    app->menubar.open = -1;
    wm_add(&app->wm, keysdialog_new(app->canvas_w, app->canvas_h, &app->keys, &app->keysets));
}
void apply_prompt(App *app, char text[PROMPT_MAX_FIELDS][PROMPT_TEXT]) {                       /* (not const: a pointer to an array of const is not what gcc takes for one of char) */
    int track = app->prompt_track, part = app->prompt_part;
    switch (app->prompt_kind) {
    case PK_TRACK_NAME:
        if (track < 0 || track >= app->song.ntracks || strcmp(app->song.tracks[track].name, text[0]) == 0 || !begin_edit(app)) break;
        snprintf(app->song.tracks[track].name, NAME_MAX_LEN, "%s", text[0]);
        break;
    case PK_PART_NAME:
        if (track < 0 || track >= app->song.ntracks || part < 0 || part >= app->song.tracks[track].nparts) break;
        if (strcmp(app->song.tracks[track].parts[part].name, text[0]) == 0 || !begin_edit(app)) break;
        snprintf(app->song.tracks[track].parts[part].name, NAME_MAX_LEN, "%s", text[0]);
        break;
    case PK_CHANNEL: {
        int channel = atoi(text[0]);
        if (channel < 1) channel = 1;
        if (channel > 16) channel = 16;
        if (track < 0 || track >= app->song.ntracks || app->song.tracks[track].channel == channel - 1 || !begin_edit(app)) break;
        arr_set_track_channel(&app->song.tracks[track], channel - 1);
        break;
    }
    case PK_BEEP: {
        int accent = atoi(text[0]), normal = atoi(text[1]);
        app->beep_accent_hz = accent < 100 ? 100 : accent > 8000 ? 8000 : accent;
        app->beep_normal_hz = normal < 100 ? 100 : normal > 8000 ? 8000 : normal;
        if (app->beep_pitch) app->beep_pitch(app->beep_ud, app->beep_accent_hz, app->beep_normal_hz);
        if (app->beep_sink) {                               /* let the new pitch be heard: one of each, as a bar starts */
            const uint8_t high[3] = {0x99, 76, 112};
            app->beep_sink(app->beep_ud, high, 3);
        }
        break;
    }
    case PK_METRONOME: {
        int channel = atoi(text[4]), accent_note = atoi(text[0]), accent_vel = atoi(text[1]);
        int note = atoi(text[2]), vel = atoi(text[3]);
        app->click.channel = channel < 1 ? 0 : channel > 16 ? 15 : channel - 1;
        app->click.accent_note = accent_note < 0 ? 0 : accent_note > 127 ? 127 : accent_note;
        app->click.accent_velocity = accent_vel < 1 ? 1 : accent_vel > 127 ? 127 : accent_vel;
        app->click.note = note < 0 ? 0 : note > 127 ? 127 : note;
        app->click.velocity = vel < 1 ? 1 : vel > 127 ? 127 : vel;
        carry_on(app);                                                    /* the click that is playing takes the new notes */
        break;
    }
    case PK_QUANTIZE: {
        int strength = atoi(text[0]), dont = atoi(text[1]);
        if (strength < 0) strength = 0;
        if (strength > 100) strength = 100;
        if (dont < 0) dont = 0;
        if (dont > app->song.ppqn * 4) dont = app->song.ppqn * 4;     /* more than a bar means "never quantize" */
        app->strength = strength;                                    /* settings, not song data: no undo step */
        app->dont_quantize = dont;
        break;
    }
    case PK_MARKER: marker_apply(app, text[0]); break;
    case PK_LANE_CC: {
        Panel *top = NULL;
        for (Panel *q = wm_find(&app->wm, PANEL_KEY); q; q = NULL)           /* the one the question was asked from, if it is still open */
            top = editor_edits(q, app->prompt_track, app->prompt_part) ? q : NULL;
        int v = atoi(text[0]);
        if (top) keyedit_set_lane(top, (Lane){LANE_CONTROLLER, v < 0 ? 0 : v > 127 ? 127 : v});
        break;
    }
    case PK_CLIP_GAIN: {                                                       /* "-3.5", "+2", "6" or "-inf", in dB: every selected audio clip gets it, one undo step */
        int tenths;
        if (strncasecmp(text[0], "-inf", 4) == 0) tenths = CLIP_GAIN_MIN;
        else {
            char *end = NULL;
            double db = strtod(text[0], &end);
            if (end == text[0]) { tell_user(app, "Type the gain as a number of decibels, like -3.5 or +2."); break; }
            tenths = (int)lround(db * 10.0);
            if (tenths < CLIP_GAIN_MIN) tenths = CLIP_GAIN_MIN;
            if (tenths > CLIP_GAIN_MAX) tenths = CLIP_GAIN_MAX;
        }
        set_clip_gain(app, tenths);
        break;
    }
    case PK_TRACK_DELAY: {
        int v = atoi(text[0]);
        edit_map(app, track_delay_fn, &(SwingEdit){track, v < -500 ? 500 : v > 500 ? -500 : -v});   /* (shown as later = plus; stored as how early the MIDI goes) */
        break;
    }
    case PK_LOGICAL: apply_logical(app, text); break;
    case PK_CROSSFADE: {
        PartRef refs[ARR_MAX_SEL + 1];
        int n = selected_parts(app, refs, ARR_MAX_SEL + 1);
        if (n < 2 || !begin_edit(app)) break;
        int pairs = arr_crossfade_touching(&app->song, refs, n, atoi(text[0]) * 1000, crossfade_file_seconds, app);
        end_edit(app, pairs > 0);
        if (pairs > 0) audio_refresh(app);
        else tell_user(app, "No two of the selected audio regions touch, end to start, on the same track.");
        break;
    }
    case PK_AUDIO_DELAY: {
        int v = atoi(text[0]);
        edit_map(app, audio_delay_fn, &(SwingEdit){track, v < -500 ? -500 : v > 500 ? 500 : v});
        audio_refresh(app);
        break;
    }
    case PK_TRACK_SWING: {
        int v = atoi(text[0]);
        if (v != 0) v = v < SWING_MIN ? SWING_MIN : v > SWING_MAX ? SWING_MAX : v;        /* 0 or a real amount; 1-49 become straight (50) */
        edit_map(app, track_swing_fn, &(SwingEdit){track, v});
        break;
    }
    case PK_REPEAT: {
        PartRef refs[ARR_MAX_SEL + 1];
        int n = selected_parts(app, refs, ARR_MAX_SEL + 1), copies = atoi(text[0]);
        if (copies < 1) copies = 1;
        if (n == 0 || !begin_edit(app)) break;
        end_edit(app, arr_repeat_parts(&app->song, refs, n, copies) > 0);
        break;
    }
    case PK_TEMPO_CHANGE: apply_tempo_prompt(app, text); break;
    case PK_PART_POSITION: apply_part_position(app, text); break;
    default: apply_drum_prompt(app, text); break;
    }
}
void undo_redo(App *app, int redo) {
    touch_finish_all(app, song_position(app));                  /* (automation being written is made part of the song first: it is what Undo would take back) */
    int carry_on = app->player.playing && !app->recording;      /* a song that plays carries on with the old or new one, as an edit would */
    if (!carry_on) stop(app, 0);
    unsigned char arms[MTK_MAX_TRACKS], params[MTK_MAX_TRACKS], lanes[MTK_MAX_TRACKS];                         /* which audio tracks are armed is not part of the song's history: it is carried across */
    int narms = app->song.ntracks < MTK_MAX_TRACKS ? app->song.ntracks : MTK_MAX_TRACKS;
    for (int i = 0; i < narms; i++) { arms[i] = (unsigned char)(app->song.tracks[i].rec_arm != 0); params[i] = (unsigned char)app->song.tracks[i].auto_param; lanes[i] = (unsigned char)app->song.tracks[i].midi_lane; }
    int ok = redo ? history_redo(&app->history, &app->song) : history_undo(&app->history, &app->song);
    if (ok) for (int i = 0; i < narms && i < app->song.ntracks; i++) app->song.tracks[i].rec_arm = (app->song.tracks[i].audio || app->prefs.multirecord) && arms[i];
    if (ok) for (int i = 0; i < narms && i < app->song.ntracks; i++) { app->song.tracks[i].auto_param = params[i]; app->song.tracks[i].midi_lane = lanes[i]; }
    if (ok) for (int i = 0; i < app->song.ntracks; i++) app->song.tracks[i].auto_live = 0;
    if (ok && carry_on) app->live_dirty = 1;
    if (ok) {                        /* the song object was replaced: panels' selections mean nothing now */
        arrange_song_replaced(&app->arrange);
        wm_song_replaced(&app->wm);
        wm_prune(&app->wm, app);
    }
}

/* Every edit takes an undo step first, so that is where a song that is playing learns it is about to change: the transport carries on with
 * the new song a moment later (live_sync). A step that is dropped because nothing changed takes that back. */
int app_push_undo(App *app) {
    int ok = history_push(&app->history, &app->song);
    app->live_prev_dirty = app->live_dirty;
    if (ok && app->player.playing && !app->recording) app->live_dirty = 1;
    return ok;
}
void app_drop_undo(App *app) {
    history_drop_last(&app->history);
    app->live_dirty = app->live_prev_dirty;
}

/* New windows cascade from a starting corner and are sized to fit the canvas. */
static Rect window_rect(const App *app, int x, int y, int w, int h) {
    int n = app->wm.n;
    int step = 16 * (n > 8 ? 8 : n);
    int maxw = app->canvas_w - 16, maxh = app->canvas_h - MENU_BAR_H - 12;
    if (w > maxw) w = maxw;
    if (h > maxh) h = maxh;
    x += step;
    y += step;
    if (x + w > app->canvas_w - 4) x = app->canvas_w - 4 - w;
    if (y + h > app->canvas_h - 4) y = app->canvas_h - 4 - h;
    if (x < 4) x = 4;
    if (y < MENU_BAR_H + 4) y = MENU_BAR_H + 4;
    return rect_make(x, y, w, h);
}

static int part_exists(const App *app, int track, int part) {
    return track >= 0 && track < app->song.ntracks && part >= 0 && part < app->song.tracks[track].nparts;
}

static int raise_existing(App *app, int kind, int track, int part) {
    for (int i = 0; i < app->wm.n; i++) {
        Panel *p = app->wm.panels[i];
        if (p->kind == kind && editor_edits(p, track, part)) { wm_raise(&app->wm, p); return 1; }
    }
    return 0;
}
void app_open_key_edit(App *app, int track, int part) {
    if (!part_exists(app, track, part) || raise_existing(app, PANEL_KEY, track, part)) return;
    wm_add(&app->wm, keyedit_new(window_rect(app, 120, 60, 700, 520), track, part));
}
void app_open_drum_edit(App *app, int track, int part) {
    if (!part_exists(app, track, part) || raise_existing(app, PANEL_DRUM, track, part)) return;
    wm_add(&app->wm, drumedit_new(window_rect(app, 90, 50, 840, 560), track, part));
}
void app_open_list_edit(App *app) {
    Panel *existing = wm_find(&app->wm, PANEL_LIST);
    if (existing) { wm_raise(&app->wm, existing); return; }
    wm_add(&app->wm, listedit_new(window_rect(app, 70, 40, 780, 580)));
}
void app_open_master(App *app) {
    Panel *existing = wm_find(&app->wm, PANEL_MASTER);
    if (existing) { wm_raise(&app->wm, existing); return; }
    wm_add(&app->wm, masteredit_new(window_rect(app, 130, 90, 300, 240)));
}
void app_open_mixer(App *app) {
    Panel *existing = wm_find(&app->wm, PANEL_MIXER);
    if (existing) { wm_raise(&app->wm, existing); return; }
    int strips[256], n = mixeredit_strips(&app->song, strips, 256);
    int w = n * 62 + 2;
    wm_add(&app->wm, mixeredit_new(window_rect(app, 90, 50, w < 200 ? 200 : w > 760 ? 760 : w, 330)));
}
void app_open_inspector(App *app) {
    Panel *existing = wm_find(&app->wm, PANEL_INSPECTOR);
    if (existing) { wm_raise(&app->wm, existing); return; }
    wm_add(&app->wm, inspector_new(window_rect(app, 180, 110, INSP_COL_PART + INSP_CELL_W + 24, INSP_HEADER_H + PP_COUNT * INSP_ROW_H + 40)));
}

/* The part an editor opened from the menu should show: the selected one, else the
 * first part of the selected track. */
void selected_part(const App *app, int *track, int *part) {
    *track = app->arrange.selected;
    *part = app->arrange.selected_part >= 0 ? app->arrange.selected_part : 0;
}
