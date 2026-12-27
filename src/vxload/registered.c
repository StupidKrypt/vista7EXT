/* registered.c - which programs VistaExt runs: HKLM\SOFTWARE\VistaExt\Memory, with
 * the full path as the value's name and how it was set up as its data. Asked for
 * this program, and for each one it starts. */
#include "vxload_int.h"

#ifndef SYMBOLIC_LINK_QUERY
#define SYMBOLIC_LINK_QUERY 1
#endif

BOOL g_watch, g_setup;

/* A program is registered under its long path; Windows may start it under
 * a short one (C:\Users\ADMINI~1\AppData\Local\Temp\... is what Temp hands
 * out). Each part with a "~" is looked up in its folder, which gives its
 * long name (what GetLongPathName does; kernel32 is not loaded yet).
 * out: MAX_PATH + 4; its length, 0: it is no short path, or not there. */
static SIZE_T long_path(const WCHAR *path, SIZE_T n, WCHAR *out)
{
    static const WCHAR pre[] = L"\\??\\";
    static WCHAR dir[MAX_PATH + 8];
    static BYTE info[sizeof(FILE_BOTH_DIRECTORY_INFORMATION) + 520];
    FILE_BOTH_DIRECTORY_INFORMATION *fi = (void *)info;
    SIZE_T i = 2, o = 0, s, k;
    BOOL changed = FALSE;
    if (n < 4 || n > MAX_PATH || path[1] != ':' || path[2] != '\\') return 0;
    out[o++] = path[0];
    out[o++] = ':';
    while (i < n) {
        const WCHAR *from = path + (s = ++i);                /* a part: after the backslash */
        SIZE_T len;
        BOOL tilde = FALSE;
        for (; i < n && path[i] != '\\'; i++) if (path[i] == '~') tilde = TRUE;
        len = i - s;
        if (tilde) {
            UNICODE_STRING us, mask;
            OBJECT_ATTRIBUTES oa;
            IO_STATUS_BLOCK io;
            HANDLE h;
            NTSTATUS st;
            for (k = 0; k < 4; k++) dir[k] = pre[k];         /* the folder so far; "\" for a drive's own */
            for (k = 0; k < o; k++) dir[4 + k] = out[k];
            if (o == 2) dir[4 + k++] = '\\';
            ustr(&us, dir, 4 + k);
            InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
            st = NtOpenFile(&h, FILE_LIST_DIRECTORY | SYNCHRONIZE, &oa, &io, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            FILE_SYNCHRONOUS_IO_NONALERT | FILE_DIRECTORY_FILE);
            if (st < 0) { trace_hex("long path: folder open failed", (ULONG)st); return 0; }
            ustr(&mask, from, len);
            st = NtQueryDirectoryFile(h, NULL, NULL, NULL, &io, info, sizeof(info) - 2, FileBothDirectoryInformation, TRUE,
                                      &mask, TRUE);
            NtClose(h);
            if (st < 0) { trace_hex("long path: lookup failed", (ULONG)st); return 0; }
            from = fi->FileName;
            len = fi->FileNameLength / sizeof(WCHAR);
            changed = TRUE;
        }
        if (o + 1 + len > MAX_PATH) return 0;
        out[o++] = '\\';
        for (k = 0; k < len; k++) out[o++] = from[k];
    }
    if (!changed) return 0;
    trace_w("long path", out, o);
    return o;
}

/* The file's real path, when a folder in it is a link (the EA app's is): the
 * file system knows it once the file is open. (What
 * GetFinalPathNameByHandle does.) out: MAX_PATH + 4; its length, 0: none. */
