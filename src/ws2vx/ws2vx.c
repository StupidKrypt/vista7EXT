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
#include <mswsock.h>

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
    HANDLE timer;
} lookup;
static lookup *g_lookups;
static ULONG_PTR g_next_id;
static SRWLOCK g_lock = SRWLOCK_INIT;

static void release(lookup *l)
{
    if (InterlockedDecrement(&l->refs)) return;
    if (l->timer) CloseHandle(l->timer);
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
    if (l->timer) {
        LARGE_INTEGER now = { { 0 } };
        SetWaitableTimer(l->timer, &now, 0, NULL, NULL, FALSE);
    }
    if (done) done((DWORD)err, 0, ov);
    else if (ev) SetEvent(ev);
}

/* "127.0.0.1", "::1": written out in numbers? */
static BOOL numbers(PCWSTR s)
{
    BOOL colon = FALSE, other = FALSE;
    if (!s || !*s) return FALSE;
    for (; *s; s++) {
        if (*s == ':') colon = TRUE;
        else if (!((*s >= '0' && *s <= '9') || *s == '.')) other = TRUE;
    }
    return colon || !other;
}

static DWORD WINAPI lookup_proc(LPVOID p)
{
    lookup *l = p;
    PADDRINFOEXW answer = NULL;
    INT err = WSAHOST_NOT_FOUND;
    /* An address in numbers needs no name service, whose first use in a program can take many
     * seconds (17 on a real Windows 7 PC, more than the caller's limit) */
    if (numbers(l->name)) {
        ADDRINFOEXW h = l->hints;
        h.ai_flags |= AI_NUMERICHOST;
        err = GetAddrInfoExW(l->name, l->service, l->ns, l->has_nsp ? &l->nsp : NULL, &h, &answer, NULL, NULL, NULL, NULL);
    }
    if (err) err = GetAddrInfoExW(l->name, l->service, l->ns, l->has_nsp ? &l->nsp : NULL, l->has_hints ? &l->hints : NULL,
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

static DWORD WINAPI timeout_proc(LPVOID p)
{
    lookup *l = p;
    if (WaitForSingleObject(l->timer, INFINITE) == WAIT_OBJECT_0) {
        if (take(l, 0)) {
            complete(l, WSAETIMEDOUT, NULL);
            release(l);
        }
    }
    release(l);
    return 0;
}

VX_EXPORT INT WINAPI vx_GetAddrInfoExW(PCWSTR name, PCWSTR service, DWORD ns, LPGUID nsp, const ADDRINFOEXW *hints,
                                       PADDRINFOEXW *result, struct timeval *timeout, LPOVERLAPPED ov,
                                       lookup_done done, LPHANDLE handle)
{
    lookup *l;
    ADDRINFOEXW clean_hints;
    if (!ov) {
        INT r = GetAddrInfoExW(name, service, ns, nsp, hints, result, NULL, NULL, (void *)done, handle);
        if (r == WSAEINVAL && hints && (hints->ai_flags & ~0x7FFu)) {
            clean_hints = *hints;
            clean_hints.ai_flags &= 0x7FF;
            r = GetAddrInfoExW(name, service, ns, nsp, &clean_hints, result, NULL, NULL, (void *)done, handle);
        }
        return r;
    }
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
        l->hints.ai_flags = hints->ai_flags & 0x7FF;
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
    if (ov->hEvent && !done) ResetEvent(ov->hEvent);
    if (timeout && (timeout->tv_sec > 0 || (timeout->tv_sec == 0 && timeout->tv_usec > 0))) {
        l->timer = CreateWaitableTimerW(NULL, TRUE, NULL);
        if (l->timer) {
            LARGE_INTEGER due;
            due.QuadPart = -((LONGLONG)timeout->tv_sec * 10000000LL + (LONGLONG)timeout->tv_usec * 10LL);
            SetWaitableTimer(l->timer, &due, 0, NULL, NULL, FALSE);
        }
    }
    AcquireSRWLockExclusive(&g_lock);
    l->id = ++g_next_id;
    l->next = g_lookups;
    g_lookups = l;
    if (handle) *handle = (HANDLE)l->id;                /* (before it can be complete) */
    ReleaseSRWLockExclusive(&g_lock);
    /* Increment refs for timeout_proc BEFORE queueing lookup_proc so a fast
     * lookup cannot finish and free 'l' before timeout_proc is queued. */
    if (l->timer) InterlockedIncrement(&l->refs);
    if (!QueueUserWorkItem(lookup_proc, l, WT_EXECUTELONGFUNCTION)) {
        if (handle) *handle = NULL;
        if (l->timer) release(l);
        if (take(l, 0)) release(l);
        release(l);
        return WSA_NOT_ENOUGH_MEMORY;
    }
    if (l->timer) {
        if (!QueueUserWorkItem(timeout_proc, l, WT_EXECUTELONGFUNCTION)) release(l);
    }
    return WSA_IO_PENDING;
}

VX_EXPORT INT WINAPI vx_GetAddrInfoExCancel(LPHANDLE h)
{
    VX_TRACE("GetAddrInfoExCancel");
    lookup *l = h && *h ? take(NULL, (ULONG_PTR)*h) : NULL;
    if (!l) return WSA_INVALID_HANDLE;
    /* an event is set at once; a routine is called on another thread, as the
     * caller may hold a lock that its routine takes */
    if (!l->done || !QueueUserWorkItem(cancelled_proc, l, WT_EXECUTEDEFAULT)) cancelled_proc(l);
    return NO_ERROR;
}

VX_EXPORT INT WINAPI vx_GetAddrInfoExOverlappedResult(LPOVERLAPPED ov)
{
    VX_TRACE("GetAddrInfoExOverlappedResult");
    ULONG_PTR e;
    if (!ov) return WSAEINVAL;
    e = *(volatile ULONG_PTR *)&ov->Internal;
    return e == VX_PENDING ? WSAEINPROGRESS : (INT)e;
}
#else
VX_EXPORT INT WINAPI vx_GetAddrInfoExW(PCWSTR name, PCWSTR service, DWORD ns, LPGUID nsp, const ADDRINFOEXW *hints,
                                       PADDRINFOEXW *result, struct timeval *timeout, LPOVERLAPPED ov,
                                       PVOID done, LPHANDLE handle)
{
    ADDRINFOEXW h;
    INT r = GetAddrInfoExW(name, service, ns, nsp, hints, result, timeout, ov, (LPLOOKUPSERVICE_COMPLETION_ROUTINE)done, handle);
    if (r == WSAEINVAL && hints && (hints->ai_flags & ~0x7FFu)) {
        h = *hints;
        h.ai_flags &= 0x7FF;
        r = GetAddrInfoExW(name, service, ns, nsp, &h, result, timeout, ov, (LPLOOKUPSERVICE_COMPLETION_ROUTINE)done, handle);
    }
    return r;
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
{
    VX_TRACE("GetHostNameW");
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
#endif

/* ---- AF_UNIX (SOCK_STREAM) emulation over loopback TCP ---------------------
 * The socket's file has the TCP port. Who may open the file may connect, as on Windows 10;
 * but a TCP port is open to every program and user of the PC. So the file is also the proof:
 * who connects writes a mark at the place of their own port into it first, and who accepts
 * takes only a connection whose port has a mark, and wipes it. (Nothing is sent about it: the
 * other side may be waiting to be spoken to. And a connection that was closed again before it
 * was accepted is still one.) The other way round, the file says which program listens: a port
 * that somebody else has by now is not connected to. */
#define VX_AF_UNIX 1
#define VX_UNIX_MAGIC 0x32555856u /* "VXU2" */

typedef struct {
    unsigned short af;
    char sun_path[108];
} vx_sockaddr_un;

typedef struct unix_sock {
    struct unix_sock *next;
    SOCKET s;
    BOOL bound;
    char path[108];
    WCHAR wpath[MAX_PATH];
} unix_sock;

typedef struct {
    DWORD magic;
    USHORT port;
    USHORT reserved;
    DWORD pid;                                /* the program that listens */
    BYTE more[12];
} vx_unix_file;                               /* and from UNIX_MARKS on one byte for each port */
#define UNIX_MARKS 64

static unix_sock *g_unix;
static SRWLOCK g_ulock = SRWLOCK_INIT;

static BOOL unix_to_wide(const char *path, WCHAR *out, DWORD cap)
{
    WCHAR w[108];                                         /* (sun_path has 108 characters at most) */
    DWORD k;
    if (!path || !path[0]) return FALSE;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, w, 108) <= 0 &&
        MultiByteToWideChar(CP_ACP, 0, path, -1, w, 108) <= 0) return FALSE;
    k = GetFullPathNameW(w, cap, out, NULL);              /* (the program may change its folder before the next connection) */
    return k && k < cap;
}

static BOOL unix_track(SOCKET s, const char *path, const WCHAR *wpath, BOOL bound)
{
    unix_sock *u = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*u));
    if (!u) return FALSE;
    u->s = s;
    u->bound = bound;
    if (path) vx_strcpyn(u->path, path, sizeof(u->path));
    if (wpath) vx_wcscpyn(u->wpath, wpath, MAX_PATH);
    AcquireSRWLockExclusive(&g_ulock);
    u->next = g_unix;
    g_unix = u;
    ReleaseSRWLockExclusive(&g_ulock);
    return TRUE;
}

