/* events.c - Windows' own error reports, as they come.
 *
 * Every program that crashes, hangs or "could not start" (a missing DLL or
 * function) is reported by Windows to its event log - also programs VistaExt
 * does not run. The service subscribes to those reports (wevtapi, Vista and
 * later) and writes each to events.log in the diagnostics folder (diag.h),
 * with what support needs to tell whether VistaExt had a part in it: whether
 * VistaExt runs a program of that name, and whether the faulting module is
 * one of VistaExt's files. The automatic error reports (reports.c) get the
 * ones about programs VistaExt runs. */
#include "vxauto_int.h"
#include "../common/crashcodes.h"
#include "../common/companions.h"
#include <tlhelp32.h>
#include <wtsapi32.h>

typedef HANDLE (WINAPI *evt_subscribe_fn)(HANDLE, HANDLE, LPCWSTR, LPCWSTR, HANDLE, PVOID, PVOID, DWORD);
typedef HANDLE (WINAPI *evt_context_fn)(DWORD, LPCWSTR *, DWORD);
typedef BOOL (WINAPI *evt_render_fn)(HANDLE, HANDLE, DWORD, DWORD, PVOID, PDWORD, PDWORD);
typedef HANDLE (WINAPI *evt_openpub_fn)(HANDLE, LPCWSTR, LPCWSTR, LCID, DWORD);
typedef BOOL (WINAPI *evt_format_fn)(HANDLE, HANDLE, DWORD, DWORD, PVOID, DWORD, DWORD, LPWSTR, PDWORD);
typedef BOOL (WINAPI *evt_close_fn)(HANDLE);
/* winevt.h (Windows SDK) values; Wine's header lacks some of them */
#define VX_EVT_CONTEXT_SYSTEM   1       /* EvtRenderContextSystem */
#define VX_EVT_CONTEXT_USER     2       /* EvtRenderContextUser: the event's own data, in order */
#define VX_EVT_RENDER_VALUES    0       /* EvtRenderEventValues */
#define VX_EVT_PROVIDER_NAME    0       /* EvtSystemProviderName */
#define VX_EVT_EVENT_ID         2       /* EvtSystemEventID */
#define VX_EVT_TIME_CREATED     8       /* EvtSystemTimeCreated */
#define VX_EVT_FORMAT_EVENT     1       /* EvtFormatMessageEvent */
#define VX_EVT_FUTURE           1       /* EvtSubscribeToFutureEvents */
#define VX_EVT_DELIVER          1       /* EvtSubscribeActionDeliver */
/* EVT_VARIANT: an 8-byte value, a count, a type (EvtVarTypeString 1,
 * UInt16 6, FileTime 17) */
typedef struct { union { const WCHAR *s; UINT16 u16; ULONGLONG u64; } v; DWORD count, type; } vx_evt_variant;
static evt_render_fn p_render;
static evt_openpub_fn p_openpub;
static evt_format_fn p_format;
static evt_close_fn p_close;
static HANDLE g_ctx_sys, g_ctx_user;
static CRITICAL_SECTION g_evcs;          /* reports can come on two threads at once */

/* the values of one render context, in a static buffer (under g_evcs) */
static vx_evt_variant *render_values(HANDLE ctx, HANDLE ev, DWORD *count)
{
    static vx_evt_variant buf[2048];      /* 32 KB, strings included */
    DWORD used = 0;
    *count = 0;
    if (!ctx || !p_render(ctx, ev, VX_EVT_RENDER_VALUES, sizeof(buf), buf, &used, count)) return NULL;
    return buf;
}

static BOOL vistaext_file_name(const WCHAR *n)
{
    static const WCHAR *ours[] = { L"vxload.dll", L"vxwatch.exe", L"vxauto.exe", L"vxtray.exe", L"vxcenter.exe",
                                   L"vxpatch.exe", L"msifix.exe" };
    SIZE_T l = vx_wcslen(n);
    unsigned i;
    for (i = 0; i < sizeof(ours) / sizeof(ours[0]); i++) if (!vx_wcsicmp(n, ours[i])) return TRUE;
    if (l > 6 && !vx_wcsicmp(n + l - 6, L"vx.dll")) return TRUE;           /* kernelvx, uservx, combvx, ... */
    return !vx_wcsnicmp(n, L"vxs-", 4) || !vx_wcsnicmp(n, L"vxe-", 4);
}

