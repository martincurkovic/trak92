#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/audioengine.h"
#include "core/audioplan.h"

#define RATE 44100

static int near_f(double a, double b, double tol) { return fabs(a - b) <= tol; }

/* A WAV in the song's audio folder: `frames` frames, every sample `value` (or a ramp i/frames if value < 0), at `rate`. Returns its name. */
static const char *make_file(AudioFiles *af, const char *stem, int frames, float value, int channels, int rate, char *name) {
    char path[1400];
    af_new_name(af, stem, name, AUDIO_FILE_MAX, path, sizeof path);
    WavWriter *w = wavw_open(path, channels, rate, NULL);
    float *buf = malloc((size_t)frames * (size_t)channels * sizeof *buf);
    for (int i = 0; i < frames; i++)
        for (int c = 0; c < channels; c++) buf[i * channels + c] = value >= 0 ? value : (float)i / (float)frames;
    wavw_write(w, buf, frames);
    wavw_close(w);
    free(buf);
    return name;
}

static Track *add_audio(Song *s, const char *name) {
    Track *t = song_add_track(s, name, 0);
    t->audio = 1;
    return t;
}

static Part *add_region(Track *t, int start, int length, const char *file) {
    Part *p = track_add_part(t, start, length, "r");
    snprintf(p->file, sizeof p->file, "%s", file);
    return p;
}

/* A sidechain duck follows an audio track: it dips where that track gets loud (the threshold below full scale, the clip gain counted), not again within 50 ms. */
static void test_audio_duck(void) {
    AudioFiles *af = af_new();
    char name[AUDIO_FILE_MAX], path[1400];
    af_new_name(af, "pulses", name, AUDIO_FILE_MAX, path, sizeof path);
    WavWriter *w = wavw_open(path, 1, RATE, NULL);
    float *buf = calloc((size_t)RATE * 3, sizeof *buf);
    for (int i = 0; i < 4410; i++) buf[RATE / 2 + i] = 0.8f;               /* a burst at 0.5 s */
    for (int i = 0; i < 100; i++) buf[RATE / 2 + 4410 + 600 + i] = 0.8f;   /* a blip just after it: a new rise, more than 50 ms on */
    for (int i = 0; i < 4410; i++) buf[RATE * 3 / 2 + i] = 0.05f;          /* a quiet one at 1.5 s (-26 dB) */
    for (int i = 0; i < 4410; i++) buf[RATE * 2 + RATE / 4 + i] = 0.8f;    /* another at 2.25 s */
    wavw_write(w, buf, RATE * 3);
    wavw_close(w);
    free(buf);
    Song s;
    song_init(&s, 480);                                                      /* 960 ticks a second */
    Track *src = add_audio(&s, "Kick");
    add_region(src, 0, 2880, name);
    char pad[AUDIO_FILE_MAX];
    make_file(af, "pad", RATE * 3, 0.3f, 1, RATE, pad);
    Track *pt = add_audio(&s, "Pad");
    add_region(pt, 0, 2880, pad);
    pt->duck = (DuckSettings){.amount = 60, .source = DUCK_TRACK, .track = 0, .shape = DUCK_HARD, .release = DUCK_REL_8};
    AudioPlan *p = audioplan_build(&s, af, RATE);
    const MixAuto *au = audioplan_autos(p);
    CHECK(au[1].duck.n == 3);                                                 /* the burst at 0.5 s, the blip, and 2.25 s; the quiet one (-26 dB) is under the usual 24 dB threshold */
    CHECK(llabs(au[1].duck.start[0] - RATE / 2) < RATE / 50 && llabs(au[1].duck.start[2] - RATE * 9 / 4) < RATE / 50);
    audioplan_free(p);

    pt->duck_threshold = 30;                                                  /* -30 dB: the quiet one counts too */
    p = audioplan_build(&s, af, RATE);
    CHECK(audioplan_autos(p)[1].duck.n == 4);
    audioplan_free(p);
    pt->duck_threshold = 6;                                                   /* -6 dB: the loud ones (-2 dB) still count, the quiet one does not */
    p = audioplan_build(&s, af, RATE);
    CHECK(audioplan_autos(p)[1].duck.n == 3);
    audioplan_free(p);
    src->parts[0].gain = -120;                                                /* the source's clip turned down 12 dB: 0.8 is now -14 dB, under -6 */
    p = audioplan_build(&s, af, RATE);
    CHECK(audioplan_autos(p)[1].duck.n == 0);
    audioplan_free(p);
    src->parts[0].gain = 0;
    src->parts[0].mute = 1;                                                   /* a muted source still triggers: that is a sidechain */
    p = audioplan_build(&s, af, RATE);
    CHECK(audioplan_ids(p)[0] == 1 && audioplan_autos(p)[0].duck.n == 3);        /* (the muted source plays nothing, so the pad is the plan's only track) */
    audioplan_free(p);
    song_free(&s);
    af_free(af);
}

