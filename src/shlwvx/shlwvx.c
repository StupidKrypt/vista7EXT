/* shlwvx.dll - shlwapi.dll companion for Windows Vista and 7.
 *
 * Adds Win7 (SHCreateThreadWithHandle) and Win8 (PathFileExistsAndAttributesW,
 * GUIDFromStringW, SHRegGetBoolValueFromHKCUHKLM, SHRegGetValueFromHKCUHKLM,
 * SHUnicodeToAnsiCP) exports while forwarding everything else directly to
 * Windows' real shlwapi.dll. Not built for Windows 8 (already native there). */
#include "../common/vx.h"
#include <objbase.h>

#if VX_OS < 602

VX_EXPORT BOOL WINAPI vx_PathFileExistsAndAttributesW(LPCWSTR path, DWORD *attrs)
{
    DWORD a;
    VX_TRACE("PathFileExistsAndAttributesW");
    if (attrs) *attrs = INVALID_FILE_ATTRIBUTES;
    if (!path || !*path) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    a = GetFileAttributesW(path);
    if (attrs) *attrs = a;
    return a != INVALID_FILE_ATTRIBUTES;
}

static int hex_val(WCHAR c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static BOOL parse_hex(const WCHAR *s, int digits, DWORD *out)
{
    DWORD v = 0;
    int i, d;
    for (i = 0; i < digits; i++) {
        d = hex_val(s[i]);
        if (d < 0) return FALSE;
        v = (v << 4) | (DWORD)d;
    }
    *out = v;
    return TRUE;
}

/* Format: "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}" (38 chars). */
VX_EXPORT BOOL WINAPI vx_GUIDFromStringW(LPCWSTR s, LPGUID out)
{
    DWORD d1, d2, d3, b;
    int i;
    VX_TRACE("GUIDFromStringW");
    if (!s || !out) return FALSE;
    if (vx_wcslen(s) != 38 || s[0] != '{' || s[9] != '-' || s[14] != '-' ||
        s[19] != '-' || s[24] != '-' || s[37] != '}') return FALSE;
    if (!parse_hex(s + 1, 8, &d1) || !parse_hex(s + 10, 4, &d2) || !parse_hex(s + 15, 4, &d3))
        return FALSE;
    out->Data1 = d1;
    out->Data2 = (WORD)d2;
    out->Data3 = (WORD)d3;
    for (i = 0; i < 2; i++) {
        if (!parse_hex(s + 20 + i * 2, 2, &b)) return FALSE;
        out->Data4[i] = (BYTE)b;
    }
    for (i = 0; i < 6; i++) {
        if (!parse_hex(s + 25 + i * 2, 2, &b)) return FALSE;
        out->Data4[2 + i] = (BYTE)b;
    }
    return TRUE;
}

VX_EXPORT LSTATUS WINAPI vx_SHRegGetValueFromHKCUHKLM(PCWSTR subkey, PCWSTR value, int srrf,
                                                      DWORD *type, void *data, DWORD *pcb)
{
    typedef LSTATUS (WINAPI *shrgv_fn)(HKEY, LPCWSTR, LPCWSTR, int, DWORD *, void *, DWORD *);
    static shrgv_fn volatile p_shrgv;
    static volatile LONG init;
    LSTATUS r;
    VX_TRACE("SHRegGetValueFromHKCUHKLM");
    if (!subkey) return ERROR_INVALID_PARAMETER;
    if (!init) {
        p_shrgv = (shrgv_fn)(void *)vx_native(L"shlwapi.dll", "SHRegGetValueW");
        InterlockedExchange(&init, 1);
    }
    if (p_shrgv) {
        r = p_shrgv(HKEY_CURRENT_USER, subkey, value, srrf, type, data, pcb);
        if (r == ERROR_FILE_NOT_FOUND || r == ERROR_PATH_NOT_FOUND)
            r = p_shrgv(HKEY_LOCAL_MACHINE, subkey, value, srrf, type, data, pcb);
        return r;
    }
    {
        /* Fallback if SHRegGetValueW couldn't be resolved: mask SRRF_* bits to
         * RRF_* bits accepted by Vista/7 RegGetValueW. */
        DWORD flags = (DWORD)srrf & (0x0000FFFFu | RRF_NOEXPAND | RRF_ZEROONFAILURE);
        if (!(flags & 0x0000FFFFu)) flags |= RRF_RT_ANY;
        r = RegGetValueW(HKEY_CURRENT_USER, subkey, value, flags, type, data, pcb);
        if (r == ERROR_FILE_NOT_FOUND || r == ERROR_PATH_NOT_FOUND)
            r = RegGetValueW(HKEY_LOCAL_MACHINE, subkey, value, flags, type, data, pcb);
        return r;
    }
}

VX_EXPORT BOOL WINAPI vx_SHRegGetBoolValueFromHKCUHKLM(PCWSTR subkey, PCWSTR value, BOOL def)
{
    DWORD v = 0, cb = sizeof(v), type = 0;
    WCHAR s[16];
    VX_TRACE("SHRegGetBoolValueFromHKCUHKLM");
    if (!vx_SHRegGetValueFromHKCUHKLM(subkey, value, RRF_RT_REG_DWORD, &type, &v, &cb))
        return v != 0;
    cb = sizeof(s);
    if (!vx_SHRegGetValueFromHKCUHKLM(subkey, value, RRF_RT_REG_SZ, &type, s, &cb)) {
        if (!vx_wcsicmp(s, L"yes") || !vx_wcsicmp(s, L"true") || !vx_wcsicmp(s, L"1")) return TRUE;
        if (!vx_wcsicmp(s, L"no") || !vx_wcsicmp(s, L"false") || !vx_wcsicmp(s, L"0")) return FALSE;
    }
    return def;
}

VX_EXPORT int WINAPI vx_SHUnicodeToAnsiCP(UINT cp, PCWSTR src, PSTR dst, int cb)
{
    int r, need;
    VX_TRACE("SHUnicodeToAnsiCP");
    if (!src || !dst || cb <= 0) return 0;
    r = WideCharToMultiByte(cp, 0, src, -1, dst, cb, NULL, NULL);
    if (r > 0) return r;
    if (GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
        if (cb == 1) { dst[0] = 0; return 1; }
        need = WideCharToMultiByte(cp, 0, src, -1, NULL, 0, NULL, NULL);
        if (need > 0) {
            char *tmp = (char *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)need);
            if (tmp) {
                int wrote = WideCharToMultiByte(cp, 0, src, -1, tmp, need, NULL, NULL);
                if (wrote > 0) {
                    int n = cb - 1;
                    if (n > wrote - 1) n = wrote - 1;
                    /* Avoid splitting a UTF-8 multi-byte sequence at truncation boundary. */
                    if (cp == CP_UTF8) {
                        while (n > 0 && (((unsigned char)tmp[n]) & 0xC0u) == 0x80u) n--;
                    }
                    if (n > 0) vx_memcpy(dst, tmp, (SIZE_T)n);
                    dst[n] = 0;
                    HeapFree(GetProcessHeap(), 0, tmp);
                    return n + 1;
                }
                HeapFree(GetProcessHeap(), 0, tmp);
            }
        }
    }
    dst[0] = 0;
    return 0;
}

