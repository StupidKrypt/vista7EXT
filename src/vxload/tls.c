/* tls.c - TLS connections go to secvx.dll.
 *
 * Windows 7 and 8: sspicli.dll has the functions (secur32.dll forwards there).
 * Programs told Windows 10 describe the TLS they want in a way these do not
 * know; secvx.dll translates (src/secvx/newcred.c).
 * Vista's own ends at TLS 1.0, which hardly any server accepts. Its functions
 * (secur32.dll; WinINet and WinHTTP get them from security.dll, which forwards
 * there) go to secvx.dll, which does the outgoing TLS connections itself and
 * gives everything else back to Windows. Windows 8.0's own has TLS 1.2 but no
 * ECDHE_RSA suite with AES-GCM, which many servers insist on (Steam's store:
 * WinHTTP error 12175): there secvx.dll does them too (the Windows 8 build has
 * the longer list, sspicli8.inc; on 8.1 secvx passes all but the translation
 * on to Windows). It is loaded when the first credentials are asked for.
 * VX_NO_TLS=1 leaves Windows' own. */
#define SECURITY_WIN32
#include "vxload_int.h"
#include <sspi.h>

#if VX_OS < 601
#define SEC_LIST "../secvx/secur32.inc"
#define SEC_DLL  L"secur32.dll"
#elif VX_OS < 602
#define SEC_LIST "../secvx/sspicli.inc"
#define SEC_DLL  L"sspicli.dll"
#else
#define SEC_LIST "../secvx/sspicli8.inc"
#define SEC_DLL  L"sspicli.dll"
#endif
enum {
#define SEC_FN(name, ret, params, args) SEC_##name,
#include SEC_LIST
#undef SEC_FN
    SEC_COUNT
};
static void *g_sec_real[SEC_COUNT];
static BYTE *g_dll;                       /* where they are */
static const void *const *volatile g_sec;

static BOOL sec_on(int which)
{
    static RTL_SRWLOCK lock = RTL_SRWLOCK_INIT;
    static volatile LONG failed;
    typedef const void *const *(WINAPI *init_fn)(void *const *);
    init_fn init;
    const void *const *tbl;
    if (g_sec) return TRUE;
    /* (only these start something: a handle of secvx's cannot exist before) */
    if (failed || (which != SEC_AcquireCredentialsHandleA && which != SEC_AcquireCredentialsHandleW &&
                   which != SEC_InitSecurityInterfaceA && which != SEC_InitSecurityInterfaceW)) return FALSE;
    RtlAcquireSRWLockExclusive(&lock);
    if (!g_sec && !failed) {
        if (!(init = (init_fn)own_function(L"secvx.dll", "VxSecInit")) || !(tbl = init(g_sec_real))) {
            trace("secvx.dll does not load: Windows' own TLS", NULL, NULL);
            failed = 1;
        } else {
            g_sec = tbl;
        }
    }
    RtlReleaseSRWLockExclusive(&lock);
    return g_sec != NULL;
}

#define SEC_FN(name, ret, params, args) \
    static ret WINAPI sec_##name params \
    { \
        return ((ret (WINAPI *) params)(sec_on(SEC_##name) ? g_sec[SEC_##name] : g_sec_real[SEC_##name])) args; \
    }
#include SEC_LIST
#undef SEC_FN

void secur32_loaded(BYTE *base, const UNICODE_STRING *full)
{
    static const struct { const char *name; void *hook; } f[] = {
#define SEC_FN(name, ret, params, args) { #name, (void *)sec_##name },
#include SEC_LIST
#undef SEC_FN
    };
    void *real[SEC_COUNT], *hook[SEC_COUNT];
    unsigned i, n = 0;
    if (g_dll || !in_windows(full) || !is_file(full, SEC_DLL) || env_set(L"VX_NO_TLS")) return;
    for (i = 0; i < SEC_COUNT; i++) {                      /* all or none */
        DWORD size, *entry = export_entry(base, f[i].name, &size);
        if (!entry) { trace("TLS stays Windows' own: not found:", f[i].name, NULL); return; }
        g_sec_real[i] = base + *entry;
    }
    g_dll = base;
    for (i = 0; i < SEC_COUNT; i++)
        if (export_hook(base, f[i].name, f[i].hook, &g_sec_real[i])) { real[n] = g_sec_real[i]; hook[n++] = f[i].hook; }
    import_hook(real, hook, n);
    trace("TLS goes to secvx.dll", NULL, NULL);
}

/* Unloaded before its first use: it may come back, at another place. (Once it
 * was used, secvx keeps it loaded.) */
void secur32_gone(BYTE *base) { if (base == g_dll) g_dll = NULL; }
