/* payload.c - the files packed onto the setup program (tools/mkpayload.py): is the setup
 * file whole, unpacking it, and whether every file is where it belongs afterwards.
 *
 * Why the last one: an antivirus program can take a file away at any moment, also between
 * unpacking and copying, or a second after it was copied. install.cmd compares each copy as
 * it makes it and cannot see that. So Setup compares with what is packed in itself:
 *   payload_check(dir, ...)     what it unpacked, before anything is changed;
 *   payload_check(NULL, ...)    what is installed, at the end.
 * It only looks. It puts nothing back that was taken away, and changes no antivirus settings:
 * that is for the user to decide. */
#include "setup_int.h"
#include <wincrypt.h>

#define VX_TRAILER 48                   /* "VXPAYLD3", u64 offset, SHA-256 */
#define MAX_FILES  2048
#define BUF        (1u << 20)

typedef struct { WCHAR rel[MAX_PATH]; LONGLONG off; DWORD size; } entry;    /* where its data is in the setup file */
typedef enum { WHOLE, MISSING, BLOCKED, DIFFERS } state;

static HANDLE open_self(void)
{
    WCHAR self[MAX_PATH];
    GetModuleFileNameW(NULL, self, MAX_PATH);
    return CreateFileW(self, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
}

static BOOL read_all(HANDLE f, void *to, DWORD n)
{
    DWORD got;
    return ReadFile(f, to, n, &got, NULL) && got == n;
}

static BOOL seek(HANDLE f, LONGLONG to)
{
    LARGE_INTEGER p;
    p.QuadPart = to;
    return SetFilePointerEx(f, p, NULL, FILE_BEGIN);
}

/* Is this setup file whole? The SHA-256 of all before the trailer, by
 * Windows' own provider (CryptoAPI's "Microsoft Enhanced RSA and AES
 * Cryptographic Provider" has SHA-256 since Vista: Microsoft Learn,
 * "CryptCreateHash", CALG_SHA_256). FALSE too if it cannot be told. */
BOOL payload_whole(void)
{
    HANDLE f = open_self();
    LARGE_INTEGER sz;
    HCRYPTPROV prov = 0;
    HCRYPTHASH hash = 0;
    BYTE tail[VX_TRAILER], sum[32], *buf;
    DWORD cb = 32, n;
    LONGLONG left;
    BOOL ok = FALSE;
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    buf = HeapAlloc(GetProcessHeap(), 0, BUF);
    if (!buf || !GetFileSizeEx(f, &sz) || sz.QuadPart <= VX_TRAILER) goto done;
    if (!CryptAcquireContextW(&prov, NULL, NULL, 24 /* PROV_RSA_AES */, CRYPT_VERIFYCONTEXT) ||
        !CryptCreateHash(prov, 0x800C /* CALG_SHA_256 */, 0, 0, &hash)) goto done;
    for (left = sz.QuadPart - VX_TRAILER; left; left -= n) {
        n = left > BUF ? BUF : (DWORD)left;
        if (!read_all(f, buf, n) || !CryptHashData(hash, buf, n, 0)) goto done;
    }
    if (!read_all(f, tail, VX_TRAILER) || memcmp(tail, "VXPAYLD3", 8)) goto done;
    ok = CryptGetHashParam(hash, HP_HASHVAL, sum, &cb, 0) && cb == 32 && !memcmp(sum, tail + 16, 32);
done:
    if (hash) CryptDestroyHash(hash);
    if (prov) CryptReleaseContext(prov, 0);
    if (buf) HeapFree(GetProcessHeap(), 0, buf);
    CloseHandle(f);
    return ok;
}

static BOOL read_name(HANDLE f, WCHAR *out, WORD len)
{
    if (!len || len >= MAX_PATH || !read_all(f, out, len * 2u)) return FALSE;
    out[len] = 0;
    return TRUE;
}

/* every packed file and where its data is (HeapFree it); NULL: unreadable */
static entry *list_files(HANDLE f, int *count)
{
    entry *t = HeapAlloc(GetProcessHeap(), 0, MAX_FILES * sizeof(entry));
    LARGE_INTEGER sz;
    BYTE tail[VX_TRAILER];
    LONGLONG at;
    int n = 0, i;
    if (!t) return NULL;
    if (!GetFileSizeEx(f, &sz) || sz.QuadPart <= VX_TRAILER || !seek(f, sz.QuadPart - VX_TRAILER) ||
        !read_all(f, tail, VX_TRAILER) || memcmp(tail, "VXPAYLD3", 8)) goto bad;
    at = *(LONGLONG *)(tail + 8);
    for (;;) {
        WORD len;
        DWORD size;
        if (!seek(f, at) || !read_all(f, &len, 2)) goto bad;
        if (!len) break;
        if (n == MAX_FILES || !read_name(f, t[n].rel, len) || !read_all(f, &size, 4)) goto bad;
        at += 2 + len * 2 + 4;
        if (size == 0xFFFFFFFF) {           /* the same as an earlier one */
            WCHAR same[MAX_PATH];
            if (!read_all(f, &len, 2) || !read_name(f, same, len)) goto bad;
            at += 2 + len * 2;
            for (i = 0; i < n && vx_wcsicmp(t[i].rel, same); i++) ;
            if (i == n) goto bad;
            t[n].off = t[i].off;
            t[n].size = t[i].size;
        } else {
            t[n].off = at;
            t[n].size = size;
            at += size;
        }
        n++;
    }
    *count = n;
    return t;
bad:
    HeapFree(GetProcessHeap(), 0, t);
    return NULL;
}

static void make_dirs(WCHAR *path)          /* creates the folders of a file path */
{
    WCHAR *p;
    for (p = path + 3; *p; p++)
        if (*p == '\\') { *p = 0; CreateDirectoryW(path, NULL); *p = '\\'; }
}

BOOL payload_extract(const WCHAR *dest)
{
    WCHAR path[MAX_PATH * 2];
    HANDLE f, o;
    BYTE *buf = NULL;
    entry *t = NULL;
    BOOL ok = FALSE;
    int n = 0, i;
    if (!payload_whole()) return FALSE;     /* (again: the file may have changed since the start) */
    if ((f = open_self()) == INVALID_HANDLE_VALUE) return FALSE;
    if (!(buf = HeapAlloc(GetProcessHeap(), 0, BUF)) || !(t = list_files(f, &n))) goto done;
    for (i = 0; i < n; i++) {
        DWORD left, part, put;
        BOOL good = TRUE;
        wsprintfW(path, L"%s\\%s", dest, t[i].rel);
        make_dirs(path);
        o = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        if (o == INVALID_HANDLE_VALUE) {
            /* refused as malicious: payload_check names it (it may be another Windows' file) */
            if (GetLastError() == ERROR_VIRUS_INFECTED || GetLastError() == ERROR_VIRUS_DELETED) continue;
            goto done;
        }
        if (!seek(f, t[i].off)) good = FALSE;
        for (left = t[i].size; good && left; left -= part) {
            part = left > BUF ? BUF : left;
            good = read_all(f, buf, part) && WriteFile(o, buf, part, &put, NULL) && put == part;
        }
        CloseHandle(o);
        if (!good) goto done;
    }
    ok = TRUE;
done:
    if (t) HeapFree(GetProcessHeap(), 0, t);
    if (buf) HeapFree(GetProcessHeap(), 0, buf);
    CloseHandle(f);
    return ok;
}

/* ---- is every file there? --------------------------------------------------- */
/* a file against <size> bytes at <off> of the setup file (buf: 2 * BUF). Reading it also
 * makes an antivirus program that looks at files when they are opened look now. */
static state compare(const WCHAR *path, HANDLE f, LONGLONG off, DWORD size, BYTE *buf)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    LARGE_INTEGER sz;
    DWORD part;
    state s = WHOLE;
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? MISSING : BLOCKED;
    }
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart != size) s = DIFFERS;
    else if (!seek(f, off)) s = BLOCKED;
    for (; s == WHOLE && size; size -= part) {
        part = size > BUF ? BUF : size;
        if (!read_all(h, buf + BUF, part)) s = BLOCKED;
        else if (!read_all(f, buf, part) || memcmp(buf, buf + BUF, part)) s = DIFFERS;
    }
    CloseHandle(h);
    return s;
}

