/* Reading a whole file and replacing one safely: shared by the song formats. */
#ifndef CORE_FILEIO_H
#define CORE_FILEIO_H

#include <stddef.h>
#include <stdint.h>

#define FILEIO_MAX (64L * 1024 * 1024)

/* The file's bytes in a malloc'd buffer (caller frees), or NULL with *err set to a static message. */
uint8_t *fileio_read(const char *path, size_t *size, const char **err);
/* Writes `data` to path.tmp and renames it over `path`, so a failed save never destroys the old file. Takes
 * ownership of `data` (NULL means an earlier out-of-memory) and frees it. 1 on success, else 0 with *err set. */
int fileio_save(uint8_t *data, size_t size, const char *path, const char **err);

#endif
