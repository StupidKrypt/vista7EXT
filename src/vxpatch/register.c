/* register.c - the programs VistaExt runs: the list of them, and what Windows is
 * told so that it loads vxload.dll into them, or has vxrun start them. */
#include "patch_int.h"
#include <sddl.h>

/* ---- one change at a time on this PC -------------------------------------------- */
static HANDLE work_mutex(void)
{
    static HANDLE volatile m;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, FALSE };
    HANDLE h;
    if (m) return m;
    /* SYSTEM and administrators only: nobody else could hold everything up */
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;SY)(A;;GA;;;BA)", SDDL_REVISION_1,
                                                              &sa.lpSecurityDescriptor, NULL)) return NULL;
    h = CreateMutexW(&sa, FALSE, L"Global\\VistaExtSwitch");
    LocalFree(sa.lpSecurityDescriptor);
    if (h && InterlockedCompareExchangePointer((void *volatile *)&m, h, NULL)) CloseHandle(h);
    return m;
}

BOOL vxp_work_begin(DWORD ms)
{
    HANDLE m = work_mutex();
    DWORD w = m ? WaitForSingleObject(m, ms) : WAIT_OBJECT_0;
    return w == WAIT_OBJECT_0 || w == WAIT_ABANDONED;
}

void vxp_work_end(void)
{
    HANDLE m = work_mutex();
    if (m) ReleaseMutex(m);
}

/* ---- registering a program --------------------------------------------------------
 * Image File Execution Options make Windows load vxload.dll into the program
 * before its imports are resolved; HKLM\SOFTWARE\VistaExt\Memory lists the
 * full paths vxload acts for (IFEO only knows file names). Values VistaExt
 * finds there (another tool's GlobalFlag or verifier DLLs) are kept and put
 * back when the program is unregistered. Both registry views are written on
 * 64-bit Windows. */
#define VX_IFEO L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\"
#define FLG_APPLICATION_VERIFIER 0x100

static int reg_views(REGSAM *v)
{
    BOOL wow = FALSE;
    if (sizeof(void *) == 8 || (IsWow64Process(GetCurrentProcess(), &wow) && wow)) {
        v[0] = KEY_WOW64_64KEY;
        v[1] = KEY_WOW64_32KEY;
        return 2;
    }
    v[0] = 0;
    return 1;
}

/* remove (or check for) a word in a space/comma separated list */
static BOOL list_drop(WCHAR *list, const WCHAR *word, BOOL drop)
{
    WCHAR *s = list, *w;
    SIZE_T n = vx_wcslen(word);
    BOOL found = FALSE;
    while (*s) {
        while (*s == ' ' || *s == ',') s++;
        w = s;
        while (*s && *s != ' ' && *s != ',') s++;
        if ((SIZE_T)(s - w) == n && !vx_wcsnicmp(w, word, n)) {
            found = TRUE;
            if (drop) {
                WCHAR *t = w, *f = s;
                while (*f == ' ' || *f == ',') f++;
                while ((*t++ = *f++)) ;
                s = w;
            }
        }
    }
    if (drop) {                                   /* trailing separators */
        SIZE_T l = vx_wcslen(list);
        while (l && (list[l - 1] == ' ' || list[l - 1] == ',')) list[--l] = 0;
    }
    return found;
}

static BOOL qdword(HKEY k, const WCHAR *name, DWORD *v)
{
    DWORD type, cb = sizeof(*v);
    return !RegQueryValueExW(k, name, NULL, &type, (BYTE *)v, &cb) && type == REG_DWORD;
}

static void sdword(HKEY k, const WCHAR *name, DWORD v)
{
    RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&v, sizeof(v));
}

/* does the program's header ask for a newer Windows than this one? */
BOOL too_new(const pe *p)
{
    const WORD *ss = (const WORD *)(p->d + p->opt + 48);       /* Major/MinorSubsystemVersion, PE32 and PE32+ */
    DWORD maj = 0, min = 0;
    vx_real_version(&maj, &min);
    if (!maj) { maj = VX_OS / 100; min = VX_OS % 100; }
    return ss[0] > maj || (ss[0] == maj && ss[1] > min);
}

/* Windows does not start a program whose header asks for a newer one. Such a
 * program gets an entry "Debugger", so that Windows starts vxrun (src/vxrun)
 * in its place, and that starts the program; its file stays as it is.
 * out: the entry's text for this program; FALSE: it needs none. */
/* vxrun's path: the installed one (a vxpatch run from some other folder may
 * be gone tomorrow). vxrunc.exe for console programs. */
static BOOL runner_exe(BOOL console, WCHAR *exe /* MAX_PATH + 40 */)
{
    DWORD n;
    if (!(n = GetEnvironmentVariableW(L"ProgramFiles", exe, MAX_PATH)) || n >= MAX_PATH) return FALSE;
    vx_wcscatn(exe, console ? L"\\VistaExt\\vxrunc.exe" : L"\\VistaExt\\vxrun.exe", MAX_PATH + 40);
    return file_exists(exe);
}

/* the entry "Debugger" that has vxrun start a program of this name */
static BOOL runner_line(BOOL console, const WCHAR *name, WCHAR *out, SIZE_T cch)
{
    WCHAR exe[MAX_PATH + 40];
    if (!runner_exe(console, exe)) return FALSE;
    vx_wcscpyn(out, L"\"", cch);
    vx_wcscatn(out, exe, cch);
    vx_wcscatn(out, L"\" \"", cch);
    vx_wcscatn(out, name, cch);
    vx_wcscatn(out, L"\"", cch);
    return TRUE;
}

