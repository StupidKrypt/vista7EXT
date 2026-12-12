/* vxload.dll - how a program gets VistaExt.
 *
 * A program's files are never changed: its imports are redirected while it
 * loads. Windows loads "verifier provider" DLLs named in the
 * program's Image File Execution Options very early: after the program is
 * mapped, before any of its imports are resolved (the mechanism VxKex uses on
 * Windows 7). VistaExt registers this DLL for a program
 * (src/vxpatch/register.c):
 *
 *   HKLM\...\Image File Execution Options\<name>.exe
 *       GlobalFlag    |= 0x100         (FLG_APPLICATION_VERIFIER)
 *       VerifierDlls  += vxload.dll
 *       VerifierFlags  = 0x80000000    (no verifier checks of its own)
 *   HKLM\SOFTWARE\VistaExt\Memory  "<full path of the .exe>"
 *
 * Image File Execution Options go by file name only, so vxload first checks
 * that this exact program (full path) was registered; any other program of
 * the same name is left alone.
 *
 * For the program and every DLL it loads from outside the Windows folder, the
 * import names are rewritten in memory (imports.c): kernel32.dll -> kernelvx.dll, user32.dll -> uservx.dll, ... and any
 * API set (api-ms-win-..., ext-ms-...) -> vxapi.dll, when that has every
 * function imported from it. A DLL Windows does not have at
 * all (shcore.dll, d3d12.dll, combase.dll on Vista and 7, Vista's
 * bcryptprimitives.dll) is VistaExt's under a name of its own
 * (companions.h, VX_NEWDLLS), so that programs VistaExt does not run never
 * find it: here the import is pointed at it, unless Windows has that DLL
 * after all (Windows 8.1's shcore) or the program ships its own. The new
 * names are never longer, so they are written in place. Windows' own DLLs
 * keep their imports.
 *
 * A few functions of Windows go to VistaExt's as well, in this process only
 * (redirect.c): NtQueryValueKey, so that the version in the registry agrees with
 * the one the program is told (version.c); NtCreateUserProcess, so that the
 * programs it starts are looked at first (start.c); COM's and TLS' (com.c,
 * tls.c). Unknown code is left alone.
 *
 * A setup that runs on this Windows by itself is registered to be watched only
 * (g_watch): nothing of it is changed, but the programs it starts are looked at.
 *
 * Windows 8's loader resolves a DLL's imports before it reports the DLL as
 * loaded (Vista and 7 report it first), so there the names are also rewritten
 * right after the loader maps the DLL (os_win8_maphook.c).
 *
 * This DLL is loaded before kernel32: it may only use ntdll. */
#include "vxload_int.h"
#include "verifier.h"

#define DLL_PROCESS_VERIFIER 4

BOOL g_on;
ULONG g_real_build;
USHORT g_real_csd;
static BOOL g_hooks;                      /* Windows' functions go to VistaExt's, too (not with VX_NO_REGHOOK) */
static BOOL g_notified;                   /* the loader tells about each DLL */

/* Windows tells about each DLL before anything is linked to it. Here the loader
 * must not be asked for anything (see export_entry). */
static void CALLBACK dll_notification(ULONG reason, LDR_DLL_NOTIFICATION_DATA *data, void *ctx)
{
    BYTE *base;
    const UNICODE_STRING *full;
    if (!data) return;
    if (reason == 2 /* LDR_DLL_NOTIFICATION_REASON_UNLOADED */) {
        ole32_gone(data->Unloaded.DllBase);
        secur32_gone(data->Unloaded.DllBase);
        return;
    }
    if (reason != 1 /* LDR_DLL_NOTIFICATION_REASON_LOADED */ || !(base = data->Loaded.DllBase)) return;
    full = data->Loaded.FullDllName;
    if (g_hooks) ole32_loaded(base, full);
    if (!g_on) return;                                      /* (a setup that is only watched) */
    if (g_hooks) {
#if VX_OS < 601
        kernel32_loaded(base, full);
#endif
        secur32_loaded(base, full);
    }
    if (!in_windows(full)) rewrite(base);
}

/* The verifier's own load callback, after the imports are resolved. The names are
 * only rewritten here if the notification could not be registered. */
