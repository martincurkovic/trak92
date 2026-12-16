/* The Recycle Bin on Windows: SHFileOperation with FOF_ALLOWUNDO moves the file there, from where Explorer can restore it. The path is made absolute with backslashes (the shell does not take
 * forward slashes) and double-null terminated, as the call requires. */
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#include <windows.h>
#include <shellapi.h>

#include "trash.h"

int trash_file(const char *path, const char **err) {
    static const char *const FAILED = "the file could not be moved to the Recycle Bin";
    wchar_t wide[MAX_PATH + 2], full[MAX_PATH + 2];
    if (!path || !path[0] || MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, MAX_PATH) == 0) { *err = FAILED; return 0; }
    DWORD n = GetFullPathNameW(wide, MAX_PATH, full, NULL);
    if (n == 0 || n >= MAX_PATH) { *err = FAILED; return 0; }
    for (wchar_t *c = full; *c; c++) if (*c == L'/') *c = L'\\';
    full[n + 1] = 0;                                              /* the list ends with two nulls */
    if (GetFileAttributesW(full) == INVALID_FILE_ATTRIBUTES) { *err = "there is no such file"; return 0; }
    SHFILEOPSTRUCTW op;
    memset(&op, 0, sizeof op);
    op.wFunc = FO_DELETE;
    op.pFrom = full;
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    if (SHFileOperationW(&op) != 0 || op.fAnyOperationsAborted) { *err = FAILED; return 0; }
    return 1;
}