static BOOL runner_for(const WCHAR *path, WCHAR *out, SIZE_T cch)
{
    DWORD size;
    BYTE *d;
    pe p;
    BOOL r = FALSE, console = FALSE;
    if (!(d = read_file(path, &size))) return FALSE;
    if (pe_open(&p, d, size) && too_new(&p)) {
        r = TRUE;
        console = *(WORD *)(d + p.opt + 68) == IMAGE_SUBSYSTEM_WINDOWS_CUI;
    }
    release_file(d);
    return r && runner_line(console, file_part(path), out, cch);
}
#define RUNNER_MAX (MAX_PATH * 2 + 60)

static BOOL names_vxrun(const WCHAR *debugger)
{
    for (; *debugger; debugger++) if (!vx_wcsnicmp(debugger, L"\\vxrun", 6)) return TRUE;
    return FALSE;
}

/* The entry "Debugger" of an open Image File Execution Options key. Another
 * tool's is left alone. TRUE: it was changed. */
static BOOL runner_set(HKEY k, const WCHAR *runner)
{
    WCHAR now[RUNNER_MAX];
    DWORD v, type = 0, cb = sizeof(now) - sizeof(WCHAR);
    LONG e;
    vx_memset(now, 0, sizeof(now));
    e = RegQueryValueExW(k, L"Debugger", NULL, &type, (BYTE *)now, &cb);
    if (e != ERROR_FILE_NOT_FOUND && (!qdword(k, L"VistaExtSetDebugger", &v) || (!e && !vx_wcsicmp(now, runner)))) return FALSE;
    sdword(k, L"VistaExtSetDebugger", 1);          /* first: an entry of ours always has the mark */
    return !RegSetValueExW(k, L"Debugger", 0, REG_SZ, (const BYTE *)runner, (DWORD)((vx_wcslen(runner) + 1) * sizeof(WCHAR)));
}

#if VX_OS >= 601
/* Deterministic per-path subkey name "vx_<16-hex>" for IFEO UseFilter=1
 * (Windows 7 and later). Case-insensitive 64-bit FNV-1a hash of the path. */
static void ifeo_subkey(const WCHAR *path, WCHAR *out /* 20 */)
{
    static const WCHAR hex[] = L"0123456789abcdef";
    ULONGLONG h = 14695981039346656037ULL;
    int i;
    for (; *path; path++) {
        WCHAR c = *path;
        if (c >= 'A' && c <= 'Z') c = (WCHAR)(c + 32);
        h ^= (ULONGLONG)(c & 0xFF);
        h *= 1099511628211ULL;
        h ^= (ULONGLONG)(c >> 8);
        h *= 1099511628211ULL;
    }
    out[0] = 'v'; out[1] = 'x'; out[2] = '_';
    for (i = 0; i < 16; i++) out[3 + i] = hex[(h >> ((15 - i) * 4)) & 15];
    out[19] = 0;
}

/* Does IFEO\<exe> already have another tool's flat settings without UseFilter?
 * Turning on UseFilter would hide those from Windows, so fall back to flat. */
static BOOL ifeo_has_foreign_flat(HKEY k)
{
    DWORD v;
    if (qdword(k, L"UseFilter", &v) && v) return FALSE;
    if (qdword(k, L"VistaExt", &v) || qdword(k, L"VistaExtArriving", &v)) return FALSE;
    return !RegQueryValueExW(k, L"GlobalFlag", NULL, NULL, NULL, NULL) ||
           !RegQueryValueExW(k, L"VerifierDlls", NULL, NULL, NULL, NULL) ||
           !RegQueryValueExW(k, L"Debugger", NULL, NULL, NULL, NULL);
}

static void ifeo_cleanup_parent(const WCHAR *exe, REGSAM view)
{
    WCHAR key[MAX_PATH + 100];
    HKEY k;
    DWORD v, nk = 1, nv = 1;
    vx_wcscpyn(key, VX_IFEO, MAX_PATH + 100);
    vx_wcscatn(key, exe, MAX_PATH + 100);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | view, &k)) return;
    if (!RegQueryInfoKeyW(k, NULL, NULL, NULL, &nk, NULL, NULL, &nv, NULL, NULL, NULL, NULL) && !nk) {
        if (qdword(k, L"VistaExtSetUseFilter", &v)) {
            RegDeleteValueW(k, L"UseFilter");
            RegDeleteValueW(k, L"VistaExtSetUseFilter");
            RegQueryInfoKeyW(k, NULL, NULL, NULL, &nk, NULL, NULL, &nv, NULL, NULL, NULL, NULL);
        }
    }
    RegCloseKey(k);
    if (!nk && !nv) {
        HKEY root;
        if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options",
                           0, KEY_ALL_ACCESS | view, &root)) {
            RegDeleteKeyW(root, exe);
            RegCloseKey(root);
        }
    }
}
#endif

/* Apply or undo VistaExt's IFEO values on an open key (flat key on Vista, or
 * a UseFilter subkey on 7+). For on==FALSE, returns TRUE if the key is now empty. */
