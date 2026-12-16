/* dump.c - vxwatch /dump: a crash dump and a readable stack of a program that
 * is about to end because nothing caught an exception.
 *
 *   vxwatch /dump <process> <process id> <thread id> <EXCEPTION_POINTERS> <dump file> <text file>
 *
 * VistaExt's service starts this while the program waits for it (vxauto/
 * reports.c). Not the service itself, because dbghelp reads what the program
 * has in memory: here that happens with the program's own user's rights, and
 * nothing more. The process and both files are handles it inherits, so it
 * needs no right to the report's folder. It is a program of the same kind
 * (32/64-bit) as the one that crashed: dbghelp reads the exception's record
 * and registers the way its own kind lays them out.
 * Microsoft Learn: MiniDumpWriteDump ("should be called from a separate
 * process if at all possible"), StackWalk64. */
#include "../common/vx.h"
#include "dump.h"
#include <dbghelp.h>
#include <tlhelp32.h>

static HANDLE g_proc, g_text;
static HMODULE g_dbg;

static BOOL (WINAPI *p_write)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION, PVOID, PVOID);
static DWORD (WINAPI *p_options)(DWORD);
static BOOL (WINAPI *p_init)(HANDLE, PCWSTR, BOOL);
static BOOL (WINAPI *p_sym)(HANDLE, DWORD64, PDWORD64, PSYMBOL_INFOW);
static BOOL (WINAPI *p_walk)(DWORD, HANDLE, HANDLE, LPSTACKFRAME64, PVOID, PREAD_PROCESS_MEMORY_ROUTINE64,
                             PFUNCTION_TABLE_ACCESS_ROUTINE64, PGET_MODULE_BASE_ROUTINE64, PTRANSLATE_ADDRESS_ROUTINE64);

#define LOOK_UP(var, name) (*(FARPROC *)&(var) = GetProcAddress(g_dbg, name))

static void out(const WCHAR *t)
{
    static char u8[6000];
    DWORD put;
    int n = WideCharToMultiByte(CP_UTF8, 0, t, -1, u8, sizeof(u8), NULL, NULL);
    if (n > 1) WriteFile(g_text, u8, (DWORD)n - 1, &put, NULL);
}

static void hex(WCHAR *o, ULONGLONG v, int digits)
{
    int i;
    for (i = 0; i < digits; i++) o[i] = L"0123456789abcdef"[(v >> ((digits - 1 - i) * 4)) & 15];
    o[digits] = 0;
}

/* the modules, for "name+offset" and the list at the end */
#define MODULES 400
static struct { ULONG_PTR base; DWORD size; WCHAR name[64]; WCHAR path[MAX_PATH]; } g_mod[MODULES];
static int g_nmod;

static void list_modules(DWORD pid)
{
    HANDLE s;
    MODULEENTRY32W me;
    int tries;
    /* fails with ERROR_BAD_LENGTH while a module is being loaded: again then */
    for (tries = 0; tries < 10; tries++) {
        s = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
        if (s != INVALID_HANDLE_VALUE || GetLastError() != ERROR_BAD_LENGTH) break;
    }
    if (s == INVALID_HANDLE_VALUE) return;
    me.dwSize = sizeof(me);
    if (Module32FirstW(s, &me)) do {
        g_mod[g_nmod].base = (ULONG_PTR)me.modBaseAddr;
        g_mod[g_nmod].size = me.modBaseSize;
        vx_wcscpyn(g_mod[g_nmod].name, me.szModule, 64);
        vx_wcscpyn(g_mod[g_nmod].path, me.szExePath, MAX_PATH);
    } while (++g_nmod < MODULES && Module32NextW(s, &me));
    CloseHandle(s);
}

