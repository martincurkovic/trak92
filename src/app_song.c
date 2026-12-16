/* Song-level edits of the App: tempo changes, a track's and a part's play parameters, Part Info (the filter, and a part's start and end typed), and time signature changes. */
#include "app_internal.h"

/* the functions of this file, so that each may be used before it is defined */
static int do_tempo_edit(Song *s, const TempoEdit *e);
static int region_edit_fn(Song *s, const void *arg);
static int tempo_edit_fn(Song *s, const void *arg);
static int param_edit_fn(Song *s, const void *arg);
static void audition_patch(App *app, int track, int part);
static int filter_edit_fn(Song *s, const void *arg);
static int position_edit_fn(Song *s, const void *arg);
static int ticks_of(const Song *s, int bar, int beat, int tick);


/* The change itself, on a song. 0 if it asks for something that cannot be done, or changes nothing worth an undo step. */
static int do_tempo_edit(Song *s, const TempoEdit *e) {
    switch (e->op) {
    case TE_SEGMENT: {                                       /* the typed tempo: the change in force at that tick */
        s->tempos[song_tempo_index_at(s, e->tick)].bpm = tempo_clamp(e->bpm);
        return 1;
    }
    case TE_ADD: return song_set_tempo(s, e->tick, e->bpm);
    case TE_EDIT: {
        if (e->index < 0 || e->index >= s->ntempos) return 0;
        int ramp = e->ramp < 0 ? s->tempos[e->index].ramp : e->ramp != 0;
        if (e->index + 1 >= s->ntempos && e->ramp >= 0) ramp = s->tempos[e->index].ramp;   /* the last change has nothing to glide to */
        if (e->index == 0) {
            if (s->tempos[0].bpm == tempo_clamp(e->bpm) && s->tempos[0].ramp == ramp) return 0;
            s->tempos[0].bpm = tempo_clamp(e->bpm);
            s->tempos[0].ramp = ramp;
            return 1;
        }
        if (s->tempos[e->index].tick == e->tick && s->tempos[e->index].bpm == tempo_clamp(e->bpm) && s->tempos[e->index].ramp == ramp) return 0;
        if (!song_remove_tempo(s, e->index) || !song_set_tempo(s, e->tick, e->bpm)) return 0;     /* moved: out, and in at its new place, gliding as it did */
        song_set_tempo_ramp(s, song_tempo_index_at(s, e->tick), ramp);
        return 1;
    }
    case TE_DELETE: return song_remove_tempo(s, e->index);
    case TE_DELETE_SET: {                                      /* several at once, from the last so the indices hold; the first is never taken */
        int removed = 0;
        for (int k = 0; k < e->nset; k++) {                      /* (ascending in, so descending out) */
            int i = e->set[e->nset - 1 - k];
            if (i >= 1 && i < s->ntempos && song_remove_tempo(s, i)) removed++;
        }
        return removed > 0;
    }
    default: return 0;
    }
}
int edit_map(App *app, MapEdit fn, const void *arg) {
    if (app->recording) return 0;
    int ok = app_push_undo(app);                    /* a song that plays carries on with the change (where a track plays and how late it sounds included) */
    if (ok && !fn(&app->song, arg)) { app_drop_undo(app); ok = 0; }
    return ok;
}
static int region_edit_fn(Song *s, const void *arg) {
    const RegionEdit *e = arg;
    PartRef ref = {e->track, e->part};
    int changed = 0;
    if (e->dlength) changed += arr_resize_parts(s, &ref, 1, e->dlength) > 0;          /* the end first: a start trim shortens by what it cuts */
    if (e->dstart) changed += arr_trim_parts(s, &ref, 1, e->dstart) > 0;
    return changed;
}
int app_edit_region(App *app, int track, int part, int dstart, int dlength) {
    if (track < 0 || track >= app->song.ntracks || part < 0 || part >= app->song.tracks[track].nparts) return 0;
    return edit_map(app, region_edit_fn, &(RegionEdit){track, part, dstart, dlength});
}

