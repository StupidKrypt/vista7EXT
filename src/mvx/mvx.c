/* mvx.dll - msi companion: setups that install their package themselves.
 *
 * A package opened by the user goes through msifix (vxpatch/explorer.c). A setup
 * (WiX' "Burn": the EA app and many others) hands its package to
 * MsiInstallProduct instead, and then Windows Installer's service checks the
 * package's conditions ("needs Windows 8.1") against the real Windows, whatever
 * the setup itself is told. So msifix looks at the package here as well: one
 * that needs a change is installed from a fixed copy, kept for repairs, with the
 * same product and package codes; any other as it is.
 *
 * Other setups (InstallShield's, Advanced Installer's) start "msiexec /i <package>".
 * vxload sees that (start.c) and asks here for the command line to use.
 *
 * Programs import msi.dll by number (so does Microsoft's msi.lib): the numbers
 * are the same on Vista, 7 and 8 (third_party/winexports/msi.ords).
 *
 * Microsoft Learn: msiexec (Command-Line Options), MsiInstallProductW, LaunchCondition table, VersionNT. */
#include "../common/vx.h"
#include <msi.h>

#define FIXED 100                   /* msifix /prepare: there is a fixed copy, its path was written */
#define WAIT_MAX (15 * 60 * 1000)

/* the installed msifix.exe. Not from the environment: a setup with administrator
 * rights may have been started with somebody else's. */
static BOOL msifix_path(WCHAR *out /* MAX_PATH */)
{
    HKEY k;
    DWORD cb = (MAX_PATH - 30) * sizeof(WCHAR), type = 0;
    LONG r;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion", 0,
                      KEY_QUERY_VALUE | KEY_WOW64_64KEY, &k)) return FALSE;
    r = RegQueryValueExW(k, L"ProgramFilesDir", NULL, &type, (BYTE *)out, &cb);
    RegCloseKey(k);
    if (r || type != REG_SZ || cb < 2 * sizeof(WCHAR)) return FALSE;
    out[cb / sizeof(WCHAR) < MAX_PATH - 30 ? cb / sizeof(WCHAR) : MAX_PATH - 31] = 0;
    vx_wcscatn(out, L"\\VistaExt\\msifix.exe", MAX_PATH);
    return GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES;
}

/* what msifix wrote until it ended: a path in UTF-8. Not read until the pipe
 * closes: another program started meanwhile can have inherited its other end. */
static BOOL read_path(HANDLE pipe, HANDLE process, WCHAR *out /* MAX_PATH + 16 */)
{
    char b[(MAX_PATH + 16) * 3];
    DWORD n = 0, got, there, t0 = GetTickCount();
    BOOL ended = FALSE;
    for (;;) {
        while (n < sizeof(b) && PeekNamedPipe(pipe, NULL, 0, NULL, &there, NULL) && there &&
               ReadFile(pipe, b + n, sizeof(b) - n, &got, NULL) && got) n += got;
        if (ended || n == sizeof(b)) break;
        if (GetTickCount() - t0 >= WAIT_MAX) { TerminateProcess(process, 1); return FALSE; }
        ended = WaitForSingleObject(process, 20) == WAIT_OBJECT_0;
    }
    if (!n || n == sizeof(b)) return FALSE;
    n = (DWORD)MultiByteToWideChar(CP_UTF8, 0, b, (int)n, out, MAX_PATH + 15);
    out[n] = 0;
    return n > 0;
}

/* TRUE: install "out" in place of the package */
static BOOL prepare(const WCHAR *package, WCHAR *out /* MAX_PATH + 16 */)
{
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    WCHAR exe[MAX_PATH], full[MAX_PATH], *cmd;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    HANDLE r, w;
    DWORD n, code = 0;
    BOOL ok;
    for (n = 0; package[n]; n++) if (package[n] == ':' && package[n + 1] == '/') return FALSE;      /* http://... */
    n = GetFullPathNameW(package, MAX_PATH, full, NULL);
    if (!n || n >= MAX_PATH || GetFileAttributesW(full) == INVALID_FILE_ATTRIBUTES || !msifix_path(exe)) return FALSE;
    if (!(cmd = HeapAlloc(GetProcessHeap(), 0, (2 * MAX_PATH + 40) * sizeof(WCHAR)))) return FALSE;
    wsprintfW(cmd, L"\"%s\" /prepare \"%s\"", exe, full);
    ok = CreatePipe(&r, &w, &sa, 0);
    if (ok) {
        SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);
        vx_memset(&si, 0, sizeof(si));
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = si.hStdError = w;
        ok = CreateProcessW(exe, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
        CloseHandle(w);
        if (ok) {
            ok = read_path(r, pi.hProcess, out);
            if (WaitForSingleObject(pi.hProcess, 5000) || !GetExitCodeProcess(pi.hProcess, &code) || code != FIXED) ok = FALSE;
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        CloseHandle(r);
    }
    HeapFree(GetProcessHeap(), 0, cmd);
    return ok;
}

VX_EXPORT UINT WINAPI vx_MsiInstallProductW(LPCWSTR package, LPCWSTR args)
{
    WCHAR fixed[MAX_PATH + 16];
    VX_TRACE("MsiInstallProductW");
    return MsiInstallProductW(package && package[0] && prepare(package, fixed) ? fixed : package, args);
}

/* the same for an ANSI name: <package>, or <a> with the fixed one's */
static LPCSTR prepare_a(LPCSTR package, char *a /* (MAX_PATH + 16) * 2 */)
{
    WCHAR w[MAX_PATH], fixed[MAX_PATH + 16];
    BOOL lost = FALSE;
    return package && package[0] && MultiByteToWideChar(CP_ACP, 0, package, -1, w, MAX_PATH) && prepare(w, fixed) &&
           WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, fixed, -1, a, (MAX_PATH + 16) * 2, NULL, &lost) && !lost ? a : package;
}

