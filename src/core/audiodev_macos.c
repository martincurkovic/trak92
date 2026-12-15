#include "audiodev.h"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "scheduler.h"                                   /* clock_now */

struct AudioDev {
    AudioUnit unit;
    AudioDeviceID device;
    AudioEngine *engine;
    char name[AUDIODEV_NAME];
    int rate, frames, latency, in_latency;
    int in_channels;                        /* 0: no input side */
    float *in_buf;                          /* what the input unit delivers each callback, interleaved */
    int in_cap;                             /* frames it has room for */
    AudioBufferList in_list;
    int as_asked;
    atomic_ulong callbacks;
};

/* -- finding devices --------------------------------------------------------------------------------------------------------- */

static int has_output(AudioDeviceID id) {
    AudioObjectPropertyAddress a = {kAudioDevicePropertyStreams, kAudioObjectPropertyScopeOutput, kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    return AudioObjectGetPropertyDataSize(id, &a, 0, NULL, &size) == noErr && size > 0;
}

static int device_name(AudioDeviceID id, char *out, int size) {
    AudioObjectPropertyAddress a = {kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    CFStringRef s = NULL;
    UInt32 n = sizeof s;
    out[0] = 0;
    if (AudioObjectGetPropertyData(id, &a, 0, NULL, &n, &s) != noErr || !s) return 0;
    int ok = CFStringGetCString(s, out, size, kCFStringEncodingUTF8);
    CFRelease(s);
    if (!ok) out[0] = 0;
    return ok;
}

/* The output devices, in the system's order. Up to `max` ids; returns how many there are. */
static int output_devices(AudioDeviceID *ids, int max) {
    AudioObjectPropertyAddress a = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, NULL, &size) != noErr || size == 0) return 0;
    AudioDeviceID *all = malloc(size);
    if (!all) return 0;
    int n = 0;
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &size, all) == noErr)
        for (UInt32 i = 0; i < size / sizeof *all; i++)
            if (has_output(all[i])) { if (n < max) ids[n] = all[i]; n++; }
    free(all);
    return n;
}

int audiodev_output_count(void) {
    AudioDeviceID ids[64];
    int n = output_devices(ids, 64);
    return n > 64 ? 64 : n;
}

int audiodev_output_name(int index, char *out, int size) {
    AudioDeviceID ids[64];
    int n = output_devices(ids, 64);
    if (size > 0) out[0] = 0;
    if (index < 0 || index >= n || index >= 64 || size <= 0) return 0;
    return device_name(ids[index], out, size);
}

static AudioDeviceID default_output(void) {
    AudioObjectPropertyAddress a = {kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    AudioDeviceID id = kAudioObjectUnknown;
    UInt32 n = sizeof id;
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &n, &id) != noErr) return kAudioObjectUnknown;
    return id;
}

static AudioDeviceID find_output(const char *name) {
    AudioDeviceID ids[64];
    int n = output_devices(ids, 64);
    for (int i = 0; i < n && i < 64; i++) {
        char have[AUDIODEV_NAME];
        if (device_name(ids[i], have, sizeof have) && strcmp(have, name) == 0) return ids[i];
    }
    return kAudioObjectUnknown;
}

/* How many input channels the device has, all its input streams together. */
static int input_channel_count(AudioDeviceID id) {
    AudioObjectPropertyAddress a = {kAudioDevicePropertyStreamConfiguration, kAudioObjectPropertyScopeInput, kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(id, &a, 0, NULL, &size) != noErr || size < sizeof(AudioBufferList)) return 0;
    AudioBufferList *list = malloc(size);
    if (!list) return 0;
    int n = 0;
    if (AudioObjectGetPropertyData(id, &a, 0, NULL, &size, list) == noErr)
        for (UInt32 i = 0; i < list->mNumberBuffers; i++) n += (int)list->mBuffers[i].mNumberChannels;
    free(list);
    return n > AUDIO_INPUTS ? AUDIO_INPUTS : n;
}

static UInt32 u32_prop(AudioDeviceID id, AudioObjectPropertySelector sel, AudioObjectPropertyScope scope) {
    AudioObjectPropertyAddress a = {sel, scope, kAudioObjectPropertyElementMain};
    UInt32 v = 0, n = sizeof v;
    if (AudioObjectGetPropertyData(id, &a, 0, NULL, &n, &v) != noErr) return 0;
    return v;
}

/* -- the render callback ------------------------------------------------------------------------------------------------------ */

