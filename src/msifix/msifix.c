/* msifix - make modern .msi installer packages install on Vista, 7 and 8.
 *
 * Looks at the package first, read-only. Nothing to fix: it is installed as
 * it is, exactly as without VistaExt. Otherwise it works on a copy:
 *  1. Install checks such as "VersionNT >= 603" (needs Windows 8.1) are
 *     lowered to the Windows version this PC runs.
 *  2. On Vista only (Windows Installer 4.5): packages marked as needing
 *     Windows Installer 5.0 are re-marked 4.5, and the 5.0-only tables and
 *     actions are removed (service settings, extended permissions, shortcut
 *     properties). The tool lists anything it removes.
 *  3. Custom action DLLs stored inside the package are patched like
 *     programs, so they can use VistaExt too.
 * Then, with /install, the fixed copy is installed with msiexec. */
#include "../vxpatch/patchlib.h"
#include "../common/console.h"
#include "../common/diag.h"
#include "msix.h"
#include <msi.h>
#include <msiquery.h>
#include <shlobj.h>
#include <sddl.h>
#include <aclapi.h>
#include <stdarg.h>

#ifndef PID_TEMPLATE
#define PID_TEMPLATE  7
#endif
#ifndef PID_REVNUMBER
#define PID_REVNUMBER 9
#endif
#ifndef PID_PAGECOUNT
#define PID_PAGECOUNT 14
#endif
#ifndef VT_I4
#define VT_I4 3
#endif

/* Properties a package fills with Windows' build number itself (AppSearch +
 * RegLocator on "Windows NT\CurrentVersion" CurrentBuild[Number]), such as
 * Epic Games' WINDOWSBUILDNUM: compared like WindowsBuild. */
#define MAXPROPS 16
#define PREPARED 100        /* /prepare: a fixed copy was made (src/mvx/mvx.c) */
static WCHAR g_buildprops[MAXPROPS][72];
static int g_nbuildprops;
static WCHAR g_majorprops[MAXPROPS][72];
static int g_nmajorprops;

static DWORD g_nt;        /* VersionNT of this PC, e.g. 600 or 601 */
static DWORD g_build;     /* WindowsBuild, e.g. 6002 or 7601 */
static BOOL  g_vista;
static BOOL  g_gui;       /* no console: report problems in a message box */
static BOOL  g_look;      /* only count what needs fixing (the package is open read-only) */

static BOOL  g_quiet;     /* /prepare: only the path of the copy is written */

void say(const WCHAR *fmt, ...)
{
    WCHAR buf[1100];
    va_list ap;
    if (g_quiet) return;
    va_start(ap, fmt);
    wvsprintfW(buf, fmt, ap);
    va_end(ap);
    con_write(buf);
}

static int fail(int code, const WCHAR *what)
{
    if (g_gui) MessageBoxW(NULL, what, L"VistaExt - installing a package", MB_ICONERROR);
    return code;
}

/* ---- condition rewriting --------------------------------------------------- */
static BOOL is_word(WCHAR c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; }

static void put(WCHAR *out, SIZE_T *o, SIZE_T cch, const WCHAR *s, SIZE_T n)
{
    while (n--) {
        if (*o + 1 < cch) out[*o] = *s++;
        (*o)++;                             /* (counts on when full: see rewrite) */
    }
}

/* Is the comparison at in[pos] negated, by a NOT right before it or on a
 * bracketed group around it? Then it must stay as it is: lowering
 * "NOT (VersionNT >= 1000)" would turn a pass on this PC into a fail. */
static BOOL negated(const WCHAR *in, SIZE_T pos)
{
    BOOL stack[32], pending = FALSE;
    int depth = 0, over = 0;
    SIZE_T i = 0;
    while (i < pos) {
        WCHAR c = in[i];
        if (c == '"') {                                 /* quoted text */
            for (i++; i < pos && in[i] != '"'; i++) ;
            i++;
            pending = FALSE;
        } else if (c == '(') {
            BOOL cur = depth ? stack[depth - 1] : FALSE;
            if (depth < 32) stack[depth++] = cur != pending; else over++;
            pending = FALSE;
            i++;
        } else if (c == ')') {
            if (over) over--; else if (depth) depth--;
            pending = FALSE;
            i++;
        } else if (is_word(c)) {
            SIZE_T st = i;
            while (i < pos && is_word(in[i])) i++;
            if (i - st == 3 && !vx_wcsnicmp(in + st, L"NOT", 3)) pending = !pending;
            else pending = FALSE;
        } else i++;
    }
    return (depth ? stack[depth - 1] : FALSE) != pending;
}

static BOOL parse_num(const WCHAR *in, SIZE_T n, SIZE_T *pos, DWORD *out_num)
{
    SIZE_T j = *pos, k;
    DWORD num = 0;
    BOOL quoted = j < n && in[j] == '"';
    if (quoted) {
        j++;
        if (j < n && in[j] == '#') j++; /* MSI RegLocator formats REG_DWORD as "#10" */
    }
    k = j;
    while (k < n && in[k] >= '0' && in[k] <= '9' && k - j < 9) num = num * 10 + (DWORD)(in[k++] - '0');
    if (k == j || (quoted ? (k >= n || in[k] != '"') : (k < n && is_word(in[k])))) return FALSE;
    if (quoted) k++;
    *pos = k;
    *out_num = num;
    return TRUE;
}

static BOOL match_prop_at(const WCHAR *in, SIZE_T n, SIZE_T pos, const WCHAR **props, const DWORD *limits,
                          const BOOL *is_major, int np, SIZE_T *out_len, DWORD *out_limit, BOOL *out_major)
{
    int p;
    if (pos > 0 && is_word(in[pos - 1])) return FALSE;
    for (p = 0; p < np; p++) {
        SIZE_T pl = vx_wcslen(props[p]);
        if (pos + pl <= n && !vx_wcsnicmp(in + pos, props[p], pl) && (pos + pl == n || !is_word(in[pos + pl]))) {
            *out_len = pl;
            *out_limit = limits[p];
            *out_major = is_major[p];
            return TRUE;
        }
    }
    return FALSE;
}