/* the registered or patched programs called <name> ("chrome.exe"), as text;
 * one: the first of them */
static void runs_by_name(const WCHAR *name, WCHAR *out, SIZE_T cch, WCHAR *one /* MAX_PATH */)
{
    static const WCHAR *keys[] = { VX_REG_MEMORY_LIST, VX_REG_PATCHED_LIST };
    unsigned k;
    out[0] = one[0] = 0;
    for (k = 0; k < 2; k++) {
        WCHAR *list = list_entries(keys[k]), *p;
        if (!list) continue;
        for (p = list; *p; p += vx_wcslen(p) + 1) {
            const WCHAR *b = base_name(p);
            if (vx_wcsicmp(b, name)) continue;
            if (out[0]) vx_wcscatn(out, L"; ", cch);
            else vx_wcscpyn(one, p, MAX_PATH);
            vx_wcscatn(out, p, cch);
            vx_wcscatn(out, k ? L" (patched)" : vxp_user_registered(p) ? L" (in memory, chosen by the user)" : L" (in memory)", cch);
        }
        HeapFree(GetProcessHeap(), 0, list);
    }
}

/* the registered or patched program whose full path is in <t> (Windows'
 * side-by-side errors name the program that way) */
static BOOL runs_in_text(const WCHAR *t, WCHAR *one)
{
    static const WCHAR *keys[] = { VX_REG_MEMORY_LIST, VX_REG_PATCHED_LIST };
    unsigned k;
    const WCHAR *s;
    one[0] = 0;
    for (k = 0; k < 2 && !one[0]; k++) {
        WCHAR *list = list_entries(keys[k]), *p;
        if (!list) continue;
        for (p = list; *p && !one[0]; p += vx_wcslen(p) + 1) {
            SIZE_T n = vx_wcslen(p);
            for (s = t; *s && !one[0]; s++) if (!vx_wcsnicmp(s, p, n)) vx_wcscpyn(one, p, MAX_PATH);
        }
        HeapFree(GetProcessHeap(), 0, list);
    }
    return one[0] != 0;
}

/* An event value as a number: Windows writes the exception code as text
 * ("c0000139") or as a number, depending on the version */
static DWORD event_hex(const vx_evt_variant *v)
{
    DWORD r = 0;
    const WCHAR *s;
    if (v->type == 8 || v->type == 20) return (DWORD)v->v.u64;          /* UInt32, HexInt32 */
    if (v->type != 1 || !(s = v->v.s)) return 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    for (; *s; s++) {
        WCHAR c = *s;
        r = (r << 4) | (DWORD)(c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 :
                               c >= 'A' && c <= 'F' ? c - 'A' + 10 : 0);
    }
    return r;
}

/* A program VistaExt does not run failed because this Windows lacks a DLL or
 * a function. Most often nobody had looked at it yet: it was started from a
 * folder VistaExt does not watch (a USB stick, D:\\Games). So it is looked at
 * now, like every new program, with the rights of who started it; if it
 * cannot start by itself and VistaExt has what it lacks, it is set up, and the
 * tip at the tray icon says "start it again" (value "Hint", shown once by each
 * signed-in user's tray icon).
 * The same if it starts, but Windows' loader then says what one of its DLLs
 * lacks (box: that message; Zoom on Windows 8).
 * Otherwise it lacks something the check cannot see (an optional import it
 * calls without checking). VistaExt does not change it then - a guess must not
 * change a program - but says what the user can do. */
static BOOL names_dll(const WCHAR *t)
{
    for (; *t; t++)
        if (t[0] == '.' && (t[1] | 32) == 'd' && (t[2] | 32) == 'l' && (t[3] | 32) == 'l') return TRUE;
    return FALSE;
}

