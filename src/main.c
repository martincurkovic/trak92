/* Trak92, C edition.
 *
 *   trak92 [song.mtk|file.mid]                  open the window (the demo song if no file)
 *   trak92 --midi NAME                   send to the destination matching NAME
 *   trak92 --midi-in NAME                record from the source matching NAME
 *   trak92 --list-midi                   list MIDI destinations and sources, then exit
 *   trak92 --shot out.bmp [WxH] [N] [key] [drum] [list] [open] [save] [ask] [metro] [prefs] [master] [punch] [inspector] [tempo] [sig] [position] [partinfo] [drumsound] [tall] [zoomin] [zoomout] [autosnap] [selpart] [quantize] [picker] [popup] [keyzoom] [lane] [folder] [folderclosed] [dmgbg] [faders] [ccauto] [hover=X,Y]
 *                                           render one frame to a BMP, no window: size, menu N open,
 *                                           windows opened first (editors, file dialogs, the unsaved-changes alert)
 *   trak92 --bench                       time drawing, presenting and live-resize steps */
#include <stdio.h>
#include <unistd.h>
#include "core/portable.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef __APPLE__
#include <Availability.h>
#include <mach/mach.h>
#endif

#include <SDL.h>

#include "app.h"
#include "arrange.h"
#include "beep.h"
#include "cursorart.h"
#include "core/arrangement.h"
#include "core/audiodev.h"
#include "core/wav.h"
#include "core/scheduler.h"
#include "core/lanes.h"
#include "dialogs.h"
#include "dragpreview.h"
#include "editors.h"
#include "pinch.h"
#include "screen.h"
#include "update.h"

/* Keys that auto-repeat when held: the ones for moving and deleting, never the ones
 * that toggle (Space, Return, letters). */
static int modifier_bits(unsigned mod) {
#ifdef __APPLE__
    const unsigned command = KMOD_GUI;
#else
    const unsigned command = KMOD_GUI | KMOD_CTRL;                 /* "Cmd" is Ctrl on Linux (or the Super key) */
#endif
    return ((mod & command) ? MOD_CMD : 0) | ((mod & KMOD_SHIFT) ? MOD_SHIFT : 0) | ((mod & KMOD_ALT) ? MOD_ALT : 0);
}

static int key_repeats(int sym) {
    switch (sym) {
    case SDLK_BACKSPACE:
    case SDLK_UP: case SDLK_DOWN: case SDLK_LEFT: case SDLK_RIGHT:
    case SDLK_PAGEUP: case SDLK_PAGEDOWN:
        return 1;
    default: return 0;
    }
}

static void beep_pitches(void *ud, int accent_hz, int normal_hz) { beep_set_pitches(ud, accent_hz, normal_hz); }
static int audio_count(void *ud) { (void)ud; return beep_device_count(); }
static const char *audio_name(void *ud, int index) { (void)ud; return beep_device_name(index); }
static int audio_in_count(void *ud) { (void)ud; return audiodev_input_count(); }
static const char *audio_in_name(void *ud, int index) { static char name[AUDIODEV_NAME]; (void)ud; return audiodev_input_name(index, name, sizeof name) ? name : NULL; }
/* The beep and the audio tracks' device are both opened from the same two preferences and moved together (until the beep is folded into the audio engine). */
typedef struct { Beep *beep; AudioDev *dev; App *app; } AudioCtx;
static AudioCtx g_audio;

static void audio_open_device(AudioCtx *c, const char *device, const char *input, int frames) {
    app_set_audio_engine(c->app, NULL);                          /* lets go of the engine (and its plan) before the device goes */
    audiodev_close(c->dev);
    c->dev = audiodev_open(device, input, frames);
    app_set_audio_engine(c->app, c->dev ? audiodev_engine(c->dev) : NULL);
    app_set_audio_inputs(c->app, c->dev ? audiodev_input_channels(c->dev) : 0);
    app_set_audio_outputs(c->app, c->dev ? audiodev_output_channels(c->dev) : 0);
    app_set_audio_latency(c->app, c->dev ? audiodev_latency_frames(c->dev) + audiodev_input_latency_frames(c->dev) : 0);
}

/* The audio device is watched: if it is not there (a reopen failed), or its callback has stopped for a second and a half (a device that went away, or a unit that started and was never called), it is opened
 * again from the preferences, at most every two seconds. A device that cannot be had is not retried in a tight loop. */
static void audio_watchdog(AudioCtx *c, const Prefs *prefs) {
    static double last_try = 0, last_progress = 0;
    static unsigned long seen = 0;
    double now = clock_now();
    if (c->dev) {
        unsigned long cb = audiodev_callbacks(c->dev);
        if (cb != seen || last_progress == 0) { seen = cb; last_progress = now; return; }
        if (now - last_progress < 1.5) return;
    } else if (now - last_try < 2.0) return;
    last_try = now;
    fprintf(stderr, "the audio device %s: opening it again\n", c->dev ? "has stopped" : "is not open");
    audio_open_device(c, prefs->audio_device, prefs->audio_input, prefs->audio_frames);
    seen = c->dev ? audiodev_callbacks(c->dev) : 0;
    last_progress = now;
}

static int audio_configure(void *ud, const char *device, const char *input, int frames) {
    AudioCtx *c = ud;
    audio_open_device(c, device, input, frames);
    int r = beep_reopen(c->beep, device, frames);
    if (r == 1 && c->dev && !audiodev_input_as_asked(c->dev)) return 2;               /* (the output is as asked; the input is not) */
    return r;
}

static void redraw(void *ud, Fb *fb) { app_draw(ud, fb); }

static void open_url(const char *url) { SDL_OpenURL(url); }

/* App.check_update: the check runs in a thread of its own, so neither startup
 * nor anything else waits on the network. Only one is ever out at a time: the
 * app asks again only after it has read the previous answer, and by then this
 * thread has finished, so waiting for it here is instant. The thread touches
 * nothing but the answer's mailbox (App.update), whose state it sets last. */
static SDL_Thread *update_thread;
static void spawn_update_check(void *ud, int manual) {
    (void)manual;
    if (update_thread) { SDL_WaitThread(update_thread, NULL); update_thread = NULL; }
    update_thread = SDL_CreateThread(update_thread_fn, "update", ud);
}

/* A pinch arrived while the loop waits for events: an event of its own wakes it. */
static void wake_loop(void) {
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_USEREVENT;
    SDL_PushEvent(&e);
}

