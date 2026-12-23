/* Wine's user32 only has a stub of GetProcessUIContextInformation, which ends the program; Windows
 * 8's dxgi and d3d11 ask it whether the program is a Store app (a UINT of flags; 0 = an ordinary
 * program). The stub gets the answer of an ordinary program. */
static void nat_fix(void)
{
#ifdef _WIN64
    static const BYTE code[] = { 0xC7, 0x02, 0, 0, 0, 0, 0xB8, 1, 0, 0, 0, 0xC3 };                  /* *info = 0; return TRUE */
#else
    static const BYTE code[] = { 0x8B, 0x44, 0x24, 8, 0xC7, 0x00, 0, 0, 0, 0, 0xB8, 1, 0, 0, 0, 0xC2, 8, 0 };
#endif
#ifdef _WIN64
    static const BYTE nokmt[] = { 0xB8, 0xBB, 0, 0, 0xC0, 0xC3 };       /* return STATUS_NOT_SUPPORTED */
#else
    static const BYTE nokmt[] = { 0xB8, 0xBB, 0, 0, 0xC0, 0xC2, 4, 0 }; /* (one argument: the kernel calls of the graphics card) */
#endif
    BYTE *f = (BYTE *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetProcessUIContextInformation"), *g;
    DWORD old; UINT i, o;
    /* (gdi32's functions with only a number, 1000 to 1015, are kernel calls that Wine has as stubs) */
    for (o = 1000; o < 1016; o++)
        if ((g = (BYTE *)GetProcAddress(GetModuleHandleW(L"gdi32.dll"), (LPCSTR)(ULONG_PTR)o)) && VirtualProtect(g, sizeof(nokmt), PAGE_EXECUTE_READWRITE, &old))
            for (i = 0; i < sizeof(nokmt); i++) g[i] = nokmt[i];
    {   /* (more stubs that end the program: notifications between processes, DWM's private door) */
        static const struct { const WCHAR *dll; const char *name; } more[] = {
            { L"ntdll.dll", "RtlQueryWnfStateData" }, { L"ntdll.dll", "RtlSubscribeWnfStateChangeNotification" }, { L"ntdll.dll", "RtlUnsubscribeWnfStateChangeNotification" },
            { L"ntdll.dll", "RtlPublishWnfStateData" }, { L"ntdll.dll", "RtlUnsubscribeWnfNotificationWaitForCompletion" },
            { L"dwmapi.dll", "DwmpAllocateSecurityDescriptor" }, { L"dwmapi.dll", "DwmpFreeSecurityDescriptor" } };
        LoadLibraryW(L"dwmapi.dll");
        for (o = 0; o < sizeof(more) / sizeof(more[0]); o++)
            if ((g = (BYTE *)GetProcAddress(GetModuleHandleW(more[o].dll), more[o].name)) && VirtualProtect(g, sizeof(nokmt), PAGE_EXECUTE_READWRITE, &old))
                for (i = 0; i < sizeof(nokmt); i++) g[i] = nokmt[i];
    }
    if (f && VirtualProtect(f, sizeof(code), PAGE_EXECUTE_READWRITE, &old)) for (i = 0; i < sizeof(code); i++) f[i] = code[i];
}
/* Windows 8's dxgi looks up about fifty D3DKMT functions in gdi32 and gives up when one is
 * missing; Wine has a part of them. The others answer STATUS_NOT_SUPPORTED. */
static LONG nat_missing;
static LONG WINAPI nat_nokmt(void *p) { return (LONG)0xC00000BB; }
/* Wine knows the GUIDs and the memory; what else Windows 8 asks: a WDDM 1.2 adapter, zeroes for the rest */
typedef struct { UINT adapter; UINT type; void *data; UINT size; } nat_qai;
static LONG (WINAPI *nat_real_qai)(nat_qai *);
static UINT nat_types;                                              /* (types answered here, for the log) */
static LONG WINAPI nat_query(nat_qai *q)
{
    LONG st = nat_real_qai(q); UINT i;
    if (st >= 0) return st;
    nat_types |= 1u << (q->type & 31);
    for (i = 0; i < q->size; i++) ((BYTE *)q->data)[i] = 0;
    if (q->type == 13 && q->size >= 4) *(UINT *)q->data = 1200;     /* KMTQAITYPE_DRIVERVERSION: KMT_DRIVERVERSION_WDDM_1_2 */
    if (q->type == 1 && q->size >= 4 + 260 * 2) {                    /* KMTQAITYPE_UMDRIVERNAME */
        static const WCHAR n[] = L"d3d10warp.dll"; WCHAR *t = (WCHAR *)((BYTE *)q->data + 4);
        for (i = 0; i < sizeof(n) / 2; i++) t[i] = n[i];
    }
    return 0;
}
static BOOL nat_eq(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static FARPROC WINAPI nat_getproc(HMODULE m, LPCSTR n)
{
    FARPROC f;
    if ((ULONG_PTR)n <= 0xFFFF && m == GetModuleHandleW(L"gdi32.dll")) { nat_missing++; return (FARPROC)nat_nokmt; }          /* (private functions of gdi32) */
    f = GetProcAddress(m, n);
    if (f && (ULONG_PTR)n > 0xFFFF && nat_eq(n, "D3DKMTQueryAdapterInfo")) { nat_real_qai = (void *)f; return (FARPROC)nat_query; }
    if (!f && (ULONG_PTR)n > 0xFFFF && n[0] == 'D' && n[1] == '3' && n[2] == 'D' && n[3] == 'K') { nat_missing++; return (FARPROC)nat_nokmt; }
    return f;
}
static int nat_iat(HMODULE m, const char *name, void *to)
{
    BYTE *b = (BYTE *)m; int n = 0; DWORD old;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(b + nt->OptionalHeader.DataDirectory[1].VirtualAddress);
    if (!nt->OptionalHeader.DataDirectory[1].VirtualAddress) return 0;
    for (; d->Name; d++) {
        IMAGE_THUNK_DATA *nm = (IMAGE_THUNK_DATA *)(b + d->OriginalFirstThunk), *at = (IMAGE_THUNK_DATA *)(b + d->FirstThunk);
        for (; nm->u1.AddressOfData; nm++, at++) {
            if (IMAGE_SNAP_BY_ORDINAL(nm->u1.Ordinal) || !nat_eq((char *)((IMAGE_IMPORT_BY_NAME *)(b + nm->u1.AddressOfData))->Name, name)) continue;
            VirtualProtect(at, sizeof(*at), PAGE_EXECUTE_READWRITE, &old); at->u1.Function = (ULONG_PTR)to; VirtualProtect(at, sizeof(*at), old, &old); n++;
        }
    }
    return n;
}
/* Windows' own private packets (negative types): taken, nothing filled in */
typedef struct { INT type; UINT size; LUID adapter; UINT id; } nat_dchdr;
static LONG WINAPI nat_dcinfo(nat_dchdr *h)
{
    static LONG (WINAPI *real)(nat_dchdr *);
    if (h->type < 0) { h->type = h->type; return 0; }
    if (!real) real = (void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "DisplayConfigGetDeviceInfo");
    return real(h);
}
static void nat_all(HMODULE dxgi, HMODULE d11)
{
    HMODULE m[3] = { dxgi, d11, LoadLibraryW(L"d3d10warp.dll") }; int i;
    nat_fix();
    for (i = 0; i < 3; i++) if (m[i]) { nat_iat(m[i], "GetProcAddress", (void *)nat_getproc); nat_iat(m[i], "DisplayConfigGetDeviceInfo", (void *)nat_dcinfo); }
}