static int tempo_edit_fn(Song *s, const void *arg) { return do_tempo_edit(s, arg); }
int edit_tempo_map(App *app, const TempoEdit *e) { return edit_map(app, tempo_edit_fn, e); }

int app_commit_tempo(App *app, const char *text) {
    if (app->recording || !text || !text[0] || app->song.ntempos == 0) return 0;
    char *end = NULL;
    double bpm = strtod(text, &end);
    if (end == text || *end != 0) return 0;                  /* "nonsense", "1.2.3", "" */
    /* The Tempo field shows the tempo where the song is, so what is typed changes that one. */
    return edit_tempo_map(app, &(TempoEdit){TE_SEGMENT, 0, song_position(app), bpm, -1, NULL, 0});
}
void app_tempo_prompt(App *app, int index) {
    const Song *s = &app->song;
    if (app->recording || index >= s->ntempos) return;
    int tick = index >= 0 ? s->tempos[index].tick : song_position(app);
    BarPos at;
    song_bar_at(s, tick, &at);
    char bar_text[12], beat_text[4], tempo_text[16];
    snprintf(bar_text, sizeof bar_text, "%d", at.bar + 1);
    snprintf(beat_text, sizeof beat_text, "%d", at.beat + 1);
    snprintf(tempo_text, sizeof tempo_text, "%.2f", index >= 0 ? s->tempos[index].bpm : song_bpm_at(s, tick));
    app->editing_tempo = 0;
    app->menubar.open = -1;
    app->prompt_track = index;
    PromptField fields[4];
    int n = 0;
    char ramp_text[2] = {index >= 0 && s->tempos[index].ramp ? '1' : '0', 0};
    if (index != 0) {                                        /* the first change is always at the very start */
        fields[n++] = (PromptField){"Bar:", bar_text, 5};
        fields[n++] = (PromptField){"Beat:", beat_text, 2};
    }
    fields[n++] = (PromptField){index == 0 ? "Tempo at the start (20-300):" : "Tempo (20-300):", tempo_text, 6};
    if (index >= 0 && index + 1 < s->ntempos) fields[n++] = (PromptField){"Glide to the next (1 yes, 0 jump):", ramp_text, 1};    /* the last change has nothing to glide to */
    if (wm_add(&app->wm, prompt_fields_new(app->canvas_w, app->canvas_h, index < 0 ? "Add Tempo Change" : "Tempo Change",
                                           fields, n, 0)))
        app->prompt_kind = PK_TEMPO_CHANGE;
}
void apply_tempo_prompt(App *app, char text[PROMPT_MAX_FIELDS][PROMPT_TEXT]) {
    int index = app->prompt_track;
    const char *tempo_text = index == 0 ? text[0] : text[2];
    int ramp = -1;
    if (index >= 0 && index + 1 < app->song.ntempos) ramp = text[index == 0 ? 1 : 3][0] == '1';       /* (the glide field follows the tempo) */
    char *end = NULL;
    double bpm = strtod(tempo_text, &end);
    if (end == tempo_text || *end != 0) return;              /* not a number: nothing changes */
    if (index == 0) { edit_tempo_map(app, &(TempoEdit){TE_EDIT, 0, 0, bpm, ramp, NULL, 0}); return; }
    int bar = atoi(text[0]), beat = atoi(text[1]);
    if (bar < 1) bar = 1;
    if (bar > 99999) bar = 99999;
    BarPos in_bar;
    song_bar_at(&app->song, song_bar_start(&app->song, bar - 1), &in_bar);
    if (beat < 1) beat = 1;
    if (beat > in_bar.num) beat = in_bar.num;                    /* the last beat of that bar */
    int tick = in_bar.bar_start + (beat - 1) * in_bar.beat_ticks;
    if (index > 0 && tick == 0) { tell_user(app, "The first tempo is the one at the very start: edit that one instead."); return; }
    edit_tempo_map(app, &(TempoEdit){index < 0 ? TE_ADD : TE_EDIT, index, tick, bpm, ramp, NULL, 0});
}

