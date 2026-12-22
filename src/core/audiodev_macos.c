#include "audiodev.h"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <Availability.h>
#include "atomic_compat.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "scheduler.h"                                   /* clock_now */

struct AudioDev {
    AudioUnit unit;
    AudioDeviceID device;
    AudioDeviceID aggregate;                /* the private device that joins an input device to the output one (0: none) */
    AudioEngine *engine;
    char name[AUDIODEV_NAME], in_name[AUDIODEV_NAME];
    int rate, frames, latency, in_latency;
    int in_channels;                        /* 0: no input side */
    float *in_buf;                          /* what the input unit delivers each callback, interleaved */
    int in_cap;                             /* frames it has room for */
    AudioBufferList in_list;
    int out_channels;                       /* the output buffer's channels: the device's, or 2 */
    int in_first;                           /* (aggregate) the aggregate's input channels before the input device's own: the output device's inputs */
    int as_asked, input_as_asked;
    atomic_ulong callbacks;
};

/* -- finding devices --------------------------------------------------------------------------------------------------------- */

#define AGGREGATE_NAME "Trak92 Input + Output"          /* our own private device (see make_aggregate): never offered in a list */

#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED < 120000
#define kAudioObjectPropertyElementMain kAudioObjectPropertyElementMaster
#endif

static int has_streams(AudioDeviceID id, AudioObjectPropertyScope scope) {
    AudioObjectPropertyAddress a = {kAudioDevicePropertyStreams, scope, kAudioObjectPropertyElementMain};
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

/* The devices that have streams in a scope (output or input), in the system's order. Up to `max` ids; returns how many there are. */
static int devices_with(AudioDeviceID *ids, int max, AudioObjectPropertyScope scope) {
    AudioObjectPropertyAddress a = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, NULL, &size) != noErr || size == 0) return 0;
    AudioDeviceID *all = malloc(size);
    if (!all) return 0;
    int n = 0;
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &size, all) == noErr)
        for (UInt32 i = 0; i < size / sizeof *all; i++)
            if (has_streams(all[i], scope)) {
                char name[AUDIODEV_NAME];
                if (device_name(all[i], name, sizeof name) && strcmp(name, AGGREGATE_NAME) == 0) continue;
                if (n < max) ids[n] = all[i];
                n++;
            }
    free(all);
    return n;
}

static int output_devices(AudioDeviceID *ids, int max) { return devices_with(ids, max, kAudioObjectPropertyScopeOutput); }
static int input_devices(AudioDeviceID *ids, int max) { return devices_with(ids, max, kAudioObjectPropertyScopeInput); }

int audiodev_input_count(void) {
    AudioDeviceID ids[64];
    int n = input_devices(ids, 64);
    return n > 64 ? 64 : n;
}

int audiodev_input_name(int index, char *out, int size) {
    AudioDeviceID ids[64];
    int n = input_devices(ids, 64);
    if (size > 0) out[0] = 0;
    if (index < 0 || index >= n || index >= 64 || size <= 0) return 0;
    return device_name(ids[index], out, size);
}

