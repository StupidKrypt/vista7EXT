/* vxno.dll - "not supported", for functions this Windows lacks and VistaExt has no code for.
 *
 * A program that names such a function in its import table is not started by Windows at all, although it may
 * never call it, or can do without what it is for. vxload lets the import lead here (vxload/lacking.c), and the
 * function answers as the documentation says for something the system does not support: E_NOTIMPL, FALSE with
 * ERROR_CALL_NOT_IMPLEMENTED... It never claims that something was done.
 *
 * Only for imports. GetProcAddress and LoadLibrary go on saying that the function or DLL is not there: a program
 * that asks has another way for that, which is better than an error.
 *
 * lacking.txt lists the functions and their answers (tools/lacking.py); tools/gen.py ("lacking") leaves out what
 * this build of VistaExt has code for, and writes the entry points and the two tables. */
#include "../common/vx.h"

/* (made by gen.py: the functions' names, and which answer each gives) */
extern const char *const vxno_names[];
extern const unsigned char vxno_kinds[];
extern const unsigned vxno_count;

enum { NO_HRESULT, NO_ERROR32, NO_BOOL, NO_NTSTATUS, NO_CR, NO_RPC, NO_NULL, NO_MINUS1, NO_ZERO, NO_SCARD, NO_NOTHING };   /* as in gen.py */

/* for the reports and the diagnostics, once for each function: kernelvx keeps what a program asked for in vain */
static void tell(unsigned i)
{
    static LONG said[2048 / 32];
    static void (WINAPI *note)(const char *);
    static LONG looked;
    if (i >= 2048 || (InterlockedOr(&said[i / 32], 1L << (i % 32)) & (1L << (i % 32)))) return;
    if (!looked) {
        HMODULE k = GetModuleHandleW(L"kernelvx.dll");
        if (k) note = (void *)GetProcAddress(k, "VxNoteUnsupported");
        looked = 1;
    }
    if (note) note(vxno_names[i]);
}

ULONG_PTR WINAPI vxno_answer(unsigned i)
{
    DWORD err = GetLastError();
    unsigned k = i < vxno_count ? vxno_kinds[i] : NO_BOOL;
    tell(i);
    SetLastError(err);
    switch (k) {
    case NO_HRESULT:  return 0x80004001UL;                  /* E_NOTIMPL */
    case NO_ERROR32:  return ERROR_CALL_NOT_IMPLEMENTED;
    case NO_NTSTATUS: return 0xC0000002UL;                  /* STATUS_NOT_IMPLEMENTED */
    case NO_CR:       return 0x34;                          /* CR_CALL_NOT_IMPLEMENTED */
    case NO_RPC:      return 1764;                          /* RPC_S_CANNOT_SUPPORT */
    case NO_SCARD:    return 0x80100022UL;                  /* SCARD_E_UNSUPPORTED_FEATURE */
    case NO_NOTHING:  return 0;
    }
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
    return k == NO_MINUS1 ? ~(ULONG_PTR)0 : 0;
}