static BOOL ifeo_apply_key(HKEY k, BOOL on, const WCHAR *runner, BOOL is_filter_subkey)
{
    WCHAR dl[600];
    DWORD v, type, cb;
    if (on) {
        if (qdword(k, L"VistaExt", &v)) {                                 /* already set up */
            if (runner) runner_set(k, runner);
            return FALSE;
        }
        if (qdword(k, L"GlobalFlag", &v)) { sdword(k, L"VistaExtPrevGlobalFlag", v); v |= FLG_APPLICATION_VERIFIER; }
        else v = FLG_APPLICATION_VERIFIER;
        sdword(k, L"GlobalFlag", v);
        cb = sizeof(dl) - 2 * sizeof(WCHAR);
        if (!RegQueryValueExW(k, L"VerifierDlls", NULL, &type, (BYTE *)dl, &cb) && type == REG_SZ) {
            dl[cb / sizeof(WCHAR)] = 0;
            if (!list_drop(dl, L"vxload.dll", FALSE)) {
                vx_wcscatn(dl, dl[0] ? L" vxload.dll" : L"vxload.dll", 600);
                RegSetValueExW(k, L"VerifierDlls", 0, REG_SZ, (const BYTE *)dl, (DWORD)((vx_wcslen(dl) + 1) * sizeof(WCHAR)));
            }
        } else
            RegSetValueExW(k, L"VerifierDlls", 0, REG_SZ, (const BYTE *)L"vxload.dll", sizeof(L"vxload.dll"));
        /* any value turns off the verifier's own default checks (heap, handles, locks) */
        if (!qdword(k, L"VerifierFlags", &v)) { sdword(k, L"VerifierFlags", 0x80000000); sdword(k, L"VistaExtSetVerifierFlags", 1); }
        sdword(k, L"VistaExt", 1);
        if (runner) runner_set(k, runner);
        return FALSE;
    }
    if (!qdword(k, L"VistaExt", &v)) return FALSE;                        /* not ours */
    if (qdword(k, L"VistaExtPrevGlobalFlag", &v)) sdword(k, L"GlobalFlag", v);
    else RegDeleteValueW(k, L"GlobalFlag");
    cb = sizeof(dl) - 2 * sizeof(WCHAR);
    if (!RegQueryValueExW(k, L"VerifierDlls", NULL, &type, (BYTE *)dl, &cb) && type == REG_SZ) {
        dl[cb / sizeof(WCHAR)] = 0;
        list_drop(dl, L"vxload.dll", TRUE);
        if (dl[0]) RegSetValueExW(k, L"VerifierDlls", 0, REG_SZ, (const BYTE *)dl, (DWORD)((vx_wcslen(dl) + 1) * sizeof(WCHAR)));
        else RegDeleteValueW(k, L"VerifierDlls");
    }
    if (qdword(k, L"VistaExtSetVerifierFlags", &v)) RegDeleteValueW(k, L"VerifierFlags");
    if (qdword(k, L"VistaExtSetDebugger", &v)) {
        WCHAR now[RUNNER_MAX];
        cb = sizeof(now) - sizeof(WCHAR);
        vx_memset(now, 0, sizeof(now));
        if (!RegQueryValueExW(k, L"Debugger", NULL, &type, (BYTE *)now, &cb) && names_vxrun(now)) RegDeleteValueW(k, L"Debugger");
        RegDeleteValueW(k, L"VistaExtSetDebugger");
    }
    RegDeleteValueW(k, L"VistaExtPrevGlobalFlag");
    RegDeleteValueW(k, L"VistaExtSetVerifierFlags");
    RegDeleteValueW(k, L"VistaExt");
    if (is_filter_subkey && !qdword(k, L"VistaExtArriving", &v))
        RegDeleteValueW(k, L"FilterFullPath");
    {
        DWORD nk = 1, nv = 1;
        return !RegQueryInfoKeyW(k, NULL, NULL, NULL, &nk, NULL, NULL, &nv, NULL, NULL, NULL, NULL) && !nk && !nv;
    }
}

/* runner: the program's entry "Debugger", NULL: none needed */
static void ifeo_set(const WCHAR *path, REGSAM view, BOOL on, const WCHAR *runner)
{
    const WCHAR *exe = file_part(path);
    WCHAR key[MAX_PATH + 100];
    HKEY k;
    vx_wcscpyn(key, VX_IFEO, MAX_PATH + 100);
    vx_wcscatn(key, exe, MAX_PATH + 100);
#if VX_OS >= 601
    {
        WCHAR sub[20];
        DWORD v;
        ifeo_subkey(path, sub);
        if (on) {
            if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, key, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_CREATE_SUB_KEY | view,
                                NULL, &k, NULL))
                return;
            if (!ifeo_has_foreign_flat(k)) {
                HKEY sk;
                if (!qdword(k, L"UseFilter", &v) || !v) {
                    sdword(k, L"UseFilter", 1);
                    sdword(k, L"VistaExtSetUseFilter", 1);
                }
                if (!RegCreateKeyExW(k, sub, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | view, NULL, &sk, NULL)) {
                    RegSetValueExW(sk, L"FilterFullPath", 0, REG_SZ, (const BYTE *)path,
                                   (DWORD)((vx_wcslen(path) + 1) * sizeof(WCHAR)));
                    ifeo_apply_key(sk, TRUE, runner, TRUE);
                    RegCloseKey(sk);
                }
                RegCloseKey(k);
                return;
            }
            /* foreign flat IFEO entry without UseFilter: fall back to flat key */
            ifeo_apply_key(k, TRUE, runner, FALSE);
            RegCloseKey(k);
            return;
        }
        /* on == FALSE: remove our per-path subkey if present */
        if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_ALL_ACCESS | view, &k)) {
            HKEY sk;
            BOOL sub_empty = FALSE;
            if (!RegOpenKeyExW(k, sub, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | view, &sk)) {
                sub_empty = ifeo_apply_key(sk, FALSE, NULL, TRUE);
                RegCloseKey(sk);
                if (sub_empty) RegDeleteKeyW(k, sub);
            }
            RegCloseKey(k);
            ifeo_cleanup_parent(exe, view);
        }
        /* also clean up any legacy flat VistaExt entry if no other path shares this name */
        if (!name_still_used(exe) && !RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | view, &k)) {
            BOOL empty = ifeo_apply_key(k, FALSE, NULL, FALSE);
            RegCloseKey(k);
            if (empty) ifeo_cleanup_parent(exe, view);
        }
        return;
    }
#else
    if (on) {
        if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, key, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | view, NULL, &k, NULL)) return;
        ifeo_apply_key(k, TRUE, runner, FALSE);
        RegCloseKey(k);
        return;
    }
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | view, &k)) return;
    {
        BOOL empty = ifeo_apply_key(k, FALSE, NULL, FALSE);
        RegCloseKey(k);
        if (empty) {                                /* the key was VistaExt's alone */
            HKEY parent;
            if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options",
                               0, KEY_ALL_ACCESS | view, &parent)) {
                RegDeleteKeyW(parent, exe);
                RegCloseKey(parent);
            }
        }
    }
