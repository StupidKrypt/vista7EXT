/* toolpath.h - one of VistaExt's own programs, by its full path in the 64-bit
 * Program Files on 64-bit Windows (from the registry, as Setup finds it: a
 * 32-bit program's ProgramFiles is the other one). FALSE: not installed. */
#ifndef VX_TOOLPATH_H
#define VX_TOOLPATH_H
#include "vx.h"

static BOOL tool_path(const WCHAR *exe, WCHAR *out /* MAX_PATH */)
{
    HKEY k;
    DWORD t = 0, n = (MAX_PATH - 40) * sizeof(WCHAR);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion", 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    if (RegQueryValueExW(k, L"ProgramFilesDir", NULL, &t, (BYTE *)out, &n) || t != REG_SZ) n = 0;
    out[n / sizeof(WCHAR)] = 0;
    RegCloseKey(k);
    if (!out[0]) return FALSE;
    vx_wcscatn(out, L"\\VistaExt\\", MAX_PATH);
    vx_wcscatn(out, exe, MAX_PATH);
    return GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES;
}
#endif