/* "ntdll.dll+0x1234 (RtlUserThreadStart+0x21)" */
static void place(ULONG_PTR a, WCHAR *o, SIZE_T cch)
{
    static union { SYMBOL_INFOW si; BYTE raw[sizeof(SYMBOL_INFOW) + 200 * sizeof(WCHAR)]; } sym;
    DWORD64 off = 0;
    WCHAR h[20];
    int i;
    for (i = 0; i < g_nmod && !(a >= g_mod[i].base && a - g_mod[i].base < g_mod[i].size); i++) ;
    if (i < g_nmod) { vx_wcscpyn(o, g_mod[i].name, cch); vx_wcscatn(o, L"+0x", cch); hex(h, a - g_mod[i].base, 8); }
    else { vx_wcscpyn(o, L"no module, 0x", cch); hex(h, a, sizeof(a) * 2); }
    vx_wcscatn(o, h, cch);
    vx_memset(&sym, 0, sizeof(sym));
    sym.si.SizeOfStruct = sizeof(SYMBOL_INFOW);
    sym.si.MaxNameLen = 200;
    if (i < g_nmod && p_sym && p_sym(g_proc, a, &off, &sym.si) && sym.si.Name[0] && off < 0x100000) {
        vx_wcscatn(o, L"  (", cch);
        vx_wcscatn(o, sym.si.Name, cch);
        vx_wcscatn(o, L"+0x", cch);
        hex(h, off, off > 0xFFFF ? 6 : 4);
        vx_wcscatn(o, h, cch);
        vx_wcscatn(o, L")", cch);
    }
}

static void walk(HANDLE thread, CONTEXT *c, int most)
{
    static STACKFRAME64 f;
    static WCHAR line[500], at[420];
    DWORD machine;
    int i;
    vx_memset(&f, 0, sizeof(f));
    f.AddrPC.Mode = f.AddrStack.Mode = f.AddrFrame.Mode = AddrModeFlat;
#ifdef _WIN64
    machine = IMAGE_FILE_MACHINE_AMD64;
    f.AddrPC.Offset = c->Rip; f.AddrStack.Offset = c->Rsp; f.AddrFrame.Offset = c->Rbp;
#else
    machine = IMAGE_FILE_MACHINE_I386;
    f.AddrPC.Offset = c->Eip; f.AddrStack.Offset = c->Esp; f.AddrFrame.Offset = c->Ebp;
#endif
    for (i = 0; i < most; i++) {
        if (p_walk) {
            if (!p_walk(machine, g_proc, thread, &f, c, NULL, (PFUNCTION_TABLE_ACCESS_ROUTINE64)(void *)GetProcAddress(g_dbg, "SymFunctionTableAccess64"),
                        (PGET_MODULE_BASE_ROUTINE64)(void *)GetProcAddress(g_dbg, "SymGetModuleBase64"), NULL)) break;
        } else if (i) break;
        if (!f.AddrPC.Offset && i) break;
        place((ULONG_PTR)f.AddrPC.Offset, at, 420);
        wsprintfW(line, L"  %2d  ", i);
        vx_wcscatn(line, at, 500);
        vx_wcscatn(line, L"\r\n", 500);
        out(line);
    }
}

static void registers(const CONTEXT *c)
{
#ifdef _WIN64
    const struct { const WCHAR *n; ULONGLONG v; } r[] = {
        { L"rax", c->Rax }, { L"rbx", c->Rbx }, { L"rcx", c->Rcx }, { L"rdx", c->Rdx }, { L"rsi", c->Rsi }, { L"rdi", c->Rdi },
        { L"rbp", c->Rbp }, { L"rsp", c->Rsp }, { L"r8 ", c->R8 }, { L"r9 ", c->R9 }, { L"r10", c->R10 }, { L"r11", c->R11 },
        { L"r12", c->R12 }, { L"r13", c->R13 }, { L"r14", c->R14 }, { L"r15", c->R15 }, { L"rip", c->Rip } };
#else
    const struct { const WCHAR *n; ULONGLONG v; } r[] = {
        { L"eax", c->Eax }, { L"ebx", c->Ebx }, { L"ecx", c->Ecx }, { L"edx", c->Edx }, { L"esi", c->Esi }, { L"edi", c->Edi },
        { L"ebp", c->Ebp }, { L"esp", c->Esp }, { L"eip", c->Eip } };
#endif
    static WCHAR line[200];
    WCHAR h[20];
    int i, n = sizeof(r) / sizeof(r[0]);
    out(L"\r\nProcessor registers\r\n");
    for (i = 0; i < n; i++) {
        if (i % 4 == 0) vx_wcscpyn(line, L"  ", 200);
        vx_wcscatn(line, r[i].n, 200);
        vx_wcscatn(line, L"=", 200);
        hex(h, r[i].v, sizeof(void *) * 2);
        vx_wcscatn(line, h, 200);
        vx_wcscatn(line, i % 4 == 3 || i == n - 1 ? L"\r\n" : L"  ", 200);
        if (i % 4 == 3 || i == n - 1) out(line);
    }
}

