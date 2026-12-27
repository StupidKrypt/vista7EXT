/* kernelvx - GetProcAddress and loading DLLs: what Windows lacks comes from VistaExt. */
#include "kernelvx_int.h"
#include "../common/byname.h"
#include "../common/companions.h"
#include "../common/runtimes.h"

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
        if (rva && rva < size) {
            const char *s = (const char *)base + rva;
            DWORD rem = size - rva, k;
            for (k = 0; k < rem && k < 256; k++) if (!s[k]) return s;
        }
        return NULL;
    }
}

BOOL own_dll(const char *name)
{
    unsigned i;
    if (!ascii_wicmp(name, L"vxapi.dll")) return TRUE;
    for (i = 0; i < sizeof(g_map) / sizeof(g_map[0]); i++) if (!ascii_wicmp(name, g_map[i].comp)) return TRUE;
    return FALSE;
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

/* one of VistaExt's DLLs, from the folder this one is in (System32): by its name alone
 * Windows would look in the program's own folder first. One that is loaded from there is
 * found without touching the disk (a process whose sandbox is closed can open no file). */
static HMODULE load_beside(const WCHAR *file)
{
    extern IMAGE_DOS_HEADER __ImageBase;
    WCHAR me[MAX_PATH + 40], its[MAX_PATH + 40];
    HMODULE m = GetModuleHandleW(file);
    DWORD n = GetModuleFileNameW((HMODULE)&__ImageBase, me, MAX_PATH);
    if (!n || n >= MAX_PATH) return NULL;
    while (n && me[n - 1] != '\\') n--;
    vx_wcscpyn(me + n, file, 39);
    if (m && GetModuleFileNameW(m, its, MAX_PATH) && !vx_wcsicmp(me, its)) return m;
    return LoadLibraryExW(me, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
}

/* a dxgi.dll outside Windows' folder, or a d3d11.dll beside such a one (VX_OWN) */
static BOOL its_own_graphics(HMODULE h)
{
    WCHAR p[MAX_PATH + 12], win[MAX_PATH];
    DWORD n = GetModuleFileNameW(h, p, MAX_PATH);
    UINT w = GetSystemWindowsDirectoryW(win, MAX_PATH);
    if (!n || n >= MAX_PATH || !w || w >= MAX_PATH) return FALSE;
    if (!vx_wcsnicmp(p, win, w) && p[w] == '\\') return FALSE;
    while (n && p[n - 1] != '\\') n--;
    vx_wcscpyn(p + n, L"dxgi.dll", 12);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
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
        if (cached < 0 && (ascii_wicmp(name, g_map[m].orig) || !vx_companion_here(g_map[m].numbers) || (g_map[m].numbers & VX_FEW))) continue;
        if (cached < 0 && (g_map[m].numbers & VX_OWN) && its_own_graphics(h)) break;
        if (cached < 0) recent_put(h, name, (LONG)m);
        if (g_comp[m].state != 2) {
            HMODULE c = load_beside(g_map[m].comp);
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

static BOOL private_dll(LPCWSTR name, WCHAR *out, BOOL allow_load);

/* A function missing in an API set that Windows does have: the Universal C
 * Runtime update brings real files of some of these names to Vista and 7, with
 * only the functions it needs itself (api-ms-win-core-synch-l1-2-0 without
 * WaitOnAddress). vxapi.dll has the rest. */
static FARPROC from_api_set(HMODULE h, LPCSTR name)
{
    const char *n = export_name(h, TRUE);
    WCHAR w[80], path[MAX_PATH];
    HMODULE c;
    unsigned i;
    if (!n || !n[0] || !n[1] || !n[2] || ((n[0] | 32) != 'a' && (n[0] | 32) != 'e') || n[3] != '-') return NULL;       /* api-..., ext-... */
    for (i = 0; n[i] && i < 79; i++) w[i] = (BYTE)n[i];
    w[i] = 0;
    if (n[i] || !private_dll(w, path, TRUE)) return NULL;
    if (!(c = GetModuleHandleW(path))) c = LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    return c && c != h ? GetProcAddress(c, name) : NULL;
}

/* Windows 10's dark mode functions have no names, only numbers in uxtheme.dll
 * (104, 106, 132 to 139), and programs told Windows 10 ask for them: Chromium
 * for 133 and 135 (base/win/dark_mode_support.cc), and so Discord and every
 * browser. Windows 7 and 8 have other functions under these numbers; called
 * with dark mode's parameters, Windows 8's crash the program. Not found is
 * what a Windows without dark mode says, and Chromium then does without. */
static BOOL dark_mode_number(ULONG_PTR n) { return n == 104 || n == 106 || (n >= 132 && n <= 139); }

static BOOL told_ten(void)
{
    ULONG maj, min, bld;
    vx_peb_version(&maj, &min, &bld);
    return maj >= 10;
}

static BOOL is_uxtheme(HMODULE h)
{
    const char *n = export_name(h, TRUE);                  /* (a function was found in it: a loaded image) */
    return n && (!ascii_wicmp(n, L"uxtheme.dll") || !ascii_wicmp(n, L"uxtvx.dll"));
}

/* Programs for Windows 10 ask user32 for private functions by number (Edge: 2665,
 * with a window). Those have no name there. Here the same number can be a named
 * function: on Vista every one from 2001 to 2787 is (2665: SetRectEmpty, which
 * wrote to the window handle as if it were a rectangle). */
static BOOL named_number(HMODULE h, ULONG_PTR n)
{
    const char *dll = export_name(h, TRUE);
    BYTE *b = (BYTE *)h;
    IMAGE_EXPORT_DIRECTORY *ed;
    WORD *ords;
    DWORD i;
    if (!dll || ascii_wicmp(dll, L"user32.dll")) return FALSE;
    ed = (IMAGE_EXPORT_DIRECTORY *)(b + ((IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew))->OptionalHeader.DataDirectory[0].VirtualAddress);
    ords = (WORD *)(b + ed->AddressOfNameOrdinals);
    for (i = 0; i < ed->NumberOfNames; i++) if (ed->Base + ords[i] == n) return TRUE;
    return FALSE;
}

/* APIs whose presence via GetProcAddress causes runtimes (V8/Chromium/Electron,
 * .NET, Rust) to commit to Win10+ kernel features that Vista/7/8.1 cannot
 * emulate (e.g. virtual-memory placeholder splitting via VirtualFree 0x8002). */
static BOOL hidden_probe(LPCSTR name)
{
    /* only for who imports them: who asks has a way without, which is better here (ioring.c, new11.c) */
    static const char *const only_imports[] = { "SetProcessValidCallTargets", "QueryIoRingCapabilities", "IsIoRingOpSupported", "CreateIoRing", "GetIoRingInfo", "SubmitIoRing",
        "CloseIoRing", "PopIoRingCompletion", "SetIoRingCompletionEvent", "BuildIoRingCancelRequest", "BuildIoRingReadFile",
        "BuildIoRingRegisterFileHandles", "BuildIoRingRegisterBuffers" };
    unsigned i;
    for (i = 0; i < sizeof(only_imports) / sizeof(*only_imports); i++) if (!vx_strcmp(name, only_imports[i])) return TRUE;
    return !vx_strcmp(name, "VirtualAlloc2") || !vx_strcmp(name, "VirtualAlloc2FromApp") ||
           !vx_strcmp(name, "MapViewOfFile3") || !vx_strcmp(name, "MapViewOfFile3FromApp") ||
           !vx_strcmp(name, "UnmapViewOfFile2") ||
           !vx_strcmp(name, "MFCreateDXGIDeviceManager") || !vx_strcmp(name, "MFLockDXGIDeviceManager");
}

/* Dynamic GetProcAddress fallbacks for DLLs that lack static winexports
 * forwarder tables (iphlpapi.dll, crypt32.dll) — only returned when the real
 * Windows DLL returned ERROR_PROC_NOT_FOUND, so native exports are never overridden. */
typedef struct {
    DWORD ConnectivityLevel; /* 1 = None, 2 = LocalAccess, 4 = InternetAccess */
    DWORD ConnectivityCost;  /* 1 = NetworkConnectivityCostHintUnrestricted */
    BOOLEAN ApproachingDataLimit;
    BOOLEAN OverDataLimit;
    BOOLEAN Roaming;
} VX_NL_NETWORK_CONNECTIVITY_HINT;

static DWORD WINAPI shim_GetNetworkConnectivityHint(VX_NL_NETWORK_CONNECTIVITY_HINT *hint)
{
    typedef DWORD (WINAPI *best_if_fn)(DWORD, PDWORD);
    typedef DWORD (WINAPI *num_if_fn)(PDWORD);
    static best_if_fn volatile p_best;
    static num_if_fn volatile p_num;
    static volatile LONG init;
    DWORD idx = 0, nif = 0;
    VX_TRACE("iphlpapi!GetNetworkConnectivityHint");
    if (!hint) return ERROR_INVALID_PARAMETER;
    if (!init) {
        HMODULE iph = GetModuleHandleW(L"iphlpapi.dll");
        if (iph) {
            p_best = (best_if_fn)(void *)GetProcAddress(iph, "GetBestInterface");
            p_num  = (num_if_fn)(void *)GetProcAddress(iph, "GetNumberOfInterfaces");
        }
        InterlockedExchange(&init, 1);
    }
    hint->ConnectivityCost = 1; /* NetworkConnectivityCostHintUnrestricted */
    hint->ApproachingDataLimit = FALSE;
    hint->OverDataLimit = FALSE;
    hint->Roaming = FALSE;
    if (p_best && p_best(0x08080808u, &idx) == ERROR_SUCCESS && idx)
        hint->ConnectivityLevel = 3; /* NetworkConnectivityLevelHintInternetAccess (4 is a network with a sign-in page) */
    else if (p_num && p_num(&nif) == ERROR_SUCCESS && nif > 1)
        hint->ConnectivityLevel = 2; /* NetworkConnectivityLevelHintLocalAccess */
    else
        hint->ConnectivityLevel = p_best ? 1 : 3;
    return ERROR_SUCCESS;
}

static DWORD WINAPI shim_GetNetworkConnectivityHintForInterface(DWORD idx, VX_NL_NETWORK_CONNECTIVITY_HINT *hint)
{
    typedef DWORD (WINAPI *best_if_fn)(DWORD, PDWORD);
    DWORD best = 0;
    VX_TRACE("iphlpapi!GetNetworkConnectivityHintForInterface");
    if (!hint || !idx) return ERROR_INVALID_PARAMETER;
    hint->ConnectivityCost = 1;
    hint->ApproachingDataLimit = FALSE;
    hint->OverDataLimit = FALSE;
    hint->Roaming = FALSE;
    {
        HMODULE iph = GetModuleHandleW(L"iphlpapi.dll");
        best_if_fn p_best = iph ? (best_if_fn)(void *)GetProcAddress(iph, "GetBestInterface") : NULL;
        if (p_best && p_best(0x08080808u, &best) == ERROR_SUCCESS && best == idx)
            hint->ConnectivityLevel = 3; /* InternetAccess */
        else
            hint->ConnectivityLevel = 2; /* LocalAccess */
    }
    return ERROR_SUCCESS;
}

typedef void (WINAPI *vx_net_hint_cb)(PVOID, VX_NL_NETWORK_CONNECTIVITY_HINT);
typedef struct {
    vx_net_hint_cb cb;
    PVOID ctx;
} vx_net_notify_slot;

static vx_net_notify_slot g_net_slots[64];
static volatile LONG g_net_slot_next;

static void WINAPI route_change_adapter(PVOID caller_ctx, PVOID row, DWORD notify_type)
{
    vx_net_notify_slot *slot = (vx_net_notify_slot *)caller_ctx;
    VX_NL_NETWORK_CONNECTIVITY_HINT h;
    (void)row; (void)notify_type;
    if (!slot || !slot->cb) return;
    shim_GetNetworkConnectivityHint(&h);
    slot->cb(slot->ctx, h);
}

static DWORD WINAPI shim_NotifyNetworkConnectivityHintChange(
    vx_net_hint_cb cb, PVOID ctx, BOOLEAN initial, HANDLE *nh)
{
    typedef DWORD (WINAPI *notify_route_fn)(USHORT, PVOID, PVOID, BOOLEAN, HANDLE *);
    HMODULE iph;
    notify_route_fn p_nr;
    DWORD r;
    vx_net_notify_slot *slot;
    VX_TRACE("iphlpapi!NotifyNetworkConnectivityHintChange");
    if (!cb || !nh) return ERROR_INVALID_PARAMETER;
    *nh = NULL;
    /* Delegate to native iphlpapi!NotifyRouteChange2 (Vista+) so the returned
     * handle is genuinely owned by iphlpapi and safely cancellable by native
     * iphlpapi!CancelMibChangeNotify2(*nh) without crashing or leaking. */
    iph = GetModuleHandleW(L"iphlpapi.dll");
    p_nr = iph ? (notify_route_fn)(void *)GetProcAddress(iph, "NotifyRouteChange2") : NULL;
    if (!p_nr) return ERROR_NOT_SUPPORTED;
    slot = &g_net_slots[(ULONG)InterlockedIncrement(&g_net_slot_next) & 63u];
    slot->cb = cb;
    slot->ctx = ctx;
    r = p_nr(0 /* AF_UNSPEC */, (PVOID)(void *)route_change_adapter, slot, FALSE, nh);
    if (r != ERROR_SUCCESS) return r;
    if (initial) {
        VX_NL_NETWORK_CONNECTIVITY_HINT h;
        shim_GetNetworkConnectivityHint(&h);
        cb(ctx, h);
    }
    return ERROR_SUCCESS;
}

static DWORD WINAPI shim_GetCurrentThreadCompartmentId(void)
{
    return 1; /* DEFAULT_COMPARTMENT_ID */
}

static DWORD WINAPI shim_SetCurrentThreadCompartmentId(DWORD id)
{
    return (id == 0 || id == 1) ? ERROR_SUCCESS : ERROR_NOT_SUPPORTED;
}

static BOOL WINAPI shim_CertIsWeakHash(DWORD type, LPCWSTR name, DWORD flags, const void *key,
                                       const FILETIME *ts, LPCWSTR oid)
{
    VX_TRACE("crypt32!CertIsWeakHash");
    (void)type; (void)flags; (void)key; (void)ts; (void)oid;
    if (!name || !name[0]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    /* Standard CNG weak hash names and legacy PKCS/RSA/SHA1 OIDs. */
    if (!vx_wcsicmp(name, L"MD2") || !vx_wcsicmp(name, L"MD4") ||
        !vx_wcsicmp(name, L"MD5") || !vx_wcsicmp(name, L"SHA1") ||
        !vx_wcsicmp(name, L"1.2.840.113549.2.2") ||
        !vx_wcsicmp(name, L"1.2.840.113549.2.4") ||
        !vx_wcsicmp(name, L"1.2.840.113549.2.5") ||
        !vx_wcsicmp(name, L"1.2.840.113549.1.1.2") ||
        !vx_wcsicmp(name, L"1.2.840.113549.1.1.3") ||
        !vx_wcsicmp(name, L"1.2.840.113549.1.1.4") ||
        !vx_wcsicmp(name, L"1.2.840.113549.1.1.5") ||
        !vx_wcsicmp(name, L"1.3.14.3.2.26"))
        return TRUE;
    return FALSE;
}

static FARPROC dynamic_shim(HMODULE h, LPCSTR name)
{
    const char *en = export_name(h, TRUE);
    if (!en) return NULL;
#define X(dll, fn) if (!ascii_wicmp(en, L"" dll) && !vx_strcmp(name, #fn)) return (FARPROC)(void *)shim_##fn;
    VX_BY_NAME(X)
#undef X
    return NULL;
}

/* a function VistaExt adds to a DLL with only a few of them, where whoever asks by
 * name is to find it as well (VX_ASK, companions.h) */
static FARPROC asked(HMODULE h, LPCSTR name)
{
    const char *en = export_name(h, TRUE);
    HMODULE c;
    BYTE *p;
    unsigned m;
    for (m = 0; en && m < sizeof(g_map) / sizeof(g_map[0]); m++) {
        if (!(g_map[m].numbers & VX_ASK) || ascii_wicmp(en, g_map[m].orig)) continue;
        if (!(c = load_beside(g_map[m].comp)) || !(p = (BYTE *)(void *)GetProcAddress(c, name))) return NULL;
        /* its own code: a forwarder ends in Windows' DLL, which has been asked */
        return p >= (BYTE *)c && p < (BYTE *)c + ((IMAGE_NT_HEADERS *)((BYTE *)c + ((IMAGE_DOS_HEADER *)c)->e_lfanew))->OptionalHeader.SizeOfImage
               ? (FARPROC)(void *)p : NULL;
    }
    return NULL;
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
    if (!h) return p;
    if (!((ULONG_PTR)name >> 16)) {                        /* by number */
        if (p && dark_mode_number((ULONG_PTR)name) && told_ten() && is_uxtheme(h)) { SetLastError(ERROR_INVALID_ORDINAL); return NULL; }
        if (p && told_ten() && named_number(h, (ULONG_PTR)name)) { SetLastError(ERROR_INVALID_ORDINAL); return NULL; }
#ifdef VX_FEW_NUMBERS
        {   /* a newer Windows' number of a function VistaExt adds (delay-loaded: Chromium, xaudio2_9redist) */
            static const struct { const char *dll; DWORD n; const char *name; const WCHAR *comp; } few[] = VX_FEW_NUMBERS;
            const char *en;
            for (m = 0; m < sizeof(few) / sizeof(few[0]); m++)
                if (few[m].n == (ULONG_PTR)name && (en = export_name(h, TRUE)) && !vx_stricmp(en, few[m].dll) &&
                    (comp = load_beside(few[m].comp)) && (c = GetProcAddress(comp, few[m].name))) return c;
        }
#endif
        /* a number means the same in the companion, where it keeps numbers */
        if (p) {
            err = GetLastError();
            if (companion_of(h, TRUE, &comp, &lo, &hi, &m) && (g_map[m].numbers & VX_NUMBERS) &&
                (c = GetProcAddress(comp, name)) && (BYTE *)c >= lo && (BYTE *)c < hi) p = c;
            SetLastError(err);
        }
        return p;
    }
    err = GetLastError();
    /* On Vista, GetModuleHandle("kernelbase.dll") returns kernelvx.dll itself,
     * so GetProcAddress(kernelvx, "VirtualAlloc2") succeeds before companion_of.
     * Block hidden_probe symbols on our own companion DLLs too so V8/Chromium
     * never commits to Win10 virtual-memory placeholder splitting. */
    if (hidden_probe(name)) {
        const char *en = export_name(h, p != NULL || err == ERROR_PROC_NOT_FOUND);
        if (en && (!ascii_wicmp(en, L"kernelvx.dll") || !ascii_wicmp(en, L"mfpvx.dll") || !ascii_wicmp(en, L"vxapi.dll"))) {
            SetLastError(ERROR_PROC_NOT_FOUND);
            return NULL;
        }
    }
    /* "procedure not found" (127) means Windows read h's export table: a
     * loaded module, so no memory query is needed to trust it */
    if (!companion_of(h, p != NULL || err == ERROR_PROC_NOT_FOUND, &comp, &lo, &hi, &m)) {
        if (p && name[0] == 'C' && !vx_strcmp(name, "CryptQueryObject") && (c = asked(h, name))) p = c;     /* replaced for those who ask, too (Go programs) */
        if (!p && err == ERROR_PROC_NOT_FOUND) {
            if ((p = from_api_set(h, name)) || (p = dynamic_shim(h, name)) || (p = asked(h, name))) err = 0;
            else note_missing(h, name);
        }
        SetLastError(err);
        return p;
    }
    if (p && !implemented(m, name)) { SetLastError(err); return p; }   /* the usual case: nothing to change */
    if (!p && hidden_probe(name)) { SetLastError(err); return NULL; }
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
    if (!c) note_missing(h, name);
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
 * bcryptprimitives have names of their own in System32 (companions.h,
 * VX_NEWDLLS), and all its API sets are in vxapi.dll (src/vxapi/vxapi.c), so
 * that programs VistaExt does not run find exactly what Windows has. A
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
static UINT sys_dir_cached(WCHAR *out, DWORD cap)
{
    static WCHAR cached[MAX_PATH];
    static volatile LONG state;             /* 0 uninit, 1 writing, 2 ready */
    static DWORD cached_len;
    if (state != 2) {
        if (InterlockedCompareExchange(&state, 1, 0) == 0) {
            UINT n = GetSystemDirectoryW(cached, MAX_PATH);
            if (n && n < MAX_PATH) cached_len = n;
            InterlockedExchange(&state, 2);
        } else {
            while (state != 2) SwitchToThread();
        }
    }
    if (!cached_len || cached_len >= cap) return 0;
    vx_memcpy(out, cached, (cached_len + 1) * sizeof(WCHAR));
    return cached_len;
}

static BOOL private_dll(LPCWSTR name, WCHAR *out, BOOL allow_load)
{
    WCHAR sys[MAX_PATH];
    const WCHAR *base = name, *q;
    SIZE_T n, bl;
    unsigned i;
    UINT sl = sys_dir_cached(sys, MAX_PATH);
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
            /* (a process whose sandbox is closed can look at no file, but it may have it already) */
            vx_wcscatn(out, g_newdll[i].priv, MAX_PATH);
            if (in_sandbox() || !allow_load) {
                BOOL loaded = GetModuleHandleW(out) != NULL;
                if (loaded && in_sandbox()) return TRUE;
                if (!loaded && !allow_load) return FALSE;             /* (only what is loaded counts: the disk need not be asked) */
            }
            out[sl + 1] = 0;
            vx_wcscatn(out, g_newdll[i].orig, MAX_PATH);
            if (GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES) return FALSE;
            out[sl + 1] = 0;
            vx_wcscatn(out, g_newdll[i].priv, MAX_PATH);
            return GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES;
        }
    }
    if (bl > 4 && (ieq_w(base, L"api-", 4) || ieq_w(base, L"ext-", 4))) {
        char set[72];
        HMODULE h;
        for (n = 0; n < bl; n++) {
            WCHAR c = base[n];
            if (c >= 128) return FALSE;
            set[n] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
        }
        set[n] = 0;
        vx_wcscatn(out, L"vxapi.dll", MAX_PATH);
        h = GetModuleHandleW(out);
        if (!h && allow_load) h = LoadLibraryExW(out, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        return h && GetProcAddress(h, set);
    }
    return FALSE;
}

#ifdef VX_RTDLLS
/* Microsoft's newest runtime, as VistaExt's copies (vxctl runtimes): a
 * program VistaExt runs that asks for msvcp140.dll by name gets the copy its
 * imports already use, not the older one in System32 - unless its own folder
 * has the DLL. state: 0 not yet looked at, 1 the copy is used, 2 it is not. */
static struct { const WCHAR *orig, *priv; volatile LONG state; } g_rtdll[] = {
#define VX_RTDLL(dll, priv, x64only) { VX_W(#dll) L".dll", VX_W(#priv) L".dll", 0 },
    VX_RTDLLS
#undef VX_RTDLL
};

static BOOL rt_copy(LPCWSTR name, WCHAR *out)
{
    WCHAR sys[MAX_PATH];
    const WCHAR *base = name, *q;
    SIZE_T bl, n;
    unsigned i;
    UINT sl = sys_dir_cached(sys, MAX_PATH);
    if (!name || !sl || sl > MAX_PATH - 80) return FALSE;
    for (q = name; *q; q++) if (*q == '\\' || *q == '/' || *q == ':') base = q + 1;
    if (base != name) {                                   /* a path: only System32's */
        n = (SIZE_T)(base - name) - 1;
        if (n != sl || !ieq_w(name, sys, n)) return FALSE;
    }
    bl = vx_wcslen(base);
    if (bl > 4 && ieq_w(base + bl - 4, L".dll", 4)) bl -= 4;
    for (i = 0; i < sizeof(g_rtdll) / sizeof(g_rtdll[0]); i++) {
        SIZE_T ol = vx_wcslen(g_rtdll[i].orig) - 4;
        if (ol != bl || !ieq_w(base, g_rtdll[i].orig, bl)) continue;
        vx_wcscpyn(out, sys, MAX_PATH);
        vx_wcscatn(out, L"\\", MAX_PATH);
        vx_wcscatn(out, g_rtdll[i].priv, MAX_PATH);
        if (!g_rtdll[i].state) {
            WCHAR own[MAX_PATH];
            DWORD k = GetModuleFileNameW(NULL, own, MAX_PATH);
            LONG st = GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES ? 1 : 2;
            while (k && own[k - 1] != '\\') k--;
            if (st == 1 && k && k < MAX_PATH - 20) {
                own[k] = 0;
                vx_wcscatn(own, g_rtdll[i].orig, MAX_PATH);
                if (GetFileAttributesW(own) != INVALID_FILE_ATTRIBUTES) st = 2;     /* ships with the program */
            }
            g_rtdll[i].state = st;
        }
        return g_rtdll[i].state == 1;
    }
    return FALSE;
}
#else
static BOOL rt_copy(LPCWSTR name, WCHAR *out) { (void)name; (void)out; return FALSE; }
#endif

/* versvx asks: whose version is meant by <name> ("msvcp140.dll", or its path in System32)?
 * TRUE: that of VistaExt's copy, *out (MAX_PATH), which LoadLibrary gives this program. */
VX_EXPORT BOOL WINAPI vx_VxRuntimeCopy(LPCWSTR name, WCHAR *out) { return name && out && rt_copy(name, out); }

static HMODULE load_ex(LPCWSTR name, HANDLE file, DWORD flags);
typedef struct dll_dir { struct dll_dir *next; WCHAR path[1]; } dll_dir;
static dll_dir *g_dll_dirs;
static SRWLOCK g_dll_dirs_lock = SRWLOCK_INIT;

#if VX_OS == 600
/* A program whose manifest says nothing about it gets GDI+ 1.1 from Windows 7 on, but 1.0 from Vista, although Vista has 1.1
 * too (both in its store of side-by-side assemblies). 1.0 refuses what newer programs ask GdiplusStartup for (System.Drawing
 * of .NET 9: "Current version of GDI+ does not support this feature"; ShareX 21) and has no effects. So Windows is asked for
 * 1.1 in the way it wants to be asked, with a manifest (dll.rc). NULL: not GDI+, or the program has a copy of its own. */
static HMODULE gdiplus_11(LPCWSTR name, DWORD flags)
{
    static HANDLE volatile g_ctx;
    HANDLE ctx = g_ctx;
    HMODULE me = NULL, h;
    ULONG_PTR cookie;
    WCHAR own[MAX_PATH];
    SIZE_T n = vx_wcslen(name);
    DWORD k;
    if (!(n == 7 || (n == 11 && !vx_wcsicmp(name + 7, L".dll"))) || vx_wcsnicmp(name, L"gdiplus", 7)) return NULL;
    k = GetModuleFileNameW(NULL, own, MAX_PATH);
    while (k && own[k - 1] != '\\') k--;
    if (!k || k > MAX_PATH - 16) return NULL;
    vx_wcscpyn(own + k, L"gdiplus.dll", MAX_PATH - k);
    if (GetFileAttributesW(own) != INVALID_FILE_ATTRIBUTES) return NULL;
    if (!ctx) {
        ACTCTXW a;
        vx_memset(&a, 0, sizeof(a));
        a.cbSize = sizeof(a);
        a.dwFlags = ACTCTX_FLAG_RESOURCE_NAME_VALID | ACTCTX_FLAG_HMODULE_VALID;
        a.lpResourceName = MAKEINTRESOURCEW(1100);
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)(void *)&g_ctx, &me)) return NULL;
        a.hModule = me;
        ctx = CreateActCtxW(&a);
        if (ctx == INVALID_HANDLE_VALUE) VX_TRACE("GDI+ 1.1 is not there");
        if (InterlockedCompareExchangePointer((void *volatile *)&g_ctx, ctx, NULL)) {        /* another thread was first */
            if (ctx != INVALID_HANDLE_VALUE) ReleaseActCtx(ctx);
            ctx = g_ctx;
        }
    }
    if (ctx == INVALID_HANDLE_VALUE || !ActivateActCtx(ctx, &cookie)) return NULL;
    h = LoadLibraryExW(L"gdiplus.dll", NULL, flags & LOAD_IGNORE_CODE_AUTHZ_LEVEL);
    DeactivateActCtx(0, cookie);
    if (h) VX_TRACE("GDI+ 1.1");
    return h;
}
#endif

#if VX_OS < 602
/* .NET 9 stops itself (0xC0000409, no message) on Vista and 7 when a type's initializer throws an exception and it goes on through
 * the runtime: its new way of handling exceptions loses count of its frames there. Windows 7 without VistaExt does the same;
 * Windows 8, .NET 8 and 10 do not (tests/vm/dotnet). .NET 9 has the former way too, with a switch for it (Microsoft Learn,
 * "New managed exception handling", DOTNET_LegacyExceptionHandling); other versions do not know the switch. */
void dotnet_exceptions(void)
{
    if (!GetEnvironmentVariableW(L"DOTNET_LegacyExceptionHandling", NULL, 0) && GetLastError() == ERROR_ENVVAR_NOT_FOUND &&
        !GetEnvironmentVariableW(L"COMPlus_LegacyExceptionHandling", NULL, 0)) {
        VX_TRACE(".NET 9: the former handling of exceptions");
        SetEnvironmentVariableW(L"DOTNET_LegacyExceptionHandling", L"1");
    }
}

static BOOL is_coreclr(LPCWSTR name)
{
    SIZE_T n = vx_wcslen(name);
    return n >= 11 && !vx_wcsicmp(name + n - 11, L"coreclr.dll") && (n == 11 || name[n - 12] == '\\' || name[n - 12] == '/');
}
#endif

VX_EXPORT HMODULE WINAPI vx_LoadLibraryExW(LPCWSTR name, HANDLE file, DWORD flags)
{
    WCHAR alt[MAX_PATH];
    HMODULE h;
    DWORD e;
    if (name && !(flags & (LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE | 0x40 /* exclusive datafile */)) &&
        rt_copy(name, alt) &&
        (h = LoadLibraryExW(alt, file, (flags & ~(VX_SEARCH_MASK | VX_REQUIRE_SIGNED | 0x2000u)) | LOAD_WITH_ALTERED_SEARCH_PATH)))
        return h;
#if VX_OS < 602
    if (name && is_coreclr(name)) dotnet_exceptions();
#endif
#if VX_OS == 600
    if (name && !(flags & (LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE | 0x40 | DONT_RESOLVE_DLL_REFERENCES)) &&
        (h = gdiplus_11(name, flags)))
        return h;
#endif
    h = load_ex(name, file, flags);
    if (h || !name) return h;
    e = GetLastError();
    /* a process whose sandbox is closed can look at no file: Windows 7 then says "access denied" for a DLL
     * that is not there, too (32-bit on 64-bit; seen with tests/sbox). The API sets are in it since its start */
    if ((e == ERROR_MOD_NOT_FOUND || e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND || (e == ERROR_ACCESS_DENIED && in_sandbox())) &&
        private_dll(name, alt, TRUE) &&
        (GetModuleHandleExW(0, alt, &h) ||
         (h = LoadLibraryExW(alt, file, (flags & ~(VX_SEARCH_MASK | VX_REQUIRE_SIGNED | 0x2000u)) | LOAD_WITH_ALTERED_SEARCH_PATH))))
        return h;
    note_missing_dll(name);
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
    HMODULE h;
    DWORD e;
    if (name && rt_copy(name, alt) && (h = GetModuleHandleW(alt))) return h;
    h = GetModuleHandleW(name);
    if (h || !name) return h;
    e = GetLastError();
    /* Never call LoadLibrary from GetModuleHandle (unsafe under loader lock). */
    if (private_dll(name, alt, FALSE) && (h = GetModuleHandleW(alt))) return h;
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
    if (name && !(flags & GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS) && rt_copy(name, alt) && GetModuleHandleExW(flags, alt, h))
        return TRUE;
    if (GetModuleHandleExW(flags, name, h)) return TRUE;
    e = GetLastError();
    if (name && !(flags & GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS) && private_dll(name, alt, FALSE) &&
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
    {
        DWORD attr = GetFileAttributesW(path);
        if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) return NULL;
    }
    *tried = TRUE;
    return LoadLibraryExW(path, file, plain | LOAD_WITH_ALTERED_SEARCH_PATH);
}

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

/* LoadLibraryEx with the LOAD_LIBRARY_SEARCH_* flags (Windows 8, and 7/Vista
 * with KB2533623), where Windows has them not: a bare name is searched in
 * exactly the folders the flags name, in Microsoft's order ("If more than
 * one directory flag is specified": the program's folder, the folders added
 * with AddDllDirectory or SetDllDirectory, System32), never in the
 * standard search order (current folder, PATH) - falling back to it would
 * load a same-named DLL from there, the planting these flags exist to
 * prevent. A DLL already loaded (by that name) is returned, as Windows does
 * ("the loaded DLL, no matter which directory it is in"). */
static HMODULE load_ex(LPCWSTR name, HANDLE file, DWORD flags)
{
    static int native = -1;     /* Windows 7 with KB2533623, or later */
    DWORD search, plain;
    if (native < 0) native = vx_native(K32, "AddDllDirectory") != NULL;
    if (native) {
        HMODULE h = LoadLibraryExW(name, file, flags);
        /* (not without VX_REQUIRE_SIGNED: Windows 7 cannot check, and says so) */
        if (!h && (flags & 0x0000E000u) && GetLastError() == ERROR_INVALID_PARAMETER)
            h = LoadLibraryExW(name, file, flags & ~0x0000E000u);
        if (!h && (flags & VX_REQUIRE_SIGNED)) VX_TRACE("LoadLibraryEx: a DLL whose signature Windows shall check was not loaded");
        return h;
    }
    if (flags & VX_REQUIRE_SIGNED) {
        VX_TRACE("LoadLibraryEx: a DLL whose signature Windows shall check was not loaded");
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    search = flags & VX_SEARCH_MASK;
    plain = flags & ~VX_SEARCH_MASK;
    if (!search && g_default_dirs && !(flags & LOAD_WITH_ALTERED_SEARCH_PATH))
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
        return LoadLibraryExA(name, file, flags & ~VX_SEARCH_MASK);
    return vx_LoadLibraryExW(w, file, flags);
}

#if VX_OS == 600
/* Vista with KB3063858 (or KB2533623): user32 loads the visual style when the
 * program's first window is made, and that fails once the default folders are
 * set: every window then has the classic look (seen with VistaExt's own setup;
 * 7 and 8 do not have the fault). So the first window is made before. Not in a
 * sandboxed child: it has none to show, it asks when its rights are gone
 * already, and Chromium keeps GDI from starting in it (GdiDllInitialize does
 * nothing there: Chromium's process_mitigations_win32k_interception.cc). */
static void visual_style_first(void)
{
    static LONG done;
    HWND (WINAPI *create)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
    BOOL (WINAPI *destroy)(HWND);
    HMODULE u = GetModuleHandleW(L"user32.dll");
    HWND w;
    if (!u || InterlockedExchange(&done, 1)) return;          /* (no user32: no windows so far) */
    create = (void *)GetProcAddress(u, "CreateWindowExW");
    destroy = (void *)GetProcAddress(u, "DestroyWindow");
    if (create && destroy && (w = create(0, L"STATIC", NULL, WS_POPUP, 0, 0, 0, 0, NULL, NULL, NULL, NULL))) destroy(w);
}
#endif

VX_EXPORT BOOL WINAPI vx_SetDefaultDllDirectories(DWORD flags)
{
#if VX_OS == 600
    if (!in_sandbox() && vx_native(K32, "SetDefaultDllDirectories")) visual_style_first();
#endif
    VX_NATIVE_UPDATE(K32, SetDefaultDllDirectories, BOOL, (DWORD), (flags));
    /* Valid flags for SetDefaultDllDirectories are strictly 0x0200|0x0400|0x0800|0x1000. */
    if (!flags || (flags & ~(DWORD)(VX_SEARCH_APP_DIR | VX_SEARCH_USER_DIRS | VX_SEARCH_SYSTEM32 | VX_SEARCH_DEFAULT_DIRS))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    g_default_dirs = flags;
    /* Removing the current directory from the search path is the main
     * security point of this API; SetDllDirectory("") does that on Vista. */
    SetDllDirectoryW(L"");
    return TRUE;
}

/* AddDllDirectory: the folder is kept for load_ex, and put before PATH as well, for
 * the DLLs that one found there needs itself (Windows looks those up in its
 * standard order). The cookie is a record holding a copy of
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
    if (!dir || !((dir[0] && dir[1] == ':' && (dir[2] == '\\' || dir[2] == '/')) ||
                  (dir[0] == '\\' && dir[1] == '\\'))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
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

VX_EXPORT FARPROC WINAPI vx_GetProcAddressForCaller(HMODULE h, LPCSTR name, PVOID caller)
{
    VX_TRACE("GetProcAddressForCaller");
    (void)caller;
    return vx_GetProcAddress(h, name);
}

#if VX_OS < 602
typedef struct {
    BOOL ImportByName;
    union { LPCSTR Name; DWORD Ordinal; };
} VX_DELAYLOAD_PROC_DESCRIPTOR;

typedef struct {
    ULONG Size;
    const void *DelayloadDescriptor;
    PVOID *ThunkAddress;
    LPCSTR TargetDllName;
    VX_DELAYLOAD_PROC_DESCRIPTOR TargetApiDescriptor;
    PVOID TargetModuleBase;
    PVOID Unused;
    ULONG LastError;
} VX_DELAYLOAD_INFO;

VX_EXPORT PVOID WINAPI vx_ResolveDelayLoadedAPI(PVOID base, const void *desc, PVOID fail_dll, PVOID fail_sys, PVOID *thunk, DWORD flags)
{
    typedef PVOID (WINAPI *fn_t)(PVOID, const void *, PVOID, PVOID, PVOID *, DWORD);
    typedef PVOID (WINAPI *fail_dll_fn_t)(ULONG, VX_DELAYLOAD_INFO *);
    typedef PVOID (WINAPI *fail_sys_fn_t)(LPCSTR, LPCSTR);
    static fn_t volatile p_fn;
    static LONG volatile checked;
    VX_TRACE("ResolveDelayLoadedAPI");
    (void)flags;
    if (!checked) {
        HMODULE k = GetModuleHandleW(K32);
        if (k) p_fn = (fn_t)GetProcAddress(k, "ResolveDelayLoadedAPI");
        InterlockedExchange(&checked, 1);
    }
    if (p_fn) return p_fn(base, desc, fail_dll, fail_sys, thunk, flags);
    if (!base || !desc || !thunk) return NULL;
    {
        static SRWLOCK g_delay_lock = SRWLOCK_INIT;
        const DWORD *dd = desc;
        BOOL rva = (dd[0] & 1) != 0;
        const char *dll  = dd[1] ? (rva ? (const char *)((const BYTE *)base + dd[1]) : (const char *)(ULONG_PTR)dd[1]) : NULL;
        HMODULE *phmod   = dd[2] ? (rva ? (HMODULE *)((BYTE *)base + dd[2]) : (HMODULE *)(ULONG_PTR)dd[2]) : NULL;
        PVOID *iat_p     = dd[3] ? (rva ? (PVOID *)((BYTE *)base + dd[3]) : (PVOID *)(ULONG_PTR)dd[3]) : NULL;
        ULONG_PTR *int_p = dd[4] ? (rva ? (ULONG_PTR *)((BYTE *)base + dd[4]) : (ULONG_PTR *)(ULONG_PTR)dd[4]) : NULL;
        HMODULE hm = phmod ? *phmod : NULL;
        FARPROC fn = NULL;
        ULONG_PTR val;
        BOOL by_ord;
        LPCSTR sym;
        DWORD err = 0;
        if (!iat_p || !int_p || thunk < iat_p) return NULL;
        val = int_p[(SIZE_T)(thunk - iat_p)];
        by_ord = (val >> (sizeof(ULONG_PTR) * 8 - 1)) != 0;
        sym = by_ord ? (LPCSTR)(val & 0xFFFF)
                     : (LPCSTR)(rva ? ((const BYTE *)base + (DWORD)val + 2)
                                    : ((const BYTE *)(ULONG_PTR)val + 2));
        if (!hm && dll) {
            hm = vx_LoadLibraryA(dll);
            if (!hm) err = GetLastError();
            if (hm && phmod) {
                DWORD old;
                AcquireSRWLockExclusive(&g_delay_lock);
                if (VirtualProtect(phmod, sizeof(*phmod), PAGE_READWRITE, &old)) {
                    HMODULE prev = (HMODULE)InterlockedCompareExchangePointer((PVOID *)phmod, hm, NULL);
                    VirtualProtect(phmod, sizeof(*phmod), old, &old);
                    ReleaseSRWLockExclusive(&g_delay_lock);
                    if (prev) { FreeLibrary(hm); hm = prev; }
                } else {
                    ReleaseSRWLockExclusive(&g_delay_lock);
                }
            }
        }
        if (hm) {
            fn = vx_GetProcAddress(hm, sym);
            if (!fn) err = GetLastError();
        }
        /* Standard Win32 delay-load failure callbacks:
         *  - fail_dll(Reason = 3 dliFailLoadLib / 4 dliFailGetProc, &DELAYLOAD_INFO)
         *  - fail_sys(pszDllName, pszProcName) */
        if (!fn && fail_dll) {
            VX_DELAYLOAD_INFO info;
            vx_memset(&info, 0, sizeof(info));
            info.Size = sizeof(info);
            info.DelayloadDescriptor = desc;
            info.ThunkAddress = thunk;
            info.TargetDllName = dll;
            info.TargetApiDescriptor.ImportByName = !by_ord;
            if (by_ord) info.TargetApiDescriptor.Ordinal = (DWORD)(val & 0xFFFF);
            else info.TargetApiDescriptor.Name = sym;
            info.TargetModuleBase = hm;
            info.LastError = err ? err : (hm ? ERROR_PROC_NOT_FOUND : ERROR_MOD_NOT_FOUND);
            fn = (FARPROC)((fail_dll_fn_t)fail_dll)(hm ? 4u : 3u, &info);
        }
        if (!fn && fail_sys)
            fn = (FARPROC)((fail_sys_fn_t)fail_sys)(dll, sym);
        if (fn) {
            DWORD old;
            AcquireSRWLockExclusive(&g_delay_lock);
            if (VirtualProtect(thunk, sizeof(*thunk), PAGE_READWRITE, &old)) {
                InterlockedExchangePointer(thunk, (PVOID)(ULONG_PTR)fn);
                VirtualProtect(thunk, sizeof(*thunk), old, &old);
            }
            ReleaseSRWLockExclusive(&g_delay_lock);
            return (PVOID)(ULONG_PTR)fn;
        }
    }
    return NULL;
}

VX_EXPORT HRESULT WINAPI vx_ResolveDelayLoadsFromDll(PVOID base, LPCSTR target_dll, DWORD flags)
{
    typedef HRESULT (WINAPI *fn_t)(PVOID, LPCSTR, DWORD);
    static fn_t volatile p_fn;
    static LONG volatile checked;
    VX_TRACE("ResolveDelayLoadsFromDll");
    if (!checked) {
        HMODULE k = GetModuleHandleW(K32);
        if (k) p_fn = (fn_t)GetProcAddress(k, "ResolveDelayLoadsFromDll");
        InterlockedExchange(&checked, 1);
    }
    if (p_fn) return p_fn(base, target_dll, flags);
    if (!base) return E_INVALIDARG;
    {
        IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
        IMAGE_NT_HEADERS *nt;
        IMAGE_DATA_DIRECTORY dd;
        const DWORD *d;
        BOOL found = !target_dll, failed = FALSE;
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return E_INVALIDARG;
        nt = (IMAGE_NT_HEADERS *)((BYTE *)base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return E_INVALIDARG;
        dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT];
        if (!dd.VirtualAddress) return target_dll ? (HRESULT)0xC0000135L : S_OK;
        for (d = (const DWORD *)((BYTE *)base + dd.VirtualAddress); d[1]; d += 8) {
            BOOL rva = (d[0] & 1) != 0;
            const char *dll  = d[1] ? (rva ? (const char *)((const BYTE *)base + d[1]) : (const char *)(ULONG_PTR)d[1]) : NULL;
            PVOID *iat       = d[3] ? (rva ? (PVOID *)((BYTE *)base + d[3]) : (PVOID *)(ULONG_PTR)d[3]) : NULL;
            ULONG_PTR *int_p = d[4] ? (rva ? (ULONG_PTR *)((BYTE *)base + d[4]) : (ULONG_PTR *)(ULONG_PTR)d[4]) : NULL;
            if (!iat || !int_p) continue;
            if (target_dll && dll && vx_stricmp(dll, target_dll)) continue;
            found = TRUE;
            for (; *int_p; int_p++, iat++)
                if (!vx_ResolveDelayLoadedAPI(base, d, NULL, NULL, iat, flags)) failed = TRUE;
        }
        /* what Windows 8 answers: STATUS_DLL_NOT_FOUND, STATUS_DELAY_LOAD_FAILED */
        if (!found) return (HRESULT)0xC0000135L;
        if (failed) return (HRESULT)0xC0000412L;
    }
    return S_OK;
}
#endif