#define SLOW_FRAME_MS 6.0                                         /* a frame that takes more processor time than this on average (a slow machine) is shown 30 times a second, not 60 */
static double thread_cpu_ms(void) {
#if defined(__APPLE__) && defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED < 101200
    thread_basic_info_data_t info;
    mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
    mach_port_t thread = mach_thread_self();
    double ms = 0.0;
    if (thread_info(thread, THREAD_BASIC_INFO, (thread_info_t)&info, &count) == KERN_SUCCESS)
        ms = ((double)info.user_time.seconds + (double)info.user_time.microseconds / 1e6 +
              (double)info.system_time.seconds + (double)info.system_time.microseconds / 1e6) * 1000.0;
    mach_port_deallocate(mach_task_self(), thread);
    return ms;
#else
    struct timespec ts;
    return clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0 ? ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6 : 0.0;
#endif
}
#define PINCH_PER_MAGNIFICATION 0.25                              /* AppKit's magnification (about 1 for a pinch of the whole pad) in app_pinch's units, whose step is 0.05 */

static void set_zoom(void *ud, int zoom) { screen_set_zoom(ud, zoom); }

/* Make a directory and its parents (an existing one is fine): the preferences and the auto-save backup go
 * under ~/Library/Application Support/Trak92. */
static void ensure_dir(const char *path) {
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", path);
    for (char *p = buf + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        mkdir(buf, 0755);
        *p = '/';
    }
    mkdir(buf, 0755);
}

static int save_bmp(const Fb *fb, const char *path) {
    SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormatFrom(fb->px, fb->w, fb->h, 32,
                                                           fb->w * 4, SDL_PIXELFORMAT_ARGB8888);
    if (!surf) return 0;
    int ok = SDL_SaveBMP(surf, path) == 0;
    SDL_FreeSurface(surf);
    return ok;
}

/* (the screenshot of Preferences pretends there are audio outputs, so that the lists can be seen) */
static int shot_audio_count(void *ud) { (void)ud; return 9; }
static const char *shot_audio_name(void *ud, int i) { static char n[40]; (void)ud; snprintf(n, sizeof n, i == 0 ? "Built-in Output" : "Audio Output %d", i + 1); return n; }
static int shot_audio_configure(void *ud, const char *d, const char *i, int f) { (void)ud; (void)d; (void)i; (void)f; return 1; }

/* The picture behind the icons of the disk image (tools/make_dmg.sh): the window in tools/dmg_settings.py is 660x400 points with the app's icon centred at (170, 210) and the Applications link
 * at (490, 210); this draws a title and an arrow between them, in the program's own type, at 1x (w = 660) or 2x (w = 1320). */
static int dmg_background(const char *path, int w, int h) {
    int s = w >= 660 ? w / 660 : 1;
    Fb fb = {0};
    if (!fb_resize(&fb, w, h)) return 1;
    fb_fill(&fb, rect_make(0, 0, w, h), FACE);
    const char *title = "Drag Trak92 to the Applications folder";
    fb_text(&fb, (w - text_width(title, 1) * 2 * s) / 2, 40 * s, title, BLACK, 2 * s);
    int cy = 210 * s, shaft_h = 14 * s, head_len = 40 * s, head_half = 30 * s, x0 = 250 * s, tip = 410 * s;
    for (int shadow = 1; shadow >= 0; shadow--) {                       /* a drop shadow below and to the right, as a System 7 window has */
        int d = shadow ? 3 * s : 0;
        uint32_t ink = shadow ? 0xFF6A6A6A : BLACK;
        fb_fill(&fb, rect_make(x0 + d, cy - shaft_h / 2 + d, tip - head_len - x0, shaft_h), ink);
        for (int x = 0; x < head_len; x++) {
            int half = head_half * (head_len - x) / head_len;
            fb_fill(&fb, rect_make(tip - head_len + x + d, cy - half + d, 1, 2 * half + 1), ink);
        }
    }
    char footer[64];
    snprintf(footer, sizeof footer, "Trak92 v%s", TRAK92_VERSION);
    fb_text(&fb, (w - text_width(footer, 1) * s) / 2, 366 * s, footer, BLACK, s);
    int ok = save_bmp(&fb, path);
    fb_free(&fb);
    return ok ? 0 : 1;
}

