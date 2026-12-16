#include "wav.h"

#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

struct Wav {
    const uint8_t *base;              /* the whole file */
    size_t size;
    int mapped;                       /* base came from mmap and is unmapped on close */
    const uint8_t *data;              /* the samples */
    int64_t frames;
    int channels, rate, bytes;        /* bytes: per sample */
    WavFormat format;
};

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }

static Wav *parse(const uint8_t *data, size_t size, int mapped, const char **err) {
    const char *dummy;
    if (!err) err = &dummy;
    if (size < 12 || memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0) { *err = "not a WAV file"; return NULL; }
    int have_fmt = 0, tag = 0, bits = 0, channels = 0, rate = 0, align = 0;
    size_t at = 12, data_at = 0, data_len = 0;
    int have_data = 0;
    while (at + 8 <= size) {
        const uint8_t *chunk = data + at;
        size_t len = rd32(chunk + 4), body = at + 8;
        if (memcmp(chunk, "fmt ", 4) == 0) {
            if (len < 16 || body + 16 > size) { *err = "the WAV format chunk is too short"; return NULL; }
            tag = (int)rd16(data + body);
            channels = (int)rd16(data + body + 2);
            rate = (int)rd32(data + body + 4);
            align = (int)rd16(data + body + 12);
            bits = (int)rd16(data + body + 14);
            if (tag == 0xFFFE) {                                  /* extensible: the real format is the first two bytes of the sub-format */
                if (len < 26 || body + 26 > size) { *err = "the WAV format chunk is too short"; return NULL; }
                tag = (int)rd16(data + body + 24);
            }
            have_fmt = 1;
        } else if (memcmp(chunk, "data", 4) == 0) {
            data_at = body;
            size_t remaining = size - body;
            data_len = len == 0 || len > remaining ? remaining : len;      /* a length that is zero or runs past the file: it runs to the end */
            have_data = 1;
            break;                                                /* (the samples are all we need; fmt comes first in any sane file) */
        }
        if (len > size - body) break;                             /* a chunk that claims more than the file holds: nothing follows it */
        at = body + len + (len & 1);                              /* chunks are padded to an even length */
    }
    if (!have_fmt) { *err = "the WAV file has no format chunk"; return NULL; }
    if (!have_data) { *err = "the WAV file has no sound in it"; return NULL; }
    if (channels < 1 || channels > 2) { *err = "only mono and stereo WAV files are supported"; return NULL; }
    if (rate < 1000 || rate > 384000) { *err = "the WAV file has an unusable sample rate"; return NULL; }
    WavFormat format;
    if (tag == 1 && bits == 16) format = WAV_PCM16;
    else if (tag == 1 && bits == 24) format = WAV_PCM24;
    else if (tag == 1 && bits == 32) format = WAV_PCM32;
    else if (tag == 3 && bits == 32) format = WAV_FLOAT32;
    else { *err = "that WAV sample format is not supported (16, 24, 32-bit and float 32 are)"; return NULL; }
    int bytes = bits / 8;
    if (align != channels * bytes) { *err = "the WAV file's frame size is inconsistent"; return NULL; }
    Wav *w = calloc(1, sizeof *w);
    if (!w) { *err = "out of memory"; return NULL; }
    w->base = data;
    w->size = size;
    w->mapped = mapped;
    w->data = data + data_at;
    w->frames = (int64_t)(data_len / (size_t)align);
    w->channels = channels;
    w->rate = rate;
    w->bytes = bytes;
    w->format = format;
    return w;
}

Wav *wav_open_memory(const uint8_t *data, size_t size, const char **err) { return parse(data, size, 0, err); }

#ifdef _WIN32
/* The file's bytes mapped read-only (the view stays valid after the handles are closed). NULL if it cannot be. *size is the file's length. */
static void *map_file(const char *path, size_t *size, const char **err) {
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) { *err = "the file could not be opened"; return NULL; }
    LARGE_INTEGER len;
    if (!GetFileSizeEx(f, &len) || len.QuadPart < 12 || (unsigned long long)len.QuadPart > (unsigned long long)(size_t)-1 / 2) { CloseHandle(f); *err = "not a WAV file"; return NULL; }
    HANDLE m = CreateFileMappingA(f, NULL, PAGE_READONLY, 0, 0, NULL);
    CloseHandle(f);
    if (!m) { *err = "the file could not be read"; return NULL; }
    void *view = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
    CloseHandle(m);
    if (!view) { *err = "the file could not be read"; return NULL; }
    *size = (size_t)len.QuadPart;
    return view;
}
static void unmap_file(void *p, size_t size) { (void)size; UnmapViewOfFile(p); }
#else
static void *map_file(const char *path, size_t *size, const char **err) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) { *err = "the file could not be opened"; return NULL; }
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < 12 || !S_ISREG(st.st_mode)) { close(fd); *err = "not a WAV file"; return NULL; }
    void *map = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);                                                    /* (the mapping stays valid) */
    if (map == MAP_FAILED) { *err = "the file could not be read"; return NULL; }
    *size = (size_t)st.st_size;
    return map;
}
static void unmap_file(void *p, size_t size) { munmap(p, size); }
#endif

Wav *wav_open(const char *path, const char **err) {
    const char *dummy;
    if (!err) err = &dummy;
    size_t size = 0;
    void *map = map_file(path, &size, err);
    if (!map) return NULL;
    Wav *w = parse(map, size, 1, err);
    if (!w) unmap_file(map, size);
    return w;
}

void wav_close(Wav *w) {
    if (!w) return;
    if (w->mapped) unmap_file((void *)w->base, w->size);
    free(w);
}