/* (the arguments stay as they are, so the ANSI functions are called) */
VX_EXPORT UINT WINAPI vx_MsiInstallProductA(LPCSTR package, LPCSTR args)
{
    char a[(MAX_PATH + 16) * 2];
    VX_TRACE("MsiInstallProductA");
    return MsiInstallProductA(prepare_a(package, a), args);
}

VX_EXPORT UINT WINAPI vx_MsiOpenPackageA(LPCSTR package, MSIHANDLE *prod)
{
    char a[(MAX_PATH + 16) * 2];
    VX_TRACE("MsiOpenPackageA");
    return MsiOpenPackageA(prepare_a(package, a), prod);
}

VX_EXPORT UINT WINAPI vx_MsiOpenPackageExA(LPCSTR package, DWORD opts, MSIHANDLE *prod)
{
    char a[(MAX_PATH + 16) * 2];
    VX_TRACE("MsiOpenPackageExA");
    return MsiOpenPackageExA(prepare_a(package, a), opts, prod);
}

VX_EXPORT UINT WINAPI vx_MsiOpenPackageW(LPCWSTR package, MSIHANDLE *prod)
{
    WCHAR fixed[MAX_PATH + 16];
    VX_TRACE("MsiOpenPackageW");
    return MsiOpenPackageW(package && package[0] && prepare(package, fixed) ? fixed : package, prod);
}

VX_EXPORT UINT WINAPI vx_MsiOpenPackageExW(LPCWSTR package, DWORD opts, MSIHANDLE *prod)
{
    WCHAR fixed[MAX_PATH + 16];
    VX_TRACE("MsiOpenPackageExW");
    return MsiOpenPackageExW(package && package[0] && prepare(package, fixed) ? fixed : package, opts, prod);
}

/* ---- "msiexec /i <package>" ------------------------------------------------------- */
typedef struct { const WCHAR *from, *to; } span;

/* the next argument, with its quotes; a quoted part may be anywhere in it (/i"a b.msi") */
static span next_arg(const WCHAR *s)
{
    span a;
    BOOL quoted = FALSE;
    while (*s == ' ' || *s == '\t') s++;
    for (a.from = s; *s && (quoted || (*s != ' ' && *s != '\t')); s++) if (*s == '"') quoted = !quoted;
    a.to = s;
    return a;
}

/* the package that is to be installed: the argument after /i or /package, or the
 * rest of it (/i"a b.msi", /iC:\a.msi) */
static BOOL package_arg(const WCHAR *cmd, span *pkg)
{
    static const WCHAR *const options[] = { L"package", L"i" };
    span a = next_arg(cmd);                                     /* msiexec itself */
    int i;
    for (a = next_arg(a.to); a.from < a.to; a = next_arg(a.to)) {
        if (*a.from != '/' && *a.from != '-') continue;
        for (i = 0; i < 2; i++) {
            SIZE_T n = vx_wcslen(options[i]);
            if ((SIZE_T)(a.to - a.from) < n + 1 || vx_wcsnicmp(a.from + 1, options[i], n)) continue;
            if (a.from + 1 + n == a.to) *pkg = next_arg(a.to);
            else { pkg->from = a.from + 1 + n; pkg->to = a.to; }
            return pkg->from < pkg->to;
        }
    }
    return FALSE;
}

/* For vxload: the command line with the fixed copy in place of the package, from the
 * process heap; NULL: start msiexec as it was asked for. dir: where it is to start. */
VX_EXPORT WCHAR *WINAPI vx_VxPackageCommand(const WCHAR *cmd, const WCHAR *dir)
{
    WCHAR path[MAX_PATH], fixed[MAX_PATH + 16], *out;
    const WCHAR *s;
    SIZE_T n = 0, cch;
    span p;
    if (!package_arg(cmd, &p)) return NULL;
    path[0] = 0;
    for (s = p.from; s < p.to && *s == '"'; s++) ;
    if (p.to - s < 3 || *s == '{') return NULL;                 /* (a product code) */
    if (s[1] != ':' && s[0] != '\\' && dir && dir[0]) {
        vx_wcscpyn(path, dir, MAX_PATH);
        vx_wcscatn(path, L"\\", MAX_PATH);
        n = vx_wcslen(path);
    }
    for (s = p.from; s < p.to; s++) {
        if (*s == '"') continue;
        if (n >= MAX_PATH - 1) return NULL;
        path[n++] = *s;
    }
    path[n] = 0;
    if (!prepare(path, fixed)) return NULL;
    cch = vx_wcslen(cmd) + vx_wcslen(fixed) + 3;
    if (cch > 32767 || !(out = HeapAlloc(GetProcessHeap(), 0, cch * sizeof(WCHAR)))) return NULL;
    vx_wcscpyn(out, cmd, (SIZE_T)(p.from - cmd) + 1);
    vx_wcscatn(out, L"\"", cch);
    vx_wcscatn(out, fixed, cch);
    vx_wcscatn(out, L"\"", cch);
    vx_wcscatn(out, p.to, cch);
    VX_TRACE("msiexec is given VistaExt's copy of the package");
    return out;
}
