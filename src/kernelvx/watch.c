/* watch.c - what is known about a program VistaExt runs when it goes wrong.
 *
 * kernelvx keeps a small shared block (vx_watch, common/vx.h) for the program:
 * its last serious exception and where it was, the program's own last words,
 * and the last functions and DLLs it asked Windows for and did not get. Two
 * others read it, also after the program has ended:
 *  - VistaExt's service, for the automatic error reports (vxauto/reports.c),
 *    for every program VistaExt runs, unless they are switched off. A program
 *    that is about to end because nothing caught an exception also waits
 *    while the service makes a crash dump of it;
 *  - vxwatch.exe, the crash window, for the main process of a windowed
 *    program, unless the user turned it off for that program.
 * With neither, nothing here is set up. */
#include "kernelvx_int.h"
#include <winternl.h>
#include "../common/ntpipe.h"

static vx_watch *g_watch;
static HANDLE g_watch_sec;
static BOOL g_reports;          /* the service wants to know (HKLM\\SOFTWARE\\VistaExt "Reports") */
static BOOL g_window;           /* this program gets a crash window */

static void hex32(WCHAR *o, ULONG_PTR v)
{
    int i, n = sizeof(ULONG_PTR) * 2, lead = 1, k = 0;
    o[k++] = '0'; o[k++] = 'x';
    for (i = n - 1; i >= 0; i--) {
        int d = (int)((v >> (i * 4)) & 15);
        if (d || !lead || i == 0) { o[k++] = L"0123456789abcdef"[d]; lead = 0; }
    }
    o[k] = 0;
}

static BOOL serious(DWORD c)
{
    switch (c) {
    case 0xC0000005: case 0x80000003: case 0xC000001D: case 0xC0000409: case 0xC0000374:
    case 0xC00000FD: case 0xC0000094: case 0xC0000096: case 0xC0000602: case 0xC0000417:
        return TRUE;
    }
    return FALSE;
}

/* The program's own last words: programs that stop themselves on a failed
 * check usually format the reason on the stack just before (Chromium's
 * "FATAL: Check failed", C/C++ "Assertion failed", Rust "panicked at",
 * .NET and Qt "Unhandled exception" / "fatal error", abort messages). The
 * first text near the stack pointer, ANSI or UTF-16, of at least 20
 * characters that contains one of these words is kept. */
static const char *const g_last_words[] = { "fatal", "check failed", "assert", "panic", "unhandled", "abort", "terminate" };

static char low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

/* run of n characters at s (step 1 = ANSI, 2 = UTF-16): does it contain a keyword? */
static BOOL has_last_words(const BYTE *s, ULONG_PTR n, int step)
{
    unsigned w;
    ULONG_PTR k, j;
    for (w = 0; w < sizeof(g_last_words) / sizeof(g_last_words[0]); w++) {
        const char *kw = g_last_words[w];
        ULONG_PTR kl = vx_strlen(kw);
        for (k = 0; k + kl <= n; k++) {
            for (j = 0; j < kl && low((char)s[(k + j) * step]) == kw[j]; j++) ;
            if (j == kl) return TRUE;
        }
    }
    return FALSE;
}

static BOOL printable(BYTE c) { return c >= 0x20 && c < 0x7f; }

static void stack_message(ULONG_PTR sp)
{
    NT_TIB *tib = (NT_TIB *)NtCurrentTeb();
    ULONG_PTR top = (ULONG_PTR)tib->StackBase, lim = (ULONG_PTR)tib->StackLimit, end = sp + 16384, i;
    const BYTE *m = (const BYTE *)sp;
    int step;
    if (!sp || sp < lim || sp >= top) return;
    if (end < sp || end > top) end = top;
    for (step = 1; step <= 2; step++) {
        ULONG_PTR run = 0, start = 0, align;
        for (align = 0; align < (ULONG_PTR)step; align++) {
            run = 0;
            for (i = align; i <= end - sp; i += step) {          /* (one past the end: ends a run there) */
                BOOL ok = i + step <= end - sp && printable(m[i]) && (step == 1 || m[i + 1] == 0);
                if (ok) { if (!run) start = i; run++; continue; }
                if (run >= 20 && has_last_words(m + start, run, step)) {
                    ULONG_PTR n = run < 399 ? run : 399, q;
                    for (q = 0; q < n; q++) g_watch->message[q] = (WCHAR)m[start + q * step];
                    g_watch->message[n] = 0;
                    return;
                }
                run = 0;
            }
        }
    }
}