static void test_plan(void) {
    AudioFiles *af = af_new();
    char loud[AUDIO_FILE_MAX], other[AUDIO_FILE_MAX];
    make_file(af, "loud", RATE, 1.0f, 1, RATE, loud);
    make_file(af, "other", 22050, 0.5f, 2, 22050, other);
    Song s;
    song_init(&s, 480);                                                              /* 120 bpm: 960 ticks a second */
    Track *a = add_audio(&s, "A");
    a->volume = -60; a->pan = -100;
    Part *r = add_region(a, 960, 1920, loud);                                        /* from 1 s, for 2 s */
    song_add_track(&s, "Midi", 1);                                                   /* a MIDI track: not in the plan */
    Track *b = add_audio(&s, "B");
    Part *r2 = add_region(b, 0, 960, other);
    r2->file_offset_us = 500000;
    Part *r3 = add_region(b, 1920, 1920, other);
    r3->loop_len = 480;                                                              /* a 0.5 s pattern repeated for 2 s */
    AudioPlan *p = audioplan_build(&s, af, RATE);
    int n;
    const MixTrack *tr = audioplan_tracks(p, &n);
    CHECK(p && n == 2 && audioplan_regions(p) == 3 && audioplan_rate(p) == RATE);
    CHECK(near_f(tr[0].gain, 0.5011872, 1e-5) && near_f(tr[0].pan, -1.0, 1e-9) && tr[0].nregions == 1 && !tr[0].mute);
    CHECK(tr[0].regions[0].start == RATE && tr[0].regions[0].length == 2 * RATE && tr[0].regions[0].offset == 0 && !tr[0].regions[0].loop && tr[0].regions[0].fade == 88);
    CHECK(near_f(tr[1].gain, 1.0, 1e-9) && tr[1].nregions == 2 && tr[1].regions[0].start == 0 && tr[1].regions[0].length == RATE);
    CHECK(tr[1].regions[0].offset == 11025);                                         /* 0.5 s into a 22050 Hz file */
    CHECK(tr[1].regions[1].start == 2 * RATE && tr[1].regions[1].loop && tr[1].regions[1].content == 11025);              /* 0.5 s of the file repeats */
    CHECK(audioplan_end(p) == 4 * RATE);
    audioplan_free(p);
    a->audio_mono = 1;                                                               /* the track's Mono setting reaches the mixer */
    p = audioplan_build(&s, af, RATE);
    tr = audioplan_tracks(p, &n);
    CHECK(tr[0].mono == 1 && tr[1].mono == 0);
    audioplan_free(p);
    a->audio_mono = 0;

    /* the tempo map decides frames: at 60 bpm from the start, a tick is twice as long; and frames convert back */
    song_set_tempo(&s, 0, 60.0);
    CHECK(audio_frame_at_tick(&s, RATE, 480) == RATE && near_f(audio_tick_at_frame(&s, RATE, RATE), 480, 1e-6));
    p = audioplan_build(&s, af, RATE);
    tr = audioplan_tracks(p, &n);
    CHECK(tr[0].regions[0].start == 2 * RATE && tr[0].regions[0].length == 4 * RATE);        /* the same ticks, twice the time: the region does not stretch the file, it just lasts longer */
    audioplan_free(p);
    song_set_tempo(&s, 0, 120.0);

    /* what is left out: a part that is muted or has no file, a missing file, a muted track, and a track with nothing left to play */
    r->mute = 1;
    p = audioplan_build(&s, af, RATE);
    tr = audioplan_tracks(p, &n);
    CHECK(n == 1 && audioplan_regions(p) == 2);
    audioplan_free(p);
    r->mute = 0;
    snprintf(r->file, sizeof r->file, "Audio/not-there.wav");
    p = audioplan_build(&s, af, RATE);
    CHECK(audioplan_tracks(p, &n) && n == 1);
    audioplan_free(p);
    snprintf(r->file, sizeof r->file, "%s", loud);
    b->mute = 1;
    p = audioplan_build(&s, af, RATE);
    CHECK(audioplan_tracks(p, &n) && n == 1 && audioplan_regions(p) == 1);
    audioplan_free(p);
    b->mute = 0;
    s.tracks[1].solo = 1;                                                            /* a soloed MIDI track: no audio track is heard */
    p = audioplan_build(&s, af, RATE);
    audioplan_tracks(p, &n);
    CHECK(n == 0 && audioplan_end(p) == 0);
    audioplan_free(p);
    s.tracks[1].solo = 0;
    s.tracks[0].solo = 1;                                                            /* soloed itself: heard, and B is not */
    p = audioplan_build(&s, af, RATE);
    CHECK(audioplan_tracks(p, &n) && n == 1 && audioplan_regions(p) == 1);
    audioplan_free(p);
    s.tracks[0].solo = 0;

    /* how long a region may be made: to the end of its file, through the tempo map (loud is one second: 960 ticks at 120 bpm), unlimited when it loops or the file is missing */
    {
        Part *rr = &s.tracks[0].parts[0];                                            /* "loud", from tick 960, 1920 long */
        CHECK(audio_part_max_length(&s, af, rr) == 960);
        rr->file_offset_us = 250000;
        CHECK(audio_part_max_length(&s, af, rr) == 720);                             /* a quarter of a second into the file */
        rr->file_offset_us = 2000000;
        CHECK(audio_part_max_length(&s, af, rr) == 1);                               /* already past the end: the least there is */
        rr->file_offset_us = 0;
        song_set_tempo(&s, 0, 60.0);
        CHECK(audio_part_max_length(&s, af, rr) == 480);                             /* slower: the same second is fewer ticks */
        song_set_tempo(&s, 0, 120.0);
        rr->loop_len = 480;
        CHECK(audio_part_max_length(&s, af, rr) == INT_MAX);                         /* a loop repeats, so it can be any length */
        rr->loop_len = 0;
        char keep[AUDIO_FILE_MAX];
        snprintf(keep, sizeof keep, "%s", rr->file);
        snprintf(rr->file, sizeof rr->file, "Audio/not-there.wav");
        CHECK(audio_part_max_length(&s, af, rr) == INT_MAX);
        snprintf(rr->file, sizeof rr->file, "%s", keep);
    }

    /* no output: the track is not in the plan (it plays nowhere) */
    snprintf(s.tracks[0].port, NAME_MAX_LEN, "%s", PORT_NONE);
    p = audioplan_build(&s, af, RATE);
    audioplan_tracks(p, &n);
    CHECK(n == 1 && audioplan_regions(p) == 2);
    audioplan_free(p);
    s.tracks[0].port[0] = 0;

    /* a clip's own gain: in the plan and so in what is heard and exported, on top of the track's fader, from -inf to +24 dB */
    CHECK(audio_clip_gain_of(0) == 1.0f && near_f(audio_clip_gain_of(-60), 0.5011872, 1e-5) && near_f(audio_clip_gain_of(240), 15.848932, 1e-4) && audio_clip_gain_of(-600) == 0.0f && audio_clip_gain_of(-900) == 0.0f && near_f(audio_clip_gain_of(1000), 15.848932, 1e-4));
    s.tracks[0].parts[0].gain = 60;
    p = audioplan_build(&s, af, RATE);
    tr = audioplan_tracks(p, &n);
    CHECK(near_f(tr[0].regions[0].gain, 1.9952623, 1e-5) && tr[1].regions[0].gain == 1.0f);                        /* +6 dB on the first clip only */
    audioplan_free(p);
    s.tracks[0].parts[0].gain = 0;

    /* a region's fades: from microseconds to frames, never longer than the region; the curves too */
    s.tracks[0].parts[0].fade_in_us = 250000; s.tracks[0].parts[0].fade_out_us = 99000000; s.tracks[0].parts[0].fade_in_curve = FADE_EQUAL_POWER;
    p = audioplan_build(&s, af, RATE);
    tr = audioplan_tracks(p, &n);
    CHECK(tr[0].regions[0].fade_in == RATE / 4 && tr[0].regions[0].fade_out == tr[0].regions[0].length && tr[0].regions[0].curve_in == 1 && tr[0].regions[0].curve_out == 0 && tr[1].regions[0].fade_in == 0 && tr[1].regions[0].fade_out == 0);
    audioplan_free(p);
    s.tracks[0].parts[0].fade_out_curve = FADE_SCURVE; s.tracks[0].parts[0].fade_in_curve = FADE_FAST;           /* every curve goes to the mixer as it is, and a value out of range is a straight line */
    p = audioplan_build(&s, af, RATE);
    tr = audioplan_tracks(p, &n);
    CHECK(tr[0].regions[0].curve_in == FADE_FAST && tr[0].regions[0].curve_out == FADE_SCURVE);
    audioplan_free(p);
    s.tracks[0].parts[0].fade_in_curve = 99;
    p = audioplan_build(&s, af, RATE);
    tr = audioplan_tracks(p, &n);
    CHECK(tr[0].regions[0].curve_in == FADE_LINEAR);
    audioplan_free(p);
    s.tracks[0].parts[0].fade_in_us = s.tracks[0].parts[0].fade_out_us = s.tracks[0].parts[0].fade_in_curve = s.tracks[0].parts[0].fade_out_curve = 0;

    /* automation: the plan has the lanes in frames (through the tempo map), only for the tracks that have them */
    track_auto_set(&s.tracks[0], AUTO_VOLUME, 0, 0);
    track_auto_set(&s.tracks[0], AUTO_VOLUME, 960, -600);
    track_auto_set(&s.tracks[0], AUTO_PAN, 480, 50);
    p = audioplan_build(&s, af, RATE);
    const MixAuto *au = audioplan_autos(p);
    tr = audioplan_tracks(p, &n);
    CHECK(n == 2 && au[0].volume.n == 2 && au[0].volume.points[0].frame == 0 && au[0].volume.points[1].frame == RATE && au[0].volume.points[1].value == -600.0f);
    CHECK(au[0].volume.smooth == 0);
    CHECK(au[0].pan.n == 1 && au[0].pan.points[0].frame == RATE / 2 && au[0].pan.points[0].value == 50.0f && au[1].volume.n == 0 && au[1].pan.n == 0);
    audioplan_free(p);
    int64_t plain = audioplan_tracks(p = audioplan_build(&s, af, RATE), &n)[0].regions[0].start;                 /* the track's own delay moves its regions: later if positive, earlier (even before the song starts) if negative */
    audioplan_free(p);
    s.tracks[0].audio_delay_ms = 250;
    p = audioplan_build(&s, af, RATE);
    CHECK(audioplan_tracks(p, &n)[0].regions[0].start == plain + RATE / 4);
    audioplan_free(p);
    s.tracks[0].audio_delay_ms = -250;
    p = audioplan_build(&s, af, RATE);
    CHECK(audioplan_tracks(p, &n)[0].regions[0].start == plain - RATE / 4 && audioplan_tracks(p, &n)[0].regions[0].length > 0);
    audioplan_free(p);
    s.tracks[0].audio_delay_ms = 0;
    s.tracks[0].auto_smooth = 1;                                          /* a smooth track: its lanes say so */
    p = audioplan_build(&s, af, RATE);
    CHECK(audioplan_autos(p)[0].volume.smooth == 1 && audioplan_autos(p)[0].pan.smooth == 1);
    audioplan_free(p);
    s.tracks[0].auto_smooth = 0;
    track_auto_remove(&s.tracks[0], AUTO_VOLUME, 1);
    track_auto_remove(&s.tracks[0], AUTO_VOLUME, 0);
    track_auto_remove(&s.tracks[0], AUTO_PAN, 0);

    /* phase invert and the duck: the plan carries them (the duck's triggers and dip lengths in frames through the tempo map, here a grid of quarter notes at 120 bpm, each dip an eighth note long),
     * and the monitoring of the track's input is turned over too */
    s.tracks[0].audio_invert = 1;
    s.tracks[0].duck = (DuckSettings){.amount = 50, .source = DUCK_GRID, .grid = DUCK_GRID_4, .shape = DUCK_HARD, .release = DUCK_REL_8};
    p = audioplan_build(&s, af, RATE);
    au = audioplan_autos(p);
    tr = audioplan_tracks(p, &n);
    CHECK(n == 2 && tr[0].invert == 1 && tr[1].invert == 0 && au[1].duck.n == 0);
    CHECK(au[0].duck.n >= 2 && au[0].duck.start[0] == 0 && au[0].duck.start[1] == RATE / 2 && au[0].duck.len[0] == RATE / 4 && au[0].duck.longest == RATE / 4 && au[0].duck.amount == 0.5f && au[0].duck.shape == DUCK_HARD);
    int nm = 0;
    const MonitorSource *ms = audioplan_monitors(p, &nm);
    CHECK(nm >= 1 && ms[0].track == 0 && ms[0].gain < 0.0f && (nm < 2 || ms[1].gain > 0.0f));
    audioplan_free(p);
    s.tracks[0].duck.amount = 0;                                                           /* an amount of nothing: no duck */
    p = audioplan_build(&s, af, RATE);
    CHECK(audioplan_autos(p)[0].duck.n == 0);
    audioplan_free(p);
    s.tracks[0].audio_invert = 0;
    memset(&s.tracks[0].duck, 0, sizeof s.tracks[0].duck);

    /* where a track plays: nothing set is the first two; a stereo track's pair or a mono track's one output; the monitored input goes the same way */
    s.tracks[0].audio_out = 0;
    p = audioplan_build(&s, af, RATE);
    const MixRoute *rt = audioplan_routes(p);
    CHECK(rt[0].first == 0 && rt[0].single == 0 && rt[1].first == 0 && rt[1].single == 0);
    audioplan_free(p);
    s.tracks[0].audio_mono = 0; s.tracks[0].audio_out = 3;                                   /* a stereo track: the third pair, outputs 5-6 */
    s.tracks[2].audio_mono = 1; s.tracks[2].audio_out = 4;                                   /* a mono one (track 2 is the second audio track; track 1 is MIDI): output 4 alone */
    p = audioplan_build(&s, af, RATE);
    rt = audioplan_routes(p);
    ms = audioplan_monitors(p, &nm);
    CHECK(rt[0].first == 4 && rt[0].single == 0 && rt[1].first == 3 && rt[1].single == 1);
    CHECK(nm >= 2 && ms[0].route.first == 4 && !ms[0].route.single && ms[1].route.first == 3 && ms[1].route.single && ms[1].pan == 0.0f);
    audioplan_free(p);
    s.tracks[0].audio_out = 0; s.tracks[2].audio_out = 0; s.tracks[2].audio_mono = 0;

    /* the volume scale */
    CHECK(audio_gain_of(0) == 1.0f && near_f(audio_gain_of(-60), 0.5011872, 1e-5) && near_f(audio_gain_of(60), 1.9952623, 1e-5) && audio_gain_of(-600) == 0.0f && audio_gain_of(-1000) == 0.0f && near_f(audio_gain_of(500), 1.9952623, 1e-5));
    audioplan_free(NULL);
    song_free(&s);
    af_free(af);
}

