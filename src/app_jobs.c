/* Long jobs of the App (an audio export or a mix-down that draws a progress window while it works) and the clean-up of audio files no region uses. */
#include "app_internal.h"

/* the functions of this file, so that each may be used before it is defined */
static void job_begin(App *app, const char *title);
static void job_end(App *app);
static int job_progress(void *ud, double fraction);
static int run_audio_export(App *app, const char *label, int locators, double gain, const char *path, AudioExportResult *r, const char **err);
static int export_audio(App *app, const char *path, int locators);
static int merge_audio(App *app, Song *src, const char *path);
static void names_add_song(NameSet *set, const Song *song);
static int unused_audio(const App *app, AudioFileInfo **unused, long long *total);


static void job_begin(App *app, const char *title) {
    app->job.on = 1;
    app->job.began = clock_now();
    app->job.last = 0;
    if (app->job.delay <= 0) app->job.delay = JOB_DELAY;
    snprintf(app->job.title, sizeof app->job.title, "%s", title);
    app->job.label[0] = 0;
    app->job.panel = NULL;
}

static void job_end(App *app) {
    if (app->job.panel) wm_remove(&app->wm, app->job.panel);
    app->job.panel = NULL;
    app->job.on = 0;
}

static int job_progress(void *ud, double fraction) {
    App *app = ud;
    if (!app->job.on) return 1;
    double now = clock_now();
    if (!app->job.panel) {
        if (now - app->job.began < app->job.delay) return 1;
        app->job.panel = progressdialog_new(app->canvas_w, app->canvas_h, app->job.title);
        if (!app->job.panel) return 1;
        wm_add(&app->wm, app->job.panel);
    } else if (now - app->job.last < JOB_REPAINT && fraction < 1.0) return !progressdialog_cancelled(app->job.panel);       /* (not painted again yet, but a Cancel is always heard) */
    app->job.last = now;
    progressdialog_set(app->job.panel, app->job.label, fraction);
    if (app->pump) app->pump(app->pump_ud);
    return !progressdialog_cancelled(app->job.panel);
}

int app_job_progress(App *app, double fraction) { return job_progress(app, fraction); }

/* One render of the export, under a progress window; "cancelled" is not a failure to tell the user about (they asked). */
static int run_audio_export(App *app, const char *label, int locators, double gain, const char *path, AudioExportResult *r, const char **err) {
    int rate = app->engine ? audio_engine_rate(app->engine) : 44100;
    snprintf(app->job.label, sizeof app->job.label, "%s", label);
    return audio_export(&app->song, app->audio, rate, locators ? app->left_loc : app->song_start, locators ? app->right_loc : app->song_end, gain, path, r, err, job_progress, app);
}
int export_audio_with(App *app, const char *path, int locators, double gain) {
    const char *err = NULL;
    AudioExportResult r;
    int own = !app->job.on;                                                       /* (the measuring pass before it may have begun the job already) */
    if (own) job_begin(app, "Export Audio Mix");
    int ok = run_audio_export(app, "Writing the file...", locators, gain, path, &r, &err);
    if (own) job_end(app);
    if (!ok) { if (!err || strcmp(err, "cancelled") != 0) notice(app, "export", path, err); return 0; }
    char message[300] = "";
    if (r.clipped > 0) snprintf(message, sizeof message, "The mix is louder than full scale in places (up to %.1f dB over), and was cut off there in the file.", 20.0 * log10(r.peak));
    else if (!app->told_midi_export) {
        for (int t = 0; t < app->song.ntracks && !message[0]; t++)
            if (!app->song.tracks[t].audio) for (int j = 0; j < app->song.tracks[t].nparts; j++) if (app->song.tracks[t].parts[j].nnotes) { snprintf(message, sizeof message, "The file has the audio tracks only: the MIDI tracks are played by your instruments, so they are not in it."); break; }
        if (message[0]) app->told_midi_export = 1;
    }
    if (message[0]) tell_user(app, message);
    return 1;
}