/* The module an address belongs to, without the loader's lock (an
 * exception can come while another thread holds it): the image mapping that
 * contains the address, and that mapping's file name. */
/* the last region looked up (watch_veh runs one at a time): Java, .NET and
 * WebAssembly raise access violations on purpose, many in the same module
 * or the same generated-code region - those then cost no system call */
static ULONG_PTR g_last_lo, g_last_hi, g_last_base;
static WCHAR g_last_name[104];
static BOOL g_last_image;

static void where_of(void *a)
{
    static union { struct { USHORT len, max; WCHAR *buf; } us; BYTE raw[sizeof(void *) * 2 + 1040]; } nb;
    MEMORY_BASIC_INFORMATION mbi;
    WCHAR *w = g_watch->where, *b, *e;
    SIZE_T n;
    if ((ULONG_PTR)a >= g_last_lo && (ULONG_PTR)a < g_last_hi) {
        if (!g_last_image) { hex32(w, (ULONG_PTR)a); return; }
        vx_wcscpyn(w, g_last_name, 104);
        n = vx_wcslen(w);
        hex32(w + n, (ULONG_PTR)a - g_last_base);
        return;
    }
    g_last_lo = g_last_hi = 0;
    if (!VirtualQuery(a, &mbi, sizeof(mbi))) { hex32(w, (ULONG_PTR)a); return; }
    if (mbi.Type != MEM_IMAGE) {
        g_last_lo = (ULONG_PTR)mbi.BaseAddress;
        g_last_hi = g_last_lo + mbi.RegionSize;
        g_last_image = FALSE;
        hex32(w, (ULONG_PTR)a);
        return;
    }
    if (mbi.Type == MEM_IMAGE && mbi.AllocationBase &&
        NtQueryVirtualMemory(GetCurrentProcess(), mbi.AllocationBase, (MEMORY_INFORMATION_CLASS)2 /* MemoryMappedFilenameInformation */,
                             &nb, sizeof(nb) - sizeof(WCHAR), NULL) >= 0 && nb.us.buf && nb.us.len) {
        e = nb.us.buf + nb.us.len / sizeof(WCHAR);
        for (b = e; b > nb.us.buf && b[-1] != '\\'; b--) ;
        for (n = 0; b < e && n < 100; ) w[n++] = *b++;
        w[n++] = '+';
        w[n] = 0;
        /* the whole image counts for the next time: its size from its own header */
        {
            const IMAGE_DOS_HEADER *dh = mbi.AllocationBase;
            const IMAGE_NT_HEADERS *nh = (const IMAGE_NT_HEADERS *)((const BYTE *)dh + dh->e_lfanew);
            if (dh->e_magic == IMAGE_DOS_SIGNATURE && dh->e_lfanew > 0 && dh->e_lfanew < 0x1000 &&
                nh->Signature == IMAGE_NT_SIGNATURE) {
                g_last_base = g_last_lo = (ULONG_PTR)mbi.AllocationBase;
                g_last_hi = g_last_lo + nh->OptionalHeader.SizeOfImage;
                g_last_image = TRUE;
                vx_wcscpyn(g_last_name, w, 104);
            }
        }
        hex32(w + n, (ULONG_PTR)a - (ULONG_PTR)mbi.AllocationBase);
    } else hex32(w, (ULONG_PTR)a);
}

/* the instruction at an address (which may not be readable) */
static void code_at(const void *a)
{
    SIZE_T got = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), a, g_watch->bytes, sizeof(g_watch->bytes), &got)) got = 0;
    g_watch->nbytes = (DWORD)got;
}

/* "module+offset": is the module one of VistaExt's? */
static BOOL in_vistaext(const WCHAR *w)
{
    SIZE_T n = 0;
    while (w[n] && w[n] != '+') n++;
    return w[n] && ((n == 10 && !vx_wcsnicmp(w, L"vxload.dll", 10)) || (n > 6 && !vx_wcsnicmp(w + n - 6, L"vx.dll", 6)) ||
                    (n == 9 && !vx_wcsnicmp(w, L"vxapi.dll", 9)) || (n == 7 && !vx_wcsnicmp(w, L"tbx.dll", 7)));
}

