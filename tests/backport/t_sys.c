/* ntdll: system calls of Windows 7 to 11 (src/ntvx/ntsys.c, ntrtl.c). What is
 * expected was measured on Windows 7, 8 and 8.1 (bptest own) where they have
 * the function; Windows 10's own ones follow the older call they extend. */
#include "bp.h"
#define nt L"ntdll.dll"
#define ST(call) ((DWORD)(call))
#define U(name) UNICODE_STRING name

typedef struct { PVOID va; SIZE_T n; } range_t;
typedef struct { DWORD64 type; DWORD64 v; } ext_t;
static HANDLE self(void) { return GetCurrentProcess(); }

/* ---- files: Windows 10's ways to delete, rename and link (64, 65, 72), which older ones refuse with
 * STATUS_INVALID_INFO_CLASS (measured on Vista and 7). Bun asks ntdll itself, and takes the older way only after
 * STATUS_INVALID_PARAMETER: no folder with something in it could be removed (opencode, 2026-12-25) ---- */
typedef NTSTATUS (WINAPI *sif_t)(HANDLE, void *, void *, ULONG, int);
static void put(const WCHAR *f, const char *text)
{
    DWORD n;
    HANDLE h = CreateFileW(f, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(h, text, lstrlenA(text), &n, NULL);
    CloseHandle(h);
}
static HANDLE del(const WCHAR *f)
{
    return CreateFileW(f, DELETE | SYNCHRONIZE | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, 7, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
}
static BOOL there(const WCHAR *f) { return GetFileAttributesW(f) != INVALID_FILE_ATTRIBUTES; }
static NTSTATUS to_name(sif_t set, const WCHAR *from, const WCHAR *to, ULONG flags, int cls)
{
    struct { ULONG flags; HANDLE root; ULONG len; WCHAR name[MAX_PATH + 8]; } r;
    ULONG_PTR io[2];
    HANDLE h = del(from);
    NTSTATUS st;
    vx_memset(&r, 0, sizeof(r));
    r.flags = flags;
    lstrcpyW(r.name, L"\\??\\"); lstrcatW(r.name, to);
    r.len = lstrlenW(r.name) * 2;
    st = set(h, io, &r, sizeof(r), cls);
    EQ(r.flags, flags);                                                 /* the caller's stays as it is */
    CloseHandle(h);
    return st;
}
/* A thread whose object attributes carry an empty name, as programs made with Zig start theirs (opencode's
 * clipboard, 2026-12-25): Windows 7 takes it, Vista says STATUS_OBJECT_NAME_INVALID. A real name stays refused. */
static DWORD WINAPI thr_seven(void *p) { return *(DWORD *)p; }
static void t_thread_name(void)
{
    FN(nt, NtCreateThreadEx, LONG, (HANDLE *, ACCESS_MASK, void *, HANDLE, void *, void *, ULONG, SIZE_T, SIZE_T, SIZE_T, void *));
    struct { USHORT len, max; WCHAR *buf; } us = { 0, 0, NULL };
    struct { ULONG len; HANDLE root; void *name; ULONG attr; void *sd, *qos; } oa = { sizeof(oa), NULL, &us, 0x40, NULL, NULL };
    DWORD seven = 7, ec = 0;
    HANDLE h = NULL;
    LONG st;
    if (!pNtCreateThreadEx) return;
    st = pNtCreateThreadEx(&h, 0x2000000, &oa, GetCurrentProcess(), (void *)thr_seven, &seven, 0, 0, 0, 0, NULL);
    if (!bp_vx && st == (LONG)0xC0000033) { bp_absent++; return; }
    EQ((ULONG)st, 0);
    if (st) return;
    EQ(WaitForSingleObject(h, 5000), WAIT_OBJECT_0);
    OK(GetExitCodeThread(h, &ec));
    EQ(ec, 7);
    CloseHandle(h);
    EQ(oa.name == (void *)&us, 1);                                      /* the caller's own data is left alone */
}

static void t_setinfo(void)
{
    FN(nt, NtSetInformationFile, NTSTATUS, (HANDLE, void *, void *, ULONG, int));
    WCHAR a[MAX_PATH], b[MAX_PATH];
    ULONG_PTR io[2];
    ULONG f = 0x13;                                                     /* delete, POSIX, also if read-only */
    HANDLE h;
    if (!bp_vx && !bp_wine) { INFO(L"  info  this Windows' own does not know them\r\n"); return; }
    lstrcpyW(a, bp_tmp); lstrcatW(a, L"si-a"); lstrcpyW(b, bp_tmp); lstrcatW(b, L"si-b");
    put(a, "1"); h = del(a);
    EQ(ST(pNtSetInformationFile(h, io, &f, 4, 64)), 0); CloseHandle(h); OK(!there(a));
    CreateDirectoryW(a, NULL); h = del(a);
    EQ(ST(pNtSetInformationFile(h, io, &f, 4, 64)), 0); CloseHandle(h); OK(!there(a));
    CreateDirectoryW(a, NULL); lstrcpyW(b, a); lstrcatW(b, L"\\x"); put(b, "1"); h = del(a);   /* not empty: refused */
    EQ(ST(pNtSetInformationFile(h, io, &f, 4, 64)), 0xC0000101); CloseHandle(h); OK(there(b));
    DeleteFileW(b); RemoveDirectoryW(a);
    lstrcpyW(b, bp_tmp); lstrcatW(b, L"si-b");
    put(a, "1"); SetFileAttributesW(a, FILE_ATTRIBUTE_READONLY); h = del(a);
    f = 3; EQ(ST(pNtSetInformationFile(h, io, &f, 4, 64)), 0xC0000121);   /* read-only, and not asked to overlook that */
    f = 0x13; EQ(ST(pNtSetInformationFile(h, io, &f, 4, 64)), 0); CloseHandle(h); OK(!there(a));
    put(a, "1"); h = del(a);
    f = 1; EQ(ST(pNtSetInformationFile(h, io, &f, 4, 64)), 0);
    f = 0; EQ(ST(pNtSetInformationFile(h, io, &f, 4, 64)), 0); CloseHandle(h); OK(there(a));    /* taken back */
    h = del(a); if (!bp_wine) EQ(ST(pNtSetInformationFile(h, io, &f, 2, 64)), 0xC0000004); CloseHandle(h);      /* (Wine refuses it with another number) */
    EQ(to_name(pNtSetInformationFile, a, b, 0, 65), 0); OK(!there(a) && there(b));
    put(a, "22");
    EQ(ST(to_name(pNtSetInformationFile, a, b, 0, 65)), 0xC0000035); OK(there(a));              /* there is one already */
    EQ(to_name(pNtSetInformationFile, a, b, 3, 65), 0); OK(!there(a) && there(b));              /* replace it */
    EQ(to_name(pNtSetInformationFile, b, a, 0, 72), 0); OK(there(a) && there(b));
    EQ(ST(to_name(pNtSetInformationFile, b, a, 0, 72)), 0xC0000035);
    EQ(to_name(pNtSetInformationFile, b, a, 1, 72), 0);
    if (bp_vx && !bp_wine) { h = del(a); f = 1; f = ST(pNtSetInformationFile(h, io, &f, 4, 999)); OK(f == 0xC0000003 || f == 0xC0000002); CloseHandle(h); }
    DeleteFileW(a); DeleteFileW(b);
}

/* ---- memory ---- */
static void t_sections(void)
{
    FN(nt, NtCreateSectionEx, NTSTATUS, (PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PLARGE_INTEGER, ULONG, ULONG, HANDLE, ext_t *, ULONG));
    FN(nt, NtMapViewOfSectionEx, NTSTATUS, (HANDLE, HANDLE, PVOID *, PLARGE_INTEGER, PSIZE_T, ULONG, ULONG, ext_t *, ULONG));
    FN(nt, NtUnmapViewOfSectionEx, NTSTATUS, (HANDLE, PVOID, ULONG));
    FN(nt, NtSetInformationVirtualMemory, NTSTATUS, (HANDLE, int, ULONG_PTR, range_t *, PVOID, ULONG));
    FN(nt, NtReadVirtualMemoryEx, NTSTATUS, (HANDLE, const void *, PVOID, SIZE_T, PSIZE_T, ULONG));
    LARGE_INTEGER size, off;
    HANDLE s = NULL;
    PVOID a = NULL, b;
    SIZE_T n = 0;
    range_t r;
    ULONG flags = 0;
    struct { PVOID lo, hi; SIZE_T align; } req = { 0 };
    ext_t e = { 1, (ULONG_PTR)&req };
    BYTE buf[16];
    size.QuadPart = 0x30000;
    if (pNtCreateSectionEx) {
        EQ(pNtCreateSectionEx(&s, SECTION_ALL_ACCESS, NULL, &size, PAGE_READWRITE, SEC_COMMIT, NULL, NULL, 0), 0);
        CloseHandle(s); s = NULL;
        EQ(ST(pNtCreateSectionEx(&s, SECTION_ALL_ACCESS, NULL, &size, 0x999, SEC_COMMIT, NULL, NULL, 0)), 0xC0000045);
    }
    s = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 0x30000, NULL);
    if (pNtMapViewOfSectionEx) {
        off.QuadPart = 0x10000;
        EQ(pNtMapViewOfSectionEx(s, self(), &a, &off, &n, 0, PAGE_READWRITE, NULL, 0), 0);
        OK(a != NULL); EQ(n, 0x20000);
        if (a) { *(DWORD *)a = 77; EQ(*(DWORD *)a, 77); EQ(NtUnmapViewOfSection(self(), a), 0); }
        a = NULL; n = 0; req.align = 0x100000;
        EQ(pNtMapViewOfSectionEx(s, self(), &a, NULL, &n, 0, PAGE_READWRITE, &e, 1), 0);
        OK(a && !((ULONG_PTR)a & 0xFFFFF)); EQ(n, 0x30000);
        if (a) UnmapViewOfFile(a);
        a = NULL; n = 0;
        SetLastError(4321);
        EQ(ST(pNtMapViewOfSectionEx((HANDLE)(ULONG_PTR)0x7FFC, self(), &a, NULL, &n, 0, PAGE_READWRITE, NULL, 0)), 0xC0000008);
        EQ(ST(pNtMapViewOfSectionEx(s, self(), &a, NULL, &n, 0, 0x999, NULL, 0)), 0xC0000045);
        EQ(GetLastError(), 4321);
        e.type = 9;
        EQ(ST(pNtMapViewOfSectionEx(s, self(), &a, NULL, &n, 0, PAGE_READWRITE, &e, 1)), 0xC000000D);
    }
    if (pNtUnmapViewOfSectionEx) {
        a = MapViewOfFile(s, FILE_MAP_WRITE, 0, 0, 0);
        EQ(pNtUnmapViewOfSectionEx(self(), a, 0), 0);
        EQ(ST(pNtUnmapViewOfSectionEx(self(), a, 0)), 0xC0000019);
        a = MapViewOfFile(s, FILE_MAP_WRITE, 0, 0, 0);
        if (!bp_wine) EQ(ST(pNtUnmapViewOfSectionEx(self(), a, 0x80)), 0xC00000F1);
        EQ(pNtUnmapViewOfSectionEx(self(), a, 1), 0);
    }
    if (pNtSetInformationVirtualMemory) {
        a = MapViewOfFile(s, FILE_MAP_WRITE, 0, 0, 0);
        r.va = a; r.n = 0x30000;
        EQ(pNtSetInformationVirtualMemory(self(), 0, 1, &r, &flags, sizeof(flags)), 0);
        EQ(ST(pNtSetInformationVirtualMemory(self(), 0, 0, &r, &flags, sizeof(flags))), 0xC00000F1);
        EQ(ST(pNtSetInformationVirtualMemory(self(), 0, 1, &r, &flags, 2)), 0xC00000F4);
        EQ(ST(pNtSetInformationVirtualMemory(self(), 77, 1, &r, &flags, sizeof(flags))), 0xC00000F0);
        flags = 5;
        if (!bp_wine) EQ(ST(pNtSetInformationVirtualMemory(self(), 0, 1, &r, &flags, sizeof(flags))), 0xC00000F3);
        flags = 0; r.n = 0;
        EQ(ST(pNtSetInformationVirtualMemory(self(), 0, 1, &r, &flags, sizeof(flags))), 0xC00000F2);
        r.n = 0x1000;
        if (!bp_wine) EQ(ST(pNtSetInformationVirtualMemory((HANDLE)(ULONG_PTR)0x7FFC, 0, 1, &r, &flags, sizeof(flags))), 0xC0000008);
        UnmapViewOfFile(a);
    }
    if (pNtReadVirtualMemoryEx) {
        n = 0;
        EQ(pNtReadVirtualMemoryEx(self(), "0123456789abcdef", buf, 16, &n, 0), 0); EQ(n, 16); EQ(buf[15], 'f');
        EQ(ST(pNtReadVirtualMemoryEx(self(), "0", buf, 1, &n, 0x80)), 0xC000000D);
    }
    CloseHandle(s);
}

/* ---- timers and thread calls ---- */
static LONG g_apc, g_a1, g_a2, g_a3;
static void NTAPI apc3(ULONG_PTR a, ULONG_PTR b, ULONG_PTR c) { g_apc++; g_a1 = (LONG)a; g_a2 = (LONG)b; g_a3 = (LONG)c; }
static void NTAPI apc1(ULONG_PTR a) { g_apc++; g_a1 = (LONG)a; }
static void NTAPI timer_apc(PVOID ctx, ULONG lo, LONG hi) { g_apc++; g_a1 = (LONG)(ULONG_PTR)ctx; }

typedef struct { LARGE_INTEGER due; PVOID apc, ctx, wake; ULONG period, tolerable; PBOOLEAN prev; } coalesce_t;
static void t_timers(void)
{
    FN(nt, NtSetTimerEx, NTSTATUS, (HANDLE, int, PVOID, ULONG));
    HANDLE t = CreateWaitableTimerW(NULL, FALSE, NULL), ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    coalesce_t c;
    BOOLEAN prev = 9;
    if (pNtSetTimerEx) {
        vx_memset(&c, 0, sizeof(c));
        c.due.QuadPart = -200000; c.prev = &prev;
        EQ(pNtSetTimerEx(t, 0, &c, sizeof(c)), 0); EQ(prev, 0);
        EQ(WaitForSingleObject(t, 2000), 0);
        c.apc = (PVOID)timer_apc; c.ctx = (PVOID)5; g_apc = 0;
        EQ(pNtSetTimerEx(t, 0, &c, sizeof(c)), 0);
        EQ(SleepEx(2000, TRUE), WAIT_IO_COMPLETION); EQ(g_apc, 1); EQ(g_a1, 5);
        EQ(WaitForSingleObject(t, 0), 0);
        c.apc = NULL; c.period = 30;
        EQ(pNtSetTimerEx(t, 0, &c, sizeof(c)), 0);
        EQ(WaitForSingleObject(t, 2000), 0); EQ(WaitForSingleObject(t, 2000), 0);
        CancelWaitableTimer(t);
        EQ(ST(pNtSetTimerEx(t, 0, &c, sizeof(c) - 1)), 0xC0000004);
        EQ(ST(pNtSetTimerEx(t, 7, &c, sizeof(c))), 0xC0000003);
        c.period = 0;
        EQ(ST(pNtSetTimerEx(ev, 0, &c, sizeof(c))), 0xC0000024);
        c.period = 0x80000000u;
        EQ(ST(pNtSetTimerEx(t, 0, &c, sizeof(c))), 0xC00000F1);
    }
    CloseHandle(t);
    CloseHandle(ev);
}

static DWORD WINAPI waiter(LPVOID p)
{
    NTSTATUS (NTAPI *w)(PVOID, PLARGE_INTEGER) = p;
    LARGE_INTEGER t;
    t.QuadPart = -50000000;
    return w(NULL, &t);
}

static void t_apcs(void)
{
    FN(nt, NtQueueApcThreadEx, NTSTATUS, (HANDLE, HANDLE, PVOID, ULONG_PTR, ULONG_PTR, ULONG_PTR));
    FN(nt, NtQueueApcThreadEx2, NTSTATUS, (HANDLE, HANDLE, ULONG, PVOID, ULONG_PTR, ULONG_PTR, ULONG_PTR));
    FN(nt, NtAllocateReserveObject, NTSTATUS, (PHANDLE, PVOID, ULONG));
    FN(k32, QueueUserAPC2, BOOL, (PAPCFUNC, HANDLE, ULONG_PTR, int));
    FN(nt, NtAlertMultipleThreadByThreadId, NTSTATUS, (PHANDLE, ULONG, PVOID, PVOID));
    FN(nt, NtWaitForAlertByThreadId, NTSTATUS, (PVOID, PLARGE_INTEGER));
    HANDLE res = NULL, me = GetCurrentThread(), th[5], ids[5];
    DWORD i, id, code;
    if (pNtQueueApcThreadEx) {
        g_apc = 0;
        EQ(pNtQueueApcThreadEx(me, NULL, (PVOID)apc3, 1, 2, 3), 0);
        EQ(SleepEx(0, TRUE), WAIT_IO_COMPLETION); EQ(g_apc, 1); EQ(g_a1, 1); EQ(g_a2, 2); EQ(g_a3, 3);
        EQ(ST(pNtQueueApcThreadEx((HANDLE)(ULONG_PTR)0x7FFC, NULL, (PVOID)apc3, 1, 2, 3)), 0xC0000008);
        if (bp_os() < 1000) EQ(ST(pNtQueueApcThreadEx(me, (HANDLE)1, (PVOID)apc3, 1, 2, 3)), 0xC0000008);
        if (pNtAllocateReserveObject && !pNtAllocateReserveObject(&res, NULL, 0)) {
            g_apc = 0;
            EQ(pNtQueueApcThreadEx(me, res, (PVOID)apc3, 4, 5, 6), 0);
            EQ(SleepEx(0, TRUE), WAIT_IO_COMPLETION); EQ(g_apc, 1); EQ(g_a3, 6);
            EQ(pNtQueueApcThreadEx(me, res, (PVOID)apc3, 7, 8, 9), 0);      /* again, once it ran */
            EQ(SleepEx(0, TRUE), WAIT_IO_COMPLETION); EQ(g_a1, 7);
            CloseHandle(res);
        }
    }
    if (pNtQueueApcThreadEx2) {
        g_apc = 0;
        EQ(pNtQueueApcThreadEx2(me, NULL, 0, (PVOID)apc3, 1, 2, 3), 0);
        EQ(SleepEx(0, TRUE), WAIT_IO_COMPLETION); EQ(g_apc, 1); EQ(g_a2, 2);
        OK(pNtQueueApcThreadEx2(me, NULL, 0x100, (PVOID)apc3, 1, 2, 3) < 0);
        if (bp_os() < 1000) { OK(pNtQueueApcThreadEx2(me, NULL, 1, (PVOID)apc3, 1, 2, 3) < 0); EQ(SleepEx(0, TRUE), 0); }
    }
    if (pQueueUserAPC2) {
        g_apc = 0;
        OK(pQueueUserAPC2(apc1, me, 42, 0));
        EQ(SleepEx(0, TRUE), WAIT_IO_COMPLETION); EQ(g_apc, 1); EQ(g_a1, 42);
        if (bp_os() < 1000) {           /* no special APCs before Windows 11: .NET asks and goes on without */
            FAILS(pQueueUserAPC2(apc1, me, 42, 1), ERROR_NOT_SUPPORTED);
            EQ(SleepEx(0, TRUE), 0);
        }
    }
    if (pNtAlertMultipleThreadByThreadId && pNtWaitForAlertByThreadId) {
        for (i = 0; i < 5; i++) { th[i] = CreateThread(NULL, 0, waiter, (void *)pNtWaitForAlertByThreadId, 0, &id); ids[i] = (HANDLE)(ULONG_PTR)id; }
        Sleep(100);
        EQ(pNtAlertMultipleThreadByThreadId(ids, 5, NULL, NULL), 0);
        for (i = 0; i < 5; i++) { WaitForSingleObject(th[i], 6000); GetExitCodeThread(th[i], &code); EQ(code, 0x101); CloseHandle(th[i]); }
    }
}

/* ---- files, folders, registry ---- */
typedef struct { LARGE_INTEGER creation, access, write, change, alloc, eof; ULONG attrs; } netopen_t;
typedef struct { LARGE_INTEGER id, creation, access, write, change, alloc, eof; ULONG attrs, tag, links, granted; } stat_t;
static void t_names(void)
{
    FN(nt, NtQueryInformationByName, NTSTATUS, (POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PVOID, ULONG, int));
    FN(nt, NtNotifyChangeDirectoryFileEx, NTSTATUS, (HANDLE, HANDLE, PVOID, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG, BOOLEAN, int));
    WCHAR f[MAX_PATH], full[MAX_PATH + 8];
    U(us);
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    HANDLE h, d, ev;
    DWORD n;
    stat_t st;
    netopen_t no;
    BYTE buf[512];
    vx_wcscpyn(f, bp_tmp, MAX_PATH); vx_wcscatn(f, L"name.bin", MAX_PATH);
    h = CreateFileW(f, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(h, "12345", 5, &n, NULL); CloseHandle(h);
    vx_wcscpyn(full, L"\\??\\", MAX_PATH); vx_wcscatn(full, f, MAX_PATH + 8);
    RtlInitUnicodeString(&us, full);
    InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (pNtQueryInformationByName) {
        vx_memset(&st, 0xCC, sizeof(st));
        EQ(pNtQueryInformationByName(&oa, &io, &st, sizeof(st), 68 /* FileStatInformation */), 0);
        EQ(io.Information, sizeof(st));
        EQ(st.eof.QuadPart, 5); EQ(st.links, 1); EQ(st.tag, 0); OK(st.attrs & FILE_ATTRIBUTE_ARCHIVE);
        OK(st.id.QuadPart != 0); OK(st.granted & FILE_READ_DATA);
        EQ(ST(pNtQueryInformationByName(&oa, &io, &st, sizeof(st) - 8, 68)), 0xC0000004);
        EQ(ST(pNtQueryInformationByName(&oa, &io, &st, sizeof(st), 4 /* FileBasicInformation */)), 0xC0000003);
        us.Length -= 2;
        EQ(ST(pNtQueryInformationByName(&oa, &io, &st, sizeof(st), 68)), 0xC0000034);
        us.Length += 2;
    }
    if (pNtNotifyChangeDirectoryFileEx) {
        d = CreateFileW(bp_tmp, FILE_LIST_DIRECTORY, 7, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
        ev = CreateEventW(NULL, TRUE, FALSE, NULL);
        EQ(pNtNotifyChangeDirectoryFileEx(d, ev, NULL, NULL, &io, buf, sizeof(buf), FILE_NOTIFY_CHANGE_FILE_NAME, FALSE, 1), 0x103);
        DeleteFileW(f);
        EQ(WaitForSingleObject(ev, 3000), 0);
        EQ(((FILE_NOTIFY_INFORMATION *)buf)->Action, FILE_ACTION_REMOVED);
        EQ(((FILE_NOTIFY_INFORMATION *)buf)->FileNameLength, 16);
        OK(pNtNotifyChangeDirectoryFileEx(d, ev, NULL, NULL, &io, buf, sizeof(buf), FILE_NOTIFY_CHANGE_FILE_NAME, FALSE, 99) < 0);
        CloseHandle(d); CloseHandle(ev);
    }
    DeleteFileW(f);
}

static void t_objects(void)
{
    FN(nt, NtCreateDirectoryObjectEx, NTSTATUS, (PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, HANDLE, ULONG));
    FN(nt, NtOpenKeyTransactedEx, NTSTATUS, (PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, ULONG, HANDLE));
    FN(nt, NtCreateRegistryTransaction, NTSTATUS, (PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, ULONG));
    FN(nt, NtCommitRegistryTransaction, NTSTATUS, (HANDLE, ULONG));
    FN(nt, NtRollbackRegistryTransaction, NTSTATUS, (HANDLE, ULONG));
    FN(nt, NtAddAtomEx, NTSTATUS, (PCWSTR, ULONG, PUSHORT, ULONG));
    FN(nt, NtFilterTokenEx, NTSTATUS, (HANDLE, ULONG, PVOID, PVOID, PVOID, ULONG, PVOID, ULONG, PVOID, PVOID, PVOID, PVOID, PVOID, PHANDLE));
    FN(nt, NtUpdateWnfStateData, NTSTATUS, (const ULONG64 *, const void *, ULONG, const void *, const void *, ULONG, ULONG));
    LONG (WINAPI *create_tx)(HKEY, PCWSTR, DWORD, PWSTR, DWORD, REGSAM, PVOID, PHKEY, PDWORD, HANDLE, PVOID) =
        (void *)GetProcAddress(LoadLibraryW(L"advapi32.dll"), "RegCreateKeyTransactedW");
    static const WCHAR key[] = L"Software\\VistaExt bptest tx";
    HANDLE h = NULL, tx;
    HKEY k;
    USHORT atom = 0;
    ULONG64 name = 0x1234567812345678ull;
    int i;
    if (pNtFilterTokenEx) {
        HANDLE tok, less = NULL;
        DWORD n, before = 0, after = 0;
        static BYTE privs[4096];
        OpenProcessToken(self(), TOKEN_ALL_ACCESS, &tok);
        if (GetTokenInformation(tok, TokenPrivileges, privs, sizeof(privs), &n)) before = *(DWORD *)privs;
        if (bp_os() >= 602 && !bp_wine)             /* (Windows 8 and 8.1 have the name, and nothing behind it) */
            EQ((DWORD)pNtFilterTokenEx(tok, 1, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, NULL, NULL, NULL, &less), 0xC0000002);
        else {
            EQ(pNtFilterTokenEx(tok, 1 /* DISABLE_MAX_PRIVILEGE */, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, NULL, NULL, NULL, &less), 0);
            if (GetTokenInformation(less, TokenPrivileges, privs, sizeof(privs), &n)) after = *(DWORD *)privs;
            OK(after < before || (bp_wine && less));
        }
        CloseHandle(less); CloseHandle(tok);
    }
    if (pNtOpenKeyTransactedEx && !bp_wine) {
        U(us);
        OBJECT_ATTRIBUTES oa;
        RtlInitUnicodeString(&us, L"\\Registry\\Machine\\Software");
        InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
        tx = NULL; h = NULL;
        EQ(NtCreateTransaction(&tx, 0x1F003F, NULL, NULL, NULL, 0, 0, 0, NULL, NULL), 0);
        EQ(pNtOpenKeyTransactedEx(&h, KEY_READ, &oa, 0, tx), 0); OK(h != NULL);
        CloseHandle(h); CloseHandle(tx); h = NULL;
    }
    if (pNtCreateDirectoryObjectEx) {
        EQ(pNtCreateDirectoryObjectEx(&h, 0xF000F, NULL, NULL, 0), 0); OK(h != NULL);
        CloseHandle(h);
    }
    if (pNtCreateRegistryTransaction && pNtCommitRegistryTransaction && pNtRollbackRegistryTransaction && create_tx && !bp_wine)
        for (i = 0; i < 2; i++) {       /* undone, then done */
            tx = NULL;
            EQ(pNtCreateRegistryTransaction(&tx, 0x1F003F, NULL, 0), 0);
            EQ(create_tx(HKEY_CURRENT_USER, key, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL, tx, NULL), 0);
            RegCloseKey(k);
            EQ(RegOpenKeyExW(HKEY_CURRENT_USER, key, 0, KEY_READ, &k), ERROR_FILE_NOT_FOUND);
            EQ(i ? pNtCommitRegistryTransaction(tx, 0) : pNtRollbackRegistryTransaction(tx, 0), 0);
            CloseHandle(tx);
            EQ(RegOpenKeyExW(HKEY_CURRENT_USER, key, 0, KEY_READ, &k), i ? 0 : ERROR_FILE_NOT_FOUND);
            if (i) { RegCloseKey(k); RegDeleteKeyW(HKEY_CURRENT_USER, key); }
        }
    if (pNtAddAtomEx) {
        EQ(pNtAddAtomEx(L"VistaExt bptest", 30, &atom, 0), 0); OK(atom >= 0xC000);
        EQ(GlobalFindAtomW(L"VistaExt bptest"), atom);
        GlobalDeleteAtom(atom);
    }
    if (pNtUpdateWnfStateData) {
        EQ(ST(pNtUpdateWnfStateData(&name, NULL, 0, NULL, NULL, 0, 0)), 0xC000000D);
        name = 0x41C64E6DA3BC0074ull ^ 0x7777777777777701ull;       /* a well-formed one that nobody made */
        INFO(L"  update of an unknown state: %x\r\n", ST(pNtUpdateWnfStateData(&name, NULL, 0, NULL, NULL, 0, 0)));
    }
}

/* ---- contexts ---- */
typedef struct { LONG off; ULONG len; } chunk_t;
typedef struct { chunk_t all, legacy, xstate; } cex_t;
#ifdef _WIN64
#define ARCH 0x100000
#else
#define ARCH 0x10000
#endif
static void t_contexts(void)
{
    FN(nt, RtlGetExtendedContextLength, NTSTATUS, (ULONG, PULONG));
    FN(nt, RtlInitializeExtendedContext, NTSTATUS, (PVOID, ULONG, cex_t **));
    FN(nt, RtlLocateLegacyContext, PCONTEXT, (cex_t *, PULONG));
    FN(nt, RtlLocateExtendedFeature, PVOID, (cex_t *, ULONG, PULONG));
    FN(nt, RtlSetExtendedFeaturesMask, void, (cex_t *, ULONG64));
    FN(nt, RtlGetEnabledExtendedFeatures, ULONG64, (ULONG64));
    FN(nt, RtlGetExtendedContextLength2, NTSTATUS, (ULONG, PULONG, ULONG64));
    FN(nt, RtlInitializeExtendedContext2, NTSTATUS, (PVOID, ULONG, cex_t **, ULONG64));
    static BYTE mem[16384];
    ULONG len = 0, n = 0;
    cex_t *ex = NULL;
    CONTEXT *c;
    if (!pRtlGetExtendedContextLength || !pRtlInitializeExtendedContext || !pRtlLocateLegacyContext) return;
    EQ(pRtlGetExtendedContextLength(ARCH | 0xB, &len), 0);
    INFO(L"  length %u, CONTEXT %u\r\n", len, (DWORD)sizeof(CONTEXT));
    OK(len >= sizeof(CONTEXT) + sizeof(cex_t) && len <= sizeof(mem));
    vx_memset(mem, 0xCC, sizeof(mem));
    EQ(pRtlInitializeExtendedContext(mem + 1, ARCH | 0xB, &ex), 0);
    INFO(L"  all %d %u legacy %d %u xstate %d %u at %u\r\n", ex->all.off, ex->all.len, ex->legacy.off, ex->legacy.len, ex->xstate.off, ex->xstate.len,
         (DWORD)((BYTE *)ex - mem));
    OK((BYTE *)ex > mem && (BYTE *)ex + sizeof(*ex) <= mem + 1 + len);
    c = pRtlLocateLegacyContext(ex, &n);
    EQ((BYTE *)ex + ex->legacy.off, c); EQ(n, ex->legacy.len);
    EQ(c->ContextFlags, ARCH | 0xB);
#ifdef _WIN64
    EQ((ULONG_PTR)c & 15, 0); EQ(n, sizeof(CONTEXT));
#endif
    if (pRtlLocateExtendedFeature && bp_os() == 600) EQ(pRtlLocateExtendedFeature(ex, 2, &n), 0);
    EQ(ST(pRtlGetExtendedContextLength(0x55, &len)), 0xC000000D);
    EQ(pRtlGetExtendedContextLength(0x10007, &len), 0); if (bp_wine) return;
    EQ(len, 716 + 24 + 3);      /* a 32-bit thread's, also on x64 */
    EQ(pRtlInitializeExtendedContext(mem + 1, 0x10007, &ex), 0);
    EQ((BYTE *)ex - mem, 720); EQ(ex->legacy.len, 204); EQ(ex->legacy.off, -716); EQ(ex->all.len, 740); EQ(ex->xstate.off, 25); EQ(ex->xstate.len, 0);
    EQ(pRtlInitializeExtendedContext(mem, 0x10027, &ex), 0); EQ(ex->legacy.len, 716);
    if (pRtlGetEnabledExtendedFeatures) {
        ULONG64 m = pRtlGetEnabledExtendedFeatures(~0ull);
        INFO(L"  features %x\r\n", (DWORD)m);
        EQ(pRtlGetEnabledExtendedFeatures(0), 0);
        if (bp_os() == 600) EQ(ST(pRtlGetExtendedContextLength(ARCH | 0x4B, &len)), 0xC00000BB);     /* Vista keeps no more */
        if (!m) EQ(ST(pRtlGetExtendedContextLength(ARCH | 0x4B, &len)), 0xC00000BB);
        else if (pRtlLocateExtendedFeature && pRtlSetExtendedFeaturesMask) {
            EQ(pRtlGetExtendedContextLength(ARCH | 0x4B, &len), 0);
            EQ(pRtlInitializeExtendedContext(mem, ARCH | 0x4B, &ex), 0);
            if (m & 4) { OK(pRtlLocateExtendedFeature(ex, 2, &n) != NULL); EQ(n, 256); }
        }
    }
    if (pRtlGetExtendedContextLength2 && pRtlInitializeExtendedContext2) {
        ULONG l2 = 0;
        EQ(pRtlGetExtendedContextLength(ARCH | 0xB, &len), 0);
        EQ(pRtlGetExtendedContextLength2(ARCH | 0xB, &l2, ~0ull), 0);
        if (bp_os() < 1000) EQ(l2, len);
        EQ(pRtlInitializeExtendedContext2(mem, ARCH | 0xB, &ex, ~0ull), 0);
        c = pRtlLocateLegacyContext(ex, NULL);
        EQ(c->ContextFlags, ARCH | 0xB);
    }
}

#ifdef _WIN64                /* (on x86 RtlCaptureContext takes the caller's frame) */
static volatile LONG g_cont;
static void t_continue(void)
{
    FN(nt, NtContinueEx, NTSTATUS, (PCONTEXT, PVOID));
    struct { int type; ULONG flags; ULONG64 r[2]; } arg = { 1, 0, { 0, 0 } };
    static CONTEXT c;
    if (!pNtContinueEx) return;
    g_cont = 0;
    RtlCaptureContext(&c);
    c.ContextFlags = ARCH | 0xB;
    if (g_cont++ < 1) pNtContinueEx(&c, &arg);              /* goes back to behind the capture */
    EQ(g_cont, 2);
    g_cont = 0; g_apc = 0;
    RtlCaptureContext(&c);
    c.ContextFlags = ARCH | 0xB;
    if (g_cont++ < 1) { QueueUserAPC(apc1, GetCurrentThread(), 8); pNtContinueEx(&c, (PVOID)1); }   /* TRUE: an alert is tested */
    EQ(g_cont, 2); EQ(g_apc, 1);
}

static void t_selectors(void)
{
    FN(k32, Wow64GetThreadSelectorEntry, BOOL, (HANDLE, DWORD, LDT_ENTRY *));
    FN(nt, RtlWow64GetThreadSelectorEntry, NTSTATUS, (HANDLE, PVOID, ULONG, PULONG));
    struct { ULONG sel; LDT_ENTRY e; } info;
    WCHAR cmd[MAX_PATH];
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    LDT_ENTRY e;
    static const WORD sel[] = { 0x23, 0x2B, 0x53, 0x33, 0, 0x3B, 0x18, 0x20, 0x28, 0x50 };
    unsigned i;
    ULONG n = 0, teb = 0;
    struct { NTSTATUS exit; PVOID teb; ULONG_PTR pid, tid, aff; LONG prio, base; } tb;
    if (bp_wine) return;
    GetSystemWow64DirectoryW(cmd, MAX_PATH);
    vx_wcscatn(cmd, L"\\cmd.exe", MAX_PATH);
    if (!CreateProcessW(cmd, NULL, NULL, NULL, FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return;
    NtQueryInformationThread(pi.hThread, 0, &tb, sizeof(tb), NULL);
    teb = (ULONG)(ULONG_PTR)tb.teb + 0x2000;
    if (pWow64GetThreadSelectorEntry) for (i = 0; i < sizeof(sel) / sizeof(*sel); i++) {
        BOOL ok;
        vx_memset(&e, 0, sizeof(e));
        SetLastError(0);
        ok = pWow64GetThreadSelectorEntry(pi.hThread, sel[i], &e);
        INFO(L"  selector %x: %d error %u: %x %x\r\n", sel[i], ok, GetLastError(), ((DWORD *)&e)[0], ((DWORD *)&e)[1]);
        if (sel[i] == 0x33 || sel[i] == 0x3B) { OK(!ok); }
        if (sel[i] == 0x23 || sel[i] == 0x20) { OK(ok); EQ(((DWORD *)&e)[0], 0xFFFF); EQ(((DWORD *)&e)[1], 0xCFFB00); }
        if (sel[i] == 0x2B || sel[i] == 0x28) { OK(ok); EQ(((DWORD *)&e)[0], 0xFFFF); EQ(((DWORD *)&e)[1], 0xCFF300); }
        if (sel[i] == 0x53 || sel[i] == 0x50) { OK(ok); EQ(((DWORD *)&e)[0] & 0xFFFF, 0xFFF); EQ(((DWORD *)&e)[1] & 0xFFFF00, 0x40F300); EQ(e.BaseLow | (DWORD)e.HighWord.Bytes.BaseMid << 16 | (DWORD)e.HighWord.Bytes.BaseHi << 24, teb); }
    }
    if (pRtlWow64GetThreadSelectorEntry) {
        info.sel = 0x2B;
        EQ(pRtlWow64GetThreadSelectorEntry(pi.hThread, &info, sizeof(info), &n), 0);
        EQ(((DWORD *)&info.e)[1], 0xCFF300); EQ(n, sizeof(info.e));
        EQ(ST(pRtlWow64GetThreadSelectorEntry(pi.hThread, &info, sizeof(info) - 1, &n)), 0xC0000004);
    }
    TerminateProcess(pi.hProcess, 0);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
}
#endif

/* ---- packed data ([MS-XCA]) ---- */
static BYTE g_src[200000], g_pack[260000], g_back[200000], g_ws[4 << 20];
static void t_packed(void)
{
    typedef NTSTATUS (NTAPI *cmp_t)(USHORT, PUCHAR, ULONG, PUCHAR, ULONG, ULONG, PULONG, PVOID);
    cmp_t pack = (cmp_t)(void *)GetProcAddress(GetModuleHandleW(nt), "RtlCompressBuffer");
    FN(nt, RtlDecompressBufferEx, NTSTATUS, (USHORT, PUCHAR, ULONG, PUCHAR, ULONG, PULONG, PVOID));
    static const ULONG sizes[] = { 1, 7, 300, 5000, 65536, 65537, 200000 };
    /* [MS-XCA] 3.1 and 3.2: Microsoft's own examples */
    static const BYTE lz1[] = { 0x3f, 0, 0, 0, 0x61,0x62,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0x6a,0x6b,0x6c,0x6d,0x6e,0x6f,0x70,0x71,0x72,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a };
    static const BYTE lz2[] = { 0xff,0xff,0xff,0x1f, 0x61,0x62,0x63, 0x17,0x00,0x0f,0xff,0x26,0x01 };
    static BYTE hf[300];
    ULONG i, k, f, n, m;
    BOOL text;
    DWORD x = 1;
    if (!pRtlDecompressBufferEx) return;
    EQ(pRtlDecompressBufferEx(3, g_back, 26, (PUCHAR)lz1, sizeof(lz1), &n, g_ws), 0); EQ(n, 26); EQ(g_back[25], 'z');
    EQ(pRtlDecompressBufferEx(3, g_back, 300, (PUCHAR)lz2, sizeof(lz2), &n, g_ws), 0); EQ(n, 300); EQ(g_back[299], 'c'); EQ(g_back[298], 'b');
    /* "abc" x 100, Huffman: 3 literals, end and one match */
    vx_memset(hf, 0, sizeof(hf));
    hf[0x30] = 0x30; hf[0x31] = 0x23; hf[0x80] = 0x02; hf[0x8F] = 0x20;
    hf[256] = 0xa8; hf[257] = 0xdc; hf[258] = 0; hf[259] = 0; hf[260] = 0xff; hf[261] = 0x26; hf[262] = 0x01;
    EQ(pRtlDecompressBufferEx(4, g_back, 300, hf, 263, &n, g_ws), 0); EQ(n, 300); EQ(g_back[0], 'a'); EQ(g_back[299], 'c');
    /* what Windows 8 and later pack themselves */
    for (text = 0; text < 2; text++) for (k = 0; k < sizeof(sizes) / sizeof(*sizes); k++) for (f = 2; f <= 4; f++) {
        for (i = 0; i < sizes[k]; i++) {
            x = x * 1103515245 + 12345;
            g_src[i] = text ? "the quick brown fox jumps over it "[(i * 7 + (i >> 9)) % 34] + ((x >> 24) < 6) : (BYTE)(x >> 16);
        }
        if (!pack || pack((USHORT)(f | (text ? 0x100 : 0)), g_src, sizes[k], g_pack, sizeof(g_pack), 4096, &m, g_ws)) continue;
        vx_memset(g_back, 0, sizes[k]);
        n = 0;
        EQ(pRtlDecompressBufferEx((USHORT)f, g_back, sizes[k], g_pack, m, &n, g_ws), 0);
        EQ(n, sizes[k]);
        for (i = 0; i < sizes[k] && g_back[i] == g_src[i]; i++) { }
        EQ(i, sizes[k]);
        if (sizes[k] >= 5000 && text) {     /* broken off, and too little room: never past the end */
            g_back[1000] = 0x5A;
            pRtlDecompressBufferEx((USHORT)f, g_back, 1000, g_pack, m, &n, g_ws);
            EQ(g_back[1000], 0x5A);
            pRtlDecompressBufferEx((USHORT)f, g_back, sizes[k], g_pack, m / 2, &n, g_ws);
        }
    }
    for (k = 0; k < 3000; k++) {            /* rubbish must not crash */
        m = 260 + k % 900;
        for (i = 0; i < m; i++) { x = x * 1103515245 + 12345; g_pack[i] = (BYTE)(x >> 16); if (i < 256 && k % 3) g_pack[i] = 0x88; }
        g_back[3000] = 0x77;
        pRtlDecompressBufferEx((USHORT)(3 + k % 2), g_back, 3000, g_pack, m, &n, g_ws);
        if (g_back[3000] != 0x77) { OK(!"wrote past the end"); break; }
    }
    EQ(ST(pRtlDecompressBufferEx(0, g_back, 10, g_pack, 10, &n, g_ws)), 0xC000000D);
    EQ(ST(pRtlDecompressBufferEx(1, g_back, 10, g_pack, 10, &n, g_ws)), 0xC000000D);
    EQ(ST(pRtlDecompressBufferEx(9, g_back, 10, g_pack, 10, &n, g_ws)), 0xC000025F);
}

/* ---- identifiers ---- */
static void t_sids(void)
{
    FN(nt, RtlIsPackageSid, BOOLEAN, (PSID));
    FN(nt, RtlIsCapabilitySid, BOOLEAN, (PSID));
    FN(nt, RtlLengthSidAsUnicodeString, NTSTATUS, (PSID, PULONG));
    FN(nt, RtlCheckTokenMembership, NTSTATUS, (HANDLE, PSID, PBOOLEAN));
    FN(nt, RtlCheckTokenCapability, NTSTATUS, (HANDLE, PSID, PBOOLEAN));
    FN(nt, RtlGetAppContainerNamedObjectPath, NTSTATUS, (HANDLE, PSID, BOOLEAN, PUNICODE_STRING));
    struct { BYTE rev, n; BYTE auth[6]; DWORD sub[8]; } pkg = { 1, 8, { 0, 0, 0, 0, 0, 15 }, { 2, 1, 2, 3, 4, 5, 6, 7 } },
        cap = { 1, 2, { 0, 0, 0, 0, 0, 15 }, { 3, 1 } }, world = { 1, 1, { 0, 0, 0, 0, 0, 1 }, { 0 } }, other = { 1, 2, { 0, 0, 0, 0, 0, 5 }, { 32, 9999 } };
    BOOLEAN is = 9;
    ULONG n = 0;
    U(path) = { 0, 0, NULL };
    WCHAR want[200];
    HANDLE tok;
    if (pRtlIsPackageSid) { EQ(pRtlIsPackageSid(&pkg), 1); EQ(pRtlIsPackageSid(&cap), 0); EQ(pRtlIsPackageSid(&world), 0); }
    if (pRtlIsCapabilitySid) { EQ(pRtlIsCapabilitySid(&cap), 1); EQ(pRtlIsCapabilitySid(&pkg), 0); EQ(pRtlIsCapabilitySid(&world), 0); }
    if (pRtlLengthSidAsUnicodeString) { EQ(pRtlLengthSidAsUnicodeString(&world, &n), 0); INFO(L"  S-1-1-0 needs %u\r\n", n); OK(n >= 16); }
    if (pRtlCheckTokenMembership) {
        EQ(pRtlCheckTokenMembership(NULL, &world, &is), 0); EQ(is, 1);
        EQ(pRtlCheckTokenMembership(NULL, &other, &is), 0); EQ(is, 0);
    }
    if (pRtlCheckTokenCapability) { is = 9; EQ(pRtlCheckTokenCapability(NULL, &cap, &is), 0); EQ(is, 1); }
    if (pRtlGetAppContainerNamedObjectPath) {
        OpenProcessToken(self(), TOKEN_QUERY, &tok);
        EQ(pRtlGetAppContainerNamedObjectPath(tok, NULL, TRUE, &path), 0);
        INFO(L"  own token: %u %s\r\n", path.Length, path.Buffer ? path.Buffer : L"-");
        EQ(pRtlGetAppContainerNamedObjectPath(NULL, &pkg, TRUE, &path), 0);
        OK(path.Buffer && !lstrcmpW(path.Buffer, L"AppContainerNamedObjects\\S-1-15-2-1-2-3-4-5-6-7"));
        EQ(pRtlGetAppContainerNamedObjectPath(NULL, &pkg, FALSE, &path), 0);
        ProcessIdToSessionId(GetCurrentProcessId(), &n);
        wsprintfW(want, L"\\Sessions\\%u\\AppContainerNamedObjects\\S-1-15-2-1-2-3-4-5-6-7", n);
        OK(path.Buffer && !lstrcmpW(path.Buffer, want));
        RtlFreeUnicodeString(&path);
        CloseHandle(tok);
    }
}

/* ---- small ones ---- */
static volatile LONG g_word;
static NTSTATUS (WINAPI *g_wait)(const void *, PVOID, SIZE_T, const LARGE_INTEGER *);
static DWORD WINAPI forever(LPVOID p)
{
    LARGE_INTEGER t;
    LONG was = 0;
    NTSTATUS st = 0;
    t.QuadPart = (LONGLONG)0x8000000000000000ull;
    while (!g_word && !st) st = g_wait((const void *)&g_word, &was, 4, &t);
    return st;
}

static void t_small(void)
{
    FN(nt, RtlCrc32, ULONG, (const void *, SIZE_T, ULONG));
    FN(nt, RtlCrc64, ULONG64, (const void *, SIZE_T, ULONG64));
    FN(nt, RtlQueryUnbiasedInterruptTime, BOOLEAN, (PULONG64));
    FN(nt, RtlFlsGetValue, NTSTATUS, (ULONG, PVOID *));
    FN(nt, RtlFlsSetValue, NTSTATUS, (ULONG, PVOID));
    FN(nt, RtlWaitOnAddress, NTSTATUS, (const void *, PVOID, SIZE_T, const LARGE_INTEGER *));
    FN(nt, RtlWakeAddressAllNoFence, void, (PVOID));
    FN(nt, LdrAddDllDirectory, NTSTATUS, (PUNICODE_STRING, PVOID *));
    FN(nt, LdrRemoveDllDirectory, NTSTATUS, (PVOID));
    FN(nt, LdrSetDefaultDllDirectories, NTSTATUS, (ULONG));
    FN(nt, NtConvertBetweenAuxiliaryCounterAndPerformanceCounter, NTSTATUS, (ULONG, PULONG64, PULONG64, PULONG64));
    ULONG64 t = 0, a = 1, b = 0;
    PVOID cookie = NULL;
    U(us);
    if (pRtlCrc32) { EQ(pRtlCrc32("123456789", 9, 0), 0xE3069283); EQ(pRtlCrc32("6789", 4, pRtlCrc32("12345", 5, 0)), 0xE3069283); }
    if (pRtlCrc64) { t = pRtlCrc64("123456789", 9, 0); EQ((DWORD)(t >> 32), 0xAE8B1486); EQ((DWORD)t, 0x0A799888);
        EQ((DWORD)(t >> 32), (DWORD)(pRtlCrc64("6789", 4, pRtlCrc64("12345", 5, 0)) >> 32)); }
    if (pRtlFlsGetValue && pRtlFlsSetValue) {
        DWORD i = FlsAlloc(NULL);
        EQ(pRtlFlsSetValue(i, (PVOID)99), 0); EQ(pRtlFlsGetValue(i, &cookie), 0); EQ(cookie, 99);
        FlsFree(i);
        EQ(ST(pRtlFlsSetValue(0xFFFF, NULL)), 0xC000000D);
    }
    if (pRtlWaitOnAddress && pRtlWakeAddressAllNoFence) {       /* the smallest number is for ever; the wait ends when woken */
        HANDLE th;
        DWORD code = 0;
        g_word = 0; g_wait = pRtlWaitOnAddress;
        th = CreateThread(NULL, 0, forever, NULL, 0, NULL);
        EQ(WaitForSingleObject(th, 300), WAIT_TIMEOUT);
        g_word = 1; pRtlWakeAddressAllNoFence((PVOID)&g_word);
        EQ(WaitForSingleObject(th, 3000), 0); GetExitCodeThread(th, &code); EQ(code, 0);
        CloseHandle(th);
    }
    if (pRtlQueryUnbiasedInterruptTime) { EQ(pRtlQueryUnbiasedInterruptTime(&t), 1); OK(t > 0); }
    if (pLdrAddDllDirectory && pLdrRemoveDllDirectory && pLdrSetDefaultDllDirectories) {
        RtlInitUnicodeString(&us, bp_tmp);
        us.Length -= 2;
        EQ(pLdrAddDllDirectory(&us, &cookie), 0); OK(cookie != NULL);
        EQ(pLdrRemoveDllDirectory(cookie), 0);
        RtlInitUnicodeString(&us, L"C:\\there is no such folder");
        EQ(ST(pLdrAddDllDirectory(&us, &cookie)), 0xC0000034);
        RtlInitUnicodeString(&us, L"relative");
        EQ(ST(pLdrAddDllDirectory(&us, &cookie)), 0xC000000D);
        EQ(ST(pLdrSetDefaultDllDirectories(0x80000000u)), 0xC000000D);
    }
    if (pNtConvertBetweenAuxiliaryCounterAndPerformanceCounter && bp_os() < 1000)
        EQ(ST(pNtConvertBetweenAuxiliaryCounterAndPerformanceCounter(0, &a, &b, NULL)), 0xC00000BB);
}

void t_sys(void)
{
    t_setinfo();
    t_thread_name();
    {   /* Windows 7's: programs made with Zig call it as they end (opencode's screen library, 2026-12-25) */
        FN(nt, RtlReportSilentProcessExit, NTSTATUS, (HANDLE, NTSTATUS));
        if (pRtlReportSilentProcessExit) EQ(pRtlReportSilentProcessExit(self(), 0), 0);
        else if (bp_vx && !bp_wine) OK(!"RtlReportSilentProcessExit is there");      /* (7 and later have it, Wine has not) */
    }
    t_sections();
    t_timers();
    t_apcs();
    t_names();
    t_objects();
    t_contexts();
#ifdef _WIN64
    t_continue();
    t_selectors();
#endif
    t_packed();
    t_sids();
    t_small();
}