static BOOL unix_lookup(SOCKET s, char *path_out, WCHAR *wpath_out, BOOL *bound_out)
{
    unix_sock *u;
    AcquireSRWLockShared(&g_ulock);
    for (u = g_unix; u && u->s != s; u = u->next) ;
    if (u) {
        if (path_out) vx_strcpyn(path_out, u->path, 108);
        if (wpath_out) vx_wcscpyn(wpath_out, u->wpath, MAX_PATH);
        if (bound_out) *bound_out = u->bound;
    }
    ReleaseSRWLockShared(&g_ulock);
    return u != NULL;
}

static BOOL unix_update(SOCKET s, const char *path, const WCHAR *wpath, BOOL bound)
{
    unix_sock *u;
    AcquireSRWLockExclusive(&g_ulock);
    for (u = g_unix; u && u->s != s; u = u->next) ;
    if (u) {
        if (path) vx_strcpyn(u->path, path, sizeof(u->path));
        if (wpath) vx_wcscpyn(u->wpath, wpath, MAX_PATH);
        u->bound = bound;
    }
    ReleaseSRWLockExclusive(&g_ulock);
    return u != NULL;
}

static void unix_forget(SOCKET s)
{
    unix_sock **pp, *u = NULL;
    AcquireSRWLockExclusive(&g_ulock);
    for (pp = &g_unix; *pp; pp = &(*pp)->next) {
        if ((*pp)->s == s) { u = *pp; *pp = u->next; break; }
    }
    ReleaseSRWLockExclusive(&g_ulock);
    if (u) {
        /* Per POSIX & Win10 AF_UNIX semantics, closesocket does NOT unlink the
         * socket path (callers unlink/DeleteFile explicitly and may duplicate handles). */
        HeapFree(GetProcessHeap(), 0, u);
    }
}

