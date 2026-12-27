/* kernelvx.dll - VistaExt's kernel32. A program that VistaExt runs imports it in
 * place of kernel32.dll: what Windows has is forwarded there (the generated .def),
 * and the functions in this folder are missing in Windows or fix its behaviour.
 *
 * This file: the start. Is this a program VistaExt runs, and with which settings?
 * Its version, its extra command line arguments, the WebView2 runtime. */
#include "kernelvx_int.h"
#include <winternl.h>

vx_layer g_layer;
static WCHAR *g_cmdW;
static char  *g_cmdA;

/* ---- extra command line arguments ---------------------------------------
 * kernel32 caches the command line before we run, so the program
 * gets the extended line through these two wrappers. */
/* Edge puts its renderers into an AppContainer as well (Chromium's feature
 * RendererAppContainer, off in Chromium itself). Chromium makes that container's
 * token only for Windows 10 (sandbox/features.cc: 1809), Vista and 7 have none, and
 * every page stays empty: no renderer is started (Edge 157, measured on Vista, 7, 8 and
 * 8.1). Without it a renderer is closed in as Chrome's is: restricted token, lowest
 * integrity level, job and desktop of its own. An Electron program does not get this: it never
 * has the feature, and some read their switches themselves and end at an unknown one (Joplin). */
#define NO_CONTAINER L"RendererAppContainer"
#define FEATURES     L"--disable-features="

/* where <what> starts an argument of <c>, for the last time; NULL: nowhere */
static const WCHAR *last_switch(const WCHAR *c, const WCHAR *what)
{
    const WCHAR *found = NULL;
    SIZE_T n = vx_wcslen(what);
    for (; *c; c++)
        if ((c[0] == ' ' || c[0] == '\t') && !vx_wcsnicmp(c + 1 + (c[1] == '"'), what, n)) found = c + 1 + (c[1] == '"');
    return found;
}

/* Chromium takes the last --disable-features, so the features named before go with it */
static void without_container(WCHAR *line, SIZE_T cch)
{
    const WCHAR *had = last_switch(line, FEATURES);
    SIZE_T n;
    if (had) had += sizeof(FEATURES) / sizeof(WCHAR) - 1;
    vx_wcscatn(line, L" " FEATURES, cch);
    if (had && *had != ' ' && *had != '"') {
        n = vx_wcslen(line);
        for (; *had && *had != ' ' && *had != '\t' && *had != '"' && n + 1 < cch; had++) line[n++] = *had;
        line[n] = 0;
        vx_wcscatn(line, L",", cch);
    }
    vx_wcscatn(line, NO_CONTAINER, cch);
}

/* Electron's program has Node's functions for the modules it loads (Joplin, Obsidian, Heroic looked at) */
static BOOL electron(void) { return GetProcAddress(GetModuleHandleW(NULL), "napi_create_function") != NULL; }

/* <more>: what this Windows needs besides the setting (L"" or " --switch ...") */
static void build_cmdline(const WCHAR *more)
{
    const WCHAR *orig = GetCommandLineW(), *args = g_layer.args, *rest = NULL;
    static const WCHAR mark[] = VX_CHROMIUM_GPU_ARGS;
    SIZE_T n = sizeof(mark) / sizeof(WCHAR) - 1, cch;
    BOOL chromium = vx_chromium_part(args) != 0;
    int na;
    if (!vx_wcsnicmp(args, mark, n) && (!args[n] || args[n] == ' '))        /* (a mark, no option: vx.h) */
        for (args += n; *args == ' '; args++) ;
    if (!*args && !*more && (!chromium || electron())) return;
    cch = 2 * vx_wcslen(orig) + 2 * vx_wcslen(args) + 2 * vx_wcslen(more) + 64;                   /* (their features can be there twice) */
    g_cmdW = HeapAlloc(GetProcessHeap(), 0, cch * sizeof(WCHAR));
    if (!g_cmdW) return;
    vx_wcscpyn(g_cmdW, orig, cch);
    /* a link that Windows opens with Chromium: all that follows --single-argument is
     * the address (base/command_line.cc), so ours go before it */
    if (chromium && (rest = last_switch(orig, L"--single-argument "))) g_cmdW[rest - orig - 1] = 0;
    if (*args) {
        vx_wcscatn(g_cmdW, L" ", cch);
        vx_wcscatn(g_cmdW, args, cch);
    }
    vx_wcscatn(g_cmdW, more, cch);
    if (chromium && !electron()) without_container(g_cmdW, cch);
    if (rest) {
        vx_wcscatn(g_cmdW, L" ", cch);
        vx_wcscatn(g_cmdW, rest, cch);
    }
    na = WideCharToMultiByte(CP_ACP, 0, g_cmdW, -1, NULL, 0, NULL, NULL);
    if (na > 0) {
        g_cmdA = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)na);
        if (g_cmdA) WideCharToMultiByte(CP_ACP, 0, g_cmdW, -1, g_cmdA, na, NULL, NULL);
    }
}