static int shot(const char *file, const char *path, int w, int h, int menu, unsigned long long editors, int hover_x, int hover_y) {
    if (editors & 70368744177664ull) return dmg_background(path, w, h);                       /* dmgbg: not the window, the picture behind a disk image's icons */
    App app;
    AppOptions opt = {file, NULL, NULL, 0, NULL, NULL};
    if (!app_init(&app, &opt)) return 1;
    app.menubar.open = menu;
    app.mouse_x = 400;
    app.mouse_y = 200;
    Fb fb = {0};
    if (!fb_resize(&fb, w, h)) return 1;
    app_draw(&app, &fb);                   /* once, so the canvas size is known before windows open */
    if (editors & 64) { app_action(&app, A_TALLER); app_action(&app, A_TALLER); }        /* tall: tracks 32 pixels high */
    if (editors & 524288) { for (int i = 0; i < 8; i++) app_action(&app, A_ZOOM_OUT); app_draw(&app, &fb); }   /* zoomout: as far out as it goes */
    if (editors & 1048576) {
        app.nmarkers = 3;                                                          /* selpart also adds three markers, to look at */
        app.markers[0] = (Marker){0, "Intro"}; app.markers[1] = (Marker){3840, "Verse"}; app.markers[2] = (Marker){9000, "Chorus"};                                                       /* selpart: the first part selected, the third muted and selected */
        app.song.tracks[2].parts[0].mute = 1;
        arrange_select(&app.arrange, (PartRef[]){{0, 0}, {2, 0}}, 2);
    }
    if (editors & 2097152) { app_action(&app, A_SNAP_AUTO); app_action(&app, A_ZOOM_IN); app_action(&app, A_ZOOM_IN); app_draw(&app, &fb); }   /* autosnap: Auto, zoomed in twice */
    if (editors & 128) { app_action(&app, A_ZOOM_IN); app_draw(&app, &fb); }            /* zoomin: twice as wide */
    if (editors & 1) app_open_key_edit(&app, app.arrange.selected, 0);
    if (editors & 1 && (editors & 1048576)) { Panel *kp = wm_find(&app.wm, PANEL_KEY); if (kp) keyedit_select_all(&app, kp); }     /* key + selpart: every note selected */
    if (editors & 2) app_open_drum_edit(&app, app.song.ntracks > 3 ? 3 : 0, 0);
    if (editors & 4) app_open_list_edit(&app);
    if (editors & (8 | 16)) {                              /* open, save: the dialog starts in a home folder; a made-up one, not the person's who made the picture */
        char root[1024];
        snprintf(root, sizeof root, "%s/trak92-shot-home-%d", portable_tmp(), (int)getpid());
        char home[1100];
        snprintf(home, sizeof home, "%s/musician", root);
        static const char *const dirs[] = {"Applications", "Desktop", "Documents", "Downloads", "Movies", "Music", "Music/Trak92 Songs", "Pictures"};
        for (size_t k = 0; k < sizeof dirs / sizeof *dirs; k++) { char d[1200]; snprintf(d, sizeof d, "%s/%s", home, dirs[k]); ensure_dir(d); }
        setenv("HOME", home, 1);
        filedialog_alias(root, "/Users");
        if (editors & 8) app_action(&app, A_OPEN);
        else app_action(&app, A_SAVE_AS);
        app_draw(&app, &fb);
        for (size_t k = sizeof dirs / sizeof *dirs; k-- > 0; ) { char d[1200]; snprintf(d, sizeof d, "%s/%s", home, dirs[k]); rmdir(d); }
        rmdir(home); rmdir(root);
    }
    if (editors & 32) { app_push_undo(&app); app_action(&app, A_QUIT); }
    if (editors & 256) app_action(&app, A_METRONOME_DIALOG);
    if (editors & 1024) app_action(&app, A_PREFS);
    if (editors & 2147483648u) { app_action(&app, A_SIG_ADD); app_draw(&app, &fb); app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_SPACE, 0); }    /* sig: the Time Signature dialog with the Note Value list open */
    if (editors & 17179869184ull) {                                                        /* audio: a track with a synthesised four-second WAV (a drum-like decaying burst each half second), to see the waveform */
        char wav[1024];
        snprintf(wav, sizeof wav, "%s/trak92-shot-%d.wav", portable_tmp(), (int)getpid());
        WavWriter *w = wavw_open(wav, 1, 44100, NULL);
        if (w) {
            float buf[4410];
            for (int blk = 0; blk < 40; blk++) {
                for (int i = 0; i < 4410; i++) { int n = blk * 4410 + i, in_beat = n % 22050; buf[i] = (float)(0.9 * exp(-in_beat / 5000.0) * sin(in_beat * (0.05 + 0.01 * ((n / 22050) % 4)))); }
                wavw_write(w, buf, 4410);
            }
            wavw_close(w);
            app_drop_file(&app, wav, 0, 0);
            app_draw(&app, &fb);
            remove(wav);
        }
    }
    if (editors & 17592186044416ull) {                                                        /* arm: the audio track armed (the dot in its A box), Record armed too, and the pane on it */
        int last = app.song.ntracks - 1;
        app.song.tracks[last].rec_arm = 1;
        app.song.tracks[last].auto_mode = AUTO_TOUCH;
        app.arrange.selected = last;
        app.armed = 1;
        app_draw(&app, &fb);
    }
    if (editors & 35184372088832ull) {                                                        /* toolmenu: the tool palette T opens at the pointer, with the Fade tool in hand */
        app.arrange.tool = TOOL_FADE;
        app.mouse_x = 330; app.mouse_y = 150;
        app_draw(&app, &fb);
        app_action(&app, A_TOOL_MENU);
    }
    if (editors & 34359738368ull) { app_draw(&app, &fb); app_drop_hover(&app, 1, app.arrange.content.x + 189 + 200, app.arrange.content.y + 15 + 16 + 4 * app.arrange.row_h + 6); app_draw(&app, &fb); }    /* dropline: a file being dragged over the window, above the fifth track (with audio, which is one) */
    if ((editors & 34359738368ull) && (editors & 17179869184ull) == 0) {                      /* dropline: and the outline of the file, as if the system had said which it was (a made one, two seconds) */
        char wav[1024];
        snprintf(wav, sizeof wav, "%s/trak92-shot-drag-%d.wav", portable_tmp(), (int)getpid());
        WavWriter *w = wavw_open(wav, 1, 44100, NULL);
        if (w) {
            float buf[4410] = {0};
            for (int blk = 0; blk < 20; blk++) wavw_write(w, buf, 4410);
            wavw_close(w);
            app_drop_preview(&app, wav);
            app_draw(&app, &fb);
            remove(wav);
        }
    }
    if (editors & 68719476736ull) app.arrange.tempo_collapsed = 1;                                 /* tempofold: the Tempo lane folded to its strip */
    if (editors & 137438953472ull) app.arrange.sig_collapsed = 1;                                  /* sigfold: the Signature lane folded */
    if (editors & 274877906944ull) {                                                              /* meter: the audio pane's level meter with something on it (a stereo track at -12 and -3 dB, the right clipping) */
        app_draw(&app, &fb);
        app.song.tracks[app.arrange.selected].audio_mono = 0;
        app.arrange.meter_for = app.arrange.selected;
        app.arrange.meter_db[0] = -12; app.arrange.meter_db[1] = -3; app.arrange.meter_hold[0] = -8; app.arrange.meter_hold[1] = -1.5f;
        app.arrange.meter_clip_at[1] = clock_now(); app.arrange.meter_last = clock_now();
    }
    if (editors & 2199023255552ull) {                                                         /* fades: the audio region with a fade in and an equal-power fade out, the Fade tool in hand */
        Part *fp = &app.song.tracks[app.song.ntracks - 1].parts[0];
        fp->fade_in_us = 700000; fp->fade_out_us = 500000; fp->fade_out_curve = FADE_EQUAL_POWER;
        app.arrange.tool = TOOL_FADE;
        if (editors & 4398046511104ull) {                                                         /* fadepane: the region selected, the Track Info pane's Fade row clicked, the dialog open with the Curve list down */
            app.arrange.selected = app.song.ntracks - 1;
            arrange_select(&app.arrange, &(PartRef){app.song.ntracks - 1, 0}, 1);
            app_draw(&app, &fb);
            Rect f = app.arrange.pane_field[PANE_FADES];
            app_mouse_down(&app, f.x + f.w / 2, f.y + f.h / 2);
            app_mouse_up(&app, f.x + f.w / 2, f.y + f.h / 2);
            app_draw(&app, &fb);
            app_key(&app, SDLK_TAB, 0);
            app_key(&app, SDLK_SPACE, 0);
        }
    }
    if (editors & 8796093022208ull) {                                                         /* progress: the window of a long export, a third of the way through writing */
        app.job.on = 1; app.job.delay = 1e-9; snprintf(app.job.title, sizeof app.job.title, "Export Audio Mix"); snprintf(app.job.label, sizeof app.job.label, "Writing the file...");
        app_draw(&app, &fb);
        app_job_progress(&app, 0.33);
    }
    if (editors & 562949953421312ull) {                                                      /* update: the notice a newer release brings, with two releases' notes */
        static const char notes[] =
            "v1.3.0\n\n"
            "- Audio export of the locators now writes the tail of the song's last chord instead of cutting it at the right locator.\n"
            "- Fixed a crash when a part's loop seam was dragged (https://github.com/martincurkovic/trak92/issues/12).\n\n"
            "----------------------------------------\n\n"
            "v1.2.1\n\n"
            "- The metronome's beep follows the Preferences buffer size again, instead of the size the device happened to pick.";
        UpdateInfo info = {0};
        snprintf(info.version, sizeof info.version, "1.3.0");
        snprintf(info.tag, sizeof info.tag, "v1.3.0");
        snprintf(info.name, sizeof info.name, "v1.3.0");
        snprintf(info.url, sizeof info.url, "https://github.com/martincurkovic/trak92/releases");
        info.notes = malloc(sizeof notes);
        if (info.notes) memcpy(info.notes, notes, sizeof notes);
        Panel *notice = update_dialog_new(app.canvas_w, app.canvas_h, &info, "1.2.0");
        if (notice) wm_add(&app.wm, notice);
        update_info_free(&info);
    }
    if (editors & 1099511627776ull) { app.song_start = 1920; app.song_end = 7680; }                  /* songmarks */
    if (editors & 549755813888ull) {                                                              /* automation: the automation view with a volume envelope and a pan envelope on the audio track */
        Track *at = &app.song.tracks[app.song.ntracks - 1];
        track_auto_set(at, AUTO_VOLUME, 0, 0); track_auto_set(at, AUTO_VOLUME, 960, -250); track_auto_set(at, AUTO_VOLUME, 1920, -20); track_auto_set(at, AUTO_VOLUME, 3000, -600);
        track_auto_set(at, AUTO_PAN, 0, -100); track_auto_set(at, AUTO_PAN, 2400, 100);
        arrange_set_auto_view(&app.arrange, 1);
        arrange_show_track(&app.arrange, app.song.ntracks - 1);
        app.arrange.auto_sel_track = app.song.ntracks - 1; app.arrange.auto_sel_tick = 960;
    }
    if (editors & 8589934592ull) app.player.playhead = app.song.ppqn * 9;                    /* playhead: the song position off the left edge, to see the playhead's handle */
    if (editors & 4294967296ull) { app_set_audio(&app, shot_audio_count, shot_audio_name, shot_audio_configure, NULL); app_action(&app, A_PREFS); app_draw(&app, &fb); for (int i = 0; i < 9; i++) app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_SPACE, 0); }    /* prefsbuffer: Preferences with the buffer size list open */
    if (editors & 1073741824) { app_action(&app, A_TRACK_DUCK); app_draw(&app, &fb); app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_SPACE, 0); }    /* duckshape: the Track Duck dialog with the Shape list open */
    if (editors & 536870912) { app_action(&app, A_TRACK_DUCK); app_draw(&app, &fb); app_key(&app, SDLK_TAB, 0); app_key(&app, SDLK_SPACE, 0); }    /* duck: the Track Duck dialog, with the Follow list open */
    if (editors & 268435456) { app_action(&app, A_KEYS_DIALOG); app_draw(&app, &fb); app_key(&app, SDLK_DOWN, 0); app_key(&app, SDLK_RETURN, 0); app_key(&app, SDLK_F5, 0); }    /* keys: the shortcuts dialog, with one key changed */
    if (editors & 2048) app_open_master(&app);
    if (editors & 8192) { app.arrange.selected_part = 0; app_open_inspector(&app); }
    if (editors & 281474976710656ull) {                                                    /* ccauto: the automation view with a controller drawn over a MIDI track */
        lane_ramp(&app.song.tracks[0].parts[0], lane_auto(0), 0, 0, 20, 960, 110, 120);
        lane_set(&app.song.tracks[0].parts[0], lane_auto(0), 0, 1440, 40);
        lane_set(&app.song.tracks[0].parts[0], lane_auto(0), 0, 2400, 90);
        app_action(&app, A_AUTO_VIEW);
    }
    if (editors & 140737488355328ull) { app_draw(&app, &fb); app_open_mixer(&app); }                                  /* faders: the MIDI Mixer */
    if (editors & 16777216) { app_draw(&app, &fb); menubar_popup(&app.menubar, menubar_find(&app.menubar, "Quantize"), app.arrange.content.x + app.arrange.info_field[2].x, app.arrange.content.y + app.arrange.info_field[2].h); }   /* popup: the Quantize pop-up */
    if (editors & 4194304) app_action(&app, A_EDIT_QUANTIZE);
    if (editors & 8388608) { snprintf(app.song.tracks[1].port, NAME_MAX_LEN, "IAC Driver Bus 1"); app_action(&app, A_TRACK_OUTPUT); }   /* picker: a track with an output, and its dialog */
    if (editors & 16384) app_tempo_prompt(&app, -1);                                     /* the prompts and Part Info, to check their text fits */
    if (editors & 32768) app_signature_prompt(&app, -1);
    if (editors & 65536) { arrange_select(&app.arrange, &(PartRef){0, 0}, 1); app_action(&app, A_PART_POSITION); }
    if (editors & 131072) { arrange_select(&app.arrange, &(PartRef){0, 0}, 1); app_action(&app, A_PART_INFO); }
    if (editors & 262144) app_drum_sound_prompt(&app, 3, 36);
    if (editors & 4096) { app_action(&app, A_PUNCH_IN); app.armed = 1; }              /* punch: Punch In on and Record armed */
    if (editors & 67108864) {                              /* folder: Bass and Strings inside a Folder (closed, with folderclosed) */
        arr_new_folder(&app.song, 1);
        arr_shift_depth(&app.song, 3, 1);
        if (editors & 134217728) app.song.tracks[1].collapsed = 1;
        app.arrange.selected = 1;
    }
    if (editors & 33554432) {                              /* lane: Key Edit's lane showing a pitch bend ramp and a few modulation points */
        Panel *key = wm_find(&app.wm, PANEL_KEY);
        if (key) {
            const KeyEdit *ke = key->data;
            Part *part = &app.song.tracks[ke->track].parts[ke->part];
            lane_ramp(part, (Lane){LANE_BEND, 0}, 0, 0, 0, 960, 16383, 120);
            lane_ramp(part, (Lane){LANE_BEND, 0}, 0, 1080, 4000, 1800, 12000, 120);
            lane_ramp(part, (Lane){LANE_CONTROLLER, 1}, 0, 0, 20, 960, 110, 240);
            keyedit_set_lane(key, (Lane){LANE_BEND, 0});
        }
    }
    if (editors & 512) {                                   /* keyzoom: Key Edit one step in along time and in pitch */
        Panel *key = wm_find(&app.wm, PANEL_KEY);
        if (key) { wm_raise(&app.wm, key); app_action(&app, A_ZOOM_IN); app_action(&app, A_TALLER); }
    }
    app_draw(&app, &fb);
    if (menu >= 0) app_draw(&app, &fb);    /* second pass: hit rects exist, hover is right */
    if (hover_x >= 0) {                    /* a tooltip: the pointer rests there, with no delay */
        app.tips.delay = 0;
        app_mouse_move(&app, hover_x, hover_y);
        app_draw(&app, &fb);
    }
    int ok = save_bmp(&fb, path);
    fb_free(&fb);
    app_close(&app);
    return ok ? 0 : 1;
}