static HANDLE unix_open(const WCHAR *wpath)
{
    return CreateFileW(wpath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, NULL);
}

/* a port's mark: set or wiped, and whether it was there. port: as in an address */
static BOOL unix_mark(HANDLE f, USHORT port, BYTE now, BOOL *ok)
{
    OVERLAPPED at;
    BYTE was = 0;
    DWORD n = 0;
    vx_memset(&at, 0, sizeof(at));
    at.Offset = UNIX_MARKS + ntohs(port);
    if (!ReadFile(f, &was, 1, &n, &at) || n != 1) was = 0;             /* (behind the end: never set) */
    *ok = was == now || (WriteFile(f, &now, 1, &n, &at) && n == 1);
    return was != 0;
}

/* the other side of c, which came to the socket with this file, had the file open */
static BOOL unix_welcome(SOCKET c, const WCHAR *wpath)
{
    struct sockaddr_in in;
    int n = sizeof(in);
    BOOL yes, ok = FALSE;
    HANDLE f;
    if (getpeername(c, (struct sockaddr *)&in, &n) || in.sin_family != AF_INET) return FALSE;
    if ((f = unix_open(wpath)) == INVALID_HANDLE_VALUE) return FALSE;
    yes = unix_mark(f, in.sin_port, 0, &ok) && ok;
    CloseHandle(f);
    if (!yes) VX_TRACE("AF_UNIX: a connection from somebody without the file: refused");
    return yes;
}

/* does this program listen on the port? TRUE also if Windows does not say */
static BOOL unix_listens(USHORT port, DWORD pid)
{
    typedef struct { DWORD state, addr, port, raddr, rport, pid; } row;
    typedef DWORD (WINAPI *table_fn)(void *, DWORD *, BOOL, ULONG, int, ULONG);
    static table_fn get;
    struct { DWORD n; row r[1]; } *t = NULL;
    DWORD size = 0, i, e;
    BOOL seen = FALSE, same = FALSE;
    if (!get) {
        HMODULE m = LoadLibraryW(L"iphlpapi.dll");
        if (!m || !(get = (table_fn)(void *)GetProcAddress(m, "GetExtendedTcpTable"))) return TRUE;
    }
    while ((e = get(t, &size, FALSE, AF_INET, 3 /* TCP_TABLE_OWNER_PID_LISTENER */, 0)) == ERROR_INSUFFICIENT_BUFFER && size < 0x1000000) {
        if (t) HeapFree(GetProcessHeap(), 0, t);
        size += 4096;                                                 /* (it can grow in between) */
        if (!(t = HeapAlloc(GetProcessHeap(), 0, size))) return TRUE;
    }
    for (i = 0; !e && t && i < t->n; i++)
        if ((USHORT)t->r[i].port == port) { seen = TRUE; if (t->r[i].pid == pid) same = TRUE; }
    if (t) HeapFree(GetProcessHeap(), 0, t);
    return !seen || same;
}