static BOOL has_type_switch(const WCHAR *c)
{
    for (; *c; c++)
        if ((c[0] == ' ' || c[0] == '\t') && c[1] == '-' && c[2] == '-' && !vx_wcsnicmp(c + 3, L"type=", 5)) return TRUE;
    return FALSE;
}

/* Chromium's switches are saved for a program's whole folder, but the small
 * helpers in it refuse options they do not know and end (Discord's
 * gpu_encoder_helper.exe and DiscordSystemHelper.exe, exit code 2: seen on a real
 * PC, Discord then finds no hardware encoder). A program that is Chromium itself
 * exports GetHandleVerifier (its sandbox: Chrome, Electron, Edge) or uses
 * chrome_elf.dll, msedge_elf.dll or libcef.dll (Chrome, Brave, Edge, Discord, Spotify, Slack,
 * Signal, VS Code, Notion, Obsidian, Joplin, Heroic, Ubisoft looked at: each does,
 * their crash and installer helpers do not). Switches a user wrote are given to any program. */
static BOOL ends_like(const char *s, const char *end)
{
    int n = 0, m = 0;
    while (s[n]) n++;
    while (end[m]) m++;
    return n >= m && !vx_stricmp(s + n - m, end);
}

/* "libcef" in what the program has besides code. Command line tools are small: Spotify's */
static BOOL names_cef(const BYTE *base, const IMAGE_NT_HEADERS *nh)
{
    static const char want[] = "libcef";
    const IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nh);
    WORD i;
    for (i = 0; i < nh->FileHeader.NumberOfSections; i++) {
        const BYTE *p = base + s[i].VirtualAddress;
        DWORD n = s[i].Misc.VirtualSize, k, j, step;
        if ((s[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) || !(s[i].Characteristics & IMAGE_SCN_MEM_READ) ||
            s[i].VirtualAddress >= nh->OptionalHeader.SizeOfImage || n > nh->OptionalHeader.SizeOfImage - s[i].VirtualAddress) continue;
        for (k = 0; k + 2 * sizeof(want) <= n; k++) {
            if ((p[k] | 32) != 'l') continue;
            for (step = 1; step <= 2; step++) {                      /* (one byte a letter, or two) */
                for (j = 0; want[j] && (p[k + j * step] | 32) == want[j] && (step == 1 || !p[k + j * 2 + 1]); j++) ;
                if (!want[j]) return TRUE;
            }
        }
    }
    return FALSE;
}

