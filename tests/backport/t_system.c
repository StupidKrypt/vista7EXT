/* clocks, processors, information classes */
#include "bp.h"

static void clock_check(void (WINAPI *precise)(PULONGLONG), void (WINAPI *coarse)(PULONGLONG), const char *name)
{
    ULONGLONG a, b, c, last = 0;
    int i, back = 0, far_off = 0, changed = 0;
    for (i = 0; i < 20000; i++) {
        coarse(&c);
        precise(&a);
        coarse(&b);
        if (a < last) back++;
        if (a != last) changed++;
        /* (within a tick of the coarse one, and a little for being interrupted) */
        if (a + 20000 < c || a > b + 160000) far_off++;
        last = a;
    }
    bp_check(!back, name, __LINE__, back);
    bp_check(!far_off, name, __LINE__, far_off);
    bp_check(changed > 1000, name, __LINE__, changed);
}

static void WINAPI unbiased(PULONGLONG t)
{
    BOOL (WINAPI *q)(PULONGLONG) = (void *)GetProcAddress(GetModuleHandleW(k32), "QueryUnbiasedInterruptTime");
    if (q) q(t); else *t = vx_interrupt_time();
}

static void t_clocks(void)
{
    FN(k32, QueryInterruptTime, void, (PULONGLONG));
    FN(k32, QueryInterruptTimePrecise, void, (PULONGLONG));
    FN(k32, QueryUnbiasedInterruptTimePrecise, void, (PULONGLONG));
    if (pQueryInterruptTimePrecise) clock_check(pQueryInterruptTimePrecise, pQueryInterruptTime, "QueryInterruptTimePrecise");
    if (pQueryUnbiasedInterruptTimePrecise) clock_check(pQueryUnbiasedInterruptTimePrecise, unbiased, "QueryUnbiasedInterruptTimePrecise");
}

static void t_processors(void)
{
    FN(k32, GetLogicalProcessorInformationEx, BOOL, (int, PVOID, PDWORD));
    static BYTE raw[65536];
    DWORD len, i, rel, sum;
    ULONG_PTR all = 0, core = 0;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    if (!pGetLogicalProcessorInformationEx) return;
    for (rel = 0; rel <= 4; rel++) {
        len = 0;
        FAILS(pGetLogicalProcessorInformationEx(rel, NULL, &len), ERROR_INSUFFICIENT_BUFFER);
        sum = len;
        len = sizeof(raw);
        OK(pGetLogicalProcessorInformationEx(rel, raw, &len));
        EQ(len, sum);
        for (i = 0; i < len; i += ((DWORD *)(raw + i))[1]) {
            SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *e = (void *)(raw + i);
            if (!e->Size) break;
            EQ(e->Relationship, rel);
            if (rel == RelationProcessorCore) { EQ(e->Processor.GroupCount, 1); EQ(core & e->Processor.GroupMask[0].Mask, 0); core |= e->Processor.GroupMask[0].Mask; }
            if (rel == RelationGroup) { EQ(e->Group.ActiveGroupCount, 1); all = e->Group.GroupInfo[0].ActiveProcessorMask; EQ(e->Group.GroupInfo[0].ActiveProcessorCount, si.dwNumberOfProcessors); }
        }
        EQ(i, len);
    }
    EQ(core, all);
    len = sizeof(raw);
    if (!bp_wine && bp_os() != 601) FAILS(pGetLogicalProcessorInformationEx(77, raw, &len), ERROR_GEN_FAILURE);
    FAILS(pGetLogicalProcessorInformationEx(0, raw, NULL), ERROR_INVALID_PARAMETER);
}

static void t_classes(void)
{
    FN(k32, SetThreadInformation, BOOL, (HANDLE, int, PVOID, DWORD));
    FN(k32, GetThreadInformation, BOOL, (HANDLE, int, PVOID, DWORD));
    FN(k32, SetProcessInformation, BOOL, (HANDLE, int, PVOID, DWORD));
    FN(k32, GetProcessInformation, BOOL, (HANDLE, int, PVOID, DWORD));
    ULONG v = 2, p[3] = { 1, 1, 1 };
    if (pSetThreadInformation && pGetThreadInformation && !bp_wine) {      /* (Wine knows no memory priorities) */
        OK(pSetThreadInformation(GetCurrentThread(), 0, &v, 4));
        v = 0;
        OK(pGetThreadInformation(GetCurrentThread(), 0, &v, 4)); EQ(v, 2);
        v = 5; OK(pSetThreadInformation(GetCurrentThread(), 0, &v, 4));
        v = 9; FAILS(pSetThreadInformation(GetCurrentThread(), 0, &v, 4), ERROR_INVALID_PARAMETER);
        v = 1; FAILS(pSetThreadInformation((HANDLE)0xbeef0, 0, &v, 4), ERROR_INVALID_HANDLE);
        if (!bp_wine) FAILS(pSetThreadInformation(GetCurrentThread(), 0, &v, 2), ERROR_BAD_LENGTH);
    }
    if (pSetProcessInformation && pGetProcessInformation && !bp_wine) {
        v = 3; OK(pSetProcessInformation(GetCurrentProcess(), 0, &v, 4));
        v = 0; OK(pGetProcessInformation(GetCurrentProcess(), 0, &v, 4)); EQ(v, 3);
        v = 5; OK(pSetProcessInformation(GetCurrentProcess(), 0, &v, 4));
        if (bp_vx) OK(pSetProcessInformation(GetCurrentProcess(), 4, p, sizeof(p)));
    }
}

void t_system(void)
{
    t_clocks();
    t_processors();
    t_classes();
}