static BOOL ends_with(const WCHAR *s, const WCHAR *end)
{
    SIZE_T a = vx_wcslen(s), b = vx_wcslen(end);
    return a >= b && !vx_wcsicmp(s + a - b, end);
}

/* installed.txt, what VistaExt put into the system folders, as text (HeapFree it) */
static WCHAR *installed_list(const WCHAR *vx)
{
    WCHAR p[MAX_PATH + 20], *w = NULL;
    HANDLE h;
    DWORD size;
    char *b;
    int n;
    wsprintfW(p, L"%s\\installed.txt", vx);
    h = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    size = GetFileSize(h, NULL);
    if (size != INVALID_FILE_SIZE && size < (4u << 20) && (b = HeapAlloc(GetProcessHeap(), 0, size + 1))) {
        if (read_all(h, b, size) && (w = HeapAlloc(GetProcessHeap(), 0, (size + 1) * sizeof(WCHAR)))) {
            n = size ? MultiByteToWideChar(CP_OEMCP, 0, b, (int)size, w, (int)size) : 0;
            w[n] = 0;
        }
        HeapFree(GetProcessHeap(), 0, b);
    }
    CloseHandle(h);
    return w;
}

static BOOL listed(const WCHAR *list, const WCHAR *path)
{
    SIZE_T n = vx_wcslen(path);
    for (; list && *list; list++) {
        if (!vx_wcsnicmp(list, path, n) && (!list[n] || list[n] == '\r' || list[n] == '\n')) return TRUE;
        while (*list && *list != '\n') list++;
        if (!*list) break;
    }
    return FALSE;
}

