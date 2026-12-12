/* loadcfg.c - a load configuration with a security cookie, as Microsoft's
 * compiler puts into every program (the linker finds it by the name
 * _load_config_used). Linked into probe10.exe only: a test program whose
 * header asks for Windows 10, made like the real ones (Discord's and
 * Squirrel's helpers). Windows 8.1 does not start a program that asks for
 * 6.3 or later without a cookie (mingw-w64 bug 968; startproc.h): the other
 * test programs have none, so that case is tested with them. */
#include <windows.h>

#ifdef _WIN64
ULONG_PTR vx_security_cookie = 0x00002B992DDFA232ULL;   /* the value Windows replaces at start */
const IMAGE_LOAD_CONFIG_DIRECTORY64 _load_config_used = {
#else
ULONG_PTR vx_security_cookie = 0xBB40E64E;
const IMAGE_LOAD_CONFIG_DIRECTORY32 _load_config_used = {
#endif
    .Size = sizeof(_load_config_used),
    .SecurityCookie = (ULONG_PTR)&vx_security_cookie,
};