/* A change made in the tempo lane: index -1 adds one at `tick`, otherwise change `index` goes to `tick` and `bpm` (the first stays at the start). */
int app_set_tempo_point(App *app, int index, int tick, double bpm) {
    if (app->recording) return 0;
    if (index < 0 && tick == 0) index = 0;
    if (index == 0) tick = 0;
    return edit_tempo_map(app, &(TempoEdit){index < 0 ? TE_ADD : TE_EDIT, index, tick, bpm, -1, NULL, 0});
}
void app_delete_tempos(App *app, const int *indices, int n) {
    if (app->recording || n <= 0) return;
    edit_tempo_map(app, &(TempoEdit){TE_DELETE_SET, 0, 0, 0, -1, indices, n});
}
void app_delete_tempo(App *app, int index) {
    if (index < 1) return;                                   /* the song always starts with a tempo */
    edit_tempo_map(app, &(TempoEdit){TE_DELETE, index, 0, 0, -1, NULL, 0});
}

static int param_edit_fn(Song *s, const void *arg) {
    const ParamEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks) return 0;
    Track *t = &s->tracks[e->track];
    PlayParams *set = &t->play;
    if (e->part >= 0) {
        if (e->part >= t->nparts) return 0;
        set = &t->parts[e->part].play;
    }
    return playparam_set(set, e->which, e->value, s->ppqn);          /* 0, so no undo step, when nothing changes */
}

/* Bank, Program and Volume are heard as they are chosen (the book: so a patch can be picked by ear): what the part (or track)
 * sends at its start goes to the output at once. */
void app_preview_stop(App *app) {
    if (!app->preview_on) return;
    app->preview_on = 0;
    send_on_track(app, app->preview_track, (uint8_t[]){(uint8_t)(0x80 | app->preview_channel), (uint8_t)app->preview_pitch, 0}, 3);
}

void app_preview_note(App *app, int track, int part, int pitch) {
    app_preview_stop(app);
    if (!app->player.sink || track < 0 || track >= app->song.ntracks || pitch < 0 || pitch > 127) return;
    const Track *t = &app->song.tracks[track];
    int channel = t->channel;
    if (part >= 0 && part < t->nparts && t->parts[part].nnotes > 0) channel = t->parts[part].notes[0].channel;
    Event e = {0, 3, {(uint8_t)(0x90 | (channel & 15)), (uint8_t)pitch, (uint8_t)(app->new_velocity > 0 ? app->new_velocity : 80)}};
    if (t->drum) drum_map_apply(&app->song.drum_map, &e);
    send_on_track(app, track, e.b, 3);
    app->preview_track = track;
    app->preview_on = 1;
    app->preview_pitch = e.b[1];
    app->preview_channel = e.b[0] & 15;
}

static void audition_patch(App *app, int track, int part) {
    if (!app->player.sink) return;
    Event ev[64];
    int n = song_patch_events(&app->song, track, part, ev, 64);
    for (int i = 0; i < n; i++) send_on_track(app, track, ev[i].b, ev[i].len);
}
void app_mix_set(App *app, int track, int which, int value, int first) {
    if (app->recording || track < 0 || track >= app->song.ntracks || (which != PP_VOLUME && which != PP_PAN) || value < 0) return;
    if (first && !history_push(&app->history, &app->song)) return;
    Track *t = &app->song.tracks[track];
    if (!playparam_set(&t->play, which, value, app->song.ppqn) && !first) return;
    value = value > 127 ? 127 : value;
    uint8_t msg[3] = {(uint8_t)(0xB0 | (t->channel & 15)), (uint8_t)(which == PP_PAN ? 10 : 7), (uint8_t)value};          /* heard at once, on the track's own output */
    send_on_track(app, track, msg, 3);
    if (app->player.playing && !app->recording) { app->live_dirty = 1; app->live_last = 0; }
}