static SOCKET raw_socket(int af, int type, int proto, LPWSAPROTOCOL_INFOW info, GROUP g, DWORD flags)
{
    SOCKET s = WSASocketW(af, type, proto, info, g, flags);
#if VX_OS < 602
    if (flag_refused(s, flags)) {
        VX_TRACE("WSASocketW: not inheritable, in two steps");
        s = not_inherited(WSASocketW(af, type, proto, info, g, flags & ~WSA_FLAG_NO_HANDLE_INHERIT));
    }
#endif
    return s;
}

VX_EXPORT SOCKET WINAPI vx_WSASocketW(int af, int type, int protocol, LPWSAPROTOCOL_INFOW info, GROUP g, DWORD flags)
{
    if (af == VX_AF_UNIX && !vx_shim_off(VX_SHIM_NO_AFUNIX) && (type == SOCK_STREAM || type == 0) && protocol == 0) {
        SOCKET s = raw_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, g, flags);
        if (s != INVALID_SOCKET && !unix_track(s, NULL, NULL, FALSE)) {
            closesocket(s);
            WSASetLastError(WSAENOBUFS);
            return INVALID_SOCKET;
        }
        return s;
    }
    return raw_socket(af, type, protocol, info, g, flags);
}

VX_EXPORT SOCKET WINAPI vx_WSASocketA(int af, int type, int protocol, LPWSAPROTOCOL_INFOA info, GROUP g, DWORD flags)
{
    if (af == VX_AF_UNIX && !vx_shim_off(VX_SHIM_NO_AFUNIX) && (type == SOCK_STREAM || type == 0) && protocol == 0) {
        SOCKET s = WSASocketA(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, g, flags);
#if VX_OS < 602
        if (flag_refused(s, flags)) s = not_inherited(WSASocketA(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, g, flags & ~WSA_FLAG_NO_HANDLE_INHERIT));
#endif
        if (s != INVALID_SOCKET && !unix_track(s, NULL, NULL, FALSE)) {
            closesocket(s);
            WSASetLastError(WSAENOBUFS);
            return INVALID_SOCKET;
        }
        return s;
    }
    {
        SOCKET s = WSASocketA(af, type, protocol, info, g, flags);
#if VX_OS < 602
        if (flag_refused(s, flags)) s = not_inherited(WSASocketA(af, type, protocol, info, g, flags & ~WSA_FLAG_NO_HANDLE_INHERIT));
#endif
        return s;
    }
}

VX_EXPORT SOCKET WINAPI vx_socket(int af, int type, int protocol)
{
    if (af == VX_AF_UNIX && !vx_shim_off(VX_SHIM_NO_AFUNIX) && (type == SOCK_STREAM || type == 0) && protocol == 0) {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s != INVALID_SOCKET && !unix_track(s, NULL, NULL, FALSE)) {
            closesocket(s);
            WSASetLastError(WSAENOBUFS);
            return INVALID_SOCKET;
        }
        return s;
    }
    return socket(af, type, protocol);
}

VX_EXPORT int WINAPI vx_WSAConnect(SOCKET s, const struct sockaddr *name, int namelen,
                                   LPWSABUF caller, LPWSABUF callee, LPQOS sqos, LPQOS gqos)
{
    if (name && namelen >= (int)sizeof(short) + 1 && name->sa_family == VX_AF_UNIX && unix_lookup(s, NULL, NULL, NULL)) {
        extern int WINAPI vx_connect(SOCKET, const struct sockaddr *, int);
        (void)caller; (void)callee; (void)sqos; (void)gqos;
        return vx_connect(s, name, namelen);
    }
    return WSAConnect(s, name, namelen, caller, callee, sqos, gqos);
}