static OSStatus render_cb(void *ref, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *ts, UInt32 bus, UInt32 frames, AudioBufferList *io) {
    (void)bus;
    AudioDev *d = ref;
    if (io->mNumberBuffers < 1 || io->mBuffers[0].mData == NULL) return noErr;
    float *out = io->mBuffers[0].mData;
    if (io->mBuffers[0].mDataByteSize < frames * 2 * sizeof(float) || io->mBuffers[0].mNumberChannels != 2) {
        memset(out, 0, io->mBuffers[0].mDataByteSize);
        return noErr;
    }
    /* When this buffer will be heard, on clock_now()'s clock: the time the unit says it is for (mach time, which does not count sleep) moved onto CLOCK_MONOTONIC, and
     * on by the device's own latency. */
    double when;
    struct timespec mono;
    clock_gettime(CLOCK_MONOTONIC, &mono);
    double now_mono = (double)mono.tv_sec + (double)mono.tv_nsec * 1e-9;
    if (ts && (ts->mFlags & kAudioTimeStampHostTimeValid)) {
        double now_mach = (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) * 1e-9;
        double host = (double)AudioConvertHostTimeToNanos(ts->mHostTime) * 1e-9;
        when = now_mono + (host - now_mach);
    } else when = now_mono;
    when += (double)(d->latency - d->frames) / (double)d->rate;       /* (the buffer is already counted: the stamp is for its first frame) */
    const float *in = NULL;
    if (d->in_channels > 0 && (int)frames <= d->in_cap) {                         /* the input side of the same device, for this same buffer */
        d->in_list.mNumberBuffers = 1;
        d->in_list.mBuffers[0].mNumberChannels = (UInt32)d->in_channels;
        d->in_list.mBuffers[0].mDataByteSize = frames * (UInt32)d->in_channels * sizeof(float);
        d->in_list.mBuffers[0].mData = d->in_buf;
        if (AudioUnitRender(d->unit, flags, ts, 1, frames, &d->in_list) == noErr) in = d->in_buf;
    }
    audio_engine_render_in(d->engine, out, in, in ? d->in_channels : 0, (int)frames, when);
    atomic_fetch_add(&d->callbacks, 1);
    return noErr;
}

/* -- opening ------------------------------------------------------------------------------------------------------------------- */

static int power_of_two(int frames) {
    if (frames <= 0) return 256;
    if (frames < AUDIODEV_FRAMES_MIN) frames = AUDIODEV_FRAMES_MIN;
    if (frames > AUDIODEV_FRAMES_MAX) frames = AUDIODEV_FRAMES_MAX;
    int p = AUDIODEV_FRAMES_MIN;
    while (p * 2 <= frames) p *= 2;
    return p;
}

static void shut(AudioDev *d) {
    if (d->unit) {
        AudioOutputUnitStop(d->unit);
        AudioUnitUninitialize(d->unit);
        AudioComponentInstanceDispose(d->unit);
        d->unit = NULL;
    }
}

