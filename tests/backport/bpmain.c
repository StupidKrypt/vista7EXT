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
    { L"ntdll.dll", L"ntvx.dll" }, { L"mfplat.dll", L"mfpvx.dll" }, { L"mf.dll", L"mx.dll" }, { L"mfplay.dll", L"mx.dll" }, { L"advapi32.dll", L"advapivx.dll" }, { L"ws2_32.dll", L"ws2vx.dll" }, { L"bcrypt.dll", L"bcryvx.dll" },
    { L"websocket.dll", L"websockvx.dll" }, { L"winhttp.dll", L"winhtvx.dll" },
    { L"secur32.dll", L"svx.dll" }, { L"credui.dll", L"svx.dll" }, { L"propsys.dll", L"svx.dll" }, { L"wtsapi32.dll", L"svx.dll" },
    { L"wsdapi.dll", L"svx.dll" }, { L"newdev.dll", L"svx.dll" }, { L"tdh.dll", L"svx.dll" }, { L"sechost.dll", L"svx.dll" },
    { L"dbghelp.dll", L"dbghvx.dll" }, { L"crypt32.dll", L"cryvx.dll" }, { L"cfgmgr32.dll", L"cfgmgrvx.dll" }, { L"shell32.dll", L"shellvx.dll" },
    { L"dnsapi.dll", L"dnsvx.dll" }, { L"iphlpapi.dll", L"netvx.dll" }, { L"msi.dll", L"mvx.dll" },
    { L"atlthunk.dll", L"atlvx.dll" }, { L"rtworkq.dll", L"rtwqvx.dll" }, { L"mdmregistration.dll", L"mdmvx.dll" }, { L"wldp.dll", L"wlvx.dll" },
    { L"rometadata.dll", L"romvx.dll" }, { L"ninput.dll", L"ninvx.dll" }, { L"dxgi.dll", L"dxvx.dll" }, { L"tbs.dll", L"tbx.dll" }, { L"ole32.dll", L"olevx.dll" }, { L"uxtheme.dll", L"uxtvx.dll" }, { L"wintrust.dll", L"wintrvx.dll" }, { L"powrprof.dll", L"powrvx.dll" }, { L"httpapi.dll", L"httpvx.dll" }, { L"shcore.dll", L"shcrvx.dll" },
};

HMODULE bp_load(const WCHAR *file)      /* one of VistaExt's, by its file name */
{
    WCHAR path[MAX_PATH];
    vx_wcscpyn(path, g_dir, MAX_PATH);
    vx_wcscatn(path, file, MAX_PATH);
    return LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
}

DWORD bp_os(void);
FARPROC bp_get(const WCHAR *dll, const char *name)
{
    WCHAR w[80];
    HMODULE m = NULL;
    FARPROC p;
    unsigned i;
    if (bp_vx && !vx_wcsicmp(dll, L"combase.dll") && !(m = bp_load(L"combvx.dll"))) m = bp_load(L"olevx.dll");
    if (bp_vx) {
        for (i = 0; i < sizeof(comps) / sizeof(*comps); i++)
            if (!vx_wcsicmp(comps[i].dll, dll)) m = bp_load(comps[i].comp);
        if (!m && !bp_load(vx_wcsicmp(dll, L"dbghelp.dll") ? L"svx.dll" : L"ninvx.dll")) {
            for (i = 0; i < sizeof(comps) / sizeof(*comps); i++)        /* a companion only Vista's build has (dbghvx: 7's too, as ninvx) */
                if (!vx_wcsicmp(comps[i].dll, dll) && (!vx_wcsicmp(comps[i].comp, L"svx.dll") || !vx_wcsicmp(comps[i].comp, L"dbghvx.dll") || !vx_wcsicmp(comps[i].comp, L"cryvx.dll"))) { bp_absent++; return NULL; }
        }
        if (!m && !vx_wcsicmp(dll, L"rometadata.dll") && bp_os() >= 602) { bp_absent++; return NULL; }      /* Windows 8 has it */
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
    { L"file", t_file }, { L"memory", t_memory }, { L"thread", t_thread }, { L"system", t_system }, { L"user", t_user }, { L"gdi", t_gdi }, { L"nt", t_nt }, { L"mf", t_mf }, { L"transcode", t_transcode }, { L"sys", t_sys }, { L"crypt", t_crypt }, { L"sock", t_sock }, { L"vt", t_vt },
    { L"cab", t_cab }, { L"ws", t_ws }, { L"mdns", t_mdns }, { L"iph", t_iph }, { L"wex", t_wex },
    { L"sspi", t_sspi }, { L"bags", t_bags }, { L"wts", t_wts }, { L"wsd", t_wsd }, { L"tdh", t_tdh }, { L"vista", t_vista }, { L"net", t_net }, { L"dbg", t_dbg }, { L"cert", t_cert }, { L"appx", t_appx }, { L"cm", t_cm }, { L"shell", t_shell }, { L"msi", t_msi },
    { L"thunk", t_thunk }, { L"ring", t_ring }, { L"rtwq", t_rtwq }, { L"policy", t_policy }, { L"mf8", t_mf8 },
    { L"files11", t_files11 }, { L"new11", t_new11 }, { L"package", t_package }, { L"input", t_input }, { L"inline", t_inline }, { L"few", t_few }, { L"com8", t_com8 }, { L"locale", t_locale }, { L"win8", t_win8 }, { L"multi", t_multi },
    { L"kern", t_kern },       /* last: on 8 it switches win32k off for this process, and COM with it */
};

int wmain(int argc, WCHAR **argv)
{
    int i, first;
    unsigned s;
    DWORD t0;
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
        t0 = GetTickCount();
        sections[s].fn();
        con_print(L"  %u ms\r\n", GetTickCount() - t0);
    }
    RemoveDirectoryW(bp_tmp);
    con_print(L"%s, Windows %u, %u bit: %d ok, %d failed, %d absent\r\n", bp_vx ? L"VistaExt's" : L"Windows' own",
              bp_os(), (DWORD)sizeof(void *) * 8, bp_oks, bp_fails, bp_absent);
    return bp_fails ? 1 : 0;
}
