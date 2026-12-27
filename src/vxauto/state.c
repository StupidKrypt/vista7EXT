/* state.c - what the service keeps in the registry (HKLM\SOFTWARE\VistaExt): its
 * settings, the lists of programs, and the Windows version programs are told. */
#include "vxauto_int.h"

BOOL auto_on(void) { return vx_setting(L"Auto", 1) && vxp_enabled(); }
void lock(void) { vxp_work_begin(INFINITE); }
void unlock(void) { vxp_work_end(); }

/* the service is asked to stop: long work ends at the next program */
BOOL stopping(void) { return g_stop && WaitForSingleObject(g_stop, 0) == WAIT_OBJECT_0; }

/* a user signed out (WTS_SESSION_LOGOFF): their session, and when */
static struct { DWORD session, tick; } g_out[8];
static volatile LONG g_nout;
void signed_out(DWORD session)
{
    LONG i = (InterlockedIncrement(&g_nout) - 1) % 8;
    g_out[i].tick = GetTickCount() | 1;
    g_out[i].session = session;
}
BOOL signed_out_lately(DWORD session)
{
    int i;
    for (i = 0; i < 8; i++)
        if (g_out[i].tick && g_out[i].session == session && GetTickCount() - g_out[i].tick < 60000) return TRUE;
    return FALSE;
}

/* ---- setup programs ------------------------------------------------------------
 * Some setups run on this Windows as they are but refuse it ("requires
 * Windows 10"). Like Windows' own installer detection, VistaExt recognises
 * setup programs (name, version information, installer engine) and lets
 * them see the chosen Windows version too - but never Microsoft's own
 * (runtimes, updates: they choose what to install by the real Windows) and
 * never driver packages. A setup told another version that tries to install
 * a driver Windows loads while starting is stopped (advapivx), so a driver
 * made for another Windows cannot keep this one from starting.
 * Off by default ("Setups" = 1 turns it on, tray icon menu): a setup that
 * runs on this Windows is left exactly as it is, unless the user asks. */
BOOL version_told(void)
{
    WCHAR g[64];
    vx_layer l;
    if (!vx_global_version(g, 64)) return FALSE;
    vx_parse_layer(g, &l);
    return l.ver != NULL;                     /* "this Windows' own version": nothing to tell */
}
BOOL setups_on(void) { return vx_setting(L"Setups", 0) && version_told(); }

/* VistaExt's own registry entries: a failure is logged (the change it was
 * part of is then incomplete; the log says which) */
void reg_failed(LONG e, const WCHAR *key, const WCHAR *name)
{
    if (e) logf(L"could not write %s\\%s (error %d)", key, name && name[0] ? name : L"(default)", (int)e);
}

void set_dword(const WCHAR *name, DWORD v)
{
    HKEY k;
    LONG e = RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL);
    if (!e) {
        e = RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&v, sizeof(v));
        RegCloseKey(k);
    }
    reg_failed(e, VX_REG_ROOT, name);
}

/* "a restart is needed": the time it was asked for, cleared once Windows has
 * started since */
void need_restart(void)
{
    HKEY k;
    FILETIME t;
    LONG e;
    GetSystemTimeAsFileTime(&t);
    e = RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL);
    if (!e) {
        e = RegSetValueExW(k, L"RestartNeeded", 0, REG_QWORD, (const BYTE *)&t, sizeof(t));
        RegCloseKey(k);
    }
    reg_failed(e, VX_REG_ROOT, L"RestartNeeded");
}

BOOL restart_needed(void)
{
    int r = vx_restart_state();
    HKEY k;
    if (r < 0 && !RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) {
        RegDeleteValueW(k, L"RestartNeeded");                 /* Windows has restarted since */
        RegCloseKey(k);
    }
    return r > 0;
}

/* a list's entries as "a\0b\0\0": the programs set up, or the files an earlier
 * version changed. The buffer grows as needed: every entry is listed, however
 * many there are (a cut-off list would leave programs changed). NULL: out of
 * memory (logged). */
WCHAR *list_entries(const WCHAR *key)
{
    HKEY k;
    WCHAR name[MAX_PATH + 8], *buf;
    DWORD n, idx, used = 0, cap = 16 * 1024;
    LONG e;
    if (!(buf = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, cap * sizeof(WCHAR)))) goto oom;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return buf;
    for (idx = 0; ; idx++) {
        DWORD l;
        n = MAX_PATH + 8;
        if ((e = RegEnumValueW(k, idx, name, &n, NULL, NULL, NULL, NULL))) {
            if (e == ERROR_MORE_DATA) continue;            /* not a path VistaExt wrote: skip it */
            break;
        }
        l = (DWORD)vx_wcslen(name);
        if (used + l + 2 >= cap) {
            WCHAR *nb = HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, buf, cap * 2 * sizeof(WCHAR));
            if (!nb) { RegCloseKey(k); HeapFree(GetProcessHeap(), 0, buf); goto oom; }
            buf = nb;
            cap *= 2;
        }
        vx_memcpy(buf + used, name, (l + 1) * sizeof(WCHAR));
        used += l + 1;
        buf[used] = 0;
    }
    RegCloseKey(k);
    return buf;
oom:
    logf(L"%s: not enough memory to list its entries; nothing changed for them", key);
    return NULL;
}

int list_count(const WCHAR *key)
{
    HKEY k;
    DWORD n = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return 0;
    if (RegQueryInfoKeyW(k, NULL, NULL, NULL, NULL, NULL, NULL, &n, NULL, NULL, NULL, NULL)) n = 0;
    RegCloseKey(k);
    return (int)n;
}