static SIZE_T linked_path(const WCHAR *path, SIZE_T n, WCHAR *out)
{
    static const WCHAR pre[] = L"\\??\\";
    static BYTE buf[sizeof(OBJECT_NAME_INFORMATION) + (MAX_PATH + 60) * sizeof(WCHAR)];
    static WCHAR t[MAX_PATH + 8], dev[80];
    const UNICODE_STRING *name = &((OBJECT_NAME_INFORMATION *)buf)->Name;
    UNICODE_STRING us;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    HANDLE h;
    ULONG got;
    SIZE_T k, len;
    NTSTATUS st;
    WCHAR c;
    if (n < 4 || n > MAX_PATH || path[1] != ':' || path[2] != '\\') return 0;
    for (k = 0; k < 4; k++) t[k] = pre[k];
    for (k = 0; k < n; k++) t[4 + k] = path[k];
    ustr(&us, t, 4 + n);
    InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NtOpenFile(&h, FILE_READ_ATTRIBUTES | SYNCHRONIZE, &oa, &io, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                   FILE_SYNCHRONOUS_IO_NONALERT) < 0) return 0;
    st = NtQueryObject(h, ObjectNameInformation, buf, sizeof(buf), &got);
    NtClose(h);
    if (st < 0) return 0;
    /* "\Device\HarddiskVolume1\..." -> cached drive A:..Z: table */
    {
        static WCHAR drive_dev[26][80];
        static USHORT drive_len[26];
        static BOOL drive_init;
        BOOL fresh = FALSE;
    again:
        if (!drive_init) {
            for (c = 'A'; c <= 'Z'; c++) {
                t[4] = c; t[5] = ':';
                drive_len[c - 'A'] = 0;
                ustr(&us, t, 6);
                InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
                if (NtOpenSymbolicLinkObject(&h, SYMBOLIC_LINK_QUERY, &oa) >= 0) {
                    us.Buffer = drive_dev[c - 'A'];
                    us.Length = 0;
                    us.MaximumLength = sizeof(drive_dev[0]);
                    if (NtQuerySymbolicLinkObject(h, &us, NULL) >= 0)
                        drive_len[c - 'A'] = us.Length / sizeof(WCHAR);
                    NtClose(h);
                }
            }
            drive_init = fresh = TRUE;
        }
        for (c = 'A'; c <= 'Z'; c++) {
            len = drive_len[c - 'A'];
            if (!len || name->Length / sizeof(WCHAR) <= len || name->Buffer[len] != '\\') continue;
            for (k = 0; k < len && vx_low(drive_dev[c - 'A'][k]) == vx_low(name->Buffer[k]); k++) ;
            if (k < len) continue;
            n = name->Length / sizeof(WCHAR) - len;
            if (n + 2 > MAX_PATH) return 0;
            out[0] = c;
            out[1] = ':';
            for (k = 0; k < n; k++) out[2 + k] = name->Buffer[len + k];
            trace_w("real path", out, n + 2);
            return n + 2;
        }
        if (!fresh) { drive_init = FALSE; goto again; }          /* a disk that came later */
    }
    return 0;
}

/* how a program is registered: not at all, to be run with VistaExt, as a setup
 * that runs with VistaExt, to be watched only */
enum { NOT_LISTED, RUN, SETUP, WATCH };

static BOOL data_is(const KEY_VALUE_PARTIAL_INFORMATION *v, const WCHAR *w)
{
    UNICODE_STRING us;
    ULONG n = v->DataLength / sizeof(WCHAR);
    const WCHAR *d = (const WCHAR *)v->Data;
    if (n && !d[n - 1]) n--;
    ustr(&us, d, n);
    return v->Type == REG_SZ && ueq(&us, w);
}

static int value(HANDLE k, const WCHAR *path, SIZE_T n)
{
    union { KEY_VALUE_PARTIAL_INFORMATION i; BYTE b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 16]; } v;
    UNICODE_STRING name;
    ULONG got;
    NTSTATUS st;
    ustr(&name, path, n);
    st = NtQueryValueKey(k, &name, KeyValuePartialInformation, &v, sizeof(v), &got);
    if (st == STATUS_BUFFER_OVERFLOW) return RUN;            /* (longer data: none of the words) */
    if (st < 0) return NOT_LISTED;
    return data_is(&v.i, L"watch") ? WATCH : data_is(&v.i, L"setup") ? SETUP : RUN;
}