static volatile LONG g_busy;    /* one thread at a time writes the block */
static void ask_for_dump(EXCEPTION_POINTERS *ep);

/* Called for every exception in the program, also for ones it handles
 * itself (Java, .NET and WebAssembly use access violations on purpose), so
 * it does very little: no loader calls, little stack (it may run on the
 * last page of an overflowed stack), and one thread at a time. */
static LONG CALLBACK watch_veh(EXCEPTION_POINTERS *ep)
{
    DWORD c = ep->ExceptionRecord->ExceptionCode;
    BOOL fast = FALSE, now;
    ULONG_PTR sp;
    if (!serious(c) || InterlockedExchange(&g_busy, 1)) return EXCEPTION_CONTINUE_SEARCH;
    g_watch->code = (LONG)c;
    where_of(ep->ExceptionRecord->ExceptionAddress);
#ifdef _WIN64
    sp = ep->ContextRecord->Rsp;
#else
    sp = ep->ContextRecord->Esp;
#endif
    /* "fail fast" (int 29h) on a Windows that does not know it: "typically
     * ... an access violation" (Microsoft Learn, __fastfail), seen on Vista
     * and 7 without an address (-1) */
    if (c == 0xC0000005 && ep->ExceptionRecord->NumberParameters > 1 && ep->ExceptionRecord->ExceptionInformation[1] == (ULONG_PTR)-1) {
        code_at(ep->ExceptionRecord->ExceptionAddress);
        if (g_watch->nbytes > 1 && g_watch->bytes[0] == 0xCD && g_watch->bytes[1] == 0x29) {
            g_watch->code = (LONG)(c = 0xC0000409);
            fast = TRUE;
        }
    }
    if (c == 0xC000001D) code_at(ep->ExceptionRecord->ExceptionAddress);
    if (c == 0x80000003 || c == 0xC000001D || c == 0xC0000409) stack_message(sp);
    /* The end of the program for certain, or a mistake of VistaExt's: the dump
     * is made now. Chrome and Electron programs have a handler of their own
     * around their scripts, which ends the program before the filter below is
     * asked. (Other crashes inside their scripts have a place, but no dump.) */
    /* An access violation in VistaExt's code is asked for at once too:
     * VistaExt has no handler of its own (no __try anywhere), so it is a crash
     * unless the program catches a bad pointer it passed. Then the thread
     * waits once, while the service writes the dump (ask_for_dump: once per
     * process). Asked only in the filter below, such a crash in a Chromium or
     * Electron program, whose handler ends it first, left no dump: VistaExt's
     * own crashes, the ones its dumps are for (VM test "a crash dump all the
     * same"; Beta 1.8 test 1 had taken this out). */
    now = fast || (c == 0xC0000005 && in_vistaext(g_watch->where));
    InterlockedExchange(&g_busy, 0);
    if (now) ask_for_dump(ep);
    return EXCEPTION_CONTINUE_SEARCH;
}

/* ---- an exception nothing caught ---------------------------------------------
 * Windows calls the process's "unhandled exception filter" then - kernel32's,
 * which the program may have given a filter of its own to call. VistaExt's is
 * put in front of it (RtlSetUnhandledExceptionFilter; exported by ntdll on
 * Vista, 7 and 8), does its part once, and goes on to kernel32's, so that
 * everything else happens as it would without VistaExt. */
static LPTOP_LEVEL_EXCEPTION_FILTER g_windows_filter;

static BOOL peek(ULONG_PTR a, void *out, SIZE_T n)
{
    SIZE_T got = 0;
    return a && ReadProcessMemory(GetCurrentProcess(), (void *)a, out, n, &got) && got == n;
}

/* an ASCII text at a (as much as can be read), at the end of out */
static void peek_text(ULONG_PTR a, WCHAR *out, SIZE_T cch)
{
    SIZE_T n = vx_wcslen(out);
    char c;
    while (n + 1 < cch && peek(a++, &c, 1) && c) out[n++] = (BYTE)c < 0x20 ? ' ' : (WCHAR)(BYTE)c;
    out[n] = 0;
}