void app_mix_button(App *app, int track, int solo) {
    if (app->recording) return;
    if (solo) toggle_solo(app, track); else toggle_mute(app, track);
}

void app_set_play_param(App *app, int track, int part, int which, int value) {
    if (edit_map(app, param_edit_fn, &(ParamEdit){track, part, which, value}) && which >= PP_BANK) audition_patch(app, track, part);
}

/* Freeze Play Parameters: what the selected parts play, with their parameters and their track's, becomes what they hold. With
 * no part selected, every part of the selected track. */
int freeze_scope_has_params(const App *app) {
    PartRef refs[ARR_MAX_SEL + 1];
    int n = arrange_selection(&app->arrange, &app->song, refs, ARR_MAX_SEL + 1);
    if (n == 0) {
        int t = app->arrange.selected;
        if (t < 0 || t >= app->song.ntracks) return 0;
        if (!playparams_neutral(&app->song.tracks[t].play)) return 1;
        for (int i = 0; i < app->song.tracks[t].nparts; i++) if (!playparams_neutral(&app->song.tracks[t].parts[i].play)) return 1;
        return 0;
    }
    for (int i = 0; i < n; i++) {
        const Track *t = &app->song.tracks[refs[i].track];
        if (!playparams_neutral(&t->play) || !playparams_neutral(&t->parts[refs[i].part].play)) return 1;
    }
    return 0;
}
void freeze_play(App *app) {
    if (app->recording || !freeze_scope_has_params(app)) return;
    PartRef refs[ARR_MAX_SEL + 1];
    int n = arrange_selection(&app->arrange, &app->song, refs, ARR_MAX_SEL + 1);
    if (!begin_edit(app)) return;
    int changed = 0, failed = 0;
    if (n == 0) {
        int r = playparams_freeze(&app->song, app->arrange.selected, NULL, 0);
        if (r < 0) failed = 1; else changed += r;
    }
    for (int i = 0; i < n; i++) {                                   /* each track once, with all its selected parts */
        int track = refs[i].track, seen = 0;
        for (int k = 0; k < i; k++) if (refs[k].track == track) seen = 1;
        if (seen) continue;
        int parts[ARR_MAX_SEL + 1], np = 0;
        for (int k = 0; k < n; k++) if (refs[k].track == track) parts[np++] = refs[k].part;
        int r = playparams_freeze(&app->song, track, parts, np);
        if (r < 0) failed = 1; else changed += r;
    }
    end_edit(app, changed > 0);
    if (failed) tell_user(app, "Out of memory: some parts could not be frozen.");
}

static int filter_edit_fn(Song *s, const void *arg) {
    const FilterEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || e->part < 0 || e->part >= s->tracks[e->track].nparts) return 0;
    Part *p = &s->tracks[e->track].parts[e->part];
    if (memcmp(&p->filter, &e->filter, sizeof p->filter) == 0) return 0;
    p->filter = e->filter;
    return 1;
}
void apply_part_filter(App *app, const PartFilter *filter) {
    edit_map(app, filter_edit_fn, &(FilterEdit){app->prompt_track, app->prompt_part, *filter});
}
void part_info(App *app) {
    PartRef ref;
    if (app->recording || !primary_part(app, &ref)) return;
    const Part *p = &app->song.tracks[ref.track].parts[ref.part];
    app->editing_tempo = 0;
    app->menubar.open = -1;
    app->prompt_track = ref.track;
    app->prompt_part = ref.part;
    wm_add(&app->wm, partinfo_new(app->canvas_w, app->canvas_h, p->name, &p->filter));
}

