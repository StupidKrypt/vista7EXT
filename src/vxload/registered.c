/* registered.c - which programs VistaExt runs: HKLM\SOFTWARE\VistaExt\Memory, with
 * the full path as the value's name and how it was set up as its data. Asked for
 * this program, and for each one it starts. */
#include "vxload_int.h"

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
    static WCHAR lp[MAX_PATH + 4];
    HANDLE k = key_open(L"\\Registry\\Machine\\SOFTWARE\\VistaExt\\Memory");
    int r;
    if (!k) return NOT_LISTED;
    if ((r = value(k, path, n)) == NOT_LISTED) {
        RtlAcquireSRWLockExclusive(&lock);
        if ((n = long_path(path, n, lp))) r = value(k, lp, n);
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
