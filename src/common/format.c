/* format.c - wsprintf without user32.
 *
 * user32 and gdi32 set up a window station, a heap and more in every process
 * that has them: much for a service or a waiting program that only puts
 * numbers into texts. ntdll is in every process and has the C formatter that
 * Windows' own services use. At most 1023 characters, as with wsprintf. */
#include "vx.h"
#include <stdarg.h>

static FARPROC formatter(const char *name)
{
    return GetProcAddress(GetModuleHandleW(L"ntdll.dll"), name);
}

int WINAPI vx_wvsprintfW(WCHAR *out, const WCHAR *fmt, va_list ap)
{
    static int (__cdecl *f)(WCHAR *, size_t, const WCHAR *, va_list);
    int n;
    if (!f) f = (int (__cdecl *)(WCHAR *, size_t, const WCHAR *, va_list))(void *)formatter("_vsnwprintf");
    n = f(out, 1023, fmt, ap);
    if (n < 0 || n > 1023) n = 1023;                  /* (cut) */
    out[n] = 0;
    return n;
}

int WINAPIV vx_wsprintfW(WCHAR *out, const WCHAR *fmt, ...)
{
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vx_wvsprintfW(out, fmt, ap);
    va_end(ap);
    return n;
}

int WINAPIV vx_wsprintfA(char *out, const char *fmt, ...)
{
    static int (__cdecl *f)(char *, size_t, const char *, va_list);
    va_list ap;
    int n;
    if (!f) f = (int (__cdecl *)(char *, size_t, const char *, va_list))(void *)formatter("_vsnprintf");
    va_start(ap, fmt);
    n = f(out, 1023, fmt, ap);
    va_end(ap);
    if (n < 0 || n > 1023) n = 1023;
    out[n] = 0;
    return n;
}
