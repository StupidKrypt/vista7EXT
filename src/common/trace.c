#include "vx.h"

int vx_tracing = -1;

void vx_trace_init(void)
{
    DWORD e = GetLastError();
    vx_tracing = GetEnvironmentVariableW(L"VX_TRACE", NULL, 0) != 0 ? 1 : 0;
    SetLastError(e);
}

/* (a trace never changes the caller's last error: traces sit between a
 * failed call and the return that hands its error on) */
void vx_trace(const char *what)
{
    char b[200] = "vx: ";
    SIZE_T n = 4;
    DWORD e = GetLastError();
    if (vx_tracing < 0) vx_trace_init();
    if (vx_tracing > 0) {
        while (*what && n < sizeof(b) - 2) b[n++] = *what++;     /* no wsprintf: not every DLL has user32 */
        b[n++] = '\n';
        b[n] = 0;
        OutputDebugStringA(b);
    }
    SetLastError(e);
}