static int start(AudioDev *d, AudioDeviceID id, int frames) {
    free(d->in_buf);                                                    /* (a try on the device asked for that failed leaves nothing for this one to leak) */
    d->in_buf = NULL;
    d->in_channels = 0;
    /* The buffer size is set on the device BEFORE a unit is given the device: a unit that has taken the device remembers the size it had, and when the size is then made larger the unit starts and is never
     * called (half the time a buffer size was changed in Preferences, the audio went silent for good). */
    UInt32 want = (UInt32)frames;                                     /* the buffer: asked of the device, which may keep another size (it is read back) */
    AudioObjectPropertyAddress fa = {kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    AudioObjectSetPropertyData(id, &fa, 0, NULL, sizeof want, &want);
    UInt32 got = u32_prop(id, kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal);
    d->frames = got ? (int)got : frames;
    AudioComponentDescription desc = {kAudioUnitType_Output, kAudioUnitSubType_HALOutput, kAudioUnitManufacturer_Apple, 0, 0};
    AudioComponent comp = AudioComponentFindNext(NULL, &desc);
    if (!comp || AudioComponentInstanceNew(comp, &d->unit) != noErr) { d->unit = NULL; return 0; }
    UInt32 off = 0, on = 1;
    int channels = input_channel_count(id);
    UInt32 want_input = channels > 0 ? on : off;                       /* the input side is opened only on a device that has one */
    if (AudioUnitSetProperty(d->unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, &want_input, sizeof want_input) != noErr ||
        AudioUnitSetProperty(d->unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, 0, &on, sizeof on) != noErr ||
        AudioUnitSetProperty(d->unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &id, sizeof id) != noErr) { shut(d); return 0; }

    AudioObjectPropertyAddress ra = {kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    Float64 rate = 0;
    UInt32 n = sizeof rate;
    if (AudioObjectGetPropertyData(id, &ra, 0, NULL, &n, &rate) != noErr || rate < 8000 || rate > 384000) rate = 44100;


    AudioStreamBasicDescription fmt = {0};
    fmt.mSampleRate = rate;
    fmt.mFormatID = kAudioFormatLinearPCM;
    fmt.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    fmt.mChannelsPerFrame = 2;
    fmt.mBitsPerChannel = 32;
    fmt.mBytesPerFrame = fmt.mBytesPerPacket = 8;
    fmt.mFramesPerPacket = 1;
    AURenderCallbackStruct cb = {render_cb, d};
    if (AudioUnitSetProperty(d->unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &fmt, sizeof fmt) != noErr ||
        AudioUnitSetProperty(d->unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof cb) != noErr) { shut(d); return 0; }

    d->in_channels = 0;
    if (channels > 0) {                                                 /* what the input side hands us: float, interleaved, at the device's rate */
        AudioStreamBasicDescription in_fmt = fmt;
        in_fmt.mChannelsPerFrame = (UInt32)channels;
        in_fmt.mBytesPerFrame = in_fmt.mBytesPerPacket = 4 * (UInt32)channels;
        int cap = d->frames > 4096 ? d->frames : 4096;
        d->in_buf = calloc((size_t)cap * (size_t)channels, sizeof *d->in_buf);
        if (d->in_buf && AudioUnitSetProperty(d->unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 1, &in_fmt, sizeof in_fmt) == noErr) { d->in_cap = cap; d->in_channels = channels; }
        else { free(d->in_buf); d->in_buf = NULL; }
    }
    d->rate = (int)rate;
    d->in_latency = d->in_channels > 0 ? d->frames + (int)u32_prop(id, kAudioDevicePropertyLatency, kAudioObjectPropertyScopeInput) + (int)u32_prop(id, kAudioDevicePropertySafetyOffset, kAudioObjectPropertyScopeInput) : 0;
    d->latency = d->frames + (int)u32_prop(id, kAudioDevicePropertyLatency, kAudioObjectPropertyScopeOutput) + (int)u32_prop(id, kAudioDevicePropertySafetyOffset, kAudioObjectPropertyScopeOutput);
    d->engine = audio_engine_new(d->rate);
    if (!d->engine) { shut(d); free(d->in_buf); d->in_buf = NULL; return 0; }
    audio_engine_set_inputs(d->engine, d->in_channels);
    d->device = id;
    if (AudioUnitInitialize(d->unit) != noErr || AudioOutputUnitStart(d->unit) != noErr) {
        shut(d);
        audio_engine_free(d->engine);
        d->engine = NULL;
        free(d->in_buf);
        d->in_buf = NULL;
        d->in_channels = 0;
        return 0;
    }
    return 1;
}

AudioDev *audiodev_open(const char *output, int frames) {
    AudioDev *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    atomic_init(&d->callbacks, 0);
    frames = power_of_two(frames);
    AudioDeviceID id = output && output[0] ? find_output(output) : kAudioObjectUnknown;
    AudioDeviceID id0 = id;
    int named = id != kAudioObjectUnknown;
    int ok = named && start(d, id, frames);
    if (!ok) {
        id = default_output();
        ok = id != kAudioObjectUnknown && start(d, id, frames);
    }
    if (!ok) { free(d); return NULL; }
    d->as_asked = !(output && output[0]) || (named && d->device == id0);
    device_name(d->device, d->name, sizeof d->name);
    return d;
}

void audiodev_close(AudioDev *d) {
    if (!d) return;
    shut(d);
    audio_engine_free(d->engine);
    free(d->in_buf);
    free(d);
}

AudioEngine *audiodev_engine(AudioDev *d) { return d->engine; }
const char *audiodev_name(const AudioDev *d) { return d->name; }
int audiodev_as_asked(const AudioDev *d) { return d->as_asked; }
int audiodev_rate(const AudioDev *d) { return d->rate; }
int audiodev_input_channels(const AudioDev *d) { return d->in_channels; }
int audiodev_input_latency_frames(const AudioDev *d) { return d->in_latency; }
int audiodev_frames(const AudioDev *d) { return d->frames; }
int audiodev_latency_frames(const AudioDev *d) { return d->latency; }
unsigned long audiodev_callbacks(const AudioDev *d) { return atomic_load(&d->callbacks); }
