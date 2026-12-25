/* prereq.h - Microsoft updates many programs need and this Windows lacks.
 * Used by the setup wizard and VistaExt's window, so both say the same.
 *
 * What is checked, and where it is documented:
 *   Universal C Runtime   System32\ucrtbase.dll. KB2999226, for Vista SP2, 7 SP1, 8 and 8.1
 *                         support.microsoft.com "Update for Universal C Runtime in Windows"
 *   Platform Update       Vista's dwrite.dll and d3d11.dll. KB971644
 *   Shader compiler       d3dcompiler_47.dll: part of 8.1 and later. KB4019990 for 7 SP1 and
 *                         Server 2012 (it installs on 8, tried). For Vista the newest is
 *                         d3dcompiler_43.dll of the DirectX End-User Runtimes (June 2010).
 *                         Programs that draw through ANGLE (Flutter's, Chromium's) have a
 *                         black window without one, unless they bring it along
 *                         support.microsoft.com KB4019990
 *                         "vxctl runtimes" gets 7's on Vista too, with the newest
 *                         Visual C++ runtime, for the programs VistaExt runs
 *                         (runtimes.h): offered once VistaExt is installed, by a
 *                         link of its own (PREREQ_RUNTIMES, ui_link_cb)
 *   Visual C++ runtime    vcruntime140.dll and msvcp140.dll (64-bit: vcruntime140_1.dll), for 64-bit
 *                         and for 32-bit programs, at least 14.40 (not on Vista: 14.16 is its last)
 *   DirectX, June 2010    d3dx9_43.dll, xinput1_3.dll, xaudio2_7.dll, for both kinds
 *   DLL search update     kernel32 has SetDefaultDllDirectories. KB2533623, Vista and 7
 *                         Microsoft Learn, SetDefaultDllDirectories, "Remarks"
 *   .NET Framework 4.5    NDP\v4\Full "Release" >= 378389; the newest for Vista is
 *                         4.6, for 8 4.6.1, for 7 and 8.1 4.8
 *                         Microsoft Learn ".NET Framework & Windows OS versions"
 *   TLS 1.2 on 7 and 8    WinHttp "DefaultSecureProtocols" has 0x800 (KB3140245 does
 *                         not set it itself); on 64-bit Windows in both views
 *                         support.microsoft.com KB3140245 (Windows 8: the package
 *                         for Windows Embedded 8 Standard; Microsoft's Easy fix
 *                         refuses 8: its condition is 7, or 8 as a server). For
 *                         programs VistaExt runs, winhtvx (WinHTTP) and vxload
 *                         (WinINet) turn it on
 *   Updates to 2023 (8)   ntoskrnl.exe at least 6.2.9200.24374, the version of
 *                         KB5028232 (2023-07), the last monthly rollup of Windows
 *                         Embedded 8 Standard, the same Windows as 8 (its manifest
 *                         names 8's own packages; it installs on 8, tried, after
 *                         its servicing stack KB5027575 and a restart). It
 *                         contains MS17-010 and every earlier fix
 *   Updates to 2020       ntoskrnl.exe at least 6.1.7601.24545 (7) or 6.0.6003.20708
 *   (7, Vista)            (Vista), the versions of the last free monthly rollups,
 *                         KB4534310 (7) and Server 2008 SP2's KB4534303 (2020-01),
 *                         from their file lists (support.microsoft.com). Server 2008
 *                         SP2's install on Vista SP2 (tried, x64, after its
 *                         servicing stacks KB4493730 and KB4536953 and SHA-2 support
 *                         KB4474419 v4); the build becomes 6003. Each contains
 *                         MS17-010 and every earlier fix
 *   SHA-2 signing (7,     a servicing package of KB4474419; without it no update since
 *   Vista)                2019 installs. support.microsoft.com KB4472027
 *   MS17-010              srv.sys version, support.microsoft.com KB4023262 (Method 2)
 *   Root updates off      policy DisableRootAutoUpdate = 1, Microsoft Learn "Configure
 *                         Trusted Roots and Disallowed Certificates"
 * Each comes with Microsoft's download address for this Windows (prereq_list).
 * Not checked: root certificates themselves (Windows gets missing ones itself
 * when it needs them, unless that is turned off, above), and TLS 1.2 on Vista:
 * with Server 2008 SP2's KB4019276, its registry values and the updates to 2020,
 * Vista's WinHTTP reached sites that take only TLS 1.2 (tried, x64; which of them
 * did it is not checked), Internet Explorer's WinINet did not, and SChannel still
 * offers no AES-GCM (discord.com failed). Programs VistaExt runs have TLS 1.2
 * with AES-GCM from secvx.dll instead. */
#ifndef VX_PREREQ_H
#define VX_PREREQ_H
#include "vx.h"
#include "toolpath.h"

#define PREREQ_V(a, b, c, d) (((ULONGLONG)(a) << 48) | ((ULONGLONG)(b) << 32) | ((ULONGLONG)(c) << 16) | (ULONGLONG)(d))
#define PREREQ_CCH 8000                      /* room for the whole list */

