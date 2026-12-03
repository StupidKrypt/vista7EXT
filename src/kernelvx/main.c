/* kernelvx.dll - kernel32 companion for Windows Vista.
 * Patched programs import kernelvx.dll instead of kernel32.dll. Everything
 * Vista already has is forwarded to kernel32 (see the generated .def); the
 * functions here are either missing on Vista or wrapped to fix behaviour.
 *
 * This file: process start-up (Windows version reporting, extra command line
 * arguments, WebView2 runtime), GetProcAddress fallback and DLL loading. */
#include "../common/vx.h"
#include "../common/companions.h"

static vx_layer g_layer;
static WCHAR *g_cmdW;
static char  *g_cmdA;
void vx_init_errmode(void);                 /* thread.c */

/* ---- Windows version reporting ------------------------------------------
 * GetVersion, GetVersionEx, VerifyVersionInfo and RtlGetVersion all read the
 * OS version from the PEB, so changing it there covers every caller in the
 * process (this is what Microsoft's own "version lie" shims do). */
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } VX_USTR;

static void apply_version(const vx_osver *v)
{
    BYTE *peb = vx_peb();
    VX_USTR *csd = (VX_USTR *)(peb + VX_PEB_CSDSTR);
    *(ULONG *)(peb + VX_PEB_MAJOR) = v->major;
    *(ULONG *)(peb + VX_PEB_MINOR) = v->minor;
    *(USHORT *)(peb + VX_PEB_BUILD) = (USHORT)v->build;
    *(USHORT *)(peb + VX_PEB_CSDNUM) = (USHORT)(v->spmajor << 8);
    csd->Buffer = (PWSTR)v->csd;
    csd->Length = (USHORT)(vx_wcslen(v->csd) * sizeof(WCHAR));
    csd->MaximumLength = csd->Length + sizeof(WCHAR);
}

/* The patched program's own version calls also come here, so the setting
 * holds even where a system reads the version from somewhere else (and
 * Windows 8.1+'s "manifest" cap on GetVersionEx does not apply). */
static void fix_vi(OSVERSIONINFOW *vi, BOOL wide)
{
    const vx_osver *v = g_layer.ver;
    vi->dwMajorVersion = v->major;
    vi->dwMinorVersion = v->minor;
    vi->dwBuildNumber = v->build;
    vi->dwPlatformId = VER_PLATFORM_WIN32_NT;
    if (wide) vx_wcscpyn(vi->szCSDVersion, v->csd, 128);
    else WideCharToMultiByte(CP_ACP, 0, v->csd, -1, ((OSVERSIONINFOA *)vi)->szCSDVersion, 128, NULL, NULL);
    if (vi->dwOSVersionInfoSize >= (wide ? sizeof(OSVERSIONINFOEXW) : sizeof(OSVERSIONINFOEXA))) {
        if (wide) { ((OSVERSIONINFOEXW *)vi)->wServicePackMajor = v->spmajor; ((OSVERSIONINFOEXW *)vi)->wServicePackMinor = 0; }
        else      { ((OSVERSIONINFOEXA *)vi)->wServicePackMajor = v->spmajor; ((OSVERSIONINFOEXA *)vi)->wServicePackMinor = 0; }
    }
}