static int position_edit_fn(Song *s, const void *arg) {
    const PositionEdit *e = arg;
    if (e->track < 0 || e->track >= s->ntracks || e->part < 0 || e->part >= s->tracks[e->track].nparts) return 0;
    Part *p = &s->tracks[e->track].parts[e->part];
    if (p->start == e->start && p->length == e->length) return 0;
    p->start = e->start;
    p->length = e->length;
    return 1;
}

/* A part's start and end as bar, beat and tick (all from the song's own bars), typed. */
void part_position(App *app) {
    PartRef ref;
    if (app->recording || !primary_part(app, &ref)) return;
    const Part *p = &app->song.tracks[ref.track].parts[ref.part];
    BarPos a, b;
    song_bar_at(&app->song, p->start, &a);
    song_bar_at(&app->song, part_end(p), &b);
    char v[6][12];
    snprintf(v[0], sizeof v[0], "%d", a.bar + 1); snprintf(v[1], sizeof v[1], "%d", a.beat + 1); snprintf(v[2], sizeof v[2], "%d", a.tick);
    snprintf(v[3], sizeof v[3], "%d", b.bar + 1); snprintf(v[4], sizeof v[4], "%d", b.beat + 1); snprintf(v[5], sizeof v[5], "%d", b.tick);
    const PromptField fields[] = {
        {"Start bar:", v[0], 5}, {"End bar:", v[3], 5},
        {"Start beat:", v[1], 2}, {"End beat:", v[4], 2},
        {"Start tick:", v[2], 4}, {"End tick:", v[5], 4},
    };
    app->editing_tempo = 0;
    app->menubar.open = -1;
    app->prompt_track = ref.track;
    app->prompt_part = ref.part;
    if (wm_add(&app->wm, prompt_fields_new(app->canvas_w, app->canvas_h, "Part Position", fields, 6, 1)))
        app->prompt_kind = PK_PART_POSITION;
}

/* bar, beat and tick (1-based bar and beat) to a tick, with beat and tick brought inside their bar and beat. */
static int ticks_of(const Song *s, int bar, int beat, int tick) {
    BarPos in_bar;
    if (bar < 1) bar = 1;
    if (bar > 99999) bar = 99999;
    song_bar_at(s, song_bar_start(s, bar - 1), &in_bar);
    if (beat < 1) beat = 1;
    if (beat > in_bar.num) beat = in_bar.num;
    if (tick < 0) tick = 0;
    if (tick >= in_bar.beat_ticks) tick = in_bar.beat_ticks - 1;
    return in_bar.bar_start + (beat - 1) * in_bar.beat_ticks + tick;
}
void apply_part_position(App *app, char text[PROMPT_MAX_FIELDS][PROMPT_TEXT]) {
    int start = ticks_of(&app->song, atoi(text[0]), atoi(text[2]), atoi(text[4]));
    int end = ticks_of(&app->song, atoi(text[1]), atoi(text[3]), atoi(text[5]));
    if (end <= start) { tell_user(app, "A part must end after it starts."); return; }
    if (app->prompt_track >= 0 && app->prompt_track < app->song.ntracks && app->prompt_part >= 0 && app->prompt_part < app->song.tracks[app->prompt_track].nparts) {
        Part moved = app->song.tracks[app->prompt_track].parts[app->prompt_part];          /* an audio region ends where its file does, if it is moved to start here */
        moved.start = start;
        int room = audio_part_max_length(&app->song, app->audio, &moved);
        if (room != INT_MAX && end - start > room) end = start + room;
    }
    edit_map(app, position_edit_fn, &(PositionEdit){app->prompt_track, app->prompt_part, start, end - start});
}
int do_sig_edit(Song *s, const void *arg) {
    const SigEdit *e = arg;
    if (e->op == SE_DELETE) return song_remove_signature(s, e->index);
    int have = song_sig_index_at(s, e->bar);
    int exact = have >= 0 && s->sigs[have].bar == e->bar;                    /* one already starts at this bar */
    if (e->index <= 0 && e->bar == 0) {                                       /* the song's opening signature */
        if (s->nsigs == 0 ? (e->num == 4 && e->den == 4) : (s->sigs[0].num == e->num && s->sigs[0].den == e->den)) return 0;
        return song_set_signature(s, 0, e->num, e->den);
    }
    if (e->index > 0) {                                                      /* an existing one, perhaps moved */
        if (e->index >= s->nsigs) return 0;
        if (s->sigs[e->index].bar == e->bar && s->sigs[e->index].num == e->num && s->sigs[e->index].den == e->den) return 0;
        return song_remove_signature(s, e->index) && song_set_signature(s, e->bar, e->num, e->den);
    }
    if (exact && s->sigs[have].num == e->num && s->sigs[have].den == e->den) return 0;      /* nothing new */
    return song_set_signature(s, e->bar, e->num, e->den);
}
void app_signature_prompt(App *app, int index) { signature_prompt(app, index, -1); }

