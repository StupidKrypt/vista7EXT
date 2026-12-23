/* bptest - checks functions VistaExt adds, on Windows' own DLLs or VistaExt's.
 *   bptest own [section...]            Windows' own: shows that what is expected is what Windows does
 *   bptest vx <folder> [section...]    VistaExt's companions from <folder>
 * A function that a DLL lacks is listed ("absent") and its checks are left out. */
#include "bp.h"

int bp_fails, bp_oks, bp_absent, bp_vx, bp_wine;
WCHAR bp_tmp[MAX_PATH];
static WCHAR g_dir[MAX_PATH];

static const struct { const WCHAR *dll, *comp; } comps[] = {
    { L"kernel32.dll", L"kernelvx.dll" }, { L"user32.dll", L"uservx.dll" }, { L"gdi32.dll", L"gdivx.dll" },
    { L"ntdll.dll", L"ntvx.dll" }, { L"mfplat.dll", L"mfpvx.dll" }, { L"advapi32.dll", L"advapivx.dll" }, { L"ws2_32.dll", L"ws2vx.dll" },
};

HMODULE bp_load(const WCHAR *file)      /* one of VistaExt's, by its file name */
{
    WCHAR path[MAX_PATH];
    vx_wcscpyn(path, g_dir, MAX_PATH);
    vx_wcscatn(path, file, MAX_PATH);
    return LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
}

FARPROC bp_get(const WCHAR *dll, const char *name)
{
    WCHAR w[80];
    HMODULE m = NULL;
    FARPROC p;
    unsigned i;
    if (bp_vx) {
        for (i = 0; i < sizeof(comps) / sizeof(*comps); i++)
            if (!vx_wcsicmp(comps[i].dll, dll)) m = bp_load(comps[i].comp);
        if (!m) { bp_check(FALSE, "the companion DLL loads", 0, GetLastError()); return NULL; }
    } else m = LoadLibraryW(dll);
    p = m ? GetProcAddress(m, name) : NULL;
    if (!p) {
        for (i = 0; name[i] && i < 79; i++) w[i] = (WCHAR)name[i];
        w[i] = 0;
        con_print(L"  absent  %s\r\n", w);
        bp_absent++;
    }
    return p;
}

void bp_check(BOOL ok, const char *what, int line, ULONG_PTR got)
{
    WCHAR w[300];
    unsigned i;
    if (ok) { bp_oks++; return; }
    bp_fails++;
    for (i = 0; what[i] && i < 299; i++) w[i] = (WCHAR)what[i];
    w[i] = 0;
    con_print(L"  FAIL    line %d: %s (0x%x, %u)\r\n", line, w, (DWORD)got, (DWORD)got);
}

DWORD bp_os(void) { return VX_KUSER_NT_MAJOR * 100 + VX_KUSER_NT_MINOR; }

static const struct { const WCHAR *name; void (*fn)(void); } sections[] = {
    { L"file", t_file }, { L"memory", t_memory }, { L"thread", t_thread }, { L"system", t_system }, { L"user", t_user }, { L"gdi", t_gdi }, { L"nt", t_nt }, { L"mf", t_mf }, { L"kern", t_kern },
};

int wmain(int argc, WCHAR **argv)
{
    int i, first;
    unsigned s;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX | SEM_NOGPFAULTERRORBOX);
    if (argc < 2) return 99;
    bp_wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != NULL;
    bp_vx = !vx_wcsicmp(argv[1], L"vx");
    first = bp_vx ? 3 : 2;
    if (bp_vx) {
        if (argc < 3) return 99;
        GetFullPathNameW(argv[2], MAX_PATH - 20, g_dir, NULL);
        vx_wcscatn(g_dir, L"\\", MAX_PATH);
    }
    GetTempPathW(MAX_PATH - 40, bp_tmp);
    wsprintfW(bp_tmp + vx_wcslen(bp_tmp), L"bp%u\\", GetCurrentProcessId());
    CreateDirectoryW(bp_tmp, NULL);
    for (s = 0; s < sizeof(sections) / sizeof(*sections); s++) {
        BOOL want = argc <= first;
        for (i = first; i < argc; i++) if (!vx_wcsicmp(argv[i], sections[s].name)) want = TRUE;
        if (!want) continue;
        con_print(L"[%s]\r\n", sections[s].name);
        sections[s].fn();
    }
    RemoveDirectoryW(bp_tmp);
    con_print(L"%s, Windows %u, %u bit: %d ok, %d failed, %d absent\r\n", bp_vx ? L"VistaExt's" : L"Windows' own",
              bp_os(), (DWORD)sizeof(void *) * 8, bp_oks, bp_fails, bp_absent);
    return bp_fails ? 1 : 0;
}
