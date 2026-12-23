/* stdhandles.c - standard handles that are none.
 *
 * A process started with bInheritHandles gets the numbers of its parent's
 * standard handles even if those handles are not inheritable (measured on Vista:
 * GetStdHandle gives them, GetFileType says ERROR_INVALID_HANDLE). Later the
 * numbers belong to whatever the process opens. Programs for Windows 10 take
 * "no handle" quietly, but not a wrong one: Discord's window ended each time its
 * logger (Rust's flexi_logger) wrote to standard error, an object of another type
 * (0xC0000024, 2026-12-23). So a number that is no file, pipe or console here
 * becomes "none".
 *
 * GetFileType is not used: it waits while somebody reads from a pipe. */
#include "kernelvx_int.h"
#include <winternl.h>

static BOOL is_none(HANDLE h, const RTL_USER_PROCESS_PARAMETERS *pp)
{
    static LONG (WINAPI *query)(HANDLE, int, void *, ULONG, ULONG *);
    ULONG_PTR raw[64];
    const UNICODE_STRING *type = (const UNICODE_STRING *)raw;
    LONG st;
    if (((ULONG_PTR)h & 3) == 3) return !GetConsoleCP();          /* a console's, before Windows 8 */
    if (h == pp->CurrentDirectory.Handle && !(pp->dwFlags & STARTF_USESTDHANDLES)) return TRUE;
    if (!query && !(query = (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryObject"))) return FALSE;
    st = query(h, 2 /* ObjectTypeInformation */, raw, sizeof(raw), NULL);
    if (st == (LONG)0xC0000008) return TRUE;        /* STATUS_INVALID_HANDLE */
    if (st < 0) return FALSE;
    return type->Length != 8 || type->Buffer[0] != 'F' || type->Buffer[1] != 'i' || type->Buffer[2] != 'l' || type->Buffer[3] != 'e';
}

void std_handles(void)
{
    static const DWORD ids[] = { STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE };
    const RTL_USER_PROCESS_PARAMETERS *pp = NtCurrentTeb()->Peb->ProcessParameters;
    int i;
    for (i = 0; i < 3; i++) {
        HANDLE h = GetStdHandle(ids[i]);
        if (!h || h == INVALID_HANDLE_VALUE || !is_none(h, pp)) continue;
        VX_TRACE("a standard handle that is none: cleared");
        SetStdHandle(ids[i], NULL);
    }
}