VX_EXPORT int WINAPI vx_bind(SOCKET s, const struct sockaddr *name, int namelen)
{
    if (name && namelen >= (int)sizeof(short) + 2 && name->sa_family == VX_AF_UNIX && unix_lookup(s, NULL, NULL, NULL)) {
        const vx_sockaddr_un *un = (const vx_sockaddr_un *)name;
        char clean[108];
        WCHAR wpath[MAX_PATH];
        struct sockaddr_in sa;
        int slen = sizeof(sa);
        vx_unix_file uf;
        HANDLE hf;
        DWORD wr = 0;
        int plen = namelen - (int)sizeof(short);
        if (plen > 107) plen = 107;
        vx_memcpy(clean, un->sun_path, (SIZE_T)plen);
        clean[plen] = 0;
        if (!unix_to_wide(clean, wpath, MAX_PATH)) { WSASetLastError(WSAEINVAL); return SOCKET_ERROR; }
        /* Create the socket file BEFORE binding the underlying loopback socket so
         * an existing file (WSAEADDRINUSE) leaves the socket unbound for retry. */
        hf = CreateFileW(wpath, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hf == INVALID_HANDLE_VALUE) {
            DWORD e = GetLastError();
            WSASetLastError(e == ERROR_FILE_EXISTS || e == ERROR_ALREADY_EXISTS ? WSAEADDRINUSE : WSAEACCES);
            return SOCKET_ERROR;
        }
        vx_memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(0x7F000001u); /* 127.0.0.1 */
        sa.sin_port = 0;
        if (bind(s, (const struct sockaddr *)&sa, sizeof(sa)) == SOCKET_ERROR ||
            getsockname(s, (struct sockaddr *)&sa, &slen) == SOCKET_ERROR) {
            int err = WSAGetLastError();
            CloseHandle(hf);
            DeleteFileW(wpath);
            WSASetLastError(err);
            return SOCKET_ERROR;
        }
        vx_memset(&uf, 0, sizeof(uf));
        uf.magic = VX_UNIX_MAGIC;
        uf.port = sa.sin_port;
        uf.pid = GetCurrentProcessId();
        if (!WriteFile(hf, &uf, sizeof(uf), &wr, NULL) || wr != sizeof(uf)) {
            CloseHandle(hf);
            DeleteFileW(wpath);
            WSASetLastError(WSAENOBUFS);
            return SOCKET_ERROR;
        }
        CloseHandle(hf);
        unix_update(s, clean, wpath, TRUE);
        return 0;
    }
    return bind(s, name, namelen);
}

VX_EXPORT int WINAPI vx_connect(SOCKET s, const struct sockaddr *name, int namelen)
{
    if (name && namelen >= (int)sizeof(short) + 2 && name->sa_family == VX_AF_UNIX && unix_lookup(s, NULL, NULL, NULL)) {
        const vx_sockaddr_un *un = (const vx_sockaddr_un *)name;
        char clean[108];
        WCHAR wpath[MAX_PATH];
        vx_unix_file uf;
        HANDLE hf;
        DWORD rd = 0;
        struct sockaddr_in sa, me;
        int len = sizeof(me), r;
        BOOL ok = FALSE;
        int plen = namelen - (int)sizeof(short);
        if (plen > 107) plen = 107;
        vx_memcpy(clean, un->sun_path, (SIZE_T)plen);
        clean[plen] = 0;
        if (!unix_to_wide(clean, wpath, MAX_PATH)) { WSASetLastError(WSAEINVAL); return SOCKET_ERROR; }
        hf = unix_open(wpath);
        if (hf == INVALID_HANDLE_VALUE) { WSASetLastError(GetLastError() == ERROR_ACCESS_DENIED ? WSAEACCES : WSAECONNREFUSED); return SOCKET_ERROR; }
        if (!ReadFile(hf, &uf, sizeof(uf), &rd, NULL) || rd != sizeof(uf) || uf.magic != VX_UNIX_MAGIC || !unix_listens(uf.port, uf.pid)) {
            CloseHandle(hf);
            WSASetLastError(WSAECONNREFUSED);
            return SOCKET_ERROR;
        }
        /* its own port first (a socket that was connected to nobody before has one already) */
        vx_memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(0x7F000001u);
        bind(s, (const struct sockaddr *)&sa, sizeof(sa));
        if (getsockname(s, (struct sockaddr *)&me, &len) == SOCKET_ERROR || !me.sin_port) {
            int err = WSAGetLastError();
            CloseHandle(hf);
            WSASetLastError(err ? err : WSAEINVAL);
            return SOCKET_ERROR;
        }
        unix_mark(hf, me.sin_port, 1, &ok);
        if (!ok) { CloseHandle(hf); WSASetLastError(WSAEACCES); return SOCKET_ERROR; }
        unix_update(s, clean, NULL, FALSE);
        sa.sin_port = uf.port;
        r = connect(s, (const struct sockaddr *)&sa, sizeof(sa));
        if (r == SOCKET_ERROR) {
            int err = WSAGetLastError();
            if (err != WSAEWOULDBLOCK) unix_mark(hf, me.sin_port, 0, &ok);
            CloseHandle(hf);
            WSASetLastError(err);
            return SOCKET_ERROR;
        }
        CloseHandle(hf);
        return r;
    }
    return connect(s, name, namelen);
}

