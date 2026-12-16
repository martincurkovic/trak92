#include "playparams.h"

#include <stdlib.h>
#include <string.h>

static const char *const NAMES[PP_COUNT] = {"Transpose", "Velocity", "Compression", "Length", "Delay", "Bank", "Program", "Volume", "Pan"};

const char *playparam_name(int which) { return which >= 0 && which < PP_COUNT ? NAMES[which] : ""; }

static int *field_of(PlayParams *p, int which) {
    switch (which) {
    case PP_TRANSPOSE: return &p->transpose;
    case PP_VELOCITY: return &p->velocity;
    case PP_COMPRESSION: return &p->compression;
    case PP_LENGTH: return &p->length;
    case PP_DELAY: return &p->delay;
    case PP_BANK: return &p->bank;
    case PP_PROGRAM: return &p->program;
    case PP_VOLUME: return &p->volume;
    case PP_PAN: return &p->pan;
    default: return NULL;
    }
}

/* Bank, Program and Volume are kept as the number sent plus one (0: off). Bank and Volume show as sent; Program shows from 1,
 * which is the same number as the one kept. */
static int display_of(int which, int stored) {
    if (which < PP_BANK) return stored;
    if (stored == 0) return -1;
    return which == PP_PROGRAM ? stored : stored - 1;
}

static int stored_of(int which, int display) {
    if (which < PP_BANK) return display;
    if (display < 0) return 0;
    return which == PP_PROGRAM ? display : display + 1;
}

int playparam_off(int which) { return which >= PP_BANK && which < PP_COUNT ? -1 : 0; }

int playparam_get(const PlayParams *p, int which) {
    int *f = field_of((PlayParams *)p, which);
    return f ? display_of(which, *f) : 0;
}

int playparam_clamp(int which, int value, int ppqn) {
    int lo, hi;
    switch (which) {
    case PP_TRANSPOSE: lo = -96; hi = 96; break;
    case PP_VELOCITY: lo = -127; hi = 127; break;
    case PP_COMPRESSION: case PP_LENGTH: lo = 0; hi = 400; break;
    case PP_DELAY: lo = -ppqn * 16; hi = ppqn * 16; break;
    case PP_BANK: if (value < 0) return -1; lo = 0; hi = 16383; break;
    case PP_PROGRAM: if (value < 0) return -1; lo = 1; hi = 128; break;
    case PP_VOLUME: case PP_PAN: if (value < 0) return -1; lo = 0; hi = 127; break;
    default: return 0;
    }
    return value < lo ? lo : value > hi ? hi : value;
}

int playparam_set(PlayParams *p, int which, int value, int ppqn) {
    int *field = field_of(p, which);
    if (!field) return 0;
    int v = stored_of(which, playparam_clamp(which, value, ppqn));
    if (*field == v) return 0;
    *field = v;
    return 1;
}

int playparam_stored_ok(int which, int stored, int ppqn) {
    if (which < PP_BANK) return playparam_clamp(which, stored, ppqn) == stored;
    int max = which == PP_BANK ? 16384 : which == PP_PROGRAM ? 128 : 128;
    return stored >= 0 && stored <= max;
}

int playparams_neutral(const PlayParams *p) {
    return !p->transpose && !p->velocity && !p->compression && !p->length && !p->delay && !p->bank && !p->program && !p->volume && !p->pan;
}

/* Which channels a part's notes and events are on, as a bit for each; the track's own when it has none. */
static unsigned channels_of_part(const Part *p) {
    unsigned mask = 0;
    for (int i = 0; i < p->nnotes; i++) mask |= 1u << (p->notes[i].channel & 15);
    for (int i = 0; i < p->nevents; i++) mask |= 1u << (p->events[i].b[0] & 15);
    return mask;
}

static int emit_patch(Event *out, int max, unsigned channels, int bank, int program, int volume, int pan) {
    int k = 0;
    for (int c = 0; c < 16; c++) {
        if (!(channels & (1u << c))) continue;
        if (bank >= 0 && k + 2 <= max) {
            out[k++] = (Event){0, 3, {(uint8_t)(0xB0 | c), 0, (uint8_t)(bank >> 7)}};
            out[k++] = (Event){0, 3, {(uint8_t)(0xB0 | c), 32, (uint8_t)(bank & 127)}};
        }
        if (program >= 0 && k + 1 <= max) out[k++] = (Event){0, 2, {(uint8_t)(0xC0 | c), (uint8_t)program, 0}};
        if (volume >= 0 && k + 1 <= max) out[k++] = (Event){0, 3, {(uint8_t)(0xB0 | c), 7, (uint8_t)volume}};
        if (pan >= 0 && k + 1 <= max) out[k++] = (Event){0, 3, {(uint8_t)(0xB0 | c), 10, (uint8_t)pan}};
    }
    return k;
}

/* The number sent for stored value `stored`, or -1 if it is off. */
static int sent_of(int stored) { return stored ? stored - 1 : -1; }

int song_patch_events(const Song *s, int track, int part, Event *out, int max) {
    if (track < 0 || track >= s->ntracks) return 0;
    const Track *t = &s->tracks[track];
    const PlayParams *own = part >= 0 && part < t->nparts ? &t->parts[part].play : NULL;
    int bank = sent_of(own && own->bank ? own->bank : t->play.bank);
    int program = sent_of(own && own->program ? own->program : t->play.program);
    int volume = sent_of(own && own->volume ? own->volume : t->play.volume);
    int pan = sent_of(own && own->pan ? own->pan : t->play.pan);
    if (bank < 0 && program < 0 && volume < 0 && pan < 0) return 0;
    unsigned channels = 0;
    if (own) channels = channels_of_part(&t->parts[part]);
    else for (int i = 0; i < t->nparts; i++) channels |= channels_of_part(&t->parts[i]);
    if (!channels) channels = 1u << (t->channel & 15);
    return emit_patch(out, max, channels, bank, program, volume, pan);
}

