/* delayload.c - DLLs loaded when they are first needed.
 *
 * Two of VistaExt's programs mostly wait: vxwatch next to every windowed
 * program VistaExt runs, and the tray icon. What they need only for showing
 * something (Explorer's and the common controls' DLLs, with everything those
 * load) is linked with lld's --delayload; lld then calls this function at
 * the first use of each function. The format is the one of Microsoft's linker
 * (Microsoft Learn, "Understanding the Helper Function"; "PE Format", "Delay-
 * Load Import Tables"). A DLL or function that is missing ends the program:
 * all of them belong to every Windows since Vista. They are loaded from
 * System32, never from the program's own folder; only comctl32 by its name:
 * the manifest decides which one that is. */
#include "vx.h"

typedef struct {                    /* (delayimp.h, which comes with Microsoft's compiler) */
    DWORD attrs, rvaDLLName, rvaHmod, rvaIAT, rvaINT, rvaBoundIAT, rvaUnloadIAT, time;
} ImgDelayDescr;

extern IMAGE_DOS_HEADER __ImageBase;

static HMODULE load(const char *dll)
{
    char p[MAX_PATH];
    UINT n;
    if (!vx_stricmp(dll, "comctl32.dll")) return LoadLibraryA(dll);
    n = GetSystemDirectoryA(p, MAX_PATH - 40);
    if (!n || n >= MAX_PATH - 40) return NULL;
    p[n] = '\\';
    lstrcpynA(p + n + 1, dll, 39);
    return LoadLibraryA(p);
}

FARPROC WINAPI __delayLoadHelper2(const ImgDelayDescr *d, FARPROC *slot);
FARPROC WINAPI __delayLoadHelper2(const ImgDelayDescr *d, FARPROC *slot)
{
    BYTE *base = (BYTE *)&__ImageBase;
    HMODULE *mod = (HMODULE *)(base + d->rvaHmod), m = *mod;
    SIZE_T i = (SIZE_T)(slot - (FARPROC *)(base + d->rvaIAT));
    const IMAGE_THUNK_DATA *name = (const IMAGE_THUNK_DATA *)(base + d->rvaINT) + i;
    FARPROC f = NULL;
    if (!m && (m = load((const char *)(base + d->rvaDLLName)))) {
        HMODULE prev = (HMODULE)InterlockedCompareExchangePointer((void *volatile *)mod, m, NULL);
        if (prev) { FreeLibrary(m); m = prev; }       /* (another thread was faster) */
    }
    if (m) f = GetProcAddress(m, IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal) ? (const char *)IMAGE_ORDINAL(name->u1.Ordinal)
                                 : (const char *)((const IMAGE_IMPORT_BY_NAME *)(base + name->u1.AddressOfData))->Name);
    if (!f) ExitProcess(ERROR_PROC_NOT_FOUND);
    InterlockedExchangePointer((void *volatile *)slot, (void *)f);
    return f;
}