#endif
}

/* the kind of registration asked for (its data in the registry) */
const WCHAR *mem_kind(DWORD flags)
{
    return (flags & VXP_WATCH) ? L"watch" : (flags & VXP_SETUP) ? L"setup" : (flags & VXP_USER) ? L"user" : L"";
}

/* Is this registration new, or more than the program has now? A setup that is
 * only watched can be made to run with VistaExt, and the user's own choice is
 * recorded over the service's; never the other way round. */
BOOL mem_outranks(const WCHAR *path, const WCHAR *kind)
{
    WCHAR now[16];
    HKEY k;
    DWORD type = 0, cb = sizeof(now) - sizeof(WCHAR);
    LONG e;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_MEMORY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return TRUE;
    vx_memset(now, 0, sizeof(now));
    e = RegQueryValueExW(k, path, NULL, &type, (BYTE *)now, &cb);
    RegCloseKey(k);
    if (e == ERROR_FILE_NOT_FOUND) return TRUE;
    if (e || type != REG_SZ || !vx_wcsicmp(kind, L"watch")) return FALSE;
    if (!vx_wcsicmp(now, L"watch")) return TRUE;
    return !now[0] && kind[0];
}

BOOL vxp_memory_registered(const WCHAR *path)
{
    HKEY k;
    BOOL r;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_MEMORY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    r = !RegQueryValueExW(k, path, NULL, NULL, NULL, NULL);
    RegCloseKey(k);
    return r;
}

/* A program: an .exe, or the second half of an Inno Setup setup, which that
 * unpacks as Temp\is-XXXXX.tmp\<the setup's name>.tmp and starts. It is a
 * normal program, does all the work, and checks the Windows version. */
BOOL vxp_is_program(const WCHAR *path)
{
    const WCHAR *f = file_part(path), *d = f;
    if (ends_with(path, L".exe")) return TRUE;
    if (!ends_with(path, L".tmp") || f - path < 10 || vx_wcsnicmp(f - 5, L".tmp\\", 5)) return FALSE;
    for (d = f - 1; d > path && d[-1] != '\\'; d--) ;
    return !vx_wcsnicmp(d, L"is-", 3);
}

/* directly in a folder 7-Zip's self-extractor made: ...\7zS<hex digits>\ (with
 * .tmp after it in old ones) */
static BOOL in_7zs_folder(const WCHAR *path)
{
    const WCHAR *f = file_part(path), *d = f, *c;
    if (f - path < 8) return FALSE;
    for (d = f - 1; d > path && d[-1] != '\\'; d--) ;
    if (d == path || vx_wcsnicmp(d, L"7zS", 3)) return FALSE;
    for (c = d + 3; (*c >= '0' && *c <= '9') || ((*c | 32) >= 'a' && (*c | 32) <= 'f'); c++) ;
    return c > d + 3 && (*c == '\\' || !vx_wcsnicmp(c, L".tmp\\", 5));
}

/* Two halves of one setup: the same file name, .exe or .tmp (the copy of itself
 * WiX's unpack, Inno Setup's second half), or a, a self-extracting archive, and
 * the setup b it unpacked (7-Zip's: Firefox's) */
BOOL vxp_same_setup(const WCHAR *a, const WCHAR *b)
{
    SIZE_T n;
    if (!vxp_is_program(a) || !vxp_is_program(b)) return FALSE;
    if (in_7zs_folder(b) && !in_7zs_folder(a)) return TRUE;
    a = file_part(a);
    b = file_part(b);
    n = vx_wcslen(a);
    return n == vx_wcslen(b) && !vx_wcsnicmp(a, b, n - 4);
}

/* registered as a setup that runs with VistaExt, not only watched */
BOOL vxp_memory_setup(const WCHAR *path)
{
    WCHAR now[16];
    HKEY k;
    DWORD type = 0, cb = sizeof(now) - sizeof(WCHAR);
    BOOL r;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_MEMORY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    vx_memset(now, 0, sizeof(now));
    r = !RegQueryValueExW(k, path, NULL, &type, (BYTE *)now, &cb) && type == REG_SZ && !vx_wcsicmp(now, L"setup");
    RegCloseKey(k);
    return r;
}

/* another registered program with the same file name (IFEO is shared) */
static BOOL name_still_used(const WCHAR *exe)
{
    HKEY k;
    WCHAR name[MAX_PATH + 8];
    DWORD i, n;
    BOOL used = FALSE;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_MEMORY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    for (i = 0; !used; i++) {
        n = MAX_PATH + 8;
        if (RegEnumValueW(k, i, name, &n, NULL, NULL, NULL, NULL)) break;
        if (!vx_wcsicmp(file_part(name), exe)) used = TRUE;
    }
    RegCloseKey(k);
    return used;
}

/* Is VistaExt switched on (HKLM\SOFTWARE\VistaExt "Enabled", default on)? */
BOOL vxp_enabled(void) { return vx_setting(L"Enabled", 1) != 0; }

/* Does Windows have a program of this name? Image File Execution Options go
 * by file name, so VistaExt never registers such a name: Windows' program
 * would get the verifier too, and would not start at all if vxload.dll were
 * missing. Checked: the Windows folder, System32, SysWOW64, wbem, and the
 * Windows programs in Program Files.
 * Not System32\oobe and System32\sysprep: their programs run only while
 * Windows itself is being set up (first start, sysprep), and Vista, 7 and 8
 * all have an oobe\Setup.exe - counting it made every installer called
 * setup.exe (Chromium's, Brave's, Edge's, countless others) impossible to
 * set up. If such a name is registered, that Windows program gets vxload
 * too, which acts only for the exact paths registered (and leaves every
 * other program of the name as it is). */