static void other_threads(DWORD pid, DWORD crashed)
{
    static CONTEXT c;
    static WCHAR line[100];
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0), t;
    THREADENTRY32 te;
    int n = 0;
    if (s == INVALID_HANDLE_VALUE) return;
    te.dwSize = sizeof(te);
    if (Thread32First(s, &te)) do {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == crashed) continue;
        if (!(t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID))) continue;
        if (SuspendThread(t) != (DWORD)-1) {
            c.ContextFlags = CONTEXT_FULL;
            if (GetThreadContext(t, &c)) {
                wsprintfW(line, L"\r\nThread %u\r\n", te.th32ThreadID);
                out(line);
                walk(t, &c, 12);
                n++;
            }
            ResumeThread(t);
        }
        CloseHandle(t);
    } while (n < 16 && Thread32Next(s, &te));
    CloseHandle(s);
}

/* a file's version, e.g. "6.0.6002.18005" */
static void version_of(const WCHAR *path, WCHAR *o)
{
    static BYTE d[8192];
    static HMODULE v;
    static DWORD (WINAPI *size_fn)(LPCWSTR, LPDWORD);
    static BOOL (WINAPI *info)(LPCWSTR, DWORD, DWORD, LPVOID);
    static BOOL (WINAPI *query)(LPCVOID, LPCWSTR, LPVOID *, PUINT);
    VS_FIXEDFILEINFO *fi;
    DWORD sz;
    UINT n;
    o[0] = 0;
    if (!v) {
        WCHAR sys[MAX_PATH];
        GetSystemDirectoryW(sys, MAX_PATH);
        vx_wcscatn(sys, L"\\version.dll", MAX_PATH);
        if (!(v = LoadLibraryW(sys))) return;
        *(FARPROC *)&size_fn = GetProcAddress(v, "GetFileVersionInfoSizeW");
        *(FARPROC *)&info = GetProcAddress(v, "GetFileVersionInfoW");
        *(FARPROC *)&query = GetProcAddress(v, "VerQueryValueW");
    }
    sz = size_fn ? size_fn(path, NULL) : 0;
    if (sz && sz <= sizeof(d) && info && query && info(path, 0, sz, d) && query(d, L"\\", (void **)&fi, &n) && n >= sizeof(*fi))
        wsprintfW(o, L"%u.%u.%u.%u", HIWORD(fi->dwFileVersionMS), LOWORD(fi->dwFileVersionMS), HIWORD(fi->dwFileVersionLS),
                  LOWORD(fi->dwFileVersionLS));
}