/* Rewrites version checks for VersionNT, VersionNT64, WindowsBuild, and
 * RegLocator build/major-version properties when the required threshold is
 * newer than this PC. Handles:
 *   - forward:  <prop> >= N, <prop> > N, <prop> = N (when not negated)
 *   - reversed: N <= <prop>, N < <prop>, N = <prop> (when not negated)
 *   - negated:  NOT (<prop> < N), NOT (<prop> <= N), NOT (N > <prop>), NOT (N >= <prop>)
 * Because CurrentMajorVersionNumber does not exist on Vista/7/8.1 (AppSearch
 * leaves the property undefined), matched major-version clauses are rewritten
 * to VersionNT >= <g_nt> (or VersionNT < <g_nt> when negated).
 * Returns the number of changes (0 if the rewritten expression overflows cch). */
static int rewrite(const WCHAR *in, WCHAR *out, SIZE_T cch)
{
    const WCHAR *props[3 + MAXPROPS * 2];
    DWORD limits[3 + MAXPROPS * 2];
    BOOL is_major[3 + MAXPROPS * 2];
    int np = 0, m;
    SIZE_T i = 0, o = 0, n = vx_wcslen(in);
    int changes = 0;
    props[np] = L"VersionNT64";  limits[np] = g_nt;        is_major[np++] = FALSE;
    props[np] = L"VersionNT";    limits[np] = g_nt;        is_major[np++] = FALSE;
    props[np] = L"WindowsBuild"; limits[np] = g_build;     is_major[np++] = FALSE;
    for (m = 0; m < g_nbuildprops; m++) { props[np] = g_buildprops[m]; limits[np] = g_build;    is_major[np++] = FALSE; }
    for (m = 0; m < g_nmajorprops; m++) { props[np] = g_majorprops[m]; limits[np] = g_nt / 100; is_major[np++] = TRUE;  }

    while (i < n) {
        int matched = 0;
        BOOL neg = negated(in, i), maj = FALSE;
        SIZE_T pl = 0, j, k;
        DWORD limit = 0, num = 0;
        WCHAR numtxt[16];

        /* Form A: <prop> <op> <num> */
        if (match_prop_at(in, n, i, props, limits, is_major, np, &pl, &limit, &maj)) {
            int op = 0; /* 1:>=, 2:>, 3:=, 4:<, 5:<= */
            j = i + pl;
            while (j < n && in[j] == ' ') j++;
            if (j + 1 < n && in[j] == '>' && in[j + 1] == '=') { op = 1; j += 2; }
            else if (j < n && in[j] == '>' && (j + 1 >= n || in[j + 1] != '<')) { op = 2; j++; }
            else if (j < n && in[j] == '=') { op = 3; j++; }
            else if (j + 1 < n && in[j] == '<' && in[j + 1] == '=') { op = 5; j += 2; }
            else if (j < n && in[j] == '<' && (j + 1 >= n || in[j + 1] != '>')) { op = 4; j++; }
            if (op) {
                while (j < n && in[j] == ' ') j++;
                k = j;
                if (parse_num(in, n, &k, &num)) {
                    if (!neg && (op == 1 || op == 2 || op == 3)) {
                        if (num > limit || (num == limit && op == 2)) {
                            if (maj) {
                                put(out, &o, cch, L"VersionNT >= ", 13);
                                wsprintfW(numtxt, L"%u", g_nt);
                            } else {
                                put(out, &o, cch, in + i, pl);
                                put(out, &o, cch, L" >= ", 4);
                                wsprintfW(numtxt, L"%u", limit);
                            }
                            put(out, &o, cch, numtxt, vx_wcslen(numtxt));
                            i = k; matched = 1; changes++;
                        }
                    } else if (neg && (op == 4 || op == 5)) {
                        /* NOT (VersionNT < 1000) -> NOT (VersionNT < 600) so it evaluates TRUE here */
                        if (num > limit || (num == limit && op == 5)) {
                            if (maj) {
                                put(out, &o, cch, L"VersionNT < ", 12);
                                wsprintfW(numtxt, L"%u", g_nt);
                            } else {
                                put(out, &o, cch, in + i, pl);
                                put(out, &o, cch, L" < ", 3);
                                wsprintfW(numtxt, L"%u", limit);
                            }
                            put(out, &o, cch, numtxt, vx_wcslen(numtxt));
                            i = k; matched = 1; changes++;
                        }
                    }
                }
            }
        }

        /* Form B: <num> <op> <prop> (reversed comparison) */
        if (!matched && (!i || !is_word(in[i - 1])) && ((in[i] >= '0' && in[i] <= '9') || in[i] == '"')) {
            k = i;
            if (parse_num(in, n, &k, &num)) {
                int op = 0; /* 1:<=, 2:<, 3:=, 4:>, 5:>= */
                j = k;
                while (j < n && in[j] == ' ') j++;
                if (j + 1 < n && in[j] == '<' && in[j + 1] == '=') { op = 1; j += 2; }
                else if (j < n && in[j] == '<' && (j + 1 >= n || in[j + 1] != '>')) { op = 2; j++; }
                else if (j < n && in[j] == '=') { op = 3; j++; }
                else if (j + 1 < n && in[j] == '>' && in[j + 1] == '=') { op = 5; j += 2; }
                else if (j < n && in[j] == '>' && (j + 1 >= n || in[j + 1] != '<')) { op = 4; j++; }
                if (op) {
                    while (j < n && in[j] == ' ') j++;
                    if (match_prop_at(in, n, j, props, limits, is_major, np, &pl, &limit, &maj)) {
                        if (!neg && (op == 1 || op == 2 || op == 3)) {
                            if (num > limit || (num == limit && op == 2)) {
                                if (maj) {
                                    wsprintfW(numtxt, L"%u", g_nt);
                                    put(out, &o, cch, numtxt, vx_wcslen(numtxt));
                                    put(out, &o, cch, L" <= VersionNT", 13);
                                } else {
                                    wsprintfW(numtxt, L"%u", limit);
                                    put(out, &o, cch, numtxt, vx_wcslen(numtxt));
                                    put(out, &o, cch, L" <= ", 4);
                                    put(out, &o, cch, in + j, pl);
                                }
                                i = j + pl; matched = 1; changes++;
                            }
                        } else if (neg && (op == 4 || op == 5)) {
                            if (num > limit || (num == limit && op == 5)) {
                                if (maj) {
                                    wsprintfW(numtxt, L"%u", g_nt);
                                    put(out, &o, cch, numtxt, vx_wcslen(numtxt));
                                    put(out, &o, cch, L" > VersionNT", 12);
                                } else {
                                    wsprintfW(numtxt, L"%u", limit);
                                    put(out, &o, cch, numtxt, vx_wcslen(numtxt));
                                    put(out, &o, cch, L" > ", 3);
                                    put(out, &o, cch, in + j, pl);
                                }
                                i = j + pl; matched = 1; changes++;
                            }
                        }
                    }
                }
            }
        }

        if (!matched) put(out, &o, cch, in + i++, 1);
    }
    if (o >= cch) { out[0] = 0; return 0; }
    out[o] = 0;
    return changes;
}