VX_EXPORT BOOL WINAPI vx_GetVersionExW(LPOSVERSIONINFOW vi)
{
    if (!GetVersionExW(vi)) return FALSE;
    if (g_layer.ver) fix_vi(vi, TRUE);
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_GetVersionExA(LPOSVERSIONINFOA vi)
{
    if (!GetVersionExA(vi)) return FALSE;
    if (g_layer.ver) fix_vi((OSVERSIONINFOW *)vi, FALSE);
    return TRUE;
}

VX_EXPORT DWORD WINAPI vx_GetVersion(void)
{
    const vx_osver *v = g_layer.ver;
    if (!v) return GetVersion();
    return (v->build << 16) | (v->minor << 8) | v->major;
}

static int cmp_cond(ULONGLONG have, ULONGLONG want, BYTE cond)
{
    switch (cond) {
    case VER_EQUAL:         return have == want;
    case VER_GREATER:       return have > want;
    case VER_GREATER_EQUAL: return have >= want;
    case VER_LESS:          return have < want;
    case VER_LESS_EQUAL:    return have <= want;
    }
    return 0;
}

static BYTE cond_of(ULONGLONG mask, DWORD type)
{
    int bit = 0;
    while (!(type & 1)) { type >>= 1; bit++; }
    return (BYTE)((mask >> (bit * 3)) & 7);
}

/* Same rules as RtlVerifyVersionInfo: major, minor and service pack are
 * compared together as one version using the first condition given. */
VX_EXPORT BOOL WINAPI vx_VerifyVersionInfoW(LPOSVERSIONINFOEXW vi, DWORD type, DWORDLONG mask)
{
    const vx_osver *v = g_layer.ver;
    DWORD vtypes = VER_MAJORVERSION | VER_MINORVERSION | VER_SERVICEPACKMAJOR | VER_SERVICEPACKMINOR | VER_BUILDNUMBER;
    DWORD rest = type & ~vtypes;
    if (!v || !(type & vtypes)) return VerifyVersionInfoW(vi, type, mask);
    if (type & (VER_MAJORVERSION | VER_MINORVERSION | VER_SERVICEPACKMAJOR | VER_SERVICEPACKMINOR)) {
        DWORD first = (type & VER_MAJORVERSION) ? VER_MAJORVERSION : (type & VER_MINORVERSION) ? VER_MINORVERSION :
                      (type & VER_SERVICEPACKMAJOR) ? VER_SERVICEPACKMAJOR : VER_SERVICEPACKMINOR;
        ULONGLONG have = 0, want = 0;
        if (type & VER_MAJORVERSION)     { have |= (ULONGLONG)v->major << 48;   want |= (ULONGLONG)vi->dwMajorVersion << 48; }
        if (type & VER_MINORVERSION)     { have |= (ULONGLONG)v->minor << 32;   want |= (ULONGLONG)vi->dwMinorVersion << 32; }
        if (type & VER_SERVICEPACKMAJOR) { have |= (ULONGLONG)v->spmajor << 16; want |= (ULONGLONG)vi->wServicePackMajor << 16; }
        if (type & VER_SERVICEPACKMINOR) { want |= vi->wServicePackMinor; }
        if (!cmp_cond(have, want, cond_of(mask, first))) { SetLastError(ERROR_OLD_WIN_VERSION); return FALSE; }
    }
    if ((type & VER_BUILDNUMBER) && !cmp_cond(v->build, vi->dwBuildNumber, cond_of(mask, VER_BUILDNUMBER))) {
        SetLastError(ERROR_OLD_WIN_VERSION);
        return FALSE;
    }
    return rest ? VerifyVersionInfoW(vi, rest, mask) : TRUE;
}

VX_EXPORT BOOL WINAPI vx_VerifyVersionInfoA(LPOSVERSIONINFOEXA vi, DWORD type, DWORDLONG mask)
{
    OSVERSIONINFOEXW w;
    if (!g_layer.ver) return VerifyVersionInfoA(vi, type, mask);
    vx_memset(&w, 0, sizeof(w));
    w.dwOSVersionInfoSize = sizeof(w);
    w.dwMajorVersion = vi->dwMajorVersion; w.dwMinorVersion = vi->dwMinorVersion;
    w.dwBuildNumber = vi->dwBuildNumber; w.dwPlatformId = vi->dwPlatformId;
    w.wServicePackMajor = vi->wServicePackMajor; w.wServicePackMinor = vi->wServicePackMinor;
    w.wSuiteMask = vi->wSuiteMask; w.wProductType = vi->wProductType;
    return vx_VerifyVersionInfoW(&w, type, mask);
}

/* ---- extra command line arguments ---------------------------------------
 * kernel32 caches the command line before we run, so the patched program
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
 * loader at it (it reads these environment variables) in every patched
 * program. The WEBVIEW2 setting itself only makes sure a program that needs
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

/* ---- GetProcAddress fallback --------------------------------------------
 * Programs often probe for newer functions with
 * GetProcAddress(GetModuleHandle("kernel32"), "Name"). When the real DLL does
 * not have the function, look in the matching VistaExt companion. */
#define VX_W_(s) L##s
#define VX_W(s) VX_W_(s)
static const struct { const WCHAR *orig, *comp; int numbers; } g_map[] = {
#define VX_COMPANION(dll, comp, numbers) { VX_W(#dll) L".dll", VX_W(#comp) L".dll", numbers },
    VX_COMPANIONS
#undef VX_COMPANION
};

/* The companion for a module (FALSE if none). Programs call GetProcAddress
 * thousands of times at start-up, for hundreds of modules, so this asks the
 * loader nothing: the module's name comes from its own export directory,
 * which for these system DLLs is their file name. The companions themselves
 * are looked up once and never unloaded (they pin themselves). */
static struct {
    HMODULE comp; BYTE *lo, *hi; volatile LONG state;
    const char **impl; DWORD nimpl;     /* names the companion implements itself (not forwarders), sorted */
} g_comp[sizeof(g_map) / sizeof(g_map[0])];

/* The companion's own functions, from its export table: everything else it
 * exports only forwards to the system DLL, which GetProcAddress on that DLL
 * already found. The table's names are sorted, and so is this list. */
static void list_impl(unsigned m)
{
    BYTE *b = (BYTE *)g_comp[m].comp;
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_DATA_DIRECTORY *d = &nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    IMAGE_EXPORT_DIRECTORY *ed;
    DWORD *names, *funcs, i, n = 0;
    WORD *ords;
    const char **list;
    if (!d->VirtualAddress) return;
    ed = (IMAGE_EXPORT_DIRECTORY *)(b + d->VirtualAddress);
    names = (DWORD *)(b + ed->AddressOfNames);
    funcs = (DWORD *)(b + ed->AddressOfFunctions);
    ords = (WORD *)(b + ed->AddressOfNameOrdinals);
    if (!(list = HeapAlloc(GetProcessHeap(), 0, (ed->NumberOfNames + 1) * sizeof(char *)))) return;
    for (i = 0; i < ed->NumberOfNames; i++) {
        DWORD rva = funcs[ords[i]];
        if (rva >= d->VirtualAddress && rva < d->VirtualAddress + d->Size) continue;   /* forwarder */
        list[n++] = (const char *)b + names[i];
    }
    g_comp[m].impl = list;
    g_comp[m].nimpl = n;
}

static int str_cmp(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return (unsigned char)*a - (unsigned char)*b;
}

static BOOL implemented(unsigned m, const char *name)
{
    DWORD lo = 0, hi = g_comp[m].nimpl;
    if (!g_comp[m].impl) return TRUE;                /* no list: ask the companion */
    while (lo < hi) {
        DWORD mid = lo + (hi - lo) / 2;
        int r = str_cmp(name, g_comp[m].impl[mid]);
        if (!r) return TRUE;
        if (r < 0) hi = mid; else lo = mid + 1;
    }
    return FALSE;
}

static int ascii_wicmp(const char *a, const WCHAR *b)
{
    for (;; a++, b++) {
        WCHAR x = (WCHAR)(unsigned char)*a, y = *b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 1;
        if (!x) return 0;
    }
}

/* the export directory's DLL name, or NULL; "known" = h is a loaded image */
static const char *export_name(HMODULE h, BOOL known)
{
    BYTE *base = (BYTE *)h;
    IMAGE_DOS_HEADER *dh = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nh;
    IMAGE_DATA_DIRECTORY *dir;
    DWORD size;
    if ((ULONG_PTR)h & 0xFFFF) return NULL;          /* data-file handles and the like */
    if (!known) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(h, &mbi, sizeof(mbi)) || mbi.Type != MEM_IMAGE || mbi.AllocationBase != h) return NULL;
    }
    if (dh->e_magic != IMAGE_DOS_SIGNATURE || dh->e_lfanew <= 0 || dh->e_lfanew > 0x1000) return NULL;
    nh = (IMAGE_NT_HEADERS *)(base + dh->e_lfanew);
    if (nh->Signature != IMAGE_NT_SIGNATURE) return NULL;
    dir = &nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    size = nh->OptionalHeader.SizeOfImage;
    if (nh->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_EXPORT || !dir->VirtualAddress ||
        dir->VirtualAddress + sizeof(IMAGE_EXPORT_DIRECTORY) > size) return NULL;
    {
        DWORD rva = ((IMAGE_EXPORT_DIRECTORY *)(base + dir->VirtualAddress))->Name;
        return rva && rva < size - 16 ? (const char *)base + rva : NULL;
    }
}