static int export_audio(App *app, const char *path, int locators) {
    const char *err = NULL;
    AudioExportResult r;
    job_begin(app, "Export Audio Mix");
    int ok = run_audio_export(app, "Measuring the mix...", locators, 1.0, NULL, &r, &err);
    if (!ok) { job_end(app); if (!err || strcmp(err, "cancelled") != 0) notice(app, "export", path, err); return 0; }
    if (app->prefs.export_normalise || r.peak <= 1.0f) {                         /* (the same window goes on through the second pass) */
        int done = export_audio_with(app, path, locators, app->prefs.export_normalise ? (r.peak > 0 ? NORMAL_PEAK / r.peak : 1.0) : 1.0);
        job_end(app);
        return done;
    }
    job_end(app);
    snprintf(app->export_path, sizeof app->export_path, "%s", path);
    app->export_locators = locators;
    app->export_peak = r.peak;
    char message[300];
    snprintf(message, sizeof message, "The mix goes %.1f dB over full scale. Stop the export, clip it (cut off what is over), or normalise it (lower all of it to fit)?", 20.0 * log10(r.peak));
    static const char *const labels[] = {"Stop", "Clip", "Normalise"};
    ask(app, ASK_EXPORT_CLIP, message, 3, labels, 2, 0);
    return 1;
}
int export_to(App *app, const char *path) {
    const char *err = NULL;
    if (app->exporting == EXPORT_WAV || app->exporting == EXPORT_WAV_LOCATORS) {
        int locators = app->exporting == EXPORT_WAV_LOCATORS;
        app->exporting = EXPORT_NONE;
        return export_audio(app, path, locators);
    }
    int format0 = app->exporting == EXPORT_FORMAT0;
    app->exporting = EXPORT_NONE;
    int ok = format0 ? smf_save_format0(&app->song, path, &err) : smf_save(&app->song, path, &err);
    if (!ok) { notice(app, "export", path, err); return 0; }
    return 1;
}
void show_export(App *app, int kind) {
    char dir[1024], name[300];
    default_dir(app, dir, sizeof dir);
    stem_of(app, name, sizeof name - 16);
    int wav = kind == EXPORT_WAV || kind == EXPORT_WAV_LOCATORS;
    strcat(name, wav ? (kind == EXPORT_WAV_LOCATORS ? " (locators).wav" : ".wav") : kind == EXPORT_FORMAT0 ? " (format 0).mid" : ".mid");
    show_file_dialog(app, wav ? FILE_EXPORT_WAV : FILE_EXPORT, dir, name);
    app->exporting = kind;                                    /* after show_file_dialog: it does not reset it */
}

/* The audio of a song being merged in: each file its regions play is copied into this project's Audio folder under a new name (one copy however many regions use it), and the
 * regions are pointed at the copies, so nothing depends on the other project staying where it is. The names are relative to the folder the file is in. A file that cannot be
 * copied (it is not there, or not a WAV this program plays) leaves its regions with no file: silent, rather than playing whatever shares the name here. Returns how many files that was. */
static int merge_audio(App *app, Song *src, const char *path) {
    char folder[1100];
    dir_of(path, folder, sizeof folder);
    enum { MAX_FILES = 256 };
    static char from[MAX_FILES][AUDIO_FILE_MAX], to[MAX_FILES][AUDIO_FILE_MAX];            /* (a name, and its copy: empty if it could not be made) */
    int n = 0, failed = 0;
    for (int t = 0; t < src->ntracks; t++) {
        if (!src->tracks[t].audio) continue;
        for (int i = 0; i < src->tracks[t].nparts; i++) {
            Part *part = &src->tracks[t].parts[i];
            if (!part->file[0]) continue;
            int k = 0;
            while (k < n && strcmp(from[k], part->file) != 0) k++;
            if (k == n && n < MAX_FILES) {
                snprintf(from[n], sizeof from[n], "%s", part->file);
                to[n][0] = 0;
                char full[1300];
                const char *err = NULL;
                if (af_name_ok(part->file)) {
                    snprintf(full, sizeof full, "%s/%s", folder, part->file);
                    if (!af_import(app->audio, full, to[n], sizeof to[n], &err)) to[n][0] = 0;
                }
                if (!to[n][0]) failed++;
                n++;
            }
            if (k < n) snprintf(part->file, sizeof part->file, "%s", to[k]);
            else { part->file[0] = 0; failed++; }                                          /* (more files than it keeps track of) */
        }
    }
    return failed;
}