static BOOL chromium_itself(const WCHAR *exe)
{
    BYTE *base = (BYTE *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    DWORD rva = nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    WCHAR cef[MAX_PATH];
    SIZE_T n;
    if (GetProcAddress((HMODULE)base, "GetHandleVerifier")) return TRUE;
    if (rva) {
        const IMAGE_IMPORT_DESCRIPTOR *id = (void *)(base + rva);
        for (; id->Name; id++) {
            const char *d = (const char *)(base + id->Name);
            if (ends_like(d, "_elf.dll") || ends_like(d, "libcef.dll")) return TRUE;
        }
    }
    /* a program that loads libcef.dll later has it beside it */
    vx_wcscpyn(cef, exe, MAX_PATH);
    for (n = vx_wcslen(cef); n && cef[n - 1] != '\\'; n--) ;
    cef[n] = 0;
    vx_wcscatn(cef, L"libcef.dll", MAX_PATH);
    if (GetFileAttributesW(cef) == INVALID_FILE_ATTRIBUTES) return FALSE;
    /* but so has a command line tool of the same program: that one is only taken for it if it speaks of it */
    return nh->OptionalHeader.Subsystem != IMAGE_SUBSYSTEM_WINDOWS_CUI || names_cef(base, nh);
}

static BOOL args_for(const WCHAR *exe)
{
    if (!g_layer.args[0] || has_type_switch(GetCommandLineW())) return FALSE;
    return !vx_chromium_part(g_layer.args) || chromium_itself(exe);
}

/* Chromium's setting with the GPU on. No Windows before 10 has the
 * DirectComposition it draws with (IDCompositionDevice3), and it has its own switch for
 * that: "--disable-direct-composition". The browser hands it to its GPU process, which
 * then draws into an ordinary swap chain of the window, and gives its windows
 * the redirection surface that needs, also when it is told Windows 11 (gl_switches.cc,
 * components/viz/common/features.cc ShouldRemoveRedirectionBitmap). Without
 * the switch Chromium finds out by itself up to 158; 159's GPU process ends where
 * the device is refused in any other way than src/dcomp does it. It came between 135
 * and 138; older ones do not look at it, and need nothing. */
static const WCHAR *chromium_more(void)
{
    const WCHAR *a = g_layer.args;
    if (vx_wcsnicmp(a, VX_CHROMIUM_GPU_ARGS, vx_wcslen(VX_CHROMIUM_GPU_ARGS))) return L"";
    for (; *a; a++) if (!vx_wcsnicmp(a, L"--disable-gpu", 13) && (!a[13] || a[13] == ' ')) return L"";
    return L" --disable-direct-composition";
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
        /* (saved by 1.9.0 or older: today without the switch against the sandbox) */
        SetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS",
                                vx_wcsicmp(buf, VX_WV2_NOSANDBOX VX_WV2_ARGS) ? buf : VX_WV2_ARGS);
    }
    RegCloseKey(k);
}

/* ---- Qt 6 programs --------------------------------------------------------
 * Qt 6.8 and later list fonts with DirectWrite's IDWriteFactory6 (Windows 10
 * 1803): without it QWindowsDirectWriteFontDatabase::populateFontDatabase
 * returns at once ("Can't initialize IDWriteFactory6"), the font list stays
 * empty and every letter is drawn as a box (Prism Launcher 12, Qt 6.11, on 7
 * and 8.1, 2026-12-11). Qt's own switch for this is the platform option
 * fontengine=gdi: fonts are listed with GDI, as by Qt 6.7 and earlier
 * (Qt source, qwindowsintegration.cpp parseOptions and fontDatabase()). Qt
 * reads it from QT_QPA_PLATFORM (qguiapplication.cpp). A value already there
 * for the windows platform ("windows:darkmode=2", from the user or a parent)
 * keeps its options and gets this one added, unless it names a font engine
 * itself; one for another platform, and a -platform argument, win. A Qt 6
 * program has Qt6Gui.dll next to it; its children inherit the value, which
 * Qt 5 ignores ("gdi" is not one of its engines).
 * Not for a Qt built on msvcrt.dll (MSYS2's mingw64): msvcrt copies the
 * environment before this runs, and its getenv reads that copy
 * (KNOWN_RISKS.md). */
static BOOL starts(const WCHAR *s, const WCHAR *with)
{
    while (*with) if (*s++ != *with++) return FALSE;
    return TRUE;
}
static void set_env_crt(const WCHAR *name, const WCHAR *val)
{
    /* SetEnvironmentVariableW updates the PEB environment block directly.
     * Because kernelvx.dll initializes before ucrtbase.dll's DllMain runs,
     * calling ucrtbase!_wputenv_s here would touch an uninitialized CRT heap;
     * ucrtbase reads the updated PEB environment when its own DllMain runs.
     * Only msvcrt.dll may already be initialized earlier in the graph. */
    SetEnvironmentVariableW(name, val);
}