/* the last few modules asked about, with their export name and the
 * companion entry (-1: none): GetProcAddress is called thousands of times
 * at start, mostly for the same few modules - one compare instead of 15
 * name compares. An entry is read and written without waiting: seq is odd
 * while it is written, and a reader takes it only if seq was the same before
 * and after. Racing threads only cost a recompute. */
#define NRECENT 8
static volatile struct { LONG seq; HMODULE h; const char *name; LONG m; } g_recent[NRECENT];
static volatile LONG g_recent_next;

static LONG recent_get(HMODULE h, const char *name)      /* -2: not there */
{
    unsigned r;
    for (r = 0; r < NRECENT; r++) {
        LONG seq = g_recent[r].seq, m;
        if ((seq & 1) || g_recent[r].h != h || g_recent[r].name != name) continue;
        m = g_recent[r].m;
        MemoryBarrier();
        if (g_recent[r].seq == seq && seq) return m;
    }
    return -2;
}

static void recent_put(HMODULE h, const char *name, LONG m)
{
    unsigned r = (unsigned)InterlockedIncrement(&g_recent_next) % NRECENT;
    LONG seq = g_recent[r].seq;
    if ((seq & 1) || InterlockedCompareExchange(&g_recent[r].seq, seq + 1, seq) != seq) return;   /* being written */
    g_recent[r].h = h;
    g_recent[r].name = name;
    g_recent[r].m = m;
    InterlockedExchange(&g_recent[r].seq, seq + 2);
}

static BOOL companion_of(HMODULE h, BOOL known, HMODULE *comp, BYTE **lo, BYTE **hi, unsigned *idx)
{
    const char *name = export_name(h, known);
    unsigned m;
    LONG cached;
    if (!name) return FALSE;
    cached = recent_get(h, name);
    if (cached == -1) return FALSE;
    for (m = cached >= 0 ? (unsigned)cached : 0; m < sizeof(g_map) / sizeof(g_map[0]); m++) {
        if (cached < 0 && (ascii_wicmp(name, g_map[m].orig) || !vx_companion_here(g_map[m].numbers))) continue;
        if (cached < 0) recent_put(h, name, (LONG)m);
        if (g_comp[m].state != 2) {
            HMODULE c = GetModuleHandleW(g_map[m].comp);
            if (!c) c = LoadLibraryW(g_map[m].comp);
            if (InterlockedCompareExchange(&g_comp[m].state, 1, 0) == 0) {
                if (c && c != h) {
                    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)((BYTE *)c + ((IMAGE_DOS_HEADER *)c)->e_lfanew);
                    g_comp[m].comp = c;
                    g_comp[m].lo = (BYTE *)c;
                    g_comp[m].hi = (BYTE *)c + nt->OptionalHeader.SizeOfImage;
                    list_impl(m);
                }
                InterlockedExchange(&g_comp[m].state, 2);   /* the entry is complete */
            } else {
                while (g_comp[m].state != 2) SwitchToThread();
            }
        }
        if (!g_comp[m].comp || g_comp[m].comp == h) return FALSE;
        *comp = g_comp[m].comp; *lo = g_comp[m].lo; *hi = g_comp[m].hi; *idx = m;
        return TRUE;
    }
    if (cached < 0) recent_put(h, name, -1);        /* no companion: remembered too */
    return FALSE;
}

/* GetProcAddress for a system DLL that has a VistaExt companion:
 *  - a function the DLL lacks comes from the companion;
 *  - a function the companion implements itself, although the DLL has it too
 *    (the Windows version wrappers, LoadLibraryEx, InitializeCriticalSectionEx
 *    and the like), also comes from the companion, so a program that looks it
 *    up gets the same behaviour as one that imports it. */