/* Windows' loader told the user that a DLL or a function is missing: is it
 * something VistaExt adds? The text is in the user's language, the names in it
 * are not. A DLL that is there (in Windows, or named with its path: Windows 8
 * names the one that asked) lacks a function; one that is not there counts if
 * VistaExt has it (dcomp.dll). A program's own missing DLL is its setup's
 * business. */
static BOOL loader_needs_us(const WCHAR *t)
{
    static const WCHAR *const ours[] = {
#define VX_NEWDLL(dll, priv) L"" #dll L".dll",
        VX_NEWDLLS
#undef VX_NEWDLL
    };
    const WCHAR *s;
    for (s = t; *s; s++) {
        WCHAR name[MAX_PATH], full[MAX_PATH];
        const WCHAR *b = s;
        SIZE_T n, i;
        if (s[0] != '.' || (s[1] | 32) != 'd' || (s[2] | 32) != 'l' || (s[3] | 32) != 'l') continue;
        while (b > t && s - b < 200 && b[-1] > ' ' && b[-1] != '\\' && b[-1] != '"' && b[-1] != '\'' && b[-1] != 0x201C &&
               b[-1] != 0x201E && b[-1] != 0xAB) b--;
        n = s + 4 - b;
        if (n < 5 || n > 100) continue;
        if (b > t && b[-1] == '\\') return TRUE;             /* with its path */
        vx_memcpy(name, b, n * sizeof(WCHAR));
        name[n] = 0;
        for (i = 0; i < sizeof(ours) / sizeof(ours[0]); i++) if (!vx_wcsicmp(name, ours[i])) return TRUE;
        if (GetSystemDirectoryW(full, MAX_PATH) < MAX_PATH - 110) {
            vx_wcscatn(full, L"\\", MAX_PATH);
            vx_wcscatn(full, name, MAX_PATH);
            if (GetFileAttributesW(full) != INVALID_FILE_ATTRIBUTES) return TRUE;
        }
    }
    return FALSE;
}

/* Windows 8 names the DLL that asked with its path. A program that turned such
 * boxes off (SetErrorMode: Zoom) has ended by now, so that it is not found
 * among the running ones: it is the program of that name next to the DLL. */
static BOOL next_to_dll(const WCHAR *t, const WCHAR *app, WCHAR *path)
{
    const WCHAR *s, *e;
    for (s = t; *s; s++) {
        const WCHAR *cut = NULL;
        if (s[0] != ':' || s[1] != '\\' || s == t) continue;
        for (e = s + 1; *e && *e >= ' ' && *e != '"' && e - s < MAX_PATH - 1; e++) {
            if (*e == '\\') cut = e;
            if (e[0] == '.' && (e[1] | 32) == 'd' && (e[2] | 32) == 'l' && (e[3] | 32) == 'l') break;
        }
        if (*e != '.' || !cut || cut + 1 - (s - 1) + vx_wcslen(app) >= MAX_PATH) continue;
        vx_memcpy(path, s - 1, (cut + 1 - (s - 1)) * sizeof(WCHAR));
        path[cut + 1 - (s - 1)] = 0;
        vx_wcscatn(path, app, MAX_PATH);
        if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) return TRUE;
    }
    return FALSE;
}

static WCHAR g_setup_name[MAX_PATH];     /* set up just now: Windows' other event about the same failure is old news */
static DWORD g_setup_tick;

static BOOL path_of(DWORD pid, const WCHAR *app, WCHAR *path)
{
    DWORD n = MAX_PATH;
    HANDLE p = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : NULL;
    BOOL ok = p && QueryFullProcessImageNameW(p, 0, path, &n) && !vx_wcsicmp(base_name(path), app);
    if (p) CloseHandle(p);
    return ok;
}

/* Where is it, and who started it? Windows 7 and 8 name the file in their
 * report; on Vista, and for a message box, the process is still there: Windows
 * ends it when the box is closed. */