/* ---- MSI helpers ------------------------------------------------------------ */
static BOOL has_table(MSIHANDLE db, const WCHAR *t)
{
    return MsiDatabaseIsTablePersistentW(db, t) == MSICONDITION_TRUE;
}

static UINT exec(MSIHANDLE db, const WCHAR *sql, MSIHANDLE params)
{
    MSIHANDLE v;
    UINT r = MsiDatabaseOpenViewW(db, sql, &v);
    if (r) return r;
    r = MsiViewExecute(v, params);
    MsiViewClose(v);
    MsiCloseHandle(v);
    return r;
}

static BOOL get_str(MSIHANDLE rec, UINT f, WCHAR *buf, DWORD cch)
{
    DWORD n = cch;
    buf[0] = 0;
    return MsiRecordGetStringW(rec, f, buf, &n) == ERROR_SUCCESS;
}

static int column_index(MSIHANDLE view, const WCHAR *name)
{
    MSIHANDLE cols;
    UINT i, n;
    int idx = 0;
    WCHAR buf[72];
    if (MsiViewGetColumnInfo(view, MSICOLINFO_NAMES, &cols)) return 0;
    n = MsiRecordGetFieldCount(cols);
    for (i = 1; i <= n && !idx; i++)
        if (get_str(cols, i, buf, 72) && !vx_wcsicmp(buf, name)) idx = (int)i;
    MsiCloseHandle(cols);
    return idx;
}

static BOOL ends_with_i(const WCHAR *s, const WCHAR *suf)
{
    SIZE_T a = vx_wcslen(s), b = vx_wcslen(suf);
    return a >= b && !vx_wcsicmp(s + a - b, suf);
}

static void find_build_props(MSIHANDLE db)
{
    MSIHANDLE v, rec;
    WCHAR prop[72], key[260], name[72];
    g_nbuildprops = 0;
    g_nmajorprops = 0;
    if (!has_table(db, L"AppSearch") || !has_table(db, L"RegLocator")) return;
    if (MsiDatabaseOpenViewW(db, L"SELECT `AppSearch`.`Property`, `RegLocator`.`Key`, `RegLocator`.`Name` "
                                 L"FROM `AppSearch`, `RegLocator` WHERE `AppSearch`.`Signature_` = `RegLocator`.`Signature_`", &v))
        return;
    if (!MsiViewExecute(v, 0)) {
        while (!MsiViewFetch(v, &rec)) {
            if (get_str(rec, 1, prop, 72) && get_str(rec, 2, key, 260) && get_str(rec, 3, name, 72) &&
                ends_with_i(key, L"Windows NT\\CurrentVersion")) {
                if (g_nbuildprops < MAXPROPS && (!vx_wcsicmp(name, L"CurrentBuild") || !vx_wcsicmp(name, L"CurrentBuildNumber"))) {
                    vx_wcscpyn(g_buildprops[g_nbuildprops++], prop, 72);
                    if (!g_look) say(L"  %s holds the Windows build number: its checks are lowered too\r\n", prop);
                } else if (g_nmajorprops < MAXPROPS && !vx_wcsicmp(name, L"CurrentMajorVersionNumber")) {
                    vx_wcscpyn(g_majorprops[g_nmajorprops++], prop, 72);
                    if (!g_look) say(L"  %s holds the Windows major version: its checks are lowered too\r\n", prop);
                }
            }
            MsiCloseHandle(rec);
        }
    }
    MsiViewClose(v);
    MsiCloseHandle(v);
}

/* LaunchCondition: the condition is the table's key, so rows are replaced. */
static int fix_launch_conditions(MSIHANDLE db)
{
    struct { WCHAR old[1024], neu[1024], desc[1024]; } *rows;
    MSIHANDLE v, rec;
    int n = 0, i, total = 0;
    if (!has_table(db, L"LaunchCondition")) return 0;
    rows = HeapAlloc(GetProcessHeap(), 0, sizeof(*rows) * 64);
    if (!rows) return 0;
    if (!MsiDatabaseOpenViewW(db, L"SELECT `Condition`, `Description` FROM `LaunchCondition`", &v)) {
        MsiViewExecute(v, 0);
        while (n < 64 && !MsiViewFetch(v, &rec)) {
            /* a condition too long to read whole is left alone: a cut-off
             * copy would not match the row to replace */
            if (get_str(rec, 1, rows[n].old, 1024) && get_str(rec, 2, rows[n].desc, 1024) &&
                rewrite(rows[n].old, rows[n].neu, 1024)) n++;
            MsiCloseHandle(rec);
        }
        MsiViewClose(v);
        MsiCloseHandle(v);
    }
    if (g_look) total = n;
    for (i = 0; i < n && !g_look; i++) {
        MSIHANDLE p = MsiCreateRecord(2);
        MsiRecordSetStringW(p, 1, rows[i].old);
        if (!exec(db, L"DELETE FROM `LaunchCondition` WHERE `Condition` = ?", p)) {
            MsiRecordSetStringW(p, 1, rows[i].neu);
            MsiRecordSetStringW(p, 2, rows[i].desc);
            if (!exec(db, L"INSERT INTO `LaunchCondition` (`Condition`, `Description`) VALUES (?, ?)", p)) {
                say(L"  install check: \"%s\"\r\n            now: \"%s\"\r\n", rows[i].old, rows[i].neu);
                total++;
            }
        }
        MsiCloseHandle(p);
    }
    HeapFree(GetProcessHeap(), 0, rows);
    return total;
}