static void NTAPI verifier_load(PWSTR name, PVOID base, SIZE_T size, PVOID reserved)
{
    LDR_DATA_TABLE_ENTRY *e = NULL;
    if (!g_on || LdrFindEntryForAddress(base, &e) < 0 || !e) return;
    if (!g_notified && !in_windows(&e->FullDllName)) rewrite(base);
    real_version_for(base, &e->FullDllName);
}

static vrf_dll g_none[1];
static vrf_provider g_prov = { sizeof(vrf_provider), g_none, (PVOID)verifier_load };

static void already_loaded(const WCHAR *name, void (*fn)(BYTE *, const UNICODE_STRING *))
{
    LDR_DATA_TABLE_ENTRY *m = find_module(name);
    if (m) fn(m->DllBase, &m->FullDllName);
}

static BOOL wstarts_i(const WCHAR *s, SIZE_T n, const WCHAR *pre, SIZE_T pn)
{
    SIZE_T i;
    if (n < pn) return FALSE;
    for (i = 0; i < pn; i++) if (vx_low(s[i]) != vx_low(pre[i])) return FALSE;
    return TRUE;
}

static BOOL cmd_has_type_switch(const WCHAR *c, SIZE_T n)
{
    SIZE_T i;
    for (i = 0; i + 8 <= n; i++)
        if ((c[i] == ' ' || c[i] == '\t') && c[i + 1] == '-' && c[i + 2] == '-' &&
            wstarts_i(c + i + 3, n - i - 3, L"type=", 5))
            return TRUE;
    return FALSE;
}

static BOOL query_layer_sz(HANDLE k, const WCHAR *name, SIZE_T nlen, WCHAR *out, SIZE_T cch)
{
    static union { KEY_VALUE_PARTIAL_INFORMATION i; BYTE b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 600 * sizeof(WCHAR)]; } v;
    UNICODE_STRING us;
    ULONG got, n, i;
    if (!k) return FALSE;
    ustr(&us, name, nlen);
    if (NtQueryValueKey(k, &us, KeyValuePartialInformation, &v, sizeof(v), &got) < 0 || v.i.Type != REG_SZ)
        return FALSE;
    n = v.i.DataLength / sizeof(WCHAR);
    for (i = 0; i < n && i + 1 < cch && ((const WCHAR *)v.i.Data)[i]; i++) out[i] = ((const WCHAR *)v.i.Data)[i];
    out[i] = 0;
    return TRUE;
}

/* Append ARGS: from the program's layer to PEB->ProcessParameters->CommandLine
 * before kernel32/kernelbase cache it, so ucrtbase/msvcrt argv see it too. */
