#include "prefs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void prefs_init(Prefs *p) {
    memset(p, 0, sizeof *p);
    p->tips = 1;
    p->remember_zoom = 1;
    p->vsync = 1;
    p->frame_rate = 25;
    p->tempo_lane = 1;
}

/* Trim the line ending; return the value after the first space, or NULL if it has none. */
static char *value_of(char *line) {
    size_t n = strlen(line);
    while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
    char *space = strchr(line, ' ');
    if (!space) return NULL;
    *space = 0;
    return space + 1;
}

static int clamp_minutes(int m) {
    if (m <= 0) return 0;
    if (m < 2) return 2;
    return m > 30 ? 30 : m;
}

int prefs_load(Prefs *p, const char *path) {
    if (!path || !path[0]) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[PREFS_PATH_MAX + 32];
    while (fgets(line, sizeof line, f)) {
        char *v = value_of(line);
        if (!v) continue;
        if (strcmp(line, "tips") == 0) p->tips = atoi(v) != 0;
        else if (strcmp(line, "remember_zoom") == 0) p->remember_zoom = atoi(v) != 0;
        else if (strcmp(line, "reverse_scroll") == 0) p->reverse_scroll = atoi(v) != 0;
        else if (strcmp(line, "vsync") == 0) p->vsync = atoi(v) != 0;
        else if (strcmp(line, "multirecord") == 0) p->multirecord = atoi(v) != 0;
        else if (strcmp(line, "in_filter_kinds") == 0) p->in_filter_kinds = atoi(v) & 31;
        else if (strncmp(line, "in_filter_ctl", 13) == 0 && line[13] >= '0' && line[13] <= '3' && line[14] == 0) p->in_filter_ctl[line[13] - '0'] = atoi(v) < 0 ? 0 : atoi(v) > 128 ? 128 : atoi(v);
        else if (strcmp(line, "clock_out") == 0) p->clock_out = atoi(v) != 0;
        else if (strcmp(line, "pane_collapsed") == 0) p->pane_collapsed = atoi(v) != 0;
        else if (strcmp(line, "tempo_lane") == 0) p->tempo_lane = atoi(v) != 0;
        else if (strcmp(line, "audio_device") == 0) snprintf(p->audio_device, sizeof p->audio_device, "%s", v);
        else if (strcmp(line, "audio_input") == 0) snprintf(p->audio_input, sizeof p->audio_input, "%s", v);
        else if (strcmp(line, "export_normalise") == 0) p->export_normalise = atoi(v) != 0;
        else if (strcmp(line, "rec_offset_ms") == 0) { int m = atoi(v); p->rec_offset_ms = m < -500 ? -500 : m > 500 ? 500 : m; }
        else if (strcmp(line, "audio_frames") == 0) { int f = atoi(v); p->audio_frames = f >= 32 && f <= 4096 && (f & (f - 1)) == 0 ? f : 0; }
        else if (strcmp(line, "tempo_collapsed") == 0) p->tempo_collapsed = atoi(v) != 0;
        else if (strcmp(line, "sig_collapsed") == 0) p->sig_collapsed = atoi(v) != 0;
        else if (strcmp(line, "tempo_lane_h") == 0) { int h = atoi(v); p->tempo_lane_h = h >= 28 && h <= 2000 ? h : 0; }
        else if (strcmp(line, "frame_rate") == 0) { int f = atoi(v); if (f == 24 || f == 25 || f == 30) p->frame_rate = f; }
        else if (strcmp(line, "midi_out") == 0) snprintf(p->midi_out, sizeof p->midi_out, "%s", v);
        else if (strcmp(line, "midi_in") == 0) snprintf(p->midi_in, sizeof p->midi_in, "%s", v);
        else if (strcmp(line, "midi_sync") == 0) snprintf(p->midi_sync, sizeof p->midi_sync, "%s", v);
        else if (strcmp(line, "keys_preset") == 0) snprintf(p->keys_preset, sizeof p->keys_preset, "%s", v);
        else if (strcmp(line, "keyset") == 0) {                                          /* keyset <name>, then its bind lines */
            if (p->nkeysets < PREFS_MAX_SETS && v[0]) {
                snprintf(p->keysets[p->nkeysets].name, sizeof p->keysets[0].name, "%s", v);
                p->keysets[p->nkeysets].nbinds = 0;
                p->nkeysets++;
            }
        } else if (strcmp(line, "bind") == 0 && p->nkeysets > 0) {                       /* bind <id> <key> <mods>: for the last keyset */
            PrefKeySet *set = &p->keysets[p->nkeysets - 1];
            char id[24];
            int key, mods;
            if (set->nbinds < PREFS_MAX_BINDS && sscanf(v, "%23s %d %d", id, &key, &mods) == 3 && key >= 0 && mods >= 0 && mods <= 7) {
                snprintf(set->binds[set->nbinds].id, sizeof set->binds[0].id, "%s", id);
                set->binds[set->nbinds].key = key;
                set->binds[set->nbinds].mods = mods;
                set->nbinds++;
            }
        }
        else if (strcmp(line, "play_last") == 0) p->play_last = atoi(v) != 0;
        else if (strcmp(line, "play_selection") == 0) p->play_selection = atoi(v) != 0;
        else if (strcmp(line, "arrange_zoom") == 0) {
            double z = atof(v);
            p->arrange_zoom = z > 0 ? z : 0;
        } else if (strcmp(line, "autosave") == 0) {
            p->autosave_minutes = clamp_minutes(atoi(v));
        } else if (strcmp(line, "update_skip") == 0 && v[0]) {
            snprintf(p->update_skip, sizeof p->update_skip, "%s", v);
        } else if (strcmp(line, "update_checked") == 0) {
            long long when = strtoll(v, NULL, 10);
            p->update_checked = when > 0 ? (int64_t)when : 0;
        } else if (strcmp(line, "recent") == 0 && p->nrecent < PREFS_MAX_RECENT && v[0]) {
            snprintf(p->recent[p->nrecent], PREFS_PATH_MAX, "%s", v);
            p->nrecent++;
        }
    }
    fclose(f);
    return 1;
}

