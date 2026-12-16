#include "fileio.h"

#include <stdio.h>
#include "portable.h"
#include <stdlib.h>

#define FAIL(msg) do { *err = (msg); return NULL; } while (0)

uint8_t *fileio_read(const char *path, size_t *size, const char **err) {
    static const char *none;
    if (!err) err = &none;
    FILE *f = fopen(path, "rb");
    if (!f) FAIL("cannot open the file");
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); FAIL("cannot read the file"); }
    long len = ftell(f);
    if (len < 0 || len > FILEIO_MAX) { fclose(f); FAIL("file is empty or too large"); }
    rewind(f);
    uint8_t *data = malloc((size_t)len + 1);
    if (!data) { fclose(f); FAIL("out of memory"); }
    size_t got = fread(data, 1, (size_t)len, f);
    fclose(f);
    if (got != (size_t)len) { free(data); FAIL("cannot read the file"); }
    *size = got;
    return data;
}

int fileio_save(uint8_t *data, size_t size, const char *path, const char **err) {
    static const char *none;
    if (!err) err = &none;
    if (!data) { *err = "out of memory"; return 0; }
    char tmp[1024];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) { free(data); *err = "path too long"; return 0; }
    FILE *f = fopen(tmp, "wb");
    if (!f) { free(data); *err = "cannot write the file"; return 0; }
    int ok = fwrite(data, 1, size, f) == size;
    ok = (fclose(f) == 0) && ok;
    free(data);
    if (!ok || portable_rename(tmp, path) != 0) { remove(tmp); *err = "cannot write the file"; return 0; }
    return 1;
}
