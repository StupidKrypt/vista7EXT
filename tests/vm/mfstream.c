/* mfstream [dll]: MFCreateMFByteStreamOnStream (Windows 7) as programs use it: a COM stream of 100 known
 * bytes read, written and sought through Media Foundation, now and in the background.
 *   mfstream mfpvx.dll     VistaExt's (its real name in System32); without: Windows' own mfplat.dll, to compare */
#define COBJMACROS
#include <windows.h>
#include <objbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <stdarg.h>
static void say(const char *f, ...) { char b[300]; DWORD n; va_list a; va_start(a, f); wvsprintfA(b, f, a); va_end(a); WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, lstrlenA(b), &n, NULL); }
void *memset(void *d, int c, size_t n) { char *p = d; while (n--) *(volatile char *)p++ = (char)c; return d; }
int memcmp(const void *a, const void *b, size_t n) { const BYTE *p = a, *q = b; for (; n; n--, p++, q++) if (*p != *q) return *p - *q; return 0; }
void *memcpy(void *d, const void *s, size_t n) { char *p = d; const char *q = s; while (n--) *(volatile char *)p++ = *q++; return d; }
static int good, bad;
static int sys7;                       /* Windows 7 itself: seeks from the current place, and attributes, differ there (measured) */
static void ck(int c, const char *w) { if (c) good++; else bad++; say("%s %s\r\n", c ? "  ok " : "FAIL ", w); }
static const GUID IID_BS = { 0xad4c1b00, 0x4bf7, 0x422f, { 0x91, 0x75, 0x75, 0x66, 0x93, 0xd9, 0x13, 0x0d } };
static const GUID IID_AT = { 0x2cd2d921, 0xc447, 0x44a7, { 0xa1, 0x3c, 0x4a, 0xda, 0xbf, 0xc2, 0x47, 0xe3 } };
static const GUID IID_CB = { 0xa27003cf, 0x2354, 0x4f2a, { 0x8d, 0x6a, 0xab, 0x7c, 0xff, 0x15, 0x43, 0x7e } };
static const GUID IID_UN = { 0, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID KEY = { 0xfc358289, 0x3cb6, 0x460c, { 0xa4, 0x24, 0xb6, 0x68, 0x12, 0x60, 0x37, 0x5a } };
static HANDLE ev; static IMFByteStream *g; static ULONG got; static HRESULT ghr; static BOOL writing; static IUnknown *gstate;
static HRESULT WINAPI qi(IMFAsyncCallback *t, REFIID i, void **o) { if (IsEqualGUID(i, &IID_UN) || IsEqualGUID(i, &IID_CB)) { *o = t; return S_OK; } *o = NULL; return E_NOINTERFACE; }
static ULONG WINAPI ar(IMFAsyncCallback *t) { (void)t; return 2; }
static HRESULT WINAPI gp(IMFAsyncCallback *t, DWORD *a, DWORD *b) { (void)t; (void)a; (void)b; return E_NOTIMPL; }
static HRESULT WINAPI inv(IMFAsyncCallback *t, IMFAsyncResult *r)
{
    (void)t;
    gstate = NULL; IMFAsyncResult_GetState(r, &gstate);
    ghr = writing ? IMFByteStream_EndWrite(g, r, &got) : IMFByteStream_EndRead(g, r, &got);
    SetEvent(ev); return S_OK;
}
static IMFAsyncCallbackVtbl vt = { qi, ar, ar, gp, inv };
static IMFAsyncCallback cb = { &vt };
static const char *arg(void) { char *c = GetCommandLineA(); int q = 0; for (; *c && (q || *c != ' '); c++) if (*c == '"') q = !q; while (*c == ' ') c++; return *c ? c : "mfplat.dll"; }
static int run(void)
{
    const char *name = arg();
    HMODULE m = LoadLibraryA(name), sys = LoadLibraryA("mfplat.dll");
    HRESULT (WINAPI *make)(IStream *, IMFByteStream **) = (void *)GetProcAddress(m, "MFCreateMFByteStreamOnStream");
    HRESULT (WINAPI *start)(ULONG, DWORD) = (void *)GetProcAddress(sys, "MFStartup");
    IStream *s; IMFByteStream *b = NULL; IMFAttributes *a = NULL; IUnknown *u1 = NULL, *u2 = NULL;
    BYTE d[100], r[200]; ULONG n; QWORD q; DWORD caps; BOOL e; LARGE_INTEGER z; int i; UINT32 len; WCHAR w[40]; ULONG rc;
    say("%s\r\n", name); sys7 = m == sys /* Windows' own */ && (GetVersion() & 0xffff) == 0x0106;
    ck(make != NULL, "the function is there");
    if (!make) { say("1 failed\r\n"); return 1; }
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(start(0x20070, 0))) start(0x10070, 0);
    ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    for (i = 0; i < 100; i++) d[i] = (BYTE)(i + 1);
    CreateStreamOnHGlobal(NULL, TRUE, &s);
    IStream_Write(s, d, 100, &n); z.QuadPart = 0; IStream_Seek(s, z, STREAM_SEEK_SET, NULL);
    ck(make(s, &b) == S_OK && b, "a byte stream is made"); if (!b) return 1;
    g = b;
    ck(IMFByteStream_GetLength(b, &q) == S_OK && q == 100, "its length");
    ck(IMFByteStream_GetCapabilities(b, &caps) == S_OK && (caps & 5) == 5, "can be read and sought");
    ck(IMFByteStream_Read(b, r, 10, &n) == S_OK && n == 10 && r[0] == 1 && r[9] == 10, "reads 10 bytes");
    ck(IMFByteStream_GetCurrentPosition(b, &q) == S_OK && q == 10, "the position moved on");
    ck(IMFByteStream_SetCurrentPosition(b, 90) == S_OK && IMFByteStream_Read(b, r, 50, &n) == S_OK && n == 10 && r[0] == 91, "a read at the end is shorter, without an error");
    ck(IMFByteStream_IsEndOfStream(b, &e) == S_OK && e, "says it is at the end");
    ck(IMFByteStream_Seek(b, msoBegin, 20, 0, &q) == S_OK && q == 20, "seek from the start");
    if (sys7) IMFByteStream_SetCurrentPosition(b, 25);
    else ck(IMFByteStream_Seek(b, msoCurrent, 5, 0, &q) == S_OK && q == 25, "seek from here");
    memset(r, 0, sizeof(r));
    ck(IMFByteStream_BeginRead(b, r, 30, &cb, (IUnknown *)s) == S_OK && WaitForSingleObject(ev, 5000) == 0, "a background read calls back");
    ck(ghr == S_OK && got == 30 && r[0] == 26 && r[29] == 55, "with the right bytes");
    ck(gstate == (IUnknown *)s, "and the program's own object");
    ck(IMFByteStream_GetCurrentPosition(b, &q) == S_OK && q == 55, "and the position after it");
    writing = TRUE; IMFByteStream_SetCurrentPosition(b, 100); memset(r, 7, 20);
    ck(IMFByteStream_BeginWrite(b, r, 20, &cb, NULL) == S_OK && WaitForSingleObject(ev, 5000) == 0 && ghr == S_OK && got == 20, "a background write");
    ck(IMFByteStream_GetLength(b, &q) == S_OK && q == 120, "made it longer");
    IMFByteStream_SetCurrentPosition(b, 119); r[0] = 0;
    ck(IMFByteStream_Read(b, r, 1, &n) == S_OK && r[0] == 7, "and is there");
    if (!sys7) ck(IMFByteStream_QueryInterface(b, &IID_AT, (void **)&a) == S_OK && a, "has attributes");
    if (a) {
        ck(IMFAttributes_SetString(a, &KEY, L"video/mp4") == S_OK && IMFAttributes_GetString(a, &KEY, w, 40, &len) == S_OK && len == 9 && !lstrcmpW(w, L"video/mp4"), "that keep the content type");
        IMFAttributes_QueryInterface(a, &IID_UN, (void **)&u1); IMFByteStream_QueryInterface(b, &IID_UN, (void **)&u2);
        ck(u1 == u2 && u1, "are the same object");
        IUnknown_Release(u1); IUnknown_Release(u2); IMFAttributes_Release(a);
    }
    { IStream_AddRef(s); rc = IStream_Release(s); Sleep(200); n = IMFByteStream_Release(b); IStream_AddRef(s); ck(n == 0 && IStream_Release(s) < rc, "lets go of the program's stream at the end"); }
    say("%d passed, %d failed\r\n", good, bad);
    return bad;
}
void start_(void) { ExitProcess((UINT)run()); }