#if VX_OS < 601
typedef struct {
    LPTHREAD_START_ROUTINE proc;
    LPTHREAD_START_ROUTINE sync;
    void *data;
    HANDLE ready;
    DWORD flags;
} sh_thread_ctx;

static DWORD WINAPI sh_thread_tramp(LPVOID p)
{
    sh_thread_ctx *c = (sh_thread_ctx *)p;
    LPTHREAD_START_ROUTINE proc = c->proc, sync = c->sync;
    void *data = c->data;
    DWORD flags = c->flags;
    BOOL co = FALSE, ole = FALSE;
    if (flags & 0x0800 /* CTF_OLEINITIALIZE */) ole = SUCCEEDED(OleInitialize(NULL));
    else if (flags & 0x0008 /* CTF_COINIT (_STA) */) co = SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED));
    else if (flags & 0x1000 /* CTF_COINIT_MTA */) co = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED));
    if (sync) sync(data);
    if (c->ready) SetEvent(c->ready);
    HeapFree(GetProcessHeap(), 0, c);
    {
        DWORD rc = proc ? proc(data) : 0;
        if (ole) OleUninitialize();
        if (co) CoUninitialize();
        return rc;
    }
}

VX_EXPORT BOOL WINAPI vx_SHCreateThreadWithHandle(LPTHREAD_START_ROUTINE proc, void *data, DWORD flags,
                                                  LPTHREAD_START_ROUTINE sync, HANDLE *thread_out)
{
    sh_thread_ctx *c;
    HANDLE h, ev = NULL;
    VX_TRACE("SHCreateThreadWithHandle");
    if (thread_out) *thread_out = NULL;
    if (!proc) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    c = (sh_thread_ctx *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*c));
    if (!c) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    if (sync) {
        ev = CreateEventW(NULL, TRUE, FALSE, NULL);
        if (!ev) { HeapFree(GetProcessHeap(), 0, c); return FALSE; }
    }
    c->proc = proc; c->sync = sync; c->data = data; c->ready = ev; c->flags = flags;
    h = CreateThread(NULL, 0, sh_thread_tramp, c, 0, NULL);
    if (!h) {
        if (ev) CloseHandle(ev);
        HeapFree(GetProcessHeap(), 0, c);
        return FALSE;
    }
    if (ev) { WaitForSingleObject(ev, INFINITE); CloseHandle(ev); }
    if (thread_out) *thread_out = h;
    else CloseHandle(h);
    return TRUE;
}
#endif

#endif