/* One audio track, a constant-1 file, hard left, from frame 0 to the end of a long region: the output is the fade in, then 1. */
static AudioPlan *constant_plan(AudioFiles *af, Song *s, int start_tick, int length_ticks) {
    char name[AUDIO_FILE_MAX];
    make_file(af, "const", 4 * RATE, 1.0f, 1, RATE, name);
    song_init(s, 480);
    Track *t = add_audio(s, "T");
    t->pan = -100;
    add_region(t, start_tick, length_ticks, name);
    return audioplan_build(s, af, RATE);
}

static void test_engine_basics(void) {
    AudioFiles *af = af_new();
    Song s;
    AudioPlan *plan = constant_plan(af, &s, 0, 3840);
    AudioEngine *e = audio_engine_new(RATE);
    float out[2 * 4096];
    CHECK(e && audio_engine_rate(e) == RATE && !audio_engine_playing(e));
    audio_engine_render(e, out, 256, 1.0);                                           /* nothing playing, no plan: silence */
    int silent = 1;
    for (int i = 0; i < 512; i++) if (out[i] != 0.0f) silent = 0;
    CHECK(silent && audio_engine_position(e) == 0);

    audio_engine_set_plan(e, plan);
    audio_engine_render(e, out, 256, 1.0);                                           /* a plan, but not playing */
    CHECK(out[0] == 0.0f && !audio_engine_playing(e));
    audio_engine_play(e, 0, 0.0, 0, 0, 0);                                            /* as soon as possible */
    audio_engine_render(e, out, 256, 1.0);
    CHECK(audio_engine_playing(e) && audio_engine_position(e) == 256);
    CHECK(near_f(out[0], 1.0 / 88, 1e-6) && near_f(out[2 * 87], 1.0, 1e-6) && near_f(out[2 * 200], 1.0, 1e-6) && out[1] == 0.0f);   /* the fade, then the file; hard left */
    audio_engine_render(e, out, 100, 1.0);
    CHECK(audio_engine_position(e) == 356 && near_f(out[0], 1.0, 1e-6));
    audio_engine_stop(e);
    audio_engine_render(e, out, 64, 1.0);
    CHECK(!audio_engine_playing(e) && out[0] == 0.0f && audio_engine_position(e) == 356);

    /* the meter: the loudest sample each side since the last look; looking resets it; a track that is not playing has none */
    audio_engine_play(e, 0, 0.0, 0, 0, 0);
    audio_engine_render(e, out, 256, 1.5);
    float ml = -1, mr = -1;
    audio_engine_meter(e, 0, &ml, &mr);
    CHECK(near_f(ml, 1.0, 1e-5) && mr == 0.0f);                                      /* the constant-1 file, hard left */
    audio_engine_meter(e, 0, &ml, &mr);
    CHECK(ml == 0.0f && mr == 0.0f);
    audio_engine_meter(e, 1, &ml, &mr);
    CHECK(ml == 0.0f && mr == 0.0f);
    audio_engine_meter(e, -1, &ml, &mr);
    audio_engine_meter(e, AUDIO_METERS, &ml, &mr);
    CHECK(ml == 0.0f && mr == 0.0f);
    audio_engine_render(e, out, 100, 1.6);
    audio_engine_render(e, out, 100, 1.7);                                           /* two buffers: the meter has the loudest of both */
    audio_engine_meter(e, 0, &ml, &mr);
    CHECK(near_f(ml, 1.0, 1e-5));
    audio_engine_stop(e);
    audio_engine_render(e, out, 64, 1.8);
    audio_engine_meter(e, 0, &ml, &mr);
    CHECK(ml == 0.0f && mr == 0.0f);

    /* from the middle: the cursor starts where it was told */
    audio_engine_play(e, 10000, 0.0, 0, 0, 0);
    audio_engine_render(e, out, 64, 2.0);
    CHECK(audio_engine_position(e) == 10064 && near_f(out[0], 1.0, 1e-6));
    audio_engine_play(e, 20000, 0.0, 0, 0, 0);                                        /* two requests before a callback: the last one wins */
    audio_engine_play(e, 30000, 0.0, 0, 0, 0);
    audio_engine_render(e, out, 64, 2.1);
    CHECK(audio_engine_position(e) == 30064);
    audio_engine_play(e, -5, 0.0, 0, 0, 0);                                           /* a start before the beginning is the beginning */
    audio_engine_render(e, out, 8, 2.2);
    CHECK(audio_engine_position(e) == 8);
    audio_engine_free(e);
    audio_engine_free(NULL);
    song_free(&s);
    af_free(af);
}