static void qt6_gdi_fonts(const WCHAR *exe)
{
    static const WCHAR add[] = L":fontengine=gdi";
    WCHAR gui[MAX_PATH], v[512];
    SIZE_T n = vx_wcslen(exe), i;
    DWORD have;
    while (n && exe[n - 1] != '\\') n--;
    if (!n || n + 12 > MAX_PATH) return;
    vx_memcpy(gui, exe, n * sizeof(WCHAR));
    vx_wcscpyn(gui + n, L"Qt6Gui.dll", MAX_PATH - n);
    if (GetFileAttributesW(gui) == INVALID_FILE_ATTRIBUTES) return;
    have = GetEnvironmentVariableW(L"QT_QPA_PLATFORM", v, 512);
    if (!have) {
        VX_TRACE("a Qt 6 program: fonts listed with GDI (QT_QPA_PLATFORM=windows:fontengine=gdi)");
        set_env_crt(L"QT_QPA_PLATFORM", L"windows:fontengine=gdi");
        return;
    }
    /* "windows" or "windows:<options>", with room to add */
    if (have >= 512 - (sizeof(add) / sizeof(WCHAR)) || !starts(v, L"windows") || (v[7] && v[7] != ':')) return;
    for (i = 7; v[i]; i++)
        if (starts(v + i, L":fontengine=")) return;
    vx_wcscpyn(v + have, add, 512 - have);
    VX_TRACE("a Qt 6 program: fonts listed with GDI (added to QT_QPA_PLATFORM)");
    set_env_crt(L"QT_QPA_PLATFORM", v);
}

/* ---- Firefox and other Gecko programs -------------------------------------
 * Gecko runs pages, GPU, media, network and utility work in sandboxed child
 * processes. They get what this Windows has of what the sandbox asks for (jobs,
 * tokens, process.c), and the protections that only newer builds of Windows 10
 * have are left out by Gecko itself: it asks for the build first, and is
 * answered as the first Windows 10 (version.c). Until 1.8.6 VistaExt set Gecko's
 * switches MOZ_DISABLE_*_SANDBOX on Vista and 7, and pages ran with the user's
 * rights. A Gecko program, and each of its children, has xul.dll next to it. */
BOOL g_gecko;

static BOOL xul_beside(const WCHAR *exe)
{
    WCHAR xul[MAX_PATH];
    SIZE_T n = vx_wcslen(exe);
    while (n && exe[n - 1] != '\\') n--;
    if (!n || n + 8 > MAX_PATH) return FALSE;
    vx_memcpy(xul, exe, n * sizeof(WCHAR));
    vx_wcscpyn(xul + n, L"xul.dll", MAX_PATH - n);
    return GetFileAttributesW(xul) != INVALID_FILE_ATTRIBUTES;
}

/* ---- a sandboxed child ----------------------------------------------------
 * A sandbox (Chromium's, which Electron programs and Firefox use too) gives its
 * child a token with next to no rights (restricting SIDs), and lends its first
 * thread a better one for the start. When the child has what it needs, that is
 * taken away: from then on it can open no file, so no DLL can be loaded any more. */
BOOL in_sandbox(void)
{
    static volatile LONG r;                 /* 0: not asked yet, 1: no, 2: yes */
    HANDLE t;
    if (!r) {
        /* (a process that may not even look at its own token is in one) */
        if (NtOpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t) < 0) r = 2;
        else {
            r = IsTokenRestricted(t) ? 2 : 1;
            CloseHandle(t);
        }
    }
    return r == 2;
}

/* What a process on Windows 10 has from its start, and here comes from DLLs of VistaExt's
 * own. A sandboxed child must have them before it closes its sandbox: afterwards it can
 * open no file, and Chromium asks for them when it first needs them:
 *  - the API sets (WaitOnAddress: kernelbase.dll there);
 *  - random numbers (bcryptprimitives.dll, ProcessPrng). Chrome asks before, but not the
 *    Chromium in Steam and Spotify, and stops itself without. They come from a device, which
 *    is opened by asking once. */
