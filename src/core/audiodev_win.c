#include "audiodev.h"

#define INITGUID
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <initguid.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>

/* mingw-w64's ks.h/ksmedia.h only declare the KS GUIDs for INITGUID; define the one used here (ksguid.h would make
 * mmreg.h and ksmedia.h both define the data-format subtypes, which clash). */
DEFINE_GUID(KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, 0x00000003, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71);

#include <math.h>
#include <pthread.h>
#include "atomic_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "scheduler.h"                                   /* clock_now */

/* The audio device on Windows: WASAPI in shared mode, event driven. A thread of ours waits for the device's event and renders the engine into whatever room the device's buffer has, a period at a
 * time; the engine is told when each period will be heard (the time now plus what is still queued). Recording is a second thread reading the capture client into a ring that the render thread takes a
 * period from, so the input may be on another device than the output: each has its own clock, and when the two drift apart the ring is trimmed (a small glitch) rather than allowed to grow.
 * The engine runs at the output's mix rate; an input is asked for at that rate and the system converts it if its own differs. Written to the same interface as audiodev_macos.c (audiodev.h).
 * Untested on real hardware in the way the macOS one is: it is built and its device list is exercised by the Windows runner of the CI, which has no sound card. */

struct AudioDev {
    IAudioClient *play, *cap;
    IAudioRenderClient *render;
    IAudioCaptureClient *capture;
    HANDLE play_event, cap_event;
    AudioEngine *engine;
    char name[AUDIODEV_NAME], in_name[AUDIODEV_NAME];
    int rate, frames, buffer, latency, in_latency;
    int in_channels;                                     /* 0: no input side */
    int out_channels;                                    /* what the engine renders: the device's channels up to AUDIO_OUTPUTS */
    int dev_channels, dev_float, dev_bits;               /* the device's own frame: its channels, whether its samples are float, and their width */
    int cap_hw_channels;
    UINT32 buf_frames;                                   /* the device's buffer, in frames */
    float *in_buf, *ring;
    long ring_cap;
    atomic_llong ring_w, ring_r;                 /* frames ever written and read: 64 bits, as a long (32 bits here) would wrap after about 12 hours at 48 kHz */
    pthread_t render_thread, cap_thread;
    int render_started, cap_started;
    atomic_int running;
    int as_asked, input_as_asked;
    atomic_ulong callbacks;
};

/* -- finding devices ---------------------------------------------------------------------------------------------------------- */

static int com_up(void) {                                /* COM for this thread: fine if it already is (a different mode is reported but usable) */
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    return SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
}

static IMMDeviceEnumerator *enumerator(void) {
    IMMDeviceEnumerator *e = NULL;
    if (FAILED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void **)&e))) return NULL;
    return e;
}