static AudioDeviceID find_input(const char *name) {
    AudioDeviceID ids[64];
    int n = input_devices(ids, 64);
    for (int i = 0; i < n && i < 64; i++) {
        char have[AUDIODEV_NAME];
        if (device_name(ids[i], have, sizeof have) && strcmp(have, name) == 0) return ids[i];
    }
    return kAudioObjectUnknown;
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

/* How many channels the device has in a direction, all its streams together (held to `cap`). */
static int channel_count(AudioDeviceID id, AudioObjectPropertyScope scope, int cap) {
    AudioObjectPropertyAddress a = {kAudioDevicePropertyStreamConfiguration, scope, kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(id, &a, 0, NULL, &size) != noErr || size < sizeof(AudioBufferList)) return 0;
    AudioBufferList *list = malloc(size);
    if (!list) return 0;
    int n = 0;
    if (AudioObjectGetPropertyData(id, &a, 0, NULL, &size, list) == noErr)
        for (UInt32 i = 0; i < list->mNumberBuffers; i++) n += (int)list->mBuffers[i].mNumberChannels;
    free(list);
    return n > cap ? cap : n;
}
static int input_channel_count(AudioDeviceID id) { return channel_count(id, kAudioObjectPropertyScopeInput, AUDIO_INPUTS); }
static int output_channel_count(AudioDeviceID id) { return channel_count(id, kAudioObjectPropertyScopeOutput, AUDIO_OUTPUTS); }

static UInt32 u32_prop(AudioDeviceID id, AudioObjectPropertySelector sel, AudioObjectPropertyScope scope) {
    AudioObjectPropertyAddress a = {sel, scope, kAudioObjectPropertyElementMain};
    UInt32 v = 0, n = sizeof v;
    if (AudioObjectGetPropertyData(id, &a, 0, NULL, &n, &v) != noErr) return 0;
    return v;
}

/* -- joining an input device to an output device ------------------------------------------------------------------------------ */

static CFStringRef device_uid(AudioDeviceID id) {
    AudioObjectPropertyAddress a = {kAudioDevicePropertyDeviceUID, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    CFStringRef s = NULL;
    UInt32 n = sizeof s;
    if (AudioObjectGetPropertyData(id, &a, 0, NULL, &n, &s) != noErr) return NULL;
    return s;                                                         /* (owned by the caller) */
}

#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED < 101000
/* The C functions that create and destroy aggregate devices are not in the 10.9
 * CoreAudio: the same jobs are done through the HAL plug-in's properties. */
static AudioObjectID coreaudio_plugin(void) {
    AudioObjectPropertyAddress a = {kAudioHardwarePropertyTranslateBundleIDToPlugIn, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    CFStringRef bundle = CFSTR("com.apple.audio.CoreAudio");
    AudioObjectID plugin = kAudioObjectUnknown;
    UInt32 n = sizeof plugin;
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, sizeof bundle, &bundle, &n, &plugin) != noErr) return kAudioObjectUnknown;
    return plugin;
}

static OSStatus create_aggregate_device(CFDictionaryRef desc, AudioDeviceID *out) {
    AudioObjectID plugin = coreaudio_plugin();
    if (plugin == kAudioObjectUnknown) return kAudioHardwareBadObjectError;
    AudioObjectPropertyAddress a = {kAudioPlugInCreateAggregateDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 n = sizeof *out;
    return AudioObjectGetPropertyData(plugin, &a, sizeof desc, &desc, &n, out);
}

static void destroy_aggregate_device(AudioDeviceID id) {
    AudioObjectID plugin = coreaudio_plugin();
    if (plugin == kAudioObjectUnknown) return;
    AudioObjectPropertyAddress a = {kAudioPlugInDestroyAggregateDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 n = sizeof id;
    AudioObjectGetPropertyData(plugin, &a, 0, NULL, &n, &id);
}
#else
static OSStatus create_aggregate_device(CFDictionaryRef desc, AudioDeviceID *out) { return AudioHardwareCreateAggregateDevice(desc, out); }
static void destroy_aggregate_device(AudioDeviceID id) { AudioHardwareDestroyAggregateDevice(id); }
#endif

static CFDictionaryRef sub_device(CFStringRef uid, int drift_correct) {
    int v = drift_correct;
    CFNumberRef drift = CFNumberCreate(NULL, kCFNumberIntType, &v);
    const void *keys[2] = {CFSTR(kAudioSubDeviceUIDKey), CFSTR(kAudioSubDeviceDriftCompensationKey)};
    const void *vals[2] = {uid, drift};
    CFDictionaryRef d = CFDictionaryCreate(NULL, keys, vals, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFRelease(drift);
    return d;
}

/* One private aggregate device made of the output and the input device: the output is the master (the clock the audio runs on), the input is drift-corrected to it. The output is
 * listed first, so the aggregate's first output channels are the output device's own (the input device may have outputs too, and they come after); its input channels are the output
 * device's own inputs, if it has any, and then the input device's, which a channel map on the unit picks out. Nothing is started: the device only exists, until it is destroyed,
 * and only for this program. kAudioObjectUnknown if it could not be made (or never showed both its sides). */
static AudioDeviceID make_aggregate(AudioDeviceID out_id, AudioDeviceID in_id) {
    static int serial;
    CFStringRef out_uid = device_uid(out_id), in_uid = device_uid(in_id);
    AudioDeviceID agg = kAudioObjectUnknown;
    if (out_uid && in_uid) {
        char uid[96];
        snprintf(uid, sizeof uid, "com.trak92.aggregate.%d.%d", (int)getpid(), serial++);
        CFStringRef uid_s = CFStringCreateWithCString(NULL, uid, kCFStringEncodingUTF8);
        CFStringRef name_s = CFStringCreateWithCString(NULL, AGGREGATE_NAME, kCFStringEncodingUTF8);
        int one = 1, zero = 0;
        CFNumberRef yes = CFNumberCreate(NULL, kCFNumberIntType, &one), no = CFNumberCreate(NULL, kCFNumberIntType, &zero);
        CFDictionaryRef subs[2] = {sub_device(out_uid, 0), sub_device(in_uid, 1)};
        CFArrayRef list = CFArrayCreate(NULL, (const void **)subs, 2, &kCFTypeArrayCallBacks);
        const void *keys[6] = {CFSTR(kAudioAggregateDeviceNameKey), CFSTR(kAudioAggregateDeviceUIDKey), CFSTR(kAudioAggregateDeviceIsPrivateKey),
                               CFSTR(kAudioAggregateDeviceIsStackedKey), CFSTR(kAudioAggregateDeviceMasterSubDeviceKey), CFSTR(kAudioAggregateDeviceSubDeviceListKey)};
        const void *vals[6] = {name_s, uid_s, yes, no, out_uid, list};
        CFDictionaryRef desc = CFDictionaryCreate(NULL, keys, vals, 6, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        if (create_aggregate_device(desc, &agg) != noErr) agg = kAudioObjectUnknown;
        CFRelease(desc);
        CFRelease(list);
        CFRelease(subs[0]);
        CFRelease(subs[1]);
        CFRelease(yes);
        CFRelease(no);
        CFRelease(name_s);
        CFRelease(uid_s);
    }
    if (out_uid) CFRelease(out_uid);
    if (in_uid) CFRelease(in_uid);
    if (agg == kAudioObjectUnknown) return kAudioObjectUnknown;
    for (int i = 0; i < 100 && !(input_channel_count(agg) > 0 && has_streams(agg, kAudioObjectPropertyScopeOutput)); i++) usleep(20000);     /* it takes a moment to show its streams */
    if (input_channel_count(agg) > 0 && has_streams(agg, kAudioObjectPropertyScopeOutput)) return agg;
    destroy_aggregate_device(agg);
    return kAudioObjectUnknown;
}

/* -- the render callback ------------------------------------------------------------------------------------------------------ */

static OSStatus render_cb(void *ref, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *ts, UInt32 bus, UInt32 frames, AudioBufferList *io) {
    (void)bus;
    AudioDev *d = ref;
    if (io->mNumberBuffers < 1 || io->mBuffers[0].mData == NULL) return noErr;
    float *out = io->mBuffers[0].mData;
    if (io->mBuffers[0].mDataByteSize < frames * (UInt32)d->out_channels * sizeof(float) || io->mBuffers[0].mNumberChannels != (UInt32)d->out_channels) {
        memset(out, 0, io->mBuffers[0].mDataByteSize);
        return noErr;
    }
    /* When this buffer will be heard, on clock_now()'s clock: the time the unit says it is for (mach time, which does not count sleep) moved onto CLOCK_MONOTONIC, and
     * on by the device's own latency. */
    double when;
#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED < 101200
    double now_mono = clock_now();
    double now_mach = now_mono;
#else
    struct timespec mono;
    clock_gettime(CLOCK_MONOTONIC, &mono);
    double now_mono = (double)mono.tv_sec + (double)mono.tv_nsec * 1e-9;
    double now_mach = (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) * 1e-9;
#endif
    if (ts && (ts->mFlags & kAudioTimeStampHostTimeValid)) {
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
    audio_engine_render_out(d->engine, out, d->out_channels, in, in ? d->in_channels : 0, (int)frames, when);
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
    if (d->aggregate) { destroy_aggregate_device(d->aggregate); d->aggregate = 0; }
}

/* Open `id` for output and for the input of `in_id` (kAudioObjectUnknown or the same device: the output's own inputs). */
static int start(AudioDev *d, AudioDeviceID id, AudioDeviceID in_id, int frames) {
    free(d->in_buf);                                                    /* (a try on the device asked for that failed leaves nothing for this one to leak) */
    d->in_buf = NULL;
    d->in_channels = 0;
    d->aggregate = 0;
    AudioDeviceID io = id;                                              /* what the unit is given: the output device, or the aggregate that holds it and the input device */
    if (in_id != kAudioObjectUnknown && in_id != id) {
        io = make_aggregate(id, in_id);
        if (io == kAudioObjectUnknown) return 0;                        /* (the caller tries again with no separate input) */
        d->aggregate = io;
    } else in_id = id;
    /* The buffer size is set on the device BEFORE a unit is given the device: a unit that has taken the device remembers the size it had, and when the size is then made larger the unit starts and is never
     * called (half the time a buffer size was changed in Preferences, the audio went silent for good). */
    UInt32 want = (UInt32)frames;                                     /* the buffer: asked of the device, which may keep another size (it is read back) */
    AudioObjectPropertyAddress fa = {kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    AudioObjectSetPropertyData(io, &fa, 0, NULL, sizeof want, &want);
    UInt32 got = u32_prop(io, kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal);
    d->frames = got ? (int)got : frames;
    AudioComponentDescription desc = {kAudioUnitType_Output, kAudioUnitSubType_HALOutput, kAudioUnitManufacturer_Apple, 0, 0};
    AudioComponent comp = AudioComponentFindNext(NULL, &desc);
    if (!comp || AudioComponentInstanceNew(comp, &d->unit) != noErr) { d->unit = NULL; shut(d); return 0; }
    UInt32 off = 0, on = 1;
    int channels = input_channel_count(in_id);
    if (io != id) {                                                      /* the aggregate: the output device's own inputs come first, then the input device's */
        int room = input_channel_count(io) - input_channel_count(id);
        if (channels > room) channels = room > 0 ? room : 0;
    }
    UInt32 want_input = channels > 0 ? on : off;                       /* the input side is opened only on a device that has one */
    if (AudioUnitSetProperty(d->unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, &want_input, sizeof want_input) != noErr ||
        AudioUnitSetProperty(d->unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, 0, &on, sizeof on) != noErr ||
        AudioUnitSetProperty(d->unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &io, sizeof io) != noErr) { shut(d); return 0; }

    AudioObjectPropertyAddress ra = {kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    Float64 rate = 0;
    UInt32 n = sizeof rate;
    if (AudioObjectGetPropertyData(io, &ra, 0, NULL, &n, &rate) != noErr || rate < 8000 || rate > 384000) rate = 44100;


    AudioStreamBasicDescription fmt = {0};
    fmt.mSampleRate = rate;
    fmt.mFormatID = kAudioFormatLinearPCM;
    fmt.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    d->out_channels = output_channel_count(id) > 2 ? output_channel_count(id) : 2;       /* all the output device's channels (the audio tracks are routed among them); two at least */
    fmt.mChannelsPerFrame = (UInt32)d->out_channels;
    fmt.mBitsPerChannel = 32;
    fmt.mBytesPerFrame = fmt.mBytesPerPacket = 4 * (UInt32)d->out_channels;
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
        d->in_first = io != id ? input_channel_count(id) : 0;
        SInt32 map[AUDIO_INPUTS];
        for (int i = 0; i < channels; i++) map[i] = d->in_first + i;
        int mapped = d->in_first == 0 || AudioUnitSetProperty(d->unit, kAudioOutputUnitProperty_ChannelMap, kAudioUnitScope_Output, 1, map, (UInt32)channels * sizeof(SInt32)) == noErr;
        if (d->in_buf && mapped && AudioUnitSetProperty(d->unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 1, &in_fmt, sizeof in_fmt) == noErr) { d->in_cap = cap; d->in_channels = channels; }
        else { free(d->in_buf); d->in_buf = NULL; }
    }
    d->rate = (int)rate;
    d->in_latency = d->in_channels > 0 ? d->frames + (int)u32_prop(in_id, kAudioDevicePropertyLatency, kAudioObjectPropertyScopeInput) + (int)u32_prop(in_id, kAudioDevicePropertySafetyOffset, kAudioObjectPropertyScopeInput) : 0;
    d->latency = d->frames + (int)u32_prop(id, kAudioDevicePropertyLatency, kAudioObjectPropertyScopeOutput) + (int)u32_prop(id, kAudioDevicePropertySafetyOffset, kAudioObjectPropertyScopeOutput);
    d->engine = audio_engine_new(d->rate);
    if (!d->engine) { shut(d); free(d->in_buf); d->in_buf = NULL; return 0; }
    audio_engine_set_inputs(d->engine, d->in_channels);
    audio_engine_set_outputs(d->engine, d->out_channels);
    d->device = id;
    d->in_name[0] = 0;
    if (d->in_channels > 0) device_name(in_id, d->in_name, sizeof d->in_name);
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

AudioDev *audiodev_open(const char *output, const char *input, int frames) {
    AudioDev *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    atomic_init(&d->callbacks, 0);
    frames = power_of_two(frames);
    AudioDeviceID id = output && output[0] ? find_output(output) : kAudioObjectUnknown;
    AudioDeviceID id0 = id;
    int named = id != kAudioObjectUnknown;
    AudioDeviceID in_id = input && input[0] ? find_input(input) : kAudioObjectUnknown;
    int want_input = input && input[0];
    int ok = named && start(d, id, in_id, frames);
    if (named && !ok && in_id != kAudioObjectUnknown) ok = start(d, id, kAudioObjectUnknown, frames);               /* the input could not be joined to it: the output alone */
    if (!ok) {
        id = default_output();
        ok = id != kAudioObjectUnknown && start(d, id, in_id, frames);
        if (!ok && in_id != kAudioObjectUnknown) ok = id != kAudioObjectUnknown && start(d, id, kAudioObjectUnknown, frames);
    }
    if (!ok) { free(d); return NULL; }
    d->input_as_asked = !want_input || (in_id != kAudioObjectUnknown && strcmp(d->in_name, input) == 0);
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
int audiodev_input_as_asked(const AudioDev *d) { return d->input_as_asked; }
const char *audiodev_input_name_in_use(const AudioDev *d) { return d->in_name; }
int audiodev_rate(const AudioDev *d) { return d->rate; }
int audiodev_output_channels(const AudioDev *d) { return d->out_channels; }
int audiodev_input_channels(const AudioDev *d) { return d->in_channels; }
int audiodev_input_latency_frames(const AudioDev *d) { return d->in_latency; }
int audiodev_frames(const AudioDev *d) { return d->frames; }
int audiodev_latency_frames(const AudioDev *d) { return d->latency; }
unsigned long audiodev_callbacks(const AudioDev *d) { return atomic_load(&d->callbacks); }
