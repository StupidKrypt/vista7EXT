/* vxhang.c - what is a program doing that does not answer any more?
 *
 *   vxhang.exe [program.exe] [/quiet] [/out <folder>]       (without a name: cs2.exe)
 *
 * Looks at the running program from outside for about half a minute and writes
 * a folder with hang.txt to the desktop: its windows and which do not answer,
 * how much processor time each thread takes, where each thread is (three times,
 * so that waiting and working can be told apart), and in which DLLs the busiest
 * threads spend their time. The program is not changed and goes on; its memory
 * is not saved. VistaExt's log and the game's own console.log are copied beside it.
 * The stack walking is vxwatch's (src/vxwatch/dump.c). */
#include "../../src/vxwatch/dump.c"
#include "../../src/common/console.h"
#include <shellapi.h>
#include <shlobj.h>
#define PSAPI_VERSION 1                                      /* psapi.dll, as on Vista */
#include <psapi.h>

#define THREADS 512
typedef struct { DWORD id; HANDLE h; ULONGLONG t0, t1; DWORD ms; BOOL window; } thr;
static thr g_t[THREADS];
static int g_n;
static DWORD g_pid, g_win_thread[8];
static int g_wins;
static WCHAR g_line[1200];

#define SAY(...) do { wsprintfW(g_line, __VA_ARGS__); out(g_line); } while (0)

static DWORD find(const WCHAR *exe, DWORD *all)
{
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe;
    DWORD best = 0;
    SIZE_T most = 0;
    pe.dwSize = sizeof(pe);
    *all = 0;
    if (s == INVALID_HANDLE_VALUE) return 0;
    if (Process32FirstW(s, &pe)) do {
        PROCESS_MEMORY_COUNTERS m;
        HANDLE p;
        if (vx_wcsicmp(pe.szExeFile, exe)) continue;
        ++*all;
        m.WorkingSetSize = 1;
        if ((p = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pe.th32ProcessID))) {
            GetProcessMemoryInfo(p, &m, sizeof(m));
            CloseHandle(p);
        }
        if (m.WorkingSetSize >= most) { most = m.WorkingSetSize; best = pe.th32ProcessID; }    /* (several: the biggest) */
    } while (Process32NextW(s, &pe));
    CloseHandle(s);
    return best;
}

static BOOL CALLBACK on_window(HWND w, LPARAM l)
{
    static WCHAR title[100], cls[100];
    DWORD pid, tid = GetWindowThreadProcessId(w, &pid);
    RECT r;
    int i;
    if (pid != g_pid || !IsWindowVisible(w)) return TRUE;
    title[0] = cls[0] = 0;
    InternalGetWindowText(w, title, 100);                    /* (asks the window nothing: it would not answer) */
    GetClassNameW(w, cls, 100);
    GetWindowRect(w, &r);
    SAY(L"  thread %u  %s  %dx%d  [%s] \"%s\"\r\n", tid, IsHungAppWindow(w) ? L"DOES NOT ANSWER" : L"answers", r.right - r.left, r.bottom - r.top, cls, title);
    for (i = 0; i < g_wins && g_win_thread[i] != tid; i++) ;
    if (i == g_wins && g_wins < 8) g_win_thread[g_wins++] = tid;
    return TRUE;
}

