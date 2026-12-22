/* What VistaExt cleans up after a program is gone (libvxpatch, vxp_forget): the
 * service does it with its own rights in folders the user owns. */
#include "../../src/vxpatch/patch_int.h"
#include "../../src/common/console.h"

static int g_bad;
static void check(BOOL ok, const char *what)
{
    WCHAR w[200];
    int i;
    for (i = 0; what[i] && i < 199; i++) w[i] = what[i];
    w[i] = 0;
    con_write(ok ? L"PASS: " : L"FAIL: "); con_write(w); con_write(L"\r\n");
    if (!ok) g_bad++;
}
static void put(const WCHAR *p) { HANDLE h = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL); DWORD n; WriteFile(h, "x", 1, &n, NULL); CloseHandle(h); }
static BOOL there(const WCHAR *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }
static void list(const WCHAR *key, const WCHAR *path)
{
    HKEY k;
    RegCreateKeyExW(HKEY_LOCAL_MACHINE, key, 0, NULL, 0, KEY_ALL_ACCESS | VX_REG_VIEW, NULL, &k, NULL);
    RegSetValueExW(k, path, 0, REG_SZ, (const BYTE *)L"", 2);
    RegCloseKey(k);
}

int wmain(int argc, WCHAR **argv)
{
    CreateDirectoryW(L"C:\\u", NULL); CreateDirectoryW(L"C:\\u\\real", NULL); CreateDirectoryW(L"C:\\other", NULL);
    put(L"C:\\u\\a.exe.vxorig");
    vxp_forget(L"C:\\u\\a.exe", NULL, NULL);
    check(there(L"C:\\u\\a.exe.vxorig"), "a .vxorig that VistaExt never made is not deleted");

    list(VX_REG_PATCHED, L"C:\\u\\b.exe"); put(L"C:\\u\\b.exe.vxorig");
    SetFileAttributesW(L"C:\\u\\b.exe.vxorig", FILE_ATTRIBUTE_READONLY);
    vxp_forget(L"C:\\u\\b.exe", NULL, NULL);
    check(!there(L"C:\\u\\b.exe.vxorig"), "VistaExt's own backup goes with the program, also a read-only one");

    /* C:\u\link leads to C:\other (made by run.sh): the listed path is not where the file is */
    list(VX_REG_PATCHED, L"C:\\u\\link\\c.exe"); put(L"C:\\other\\c.exe.vxorig");
    check(there(L"C:\\u\\link\\c.exe.vxorig"), "(the link of the test works)");
    vxp_forget(L"C:\\u\\link\\c.exe", NULL, NULL);
    if (argc > 1) return g_bad;              /* (Wine sees a Linux link as a plain folder: tests/vm/cases/forget.cmd checks this one) */
    check(there(L"C:\\other\\c.exe.vxorig"), "a backup reached through a link in the folder is not deleted");
    con_print(L"%d failed\r\n", g_bad);
    return g_bad;
}