/* Put the bank, program and volume a part sends at its start into the part as events at its very beginning (ahead of what
 * it already holds there), so that it sends them without the setting. `own` is the part's set, `track` the set that fills in
 * for what it leaves off (NULL when the track's stays in force). 0 on out-of-memory. */
static int bake_patch(Part *part, const Track *t, const PlayParams *own, const PlayParams *track) {
    int bank = sent_of(own->bank ? own->bank : track ? track->bank : 0);
    int program = sent_of(own->program ? own->program : track ? track->program : 0);
    int volume = sent_of(own->volume ? own->volume : track ? track->volume : 0);
    int pan = sent_of(own->pan ? own->pan : track ? track->pan : 0);
    if (bank < 0 && program < 0 && volume < 0 && pan < 0) return 1;
    unsigned channels = channels_of_part(part);
    if (!channels) channels = 1u << (t->channel & 15);
    Event patch[128];
    int np = emit_patch(patch, 128, channels, bank, program, volume, pan);
    Event *events = malloc((size_t)(np + part->nevents) * sizeof *events);
    if (!events) return 0;
    memcpy(events, patch, (size_t)np * sizeof *events);
    if (part->nevents) memcpy(events + np, part->events, (size_t)part->nevents * sizeof *events);
    free(part->events);
    part->events = events;
    part->nevents += np;
    part->cevents = part->nevents;
    return 1;
}

/* Would the part's filter hide the patch messages Freeze would write into it? The filter hides stored events, and these would
 * become stored events: a part like that is left alone, with its settings, so that it keeps sending what it did. */
static int patch_would_be_hidden(const Track *t, const Part *p) {
    int bank = sent_of(p->play.bank ? p->play.bank : t->play.bank);
    int program = sent_of(p->play.program ? p->play.program : t->play.program);
    int volume = sent_of(p->play.volume ? p->play.volume : t->play.volume);
    int pan = sent_of(p->play.pan ? p->play.pan : t->play.pan);
    if (bank < 0 && program < 0 && volume < 0 && pan < 0) return 0;
    Event patch[128];
    int np = emit_patch(patch, 128, 1u, bank, program, volume, pan);          /* what is sent, whatever the channel */
    for (int i = 0; i < np; i++) if (part_filter_blocks(&p->filter, &patch[i])) return 1;
    return 0;
}

static int effect_neutral(const PlayEffect *fx) {
    return !fx->transpose && !fx->velocity && fx->compression == 100 && fx->length == 100 && !fx->delay;
}

int playparams_freeze(Song *s, int track, const int *parts, int nparts) {
    if (track < 0 || track >= s->ntracks) return 0;
    Track *t = &s->tracks[track];
    int count = parts ? nparts : t->nparts;
    int *chosen = calloc((size_t)(t->nparts > 0 ? t->nparts : 1), sizeof *chosen);     /* a flag per part: asked for once */
    Part *baked = calloc((size_t)(t->nparts > 0 ? t->nparts : 1), sizeof *baked);
    if (!chosen || !baked) { free(chosen); free(baked); return -1; }
    int nchosen = 0;
    for (int i = 0; i < count; i++) {
        int index = parts ? parts[i] : i;
        if (index < 0 || index >= t->nparts || chosen[index]) continue;
        if (patch_would_be_hidden(t, &t->parts[index])) continue;          /* see above: not frozen */
        chosen[index] = 1;
        nchosen++;
    }

    /* The track's own set can only be turned off when every part is frozen. Freezing some, the parts take their own parameters
     * and the track's stay in force for all of them: baking the track's in as well would apply them twice. */
    int all = nchosen == t->nparts;

    /* Bake into copies first, so that running out of memory half way leaves nothing half done. */
    for (int i = 0; i < t->nparts; i++) {
        if (!chosen[i]) continue;
        PlayEffect fx;
        play_effect(all ? &t->play : NULL, &t->parts[i].play, &fx);
        if (!part_clone(&baked[i], &t->parts[i]) || !part_bake(&baked[i], &fx) ||
            !bake_patch(&baked[i], t, &t->parts[i].play, all ? &t->play : NULL)) {
            for (int k = 0; k <= i; k++) part_free(&baked[k]);
            free(chosen);
            free(baked);
            return -1;
        }
    }
    int changed = 0;
    for (int i = 0; i < t->nparts; i++) {
        if (!chosen[i]) continue;
        PlayEffect fx;
        play_effect(all ? &t->play : NULL, &t->parts[i].play, &fx);
        int had_looping = part_is_looped(&t->parts[i]);
        int gets_track_patch = all && (t->play.bank || t->play.program || t->play.volume || t->play.pan);       /* its track's patch is written in */
        if (!effect_neutral(&fx) || !playparams_neutral(&t->parts[i].play) || had_looping || gets_track_patch) changed++;
        Part old = t->parts[i];
        baked[i].play = (PlayParams){0};
        t->parts[i] = baked[i];
        part_free(&old);
    }
    if (all && !playparams_neutral(&t->play)) { t->play = (PlayParams){0}; changed++; }
    free(chosen);
    free(baked);
    return changed;
}

void track_midi_levels(const Track *t, int *vol, int *pan, int *vol_set, int *pan_set) {
    *vol_set = t->play.volume != 0;
    *pan_set = t->play.pan != 0;
    *vol = *vol_set ? t->play.volume - 1 : 100;
    *pan = *pan_set ? t->play.pan - 1 : 64;
}
