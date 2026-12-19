/* ieversion.c - the real version for Internet Explorer's DLLs.
 *
 * The told version is in the PEB, so Windows' own DLLs are told it too. That is
 * harmless for DLLs made for this one Windows. Internet Explorer 10 and 11 are
 * the same files on Windows 7 and 8, and take other ways on each: told Windows
 * 10 on Windows 7, WinINet cannot open a connection at all (Spotify's setup,
 * error codes 50 and 52), and every program that downloads with it has that.
 * So what these DLLs ask for the version is answered with this Windows' own. */
#include "vxload_int.h"

typedef BOOL (WINAPI *gva_fn)(OSVERSIONINFOA *);
typedef BOOL (WINAPI *gvw_fn)(OSVERSIONINFOW *);
typedef NTSTATUS (NTAPI *rgv_fn)(OSVERSIONINFOW *);
typedef DWORD (WINAPI *gv_fn)(void);
typedef BOOL (WINAPI *vvi_a_fn)(OSVERSIONINFOEXA *, DWORD, DWORDLONG);
typedef BOOL (WINAPI *vvi_w_fn)(OSVERSIONINFOEXW *, DWORD, DWORDLONG);
static void *g_real_gva, *g_real_gvw, *g_real_rgv, *g_real_gv, *g_real_vvia, *g_real_vviw;

static void real_fields(OSVERSIONINFOW *v, BOOL wide)
{
    static const char sp[] = "Service Pack ";
    ULONG maj, min, bld, i = 0, n = wide ? sizeof(OSVERSIONINFOEXW) : sizeof(OSVERSIONINFOEXA);
    if (!version_told(&maj, &min, &bld)) return;
    v->dwMajorVersion = VX_KUSER_NT_MAJOR;
    v->dwMinorVersion = VX_KUSER_NT_MINOR;
    v->dwBuildNumber = g_real_build;
    if (g_real_csd >> 8)
        for (; i < sizeof(sp); i++) {
            char c = i < sizeof(sp) - 1 ? sp[i] : (char)('0' + (g_real_csd >> 8) % 10);
            if (wide) v->szCSDVersion[i] = c; else ((OSVERSIONINFOA *)v)->szCSDVersion[i] = c;
        }
    if (wide) v->szCSDVersion[i] = 0; else ((OSVERSIONINFOA *)v)->szCSDVersion[i] = 0;
    if (v->dwOSVersionInfoSize < n) return;
    if (wide) ((OSVERSIONINFOEXW *)v)->wServicePackMajor = g_real_csd >> 8;
    else ((OSVERSIONINFOEXA *)v)->wServicePackMajor = g_real_csd >> 8;
}

static BOOL WINAPI ie_gva(OSVERSIONINFOA *v)
{
    if (!((gva_fn)g_real_gva)(v)) return FALSE;
    real_fields((OSVERSIONINFOW *)v, FALSE);
    return TRUE;
}

static BOOL WINAPI ie_gvw(OSVERSIONINFOW *v)
{
    if (!((gvw_fn)g_real_gvw)(v)) return FALSE;
    real_fields(v, TRUE);
    return TRUE;
}

static NTSTATUS NTAPI ie_rgv(OSVERSIONINFOW *v)
{
    NTSTATUS st = ((rgv_fn)g_real_rgv)(v);
    if (st >= 0) real_fields(v, TRUE);
    return st;
}

static DWORD WINAPI ie_gv(void)
{
    ULONG a, b, c;
    return version_told(&a, &b, &c) ? g_real_build << 16 | VX_KUSER_NT_MINOR << 8 | VX_KUSER_NT_MAJOR : ((gv_fn)g_real_gv)();
}

static BOOL ie_cond_ok(ULONG op, DWORD a, DWORD b)
{
    switch (op & 7) {
    case 1: return a == b; /* VER_EQUAL */
    case 2: return a >  b; /* VER_GREATER */
    case 3: return a >= b; /* VER_GREATER_EQUAL */
    case 4: return a <  b; /* VER_LESS */
    case 5: return a <= b; /* VER_LESS_EQUAL */
    default: return FALSE;
    }
}

