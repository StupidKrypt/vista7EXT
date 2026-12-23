/* kernelvx - the Windows version the program is told. */
#include "kernelvx_int.h"

/* ---- Windows version reporting ------------------------------------------
 * GetVersion, GetVersionEx, VerifyVersionInfo and RtlGetVersion all read the
 * OS version from the PEB, so changing it there covers every caller in the
 * process (this is what Microsoft's own "version lie" shims do). */
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } VX_USTR;

void apply_version(void)
{
    const vx_osver *v = g_layer.ver;
    BYTE *peb = vx_peb();
    VX_USTR *csd = (VX_USTR *)(peb + VX_PEB_CSDSTR);
    *(ULONG *)(peb + VX_PEB_MAJOR) = v->major;
    *(ULONG *)(peb + VX_PEB_MINOR) = v->minor;
    *(USHORT *)(peb + VX_PEB_BUILD) = (USHORT)v->build;
    *(USHORT *)(peb + VX_PEB_CSDNUM) = (USHORT)(v->spmajor << 8);
    csd->Buffer = (PWSTR)v->csd;
    csd->Length = (USHORT)(vx_wcslen(v->csd) * sizeof(WCHAR));
    csd->MaximumLength = csd->Length + sizeof(WCHAR);
}

/* The program's own version calls also come here, so the setting
 * holds even where a system reads the version from somewhere else (and
 * Windows 8.1+'s "manifest" cap on GetVersionEx does not apply). */
static void fix_vi(OSVERSIONINFOW *vi, BOOL wide)
{
    const vx_osver *v = g_layer.ver;
    vi->dwMajorVersion = v->major;
    vi->dwMinorVersion = v->minor;
    vi->dwBuildNumber = v->build;
    vi->dwPlatformId = VER_PLATFORM_WIN32_NT;
    if (wide) vx_wcscpyn(vi->szCSDVersion, v->csd, 128);
    else WideCharToMultiByte(CP_ACP, 0, v->csd, -1, ((OSVERSIONINFOA *)vi)->szCSDVersion, 128, NULL, NULL);
    if (vi->dwOSVersionInfoSize >= (wide ? sizeof(OSVERSIONINFOEXW) : sizeof(OSVERSIONINFOEXA))) {
        if (wide) { ((OSVERSIONINFOEXW *)vi)->wServicePackMajor = v->spmajor; ((OSVERSIONINFOEXW *)vi)->wServicePackMinor = 0; }
        else      { ((OSVERSIONINFOEXA *)vi)->wServicePackMajor = v->spmajor; ((OSVERSIONINFOEXA *)vi)->wServicePackMinor = 0; }
    }
}