VX_EXPORT FARPROC WINAPI vx_GetProcAddress(HMODULE h, LPCSTR name)
{
    DWORD err;
    FARPROC p = GetProcAddress(h, name), c;
    HMODULE comp;
    BYTE *lo, *hi;
    unsigned m;
    if (!h || !((ULONG_PTR)name >> 16)) return p;          /* by ordinal */
    err = GetLastError();
    /* "procedure not found" (127) means Windows read h's export table: a
     * loaded module, so no memory query is needed to trust it */
    if (!companion_of(h, p != NULL || err == ERROR_PROC_NOT_FOUND, &comp, &lo, &hi, &m)) { SetLastError(err); return p; }
    if (p && !implemented(m, name)) { SetLastError(err); return p; }   /* the usual case: nothing to change */
    c = GetProcAddress(comp, name);
    if (p) {
        if (c && (BYTE *)c >= lo && (BYTE *)c < hi) p = c;  /* implemented by VistaExt */
        SetLastError(err);
        return p;
    }
    if (vx_tracing) {
        char b[160] = "GetProcAddress ";
        const char *s2 = c ? ": from VistaExt" : ": NOT FOUND";
        SIZE_T n = 15, i;
        for (i = 0; name[i] && n < 120; i++) b[n++] = name[i];
        while (*s2) b[n++] = *s2++;
        b[n] = 0;
        vx_trace(b);
    }
    SetLastError(c ? 0 : err);
    return c;
}

/* ---- DLL search flags (Windows 7 KB2533623 / Windows 8) ------------------
 * Vista's LoadLibraryEx rejects the LOAD_LIBRARY_SEARCH_* flags with
 * ERROR_INVALID_PARAMETER, which breaks many modern programs at start-up. */
#define VX_SEARCH_DLL_LOAD_DIR   0x00000100
#define VX_SEARCH_APP_DIR        0x00000200
#define VX_SEARCH_USER_DIRS      0x00000400
#define VX_SEARCH_SYSTEM32       0x00000800
#define VX_SEARCH_DEFAULT_DIRS   0x00001000
#define VX_SEARCH_MASK           0x0000FF00
#define VX_REQUIRE_SIGNED        0x00000080

static DWORD g_default_dirs;

static BOOL has_path(LPCWSTR n)
{
    for (; *n; n++) if (*n == '\\' || *n == '/' || *n == ':') return TRUE;
    return FALSE;
}

/* ---- DLLs Windows lacks ---------------------------------------------------
 * VistaExt's shcore, d3d12, (Vista and 7) combase and (Vista)
 * bcryptprimitives, and its API sets, have names of their own in System32
 * (companions.h, VX_NEWDLLS; vxs-ms-X for api-ms-X, vxe-ms-X for ext-ms-X),
 * so that programs VistaExt does not run find exactly what Windows has. A
 * program VistaExt runs that asks for one by its Windows name gets it here:
 * Windows is always asked first, and only when it has no such DLL is
 * VistaExt's taken. */
static const struct { const WCHAR *orig, *priv; } g_newdll[] = {
#define VX_NEWDLL(dll, priv) { VX_W(#dll) L".dll", VX_W(#priv) L".dll" },
    VX_NEWDLLS
#undef VX_NEWDLL
};

static BOOL ieq_w(const WCHAR *a, const WCHAR *b, SIZE_T n)     /* the first n characters, any case */
{
    SIZE_T i;
    for (i = 0; i < n; i++) {
        WCHAR x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return FALSE;
    }
    return TRUE;
}

/* VistaExt's file for <name> (a bare name, with or without ".dll", or a
 * path in System32), as a full path; FALSE if it has none */
static BOOL private_dll(LPCWSTR name, WCHAR *out)
{
    WCHAR sys[MAX_PATH];
    const WCHAR *base = name, *q;
    SIZE_T n, bl;
    unsigned i;
    UINT sl = GetSystemDirectoryW(sys, MAX_PATH);
    if (!name || !sl || sl > MAX_PATH - 80) return FALSE;
    for (q = name; *q; q++) if (*q == '\\' || *q == '/' || *q == ':') base = q + 1;
    if (base != name) {                                   /* a path: only System32's */
        n = (SIZE_T)(base - name) - 1;
        if (n != sl || !ieq_w(name, sys, n)) return FALSE;
    }
    bl = vx_wcslen(base);
    if (bl > 4 && ieq_w(base + bl - 4, L".dll", 4)) bl -= 4;
    if (!bl || bl > 70) return FALSE;
    vx_wcscpyn(out, sys, MAX_PATH);
    vx_wcscatn(out, L"\\", MAX_PATH);
    for (i = 0; i < sizeof(g_newdll) / sizeof(g_newdll[0]); i++) {
        SIZE_T ol = vx_wcslen(g_newdll[i].orig) - 4;
        if (ol == bl && ieq_w(base, g_newdll[i].orig, bl)) {
            /* Windows has one of that name after all (8.1's shcore): never ours */
            vx_wcscatn(out, g_newdll[i].orig, MAX_PATH);
            if (GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES) return FALSE;
            out[sl + 1] = 0;
            vx_wcscatn(out, g_newdll[i].priv, MAX_PATH);
            return GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES;
        }
    }
    if (bl > 4 && (ieq_w(base, L"api-", 4) || ieq_w(base, L"ext-", 4))) {
        n = vx_wcslen(out);
        out[n] = 'v'; out[n + 1] = 'x'; out[n + 2] = ieq_w(base, L"api-", 4) ? 's' : 'e';
        out[n + 3] = 0;
        vx_wcscatn(out, base + 3, n + bl + 1);          /* without its ".dll" */
        vx_wcscatn(out, L".dll", MAX_PATH);
        return GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES;
    }
    return FALSE;
}