static void test_engine_timing(void) {
    AudioFiles *af = af_new();
    Song s;
    AudioPlan *plan = constant_plan(af, &s, 0, 3840);
    AudioEngine *e = audio_engine_new(RATE);
    audio_engine_set_plan(e, plan);
    float out[2 * 1024];

    /* a start at an instant: silence until the buffer that holds it, then the file begins exactly there */
    double t0 = 100.0, dt = 256.0 / RATE;
    audio_engine_play(e, 0, t0 + 0.0075, 0, 0, 0);                                    /* 7.5 ms after the first buffer begins: 330.75 frames in */
    audio_engine_render(e, out, 256, t0);                                             /* the whole buffer is before it */
    int silent = 1;
    for (int i = 0; i < 512; i++) if (out[i] != 0.0f) silent = 0;
    CHECK(silent && audio_engine_position(e) == 0 && audio_engine_playing(e));
    audio_engine_render(e, out, 256, t0 + dt);                                        /* it begins 330.75 - 256 = 74.75 frames into this one */
    int first = -1;
    for (int i = 0; i < 256 && first < 0; i++) if (out[2 * i] != 0.0f) first = i;
    CHECK(first == 75 && audio_engine_position(e) == 256 - 75);                       /* (rounded to the nearest frame) */

    /* a start that is already late: the cursor goes on by what has passed (10 ms = 441 frames) */
    audio_engine_play(e, 0, t0 + 1.0, 0, 0, 0);
    audio_engine_render(e, out, 128, t0 + 1.010);
    CHECK(audio_engine_position(e) == 441 + 128 && near_f(out[0], 1.0, 1e-6));        /* past the fade in */
    audio_engine_render(e, out, 128, t0 + 1.010 + 128.0 / RATE);                      /* from then on, continuous: no second catch-up */
    CHECK(audio_engine_position(e) == 441 + 256);

    /* a start in the future by more than a buffer, in small steps: the audio begins on the right frame whatever the block size */
    int sizes[] = {64, 100, 33, 256};
    for (int k = 0; k < 4; k++) {
        audio_engine_play(e, 0, t0 + 5.0 + 0.0123, 0, 0, 0);
        double bt = t0 + 5.0;
        int rendered = 0, found = -1;
        for (int blk = 0; blk < 40 && found < 0; blk++) {
            int n = sizes[k];
            audio_engine_render(e, out, n, bt + (double)rendered / RATE);
            for (int i = 0; i < n && found < 0; i++) if (out[2 * i] != 0.0f) found = rendered + i;
            rendered += n;
        }
        CHECK(found >= 0 && abs(found - (int)llround(0.0123 * RATE)) <= 1);          /* 542.4 frames, to the frame */
    }
    audio_engine_free(e);
    song_free(&s);
    af_free(af);
}

