/* secvx.dll for Windows 7 and 8: their own TLS, asked for the Windows 10 way.
 *
 * A program that is told Windows 10 (libcurl, for one, in Epic's launcher and
 * many others) describes the TLS it wants with SCH_CREDENTIALS, which came with
 * Windows 10 1809. SChannel of 7 and 8 refuses that (SEC_E_UNKNOWN_CREDENTIALS),
 * and no connection can be made. Here it is written as the SCHANNEL_CRED these
 * Windows know. The same programs offer ALPN, which came with 8.1, and give up
 * if they cannot ask what was agreed on: the offer is left out, and the answer
 * is "nothing" (they use HTTP/1.1 then). Everything else goes to Windows as it
 * is. (Vista has a secvx.dll that does more: secvx.c. The Windows 8 build has
 * both: secvx.c in front, which on 8.0 makes the outgoing connections itself
 * and gives everything else to these.)
 *
 * Microsoft Learn: SCH_CREDENTIALS, TLS_PARAMETERS, SCHANNEL_CRED,
 * InitializeSecurityContext (Schannel), SecPkgContext_ApplicationProtocol. */
#define SECURITY_WIN32
#include "../common/vx.h"
#include <sspi.h>
#include <schannel.h>
#include <wincrypt.h>
#include "newcred.h"

#define SEC_FN(name, ret, params, args) typedef ret (WINAPI *name##_fn) params;
#include "sspicli.inc"
#undef SEC_FN
static struct {
#define SEC_FN(name, ret, params, args) name##_fn name;
#include "sspicli.inc"
#undef SEC_FN
} g_real;
static CRITICAL_SECTION g_cs;

static BOOL has_alpn(void)
{
    DWORD major, minor;
    vx_real_version(&major, &minor);                     /* (whatever the program is told) */
    return major > 6 || (major == 6 && minor >= 3);
}

/* out, or auth itself if it is not the new kind or cannot be said the old way
 * (TLS 1.3 only: these Windows do not have it, and refuse) */
static void *old_way(const void *package, BOOL wide, ULONG use, void *auth, SCHANNEL_CRED *out)
{
    const new_cred *n = auth;
    DWORD on = 0;
    if (!auth || n->version != 5 || !is_schannel(package, wide)) return auth;
    if (use & SECPKG_CRED_OUTBOUND) on |= 0x80 | 0x200 | 0x800;         /* SP_PROT_TLS1_0/1_1/1_2_CLIENT */
    if (use & SECPKG_CRED_INBOUND) on |= 0x40 | 0x100 | 0x400;          /* ... _SERVER */
    if (n->tlss && n->tls) on &= ~n->tls->disabled;
    if (!on) return auth;
    vx_memset(out, 0, sizeof(*out));
    out->dwVersion = SCHANNEL_CRED_VERSION;
    out->cCreds = n->creds;
    out->paCred = n->cred;
    out->hRootStore = n->roots;
    out->cMappers = n->mappers;
    out->aphMappers = n->mapper;
    out->grbitEnabledProtocols = on;
    out->dwSessionLifespan = n->life;
    out->dwFlags = n->flags;
    out->dwCredFormat = n->format;
    VX_TRACE("SCH_CREDENTIALS written as SCHANNEL_CRED");
    return out;
}

static SECURITY_STATUS WINAPI my_AcquireCredentialsHandleA(LPSTR who, LPSTR package, ULONG use, PVOID id, PVOID auth, SEC_GET_KEY_FN f, PVOID arg, PCredHandle h, PTimeStamp life)
{
    SCHANNEL_CRED c;
    return g_real.AcquireCredentialsHandleA(who, package, use, id, old_way(package, FALSE, use, auth, &c), f, arg, h, life);
}

static SECURITY_STATUS WINAPI my_AcquireCredentialsHandleW(LPWSTR who, LPWSTR package, ULONG use, PVOID id, PVOID auth, SEC_GET_KEY_FN f, PVOID arg, PCredHandle h, PTimeStamp life)
{
    SCHANNEL_CRED c;
    return g_real.AcquireCredentialsHandleW(who, package, use, id, old_way(package, TRUE, use, auth, &c), f, arg, h, life);
}

/* ---- ALPN ------------------------------------------------------------------ */
#define ALPN_BUFFER 18               /* SECBUFFER_APPLICATION_PROTOCOLS */
#define ALPN_ATTR   35               /* SECPKG_ATTR_APPLICATION_PROTOCOL */

static PSecBufferDesc without_alpn(PSecBufferDesc in, SecBufferDesc *d, SecBuffer *b, ULONG most)
{
    ULONG i, n = 0;
    if (!in || !in->pBuffers || !in->cBuffers || in->cBuffers > most) return in;
    for (i = 0; i < in->cBuffers && (in->pBuffers[i].BufferType & ~SECBUFFER_ATTRMASK) != ALPN_BUFFER; i++) ;
    if (i == in->cBuffers || has_alpn()) return in;
    for (i = 0; i < in->cBuffers; i++)
        if ((in->pBuffers[i].BufferType & ~SECBUFFER_ATTRMASK) != ALPN_BUFFER) b[n++] = in->pBuffers[i];
    if (!n) return NULL;
    *d = *in;
    d->cBuffers = n;
    d->pBuffers = b;
    return d;
}