/* index >= 0 edits that change; -1 adds one, at `at_bar` (0-based) or, if that is negative, where the song position is. */
void signature_prompt(App *app, int index, int at_bar) {
    const Song *s = &app->song;
    if (app->recording || index >= s->nsigs) return;
    BarPos at;
    song_bar_at(s, at_bar >= 0 ? song_bar_start(s, at_bar) : song_position(app), &at);
    int bar = index >= 0 ? s->sigs[index].bar : at.bar;
    int num = index >= 0 ? s->sigs[index].num : at.num, den = index >= 0 ? s->sigs[index].den : at.den;
    app->editing_tempo = 0;
    app->menubar.open = -1;
    app->prompt_track = index;
    wm_add(&app->wm, sigdialog_new(app->canvas_w, app->canvas_h, index < 0 ? "Add Signature Change" : "Time Signature", index != 0, bar + 1, num, den));
}

/* The answer of the Time Signature dialog: change `index` (-1: a new one) to bar (1-based, as typed), num and den. */
void apply_signature(App *app, int index, int bar_typed, int num, int den) {
    int at = index;
    if (!sig_valid(num, den)) { tell_user(app, "A time signature has 1 to 32 beats in a bar, and each beat is a 1, 2, 4, 8, 16 or 32nd note."); return; }
    int bar = index == 0 ? 0 : bar_typed - 1;
    if (bar < 0) bar = 0;
    if (bar > 99999) bar = 99999;
    if (at > 0 && bar == 0) { tell_user(app, "The first signature is the one at the very start: edit that one instead."); return; }
    edit_map(app, do_sig_edit, &(SigEdit){SE_SET, index, bar, num, den});
}
void app_delete_signature(App *app, int index) {
    if (index < 1) return;                                   /* the song always starts in some signature */
    edit_map(app, do_sig_edit, &(SigEdit){SE_DELETE, index, 0, 0, 0});
}
void tempo_key(App *app, int key) {
    size_t n = strlen(app->tempo_buf);
    int digit = -1;
    if (key >= SDLK_0 && key <= SDLK_9) digit = key - SDLK_0;
    else if (key >= SDLK_KP_1 && key <= SDLK_KP_9) digit = key - SDLK_KP_1 + 1;
    else if (key == SDLK_KP_0) digit = 0;

    if (digit >= 0 && n + 1 < 7) { app->tempo_buf[n] = (char)('0' + digit); app->tempo_buf[n + 1] = 0; }
    else if ((key == SDLK_PERIOD || key == SDLK_KP_PERIOD) && n + 1 < 7) { app->tempo_buf[n] = '.'; app->tempo_buf[n + 1] = 0; }
    else if (key == SDLK_BACKSPACE && n) app->tempo_buf[n - 1] = 0;
    else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
        app_commit_tempo(app, app->tempo_buf);
        app->editing_tempo = 0;
    } else if (key == SDLK_ESCAPE) app->editing_tempo = 0;
}
