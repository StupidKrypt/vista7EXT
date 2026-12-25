/* VistaExtSetup.exe - installs or removes VistaExt.
 *
 *   VistaExtSetup.exe              the setup wizard (wizard.c): what VistaExt is
 *                                  and its risk, with a restore point; or, if
 *                                  it is installed already, update (reinstall)
 *                                  or uninstall
 *   VistaExtSetup.exe /uninstall   remove (Programs and Features and the Start
 *                                  menu run this): asks, with the programs that
 *                                  need VistaExt (they stay installed but stop
 *                                  starting), makes a System Restore point,
 *                                  switches VistaExt off, removes every file it
 *                                  added
 *   /quiet                         no windows, no questions (deployment, tests);
 *                                  /restorepoint makes the restore point there too
 *   /noauto                        install without the VistaExt service
 *   /noruntimes                    Vista: do not fetch Microsoft's newest Visual
 *                                  C++ runtime and shader compiler (runtimes.h).
 *                                  That it does not work, as on a PC without
 *                                  internet, never stops the installation
 *
 * Exit codes: 0 done, 1 and 5 nothing changed, 2 partly, 3 not for this
 * Windows, 4 cancelled.
 *
 * The release folder is packed at the end of this file (tools/mkpayload.py:
 * entries "u16 path length, UTF-16 path, u32 size, data", then a trailer
 * "VXPAYLD3" + u64 offset of the first entry + the SHA-256 of all before the
 * trailer). A file that does not match (a broken download) installs nothing:
 * payload_whole. install.cmd compares every file it copied with the packed
 * one and copies it again if they differ. Installing unpacks it to a
 * temporary folder and runs its install.cmd /quiet, hidden; its output is
 * kept as %ProgramData%\VistaExt\setup.log. Nothing is unpacked or changed
 * before the user has clicked Install. */
#include "setup_int.h"
#include "../common/diag.h"
#include <wincrypt.h>
#include <sddl.h>
#include <shellapi.h>
#include <objbase.h>
#include <oleauto.h>
#include <wbemcli.h>
#include <commctrl.h>

#define VX_ARP_KEY L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VistaExt"

static BOOL g_quiet;
WCHAR g_log[MAX_PATH];
BOOL g_existing;
WCHAR g_oldver[64];
int g_cmp;

/* run a command line hidden, output to g_log (appended, or a new log) */
static DWORD run_hidden(WCHAR *cmd, BOOL append)
{
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE out = CreateFileW(g_log, append ? FILE_APPEND_DATA : GENERIC_WRITE, FILE_SHARE_READ, &sa,
                             append ? OPEN_ALWAYS : CREATE_ALWAYS, 0, NULL), nul;
    DWORD code;
    nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    vx_memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = nul;
    si.hStdOutput = si.hStdError = out;
    if (!CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
        if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
        return 9009;
    }
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    if (!GetExitCodeProcess(pi.hProcess, &code)) code = 1;
    CloseHandle(pi.hProcess);
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    return code;
}

/* "cmd /c <script> <args>" (a new log, or appended to it) */
static DWORD run_script_ex(const WCHAR *script, const WCHAR *args, BOOL append)
{
    WCHAR cmd[MAX_PATH * 3], sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    wsprintfW(cmd, L"\"%s\\cmd.exe\" /c \"\"%s\" %s\"", sys, script, args);
    return run_hidden(cmd, append);
}

static DWORD run_script(const WCHAR *script, const WCHAR *args) { return run_script_ex(script, args, FALSE); }

/* the first log line containing <what>, as text (the whole log is read:
 * the summary lines come last, after one line per file) */
