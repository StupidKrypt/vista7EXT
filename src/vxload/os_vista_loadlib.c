/* vxload: LoadLibraryEx on Windows Vista (build.sh builds it into that one only). */
#include "vxload_int.h"

/* After SetDefaultDllDirectories (KB2533623), Vista's LoadLibraryEx refuses a
 * name without a folder together with LOAD_WITH_ALTERED_SEARCH_PATH (error 87;
 * measured on SP2). COM loads its objects that way, and Vista registers some
 * without a folder - the shortcut object: "shell32.dll". So a program that asks
 * for safe folders, as Inno Setup's setups do, gets no shortcuts. Microsoft Learn
 * calls that combination undefined; newer Windows looks in the default folders,
 * and so does this, for every DLL of the process that calls kernel32 itself.
 * Server 2008 SP2's ole32 of its later updates (on Vista: build 6003, KB4534303)
 * asks with LOAD_LIBRARY_SAFE_CURRENT_DIRS (0x2000) as well: 0x2008, read from
 * its code; that one is kept when Vista takes it, as it does without
 * LOAD_WITH_ALTERED_SEARCH_PATH (the search then is the process's default
 * folders, which have no current folder anyway). */
typedef HMODULE (WINAPI *lle_fn)(LPCWSTR, HANDLE, DWORD);
static void *g_real_lle;

static HMODULE WINAPI hook_lle(LPCWSTR name, HANDLE file, DWORD flags)
{
    HMODULE m = ((lle_fn)g_real_lle)(name, file, flags);
    const WCHAR *p = name;
    DWORD e = m ? 0 : NtCurrentTeb()->LastErrorValue;
    if (!m && (flags & LOAD_WITH_ALTERED_SEARCH_PATH) && name) {
        trace_hex("LoadLibraryExW with LOAD_WITH_ALTERED_SEARCH_PATH failed, flags", flags);
        trace_hex("... error", e);
        NtCurrentTeb()->LastErrorValue = e;
    }
    if (m || (flags & ~(DWORD)0x2000) != LOAD_WITH_ALTERED_SEARCH_PATH || e != ERROR_INVALID_PARAMETER || !p)
        return m;
    while (*p && *p != '\\' && *p != '/' && *p != ':') p++;
    if (*p || p == name) return m;
    trace("a DLL name without a folder: looked for in the default folders", NULL, NULL);
    if ((flags & 0x2000) && (m = ((lle_fn)g_real_lle)(name, file, 0x2000))) return m;
    return ((lle_fn)g_real_lle)(name, file, 0);
}

void kernel32_loaded(BYTE *base, const UNICODE_STRING *full)
{
    if (!g_real_lle && is_file(full, L"kernel32.dll")) redirect(base, "LoadLibraryExW", (void *)hook_lle, &g_real_lle);
}