static void test_engine_loop_and_swap(void) {
    AudioFiles *af = af_new();
    char name[AUDIO_FILE_MAX];
    make_file(af, "ramp", 4 * RATE, -1.0f, 1, RATE, name);                           /* a ramp: every frame has its own value */
    Song s;
    song_init(&s, 480);
    Track *t = add_audio(&s, "T");
    t->pan = -100;
    add_region(t, 0, 3840, name);
    AudioEngine *e = audio_engine_new(RATE);
    audio_engine_set_plan(e, audioplan_build(&s, af, RATE));
    static float out[2 * 4000];

    /* the loop: from 2000 to 2500 the cursor goes round, the same samples each pass */
    audio_engine_play(e, 2000, 0.0, 1, 2000, 2500);
    audio_engine_render(e, out, 1200, 1.0);
    CHECK(audio_engine_position(e) == 2000 + 1200 % 500);
    int same = 1;
    for (int k = 0; k < 500; k++) {
        if (!near_f(out[2 * k], out[2 * (k + 500)], 1e-7) || !near_f(out[2 * k], (double)(2000 + k) / (4.0 * RATE), 1e-6)) same = 0;
    }
    CHECK(same);
    audio_engine_play(e, 2300, 0.0, 1, 2000, 2500);                                    /* the same loop in blocks of every size: identical to one render */
    audio_engine_render(e, out, 1700, 2.0);
    static float pieces[2 * 1700];
    audio_engine_play(e, 2300, 0.0, 1, 2000, 2500);
    int sizes[] = {1, 7, 255, 256, 257, 100, 64, 333}, at = 0, k = 0;
    while (at < 1700) {
        int n = sizes[k++ % 8];
        if (n > 1700 - at) n = 1700 - at;
        audio_engine_render(e, pieces + 2 * at, n, 3.0 + (double)at / RATE);
        at += n;
    }
    int equal = 1;
    for (int i = 0; i < 2 * 1700; i++) if (!near_f(out[i], pieces[i], 1e-7)) equal = 0;
    CHECK(equal);
    audio_engine_play(e, 5000, 0.0, 1, 2000, 2500);                                    /* a start past the loop's end goes round at once */
    audio_engine_render(e, out, 10, 4.0);
    CHECK(audio_engine_position(e) == 2010 && near_f(out[0], 2000.0 / (4.0 * RATE), 1e-6));

    /* a new plan while playing: the next buffer is made from it; the old one is freed (the leak check sees that it is) */
    audio_engine_play(e, 100, 0.0, 0, 0, 0);
    audio_engine_render(e, out, 4, 5.0);
    CHECK(out[2 * 3] != 0.0f);
    s.tracks[0].volume = -600;                                                         /* off */
    audio_engine_set_plan(e, audioplan_build(&s, af, RATE));
    audio_engine_render(e, out, 4, 5.1);
    CHECK(out[2 * 3] == 0.0f && audio_engine_position(e) == 108);                      /* silent, but the transport goes on */
    audio_engine_set_plan(e, NULL);
    audio_engine_render(e, out, 4, 5.2);
    CHECK(out[0] == 0.0f && audio_engine_position(e) == 112);
    audio_engine_free(e);
    song_free(&s);
    af_free(af);
}

