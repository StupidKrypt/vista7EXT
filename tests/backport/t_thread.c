/* threads: names, CPU sets */
#include "bp.h"

static HANDLE go;
static DWORD WINAPI waits(LPVOID unused) { WaitForSingleObject(go, INFINITE); return 0; }
static DWORD WINAPI ends(LPVOID unused) { return 0; }

static void t_names(void)
{
    FN(k32, SetThreadDescription, HRESULT, (HANDLE, PCWSTR));
    FN(k32, GetThreadDescription, HRESULT, (HANDLE, PWSTR *));
    static HANDLE t[300];
    static WCHAR big[1000];
    PWSTR d = NULL;
    DWORD tid;
    HANDLE limited;
    int i, bad = 0;
    WCHAR w[32];
    if (!pSetThreadDescription || !pGetThreadDescription) return;
    EQ(pGetThreadDescription(GetCurrentThread(), &d), S_OK);
    OK(d && !*d);
    LocalFree(d);
    EQ(pSetThreadDescription(GetCurrentThread(), L"main one"), S_OK);
    EQ(pGetThreadDescription(GetCurrentThread(), &d), S_OK);
    OK(d && !vx_wcscmp(d, L"main one"));
    LocalFree(d);
    EQ(pSetThreadDescription(GetCurrentThread(), NULL), S_OK);
    EQ(pGetThreadDescription(GetCurrentThread(), &d), S_OK);
    OK(d && !*d);
    LocalFree(d);
    EQ(pSetThreadDescription((HANDLE)0xbeef0, L"x"), (HRESULT)0xD0000008);
    d = (PWSTR)1;
    EQ(pGetThreadDescription((HANDLE)0xbeef0, &d), (HRESULT)0xD0000008);
    OK(!d);
    for (i = 0; i < 999; i++) big[i] = 'a' + i % 26;
    EQ(pSetThreadDescription(GetCurrentThread(), big), S_OK);
    EQ(pGetThreadDescription(GetCurrentThread(), &d), S_OK);
    OK(d && !vx_wcscmp(d, big));
    LocalFree(d);
    /* more threads than any fixed table */
    go = CreateEventW(NULL, TRUE, FALSE, NULL);
    for (i = 0; i < 300; i++) {
        t[i] = CreateThread(NULL, 0x10000, waits, NULL, 0x10000 /* STACK_SIZE_PARAM_IS_A_RESERVATION */, &tid);
        wsprintfW(w, L"worker %d", i);
        if (!t[i] || pSetThreadDescription(t[i], w)) bad++;
    }
    for (i = 0; i < 300; i++) {
        wsprintfW(w, L"worker %d", i);
        if (pGetThreadDescription(t[i], &d) || vx_wcscmp(d, w)) bad++;
        LocalFree(d);
    }
    EQ(bad, 0);
    /* a handle that may only set little (what Windows 10 asks for) */
    OK(DuplicateHandle(GetCurrentProcess(), t[0], GetCurrentProcess(), &limited, 0x0400 /* THREAD_SET_LIMITED_INFORMATION */, FALSE, 0));
    EQ(pSetThreadDescription(limited, L"limited"), S_OK);
    EQ(pGetThreadDescription(t[0], &d), S_OK);
    OK(d && !vx_wcscmp(d, L"limited"));
    LocalFree(d);
    CloseHandle(limited);
    SetEvent(go);
    for (i = 0; i < 300; i++) { WaitForSingleObject(t[i], 5000); CloseHandle(t[i]); }
    /* a new thread never has an ended one's name, though it gets its id */
    for (i = bad = 0; i < 400; i++) {
        HANDLE n = CreateThread(NULL, 0, ends, NULL, CREATE_SUSPENDED, &tid);
        if (pGetThreadDescription(n, &d) || *d) bad++;
        LocalFree(d);
        pSetThreadDescription(n, L"short life");
        ResumeThread(n);
        WaitForSingleObject(n, 5000);
        CloseHandle(n);
    }
    EQ(bad, 0);
    CloseHandle(go);
}

typedef struct { DWORD size, type, id; WORD group; BYTE lp, core, llc, numa, eff, flags; DWORD res; DWORD64 tag; } cpuset;

