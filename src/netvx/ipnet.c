/* ipnet.c - iphlpapi's newer functions (Windows 10), for Vista, 7 and 8.
 *
 * How good the connection is (GetNetworkConnectivityHint, ...ForInterface,
 * NotifyNetworkConnectivityHintChange; netioapi.h, nldef.h) is known to the
 * Network List Manager since Vista: "Internet", "local network", nothing. What
 * it costs is known since Windows 8; on Vista and 7 the answer is "unknown".
 * The manager is a COM object, so a thread of ours asks it, whatever the
 * calling thread uses COM for. A change is noticed by Windows' own
 * notification about addresses and by looking again, for a while after one
 * more often: the manager finds out about the Internet some seconds later.
 *
 * The rest: counters in 64 bits (these Windows count in 32, so they still go
 * round there), GetIfEntry2 with a level, and the network compartment, of which
 * these Windows have one. */
#define COBJMACROS
#include "../common/vx.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <objbase.h>
#include <netlistmgr.h>

DWORD WINAPI CancelMibChangeNotify2(HANDLE);              /* (not in the header used to build) */

/* nldef.h */
typedef struct { int level, cost; BOOLEAN approaching, over, roaming; } hint;
enum { L_UNKNOWN, L_NONE, L_LOCAL, L_INTERNET };
enum { C_UNKNOWN, C_UNRESTRICTED, C_FIXED, C_VARIABLE };
typedef VOID (WINAPI *hint_cb)(PVOID ctx, hint h);       /* the structure itself, by value */

static const GUID clsid_nlm = { 0xDCB00C01, 0x570F, 0x4A9B, { 0x8D, 0x69, 0x19, 0x9F, 0xDB, 0xA5, 0x72, 0x3B } };
static const GUID iid_nlm = { 0xDCB00000, 0x570F, 0x4A9B, { 0x8D, 0x69, 0x19, 0x9F, 0xDB, 0xA5, 0x72, 0x3B } };
static const GUID iid_cost = { 0xDCB00008, 0x570F, 0x4A9B, { 0x8D, 0x69, 0x19, 0x9F, 0xDB, 0xA5, 0x72, 0x3B } };        /* INetworkCostManager */
static const GUID iid_ccost = { 0xDCB0000A, 0x570F, 0x4A9B, { 0x8D, 0x69, 0x19, 0x9F, 0xDB, 0xA5, 0x72, 0x3B } };       /* INetworkConnectionCost */

static int level_of(NLM_CONNECTIVITY c)
{
    if (c & (NLM_CONNECTIVITY_IPV4_INTERNET | NLM_CONNECTIVITY_IPV6_INTERNET)) return L_INTERNET;
    return c == NLM_CONNECTIVITY_DISCONNECTED ? L_NONE : L_LOCAL;
}

static void cost_of(DWORD c, hint *h)                           /* NLM_CONNECTION_COST */
{
    h->cost = c & 4 ? C_VARIABLE : c & 2 ? C_FIXED : c & 1 ? C_UNRESTRICTED : C_UNKNOWN;
    h->over = (c & 0x10000) != 0;
    h->roaming = (c & 0x40000) != 0;
    h->approaching = (c & 0x80000) != 0;
}

/* (on a thread with COM) for everything, or for one adapter; FALSE: no answer */
static BOOL look(const GUID *adapter, hint *h)
{
    INetworkListManager *m;
    IEnumNetworkConnections *all;
    INetworkConnection *one;
    NLM_CONNECTIVITY c;
    IUnknown *u;
    DWORD cost;
    ULONG n;
    BOOL ok = FALSE;
    vx_memset(h, 0, sizeof(*h));
    if (FAILED(CoCreateInstance(&clsid_nlm, NULL, CLSCTX_ALL, &iid_nlm, (void **)&m))) return FALSE;
    if (!adapter) {
        if (SUCCEEDED(INetworkListManager_GetConnectivity(m, &c))) { h->level = level_of(c); ok = TRUE; }
        if (ok && SUCCEEDED(INetworkListManager_QueryInterface(m, &iid_cost, (void **)&u))) {
            if (SUCCEEDED(INetworkCostManager_GetCost((INetworkCostManager *)u, &cost, NULL))) cost_of(cost, h);
            IUnknown_Release(u);
        }
    } else if (SUCCEEDED(INetworkListManager_GetNetworkConnections(m, &all))) {
        h->level = L_NONE;                                      /* no connection over it: none */
        ok = TRUE;
        while (IEnumNetworkConnections_Next(all, 1, &one, &n) == S_OK && n) {
            GUID id;
            if (SUCCEEDED(INetworkConnection_GetAdapterId(one, &id)) && IsEqualGUID(&id, adapter) && SUCCEEDED(INetworkConnection_GetConnectivity(one, &c))) {
                h->level = level_of(c);
                if (SUCCEEDED(INetworkConnection_QueryInterface(one, &iid_ccost, (void **)&u))) {
                    if (SUCCEEDED(INetworkConnectionCost_GetCost((INetworkConnectionCost *)u, &cost))) cost_of(cost, h);
                    IUnknown_Release(u);
                }
            }
            INetworkConnection_Release(one);
        }
        IEnumNetworkConnections_Release(all);
    }
    INetworkListManager_Release(m);
    return ok;
}

