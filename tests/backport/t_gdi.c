/* gdi32's D3DKMT functions: every one that newer Windows has can be called (one
 * argument, on x86 the stack must be as before), and says what it cannot do */
#include "bp.h"
#define g32 L"gdi32.dll"
typedef struct { UINT h; LUID luid; ULONG sources; BOOL precise; } info;
typedef struct { ULONG n; info *p; } enum2;
typedef struct { ULONGLONG filter; ULONG n; info *p; } enum3;
typedef struct { LUID luid; UINT h; } byluid;

void t_gdi(void)
{
    static const char *const names[] = {
        "AcquireKeyedMutex2", "CreateKeyedMutex2", "OpenKeyedMutex2", "OpenKeyedMutexFromNtHandle", "OpenResourceFromNtHandle", "QueryResourceInfoFromNtHandle",
        "OpenSyncObjectFromNtHandle", "OpenSyncObjectFromNtHandle2", "OpenSyncObjectNtHandleFromName", "QueryVideoMemoryInfo", "MakeResident", "Evict", "CreatePagingQueue",
        "CreateHwQueue", "SubmitCommand", "Lock2", "Unlock2", "CreateContextVirtual", "MapGpuVirtualAddress", "GetDWMVerticalBlankEvent",
        "WaitForSynchronizationObjectFromCpu", "SignalSynchronizationObjectFromCpu", "SubmitPresentBltToHwQueue", "CreateNativeFence", "DestroyAllocation2",
        "SetProcessSchedulingPriorityBand", "TrimProcessCommitment", "SetStablePowerState", "WaitForVerticalBlankEvent2", "SetVidPnSourceOwner1" };
    FN(g32, D3DKMTEnumAdapters2, LONG, (enum2 *));
    FN(g32, D3DKMTEnumAdapters3, LONG, (enum3 *));
    FN(g32, D3DKMTOpenAdapterFromLuid, LONG, (byluid *));
    FN(g32, D3DKMTShareObjects, LONG, (UINT, UINT *, void *, DWORD, HANDLE *));
    static info a[16];
    enum2 e2 = { 0 };
    enum3 e3 = { 0 };
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(*names); i++) {
        char full[80] = "D3DKMT";
        LONG (WINAPI *volatile f)(void *);
        LONG r;
        vx_strcpyn(full + 6, names[i], 70);
        f = (LONG (WINAPI *)(void *))(void *)bp_get(g32, full);
        if (!f || !bp_vx) continue;
#ifndef _WIN64
        {
            DWORD before, after;
            __asm__ volatile("movl %%esp, %0" : "=r"(before));
            r = f(NULL);
            __asm__ volatile("movl %%esp, %0" : "=r"(after));
            EQ(before, after);
        }
#else
        r = f(NULL);
#endif
        bp_check(r < 0, names[i], __LINE__, r);
    }
    if (pD3DKMTEnumAdapters2 && bp_vx) {
        EQ(pD3DKMTEnumAdapters2(&e2), 0);
        e2.p = a;
        i = e2.n;
        EQ(pD3DKMTEnumAdapters2(&e2), 0); EQ(e2.n, i);
        INFO(L"  info    %u graphics cards\r\n", e2.n);
        if (pD3DKMTEnumAdapters3) { EQ(pD3DKMTEnumAdapters3(&e3), 0); EQ(e3.n, i); }
        if (i && pD3DKMTOpenAdapterFromLuid) {
            byluid l = { a[0].luid };
            EQ(pD3DKMTOpenAdapterFromLuid(&l), 0); OK(l.h);
            l.luid.LowPart ^= 0x77777;
            OK(pD3DKMTOpenAdapterFromLuid(&l) < 0);
        }
    }
    if (pD3DKMTShareObjects && bp_vx) { HANDLE h = (HANDLE)5; OK(pD3DKMTShareObjects(0, NULL, NULL, 0, &h) < 0); }
}
