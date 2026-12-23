/* kernelvx - Vista and 7, a 32-bit program on 64-bit Windows: a system call of
 * ntdll that is copied into another process. */
#include "kernelvx_int.h"

/* Chromium's sandbox (Electron's and Firefox's too) puts functions of its own in
 * the place of some system calls of its child's ntdll, and keeps the originals
 * beside them, to call them. Current versions copy the 16 bytes that such a
 * function has on 64-bit Windows 10, whatever it looks like
 * (sandbox/win/src/service_resolver_32.cc, SaveOriginalFunction). Here it has 21
 * bytes (Vista SP2) or 24 (7 SP1), read from each SysWOW64\ntdll.dll:
 *   mov eax,n / xor ecx,ecx / lea edx,[esp+4] / call fs:[0C0h] / [7: add esp,4] / ret m
 * so the copy ended inside the call, and the child died at the first DLL that it
 * loaded. There is room for 24 (kMaxServiceSize there, "the size of the Windows
 * Vista WoW64 entry"): the rest is filled in on the way. */
#if VX_OS < 602 && !defined(_WIN64)
#define CUT  16
#define ROOM 24

static BOOL same(const BYTE *a, const BYTE *b, SIZE_T n)
{
    while (n && *a == *b) a++, b++, n--;
    return !n;
}

/* code: ROOM bytes that begin with such a function's first 16. The others, from
 * the ntdll at nt. FALSE: it is none, or it is whole. */
static BOOL whole_syscall(const BYTE *nt, BYTE *code)
{
    static const BYTE begin[] = { 0x33, 0xC9, 0x8D, 0x54, 0x24, 0x04, 0x64, 0xFF, 0x15, 0xC0, 0x00 };
    const IMAGE_NT_HEADERS32 *nh = (const void *)(nt + ((const IMAGE_DOS_HEADER *)nt)->e_lfanew);
    const IMAGE_EXPORT_DIRECTORY *ed = (const void *)(nt + nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress);
    const DWORD *names = (const void *)(nt + ed->AddressOfNames), *funcs = (const void *)(nt + ed->AddressOfFunctions);
    const WORD *ords = (const void *)(nt + ed->AddressOfNameOrdinals);
    DWORD i, n;
    if (code[0] != 0xB8 || !same(code + 5, begin, sizeof(begin))) return FALSE;
    for (i = 0; i < ed->NumberOfNames; i++) {
        const char *name = (const char *)nt + names[i];
        const BYTE *f = nt + funcs[ords[i]];
        if (name[0] != 'N' || name[1] != 't' || !same(f, code, CUT)) continue;
        n = f[18] == 0xC2 ? 21 : f[18] == 0x83 && f[21] == 0xC2 ? 24 : 0;
        if (!n || same(f, code, n)) return FALSE;
        vx_memcpy(code + CUT, f + CUT, n - CUT);
        return TRUE;
    }
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_WriteProcessMemory(HANDLE process, LPVOID to, LPCVOID from, SIZE_T n, SIZE_T *written)
{
    BYTE copy[128];
    if (from && n >= ROOM && n <= sizeof(copy) && *(const BYTE *)from == 0xB8) {
        vx_memcpy(copy, from, n);
        if (whole_syscall((const BYTE *)GetModuleHandleW(L"ntdll.dll"), copy)) {
            VX_TRACE("WriteProcessMemory: the copy of a system call was cut off, completed");
            from = copy;
        }
    }
    return WriteProcessMemory(process, to, from, n, written);
}
#endif
