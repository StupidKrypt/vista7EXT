/* sandboxtest.c - a program VistaExt runs, started the way a browser starts a
 * sandboxed child: the parent makes it suspended and writes over ntdll's
 * NtMapViewOfSection in it, before its first thread runs, so that its own
 * function (in the .exe) sees every mapping. Chromium's sandbox does this (Chrome,
 * Edge, Electron, CEF), Firefox has the same sandbox, and its launcher puts a
 * patch of its own there. Windows 8's loader reports a DLL only after its
 * imports are resolved, so vxload needs that function, too (os_win8_maphook.c).
 *
 *   sandboxtest <kind>     the parent; <kind>: one of g_kinds
 *   exit code: what the child found wrong (0: nothing)
 *
 * The child loads sandboxprobe.dll, which imports SetThreadDescription from
 * kernel32.dll (Windows 10 1607's): that import must go to kernelvx.dll, the
 * sandbox's function must have seen the DLL, and a DLL it refuses must stay out.
 *
 * The patches are the bytes these sources write (read 2026-12-22):
 *   Chromium: sandbox/win/src/resolver_64.cc, resolver_32.cc, service_resolver_32.cc
 *     x64  48 B8 <function> FF E0            mov rax, .. / jmp rax
 *     x86  B8 <n> BA <thunk> FF E2           mov eax, n / mov edx, .. / jmp edx
 *   Firefox: toolkit/xre/dllservices/mozglue/interceptor/PatcherDetour.h
 *     x64  over Chromium's: the address in it is changed
 *          else 49 BB <function> 41 FF E3    mov r11, .. / jmp r11
 *          or, with room below 2 GB, B8 <jump> 48 63 C0 FF E0
 *     x86  E9 <distance>; the first instruction moved elsewhere
 *   An older Chromium (PatcherDetour.h knows it): x64 48 B8 <function> 50 C3  push rax / ret
 *   "near": x64 E9 <distance>, as Microsoft's Detours writes it (on x86 Firefox's is the same)
 *
 * Under Wine (tests/sandbox/run.sh) nothing starts vxload: the child does it
 * itself, as Windows' loader starts a verifier provider. On Windows
 * (tests/vm/cases/sandbox.cmd) it is there. */
#include <windows.h>
#include <winternl.h>
#include "../../src/common/console.h"

typedef NTSTATUS (NTAPI *mvs_fn)(HANDLE, HANDLE, PVOID *, ULONG_PTR, SIZE_T, LARGE_INTEGER *, SIZE_T *, ULONG, ULONG, ULONG);
typedef NTSTATUS (NTAPI *unmap_fn)(HANDLE, PVOID);

/* what the parent writes into the child (at the same addresses: the .exe is not moved) */
static volatile mvs_fn g_chromium_next, g_firefox_next;
/* the child's */
static volatile LONG g_chromium_saw, g_firefox_saw;
static volatile unmap_fn g_refuse;

/* ---- the sandbox's functions: they run before the .exe's imports are there ------- */
/* (a DLL's name is read from its export table, as Chromium does it) */
static BOOL is_probe(void **base, SIZE_T *view)
{
    static const char want[] = "sandboxpro";
    const BYTE *d = base ? *base : NULL;
    const IMAGE_NT_HEADERS *nh;
    const IMAGE_DATA_DIRECTORY *dir;
    const char *name;
    int i;
    if (!d || !view || *view < 0x1000 || *(const WORD *)d != IMAGE_DOS_SIGNATURE || ((const IMAGE_DOS_HEADER *)d)->e_lfanew > 0x800) return FALSE;
    nh = (const void *)(d + ((const IMAGE_DOS_HEADER *)d)->e_lfanew);
    if (nh->Signature != IMAGE_NT_SIGNATURE || nh->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR_MAGIC ||
        nh->OptionalHeader.SizeOfImage > *view) return FALSE;
    dir = &nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dir->VirtualAddress) return FALSE;
    name = (const char *)d + ((const IMAGE_EXPORT_DIRECTORY *)(d + dir->VirtualAddress))->Name;
    for (i = 0; want[i] && name[i] == want[i]; i++) ;
    return !want[i];
}

static NTSTATUS NTAPI firefox_mvs(HANDLE sec, HANDLE proc, PVOID *base, ULONG_PTR zb, SIZE_T commit, LARGE_INTEGER *off,
                                  SIZE_T *view, ULONG inh, ULONG at, ULONG prot)
{
    NTSTATUS st = g_firefox_next(sec, proc, base, zb, commit, off, view, inh, at, prot);
    if (st >= 0 && proc == (HANDLE)(LONG_PTR)-1 && is_probe(base, view)) g_firefox_saw++;
    return st;
}