static void friendly_name(IMMDevice *dev, char *out, int size) {
    out[0] = 0;
    IPropertyStore *props = NULL;
    if (FAILED(IMMDevice_OpenPropertyStore(dev, STGM_READ, &props))) return;
    PROPVARIANT v;
    PropVariantInit(&v);
    if (SUCCEEDED(IPropertyStore_GetValue(props, &PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal)
        WideCharToMultiByte(CP_UTF8, 0, v.pwszVal, -1, out, size, NULL, NULL);
    PropVariantClear(&v);
    IPropertyStore_Release(props);
}

#define LIST_MAX 64

/* The endpoint at `index` (0..) of the active ones for output or input, or NULL. Fills its name. */
static IMMDevice *endpoint_at(IMMDeviceEnumerator *en, int want_input, int index, char *name, int size, int *count) {
    IMMDeviceCollection *coll = NULL;
    IMMDevice *dev = NULL;
    UINT n = 0;
    if (count) *count = 0;
    if (FAILED(IMMDeviceEnumerator_EnumAudioEndpoints(en, want_input ? eCapture : eRender, DEVICE_STATE_ACTIVE, &coll))) return NULL;
    IMMDeviceCollection_GetCount(coll, &n);
    if (count) *count = (int)n;
    if (index >= 0 && (UINT)index < n && SUCCEEDED(IMMDeviceCollection_Item(coll, (UINT)index, &dev)) && name) friendly_name(dev, name, size);
    IMMDeviceCollection_Release(coll);
    return dev;
}

static int device_count(int want_input) {
    if (!com_up()) return 0;
    IMMDeviceEnumerator *en = enumerator();
    if (!en) return 0;
    int n = 0;
    IMMDevice *d = endpoint_at(en, want_input, -1, NULL, 0, &n);
    if (d) IMMDevice_Release(d);
    IMMDeviceEnumerator_Release(en);
    return n > LIST_MAX ? LIST_MAX : n;
}

static int name_at(int want_input, int index, char *out, int size) {
    if (size > 0) out[0] = 0;
    if (size <= 0 || index < 0 || !com_up()) return 0;
    IMMDeviceEnumerator *en = enumerator();
    if (!en) return 0;
    IMMDevice *d = endpoint_at(en, want_input, index, out, size, NULL);
    int ok = d != NULL;
    if (d) IMMDevice_Release(d);
    IMMDeviceEnumerator_Release(en);
    return ok;
}

int audiodev_output_count(void) { return device_count(0); }
int audiodev_input_count(void) { return device_count(1); }
int audiodev_output_name(int index, char *out, int size) { return name_at(0, index, out, size); }
int audiodev_input_name(int index, char *out, int size) { return name_at(1, index, out, size); }

/* The device called `name` (exactly, as listed), or the system's default for output or input if `name` is empty or not found; *found says which. */
static IMMDevice *find_device(IMMDeviceEnumerator *en, int want_input, const char *name, int *found) {
    *found = 0;
    if (name && name[0]) {
        int n = 0;
        IMMDevice *d = endpoint_at(en, want_input, -1, NULL, 0, &n);
        if (d) IMMDevice_Release(d);
        for (int i = 0; i < n && i < LIST_MAX; i++) {
            char have[AUDIODEV_NAME];
            d = endpoint_at(en, want_input, i, have, sizeof have, NULL);
            if (!d) continue;
            if (strcmp(have, name) == 0) { *found = 1; return d; }
            IMMDevice_Release(d);
        }
    }
    IMMDevice *def = NULL;
    if (FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, want_input ? eCapture : eRender, eConsole, &def))) return NULL;
    return def;
}

/* -- samples in and out ------------------------------------------------------------------------------------------------------- */

static float clip1(float x) { return x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x; }

/* `frames` of `oc` channels of floats into the device's frames (`dc` channels): the rest of a wider device is silent. */
static void to_device(const float *src, int oc, void *dst, int dc, int is_float, int bits, int frames) {
    for (int f = 0; f < frames; f++)
        for (int c = 0; c < dc; c++) {
            float x = c < oc ? src[f * oc + c] : 0.0f;
            size_t at = (size_t)f * (size_t)dc + (size_t)c;
            if (is_float) ((float *)dst)[at] = x;
            else if (bits == 32) ((int32_t *)dst)[at] = (int32_t)lrintf(clip1(x) * 2147483520.0f);
            else ((int16_t *)dst)[at] = (int16_t)lrintf(clip1(x) * 32767.0f);
        }
}

/* -- the two threads ---------------------------------------------------------------------------------------------------------- */

static void realtime(void) { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL); }

