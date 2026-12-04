/* ws2vx.dll - ws2_32 companion for Windows Vista and 7. Added: the Windows 8
 * way to look up a name without waiting (GetAddrInfoExW with an OVERLAPPED,
 * GetAddrInfoExCancel, GetAddrInfoExOverlappedResult), and GetHostNameW.
 * WSASocket takes a flag of Windows 7 SP1 (at the end).
 *
 * .NET takes the mere existence of GetAddrInfoExCancel as proof that
 * GetAddrInfoExW accepts an OVERLAPPED, and Chromium imports these names: so
 * all three have to work, or none may be there.
 *
 * Microsoft Learn, GetAddrInfoExW / GetAddrInfoExCancel /
 * GetAddrInfoExOverlappedResult:
 *   - WSA_IO_PENDING, then the routine (hEvent NULL) or the event; any other
 *     result came at once and no routine is called
 *   - the routine gets the error, and the OVERLAPPED whose Pointer is the
 *     caller's ppResult
 *   - the handle for cancelling is valid until the lookup is complete and is
 *     not closed; cancelling completes it at once with WSA_E_CANCELLED, and a
 *     lookup that is done (or unknown) gives WSA_INVALID_HANDLE
 * Here the lookup is this Windows' own waiting GetAddrInfoExW on a thread-pool
 * thread. A cancelled one runs on there, and its answer is thrown away (as
 * Microsoft says of older name services too). The timeout is not used: the
 * lookup ends when Windows' own limits are reached. */
#include "../common/vx.h"
#include <winsock2.h>
#include <ws2tcpip.h>

#define WS2 L"ws2_32.dll"

#if VX_OS < 602   /* Windows 8 and later have it: their .def forwards there */
#define VX_PENDING 0x103                      /* STATUS_PENDING (HasOverlappedIoCompleted) */

typedef void (CALLBACK *lookup_done)(DWORD err, DWORD bytes, LPWSAOVERLAPPED ov);
typedef struct lookup {
    struct lookup *next;                      /* g_lookups: those not complete yet */
    ULONG_PTR id;                             /* what the caller cancels it by (never used twice) */
    volatile LONG refs;                       /* the lookup itself, and a cancellation under way */
    WCHAR *name, *service;
    DWORD ns;
    GUID nsp, provider;
    BOOL has_nsp, has_hints;
    ADDRINFOEXW hints;
    PADDRINFOEXW *result;                     /* the caller's: untouched once it is complete */
    OVERLAPPED *ov;
    lookup_done done;
} lookup;
static lookup *g_lookups;
static ULONG_PTR g_next_id;
static SRWLOCK g_lock = SRWLOCK_INIT;

static void release(lookup *l)
{
    if (InterlockedDecrement(&l->refs)) return;
    if (l->name) HeapFree(GetProcessHeap(), 0, l->name);
    if (l->service) HeapFree(GetProcessHeap(), 0, l->service);
    HeapFree(GetProcessHeap(), 0, l);
}

static BOOL copy_str(const WCHAR *s, WCHAR **out)
{
    SIZE_T n;
    *out = NULL;
    if (!s) return TRUE;
    n = (vx_wcslen(s) + 1) * sizeof(WCHAR);
    if (!(*out = HeapAlloc(GetProcessHeap(), 0, n))) return FALSE;
    vx_memcpy(*out, s, n);
    return TRUE;
}

/* Takes a lookup off the list: whoever gets it completes it, once. By the
 * lookup (its answer came), or by the id (it is cancelled). */
static lookup *take(lookup *l, ULONG_PTR id)
{
    lookup **pp, *found = NULL;
    AcquireSRWLockExclusive(&g_lock);
    for (pp = &g_lookups; *pp; pp = &(*pp)->next)
        if (l ? *pp == l : (*pp)->id == id) {
            found = *pp;
            *pp = found->next;
            InterlockedIncrement(&found->refs);
            break;
        }
    ReleaseSRWLockExclusive(&g_lock);
    return found;
}

/* tells the caller; after this its OVERLAPPED may be gone */
static void complete(lookup *l, INT err, PADDRINFOEXW answer)
{
    OVERLAPPED *ov = l->ov;
    HANDLE ev = ov->hEvent;
    lookup_done done = l->done;
    *l->result = answer;
    ov->Pointer = l->result;
    ov->InternalHigh = 0;
    InterlockedExchangePointer((void *volatile *)&ov->Internal, (void *)(ULONG_PTR)(DWORD)err);
    if (done) done((DWORD)err, 0, ov);
    else if (ev) SetEvent(ev);
}

