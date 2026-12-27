/* virtual memory */
#include "bp.h"

typedef struct { DWORD64 type; union { DWORD64 v; PVOID p; }; } param;
typedef struct { PVOID lo, hi; SIZE_T align; } reqs;
typedef struct { PVOID a; SIZE_T n; } entry;
#define AREA 0x00100000

static void t_hints(void)
{
    FN(k32, PrefetchVirtualMemory, BOOL, (HANDLE, ULONG_PTR, entry *, ULONG));
    FN(k32, OfferVirtualMemory, DWORD, (PVOID, SIZE_T, int));
    FN(k32, ReclaimVirtualMemory, DWORD, (PVOID, SIZE_T));
    FN(k32, DiscardVirtualMemory, DWORD, (PVOID, SIZE_T));
    BYTE *a = VirtualAlloc(NULL, AREA, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    BYTE *r = VirtualAlloc(NULL, AREA, MEM_RESERVE, PAGE_READWRITE);
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    if (pPrefetchVirtualMemory && !(bp_wine && !bp_vx)) {
        entry e[3] = { { a, AREA }, { r, 0x3000 }, { GetModuleHandleW(NULL), 0x2000 } };
        DWORD old;
        HANDLE f, m;
        BYTE *v, *g;
        WCHAR path[MAX_PATH];
        OK(pPrefetchVirtualMemory(GetCurrentProcess(), 1, e, 0));
        OK(pPrefetchVirtualMemory(GetCurrentProcess(), 3, e, 0));
        FAILS(pPrefetchVirtualMemory(GetCurrentProcess(), 0, e, 0), ERROR_INVALID_PARAMETER);
        FAILS(pPrefetchVirtualMemory(GetCurrentProcess(), 1, e, 1), ERROR_INVALID_PARAMETER);
        e[0].n = 0;
        FAILS(pPrefetchVirtualMemory(GetCurrentProcess(), 1, e, 0), ERROR_INVALID_PARAMETER);
        e[0].n = AREA;
        FAILS(pPrefetchVirtualMemory(NULL, 1, e, 0), ERROR_INVALID_HANDLE);
        /* a guard page keeps its guard */
        g = VirtualAlloc(NULL, 0x3000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        VirtualProtect(g + 0x1000, 0x1000, PAGE_READWRITE | PAGE_GUARD, &old);
        e[0].a = g; e[0].n = 0x3000;
        OK(pPrefetchVirtualMemory(GetCurrentProcess(), 1, e, 0));
        /* a mapped file comes in; unmapped at once, nothing breaks */
        vx_wcscpyn(path, bp_tmp, MAX_PATH); vx_wcscatn(path, L"map", MAX_PATH);
        f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, NULL);
        m = CreateFileMappingW(f, NULL, PAGE_READWRITE, 0, 8 << 20, NULL);
        v = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
        e[0].a = v; e[0].n = 8 << 20;
        OK(pPrefetchVirtualMemory(GetCurrentProcess(), 1, e, 0));
        if (bp_vx && bp_os() < 602) {           /* the pages are here soon */
            struct { PVOID a; ULONG_PTR fl; } ws = { v + (8 << 20) - 0x1000, 0 };
            BOOL (WINAPI *q)(HANDLE, PVOID, DWORD) = (void *)GetProcAddress(LoadLibraryW(L"psapi.dll"), "QueryWorkingSetEx");
            int i;
            for (i = 0; i < 200 && !(ws.fl & 1); i++) { Sleep(10); if (!q(GetCurrentProcess(), &ws, sizeof(ws))) break; }
            EQ(ws.fl & 1, 1);
        }
        OK(pPrefetchVirtualMemory(GetCurrentProcess(), 1, e, 0));
        UnmapViewOfFile(v);
        CloseHandle(m); CloseHandle(f);
        Sleep(50);
        { MEMORY_BASIC_INFORMATION mi; VirtualQuery(g + 0x1000, &mi, sizeof(mi)); EQ(mi.Protect, PAGE_READWRITE | PAGE_GUARD); }
    }
    if (pOfferVirtualMemory && pReclaimVirtualMemory) {
        DWORD x;
        a[0] = 7;
        EQ(pOfferVirtualMemory(a, 0x4000, 1), 0);
        x = pReclaimVirtualMemory(a, 0x4000);
        OK(x == ERROR_SUCCESS || x == ERROR_BUSY);
        OK(x || a[0] == 7);
        INFO(L"  info    offer: priority 0 %u, 5 %u, unaligned %u, half page %u, reserved %u, null %u, size 0 %u\r\n",
             pOfferVirtualMemory(a, 0x1000, 0), pOfferVirtualMemory(a, 0x1000, 5), pOfferVirtualMemory(a + 8, 0x1000, 1),
             pOfferVirtualMemory(a, 0x800, 1), pOfferVirtualMemory(r, 0x1000, 1), pOfferVirtualMemory(NULL, 0x1000, 1), pOfferVirtualMemory(a, 0, 1));
        EQ(pOfferVirtualMemory(a, 0x1000, 0), ERROR_INVALID_PARAMETER);
        EQ(pOfferVirtualMemory(a, 0x1000, 5), ERROR_INVALID_PARAMETER);
        EQ(pOfferVirtualMemory(a + 8, 0x1000, 1), ERROR_INVALID_PARAMETER);
        EQ(pOfferVirtualMemory(a, 0x800, 1), ERROR_INVALID_PARAMETER);
    }
    if (pDiscardVirtualMemory) {
        a[0x4000] = 9;
        EQ(pDiscardVirtualMemory(a, 0x4000), 0);
        a[0] = 1;                       /* still usable */
        EQ(a[0x4000], 9);
        INFO(L"  info    discard: unaligned %u, half page %u, reserved %u, null %u, size 0 %u\r\n",
             pDiscardVirtualMemory(a + 8, 0x1000), pDiscardVirtualMemory(a, 0x800), pDiscardVirtualMemory(r, 0x1000),
             pDiscardVirtualMemory(NULL, 0x1000), pDiscardVirtualMemory(a, 0));
        EQ(pDiscardVirtualMemory(a + 8, 0x1000), ERROR_INVALID_PARAMETER);
        EQ(pDiscardVirtualMemory(a, 0x800), ERROR_INVALID_PARAMETER);
    }
    VirtualFree(a, 0, MEM_RELEASE);
    VirtualFree(r, 0, MEM_RELEASE);
}

static volatile LONG racing;
static DWORD WINAPI racer(LPVOID unused)
{
    while (racing) { PVOID p = VirtualAlloc(NULL, 0x10000, MEM_RESERVE, PAGE_READWRITE); VirtualFree(p, 0, MEM_RELEASE); }
    return 0;
}

static void t_alloc2(void)
{
    FN(k32, VirtualAlloc2, PVOID, (HANDLE, PVOID, SIZE_T, ULONG, ULONG, param *, ULONG));
    reqs q = { 0 };
    param p[2] = { { 1 } };
    MEMORY_BASIC_INFORMATION m;
    BYTE *a, *b;
    int i;
    HANDLE t;
    if (!pVirtualAlloc2) return;
    p[0].p = &q;
    OK((a = pVirtualAlloc2(NULL, NULL, 0x5000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE, NULL, 0)) != NULL);
    a[0x4fff] = 1;
    VirtualFree(a, 0, MEM_RELEASE);
    for (q.align = 0x10000; q.align <= 0x1000000; q.align <<= 2) {
        OK((a = pVirtualAlloc2(GetCurrentProcess(), NULL, 0x20000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE, p, 1)) != NULL);
        EQ((ULONG_PTR)a & (q.align - 1), 0);
        OK((b = pVirtualAlloc2(GetCurrentProcess(), NULL, 0x20000, MEM_RESERVE | MEM_TOP_DOWN, PAGE_READWRITE, p, 1)) != NULL);
        EQ((ULONG_PTR)b & (q.align - 1), 0);
        if (a) a[0x1ffff] = 1;
        VirtualFree(a, 0, MEM_RELEASE);
        VirtualFree(b, 0, MEM_RELEASE);
    }
    /* below an address: what V8 and emulators ask for */
    q.align = 0;
    q.hi = (PVOID)(ULONG_PTR)0x3FFFFFFF;
    OK((a = pVirtualAlloc2(NULL, NULL, 0x100000, MEM_RESERVE, PAGE_NOACCESS, p, 1)) != NULL);
    OK((ULONG_PTR)a + 0x100000 - 1 <= 0x3FFFFFFF);
    VirtualFree(a, 0, MEM_RELEASE);
    q.lo = (PVOID)(ULONG_PTR)0x30000000;
    for (i = 0; i < 20; i++) {
        OK((a = pVirtualAlloc2(NULL, NULL, 0x100000, MEM_RESERVE, PAGE_NOACCESS, p, 1)) != NULL);
        OK((ULONG_PTR)a >= 0x30000000 && (ULONG_PTR)a + 0x100000 - 1 <= 0x3FFFFFFF);
        VirtualFree(a, 0, MEM_RELEASE);
    }
    FAILS(pVirtualAlloc2(NULL, NULL, 0x20000000, MEM_RESERVE, PAGE_NOACCESS, p, 1), ERROR_NOT_ENOUGH_MEMORY);
    /* while another thread allocates */
    racing = 1;
    t = CreateThread(NULL, 0, racer, NULL, 0, NULL);
    q.lo = q.hi = NULL; q.align = 0x10000;
    for (i = 0; i < 500; i++) {
        a = pVirtualAlloc2(NULL, NULL, 0x10000, MEM_RESERVE, PAGE_NOACCESS, p, 1);
        if (!a) break;
        VirtualFree(a, 0, MEM_RELEASE);
    }
    racing = 0;
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    EQ(i, 500);
    /* what is refused */
    q.align = 0x30000;
    FAILS(pVirtualAlloc2(NULL, NULL, 0x1000, MEM_RESERVE, PAGE_NOACCESS, p, 1), ERROR_INVALID_PARAMETER);
    q.align = 0x1000;
    FAILS(pVirtualAlloc2(NULL, NULL, 0x1000, MEM_RESERVE, PAGE_NOACCESS, p, 1), ERROR_INVALID_PARAMETER);
    q.align = 0; q.lo = (PVOID)0x30001000;
    FAILS(pVirtualAlloc2(NULL, NULL, 0x1000, MEM_RESERVE, PAGE_NOACCESS, p, 1), ERROR_INVALID_PARAMETER);
    q.lo = NULL; q.hi = (PVOID)0x30000000;
    FAILS(pVirtualAlloc2(NULL, NULL, 0x1000, MEM_RESERVE, PAGE_NOACCESS, p, 1), ERROR_INVALID_PARAMETER);
    q.hi = NULL; q.align = 0x20000;
    FAILS(pVirtualAlloc2(NULL, (PVOID)0x30000000, 0x1000, MEM_RESERVE, PAGE_NOACCESS, p, 1), ERROR_INVALID_PARAMETER);
    p[1] = p[0];
    FAILS(pVirtualAlloc2(NULL, NULL, 0x1000, MEM_RESERVE, PAGE_NOACCESS, p, 2), ERROR_INVALID_PARAMETER);
    FAILS(pVirtualAlloc2(NULL, NULL, 0x1000, MEM_RESERVE, PAGE_NOACCESS, NULL, 1), ERROR_INVALID_PARAMETER);
    p[1].type = 9;
    FAILS(pVirtualAlloc2(NULL, NULL, 0x1000, MEM_RESERVE, PAGE_NOACCESS, p, 2), ERROR_INVALID_PARAMETER);
    FAILS(pVirtualAlloc2(NULL, NULL, 0, MEM_RESERVE, PAGE_NOACCESS, NULL, 0), ERROR_INVALID_PARAMETER);
    /* the only NUMA node there is */
    p[1].type = 2; p[1].v = 0;
    OK((a = pVirtualAlloc2(NULL, NULL, 0x10000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE, p, 2)) != NULL);
    if (a) a[5] = 5;
    VirtualFree(a, 0, MEM_RELEASE);
    if (bp_vx) FAILS(pVirtualAlloc2(NULL, NULL, 0x10000, MEM_RESERVE | 0x40000, PAGE_NOACCESS, NULL, 0), ERROR_NOT_SUPPORTED);
    /* another process */
    {
        STARTUPINFOW si = { sizeof(si) };
        PROCESS_INFORMATION pi;
        WCHAR self[MAX_PATH];
        GetModuleFileNameW(NULL, self, MAX_PATH);
        if (CreateProcessW(self, NULL, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &si, &pi)) {
            FN(k32, MapViewOfFile3, PVOID, (HANDLE, HANDLE, PVOID, ULONG64, SIZE_T, ULONG, ULONG, param *, ULONG));
            FN(k32, UnmapViewOfFile2, BOOL, (HANDLE, PVOID, ULONG));
            HANDLE s = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 0x30000, NULL);
            BYTE *mine = MapViewOfFile(s, FILE_MAP_WRITE, 0, 0, 0), got = 0;
            q.align = 0x100000;
            OK((a = pVirtualAlloc2(pi.hProcess, NULL, 0x10000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE, p, 1)) != NULL);
            EQ((ULONG_PTR)a & 0xFFFFF, 0);
            EQ(VirtualQueryEx(pi.hProcess, a, &m, sizeof(m)), sizeof(m));
            EQ(m.State, MEM_COMMIT);
            if (pMapViewOfFile3 && pUnmapViewOfFile2) {
                mine[0x10000] = 42;
                OK((b = pMapViewOfFile3(s, pi.hProcess, NULL, 0x10000, 0, 0, PAGE_READONLY, NULL, 0)) != NULL);
                OK(ReadProcessMemory(pi.hProcess, b, &got, 1, NULL));
                EQ(got, 42);
                OK(pUnmapViewOfFile2(pi.hProcess, b, 0));
                FAILS(pUnmapViewOfFile2(pi.hProcess, b, 0), ERROR_INVALID_ADDRESS);
            }
            UnmapViewOfFile(mine);
            CloseHandle(s);
            TerminateProcess(pi.hProcess, 0);
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        }
    }
}

