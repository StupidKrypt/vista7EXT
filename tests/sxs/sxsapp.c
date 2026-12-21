/* A program that imports a DLL from Windows' side-by-side store (gdiplus,
 * as Steam's GfnRuntimeSdk.dll does) and one from a private assembly in a
 * folder of its own (as brave.exe imports chrome_elf.dll from
 * Application\<version>\). Never run: vxpatch /check only reads it. */
#include <windows.h>
int __stdcall GdiplusStartup(ULONG_PTR *, const void *, void *);
__declspec(dllimport) int __stdcall priv_fn(void);
__declspec(dllimport) int __stdcall gone_fn(void);          /* gonedll.dll: on no PC */
int mainCRTStartup(void) { return GdiplusStartup(0, 0, 0) + priv_fn() + gone_fn(); }