static void note(payload_result *r, const WCHAR *path, state s)
{
    char a[MAX_PATH * 3 + 40], line[MAX_PATH * 3 + 40];
    if (s == DIFFERS) r->differ++; else r->gone++;
    if (++r->bad <= 4) {
        vx_wcscatn(r->names, path, 1200);
        vx_wcscatn(r->names, L"\n", 1200);
    }
    if (!WideCharToMultiByte(CP_OEMCP, 0, path, -1, a, MAX_PATH * 3, NULL, NULL)) return;
    wsprintfA(line, "%s: %s\r\n", s == DIFFERS ? "Not this version's" : "Missing or blocked", a);
    log_add(line);
}

/* Can this setup file still be read? If not, that is noted (Security Essentials takes it away while it runs) */
BOOL payload_self(payload_result *r)
{
    WCHAR self[MAX_PATH];
    HANDLE f = open_self();
    if (f != INVALID_HANDLE_VALUE) { CloseHandle(f); return TRUE; }
    GetModuleFileNameW(NULL, self, MAX_PATH);
    note(r, self, MISSING);
    return FALSE;
}

/* <dir>: the unpacked files this Windows needs. NULL: the installed ones; the places are those
 * install.cmd has: a build's DLLs in the system folder, or its VistaExt.off while switched off
 * (vxwatch.exe too), its other programs and the scripts in VistaExt's own folder. */