/* Tables whose Condition column is not part of the key: update in place. */
static int fix_conditions_in(MSIHANDLE db, const WCHAR *table)
{
    WCHAR sql[128], *old, *neu;
    MSIHANDLE v, rec;
    int idx, total = 0;
    if (!has_table(db, table)) return 0;
    wsprintfW(sql, L"SELECT * FROM `%s`", table);
    if (MsiDatabaseOpenViewW(db, sql, &v)) return 0;
    old = HeapAlloc(GetProcessHeap(), 0, 2 * 4096 * sizeof(WCHAR));
    neu = old + 4096;
    if (old && (idx = column_index(v, L"Condition")) && !MsiViewExecute(v, 0)) {
        while (!MsiViewFetch(v, &rec)) {
            if (get_str(rec, (UINT)idx, old, 4096) && rewrite(old, neu, 4096)) {
                MsiRecordSetStringW(rec, (UINT)idx, neu);
                if (g_look || !MsiViewModify(v, MSIMODIFY_UPDATE, rec)) total++;
            }
            MsiCloseHandle(rec);
        }
    }
    if (old) HeapFree(GetProcessHeap(), 0, old);
    MsiViewClose(v);
    MsiCloseHandle(v);
    if (total && !g_look) say(L"  %s: %d condition(s) lowered to this Windows version\r\n", table, total);
    return total;
}

/* Windows Installer 5.0 additions that 4.5 (Vista) cannot handle. */
static int drop_msi5(MSIHANDLE db)
{
    static const struct { const WCHAR *table, *what; } t5[] = {
        { L"MsiLockPermissionsEx", L"extended file/registry permissions (SDDL)" },
        { L"MsiServiceConfig", L"extra service settings (delayed start etc.)" },
        { L"MsiServiceConfigFailureActions", L"service recovery actions" },
        { L"MsiShortcutProperty", L"shortcut properties (taskbar app IDs)" },
    };
    WCHAR sql[128];
    int i, n = 0;
    for (i = 0; i < 4; i++) {
        if (!has_table(db, t5[i].table)) continue;
        if (g_look) { n++; continue; }
        wsprintfW(sql, L"DROP TABLE `%s`", t5[i].table);
        if (!exec(db, sql, 0)) {
            say(L"  removed %s (Windows Installer 5.0 only): %s\r\n", t5[i].table, t5[i].what);
            n++;
        }
    }
    if (!g_look && has_table(db, L"InstallExecuteSequence"))   /* the 5.0 action that reads MsiServiceConfig */
        exec(db, L"DELETE FROM `InstallExecuteSequence` WHERE `Action` = 'MsiConfigureServices'", 0);
    return n;
}

static int fix_summary(MSIHANDLE db, BOOL *arm)
{
    MSIHANDLE si;
    UINT type;
    INT ival = 0;
    FILETIME ft;
    WCHAR tmpl[128];
    DWORD n = 128;
    BOOL lower;
    *arm = FALSE;
    /* Read-only first. Windows Installer rewrites the summary stream on commit
     * once it has been opened for writing, even if nothing was set, and then
     * drops properties (seen on Windows 7: the schema became 0). So it is
     * opened for writing only when it really changes. */
    if (MsiGetSummaryInformationW(db, NULL, 0, &si)) return 0;
    if (!MsiSummaryInfoGetPropertyW(si, PID_TEMPLATE, &type, &ival, &ft, tmpl, &n)) {
        WCHAR *p;
        for (p = tmpl; *p; p++) if (!vx_wcsnicmp(p, L"Arm", 3)) *arm = TRUE;
    }
    n = 0;
    lower = g_vista && !MsiSummaryInfoGetPropertyW(si, PID_PAGECOUNT, &type, &ival, &ft, NULL, &n) && ival > 405;
    MsiCloseHandle(si);
    if (g_look) return lower;
    if (!lower || MsiGetSummaryInformationW(db, NULL, 1, &si)) return 0;
    say(L"  package asks for Windows Installer %d.%d; Vista has 4.5, marked as 4.5\r\n", ival / 100, ival % 100 / 10);
    MsiSummaryInfoSetPropertyW(si, PID_PAGECOUNT, VT_I4, 405, NULL, NULL);
    MsiSummaryInfoPersist(si);
    MsiCloseHandle(si);
    return 1;
}

/* Custom action DLLs/EXEs in the Binary table. Patched ones are collected
 * first and written back after the scan, so rows are not changed while the
 * view is being read. */
#define MAXBIN 64
static WCHAR names[MAXBIN][80], files[MAXBIN][MAX_PATH];
static int g_nbin;

/* The temp files must exist until the package is saved: Windows Installer
 * may read a stream's file only when it commits. */
static void cleanup_binaries(void)
{
    int i;
    for (i = 0; i < g_nbin; i++) DeleteFileW(files[i]);
    g_nbin = 0;
}

/* Is this Binary row run as a program by a custom action (base type 2: an
 * .exe stored in the Binary table; Microsoft Learn, "Custom Action Types")?
 * Windows Installer's service writes it to Windows\Installer\MSI<n>.tmp and
 * starts it there itself, so nothing of VistaExt's sees it start. */
static BOOL exe_action(MSIHANDLE db, const WCHAR *name)
{
    MSIHANDLE v, rec, p;
    BOOL yes = FALSE;
    if (!has_table(db, L"CustomAction")) return FALSE;
    if (MsiDatabaseOpenViewW(db, L"SELECT `Type` FROM `CustomAction` WHERE `Source` = ?", &v)) return FALSE;
    p = MsiCreateRecord(1);
    MsiRecordSetStringW(p, 1, name);
    if (!MsiViewExecute(v, p))
        while (!yes && !MsiViewFetch(v, &rec)) {
            int t = MsiRecordGetInteger(rec, 1);
            yes = t != MSI_NULL_INTEGER && (t & 0x3F) == 2;
            MsiCloseHandle(rec);
        }
    MsiCloseHandle(p);
    MsiViewClose(v);
    MsiCloseHandle(v);
    return yes;
}