static HANDLE who_started(const WCHAR *app, DWORD pid, const WCHAR *named, WCHAR *path)
{
    HANDLE user = NULL, snap;
    DWORD session = WTSGetActiveConsoleSessionId();
    if (named && named[0] && named[1] == ':' && !vx_wcsicmp(base_name(named), app)) {
        vx_wcscpyn(path, named, MAX_PATH);
    } else if (!path_of(pid, app, path)) {
        PROCESSENTRY32W e;
        BOOL found = FALSE;
        e.dwSize = sizeof(e);
        if ((snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)) == INVALID_HANDLE_VALUE) return NULL;
        if (Process32FirstW(snap, &e)) do {
            pid = e.th32ProcessID;
            found = !vx_wcsicmp(e.szExeFile, app) && path_of(pid, app, path);
        } while (!found && Process32NextW(snap, &e));
        CloseHandle(snap);
        if (!found) return NULL;
    }
    if (pid) ProcessIdToSessionId(pid, &session);
    return WTSQueryUserToken(session, &user) ? user : NULL;
}

static void hint_missing(const WCHAR *app, DWORD pid, const WCHAR *named, const WCHAR *what, const WCHAR *box)
{
    WCHAR t[600], path[MAX_PATH];
    HKEY k;
    HANDLE user = NULL;
    DWORD id = GetTickCount();
    if (!vxp_enabled()) return;
    if (program_waits(app)) {
        /* just installed, and started before VistaExt had looked at it */
        decided(L"%s: started before VistaExt had looked at it (%s); looked at now", app, what);
        wsprintfW(t, L"%.120s was started before VistaExt had looked at it. It is being set up now: start it again in a moment.", app);
    } else if ((user = who_started(app, pid, named, path)) &&
               (set_up_failed(path, user) || (box && loader_needs_us(box) && set_up_by_loader(path, user)))) {
        vx_wcscpyn(g_setup_name, app, MAX_PATH);
        g_setup_tick = id;
        wsprintfW(t, L"%.120s needs a newer Windows. VistaExt has set it up now: start it again.", app);
    } else {
        decided(L"%s: failed (%s); VistaExt does not run it, and did not find what it lacks before it starts. "
                L"Right-click it, \"Open with VistaExt\".", app, what);
        wsprintfW(t, L"%.120s failed: %.80s. To try it with VistaExt, right-click it and choose \"Open with VistaExt\".",
                  app, what);
    }
    if (user) CloseHandle(user);
    if (!RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL)) {
        RegSetValueExW(k, L"Hint", 0, REG_SZ, (const BYTE *)t, (DWORD)((vx_wcslen(t) + 1) * sizeof(WCHAR)));
        RegSetValueExW(k, L"HintId", 0, REG_DWORD, (const BYTE *)&id, sizeof(id));
        RegCloseKey(k);
    }
}

