/* oldwin.c - linked into a test build of kernelvx: the functions of Windows
 * that kernelvx calls, with the limits they have on Vista and 7. Wine's know
 * the newer classes too, and what VistaExt does for them would never run
 * there. The linker takes these pointers instead of the import library's. */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#ifdef _WIN64
#define IMP(name, at) __asm__("__imp_" #name)
#else
#define IMP(name, at) __asm__("__imp__" #name "@" #at)
#endif

static void *real(const char *name) { return (void *)GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), name); }

/* Vista and 7: classes to FileIdBothDirectoryRestartInfo (11), 7 also FileRemoteProtocolInfo (13) */
static BOOL WINAPI old_GetFileInformationByHandleEx(HANDLE h, FILE_INFO_BY_HANDLE_CLASS c, LPVOID b, DWORD n)
{
    if ((int)c > (VX_OS >= 601 ? 13 : 11)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return ((BOOL (WINAPI *)(HANDLE, FILE_INFO_BY_HANDLE_CLASS, LPVOID, DWORD))real("GetFileInformationByHandleEx"))(h, c, b, n);
}
void *const imp1 IMP(GetFileInformationByHandleEx, 16) = (void *)old_GetFileInformationByHandleEx;

static BOOL WINAPI old_SetFileInformationByHandle(HANDLE h, FILE_INFO_BY_HANDLE_CLASS c, LPVOID b, DWORD n)
{
    if ((int)c > 12) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return ((BOOL (WINAPI *)(HANDLE, FILE_INFO_BY_HANDLE_CLASS, LPVOID, DWORD))real("SetFileInformationByHandle"))(h, c, b, n);
}
void *const imp2 IMP(SetFileInformationByHandle, 16) = (void *)old_SetFileInformationByHandle;

/* no Control Flow Guard: its bit beside a protection is refused */
static LPVOID WINAPI old_VirtualAllocEx(HANDLE h, LPVOID a, SIZE_T n, DWORD t, DWORD p)
{
    if (p & 0x40000000) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    return ((LPVOID (WINAPI *)(HANDLE, LPVOID, SIZE_T, DWORD, DWORD))real("VirtualAllocEx"))(h, a, n, t, p);
}
void *const impv1 IMP(VirtualAllocEx, 20) = (void *)old_VirtualAllocEx;
static LPVOID WINAPI old_VirtualAlloc(LPVOID a, SIZE_T n, DWORD t, DWORD p) { return old_VirtualAllocEx(GetCurrentProcess(), a, n, t, p); }
void *const impv2 IMP(VirtualAlloc, 16) = (void *)old_VirtualAlloc;
static BOOL WINAPI old_VirtualProtectEx(HANDLE h, LPVOID a, SIZE_T n, DWORD p, PDWORD o)
{
    if (p & 0x40000000) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return ((BOOL (WINAPI *)(HANDLE, LPVOID, SIZE_T, DWORD, PDWORD))real("VirtualProtectEx"))(h, a, n, p, o);
}
void *const impv3 IMP(VirtualProtectEx, 20) = (void *)old_VirtualProtectEx;
static BOOL WINAPI old_VirtualProtect(LPVOID a, SIZE_T n, DWORD p, PDWORD o) { return old_VirtualProtectEx(GetCurrentProcess(), a, n, p, o); }
void *const impv4 IMP(VirtualProtect, 16) = (void *)old_VirtualProtect;

#if VX_OS < 601
/* Vista's languages: no plain ones ("en"), none of Windows 7's questions (measured: tests/backport/t_locale.c) */
static BOOL plain_name(LPCWSTR n) { int i, k = 0; if (!n || !n[0]) return FALSE; for (i = 0; n[i]; i++) if (n[i] == '-') k = i + 1; return !k || lstrlenW(n + k) == 4; }
static int WINAPI old_GetLocaleInfoEx(LPCWSTR n, DWORD t, LPWSTR b, int c)
{
    if (plain_name(n)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    if ((t & 0xFFFF) >= 0x70 && (t & 0xFFFF) < 0x80) { SetLastError(ERROR_INVALID_FLAGS); return 0; }
    return ((int (WINAPI *)(LPCWSTR, DWORD, LPWSTR, int))real("GetLocaleInfoEx"))(n, t, b, c);
}
void *const impl1 IMP(GetLocaleInfoEx, 16) = (void *)old_GetLocaleInfoEx;
static int WINAPI old_GetCalendarInfoEx(LPCWSTR n, CALID a, LPCWSTR r, CALTYPE t, LPWSTR b, int c, LPDWORD v)
{
    if (plain_name(n)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    if ((t & 0xFFFF) >= 0x38) { SetLastError(ERROR_INVALID_FLAGS); return 0; }
    return ((int (WINAPI *)(LPCWSTR, CALID, LPCWSTR, CALTYPE, LPWSTR, int, LPDWORD))real("GetCalendarInfoEx"))(n, a, r, t, b, c, v);
}
void *const impl2 IMP(GetCalendarInfoEx, 28) = (void *)old_GetCalendarInfoEx;
static BOOL WINAPI old_IsValidLocaleName(LPCWSTR n) { return !plain_name(n) && ((BOOL (WINAPI *)(LPCWSTR))real("IsValidLocaleName"))(n); }
void *const impl3 IMP(IsValidLocaleName, 4) = (void *)old_IsValidLocaleName;
static LCID WINAPI old_LocaleNameToLCID(LPCWSTR n, DWORD f)
{
    if (f || plain_name(n)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    return ((LCID (WINAPI *)(LPCWSTR, DWORD))real("LocaleNameToLCID"))(n, f);
}
void *const impl4 IMP(LocaleNameToLCID, 8) = (void *)old_LocaleNameToLCID;
static BOOL WINAPI old_EnumSystemLocalesEx(LOCALE_ENUMPROCEX p, DWORD f, LPARAM l, LPVOID r)
{
    if (f & 0x30) { SetLastError(ERROR_INVALID_FLAGS); return FALSE; }
    return ((BOOL (WINAPI *)(LOCALE_ENUMPROCEX, DWORD, LPARAM, LPVOID))real("EnumSystemLocalesEx"))(p, 0x20, l, r);
}
void *const impl5 IMP(EnumSystemLocalesEx, 16) = (void *)old_EnumSystemLocalesEx;
#endif
