/* gdifont.exe <gdivx.dll> <Cascadia Code.ttf>: a name that has another font put in its place is the program's own font
 * once the program has added it */
#include <windows.h>
#include "../../src/common/console.h"
typedef HFONT (WINAPI *mk_t)(const LOGFONTW *);
static mk_t mk;
static void face(WCHAR *out)
{
    LOGFONTW lf = { -20 };
    HDC dc = CreateCompatibleDC(NULL);
    HFONT f;
    lstrcpyW(lf.lfFaceName, L"Cascadia Code"); lf.lfCharSet = DEFAULT_CHARSET;
    f = mk(&lf);
    SelectObject(dc, f);
    GetTextFaceW(dc, 40, out);
    DeleteDC(dc); DeleteObject(f);
}
static int is(const WCHAR *what, BOOL ok, const WCHAR *got) { con_print(L"%s %s [%s]\r\n", ok ? L"PASS:" : L"FAIL:", what, got); return !ok; }
int wmain(int argc, WCHAR **argv)
{
    static BYTE d[4 << 20];
    HMODULE m = LoadLibraryW(argv[1]);
    HANDLE f, h;
    DWORD n = 0, k = 0;
    int bad = 0;
    WCHAR a[40];
    mk = (mk_t)GetProcAddress(m, "CreateFontIndirectW");
    face(a); bad += is(L"not there: another font", lstrcmpW(a, L"Cascadia Code"), a);
    f = CreateFileW(argv[2], GENERIC_READ, 1, NULL, 3, 0, NULL); ReadFile(f, d, sizeof(d), &n, NULL);
    h = ((HANDLE (WINAPI *)(void *, DWORD, void *, DWORD *))GetProcAddress(m, "AddFontMemResourceEx"))(d, n, NULL, &k);
    bad += is(L"added from memory", h && k, L"");
    face(a); bad += is(L"... and used", !lstrcmpW(a, L"Cascadia Code"), a);
    return bad;
}