static void *capture_loop(void *arg) {
    AudioDev *d = arg;
    com_up();
    realtime();
    int ch = d->in_channels;
    while (atomic_load(&d->running)) {
        WaitForSingleObject(d->cap_event, 50);
        for (;;) {
            BYTE *data = NULL;
            UINT32 got = 0;
            DWORD flags = 0;
            if (FAILED(IAudioCaptureClient_GetBuffer(d->capture, &data, &got, &flags, NULL, NULL)) || got == 0) break;
            long long w = atomic_load(&d->ring_w);
            const float *src = (const float *)data;
            for (UINT32 f = 0; f < got; f++) {
                float *dst = &d->ring[((w + (long)f) % d->ring_cap) * ch];
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT) memset(dst, 0, (size_t)ch * sizeof *dst);
                else memcpy(dst, &src[(size_t)f * (size_t)d->cap_hw_channels], (size_t)ch * sizeof *dst);
            }
            atomic_store(&d->ring_w, w + (long long)got);
            IAudioCaptureClient_ReleaseBuffer(d->capture, got);
        }
    }
    CoUninitialize();
    return NULL;
}

static void *render_loop(void *arg) {
    AudioDev *d = arg;
    com_up();
    realtime();
    int n = d->frames, oc = d->out_channels;
    float *out = calloc((size_t)n * (size_t)oc, sizeof *out);
    if (!out) return NULL;
    while (atomic_load(&d->running)) {
        WaitForSingleObject(d->play_event, 50);
        UINT32 padding = 0;
        if (FAILED(IAudioClient_GetCurrentPadding(d->play, &padding))) continue;
        while (atomic_load(&d->running) && d->buf_frames - padding >= (UINT32)n) {
            BYTE *data = NULL;
            if (FAILED(IAudioRenderClient_GetBuffer(d->render, (UINT32)n, &data))) break;
            const float *in = NULL;
            if (d->in_channels > 0) {                                              /* a period of what was recorded, if the capture thread has it */
                long long w = atomic_load(&d->ring_w), r = atomic_load(&d->ring_r), have = w - r;
                if (have > 3L * n) { r += have - n; have = n; }                     /* the two clocks have drifted apart: skip the surplus */
                if (have >= n) {
                    for (long f = 0; f < n; f++) memcpy(&d->in_buf[f * d->in_channels], &d->ring[((r + f) % d->ring_cap) * d->in_channels], (size_t)d->in_channels * sizeof *d->in_buf);
                    in = d->in_buf;
                    r += n;
                }
                atomic_store(&d->ring_r, r);
            }
            double when = clock_now() + (double)padding / (double)d->rate;            /* what is still to play before this period does */
            audio_engine_render_out(d->engine, out, oc, in, in ? d->in_channels : 0, n, when);
            to_device(out, oc, data, d->dev_channels, d->dev_float, d->dev_bits, n);
            IAudioRenderClient_ReleaseBuffer(d->render, (UINT32)n, 0);
            atomic_fetch_add(&d->callbacks, 1);
            padding += (UINT32)n;
        }
    }
    IAudioClient_Stop(d->play);
    free(out);
    CoUninitialize();
    return NULL;
}

/* -- opening the device ------------------------------------------------------------------------------------------------------- */

static int power_of_two(int frames) {
    if (frames <= 0) return 256;
    if (frames < AUDIODEV_FRAMES_MIN) frames = AUDIODEV_FRAMES_MIN;
    if (frames > AUDIODEV_FRAMES_MAX) frames = AUDIODEV_FRAMES_MAX;
    int p = AUDIODEV_FRAMES_MIN;
    while (p * 2 <= frames) p *= 2;
    return p;
}