static BOOL log_line(const char *what, WCHAR *out, int cch)
{
    HANDLE h = CreateFileW(g_log, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size, got = 0, i, wl = (DWORD)vx_strlen(what);
    char *buf;
    BOOL ok = FALSE;
    out[0] = 0;
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    size = GetFileSize(h, NULL);
    if (size == INVALID_FILE_SIZE || size > (16u << 20) || !(buf = HeapAlloc(GetProcessHeap(), 0, size + 1))) {
        CloseHandle(h);
        return FALSE;
    }
    if (!ReadFile(h, buf, size, &got, NULL)) got = 0;
    CloseHandle(h);
    buf[got] = 0;
    for (i = 0; i + wl <= got && !ok; i++) {
        if (memcmp(buf + i, what, wl)) continue;
        {
            DWORD s = i, e = i;
            while (s && buf[s - 1] != '\n') s--;
            while (e < got && buf[e] != '\r' && buf[e] != '\n') e++;
            while (s < e && buf[s] == ' ') s++;
            buf[e] = 0;
            MultiByteToWideChar(CP_OEMCP, 0, buf + s, -1, out, cch);
            ok = TRUE;
        }
    }
    HeapFree(GetProcessHeap(), 0, buf);
    return ok;
}

/* ---- payload ------------------------------------------------------------------ */
static BOOL make_dirs(WCHAR *path)          /* creates the folders of a file path */
{
    WCHAR *p;
    for (p = path + 3; *p; p++)
        if (*p == '\\') { *p = 0; CreateDirectoryW(path, NULL); *p = '\\'; }
    return TRUE;
}

#define VX_TRAILER 48                   /* "VXPAYLD3", u64 offset, SHA-256 */

/* Is this setup file whole? The SHA-256 of all before the trailer, by
 * Windows' own provider (CryptoAPI's "Microsoft Enhanced RSA and AES
 * Cryptographic Provider" has SHA-256 since Vista: Microsoft Learn,
 * "CryptCreateHash", CALG_SHA_256). FALSE too if it cannot be told. */
static BOOL payload_whole(void)
{
    WCHAR self[MAX_PATH];
    HANDLE f;
    LARGE_INTEGER sz;
    HCRYPTPROV prov = 0;
    HCRYPTHASH hash = 0;
    BYTE tail[VX_TRAILER], sum[32], *buf;
    DWORD got, cb = 32;
    LONGLONG left;
    BOOL ok = FALSE;
    GetModuleFileNameW(NULL, self, MAX_PATH);
    f = CreateFileW(self, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    buf = HeapAlloc(GetProcessHeap(), 0, 1 << 20);
    if (!buf || !GetFileSizeEx(f, &sz) || sz.QuadPart <= VX_TRAILER) goto done;
    if (!CryptAcquireContextW(&prov, NULL, NULL, 24 /* PROV_RSA_AES */, CRYPT_VERIFYCONTEXT) ||
        !CryptCreateHash(prov, 0x800C /* CALG_SHA_256 */, 0, 0, &hash)) goto done;
    for (left = sz.QuadPart - VX_TRAILER; left; left -= got) {
        DWORD n = left > (1 << 20) ? (1u << 20) : (DWORD)left;
        if (!ReadFile(f, buf, n, &got, NULL) || got != n || !CryptHashData(hash, buf, n, 0)) goto done;
    }
    if (!ReadFile(f, tail, VX_TRAILER, &got, NULL) || got != VX_TRAILER || memcmp(tail, "VXPAYLD3", 8)) goto done;
    ok = CryptGetHashParam(hash, HP_HASHVAL, sum, &cb, 0) && cb == 32 && !memcmp(sum, tail + 16, 32);
done:
    if (hash) CryptDestroyHash(hash);
    if (prov) CryptReleaseContext(prov, 0);
    if (buf) HeapFree(GetProcessHeap(), 0, buf);
    CloseHandle(f);
    return ok;
}

static BOOL extract(const WCHAR *dest)
{
    WCHAR self[MAX_PATH], path[MAX_PATH * 2];
    HANDLE f, o;
    LARGE_INTEGER sz, pos;
    char tail[VX_TRAILER];
    ULONGLONG off;
    DWORD got;
    BYTE *buf;
    BOOL ok = FALSE;
    if (!payload_whole()) return FALSE;     /* (again: the file may have changed since the start) */
    buf = HeapAlloc(GetProcessHeap(), 0, 1 << 20);
    if (!buf) return FALSE;
    GetModuleFileNameW(NULL, self, MAX_PATH);
    f = CreateFileW(self, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) goto done;
    GetFileSizeEx(f, &sz);
    pos.QuadPart = sz.QuadPart - VX_TRAILER;
    SetFilePointerEx(f, pos, NULL, FILE_BEGIN);
    if (!ReadFile(f, tail, VX_TRAILER, &got, NULL) || got != VX_TRAILER || memcmp(tail, "VXPAYLD3", 8)) goto done;
    off = *(ULONGLONG *)(tail + 8);
    pos.QuadPart = (LONGLONG)off;
    SetFilePointerEx(f, pos, NULL, FILE_BEGIN);
    for (;;) {
        WORD pl;
        DWORD size, left;
        WCHAR rel[MAX_PATH];
        if (!ReadFile(f, &pl, 2, &got, NULL) || got != 2) goto done;
        if (!pl) break;
        if (pl >= MAX_PATH || !ReadFile(f, rel, pl * 2, &got, NULL) || got != pl * 2u) goto done;
        rel[pl] = 0;
        if (!ReadFile(f, &size, 4, &got, NULL) || got != 4) goto done;
        wsprintfW(path, L"%s\\%s", dest, rel);
        make_dirs(path);
        if (size == 0xFFFFFFFF) {           /* the same file as an earlier one: copy that */
            WCHAR same[MAX_PATH], from[MAX_PATH * 2];
            if (!ReadFile(f, &pl, 2, &got, NULL) || got != 2 || !pl || pl >= MAX_PATH ||
                !ReadFile(f, same, pl * 2, &got, NULL) || got != pl * 2u) goto done;
            same[pl] = 0;
            wsprintfW(from, L"%s\\%s", dest, same);
            if (!CopyFileW(from, path, FALSE)) goto done;
            continue;
        }
        o = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        if (o == INVALID_HANDLE_VALUE) goto done;
        for (left = size; left; ) {
            DWORD n = left > (1u << 20) ? (1u << 20) : left, put;
            if (!ReadFile(f, buf, n, &got, NULL) || got != n || !WriteFile(o, buf, n, &put, NULL)) { CloseHandle(o); goto done; }
            left -= n;
        }
        CloseHandle(o);
    }
    ok = TRUE;
done:
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    HeapFree(GetProcessHeap(), 0, buf);
    return ok;
}

static void remove_tree(const WCHAR *dir)
{
    WCHAR pat[MAX_PATH * 2], p[MAX_PATH * 2];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    wsprintfW(pat, L"%s\\*", dir);
    if ((h = FindFirstFileW(pat, &fd)) != INVALID_HANDLE_VALUE) {
        do {
            if (fd.cFileName[0] == '.' && (!fd.cFileName[1] || (fd.cFileName[1] == '.' && !fd.cFileName[2]))) continue;
            wsprintfW(p, L"%s\\%s", dir, fd.cFileName);
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                RemoveDirectoryW(p);                      /* a link: only the link goes, never what it points to */
            else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_tree(p);
            else { SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL); DeleteFileW(p); }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}

/* A new folder in Windows' own Temp that only SYSTEM and Administrators can change
 * (owner Administrators, nothing inherited): what the setup unpacks there it then
 * runs as administrator. A name that exists already is never used.
 * FALSE: none could be made. */
static BOOL private_dir(const WCHAR *prefix, WCHAR *out)
{
    WCHAR base[MAX_PATH];
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, FALSE };
    BOOL ok = FALSE;
    int i;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)", SDDL_REVISION_1,
                                                              &sa.lpSecurityDescriptor, NULL)) return FALSE;
    if (!GetSystemWindowsDirectoryW(base, MAX_PATH - 80)) base[0] = 0;
    vx_wcscatn(base, L"\\Temp", MAX_PATH);
    CreateDirectoryW(base, NULL);                         /* (somebody may have cleaned it away) */
    for (i = 0; i < 16 && !ok; i++) {
        wsprintfW(out, L"%s\\%s.%u.%u", base, prefix, GetCurrentProcessId(), GetTickCount() + (DWORD)i);
        ok = CreateDirectoryW(out, &sa);
    }
    LocalFree(sa.lpSecurityDescriptor);
    return ok;
}

/* ---- checks ------------------------------------------------------------------ */
/* Vista needs Service Pack 2 and 7 needs Service Pack 1: VistaExt's DLLs are
 * made for those. FALSE, and what to do, if it is missing. */