static BOOL prereq_wow(void)                 /* a 32-bit program on 64-bit Windows */
{
    BOOL wow = FALSE;
    IsWow64Process(GetCurrentProcess(), &wow);
    return wow;
}

/* a file in the real System32, or (wow) in 64-bit Windows' folder for 32-bit programs */
static BOOL prereq_path(WCHAR *p, const WCHAR *file, BOOL wow)
{
    if (!GetWindowsDirectoryW(p, MAX_PATH - 60)) return FALSE;
    vx_wcscatn(p, wow ? L"\\SysWOW64\\" : prereq_wow() ? L"\\Sysnative\\" : L"\\System32\\", MAX_PATH);
    vx_wcscatn(p, file, MAX_PATH);
    return TRUE;
}

static BOOL prereq_file_in(const WCHAR *dll, BOOL wow)
{
    WCHAR p[MAX_PATH];
    return !prereq_path(p, dll, wow) || GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}
static BOOL prereq_file(const WCHAR *dll) { return prereq_file_in(dll, FALSE); }

/* a font file in %windir%\Fonts */
static BOOL prereq_font(const WCHAR *font)
{
    WCHAR p[MAX_PATH];
    if (!GetWindowsDirectoryW(p, MAX_PATH - 40)) return TRUE;
    vx_wcscatn(p, L"\\Fonts\\", MAX_PATH);
    vx_wcscatn(p, font, MAX_PATH);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

static DWORD prereq_dword(const WCHAR *key, const WCHAR *value, REGSAM view)
{
    DWORD v = 0, t = 0, n = sizeof(v);
    HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | view, &k)) return 0;
    if (RegQueryValueExW(k, value, NULL, &t, (BYTE *)&v, &n) || t != REG_DWORD) v = 0;
    RegCloseKey(k);
    return v;
}

static BOOL prereq_tls12(void)
{
    static const WCHAR key[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\WinHttp";
    static const WCHAR val[] = L"DefaultSecureProtocols";
    if (!(prereq_dword(key, val, VX_REG_VIEW) & 0x800)) return FALSE;
    if (sizeof(void *) == 8 || prereq_wow()) return (prereq_dword(key, val, KEY_WOW64_32KEY) & 0x800) != 0;
    return TRUE;
}

/* a servicing package of this update is installed (Component Based
 * Servicing\Packages has "Package_for_KB4474419~..."); TRUE when it cannot
 * be told, so nothing is reported that may be there */
static BOOL prereq_package(const WCHAR *kb)
{
    HKEY k;
    WCHAR name[300];
    DWORD i, n;
    SIZE_T kl = vx_wcslen(kb);
    BOOL found = FALSE;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Component Based Servicing\\Packages",
                      0, KEY_ENUMERATE_SUB_KEYS | VX_REG_VIEW, &k)) return TRUE;
    for (i = 0; !found; i++) {
        WCHAR *c;
        n = 300;
        if (RegEnumKeyExW(k, i, name, &n, NULL, NULL, NULL, NULL)) break;
        for (c = name; *c && !found; c++) {
            if (!vx_wcsnicmp(c, kb, kl)) {
                HKEY sub;
                DWORD st = 0x70, ty = 0, cb = sizeof(st);
                if (!RegOpenKeyExW(k, name, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &sub)) {
                    if (!RegQueryValueExW(sub, L"CurrentState", NULL, &ty, (BYTE *)&st, &cb) && ty == REG_DWORD) {
                        if (st == 0x50 || st == 0x60 || st == 0x70 || st == 0x80) found = TRUE;
                    } else found = TRUE;
                    RegCloseKey(sub);
                }
                break;
            }
        }
    }
    RegCloseKey(k);
    return found || i < 20;                 /* (hardly any packages: not a normal Windows, not judged) */
}