static double now_ms(void) { return clock_now() * 1000.0; }

static int bench(void) {
    if (SDL_Init(SDL_INIT_VIDEO) != 0) return 1;
    Screen screen;
    App app;
    AppOptions opt = {NULL, NULL, NULL, 0, NULL, NULL};
    if (!app_init(&app, &opt)) return 1;
    if (!screen_init(&screen, "Trak92 bench", 1)) return 1;
    screen.redraw = redraw;
    screen.redraw_ud = &app;
    SDL_PumpEvents();

    int n = 120;
    double draw = 0, present = 0, t;
    for (int i = 0; i < n; i++) {
        t = now_ms();
        app_draw(&app, &screen.fb);
        draw += now_ms() - t;
        t = now_ms();
        screen_present(&screen);
        present += now_ms() - t;
    }
    printf("canvas %dx%d, dpi %d\n", screen.fb.w, screen.fb.h, screen.dpi);
    {                                                           /* the processor time of a frame while the song plays: the playhead moves, so a little changes each time */
        app.player.playing = 1;
        double cpu = thread_cpu_ms();
        for (int i = 0; i < n; i++) {
            app.player.playhead = i * 40;
            app_draw(&app, &screen.fb);
            screen_present(&screen);
        }
        printf("playing: %.2f ms of processor time per frame (draw and present)\n", (thread_cpu_ms() - cpu) / n);
        app.player.playing = 0;
    }
    printf("draw    %.2f ms/frame\n", draw / n);
    printf("present %.2f ms/frame\n", present / n);

    /* A drag as the watcher sees it: each size change repaints from the event watch. */
    int w, h;
    SDL_GetWindowSize(screen.win, &w, &h);
    int steps = 40;
    t = now_ms();
    for (int i = 0; i < steps; i++) SDL_SetWindowSize(screen.win, w - 2 * (i % 20), h - (i % 20));
    printf("live-resize step %.2f ms (draw + present, from the watcher)\n", (now_ms() - t) / steps);

    screen_close(&screen);
    app_close(&app);
    SDL_Quit();
    return 0;
}