static void fill_sockaddr_un(const char *path, struct sockaddr *addr, int *addrlen)
{
    vx_sockaddr_un un;
    SIZE_T plen = path ? vx_strlen(path) + 1 : 2;
    int total;
    vx_memset(&un, 0, sizeof(un));
    un.af = VX_AF_UNIX;
    if (path) vx_strcpyn(un.sun_path, path, sizeof(un.sun_path));
    total = (int)sizeof(short) + (int)(plen < 108 ? plen : 108);
    if (addr && addrlen && *addrlen > 0) {
        int cp = *addrlen < total ? *addrlen : total;
        vx_memcpy(addr, &un, (SIZE_T)cp);
    }
    if (addrlen) *addrlen = total;
}

/* as getsockname and getpeername give it: all of it, or WSAEFAULT */
static int give_sockaddr_un(const char *path, struct sockaddr *addr, int *addrlen)
{
    int room = addrlen ? *addrlen : 0;
    if (!addr || !addrlen) { WSASetLastError(WSAEFAULT); return SOCKET_ERROR; }
    fill_sockaddr_un(path, addr, addrlen);
    if (*addrlen <= room) return 0;
    WSASetLastError(WSAEFAULT);
    return SOCKET_ERROR;
}

VX_EXPORT SOCKET WINAPI vx_accept(SOCKET s, struct sockaddr *addr, int *addrlen)
{
    char path[108];
    WCHAR file[MAX_PATH];
    if (unix_lookup(s, path, file, NULL)) {
        struct sockaddr_storage ss;
        int sslen;
        SOCKET c;
        do {                                      /* (whoever has not opened the file was never here) */
            sslen = sizeof(ss);
            c = accept(s, (struct sockaddr *)&ss, &sslen);
        } while (c != INVALID_SOCKET && !unix_welcome(c, file) && (closesocket(c), TRUE));
        if (c != INVALID_SOCKET) {
            unix_track(c, path, NULL, FALSE);
            fill_sockaddr_un(path, addr, addrlen);
        }
        return c;
    }
    return accept(s, addr, addrlen);
}

VX_EXPORT SOCKET WINAPI vx_WSAAccept(SOCKET s, struct sockaddr *addr, LPINT addrlen, LPCONDITIONPROC cond, DWORD_PTR cbdata)
{
    char path[108];
    WCHAR file[MAX_PATH];
    if (unix_lookup(s, path, file, NULL)) {
        struct sockaddr_storage ss;
        int sslen;
        SOCKET c;
        do {                                      /* (whoever has not opened the file was never here) */
            sslen = sizeof(ss);
            c = WSAAccept(s, (struct sockaddr *)&ss, &sslen, cond, cbdata);
        } while (c != INVALID_SOCKET && !unix_welcome(c, file) && (closesocket(c), TRUE));
        if (c != INVALID_SOCKET) {
            unix_track(c, path, NULL, FALSE);
            fill_sockaddr_un(path, addr, addrlen);
        }
        return c;
    }
    return WSAAccept(s, addr, addrlen, cond, cbdata);
}

VX_EXPORT int WINAPI vx_getsockname(SOCKET s, struct sockaddr *name, int *namelen)
{
    char path[108];
    if (unix_lookup(s, path, NULL, NULL)) {
        return give_sockaddr_un(path, name, namelen);
    }
    return getsockname(s, name, namelen);
}

VX_EXPORT int WINAPI vx_getpeername(SOCKET s, struct sockaddr *name, int *namelen)
{
    char path[108];
    if (unix_lookup(s, path, NULL, NULL)) {
        struct sockaddr_storage ss;
        int n = sizeof(ss);
        if (getpeername(s, (struct sockaddr *)&ss, &n)) return SOCKET_ERROR;        /* (not connected, or not yet) */
        return give_sockaddr_un(path, name, namelen);
    }
    return getpeername(s, name, namelen);
}

/* AcceptEx (Go's programs) takes the connection by itself; this call has to follow it */
VX_EXPORT int WINAPI vx_setsockopt(SOCKET s, int level, int what, const char *v, int len)
{
    WCHAR file[MAX_PATH];
    char path[108];
    SOCKET l;
    int r = setsockopt(s, level, what, v, len);
    if (r || level != SOL_SOCKET || what != SO_UPDATE_ACCEPT_CONTEXT || !v || len < (int)sizeof(l)) return r;
    vx_memcpy(&l, v, sizeof(l));
    if (!unix_lookup(l, path, file, NULL)) return r;
    if (!unix_welcome(s, file)) {
        shutdown(s, SD_BOTH);
        WSASetLastError(WSAECONNABORTED);
        return SOCKET_ERROR;
    }
    unix_update(s, path, NULL, FALSE);
    return 0;
}

