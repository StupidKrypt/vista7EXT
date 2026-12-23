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
