/* kernelvx.dll - VistaExt's kernel32. A program that VistaExt runs imports it in
 * place of kernel32.dll: what Windows has is forwarded there (the generated .def),
 * and the functions in this folder are missing in Windows or fix its behaviour.
 *
 * This file: the start. Is this a program VistaExt runs, and with which settings?
 * Its version, its extra command line arguments, the WebView2 runtime. */
#include "kernelvx_int.h"

vx_layer g_layer;
static WCHAR *g_cmdW;
static char  *g_cmdA;

/* ---- extra command line arguments ---------------------------------------
 * kernel32 caches the command line before we run, so the program
 * gets the extended line through these two wrappers. */
static void build_cmdline(void)
{
    const WCHAR *orig = GetCommandLineW();
    SIZE_T n = vx_wcslen(orig) + vx_wcslen(g_layer.args) + 2;
    int na;
    g_cmdW = HeapAlloc(GetProcessHeap(), 0, n * sizeof(WCHAR));
    if (!g_cmdW) return;
    vx_wcscpyn(g_cmdW, orig, n);
    vx_wcscatn(g_cmdW, L" ", n);
    vx_wcscatn(g_cmdW, g_layer.args, n);
    na = WideCharToMultiByte(CP_ACP, 0, g_cmdW, -1, NULL, 0, NULL, NULL);
    g_cmdA = HeapAlloc(GetProcessHeap(), 0, na);
    if (g_cmdA) WideCharToMultiByte(CP_ACP, 0, g_cmdW, -1, g_cmdA, na, NULL, NULL);
}

static BOOL has_type_switch(const WCHAR *c)
{
    for (; *c; c++)
        if ((c[0] == ' ' || c[0] == '\t') && c[1] == '-' && c[2] == '-' && !vx_wcsnicmp(c + 3, L"type=", 5)) return TRUE;
    return FALSE;
}

/* the program's settings, as looked up at start (versvx asks here instead
 * of reading the registry again); NULL: kernelvx is not set up for this
 * program (not one VistaExt runs) */
static BOOL g_layer_ready;
VX_EXPORT const vx_layer *WINAPI vx_VxEffectiveLayer(void) { return g_layer_ready ? &g_layer : NULL; }

VX_EXPORT LPWSTR WINAPI vx_GetCommandLineW(void) { return g_cmdW ? g_cmdW : GetCommandLineW(); }
VX_EXPORT LPSTR  WINAPI vx_GetCommandLineA(void) { return g_cmdA ? g_cmdA : GetCommandLineA(); }

/* ---- WebView2 ------------------------------------------------------------
 * If vx-webview2-setup registered a WebView2 runtime, point the WebView2
 * loader at it (it reads these environment variables) in every program
 * VistaExt runs. The WEBVIEW2 setting itself only makes sure a program that needs
 * no other change still loads kernelvx, so that this runs. */
static void setup_webview2(void)
{
    HKEY k;
    WCHAR buf[MAX_PATH * 2];
    DWORD cb, type;
#ifdef _WIN64
    const WCHAR *folder_value = L"RuntimeFolder64";
#else
    const WCHAR *folder_value = L"RuntimeFolder32";
#endif
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_WEBVIEW2, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k))
        return;
    cb = sizeof(buf) - sizeof(WCHAR);
    if (!GetEnvironmentVariableW(L"WEBVIEW2_BROWSER_EXECUTABLE_FOLDER", NULL, 0) &&
        !RegQueryValueExW(k, folder_value, NULL, &type, (BYTE *)buf, &cb) && type == REG_SZ) {
        buf[cb / sizeof(WCHAR)] = 0;
        SetEnvironmentVariableW(L"WEBVIEW2_BROWSER_EXECUTABLE_FOLDER", buf);
    }
    cb = sizeof(buf) - sizeof(WCHAR);
    if (!GetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS", NULL, 0) &&
        !RegQueryValueExW(k, L"BrowserArguments", NULL, &type, (BYTE *)buf, &cb) && type == REG_SZ) {
        buf[cb / sizeof(WCHAR)] = 0;
        SetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS", buf);
    }
    RegCloseKey(k);
}

/* ---- start-up ----------------------------------------------------------- */
/* Is this a program VistaExt runs? Then vxload is there. Without it (the tests
 * under Wine; a file that an earlier version changed and that is not put back yet)
 * the program's own import table names one of VistaExt's DLLs. */
static BOOL vistaext_runs(BYTE *base, IMAGE_NT_HEADERS *nh)
{
    IMAGE_DATA_DIRECTORY *dd = nh->OptionalHeader.DataDirectory;
    if (GetModuleHandleW(L"vxload.dll")) return TRUE;
    if (nh->OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_IMPORT && dd[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress) {
        IMAGE_IMPORT_DESCRIPTOR *id = (void *)(base + dd[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
        for (; id->Name; id++) if (own_dll((const char *)base + id->Name)) return TRUE;
    }
    if (nh->OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT &&
        dd[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress) {
        /* 8 DWORDs each: attributes, then the DLL's name - an RVA (attribute
         * 1, every current linker) or, in old 32-bit programs, an address */
        DWORD *d = (DWORD *)(base + dd[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress);
        for (; d[1]; d += 8) {
            const char *n = (d[0] & 1) ? (const char *)base + d[1] : sizeof(void *) == 4 ? (const char *)(ULONG_PTR)d[1] : NULL;
            if (n && own_dll(n)) return TRUE;
        }
    }
    return FALSE;
}

/* the program (.exe) of this process is one VistaExt runs */
static BOOL runs_here(void)
{
    BYTE *base = (BYTE *)GetModuleHandleW(NULL);
    if (!base) return FALSE;
    return vistaext_runs(base, (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew));
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        WCHAR exe[MAX_PATH];
        DisableThreadLibraryCalls(inst);
        vx_pin((void *)DllMainCRTStartup);
        init_errmode();
        if (vx_tracing < 0) vx_tracing = GetEnvironmentVariableW(L"VX_TRACE", NULL, 0) != 0;
        DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
        /* Settings are saved under the long path; a program started through
         * a short 8.3 path (C:\PROGRA~1\...) must still find them. */
        if (n && n < MAX_PATH) GetLongPathNameW(exe, exe, MAX_PATH);
        /* Only in a program VistaExt runs: one that ended up with kernelvx
         * some other way (a DLL of VistaExt's it loaded by hand) keeps its
         * real Windows version, its own command line and no crash window -
         * it must behave exactly as without VistaExt. */
        if (!runs_here()) return TRUE;
        if (n && n < MAX_PATH) start_watch(exe);
        if (n && n < MAX_PATH && (g_layer_ready = TRUE, vx_effective_layer(exe, &g_layer))) {
            if (g_layer.ver) apply_version();
            /* Chromium/Electron helper processes (same program, "--type=...")
             * get their switches from the main process, and some of them
             * (the crash reporter) refuse options they do not know */
            if (g_layer.args[0] && !has_type_switch(GetCommandLineW())) build_cmdline();
        }
        setup_webview2();
    }
    return TRUE;
}