static DWORD WINAPI lookup_proc(LPVOID p)
{
    lookup *l = p;
    PADDRINFOEXW answer = NULL;
    INT err = GetAddrInfoExW(l->name, l->service, l->ns, l->has_nsp ? &l->nsp : NULL, l->has_hints ? &l->hints : NULL,
                             &answer, NULL, NULL, NULL, NULL);
    if (take(l, 0)) {
        complete(l, err, err ? NULL : answer);
        release(l);
    } else if (!err && answer) FreeAddrInfoExW(answer);          /* cancelled meanwhile */
    release(l);
    return 0;
}

static DWORD WINAPI cancelled_proc(LPVOID p)
{
    complete(p, WSA_E_CANCELLED, NULL);
    release(p);
    return 0;
}

VX_EXPORT INT WINAPI vx_GetAddrInfoExW(PCWSTR name, PCWSTR service, DWORD ns, LPGUID nsp, const ADDRINFOEXW *hints,
                                       PADDRINFOEXW *result, struct timeval *timeout, LPOVERLAPPED ov,
                                       lookup_done done, LPHANDLE handle)
{
    lookup *l;
    if (!ov) return GetAddrInfoExW(name, service, ns, nsp, hints, result, timeout, NULL, (void *)done, handle);
    VX_TRACE("GetAddrInfoExW (overlapped)");
    if (!result || (done && ov->hEvent)) return WSAEINVAL;
    if (!name && !service) return WSAHOST_NOT_FOUND;
    if (!(l = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*l)))) return WSA_NOT_ENOUGH_MEMORY;
    l->refs = 1;
    if (!copy_str(name, &l->name) || !copy_str(service, &l->service)) { release(l); return WSA_NOT_ENOUGH_MEMORY; }
    l->ns = ns;
    if (nsp) { l->nsp = *nsp; l->has_nsp = TRUE; }
    if (hints) {
        /* only these may be set in hints (the rest is for answers) */
        l->has_hints = TRUE;
        l->hints.ai_flags = hints->ai_flags;
        l->hints.ai_family = hints->ai_family;
        l->hints.ai_socktype = hints->ai_socktype;
        l->hints.ai_protocol = hints->ai_protocol;
        if (hints->ai_provider) { l->provider = *hints->ai_provider; l->hints.ai_provider = &l->provider; }
    }
    l->result = result;
    l->ov = ov;
    l->done = done;
    *result = NULL;
    ov->Internal = VX_PENDING;
    ov->InternalHigh = 0;
    if (ov->hEvent) ResetEvent(ov->hEvent);
    AcquireSRWLockExclusive(&g_lock);
    l->id = ++g_next_id;
    l->next = g_lookups;
    g_lookups = l;
    if (handle) *handle = (HANDLE)l->id;                /* (before it can be complete) */
    ReleaseSRWLockExclusive(&g_lock);
    if (!QueueUserWorkItem(lookup_proc, l, WT_EXECUTELONGFUNCTION)) {
        if (handle) *handle = NULL;
        if (take(l, 0)) release(l);
        release(l);
        return WSA_NOT_ENOUGH_MEMORY;
    }
    return WSA_IO_PENDING;
}

VX_EXPORT INT WINAPI vx_GetAddrInfoExCancel(LPHANDLE h)
{ VX_NATIVE(WS2, GetAddrInfoExCancel, INT, (LPHANDLE h), (h));
    lookup *l = h && *h ? take(NULL, (ULONG_PTR)*h) : NULL;
    if (!l) return WSA_INVALID_HANDLE;
    /* an event is set at once; a routine is called on another thread, as the
     * caller may hold a lock that its routine takes */
    if (!l->done || !QueueUserWorkItem(cancelled_proc, l, WT_EXECUTEDEFAULT)) cancelled_proc(l);
    return NO_ERROR;
}

VX_EXPORT INT WINAPI vx_GetAddrInfoExOverlappedResult(LPOVERLAPPED ov)
{ VX_NATIVE(WS2, GetAddrInfoExOverlappedResult, INT, (LPOVERLAPPED ov), (ov));
    ULONG_PTR e;
    if (!ov) return WSAEINVAL;
    e = *(volatile ULONG_PTR *)&ov->Internal;
    return e == VX_PENDING ? WSAEINPROGRESS : (INT)e;
}
#endif

