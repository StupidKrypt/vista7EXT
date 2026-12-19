/* versvx.dll - version.dll companion. Some programs (Chromium since it
 * dropped Windows 7) read the "real" Windows version from the file version
 * of kernel32.dll rather than asking Windows, and refuse to run below
 * Windows 10. When the program has a Windows version setting, the file
 * versions of kernel32, kernelbase and ntdll are reported as that version.
 * Everything else is forwarded to version.dll (generated .def). */
#include "../common/vx.h"

static vx_layer g_layer;
static volatile LONG g_have;            /* 0: not yet, 1: g_layer is the program's setting */
static WCHAR g_exe[MAX_PATH];

/* The program's setting: kernelvx looked it up at start (VxEffectiveLayer);
 * only where kernelvx is not there is the registry read here. Once. */
static const vx_osver *told(void)
{
    if (!g_have) {
        HMODULE k = GetModuleHandleW(L"kernelvx.dll");
        const vx_layer *(WINAPI *get)(void) = k ? (const vx_layer *(WINAPI *)(void))(void *)GetProcAddress(k, "VxEffectiveLayer") : NULL;
        const vx_layer *l = get ? get() : NULL;
        vx_layer tmp;
        if (l) vx_copy_layer(&tmp, l);
        else if (!g_exe[0] || !vx_effective_layer(g_exe, &tmp)) vx_memset(&tmp, 0, sizeof(tmp));
        if (InterlockedCompareExchange(&g_have, 2, 0) == 0) {    /* one thread fills it */
            vx_copy_layer(&g_layer, &tmp);
            InterlockedExchange(&g_have, 1);
        }
    }
    while (g_have == 2) SwitchToThread();
    return g_layer.ver;
}

static BOOL is_core(const WCHAR *file)
{
    static const WCHAR *const k[] = {
        L"kernel32.dll", L"kernelbase.dll", L"ntdll.dll",
        L"kernel32",     L"kernelbase",     L"ntdll"
    };
    const WCHAR *b = file + vx_wcslen(file);
    unsigned i;
    while (b > file && b[-1] != '\\' && b[-1] != '/') b--;
    for (i = 0; i < 6; i++) if (!vx_wcsicmp(b, k[i])) return TRUE;
    return FALSE;
}

/* The texts "FileVersion" and "ProductVersion" too (what Explorer's Details
 * tab and VerQueryValue(L"\\StringFileInfo\\<language>\\FileVersion") give),
 * so that they say what the numbers say. The block is the file's resource as
 * it is: VS_VERSIONINFO -> StringFileInfo -> StringTable -> String, each
 * { WORD wLength, wValueLength, wType; WCHAR szKey[]; padding to 4 bytes;
 * value; padding; children } (Microsoft Learn: VS_VERSIONINFO,
 * StringFileInfo, StringTable, String); a text's wValueLength counts WCHARs.
 * The new text goes where the old one is, padded with zeros: Windows' own
 * are longer ("6.1.7601.24545 (win7sp1_ldr_escrow.200102-1707)"); where the
 * build lab does not fit only the numbers are written, and where they do not
 * fit either the text stays. GetFileVersionInfoA returns the same Unicode
 * block (VerQueryValueA converts when asked), so this covers both. Windows
 * 10's kernel32 says "10.0.19041.1 (WinBuild.160101.0800)" and "10.0.19041.1". */
static BOOL key_is(const BYTE *p, DWORD at, DWORD val, const WCHAR *name)
{
    const WCHAR *k = (const WCHAR *)(p + at + 6);
    DWORD room = (val - at - 6) / 2, i;
    for (i = 0; i < room && name[i] && k[i] == name[i]; i++) ;
    return i < room && !name[i] && !k[i];
}

