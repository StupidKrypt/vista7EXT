/* privtest.exe: names in logs and reports. Somebody who gets an account after the service has started is hidden, too. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include "../../src/common/private.h"
#define KEY L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList\\S-1-5-21-1-2-3-"
static void account(const WCHAR *sid, const WCHAR *folder)
{
    WCHAR k[200];
    HKEY h;
    vx_wcscpyn(k, KEY, 200); vx_wcscatn(k, sid, 200);
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, k, 0, NULL, 0, KEY_ALL_ACCESS | KEY_WOW64_64KEY, NULL, &h, NULL)) return;
    RegSetValueExW(h, L"ProfileImagePath", 0, REG_SZ, (const BYTE *)folder, (vx_wcslen(folder) + 1) * sizeof(WCHAR));
    RegCloseKey(h);
}
static int is(const WCHAR *what, const WCHAR *text, const WCHAR *want)
{
    WCHAR *c = vx_private_copy(text);
    BOOL ok = c && !vx_wcscmp(c, want);
    con_print(L"%s %s [%s]\r\n", ok ? L"PASS:" : L"FAIL:", what, c ? c : L"");
    return !ok;
}
int wmain(int argc, WCHAR **argv)
{
    int bad = 0;
    WCHAR sid[16];
    account(L"1001", L"C:\\Users\\firstperson");
    bad += is(L"there from the start", L"D:\\x\\firstperson\\a.txt", L"D:\\x\\***\\a.txt");
    account(L"1002", L"C:\\Users\\latecomer");
    vx_private_again();
    bad += is(L"an account made later", L"D:\\x\\latecomer\\a.txt", L"D:\\x\\***\\a.txt");
    bad += is(L"the first still", L"D:\\x\\firstperson\\a.txt", L"D:\\x\\***\\a.txt");
    for (int i = 0; i < 60; i++) {
        WCHAR f[64];
        wsprintfW(sid, L"%d", 2000 + i); wsprintfW(f, L"C:\\Users\\many%dperson", i);
        account(sid, f);
    }
    vx_private_again();
    bad += is(L"many accounts", L"D:\\x\\many59person\\a.txt", L"D:\\x\\***\\a.txt");
    bad += is(L"nobody's name", L"D:\\x\\nobodyhere\\a.txt", L"D:\\x\\nobodyhere\\a.txt");
    return bad;
}