static DWORD WINAPI event_cb(DWORD action, PVOID ctx, HANDLE ev)
{
    DWORD code = 0, pid = 0;
    WCHAR caption[256] = L"", named[MAX_PATH] = L"";
    static WCHAR msg[8192], e[16384];
    WCHAR one[MAX_PATH] = L"", prov[128] = L"", app[MAX_PATH] = L"", mod[MAX_PATH] = L"", runs[2048], when[64] = L"?";
    vx_evt_variant *v;
    DWORD n = 0, used = 0, id = 0;
    HANDLE pub;
    BOOL old;
    if (action != VX_EVT_DELIVER) return 0;
    EnterCriticalSection(&g_evcs);
    /* Windows' own fields: who reported it, which event, when */
    if ((v = render_values(g_ctx_sys, ev, &n)) && n > VX_EVT_TIME_CREATED) {
        if (v[VX_EVT_PROVIDER_NAME].type == 1 && v[VX_EVT_PROVIDER_NAME].v.s) vx_wcscpyn(prov, v[VX_EVT_PROVIDER_NAME].v.s, 128);
        if (v[VX_EVT_EVENT_ID].type == 6) id = v[VX_EVT_EVENT_ID].v.u16;
        if (v[VX_EVT_TIME_CREATED].type == 17) {
            FILETIME ft, lt;
            SYSTEMTIME st;
            ft.dwLowDateTime = (DWORD)v[VX_EVT_TIME_CREATED].v.u64;
            ft.dwHighDateTime = (DWORD)(v[VX_EVT_TIME_CREATED].v.u64 >> 32);
            if (FileTimeToLocalFileTime(&ft, &lt) && FileTimeToSystemTime(&lt, &st))
                wsprintfW(when, L"%04u-%02u-%02u %02u:%02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        }
    }
    /* Application Error / Application Hang: the program is the event's first
     * value, the faulting module (Application Error) the fourth - the same
     * on Vista, 7 and 8 */
    if ((!vx_wcsicmp(prov, L"Application Error") || !vx_wcsicmp(prov, L"Application Hang")) &&
        (v = render_values(g_ctx_user, ev, &n))) {
        if (n > 0 && v[0].type == 1 && v[0].v.s) vx_wcscpyn(app, v[0].v.s, MAX_PATH);
        if (n > 3 && v[3].type == 1 && v[3].v.s && !vx_wcsicmp(prov, L"Application Error")) vx_wcscpyn(mod, v[3].v.s, MAX_PATH);
        if (n > 6 && !vx_wcsicmp(prov, L"Application Error")) code = event_hex(&v[6]);
        /* then the offset, the process, when it started and (7 and later) the file */
        if (n > 8 && !vx_wcsicmp(prov, L"Application Error")) pid = event_hex(&v[8]);
        if (n > 10 && v[10].type == 1 && v[10].v.s) vx_wcscpyn(named, v[10].v.s, MAX_PATH);
    }
    /* Application Popup: a message box Windows showed for a program (its
     * caption "<program> - <what>": "Update.exe - Entry Point Not Found") */
    if (!vx_wcsicmp(prov, L"Application Popup") && (v = render_values(g_ctx_user, ev, &n)) && n > 0 && v[0].type == 1 &&
        v[0].v.s)
        vx_wcscpyn(caption, v[0].v.s, 256);
    /* the event's text as Event Viewer shows it */
    msg[0] = 0;
    if (prov[0] && (pub = p_openpub(NULL, prov, NULL, 0, 0))) {
        if (!p_format(pub, ev, 0, 0, NULL, VX_EVT_FORMAT_EVENT, 8191, msg, &used)) msg[0] = 0;
        p_close(pub);
    }
    wsprintfW(e, L"%s  %s, event %u\r\n", when, prov[0] ? prov : L"?", id);
    if (app[0]) {
        runs_by_name(app, runs, 2048, one);
        vx_wcscatn(e, L"  program: ", 16384);
        vx_wcscatn(e, app, 16384);
        vx_wcscatn(e, runs[0] ? L" - VistaExt runs: " : L" - not a program VistaExt runs", 16384);
        vx_wcscatn(e, runs, 16384);
        vx_wcscatn(e, L"\r\n", 16384);
    }
    if (mod[0]) {
        vx_wcscatn(e, L"  faulting module: ", 16384);
        vx_wcscatn(e, mod, 16384);
        if (vistaext_file_name(mod)) vx_wcscatn(e, L"  <-- one of VistaExt's files", 16384);
        vx_wcscatn(e, L"\r\n", 16384);
    }
    vx_wcscatn(e, L"  ", 16384);
    vx_wcscatn(e, msg[0] ? msg : L"(no text)", 16384);
    vx_wcscatn(e, L"\r\n\r\n", 16384);
    if (reports_on()) vx_diag_append(L"events.log", e);
    /* its start before it was set up is nothing to report */
    if (g_setup_name[0] && GetTickCount() - g_setup_tick > 20000) g_setup_name[0] = 0;
    old = g_setup_name[0] && (!vx_wcsicmp(app, g_setup_name) ||
                              (!vx_wcsnicmp(caption, g_setup_name, vx_wcslen(g_setup_name)) && caption[vx_wcslen(g_setup_name)] == ' '));
    if (old) ;
    else if (app[0]) reports_event(app, one, e, crash_at_start(code));
    else if (!vx_wcsicmp(prov, L"MsiInstaller")) reports_event(L"", L"", e, FALSE);
    else if (!vx_wcsicmp(prov, L"SideBySide") && runs_in_text(msg, one)) reports_event(base_name(one), one, e, TRUE);
    /* a DLL or a function this Windows lacks, in a program VistaExt does not run */
    if (app[0] && !runs[0] && !old) {
        const WCHAR *what = code == 0xC0000135 ? L"a DLL it needs is missing" :
                            code == 0xC0000139 ? L"a function it needs is missing" :
                            code == 0xC06D007E ? L"a DLL it loads on demand is missing" :
                            code == 0xC06D007F ? L"a function it loads on demand is missing" : NULL;
        if (what) hint_missing(app, pid, named, what, NULL);
    }
    if (caption[0] && !old) {
        /* only for Windows' "entry point" and "DLL not found" boxes: the
         * program name, then Windows' own text, which names the DLL in
         * every language (a crash box names none) */
        WCHAR *sep = NULL, *c;
        for (c = caption; *c; c++) if (c[0] == ' ' && c[1] == '-' && c[2] == ' ') { sep = c; break; }
        if (sep) {
            const WCHAR *prog = caption;
            *sep = 0;
            /* a program with a window: "<its title>: <program> - <what>" */
            for (c = caption; *c; c++) if (c[0] == ':' && c[1] == ' ') prog = c + 2;
            runs_by_name(prog, runs, 2048, one);
            if (runs[0]) reports_event(prog, one, e, names_dll(msg));
            else if (vx_wcslen(prog) > 4 && !vx_wcsicmp(prog + vx_wcslen(prog) - 4, L".exe") && names_dll(msg))
                hint_missing(prog, 0, next_to_dll(msg, prog, named) ? named : NULL, sep + 3, msg);
        }
    }
    LeaveCriticalSection(&g_evcs);
    return 0;
}

DWORD WINAPI event_watch(LPVOID unused)
{
    HMODULE w = LoadLibraryW(L"wevtapi.dll");
    evt_subscribe_fn sub;
    evt_context_fn ctx;
    HANDLE h1 = NULL, h2 = NULL;
    if (!w || !(sub = (evt_subscribe_fn)(void *)GetProcAddress(w, "EvtSubscribe")) ||
        !(ctx = (evt_context_fn)(void *)GetProcAddress(w, "EvtCreateRenderContext")) ||
        !(p_render = (evt_render_fn)(void *)GetProcAddress(w, "EvtRender")) ||
        !(p_openpub = (evt_openpub_fn)(void *)GetProcAddress(w, "EvtOpenPublisherMetadata")) ||
        !(p_format = (evt_format_fn)(void *)GetProcAddress(w, "EvtFormatMessage")) ||
        !(p_close = (evt_close_fn)(void *)GetProcAddress(w, "EvtClose"))) {
        logw(L"diagnostics: Windows' event log cannot be watched here (wevtapi.dll)");
        return 0;
    }
    InitializeCriticalSection(&g_evcs);
    g_ctx_sys = ctx(0, NULL, VX_EVT_CONTEXT_SYSTEM);
    g_ctx_user = ctx(0, NULL, VX_EVT_CONTEXT_USER);
    h1 = sub(NULL, NULL, L"Application",
             L"*[System[(Level=1 or Level=2 or EventID=11708) and (Provider[@Name='Application Error'] or Provider[@Name='Application Hang']"
             L" or Provider[@Name='MsiInstaller'] or Provider[@Name='SideBySide'] or Provider[@Name='.NET Runtime'] or Provider[@Name='Windows Error Reporting'])]]",
             NULL, NULL, (PVOID)event_cb, VX_EVT_FUTURE);
    h2 = sub(NULL, NULL, L"System", L"*[System[Provider[@Name='Application Popup']]]", NULL, NULL, (PVOID)event_cb, VX_EVT_FUTURE);
    if (!h1 && !h2) logf(L"diagnostics: could not watch the event log (error %u)", GetLastError());
    WaitForSingleObject(g_stop, INFINITE);
    if (h1) p_close(h1);
    if (h2) p_close(h2);
    if (g_ctx_sys) p_close(g_ctx_sys);
    if (g_ctx_user) p_close(g_ctx_user);
    return 0;
}