int prefs_save(const Prefs *p, const char *path) {
    if (!path || !path[0]) return 0;
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    fprintf(f, "tips %d\n", p->tips ? 1 : 0);
    fprintf(f, "remember_zoom %d\n", p->remember_zoom ? 1 : 0);
    fprintf(f, "reverse_scroll %d\n", p->reverse_scroll ? 1 : 0);
    fprintf(f, "vsync %d\n", p->vsync ? 1 : 0);
    fprintf(f, "multirecord %d\n", p->multirecord ? 1 : 0);
    fprintf(f, "in_filter_kinds %d\n", p->in_filter_kinds & 31);
    for (int i = 0; i < 4; i++) fprintf(f, "in_filter_ctl%d %d\n", i, p->in_filter_ctl[i]);
    fprintf(f, "clock_out %d\n", p->clock_out ? 1 : 0);
    fprintf(f, "pane_collapsed %d\n", p->pane_collapsed ? 1 : 0);
    fprintf(f, "tempo_lane %d\n", p->tempo_lane ? 1 : 0);
    fprintf(f, "tempo_collapsed %d\n", p->tempo_collapsed ? 1 : 0);
    fprintf(f, "sig_collapsed %d\n", p->sig_collapsed ? 1 : 0);
    if (p->audio_device[0]) fprintf(f, "audio_device %s\n", p->audio_device);
    if (p->audio_input[0]) fprintf(f, "audio_input %s\n", p->audio_input);
    if (p->export_normalise) fprintf(f, "export_normalise 1\n");
    if (p->rec_offset_ms) fprintf(f, "rec_offset_ms %d\n", p->rec_offset_ms < -500 ? -500 : p->rec_offset_ms > 500 ? 500 : p->rec_offset_ms);
    if (p->audio_frames >= 32 && p->audio_frames <= 4096 && (p->audio_frames & (p->audio_frames - 1)) == 0) fprintf(f, "audio_frames %d\n", p->audio_frames);
    if (p->tempo_lane_h >= 28 && p->tempo_lane_h <= 2000) fprintf(f, "tempo_lane_h %d\n", p->tempo_lane_h);
    fprintf(f, "frame_rate %d\n", p->frame_rate == 24 || p->frame_rate == 30 ? p->frame_rate : 25);
    if (p->midi_out[0]) fprintf(f, "midi_out %s\n", p->midi_out);
    if (p->midi_in[0]) fprintf(f, "midi_in %s\n", p->midi_in);
    if (p->midi_sync[0]) fprintf(f, "midi_sync %s\n", p->midi_sync);
    if (p->keys_preset[0]) fprintf(f, "keys_preset %s\n", p->keys_preset);
    for (int s = 0; s < p->nkeysets && s < PREFS_MAX_SETS; s++) {
        fprintf(f, "keyset %s\n", p->keysets[s].name);
        for (int i = 0; i < p->keysets[s].nbinds && i < PREFS_MAX_BINDS; i++)
            fprintf(f, "bind %s %d %d\n", p->keysets[s].binds[i].id, p->keysets[s].binds[i].key, p->keysets[s].binds[i].mods);
    }
    fprintf(f, "play_last %d\n", p->play_last ? 1 : 0);
    fprintf(f, "play_selection %d\n", p->play_selection ? 1 : 0);
    fprintf(f, "arrange_zoom %.6g\n", p->remember_zoom && p->arrange_zoom > 0 ? p->arrange_zoom : 0.0);
    fprintf(f, "autosave %d\n", clamp_minutes(p->autosave_minutes));
    if (p->update_skip[0]) fprintf(f, "update_skip %s\n", p->update_skip);
    if (p->update_checked > 0) fprintf(f, "update_checked %lld\n", (long long)p->update_checked);
    for (int i = 0; i < p->nrecent && i < PREFS_MAX_RECENT; i++)
        if (p->recent[i][0]) fprintf(f, "recent %s\n", p->recent[i]);
    int ok = fclose(f) == 0;
    return ok;
}

void prefs_add_recent(Prefs *p, const char *path) {
    if (!path || !path[0]) return;
    int at = -1;
    for (int i = 0; i < p->nrecent; i++) if (strcmp(p->recent[i], path) == 0) { at = i; break; }
    if (at < 0) {                                       /* a new one: make room at the top */
        at = p->nrecent < PREFS_MAX_RECENT ? p->nrecent++ : PREFS_MAX_RECENT - 1;
    }
    for (int i = at; i > 0; i--) snprintf(p->recent[i], PREFS_PATH_MAX, "%s", p->recent[i - 1]);
    snprintf(p->recent[0], PREFS_PATH_MAX, "%s", path);
}