/* level 0: VS_VERSIONINFO, 1: its children, 2: StringFileInfo's (StringTable), 3: String */
static void fake_texts(BYTE *p, DWORD len, int level, const vx_osver *v)
{
    DWORD at = 0;
    while (at + 6 <= len) {
        WORD wl = *(WORD *)(p + at), vl = *(WORD *)(p + at + 2), type = *(WORD *)(p + at + 4);
        DWORD k = at + 6, val, vbytes, end, kids;
        if (wl < 6 || wl > len - at) return;
        end = at + wl;
        while (k + 2 <= end && *(const WCHAR *)(p + k)) k += 2;
        if (k + 2 > end) return;
        val = (k + 2 + 3) & ~3u;
        vbytes = type == 1 ? vl * 2u : vl;
        if (val > end || vbytes > end - val) return;
        kids = (val + vbytes + 3) & ~3u;
        if (level == 3 && type == 1 && vl &&
            (key_is(p, at, val, L"FileVersion") || key_is(p, at, val, L"ProductVersion"))) {
            WCHAR t[64] = L"";
            DWORD n, i;
            vx_cat_num(t, 64, v->major); vx_wcscatn(t, L".", 64);
            vx_cat_num(t, 64, v->minor); vx_wcscatn(t, L".", 64);
            vx_cat_num(t, 64, v->build); vx_wcscatn(t, L".1", 64);
            if (key_is(p, at, val, L"FileVersion") && vx_wcslen(t) + 24 < vl) vx_wcscatn(t, L" (WinBuild.160101.0800)", 64);
            n = (DWORD)vx_wcslen(t);
            if (n < vl) {
                for (i = 0; i < vl; i++) ((WCHAR *)(p + val))[i] = i < n ? t[i] : 0;
                *(WORD *)(p + at + 2) = (WORD)(n + 1); /* update wValueLength so VerQueryValue doesn't return trailing NULs */
            }
        } else if (kids < end && (level == 0 || level == 2 || (level == 1 && key_is(p, at, val, L"StringFileInfo"))))
            fake_texts(p + kids, end - kids, level + 1, v);
        if (level == 0) return;                      /* one VS_VERSIONINFO */
        at = (end + 3) & ~3u;
    }
}

/* rewrite VS_FIXEDFILEINFO (found by its signature) in a version block */
static void fake(const WCHAR *file, void *data, DWORD len)
{
    const vx_osver *v;
    BYTE *p = data;
    DWORD i;
    if (!data || !file || !is_core(file) || !(v = told())) return;
    VX_TRACE("version of a core DLL reported as the chosen Windows");
    for (i = 0; i + sizeof(VS_FIXEDFILEINFO) <= len; i += 4) {
        VS_FIXEDFILEINFO *f = (VS_FIXEDFILEINFO *)(p + i);
        if (f->dwSignature != 0xFEEF04BD) continue;
        f->dwFileVersionMS = f->dwProductVersionMS = (v->major << 16) | v->minor;
        f->dwFileVersionLS = f->dwProductVersionLS = (v->build << 16) | 1;
        break;
    }
    if (len >= 6) fake_texts(p, *(WORD *)p < len ? *(WORD *)p : len, 0, v);
}