static HMODULE load_ex(LPCWSTR name, HANDLE file, DWORD flags);
typedef struct dll_dir { struct dll_dir *next; WCHAR path[1]; } dll_dir;
static dll_dir *g_dll_dirs;
static SRWLOCK g_dll_dirs_lock = SRWLOCK_INIT;

VX_EXPORT HMODULE WINAPI vx_LoadLibraryExW(LPCWSTR name, HANDLE file, DWORD flags)
{
    WCHAR alt[MAX_PATH];
    HMODULE h = load_ex(name, file, flags);
    DWORD e;
    if (h || !name) return h;
    e = GetLastError();
    if ((e == ERROR_MOD_NOT_FOUND || e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) && private_dll(name, alt) &&
        (h = LoadLibraryExW(alt, file, (flags & ~(VX_SEARCH_MASK | VX_REQUIRE_SIGNED)) | LOAD_WITH_ALTERED_SEARCH_PATH)))
        return h;
    SetLastError(e);
    return NULL;
}

VX_EXPORT HMODULE WINAPI vx_LoadLibraryW(LPCWSTR name) { return vx_LoadLibraryExW(name, NULL, 0); }

VX_EXPORT HMODULE WINAPI vx_LoadLibraryA(LPCSTR name)
{
    WCHAR w[MAX_PATH];
    if (!name) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    if (!MultiByteToWideChar(CP_ACP, 0, name, -1, w, MAX_PATH)) return LoadLibraryA(name);      /* too long: Windows' own */
    return vx_LoadLibraryExW(w, NULL, 0);
}

VX_EXPORT HMODULE WINAPI vx_GetModuleHandleW(LPCWSTR name)
{
    WCHAR alt[MAX_PATH];
    HMODULE h = GetModuleHandleW(name);
    DWORD e;
    if (h || !name) return h;
    e = GetLastError();
    if (private_dll(name, alt) && (h = GetModuleHandleW(alt))) return h;
    SetLastError(e);
    return NULL;
}

VX_EXPORT HMODULE WINAPI vx_GetModuleHandleA(LPCSTR name)
{
    WCHAR w[MAX_PATH];
    if (!name) return GetModuleHandleA(NULL);
    if (!MultiByteToWideChar(CP_ACP, 0, name, -1, w, MAX_PATH)) return GetModuleHandleA(name);
    return vx_GetModuleHandleW(w);
}