int make_dump(HANDLE proc, DWORD pid, DWORD tid, ULONG_PTR ep, HANDLE dump, HANDLE text)
{
    static WCHAR path[MAX_PATH], line[700], at[420];
    static EXCEPTION_RECORD er;
    static CONTEXT c;
    EXCEPTION_POINTERS p;
    MINIDUMP_EXCEPTION_INFORMATION mi;
    SIZE_T got;
    HANDLE t;
    WCHAR h[20];
    int i;
    BOOL ok = FALSE, have;
    g_proc = proc;
    g_text = text;
    GetSystemDirectoryW(path, MAX_PATH);                     /* Windows' own (the program may have one of its own) */
    vx_wcscatn(path, L"\\dbghelp.dll", MAX_PATH);
    if ((g_dbg = LoadLibraryW(path))) {
        LOOK_UP(p_write, "MiniDumpWriteDump");
        LOOK_UP(p_options, "SymSetOptions");
        LOOK_UP(p_init, "SymInitializeW");
        LOOK_UP(p_sym, "SymFromAddrW");
        LOOK_UP(p_walk, "StackWalk64");
    }
    /* the dump first: the text is only a convenience */
    mi.ThreadId = tid;
    mi.ExceptionPointers = (EXCEPTION_POINTERS *)ep;
    mi.ClientPointers = TRUE;                                /* the record is in the program's memory */
    if (p_write) {
        ok = p_write(proc, pid, dump, MiniDumpNormal | MiniDumpWithUnloadedModules | MiniDumpWithIndirectlyReferencedMemory |
                     MiniDumpWithProcessThreadData, ep ? &mi : NULL, NULL, NULL);
        if (!ok) ok = p_write(proc, pid, dump, MiniDumpNormal, ep ? &mi : NULL, NULL, NULL);
    }
    out(L"\xFEFF" L"Where the program was when it stopped (made by VistaExt; crash.dmp has the same for a debugger)\r\n");
    if (!ok) { wsprintfW(line, L"The dump could not be made (error 0x%08X).\r\n", GetLastError()); out(line); }
    list_modules(pid);
    if (p_options) p_options(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
    /* only what the files themselves export: no search, no downloads */
    if (p_init && !p_init(proc, L"", TRUE)) p_walk = NULL;
    have = ep && ReadProcessMemory(proc, (void *)ep, &p, sizeof(p), &got) && got == sizeof(p) &&
           ReadProcessMemory(proc, p.ExceptionRecord, &er, sizeof(er), &got) && got == sizeof(er) &&
           ReadProcessMemory(proc, p.ContextRecord, &c, sizeof(c), &got) && got == sizeof(c);
    if (have) {
        wsprintfW(line, L"\r\nException 0x%08X on thread %u at ", er.ExceptionCode, tid);
        place((ULONG_PTR)er.ExceptionAddress, at, 420);
        vx_wcscatn(line, at, 700);
        vx_wcscatn(line, L"\r\n", 700);
        out(line);
        if (er.ExceptionCode == 0xC0000005 && er.NumberParameters >= 2) {
            vx_wcscpyn(line, er.ExceptionInformation[0] == 1 ? L"  it wrote to 0x" : er.ExceptionInformation[0] == 8 ?
                       L"  it tried to run code at 0x" : L"  it read from 0x", 700);
            hex(h, er.ExceptionInformation[1], sizeof(void *) * 2);
            vx_wcscatn(line, h, 700);
            vx_wcscatn(line, er.ExceptionInformation[1] < 0x10000 ? L" (an address near 0: a pointer that was never set)\r\n" : L"\r\n", 700);
            out(line);
        }
        registers(&c);
        out(L"\r\nStack of that thread (innermost first)\r\n");
        t = OpenThread(THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
        walk(t, &c, 64);
        if (t) CloseHandle(t);
    }
    other_threads(pid, tid);
    out(L"\r\nFiles loaded\r\n");
    for (i = 0; i < g_nmod; i++) {
        WCHAR v[40];
        version_of(g_mod[i].path, v);
        vx_wcscpyn(line, L"  0x", 700);
        hex(h, g_mod[i].base, sizeof(void *) * 2);
        vx_wcscatn(line, h, 700);
        vx_wcscatn(line, L"  ", 700);
        vx_wcscatn(line, g_mod[i].path, 700);
        if (v[0]) { vx_wcscatn(line, L"  ", 700); vx_wcscatn(line, v, 700); }
        vx_wcscatn(line, L"\r\n", 700);
        out(line);
    }
    return ok ? 0 : 1;
}