VX_EXPORT BOOL WINAPI vx_GetVersionExW(LPOSVERSIONINFOW vi)
{
    if (!GetVersionExW(vi)) return FALSE;
    if (g_layer.ver) fix_vi(vi, TRUE);
    else note_version_read();
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_GetVersionExA(LPOSVERSIONINFOA vi)
{
    if (!GetVersionExA(vi)) return FALSE;
    if (g_layer.ver) fix_vi((OSVERSIONINFOW *)vi, FALSE);
    else note_version_read();
    return TRUE;
}

VX_EXPORT DWORD WINAPI vx_GetVersion(void)
{
    const vx_osver *v = g_layer.ver;
    if (!v) { note_version_read(); return GetVersion(); }
    return ((v->build & 0x7FFFu) << 16) | ((v->minor & 0xFFu) << 8) | (v->major & 0xFFu);
}

static int cmp_cond(ULONGLONG have, ULONGLONG want, BYTE cond)
{
    switch (cond) {
    case VER_EQUAL:         return have == want;
    case VER_GREATER:       return have > want;
    case VER_GREATER_EQUAL: return have >= want;
    case VER_LESS:          return have < want;
    case VER_LESS_EQUAL:    return have <= want;
    }
    return 0;
}

static BYTE cond_of(ULONGLONG mask, DWORD type)
{
    int bit = 0;
    while (!(type & 1)) { type >>= 1; bit++; }
    return (BYTE)((mask >> (bit * 3)) & 7);
}

/* Delphi's runtime (12 and later; every Inno Setup setup since 6.4) copies
 * memory with AVX if the processor has it and Windows is 7 SP1 or newer: the
 * first that saves those registers when it changes threads. Here the second is
 * what VistaExt says, and on Vista, which does not save them, the first copy
 * ends the program ("Runtime error 255"). The processor knows whether Windows
 * saves them (CPUID 1, ECX bit 27, OSXSAVE). Only this question, asked by a
 * Delphi program (they all have the resource DVCLAL), gets the true answer. */
static BOOL delphi_wants_avx(const OSVERSIONINFOEXW *vi, DWORD type, void *caller)
{
    DWORD a = 1, b, c = 0, d;
    HMODULE m;
    if (type != (VER_MAJORVERSION | VER_MINORVERSION | VER_SERVICEPACKMAJOR) ||
        vi->dwMajorVersion != 6 || vi->dwMinorVersion != 1 || vi->wServicePackMajor != 1) return FALSE;
    __asm__ __volatile__("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
    if (c & (1u << 27)) return FALSE;
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, caller, &m) &&
           FindResourceW(m, L"DVCLAL", (LPCWSTR)RT_RCDATA);
}

/* Gecko (Firefox, Thunderbird) asks for a build of Windows 10 before it uses
 * what came with that build, always through this function (mfbt/WindowsVersion.h,
 * IsWindows10BuildOrLater; every use in Firefox 160 looked at). None of it is on
 * these Windows, and what its sandbox takes for granted then breaks its children:
 *   16299  "win32k lockdown". The sandbox puts functions that do nothing in place of
 *          GDI's start and RegisterClass. Vista and 7 have no lockdown and are left
 *          with a GDI that never started and COM without its window ("breaks COM
 *          instantiation", Firefox 115's sandboxBroker.cpp, which left it out before
 *          Windows 8). On 8 the same step is what patches the child's
 *          NtMapViewOfSection, where vxload has to be (os_win8_maphook.c).
 *   15063  no code made at run time in media processes: 8.1 has that, but its own
 *          video and sound decoders make code (the same file,
 *          DynamicCodeFlagForSystemMediaLibraries).
 *   17763  app containers, WinRT classes that "crash on Windows 7" (nsSystemInfo.cpp).
 * So these questions are answered as the first Windows 10 would, which Gecko still
 * supports: it then leaves all of that out by its own rules, and its sandbox stays
 * on. The version it reports and shows (GetVersionEx) is the one that was chosen. */
#define FIRST_WINDOWS_10 10240

static DWORD build_for(const OSVERSIONINFOEXW *vi, DWORD type)
{
    const vx_osver *v = g_layer.ver;
    return g_gecko && v->major == 10 && (type & VER_MAJORVERSION) && vi->dwMajorVersion == 10 && v->build > FIRST_WINDOWS_10
               ? FIRST_WINDOWS_10 : v->build;
}

static BOOL verify_vi_w(LPOSVERSIONINFOEXW vi, DWORD type, DWORDLONG mask, void *caller)
{
    const vx_osver *v = g_layer.ver;
    DWORD vtypes = VER_MAJORVERSION | VER_MINORVERSION | VER_SERVICEPACKMAJOR | VER_SERVICEPACKMINOR | VER_BUILDNUMBER;
    DWORD rest = type & ~vtypes;
    if (!vi) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!v || !(type & vtypes)) {
        BOOL r = VerifyVersionInfoW(vi, type, mask);
        if (!v && (type & vtypes) && !r) note_version_read();      /* "not that Windows": too old */
        return r;
    }
    if (delphi_wants_avx(vi, type, caller)) { SetLastError(ERROR_OLD_WIN_VERSION); return FALSE; }
    if (type & vtypes) {
        static const DWORD tbit[5] = { VER_MAJORVERSION, VER_MINORVERSION, VER_BUILDNUMBER, VER_SERVICEPACKMAJOR, VER_SERVICEPACKMINOR };
        DWORD first = (type & VER_MAJORVERSION) ? VER_MAJORVERSION : (type & VER_MINORVERSION) ? VER_MINORVERSION :
                      (type & VER_BUILDNUMBER) ? VER_BUILDNUMBER :
                      (type & VER_SERVICEPACKMAJOR) ? VER_SERVICEPACKMAJOR : VER_SERVICEPACKMINOR;
        BYTE cond = cond_of(mask, first);
        BOOL uniform = (cond >= VER_GREATER && cond <= VER_LESS_EQUAL);
        DWORD fields[5][2] = {
            { (type & VER_MAJORVERSION)     ? v->major   : 0, (type & VER_MAJORVERSION)     ? vi->dwMajorVersion    : 0 },
            { (type & VER_MINORVERSION)     ? v->minor   : 0, (type & VER_MINORVERSION)     ? vi->dwMinorVersion    : 0 },
            { (type & VER_BUILDNUMBER)      ? build_for(vi, type) : 0, (type & VER_BUILDNUMBER)      ? vi->dwBuildNumber     : 0 },
            { (type & VER_SERVICEPACKMAJOR) ? v->spmajor : 0, (type & VER_SERVICEPACKMAJOR) ? vi->wServicePackMajor : 0 },
            { 0,                                              (type & VER_SERVICEPACKMINOR) ? vi->wServicePackMinor : 0 }
        };
        int cmp = 0, i;
        if (uniform) {
            for (i = 0; i < 5; i++)
                if ((type & tbit[i]) && cond_of(mask, tbit[i]) != cond) { uniform = FALSE; break; }
        }
        if (uniform) {
            for (i = 0; i < 5; i++) {
                if (fields[i][0] != fields[i][1]) { cmp = fields[i][0] < fields[i][1] ? -1 : 1; break; }
            }
            if (!((cond == VER_GREATER && cmp > 0) || (cond == VER_GREATER_EQUAL && cmp >= 0) ||
                  (cond == VER_LESS && cmp < 0) || (cond == VER_LESS_EQUAL && cmp <= 0))) {
                SetLastError(ERROR_OLD_WIN_VERSION);
                return FALSE;
            }
        } else {
            for (i = 0; i < 5; i++) {
                if ((type & tbit[i]) && !cmp_cond(fields[i][0], fields[i][1], cond_of(mask, tbit[i]))) {
                    SetLastError(ERROR_OLD_WIN_VERSION);
                    return FALSE;
                }
            }
        }
    }
    return rest ? VerifyVersionInfoW(vi, rest, mask) : TRUE;
}

