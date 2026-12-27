/* imports what a Qt 6.11 program does; never run */
#include <windows.h>
__declspec(dllimport) void *__cdecl ucnv_open(const char *, int *);
void __stdcall start(void) { int e = 0; ExitProcess(ucnv_open("x", &e) != 0); }