static int format_is_float(const WAVEFORMATEX *f) {
    if (f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return 1;
    if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE && f->cbSize >= 22) return IsEqualGUID(&((const WAVEFORMATEXTENSIBLE *)f)->SubFormat, &KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
    return 0;
}

static void shut(AudioDev *d) {
    if (d->render_started || d->cap_started) atomic_store(&d->running, 0);
    if (d->cap_started) { SetEvent(d->cap_event); pthread_join(d->cap_thread, NULL); d->cap_started = 0; }
    if (d->render_started) { SetEvent(d->play_event); pthread_join(d->render_thread, NULL); d->render_started = 0; }
    if (d->cap) IAudioClient_Stop(d->cap);
    if (d->capture) { IAudioCaptureClient_Release(d->capture); d->capture = NULL; }
    if (d->render) { IAudioRenderClient_Release(d->render); d->render = NULL; }
    if (d->play) { IAudioClient_Release(d->play); d->play = NULL; }
    if (d->cap) { IAudioClient_Release(d->cap); d->cap = NULL; }
    if (d->play_event) { CloseHandle(d->play_event); d->play_event = NULL; }
    if (d->cap_event) { CloseHandle(d->cap_event); d->cap_event = NULL; }
    free(d->ring); d->ring = NULL;
    free(d->in_buf); d->in_buf = NULL;
    d->in_channels = 0;
}

/* The capture side: the input `name` ("" for the default input), asked for as floats at the output's rate (the system converts). 1 if it opened (and the ring and the buffer are made). */
static int open_capture(AudioDev *d, IMMDeviceEnumerator *en, const char *name, int *found) {
    IMMDevice *dev = find_device(en, 1, name, found);
    if (!dev) return 0;
    char have[AUDIODEV_NAME];
    friendly_name(dev, have, sizeof have);
    IAudioClient *client = NULL;
    WAVEFORMATEX *mix = NULL;
    int ok = 0;
    if (FAILED(IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&client))) goto done;
    if (FAILED(IAudioClient_GetMixFormat(client, &mix))) goto done;
    int ch = mix->nChannels > AUDIO_INPUTS ? AUDIO_INPUTS : mix->nChannels;
    WAVEFORMATEX want;
    memset(&want, 0, sizeof want);
    want.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    want.nChannels = mix->nChannels;
    want.nSamplesPerSec = (DWORD)d->rate;
    want.wBitsPerSample = 32;
    want.nBlockAlign = (WORD)(want.nChannels * 4);
    want.nAvgBytesPerSec = want.nSamplesPerSec * want.nBlockAlign;
    REFERENCE_TIME period = (REFERENCE_TIME)d->frames * 10000000LL / d->rate;
    if (period < 100000) period = 100000;
    if (FAILED(IAudioClient_Initialize(client, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, period * 2, 0, &want, NULL))) goto done;
    d->cap_event = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (!d->cap_event || FAILED(IAudioClient_SetEventHandle(client, d->cap_event))) goto done;
    if (FAILED(IAudioClient_GetService(client, &IID_IAudioCaptureClient, (void **)&d->capture))) goto done;
    d->cap = client;
    d->cap_hw_channels = mix->nChannels;
    d->in_channels = ch;
    d->ring_cap = 8L * (long)d->frames > 16384 ? 8L * (long)d->frames : 16384;
    d->ring = calloc((size_t)d->ring_cap * (size_t)ch, sizeof *d->ring);
    d->in_buf = calloc((size_t)d->frames * (size_t)ch, sizeof *d->in_buf);
    if (!d->ring || !d->in_buf) goto done;
    REFERENCE_TIME lat = 0;
    IAudioClient_GetStreamLatency(client, &lat);
    d->in_latency = d->frames + d->frames + (int)(lat * d->rate / 10000000LL);
    snprintf(d->in_name, sizeof d->in_name, "%s", have);
    ok = 1;
done:
    if (mix) CoTaskMemFree(mix);
    if (!ok) {
        if (d->capture) { IAudioCaptureClient_Release(d->capture); d->capture = NULL; }
        if (client) IAudioClient_Release(client);
        d->cap = NULL;
        if (d->cap_event) { CloseHandle(d->cap_event); d->cap_event = NULL; }
        free(d->ring); free(d->in_buf); d->ring = d->in_buf = NULL;
        d->in_channels = 0;
    }
    IMMDevice_Release(dev);
    return ok;
}