/* Visual C++: the name of the class thrown, and the text of a std::exception.
 * The layout is the compiler's (public in its ehdata.h): the exception's
 * parameters are a magic number, the object, its ThrowInfo, and on x64 the
 * image the 32-bit addresses in it count from. Everything is read with
 * checks: the program's memory may be damaged. */
static void cpp_message(const EXCEPTION_RECORD *er)
{
    ULONG_PTR base = 0, name, what;
    DWORD ti[4], n, i, e, ct[2];
    WCHAR cls[160], first[160] = L"", *m = g_watch->message;
    BOOL std_ex = FALSE;
    if (er->ExceptionCode != 0xE06D7363 || er->NumberParameters < 3) return;
#ifdef _WIN64
    if (er->NumberParameters < 4) return;
    base = er->ExceptionInformation[3];
#endif
    if (!peek(er->ExceptionInformation[2], ti, sizeof(ti)) || !ti[3] || !peek(base + ti[3], &n, 4) || n > 32) return;
    for (i = 0; i < n; i++) {
        if (!peek(base + ti[3] + 4 + 4 * i, &e, 4) || !peek(base + e, ct, sizeof(ct)) || !ct[1]) break;
        name = base + ct[1] + 2 * sizeof(void *);
        cls[0] = 0;
        peek_text(name, cls, 160);                          /* ".?AVruntime_error@std@@" */
        if (!i) vx_wcscpyn(first, cls, 160);
        if (!vx_wcsicmp(cls, L".?AVexception@std@@")) std_ex = TRUE;
    }
    if (!first[0]) return;
    vx_wcscpyn(m, L"C++ exception ", 400);
    vx_wcscatn(m, first[0] == '.' && first[1] == '?' && vx_wcslen(first) > 4 ? first + 4 : first, 400);
    if (std_ex && peek(er->ExceptionInformation[1] + sizeof(void *), &what, sizeof(what)) && what) {
        vx_wcscatn(m, L": ", 400);
        peek_text(what, m, 400);
    }
}

/* "CRASH <thread> <its EXCEPTION_POINTERS>": the service makes a dump, then answers */
typedef struct { DWORD tid; EXCEPTION_POINTERS *ep; } crash_req;

static DWORD WINAPI send_crash(LPVOID p)
{
    const crash_req *c = p;
    WCHAR req[64];
    ULONG k = ntpipe_add(req, 0, 64, L"CRASH ", 6);
    k = ntpipe_num(req, k, 64, c->tid);
    k = ntpipe_add(req, k, 64, L" ", 1);
    k = ntpipe_num(req, k, 64, (ULONG_PTR)c->ep);
    ntpipe_tell(req, k + 1, 1000, 30000, FALSE);
    return 0;
}

static void ask_for_dump(EXCEPTION_POINTERS *ep)
{
    static volatile LONG once;
    if (!*(vx_peb() + 2 /* BeingDebugged */) && !InterlockedExchange(&once, 1)) {
        const EXCEPTION_RECORD *er = ep->ExceptionRecord;
        crash_req c;
        ULONG_PTR here = (ULONG_PTR)&c, low = *(ULONG_PTR *)((BYTE *)NtCurrentTeb() + VX_TEB_DEALLOCSTACK);
        HANDLE t;
        c.tid = GetCurrentThreadId();
        c.ep = ep;
        if (!InterlockedExchange(&g_busy, 1)) {
            where_of(er->ExceptionAddress);
            code_at(er->ExceptionAddress);
            g_watch->code = er->ExceptionCode == 0xC0000005 && g_watch->nbytes > 1 && g_watch->bytes[0] == 0xCD && g_watch->bytes[1] == 0x29
                                ? (LONG)0xC0000409 : (LONG)er->ExceptionCode;
            cpp_message(er);
            InterlockedExchange(&g_busy, 0);
        }
        /* no room left on this stack: from another thread, if one can start
         * (not while this one holds the loader's lock) */
        if (er->ExceptionCode != STATUS_STACK_OVERFLOW && here - low > 0x8000) send_crash(&c);
        else if ((t = CreateThread(NULL, 0x10000, send_crash, &c, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL))) {
            WaitForSingleObject(t, 35000);
            CloseHandle(t);
        }
    }
}