/* GetHostNameW (Windows 8): the host name in UTF-16, the same name
 * gethostname gives (Microsoft: "returns zero" on success, else SOCKET_ERROR
 * with WSAEFAULT for no buffer or one too small - namelen counts WCHARs -,
 * WSANOTINITIALISED before WSAStartup, WSAENETDOWN). gethostname (Vista)
 * checks all of that; its answer is in the ANSI code page, which cannot hold
 * every name, so the Unicode DNS host name is given instead when it is the
 * same name. */
#if VX_OS < 602   /* Windows 8 and later have it: their .def forwards there */
VX_EXPORT INT WINAPI vx_GetHostNameW(PWSTR name, INT namelen)
{ VX_NATIVE(WS2, GetHostNameW, INT, (PWSTR name, INT namelen), (name, namelen));
    char a[257];
    WCHAR w[257], dns[257];
    DWORD dn = 257;
    int n;
    if (gethostname(a, sizeof(a)) == SOCKET_ERROR) return SOCKET_ERROR;   /* its own error: WSANOTINITIALISED... */
    a[256] = 0;
    if (!(n = MultiByteToWideChar(CP_ACP, 0, a, -1, w, 257))) { WSASetLastError(WSAEFAULT); return SOCKET_ERROR; }
    if (GetComputerNameExW(ComputerNameDnsHostname, dns, &dn) && dn && dn < 257) {
        char back[257];
        BOOL lossy = FALSE;
        if (WideCharToMultiByte(CP_ACP, 0, dns, -1, back, sizeof(back), NULL, &lossy) && !lstrcmpiA(back, a)) {
            vx_wcscpyn(w, dns, 257);                 /* the same name, without the code page's losses */
            n = (int)vx_wcslen(w) + 1;
        }
    }
    if (!name || namelen < n) { WSASetLastError(WSAEFAULT); return SOCKET_ERROR; }
    vx_memcpy(name, w, n * sizeof(WCHAR));
    return 0;
}
#endif

/* ---- WSASocket ------------------------------------------------------------------
 * WSA_FLAG_NO_HANDLE_INHERIT: "supported on Windows 7 with SP1 ... and later"
 * (Microsoft Learn, WSASocketW). Before that the call fails with WSAEINVAL, or
 * with WSAEPROTOTYPE for a stream socket with protocol 0 (tried on Vista SP2:
 * every TCP connection of Signal's failed with it), and the network libraries of Rust and Go programs always pass it: Discord's
 * updater on Vista, "tcp open error ... 10022". Refused with it, the socket is
 * made without it and marked afterwards; a program started by another thread
 * in between could inherit it, as with any older program. */
#if VX_OS < 602
#ifndef WSA_FLAG_NO_HANDLE_INHERIT
#define WSA_FLAG_NO_HANDLE_INHERIT 0x80
#endif

static BOOL flag_refused(SOCKET s, DWORD flags)
{
    int e;
    if (s != INVALID_SOCKET || !(flags & WSA_FLAG_NO_HANDLE_INHERIT)) return FALSE;
    e = WSAGetLastError();
    return e == WSAEINVAL || e == WSAEPROTOTYPE;
}

static SOCKET not_inherited(SOCKET s)
{
    if (s != INVALID_SOCKET) SetHandleInformation((HANDLE)s, HANDLE_FLAG_INHERIT, 0);
    return s;
}

VX_EXPORT SOCKET WINAPI vx_WSASocketW(int af, int type, int protocol, LPWSAPROTOCOL_INFOW info, GROUP g, DWORD flags)
{
    SOCKET s = WSASocketW(af, type, protocol, info, g, flags);
    if (!flag_refused(s, flags)) return s;
    VX_TRACE("WSASocketW: not inheritable, in two steps");
    return not_inherited(WSASocketW(af, type, protocol, info, g, flags & ~WSA_FLAG_NO_HANDLE_INHERIT));
}

VX_EXPORT SOCKET WINAPI vx_WSASocketA(int af, int type, int protocol, LPWSAPROTOCOL_INFOA info, GROUP g, DWORD flags)
{
    SOCKET s = WSASocketA(af, type, protocol, info, g, flags);
    if (!flag_refused(s, flags)) return s;
    return not_inherited(WSASocketA(af, type, protocol, info, g, flags & ~WSA_FLAG_NO_HANDLE_INHERIT));
}
#endif

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD r, LPVOID p)
{
    if (r == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        vx_pin((void *)DllMainCRTStartup);
    }
    return TRUE;
}