VX_EXPORT BOOL WINAPI vx_GetFileVersionInfoW(LPCWSTR file, DWORD h, DWORD len, LPVOID data)
{
    if (!GetFileVersionInfoW(file, h, len, data)) return FALSE;
    fake(file, data, len);
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_GetFileVersionInfoExW(DWORD flags, LPCWSTR file, DWORD h, DWORD len, LPVOID data)
{
    if (!GetFileVersionInfoExW(flags, file, h, len, data)) {
        if ((flags & 0x04 /* FILE_VER_GET_PREFETCHED */) && GetLastError() == ERROR_INVALID_PARAMETER &&
            GetFileVersionInfoExW(flags & ~0x04u, file, h, len, data)) {
            fake(file, data, len);
            return TRUE;
        }
        return FALSE;
    }
    fake(file, data, len);
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_GetFileVersionInfoA(LPCSTR file, DWORD h, DWORD len, LPVOID data)
{
    WCHAR w[MAX_PATH];
    if (!GetFileVersionInfoA(file, h, len, data)) return FALSE;
    if (file && MultiByteToWideChar(CP_ACP, 0, file, -1, w, MAX_PATH)) fake(w, data, len);
    return TRUE;
}

/* GetFileVersionInfoExA is Windows 8+; on Vista/7 delegate to ANSI GetFileVersionInfoA
 * so VerQueryValueA receives the ANSI translation buffer it requires. */
VX_EXPORT BOOL WINAPI vx_GetFileVersionInfoExA(DWORD flags, LPCSTR file, DWORD h, DWORD len, LPVOID data)
{
    WCHAR w[MAX_PATH];
#if VX_OS >= 602
    static BOOL (WINAPI *volatile p_exA)(DWORD, LPCSTR, DWORD, DWORD, LPVOID);
    static volatile LONG done;
    if (!done) {
        p_exA = (BOOL (WINAPI *)(DWORD, LPCSTR, DWORD, DWORD, LPVOID))(void *)vx_native(L"version.dll", "GetFileVersionInfoExA");
        InterlockedExchange(&done, 1);
    }
    if (p_exA) {
        if (!p_exA(flags, file, h, len, data)) {
            if ((flags & 0x04u) && GetLastError() == ERROR_INVALID_PARAMETER && p_exA(flags & ~0x04u, file, h, len, data)) {
                if (file && MultiByteToWideChar(CP_ACP, 0, file, -1, w, MAX_PATH)) fake(w, data, len);
                return TRUE;
            }
            return FALSE;
        }
        if (file && MultiByteToWideChar(CP_ACP, 0, file, -1, w, MAX_PATH)) fake(w, data, len);
        return TRUE;
    }
#endif
    (void)flags;
    if (!GetFileVersionInfoA(file, h, len, data)) return FALSE;
    if (file && MultiByteToWideChar(CP_ACP, 0, file, -1, w, MAX_PATH)) fake(w, data, len);
    return TRUE;
}

VX_EXPORT DWORD WINAPI vx_GetFileVersionInfoSizeExW(DWORD flags, LPCWSTR file, LPDWORD h)
{
    DWORD r = GetFileVersionInfoSizeExW(flags, file, h);
    if (!r && (flags & 0x04 /* FILE_VER_GET_PREFETCHED */) && GetLastError() == ERROR_INVALID_PARAMETER)
        r = GetFileVersionInfoSizeExW(flags & ~0x04u, file, h);
    return r;
}

VX_EXPORT DWORD WINAPI vx_GetFileVersionInfoSizeExA(DWORD flags, LPCSTR file, LPDWORD h)
{
#if VX_OS >= 602
    static DWORD (WINAPI *volatile p_szA)(DWORD, LPCSTR, LPDWORD);
    static volatile LONG done;
    if (!done) {
        p_szA = (DWORD (WINAPI *)(DWORD, LPCSTR, LPDWORD))(void *)vx_native(L"version.dll", "GetFileVersionInfoSizeExA");
        InterlockedExchange(&done, 1);
    }
    if (p_szA) {
        DWORD r = p_szA(flags, file, h);
        if (!r && (flags & 0x04u) && GetLastError() == ERROR_INVALID_PARAMETER)
            r = p_szA(flags & ~0x04u, file, h);
        return r;
    }
#endif
    (void)flags;
    return GetFileVersionInfoSizeA(file, h);
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        WCHAR exe[MAX_PATH];
        DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
        DisableThreadLibraryCalls(inst);
        vx_trace_init();
        vx_pin((void *)DllMainCRTStartup);
        if (n && n < MAX_PATH) {
            vx_real_path(exe, exe);
            vx_wcscpyn(g_exe, exe, MAX_PATH);      /* the setting itself on first use (told) */
        }
    }
    return TRUE;
}