static int look_up(const WCHAR *path, SIZE_T n)
{
    static RTL_SRWLOCK lock = RTL_SRWLOCK_INIT;
    static WCHAR lp[MAX_PATH + 4], rp[MAX_PATH + 4];
    SIZE_T m;
    HANDLE k = key_open(L"\\Registry\\Machine\\SOFTWARE\\VistaExt\\Memory");
    int r;
    if (!k) return NOT_LISTED;
    if ((r = value(k, path, n)) == NOT_LISTED) {
        RtlAcquireSRWLockExclusive(&lock);
        if ((m = long_path(path, n, lp))) r = value(k, lp, m);
        /* (the real path of one with short names can have them, too) */
        if (r == NOT_LISTED && (m = linked_path(path, n, rp)) && (r = value(k, rp, m)) == NOT_LISTED &&
            (m = long_path(rp, m, lp))) r = value(k, lp, m);
        RtlReleaseSRWLockExclusive(&lock);
    }
    NtClose(k);
    return r;
}

BOOL registered(void)
{
    const UNICODE_STRING *img = &NtCurrentTeb()->Peb->ProcessParameters->ImagePathName;
    SIZE_T n = img->Length / sizeof(WCHAR), pre = vx_nt_prefix(img->Buffer, n);
    int r;
    trace_w("image path", img->Buffer + pre, n - pre);
    r = look_up(img->Buffer + pre, n - pre);
    g_watch = r == WATCH;
    g_setup = g_watch || r == SETUP;
    return r != NOT_LISTED;
}

/* ask: is there nothing to ask the service about? A program that is only watched
 * is asked about again: it may be registered by its path alone
 * (vxp_expect_squirrel), and need more than watching. */
BOOL child_registered(const WCHAR *path, SIZE_T n, BOOL ask)
{
    int r = look_up(path, n);
    return r != NOT_LISTED && !(ask && r == WATCH);
}

/* A program VistaExt does not run, with the name of one that Windows starts through vxrun
 * (that entry goes by the name alone): each helper it starts under that name would be vxrun,
 * not its own process, and an older browser's pages stay blank. Not for games and
 * anti-cheats: nothing of theirs is touched. */
BOOL name_has_runner(void)
{
    static const WCHAR ifeo[] = L"\\Registry\\Machine\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\";
    static const char *const marks[] = { "EasyAntiCheat", "BattlEye", "EasyAntiCheat_x64.dll", "EasyAntiCheat_x86.dll", "BEClient_x64.dll",
        "BEClient.dll", "EasyAntiCheat_EOS_Setup.exe", "start_protected_game.exe", ".egstore", "GameGuard", "XIGNCODE",
        "EAAntiCheat.GameServiceLauncher.exe", "RobloxPlayerBeta.dll", "netc.dll", "MTA\\netc.dll" };
    static const WCHAR steam[] = L"\\steamapps\\";
    static WCHAR key[sizeof(ifeo) / sizeof(WCHAR) + MAX_PATH];
    const UNICODE_STRING *img = &NtCurrentTeb()->Peb->ProcessParameters->ImagePathName;
    SIZE_T n = img->Length / sizeof(WCHAR), s = n, i, k;
    ULONG v = 0;
    HANDLE h;
    while (s && img->Buffer[s - 1] != '\\') s--;
    if (n == s || n - s >= MAX_PATH) return FALSE;
    for (k = 0; ifeo[k]; k++) key[k] = ifeo[k];
    for (i = s; i < n; i++) key[k++] = img->Buffer[i];
    key[k] = 0;
    if (!(h = key_open(key))) return FALSE;
    key_dword(h, L"VistaExtSetDebugger", &v);
    NtClose(h);
    if (!v) return FALSE;
    for (i = 0; i + 11 <= n; i++) {
        for (k = 0; k < 11 && (img->Buffer[i + k] | 32) == (steam[k] | 32); k++) ;
        if (k == 11) return FALSE;
    }
    for (i = 0; i < sizeof(marks) / sizeof(marks[0]); i++) if (in_program_dir(marks[i])) return FALSE;
    return TRUE;
}