static void t_sets(void)
{
    FN(k32, GetSystemCpuSetInformation, BOOL, (cpuset *, ULONG, PULONG, HANDLE, ULONG));
    FN(k32, SetThreadSelectedCpuSets, BOOL, (HANDLE, const ULONG *, ULONG));
    FN(k32, GetThreadSelectedCpuSets, BOOL, (HANDLE, PULONG, ULONG, PULONG));
    FN(k32, SetProcessDefaultCpuSets, BOOL, (HANDLE, const ULONG *, ULONG));
    FN(k32, GetProcessDefaultCpuSets, BOOL, (HANDLE, PULONG, ULONG, PULONG));
    FN(k32, SetThreadSelectedCpuSetMasks, BOOL, (HANDLE, PGROUP_AFFINITY, USHORT));
    FN(k32, GetThreadSelectedCpuSetMasks, BOOL, (HANDLE, PGROUP_AFFINITY, USHORT, PUSHORT));
    static cpuset s[64];
    ULONG need = 77, i, n, ids[64], req;
    SYSTEM_INFO si;
    DWORD_PTR mine, all, m;
    GROUP_AFFINITY ga;
    USHORT r16 = 9;
    GetSystemInfo(&si);
    if (!pGetSystemCpuSetInformation) return;
    FAILS(pGetSystemCpuSetInformation(NULL, 0, &need, GetCurrentProcess(), 0), ERROR_INSUFFICIENT_BUFFER);
    EQ(need, si.dwNumberOfProcessors * 32);
    n = need / 32;
    need = 5;
    FAILS(pGetSystemCpuSetInformation(NULL, 0, &need, (HANDLE)0xdeadbee0, 0), ERROR_INVALID_HANDLE);
    EQ(need, 0);
    FAILS(pGetSystemCpuSetInformation(NULL, 32, &need, GetCurrentProcess(), 0), ERROR_NOACCESS);
    OK(pGetSystemCpuSetInformation(s, sizeof(s), &need, GetCurrentProcess(), 0));
    OK(pGetSystemCpuSetInformation(s, sizeof(s), &need, NULL, 0));
    for (i = 0; i < n; i++) {
        EQ(s[i].size, 32); EQ(s[i].type, 0); EQ(s[i].id, 0x100 + i); EQ(s[i].lp, i); EQ(s[i].group, 0);
        if (bp_vx) { OK(s[i].core <= i); OK(s[i].llc <= s[i].core); OK(s[i].numa <= s[i].llc); }
    }
    INFO(L"  info    %u processors, last: core %u, cache %u, node %u\r\n", n, s[n - 1].core, s[n - 1].llc, s[n - 1].numa);
    if (!pSetThreadSelectedCpuSets || !pGetThreadSelectedCpuSets) return;
    OK(pGetThreadSelectedCpuSets(GetCurrentThread(), NULL, 0, &req)); EQ(req, 0);
    GetProcessAffinityMask(GetCurrentProcess(), &mine, &all);
    ids[0] = s[n - 1].id;
    OK(pSetThreadSelectedCpuSets(GetCurrentThread(), ids, 1));
    ids[0] = 0;
    FAILS(pGetThreadSelectedCpuSets(GetCurrentThread(), NULL, 0, &req), ERROR_INSUFFICIENT_BUFFER); EQ(req, 1);
    OK(pGetThreadSelectedCpuSets(GetCurrentThread(), ids, 64, &req)); EQ(req, 1); EQ(ids[0], s[n - 1].id);
    for (i = 0; i < 50; i++) { Sleep(0); if (GetCurrentProcessorNumber() != n - 1) break; }
    EQ(i, 50);
    if (pGetThreadSelectedCpuSetMasks) {
        OK(pGetThreadSelectedCpuSetMasks(GetCurrentThread(), &ga, 1, &r16));
        EQ(r16, 1); EQ(ga.Mask, (KAFFINITY)1 << (n - 1)); EQ(ga.Group, 0);
    }
    OK(pSetThreadSelectedCpuSets(GetCurrentThread(), NULL, 0));
    OK(pGetThreadSelectedCpuSets(GetCurrentThread(), NULL, 0, &req)); EQ(req, 0);
    m = SetThreadAffinityMask(GetCurrentThread(), mine);
    EQ(m, mine);                                /* the affinity it had is back */
    ids[0] = 0x100 + 70;
    FAILS(pSetThreadSelectedCpuSets(GetCurrentThread(), ids, 1), ERROR_INVALID_PARAMETER);
    ids[0] = 3;
    FAILS(pSetThreadSelectedCpuSets(GetCurrentThread(), ids, 1), ERROR_INVALID_PARAMETER);
    ids[0] = 0x100;
    FAILS(pSetThreadSelectedCpuSets((HANDLE)0xbeef0, ids, 1), ERROR_INVALID_HANDLE);
    /* an affinity of the program's own stays */
    if (n > 1) {
        SetThreadAffinityMask(GetCurrentThread(), 1);
        ids[0] = 0x101;
        OK(pSetThreadSelectedCpuSets(GetCurrentThread(), ids, 1));
        EQ(SetThreadAffinityMask(GetCurrentThread(), mine), 1);
        OK(pSetThreadSelectedCpuSets(GetCurrentThread(), NULL, 0));
        EQ(SetThreadAffinityMask(GetCurrentThread(), mine), mine);
    }
    if (pSetProcessDefaultCpuSets && pGetProcessDefaultCpuSets) {
        ids[0] = 0x100;
        OK(pSetProcessDefaultCpuSets(GetCurrentProcess(), ids, 1));
        ids[0] = 0;
        OK(pGetProcessDefaultCpuSets(GetCurrentProcess(), ids, 1, &req)); EQ(req, 1); EQ(ids[0], 0x100);
        OK(pSetProcessDefaultCpuSets(GetCurrentProcess(), NULL, 0));
        OK(pGetProcessDefaultCpuSets(GetCurrentProcess(), ids, 1, &req)); EQ(req, 0);
        FAILS(pGetProcessDefaultCpuSets((HANDLE)0xbeef0, ids, 1, &req), ERROR_INVALID_HANDLE);
    }
}

void t_thread(void)
{
    t_names();
    t_sets();
}
