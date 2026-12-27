/* gdipstart - a program without a manifest that has a function of GDI+ 1.1 in its import table (Zoom's way). Vista gives such a
 * program 1.0, and it does not start. 0: it starts, 1.1 answers, and LoadLibrary gives the same DLL. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
int WINAPI GdipCreateEffect(GUID, void **);
int WINAPI GdipDeleteEffect(void *);
int WINAPI GdiplusStartup(ULONG_PTR *, const void *, void *);
int wmain(void)
{
    struct { UINT32 v; void *cb; BOOL a, b; DWORD more; } in = { 2 };
    static const GUID blur = { 0x633C80A4, 0x1843, 0x482B, { 0x9E, 0xF2, 0xBE, 0x28, 0x34, 0xC5, 0xFD, 0xD4 } };
    ULONG_PTR tok = 0;
    void *e = NULL;
    WCHAR p[MAX_PATH] = L"", q[MAX_PATH] = L"";
    int s = GdiplusStartup(&tok, &in, NULL), c = s ? -1 : GdipCreateEffect(blur, &e);
    MEMORY_BASIC_INFORMATION mi;
    HMODULE one, two;
    VirtualQuery((void *)GetProcAddress(GetModuleHandleW(L"gdiplus.dll"), "GdiplusStartup"), &mi, sizeof(mi));
    one = (HMODULE)mi.AllocationBase;
    two = LoadLibraryW(L"gdiplus.dll");
    GetModuleFileNameW(one, p, MAX_PATH);
    GetModuleFileNameW(two, q, MAX_PATH);
    if (e) GdipDeleteEffect(e);
    con_print(L"start %d, effect %d, one copy: %s\r\n  %s\r\n  %s\r\n", s, c, one == two ? L"yes" : L"NO", p, q);
    return s ? 1 : c ? 2 : one != two ? 3 : 0;
}
