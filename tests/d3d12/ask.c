/* how many adapters does dxcore list, all and those with Direct3D 12? */
#define INITGUID
#define COBJMACROS
#include <windows.h>
#include <dxcore.h>
extern int __cdecl printf(const char *, ...);
static const GUID gfx11 = { 0x8c47866b, 0x7583, 0x450d, { 0xf0, 0xf0, 0x6b, 0xad, 0xa8, 0x95, 0xaf, 0x4b } };
static const GUID gfx12 = { 0x0c9ece4d, 0x2f6e, 0x4f01, { 0x8c, 0x96, 0xe8, 0x9e, 0x33, 0x1b, 0x47, 0xb1 } };
int __cdecl main(void)
{
    HRESULT (WINAPI *mk)(REFIID, void **) = (void *)GetProcAddress(LoadLibraryA("dxcrvx.dll"), "DXCoreCreateAdapterFactory");
    IDXCoreAdapterFactory *f;
    IDXCoreAdapterList *a, *b;
    HRESULT r = mk ? mk(&IID_IDXCoreAdapterFactory, (void **)&f) : E_FAIL;
    if (r) { printf("no factory %lx\n", r); ExitProcess(1); }
    if ((r = f->lpVtbl->CreateAdapterList(f, 1, &gfx11, &IID_IDXCoreAdapterList, (void **)&a)) ||
        (r = f->lpVtbl->CreateAdapterList(f, 1, &gfx12, &IID_IDXCoreAdapterList, (void **)&b))) { printf("no list %lx\n", r); ExitProcess(1); }
    printf("%s, %s\n", a->lpVtbl->GetAdapterCount(a) ? "adapters" : "no adapters", b->lpVtbl->GetAdapterCount(b) ? "Direct3D 12" : "no Direct3D 12");
    ExitProcess(0);
}