VX_EXPORT BOOL WINAPI vx_VerifyVersionInfoW(LPOSVERSIONINFOEXW vi, DWORD type, DWORDLONG mask)
{
    return verify_vi_w(vi, type, mask, __builtin_return_address(0));
}

VX_EXPORT BOOL WINAPI vx_VerifyVersionInfoA(LPOSVERSIONINFOEXA vi, DWORD type, DWORDLONG mask)
{
    OSVERSIONINFOEXW w;
    if (!vi) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!g_layer.ver) {
        BOOL r = VerifyVersionInfoA(vi, type, mask);
        if (!r && (type & (VER_MAJORVERSION | VER_MINORVERSION | VER_SERVICEPACKMAJOR | VER_BUILDNUMBER))) note_version_read();
        return r;
    }
    vx_memset(&w, 0, sizeof(w));
    w.dwOSVersionInfoSize = sizeof(w);
    w.dwMajorVersion = vi->dwMajorVersion; w.dwMinorVersion = vi->dwMinorVersion;
    w.dwBuildNumber = vi->dwBuildNumber; w.dwPlatformId = vi->dwPlatformId;
    w.wServicePackMajor = vi->wServicePackMajor; w.wServicePackMinor = vi->wServicePackMinor;
    w.wSuiteMask = vi->wSuiteMask; w.wProductType = vi->wProductType;
    return verify_vi_w(&w, type, mask, __builtin_return_address(0));
}