static void append_cmdline_args(void)
{
    static const WCHAR old_chrom[] = L"--no-sandbox --disable-gpu --disable-gpu-compositing";
    static WCHAR layer[600], path[MAX_PATH + 4], args[512];
    RTL_USER_PROCESS_PARAMETERS *pp = NtCurrentTeb()->Peb->ProcessParameters;
    HANDLE cu_root = NULL, cu = NULL, lm = NULL, heap;
    SIZE_T n, i, alen = 0, old_cch, new_cch;
    BOOL found = FALSE;
    const WCHAR *s;
    WCHAR *buf;
    if (!pp || !pp->CommandLine.Buffer || !g_exe_len || g_exe_len > MAX_PATH) return;
    old_cch = pp->CommandLine.Length / sizeof(WCHAR);
    if (cmd_has_type_switch(pp->CommandLine.Buffer, old_cch)) return;
    if (RtlOpenCurrentUser(KEY_QUERY_VALUE, &cu_root) >= 0 && cu_root) {
        UNICODE_STRING us;
        OBJECT_ATTRIBUTES oa;
        ustr(&us, L"SOFTWARE\\VistaExt\\Layers", 24);
        InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, cu_root, NULL);
        if (NtOpenKey(&cu, KEY_QUERY_VALUE, &oa) < 0) cu = NULL;
    }
    lm = key_open(L"\\Registry\\Machine\\SOFTWARE\\VistaExt\\Layers");
    if (cu || lm) {
        for (i = 0; i < g_exe_len; i++) path[i] = g_exe_path[i];
        path[g_exe_len] = 0;
        n = g_exe_len;
        found = query_layer_sz(cu, path, n, layer, 600) || query_layer_sz(lm, path, n, layer, 600);
        while (!found && n > 3) {
            while (n && path[n - 1] != '\\') n--;
            if (n <= 3) break;
            path[n] = 0;
            found = query_layer_sz(cu, path, n, layer, 600) || query_layer_sz(lm, path, n, layer, 600);
            n--;
        }
    }
    if (cu) NtClose(cu);
    if (cu_root) NtClose(cu_root);
    if (lm) NtClose(lm);
    if (!found) return;
    s = layer;
    while (*s) {
        while (*s == ' ') s++;
        if (!*s) break;
        if (wstarts_i(s, wlen(s), L"ARGS:", 5)) {
            SIZE_T ow = sizeof(old_chrom) / sizeof(WCHAR) - 1;
            s += 5;
            if (wstarts_i(s, wlen(s), old_chrom, ow) && (!s[ow] || s[ow] == ' ')) {
                static const WCHAR repl[] = L"--no-sandbox=1";
                for (i = 0; repl[i] && alen + 1 < 512; i++) args[alen++] = repl[i];
                s += 12;
            }
            while (*s && alen + 1 < 512) args[alen++] = *s++;
            args[alen] = 0;
            break;
        }
        while (*s && *s != ' ') s++;
    }
    if (!alen) return;
    new_cch = old_cch + 1 + alen;
    if (new_cch >= 32766) return;
    heap = NtCurrentTeb()->Peb->ProcessHeap;
    if (!heap || !(buf = RtlAllocateHeap(heap, 0, (new_cch + 1) * sizeof(WCHAR)))) return;
    for (i = 0; i < old_cch; i++) buf[i] = pp->CommandLine.Buffer[i];
    buf[old_cch] = ' ';
    for (i = 0; i < alen; i++) buf[old_cch + 1 + i] = args[i];
    buf[new_cch] = 0;
    pp->CommandLine.Buffer = buf;
    pp->CommandLine.Length = (USHORT)(new_cch * sizeof(WCHAR));
    pp->CommandLine.MaximumLength = (USHORT)((new_cch + 1) * sizeof(WCHAR));
    trace("extra command line arguments added to PEB", NULL, NULL);
}

/* a program VistaExt runs (the order matters: its imports last) */
static void set_up(void)
{
    ULONG a, b;
    RtlGetNtVersionNumbers(&a, &b, &g_real_build);
    g_real_build &= 0xFFFF;
    g_real_csd = *(USHORT *)(vx_peb() + VX_PEB_CSDNUM);
    append_cmdline_args();
    if (!env_set(L"VX_NO_CHILDHOOK")) start_hook();
    if (g_hooks) {
        version_hook();
#if VX_OS < 602
        token_hook();
#endif
        already_loaded(L"ole32.dll", ole32_loaded);
#if VX_OS < 601
        already_loaded(L"secur32.dll", secur32_loaded);
#else
        already_loaded(L"sspicli.dll", secur32_loaded);
#endif
    }
#if VX_OS < 601
    correct_load_from();
#endif
#if VX_OS >= 602
    map_hook();
#endif
#if VX_OS == 601 || VX_OS == 602
    extend_apiset_map();
#endif
    rewrite((BYTE *)NtCurrentTeb()->Peb->ImageBaseAddress);
}

static void begin(void)
{
    static void *cookie;
    g_trace = env_set(L"VX_TRACE");
    g_hooks = !env_set(L"VX_NO_REGHOOK");
    /* Safe Mode: Windows as it is, for every program */
    g_on = !VX_KUSER_SAFE_BOOT && registered();
    trace(g_on ? "on for this program" : "not registered for this program (or Safe Mode)", NULL, NULL);
    if (g_on) reports_begin();
    /* the verifier was switched on for VistaExt (by file name): keep it out of
     * the way also in programs of the same name that VistaExt leaves alone */
    quiet_verifier();
    if (!g_on) return;
    if (g_watch) {
        g_on = FALSE;
        trace("watched only: programs it starts are looked at first", NULL, NULL);
        start_hook();
        if (g_hooks) LdrRegisterDllNotification(0, dll_notification, NULL, &cookie);
    } else {
        set_up();
        g_notified = LdrRegisterDllNotification(0, dll_notification, NULL, &cookie) >= 0;
    }
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_VERIFIER) {
        if (reserved) *(vrf_provider **)reserved = &g_prov;
        begin();
    }
    return TRUE;
}