int       wav_channels(const Wav *w) { return w->channels; }
int       wav_rate(const Wav *w) { return w->rate; }
int64_t   wav_frames(const Wav *w) { return w->frames; }
WavFormat wav_format(const Wav *w) { return w->format; }

static float sample_at(const Wav *w, const uint8_t *p) {
    switch (w->format) {
    case WAV_PCM16: return (float)(int16_t)(p[0] | p[1] << 8) * (1.0f / 32768.0f);
    case WAV_PCM24: { int32_t v = (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >> 8; return (float)v * (1.0f / 8388608.0f); }
    case WAV_PCM32: return (float)((double)(int32_t)rd32(p) * (1.0 / 2147483648.0));
    default: { uint32_t u = rd32(p); float f; memcpy(&f, &u, sizeof f); return isfinite(f) ? (f > 1.0f ? 1.0f : f < -1.0f ? -1.0f : f) : 0.0f; }
    }
}

int wav_read(const Wav *w, int64_t start, int n, float *out) {
    int c = w->channels, got = 0;
    for (int i = 0; i < n; i++) {
        int64_t f = start + i;
        if (f < 0 || f >= w->frames) {
            for (int k = 0; k < c; k++) out[i * c + k] = 0.0f;
            continue;
        }
        const uint8_t *p = w->data + (size_t)f * (size_t)c * (size_t)w->bytes;
        for (int k = 0; k < c; k++) out[i * c + k] = sample_at(w, p + (size_t)k * (size_t)w->bytes);
        got++;
    }
    return got;
}

void wav_prefetch(const Wav *w, int64_t start, int64_t frames) {
#ifdef _WIN32
    (void)w; (void)start; (void)frames;                          /* (Windows reads a mapped file in as it is touched; there is no madvise) */
    return;
#else
    if (!w->mapped || frames <= 0 || start >= w->frames) return;
    if (start < 0) { frames += start; start = 0; }
    if (start + frames > w->frames) frames = w->frames - start;
    size_t bytes_per_frame = (size_t)w->channels * (size_t)w->bytes, first = (size_t)(w->data - w->base) + (size_t)start * bytes_per_frame;
    size_t page = (size_t)sysconf(_SC_PAGESIZE), aligned = first / page * page;
    madvise((void *)(w->base + aligned), first - aligned + (size_t)frames * bytes_per_frame, MADV_WILLNEED);
#endif
}

/* -- writing ------------------------------------------------------------------------------------------------------------------- */

struct WavWriter {
    FILE *f;
    int channels, rate;
    int64_t frames;
    int failed;
};

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

static void make_header(uint8_t h[44], int channels, int rate, uint32_t data_bytes) {
    memcpy(h, "RIFF", 4);
    put32(h + 4, data_bytes ? 36 + data_bytes : 0);
    memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16);
    put16(h + 20, 1);                                             /* PCM */
    put16(h + 22, (uint32_t)channels);
    put32(h + 24, (uint32_t)rate);
    put32(h + 28, (uint32_t)(rate * channels * 3));
    put16(h + 32, (uint32_t)(channels * 3));
    put16(h + 34, 24);
    memcpy(h + 36, "data", 4);
    put32(h + 40, data_bytes);
}

WavWriter *wavw_open(const char *path, int channels, int rate, const char **err) {
    const char *dummy;
    if (!err) err = &dummy;
    if (channels < 1 || channels > 2 || rate < 1000 || rate > 384000) { *err = "unusable audio format"; return NULL; }
    FILE *f = fopen(path, "wb");
    if (!f) { *err = "the file could not be created"; return NULL; }
    WavWriter *w = calloc(1, sizeof *w);
    if (!w) { fclose(f); *err = "out of memory"; return NULL; }
    w->f = f;
    w->channels = channels;
    w->rate = rate;
    uint8_t header[44];
    make_header(header, channels, rate, 0);
    if (fwrite(header, 1, sizeof header, f) != sizeof header) { fclose(f); free(w); *err = "the file could not be written"; return NULL; }
    return w;
}

int wavw_write(WavWriter *w, const float *in, int frames) {
    if (!w || w->failed || frames < 0) return 0;
    uint8_t buf[3 * 512];
    int per = 512 / w->channels, done = 0;
    while (done < frames) {
        int n = frames - done < per ? frames - done : per, k = 0;
        for (int i = 0; i < n * w->channels; i++) {
            float x = in[(size_t)done * (size_t)w->channels + (size_t)i];
            x = !(x == x) ? 0.0f : x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x;
            int32_t v = (int32_t)lrintf(x * 8388607.0f);
            buf[k++] = (uint8_t)v; buf[k++] = (uint8_t)(v >> 8); buf[k++] = (uint8_t)(v >> 16);
        }
        if (fwrite(buf, 1, (size_t)k, w->f) != (size_t)k) { w->failed = 1; return 0; }
        done += n;
    }
    w->frames += frames;
    return 1;
}

int64_t wavw_frames(const WavWriter *w) { return w ? w->frames : 0; }

int wavw_close(WavWriter *w) {
    if (!w) return 0;
    int ok = !w->failed;
    uint64_t bytes = (uint64_t)w->frames * (uint64_t)w->channels * 3;
    if (ok && bytes < 0xFFFFFFF0u) {
        uint8_t header[44];
        make_header(header, w->channels, w->rate, (uint32_t)bytes);
        ok = fseek(w->f, 0, SEEK_SET) == 0 && fwrite(header, 1, sizeof header, w->f) == sizeof header;
    }
    if (fclose(w->f) != 0) ok = 0;
    free(w);
    return ok;
}