static LONG WINAPI last_chance(EXCEPTION_POINTERS *ep)
{
    ask_for_dump(ep);
    return g_windows_filter(ep);
}

static void catch_unhandled(void)
{
    LONG (WINAPI *set)(LPTOP_LEVEL_EXCEPTION_FILTER) =
        (LONG (WINAPI *)(LPTOP_LEVEL_EXCEPTION_FILTER))(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlSetUnhandledExceptionFilter");
    g_windows_filter = (LPTOP_LEVEL_EXCEPTION_FILTER)(void *)GetProcAddress(GetModuleHandleW(K32), "UnhandledExceptionFilter");
    if (set && g_windows_filter) set(last_chance);
}

/* ---- what the program asked for and did not get ------------------------------
 * The last VX_MISSING functions (GetProcAddress) and DLLs (LoadLibrary), each
 * once: where a program ends without a word, the last one is often why. */
static SRWLOCK g_missing_lock = SRWLOCK_INIT;

static void note(const WCHAR *t)
{
    DWORD i;
    AcquireSRWLockExclusive(&g_missing_lock);
    for (i = 0; i < VX_MISSING && vx_wcsicmp(g_watch->missing[i], t); i++) ;
    if (i == VX_MISSING) vx_wcscpyn(g_watch->missing[g_watch->nmissing++ % VX_MISSING], t, VX_MISSING_TEXT);
    ReleaseSRWLockExclusive(&g_missing_lock);
}

/* the program asked which Windows this is, and was told the real one: if it
 * closes at once, the service tells it a newer one from then on (reports.c) */
void note_version_read(void)
{
    if (g_watch && !g_watch->version_read) g_watch->version_read = 1;
}

void note_missing(HMODULE h, const char *name)
{
    WCHAR t[VX_MISSING_TEXT], path[MAX_PATH];
    SIZE_T n = 0, i;
    if (!g_watch) return;
    for (; name[n] && n < VX_MISSING_TEXT / 2; n++) t[n] = (WCHAR)(BYTE)name[n];
    t[n] = 0;
    vx_wcscatn(t, L" in ", VX_MISSING_TEXT);
    n = GetModuleFileNameW(h, path, MAX_PATH);
    for (i = n < MAX_PATH ? n : 0; i && path[i - 1] != '\\'; i--) ;
    vx_wcscatn(t, n && n < MAX_PATH ? path + i : L"?", VX_MISSING_TEXT);
    note(t);
}

/* vxno.dll: the program called a function that only says "not supported" */
void WINAPI vx_VxNoteUnsupported(const char *name)
{
    WCHAR t[VX_MISSING_TEXT];
    SIZE_T n;
    if (!g_watch) return;
    for (n = 0; name[n] && n < VX_MISSING_TEXT / 2; n++) t[n] = (WCHAR)(BYTE)name[n];
    t[n] = 0;
    vx_wcscatn(t, L" (called: not supported)", VX_MISSING_TEXT);
    note(t);
}

void note_missing_dll(const WCHAR *name)
{
    WCHAR t[VX_MISSING_TEXT];
    SIZE_T n;
    if (!g_watch) return;
    n = vx_wcslen(name);                                  /* a long path: its end */
    vx_wcscpyn(t, n > VX_MISSING_TEXT - 12 ? name + n - (VX_MISSING_TEXT - 12) : name, VX_MISSING_TEXT);
    vx_wcscatn(t, L" (file)", VX_MISSING_TEXT);
    note(t);
}

/* ---- the crash window ----------------------------------------------------------
 * For a windowed program's main process, vxwatch.exe is started. It waits for
 * the program to end; after a crash code it shows what happened and lets the
 * user restart the program told another Windows version. It gets the block
 * and a handle to the process by inheritance, so it works even if the program
 * dies at once. */
/* Was this process started by the same program (a helper process of a
 * multi-process program: browsers' renderers, Electron helpers, ...)? Then
 * its main process is the one users see and restart. */
static BOOL started_by_itself(const WCHAR *exe)
{
    struct { LONG ExitStatus; PVOID Peb; ULONG_PTR Affinity; LONG Prio; ULONG_PTR Pid, ParentPid; } pbi;
    WCHAR parent[MAX_PATH];
    DWORD n = MAX_PATH;
    HANDLE h;
    BOOL same = FALSE;
    if (NtQueryInformationProcess(GetCurrentProcess(), 0 /* ProcessBasicInformation */, &pbi, sizeof(pbi), NULL) < 0)
        return FALSE;
    if (!(h = OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, (DWORD)pbi.ParentPid))) return FALSE;
    if (QueryFullProcessImageNameW(h, 0, parent, &n)) {
        vx_real_path(parent, parent);
        same = !vx_wcsicmp(parent, exe);
    }
    CloseHandle(h);
    return same;
}