/* the file version of such a file (0: none) */
static ULONGLONG prereq_version_in(const WCHAR *file, BOOL wow)
{
    static DWORD (WINAPI * volatile size_fn)(LPCWSTR, LPDWORD);
    static BOOL (WINAPI * volatile info_fn)(LPCWSTR, DWORD, DWORD, LPVOID);
    static BOOL (WINAPI * volatile query_fn)(LPCVOID, LPCWSTR, LPVOID *, PUINT);
    WCHAR p[MAX_PATH];
    BYTE stack_buf[4096], *buf = stack_buf;
    VS_FIXEDFILEINFO *f;
    UINT n = 0;
    DWORD h = 0, need;
    ULONGLONG ver = 0;
    if (!size_fn) {
        /* Load version.dll by full System32 path to prevent DLL planting when
         * vxsetup.exe runs elevated from Downloads. */
        WCHAR vp[MAX_PATH];
        UINT vn = GetSystemDirectoryW(vp, MAX_PATH - 20);
        HMODULE v = NULL;
        if (vn && vn < MAX_PATH - 20) {
            vp[vn] = '\\';
            vx_wcscpyn(vp + vn + 1, L"version.dll", MAX_PATH - vn - 1);
            v = LoadLibraryExW(vp, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        }
        if (!v) return 0;
        query_fn = (BOOL (WINAPI *)(LPCVOID, LPCWSTR, LPVOID *, PUINT))(void *)GetProcAddress(v, "VerQueryValueW");
        info_fn = (BOOL (WINAPI *)(LPCWSTR, DWORD, DWORD, LPVOID))(void *)GetProcAddress(v, "GetFileVersionInfoW");
        size_fn = (DWORD (WINAPI *)(LPCWSTR, LPDWORD))(void *)GetProcAddress(v, "GetFileVersionInfoSizeW");
        if (!size_fn || !info_fn || !query_fn) { size_fn = NULL; return 0; }
    }
    if (!prereq_path(p, file, wow)) return 0;
    need = size_fn(p, &h);
    if (!need) return 0;
    if (need > sizeof(stack_buf)) {
        buf = (BYTE *)HeapAlloc(GetProcessHeap(), 0, need);
        if (!buf) return 0;
    }
    if (info_fn(p, 0, need, buf) && query_fn(buf, L"\\", (void **)&f, &n) && n >= sizeof(*f))
        ver = ((ULONGLONG)f->dwFileVersionMS << 32) | f->dwFileVersionLS;
    if (buf != stack_buf) HeapFree(GetProcessHeap(), 0, buf);
    return ver;
}
static ULONGLONG prereq_version(const WCHAR *file) { return prereq_version_in(file, FALSE); }

/* Microsoft's Visual C++ runtime for programs of one kind: 0 there, 1 older than programs built with
 * Visual C++ 14.40 and later expect (they can crash on it, runtimes.h), 2 missing */
static int prereq_vcrt(BOOL wow, BOOL is64, BOOL any_age)
{
    if (!prereq_file_in(L"vcruntime140.dll", wow) || !prereq_file_in(L"msvcp140.dll", wow) ||
        (is64 && !any_age && !prereq_file_in(L"vcruntime140_1.dll", wow))) return 2;
    return !any_age && prereq_version_in(L"msvcp140.dll", wow) < PREREQ_V(14, 40, 0, 0) ? 1 : 0;
}

/* DirectX' additions of June 2010 (no Windows has them): what games ask for most */
static BOOL prereq_dx2010(BOOL wow)
{
    return prereq_file_in(L"d3dx9_43.dll", wow) && prereq_file_in(L"xinput1_3.dll", wow) && prereq_file_in(L"xaudio2_7.dll", wow);
}

/* MS17-010 (the SMB flaw WannaCry spread by): installed if srv.sys is at least
 * the version Microsoft names, support.microsoft.com KB4023262 "How to verify
 * that MS17-010 is installed", Method 2. Vista has two branches. No srv.sys:
 * no file sharing server, nothing to fix. */
static BOOL prereq_ms17_010(DWORD min)
{
    ULONGLONG v = prereq_version(L"drivers\\srv.sys");
    WORD rev = (WORD)v;
    if (!v) return TRUE;
    switch (min) {
    case 0: return rev >= 22000 ? v >= PREREQ_V(6, 0, 6002, 24067) : v >= PREREQ_V(6, 0, 6002, 19743);
    case 1: return v >= PREREQ_V(6, 1, 7601, 23689);
    case 2: return v >= PREREQ_V(6, 2, 9200, 22099);
    default: return v >= PREREQ_V(6, 3, 9600, 18604);
    }
}

/* Windows fetches the root certificates it lacks when a site needs one, unless
 * that is turned off ("DisableRootAutoUpdate" = 1, Microsoft Learn "Configure
 * Trusted Roots and Disallowed Certificates"): then sites with newer
 * certificates are not trusted, by every program that asks Windows */
static BOOL prereq_root_update_off(void)
{
    return prereq_dword(L"SOFTWARE\\Policies\\Microsoft\\SystemCertificates\\AuthRoot", L"DisableRootAutoUpdate", VX_REG_VIEW) == 1;
}

/* Download addresses: Microsoft's own servers (found in the Microsoft Update
 * Catalog, 2026-12-05). They are written with http and given out with https
 * on Windows 7, 8 and 8.1. Plain http stays where https cannot work: on
 * Vista (its Internet Explorer 9 has no TLS 1.2), and where Internet Explorer
 * is older than 11 (8 to 10 have TLS 1.2 switched off; Microsoft Learn, "TLS
 * 1.2 support at Microsoft" lists IE 11 as the first with it on), since such
 * a PC needs these very updates and could not open the link. The update
 * files are signed by Microsoft and Windows checks that before it installs
 * one, whichever way it came. */
static BOOL prereq_https(DWORD min)
{
    HKEY k;
    WCHAR v[32];
    DWORD t = 0, n = sizeof(v) - sizeof(WCHAR);
    BOOL ie11 = FALSE;
    if (min == 0) return FALSE;
    if (min == 3) return TRUE;              /* (8.1 comes with Internet Explorer 11) */
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Internet Explorer", 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    /* "svcVersion" since Internet Explorer 10 ("Version" says 9.x there) */
    if (!RegQueryValueExW(k, L"svcVersion", NULL, &t, (BYTE *)v, &n) && t == REG_SZ) {
        v[n / sizeof(WCHAR)] = 0;
        ie11 = v[0] == '1' && v[1] >= '1' && v[1] <= '9' && v[2] == '.';
    }
    RegCloseKey(k);
    return ie11;
}
static BOOL g_prereq_https;
#define PREREQ_RUNTIMES L"vistaext:runtimes"

static void prereq_url(WCHAR *out, SIZE_T cch, const WCHAR *url)
{
    if (g_prereq_https && !vx_wcsnicmp(url, L"http://", 7)) {
        vx_wcscatn(out, L"https://", cch);
        url += 7;
    }
    vx_wcscatn(out, url, cch);
}

#define CAT L"http://catalog.s.download.windowsupdate.com/"
#define DLC L"http://download.microsoft.com/download/"

/* l1, l2: what the links say (NULL: "Download from Microsoft") */
static void prereq_add2(WCHAR *out, SIZE_T cch, int *n, BOOL links, const WCHAR *text, const WCHAR *l1, const WCHAR *url,
                        const WCHAR *l2, const WCHAR *url2)
{
    if ((*n)++) vx_wcscatn(out, L"\n\n", cch);
    vx_wcscatn(out, text, cch);
    if (url) {
        vx_wcscatn(out, links ? L"\n<a href=\"" : L"\n  ", cch);
        if (!links && !vx_wcscmp(url, PREREQ_RUNTIMES)) url = L"As administrator: vxctl runtimes get";
        prereq_url(out, cch, url);
        if (links) {
            vx_wcscatn(out, L"\">", cch);
            vx_wcscatn(out, l1 ? l1 : L"Download from Microsoft", cch);
            vx_wcscatn(out, L"</a>", cch);
        }
    }
    if (url2) {
        vx_wcscatn(out, links ? L"\n<a href=\"" : L"\n  ", cch);
        prereq_url(out, cch, url2);
        if (links) {
            vx_wcscatn(out, L"\">", cch);
            vx_wcscatn(out, l2 ? l2 : L"Download from Microsoft", cch);
            vx_wcscatn(out, L"</a>", cch);
        }
    }
}

static void prereq_add(WCHAR *out, SIZE_T cch, int *n, BOOL links, const WCHAR *text, const WCHAR *url, const WCHAR *url2)
{
    prereq_add2(out, cch, n, links, text, NULL, url, NULL, url2);
}

/* The missing ones, one paragraph each, with where to get it ("" if nothing
 * is missing). links: as <a href> for a task dialog (ui_tell_links), else
 * the address on a line of its own. Returns how many. */
static int prereq_list(WCHAR *out, SIZE_T cch, BOOL links)
{
    DWORD maj = 0, min = 0;
    ULONGLONG kernel;
    int n = 0;
    BOOL x64 = sizeof(void *) == 8 || prereq_wow();
#define ADD(text, u86, u64) prereq_add(out, cch, &n, links, text, x64 ? (u64) : (u86), NULL)
    out[0] = 0;
    vx_real_version(&maj, &min);
    if (maj != 6 || min > 3) return 0;
    g_prereq_https = prereq_https(min);

    /* security first */
    kernel = prereq_version(L"ntoskrnl.exe");
    if (min == 0 && kernel && kernel < PREREQ_V(6, 0, 6003, 20708) && !prereq_package(L"KB4474419"))
        prereq_add2(out, cch, &n, links, L"SHA-2 code signing support (Server 2008 SP2's KB4474419, with its servicing stack update KB4493730)\n"
                   L"Vista's own updates ended in April 2017. Server 2008 SP2, the same Windows, had free ones until January 2020 "
                   L"(below), which need this first. Install KB4493730, then KB4474419, then restart.",
                   L"1. Download KB4493730 from Microsoft",
                   x64 ? CAT L"d/msdownload/update/software/secu/2019/04/windows6.0-kb4493730-x64_5cb91f4e9000383f061b80f88feffdf228c2443c.msu"
                       : CAT L"d/msdownload/update/software/secu/2019/04/windows6.0-kb4493730-x86_ab4368f19db796680ff445a7769886c4cdc009a0.msu",
                   L"2. Download KB4474419 from Microsoft",
                   x64 ? CAT L"d/msdownload/update/software/secu/2019/09/windows6.0-kb4474419-v4-x64_09cb148f6ef10779d7352b7269d66a7f23019207.msu"
                       : CAT L"d/msdownload/update/software/secu/2019/09/windows6.0-kb4474419-v4-x86_fd568cb47870cd8ed5ba10e1dd3c49061894030e.msu");
    if (min == 1 && !prereq_package(L"KB4474419"))
        prereq_add2(out, cch, &n, links, L"SHA-2 code signing support (KB4474419, with the servicing stack update KB4490628)\n"
                   L"Without it Windows 7 cannot install any update made since 2019. Install KB4490628 first, then KB4474419, "
                   L"then restart.", L"1. Download KB4490628 from Microsoft",
                   x64 ? CAT L"c/msdownload/update/software/secu/2019/03/windows6.1-kb4490628-x64_d3de52d6987f7c8bdc2c015dca69eac96047c76e.msu"
                       : CAT L"c/msdownload/update/software/secu/2019/03/windows6.1-kb4490628-x86_3cdb3df55b9cd7ef7fcb24fc4e237ea287ad0992.msu",
                   L"2. Download KB4474419 from Microsoft",
                   x64 ? CAT L"c/msdownload/update/software/secu/2019/09/windows6.1-kb4474419-v3-x64_b5614c6cea5cb4e198717789633dca16308ef79c.msu"
                       : CAT L"c/msdownload/update/software/secu/2019/09/windows6.1-kb4474419-v3-x86_0f687d50402790f340087c576886501b3223bec6.msu");
    if (min == 3 && !prereq_package(L"KB2919355"))
        prereq_add2(out, cch, &n, links, L"Windows 8.1 Update (servicing stack KB2919442, then KB2919355)\n"
                   L"Every later update for Windows 8.1, including the Universal C Runtime and .NET 4.8, needs KB2919355 first. "
                   L"Install KB2919442, then KB2919355, then restart.",
                   L"1. Download KB2919442 from Microsoft",
                   L"https://www.catalog.update.microsoft.com/Search.aspx?q=KB2919442",
                   L"2. Download KB2919355 from Microsoft",
                   L"https://support.microsoft.com/kb/2919355");
    if (min == 2 && kernel && kernel < PREREQ_V(6, 2, 9200, 24374))
        prereq_add2(out, cch, &n, links, L"Security updates to July 2023 (Windows Embedded 8 Standard's last ones: servicing stack "
                   L"KB5027575, then KB5028232)\nMicrosoft's updates for Windows 8 stopped in 2016; these, made for the same Windows "
                   L"in its embedded edition, install on it and close seven more years of security holes, WannaCry's among them. "
                   L"Install KB5027575, restart, then KB5028232, and restart.",
                   L"1. Download KB5027575 from Microsoft",
                   x64 ? CAT L"d/msdownload/update/software/secu/2023/06/windows8-rt-kb5027575-x64_03696522e0c283d9e5ab668241c706d3941f4ae8.msu"
                       : CAT L"d/msdownload/update/software/secu/2023/06/windows8-rt-kb5027575-x86_084d10e57c2d923d0de67d33cb872c38a7d7292d.msu",
                   L"2. Download KB5028232 from Microsoft",
                   x64 ? CAT L"c/msdownload/update/software/secu/2023/07/windows8-rt-kb5028232-x64_1108b877cae52d2042554d029f7952b483d28588.msu"
                       : CAT L"c/msdownload/update/software/secu/2023/07/windows8-rt-kb5028232-x86_f8a2f6c93816bdb2868aba5a3e12aec7516c3c45.msu");
    else if (min == 1 && kernel && kernel < PREREQ_V(6, 1, 7601, 24545))
        prereq_add2(out, cch, &n, links, L"Security updates to January 2020 (the last free monthly rollup: servicing stack KB4536952, "
                   L"then KB4534310)\nIt contains every Windows 7 fix to January 2020, WannaCry's among them. Install the SHA-2 "
                   L"support first, then KB4536952, restart, then KB4534310, and restart.",
                   L"1. Download KB4536952 from Microsoft",
                   x64 ? CAT L"c/msdownload/update/software/secu/2020/01/windows6.1-kb4536952-x64_87f81056110003107fa0e0ec35a3b600ef300a14.msu"
                       : CAT L"d/msdownload/update/software/secu/2020/01/windows6.1-kb4536952-x86_f3b49481187651f64f13a0369c86ad7caa83b190.msu",
                   L"2. Download KB4534310 from Microsoft",
                   x64 ? CAT L"c/msdownload/update/software/secu/2020/01/windows6.1-kb4534310-x64_4dc78a6eeb14e2eac1ede7381f4a93658c8e2cdc.msu"
                       : CAT L"c/msdownload/update/software/secu/2020/01/windows6.1-kb4534310-x86_887a5caab59437e8f23aa5a4608950455bb37537.msu");
    else if (min == 0 && kernel && kernel < PREREQ_V(6, 0, 6003, 20708))
        prereq_add2(out, cch, &n, links, L"Security updates to January 2020 (Server 2008 SP2's last free ones: servicing stack "
                   L"KB4536953, then KB4534303)\nMade for the same Windows as Vista, they install on it and close almost three "
                   L"more years of security holes, WannaCry's among them. Install the SHA-2 support first, then KB4536953, "
                   L"restart, then KB4534303, and restart. Windows then says build 6003.",
                   L"1. Download KB4536953 from Microsoft",
                   x64 ? CAT L"c/msdownload/update/software/secu/2020/01/windows6.0-kb4536953-x64_1beeff3b23531622e4ab5c30995d66932d0f7e24.msu"
                       : CAT L"d/msdownload/update/software/secu/2020/01/windows6.0-kb4536953-x86_f972085948fc92e4510a0a693e189434f04260df.msu",
                   L"2. Download KB4534303 from Microsoft",
                   x64 ? CAT L"d/msdownload/update/software/secu/2020/01/windows6.0-kb4534303-x64_f318a56b0a7761596ad17746921949a62912d15c.msu"
                       : CAT L"d/msdownload/update/software/secu/2020/01/windows6.0-kb4534303-x86_56cad84fe0dd3a064031cf55d94909738f0ed205.msu");
    else if (!prereq_ms17_010(min)) {
        if (min == 0)
            ADD(L"Security update for file sharing, MS17-010 (KB4012598)\nWithout it, malware such as WannaCry can take over this PC "
                L"over the network.",
                CAT L"d/msdownload/update/software/secu/2017/02/windows6.0-kb4012598-x86_13e9b3d77ba5599764c296075a796c16a85c745c.msu",
                CAT L"d/msdownload/update/software/secu/2017/02/windows6.0-kb4012598-x64_6a186ba2b2b98b2144b50f88baf33a5fa53b5d76.msu");
        else if (min == 1)
            ADD(L"Security update for file sharing, MS17-010 (KB4012212)\nWithout it, malware such as WannaCry can take over this PC "
                L"over the network.",
                CAT L"d/msdownload/update/software/secu/2017/02/windows6.1-kb4012212-x86_6bb04d3971bb58ae4bac44219e7169812914df3f.msu",
                CAT L"d/msdownload/update/software/secu/2017/02/windows6.1-kb4012212-x64_2decefaa02e2058dcd965702509a992d8c4e92b3.msu");
        else if (min == 2)
            ADD(L"Security update for file sharing, MS17-010 (KB4012598)\nWithout it, malware such as WannaCry can take over this PC "
                L"over the network.",
                CAT L"c/msdownload/update/software/secu/2017/05/windows8-rt-kb4012598-x86_a0f1c953a24dd042acc540c59b339f55fb18f594.msu",
                CAT L"c/msdownload/update/software/secu/2017/05/windows8-rt-kb4012598-x64_f05841d2e94197c2dca4457f1b895e8f632b7f8e.msu");
        else
            ADD(L"Security update for file sharing, MS17-010 (KB4012213)\nWithout it, malware such as WannaCry can take over this PC "
                L"over the network.",
                CAT L"c/msdownload/update/software/secu/2017/02/windows8.1-kb4012213-x86_e118939b397bc983971c88d9c9ecc8cbec471b05.msu",
                CAT L"c/msdownload/update/software/secu/2017/02/windows8.1-kb4012213-x64_5b24b9ca5a123a844ed793e0f2be974148520349.msu");
    }
    if (prereq_root_update_off())
        prereq_add2(out, cch, &n, links, L"Automatic root certificate updates are turned off\nWindows then does not trust sites "
                   L"whose certificates are newer than this PC's list: downloads and sign-ins fail. A policy turned it off "
                   L"(DisableRootAutoUpdate).", L"How to turn them on again (Microsoft)",
                   L"https://learn.microsoft.com/windows-server/identity/ad-cs/configure-trusted-roots-disallowed-certificates", NULL, NULL);
    if (min == 1 && !prereq_tls12())
        prereq_add2(out, cch, &n, links, L"TLS 1.2 for Windows' network functions (KB3140245, and Microsoft's Easy fix that turns it on)\n"
                   L"VistaExt turns TLS 1.2 on for the programs it runs. Others may not be able to download without it: "
                   L"install the update, then run the Easy fix.", L"1. Download KB3140245 from Microsoft",
                   x64 ? CAT L"c/msdownload/update/software/updt/2016/04/windows6.1-kb3140245-x64_5b067ffb69a94a6e5f9da89ce88c658e52a0dec0.msu"
                       : CAT L"c/msdownload/update/software/updt/2016/04/windows6.1-kb3140245-x86_cdafb409afbe28db07e2254f40047774a0654f18.msu",
                   L"2. Download the Easy fix from Microsoft",
                   DLC L"0/6/5/0658B1A7-6D2E-474F-BC2C-D69E5B9E9A68/MicrosoftEasyFix51044.msi");
    if (min == 2 && !prereq_tls12())
        prereq_add2(out, cch, &n, links, L"TLS 1.2 for Windows' network functions (KB3140245)\n"
                   L"VistaExt turns TLS 1.2 on for the programs it runs. Others may not be able to download without it: "
                   L"install the update, then set DefaultSecureProtocols as Microsoft's page describes (its Easy fix does not run on "
                   L"Windows 8).", L"1. Download KB3140245 from Microsoft",
                   x64 ? CAT L"c/msdownload/update/software/updt/2016/04/windows8-rt-kb3140245-x64_b589173ad4afdb12b18606b5f84861fcf20010d0.msu"
                       : CAT L"c/msdownload/update/software/updt/2016/04/windows8-rt-kb3140245-x86_d68690bf0bc828ea9368a6e25dc6a9b1b3adf151.msu",
                   L"2. How to turn it on (Microsoft)", L"https://support.microsoft.com/help/3140245");

    /* what programs need */
    if (!prereq_file(L"ucrtbase.dll")) {
        const WCHAR *t = L"Universal C Runtime\nMost current programs need it, Firefox among them.";
        if (min == 0)
            ADD(t, CAT L"c/msdownload/update/software/updt/2015/09/windows6.0-kb2999226-x86_38a521378445b34bd222fa354d2d5059707285a6.msu",
                   CAT L"c/msdownload/update/software/updt/2015/09/windows6.0-kb2999226-x64_0befbb0b78588f7c9f17ead1da3abeda2b6f4c7f.msu");
        else if (min == 1)
            ADD(t, CAT L"c/msdownload/update/software/updt/2016/02/windows6.1-kb3118401-x86_db0267a39805ae9e98f037a5f6ada5b34fa7bdb2.msu",
                   CAT L"d/msdownload/update/software/updt/2016/02/windows6.1-kb3118401-x64_99153d75ee4d103a429464cdd9c63ef4e4957140.msu");
        else if (min == 3)
            ADD(t, CAT L"c/msdownload/update/software/updt/2016/02/windows8.1-kb3118401-x86_a746ed4d040c315daca0b5b886d832ebec7b40f5.msu",
                   CAT L"c/msdownload/update/software/updt/2016/02/windows8.1-kb3118401-x64_2d9f2a496d7a35dc5e68b541b7218ecf00a68108.msu");
        else       /* (Windows 8's is not in the catalog any more) */
            ADD(t, L"https://support.microsoft.com/kb/2999226", L"https://support.microsoft.com/kb/2999226");
    }
    if (min == 0 && (!prereq_file(L"dwrite.dll") || !prereq_file(L"d3d11.dll")))
        ADD(L"Platform Update for Windows Vista (KB971644, its main part KB971512)\nBrowsers, Discord, Spotify and the Epic Games "
            L"Launcher cannot start without it.",
            CAT L"msdownload/update/software/updt/2009/10/windows6.0-kb971512-x86_370c3e41e1c161ddce29676e9273e4b8bb7ba3eb.msu",
            CAT L"msdownload/update/software/updt/2009/10/windows6.0-kb971512-x64_0b329b985437c6c572529e5fd0042b9d54aeaa0c.msu");
    if (min == 1 && (!prereq_file(L"d2d1.dll") || prereq_version(L"dwrite.dll") < PREREQ_V(6, 2, 0, 0)))
        ADD(L"Platform Update for Windows 7 (KB2670838)\nModern browsers, Electron, Discord and GPU-accelerated apps need its "
            L"DXGI 1.2, Direct3D 11.1 and DirectWrite 1.1 updates.",
            L"https://www.catalog.update.microsoft.com/Search.aspx?q=KB2670838",
            L"https://www.catalog.update.microsoft.com/Search.aspx?q=KB2670838");
    if (min == 1 && !prereq_font(L"seguiemj.ttf"))
        ADD(L"Segoe UI Emoji and Symbol fonts update (KB2729094)\nPrevents missing emoji/symbol glyphs in browsers and modern apps.",
            L"https://www.catalog.update.microsoft.com/Search.aspx?q=KB2729094",
            L"https://www.catalog.update.microsoft.com/Search.aspx?q=KB2729094");
    if (min == 0 && (!prereq_file(L"mscpvx.dll") || !prereq_file(L"d3dcvx.dll"))) {
        WCHAR ctl[MAX_PATH];
        if (tool_path(L"vxctl.exe", ctl))
            prereq_add2(out, cch, &n, links, L"Microsoft's newest Visual C++ runtime and shader compiler, for the programs VistaExt runs\n"
                        L"Their setups do not install on Vista. OBS and many other current programs cannot start without them.",
                        L"Get them now from Microsoft (about 45 MB)", PREREQ_RUNTIMES, NULL, NULL);
    }
    if (!prereq_dx2010(FALSE) || (x64 && !prereq_dx2010(TRUE)))
        ADD(L"DirectX End-User Runtimes (June 2010)\nMany games need its sound, controller and graphics parts; no Windows brings them along. "
            L"It unpacks to a folder: start DXSETUP.exe there.",
            DLC L"8/4/A/84A35BF1-DAFE-4AE8-82AF-AD2AE20B6B14/directx_Jun2010_redist.exe",
            DLC L"8/4/A/84A35BF1-DAFE-4AE8-82AF-AD2AE20B6B14/directx_Jun2010_redist.exe");
    if ((min == 1 || min == 2) && !prereq_file(L"d3dcompiler_47.dll")) {
        const WCHAR *t = L"Shader compiler (D3DCompiler_47, KB4019990)\nSome programs' windows stay black without it.";
        if (min == 1)
            ADD(t, CAT L"c/msdownload/update/software/updt/2017/05/windows6.1-kb4019990-x86_1365fb557d5e5917cbf59b507eac066ad89ea3f7.msu",
                   CAT L"c/msdownload/update/software/updt/2017/05/windows6.1-kb4019990-x64_35cc310e81ef23439ba0ec1f11d7b71dd34adfe5.msu");
        else
            ADD(t, CAT L"c/msdownload/update/software/updt/2017/05/windows8-rt-kb4019990-x86_9ded2c63f713636270e7e911a73d8ca40076bd95.msu",
                   CAT L"c/msdownload/update/software/updt/2017/05/windows8-rt-kb4019990-x64_a77f4e3e1f2d47205824763e7121bb11979c2716.msu");
    }
    if (min <= 1 && !GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetDefaultDllDirectories")) {
        if (min == 0)
            ADD(L"DLL search update (KB3063858, which contains KB2533623)\nSome setup programs, Discord's among them, stop without it.",
                CAT L"d/msdownload/update/software/secu/2015/05/windows6.0-kb3063858-x86_d3bcf0d0f731d27d139614b52839ec1241b19c52.msu",
                CAT L"d/msdownload/update/software/secu/2015/05/windows6.0-kb3063858-x64_d9cab644e28d5f34549112aabffd057f2f143f3f.msu");
        else
            ADD(L"DLL search update (KB3063858, which contains KB2533623)\nSome setup programs, Discord's among them, stop without it.",
                L"https://www.microsoft.com/download/details.aspx?id=47409",
                L"https://www.microsoft.com/download/details.aspx?id=47442");
    }
    {   /* 32-bit programs (most launchers and games) need the x86 one on 64-bit Windows too. Vista's last is
         * Visual Studio 2017's: any age will do there (the newest come with "vxctl runtimes") */
        int a = x64 ? prereq_vcrt(FALSE, TRUE, min == 0) : 0, b = prereq_vcrt(x64, FALSE, min == 0);
        const WCHAR *u64 = min == 0 ? L"https://aka.ms/vs/15/release/vc_redist.x64.exe" : L"https://aka.ms/vs/17/release/vc_redist.x64.exe";
        const WCHAR *u86 = min == 0 ? L"https://aka.ms/vs/15/release/vc_redist.x86.exe" : L"https://aka.ms/vs/17/release/vc_redist.x86.exe";
        const WCHAR *t = min == 0 ? L"Microsoft Visual C++ 2015-2017 Redistributable (the last for Vista)\nMost current programs need it."
                       : a == 1 || b == 1 ? L"Microsoft Visual C++ 2015-2022 Redistributable\nThe one installed is older than current programs expect: they can crash with it."
                                          : L"Microsoft Visual C++ 2015-2022 Redistributable\nMost current programs need it.";
        if (a && b) prereq_add2(out, cch, &n, links, t, L"For 64-bit programs", u64, L"For 32-bit programs", u86);
        else if (a) prereq_add2(out, cch, &n, links, t, L"For 64-bit programs", u64, NULL, NULL);
        else if (b) prereq_add2(out, cch, &n, links, t, x64 ? L"For 32-bit programs" : NULL, u86, NULL, NULL);
    }
    if (prereq_dword(L"SOFTWARE\\Microsoft\\NET Framework Setup\\NDP\\v4\\Full", L"Release", VX_REG_VIEW) < 378389) {
        static const WCHAR ndp46[] = DLC L"6/F/9/6F9673B1-87D1-46C4-BF04-95F24C3EB9DA/enu_netfx/NDP46-KB3045557-x86-x64-AllOS-ENU_exe/"
                                         L"NDP46-KB3045557-x86-x64-AllOS-ENU.exe";
        static const WCHAR ndp461[] = DLC L"E/4/1/E4173890-A24A-4936-9FC9-AF930FE3FA40/NDP461-KB3102436-x86-x64-AllOS-ENU.exe";
        static const WCHAR ndp48[] = L"https://go.microsoft.com/fwlink/?linkid=2088631";
        if (min == 0)      ADD(L".NET Framework 4.6 (the newest for Windows Vista)\nDiscord's setup and many other programs need 4.5 or later.", ndp46, ndp46);
        else if (min == 2) ADD(L".NET Framework 4.6.1 (the newest for Windows 8)\nDiscord's setup and many other programs need 4.5 or later.", ndp461, ndp461);
        else               ADD(L".NET Framework 4.8\nDiscord's setup and many other programs need 4.5 or later.", ndp48, ndp48);
    }
#undef ADD
    return n;
}
#undef CAT
#undef DLC

static int prereq_missing(WCHAR *out, SIZE_T cch) { return prereq_list(out, cch, FALSE); }

#define PREREQ_WHERE L"The links lead to Microsoft. Install the updates in this order, then restart Windows. " \
                     L"Windows Update can also offer them."
#endif