VX_EXPORT int WINAPI vx_closesocket(SOCKET s)
{
    unix_forget(s);
    return closesocket(s);
}

/* ---- recv ----------------------------------------------------------------------
 * MSG_PUSH_IMMEDIATE, "a hint" to hand over what is there without waiting for more (Microsoft Learn,
 * WSARecv): Windows 7 takes it, Vista refuses the call with WSAEOPNOTSUPP (measured). Bun looks with
 * it whether a new connection stands, and gave up every one on Vista. Without it nothing is lost.
 * Bun has recv from wsock32.dll (VX_FEW_NUMBERS, companions.h). */
#if VX_OS < 601   /* Windows 7 and later: their .def forwards there */
#ifndef MSG_PUSH_IMMEDIATE
#define MSG_PUSH_IMMEDIATE 0x20
#endif
VX_EXPORT int WINAPI vx_recv(SOCKET s, char *buf, int len, int flags)
{
    return recv(s, buf, len, flags & ~MSG_PUSH_IMMEDIATE);
}

VX_EXPORT int WINAPI vx_WSARecv(SOCKET s, LPWSABUF bufs, DWORD n, LPDWORD got, LPDWORD flags, LPWSAOVERLAPPED ov,
                                LPWSAOVERLAPPED_COMPLETION_ROUTINE done)
{
    if (flags && (*flags & MSG_PUSH_IMMEDIATE)) *flags &= ~MSG_PUSH_IMMEDIATE;     /* (it is written to anyway) */
    return WSARecv(s, bufs, n, got, flags, ov, done);
}
#endif

/* ---- WSAIoctl (SIO_LOOPBACK_FAST_PATH) & WSAPoll fix ----------------------- */
#define VX_SIO_LOOPBACK_FAST_PATH 0x98000010u

VX_EXPORT int WINAPI vx_WSAIoctl(SOCKET s, DWORD code, LPVOID inbuf, DWORD inlen, LPVOID outbuf, DWORD outlen,
                                 LPDWORD ret, LPWSAOVERLAPPED ov, LPWSAOVERLAPPED_COMPLETION_ROUTINE done)
{
    int r = WSAIoctl(s, code, inbuf, inlen, outbuf, outlen, ret, ov, done);
    if (r == SOCKET_ERROR && code == VX_SIO_LOOPBACK_FAST_PATH) {
        int e = WSAGetLastError();
        if (e == WSAEOPNOTSUPP || e == WSAEINVAL) {
            if (ret) *ret = 0;
            WSASetLastError(0);
            return 0;
        }
    }
    return r;
}

/* Check whether an exceptfds-signaled socket is a failed non-blocking connect()
 * WITHOUT calling getsockopt(SO_ERROR), which would destructively clear SO_ERROR
 * to 0 before the caller (curl/Chromium/OpenSSL/Rust/Go/Python/Qt) inspects it!
 * SO_CONNECT_TIME (0x700C) returns 0xFFFFFFFF when not connected and never clears SO_ERROR. */
static BOOL is_unconnected_error(SOCKET s)
{
    DWORD ct = 0;
    int clen = sizeof(ct);
    if (getsockopt(s, SOL_SOCKET, 0x700C /* SO_CONNECT_TIME */, (char *)&ct, &clen) == 0)
        return ct == 0xFFFFFFFFu;
    return TRUE;
}

static void check_failed_connects(WSAPOLLFD *fds, ULONG nfds, fd_set *ex)
{
    ULONG base = 0;
    struct timeval tv0 = { 0, 0 };
    while (base < nfds) {
        ULONG i, count = 0;
        ex->fd_count = 0;
        for (i = base; i < nfds && count < FD_SETSIZE; i++) {
            if (fds[i].fd != INVALID_SOCKET && (fds[i].events & POLLOUT) && !(fds[i].revents & (POLLERR | POLLHUP | POLLNVAL))) {
                ex->fd_array[ex->fd_count++] = fds[i].fd;
                count++;
            }
        }
        if (ex->fd_count) {
            if (select(0, NULL, NULL, ex, &tv0) > 0) {
                ULONG k;
                for (k = base; k < i; k++) {
                    ULONG j;
                    if (!(fds[k].events & POLLOUT)) continue;
                    for (j = 0; j < ex->fd_count; j++) {
                        if (ex->fd_array[j] == fds[k].fd && is_unconnected_error(fds[k].fd)) {
                            fds[k].revents |= POLLERR | POLLHUP;
                            break;
                        }
                    }
                }
            }
        }
        base = i;
    }
}

static int count_revents(const WSAPOLLFD *fds, ULONG nfds)
{
    ULONG i;
    int n = 0;
    for (i = 0; i < nfds; i++) if (fds[i].revents) n++;
    return n;
}