static ULONGLONG used(HANDLE h)
{
    FILETIME c, e, k, u;
    if (!GetThreadTimes(h, &c, &e, &k, &u)) return 0;
    return (((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime);
}

static void threads(void)
{
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te;
    int i;
    for (i = 0; i < g_n; i++) CloseHandle(g_t[i].h);
    g_n = 0;
    te.dwSize = sizeof(te);
    if (s == INVALID_HANDLE_VALUE) return;
    if (Thread32First(s, &te)) do {
        HANDLE h;
        if (te.th32OwnerProcessID != g_pid || g_n == THREADS) continue;
        if (!(h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID))) continue;
        g_t[g_n].id = te.th32ThreadID;
        g_t[g_n].h = h;
        g_t[g_n].t0 = used(h);
        g_t[g_n].window = FALSE;
        for (i = 0; i < g_wins; i++) if (g_win_thread[i] == te.th32ThreadID) g_t[g_n].window = TRUE;
        g_n++;
    } while (Thread32Next(s, &te));
    CloseHandle(s);
}

/* Who has the lock that loading and freeing DLLs takes? With all threads waiting for it, that one is the culprit. */
#include <winternl.h>
/* the locks a stopped thread's registers point to (ntdll keeps the one it waits for in one), and what lies on its stack that
 * is an address in a module: for stacks that cannot be walked */
static BOOL context(HANDLE h, CONTEXT *c, BOOL keep);
static void raw_look(thr *t)
{
#ifdef _WIN64
    static CONTEXT c;
    static ULONG_PTR st[2048];
    static WCHAR at[420];
    ULONG_PTR r[8];
    SIZE_T got = 0;
    int i, j, n = 0;
    if (!context(t->h, &c, TRUE)) return;
    r[0] = c.Rbx; r[1] = c.Rsi; r[2] = c.Rdi; r[3] = c.Rbp; r[4] = c.R12; r[5] = c.R13; r[6] = c.R14; r[7] = c.R15;
    ReadProcessMemory(g_proc, (void *)c.Rsp, st, sizeof(st), &got);
    if (!got) ReadProcessMemory(g_proc, (void *)c.Rsp, st, 0x1000 - (c.Rsp & 0xFFF), &got);
    ResumeThread(t->h);
    for (i = 0; i < 8 + 64; i++) {
        CRITICAL_SECTION cs;
        SIZE_T g;
        ULONG_PTR v = i < 8 ? r[i] : (SIZE_T)(i - 8) < got / 8 ? st[i - 8] : 0;
        if (!v || (v & 7) || !ReadProcessMemory(g_proc, (void *)v, &cs, sizeof(cs), &g) || cs.RecursionCount <= 0 || cs.RecursionCount > 99) continue;
        for (j = 0; j < g_n && g_t[j].id != (DWORD)(ULONG_PTR)cs.OwningThread; j++) ;
        if (j == g_n) continue;
        place(v, at, 420);
        SAY(L"  a lock at %p (%s) belongs to thread %u\r\n", (void *)v, at, g_t[j].id);
    }
    out(L"  on its stack:\r\n");
    for (i = 0; i < (int)(got / 8) && n < 90; i++) {
        for (j = 0; j < g_nmod && !(st[i] > g_mod[j].base && st[i] < g_mod[j].base + g_mod[j].size); j++) ;
        if (j == g_nmod) continue;
        place(st[i], at, 420);
        SAY(L"    +%x  %s\r\n", i * 8, at);
        n++;
    }
#else
    (void)t;
#endif
}

static void loader_lock(void)
{
    typedef LONG (WINAPI *qip)(HANDLE, ULONG, void *, ULONG, ULONG *);
    qip q = (qip)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess");
    PROCESS_BASIC_INFORMATION bi;
    CRITICAL_SECTION cs;
    void *at = NULL;
    SIZE_T got;
    DWORD owner;
    int i;
    if (!q || q(g_proc, 0, &bi, sizeof(bi), NULL)) return;
    if (!ReadProcessMemory(g_proc, (BYTE *)bi.PebBaseAddress + (sizeof(void *) == 8 ? 0x110 : 0xA0), &at, sizeof(at), &got) ||
        !ReadProcessMemory(g_proc, at, &cs, sizeof(cs), &got)) return;
    owner = (DWORD)(ULONG_PTR)cs.OwningThread;
    for (i = 0; i < g_n && g_t[i].id != owner; i++) ;
    if (!owner) out(L"\r\nThe loader's lock is free\r\n");
    else SAY(L"\r\nThe loader's lock (%p) belongs to thread %u%s, taken %d times, count %d\r\n", at, owner,
             i < g_n ? L"" : L", WHICH IS GONE", (int)cs.RecursionCount, (int)cs.LockCount);
    if (owner && i < g_n) raw_look(&g_t[i]);
}

/* the window's thread first, then the busiest */
static void sort(void)
{
    int i, j;
    for (i = 1; i < g_n; i++) {
        thr x = g_t[i];
        for (j = i; j && (x.window > g_t[j - 1].window || (x.window == g_t[j - 1].window && x.ms > g_t[j - 1].ms)); j--) g_t[j] = g_t[j - 1];
        g_t[j] = x;
    }
}

static BOOL context(HANDLE h, CONTEXT *c, BOOL keep)          /* keep: stays stopped */
{
    BOOL ok;
    if (SuspendThread(h) == (DWORD)-1) return FALSE;
    c->ContextFlags = CONTEXT_FULL;
    ok = GetThreadContext(h, c);
    if (!ok || !keep) ResumeThread(h);
    return ok;
}

static ULONG_PTR pc(const CONTEXT *c)
{
#ifdef _WIN64
    return c->Rip;
#else
    return c->Eip;
#endif
}

static void stack(thr *t, int deep)
{
    static CONTEXT c;
    BYTE code[16];
    SIZE_T got = 0;
    int i;
    SAY(L"\r\nThread %u  %u ms of processor time%s\r\n", t->id, t->ms, t->window ? L"  (has the window)" : L"");
    if (!context(t->h, &c, TRUE)) { out(L"  (could not be looked at)\r\n"); return; }
    ReadProcessMemory(g_proc, (void *)pc(&c), code, sizeof(code), &got);
    walk(t->h, &c, deep);
    ResumeThread(t->h);
    if (got && t->ms > 200) {
        out(L"      code:");
        for (i = 0; i < (int)got; i++) SAY(L" %02x", code[i]);
        out(L"\r\n");
    }
}

/* where the busiest threads are, 150 looks at each */
static void profile(void)
{
    static struct { ULONG_PTR page; int n; } hit[150];
    static CONTEXT c;
    static WCHAR at[420];
    int i, k, j, n, best;
    out(L"\r\n==== Where the busiest threads spend their time (150 looks at each) ====\r\n");
    for (i = 0; i < g_n && i < 6; i++) {
        if (g_t[i].ms < 100) continue;
        SAY(L"\r\nThread %u  (%u ms in the last round)\r\n", g_t[i].id, g_t[i].ms);
        for (n = 0, k = 0; k < 150; k++) {
            if (context(g_t[i].h, &c, FALSE)) {
                ULONG_PTR p = pc(&c) & ~(ULONG_PTR)0xFF;
                for (j = 0; j < n && hit[j].page != p; j++) ;
                if (j == n) { hit[n].page = p; hit[n++].n = 0; }
                hit[j].n++;
            }
            Sleep(7);
        }
        for (k = 0; k < 10; k++) {
            for (best = 0, j = 1; j < n; j++) if (hit[j].n > hit[best].n) best = j;
            if (!n || !hit[best].n) break;
            place(hit[best].page, at, 420);
            SAY(L"  %3d x  %s\r\n", hit[best].n, at);
            hit[best].n = 0;
        }
    }
}

static void copy_to(const WCHAR *from, const WCHAR *dir, const WCHAR *name)
{
    WCHAR to[MAX_PATH];
    vx_wcscpyn(to, dir, MAX_PATH); vx_wcscatn(to, L"\\", MAX_PATH); vx_wcscatn(to, name, MAX_PATH);
    CopyFileW(from, to, FALSE);
}

int wmain(int argc, WCHAR **argv)
{
    const WCHAR *exe = L"cs2.exe";
    static WCHAR dir[MAX_PATH], file[MAX_PATH], p[MAX_PATH], v[40];
    BOOL quiet = FALSE;
    SYSTEMTIME t;
    DWORD many;
    PROCESS_MEMORY_COUNTERS m;
    MEMORYSTATUSEX ms;
    DISPLAY_DEVICEW dd;
    OSVERSIONINFOW os;
    int i, round;
    dir[0] = 0;
    for (i = 1; i < argc; i++) {
        if (!vx_wcsicmp(argv[i], L"/quiet")) quiet = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/out") && i + 1 < argc) vx_wcscpyn(dir, argv[++i], MAX_PATH);
        else exe = argv[i];
    }
    g_pid = find(exe, &many);
    if (!g_pid) {
        con_print(L"%s is not running. Start it, wait until it hangs, leave it open, and start this again.\r\n", exe);
        if (!quiet) MessageBoxW(NULL, L"The program is not running.\n\nStart CS2, wait until it hangs, leave it open, and start this again.", L"VistaExt", MB_ICONINFORMATION | MB_TOPMOST);
        return 2;
    }
    if (!(g_proc = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, g_pid))) {
        con_print(L"%s cannot be looked at (error %u): right-click this program, \"Run as administrator\".\r\n", exe, GetLastError());
        if (!quiet) MessageBoxW(NULL, L"The program cannot be looked at.\n\nRight-click this file and choose \"Run as administrator\".", L"VistaExt", MB_ICONWARNING | MB_TOPMOST);
        return 3;
    }
    if (!dir[0]) {
        GetLocalTime(&t);
        SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, p);
        wsprintfW(dir, L"%s\\VistaExt hang %04u-%02u-%02u %02u.%02u.%02u", p, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    }
    CreateDirectoryW(dir, NULL);
    vx_wcscpyn(file, dir, MAX_PATH); vx_wcscatn(file, L"\\hang.txt", MAX_PATH);
    g_text = CreateFileW(file, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    if (g_text == INVALID_HANDLE_VALUE) { con_print(L"%s cannot be written (error %u)\r\n", file, GetLastError()); return 4; }
    con_print(L"Looking at %s (process %u). This takes about half a minute; leave it open...\r\n", exe, g_pid);

    GetSystemDirectoryW(p, MAX_PATH);
    vx_wcscatn(p, L"\\dbghelp.dll", MAX_PATH);
    if ((g_dbg = LoadLibraryW(p))) { LOOK_UP(p_options, "SymSetOptions"); LOOK_UP(p_init, "SymInitializeW"); LOOK_UP(p_sym, "SymFromAddrW"); LOOK_UP(p_walk, "StackWalk64"); }
    list_modules(g_pid);
    if (p_options) p_options(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
    if (p_init && !p_init(g_proc, L"", TRUE)) p_walk = NULL;

    out(L"\xFEFF" L"What a program that hangs is doing (VistaExt's vxhang)\r\n\r\n");
    os.dwOSVersionInfoSize = sizeof(os);
    GetVersionExW(&os);
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatusEx(&ms);
    m.WorkingSetSize = m.PagefileUsage = 0;
    GetProcessMemoryInfo(g_proc, &m, sizeof(m));
    SAY(L"Program    %s, process %u (%u of that name), uses %u MB, has asked for %u MB\r\n", exe, g_pid, many, (DWORD)(m.WorkingSetSize >> 20), (DWORD)(m.PagefileUsage >> 20));
    SAY(L"Windows    %u.%u.%u %s, memory %u MB, %u MB free\r\n", os.dwMajorVersion, os.dwMinorVersion, os.dwBuildNumber, os.szCSDVersion, (DWORD)(ms.ullTotalPhys >> 20), (DWORD)(ms.ullAvailPhys >> 20));
    dd.cb = sizeof(dd);
    for (i = 0; EnumDisplayDevicesW(NULL, i, &dd, 0); i++) if (dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) SAY(L"Graphics   %s\r\n", dd.DeviceString);
    out(L"\r\nIts windows\r\n");
    EnumWindows(on_window, 0);

    for (round = 1; round <= 3; round++) {
        DWORD busy = 0;
        threads();
        Sleep(5000);
        for (i = 0; i < g_n; i++) { g_t[i].t1 = used(g_t[i].h); g_t[i].ms = (DWORD)((g_t[i].t1 - g_t[i].t0) / 10000); busy += g_t[i].ms; }
        sort();
        SAY(L"\r\n==== Look %d of 3: %d threads, %u ms of processor time in 5 seconds ====\r\n", round, g_n, busy);
        loader_lock();
        for (i = 0; i < g_n; i++)
            if (round == 1 || g_t[i].window || g_t[i].ms > 50) stack(&g_t[i], round == 1 && !g_t[i].window ? 24 : 48);
        con_print(L"  %d of 3\r\n", round);
    }
    profile();
    out(L"\r\n==== Files loaded ====\r\n");
    for (i = 0; i < g_nmod; i++) {
        version_of(g_mod[i].path, v);
        wsprintfW(g_line, L"  0x");
        hex(g_line + 4, g_mod[i].base, sizeof(void *) * 2);
        vx_wcscatn(g_line, L"  ", 1200); vx_wcscatn(g_line, g_mod[i].path, 1200); vx_wcscatn(g_line, L"  ", 1200); vx_wcscatn(g_line, v, 1200); vx_wcscatn(g_line, L"\r\n", 1200);
        out(g_line);
    }
    out(L"\r\n(complete)\r\n");
    CloseHandle(g_text);

    ExpandEnvironmentStringsW(L"%ProgramData%\\VistaExt\\VistaExt.log", p, MAX_PATH);
    copy_to(p, dir, L"VistaExt.log");
    if (g_nmod) {                                            /* ...\game\bin\win64\cs2.exe -> ...\game\csgo\console.log (-condebug) */
        int k;
        vx_wcscpyn(p, g_mod[0].path, MAX_PATH);
        for (k = 0; k < 3; k++) { for (i = (int)vx_wcslen(p); i && p[i] != '\\'; i--) {} p[i] = 0; }
        vx_wcscatn(p, L"\\csgo\\console.log", MAX_PATH);
        copy_to(p, dir, L"console.log");
    }
    con_print(L"Done: %s\r\n", dir);
    if (!quiet) {
        wsprintfW(g_line, L"Done. The folder is on your desktop:\n\n%s\n\nYou can close the game now (Task Manager, End Process).", dir);
        MessageBoxW(NULL, g_line, L"VistaExt", MB_ICONINFORMATION | MB_TOPMOST);
    }
    return 0;
}