VX_EXPORT BOOL WINAPI vx_GetModuleHandleExW(DWORD flags, LPCWSTR name, HMODULE *h)
{
    WCHAR alt[MAX_PATH];
    DWORD e;
    if (GetModuleHandleExW(flags, name, h)) return TRUE;
    e = GetLastError();
    if (name && !(flags & GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS) && private_dll(name, alt) &&
        GetModuleHandleExW(flags, alt, h)) return TRUE;
    SetLastError(e);
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_GetModuleHandleExA(DWORD flags, LPCSTR name, HMODULE *h)
{
    WCHAR w[MAX_PATH];
    if (!name || (flags & GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS) ||
        !MultiByteToWideChar(CP_ACP, 0, name, -1, w, MAX_PATH)) return GetModuleHandleExA(flags, name, h);
    return vx_GetModuleHandleExW(flags, w, h);
}

/* <dir>\<name> exists (name given ".dll" if it has no extension, as
 * LoadLibrary does): loaded from exactly there */
static HMODULE load_from(const WCHAR *dir, LPCWSTR name, HANDLE file, DWORD plain, BOOL *tried)
{
    WCHAR path[MAX_PATH];
    SIZE_T n = vx_wcslen(name), i;
    BOOL ext = FALSE;
    if (!dir || !dir[0] || vx_wcslen(dir) + n + 6 >= MAX_PATH) return NULL;
    for (i = n; i > 0 && name[i - 1] != '\\' && name[i - 1] != '/'; i--) if (name[i - 1] == '.') { ext = TRUE; break; }
    vx_wcscpyn(path, dir, MAX_PATH);
    if (path[vx_wcslen(path) - 1] != '\\') vx_wcscatn(path, L"\\", MAX_PATH);
    vx_wcscatn(path, name, MAX_PATH);
    if (!ext) vx_wcscatn(path, L".dll", MAX_PATH);
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return NULL;
    *tried = TRUE;
    return LoadLibraryExW(path, file, plain | LOAD_WITH_ALTERED_SEARCH_PATH);
}

/* LoadLibraryEx with the LOAD_LIBRARY_SEARCH_* flags (Windows 8, and 7/Vista
 * with KB2533623), where Windows has them not: a bare name is searched in
 * exactly the folders the flags name, in Microsoft's order ("If more than
 * one directory flag is specified": the program's folder, the folders added
 * with AddDllDirectory or SetDllDirectory, System32), never in the
 * standard search order (current folder, PATH) - falling back to it would
 * load a same-named DLL from there, the planting these flags exist to
 * prevent. A DLL already loaded (by that name) is returned, as Windows does
 * ("the loaded DLL, no matter which directory it is in"). */
/* The added folders, one after another, an empty one at the end (NULL: none).
 * A copy, so that the lock is not held while a DLL is loaded: its DllMain may
 * add or remove a folder itself. */
static WCHAR *copy_dll_dirs(void)
{
    dll_dir *d;
    WCHAR *all = NULL, *p;
    SIZE_T n = 1;
    AcquireSRWLockShared(&g_dll_dirs_lock);
    for (d = g_dll_dirs; d; d = d->next) n += vx_wcslen(d->path) + 1;
    if (n > 1 && (all = p = HeapAlloc(GetProcessHeap(), 0, n * sizeof(WCHAR)))) {
        for (d = g_dll_dirs; d; d = d->next) {
            SIZE_T l = vx_wcslen(d->path) + 1;
            vx_memcpy(p, d->path, l * sizeof(WCHAR));
            p += l;
        }
        *p = 0;
    }
    ReleaseSRWLockShared(&g_dll_dirs_lock);
    return all;
}

static HMODULE load_ex(LPCWSTR name, HANDLE file, DWORD flags)
{
    static int native = -1;     /* Windows 7 with KB2533623, or later */
    DWORD search, plain;
    if (native < 0) native = vx_native(K32, "AddDllDirectory") != NULL;
    if (native) return LoadLibraryExW(name, file, flags);
    search = flags & VX_SEARCH_MASK;
    plain = flags & ~(VX_SEARCH_MASK | VX_REQUIRE_SIGNED);
    if (!search && !(flags & VX_REQUIRE_SIGNED) && g_default_dirs && !(flags & LOAD_WITH_ALTERED_SEARCH_PATH))
        search = g_default_dirs;
    if (search & VX_SEARCH_DEFAULT_DIRS) search |= VX_SEARCH_APP_DIR | VX_SEARCH_USER_DIRS | VX_SEARCH_SYSTEM32;
    if (name && search) {
        if (has_path(name)) {
            if (search & VX_SEARCH_DLL_LOAD_DIR) plain |= LOAD_WITH_ALTERED_SEARCH_PATH;
            return LoadLibraryExW(name, file, plain);
        }
        if (search & (VX_SEARCH_APP_DIR | VX_SEARCH_USER_DIRS | VX_SEARCH_SYSTEM32)) {
            WCHAR dir[MAX_PATH];
            HMODULE h = NULL;
            BOOL tried = FALSE;
            DWORD n;
            if (!(plain & (LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE | LOAD_LIBRARY_AS_IMAGE_RESOURCE)) &&
                GetModuleHandleExW(0, name, &h))
                return h;              /* (GetModuleHandleEx takes the reference: no unload in between) */
            if (search & VX_SEARCH_APP_DIR) {
                n = GetModuleFileNameW(NULL, dir, MAX_PATH);
                while (n && dir[n - 1] != '\\') n--;
                if (n) { dir[n - 1] = 0; if ((h = load_from(dir, name, file, plain, &tried)) || tried) return h; }
            }
            if (search & VX_SEARCH_USER_DIRS) {
                WCHAR *dirs = copy_dll_dirs(), *d;
                for (d = dirs; d && *d && !h && !tried; d += vx_wcslen(d) + 1) h = load_from(d, name, file, plain, &tried);
                if (dirs) {
                    DWORD e = GetLastError();
                    HeapFree(GetProcessHeap(), 0, dirs);
                    SetLastError(e);
                }
                if (h || tried) return h;
                if (GetDllDirectoryW(MAX_PATH, dir) && dir[0] && ((h = load_from(dir, name, file, plain, &tried)) || tried))
                    return h;
            }
            if (search & VX_SEARCH_SYSTEM32) {
                n = GetSystemDirectoryW(dir, MAX_PATH);
                if (n && n < MAX_PATH && ((h = load_from(dir, name, file, plain, &tried)) || tried)) return h;
            }
            SetLastError(ERROR_MOD_NOT_FOUND);
            return NULL;
        }
    }
    return LoadLibraryExW(name, file, plain);
}

VX_EXPORT HMODULE WINAPI vx_LoadLibraryExA(LPCSTR name, HANDLE file, DWORD flags)
{
    WCHAR w[MAX_PATH];
    if (!name) return vx_LoadLibraryExW(NULL, file, flags);
    if (!MultiByteToWideChar(CP_ACP, 0, name, -1, w, MAX_PATH))
        return LoadLibraryExA(name, file, flags & ~(VX_SEARCH_MASK | VX_REQUIRE_SIGNED));
    return vx_LoadLibraryExW(w, file, flags);
}

VX_EXPORT BOOL WINAPI vx_SetDefaultDllDirectories(DWORD flags)
{
    VX_NATIVE_UPDATE(K32, SetDefaultDllDirectories, BOOL, (DWORD), (flags));
    if (!(flags & VX_SEARCH_MASK)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    g_default_dirs = flags & VX_SEARCH_MASK;
    /* Removing the current directory from the search path is the main
     * security point of this API; SetDllDirectory("") does that on Vista. */
    SetDllDirectoryW(L"");
    return TRUE;
}

/* AddDllDirectory: emulated by prepending the folder to PATH, which the
 * standard search order includes. The cookie is a record holding a copy of
 * the path; the records VistaExt handed out are kept in a list, so that
 * RemoveDllDirectory with a cookie it did not hand out (or one already
 * removed) fails as Windows' own does instead of freeing foreign memory. One
 * lock keeps two threads from changing PATH at the same time. */
VX_EXPORT PVOID WINAPI vx_AddDllDirectory(PCWSTR dir)
{
    WCHAR *path;
    DWORD n, dl;
    dll_dir *rec;
    VX_NATIVE_UPDATE(K32, AddDllDirectory, PVOID, (PCWSTR), (dir));
    if (!dir || !has_path(dir)) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    dl = (DWORD)vx_wcslen(dir);
    if (!(rec = HeapAlloc(GetProcessHeap(), 0, sizeof(*rec) + dl * sizeof(WCHAR)))) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    vx_wcscpyn(rec->path, dir, dl + 1);
    AcquireSRWLockExclusive(&g_dll_dirs_lock);
    n = GetEnvironmentVariableW(L"PATH", NULL, 0);
    path = HeapAlloc(GetProcessHeap(), 0, (n + dl + 2) * sizeof(WCHAR));
    if (path) {
        vx_wcscpyn(path, dir, dl + 1);
        path[dl] = ';';
        path[dl + 1] = 0;
        if (n) GetEnvironmentVariableW(L"PATH", path + dl + 1, n);
        SetEnvironmentVariableW(L"PATH", path);
        HeapFree(GetProcessHeap(), 0, path);
    }
    rec->next = g_dll_dirs;
    g_dll_dirs = rec;
    ReleaseSRWLockExclusive(&g_dll_dirs_lock);
    return rec;
}

VX_EXPORT BOOL WINAPI vx_RemoveDllDirectory(PVOID cookie)
{
    WCHAR *path, *p;
    DWORD n, dl;
    dll_dir **pp, *rec = NULL;
    VX_NATIVE_UPDATE(K32, RemoveDllDirectory, BOOL, (PVOID), (cookie));
    AcquireSRWLockExclusive(&g_dll_dirs_lock);
    for (pp = &g_dll_dirs; *pp; pp = &(*pp)->next)
        if (*pp == cookie) { rec = *pp; *pp = rec->next; break; }
    if (!rec) {
        ReleaseSRWLockExclusive(&g_dll_dirs_lock);
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    dl = (DWORD)vx_wcslen(rec->path);
    n = GetEnvironmentVariableW(L"PATH", NULL, 0);
    path = n ? HeapAlloc(GetProcessHeap(), 0, n * sizeof(WCHAR)) : NULL;
    if (path && GetEnvironmentVariableW(L"PATH", path, n)) {
        for (p = path; *p; ) {
            WCHAR *e = p;
            while (*e && *e != ';') e++;
            if ((DWORD)(e - p) == dl && !vx_wcsnicmp(p, rec->path, dl)) {
                if (*e == ';') e++;
                memmove(p, e, (vx_wcslen(e) + 1) * sizeof(WCHAR));
                SetEnvironmentVariableW(L"PATH", path);
                break;
            }
            p = *e ? e + 1 : e;
        }
    }
    ReleaseSRWLockExclusive(&g_dll_dirs_lock);
    if (path) HeapFree(GetProcessHeap(), 0, path);
    HeapFree(GetProcessHeap(), 0, rec);
    return TRUE;
}

VX_EXPORT HMODULE WINAPI vx_LoadPackagedLibrary(LPCWSTR name, DWORD reserved)
{
    SetLastError(15700 /* APPMODEL_ERROR_NO_PACKAGE */);
    return NULL;
}

/* ---- start-up ----------------------------------------------------------- */
/* ---- crash window ---------------------------------------------------------
 * For a windowed program's main process, kernelvx starts vxwatch.exe, which
 * waits for the program to end. If it ends with a crash code, vxwatch shows
 * what happened and lets the user restart it told another Windows version.
 * The program records its last serious exception (and, for programs that
 * stop themselves on a failed check, the message they formatted) in a small
 * shared block; vxwatch gets that and a handle to the process by
 * inheritance, so it works even if the program dies at once. */
static vx_watch *g_watch;
static HANDLE g_watch_sec;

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
    ULONG_PTR top = (ULONG_PTR)((NT_TIB *)NtCurrentTeb())->StackBase, end = sp + 16384, i;
    const BYTE *m = (const BYTE *)sp;
    int step;
    if (!sp || sp >= top) return;
    if (end > top) end = top;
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

/* Was this process started by the same program (a helper process of a
 * multi-process program: browsers' renderers, Electron helpers, ...)? Then
 * its main process is the one users see and restart. */
LONG WINAPI NtQueryInformationProcess(HANDLE, int, PVOID, ULONG, PULONG);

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
        GetLongPathNameW(parent, parent, MAX_PATH);
        same = !vx_wcsicmp(parent, exe);
    }
    CloseHandle(h);
    return same;
}

/* The module an address belongs to, without the loader's lock (an
 * exception can come while another thread holds it): the image mapping that
 * contains the address, and that mapping's file name. */
LONG WINAPI NtQueryVirtualMemory(HANDLE, PVOID, int, PVOID, SIZE_T, PSIZE_T);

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
        NtQueryVirtualMemory(GetCurrentProcess(), mbi.AllocationBase, 2 /* MemoryMappedFilenameInformation */,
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

/* Called for every exception in the program, also for ones it handles
 * itself (Java, .NET and WebAssembly use access violations on purpose), so
 * it does very little: no loader calls, little stack (it may run on the
 * last page of an overflowed stack), and one thread at a time. */
static LONG CALLBACK watch_veh(EXCEPTION_POINTERS *ep)
{
    static volatile LONG busy;
    DWORD c = ep->ExceptionRecord->ExceptionCode;
    ULONG_PTR sp;
    if (!g_watch || !serious(c) || InterlockedExchange(&busy, 1)) return EXCEPTION_CONTINUE_SEARCH;
    g_watch->code = (LONG)c;
    where_of(ep->ExceptionRecord->ExceptionAddress);
#ifdef _WIN64
    sp = ep->ContextRecord->Rsp;
#else
    sp = ep->ContextRecord->Esp;
#endif
    if (c == 0x80000003 || c == 0xC000001D || c == 0xC0000409) stack_message(sp);
    InterlockedExchange(&busy, 0);
    return EXCEPTION_CONTINUE_SEARCH;
}

/* A process starts with its parent's error mode, so a program this one starts
 * would have no crash box either, also one VistaExt does not run. The mode
 * VistaExt set is taken off while a process is being started. */
static SRWLOCK g_mode_lock = SRWLOCK_INIT;
static BOOL g_no_box;           /* VistaExt set SEM_NOGPFAULTERRORBOX (the program had not) */
static LONG g_starting;         /* processes being started now */

void vx_child_begin(void)
{
    AcquireSRWLockExclusive(&g_mode_lock);
    if (!g_starting++ && g_no_box) SetErrorMode(GetErrorMode() & ~SEM_NOGPFAULTERRORBOX);
    ReleaseSRWLockExclusive(&g_mode_lock);
}

void vx_child_end(void)
{
    DWORD e = GetLastError();
    AcquireSRWLockExclusive(&g_mode_lock);
    if (!--g_starting && g_no_box) SetErrorMode(GetErrorMode() | SEM_NOGPFAULTERRORBOX);
    ReleaseSRWLockExclusive(&g_mode_lock);
    SetLastError(e);
}

static DWORD WINAPI watch_launch(LPVOID unused)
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
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return 0;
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
    return 0;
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

/* an import's (ASCII) DLL name against a wide one, ignoring case */
static BOOL dll_is(const char *a, const WCHAR *w)
{
    for (; *a && *w; a++, w++) {
        WCHAR x = (WCHAR)(unsigned char)*a, y = *w;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return FALSE;
    }
    return !*a && !*w;
}

static BOOL vistaext_dll(const char *n)
{
    unsigned i;
    if ((n[0] | 32) == 'v' && (n[1] | 32) == 'x' && ((n[2] | 32) == 's' || (n[2] | 32) == 'e') && n[3] == '-')
        return TRUE;                                   /* VistaExt's own copies of API sets */
    for (i = 0; i < sizeof(g_map) / sizeof(g_map[0]); i++) if (dll_is(n, g_map[i].comp)) return TRUE;
    return FALSE;
}

/* Is this a program VistaExt runs? Patched on disk, or registered for the
 * in-memory mode (vxload switched its imports in memory): either way its own
 * import table names one of VistaExt's DLLs. Other programs can have kernelvx
 * loaded too, through VistaExt's API-set DLLs in the system folder (seen:
 * .NET's optimizer mscorsvw.exe, Windows Search's filter host); they are not
 * VistaExt's to watch. */
static BOOL vistaext_runs(BYTE *base, IMAGE_NT_HEADERS *nh)
{
    IMAGE_DATA_DIRECTORY *dd = nh->OptionalHeader.DataDirectory;
    if (GetModuleHandleW(L"vxload.dll")) return TRUE;
    if (nh->OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_IMPORT && dd[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress) {
        IMAGE_IMPORT_DESCRIPTOR *id = (void *)(base + dd[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
        for (; id->Name; id++) if (vistaext_dll((const char *)base + id->Name)) return TRUE;
    }
    if (nh->OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT &&
        dd[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress) {
        /* 8 DWORDs each: attributes, then the DLL's name - an RVA (attribute
         * 1, every current linker) or, in old 32-bit programs, an address */
        DWORD *d = (DWORD *)(base + dd[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress);
        for (; d[1]; d += 8) {
            const char *n = (d[0] & 1) ? (const char *)base + d[1] : sizeof(void *) == 4 ? (const char *)(ULONG_PTR)d[1] : NULL;
            if (n && vistaext_dll(n)) return TRUE;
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

static void start_watch(const WCHAR *exe)
{
    IMAGE_NT_HEADERS *nh;
    BYTE *base = (BYTE *)GetModuleHandleW(NULL);
    const WCHAR *c = GetCommandLineW();
    HANDLE th;
    if (GetEnvironmentVariableW(L"VX_NO_WATCH", NULL, 0) || !base) return;
    nh = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    if (nh->OptionalHeader.Subsystem != IMAGE_SUBSYSTEM_WINDOWS_GUI) return;   /* windowed programs only */
    if (!vistaext_runs(base, nh)) return;                                      /* VistaExt's programs only */
    /* helper processes of multi-process programs: the main process has the window */
    if (started_by_itself(exe)) return;
    if (crash_window_off(exe)) return;
    if (!(g_watch_sec = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(vx_watch), NULL))) return;
    if (!(g_watch = MapViewOfFile(g_watch_sec, FILE_MAP_WRITE, 0, 0, sizeof(vx_watch)))) return;
    g_watch->magic = VX_WATCH_MAGIC;
    vx_wcscpyn(g_watch->exe, exe, MAX_PATH);
    vx_wcscpyn(g_watch->cmdline, c, 4096);
    GetCurrentDirectoryW(MAX_PATH, g_watch->cwd);
    AddVectoredExceptionHandler(0, watch_veh);
    /* the thread starts once the loader is done (no process start under the loader lock) */
    if ((th = CreateThread(NULL, 0, watch_launch, NULL, 0, NULL))) CloseHandle(th);
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        WCHAR exe[MAX_PATH];
        DisableThreadLibraryCalls(inst);
        vx_pin((void *)DllMainCRTStartup);
        vx_init_errmode();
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
            if (g_layer.ver) apply_version(g_layer.ver);
            /* Chromium/Electron helper processes (same program, "--type=...")
             * get their switches from the main process, and some of them
             * (the crash reporter) refuse options they do not know */
            if (g_layer.args[0] && !has_type_switch(GetCommandLineW())) build_cmdline();
        }
        setup_webview2();
    }
    return TRUE;
}