static void t_map3(void)
{
    FN(k32, MapViewOfFile3, PVOID, (HANDLE, HANDLE, PVOID, ULONG64, SIZE_T, ULONG, ULONG, param *, ULONG));
    FN(k32, UnmapViewOfFileEx, BOOL, (PVOID, ULONG));
    HANDLE s = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 0x40000, NULL);
    HANDLE ro = NULL;
    reqs q = { 0 };
    param p = { 1 };
    MEMORY_BASIC_INFORMATION m;
    BYTE *a, *b;
    if (pMapViewOfFile3) {
        p.p = &q;
        OK((a = pMapViewOfFile3(s, NULL, NULL, 0, 0, 0, PAGE_READWRITE, NULL, 0)) != NULL);
        OK((b = pMapViewOfFile3(s, GetCurrentProcess(), NULL, 0x10000, 0x10000, 0, PAGE_READONLY, NULL, 0)) != NULL);
        if (a && b) {
            a[0x10000] = 77;
            EQ(b[0], 77);
            VirtualQuery(b, &m, sizeof(m)); EQ(m.Protect, PAGE_READONLY); EQ(m.RegionSize, 0x10000);
            VirtualQuery(a, &m, sizeof(m)); EQ(m.Protect, PAGE_READWRITE); EQ(m.RegionSize, 0x40000);
        }
        UnmapViewOfFile(b);
        q.align = 0x200000;
        OK((b = pMapViewOfFile3(s, NULL, NULL, 0x20000, 0, 0, PAGE_READWRITE, &p, 1)) != NULL);
        EQ((ULONG_PTR)b & 0x1FFFFF, 0);
        if (b) { a[0x20001] = 3; EQ(b[1], 3); UnmapViewOfFile(b); }
        q.align = 0; q.lo = (PVOID)0x20000000; q.hi = (PVOID)0x3FFFFFFF;
        OK((b = pMapViewOfFile3(s, NULL, NULL, 0, 0, 0, PAGE_READWRITE, &p, 1)) != NULL);
        OK((ULONG_PTR)b >= 0x20000000 && (ULONG_PTR)b < 0x40000000);
        if (b) UnmapViewOfFile(b);
        FAILS(pMapViewOfFile3(s, NULL, NULL, 0x1000, 0, 0, PAGE_READWRITE, NULL, 0), ERROR_MAPPED_ALIGNMENT);
        FAILS(pMapViewOfFile3(NULL, NULL, NULL, 0, 0, 0, PAGE_READWRITE, NULL, 0), ERROR_INVALID_HANDLE);
        FAILS(pMapViewOfFile3(s, NULL, a, 0, 0, 0, PAGE_READWRITE, NULL, 0), ERROR_INVALID_ADDRESS);
        DuplicateHandle(GetCurrentProcess(), s, GetCurrentProcess(), &ro, FILE_MAP_READ, FALSE, 0);
        FAILS(pMapViewOfFile3(ro, NULL, NULL, 0, 0, 0, PAGE_READWRITE, NULL, 0), ERROR_ACCESS_DENIED);
        CloseHandle(ro);
        UnmapViewOfFile(a);
    }
    if (pUnmapViewOfFileEx) {
        a = MapViewOfFile(s, FILE_MAP_READ, 0, 0, 0);
        OK(pUnmapViewOfFileEx(a, 1));
        FAILS(pUnmapViewOfFileEx(a, 0), ERROR_INVALID_ADDRESS);
        a = MapViewOfFile(s, FILE_MAP_READ, 0, 0, 0);
        OK(pUnmapViewOfFileEx(a, 0));
    }
    CloseHandle(s);
}