/* Add another file's tracks to this song, as one undo step. The song's tempo map stays. */
void merge_file(App *app, const char *path) {
    app->merging = 0;
    if (app->recording) return;
    Song src;
    const char *err = NULL;
    if (!mtk_open_any(path, &src, NULL, NULL, &err)) { notice(app, "import", path, err); return; }
    if (src.ntracks == 0) { song_free(&src); notice(app, "import", path, "the file has no tracks"); return; }
    if (!app_push_undo(app)) { song_free(&src); return; }
    int failed = merge_audio(app, &src, path);
    int first = app->song.ntracks, added = arr_merge_song(&app->song, &src);
    song_free(&src);
    if (added <= 0) { app_drop_undo(app); return; }
    app->arrange.selected = first;
    arrange_select_none(&app->arrange);
    arrange_show_track(&app->arrange, first);
    for (int i = app->wm.n - 1; i >= 0; i--) {                 /* part editors find their part by position: close them */
        Panel *p = app->wm.panels[i];
        if (p->kind == PANEL_KEY || p->kind == PANEL_DRUM) wm_remove(&app->wm, p);
    }
    wm_song_replaced(&app->wm);
    if (failed > 0) {
        char message[256];
        snprintf(message, sizeof message, "%d audio file%s of \"%.60s\" could not be copied in (missing, or not a WAV this program plays): %s regions are silent.", failed, failed == 1 ? "" : "s", base_name(path), failed == 1 ? "its" : "their");
        tell_user(app, message);
    }
}
void revert(App *app) {
    if (!app->path[0] || !app_dirty(app)) return;
    char message[512];
    snprintf(message, sizeof message, "Discard the changes to \"%s\" and go back to the last saved version?", app->title);
    static const char *const labels[] = {"Cancel", "Revert"};
    ask(app, ASK_REVERT, message, 2, labels, 0, 0);
}
int save_to(App *app, const char *path) {
    const char *err = NULL;
    MtkMarks marks;
    marks_of(app, &marks);
    char dir[1100];
    dir_of(path, dir, sizeof dir);
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) { notice(app, "save", path, "the project folder could not be made"); return 0; }
    const char *names[256];
    int used = song_audio_names(&app->song, names, 256);
    int audio_was_going = app->engine && app->player.playing && audio_engine_playing(app->engine);
    if (audio_was_going) audio_drop(app);                                       /* (the files are about to move: the engine lets go of them first) */
    int relocated = af_relocate(app->audio, dir, names, used);
    if (audio_was_going) audio_play_from(app, player_position(&app->player, &app->song), 0.0);
    if (!relocated) { notice(app, "save", path, "the audio files could not be copied into the project"); return 0; }     /* the audio goes in with the song */
    if (!mtk_save(&app->song, &marks, path, &err)) { notice(app, "save", path, err); return 0; }
    if (path != app->path) snprintf(app->path, sizeof app->path, "%s", path);
    app->origin[0] = 0;                                    /* it has a file of its own now */
    set_title(app, app->path);
    app->saved_edits = app->history.edits;
    prefs_add_recent(&app->prefs, app->path);
    app_save_prefs(app);
    return 1;
}

/* A save finished: carry on with whatever it was the first half of. */
void saved(App *app) {
    int then = app->then;
    app->then = THEN_NONE;
    if (then != THEN_NONE) perform(app, then, app->open_path);
}
void save(App *app) {
    if (!app->path[0]) { show_save_as(app); return; }
    const char *any[1];
    if (song_audio_names(&app->song, any, 1) > 0 && !in_project(app->path)) { show_save_as(app); return; }       /* audio needs a project folder of its own: this song is loose, so it is saved as a project */
    if (save_to(app, app->path)) saved(app);
    else app->then = THEN_NONE;
}

