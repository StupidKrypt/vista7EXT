/* openkeytest.c - does vxload's start (Vista's build) put NtOpenKeyEx into ntdll's export
 * table (os_vista_openkeyex.c)? Wine's ntdll has the function, so its name is spoiled
 * first ("NtOpenKeyEx" -> "NtOpenKeyEy": the table stays sorted), as if it were Vista's.
 * Then the table is read as Gecko's sandbox reads it (a binary search by bytes) and as the
 * loader does, and every other name must still lead where it led before.
 *   openkeytest keep   the name is not spoiled: nothing may change
 *   openkeytest off    vxload does not run this program (run.sh): nothing may change */
#include <windows.h>
#include <winternl.h>
typedef BOOL (WINAPI *entry_fn)(HINSTANCE, DWORD, LPVOID);
static BYTE *g_nt;
static int g_fails;
static void out(const char *s) { DWORD w; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &w, NULL); }
static void check(BOOL ok, const char *what) { out(ok ? "  ok   " : "  FAIL "); out(what); out("\n"); if (!ok) g_fails++; }

static IMAGE_EXPORT_DIRECTORY *exports(void)
{
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS *)(g_nt + ((IMAGE_DOS_HEADER *)g_nt)->e_lfanew);
    return (IMAGE_EXPORT_DIRECTORY *)(g_nt + nh->OptionalHeader.DataDirectory[0].VirtualAddress);
}
static int cmp(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return (unsigned char)*a - (unsigned char)*b;
}
/* the sandbox's way (base/win/pe_image.cc GetProcOrdinal, written anew): the function's RVA, 0 when not there */
static DWORD find(const char *name)
{
    IMAGE_EXPORT_DIRECTORY *e = exports();
    DWORD *names = (DWORD *)(g_nt + e->AddressOfNames), lo = 0, hi = e->NumberOfNames;
    while (lo != hi) {
        DWORD mid = lo + (hi - lo) / 2;
        int c = cmp(name, (char *)g_nt + names[mid]);
        if (!c) return ((DWORD *)(g_nt + e->AddressOfFunctions))[((WORD *)(g_nt + e->AddressOfNameOrdinals))[mid]];
        if (c > 0) lo = mid + 1; else hi = mid;
    }
    return 0;
}

void mainCRTStartup(void)
{
    static const char target[] = "NtOpenKeyEx";
    const char *cl = GetCommandLineA();
    int len = lstrlenA(cl);
    BOOL keep = len > 4 && !lstrcmpA(cl + len - 4, "keep"), off = len > 3 && !lstrcmpA(cl + len - 3, "off");
    HMODULE h = LoadLibraryW(L"vxload.dll");
    IMAGE_EXPORT_DIRECTORY *e;
    DWORD *names, n0, i, *was, like, now, old, bad = 0, sorted = 1;
    char **nm;
    void *prov = NULL, *before_dir;
    if (!h) { out("LOAD FAILED\n"); ExitProcess(2); }
    g_nt = (BYTE *)GetModuleHandleW(L"ntdll.dll");
    e = exports();
    names = (DWORD *)(g_nt + e->AddressOfNames);
    if (!keep)
        for (i = 0; i < e->NumberOfNames; i++) {
            char *s = (char *)g_nt + names[i];
            if (cmp(s, target)) continue;
            VirtualProtect(s, 12, PAGE_READWRITE, &old);
            s[10] = 'y';
            VirtualProtect(s, 12, old, &old);
        }
    if (!keep && find(target)) { out("the test's own name was not spoiled\n"); ExitProcess(2); }
    n0 = e->NumberOfNames;
    before_dir = names;
    was = HeapAlloc(GetProcessHeap(), 0, n0 * sizeof(*was));
    nm = HeapAlloc(GetProcessHeap(), 0, n0 * sizeof(*nm));
    for (i = 0; i < n0; i++) { nm[i] = (char *)g_nt + names[i]; was[i] = find(nm[i]); }
    ((entry_fn)((BYTE *)h + ((IMAGE_NT_HEADERS *)((BYTE *)h + ((IMAGE_DOS_HEADER *)h)->e_lfanew))->OptionalHeader.AddressOfEntryPoint))(h, 4, &prov);
    now = find(target);
    like = find("NtOpenKeyTransacted");
    if (keep || off) {
        check(e->NumberOfNames == n0 && (void *)(g_nt + e->AddressOfNames) == before_dir, "the export table is left alone");
        ExitProcess(g_fails ? 1 : 0);
    }
    check(e->NumberOfNames == n0 + 1, "one name more in ntdll's export table");
    check(now != 0, "the sandbox's own search finds NtOpenKeyEx");
    check(now && now == like, "it is the code of NtOpenKeyTransacted (a system call, four parameters)");
    check(now && (BYTE *)GetProcAddress((HMODULE)g_nt, target) == g_nt + now, "the loader finds the same");
    names = (DWORD *)(g_nt + e->AddressOfNames);
    for (i = 1; i < e->NumberOfNames; i++) if (cmp((char *)g_nt + names[i - 1], (char *)g_nt + names[i]) >= 0) sorted = 0;
    check(sorted, "the names are still in order");
    for (i = 0; i < n0; i++) if (find(nm[i]) != was[i] || !GetProcAddress((HMODULE)g_nt, nm[i])) bad++;
    check(!bad, "every other name leads where it led before");
    ExitProcess(g_fails ? 1 : 0);
}
