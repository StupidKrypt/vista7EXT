/* dllplace: loads a list of Windows' own DLLs and prints where each one is.
 * Windows gives a DLL one place for all programs until the next restart. Run as a
 * plain program and as one VistaExt runs, the output must be the same: when
 * VistaExt's own memory lies where a DLL belongs, that DLL is moved, and a moved
 * user32.dll makes programs crash (Windows calls it at its usual place).
 * (A DLL no program has loaded any more gets a new place: "dllplace /hold" keeps
 * them all loaded for 20 seconds; compare while it runs.)
 * dllplace /user32: exit code 1 if this Windows put user32 right behind kernel32. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"

int wmain(int argc, WCHAR **argv)
{
    static const WCHAR *const dll[] = { L"ntdll", L"kernel32", L"user32", L"gdi32", L"psapi", L"advapi32", L"rpcrt4", L"msvcrt",
        L"ws2_32", L"nsi", L"ole32", L"oleaut32", L"shell32", L"shlwapi", L"userenv", L"wldap32", L"clbcatq", L"winmm", L"crypt32",
        L"setupapi", L"imm32", L"msctf", L"lpk", L"usp10", L"comdlg32", L"urlmon", L"wininet", L"iertutil", L"normaliz", L"imagehlp",
        L"version", L"uxtheme", L"dwmapi", L"secur32", L"bcrypt", L"winhttp", L"iphlpapi", L"dnsapi" };
    unsigned i;
    BOOL hold;
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/user32")) {
        BYTE *k = (BYTE *)GetModuleHandleW(L"kernel32"), *u = (BYTE *)LoadLibraryW(L"user32");
        IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS *)(k + ((IMAGE_DOS_HEADER *)k)->e_lfanew);
        ULONG_PTR end = ((ULONG_PTR)k + nh->OptionalHeader.SizeOfImage + 0xFFFF) & ~(ULONG_PTR)0xFFFF;
        con_print(L"kernel32 %p ends %p, user32 %p, ntdll %p\r\n", k, (void *)end, u, GetModuleHandleW(L"ntdll"));
        return (ULONG_PTR)u == end;
    }
    hold = argc > 1 && !vx_wcsicmp(argv[1], L"/hold");
    for (i = 0; i < sizeof(dll) / sizeof(dll[0]); i++) con_print(L"%s %p\r\n", dll[i], LoadLibraryW(dll[i]));
    if (hold) Sleep(20000);
    return 0;
}