static int fix_binaries(MSIHANDLE db)
{
    MSIHANDLE v, rec;
    WCHAR tmpdir[MAX_PATH], tmp[MAX_PATH];
    int n = 0, i, total = 0;
    if (!has_table(db, L"Binary")) return 0;
    GetTempPathW(MAX_PATH, tmpdir);
    if (MsiDatabaseOpenViewW(db, L"SELECT `Name`, `Data` FROM `Binary`", &v)) return 0;
    if (!MsiViewExecute(v, 0)) {
        while (n < MAXBIN && !MsiViewFetch(v, &rec)) {
            UINT size = MsiRecordDataSize(rec, 2);
            DWORD got;
            BYTE *buf = size != (UINT)MSI_NULL_INTEGER && size >= 64 && size < (256u * 1024u * 1024u)
                        ? HeapAlloc(GetProcessHeap(), 0, size) : NULL;
            get_str(rec, 1, names[n], 80);
            if (buf) {
                got = size;
                if (!MsiRecordReadStream(rec, 2, (char *)buf, &got) && got == size && buf[0] == 'M' && buf[1] == 'Z' &&
                    GetTempFileNameW(tmpdir, L"vxb", 0, tmp)) {
                    HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
                    DWORD put;
                    BOOL ok = h != INVALID_HANDLE_VALUE && WriteFile(h, buf, size, &put, NULL) && put == size;
                    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
                    int pr = ok ? vxp_process_file(tmp, (g_look ? VXP_DRYRUN : VXP_REWRITE) | VXP_QUIET, NULL, NULL, NULL) : -1;
                    if (!pr && exe_action(db, names[n]) && vxp_omaha_setup(tmp))
                        pr = vxp_process_file(tmp, (g_look ? VXP_DRYRUN : VXP_REWRITE) | VXP_FORCE | VXP_QUIET, NULL, NULL, NULL);
                    if (pr == 1) {
                        vx_wcscpyn(files[n], tmp, MAX_PATH);
                        n++;
                    } else DeleteFileW(tmp);
                }
                HeapFree(GetProcessHeap(), 0, buf);
            }
            MsiCloseHandle(rec);
        }
    }
    MsiViewClose(v);
    MsiCloseHandle(v);
    g_nbin = n;
    if (g_look) { cleanup_binaries(); return n; }

    for (i = 0; i < n; i++) {
        MSIHANDLE p = MsiCreateRecord(2), one;
        UINT r = 1;
        MsiRecordSetStringW(p, 1, names[i]);
        /* 1st choice: update the row in place through a one-row view */
        if (!MsiDatabaseOpenViewW(db, L"SELECT * FROM `Binary` WHERE `Name` = ?", &one)) {
            if (!MsiViewExecute(one, p) && !MsiViewFetch(one, &rec)) {
                r = MsiRecordSetStreamW(rec, 2, files[i]);
                if (!r) r = MsiViewModify(one, MSIMODIFY_UPDATE, rec);
                MsiCloseHandle(rec);
            }
            MsiViewClose(one);
            MsiCloseHandle(one);
        }
        if (r) {   /* 2nd choice: delete and insert */
            r = exec(db, L"DELETE FROM `Binary` WHERE `Name` = ?", p);
            if (!r) r = MsiRecordSetStreamW(p, 2, files[i]);
            if (!r) r = exec(db, L"INSERT INTO `Binary` (`Name`, `Data`) VALUES (?, ?)", p);
        }
        if (!r) { say(L"  custom action %s: patched to use VistaExt\r\n", names[i]); total++; }
        else say(L"  custom action %s: could not update it (error %u)\r\n", names[i], r);
        MsiCloseHandle(p);
    }
    return total;
}

/* everything that may need fixing; with g_look: only how much */
static int fix_package(MSIHANDLE db, BOOL all, BOOL bins, BOOL chainer, BOOL *arm)
{
    int changes = fix_summary(db, arm), lowered;
    if (*arm) return 0;
    if (g_vista) changes += drop_msi5(db);
    find_build_props(db);
    lowered = fix_launch_conditions(db);
    changes += lowered;
    /* An embedded chainer (Windows Installer 4.5) runs more installers in
     * the same transaction after this one; when one of them fails, all
     * is rolled back. In a package made for newer Windows they are made
     * for it too (Epic Games: EOS and GameInput), so the chainer goes and
     * the program itself installs. */
    if (!g_look && lowered && chainer && has_table(db, L"MsiEmbeddedChainer") &&
        !exec(db, L"DROP TABLE `MsiEmbeddedChainer`", 0)) {
        say(L"  removed the embedded chainer (it installs extra packages made for newer Windows;\r\n"
                  L"  use /keepchainer to keep it)\r\n");
        changes++;
    }
    if (all) {
        changes += fix_conditions_in(db, L"InstallExecuteSequence");
        changes += fix_conditions_in(db, L"InstallUISequence");
        changes += fix_conditions_in(db, L"Component");
        changes += fix_conditions_in(db, L"Condition");
    }
    if (bins) changes += fix_binaries(db);
    return changes;
}

/* Are files of the package next to it, not inside? (Media table: a cabinet
 * inside has a name that starts with "#"; no cabinet: plain files) */
static BOOL has_outside_files(MSIHANDLE db)
{
    MSIHANDLE v, rec;
    WCHAR cab[260];
    BOOL r = FALSE;
    if (!has_table(db, L"Media") || !has_table(db, L"File")) return FALSE;
    if (MsiDatabaseOpenViewW(db, L"SELECT `Cabinet` FROM `Media`", &v)) return FALSE;
    if (!MsiViewExecute(v, 0))
        while (!r && !MsiViewFetch(v, &rec)) {
            r = !get_str(rec, 1, cab, 260) || cab[0] != '#';
            MsiCloseHandle(rec);
        }
    MsiViewClose(v);
    MsiCloseHandle(v);
    return r;
}