BOOL vxp_windows_name(const WCHAR *name)
{
    static const WCHAR *sub[] = { L"", L"\\System32", L"\\SysWOW64", L"\\System32\\wbem", L"\\SysWOW64\\wbem",
                                  L"\\ehome" };
    static const WCHAR *pf[] = { L"Windows Defender", L"Internet Explorer", L"Windows Sidebar", L"Windows Media Player",
                                 L"Windows Mail", L"Windows Photo Viewer", L"Windows Journal", L"Windows Calendar",
                                 L"Windows Collaboration", L"Windows NT\\Accessories", L"Movie Maker", L"DVD Maker" };
    static const WCHAR *env[] = { L"ProgramW6432", L"ProgramFiles", L"ProgramFiles(x86)" };
    WCHAR p[MAX_PATH * 2 + 40], w[MAX_PATH];
    unsigned i, e;
    BOOL wow = FALSE;
    /* (a longer name counts as Windows': never registered. Paths below are
     * built with bounded copies, so no folder length can overflow p) */
    if (!name || !name[0] || vx_wcslen(name) > 100) return TRUE;
    if (!GetWindowsDirectoryW(w, MAX_PATH)) return TRUE;
    IsWow64Process(GetCurrentProcess(), &wow);
    for (i = 0; i < sizeof(sub) / sizeof(sub[0]); i++) {
        /* a 32-bit caller on 64-bit Windows: the real System32 is "Sysnative" */
        vx_wcscpyn(p, w, MAX_PATH * 2 + 40);
        if (wow && !vx_wcsnicmp(sub[i], L"\\System32", 9)) {
            vx_wcscatn(p, L"\\Sysnative", MAX_PATH * 2 + 40);
            vx_wcscatn(p, sub[i] + 9, MAX_PATH * 2 + 40);
        } else vx_wcscatn(p, sub[i], MAX_PATH * 2 + 40);
        vx_wcscatn(p, L"\\", MAX_PATH * 2 + 40);
        vx_wcscatn(p, name, MAX_PATH * 2 + 40);
        if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) return TRUE;
    }
    for (e = 0; e < 3; e++) {
        WCHAR root[MAX_PATH];
        if (!GetEnvironmentVariableW(env[e], root, MAX_PATH)) continue;
        for (i = 0; i < sizeof(pf) / sizeof(pf[0]); i++) {
            vx_wcscpyn(p, root, MAX_PATH * 2 + 40);
            vx_wcscatn(p, L"\\", MAX_PATH * 2 + 40);
            vx_wcscatn(p, pf[i], MAX_PATH * 2 + 40);
            vx_wcscatn(p, L"\\", MAX_PATH * 2 + 40);
            vx_wcscatn(p, name, MAX_PATH * 2 + 40);
            if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) return TRUE;
        }
    }
    return FALSE;
}

void mem_register_as(const WCHAR *path, BOOL on, const WCHAR *data)
{
    REGSAM v[2];
    int nv = reg_views(v), i;
    HKEY k;
    HANDLE imp;
    WCHAR runner[RUNNER_MAX];
    BOOL run;
    if (on && vxp_windows_name(file_part(path))) return;      /* never (see above) */
    run = on && runner_for(path, runner, RUNNER_MAX);          /* (read as whoever asked for it) */
    imp = vxp_unimpersonate();
    for (i = 0; i < nv; i++) {
        if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_MEMORY, 0, NULL, 0, KEY_SET_VALUE | v[i], NULL, &k, NULL)) continue;
        if (on) RegSetValueExW(k, path, 0, REG_SZ, (const BYTE *)data, (DWORD)((vx_wcslen(data) + 1) * sizeof(WCHAR)));
        else RegDeleteValueW(k, path);
        RegCloseKey(k);
    }
    /* while VistaExt is switched off, only the list is kept: the switch
     * writes the Image File Execution Options when it is turned on again */
#if VX_OS >= 601
    if ((on && vxp_enabled()) || !on)
        for (i = 0; i < nv; i++) ifeo_set(path, v[i], on, run ? runner : NULL);
#else
    if ((on && vxp_enabled()) || (!on && !name_still_used(file_part(path))))
        for (i = 0; i < nv; i++) ifeo_set(path, v[i], on, run ? runner : NULL);
#endif
    vxp_reimpersonate(imp);
}

/* A registered program whose file was replaced by one that asks for a newer
 * Windows (an update), or put back (vxp_original_back): vxrun starts it from
 * now on. TRUE: that is new. */
BOOL vxp_renew_start(const WCHAR *path)
{
    WCHAR runner[RUNNER_MAX], key[MAX_PATH + 128];
    REGSAM v[2];
    int nv = reg_views(v), i;
    HKEY k;
    HANDLE imp;
    BOOL r = FALSE;
    if (!vxp_enabled() || vxp_windows_name(file_part(path)) || !runner_for(path, runner, RUNNER_MAX)) return FALSE;
    imp = vxp_unimpersonate();
    for (i = 0; i < nv; i++) {
#if VX_OS >= 601
        WCHAR sub[20];
        ifeo_subkey(path, sub);
        vx_wcscpyn(key, VX_IFEO, MAX_PATH + 128);
        vx_wcscatn(key, file_part(path), MAX_PATH + 128);
        vx_wcscatn(key, L"\\", MAX_PATH + 128);
        vx_wcscatn(key, sub, MAX_PATH + 128);
        if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | v[i], &k)) {
            if (runner_set(k, runner)) r = TRUE;
            RegCloseKey(k);
            continue;
        }
#endif
        vx_wcscpyn(key, VX_IFEO, MAX_PATH + 128);
        vx_wcscatn(key, file_part(path), MAX_PATH + 128);
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | v[i], &k)) continue;
        if (runner_set(k, runner)) r = TRUE;
        RegCloseKey(k);
    }
    vxp_reimpersonate(imp);
    return r;
}

