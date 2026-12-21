/* runtimes.h - Microsoft's newest runtimes for Vista, kept under VistaExt's names.
 *
 * Vista's newest Visual C++ setup is VS 2017's 14.16: no vcruntime140_1.dll,
 * no msvcp140_atomic_wait.dll, and programs built with Visual Studio 17.10 or
 * later need msvcp140.dll 14.40 or newer. Vista has no d3dcompiler_47.dll at
 * all. `vxctl runtimes get` downloads Microsoft's own files (VX_RT_DOWNLOADS),
 * checks their SHA-256, unpacks them on the PC and puts copies into System32
 * (and SysWOW64) under the names below. Nothing of Microsoft's is in
 * VistaExt's release.
 *
 * Unlike VX_NEWDLLS (companions.h), a copy is given to a program VistaExt runs
 * even though Windows has a DLL of that name (System32's msvcp140.dll is the
 * older one), as long as the copy is there and the program's folder has no
 * DLL of that name itself. Programs VistaExt does not run keep Windows' own.
 * A copy's name is never longer than Microsoft's (imports are renamed in
 * place).
 *
 * docs/superpowers/specs/2026-12-20-microsoft-runtimes-design.md
 *     VX_RTDLL(Microsoft's name, VistaExt's copy, 64-bit only) */
#ifndef VX_RUNTIMES_H
#define VX_RUNTIMES_H

#ifndef VX_W
#define VX_W_(s) L##s
#define VX_W(s) VX_W_(s)
#endif

#if VX_OS < 601
#define VX_RTDLLS \
    VX_RTDLL(vcruntime140,         vcrtvx,   0) \
    VX_RTDLL(vcruntime140_1,       vcrt1vx,  1) \
    VX_RTDLL(vcruntime140_threads, vcrtthvx, 0) \
    VX_RTDLL(msvcp140,             mscpvx,   0) \
    VX_RTDLL(msvcp140_1,           mscp1vx,  0) \
    VX_RTDLL(msvcp140_2,           mscp2vx,  0) \
    VX_RTDLL(msvcp140_atomic_wait, mscpawvx, 0) \
    VX_RTDLL(msvcp140_codecvt_ids, mscpcvvx, 0) \
    VX_RTDLL(concrt140,            concrtvx, 0) \
    VX_RTDLL(vccorlib140,          vccorvx,  0) \
    VX_RTDLL(vcomp140,             vcompvx,  0) \
    VX_RTDLL(d3dcompiler_47,       d3dcvx,   0)
#else
#define VX_RTDLLS
#endif

/* the expected file versions after unpacking */
#define VX_RT_VERSION_MS   ((14u << 16) | 44u)            /* 14.44.35211.0 */
#define VX_RT_VERSION_LS   (35211u << 16)
#define VX_RT_D3DC_MS      ((6u << 16) | 3u)              /* 6.3.9600.18611 */
#define VX_RT_D3DC_LS      ((9600u << 16) | 18611u)

#define VX_RT_VCREDIST 1        /* a Visual C++ redistributable (WiX Burn bundle) */
#define VX_RT_KB       2        /* KB4019990 for Windows 7: d3dcompiler_47.dll */
#define VX_RT_X86      1
#define VX_RT_X64      2

typedef struct {
    const WCHAR *file, *url;    /* file: the last part of url */
    const char *sha256;         /* lower-case hex */
    BYTE kind, arch;
} vx_rt_download;

/* Plain HTTP: Vista's WinHTTP has no TLS 1.2 by default, and the SHA-256 is the
 * check. 14.44.35211 is VS 2022's last runtime and KB4019990 is from 2017:
 * neither file changes. (All four answered over HTTP on 2026-12-20.) */
#define VX_RT_DOWNLOADS { \
    { L"VC_redist.x64.exe", L"http://download.visualstudio.microsoft.com/download/pr/ced55bd0-7b56-4221-832d-ba87f2f40e8c/" \
      L"CC0FF0EB1DC3F5188AE6300FAEF32BF5BEEBA4BDD6E8E445A9184072096B713B/VC_redist.x64.exe", \
      "cc0ff0eb1dc3f5188ae6300faef32bf5beeba4bdd6e8e445a9184072096b713b", VX_RT_VCREDIST, VX_RT_X64 }, \
    { L"VC_redist.x86.exe", L"http://download.visualstudio.microsoft.com/download/pr/ced55bd0-7b56-4221-832d-ba87f2f40e8c/" \
      L"0C09F2611660441084CE0DF425C51C11E147E6447963C3690F97E0B25C55ED64/VC_redist.x86.exe", \
      "0c09f2611660441084ce0df425c51c11e147e6447963c3690f97e0b25c55ed64", VX_RT_VCREDIST, VX_RT_X86 }, \
    { L"windows6.1-kb4019990-x64_35cc310e81ef23439ba0ec1f11d7b71dd34adfe5.msu", \
      L"http://catalog.s.download.windowsupdate.com/c/msdownload/update/software/updt/2017/05/" \
      L"windows6.1-kb4019990-x64_35cc310e81ef23439ba0ec1f11d7b71dd34adfe5.msu", \
      "4ee562192cf21716f3c38cac3c2b17ef73b76708001d8a075d31df0996f0c6b3", VX_RT_KB, VX_RT_X64 }, \
    { L"windows6.1-kb4019990-x86_1365fb557d5e5917cbf59b507eac066ad89ea3f7.msu", \
      L"http://catalog.s.download.windowsupdate.com/c/msdownload/update/software/updt/2017/05/" \
      L"windows6.1-kb4019990-x86_1365fb557d5e5917cbf59b507eac066ad89ea3f7.msu", \
      "62101125e4619575a55a4ff63d049debd33e04b485b6616058862c525050e210", VX_RT_KB, VX_RT_X86 }, \
}

/* in VistaExt's tool folder: the copies' full paths, one a line, in the OEM
 * code page like installed.txt (uninstall.cmd reads it with for /f) */
#define VX_RT_LIST L"runtimes.txt"

#endif