/* Monitoring: the device's input goes to the output through a track's volume and pan while the track is being monitored, mono tracks listening to one channel and stereo ones to a pair. */
static void test_monitoring(void) {
    AudioFiles *af = af_new();
    Song s;
    song_init(&s, 480);
    Track *mono = add_audio(&s, "Mono"), *stereo;
    mono->audio_mono = 1;
    stereo = add_audio(&s, "Stereo");
    stereo->audio_mono = 0;
    stereo->audio_in = 2;                                                            /* the second pair: inputs 3 and 4 */
    AudioPlan *plan = audioplan_build(&s, af, RATE);
    int nm;
    const MonitorSource *ms = audioplan_monitors(plan, &nm);
    CHECK(nm == 2 && ms[0].track == 0 && ms[0].channel == 0 && ms[0].channels == 1 && ms[1].track == 1 && ms[1].channel == 2 && ms[1].channels == 2);   /* (tracks with nothing on them are listed: a new track can be listened through) */
    mono->audio_in = 3;                                                              /* "Input 3" */
    audioplan_free(plan);
    plan = audioplan_build(&s, af, RATE);
    ms = audioplan_monitors(plan, &nm);
    CHECK(ms[0].channel == 2);

    AudioEngine *e = audio_engine_new(RATE);
    audio_engine_set_plan(e, plan);
    audio_engine_set_inputs(e, 4);
    CHECK(audio_engine_inputs(e) == 4);
    float in[4 * 64], out[2 * 64];
    for (int i = 0; i < 64; i++) { in[i * 4] = 0.5f; in[i * 4 + 1] = -0.25f; in[i * 4 + 2] = 0.8f; in[i * 4 + 3] = -0.4f; }
    audio_engine_render_in(e, out, in, 4, 64, 1.0);
    float ml = 0, mr = 0, ip = 0;
    int quiet = 1;
    for (int i = 0; i < 128; i++) if (out[i] != 0.0f) quiet = 0;
    CHECK(quiet);                                                                    /* not monitored yet: nothing, though the input is measured */
    audio_engine_input_peak(e, 0, &ip);
    CHECK(near_f(ip, 0.5, 1e-5));
    audio_engine_input_peak(e, 3, &ip);
    CHECK(near_f(ip, 0.4, 1e-5));
    audio_engine_input_peak(e, 3, &ip);
    CHECK(ip == 0.0f);

    audio_engine_set_monitor(e, 0, 1);                                               /* the mono track, listening to input 3 (0.8), centre: constant power */
    audio_engine_render_in(e, out, in, 4, 64, 1.1);
    CHECK(near_f(out[0], 0.8 * 0.70710678, 1e-5) && near_f(out[1], out[0], 1e-6) && near_f(out[126], out[0], 1e-6));
    audio_engine_meter(e, 0, &ml, &mr);
    CHECK(near_f(ml, 0.8 * 0.70710678, 1e-5) && near_f(mr, ml, 1e-6));
    audio_engine_set_monitor(e, 1, 1);                                               /* and the stereo one: inputs 3 and 4 as a pair, as they are: 0.8 left, -0.4 right, added to the other */
    audio_engine_render_in(e, out, in, 4, 64, 1.2);
    CHECK(near_f(out[0], 0.8 * 0.70710678 + 0.8, 1e-5) && near_f(out[1], 0.8 * 0.70710678 - 0.4, 1e-5));
    audio_engine_meter(e, 1, &ml, &mr);
    CHECK(near_f(ml, 0.8, 1e-5) && near_f(mr, 0.4, 1e-5));
    audio_engine_set_monitor(e, 0, 0);
    audio_engine_set_monitor(e, 1, 0);
    audio_engine_render_in(e, out, in, 4, 64, 1.3);
    quiet = 1;
    for (int i = 0; i < 128; i++) if (out[i] != 0.0f) quiet = 0;
    CHECK(quiet);

    /* volume and pan apply; an input the device does not have, no input at all, and a muted track are not heard */
    mono->volume = -60;                                                              /* about -6 dB */
    mono->pan = -100;
    audio_engine_set_plan(e, audioplan_build(&s, af, RATE));
    audio_engine_set_monitor(e, 0, 1);
    audio_engine_render_in(e, out, in, 4, 64, 1.4);
    CHECK(near_f(out[0], 0.8 * 0.5011872, 1e-5) && near_f(out[1], 0.0, 1e-6));
    audio_engine_render_in(e, out, in, 2, 64, 1.5);                                  /* a two-channel device: input 3 is not there */
    CHECK(out[0] == 0.0f);
    audio_engine_render_in(e, out, NULL, 0, 64, 1.6);
    CHECK(out[0] == 0.0f);
    snprintf(mono->input, NAME_MAX_LEN, "%s", PORT_NONE);
    audio_engine_set_plan(e, audioplan_build(&s, af, RATE));
    audio_engine_render_in(e, out, in, 4, 64, 1.7);
    CHECK(out[0] == 0.0f);
    mono->input[0] = 0;
    mono->mute = 1;
    audio_engine_set_plan(e, audioplan_build(&s, af, RATE));
    audio_engine_render_in(e, out, in, 4, 64, 1.8);
    CHECK(out[0] == 0.0f);

    /* monitoring goes on while the transport plays, added to what plays */
    mono->mute = 0;
    char name[AUDIO_FILE_MAX];
    make_file(af, "bed", RATE, 0.25f, 1, RATE, name);
    add_region(stereo, 0, 3840, name);
    audio_engine_set_plan(e, audioplan_build(&s, af, RATE));
    audio_engine_play(e, 0, 0.0, 0, 0, 0);
    audio_engine_render_in(e, out, in, 4, 64, 1.9);
    CHECK(out[2 * 40] > 0.2f && audio_engine_playing(e));                           /* (the file on the stereo track, and the mono track monitored) */
    audio_engine_free(e);
    song_free(&s);
    af_free(af);
}