static void names_add_song(NameSet *set, const Song *song) {
    for (int t = 0; t < song->ntracks; t++)
        for (int p = 0; p < song->tracks[t].nparts; p++) {
            const char *file = song->tracks[t].parts[p].file;
            if (!file[0]) continue;
            int have = 0;
            for (int i = 0; i < set->n && !have; i++) have = strcmp(set->names[i], file) == 0;
            if (have) continue;
            if (set->n == set->cap) {
                char (*bigger)[AUDIO_FILE_MAX] = realloc(set->names, (size_t)(set->cap ? set->cap * 2 : 32) * sizeof *set->names);
                if (!bigger) return;
                set->names = bigger;
                set->cap = set->cap ? set->cap * 2 : 32;
            }
            snprintf(set->names[set->n++], AUDIO_FILE_MAX, "%s", file);
        }
}

/* The unused files (a malloc'd list; *total their bytes), or -1 if it cannot be made. */
static int unused_audio(const App *app, AudioFileInfo **unused, long long *total) {
    *unused = NULL;
    *total = 0;
    AudioFileInfo *all = NULL;
    int n = af_list(app->audio, &all);
    if (n <= 0) { free(all); return n < 0 ? -1 : 0; }
    NameSet used = {0};
    names_add_song(&used, &app->song);
    for (int i = 0; i < app->history.npast; i++) names_add_song(&used, &app->history.past[i]);
    for (int i = 0; i < app->history.nfuture; i++) names_add_song(&used, &app->history.future[i]);
    int kept = 0;
    for (int i = 0; i < n; i++) {
        int in_use = 0;
        for (int k = 0; k < used.n && !in_use; k++) in_use = strcmp(used.names[k], all[i].name) == 0;
        if (in_use) continue;
        all[kept++] = all[i];
        *total += all[i].bytes;
    }
    free(used.names);
    if (kept == 0) { free(all); return 0; }
    *unused = all;
    return kept;
}
void clean_audio_ask(App *app) {
    if (app->recording || !app->audio || af_in_session(app->audio) || !af_base(app->audio)[0]) return;
    AudioFileInfo *unused;
    long long total;
    int n = unused_audio(app, &unused, &total);
    free(unused);
    if (n <= 0) { tell_user(app, "There are no unused audio files in this project's Audio folder."); return; }
    char message[300];
    snprintf(message, sizeof message, "%d audio file%s (%.1f MB) in this project's Audio folder %s used by nothing in the song, nor by anything Undo can bring back. Move %s to the Trash?",
             n, n == 1 ? "" : "s", (double)total / 1e6, n == 1 ? "is" : "are", n == 1 ? "it" : "them");
    static const char *const labels[] = {"Cancel", "Move to Trash"};
    ask(app, ASK_CLEAN_AUDIO, message, 2, labels, 1, 0);
}
void clean_audio(App *app) {
    AudioFileInfo *unused;
    long long total;
    int n = unused_audio(app, &unused, &total);
    if (n <= 0 || !app->trash) { free(unused); return; }
    audio_drop(app);                                                              /* (the engine lets go of its files first, and every file is closed) */
    af_forget(app->audio);
    int moved = 0, failed = 0;
    long long freed = 0;
    for (int i = 0; i < n; i++) {
        char path[1500];
        const char *err = NULL;
        snprintf(path, sizeof path, "%s/%s", af_base(app->audio), unused[i].name);
        if (app->trash(path, &err)) { moved++; freed += unused[i].bytes; } else failed++;
    }
    free(unused);
    audio_refresh(app);
    char message[200];
    if (failed) snprintf(message, sizeof message, "%d file%s moved to the Trash; %d could not be.", moved, moved == 1 ? "" : "s", failed);
    else snprintf(message, sizeof message, "%d file%s (%.1f MB) moved to the Trash.", moved, moved == 1 ? "" : "s", (double)freed / 1e6);
    tell_user(app, message);
}