/* Squirrel's installers (Discord, Slack, GitHub Desktop and many more) unpack
 * their Update.exe to AppData\Local\SquirrelTemp, start it at once, and it
 * starts the program it unpacks at once. From a watched folder the setup
 * itself is watched, and everything it starts is looked at first. From a USB
 * stick nothing is, and Windows refuses a program whose header asks for
 * Windows 10 ("Installation has failed"). The path is always the same, so it
 * is registered to be watched before the file exists, and stays registered
 * when Squirrel deletes it. */
static const WCHAR g_squirrel[] = L"\\SquirrelTemp\\Update.exe";

BOOL vxp_expected(const WCHAR *path)
{
    SIZE_T n = vx_wcslen(path), m = sizeof(g_squirrel) / sizeof(WCHAR) - 1;
    return n > m && !vx_wcsicmp(path + n - m, g_squirrel);
}

void vxp_expect_squirrel(const WCHAR *local_appdata)
{
    WCHAR p[MAX_PATH + 40];
    vx_wcscpyn(p, local_appdata, MAX_PATH);
    vx_wcscatn(p, g_squirrel, MAX_PATH + 40);
    if (vx_wcslen(p) < MAX_PATH && !vxp_memory_registered(p)) mem_register_as(p, TRUE, L"watch");
}

/* the on/off switch: Image File Execution Options for every registered
 * program (the list itself stays). Returns the number of programs. */
int vxp_memory_switch(BOOL on, vxp_log_fn fn, void *ctx)
{
    logger lg = { fn, ctx };
    REGSAM v[2];
    int nv = reg_views(v), i, count = 0;
    HKEY k;
    WCHAR name[MAX_PATH + 8];
    DWORD n, idx;
    HANDLE imp = vxp_unimpersonate();
    if (!on) vxp_arrivals_end();                       /* (switched off: vxrun no longer comes first) */
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_MEMORY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        for (idx = 0; ; idx++) {
            n = MAX_PATH + 8;
            if (RegEnumValueW(k, idx, name, &n, NULL, NULL, NULL, NULL)) break;
            if (on && vxp_windows_name(file_part(name))) continue;
            {
                WCHAR runner[RUNNER_MAX];
                BOOL run = on && runner_for(name, runner, RUNNER_MAX);
                for (i = 0; i < nv; i++) ifeo_set(name, v[i], on, run ? runner : NULL);
            }
            count++;
        }
        RegCloseKey(k);
    }
    vxlog(&lg, on ? L"%d program(s): VistaExt redirects their imports again when they start"
                  : L"%d program(s): Image File Execution Options removed (the list is kept for switching on)", count);
    vxp_reimpersonate(imp);
    return count;
}

