/* A program's own fonts through IDWriteFactory, as Chromium's page processes load them:
 * register a collection loader, make a collection with it, let it go. fonttest <dwrvx.dll> */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <shellapi.h>
#include <dwrite.h>
static int bad, asked;
static void check(HRESULT hr, HRESULT want, const char *what) { char b[300]; DWORD n; wsprintfA(b, "%s %s (0x%x)\r\n", hr == want ? "PASS:" : "FAIL:", what, hr); WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, lstrlenA(b), &n, 0); if (hr != want) bad++; }
static HRESULT WINAPI q(IUnknown *t, REFIID i, void **o) { *o = t; return S_OK; }
static ULONG WINAPI r(IUnknown *t) { return 2; }
static HRESULT WINAPI e_next(IDWriteFontFileEnumerator *t, BOOL *has) { *has = FALSE; return S_OK; }
static HRESULT WINAPI e_file(IDWriteFontFileEnumerator *t, IDWriteFontFile **f) { *f = 0; return E_FAIL; }
static IDWriteFontFileEnumeratorVtbl evt = { (void *)q, (void *)r, (void *)r, e_next, e_file };
static IDWriteFontFileEnumerator en = { &evt };
static HRESULT WINAPI l_make(IDWriteFontCollectionLoader *t, IDWriteFactory *f, const void *key, UINT32 n, IDWriteFontFileEnumerator **out)
{ asked += n == 4 && *(const DWORD *)key == 0x1234; *out = &en; return S_OK; }
static IDWriteFontCollectionLoaderVtbl lvt = { (void *)q, (void *)r, (void *)r, l_make };
static IDWriteFontCollectionLoader ld = { &lvt };
void mainCRTStartup(void)
{
    int n; WCHAR **v = CommandLineToArgvW(GetCommandLineW(), &n);
    HMODULE m = LoadLibraryW(n > 1 ? v[1] : L"dwrite.dll");
    HRESULT (WINAPI *make)(DWRITE_FACTORY_TYPE, REFIID, IUnknown **) = m ? (void *)GetProcAddress(m, "DWriteCreateFactory") : 0;
    IDWriteFactory *f = 0; IDWriteFontCollection *c = 0; DWORD key = 0x1234;
    if (!make) { check(1, 0, "DWriteCreateFactory is there"); ExitProcess(2); }
    check(make(DWRITE_FACTORY_TYPE_ISOLATED, &IID_IDWriteFactory, (IUnknown **)&f), S_OK, "a factory");
    check(IDWriteFactory_RegisterFontCollectionLoader(f, &ld), S_OK, "RegisterFontCollectionLoader");
    check(IDWriteFactory_RegisterFontCollectionLoader(f, &ld), DWRITE_E_ALREADYREGISTERED, "once more: already registered");
    check(IDWriteFactory_CreateCustomFontCollection(f, &ld, &key, 4, &c), S_OK, "CreateCustomFontCollection");
    check(asked > 0, 1, "the program's loader was asked, with its key");
    if (c) { check(IDWriteFontCollection_GetFontFamilyCount(c), 0, "a collection without fonts"); IDWriteFontCollection_Release(c); }
    check(IDWriteFactory_UnregisterFontCollectionLoader(f, &ld), S_OK, "UnregisterFontCollectionLoader");
    ExitProcess(bad);
}