/* Recording: from the frame the song's position begins to advance, the chosen input channels go to the recorder; in a loop, only the first pass. */
static void test_recording(void) {
    AudioEngine *e = audio_engine_new(RATE);
    audio_engine_set_inputs(e, 4);
    enum { N = 256 };
    static float in[4 * N], out[2 * N];
    int block = 0;
    #define FEED() do { for (int i = 0; i < N; i++) for (int c = 0; c < 4; c++) in[i * 4 + c] = (float)(block * N + i) * 1e-5f * (c + 1) * (c % 2 ? -1 : 1); } while (0)
    const char *path = "build/test_engine_rec_tmp.wav";

    /* straight on: channel 2 of 4, mono, from the first buffer (the song starts at once) */
    AudioRec *r = audiorec_open(path, 1, RATE, 2.0, NULL);
    audio_engine_record_attach(e, r, 1, 1);
    audio_engine_render_in(e, out, in, 4, N, 1.0);                                   /* attached but the song is not playing: nothing is taken */
    CHECK(audiorec_frames(r) == 0);
    audio_engine_play(e, 0, 0.0, 0, 0, 0);
    for (block = 0; block < 4; block++) { FEED(); audio_engine_render_in(e, out, in, 4, N, 2.0 + block * 0.005); }
    audio_engine_stop(e);
    FEED();
    audio_engine_render_in(e, out, in, 4, N, 3.0);                                   /* stopped: not taken */
    audio_engine_record_detach(e);
    int64_t written = 0;
    CHECK(audiorec_frames(r) == 4 * N && audiorec_close(r, &written) && written == 4 * N);
    Wav *w = wav_open(path, NULL);
    CHECK(w && wav_frames(w) == 4 * N);
    if (w) {
        float f[4 * N];
        wav_read(w, 0, 4 * N, f);
        int ok = 1;
        for (int i = 0; i < 4 * N; i++) if (!near_f(f[i], -(float)i * 2e-5f, 1e-6)) ok = 0;                                     /* channel index 1: factor 2, negative */
        CHECK(ok);
        wav_close(w);
    }

    /* a start in the future, partway into a buffer: only the frames from that instant are taken (the song's position begins there) */
    r = audiorec_open(path, 2, RATE, 2.0, NULL);
    audio_engine_record_attach(e, r, 2, 2);                                          /* channels 3 and 4 as a pair */
    double t0 = 10.0;
    audio_engine_play(e, 0, t0 + 100.0 / RATE, 0, 0, 0);                              /* 100 frames into the first buffer */
    block = 0; FEED(); audio_engine_render_in(e, out, in, 4, N, t0);
    CHECK(audiorec_frames(r) == N - 100);
    block = 1; FEED(); audio_engine_render_in(e, out, in, 4, N, t0 + (double)N / RATE);
    CHECK(audiorec_frames(r) == 2 * N - 100);
    audio_engine_stop(e);
    audio_engine_render_in(e, out, in, 4, N, t0 + 0.1);
    audio_engine_record_detach(e);
    CHECK(audiorec_close(r, &written) && written == 2 * N - 100);
    w = wav_open(path, NULL);
    if (w) {
        float f[2 * 2 * N];
        wav_read(w, 0, (int)written, f);
        CHECK(near_f(f[0], (float)(100) * 1e-5f * 3, 1e-6) && near_f(f[1], -(float)(100) * 1e-5f * 4, 1e-6));            /* the first frame taken is input frame 100: channel 3 (factor 3, positive) and 4 (factor 4, negative) */
        wav_close(w);
    }

    /* a pair the device does not have: silence, the length of the take; a mono recorder asked for a pair: nothing */
    r = audiorec_open(path, 2, RATE, 2.0, NULL);
    audio_engine_record_attach(e, r, 3, 2);                                          /* channels 4 and 5: there is no fifth */
    audio_engine_play(e, 0, 0.0, 0, 0, 0);
    block = 0; FEED(); audio_engine_render_in(e, out, in, 4, N, 20.0);
    CHECK(audiorec_frames(r) == N);
    audio_engine_record_detach(e);
    audiorec_close(r, NULL);
    r = audiorec_open(path, 1, RATE, 2.0, NULL);
    audio_engine_record_attach(e, r, 0, 2);
    audio_engine_render_in(e, out, in, 4, N, 21.0);
    CHECK(audiorec_frames(r) == 0);
    audio_engine_record_detach(e);
    audiorec_close(r, NULL);
    audio_engine_stop(e);
    audio_engine_render_in(e, out, in, 4, N, 22.0);

    /* looping: the first pass only (a loop of 1000 frames, 3000 frames played) */
    r = audiorec_open(path, 1, RATE, 2.0, NULL);
    audio_engine_record_attach(e, r, 0, 1);
    audio_engine_play(e, 0, 0.0, 1, 0, 1000);
    for (block = 0; block < 12; block++) { FEED(); audio_engine_render_in(e, out, in, 4, N, 30.0 + block * 0.005); }
    CHECK(audiorec_frames(r) >= 1000 && audiorec_frames(r) <= 1000 + N);               /* (the chunk where it wraps is cut at the loop's end: exactly the first pass) */
    CHECK(audiorec_frames(r) == 1000);
    audio_engine_record_detach(e);
    audiorec_close(r, NULL);
    audio_engine_stop(e);
    audio_engine_render_in(e, out, in, 4, N, 31.0);

    /* several recorders at once, each on its own channels; one of them with a window (a punched take: only song frames 300 to 600), whose start is where its first frame was */
    const char *path2 = "build/test_engine_rec_tmp2.wav";
    AudioRec *ra = audiorec_open(path, 1, RATE, 2.0, NULL), *rb = audiorec_open(path2, 2, RATE, 2.0, NULL);
    int sa = audio_engine_record_attach(e, ra, 0, 1), sb = audio_engine_record_attach_window(e, rb, 2, 2, 300, 600);
    CHECK(sa >= 0 && sb >= 0 && sa != sb && audio_engine_record_start(e, sa) == -1 && audio_engine_record_start(e, sb) == -1);
    audio_engine_play(e, 0, 0.0, 0, 0, 0);
    for (block = 0; block < 4; block++) { FEED(); audio_engine_render_in(e, out, in, 4, N, 40.0 + block * 0.005); }
    CHECK(audiorec_frames(ra) == 4 * N && audiorec_frames(rb) == 300);
    CHECK(audio_engine_record_start(e, sa) == 0 && audio_engine_record_start(e, sb) == 300 && audio_engine_record_start(e, 99) == -1);
    audio_engine_stop(e);
    audio_engine_render_in(e, out, in, 4, N, 41.0);
    audio_engine_record_detach(e);
    CHECK(audiorec_close(ra, &written) && written == 4 * N);
    CHECK(audiorec_close(rb, &written) && written == 300);
    w = wav_open(path2, NULL);
    if (w) {
        float f[2];
        wav_read(w, 0, 1, f);
        CHECK(near_f(f[0], 300 * 1e-5f * 3, 1e-6) && near_f(f[1], -300 * 1e-5f * 4, 1e-6));               /* its first frame is input frame 300 (channels 3 and 4) */
        wav_close(w);
    }
    int taken[AUDIO_REC_SLOTS + 1];                                                                      /* all the slots, and then none free */
    AudioRec *spare = audiorec_open(path, 1, RATE, 1.0, NULL);
    int got = 0;
    for (int i = 0; i < AUDIO_REC_SLOTS + 1; i++) { taken[i] = audio_engine_record_attach(e, spare, 0, 1); if (taken[i] >= 0) got++; }
    CHECK(got == AUDIO_REC_SLOTS && taken[AUDIO_REC_SLOTS] == -1);
    audio_engine_record_detach(e);
    audiorec_close(spare, NULL);
    remove(path);
    remove(path2);
    audio_engine_free(e);
    #undef FEED
}

