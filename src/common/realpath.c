/* realpath.c - a file's one real path: without short names ("PROGRA~1") and
 * without links in it (the EA app's "EA Desktop\EA Desktop" is a symbolic link to
 * "13.841.0.6354\EA Desktop"; games are moved to another disk that way).
 * Programs are registered and their settings saved under it, and everybody who looks
 * one up by path asks for it first. vxload does the same with ntdll alone
 * (vxload/registered.c).
 *
 * Microsoft Learn: GetFinalPathNameByHandleW (Vista), GetLongPathNameW. */
#include "vx.h"

/* path may be out. Not there, or not on a drive with a letter: its long path, or itself */
void vx_real_path(const WCHAR *path, WCHAR *out /* MAX_PATH */)
{
    WCHAR f[MAX_PATH + 8];
    HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, NULL);
    DWORD n = 0;
    if (h != INVALID_HANDLE_VALUE) {
        n = GetFinalPathNameByHandleW(h, f, MAX_PATH + 8, 0);
        CloseHandle(h);
    }
    if (n > 6 && n < MAX_PATH + 4 && f[0] == '\\' && f[1] == '\\' && f[2] == '?' && f[5] == ':') {
        vx_wcscpyn(out, f + 4, MAX_PATH);
        return;
    }
    n = GetLongPathNameW(path, f, MAX_PATH);
    if (n && n < MAX_PATH) vx_wcscpyn(out, f, MAX_PATH);
    else if (out != path) vx_wcscpyn(out, path, MAX_PATH);
}