#ifdef _WIN64
static NTSTATUS NTAPI chromium_mvs(HANDLE sec, HANDLE proc, PVOID *base, ULONG_PTR zb, SIZE_T commit, LARGE_INTEGER *off,
                                   SIZE_T *view, ULONG inh, ULONG at, ULONG prot)
{
    mvs_fn next = g_chromium_next;
#else
/* (32-bit: one more argument in front, the original function) */
static NTSTATUS NTAPI chromium_mvs(mvs_fn next, HANDLE sec, HANDLE proc, PVOID *base, ULONG_PTR zb, SIZE_T commit, LARGE_INTEGER *off,
                                   SIZE_T *view, ULONG inh, ULONG at, ULONG prot)
{
#endif
    NTSTATUS st = next(sec, proc, base, zb, commit, off, view, inh, at, prot);
    if (st >= 0 && proc == (HANDLE)(LONG_PTR)-1 && is_probe(base, view)) {
        g_chromium_saw++;
        if (g_refuse) {                          /* ("Interception agent is demanding to un-map the module") */
            g_refuse(proc, *base);
            *base = NULL;
            st = (NTSTATUS)0xC0000001L;
        }
    }
    return st;
}

/* ---- the parent ----------------------------------------------------------------------- */
enum { NONE, CHROMIUM, CHROMIUM_OLD, FIREFOX_OVER, FIREFOX, FIREFOX_SHORT, NEAR_JUMP, KINDS };
static const WCHAR *const g_kinds[KINDS] = { L"none", L"chromium", L"chromium-old", L"firefox-over-chromium", L"firefox", L"firefox-short", L"near" };

static HANDLE g_child;

static BOOL put(void *at, const void *what, SIZE_T n)
{
    SIZE_T w;
    return WriteProcessMemory(g_child, at, what, n, &w) && w == n;
}

static BOOL put_code(void *at, const void *what, SIZE_T n)
{
    DWORD old, x;
    return VirtualProtectEx(g_child, at, n, PAGE_WRITECOPY, &old) && put(at, what, n) && VirtualProtectEx(g_child, at, n, old, &x);
}

/* a page for code; from and to: where (0: anywhere) */
static BYTE *room(ULONG_PTR from, ULONG_PTR to)
{
    void *p = NULL;
    if (!from) return VirtualAllocEx(g_child, NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    for (; !p && from < to; from += 0x10000)
        p = VirtualAllocEx(g_child, (void *)from, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    return p;
}

static BOOL chromium(BYTE *fn, BOOL old)
{
    BYTE *t = room(0, 0), c[64], jmp[16];
    SIZE_T got;
    void *orig = t;
    if (!t || !ReadProcessMemory(g_child, fn, c, 32, &got)) return FALSE;
#ifdef _WIN64
    if (!put(t, c, 32) || !put((void *)&g_chromium_next, &orig, sizeof(orig))) return FALSE;      /* the whole stub */
    jmp[0] = 0x48; jmp[1] = 0xB8;
    *(void **)(jmp + 2) = (void *)chromium_mvs;
    jmp[10] = old ? 0x50 : 0xFF; jmp[11] = old ? 0xC3 : 0xE0;
    return put_code(fn, jmp, 12);
#else
    {   /* the original's copy, then the jump that puts its address in front of the arguments */
        static const BYTE in[] = { 0x83,0xEC,0x08, 0x52, 0x8B,0x54,0x24,0x0C, 0x89,0x54,0x24,0x08, 0xC7,0x44,0x24,0x0C,0,0,0,0,
                                   0xC7,0x44,0x24,0x04,0,0,0,0, 0x5A, 0xC3 };
        int i;
        (void)old;
        for (i = 0; i < (int)sizeof(in); i++) c[24 + i] = in[i];
        *(void **)(c + 24 + 16) = orig;
        *(void **)(c + 24 + 24) = (void *)chromium_mvs;
        if (!put(t, c, 24 + sizeof(in))) return FALSE;
        for (i = 0; i < 5; i++) jmp[i] = c[i];             /* mov eax, <n> */
        jmp[5] = 0xBA;
        *(void **)(jmp + 6) = t + 24;
        jmp[10] = 0xFF; jmp[11] = 0xE2;
        return put_code(fn, jmp, 12);
    }
#endif
}

static BOOL firefox(BYTE *fn, int kind)
{
    BYTE *t = room(0, 0), c[64], jmp[16];
    SIZE_T got, n;
    void *next = t;
    if (!t || !ReadProcessMemory(g_child, fn, c, 32, &got)) return FALSE;
#ifdef _WIN64
    if (kind == FIREFOX_OVER) {
        void *f = (void *)firefox_mvs;
        next = *(void **)(c + 2);
        return put((void *)&g_firefox_next, &next, sizeof(next)) && put_code(fn + 2, &f, 8);
    }
    n = 16;                                                /* (an instruction ends there in every Windows' stub) */
    c[n] = 0xFF; c[n + 1] = 0x25;
    *(DWORD *)(c + n + 2) = 0;
    *(void **)(c + n + 6) = fn + n;
    if (!put(t, c, n + 14) || !put((void *)&g_firefox_next, &next, sizeof(next))) return FALSE;
    jmp[0] = 0x49; jmp[1] = 0xBB;
    *(void **)(jmp + 2) = (void *)firefox_mvs;
    jmp[10] = 0x41; jmp[11] = 0xFF; jmp[12] = 0xE3;
    if (kind == NEAR_JUMP) {
        BYTE *l = room(((ULONG_PTR)fn & ~(ULONG_PTR)0xFFFF) - 0x40000000, (ULONG_PTR)fn + 0x40000000);
        if (!l || !put(l, jmp, 13)) return FALSE;
        jmp[0] = 0xE9;
        *(LONG *)(jmp + 1) = (LONG)(l - (fn + 5));
        return put_code(fn, jmp, 5);
    }
    if (kind == FIREFOX_SHORT) {
        BYTE *l = room(0x20000000, 0x70000000);
        if (!l || !put(l, jmp, 13)) return FALSE;
        jmp[0] = 0xB8;
        *(DWORD *)(jmp + 1) = (DWORD)(ULONG_PTR)l;
        jmp[5] = 0x48; jmp[6] = 0x63; jmp[7] = 0xC0; jmp[8] = 0xFF; jmp[9] = 0xE0;
        return put_code(fn, jmp, 10);
    }
    return put_code(fn, jmp, 13);
#else
    (void)kind;
    n = 5;                                                 /* mov eax, <n> */
    c[n] = 0xE9;
    *(LONG *)(c + n + 1) = (LONG)(fn + n - (t + n + 5));
    if (!put(t, c, n + 5) || !put((void *)&g_firefox_next, &next, sizeof(next))) return FALSE;
    jmp[0] = 0xE9;
    *(LONG *)(jmp + 1) = (LONG)((BYTE *)(void *)firefox_mvs - (fn + 5));
    return put_code(fn, jmp, 5);
#endif
}

static int parent(int kind)
{
    WCHAR self[MAX_PATH], cmd[MAX_PATH + 40];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    BYTE *fn = (BYTE *)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtMapViewOfSection");
    DWORD ec = 99;
    BOOL ok = TRUE;
    int i;
    for (i = 0; i < (int)sizeof(si); i++) ((BYTE *)&si)[i] = 0;
    si.cb = sizeof(si);
    GetModuleFileNameW(NULL, self, MAX_PATH);
    wsprintfW(cmd, L"\"%s\" /child %s", self, g_kinds[kind]);
    if (!CreateProcessW(self, cmd, NULL, NULL, TRUE, CREATE_SUSPENDED, NULL, NULL, &si, &pi)) {
        con_print(L"FAIL: the child does not start (%u)\r\n", GetLastError());
        return 98;
    }
    g_child = pi.hProcess;
    if (kind == CHROMIUM || kind == CHROMIUM_OLD || kind == FIREFOX_OVER) ok = chromium(fn, kind == CHROMIUM_OLD);
    if (ok && kind >= FIREFOX_OVER) ok = firefox(fn, kind);
    if (!ok) {
        con_print(L"FAIL: the child's ntdll cannot be patched (%u)\r\n", GetLastError());
        TerminateProcess(pi.hProcess, 97);
    }
    ResumeThread(pi.hThread);
    if (WaitForSingleObject(pi.hProcess, 60000) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 96);
    WaitForSingleObject(pi.hProcess, 5000);
    GetExitCodeProcess(pi.hProcess, &ec);
    if (ec > 9) con_print(L"FAIL: the child ended with 0x%08X\r\n", ec);
    return (int)ec;
}

/* ---- the child ---------------------------------------------------------------------------- */
static int g_bad;
static void check(BOOL ok, const WCHAR *what)
{
    con_print(L"  %s: %s\r\n", ok ? L"ok  " : L"FAIL", what);
    if (!ok) g_bad++;
}

/* an export of VistaExt's or the probe's (32-bit: with its "@0") */
static void *export_of(HMODULE h, const char *name)
{
    char at[40];
    void *p = h ? (void *)GetProcAddress(h, name) : NULL;
    if (p || !h) return p;
    wsprintfA(at, "%s@0", name);
    return (void *)GetProcAddress(h, at);
}

/* the DLL the import of this function has reached (Windows writes its address there) */
static HMODULE import_reached(const BYTE *base, const char *fn)
{
    const IMAGE_NT_HEADERS *nh = (const void *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    const IMAGE_IMPORT_DESCRIPTOR *id = (const void *)(base + nh->OptionalHeader.DataDirectory[1].VirtualAddress);
    for (; id->Name; id++) {
        const ULONG_PTR *t = (const void *)(base + id->OriginalFirstThunk), *at = (const void *)(base + id->FirstThunk);
        for (; *t; t++, at++) {
            MEMORY_BASIC_INFORMATION m;
            if ((LONG_PTR)*t > 0 && !lstrcmpA((const char *)base + *t + 2, fn))
                return VirtualQuery((void *)*at, &m, sizeof(m)) ? m.AllocationBase : NULL;
        }
    }
    return NULL;
}

static void start_vxload(void)
{
    typedef BOOL (WINAPI *entry_fn)(HINSTANCE, DWORD, LPVOID);
    HMODULE h = LoadLibraryW(L"vxload.dll");
    void *prov = NULL;
    if (!h) { con_print(L"  (vxload.dll cannot be loaded: %u)\r\n", GetLastError()); return; }
    ((entry_fn)((BYTE *)h + ((IMAGE_NT_HEADERS *)((BYTE *)h + ((IMAGE_DOS_HEADER *)h)->e_lfanew))->OptionalHeader.AddressOfEntryPoint))
        (h, 4 /* DLL_PROCESS_VERIFIER */, &prov);
    /* a second start must find its own jump and leave it (followed, it would call itself without end) */
    if (GetEnvironmentVariableW(L"SANDBOXTEST_TWICE", NULL, 0))
        ((entry_fn)((BYTE *)h + ((IMAGE_NT_HEADERS *)((BYTE *)h + ((IMAGE_DOS_HEADER *)h)->e_lfanew))->OptionalHeader.AddressOfEntryPoint))(h, 4, &prov);
}

static int child(int kind)
{
    static const BYTE *fn;
    HMODULE v, h;
    BOOL (WINAPI *on)(void);
    HRESULT (WINAPI *probe)(void);
    WCHAR line[80];
    int i;
    BOOL c = kind == CHROMIUM || kind == CHROMIUM_OLD || kind == FIREFOX_OVER, f = kind >= FIREFOX_OVER;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);        /* (no message box about the probe) */
    fn = (const BYTE *)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtMapViewOfSection");
    if (!GetModuleHandleW(L"vxload.dll")) {
        for (i = 0; i < 16; i++) wsprintfW(line + 3 * i, L"%02x ", fn[i]);
        con_print(L"  NtMapViewOfSection as vxload finds it: %s\r\n", line);
        start_vxload();
    }
    v = GetModuleHandleW(L"vxload.dll");
    on = export_of(v, "vxload_on");
    check(on && on(), L"VistaExt runs the child");
    for (i = 0; i < 16; i++) wsprintfW(line + 3 * i, L"%02x ", fn[i]);
    con_print(L"  NtMapViewOfSection now: %s\r\n", line);
    h = LoadLibraryW(L"sandboxprobe.dll");
    if (!h) con_print(L"  (sandboxprobe.dll: error %u)\r\n", GetLastError());
    check(h != NULL, L"a DLL that needs a function this Windows lacks loads");
    check(h && GetModuleHandleW(L"kernelvx.dll") && import_reached((BYTE *)h, "SetThreadDescription") == GetModuleHandleW(L"kernelvx.dll"),
          L"its import has reached VistaExt's DLL");
    probe = export_of(h, "probe");
    check(probe && probe() >= 0, L"the function works");
    con_print(L"  (the sandbox saw it: Chromium's function %d, Firefox's %d)\r\n", g_chromium_saw, g_firefox_saw);
    check((g_chromium_saw > 0) == c && (g_firefox_saw > 0) == f, L"the sandbox's functions still see every DLL");
    if (c) {
        g_refuse = (unmap_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtUnmapViewOfSection");
        check(!LoadLibraryW(L"sandboxprob2.dll") && !GetModuleHandleW(L"sandboxprob2.dll"), L"a DLL the sandbox refuses stays out");
        g_refuse = NULL;
    }
    check(LoadLibraryW(L"sandboxprob2.dll") != NULL, L"the next DLL loads");
    return g_bad;
}

int wmain(int argc, WCHAR **argv)
{
    BOOL is_child = argc > 2 && !lstrcmpiW(argv[1], L"/child");
    const WCHAR *want = argc > 1 ? argv[argc - 1] : L"";
    int k;
    for (k = 0; k < KINDS && lstrcmpiW(want, g_kinds[k]); k++) ;
    if (k == KINDS) { con_print(L"sandboxtest none|chromium|chromium-old|firefox-over-chromium|firefox|firefox-short|near\r\n"); return 95; }
    return is_child ? child(k) : parent(k);
}