/* One event from the window: the same for the main loop and for the pump that runs while a long job is under way. */
static void handle_event(App *app, Screen *screen, const SDL_Event *e) {
    int lx, ly;
    switch (e->type) {
    case SDL_QUIT: app_action(app, A_QUIT); break;      /* asks about unsaved changes */
    case SDL_WINDOWEVENT:
        if (e->window.event == SDL_WINDOWEVENT_SIZE_CHANGED) screen_handle_resize(screen);
        break;
    case SDL_KEYDOWN: {
        if (e->key.repeat && !key_repeats(e->key.keysym.sym)) break;   /* holding Space must not toggle */
        int mods = modifier_bits(e->key.keysym.mod);
        app_key(app, e->key.keysym.sym, mods);
        break;
    }
    case SDL_KEYUP:
        app_key_up(app, e->key.keysym.sym);
        break;
    case SDL_MOUSEMOTION:
        app_set_mods(app, modifier_bits(SDL_GetModState()));      /* (Shift held while dragging: no snapping) */
        screen_to_logical(screen, e->motion.x, e->motion.y, &lx, &ly);
        app_mouse_move(app, lx, ly);
        break;
    case SDL_MOUSEBUTTONDOWN:
        if (e->button.button == SDL_BUTTON_RIGHT) {
            app_set_mods(app, modifier_bits(SDL_GetModState()));
            screen_to_logical(screen, e->button.x, e->button.y, &lx, &ly);
            app_right_click(app, lx, ly);
            break;
        }
        if (e->button.button != SDL_BUTTON_LEFT) break;
        app_set_mods(app, modifier_bits(SDL_GetModState()));
        screen_to_logical(screen, e->button.x, e->button.y, &lx, &ly);
        app_mouse_down(app, lx, ly);
        break;
    case SDL_MOUSEWHEEL:
        {
            app_set_mods(app, modifier_bits(SDL_GetModState()));
            int flip = e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1;
            app_wheel(app, app->mouse_x, app->mouse_y, -flip * e->wheel.x, flip * e->wheel.y);
        }
        break;
    case SDL_MULTIGESTURE:                                     /* a pinch on the trackpad zooms (two fingers, their spread changing) */
        if (e->mgesture.numFingers == 2) {
            app_set_mods(app, modifier_bits(SDL_GetModState()));
            app_pinch(app, app->mouse_x, app->mouse_y, (double)e->mgesture.dDist);
        }
        break;
    case SDL_DROPFILE:
        {
            int gx, gy, wx, wy, dx, dy;                                      /* where the pointer is over the window (SDL does not say where a drop was) */
            SDL_GetGlobalMouseState(&gx, &gy);
            SDL_GetWindowPosition(screen->win, &wx, &wy);
            screen_to_logical(screen, gx - wx, gy - wy, &dx, &dy);
            app_drop_file(app, e->drop.file, dx, dy);
        }
        SDL_free(e->drop.file);
        break;
    case SDL_MOUSEBUTTONUP:
        if (e->button.button != SDL_BUTTON_LEFT) break;
        app_set_mods(app, modifier_bits(SDL_GetModState()));
        screen_to_logical(screen, e->button.x, e->button.y, &lx, &ly);
        app_mouse_up(app, lx, ly);
        break;
    default: break;
    }
}