/* the data of a program's in-memory registration ("", "user", "setup",
 * "watch"); FALSE: not registered */
BOOL memory_data(const WCHAR *path, WCHAR *data, DWORD cch)
{
    HKEY k;
    DWORD cb = (cch - 1) * sizeof(WCHAR), type;
    BOOL r = FALSE;
    data[0] = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT L"\\Memory", 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    if (!RegQueryValueExW(k, path, NULL, &type, (BYTE *)data, &cb) && type == REG_SZ) {
        data[cb / sizeof(WCHAR)] = 0;
        r = TRUE;
    } else data[0] = 0;
    RegCloseKey(k);
    return r;
}

/* registered as a setup program (data "setup" or "watch", see handle_single) */
BOOL is_setup_registration(const WCHAR *path)
{
    WCHAR data[16];
    return memory_data(path, data, 16) && (!vx_wcsicmp(data, L"setup") || !vx_wcsicmp(data, L"watch"));
}

/* ---- the global Windows version -------------------------------------------------- */
static BOOL valid_version(const WCHAR *tok, const WCHAR **label, WCHAR *norm, SIZE_T cch)
{
    const vx_osver *v = vx_find_osver(tok);
    vx_osver cv;
    WCHAR t[40], csd[24];
    if (v) { *label = v->label; vx_wcscpyn(norm, v->token, cch); return TRUE; }
    if (vx_parse_custom(tok, &cv, t, 40, csd, 24)) { *label = L"Custom"; vx_wcscpyn(norm, t, cch); return TRUE; }
    return FALSE;
}

int set_version(const WCHAR *tok)
{
    const WCHAR *label;
    WCHAR norm[40];
    HKEY k;
    LONG r;
    if (!valid_version(tok, &label, norm, 40)) return ERROR_INVALID_PARAMETER;
    lock();
    r = RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL);
    if (!r) {
        r = RegSetValueExW(k, VX_REG_GLOBALVER, 0, REG_SZ, (const BYTE *)norm, (DWORD)((vx_wcslen(norm) + 1) * sizeof(WCHAR)));
        RegCloseKey(k);
    }
    if (!r) logf(L"programs VistaExt runs are now told: %s (%s); programs with their own setting keep it", label, norm);
    unlock();
    return (int)r;
}

void set_setups(BOOL on)
{
    set_dword(L"Setups", on);
    logw(on ? L"setup programs are told the chosen Windows version too"
            : L"setup programs see the real Windows version unless they need VistaExt");
}

void set_reports(BOOL on)
{
    set_dword(L"Reports", on);
    logw(on ? L"automatic error reports are on" : L"automatic error reports are off");
}

void set_auto(BOOL on)
{
    set_dword(L"Auto", on);
    logw(on ? L"automatic registration is on" : L"automatic registration is off");
}

void set_gpu(BOOL on)
{
    set_dword(L"EnableGpu", on);
    logw(on ? L"Chromium hardware GPU acceleration is on" : L"Chromium hardware GPU acceleration is off");
}

int reset_defaults(void)
{
    HKEY k;
    int failed = 0;
    BOOL was_off = !vxp_enabled();
    lock();
    vxp_restore_all(log_cb, NULL, &failed);
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, KEY_ALL_ACCESS | VX_REG_VIEW, &k)) {
        RegDeleteTreeW(k, L"Layers");
        RegDeleteTreeW(k, L"Meta");
        RegCloseKey(k);
    }
    set_dword(L"Auto", 1);
    set_dword(L"Setups", 0);
    set_dword(L"Reports", 1);
    set_dword(L"EnableGpu", 0);
    unlock();
    /* If VistaExt was disabled (DLLs moved into System32\VistaExt.off), run
     * do_switch(TRUE, FALSE) to move the DLLs back and restore shell/MSI links
     * instead of only flipping Enabled=1 in the registry. */
    if (was_off) do_switch(TRUE, FALSE);
    else {
        set_dword(L"Enabled", 1);
        vxp_redists(TRUE);                          /* (vxp_restore_all took vxrun away from Microsoft's setups, too) */
    }
    set_version(L"WIN10");
    set_dword(L"AutoScanned", 0);                   /* the service looks at every installed program again (scan_if_due) */
    logw(L"settings and registered programs reset to defaults");
    return failed;
}

void status_text(WCHAR *out, SIZE_T cch)
{
    WCHAR v[64] = L"", norm[40] = L"", buf[512];
    const WCHAR *label = L"This Windows' own version";
    DWORD su, gpu;
    if (!out || !cch) return;
    if (vx_global_version(v, 64)) valid_version(v, &label, norm, 40);
    su = vx_setting(L"Setups", 0);
    gpu = vx_setting(L"EnableGpu", 0);
    wsprintfW(buf, L"enabled=%d\nauto=%d\ngpu=%d\nversion=%s\nlabel=%s\nsetups=%d\nreports=%d\nrestart=%d\nwaiting=%d\n",
              vxp_enabled() ? 1 : 0, auto_on() ? 1 : 0, gpu ? 1 : 0, norm[0] ? norm : L"REAL", label,
              su ? 1 : 0, reports_on() ? 1 : 0, restart_needed() ? 1 : 0, list_count(VX_REG_PATCHED_LIST));
    vx_wcscpyn(out, buf, cch);
}