/* A process starts with its parent's error mode, so a program this one starts
 * would have no crash box either, also one VistaExt does not run. The mode
 * VistaExt set is taken off while a process is being started. */
static SRWLOCK g_mode_lock = SRWLOCK_INIT;
static BOOL g_no_box;           /* VistaExt set SEM_NOGPFAULTERRORBOX (the program had not) */
static LONG g_starting;         /* processes being started now */

void child_begin(void)
{
    AcquireSRWLockExclusive(&g_mode_lock);
    if (!g_starting++ && g_no_box) SetErrorMode(GetErrorMode() & ~SEM_NOGPFAULTERRORBOX);
    ReleaseSRWLockExclusive(&g_mode_lock);
}

void child_end(void)
{
    DWORD e = GetLastError();
    AcquireSRWLockExclusive(&g_mode_lock);
    if (!--g_starting && g_no_box) SetErrorMode(GetErrorMode() | SEM_NOGPFAULTERRORBOX);
    ReleaseSRWLockExclusive(&g_mode_lock);
    SetLastError(e);
}

VX_EXPORT void WINAPI vx_VxChildBegin(void) { child_begin(); }
VX_EXPORT void WINAPI vx_VxChildEnd(void) { child_end(); }

static void open_crash_window(void)
{
    WCHAR path[MAX_PATH + 20], cmd[MAX_PATH + 80];
    HANDLE self = GetCurrentProcess(), hp = NULL, hs = NULL, list[2];
    STARTUPINFOEXW si;
    PROCESS_INFORMATION pi;
    SIZE_T sz = 0;
    LPPROC_THREAD_ATTRIBUTE_LIST attr = NULL;
    BOOL ok = FALSE;
    GetSystemDirectoryW(path, MAX_PATH);
    vx_wcscatn(path, L"\\vxwatch.exe", MAX_PATH + 20);
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return;
    if (!DuplicateHandle(self, self, self, &hp, SYNCHRONIZE | PROCESS_QUERY_INFORMATION, TRUE, 0) ||
        !DuplicateHandle(self, g_watch_sec, self, &hs, 0, TRUE, DUPLICATE_SAME_ACCESS)) goto done;
    /* only these two handles go to vxwatch, none of the program's own */
    InitializeProcThreadAttributeList(NULL, 1, 0, &sz);
    if (!(attr = HeapAlloc(GetProcessHeap(), 0, sz)) || !InitializeProcThreadAttributeList(attr, 1, 0, &sz)) goto done;
    list[0] = hp; list[1] = hs;
    if (!UpdateProcThreadAttribute(attr, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, list, sizeof(list), NULL, NULL)) goto done;
    vx_memset(&si, 0, sizeof(si));
    si.StartupInfo.cb = sizeof(si);
    si.lpAttributeList = attr;
    cmd[0] = '"';
    vx_wcscpyn(cmd + 1, path, MAX_PATH + 20);
    vx_wcscatn(cmd, L"\" ", MAX_PATH + 80);
    vx_cat_num(cmd, MAX_PATH + 80, (ULONG_PTR)hp);
    vx_wcscatn(cmd, L" ", MAX_PATH + 80);
    vx_cat_num(cmd, MAX_PATH + 80, (ULONG_PTR)hs);
    /* outside the program's job if allowed, so that it survives the program */
    ok = CreateProcessW(path, cmd, NULL, NULL, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_BREAKAWAY_FROM_JOB,
                        NULL, NULL, &si.StartupInfo, &pi) ||
         CreateProcessW(path, cmd, NULL, NULL, TRUE, EXTENDED_STARTUPINFO_PRESENT, NULL, NULL, &si.StartupInfo, &pi);
    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        /* VistaExt's window replaces Windows Error Reporting's "has stopped
         * working" box, which would otherwise come first and keep the program
         * alive until it is closed. Only now: without vxwatch, Windows' box
         * is the only one there is. */
        AcquireSRWLockExclusive(&g_mode_lock);
        g_no_box = !(GetErrorMode() & SEM_NOGPFAULTERRORBOX);
        if (g_no_box && !g_starting) SetErrorMode(GetErrorMode() | SEM_NOGPFAULTERRORBOX);
        ReleaseSRWLockExclusive(&g_mode_lock);
    }