static BOOL service_pack_ok(const WCHAR **point, const WCHAR **why)
{
    RTL_OSVERSIONINFOEXW v;
    LONG (WINAPI *get)(RTL_OSVERSIONINFOEXW *) =
        (LONG (WINAPI *)(RTL_OSVERSIONINFOEXW *))(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    vx_memset(&v, 0, sizeof(v));
    v.dwOSVersionInfoSize = sizeof(v);
    if (!get || get(&v) || v.dwMajorVersion != 6) return TRUE;
    if (v.dwMinorVersion == 0 && v.wServicePackMajor < 2) {
        *point = L"Windows Vista needs Service Pack 2 first";
        *why = L"Install Service Pack 1, then Service Pack 2 (KB948465), and run this setup again. Nothing was changed.";
    } else if (v.dwMinorVersion == 1 && v.wServicePackMajor < 1) {
        *point = L"Windows 7 needs Service Pack 1 first";
        *why = L"Install Service Pack 1 (KB976932) and run this setup again. Nothing was changed.";
    } else return TRUE;
    return FALSE;
}

static void setup_log_path(void)
{
    WCHAR d[MAX_PATH];
    DWORD attr;
    if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, d)) GetTempPathW(MAX_PATH, d);
    vx_wcscatn(d, L"\\VistaExt", MAX_PATH);
    CreateDirectoryW(d, NULL);
    wsprintfW(g_log, L"%s\\setup.log", d);
    attr = GetFileAttributesW(g_log);
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT))
        DeleteFileW(g_log);
}

/* VistaExt's folder, in the 64-bit Program Files on 64-bit Windows. (Not from
 * the variable ProgramW6432: 64-bit Vista does not always have it, and a 32-bit
 * program's ProgramFiles is the other one.) */
void vx_folder(WCHAR *out)
{
    HKEY k;
    DWORD t = 0, n = (MAX_PATH - 20) * sizeof(WCHAR);
    out[0] = 0;
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion", 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        if (RegQueryValueExW(k, L"ProgramFilesDir", NULL, &t, (BYTE *)out, &n) || t != REG_SZ) n = 0;
        out[n / sizeof(WCHAR)] = 0;
        RegCloseKey(k);
    }
    if (!out[0]) GetEnvironmentVariableW(L"ProgramFiles", out, MAX_PATH);
    vx_wcscatn(out, L"\\VistaExt", MAX_PATH);
}

/* Is VistaExt installed? Its version from Programs and Features
 * ("1.3.0 (Beta 1.3)"), or "" if that entry is missing but its files are there */
static BOOL installed_version(WCHAR *ver, DWORD cch)
{
    HKEY k;
    WCHAR p[MAX_PATH + 20];
    BOOL found = FALSE;
    ver[0] = 0;
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_ARP_KEY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        DWORD t = 0, n = (cch - 1) * sizeof(WCHAR);
        if (RegQueryValueExW(k, L"DisplayVersion", NULL, &t, (BYTE *)ver, &n) || t != REG_SZ) ver[0] = 0;
        else ver[n / sizeof(WCHAR) < cch ? n / sizeof(WCHAR) : cch - 1] = 0;
        RegCloseKey(k);
        found = TRUE;
    }
    vx_folder(p);
    vx_wcscatn(p, L"\\uninstall.cmd", MAX_PATH + 20);
    if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) found = TRUE;
    return found;
}

/* "1.0.0 (Beta 1)" against "1.3.0": <0 older, 0 the same, >0 newer; an
 * unreadable version counts as older */
static int cmp_version(const WCHAR *a, const WCHAR *b)
{
    int i;
    for (i = 0; i < 4; i++) {
        unsigned x = 0, y = 0;
        BOOL hx = FALSE;
        while (*a >= '0' && *a <= '9') { x = x * 10 + (unsigned)(*a++ - '0'); hx = TRUE; }
        while (*b >= '0' && *b <= '9') y = y * 10 + (unsigned)(*b++ - '0');
        if (!hx && i == 0) return -1;
        if (x != y) return x < y ? -1 : 1;
        if (*a == '.') a++;
        if (*b == '.') b++;
    }
    return 0;
}

/* Files the log says a running program still had (install: "<name>.vxoldN",
 * the old copy an update set aside; uninstall: VistaExt's files): deleted
 * when Windows restarts. With <and_off>, also the copy the switch moves into
 * VistaExt.off at the restart (switched off just before, while in use). The
 * paths in the log are the 64-bit ones, and this setup is 32-bit: file
 * system redirection is off meanwhile. Returns how many. */
/* does the file say that it is VistaExt's? (the mark every one of its DLLs has) */
static BOOL marked_ours(const WCHAR *path)
{
    static const char mark[] = "VistaExt-owned-" "file";
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size, got = 0, i;
    BYTE *b;
    BOOL ok = FALSE;
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    size = GetFileSize(h, NULL);
    if (size > sizeof(mark) && size < (64u << 20) && (b = HeapAlloc(GetProcessHeap(), 0, size))) {
        if (ReadFile(h, b, size, &got, NULL))
            for (i = 0; !ok && i + sizeof(mark) - 1 <= got; i++) ok = b[i] == 'V' && !memcmp(b + i, mark, sizeof(mark) - 1);
        HeapFree(GetProcessHeap(), 0, b);
    }
    CloseHandle(h);
    return ok;
}

/* May Setup have this file, named in its log, deleted at the restart? The log is
 * in a folder every user can write to. So: only in Windows' system folders and
 * VistaExt's own, and only a file moved out of the way by install.cmd
 * (<name>.vxoldN) or one that carries VistaExt's mark. */
static BOOL ours_to_delete(const WCHAR *w)
{
    static const WCHAR *const places[] = { L"\\System32\\", L"\\SysWOW64\\", L"\\Sysnative\\" };
    WCHAR win[MAX_PATH], pf[MAX_PATH];
    const WCHAR *file = w, *p;
    SIZE_T n = GetSystemWindowsDirectoryW(win, MAX_PATH);
    BOOL here = FALSE, old = FALSE;
    unsigned i;
    for (p = w; *p; p++) {
        if (*p == '/' || (p[0] == '.' && p[1] == '.')) return FALSE;
        if (*p == '\\') file = p + 1;
    }
    for (p = file; *p; p++) if (!vx_wcsnicmp(p, L".vxold", 6)) old = TRUE;
    if (n && n < MAX_PATH && !vx_wcsnicmp(w, win, n))
        for (i = 0; i < 3; i++) if (!vx_wcsnicmp(w + n, places[i], vx_wcslen(places[i]))) here = TRUE;
    vx_folder(pf);
    n = vx_wcslen(pf);
    if (n > 3 && !vx_wcsnicmp(w, pf, n) && w[n] == '\\') return TRUE;      /* (only administrators write there) */
    return here && (old || marked_ours(w));
}

