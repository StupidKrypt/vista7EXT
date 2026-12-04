/* vxload: LoadLibraryEx on Windows Vista (build.sh builds it into that one only). */
#include "vxload_int.h"

/* After SetDefaultDllDirectories (KB2533623), Vista's LoadLibraryEx refuses a
 * name without a folder together with LOAD_WITH_ALTERED_SEARCH_PATH (error 87;
 * measured on SP2). COM loads its objects that way, and Vista registers some
 * without a folder - the shortcut object: "shell32.dll". So a program that asks
 * for safe folders, as Inno Setup's setups do, gets no shortcuts. Microsoft Learn
 * calls that combination undefined; newer Windows looks in the default folders,
 * and so does this, for every DLL of the process that calls kernel32 itself. */
typedef HMODULE (WINAPI *lle_fn)(LPCWSTR, HANDLE, DWORD);
static void *g_real_lle;

static HMODULE WINAPI hook_lle(LPCWSTR name, HANDLE file, DWORD flags)
{
    HMODULE m = ((lle_fn)g_real_lle)(name, file, flags);
    const WCHAR *p = name;
    if (m || flags != LOAD_WITH_ALTERED_SEARCH_PATH || NtCurrentTeb()->LastErrorValue != ERROR_INVALID_PARAMETER || !p) return m;
    while (*p && *p != '\\' && *p != '/' && *p != ':') p++;
    return *p || p == name ? m : ((lle_fn)g_real_lle)(name, file, 0);
}

void kernel32_loaded(BYTE *base, const UNICODE_STRING *full)
{
    if (!g_real_lle && is_file(full, L"kernel32.dll")) redirect(base, "LoadLibraryExW", (void *)hook_lle, &g_real_lle);
}