done:
    if (attr) { DeleteProcThreadAttributeList(attr); HeapFree(GetProcessHeap(), 0, attr); }
    if (hp) CloseHandle(hp);
    if (hs) CloseHandle(hs);
}

static BOOL crash_window_off(const WCHAR *exe)
{
    HKEY k;
    BOOL off = FALSE;
    if (!RegOpenKeyExW(HKEY_CURRENT_USER, VX_REG_NOCRASHWND, 0, KEY_QUERY_VALUE, &k)) {
        off = !RegQueryValueExW(k, exe, NULL, NULL, NULL, NULL);
        RegCloseKey(k);
    }
    return off;
}

/* The rest of the start, on a thread of its own: it runs once the loader is
 * done (no process may be started under its lock), and the program does not
 * wait for it. */
static DWORD WINAPI watch_start(LPVOID unused)
{
    WCHAR req[900];
    ULONG k;
    if (g_reports) {
        /* vxload has said already that it runs; it is not there only in a file
         * that an earlier version changed and that is not put back yet */
        if (!GetModuleHandleW(L"vxload.dll")) {
            k = ntpipe_add(req, 0, 900, L"RUNS p ", 7);
            k = ntpipe_add(req, k, 900, g_watch->cmdline, 900);
            ntpipe_tell(req, k + 1, 1000, 5000, FALSE);
        }
        k = ntpipe_add(req, 0, 900, L"BLOCK ", 6);        /* (the service makes a handle of its own from it) */
        k = ntpipe_num(req, k, 900, (ULONG_PTR)g_watch_sec);
        ntpipe_tell(req, k + 1, 1000, 5000, FALSE);
    }
    if (g_window) open_crash_window();
    return 0;
}

/* (kernelvx's DllMain, only in a program VistaExt runs) */
void start_watch(const WCHAR *exe)
{
    BYTE *base = (BYTE *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nh;
    vx_watch *w;
    HANDLE th;
    if (GetEnvironmentVariableW(L"VX_NO_WATCH", NULL, 0) || !base) return;
    nh = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    g_reports = vx_setting(L"Reports", 1) != 0;
    /* windowed programs only, and not the helper processes of a multi-process
     * program: its main process has the window */
    g_window = nh->OptionalHeader.Subsystem == IMAGE_SUBSYSTEM_WINDOWS_GUI && !started_by_itself(exe) && !crash_window_off(exe);
    if (!g_reports && !g_window) return;
    if (!(g_watch_sec = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(vx_watch), NULL))) return;
    if (!(w = MapViewOfFile(g_watch_sec, FILE_MAP_WRITE, 0, 0, sizeof(vx_watch)))) return;
    w->magic = VX_WATCH_MAGIC;
    vx_wcscpyn(w->exe, exe, MAX_PATH);
    vx_wcscpyn(w->cmdline, GetCommandLineW(), 4096);
    GetCurrentDirectoryW(MAX_PATH, w->cwd);
    g_watch = w;
    AddVectoredExceptionHandler(0, watch_veh);
    if (g_reports) catch_unhandled();
    /* No thread of ours in a sandboxed child: only its first thread has the rights to
     * start up (Chromium lends them to it), and a new one runs the program's own thread
     * callbacks without them. Chromium's ask for random numbers there, once for the whole
     * process: when that failed first on our thread, the first thread waited for it for
     * ever (32-bit Electron 37 on Vista, 12 of 36 starts: the page stayed empty). The service
     * is told from here instead, as vxload tells it that the child runs: without the block,
     * its report of a crash in such a child had an exit code and no place (Steam, Brave). */
    if (in_sandbox()) { g_window = FALSE; watch_start(NULL); return; }
    if ((th = CreateThread(NULL, 0, watch_start, NULL, 0, NULL))) CloseHandle(th);
}
