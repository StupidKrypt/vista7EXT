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
 *   DLL search update     kernel32 has SetDefaultDllDirectories. KB2533623, Vista and 7
 *                         Microsoft Learn, SetDefaultDllDirectories, "Remarks"
 *   .NET Framework 4.5    NDP\v4\Full "Release" >= 378389; the newest for Vista is
 *                         4.6, for 8 4.6.1, for 7 and 8.1 4.8
 *                         Microsoft Learn ".NET Framework & Windows OS versions"
 *   TLS 1.2 on 7          WinHttp "DefaultSecureProtocols" has 0x800 (KB3140245 does
 *                         not set it itself); on 64-bit Windows in both views
 *                         support.microsoft.com KB3140245. For programs VistaExt
 *                         runs, winhtvx (WinHTTP) and vxload (WinINet) turn it on
 * Not checked: root certificates (Windows gets missing ones itself when it
 * needs them), and TLS 1.2 on Vista: no update gives it to Vista's WinHTTP and
 * WinINet (KB4019276, made for Server 2008 SP2, installs on Vista SP2 x64, but
 * they do not use it, and SChannel then offers no AES-GCM). Programs VistaExt
 * runs have it from secvx.dll instead. */
#ifndef VX_PREREQ_H
#define VX_PREREQ_H
#include "vx.h"

static BOOL prereq_wow(void)                 /* a 32-bit program on 64-bit Windows */
{
    BOOL wow = FALSE;
    IsWow64Process(GetCurrentProcess(), &wow);
    return wow;
}

/* a file in the real System32 */
static BOOL prereq_file(const WCHAR *dll)
{
    WCHAR p[MAX_PATH];
    if (!GetWindowsDirectoryW(p, MAX_PATH - 40)) return TRUE;
    vx_wcscatn(p, prereq_wow() ? L"\\Sysnative\\" : L"\\System32\\", MAX_PATH);
    vx_wcscatn(p, dll, MAX_PATH);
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

/* The missing ones, one paragraph each ("" if nothing is missing). Returns how many. */
static int prereq_missing(WCHAR *out, SIZE_T cch)
{
    DWORD maj = 0, min = 0;
    int n = 0;
    out[0] = 0;
    vx_real_version(&maj, &min);
    if (maj != 6 || min > 3) return 0;
#define MISSING(text) do { vx_wcscatn(out, n++ ? L"\n\n" text : text, cch); } while (0)
    if (!prereq_file(L"ucrtbase.dll"))
        MISSING(L"Universal C Runtime (KB2999226)\nMost current programs need it, Firefox among them.");
    if (min == 0 && (!prereq_file(L"dwrite.dll") || !prereq_file(L"d3d11.dll")))
        MISSING(L"Platform Update for Windows Vista (KB971644)\nBrowsers, Discord, Spotify and the Epic Games "
                L"Launcher cannot start without it.");
    if (min == 0 && !prereq_file(L"d3dcompiler_47.dll") && !prereq_file(L"d3dcompiler_43.dll"))
        MISSING(L"DirectX End-User Runtimes (June 2010)\nGames and some programs stay black without its shader compiler.");
    if ((min == 1 || min == 2) && !prereq_file(L"d3dcompiler_47.dll"))
        MISSING(L"Shader compiler (D3DCompiler_47, KB4019990)\nSome programs' windows stay black without it.");
    if (min <= 1 && !GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetDefaultDllDirectories"))
        MISSING(L"DLL search update (KB2533623)\nSome setup programs, Discord's among them, stop without it.");
    if (prereq_dword(L"SOFTWARE\\Microsoft\\NET Framework Setup\\NDP\\v4\\Full", L"Release", VX_REG_VIEW) < 378389) {
        if (min == 0)      MISSING(L".NET Framework 4.6 (the newest for Windows Vista)\nDiscord's setup and many other programs need 4.5 or later.");
        else if (min == 2) MISSING(L".NET Framework 4.6.1 (the newest for Windows 8)\nDiscord's setup and many other programs need 4.5 or later.");
        else               MISSING(L".NET Framework 4.8\nDiscord's setup and many other programs need 4.5 or later.");
    }
    if (min == 1 && !prereq_tls12())
        MISSING(L"TLS 1.2 for Windows' network functions (KB3140245)\nVistaExt turns TLS 1.2 on for the programs it runs. "
                L"Others may not be able to download without it: install the update, then follow the steps on its page.");
#undef MISSING
    return n;
}

#define PREREQ_WHERE L"Get them from Windows Update, or search for the KB number on support.microsoft.com or " \
                     L"catalog.update.microsoft.com."
#endif