BOOL vxp_memory_available(void)
{
    WCHAR p[MAX_PATH];
    GetSystemDirectoryW(p, MAX_PATH);
    vx_wcscatn(p, L"\\vxload.dll", MAX_PATH);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

static BOOL user_tagged(const WCHAR *key, const WCHAR *path)
{
    HKEY k;
    WCHAR data[16];
    DWORD cb = sizeof(data) - sizeof(WCHAR), type;
    BOOL r = FALSE;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    if (!RegQueryValueExW(k, path, NULL, &type, (BYTE *)data, &cb) && type == REG_SZ) {
        data[cb / sizeof(WCHAR)] = 0;
        r = !vx_wcsicmp(data, L"user");
    }
    RegCloseKey(k);
    return r;
}

/* the user chose this program (with an earlier version: whose file that changed) */
BOOL vxp_user_registered(const WCHAR *path)
{
    return user_tagged(VX_REG_MEMORY, path) || user_tagged(VX_REG_PATCHED, path);
}

/* undo: every registration under a folder, of one file, or (prefix NULL) all.
 * Returns how many are gone; *left (may be NULL): how many are still there,
 * because the caller may not change them (no administrator rights). */
int mem_unregister_under(const WCHAR *prefix, BOOL folder, vxp_log_fn fn, void *ctx, int *left)
{
    logger lg = { fn, ctx };
    HKEY k;
    WCHAR name[MAX_PATH + 8];
    DWORD n, i = 0;
    int count = 0;
    if (left) *left = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_MEMORY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return 0;
    for (;;) {
        n = MAX_PATH + 8;
        if (RegEnumValueW(k, i, name, &n, NULL, NULL, NULL, NULL)) break;
        if (!is_under(name, prefix, folder)) { i++; continue; }
        mem_register_as(name, FALSE, L"");
        if (!RegQueryValueExW(k, name, NULL, NULL, NULL, NULL)) {
            vxlog(&lg, L"%s: could not be undone, administrator rights are needed", name);
            if (left) (*left)++;
            i++;                                    /* still there: go on with the next one */
            continue;
        }
        vxlog(&lg, L"%s: no longer redirected in memory", name);
        count++;                                    /* the list shrank: same index again */
    }
    RegCloseKey(k);
    return count;
}

/* ---- programs arriving in Downloads or on the Desktop ------------------------------
 * A program there can be started the moment it is complete: a browser's "Open"
 * when the download is done, a double-click right after copying. The service
 * looks at a new file only once nobody has written to it for 2 s (vxauto/watch.c),
 * and a start before that ran without VistaExt: Vista refused one that needs it
 * (STATUS_ENTRYPOINT_NOT_FOUND, 0xC0000139; reproduced 2026-12-05). So from the
 * first sight of it, its name gets the entry "Debugger" that has vxrun start it,
 * as a program does whose header asks for a newer Windows: a start then goes to
 * vxrun, which asks the service first ("PREPARE", taken from vxrun for a listed
 * path) and starts the program after. The service's look ends the arrival.
 * HKLM\SOFTWARE\VistaExt\Arriving lists the paths; the data says how vxrun was
 * chosen: "w" windows, "c" console (from the header), "?" not readable yet. The
 * key's own marks: "VistaExtArriving" (2: the key was made for it), and the
 * Debugger has "VistaExtSetDebugger", as registration's own has, so that a
 * registration that needs vxrun meanwhile keeps it. */

/* the header's kind: 'c' console, 'w' windows, 0 not readable (yet) */
static WCHAR header_kind(const WCHAR *path)
{
    BYTE b[1024];
    DWORD got = 0, pe;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (!ReadFile(h, b, sizeof(b), &got, NULL)) got = 0;
    CloseHandle(h);
    if (got < 0x40 || b[0] != 'M' || b[1] != 'Z') return 0;
    pe = *(DWORD *)(b + 0x3C);
    if (pe > sizeof(b) || pe + 24 + 70 > got || memcmp(b + pe, "PE\0\0", 4)) return 0;
    return *(WORD *)(b + pe + 24 + 68) == IMAGE_SUBSYSTEM_WINDOWS_CUI ? 'c' : 'w';
}

/* a registered program of this name needs vxrun (then its entry stays) */
static BOOL runner_needed(const WCHAR *exe)
{
    HKEY k;
    WCHAR name[MAX_PATH + 8], runner[RUNNER_MAX];
    DWORD i, n;
    BOOL need = FALSE;
    if (!vxp_enabled() || RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_MEMORY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    for (i = 0; !need; i++) {
        n = MAX_PATH + 8;
        if (RegEnumValueW(k, i, name, &n, NULL, NULL, NULL, NULL)) break;
        if (!vx_wcsicmp(file_part(name), exe) && runner_for(name, runner, RUNNER_MAX)) need = TRUE;
    }
    RegCloseKey(k);
    return need;
}

static void arrive_ifeo(const WCHAR *path, REGSAM view, const WCHAR *runner)
{
    const WCHAR *exe = file_part(path);
    WCHAR key[MAX_PATH + 100], now[RUNNER_MAX];
    HKEY k;
    DWORD v, how = 0, type, cb = sizeof(now) - sizeof(WCHAR);
    vx_wcscpyn(key, VX_IFEO, MAX_PATH + 100);
    vx_wcscatn(key, exe, MAX_PATH + 100);
#if VX_OS >= 601
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, key, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_CREATE_SUB_KEY | view,
                        NULL, &k, &how))
        return;
    if (!ifeo_has_foreign_flat(k)) {
        WCHAR sub[20];
        HKEY sk;
        DWORD show = 0;
        if (!qdword(k, L"UseFilter", &v) || !v) {
            sdword(k, L"UseFilter", 1);
            sdword(k, L"VistaExtSetUseFilter", 1);
        }
        ifeo_subkey(path, sub);
        if (!RegCreateKeyExW(k, sub, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | view, NULL, &sk, &show)) {
            vx_memset(now, 0, sizeof(now));
            if (!qdword(sk, L"VistaExtArriving", &v)) {
                if (!RegQueryValueExW(sk, L"Debugger", NULL, &type, (BYTE *)now, &cb)) {
                    RegCloseKey(sk);
                    RegCloseKey(k);
                    return;
                }
                sdword(sk, L"VistaExtArriving", show == REG_CREATED_NEW_KEY ? 2 : 1);
            }
            RegSetValueExW(sk, L"FilterFullPath", 0, REG_SZ, (const BYTE *)path, (DWORD)((vx_wcslen(path) + 1) * sizeof(WCHAR)));
            sdword(sk, L"VistaExtSetDebugger", 1);
            RegSetValueExW(sk, L"Debugger", 0, REG_SZ, (const BYTE *)runner, (DWORD)((vx_wcslen(runner) + 1) * sizeof(WCHAR)));
            RegCloseKey(sk);
        }
        RegCloseKey(k);
        return;
    }
#else
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, key, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | view, NULL, &k, &how)) return;
#endif
    vx_memset(now, 0, sizeof(now));
    if (!qdword(k, L"VistaExtArriving", &v)) {
        /* a Debugger already: a registered program's of this name that needs
         * vxrun (it serves this one too), or another tool's (left alone) */
        if (!RegQueryValueExW(k, L"Debugger", NULL, &type, (BYTE *)now, &cb)) { RegCloseKey(k); return; }
        sdword(k, L"VistaExtArriving", how == REG_CREATED_NEW_KEY ? 2 : 1);
    }
    sdword(k, L"VistaExtSetDebugger", 1);
    RegSetValueExW(k, L"Debugger", 0, REG_SZ, (const BYTE *)runner, (DWORD)((vx_wcslen(runner) + 1) * sizeof(WCHAR)));
    RegCloseKey(k);
}

static void leave_ifeo(const WCHAR *path, REGSAM view)
{
    const WCHAR *exe = file_part(path);
    WCHAR key[MAX_PATH + 100], now[RUNNER_MAX];
    HKEY k;
    DWORD mark, v, type, cb = sizeof(now) - sizeof(WCHAR), nk = 1, nv = 1;
    vx_wcscpyn(key, VX_IFEO, MAX_PATH + 100);
    vx_wcscatn(key, exe, MAX_PATH + 100);
#if VX_OS >= 601
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_ALL_ACCESS | view, &k)) {
        WCHAR sub[20];
        HKEY sk;
        ifeo_subkey(path, sub);
        if (!RegOpenKeyExW(k, sub, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | view, &sk)) {
            if (qdword(sk, L"VistaExtArriving", &mark)) {
                BOOL keep = vxp_memory_registered(path) && runner_for(path, now, RUNNER_MAX);
                RegDeleteValueW(sk, L"VistaExtArriving");
                vx_memset(now, 0, sizeof(now));
                cb = sizeof(now) - sizeof(WCHAR);
                if (!keep && qdword(sk, L"VistaExtSetDebugger", &v) &&
                    !RegQueryValueExW(sk, L"Debugger", NULL, &type, (BYTE *)now, &cb) && names_vxrun(now)) {
                    RegDeleteValueW(sk, L"Debugger");
                    RegDeleteValueW(sk, L"VistaExtSetDebugger");
                }
                if (!qdword(sk, L"VistaExt", &v)) RegDeleteValueW(sk, L"FilterFullPath");
                if (mark == 2 && !RegQueryInfoKeyW(sk, NULL, NULL, NULL, &nk, NULL, NULL, &nv, NULL, NULL, NULL, NULL) && !nk && !nv) {
                    RegCloseKey(sk);
                    RegDeleteKeyW(k, sub);
                    RegCloseKey(k);
                    ifeo_cleanup_parent(exe, view);
                    return;
                }
            }
            RegCloseKey(sk);
        }
        RegCloseKey(k);
    }