static int delete_logged_at_restart(const char *key, BOOL and_off)
{
    HANDLE h = CreateFileW(g_log, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size = h != INVALID_HANDLE_VALUE ? GetFileSize(h, NULL) : 0, got = 0, i, kl = (DWORD)vx_strlen(key);
    char *b = size && size < (8u << 20) ? HeapAlloc(GetProcessHeap(), 0, size + 1) : NULL;
    int later = 0;
    BOOL (WINAPI *off)(PVOID *) = (BOOL (WINAPI *)(PVOID *))(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                                                                                "Wow64DisableWow64FsRedirection");
    BOOL (WINAPI *on)(PVOID) = (BOOL (WINAPI *)(PVOID))(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                                                                           "Wow64RevertWow64FsRedirection");
    PVOID redir = NULL;
    BOOL wow = FALSE;
    IsWow64Process(GetCurrentProcess(), &wow);
    if (wow && off && !off(&redir)) wow = FALSE;
    if (b && ReadFile(h, b, size, &got, NULL)) {
        b[got] = 0;
        for (i = 0; i + kl < got; i++) {
            DWORD e;
            WCHAR w[MAX_PATH], o[MAX_PATH + 20];
            if (memcmp(b + i, key, kl)) continue;
            i += kl;
            for (e = i; e < got && b[e] != '\r' && b[e] != '\n'; e++) ;
            b[e] = 0;
            if (MultiByteToWideChar(CP_OEMCP, 0, b + i, -1, w, MAX_PATH) && ours_to_delete(w) && MoveFileExW(w, NULL, MOVEFILE_DELAY_UNTIL_REBOOT)) {
                later++;
                if (and_off) {
                    SIZE_T n = vx_wcslen(w);
                    while (n && w[n - 1] != '\\') n--;
                    /* (not for a file that is in VistaExt.off already) */
                    if (n >= 14 && !vx_wcsnicmp(w + n - 14, L"\\VistaExt.off\\", 14)) n = 0;
                    if (n) {
                        vx_memcpy(o, w, n * sizeof(WCHAR));
                        o[n] = 0;
                        vx_wcscatn(o, L"VistaExt.off\\", MAX_PATH + 20);
                        vx_wcscatn(o, w + n, MAX_PATH + 20);
                        MoveFileExW(o, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
                    }
                }
            }
            i = e;
        }
    }
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (b) HeapFree(GetProcessHeap(), 0, b);
    if (wow && on) on(redir);
    return later;
}

/* ---- System Restore ---------------------------------------------------------------- */
/* srrestoreptapi.h's structures, which are byte-packed */
#pragma pack(push, 1)
typedef struct { DWORD dwEventType, dwRestorePtType; INT64 llSequenceNumber; WCHAR szDescription[256]; } rp_info;
typedef struct { DWORD nStatus; INT64 llSequenceNumber; } rp_status;
#pragma pack(pop)
typedef BOOL (WINAPI *srset_fn)(rp_info *, rp_status *);
static INT64 g_rp_seq;
static srset_fn g_srset;
static BOOL g_rp_uninstall;   /* the restore point is for removing VistaExt */
static BOOL g_rp_wmi;         /* created via WMI SystemRestore (atomic single call) */

/* WMI ROOT\DEFAULT\SystemRestore::CreateRestorePoint: runs out-of-process in
 * native 64-bit wmiprvse.exe, which is required on 64-bit Windows Vista/7/8
 * because 32-bit WOW64 processes cannot call srclient.dll!SRSetRestorePointW.
 * Returns 0 on success, a Win32 error code if SystemRestore returned one, or
 * the COM/WMI HRESULT (0x8xxxxxxx) if WMI itself could not be reached. */
static DWORD wmi_restore_point(const WCHAR *desc, LONG rp_type, BOOL *wmi_ran)
{
    static const GUID clsid_wbem = { 0x4590f811, 0x1d3a, 0x11d0, { 0x89, 0x1f, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24 } };
    static const GUID iid_wbem   = { 0xdc12a687, 0x737f, 0x11cf, { 0x88, 0x4d, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24 } };
    IWbemLocator *loc = NULL;
    IWbemServices *svc = NULL;
    IWbemClassObject *cls = NULL, *in_def = NULL, *in_inst = NULL, *out_inst = NULL;
    BSTR ns = NULL, cname = NULL, mname = NULL;
    HRESULT hr;
    DWORD err = ERROR_GEN_FAILURE;
    *wmi_ran = FALSE;
    hr = CoCreateInstance(&clsid_wbem, NULL, CLSCTX_INPROC_SERVER, &iid_wbem, (void **)&loc);
    if (FAILED(hr) || !loc) return (DWORD)hr;
    ns = SysAllocString(L"ROOT\\DEFAULT");
    cname = SysAllocString(L"SystemRestore");
    mname = SysAllocString(L"CreateRestorePoint");
    if (!ns || !cname || !mname) { err = ERROR_OUTOFMEMORY; goto done; }
    hr = loc->lpVtbl->ConnectServer(loc, ns, NULL, NULL, NULL, 0, NULL, NULL, &svc);
    if (FAILED(hr) || !svc) { err = (DWORD)hr; goto done; }
    CoSetProxyBlanket((IUnknown *)svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL,
                      RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);
    hr = svc->lpVtbl->GetObject(svc, cname, 0, NULL, &cls, NULL);
    if (FAILED(hr) || !cls) { err = (DWORD)hr; goto done; }
    hr = cls->lpVtbl->GetMethod(cls, mname, 0, &in_def, NULL);
    if (FAILED(hr) || !in_def) { err = (DWORD)hr; goto done; }
    hr = in_def->lpVtbl->SpawnInstance(in_def, 0, &in_inst);
    if (FAILED(hr) || !in_inst) { err = (DWORD)hr; goto done; }
    {
        VARIANT v;
        vx_memset(&v, 0, sizeof(v));
        v.vt = VT_BSTR;
        v.bstrVal = SysAllocString(desc);
        if (!v.bstrVal) { err = ERROR_OUTOFMEMORY; goto done; }
        hr = in_inst->lpVtbl->Put(in_inst, L"Description", 0, &v, 0);
        VariantClear(&v);
        if (FAILED(hr)) { err = (DWORD)hr; goto done; }

        v.vt = VT_I4;
        v.lVal = rp_type;
        hr = in_inst->lpVtbl->Put(in_inst, L"RestorePointType", 0, &v, 0);
        if (FAILED(hr)) { err = (DWORD)hr; goto done; }

        v.vt = VT_I4;
        v.lVal = 100; /* BEGIN_SYSTEM_CHANGE */
        hr = in_inst->lpVtbl->Put(in_inst, L"EventType", 0, &v, 0);
        if (FAILED(hr)) { err = (DWORD)hr; goto done; }
    }
    hr = svc->lpVtbl->ExecMethod(svc, cname, mname, 0, NULL, in_inst, &out_inst, NULL);
    if (FAILED(hr)) { err = (DWORD)hr; goto done; }
    *wmi_ran = TRUE;
    err = 0;
    if (out_inst) {
        VARIANT rv;
        vx_memset(&rv, 0, sizeof(rv));
        if (SUCCEEDED(out_inst->lpVtbl->Get(out_inst, L"ReturnValue", 0, &rv, NULL, NULL))) {
            if (rv.vt == VT_I4) err = (DWORD)rv.lVal;
            else if (rv.vt == VT_UI4) err = rv.ulVal;
            VariantClear(&rv);
        }
    }
done:
    if (out_inst) out_inst->lpVtbl->Release(out_inst);
    if (in_inst) in_inst->lpVtbl->Release(in_inst);
    if (in_def) in_def->lpVtbl->Release(in_def);
    if (cls) cls->lpVtbl->Release(cls);
    if (svc) svc->lpVtbl->Release(svc);
    if (loc) loc->lpVtbl->Release(loc);
    if (ns) SysFreeString(ns);
    if (cname) SysFreeString(cname);
    if (mname) SysFreeString(mname);
    return err;
}

static DWORD sr_restore_point(BOOL begin, BOOL keep)
{
    rp_info ri;
    rp_status st;
    if (!g_srset) {
        WCHAR p[MAX_PATH];
        HMODULE h = NULL;
        UINT n = GetSystemDirectoryW(p, MAX_PATH);          /* System32's, never one next to the setup */
        if (n && n < MAX_PATH - 16) { vx_wcscatn(p, L"\\srclient.dll", MAX_PATH); h = LoadLibraryW(p); }
        if (!h || !(g_srset = (srset_fn)(void *)GetProcAddress(h, "SRSetRestorePointW"))) return ERROR_SERVICE_DISABLED;
    }
    vx_memset(&ri, 0, sizeof(ri));
    vx_memset(&st, 0, sizeof(st));
    ri.dwEventType = begin ? 100 /* BEGIN_SYSTEM_CHANGE */ : 101 /* END_SYSTEM_CHANGE */;
    ri.dwRestorePtType = keep ? (g_rp_uninstall ? 1 /* APPLICATION_UNINSTALL */ : 0 /* APPLICATION_INSTALL */)
                            : 13 /* CANCELLED_OPERATION */;
    if (begin) ri.dwRestorePtType = g_rp_uninstall ? 1 : 0;
    ri.llSequenceNumber = begin ? 0 : g_rp_seq;
    vx_wcscpyn(ri.szDescription, g_rp_uninstall ? L"Before removing VistaExt" : L"Before installing VistaExt", 256);
    if (!g_srset(&ri, &st)) return st.nStatus ? st.nStatus : ERROR_GEN_FAILURE;
    if (begin) g_rp_seq = st.llSequenceNumber;
    return 0;
}

/* 0: done; otherwise a Windows error code or HRESULT. On 64-bit Windows
 * (WOW64), use WMI SystemRestore::CreateRestorePoint first so the call runs
 * natively in 64-bit wmiprvse.exe instead of failing in 32-bit srclient.dll. */
static DWORD restore_point(BOOL begin, BOOL keep)
{
    BOOL wow = FALSE;
    const WCHAR *desc = g_rp_uninstall ? L"Before removing VistaExt" : L"Before installing VistaExt";
    LONG rp_type = g_rp_uninstall ? 1 /* APPLICATION_UNINSTALL */ : 0 /* APPLICATION_INSTALL */;
    if (!begin) {
        if (g_rp_wmi) return 0; /* WMI CreateRestorePoint commits atomically in one call */
        return sr_restore_point(FALSE, keep);
    }
    g_rp_wmi = FALSE;
    IsWow64Process(GetCurrentProcess(), &wow);
    if (wow) {
        BOOL wmi_ran = FALSE;
        DWORD we = wmi_restore_point(desc, rp_type, &wmi_ran);
        if (!we) { g_rp_wmi = TRUE; return 0; }
        /* If SystemRestore itself answered (e.g. ERROR_SERVICE_DISABLED), report
         * that directly; only fall back to srclient if WMI itself failed. */
        if (wmi_ran) return we;
        {
            DWORD se = sr_restore_point(TRUE, keep);
            return se ? we : 0;
        }
    }
    {
        DWORD se = sr_restore_point(TRUE, keep);
        if (!se) return 0;
        if (se == ERROR_BAD_ENVIRONMENT || se == ERROR_NOT_SUPPORTED || se == ERROR_GEN_FAILURE) {
            BOOL wmi_ran = FALSE;
            DWORD we = wmi_restore_point(desc, rp_type, &wmi_ran);
            if (!we) { g_rp_wmi = TRUE; return 0; }
        }
        return se;
    }
}

static const WCHAR *rp_reason(DWORD e)
{
    switch (e) {
    case ERROR_SERVICE_DISABLED:
    case 0x80070422u:
        return L"System Restore (or Volume Shadow Copy) is turned off on this PC (Control Panel > System > System Protection).";
    case ERROR_SERVICE_NOT_ACTIVE:
    case 0x80070426u:
        return L"The System Restore or Volume Shadow Copy (VSS) service is not running.";
    case ERROR_DISK_FULL:        return L"There is not enough free disk space for a restore point.";
    case ERROR_ACCESS_DENIED:    return L"Windows refused (access denied).";
    case ERROR_TIMEOUT:          return L"Windows did not answer in time.";
    case ERROR_ALREADY_EXISTS:   return L"Windows skipped it because a restore point was already created recently.";
    case ERROR_BAD_ENVIRONMENT:
    case ERROR_NOT_SUPPORTED:    return L"Windows reported that System Restore is not supported in this environment.";
    }
    return L"Windows reported an error while creating the restore point.";
}

/* a restore point, if wanted; FALSE: it failed, and the user gives up */
static BOOL begin_restore_point(BOOL wanted, BOOL *made, const ui_calls *ui)
{
    DWORD e;
    WCHAR why[360];
    if (!wanted) return TRUE;
    if (ui) ui->say(ui->wnd, L"Creating a System Restore point. This can take a minute or two...");
    if (!(e = restore_point(TRUE, TRUE))) { *made = TRUE; return TRUE; }
    if (e >= 0x80000000u) wsprintfW(why, L"%s (0x%08X)", rp_reason(e), (unsigned)e);
    else wsprintfW(why, L"%s (error %u)", rp_reason(e), (unsigned)e);
    return !ui || ui->rp_failed(ui->wnd, why, g_rp_uninstall);
}

/* ---- the install --------------------------------------------------------------- */
BOOL install_changed(const install_job *j) { return j->code != 1 && j->code != 4 && j->code != 5 && j->code != 9009; }

static void unpack_and_install(install_job *j)
{
    WCHAR dir[MAX_PATH], script[MAX_PATH + 32], self[MAX_PATH], to[MAX_PATH + 32], l[300];
    setup_log_path();
    j->code = 5;
    if (!private_dir(L"VistaExtSetup", dir)) return;
    if (!extract(dir)) { remove_tree(dir); return; }
    /* a copy of this setup goes with it, for uninstalling from Programs and Features */
    GetModuleFileNameW(NULL, self, MAX_PATH);
    wsprintfW(to, L"%s\\VistaExtSetup.exe", dir);
    CopyFileW(self, to, FALSE);
    wsprintfW(script, L"%s\\install.cmd", dir);
    j->code = run_script(script, j->noauto ? L"/quiet /force /noauto" : L"/quiet /force");
    remove_tree(dir);
    log_line("file(s) added", j->line, 300);
    j->noservice = log_line("service is not running", l, 300);
    /* an update: the old copies running programs still have go at the restart */
    j->inuse = delete_logged_at_restart("old copy deleted at restart: ", FALSE);
    j->off = log_line("is switched off", l, 300);
}

BOOL runtimes_wanted(void)
{
    static const WCHAR *names[] = { L"mscpvx.dll", L"d3dcvx.dll" };
    WCHAR p[MAX_PATH];
    DWORD maj = 0, min = 0;
    BOOL wow = FALSE;
    int i;
    vx_real_version(&maj, &min);
    if (maj != 6 || min != 0) return FALSE;
    IsWow64Process(GetCurrentProcess(), &wow);
    for (i = 0; i < 2; i++) {
        if (!GetWindowsDirectoryW(p, MAX_PATH - 40)) return FALSE;
        vx_wcscatn(p, wow ? L"\\Sysnative\\" : L"\\System32\\", MAX_PATH);
        vx_wcscatn(p, names[i], MAX_PATH);
        if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) return TRUE;
    }
    return FALSE;
}

static void get_runtimes(install_job *j, const ui_calls *ui)
{
    WCHAR vx[MAX_PATH], cmd[MAX_PATH + 40];
    if (!j->runtimes || !install_changed(j) || !runtimes_wanted()) return;
    if (ui) ui->say(ui->wnd, L"Getting Microsoft's newest runtimes from Microsoft (about 45 MB). VistaExt itself is installed already...");
    vx_folder(vx);
    wsprintfW(cmd, L"\"%s\\vxctl.exe\" runtimes get", vx);
    j->rt_failed = run_hidden(cmd, TRUE) != 0;
}

void install_run(install_job *j, const ui_calls *ui)
{
    if (!begin_restore_point(j->rp, &j->rp_made, ui)) { j->code = 4; return; }
    if (ui) {
        WCHAR t[160];
        DWORD maj = 0, min = 0;
        BOOL wow = FALSE;
        vx_real_version(&maj, &min);
        IsWow64Process(GetCurrentProcess(), &wow);              /* (setup itself is 32-bit) */
        wsprintfW(t, L"%s VistaExt for Windows %s (%s)...", g_existing ? L"Updating" : L"Installing",
                  maj != 6 ? L"10+" : min == 0 ? L"Vista" : min == 1 ? L"7" : min == 2 ? L"8" : L"8.1",
                  wow ? L"64-bit" : L"32-bit");
        ui->say(ui->wnd, t);
    }
    unpack_and_install(j);
    if (j->rp_made) restore_point(FALSE, install_changed(j));
    get_runtimes(j, ui);
}

static int do_uninstall(BOOL fromtemp, BOOL rp);

static int do_install(BOOL noauto, BOOL rp, BOOL runtimes)
{
    DWORD maj = 0, min = 0;
    const WCHAR *point, *why;
    static install_job j;
    vx_real_version(&maj, &min);
    if (!(maj == 6 && min <= 3)) {
        if (g_quiet || !setup_ask(L"VistaExt is not made for this version of Windows",
                                  L"It is for Windows Vista, 7, 8 and 8.1. This Windows is newer and already has what VistaExt adds.",
                                  L"&Install anyway")) return 3;
    }
    if (!service_pack_ok(&point, &why)) {
        if (!g_quiet) setup_tell(TD_WARNING_ICON, point, why);
        return 3;
    }
    /* before anything is asked or changed: a setup file that is not whole
     * (a download that broke off, a bad disk) would install damaged files */
    if (!payload_whole()) {
        if (!g_quiet) setup_tell(TD_ERROR_ICON, L"This setup file is damaged",
                                 L"It is not the file that was published: part of it is missing or changed, as after a download "
                                 L"that broke off. Nothing was installed. Download VistaExtSetup.exe again.");
        return 5;
    }
    g_existing = installed_version(g_oldver, 64);
    g_cmp = g_existing ? cmp_version(g_oldver, VX_THIS_VERSION) : -1;
    if (!g_quiet) {
        BOOL remove = FALSE, remove_rp = TRUE;
        int r = wizard(noauto, runtimes, &remove, &remove_rp);
        return remove ? do_uninstall(FALSE, remove_rp) : r;
    }
    j.noauto = noauto;
    j.rp = rp;
    j.runtimes = runtimes;
    install_run(&j, NULL);
    return (int)j.code;
}

/* The programs that need VistaExt: the registered ones (not setup programs,
 * which are done once they have run), and files an earlier version changed
 * (Repatch: while it was switched off). Shown by their folder ("Mozilla
 * Firefox"), each once; at most <max>. Returns how many there are. */
static int affected_programs(WCHAR *out, SIZE_T cch, int max)
{
    static const WCHAR *keys[] = { VX_REG_ROOT L"\\Patched", VX_REG_ROOT L"\\Memory", VX_REG_ROOT L"\\Repatch" };
    WCHAR seen[40][64], name[MAX_PATH + 8];
    int nseen = 0, total = 0;
    unsigned i;
    out[0] = 0;
    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        HKEY k;
        DWORD idx, n, type, cb;
        WCHAR kind[16];
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, keys[i], 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) continue;
        for (idx = 0; ; idx++) {
            WCHAR *e, *f, label[64];
            int j;
            n = MAX_PATH + 8;
            if (RegEnumValueW(k, idx, name, &n, NULL, NULL, NULL, NULL)) break;
            if (n < 4 || name[1] != ':') continue;
            cb = sizeof(kind) - sizeof(WCHAR);
            vx_memset(kind, 0, sizeof(kind));
            if (!RegQueryValueExW(k, name, NULL, &type, (BYTE *)kind, &cb) && type == REG_SZ &&
                (!vx_wcsicmp(kind, L"setup") || !vx_wcsicmp(kind, L"watch"))) continue;
            if (name[n - 1] == '\\') name[--n] = 0;            /* a folder */
            else {                                               /* a file: its folder */
                for (e = name + n; e > name && e[-1] != '\\'; e--) ;
                if (e > name) e[-1] = 0;
            }
            for (f = name + vx_wcslen(name); f > name && f[-1] != '\\'; f--) ;
            if (!*f) continue;
            vx_wcscpyn(label, f, 64);
            for (j = 0; j < nseen && vx_wcsicmp(seen[j], label); j++) ;
            if (j < nseen) continue;
            if (nseen < 40) vx_wcscpyn(seen[nseen++], label, 64);
            if (++total <= max) {
                vx_wcscatn(out, L"\n", cch);
                vx_wcscatn(out, label, cch);
            }
        }
        RegCloseKey(k);
    }
    if (total > max) {
        WCHAR more[64];
        wsprintfW(more, L"\nand %d more", total - max);
        vx_wcscatn(out, more, cch);
    }
    return total;
}

