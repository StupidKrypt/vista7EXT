/* dbgcvx.dll - Windows 10's dbgcore.dll for older Windows.
 *
 * Windows 10 moved dbghelp's two crash dump functions there, and its dbghelp.dll only
 * passes them on. A program that brings that dbghelp.dll along (Neovim) did not start:
 * "dbgcore.MiniDumpWriteDump could not be located in dbghelp.dll".
 *
 * Here Windows' own dbghelp.dll does the work. It is taken by its full path: the one of
 * that name the program has loaded may be the very one that asks. */
#include "../common/vx.h"
#include <dbghelp.h>

static FARPROC windows_own(const char *name)
{
    static const WCHAR file[] = L"\\dbghelp.dll";
    static HMODULE volatile own;                    /* (kept: loaded twice at worst, by two threads at once) */
    HMODULE h = own;
    if (!h) {
        WCHAR p[MAX_PATH];
        UINT n = GetSystemDirectoryW(p, MAX_PATH - 16);
        if (!n || n >= MAX_PATH - 16) return NULL;
        vx_memcpy(p + n, file, sizeof(file));
        own = h = LoadLibraryExW(p, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    }
    return h ? GetProcAddress(h, name) : NULL;
}

/* Vista's dbghelp knows the kinds of dump up to MiniDumpIgnoreInaccessibleMemory. It refuses a newer one
 * before it writes anything; without it the dump has less in it, which is better than none. */
#define KNOWN 0x0003FFFF

VX_EXPORT BOOL WINAPI vx_MiniDumpWriteDump(HANDLE process, DWORD pid, HANDLE file, MINIDUMP_TYPE type,
                                           PMINIDUMP_EXCEPTION_INFORMATION exception,
                                           PMINIDUMP_USER_STREAM_INFORMATION streams, PMINIDUMP_CALLBACK_INFORMATION callback)
{
    BOOL (WINAPI *f)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION,
                     PMINIDUMP_CALLBACK_INFORMATION) = (void *)windows_own("MiniDumpWriteDump");
    VX_TRACE("MiniDumpWriteDump");
    if (!f) { SetLastError(ERROR_PROC_NOT_FOUND); return FALSE; }
    if (f(process, pid, file, type, exception, streams, callback)) return TRUE;
    if (!(type & ~KNOWN) || (GetLastError() != ERROR_INVALID_PARAMETER && GetLastError() != (DWORD)E_INVALIDARG)) return FALSE;
    return f(process, pid, file, type & KNOWN, exception, streams, callback);
}

VX_EXPORT BOOL WINAPI vx_MiniDumpReadDumpStream(PVOID dump, ULONG number, PMINIDUMP_DIRECTORY *dir, PVOID *stream, ULONG *size)
{
    BOOL (WINAPI *f)(PVOID, ULONG, PMINIDUMP_DIRECTORY *, PVOID *, ULONG *) = (void *)windows_own("MiniDumpReadDumpStream");
    VX_TRACE("MiniDumpReadDumpStream");
    if (!f) { SetLastError(ERROR_PROC_NOT_FOUND); return FALSE; }
    return f(dump, number, dir, stream, size);
}