static BOOL WINAPI ie_vviw(OSVERSIONINFOEXW *v, DWORD mask, DWORDLONG cond)
{
    ULONG a, b, c;
    if (version_told(&a, &b, &c) && v) {
        BOOL ok = TRUE;
        if (mask & (VER_MAJORVERSION | VER_MINORVERSION | VER_SERVICEPACKMAJOR | VER_SERVICEPACKMINOR)) {
            ULONG op = (mask & VER_MAJORVERSION) ? (ULONG)((cond >> 3) & 7)
                     : (mask & VER_MINORVERSION) ? (ULONG)(cond & 7)
                     : (mask & VER_SERVICEPACKMAJOR) ? (ULONG)((cond >> 15) & 7)
                     : (ULONG)((cond >> 12) & 7);
            if (op >= 2 && op <= 5) {
                DWORD fields[4][2] = {
                    { (mask & VER_MAJORVERSION) ? VX_KUSER_NT_MAJOR : 0, (mask & VER_MAJORVERSION) ? v->dwMajorVersion : 0 },
                    { (mask & VER_MINORVERSION) ? VX_KUSER_NT_MINOR : 0, (mask & VER_MINORVERSION) ? v->dwMinorVersion : 0 },
                    { (mask & VER_SERVICEPACKMAJOR) ? (g_real_csd >> 8) : 0, (mask & VER_SERVICEPACKMAJOR) ? v->wServicePackMajor : 0 },
                    { 0, (mask & VER_SERVICEPACKMINOR) ? v->wServicePackMinor : 0 }
                };
                int cmp = 0, i;
                for (i = 0; i < 4; i++) {
                    if (fields[i][0] != fields[i][1]) { cmp = fields[i][0] < fields[i][1] ? -1 : 1; break; }
                }
                if (op == 2) ok = cmp > 0;
                else if (op == 3) ok = cmp >= 0;
                else if (op == 4) ok = cmp < 0;
                else ok = cmp <= 0;
            } else {
                if ((mask & VER_MAJORVERSION) && !ie_cond_ok((ULONG)(cond >> 3), VX_KUSER_NT_MAJOR, v->dwMajorVersion)) ok = FALSE;
                if (ok && (mask & VER_MINORVERSION) && !ie_cond_ok((ULONG)cond, VX_KUSER_NT_MINOR, v->dwMinorVersion)) ok = FALSE;
                if (ok && (mask & VER_SERVICEPACKMAJOR) && !ie_cond_ok((ULONG)(cond >> 15), g_real_csd >> 8, v->wServicePackMajor)) ok = FALSE;
                if (ok && (mask & VER_SERVICEPACKMINOR) && !ie_cond_ok((ULONG)(cond >> 12), 0, v->wServicePackMinor)) ok = FALSE;
            }
        }
        if (ok && (mask & VER_BUILDNUMBER) && !ie_cond_ok((ULONG)(cond >> 6), g_real_build, v->dwBuildNumber)) ok = FALSE;
        if (ok && (mask & (VER_PLATFORMID | VER_SUITENAME | VER_PRODUCT_TYPE))) {
            DWORD rest = mask & ~(VER_MAJORVERSION | VER_MINORVERSION | VER_BUILDNUMBER | VER_SERVICEPACKMAJOR | VER_SERVICEPACKMINOR);
            if (g_real_vviw) {
                if (!((vvi_w_fn)g_real_vviw)(v, rest, cond)) return FALSE;
            } else if (g_real_vvia) {
                OSVERSIONINFOEXA a;
                DWORD i;
                for (i = 0; i < sizeof(a); i++) ((BYTE *)&a)[i] = 0;
                a.dwOSVersionInfoSize = sizeof(a);
                a.dwPlatformId = v->dwPlatformId;
                a.wSuiteMask = v->wSuiteMask;
                a.wProductType = v->wProductType;
                if (!((vvi_a_fn)g_real_vvia)(&a, rest, cond)) return FALSE;
            }
        }
        if (!ok) { NtCurrentTeb()->LastErrorValue = ERROR_OLD_WIN_VERSION; return FALSE; }
        return TRUE;
    }
    return g_real_vviw ? ((vvi_w_fn)g_real_vviw)(v, mask, cond) : FALSE;
}

static BOOL WINAPI ie_vvia(OSVERSIONINFOEXA *v, DWORD mask, DWORDLONG cond)
{
    ULONG a, b, c;
    if (version_told(&a, &b, &c) && v) {
        OSVERSIONINFOEXW w;
        DWORD i;
        for (i = 0; i < sizeof(w); i++) ((BYTE *)&w)[i] = 0;
        w.dwOSVersionInfoSize = sizeof(w);
        w.dwMajorVersion = v->dwMajorVersion;
        w.dwMinorVersion = v->dwMinorVersion;
        w.dwBuildNumber = v->dwBuildNumber;
        w.dwPlatformId = v->dwPlatformId;
        w.wServicePackMajor = v->wServicePackMajor;
        w.wServicePackMinor = v->wServicePackMinor;
        w.wSuiteMask = v->wSuiteMask;
        w.wProductType = v->wProductType;
        return ie_vviw(&w, mask, cond);
    }
    return ((vvi_a_fn)g_real_vvia)(v, mask, cond);
}

void real_version_for(BYTE *base, const UNICODE_STRING *full)
{
    static const WCHAR *const dlls[] = { L"wininet.dll", L"iertutil.dll", L"urlmon.dll", L"ieframe.dll", L"mshtml.dll", L"jscript9.dll", L"winhttp.dll", L"webio.dll" };
    static const struct { const char *name; void *hook; void **real; } f[] = {
        { "GetVersionExA", (void *)ie_gva, &g_real_gva }, { "GetVersionExW", (void *)ie_gvw, &g_real_gvw },
        { "RtlGetVersion", (void *)ie_rgv, &g_real_rgv }, { "GetVersion", (void *)ie_gv, &g_real_gv },
        { "VerifyVersionInfoA", (void *)ie_vvia, &g_real_vvia }, { "VerifyVersionInfoW", (void *)ie_vviw, &g_real_vviw },
    };
    IMAGE_IMPORT_DESCRIPTOR *id;
    IMAGE_DATA_DIRECTORY *dir;
    unsigned d = 0, k;
    while (d < sizeof(dlls) / sizeof(dlls[0]) && !is_file(full, dlls[d])) d++;
    if (d == sizeof(dlls) / sizeof(dlls[0]) || !in_windows(full) || !(dir = directories(base)) ||
        !dir[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress) return;
    for (id = (void *)(base + dir[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress); id->Name; id++) {
        IMAGE_THUNK_DATA *names = (void *)(base + id->OriginalFirstThunk);
        void **iat = (void **)(base + id->FirstThunk);
        if (!id->OriginalFirstThunk) continue;
        for (; names->u1.AddressOfData; names++, iat++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal) || *iat == (void *)names->u1.AddressOfData) continue;   /* (not resolved yet) */
            for (k = 0; k < sizeof(f) / sizeof(f[0]); k++) {
                if (*iat == f[k].hook || !seq((const char *)((IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData))->Name, f[k].name)) continue;
                if (!*f[k].real) *f[k].real = *iat;
                poke(iat, &f[k].hook, sizeof(void *));
                trace_w("told this Windows' own version:", dlls[d], wlen(dlls[d]));
            }
        }
    }
}