/* what a running program still had ("still in use" in the log) goes when
 * Windows restarts, with what uninstall.cmd kept for a retry */
static int remove_at_restart(const WCHAR *vx)
{
    static const WCHAR *left[] = { L"installed.txt", L"uninstall.cmd", L"vxauto.exe", L"VistaExtSetup.exe" };
    static const WCHAR *dirs[] = { L"\\System32\\VistaExt.off", L"\\SysWOW64\\VistaExt.off" };
    WCHAR f[MAX_PATH + 32];
    int later = delete_logged_at_restart("still in use: ", TRUE);
    unsigned k;
    BOOL (WINAPI *off)(PVOID *) = (BOOL (WINAPI *)(PVOID *))(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                                                                                "Wow64DisableWow64FsRedirection");
    BOOL (WINAPI *on)(PVOID) = (BOOL (WINAPI *)(PVOID))(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                                                                           "Wow64RevertWow64FsRedirection");
    PVOID redir = NULL;
    BOOL wow = FALSE;
    if (!later) return 0;
    IsWow64Process(GetCurrentProcess(), &wow);
    if (wow && off && !off(&redir)) wow = FALSE;
    for (k = 0; k < sizeof(left) / sizeof(left[0]); k++) {
        wsprintfW(f, L"%s\\%s", vx, left[k]);
        if (GetFileAttributesW(f) != INVALID_FILE_ATTRIBUTES) MoveFileExW(f, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
    MoveFileExW(vx, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);           /* the folder, once empty */
    for (k = 0; k < sizeof(dirs) / sizeof(dirs[0]); k++) {        /* VistaExt's folders in the system folders, too */
        GetWindowsDirectoryW(f, MAX_PATH);
        vx_wcscatn(f, dirs[k], MAX_PATH + 32);
        if (GetFileAttributesW(f) != INVALID_FILE_ATTRIBUTES) MoveFileExW(f, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
    if (wow && on) on(redir);
    return later;
}

/* A restore point (the backup), the switch off, then uninstall.cmd removes
 * every file VistaExt added and puts back every program file it changed.
 * Programs the user installed stay; those made for newer Windows stop
 * starting. */
void uninstall_run(uninstall_job *j, const ui_calls *ui)
{
    WCHAR vx[MAX_PATH], exe[MAX_PATH + 32], cmd[MAX_PATH + 64], l[300];
    HANDLE h;
    vx_folder(vx);
    setup_log_path();
    h = CreateFileW(g_log, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        BY_HANDLE_FILE_INFORMATION fi;
        if (GetFileInformationByHandle(h, &fi) && (fi.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            CloseHandle(h);
            DeleteFileW(g_log);
        } else {
            CloseHandle(h);
        }
    }
    g_rp_uninstall = TRUE;
    if (!begin_restore_point(j->rp, &j->rp_made, ui)) { j->code = 4; return; }

    /* off: programs stop getting VistaExt, patched files are put back, its
     * system files move aside (also those of a VistaExt without this step
     * are then removed by uninstall.cmd the same way) */
    if (ui) ui->say(ui->wnd, L"Turning VistaExt off...");
    wsprintfW(exe, L"%s\\vxauto.exe", vx);
    if (GetFileAttributesW(exe) != INVALID_FILE_ATTRIBUTES) {
        wsprintfW(cmd, L"\"%s\" /disable", exe);
        run_hidden(cmd, TRUE);
    }

    if (ui) ui->say(ui->wnd, L"Removing VistaExt and putting changed programs back...");
    wsprintfW(exe, L"%s\\uninstall.cmd", vx);
    j->code = run_script_ex(exe, L"/quiet", TRUE);
    /* uninstall.cmd deletes itself last when everything is gone, and cmd
     * then ends with an error of its own (the script it was reading is
     * gone): what counts is what it reported. It stops before removing
     * anything when a changed program is running ("Nothing has been
     * removed"), or without administrator rights. */
    if (log_line("Nothing has been removed", l, 300) || log_line("Run as administrator", l, 300)) { if (!j->code) j->code = 1; }
    else if (log_line("VistaExt has been removed", l, 300) || log_line("are in use. Restart Windows", l, 300)) j->code = 0;
    if (j->rp_made) restore_point(FALSE, TRUE);                  /* (switched off at least) */
    if (j->code) { j->running = log_line("because they are running", l, 300); return; }
    j->later = remove_at_restart(vx);
    /* the last trace: setup.log (this removal's own log) and the folder go
     * when Windows restarts (Windows Installer packages msifix kept, if
     * any, stay: removing them would break repairing those programs) */
    MoveFileExW(g_log, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
    if (vx_shared_folder(VX_FOLDER_PROGRAMDATA, l)) {
        vx_wcscatn(l, L"\\VistaExt", 300);
        MoveFileExW(l, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
}

/* Running from the folder that is about to be removed: continue from a
 * temporary copy, which Windows deletes at the next restart. It is in a folder
 * only administrators can change: the copy runs as administrator, and loads
 * DLLs from its own folder first. */
static BOOL continue_from_temp(const WCHAR *vx, BOOL rp)
{
    WCHAR self[MAX_PATH], dir[MAX_PATH + 40], copy[MAX_PATH + 80], c[MAX_PATH + 160];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    GetModuleFileNameW(NULL, self, MAX_PATH);
    {
        SIZE_T n = vx_wcslen(vx);
        if (vx_wcsnicmp(self, vx, n) || (self[n] != '\\' && self[n] != 0)) return FALSE;
    }
    if (!private_dir(L"VistaExtUninstall", dir)) return FALSE;
    wsprintfW(copy, L"%s\\VistaExtSetup.exe", dir);
    if (!CopyFileW(self, copy, FALSE)) { RemoveDirectoryW(dir); return FALSE; }
    wsprintfW(c, L"\"%s\" /uninstall /fromtemp%s%s", copy, g_quiet ? L" /quiet" : L"",
              rp ? L" /restorepoint" : L" /norestorepoint");
    vx_memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessW(NULL, c, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) { remove_tree(dir); return FALSE; }
    MoveFileExW(copy, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
    MoveFileExW(dir, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);          /* after the file: then empty */
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return TRUE;
}

static int do_uninstall(BOOL fromtemp, BOOL rp)
{
    static uninstall_job j;
    WCHAR vx[MAX_PATH], script[MAX_PATH + 32];
    vx_folder(vx);
    if (!fromtemp && continue_from_temp(vx, rp)) return 0;
    wsprintfW(script, L"%s\\uninstall.cmd", vx);
    if (GetFileAttributesW(script) == INVALID_FILE_ATTRIBUTES) {
        if (!g_quiet) setup_tell(TD_INFORMATION_ICON, L"VistaExt is not installed", L"Its files are not on this PC.");
        return 0;
    }
    j.rp = rp;
    j.nprogs = affected_programs(j.progs, 1500, 12);
    if (!g_quiet) return uninstall_window(&j);
    uninstall_run(&j, NULL);
    return (int)j.code;
}

/* DLLs that Windows' own DLLs load by name come from System32 only, never
 * from the setup's folder (Downloads): Microsoft Learn, "Dynamic-Link Library
 * Security". SetDefaultDllDirectories is on Windows 8, and on Vista and 7
 * with KB2533623; without it, SetDllDirectory("") at least takes the current
 * folder out of the search.
 * The first window is made before that: Vista's user32 loads the visual
 * style then, and cannot any more afterwards (the windows would have the
 * classic look). uxtheme is loaded with its path first, for the same reason. */
static void safe_dll_search(void)
{
    BOOL (WINAPI *sdd)(DWORD) = (BOOL (WINAPI *)(DWORD))(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                                                                             "SetDefaultDllDirectories");
    static const WCHAR *first[] = { L"\\uxtheme.dll", L"\\dwmapi.dll" };
    WCHAR p[MAX_PATH];
    HWND w;
    unsigned i;
    for (i = 0; i < 2; i++) {
        GetSystemDirectoryW(p, MAX_PATH - 20);
        vx_wcscatn(p, first[i], MAX_PATH);
        LoadLibraryW(p);
    }
    if ((w = CreateWindowExW(0, L"STATIC", NULL, WS_POPUP, 0, 0, 0, 0, NULL, NULL, NULL, NULL))) DestroyWindow(w);
    if (!sdd || !sdd(0x00000800 /* LOAD_LIBRARY_SEARCH_SYSTEM32 */)) SetDllDirectoryW(L"");
}

/* The scripts see by these variables that they run in the 32-bit command prompt
 * of a 64-bit Windows (and change to the other one). Windows sets them when a
 * 64-bit program starts a 32-bit one; started another way, they can be missing
 * on Vista. */
static void native_environment(void)
{
    WCHAR v[MAX_PATH], *e;
    BOOL wow = FALSE;
    if (!IsWow64Process(GetCurrentProcess(), &wow) || !wow) return;
    if (!GetEnvironmentVariableW(L"PROCESSOR_ARCHITEW6432", v, MAX_PATH)) SetEnvironmentVariableW(L"PROCESSOR_ARCHITEW6432", L"AMD64");
    if (GetEnvironmentVariableW(L"ProgramW6432", v, MAX_PATH)) return;
    vx_folder(v);
    for (e = v + vx_wcslen(v); e > v && *e != '\\'; e--) ;
    *e = 0;
    SetEnvironmentVariableW(L"ProgramW6432", v);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cl, int show)
{
    int argc = 0, i;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    BOOL uninstall = FALSE, noauto = FALSE, fromtemp = FALSE, rp = FALSE, norp = FALSE, runtimes = TRUE;
    safe_dll_search();
    native_environment();
    for (i = 1; argv && i < argc; i++) {
        if (!vx_wcsicmp(argv[i], L"/quiet") || !vx_wcsicmp(argv[i], L"/S")) g_quiet = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/uninstall")) uninstall = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/noauto")) noauto = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/noruntimes")) runtimes = FALSE;
        else if (!vx_wcsicmp(argv[i], L"/fromtemp")) fromtemp = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/restorepoint")) rp = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/norestorepoint")) norp = TRUE;
    }
    /* System Restore and Explorer are reached through COM */
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    CoInitializeSecurity(NULL, -1, NULL, NULL, RPC_C_AUTHN_LEVEL_PKT_PRIVACY, RPC_C_IMP_LEVEL_IMPERSONATE, NULL,
                         EOAC_DYNAMIC_CLOAKING, NULL);
    return uninstall ? do_uninstall(fromtemp, norp ? FALSE : (rp || !g_quiet)) : do_install(noauto, rp, runtimes);
}

void WinMainCRTStartup(void)
{
    ExitProcess((UINT)wWinMain(GetModuleHandleW(NULL), NULL, GetCommandLineW(), SW_SHOWDEFAULT));
}