/* What a long job (an audio export) calls now and then, so the window is drawn and hears Cancel while it works: the events go to the app as usual (the progress window is modal, so only it
 * answers), then one frame is drawn. A request to quit cancels the job (as Esc does) and is put back to be heard once the job is over. */
typedef struct { App *app; Screen *screen; } PumpContext;
static void job_pump(void *ud) {
    PumpContext *c = ud;
    SDL_Event e;
    int quit = 0;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT) { quit = 1; app_key(c->app, SDLK_ESCAPE, 0); }
        else handle_event(c->app, c->screen, &e);
    }
    if (quit) { SDL_Event q = {0}; q.type = SDL_QUIT; SDL_PushEvent(&q); }
    app_draw(c->app, &c->screen->fb);
    screen_present(c->screen);
}

int main(int argc, char **argv) {
    AppOptions opt = {NULL, NULL, NULL, 1, NULL, NULL};
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--bench") == 0) return bench();
        if (strcmp(argv[i], "--list-midi") == 0) {
            printf("destinations (--midi):\n");
            midiout_print_destinations();
            printf("sources (--midi-in):\n");
            midiin_print_sources();
            return 0;
        }
        if (strcmp(argv[i], "--shot") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "--shot needs an output path\n"); return 2; }
            int w = 640, h = 480, menu = -1, hx = -1, hy = -1;
            unsigned long long editors = 0;
            for (int j = i + 2; j < argc; j++) {
                if (strchr(argv[j], 'x')) sscanf(argv[j], "%dx%d", &w, &h);
                else if (strcmp(argv[j], "key") == 0) editors |= 1;
                else if (strcmp(argv[j], "drum") == 0) editors |= 2;
                else if (strcmp(argv[j], "list") == 0) editors |= 4;
                else if (strcmp(argv[j], "open") == 0) editors |= 8;
                else if (strcmp(argv[j], "save") == 0) editors |= 16;
                else if (strcmp(argv[j], "ask") == 0) editors |= 32;
                else if (strcmp(argv[j], "tall") == 0) editors |= 64;
                else if (strcmp(argv[j], "zoomin") == 0) editors |= 128;
                else if (strcmp(argv[j], "metro") == 0) editors |= 256;
                else if (strcmp(argv[j], "keyzoom") == 0) editors |= 512;
                else if (strcmp(argv[j], "lane") == 0) editors |= 33554432;
                else if (strcmp(argv[j], "folder") == 0) editors |= 67108864;
                else if (strcmp(argv[j], "folderclosed") == 0) editors |= 67108864ull | 134217728ull;
                else if (strcmp(argv[j], "prefs") == 0) editors |= 1024;
                else if (strcmp(argv[j], "keys") == 0) editors |= 268435456;
                else if (strcmp(argv[j], "duck") == 0) editors |= 536870912;
                else if (strcmp(argv[j], "duckshape") == 0) editors |= 1073741824;
                else if (strcmp(argv[j], "sig") == 0) editors |= 2147483648u;
                else if (strcmp(argv[j], "prefsbuffer") == 0) editors |= 4294967296ull;
                else if (strcmp(argv[j], "playhead") == 0) editors |= 8589934592ull;
                else if (strcmp(argv[j], "audio") == 0) editors |= 17179869184ull;
                else if (strcmp(argv[j], "dropline") == 0) editors |= 34359738368ull;
                else if (strcmp(argv[j], "meter") == 0) editors |= 274877906944ull;
                else if (strcmp(argv[j], "automation") == 0) editors |= 549755813888ull;
                else if (strcmp(argv[j], "fades") == 0) editors |= 2199023255552ull;
                else if (strcmp(argv[j], "arm") == 0) editors |= 17179869184ull | 17592186044416ull;
                else if (strcmp(argv[j], "toolmenu") == 0) editors |= 35184372088832ull;
                else if (strcmp(argv[j], "progress") == 0) editors |= 8796093022208ull;
                else if (strcmp(argv[j], "fadepane") == 0) editors |= 2199023255552ull | 4398046511104ull;
                else if (strcmp(argv[j], "songmarks") == 0) editors |= 1099511627776ull;
                else if (strcmp(argv[j], "tempofold") == 0) editors |= 68719476736ull;
                else if (strcmp(argv[j], "sigfold") == 0) editors |= 137438953472ull;
                else if (strcmp(argv[j], "master") == 0) editors |= 2048;
                else if (strcmp(argv[j], "punch") == 0) editors |= 4096;
                else if (strcmp(argv[j], "inspector") == 0) editors |= 8192;
                else if (strcmp(argv[j], "ccauto") == 0) editors |= 281474976710656ull;
                else if (strcmp(argv[j], "update") == 0) editors |= 562949953421312ull;
                else if (strcmp(argv[j], "faders") == 0) editors |= 140737488355328ull;
                else if (strcmp(argv[j], "zoomout") == 0) editors |= 524288;
                else if (strcmp(argv[j], "dmgbg") == 0) editors |= 70368744177664ull;
                else if (strcmp(argv[j], "autosnap") == 0) editors |= 2097152;
                else if (strcmp(argv[j], "selpart") == 0) editors |= 1048576;
                else if (strcmp(argv[j], "tempo") == 0) editors |= 16384;
                else if (strcmp(argv[j], "quantize") == 0) editors |= 4194304;
                else if (strcmp(argv[j], "picker") == 0) editors |= 8388608;
                else if (strcmp(argv[j], "popup") == 0) editors |= 16777216;
                else if (strcmp(argv[j], "sig") == 0) editors |= 32768;
                else if (strcmp(argv[j], "position") == 0) editors |= 65536;
                else if (strcmp(argv[j], "partinfo") == 0) editors |= 131072;
                else if (strcmp(argv[j], "drumsound") == 0) editors |= 262144;
                else if (strncmp(argv[j], "hover=", 6) == 0) sscanf(argv[j] + 6, "%d,%d", &hx, &hy);
                else menu = atoi(argv[j]);
            }
            return shot(opt.file, argv[i + 1], w, h, menu, editors, hx, hy);
        }
        if (strcmp(argv[i], "--midi") == 0 && i + 1 < argc) { opt.midi_match = argv[++i]; continue; }
        if (strcmp(argv[i], "--midi-in") == 0 && i + 1 < argc) { opt.midi_in_match = argv[++i]; continue; }
        if (argv[i][0] == '-') { fprintf(stderr, "unknown option %s\n", argv[i]); return 2; }
        opt.file = argv[i];
    }

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    /* Preferences and the auto-save backup live with the other per-user files; without a home
     * directory both are simply off. */
    char prefs_path[1024] = "", backup_path[1024] = "";
    const char *home = portable_home();
    if (home && home[0]) {
        char dir[1024];
#ifdef _WIN32
        const char *appdata = getenv("APPDATA");                              /* Windows keeps per-user files in %APPDATA% */
        snprintf(dir, sizeof dir, "%s/Trak92", appdata && appdata[0] ? appdata : home);
#else
        snprintf(dir, sizeof dir, "%s/Library/Application Support/Trak92", home);
#endif
        {                                                                    /* the program was called Miditrak: its preferences and backup move to the new folder, once */
            char old[1024];
            snprintf(old, sizeof old, "%s/Library/Application Support/Miditrak", home);
            struct stat st;
            if (stat(dir, &st) != 0 && stat(old, &st) == 0) portable_rename(old, dir);
        }
        ensure_dir(dir);
        snprintf(prefs_path, sizeof prefs_path, "%s/preferences", dir);
        snprintf(backup_path, sizeof backup_path, "%s/Backup.mtk", dir);
    }
    opt.prefs_path = prefs_path[0] ? prefs_path : NULL;
    opt.backup_path = backup_path[0] ? backup_path : NULL;

    Screen screen;
    App app;
    if (!app_init(&app, &opt)) return 1;
    if (!screen_init(&screen, "Trak92", 1)) return 1;
    screen.redraw = redraw;
    screen.redraw_ud = &app;
    app.open_url = open_url;
    app.check_update = spawn_update_check;
    app.check_update_ud = &app;
    pinch_init(wake_loop);
    dragpreview_install(screen.win);                              /* (a Mac: learn of a file being dragged in before it is dropped) */
    if (getenv("TRAK92_DRAG_SELFTEST")) { int ok = dragpreview_selftest(); screen_close(&screen); return ok ? 0 : 1; }
    static PumpContext pump_context;
    pump_context.app = &app;
    pump_context.screen = &screen;
    app.pump = job_pump;
    app.pump_ud = &pump_context;
    char *base = SDL_GetBasePath();                                        /* where the program is: the manual is looked for there */
    if (base) {
        snprintf(app.manual_base, sizeof app.manual_base, "%s", base);
        SDL_free(base);
    }
    app.set_zoom = set_zoom;
    app.set_zoom_ud = &screen;
    app.zoom = screen.zoom;

    /* The once-a-day look for a newer release, quietly: a failure says nothing, and a notice only
     * appears when there is one to show (see update.h). No preferences file (a machine with no
     * home folder): no check. */
    if (prefs_path[0] && (int64_t)time(NULL) - app.prefs.update_checked > UPDATE_CHECK_PERIOD)
        app_check_updates(&app, 0);

    /* The metronome's own sound. No audio device (or no sound card) is not an error: the MIDI click stays. */
    Beep *beep = beep_open_with(app.prefs.audio_device, app.prefs.audio_frames);       /* the device and buffer size from the preferences */
    if (beep) {
        app_set_beep(&app, beep_click_sink, beep_pitches, beep);
        g_audio.beep = beep;
        g_audio.app = &app;
        app_set_audio(&app, audio_count, audio_name, audio_configure, &g_audio);
        app_set_audio_input_devices(&app, audio_in_count, audio_in_name);
        if (app.prefs.audio_device[0] && strcmp(beep_device(beep), app.prefs.audio_device) != 0)
            fprintf(stderr, "audio output \"%s\" is not available: the system default is in use\n", app.prefs.audio_device);
    }
    g_audio.app = &app;
    g_audio.dev = audiodev_open(app.prefs.audio_device, app.prefs.audio_input, app.prefs.audio_frames);        /* where the audio tracks play */
    if (g_audio.dev) { app_set_audio_engine(&app, audiodev_engine(g_audio.dev)); app_set_audio_inputs(&app, audiodev_input_channels(g_audio.dev)); app_set_audio_outputs(&app, audiodev_output_channels(g_audio.dev)); app_set_audio_latency(&app, audiodev_latency_frames(g_audio.dev) + audiodev_input_latency_frames(g_audio.dev)); }
    else fprintf(stderr, "no audio output for the audio tracks\n");
    if (g_audio.dev && !audiodev_input_as_asked(g_audio.dev)) fprintf(stderr, "audio input \"%s\" is not available: the output's own inputs are in use\n", app.prefs.audio_input);
    if (!beep) {
        fprintf(stderr, "no audio output (%s): the beep is unavailable, the click is sent as a MIDI note\n", SDL_GetError());
        app_beep_failed(&app);
    }

    /* The pointer shapes for the ends of a part: the arrow is the system's, the others are drawn in cursorart.c. */
    _Static_assert((int)ARR_CURSOR_TRIM == (int)CURSOR_ART_TRIM && (int)ARR_CURSOR_LOOP == (int)CURSOR_ART_LOOP && (int)ARR_CURSOR_VSIZE == (int)CURSOR_ART_VSIZE && (int)ARR_CURSOR_PENCIL == (int)CURSOR_ART_PENCIL && (int)ARR_CURSOR_ERASER == (int)CURSOR_ART_ERASER &&
                   (int)ARR_CURSOR_SCISSORS == (int)CURSOR_ART_SCISSORS && (int)ARR_CURSOR_FADE == (int)CURSOR_ART_FADE &&
                   (int)ARR_CURSOR_GLUE == (int)CURSOR_ART_GLUE && (int)ARR_CURSOR_MUTE == (int)CURSOR_ART_MUTE && (int)ARR_CURSOR_ZOOM == (int)CURSOR_ART_ZOOM && (int)ARR_CURSOR_BRUSH == (int)CURSOR_ART_BRUSH, "cursor kinds line up");
    SDL_Cursor *cursors[ARR_CURSORS] = {SDL_GetDefaultCursor()};
    for (int kind = 1; kind < ARR_CURSORS; kind++) {
        uint8_t data[CURSOR_BYTES], mask[CURSOR_BYTES];
        int hx, hy;
        if (cursor_art(kind, data, mask, &hx, &hy)) cursors[kind] = SDL_CreateCursor(data, mask, CURSOR_SIZE, CURSOR_SIZE, hx, hy);
        if (!cursors[kind]) cursors[kind] = cursors[0];             /* no custom cursors here: the arrow will do */
    }
    int cursor_shown = ARR_CURSOR_ARROW;
    double last_draw = 0;                                           /* idle, the screen is still repainted twice a second */
    double frame_cost_ms = 0;
    double present_end = 0, refresh = 0;                            /* when the last frame's present returned (at a vblank), and the time between those: the display's refresh */
    int latch = getenv("TRAK92_NOLATCH") == NULL;
    int vsync_applied = -1;

    while (app.running) {
        SDL_Event e;
        int dirty = 0;
        /* While the song plays the playhead moves, so wake often; while a button is held a drag may
         * scroll at an edge, so wake fairly often; otherwise twice a second keeps the clock honest. */
        int wait = app_animating(&app) ? (frame_cost_ms > SLOW_FRAME_MS ? 33 : 16) : (app_waiting_for_tip(&app) || app.mouse_down) ? 60 : 500;      /* (a machine that takes long over a frame draws 30 a second, not 60) */
        if ((app.midi || app.midi_in) && wait > 40) wait = 40;       /* so the MIDI lamps come on when a message does */
        if (!SDL_GetKeyboardFocus() && wait > 40) wait = 40;         /* while another program is in front, look for a file being dragged in */
        if (!SDL_WaitEventTimeout(&e, wait)) dirty = clock_now() - last_draw >= 0.5;
        else do {
            dirty = 1;
            handle_event(&app, &screen, &e);
        } while (SDL_PollEvent(&e));

        {                                                            /* a file dragged in from outside: SDL says nothing until it is dropped, so the pointer is watched instead */
            int over = 0, hx = 0, hy = 0;
            DragInfo di;
            if (dragpreview_get(&di)) {                              /* the system says so (a Mac): where, and which file */
                over = 1;
                screen_to_logical(&screen, (int)di.x, (int)di.y, &hx, &hy);
            } else if (!SDL_GetKeyboardFocus()) {
                int gx, gy, wx, wy, ww, wh;
                Uint32 buttons = SDL_GetGlobalMouseState(&gx, &gy);
                SDL_GetWindowPosition(screen.win, &wx, &wy);
                SDL_GetWindowSize(screen.win, &ww, &wh);
                if ((buttons & SDL_BUTTON_LMASK) && gx >= wx && gx < wx + ww && gy >= wy && gy < wy + wh) { over = 1; screen_to_logical(&screen, gx - wx, gy - wy, &hx, &hy); }
            }
            if (app_drop_hover(&app, over, hx, hy)) dirty = 1;
            if (app_drop_preview(&app, over && dragpreview_get(&di) ? di.first : NULL)) dirty = 1;
        }
        {                                                            /* a pinch on the trackpad (AppKit's; SDL does not report one) */
            double pinched = pinch_take();
            if (pinched != 0.0) {
                app_set_mods(&app, modifier_bits(SDL_GetModState()));
                app_pinch(&app, app.mouse_x, app.mouse_y, pinched * PINCH_PER_MAGNIFICATION);
                dirty = 1;
            }
        }
        audio_watchdog(&g_audio, &app.prefs);
        int cursor = app_cursor(&app);
        if (cursor != cursor_shown) { SDL_SetCursor(cursors[cursor]); cursor_shown = cursor; }

        if (app.prefs.vsync != vsync_applied) { vsync_applied = app.prefs.vsync; screen_set_vsync(&screen, vsync_applied); refresh = 0; }       /* (the Preferences switch: at once) */
        app.zoom = screen.zoom;
        app_update(&app);
        if (dirty || app_animating(&app)) {
            if (latch && app.prefs.vsync && app.mouse_down && refresh > 0.006 && refresh < 0.040 && clock_now() - present_end < 1.5 * refresh) {
                /* A drag, with vsync: the frame is shown at the next vblank whenever it is drawn, so draw it as late as will still make it (a few milliseconds before), and the picture is of where the pointer is
                 * then, not up to a refresh ago: what is dragged keeps closer to the pointer, which the system draws without delay. */
                double wake = present_end + refresh - 0.005;
                double now = clock_now();
                if (wake > now + 0.001) {
                    SDL_Delay((Uint32)((wake - now) * 1000.0));
                    while (SDL_PollEvent(&e)) handle_event(&app, &screen, &e);
                }
            }
            double began = thread_cpu_ms();
            app_draw(&app, &screen.fb);
            screen_present(&screen);
            double done = clock_now();
            double interval = done - present_end;
            if (present_end > 0 && interval > 0.006 && interval < 0.040 && (refresh == 0 || interval < refresh * 1.3)) refresh = refresh > 0 ? refresh * 0.9 + interval * 0.1 : interval;      /* (a frame that missed a vblank took two: not the refresh) */
            present_end = done;
            last_draw = done;
            frame_cost_ms += (thread_cpu_ms() - began - frame_cost_ms) * 0.1;      /* a running average of the processor time a frame takes (not the wait for the display) */
        }
    }

    SDL_SetCursor(cursors[0]);
    for (int kind = 1; kind < ARR_CURSORS; kind++) if (cursors[kind] != cursors[0]) SDL_FreeCursor(cursors[kind]);
    if (update_thread) SDL_WaitThread(update_thread, NULL);    /* a check still fetching finishes first: curl gives up after 6 s */
    screen_close(&screen);
    app_close(&app);                                      /* the dispatcher thread is gone before the beep is */
    audiodev_close(g_audio.dev);                          /* (the app let go of its plan in app_close) */
    beep_close(beep);
    SDL_Quit();
    return 0;
}
