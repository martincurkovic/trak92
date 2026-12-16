/* Moving a file to the system Trash. On Linux the home Trash is made inside a temporary folder (XDG_DATA_HOME) and looked through: the file is in files/, a .trashinfo says where it came
 * from, a second file of the same name does not overwrite the first. On a Mac the file goes to the real Trash, so the test looks for it there by a name made unique, and removes it again. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "core/trash.h"

static int exists(const char *path) { struct stat st; return lstat(path, &st) == 0; }

static void write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    if (f) { fputs(text, f); fclose(f); }
}

int main(void) {
    const char *tmp = getenv("TMPDIR");
#ifdef _WIN32
    if (!tmp || !tmp[0]) tmp = getenv("TEMP");
#endif
    char root[600];
    snprintf(root, sizeof root, "%s%strak92-trash-XXXXXX", tmp && tmp[0] ? tmp : "/tmp", tmp && tmp[0] && tmp[strlen(tmp) - 1] == '/' ? "" : "/");
    if (!mkdtemp(root)) { perror("mkdtemp"); return 2; }
    const char *err = NULL;
    char path[800];
    snprintf(path, sizeof path, "%s/trak92-trash-test-%d.wav", root, (int)getpid());

    CHECK(!trash_file(path, &err) && err != NULL);                        /* not there */
    CHECK(!trash_file(NULL, &err));
    write_file(path, "one");
    CHECK(trash_file(path, &err) && !exists(path));                       /* gone from where it was */

#ifdef __APPLE__
    const char *home = getenv("HOME");
    char trashed[900];
    snprintf(trashed, sizeof trashed, "%s/.Trash/trak92-trash-test-%d.wav", home ? home : "", (int)getpid());
    CHECK(home && exists(trashed));                                       /* in the user's Trash */
    unlink(trashed);                                                      /* (and not left there) */
#elif defined(_WIN32)
    write_file(path, "two");                                              /* the Recycle Bin is the shell's: all that can be checked is that the file leaves, and again for a name used before */
    CHECK(trash_file(path, &err) && !exists(path));
    write_file(path, "three");
    CHECK(trash_file(path, &err) && !exists(path));
#else
    char data[700], files[800], infos[800], infofile[900], other[800];
    snprintf(data, sizeof data, "%s/data", root);
    mkdir(data, 0755);
    setenv("XDG_DATA_HOME", data, 1);
    write_file(path, "two");
    CHECK(trash_file(path, &err) && !exists(path));
    snprintf(files, sizeof files, "%s/Trash/files/trak92-trash-test-%d.wav", data, (int)getpid());
    snprintf(infofile, sizeof infofile, "%s/Trash/info/trak92-trash-test-%d.wav.trashinfo", data, (int)getpid());
    CHECK(exists(files) && exists(infofile));
    char text[400] = "";
    FILE *f = fopen(infofile, "r");
    if (f) { size_t n = fread(text, 1, sizeof text - 1, f); text[n] = 0; fclose(f); }
    CHECK(strncmp(text, "[Trash Info]\nPath=", 18) == 0 && strstr(text, "trak92-trash-test-") != NULL && strstr(text, "DeletionDate=20") != NULL);
    write_file(path, "three");                                            /* the same name again: the first is not overwritten */
    CHECK(trash_file(path, &err) && !exists(path));
    snprintf(other, sizeof other, "%s.2", files);
    CHECK(exists(other) && exists(files));
    unlink(files); unlink(other); unlink(infofile);
    snprintf(infos, sizeof infos, "%s/Trash/info/trak92-trash-test-%d.wav.2.trashinfo", data, (int)getpid());
    unlink(infos);
    snprintf(infos, sizeof infos, "%s/Trash/files", data); rmdir(infos);
    snprintf(infos, sizeof infos, "%s/Trash/info", data); rmdir(infos);
    snprintf(infos, sizeof infos, "%s/Trash", data); rmdir(infos);
    rmdir(data);
#endif
    rmdir(root);
    return finish();
}