static int start(AudioDev *d, const char *output, const char *input, int frames, int *out_found) {
    IMMDeviceEnumerator *en = enumerator();
    if (!en) return 0;
    int ok = 0;
    WAVEFORMATEX *mix = NULL;
    IMMDevice *dev = find_device(en, 0, output, out_found);
    if (!dev) { IMMDeviceEnumerator_Release(en); return 0; }
    friendly_name(dev, d->name, sizeof d->name);
    if (FAILED(IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&d->play))) goto done;
    if (FAILED(IAudioClient_GetMixFormat(d->play, &mix))) goto done;
    d->dev_channels = mix->nChannels;
    d->dev_float = format_is_float(mix);
    d->dev_bits = mix->wBitsPerSample;
    if (!d->dev_float && d->dev_bits != 16 && d->dev_bits != 32) goto done;
    if (d->dev_channels < 2) goto done;
    d->out_channels = d->dev_channels > AUDIO_OUTPUTS ? AUDIO_OUTPUTS : d->dev_channels;
    d->rate = (int)mix->nSamplesPerSec;
    d->frames = frames;
    REFERENCE_TIME def = 0, minimum = 0, want = (REFERENCE_TIME)frames * 3 * 10000000LL / d->rate;
    IAudioClient_GetDevicePeriod(d->play, &def, &minimum);
    if (want < minimum) want = minimum;
    if (want < def) want = def;                                                     /* (shared mode will not go below its engine period) */
    d->play_event = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (!d->play_event) goto done;
    if (FAILED(IAudioClient_Initialize(d->play, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, want, 0, mix, NULL))) goto done;
    if (FAILED(IAudioClient_SetEventHandle(d->play, d->play_event)) || FAILED(IAudioClient_GetBufferSize(d->play, &d->buf_frames))) goto done;
    if (FAILED(IAudioClient_GetService(d->play, &IID_IAudioRenderClient, (void **)&d->render))) goto done;
    d->buffer = (int)d->buf_frames;
    REFERENCE_TIME lat = 0;
    IAudioClient_GetStreamLatency(d->play, &lat);
    d->latency = d->buffer + (int)(lat * d->rate / 10000000LL);
    d->engine = audio_engine_new(d->rate);
    if (!d->engine) goto done;
    d->in_name[0] = 0;
    d->input_as_asked = 1;
    if (input && input[0]) {
        int found = 0;
        if (!open_capture(d, en, input, &found) || !found) d->input_as_asked = 0;      /* (a default input stands in for one that is not there) */
    }
    audio_engine_set_inputs(d->engine, d->in_channels);
    audio_engine_set_outputs(d->engine, d->out_channels);
    atomic_store(&d->running, 1);
    if (d->in_channels > 0) {
        if (FAILED(IAudioClient_Start(d->cap)) || pthread_create(&d->cap_thread, NULL, capture_loop, d) != 0) { atomic_store(&d->running, 0); goto done; }
        d->cap_started = 1;
    }
    if (pthread_create(&d->render_thread, NULL, render_loop, d) != 0) { atomic_store(&d->running, 0); goto done; }
    d->render_started = 1;
    if (FAILED(IAudioClient_Start(d->play))) goto done;
    ok = 1;
done:
    if (mix) CoTaskMemFree(mix);
    IMMDevice_Release(dev);
    IMMDeviceEnumerator_Release(en);
    if (!ok) {
        shut(d);
        if (d->engine) { audio_engine_free(d->engine); d->engine = NULL; }
    }
    return ok;
}

AudioDev *audiodev_open(const char *output, const char *input, int frames) {
    if (!com_up()) return NULL;
    AudioDev *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    atomic_init(&d->callbacks, 0);
    atomic_init(&d->running, 0);
    atomic_init(&d->ring_w, 0);
    atomic_init(&d->ring_r, 0);
    frames = power_of_two(frames);
    int found = 0;
    int ok = start(d, output, input, frames, &found);
    if (!ok) { free(d); return NULL; }
    d->as_asked = !(output && output[0]) || found;
    return d;
}

void audiodev_close(AudioDev *d) {
    if (!d) return;
    shut(d);
    audio_engine_free(d->engine);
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
unsigned long audiodev_callbacks(const AudioDev *d) { return atomic_load(&((AudioDev *)d)->callbacks); }
