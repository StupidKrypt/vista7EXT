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
__declspec(dllexport) BOOL WINAPI vxload_on(void) { return g_on; }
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

/* a program VistaExt runs (the order matters: its imports last) */
static void set_up(void)
{
    ULONG a, b;
    RtlGetNtVersionNumbers(&a, &b, &g_real_build);
    g_real_build &= 0xFFFF;
    g_real_csd = *(USHORT *)(vx_peb() + VX_PEB_CSDNUM);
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
