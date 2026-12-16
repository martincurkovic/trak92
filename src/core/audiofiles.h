/* The audio files of a song: which folder they live in, and the open WAV for each name a region refers to. A song stores a file as a name relative to its project folder
 * ("Audio/take-001.wav"); this resolves the names, opens (memory-maps) each file once, makes new names for recordings and imports, copies a file in, and moves the
 * files when the song is saved as a new project. A song that has no project folder yet (untitled) keeps its audio in a temporary session folder, which is removed when
 * this is freed (a Save As moves the audio out of it first). No SDL, no UI. See NOTES.md (the audio entries). */
#ifndef CORE_AUDIOFILES_H
#define CORE_AUDIOFILES_H

#include <stddef.h>

#include "model.h"
#include "peaks.h"
#include "wav.h"

typedef struct AudioFiles AudioFiles;

AudioFiles *af_new(void);
void        af_free(AudioFiles *af);                    /* closes every file; removes the session folder if it made one. NULL is fine */

/* The project folder the names are relative to ("" none yet). Setting it closes the files that were open. */
void        af_set_base(AudioFiles *af, const char *dir);
const char *af_base(const AudioFiles *af);
int         af_in_session(const AudioFiles *af);        /* the base is the temporary folder of a song with no project yet */

/* 1 if `name` is a file name a song may hold: relative, no "..", no control characters. */
int         af_name_ok(const char *name);

/* The open file for a name, or NULL if the name is not allowed, the file is not there or is not a WAV this program plays. Opened on first use, then kept. */
const Wav  *af_get(AudioFiles *af, const char *name);
/* Whether the file for a name exists on disk (its contents are not checked). */
int         af_exists(const AudioFiles *af, const char *name);
const Peaks *af_peaks(AudioFiles *af, const char *name);   /* the waveform summary of an open file, built the first time it is asked for and kept until the file is closed; NULL if the file is not there */
void        af_forget(AudioFiles *af);                  /* close everything (the next af_get opens again): a file was replaced or has turned up */

/* The WAV files in the project's Audio folder, as names a song may hold ("Audio/take-001.wav") with their sizes in bytes, in name order: *out is a malloc'd array (free it), the count
 * is returned. 0 with *out NULL if there is none or the song has no project folder yet (the temporary folder of an untitled song is not listed: it is removed when the program is). */
typedef struct { char name[AUDIO_FILE_MAX]; long long bytes; } AudioFileInfo;
int         af_list(const AudioFiles *af, AudioFileInfo **out);

/* A new, unused name in the Audio folder made from `stem` ("Audio/Vocal-003.wav"), with the full path to write it at. The folder is made (and the session folder, if
 * the song has no project). 0 if that cannot be done. */
int         af_new_name(AudioFiles *af, const char *stem, char *name, size_t name_size, char *path, size_t path_size);
/* Copy a WAV file into the Audio folder under a new name. The source must be a WAV this program plays (*err says why not). */
int         af_import(AudioFiles *af, const char *source, char *name, size_t name_size, const char **err);
/* Make `new_base` the project folder: copy the named files from the current base into its Audio folder (a file that is not there is skipped), then switch. The session
 * folder, if that was the base, is removed. 0 if a copy fails (the base is then unchanged). */
int         af_relocate(AudioFiles *af, const char *new_base, const char *const *names, int n);

#endif