/* ---- asking once ---- */
typedef struct { volatile LONG refs; HANDLE done; BOOL one, ok; GUID adapter; hint h; } question;
static void question_put(question *q) { if (!InterlockedDecrement(&q->refs)) { CloseHandle(q->done); HeapFree(GetProcessHeap(), 0, q); } }

static DWORD WINAPI question_proc(LPVOID p)
{
    question *q = p;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    q->ok = look(q->one ? &q->adapter : NULL, &q->h);
    if (SUCCEEDED(hr)) CoUninitialize();
    SetEvent(q->done);
    question_put(q);
    return 0;
}

static DWORD ask(const GUID *adapter, hint *h)
{
    question *q = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*q));
    DWORD e = 0;
    if (!q) return ERROR_NOT_ENOUGH_MEMORY;
    q->refs = 2;
    if (adapter) { q->one = TRUE; q->adapter = *adapter; }
    if (!(q->done = CreateEventW(NULL, TRUE, FALSE, NULL))) { HeapFree(GetProcessHeap(), 0, q); return ERROR_NOT_ENOUGH_MEMORY; }
    if (!QueueUserWorkItem(question_proc, q, WT_EXECUTELONGFUNCTION)) { e = GetLastError(); q->refs = 1; question_put(q); return e; }
    if (WaitForSingleObject(q->done, 10000)) e = ERROR_TIMEOUT;
    else if (q->ok) *h = q->h;                                  /* else "unknown" (the service of the manager does not run) */
    question_put(q);
    return e;
}

VX_EXPORT DWORD WINAPI vx_GetNetworkConnectivityHint(hint *h)
{
    VX_TRACE("GetNetworkConnectivityHint");
    if (!h) return ERROR_INVALID_PARAMETER;
    vx_memset(h, 0, sizeof(*h));
    return ask(NULL, h);
}

VX_EXPORT DWORD WINAPI vx_GetNetworkConnectivityHintForInterface(NET_IFINDEX index, hint *h)
{
    NET_LUID luid;
    GUID id;
    DWORD e;
    VX_TRACE("GetNetworkConnectivityHintForInterface");
    if (!h) return ERROR_INVALID_PARAMETER;
    vx_memset(h, 0, sizeof(*h));
    if ((e = ConvertInterfaceIndexToLuid(index, &luid)) || (e = ConvertInterfaceLuidToGuid(&luid, &id))) return e;
    return ask(&id, h);
}

/* ---- hearing of changes ---- */
typedef struct watch { struct watch *next; hint_cb cb; void *ctx; BOOL first; HANDLE stop, thread; DWORD tid; HMODULE self; } watch;
static watch *g_watches;
static SRWLOCK g_lock = SRWLOCK_INIT;

static DWORD WINAPI watch_proc(LPVOID p)
{
    watch *w = p;
    hint now, last;
    HANDLE ev[2], h;
    OVERLAPPED o;
    BOOL armed = FALSE, known;
    DWORD soon = GetTickCount(), quick = 0;                     /* until when to look more often */
    HMODULE self = w->self;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    ev[0] = w->stop;
    ev[1] = CreateEventW(NULL, FALSE, FALSE, NULL);
    known = look(NULL, &last);
    if (w->first) w->cb(w->ctx, last);
    for (;;) {
        DWORD r;
        if (!armed && ev[1]) {
            vx_memset(&o, 0, sizeof(o));
            o.hEvent = ev[1];
            armed = NotifyAddrChange(&h, &o) == ERROR_IO_PENDING;
        }
        r = WaitForMultipleObjects(ev[1] ? 2 : 1, ev, FALSE, quick ? 1000 : 15000);
        if (r == WAIT_OBJECT_0) break;
        if (r == WAIT_OBJECT_0 + 1) { armed = FALSE; quick = 1; soon = GetTickCount(); }
        else if (quick && GetTickCount() - soon > 30000) quick = 0;
        if (!look(NULL, &now)) continue;
        if (known && now.level == last.level && now.cost == last.cost && now.approaching == last.approaching && now.over == last.over && now.roaming == last.roaming) continue;
        last = now;
        known = TRUE;
        if (WaitForSingleObject(w->stop, 0) == WAIT_OBJECT_0) break;
        w->cb(w->ctx, now);
    }
    if (armed) { CancelIPChangeNotify(&o); WaitForSingleObject(ev[1], 1000); }
    if (ev[1]) CloseHandle(ev[1]);
    if (SUCCEEDED(hr)) CoUninitialize();
    CloseHandle(w->stop);
    CloseHandle(w->thread);
    HeapFree(GetProcessHeap(), 0, w);
    FreeLibraryAndExitThread(self, 0);
}