static void t_locks(void)
{
    FN(k32, VirtualUnlockEx, BOOL, (HANDLE, PVOID, SIZE_T));
    FN(k32, GetMemoryErrorHandlingCapabilities, BOOL, (PULONG));
    FN(k32, RegisterBadMemoryNotification, PVOID, (PVOID));
    BYTE *a = VirtualAlloc(NULL, 0x4000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    ULONG caps = 99;
    if (pVirtualUnlockEx) {
        OK(VirtualLock(a, 0x4000));
        OK(pVirtualUnlockEx(GetCurrentProcess(), a, 0x4000));
        if (!bp_wine) FAILS(pVirtualUnlockEx(GetCurrentProcess(), a, 0x4000), ERROR_NOT_LOCKED);
    }
    if (pGetMemoryErrorHandlingCapabilities) { OK(pGetMemoryErrorHandlingCapabilities(&caps)); INFO(L"  info    memory error capabilities %u\r\n", caps); }
    if (pRegisterBadMemoryNotification) {
        PVOID h;
        SetLastError(0);
        h = pRegisterBadMemoryNotification((PVOID)Sleep);
        OK(h != NULL);                          /* (Windows 8 and 8.1, with capabilities 0 too) */
    }
    VirtualFree(a, 0, MEM_RELEASE);
}

/* ntdll's form of VirtualAlloc2 (Windows 10): statuses, the address and size it
 * really took come back, the last error stays (mimalloc: CS2, .NET, many games) */
static void t_nt_alloc_ex(void)
{
    typedef NTSTATUS (NTAPI *free_t)(HANDLE, PVOID *, PSIZE_T, ULONG);
    FN(L"ntdll.dll", NtAllocateVirtualMemoryEx, NTSTATUS, (HANDLE, PVOID *, PSIZE_T, ULONG, ULONG, param *, ULONG));
    reqs q = { 0 };
    param p[2] = { { 1 } };
    PVOID a = NULL, b;
    SIZE_T n = 0x1234;
    DWORD st;
    HANDLE me = GetCurrentProcess();
#define ST(call) ((DWORD)(call))
    if (!pNtAllocateVirtualMemoryEx) return;
    if (bp_vx) bp_load(L"kernelvx.dll");         /* (in a program, vxload has loaded it) */
    p[0].p = &q;
    SetLastError(1234);
    EQ(ST(pNtAllocateVirtualMemoryEx(me, &a, &n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE, NULL, 0)), 0);
    EQ(GetLastError(), 1234);
    OK(a != NULL); EQ(n, 0x2000);
    if (a) ((BYTE *)a)[0x1fff] = 1;
    /* in the middle of a reservation: down to the page, up to the page behind */
    b = (BYTE *)a + 0x1010; n = 0x10;
    EQ(ST(pNtAllocateVirtualMemoryEx(me, &b, &n, MEM_COMMIT, PAGE_READWRITE, NULL, 0)), 0);
    OK(b == (BYTE *)a + 0x1000); EQ(n, 0x1000);
    /* taken already */
    b = a; n = 0x1000;
    EQ(ST(pNtAllocateVirtualMemoryEx(me, &b, &n, MEM_RESERVE, PAGE_READWRITE, NULL, 0)), 0xC0000018);
    OK(b == a); EQ(n, 0x1000);
    VirtualFree(a, 0, MEM_RELEASE);
    /* aligned, and below an address */
    q.align = 0x400000; q.hi = (PVOID)(ULONG_PTR)0x3FFFFFFF;
    a = NULL; n = 0x20001;
    EQ(ST(pNtAllocateVirtualMemoryEx(me, &a, &n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE, p, 1)), 0);
    OK(a && !((ULONG_PTR)a & 0x3FFFFF) && (ULONG_PTR)a + n - 1 <= 0x3FFFFFFF); EQ(n, 0x21000);
    if (a) { ((BYTE *)a)[0x20fff] = 1; VirtualFree(a, 0, MEM_RELEASE); }
    /* refused; the caller's variables stay as they were, and so does the last error */
    SetLastError(1234);
    a = NULL; n = 0x1000; q.align = 0x30000;
    EQ(ST(pNtAllocateVirtualMemoryEx(me, &a, &n, MEM_RESERVE, PAGE_NOACCESS, p, 1)), 0xC000000D);
    OK(!a); EQ(n, 0x1000);
    n = 0;                                      /* STATUS_INVALID_PARAMETER, or _4 (Vista to 8.1 name the parameter) */
    st = ST(pNtAllocateVirtualMemoryEx(me, &a, &n, MEM_RESERVE, PAGE_NOACCESS, NULL, 0));
    OK(st == 0xC000000D || (st >= 0xC00000EF && st <= 0xC00000FA));
    n = 0x1000;
    EQ(ST(pNtAllocateVirtualMemoryEx(me, &a, &n, MEM_RESERVE, 0x12345, NULL, 0)), 0xC0000045);
    EQ(ST(pNtAllocateVirtualMemoryEx(NULL, &a, &n, MEM_RESERVE, PAGE_NOACCESS, NULL, 0)), 0xC0000008);
    q.align = 0x20000;                          /* (no process: not this one, as VirtualAlloc2 takes it) */
    EQ(ST(pNtAllocateVirtualMemoryEx(NULL, &a, &n, MEM_RESERVE, PAGE_NOACCESS, p, 1)), 0xC0000008);
    OK(!a);
    EQ(ST(pNtAllocateVirtualMemoryEx(me, NULL, &n, MEM_RESERVE, PAGE_NOACCESS, NULL, 0)), 0xC0000005);
    EQ(ST(pNtAllocateVirtualMemoryEx(me, &a, NULL, MEM_RESERVE, PAGE_NOACCESS, NULL, 0)), 0xC0000005);
    EQ(GetLastError(), 1234);
#undef ST
}

/* PAGE_TARGETS_INVALID, as V8 asks for it (Node.js 22); a Windows without Control Flow Guard refuses the bit */
static void t_targets(void)
{
    FN(k32, VirtualAlloc, LPVOID, (LPVOID, SIZE_T, DWORD, DWORD));
    FN(k32, VirtualAllocEx, LPVOID, (HANDLE, LPVOID, SIZE_T, DWORD, DWORD));
    FN(k32, VirtualProtect, BOOL, (LPVOID, SIZE_T, DWORD, PDWORD));
    FN(k32, VirtualProtectEx, BOOL, (HANDLE, LPVOID, SIZE_T, DWORD, PDWORD));
    MEMORY_BASIC_INFORMATION m;
    HANDLE me = GetCurrentProcess();
    DWORD old = 0;
    BYTE *a, *b;
    if (!pVirtualAlloc || !pVirtualAllocEx || !pVirtualProtect || !pVirtualProtectEx) return;
    if (!bp_vx && (bp_wine || bp_os() < 603)) { INFO(L"  the guard's bit: not in this Windows\r\n"); return; }
    if (bp_vx && bp_wine && bp_get(k32, "VirtualAlloc") == GetProcAddress(GetModuleHandleW(k32), "VirtualAlloc")) return;
    a = pVirtualAlloc(NULL, 0x10000, MEM_RESERVE, PAGE_NOACCESS);
    OK(a != NULL);
    if (!a) return;
    OK(pVirtualAlloc(a, 0x2000, MEM_COMMIT, PAGE_EXECUTE_READWRITE | 0x40000000) == a);
    OK(VirtualQuery(a, &m, sizeof(m)) && m.State == MEM_COMMIT); EQ(m.Protect & 0xFF, PAGE_EXECUTE_READWRITE);
    a[0] = 0xC3;
    ((void (*)(void))a)();
    OK(pVirtualProtect(a, 0x1000, PAGE_EXECUTE_READ | 0x40000000, &old)); EQ(old & 0xFF, PAGE_EXECUTE_READWRITE);
    OK(VirtualQuery(a, &m, sizeof(m))); EQ(m.Protect & 0xFF, PAGE_EXECUTE_READ);
    OK(pVirtualProtectEx(me, a, 0x1000, PAGE_EXECUTE_READWRITE | 0x40000000, &old)); EQ(old & 0xFF, PAGE_EXECUTE_READ);
    OK((b = pVirtualAllocEx(me, NULL, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READ | 0x40000000)) != NULL);
    if (b) VirtualFree(b, 0, MEM_RELEASE);
    /* what is wrong besides stays wrong */
    FAILS(pVirtualAlloc(NULL, 0x1000, MEM_RESERVE | MEM_COMMIT, 0x12345 | 0x40000000), ERROR_INVALID_PARAMETER);
    FAILS(pVirtualAlloc(NULL, 0x1000, MEM_RESERVE | MEM_COMMIT, 0x12345), ERROR_INVALID_PARAMETER);
    FAILS(pVirtualProtect(a, 0x1000, 0x12345 | 0x40000000, &old), ERROR_INVALID_PARAMETER);
    FAILS(pVirtualProtect(a + 0x8000, 0x1000, PAGE_EXECUTE_READ | 0x40000000, &old), ERROR_INVALID_ADDRESS);
    VirtualFree(a, 0, MEM_RELEASE);
}

void t_memory(void)
{
    t_targets();
    t_nt_alloc_ex();
    t_hints();
    t_alloc2();
    t_map3();
    t_locks();
}