/* what Windows wrote into the copies (SECBUFFER_EXTRA) belongs to the program */
static void give_back(PSecBufferDesc in, const SecBufferDesc *used, const SecBufferDesc *d)
{
    ULONG i, n = 0;
    if (used != d) return;
    for (i = 0; i < in->cBuffers; i++)
        if ((in->pBuffers[i].BufferType & ~SECBUFFER_ATTRMASK) != ALPN_BUFFER) in->pBuffers[i] = d->pBuffers[n++];
}

#define ISC(AW, STR) \
static SECURITY_STATUS WINAPI my_InitializeSecurityContext##AW(PCredHandle c, PCtxtHandle x, STR host, ULONG req, ULONG r1, ULONG rep, PSecBufferDesc in, \
                                                               ULONG r2, PCtxtHandle nx, PSecBufferDesc out, ULONG *attr, PTimeStamp life) \
{ \
    SecBufferDesc d; \
    SecBuffer b[8]; \
    PSecBufferDesc used = without_alpn(in, &d, b, 8); \
    SECURITY_STATUS st = g_real.InitializeSecurityContext##AW(c, x, host, req, r1, rep, used, r2, nx, out, attr, life); \
    give_back(in, used, &d); \
    return st; \
}
ISC(A, LPSTR)
ISC(W, LPWSTR)

static SECURITY_STATUS nothing_agreed(SECURITY_STATUS st, ULONG attr, void *out)
{
    if (attr != ALPN_ATTR || (st != SEC_E_UNSUPPORTED_FUNCTION && st != SEC_E_INVALID_TOKEN) || !out || has_alpn()) return st;
    vx_memset(out, 0, sizeof(alpn_answer));              /* SecApplicationProtocolNegotiationStatus_None */
    return SEC_E_OK;
}

static SECURITY_STATUS WINAPI my_QueryContextAttributesA(PCtxtHandle h, ULONG attr, PVOID out)
{
    return nothing_agreed(g_real.QueryContextAttributesA(h, attr, out), attr, out);
}

static SECURITY_STATUS WINAPI my_QueryContextAttributesW(PCtxtHandle h, ULONG attr, PVOID out)
{
    return nothing_agreed(g_real.QueryContextAttributesW(h, attr, out), attr, out);
}

/* ---- the table of functions ------------------------------------------------ */
#define TABLE(AW) \
static PSecurityFunctionTable##AW WINAPI my_InitSecurityInterface##AW(void) \
{ \
    static SecurityFunctionTable##AW t; \
    static BOOL ready; \
    PSecurityFunctionTable##AW r = g_real.InitSecurityInterface##AW(); \
    if (!r) return NULL; \
    EnterCriticalSection(&g_cs); \
    if (!ready) { \
        t = *r; \
        t.AcquireCredentialsHandle##AW = (void *)my_AcquireCredentialsHandle##AW; \
        t.InitializeSecurityContext##AW = my_InitializeSecurityContext##AW; \
        t.QueryContextAttributes##AW = my_QueryContextAttributes##AW; \
        ready = TRUE; \
    } \
    LeaveCriticalSection(&g_cs); \
    return &t; \
}
TABLE(A)
TABLE(W)

static const void *const *init(void *const *real)
{
    static const void *const mine[] = {
#define SEC_FN(name, ret, params, args) (const void *)my_##name,
#include "sspicli.inc"
#undef SEC_FN
    };
    vx_pin(real[0]);                  /* Windows' DLL stays from now on: a program can load, use and drop it again and again */
    EnterCriticalSection(&g_cs);
    vx_memcpy(&g_real, real, sizeof(g_real));
    LeaveCriticalSection(&g_cs);
    return mine;
}

#ifdef VX_SECVX_INNER
/* The Windows 8 build: a part of secvx.c's DLL, which puts these in front of
 * Windows' own (real: in the order of sspicli.inc) */
void newcred_attach(void);
const void *const *newcred_init(void *const *real);
void newcred_attach(void) { InitializeCriticalSection(&g_cs); }
const void *const *newcred_init(void *const *real) { return init(real); }
#else
VX_EXPORT const void *const *WINAPI VxSecInit(void *const *real);
VX_EXPORT const void *const *WINAPI VxSecInit(void *const *real) { return init(real); }

BOOL WINAPI DllMainCRTStartup(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        InitializeCriticalSection(&g_cs);
        vx_pin((void *)DllMainCRTStartup);                /* its functions are in others' tables */
    }
    return TRUE;
}
#endif
