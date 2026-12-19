/* kernelvx - handles. */
#include "kernelvx_int.h"
#include <winternl.h>

#ifndef ERROR_NOT_SAME_OBJECT
#define ERROR_NOT_SAME_OBJECT 1656L
#endif
#define ST_LENGTH_MISMATCH ((NTSTATUS)0xC0000004L)
#define CLASS_HANDLES_EX   64                    /* SystemExtendedHandleInformation */

/* winternl.h describes it only in some versions */
typedef struct {
    PVOID Object;
    ULONG_PTR Pid, Handle;
    ULONG Access;
    USHORT BackTrace, Type;
    ULONG Attributes, Reserved;
} handle_entry;
typedef struct { ULONG_PTR Count, Reserved; handle_entry e[1]; } handle_table;

/* the objects behind two handles of this process, from Windows' list of all handles */
static BOOL objects_of(HANDLE a, HANDLE b, PVOID *oa, PVOID *ob)
{
    ULONG cb = 1 << 18, need;
    ULONG_PTR i, pid = GetCurrentProcessId();
    handle_table *t = NULL;
    NTSTATUS st;
    int tries;
    *oa = *ob = NULL;
    for (tries = 0; tries < 8; tries++) {
        if (!(t = VirtualAlloc(NULL, cb, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE))) return FALSE;
        need = 0;
        st = NtQuerySystemInformation(CLASS_HANDLES_EX, t, cb, &need);
        if (st >= 0) break;
        VirtualFree(t, 0, MEM_RELEASE);
        t = NULL;
        if (st != ST_LENGTH_MISMATCH) break;
        cb = need > cb ? need + (1 << 18) : cb * 2;
    }
    if (!t) { SetLastError(RtlNtStatusToDosError(st ? st : (NTSTATUS)0xC0000022L)); return FALSE; }
    for (i = 0; i < t->Count && !(*oa && *ob); i++) {
        if (t->e[i].Pid != pid) continue;
        if (t->e[i].Handle == (ULONG_PTR)a) *oa = t->e[i].Object;
        if (t->e[i].Handle == (ULONG_PTR)b) *ob = t->e[i].Object;
    }
    VirtualFree(t, 0, MEM_RELEASE);
    if (*oa && *ob) return TRUE;
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

/* CompareObjectHandles (Windows 10; Microsoft Learn, handleapi.h): do two handles
 * mean the same kernel object? No access to it is needed. Chromium and the
 * programs made with it import it and end if it is not there. Windows 10 has a
 * system call for this; before, only the list of all handles tells. (Windows
 * 8.1 does not give the list to a sandboxed process: then FALSE, and
 * ERROR_ACCESS_DENIED. 32-bit programs on 64-bit Windows see the lower half of
 * an object's address, which is enough to tell two apart.) */
VX_EXPORT BOOL WINAPI vx_CompareObjectHandles(HANDLE first, HANDLE second)
{
    HANDLE me = GetCurrentProcess(), a, b;
    PVOID oa, ob;
    BOOL same = FALSE;
    DWORD err, fl;
    VX_TRACE("CompareObjectHandles");
    if (first == second && first && first != INVALID_HANDLE_VALUE) {
        if (GetHandleInformation(first, &fl) || GetConsoleMode(first, &fl)) return TRUE;
    }
    /* own copies: "the current process" becomes a real handle, and nobody closes them meanwhile */
    if (!DuplicateHandle(me, first, me, &a, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        if (first && first != INVALID_HANDLE_VALUE && GetConsoleMode(first, &fl)) {
            if (first == second) return TRUE;
            if (!second || second == INVALID_HANDLE_VALUE || (!GetHandleInformation(second, &fl) && !GetConsoleMode(second, &fl))) {
                SetLastError(ERROR_INVALID_HANDLE);
                return FALSE;
            }
            SetLastError(ERROR_NOT_SAME_OBJECT);
            return FALSE;
        }
        return FALSE;
    }
    if (!DuplicateHandle(me, second, me, &b, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        err = GetLastError();
        CloseHandle(a);
        if (second && second != INVALID_HANDLE_VALUE && GetConsoleMode(second, &fl)) {
            SetLastError(ERROR_NOT_SAME_OBJECT);
            return FALSE;
        }
        SetLastError(err);
        return FALSE;
    }
    if (objects_of(a, b, &oa, &ob) && !(same = oa == ob)) SetLastError(ERROR_NOT_SAME_OBJECT);
    err = GetLastError();
    CloseHandle(a);
    CloseHandle(b);
    SetLastError(err);
    return same;
}