/* ---- where the fixed copy is kept -------------------------------------------- */
/* (what a program with administrator rights makes belongs to the group
 * Administrators, not to the user; nobody else can give that owner away) */
static BOOL owned_by_me(const WCHAR *dir)
{
    BYTE buf[256];
    TOKEN_USER *me = (TOKEN_USER *)buf;
    PSID owner;
    PSECURITY_DESCRIPTOR sd = NULL;
    HANDLE t;
    DWORD n;
    DWORD a = GetFileAttributesW(dir);
    BOOL r = FALSE;
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY) || (a & FILE_ATTRIBUTE_REPARSE_POINT)) return FALSE;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return FALSE;
    if (GetTokenInformation(t, TokenUser, me, sizeof(buf), &n) &&
        !GetNamedSecurityInfoW((WCHAR *)dir, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner, NULL, NULL, NULL, &sd)) {
        r = owner && (EqualSid(owner, me->User.Sid) || IsWellKnownSid(owner, WinBuiltinAdministratorsSid) ||
                      IsWellKnownSid(owner, WinLocalSystemSid));
        LocalFree(sd);
    }
    CloseHandle(t);
    return r;
}

/* may this process write into it? (made by a setup with administrator rights, it is not for an ordinary start) */
static BOOL can_write(const WCHAR *dir)
{
    WCHAR f[MAX_PATH + 40];
    HANDLE h;
    wsprintfW(f, L"%s\\~vx%u.tmp", dir, GetCurrentProcessId());
    h = CreateFileW(f, GENERIC_WRITE | DELETE, 0, NULL, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    CloseHandle(h);
    return TRUE;
}

/* Windows Installer needs the package again for repairs, updates and some
 * uninstalls, so it is kept in ProgramData, not in TEMP: a folder for each
 * package (its package code), so that two called setup.msi do not replace
 * each other. Only its owner, administrators and SYSTEM can change what is
 * in it: it is installed with administrator rights. */
static BOOL package_folder(MSIHANDLE db, WCHAR *out)
{
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, FALSE };
    WCHAR code[64] = L"", base[MAX_PATH];
    MSIHANDLE si;
    UINT type;
    INT iv;
    FILETIME ft;
    DWORD n = 64;
    BOOL ok = FALSE;
    int i;
    if (!MsiGetSummaryInformationW(db, NULL, 0, &si)) {
        if (MsiSummaryInfoGetPropertyW(si, PID_REVNUMBER, &type, &iv, &ft, code, &n)) code[0] = 0;
        MsiCloseHandle(si);
    }
    for (i = 0; code[i]; i++)                        /* "{GUID}": nothing else goes into a path */
        if (!is_word(code[i]) && code[i] != '{' && code[i] != '}' && code[i] != '-') break;
    code[i < 38 ? i : 38] = 0;
    if (!code[0]) vx_wcscpyn(code, L"package", 64);
    if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, base)) return FALSE;
    vx_wcscatn(base, L"\\VistaExt", MAX_PATH);
    CreateDirectoryW(base, NULL);                    /* (both exist already: the service makes them) */
    vx_wcscatn(base, L"\\Packages", MAX_PATH);
    CreateDirectoryW(base, NULL);
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;OW)(A;OICI;FRFX;;;BU)", SDDL_REVISION_1,
            &sa.lpSecurityDescriptor, NULL)) return FALSE;
    for (i = 0; i < 10 && !ok; i++) {
        if (i) wsprintfW(out, L"%s\\%s-%d", base, code, i);
        else wsprintfW(out, L"%s\\%s", base, code);
        ok = CreateDirectoryW(out, &sa) || (owned_by_me(out) && can_write(out));
    }
    LocalFree(sa.lpSecurityDescriptor);
    return ok;
}

static const WCHAR *msi_reason(DWORD code)
{
    switch (code) {
    case 1601: return L"The Windows Installer service could not be reached. Restart Windows and try again.";
    case 1603: return L"The package stopped with an error of its own. Restart Windows and try again; if it stops again, the "
                      L"program probably needs something this Windows does not have.";
    case 1618: return L"Another installation is still running. Wait until it is finished, then try again.";
    case 1619: case 1620: return L"The package could not be opened. Download it again.";
    case 1625: return L"This PC's settings do not allow this installation. Ask its administrator.";
    case 1633: return L"The package is for another kind of processor (for example 64-bit on a 32-bit Windows). Look for the "
                      L"version for this PC.";
    case 1638: return L"Another version of this program is installed. Uninstall it in Programs and Features first.";
    }
    return L"Restart Windows and try again.";
}

static void usage(void)
{
    con_write(
L"VistaExt msifix - install modern .msi packages on Windows Vista, 7, 8 and 8.1\r\n"
L"\r\n"
L"  msifix [options] <package.msi> [fixed.msi]\r\n"
L"\r\n"
L"  /install     fix a copy and install it straight away (the copy is\r\n"
L"               kept in ProgramData\\VistaExt\\Packages for repairs, or\r\n"
L"               next to the package if that has files beside it)\r\n"
L"  /prepare     the same without installing: prints the copy's path and ends\r\n"
L"               with 100, or with 0 if the package needs no change\r\n"
L"  /all         also lower version checks inside the install steps,\r\n"
L"               components and features (not just the up-front check)\r\n"
L"  /nobinaries  leave custom action DLLs unchanged\r\n"
L"  /keepchainer keep an embedded chainer (extra installers run after this one)\r\n"
L"  /with ...    with /install: the rest goes to Windows Installer (/qn PROP=1)\r\n"
L"\r\n"
L"  msifix /package <file.msix> [/quiet] [/unknownsigner]\r\n"
L"  msifix /removepackage <name of the package> [/quiet]\r\n"
L"               the same for Windows 10's packages (.msix, .appx, bundles)\r\n"
L"\r\n"
L"The original package is never changed. Without a second name the fixed\r\n"
L"copy is saved next to it as <name>.fixed.msi.\r\n");
}