void payload_check(const WCHAR *dir, payload_result *r)
{
    static const WCHAR *const own[] = { L"winapi.txt", L"uninstall.cmd", L"vx-diagnostics.cmd", L"README.txt",
                                        L"webview2\\vx-webview2-setup.cmd" };
    WCHAR build[2][16], sys[2][MAX_PATH], win[MAX_PATH], vx[MAX_PATH], path[MAX_PATH * 2], off[MAX_PATH * 2], *list = NULL;
    BOOL (WINAPI *redir_off)(PVOID *) = (BOOL (WINAPI *)(PVOID *))(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                                                                                "Wow64DisableWow64FsRedirection");
    BOOL (WINAPI *redir_on)(PVOID) = (BOOL (WINAPI *)(PVOID))(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                                                                           "Wow64RevertWow64FsRedirection");
    PVOID redir = NULL;
    DWORD maj = 0, min = 0;
    BOOL wow = FALSE;
    HANDLE f = open_self();
    BYTE *buf = HeapAlloc(GetProcessHeap(), 0, 2 * BUF);
    entry *t = NULL;
    LARGE_INTEGER sz;
    int n = 0, i, a;
    unsigned k;
    vx_memset(r, 0, sizeof(*r));
    if (f == INVALID_HANDLE_VALUE) {                                /* this setup file itself was taken away */
        payload_self(r);
        goto done;
    }
    if (!buf || !(t = list_files(f, &n))) { r->bad = -1; goto done; }
    vx_real_version(&maj, &min);
    IsWow64Process(GetCurrentProcess(), &wow);
    {
        const WCHAR *os = maj == 6 && min == 0 ? L"vista" : maj == 6 && min == 1 ? L"win7" : L"win8";
        wsprintfW(build[0], wow ? L"%s\\x64\\" : L"%s\\x86\\", os);
        wsprintfW(build[1], L"%s\\x86\\", os);
    }
    GetSystemWindowsDirectoryW(win, MAX_PATH - 40);
    wsprintfW(sys[0], L"%s\\System32", win);
    wsprintfW(sys[1], L"%s\\SysWOW64", win);
    vx_folder(vx);
    if (wow && (!redir_off || !redir_off(&redir))) wow = FALSE;     /* (the real System32) */
    if (!dir && !(list = installed_list(vx))) {
        wsprintfW(path, L"%s\\installed.txt", vx);
        note(r, path, MISSING);
    }
    for (i = 0; i < n; i++) {
        const WCHAR *name = NULL;
        state s;
        for (a = 0; a < (sys[1][0] && lstrcmpW(build[0], build[1]) ? 2 : 1); a++)
            if (!vx_wcsnicmp(t[i].rel, build[a], vx_wcslen(build[a]))) { name = t[i].rel + vx_wcslen(build[a]); break; }
        if (name) {
            BOOL system = ends_with(name, L".dll") || !vx_wcsicmp(name, L"vxwatch.exe");
            if (!system && a) continue;                             /* (the tools: only this Windows' own build) */
            if (!system) wsprintfW(path, L"%s\\%s", vx, name);
            else {
                wsprintfW(path, L"%s\\%s", sys[a], name);
                wsprintfW(off, L"%s\\VistaExt.off\\%s", sys[a], name);
            }
            if (!dir && system) {
                BOOL ours = listed(list, path);
                if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES && GetFileAttributesW(off) != INVALID_FILE_ATTRIBUTES)
                    vx_wcscpyn(path, off, MAX_PATH * 2);
                s = compare(path, f, t[i].off, t[i].size, buf);
                if (s == DIFFERS && !ours) continue;                /* Windows' own file of that name: left alone */
                goto told;
            }
        } else {
            for (k = 0; k < sizeof(own) / sizeof(own[0]) && vx_wcsicmp(own[k], t[i].rel); k++) ;
            if (k == sizeof(own) / sizeof(own[0]) && !(dir && !vx_wcsicmp(t[i].rel, L"install.cmd"))) continue;
            for (name = t[i].rel + vx_wcslen(t[i].rel); name > t[i].rel && name[-1] != '\\'; name--) ;
            wsprintfW(path, L"%s\\%s", vx, name);
        }
        if (dir) wsprintfW(path, L"%s\\%s", dir, t[i].rel);
        s = compare(path, f, t[i].off, t[i].size, buf);
told:
        r->checked++;
        if (s != WHOLE) note(r, path, s);
    }
    /* the copy of this setup, for uninstalling (this one, if it was started from there) */
    if (!dir) {
        wsprintfW(path, L"%s\\VistaExtSetup.exe", vx);
        r->checked++;
        if (GetFileSizeEx(f, &sz)) {
            state s = compare(path, f, 0, (DWORD)sz.QuadPart, buf);
            if (s != WHOLE) note(r, path, s);
        }
    }
    if (wow) redir_on(redir);
done:
    if (list) HeapFree(GetProcessHeap(), 0, list);
    if (t) HeapFree(GetProcessHeap(), 0, t);
    if (buf) HeapFree(GetProcessHeap(), 0, buf);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
}