VX_EXPORT int WINAPI vx_WSAPoll(WSAPOLLFD *fds, ULONG nfds, INT timeout)
{
    BOOL has_out = FALSE;
    ULONG i;
    fd_set *sets;
    if (!fds || !nfds) return WSAPoll(fds, nfds, timeout);
    for (i = 0; i < nfds; i++) {
        fds[i].revents = 0;
        if (fds[i].fd != INVALID_SOCKET && (fds[i].events & POLLOUT)) has_out = TRUE;
    }
    if (!has_out) return WSAPoll(fds, nfds, timeout);
    /* Wait via select() when <= FD_SETSIZE so failed non-blocking connect()
     * wakes immediately in exceptfds instead of hanging until timeout. */
    sets = HeapAlloc(GetProcessHeap(), 0, 3 * sizeof(fd_set));
    if (!sets) return WSAPoll(fds, nfds, timeout);
    if (nfds <= FD_SETSIZE) {
        fd_set *rfds = &sets[0], *wfds = &sets[1], *efds = &sets[2];
        struct timeval tv, *ptv = NULL;
        int sr;
        rfds->fd_count = 0; wfds->fd_count = 0; efds->fd_count = 0;
        for (i = 0; i < nfds; i++) {
            if (fds[i].fd == INVALID_SOCKET) continue; /* ignored per POSIX/WSAPoll */
            if (fds[i].events & POLLIN) rfds->fd_array[rfds->fd_count++] = fds[i].fd;
            if (fds[i].events & POLLOUT) wfds->fd_array[wfds->fd_count++] = fds[i].fd;
            if (fds[i].events & (POLLOUT | POLLRDBAND)) efds->fd_array[efds->fd_count++] = fds[i].fd;
        }
        if (!rfds->fd_count && !wfds->fd_count && !efds->fd_count) {
            HeapFree(GetProcessHeap(), 0, sets);
            return WSAPoll(fds, nfds, timeout);
        }
        if (timeout >= 0) {
            tv.tv_sec = timeout / 1000;
            tv.tv_usec = (timeout % 1000) * 1000;
            ptv = &tv;
        }
        sr = select(0, rfds->fd_count ? rfds : NULL, wfds->fd_count ? wfds : NULL, efds->fd_count ? efds : NULL, ptv);
        if (sr < 0) {
            HeapFree(GetProcessHeap(), 0, sets);
            return WSAPoll(fds, nfds, timeout);
        }
        if (sr == 0) {
            HeapFree(GetProcessHeap(), 0, sets);
            return 0;
        }
        if (WSAPoll(fds, nfds, 0) == SOCKET_ERROR) {
            HeapFree(GetProcessHeap(), 0, sets);
            return SOCKET_ERROR;
        }
        for (i = 0; i < nfds; i++) {
            ULONG j;
            if (fds[i].fd == INVALID_SOCKET || !(fds[i].events & POLLOUT)) continue;
            for (j = 0; j < efds->fd_count; j++) {
                if (efds->fd_array[j] == fds[i].fd) {
                    if (is_unconnected_error(fds[i].fd))
                        fds[i].revents |= POLLERR | POLLHUP;
                    break;
                }
            }
        }
        HeapFree(GetProcessHeap(), 0, sets);
        return count_revents(fds, nfds);
    }
    /* > FD_SETSIZE: slice wait so failed connect()s surface within 50 ms */
    {
        DWORD start = GetTickCount();
        for (;;) {
            int rem = timeout < 0 ? 50 : (timeout - (int)(GetTickCount() - start));
            int slice = (timeout < 0 || rem > 50) ? 50 : rem;
            int r;
            if (timeout >= 0 && rem <= 0) slice = 0;
            r = WSAPoll(fds, nfds, slice);
            if (r < 0) { HeapFree(GetProcessHeap(), 0, sets); return r; }
            check_failed_connects(fds, nfds, &sets[0]);
            r = count_revents(fds, nfds);
            if (r > 0 || (timeout >= 0 && (int)(GetTickCount() - start) >= timeout)) {
                HeapFree(GetProcessHeap(), 0, sets);
                return r;
            }
        }
    }
}

VX_EXPORT INT WINAPI vx_GetAddrInfoW(PCWSTR node, PCWSTR service, const ADDRINFOW *hints, PADDRINFOW *res)
{
    ADDRINFOW h;
    INT r = GetAddrInfoW(node, service, hints, res);
    if (r == WSAEINVAL && hints && (hints->ai_flags & ~0x7FFu)) {
        h = *hints;
        h.ai_flags &= 0x7FF;
        r = GetAddrInfoW(node, service, &h, res);
    }
    return r;
}