/* The engine into a device with more than two outputs: each track on its own pair or output, the first two when the device has no such place, and the monitored input routed like the track. */
static void test_outputs(void) {
    AudioFiles *af = af_new();
    char name[AUDIO_FILE_MAX];
    make_file(af, "const", 2 * RATE, 1.0f, 1, RATE, name);
    Song s;
    song_init(&s, 480);
    Track *a = add_audio(&s, "A"), *b = add_audio(&s, "B");
    a->audio_mono = 0; a->pan = -100;
    add_region(a, 0, 1920, name);
    b->audio_mono = 1;
    b->audio_out = 4;                                                                 /* output 4 alone */
    add_region(b, 0, 1920, name);
    a->audio_out = 2;                                                                 /* a stereo track: the second pair, outputs 3 and 4 */
    AudioPlan *plan = audioplan_build(&s, af, RATE);
    AudioEngine *e = audio_engine_new(RATE);
    CHECK(audio_engine_outputs(e) == 2);
    audio_engine_set_outputs(e, 1);
    CHECK(audio_engine_outputs(e) == 2);                                              /* never less than two */
    audio_engine_set_outputs(e, 4);
    CHECK(audio_engine_outputs(e) == 4);
    audio_engine_set_outputs(e, 99);
    CHECK(audio_engine_outputs(e) == AUDIO_OUTPUTS);
    audio_engine_set_outputs(e, 4);
    audio_engine_set_plan(e, plan);
    audio_engine_play(e, 0, 0.0, 0, 0, 0);
    float out[4 * 256];
    audio_engine_render_out(e, out, 4, NULL, 0, 256, 1.0);
    /* the stereo track (hard left, as a mono file panned: 1.0 left) is on 3, and the mono one on 4 alone: nothing on 1 or 2 */
    CHECK(out[4 * 200] == 0.0f && out[4 * 200 + 1] == 0.0f && near_f(out[4 * 200 + 2], 1.0, 1e-5) && near_f(out[4 * 200 + 3], 1.0, 1e-5));        /* (A: all left, on 3; B: its signal as it is, on 4, with A's silent right) */
    /* the same song on a two-channel device: both fold into the first two */
    audio_engine_set_outputs(e, 2);
    audio_engine_play(e, 0, 0.0, 0, 0, 0);
    float st[2 * 256];
    audio_engine_render_out(e, st, 2, NULL, 0, 256, 2.0);
    CHECK(near_f(st[2 * 200], 1.0 + 0.70710678, 1e-5) && near_f(st[2 * 200 + 1], 0.70710678, 1e-5));          /* (A left; B, no longer a single output, centred) */
    audio_engine_free(e);
    song_free(&s);
    af_free(af);
}

int main(void) {
    test_audio_duck();
    test_plan();
    test_engine_basics();
    test_engine_timing();
    test_engine_loop_and_swap();
    test_monitoring();
    test_outputs();
    test_recording();
    return finish();
}