static void before_the_sandbox_closes(void)
{
    static const WCHAR *const dll[] = { L"\\vxapi.dll",
#if VX_OS >= 601
        L"\\bcryptprimitives.dll",                        /* Windows' own, asked for by its name */
#endif
#if VX_OS < 602
        L"\\bcryptprimvx.dll",
#endif
    };
    BOOL (WINAPI *prng)(PBYTE, SIZE_T);
    WCHAR p[MAX_PATH];
    HMODULE m = NULL;
    BYTE one;
    UINT n = GetSystemDirectoryW(p, MAX_PATH), i;
    if (!n || n > MAX_PATH - 24) return;
    for (i = 0; i < sizeof(dll) / sizeof(dll[0]); i++) {
        vx_wcscpyn(p + n, dll[i], MAX_PATH - n);
        m = LoadLibraryExW(p, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    }
    prng = m ? (BOOL (WINAPI *)(PBYTE, SIZE_T))(void *)GetProcAddress(m, "ProcessPrng") : NULL;
    if (prng) prng(&one, 1);
    /* When Windows shuts down it ends the newest programs first. Steam starts a helper that
     * was ended again at once, so Windows ended helpers for four minutes and did not come to
     * Steam itself (Vista). After the program that started it (0x280), as Chrome does it. */
    SetProcessShutdownParameters(0x27F, SHUTDOWN_NORETRY);
}

/* ---- start-up ----------------------------------------------------------- */
/* Is this a program VistaExt runs? Then vxload is there. Without it (the tests
 * under Wine; a file that an earlier version changed and that is not put back yet)
 * the program's own import table names one of VistaExt's DLLs. */
static BOOL vistaext_runs(BYTE *base, IMAGE_NT_HEADERS *nh)
{
    IMAGE_DATA_DIRECTORY *dd = nh->OptionalHeader.DataDirectory;
    HMODULE vl = GetModuleHandleW(L"vxload.dll");
    if (vl) {
        BOOL (WINAPI *on)(void) = (BOOL (WINAPI *)(void))(void *)GetProcAddress(vl, "vxload_on");
        return !on || on();
    }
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
        vx_trace_init();
        DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
        /* Settings are saved under the real path; a program started through a
         * short one (C:\PROGRA~1\...) or a link must still find them. */
        if (n && n < MAX_PATH) vx_real_path(exe, exe);
        /* Only in a program VistaExt runs: one that ended up with kernelvx
         * some other way (a DLL of VistaExt's it loaded by hand) keeps its
         * real Windows version, its own command line and no crash window -
         * it must behave exactly as without VistaExt. */
        if (!runs_here()) return TRUE;
        if (in_sandbox()) before_the_sandbox_closes();
        if (n && n < MAX_PATH) start_watch(exe);
        avx_start();
        std_handles();
#if VX_OS < 602
        if (GetProcAddress(GetModuleHandleW(NULL), "DotNetRuntimeInfo")) dotnet_exceptions();       /* .NET inside the program's own file */
#endif
        if (n && n < MAX_PATH && (g_layer_ready = TRUE, vx_effective_layer(exe, &g_layer))) {
            if (g_layer.ver) apply_version();
            /* Chromium/Electron helper processes (same program, "--type=...")
             * get their switches from the main process, and some of them
             * (the crash reporter) refuse options they do not know */
            if (args_for(exe)) build_cmdline(chromium_more());
        }
        {   /* what this program's children inherit when they have no setting
             * of their own (vx_effective_layer): never one from further up */
            WCHAR parent[600];
            parent[0] = 0;
            if (g_layer_ready && !g_layer.off && !g_layer.real && (g_layer.ver || g_layer.webview2))
                vx_make_layer(parent, 600, g_layer.ver, g_layer.webview2, NULL);
            SetEnvironmentVariableW(L"VX_PARENT_LAYER", parent[0] ? parent : NULL);
        }
        if (n && n < MAX_PATH) { g_gecko = xul_beside(exe); qt6_gdi_fonts(exe); }
        setup_webview2();
    } else if (reason == DLL_PROCESS_DETACH) vt_end();
    return TRUE;
}