/* Windows Installer's own log of this installation, for an error report
 * (vxauto/reports.c); "" while those are switched off. In the user's Temp
 * folder; a report keeps its end, the file itself goes in any case. */
static void log_name(WCHAR *out)
{
    DWORD n;
    out[0] = 0;
    if (!vx_setting(L"Reports", 1) || !(n = GetTempPathW(MAX_PATH, out)) || n > MAX_PATH - 40) { out[0] = 0; return; }
    wsprintfW(out + n, L"VistaExt-msi-%u.log", GetCurrentProcessId());
}

static void tell_failed(DWORD code, const WCHAR *log, const WCHAR *package)
{
    WCHAR req[MAX_PATH * 2 + 40], rep[64];
    wsprintfW(req, L"MSIFAIL %u %s|%s", code, log, package);
    vx_pipe_call(req, rep, 64, 15000, TRUE);
}

/* What follows /with on the command line, letter by letter: Windows Installer's own parameters (start /wait x.msi
 * /qn PROP="a b"). Read from the line itself, because the split one has lost its quotes. */
static const WCHAR *after_with(const WCHAR *p)
{
    BOOL quoted = FALSE, start = TRUE;
    for (; *p; p++) {
        if (start && !quoted && !vx_wcsnicmp(p, L"/with", 5) && (!p[5] || p[5] == ' ' || p[5] == '\t')) {
            for (p += 5; *p == ' ' || *p == '\t'; p++) ;
            return p;
        }
        if (*p == '"') quoted = !quoted;
        start = !quoted && (*p == ' ' || *p == '\t');
    }
    return p;
}

/* is one of them a switch that starts with <what> ("q": /qn, -quiet)? */
static BOOL has_switch(const WCHAR *p, const WCHAR *what)
{
    BOOL quoted = FALSE, start = TRUE;
    for (; *p; p++) {
        if (start && !quoted && (*p == '/' || *p == '-') && !vx_wcsnicmp(p + 1, what, vx_wcslen(what))) return TRUE;
        if (*p == '"') quoted = !quoted;
        start = !quoted && (*p == ' ' || *p == '\t');
    }
    return FALSE;
}