VX_EXPORT DWORD WINAPI vx_NotifyNetworkConnectivityHintChange(hint_cb cb, PVOID ctx, BOOLEAN first, PHANDLE out)
{
    watch *w;
    DWORD e;
    VX_TRACE("NotifyNetworkConnectivityHintChange");
    if (!cb || !out) return ERROR_INVALID_PARAMETER;
    *out = NULL;
    if (!(w = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*w)))) return ERROR_NOT_ENOUGH_MEMORY;
    w->cb = cb; w->ctx = ctx; w->first = first;
    w->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (w->stop && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)(void *)watch_proc, &w->self)) {
        if ((w->thread = CreateThread(NULL, 0, watch_proc, w, CREATE_SUSPENDED, &w->tid))) {
            AcquireSRWLockExclusive(&g_lock);
            w->next = g_watches;
            g_watches = w;
            ReleaseSRWLockExclusive(&g_lock);
            *out = w;
            ResumeThread(w->thread);
            return NO_ERROR;
        }
        e = GetLastError();
        FreeLibrary(w->self);
    } else e = GetLastError();
    if (w->stop) CloseHandle(w->stop);
    HeapFree(GetProcessHeap(), 0, w);
    return e;
}

/* ours or Windows' own (NotifyIpInterfaceChange and the like) */
VX_EXPORT DWORD WINAPI vx_CancelMibChangeNotify2(HANDLE h)
{
    watch **pp, *w = NULL;
    HANDLE t = NULL;
    if (h && g_watches) {
        AcquireSRWLockExclusive(&g_lock);
        for (pp = &g_watches; *pp && *pp != h; pp = &(*pp)->next) ;
        if ((w = *pp)) {
            *pp = w->next;
            if (w->tid != GetCurrentThreadId() && !DuplicateHandle(GetCurrentProcess(), w->thread, GetCurrentProcess(), &t, SYNCHRONIZE, FALSE, 0)) t = NULL;
            SetEvent(w->stop);
        }
        ReleaseSRWLockExclusive(&g_lock);
    }
    if (!w) return CancelMibChangeNotify2(h);
    if (t) { WaitForSingleObject(t, INFINITE); CloseHandle(t); }            /* no callback runs after this (Learn) */
    return NO_ERROR;
}

/* ---- the rest ---- */
VX_EXPORT DWORD WINAPI vx_GetDefaultCompartmentId(void)
{
    VX_TRACE("GetDefaultCompartmentId");
    return 1;                                                   /* NET_IF_COMPARTMENT_ID_PRIMARY */
}

/* MIB_IF_ENTRY_LEVEL: 0 normal, 2 without statistics (they are filled in all the same) */
VX_EXPORT DWORD WINAPI vx_GetIfEntry2Ex(int level, PMIB_IF_ROW2 row)
{
    VX_TRACE("GetIfEntry2Ex");
    return (level != 0 && level != 2) || !row ? ERROR_INVALID_PARAMETER : GetIfEntry2(row);
}

/* tcpmib.h, udpmib.h: MIB_TCPSTATS2, MIB_UDPSTATS2 */
typedef struct { DWORD first[9]; DWORD64 in, out; DWORD last[4]; } tcpstats2;
typedef struct { DWORD64 in; DWORD no_ports, errors; DWORD64 out; DWORD addrs; } udpstats2;

VX_EXPORT DWORD WINAPI vx_GetTcpStatisticsEx2(tcpstats2 *s, DWORD family)
{
    MIB_TCPSTATS t;
    DWORD e, i;
    VX_TRACE("GetTcpStatisticsEx2");
    if (!s) return ERROR_INVALID_PARAMETER;
    if ((e = GetTcpStatisticsEx(&t, family))) return e;
    for (i = 0; i < 9; i++) s->first[i] = ((const DWORD *)&t)[i];           /* up to dwCurrEstab: the same */
    s->in = t.dwInSegs;
    s->out = t.dwOutSegs;
    s->last[0] = t.dwRetransSegs; s->last[1] = t.dwInErrs; s->last[2] = t.dwOutRsts; s->last[3] = t.dwNumConns;
    return e;
}

VX_EXPORT DWORD WINAPI vx_GetUdpStatisticsEx2(udpstats2 *s, DWORD family)
{
    MIB_UDPSTATS u;
    DWORD e;
    VX_TRACE("GetUdpStatisticsEx2");
    if (!s) return ERROR_INVALID_PARAMETER;
    if ((e = GetUdpStatisticsEx(&u, family))) return e;
    s->in = u.dwInDatagrams; s->no_ports = u.dwNoPorts; s->errors = u.dwInErrors; s->out = u.dwOutDatagrams; s->addrs = u.dwNumAddrs;
    return e;
}