#endif
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | view, &k)) return;
    if (!qdword(k, L"VistaExtArriving", &mark)) { RegCloseKey(k); return; }
    RegDeleteValueW(k, L"VistaExtArriving");
    vx_memset(now, 0, sizeof(now));
    cb = sizeof(now) - sizeof(WCHAR);
    if (!runner_needed(exe) && qdword(k, L"VistaExtSetDebugger", &v) &&
        !RegQueryValueExW(k, L"Debugger", NULL, &type, (BYTE *)now, &cb) && names_vxrun(now)) {
        RegDeleteValueW(k, L"Debugger");
        RegDeleteValueW(k, L"VistaExtSetDebugger");
    }
    if (mark == 2 && !RegQueryInfoKeyW(k, NULL, NULL, NULL, &nk, NULL, NULL, &nv, NULL, NULL, NULL, NULL) && !nk && !nv) {
        HKEY parent;
        RegCloseKey(k);
        if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options",
                           0, KEY_ALL_ACCESS | view, &parent)) {
            RegDeleteKeyW(parent, exe);
            RegCloseKey(parent);
        }
        return;
    }
    RegCloseKey(k);
}

/* the path's entry in the list: its data ("w", "c", "?"); FALSE: not listed */
static BOOL arriving_as(const WCHAR *path, WCHAR *kind)
{
    WCHAR d[4];
    HKEY k;
    DWORD type = 0, cb = sizeof(d) - sizeof(WCHAR);
    LONG e;
    *kind = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ARRIVING, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    vx_memset(d, 0, sizeof(d));
    e = RegQueryValueExW(k, path, NULL, &type, (BYTE *)d, &cb);
    RegCloseKey(k);
    if (e) return FALSE;
    *kind = type == REG_SZ ? d[0] : 0;
    return TRUE;
}

BOOL vxp_arriving(const WCHAR *path)
{
    WCHAR kind;
    return arriving_as(path, &kind);
}

/* another listed path of the same file name (IFEO is shared) */
static BOOL name_arriving(const WCHAR *exe, const WCHAR *but)
{
    HKEY k;
    WCHAR name[MAX_PATH + 8];
    DWORD i, n;
    BOOL used = FALSE;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ARRIVING, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    for (i = 0; !used; i++) {
        n = MAX_PATH + 8;
        if (RegEnumValueW(k, i, name, &n, NULL, NULL, NULL, NULL)) break;
        if (vx_wcsicmp(name, but) && !vx_wcsicmp(file_part(name), exe)) used = TRUE;
    }
    RegCloseKey(k);
    return used;
}

void vxp_arrive(const WCHAR *path, BOOL on)
{
    REGSAM v[2];
    int nv = reg_views(v), i;
    const WCHAR *exe = file_part(path);
    WCHAR was, kind, runner[RUNNER_MAX];
    HANDLE imp;
    HKEY k;
    BOOL listed = arriving_as(path, &was);
    if (on) {
        if (!vxp_enabled() || !ends_with(path, L".exe") || vxp_windows_name(exe) || vxp_memory_registered(path)) return;
        if (listed && was != '?') return;                         /* (every write to it says so again) */
        kind = header_kind(path);
        if (listed && !kind) return;
        if (!runner_line(kind == 'c', exe, runner, RUNNER_MAX)) return;
        imp = vxp_unimpersonate();
        if (!RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ARRIVING, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL)) {
            WCHAR d[2] = { kind ? kind : '?', 0 };
            RegSetValueExW(k, path, 0, REG_SZ, (const BYTE *)d, sizeof(d));
            RegCloseKey(k);
            for (i = 0; i < nv; i++) arrive_ifeo(path, v[i], runner);
        }
        vxp_reimpersonate(imp);
        return;
    }
    if (!listed) return;
    imp = vxp_unimpersonate();
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ARRIVING, 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) {
        RegDeleteValueW(k, path);
        RegCloseKey(k);
    }
#if VX_OS >= 601
    for (i = 0; i < nv; i++) leave_ifeo(path, v[i]);
#else
    if (!name_arriving(exe, path))
        for (i = 0; i < nv; i++) leave_ifeo(path, v[i]);
#endif
    vxp_reimpersonate(imp);
}

/* all of them (the service's start, switching off, removing VistaExt) */
void vxp_arrivals_end(void)
{
    HKEY k;
    WCHAR name[MAX_PATH + 8];
    DWORD n;
    for (;;) {
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ARRIVING, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return;
        n = MAX_PATH + 8;
        if (RegEnumValueW(k, 0, name, &n, NULL, NULL, NULL, NULL)) { RegCloseKey(k); break; }
        RegCloseKey(k);
        vxp_arrive(name, FALSE);
        if (vxp_arriving(name)) break;                          /* (could not be removed: no endless loop) */
    }
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, KEY_ALL_ACCESS | VX_REG_VIEW, &k)) {
        RegDeleteKeyW(k, L"Arriving");
        RegCloseKey(k);
    }
}

/* VistaExt's own vxrun (or vxrunc): asked to, it may have an arriving program looked at */
BOOL vxp_is_runner(const WCHAR *image)
{
    WCHAR exe[MAX_PATH + 40];
    return (runner_exe(FALSE, exe) && !vx_wcsicmp(exe, image)) || (runner_exe(TRUE, exe) && !vx_wcsicmp(exe, image));
}