int wmain(int argc, WCHAR **argv)
{
    BOOL install = FALSE, prepare = FALSE, all = FALSE, bins = TRUE, arm = FALSE, chainer = TRUE, outside;
    const WCHAR *in = NULL, *outarg = NULL, *with = L"";
    BOOL silent;
    WCHAR src[MAX_PATH], out[MAX_PATH + 16];

    MSIHANDLE db;
    UINT r;
    int i, changes;

    HANDLE o = GetStdHandle(STD_OUTPUT_HANDLE);
    BOOL console = (o && o != INVALID_HANDLE_VALUE) || AttachConsole(ATTACH_PARENT_PROCESS);
    /* .msix and .appx: Windows 10's packages (msix.c). Also as the only argument */
    for (i = 1; i < argc; i++)
        if (!vx_wcsicmp(argv[i], L"/package") || !vx_wcsicmp(argv[i], L"/removepackage") || (i == 1 && is_package_name(argv[i])))
            return package_main(argc, argv, console);
    for (i = 1; i < argc; i++) {
        if (!vx_wcsicmp(argv[i], L"/install")) install = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/prepare")) prepare = g_quiet = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/all")) all = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/nobinaries")) bins = FALSE;
        else if (!vx_wcsicmp(argv[i], L"/keepchainer")) chainer = FALSE;
        else if (!vx_wcsicmp(argv[i], L"/with")) { with = after_with(GetCommandLineW()); break; }
        else if (argv[i][0] == '/') { usage(); return 2; }
        else if (!in) in = argv[i];
        else outarg = argv[i];
    }
    if (!in) { usage(); return 2; }
    {   /* msifix is a windowed program, so double-clicking an .msi (or the
         * right-click entry) shows no console window; problems are shown in a
         * message box instead. From a command prompt it writes to that
         * prompt's console (or wherever its output is redirected). */
        silent = has_switch(with, L"q") || has_switch(with, L"passive");      /* (nobody may be there to answer) */
        if (!console && install && !silent) g_gui = TRUE;
    }

    g_vista = (VX_OS == 600);
    {   /* this Windows' VersionNT (600 = Vista, 601 = 7, 602 = 8, 603 = 8.1) and its
         * real build number (6001 on Vista SP1, 6002 on SP2, 7601 on 7 SP1) */
        void (WINAPI *nums)(DWORD *, DWORD *, DWORD *) =
            (void (WINAPI *)(DWORD *, DWORD *, DWORD *))(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetNtVersionNumbers");
        DWORD a = 0, b = 0, build = 0;
        if (nums) nums(&a, &b, &build);
        g_nt = a == 6 ? 600 + b : VX_OS;
        g_build = a == 6 && (build & 0xFFFF) ? (build & 0xFFFF) : (VX_OS == 600) ? 6002 : (VX_OS == 601) ? 7601 : 9200;
    }

    r = GetFullPathNameW(in, MAX_PATH, src, NULL);
    if (!r || r >= MAX_PATH) { say(L"%s: bad path\r\n", in); return 2; }
    say(L"Looking at %s\r\n  for %s (VersionNT %u)\r\n", src,
              g_nt == 600 ? L"Windows Vista" : g_nt == 601 ? L"Windows 7" : g_nt == 602 ? L"Windows 8" : L"Windows 8.1", g_nt);

    /* look first, without changing or copying anything */
    if ((r = MsiOpenDatabaseW(src, MSIDBOPEN_READONLY, &db))) {
        say(L"Not a Windows Installer package, or it is damaged or in use (error %u)\r\n", r);
        return fail(2, L"This package could not be opened. It is damaged, or another program is using it.\n\n"
                       L"Close other installations and try again. If it still cannot be opened, download it again.");
    }
    g_look = TRUE;
    changes = fix_package(db, all, bins, chainer, &arm);
    g_look = FALSE;
    if (arm) {
        MsiCloseHandle(db);
        say(L"This package is for ARM processors and cannot run on this PC.\r\n");
        return fail(2, L"This package is for PCs with an ARM processor, so it cannot be installed here.\n\n"
                       L"Look for the version for x64 (64-bit) or x86 (32-bit) Windows.");
    }
    outside = has_outside_files(db);
    if (prepare && !changes) {
        MsiCloseHandle(db);
        return 0;
    }
    if (install && !changes) {
        /* nothing to fix: the original is installed (this is also what a
         * double-click on any .msi does once VistaExt is set up, so ordinary
         * packages behave exactly as before) */
        MsiCloseHandle(db);
        say(L"Nothing to fix.\r\n");
        vx_wcscpyn(out, src, MAX_PATH);
    } else {
        const WCHAR *base = src + vx_wcslen(src);
        BOOL beside = !(install || prepare) || outside;       /* files next to the package are found only from there */
        while (base > src && base[-1] != '\\') base--;
        if (outarg) GetFullPathNameW(outarg, MAX_PATH, out, NULL);
        else if (!beside && package_folder(db, out)) {
            vx_wcscatn(out, L"\\", MAX_PATH);
            vx_wcscatn(out, base, MAX_PATH);
        } else if (!beside) {
            GetTempPathW(MAX_PATH, out);
            vx_wcscatn(out, base, MAX_PATH);
        } else {
            SIZE_T n;
            vx_wcscpyn(out, src, MAX_PATH);
            n = vx_wcslen(out);
            if (n > 4 && !vx_wcsicmp(out + n - 4, L".msi")) out[n - 4] = 0;
            vx_wcscatn(out, L".fixed.msi", MAX_PATH + 16);
        }
        MsiCloseHandle(db);
        if (!vx_wcsicmp(src, out)) { say(L"Choose another name for the fixed package.\r\n"); return 2; }
        if (!CopyFileW(src, out, FALSE)) {
            DWORD e = GetLastError();
            say(L"Cannot create %s (error %d)\r\n", out, (int)e);
            return fail(2, install && outside
                ? L"VistaExt has to make a fixed copy of this package next to it, and cannot write there.\n\n"
                  L"Copy the whole folder of the package to this PC (for example to your Desktop), and install from there."
                : e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL
                ? L"VistaExt could not make a fixed copy of this package: the Windows disk is full."
                : L"VistaExt could not make a fixed copy of this package. A virus scanner may be checking it: try again in a minute.");
        }
        SetFileAttributesW(out, FILE_ATTRIBUTE_NORMAL);
        if ((r = MsiOpenDatabaseW(out, (LPCWSTR)MSIDBOPEN_TRANSACT, &db))) {
            say(L"The copy could not be opened (error %u)\r\n", r);
            DeleteFileW(out);
            return fail(2, L"VistaExt could not open its copy of this package. A virus scanner may be checking it: try again "
                           L"in a minute.");
        }
        changes = fix_package(db, all, bins, chainer, &arm);
        r = MsiDatabaseCommit(db);
        MsiCloseHandle(db);
        cleanup_binaries();
        if (r) {
            say(L"Could not save the fixed package (error %u)\r\n", r);
            DeleteFileW(out);
            return fail(2, L"VistaExt could not save the fixed copy of this package.\n\nCheck that the Windows disk has free space.");
        }
        say(changes ? L"%d change(s). Fixed package: %s\r\n" : L"%d changes needed. Copy: %s\r\n", changes, out);
    }

    if (prepare) {
        con_write(out);
        return PREPARED;
    }
    if (install) {
        WCHAR *cmd, exe[MAX_PATH], log[MAX_PATH];
        SIZE_T cch = MAX_PATH * 3 + 60 + vx_wcslen(with);
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        DWORD code = 1;
        vx_memset(&si, 0, sizeof(si));
        si.cb = sizeof(si);
        /* with its full path: a name alone is looked for in the current folder
         * (the package's, often Downloads) before System32 */
        GetSystemDirectoryW(exe, MAX_PATH);
        vx_wcscatn(exe, L"\\msiexec.exe", MAX_PATH);
        if (!(cmd = HeapAlloc(GetProcessHeap(), 0, cch * sizeof(WCHAR)))) return fail(2, L"There is not enough memory.");
        wsprintfW(cmd, L"\"%s\" /i \"%s\"", exe, out);
        if (has_switch(with, L"l")) log[0] = 0;              /* (it writes one log, and the user wants that) */
        else log_name(log);
        if (log[0]) wsprintfW(cmd + vx_wcslen(cmd), L" /l*v \"%s\"", log);
        if (with[0]) { vx_wcscatn(cmd, L" ", cch); vx_wcscatn(cmd, with, cch); }
        say(L"Starting the installer...\r\n");
        if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            say(L"Could not start msiexec (error %d)\r\n", (int)GetLastError());
            return fail(2, L"Windows Installer could not be started. Restart Windows and try again.");
        }
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        if (log[0]) {
            if (code && code != 3010 && code != 1602 && code != 1641) tell_failed(code, log, src);
            DeleteFileW(log);
        }
        if (code == 0 || code == 3010)
            say(L"Installed. If the program does not start, right-click it and choose\r\n"
                      L"\"Open with VistaExt\" (or run vxpatch on its folder).\r\n");
        else say(L"msiexec finished with code %u\r\n", code);
        if (g_gui) {
            /* msiexec showed its own messages; 1602 = cancelled by the user */
            if (code && code != 3010 && code != 1602 && code != 1641) {
                WCHAR m[400];
                wsprintfW(m, L"The installation did not finish.\n\n%s\n\n(Windows Installer code %u)%s", msi_reason(code), code,
                          log[0] ? L"\n\nAn error report was saved: the VistaExt icon next to the clock, \"Help\", "
                                   L"\"Open error reports\"." : L"");
                fail(0, m);
            }
        } else if (!silent) {   /* run in a console it owns: keep it open so the result can be read */
            DWORD list[2], n;
            if (GetConsoleProcessList(list, 2) == 1) {
                WCHAR c[4];
                say(L"\r\nPress Enter to close.");
                ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), c, 4, &n, NULL);
            }
        }
        return (int)code;
    }
    return 0;
}
