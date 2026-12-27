/* mdns.c - services on the local network (Windows 10, windns.h): finding them
 * (DnsServiceBrowse, DnsServiceResolve), offering one (DnsServiceRegister) and
 * asking any question (DnsStartMulticastQuery), by multicast DNS (RFC 6762) and
 * DNS-based service discovery (RFC 6763). Windows before 10 has no service that
 * does this, so it is done here, in the program, with sockets: one thread, there
 * while something is asked for or offered, has a socket on every network.
 *
 * Microsoft Learn has the functions and structures. Results come on threads of
 * the pool, those of one request one after the other, so a program may wait in a
 * callback for the result of another request. What Learn leaves open:
 *  - DnsServiceResolve calls back once, when it knows the service (or with
 *    ERROR_TIMEOUT after 10 seconds), and is over then;
 *  - cancelling calls back once more with ERROR_CANCELLED (Learn says so for
 *    DnsServiceBrowseCancel); after DnsStopMulticastQuery nothing comes;
 *  - a name that is taken gets " (2)", as RFC 6763 (appendix D) proposes: the
 *    callback of DnsServiceRegister has the name in use.
 *
 * Not done: registering with a DNS server (unicastEnabled), which fails with
 * ERROR_NOT_SUPPORTED; mDNS over IPv6 (addresses of both kinds are given out,
 * but asked over IPv4); a farewell when the program ends without
 * DnsServiceDeRegister (so records are given out for two minutes only). Windows'
 * firewall must let the program hear port 5353 for others to find its service
 * (it asks the user, as for any program). Questions also go out from a second
 * port, once or twice: the answers to those come through the firewall. */
#include "mdnswire.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windns.h>

#define PENDING 9506                    /* DNS_REQUEST_PENDING */
#define MDNS_PORT 5353
#define NETS 16
#define ADDRS 4
#define PACKET 9000                     /* RFC 6762, 17: the most a message may have */
#define SEND_MOST 1440
#define OUR_TTL 120

enum { OP_BROWSE, OP_RESOLVE, OP_QUERY, OP_SERVICE };
enum { S_PROBE, S_ANNOUNCE, S_ON, S_LEAVE };
/* which of a service's records */
enum { R_PTR = 1, R_META = 2, R_SRV = 4, R_TXT = 8, R_A = 16, R_AAAA = 32, R_ALL = 63 };

typedef struct known { struct known *next; ULONG64 hash; DWORD at, ttl, len; int asked; BYTE data[1]; } known;        /* an answer reported already */
typedef struct event { struct event *next; DWORD status; void *data, *cb, *ctx; } event;   /* (cb, ctx: whom it is for) */

typedef struct op {
    struct op *next;
    LONG id;
    int kind;
    DWORD iface;
    BOOL v2;
    void *cb, *ctx;
    BYTE name[MW_NAME];                 /* asked for, or the service's own */
    WORD type;
    /* asking */
    DWORD next_at, wait_ms, asked, began;
    known *known;
    MDNS_QUERY_HANDLE *handle;
    /* resolving */
    BOOL has_srv, has_txt, has_a, has_aaaa;
    BYTE srv[6 + MW_NAME], *txt;
    DWORD txt_n, srv_at, found_on;
    IP4_ADDRESS a;
    IP6_ADDRESS aaaa;
    /* offering */
    int state, tries;
    DNS_SERVICE_INSTANCE *inst;
    WCHAR *asked_name;                  /* as the program called it */
    BYTE kind_name[MW_NAME], host[MW_NAME];
    BYTE due[NETS];                     /* records to give out on that network at answer_at */
    BOOL due_any;
    DWORD answer_at, said[NETS];
    /* results on their way to the program */
    volatile LONG refs;
    event *first, *last;
    BOOL telling, listed;
    DWORD teller;
} op;

typedef struct { DWORD index; BOOL loop; int n4, n6; IN_ADDR a4[ADDRS]; BYTE bits[ADDRS]; IN6_ADDR a6[ADDRS]; SOCKET s, q; } net;

static op *g_ops;
static net g_nets[NETS];
static int g_nnets;
static SRWLOCK g_lock = SRWLOCK_INIT;
static HANDLE g_wake;
static BOOL g_running, g_looked;
static DWORD g_looked_at, g_seed;
static volatile LONG g_ids;
static BYTE *g_in, *g_out;              /* PACKET each, for the thread */

static void *get(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
static void drop(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
static DWORD dice(DWORD n) { g_seed = g_seed * 1103515245 + 12345; return (g_seed >> 8) % n; }
static BOOL past(DWORD now, DWORD at) { return (LONG)(now - at) >= 0; }

/* ---- a service's description (one block, as documented) ---------------------------- */
static SIZE_T wbytes(PCWSTR s) { return s ? (vx_wcslen(s) + 1) * sizeof(WCHAR) : 0; }

static LPWSTR put_str(BYTE **to, PCWSTR s)
{
    SIZE_T n = wbytes(s);
    LPWSTR d = (LPWSTR)*to;
    if (!s) return NULL;
    CopyMemory(d, s, n);
    *to += n;
    return d;
}

static DNS_SERVICE_INSTANCE *construct(PCWSTR name, PCWSTR host, const IP4_ADDRESS *ip4, const IP6_ADDRESS *ip6, WORD port, WORD priority, WORD weight,
                                       DWORD count, const PCWSTR *keys, const PCWSTR *values)
{
    /* fixed parts first (8-byte aligned), then the strings */
    SIZE_T size = sizeof(DNS_SERVICE_INSTANCE) + sizeof(IP6_ADDRESS) + sizeof(IP4_ADDRESS) + 8;
    DNS_SERVICE_INSTANCE *s;
    BYTE *to;
    DWORD i;
    if (!name || (count && (!keys || !values)) || count > 0x10000) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    size += wbytes(name) + wbytes(host) + 2 * (SIZE_T)count * sizeof(PWSTR);
    for (i = 0; i < count; i++) size += wbytes(keys[i]) + wbytes(values[i]);
    if (!(s = get(size))) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    to = (BYTE *)(s + 1);
    if (count) {
        s->keys = (PWSTR *)to;
        s->values = s->keys + count;
        to = (BYTE *)(s->values + count);
    }
    if (ip6) { s->ip6Address = (IP6_ADDRESS *)(((ULONG_PTR)to + 7) & ~(ULONG_PTR)7); *s->ip6Address = *ip6; to = (BYTE *)(s->ip6Address + 1); }
    if (ip4) { s->ip4Address = (IP4_ADDRESS *)to; *s->ip4Address = *ip4; to = (BYTE *)(s->ip4Address + 1); }
    s->pszInstanceName = put_str(&to, name);
    s->pszHostName = put_str(&to, host);
    for (i = 0; i < count; i++) { s->keys[i] = put_str(&to, keys[i]); s->values[i] = put_str(&to, values[i]); }
    s->wPort = port; s->wPriority = priority; s->wWeight = weight;
    s->dwPropertyCount = count;
    return s;
}

static DNS_SERVICE_INSTANCE *copy_as(const DNS_SERVICE_INSTANCE *s, PCWSTR name, PCWSTR host)
{
    DNS_SERVICE_INSTANCE *d = construct(name, host, s->ip4Address, s->ip6Address, s->wPort, s->wPriority, s->wWeight, s->dwPropertyCount,
                                        (const PCWSTR *)s->keys, (const PCWSTR *)s->values);
    if (d) d->dwInterfaceIndex = s->dwInterfaceIndex;
    return d;
}

VX_EXPORT PDNS_SERVICE_INSTANCE WINAPI vx_DnsServiceConstructInstance(PCWSTR name, PCWSTR host, PIP4_ADDRESS ip4, PIP6_ADDRESS ip6, WORD port, WORD priority, WORD weight,
                                                                      DWORD count, PCWSTR *keys, PCWSTR *values)
{
    VX_TRACE("DnsServiceConstructInstance");
    return construct(name, host, ip4, ip6, port, priority, weight, count, keys, values);
}

VX_EXPORT PDNS_SERVICE_INSTANCE WINAPI vx_DnsServiceCopyInstance(PDNS_SERVICE_INSTANCE s)
{
    VX_TRACE("DnsServiceCopyInstance");
    if (!s) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    return copy_as(s, s->pszInstanceName, s->pszHostName);
}

VX_EXPORT void WINAPI vx_DnsServiceFreeInstance(PDNS_SERVICE_INSTANCE s)
{
    VX_TRACE("DnsServiceFreeInstance");
    drop(s);
}

/* ---- telling the program ------------------------------------------------------------- */
static void event_free(int kind, event *e)
{
    if (e->data && (kind == OP_BROWSE || kind == OP_QUERY)) DnsRecordListFree(e->data, DnsFreeRecordList);
    else drop(e->data);
    drop(e);
}

static void op_put(op *o)
{
    event *e;
    known *k;
    if (InterlockedDecrement(&o->refs)) return;
    while ((e = o->first)) { o->first = e->next; event_free(o->kind, e); }
    while ((k = o->known)) { o->known = k->next; drop(k); }
    drop(o->txt);
    drop(o->inst);
    drop(o->asked_name);
    drop(o);
}

static void call(op *o, const event *e)
{
    DWORD status = e->status;
    void *data = e->data;
    if (o->kind == OP_BROWSE && !o->v2) { ((PDNS_SERVICE_BROWSE_CALLBACK)e->cb)(status, e->ctx, data); return; }
    if (o->kind == OP_BROWSE || o->kind == OP_QUERY) {
        DNS_QUERY_RESULT r;
        vx_memset(&r, 0, sizeof(r));
        r.Version = 1;                                       /* DNS_QUERY_RESULTS_VERSION1 */
        r.QueryStatus = (DNS_STATUS)status;
        r.pQueryRecords = data;
        if (o->kind == OP_QUERY) ((PMDNS_QUERY_CALLBACK)e->cb)(e->ctx, o->handle, &r);
        else ((void (WINAPI *)(void *, PDNS_QUERY_RESULT))e->cb)(e->ctx, &r);
        return;
    }
    if (e->cb) ((PDNS_SERVICE_RESOLVE_COMPLETE)e->cb)(status, e->ctx, data);
    else drop(data);
}

static DWORD WINAPI tell_proc(LPVOID p)
{
    op *o = p;
    event *e;
    for (;;) {
        AcquireSRWLockExclusive(&g_lock);
        if ((e = o->first)) { o->first = e->next; if (!o->first) o->last = NULL; }
        else o->telling = FALSE;
        o->teller = e ? GetCurrentThreadId() : 0;
        ReleaseSRWLockExclusive(&g_lock);
        if (!e) break;
        call(o, e);
        drop(e);
    }
    op_put(o);
    return 0;
}

/* (all below: under the lock) */
static void tell(op *o, DWORD status, void *data)
{
    event *e = get(sizeof(*e));
    if (!e) { if (data) { if (o->kind == OP_BROWSE || o->kind == OP_QUERY) DnsRecordListFree(data, DnsFreeRecordList); else drop(data); } return; }
    e->status = status;
    e->data = data;
    e->cb = o->cb;
    e->ctx = o->ctx;
    if (o->last) o->last->next = e; else o->first = e;
    o->last = e;
    if (o->telling) return;
    o->telling = TRUE;
    InterlockedIncrement(&o->refs);
    if (!QueueUserWorkItem(tell_proc, o, WT_EXECUTELONGFUNCTION)) { o->telling = FALSE; InterlockedDecrement(&o->refs); }
}

static void unlist(op *o)
{
    op **pp;
    for (pp = &g_ops; *pp && *pp != o; pp = &(*pp)->next) ;
    if (!*pp) return;
    *pp = o->next;
    o->listed = FALSE;
    op_put(o);
}

/* the last word: what was not told yet no longer matters */
static void finish(op *o, DWORD status, void *data, BOOL forget)
{
    event *e;
    if (forget) { while ((e = o->first)) { o->first = e->next; event_free(o->kind, e); } o->last = NULL; }
    tell(o, status, data);
    unlist(o);
}

static op *op_by(LONG id, int kind)
{
    op *o;
    for (o = g_ops; o && !(o->id == id && o->kind == kind); o = o->next) ;
    return o;
}

/* ---- the networks ---------------------------------------------------------------------- */
typedef ULONG (WINAPI *gaa_t)(ULONG, ULONG, PVOID, PIP_ADAPTER_ADDRESSES, PULONG);

static BOOL wanted(const net *n)
{
    const op *o;
    int i;
    BOOL other = FALSE;
    for (i = 0; i < g_nnets; i++) if (!g_nets[i].loop) other = TRUE;
    for (o = g_ops; o; o = o->next) if (o->iface ? o->iface == n->index : !n->loop || !other) return TRUE;
    return FALSE;
}

/* does this request use this network? (without a network: this PC alone) */
static BOOL uses(const op *o, const net *n)
{
    int i;
    if (n->s == INVALID_SOCKET && n->q == INVALID_SOCKET) return FALSE;
    if (o->iface) return o->iface == n->index;
    if (!n->loop) return TRUE;
    for (i = 0; i < g_nnets; i++) if (!g_nets[i].loop) return FALSE;
    return TRUE;
}

static void net_close(net *n)
{
    if (n->s != INVALID_SOCKET) closesocket(n->s);
    if (n->q != INVALID_SOCKET) closesocket(n->q);
    n->s = n->q = INVALID_SOCKET;
}

static SOCKET udp(const net *n, WORD port)
{
    struct sockaddr_in a;
    struct ip_mreq m;
    BOOL yes = TRUE;
    DWORD ttl = 255;
    SOCKET s = WSASocketW(AF_INET, SOCK_DGRAM, IPPROTO_UDP, NULL, 0, WSA_FLAG_OVERLAPPED);
    if (s == INVALID_SOCKET) return s;
    vx_memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    if (!port) a.sin_addr = n->a4[0];
    if (port) setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));        /* other programs on this PC listen there too */
    if (bind(s, (struct sockaddr *)&a, sizeof(a))) goto no;
    if (port) {
        m.imr_multiaddr.s_addr = htonl(0xE00000FB);           /* 224.0.0.251 */
        m.imr_interface = n->a4[0];
        if (setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char *)&m, sizeof(m))) goto no;
    }
    if (setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&n->a4[0], sizeof(IN_ADDR))) goto no;
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, (const char *)&ttl, sizeof(ttl));
    setsockopt(s, IPPROTO_IP, IP_TTL, (const char *)&ttl, sizeof(ttl));
    if (WSAEventSelect(s, g_wake, FD_READ)) goto no;
    return s;
no:
    closesocket(s);
    return INVALID_SOCKET;
}

/* looks which networks there are; TRUE when something has changed */
static BOOL look(void)
{
    static gaa_t gaa;
    IP_ADAPTER_ADDRESSES *all = NULL, *a;
    IP_ADAPTER_UNICAST_ADDRESS *u;
    ULONG n = 16384;
    net *now;
    int i, k, count = 0, try;
    BOOL changed = FALSE;
    if (!gaa) {
        WCHAR p[MAX_PATH];
        UINT len = GetSystemDirectoryW(p, MAX_PATH - 16);
        HMODULE h;
        if (!len || len >= MAX_PATH - 16) return FALSE;
        vx_wcscpyn(p + len, L"\\iphlpapi.dll", 16);
        if (!(h = LoadLibraryW(p)) || !(gaa = (gaa_t)(void *)GetProcAddress(h, "GetAdaptersAddresses"))) return FALSE;
    }
    if (!(now = get(NETS * sizeof(net)))) return FALSE;
    for (try = 0; try < 3; try++) {
        ULONG e;
        if (!(all = get(n))) break;
        e = gaa(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_FRIENDLY_NAME, NULL, all, &n);
        if (!e) break;
        drop(all);
        all = NULL;
        if (e != ERROR_BUFFER_OVERFLOW) break;
    }
    if (!all) { drop(now); return FALSE; }
    for (a = all; a && count < NETS; a = a->Next) {
        net *t = &now[count];
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_TUNNEL || !a->IfIndex) continue;
        if ((a->Flags & IP_ADAPTER_NO_MULTICAST) && a->IfType != IF_TYPE_SOFTWARE_LOOPBACK) continue;
        t->index = a->IfIndex;
        t->loop = a->IfType == IF_TYPE_SOFTWARE_LOOPBACK;
        for (u = a->FirstUnicastAddress; u; u = u->Next) {
            const SOCKADDR *sa = u->Address.lpSockaddr;
            if (!sa) continue;
            if (sa->sa_family == AF_INET && t->n4 < ADDRS) { t->bits[t->n4] = u->OnLinkPrefixLength <= 32 ? u->OnLinkPrefixLength : 32; t->a4[t->n4++] = ((const struct sockaddr_in *)sa)->sin_addr; }
            if (sa->sa_family == AF_INET6 && t->n6 < ADDRS) t->a6[t->n6++] = ((const struct sockaddr_in6 *)sa)->sin6_addr;
        }
        t->s = t->q = INVALID_SOCKET;
        if (t->n4) count++; else vx_memset(t, 0, sizeof(*t));
    }
    drop(all);
    for (i = 0; i < count; i++) {                             /* what stays keeps its sockets */
        for (k = 0; k < g_nnets; k++)
            if (g_nets[k].index == now[i].index && g_nets[k].n4 == now[i].n4 && g_nets[k].n6 == now[i].n6 &&
                RtlEqualMemory(g_nets[k].a4, now[i].a4, sizeof(now[i].a4)) && RtlEqualMemory(g_nets[k].a6, now[i].a6, sizeof(now[i].a6))) break;
        if (k == g_nnets) { changed = TRUE; continue; }
        now[i].s = g_nets[k].s;
        now[i].q = g_nets[k].q;
        g_nets[k].s = g_nets[k].q = INVALID_SOCKET;
        if (k != i) changed = TRUE;
    }
    if (count != g_nnets) changed = TRUE;
    for (k = 0; k < g_nnets; k++) net_close(&g_nets[k]);
    vx_memcpy(g_nets, now, NETS * sizeof(net));
    g_nnets = count;
    drop(now);
    return changed;
}

/* sockets where they are needed; TRUE when there are new ones */
static BOOL open_nets(void)
{
    BOOL more = FALSE;
    int i;
    for (i = 0; i < g_nnets; i++) {
        net *n = &g_nets[i];
        if (!wanted(n)) { net_close(n); continue; }
        if (n->s == INVALID_SOCKET && (n->s = udp(n, MDNS_PORT)) != INVALID_SOCKET) more = TRUE;
        if (n->q == INVALID_SOCKET && (n->q = udp(n, 0)) != INVALID_SOCKET) more = TRUE;
    }
    return more;
}

/* from this network itself? (RFC 6762, 11: all others are to be ignored) */
static BOOL near_by(const net *n, IN_ADDR from)
{
    int i;
    for (i = 0; i < n->n4; i++) {
        DWORD mask = n->bits[i] ? 0xFFFFFFFFu << (32 - n->bits[i]) : 0;
        if (!((ntohl(from.s_addr) ^ ntohl(n->a4[i].s_addr)) & mask)) return TRUE;
    }
    return FALSE;
}

static void shout(const net *n, BOOL second, const mw_msg *m)
{
    struct sockaddr_in to;
    SOCKET s = second ? n->q : n->s;
    if (s == INVALID_SOCKET) return;
    vx_memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_port = htons(MDNS_PORT);
    to.sin_addr.s_addr = htonl(0xE00000FB);
    sendto(s, (const char *)m->b, (int)m->n, 0, (struct sockaddr *)&to, sizeof(to));
}

/* ---- asking ----------------------------------------------------------------------------- */
static void ask(op *o, DWORD now)
{
    mw_msg m;
    int i;
    known *k;
    WORD qu = o->asked ? 1 : 0x8001;                          /* 5.4: the first answer may come to us alone */
    BYTE host[MW_NAME];
    m.b = g_out;
    m.room = SEND_MOST;
    if (o->kind == OP_RESOLVE && o->has_srv) vx_memcpy(host, o->srv + 6, mw_len(o->srv + 6));
    for (i = 0; i < g_nnets; i++) {
        int second;
        if (!uses(o, &g_nets[i])) continue;
        for (second = 0; second < (o->asked < 2 ? 2 : 1); second++) {
            WORD cls = second ? 1 : qu;
            mw_new(&m, second ? (WORD)(1 + dice(0xFFFE)) : 0, 0);
            if (o->kind == OP_RESOLVE) {
                if (!o->has_srv) mw_ask(&m, o->name, T_SRV, cls);
                if (!o->has_txt) mw_ask(&m, o->name, T_TXT, cls);
                if (o->has_srv && !o->has_a) mw_ask(&m, host, T_A, cls);
                if (o->has_srv && !o->has_aaaa) mw_ask(&m, host, T_AAAA, cls);
            } else {
                mw_ask(&m, o->name, o->type, cls);
                for (k = o->known; k; k = k->next) {          /* 7.1: what we know need not be said again */
                    DWORD age = (now - k->at) / 1000;
                    if (o->type == T_PTR && k->len && age < k->ttl / 2 && !mw_add(&m, 1, o->name, T_PTR, 1, k->ttl - age, k->data, k->len)) break;
                }
            }
            shout(&g_nets[i], second, &m);
        }
    }
    o->asked++;
    o->wait_ms = o->asked == 1 ? 1000 : min(o->wait_ms * 2, 3600000);        /* 5.2 */
    if (o->kind == OP_RESOLVE) o->wait_ms = 1000;
    o->next_at = now + o->wait_ms;
}

static ULONG64 hash_of(WORD type, const BYTE *d, DWORD n)
{
    ULONG64 h = 14695981039346656037ull ^ type;
    DWORD i;
    for (i = 0; i < n; i++) h = (h ^ (type == T_PTR || (type == T_SRV && i > 5) ? mw_low(d[i]) : d[i])) * 1099511628211ull;
    return h;
}

/* is this answer something the program has not heard yet (or a farewell to what it has)? */
static BOOL news(op *o, const mw_rr *r, const BYTE *d, DWORD n, DWORD now, BOOL second)
{
    ULONG64 h = hash_of(r->type, d, n);
    enum { MOST = 1024 };
    known *k, **pp;
    int count = 0;
    DWORD ttl = min(r->ttl, 86400);
    if (second && ttl && ttl < OUR_TTL) ttl = OUR_TTL;        /* (6.7: these answers are made short-lived) */
    /* (what has run out goes on the way; and no more than MOST: anyone in the network can send answers) */
    for (pp = &o->known; (k = *pp); ) {
        if (past(now, k->at + k->ttl * 1000) || (++count >= MOST && k->hash != h)) { *pp = k->next; drop(k); continue; }
        if (k->hash == h) break;
        pp = &k->next;
    }
    if (!ttl) {
        if (!k) return FALSE;
        *pp = k->next;
        drop(k);
        return TRUE;
    }
    if (k) { k->at = now; k->ttl = ttl; k->asked = 0; return FALSE; }
    if ((k = get(sizeof(*k) + n))) {
        k->hash = h; k->at = now; k->ttl = ttl; k->asked = 0;
        if (r->type == T_PTR) { k->len = n; vx_memcpy(k->data, d, n); }
        k->next = o->known;
        o->known = k;
    }
    return TRUE;
}

/* when to ask again because something known is about to end (5.2: at 80% of its time) */
static DWORD ask_at(const op *o, DWORD now)
{
    DWORD at = o->next_at;
    const known *k;
    for (k = o->known; k; k = k->next) {
        if (k->asked < 2 && !past(k->at + k->ttl * (k->asked ? 950 : 800), at)) at = k->at + k->ttl * (k->asked ? 950 : 800);
    }                                                         /* (once more shortly before; then it is over) */
    return at;
}
static void asked(op *o, DWORD now)
{
    known *k;
    for (k = o->known; k; k = k->next) if (past(now, k->at + k->ttl * 800)) k->asked = past(now, k->at + k->ttl * 950) ? 2 : 1;
}

/* the answers as Windows' records: written anew without what old Windows does not know
 * (compressed names in new types, the mDNS bit in the class), then read by dnsapi, which
 * makes a list the program can free */
static PDNS_RECORD records(const op *o, const BYTE *msg, DWORD size)
{
    mw_walk w;
    mw_rr *r = get(sizeof(*r));
    BYTE *d = get(PACKET);
    mw_msg m;
    PDNS_RECORD list = NULL;
    m.room = 0xF000;
    m.b = get(m.room);
    if (!r || !d || !m.b || !mw_begin(&w, msg, size)) goto done;
    mw_new(&m, 0, 0x8400);
    mw_ask(&m, o->name, o->type, 1);
    while (mw_next(&w, r)) {
        int n;
        if (!r->section || r->section == 2 || (r->cls & 0x7FFF) != 1) continue;
        if (r->type != o->type && r->type != T_PTR && r->type != T_SRV && r->type != T_TXT && r->type != T_A && r->type != T_AAAA) continue;
        if ((n = mw_data(&w, r, d, PACKET)) < 0) continue;
        if (!mw_add(&m, r->section, r->name, r->type, 1, r->ttl, d, (DWORD)n)) break;
    }
    {
        DNS_MESSAGE_BUFFER *b = (DNS_MESSAGE_BUFFER *)m.b;
        DNS_BYTE_FLIP_HEADER_COUNTS(&b->MessageHead);
        if (DnsExtractRecordsFromMessage_W(b, (WORD)m.n, (PDNS_RECORDW *)&list)) list = NULL;
    }
done:
    drop(m.b);
    drop(d);
    drop(r);
    return list;
}

/* ---- resolving ---------------------------------------------------------------------------- */
static DNS_SERVICE_INSTANCE *described(op *o)
{
    WCHAR *name = get(MW_NAME * sizeof(WCHAR)), *host = get(MW_NAME * sizeof(WCHAR)), *text = NULL;
    PCWSTR *keys = NULL;
    DNS_SERVICE_INSTANCE *s = NULL;
    DWORD at, count = 0, used = 0;
    if (!name || !host) goto done;
    mw_show(o->name, name);
    mw_show(o->srv + 6, host);
    text = get((o->txt_n * 2 + 2) * sizeof(WCHAR));           /* (a string of n bytes: n characters, two ends) */
    keys = get((o->txt_n + 1) * 2 * sizeof(PCWSTR));
    if (!text || !keys) goto done;
    for (at = 0; at < o->txt_n && at + 1 + o->txt[at] <= o->txt_n; at += 1u + o->txt[at]) {
        const char *t = (const char *)o->txt + at + 1;
        DWORD n = o->txt[at], eq;
        for (eq = 0; eq < n && t[eq] != '='; eq++) ;
        if (!eq) continue;                                    /* RFC 6763, 6.4: no key, no meaning */
        keys[count] = text + used;
        used += (DWORD)MultiByteToWideChar(CP_UTF8, 0, t, (int)eq, text + used, (int)eq) + 1;
        if (eq < n) {
            keys[o->txt_n + 1 + count] = text + used;
            if (eq + 1 < n) used += (DWORD)MultiByteToWideChar(CP_UTF8, 0, t + eq + 1, (int)(n - eq - 1), text + used, (int)(n - eq - 1));
            used++;
        }
        count++;
    }
    s = construct(name, host, o->has_a ? &o->a : NULL, o->has_aaaa ? &o->aaaa : NULL, mw_16(o->srv + 4), mw_16(o->srv), mw_16(o->srv + 2), count, keys, keys + o->txt_n + 1);
    if (s) s->dwInterfaceIndex = o->found_on;
done:
    drop(name); drop(host); drop(text); drop((void *)keys);
    return s;
}

static void resolved(op *o, DWORD now)
{
    DWORD since = now - o->srv_at;
    if (o->has_srv && ((o->has_txt && o->has_a && o->has_aaaa) || (o->has_txt && (o->has_a || o->has_aaaa) && since >= 250) || since >= 3000)) {
        DNS_SERVICE_INSTANCE *s = described(o);
        finish(o, s ? 0 : ERROR_NOT_ENOUGH_MEMORY, s, FALSE);
    } else if (now - o->began >= 10000) finish(o, ERROR_TIMEOUT, NULL, FALSE);
}

static void learn(op *o, const net *n, const mw_rr *r, const BYTE *d, DWORD len, DWORD now)
{
    if (!r->ttl) return;
    if (r->type == T_SRV && !o->has_srv && mw_same(r->name, o->name)) {
        vx_memcpy(o->srv, d, len);
        o->has_srv = TRUE;
        o->srv_at = now;
        o->found_on = n->index;
        o->next_at = now + 20;                                /* the addresses, if they did not come along */
        o->asked = 0;
    } else if (r->type == T_TXT && !o->has_txt && mw_same(r->name, o->name)) {
        if ((o->txt = get(len + 1))) { vx_memcpy(o->txt, d, len); o->txt_n = len; o->has_txt = TRUE; }
    } else if (o->has_srv && o->found_on == n->index && mw_same(r->name, o->srv + 6)) {
        if (r->type == T_A && len == 4 && !o->has_a) { vx_memcpy(&o->a, d, 4); o->has_a = TRUE; }
        if (r->type == T_AAAA && len == 16 && !o->has_aaaa) { vx_memcpy(&o->aaaa, d, 16); o->has_aaaa = TRUE; }
    }
}

/* ---- offering ------------------------------------------------------------------------------- */
static const BYTE meta[] = "\x09_services\x07_dns-sd\x04_udp\x05local";

/* the service's records as SRV and TXT data */
static DWORD srv_of(const op *o, BYTE *d)
{
    mw_put16(d, o->inst->wPriority);
    mw_put16(d + 2, o->inst->wWeight);
    mw_put16(d + 4, o->inst->wPort);
    vx_memcpy(d + 6, o->host, mw_len(o->host));
    return 6 + mw_len(o->host);
}

static void add_records(op *o, mw_msg *m, const net *n, BYTE which, BOOL legacy, DWORD ttl)
{
    BYTE d[6 + MW_NAME];
    WORD own = legacy ? 1 : 0x8001;                           /* 10.2: nobody else has these */
    int i;
    if (ttl > 10 && legacy) ttl = 10;
    if (which & R_PTR) mw_add(m, 1, o->kind_name, T_PTR, 1, ttl, o->name, mw_len(o->name));
    if (which & R_META) mw_add(m, 1, meta, T_PTR, 1, ttl, o->kind_name, mw_len(o->kind_name));
    if (which & R_SRV) { DWORD k = srv_of(o, d); mw_add(m, 1, o->name, T_SRV, own, ttl, d, k); }
    if (which & R_TXT) mw_add(m, 1, o->name, T_TXT, own, ttl, o->txt, o->txt_n);
    if (which & R_A) {
        if (o->inst->ip4Address) mw_add(m, 1, o->host, T_A, own, ttl, (const BYTE *)o->inst->ip4Address, 4);
        else for (i = 0; i < n->n4; i++) mw_add(m, 1, o->host, T_A, own, ttl, (const BYTE *)&n->a4[i], 4);
    }
    if (which & R_AAAA) {
        if (o->inst->ip6Address) mw_add(m, 1, o->host, T_AAAA, own, ttl, (const BYTE *)o->inst->ip6Address, 16);
        else if (!o->inst->ip4Address) for (i = 0; i < n->n6; i++) mw_add(m, 1, o->host, T_AAAA, own, ttl, (const BYTE *)&n->a6[i], 16);
    }
}

static void announce(op *o, int i, BYTE which, DWORD ttl)
{
    mw_msg m;
    m.b = g_out;
    m.room = PACKET;
    mw_new(&m, 0, 0x8400);
    add_records(o, &m, &g_nets[i], which, FALSE, ttl);
    if (mw_16(m.b + 6)) shout(&g_nets[i], FALSE, &m);
}

/* "Name" -> "Name (2)" -> "Name (3)" */
static BOOL rename_it(op *o)
{
    WCHAR *name = get((MW_NAME + 8) * sizeof(WCHAR));
    char num[16];
    DWORD n = o->name[0], k, no = 2, rest = mw_len(o->name) - n - 1;
    BYTE tail[MW_NAME];
    DNS_SERVICE_INSTANCE *s = NULL;
    vx_memcpy(tail, o->name + 1 + n, rest);
    if (n > 4 && o->name[n] == ')') {
        for (k = n - 1; k > 2 && o->name[k] >= '0' && o->name[k] <= '9'; k--) ;
        if (k < n - 1 && k > 1 && n - k < 7 && o->name[k] == '(' && o->name[k - 1] == ' ') {
            DWORD i;
            for (no = 0, i = k + 1; i < n; i++) no = no * 10 + o->name[i] - '0';
            no++;
            n = k - 2;
        }
    }
    wsprintfA(num, " (%u)", no);
    k = (DWORD)vx_strlen(num);
    if (n + k > 63) for (n = 63 - k; n && (o->name[1 + n] & 0xC0) == 0x80; n--) ;           /* (not in the middle of a letter) */
    if (n + k + 1 + rest > MW_NAME) { drop(name); return FALSE; }
    vx_memcpy(o->name + 1 + n, num, k);
    o->name[0] = (BYTE)(n + k);
    vx_memcpy(o->name + 1 + n + k, tail, rest);
    if (name) { mw_show(o->name, name); s = copy_as(o->inst, name, o->inst->pszHostName); }
    drop(name);
    if (!s) return FALSE;
    drop(o->inst);
    o->inst = s;
    return TRUE;
}

static void service_step(op *o, DWORD now)
{
    mw_msg m;
    int i, on = 0;
    for (i = 0; i < g_nnets; i++) if (uses(o, &g_nets[i]) && g_nets[i].s != INVALID_SOCKET) on++;
    if (o->state == S_PROBE) {
        if (!on) { finish(o, ERROR_NETWORK_UNREACHABLE, NULL, FALSE); return; }             /* nobody could hear of it */
        if (o->tries < 3) {                                   /* 8.1: does anyone have the name? */
            BYTE d[6 + MW_NAME];
            DWORD k = srv_of(o, d);
            m.b = g_out;
            m.room = PACKET;
            mw_new(&m, 0, 0);
            mw_ask(&m, o->name, T_ANY, o->tries ? 1 : 0x8001);
            mw_add(&m, 2, o->name, T_SRV, 1, OUR_TTL, d, k);
            mw_add(&m, 2, o->name, T_TXT, 1, OUR_TTL, o->txt, o->txt_n);
            for (i = 0; i < g_nnets; i++) if (uses(o, &g_nets[i])) shout(&g_nets[i], FALSE, &m);
            o->tries++;
            o->next_at = now + 250;
            return;
        }
        o->state = S_ANNOUNCE;
        o->tries = 0;
        tell(o, 0, copy_as(o->inst, o->inst->pszInstanceName, o->inst->pszHostName));
    }
    if (o->state == S_ANNOUNCE) {                             /* 8.3: twice, a second apart */
        for (i = 0; i < g_nnets; i++) if (uses(o, &g_nets[i])) { announce(o, i, R_ALL, OUR_TTL); o->said[i] = now; }
        if (++o->tries == 2) o->state = S_ON;
        o->next_at = now + 1000;
        return;
    }
    if (o->state == S_LEAVE) {                                /* 10.1; the host's addresses may serve others */
        for (i = 0; i < g_nnets; i++) if (uses(o, &g_nets[i])) announce(o, i, R_PTR | R_SRV | R_TXT, 0);
        finish(o, 0, copy_as(o->inst, o->inst->pszInstanceName, o->inst->pszHostName), FALSE);
    }
}

/* a question of someone (or of this program itself) */
static void answer(op *o, int i, const BYTE *msg, DWORD size, const struct sockaddr_in *from, DWORD now, mw_rr *r)
{
    mw_walk w;
    mw_msg m;
    BYTE alone = 0, all = 0, *add;
    BOOL legacy = from->sin_port != htons(MDNS_PORT), probe = FALSE;
    if (!mw_begin(&w, msg, size)) return;
    while (mw_next(&w, r)) {
        if (!r->section) {
            BOOL any = r->type == T_ANY;
            if ((r->cls & 0x7FFF) != 1 && (r->cls & 0x7FFF) != 255) continue;
            add = legacy || (r->cls & 0x8000) ? &alone : &all;
            if (mw_same(r->name, o->kind_name) && (any || r->type == T_PTR)) *add |= R_PTR | R_SRV | R_TXT | R_A | R_AAAA;        /* RFC 6763, 12.1 */
            if (mw_same(r->name, meta) && (any || r->type == T_PTR)) *add |= R_META;
            if (mw_same(r->name, o->name)) {
                if (any || r->type == T_SRV) *add |= R_SRV | R_A | R_AAAA;
                if (any || r->type == T_TXT) *add |= R_TXT;
            }
            if (mw_same(r->name, o->host)) {
                if (any || r->type == T_A) *add |= R_A;
                if (any || r->type == T_AAAA) *add |= R_AAAA;
            }
        } else if (r->section == 1) {                         /* 7.1: what the asker knows already */
            BYTE d[MW_NAME];
            if (r->type == T_PTR && r->ttl >= OUR_TTL / 2 && mw_same(r->name, o->kind_name) && mw_data(&w, r, d, sizeof(d)) > 0 && mw_same(d, o->name)) {
                alone &= ~(R_PTR | R_SRV | R_TXT | R_A | R_AAAA);
                all &= ~(R_PTR | R_SRV | R_TXT | R_A | R_AAAA);
            }
        } else if (r->section == 2) probe = TRUE;
    }
    if (alone) {
        m.b = g_out;
        m.room = legacy ? SEND_MOST : PACKET;
        mw_new(&m, legacy ? mw_16(msg) : 0, 0x8400);
        if (legacy && mw_begin(&w, msg, size))                /* 6.7: as from any DNS server, with the questions */
            while (w.left[0] && mw_next(&w, r)) mw_ask(&m, r->name, r->type, r->cls & 0x7FFF);
        add_records(o, &m, &g_nets[i], alone, legacy, OUR_TTL);
        sendto(g_nets[i].s, (const char *)m.b, (int)m.n, 0, (const struct sockaddr *)from, sizeof(*from));
    }
    if (all) {
        DWORD at = now + (all & (R_PTR | R_META) ? 20 + dice(100) : 0);        /* 6: others may answer too */
        if (!probe && !past(at, o->said[i] + 1000)) at = o->said[i] + 1000;    /* not more often than each second */
        if (!o->due_any || !past(at, o->answer_at)) o->answer_at = at;
        o->due[i] |= all;
        o->due_any = TRUE;
    }
}

/* while the name is being tried: someone has it, or wants it at the same moment */
static void contested(op *o, const BYTE *msg, DWORD size, BOOL reply, DWORD now, mw_rr *r)
{
    mw_walk w;
    BYTE d[6 + MW_NAME], mine[6 + MW_NAME];
    int n, k = (int)srv_of(o, mine), i;
    if (!mw_begin(&w, msg, size)) return;
    while (mw_next(&w, r)) {
        if (r->section != (reply ? 1 : 2) || r->type != T_SRV || !r->ttl || !mw_same(r->name, o->name)) continue;
        if ((n = mw_data(&w, r, d, sizeof(d))) < 0) continue;
        if (n == k && hash_of(T_SRV, d, (DWORD)n) == hash_of(T_SRV, mine, (DWORD)k)) continue;       /* our own words */
        if (reply) {
            if (!rename_it(o)) { finish(o, ERROR_DUP_NAME, NULL, FALSE); return; }
            o->tries = 0;
            o->next_at = now + dice(250);
            return;
        }
        for (i = 0; i < n && i < k && d[i] == mine[i]; i++) ;                    /* 8.2: the later one in order wins */
        if (i < n && (i == k || d[i] > mine[i])) { o->tries = 0; o->next_at = now + 1000; }
        return;
    }
}

/* ---- the thread ------------------------------------------------------------------------------- */
static void heard(int i, BOOL second, const BYTE *msg, DWORD size, const struct sockaddr_in *from)
{
    DWORD now = GetTickCount();
    op *o, *next;
    mw_walk w;
    mw_rr *r;
    BYTE *d;
    BOOL reply;
    if (size < 12 || (msg[2] & 0x78) || (msg[3] & 0x0F) || !near_by(&g_nets[i], from->sin_addr)) return;      /* (18.3, 18.11: other kinds, errors) */
    reply = msg[2] >> 7;
    if (reply && !second && from->sin_port != htons(MDNS_PORT)) return;                    /* 6 */
    if (!reply && second) return;
    r = get(sizeof(*r));
    d = get(PACKET);
    for (o = g_ops; r && d && o; o = next) {
        BOOL new = FALSE;
        int n;
        next = o->next;
        if (!uses(o, &g_nets[i])) continue;
        if (o->kind == OP_SERVICE) {
            if (o->state == S_PROBE) contested(o, msg, size, reply, now, r);
            else if (!reply && o->state != S_LEAVE) answer(o, i, msg, size, from, now, r);
            continue;
        }
        if (!reply || !mw_begin(&w, msg, size)) continue;
        while (mw_next(&w, r)) {
            if (!r->section || r->section == 2 || (r->cls & 0x7FFF) != 1) continue;
            if (o->kind != OP_RESOLVE && !(r->section == 1 && (r->type == o->type || o->type == T_ANY) && mw_same(r->name, o->name))) continue;
            if ((n = mw_data(&w, r, d, PACKET)) < 0) continue;
            if (o->kind == OP_RESOLVE) learn(o, &g_nets[i], r, d, (DWORD)n, now);
            else if (news(o, r, d, (DWORD)n, now, second)) new = TRUE;
        }
        if (o->kind == OP_RESOLVE) {                          /* (addresses may stand before the SRV they belong to) */
            if (o->has_srv && mw_begin(&w, msg, size))
                while (mw_next(&w, r)) if (r->section & 1 && (r->type == T_A || r->type == T_AAAA) && (n = mw_data(&w, r, d, PACKET)) >= 0) learn(o, &g_nets[i], r, d, (DWORD)n, now);
            resolved(o, now);
        } else if (new) {
            PDNS_RECORD list = records(o, msg, size);
            if (list) tell(o, 0, list);
        }
    }
    drop(r);
    drop(d);
}

/* what is due now; returns how long there is nothing to do */
static DWORD steps(DWORD now)
{
    op *o, *next;
    DWORD wait = 10000;
    int i;
    BOOL fresh;
    if (!g_looked || past(now, g_looked_at + 10000)) { look(); g_looked = TRUE; g_looked_at = now; fresh = open_nets(); }      /* (a PC changes networks) */
    else fresh = open_nets();
    if (fresh) for (o = g_ops; o; o = o->next) {              /* a network more: ask and say it there too */
        if (o->kind != OP_SERVICE) { if (o->asked) { o->asked = 0; o->next_at = now + 20 + dice(100); } }
        else if (o->state == S_ON) { o->state = S_ANNOUNCE; o->tries = 0; o->next_at = now; }
    }
    for (o = g_ops; o; o = next) {
        DWORD at;
        next = o->next;
        InterlockedIncrement(&o->refs);
        if (o->kind == OP_RESOLVE) resolved(o, now);
        if (o->listed && o->kind != OP_SERVICE) {
            if (past(now, ask_at(o, now)) || past(now, o->next_at)) { ask(o, now); asked(o, now); }
            at = ask_at(o, now);
            wait = min(wait, at - now);
            if (o->kind == OP_RESOLVE) wait = min(wait, 100);
        } else if (o->listed) {
            if (o->state != S_ON && past(now, o->next_at)) service_step(o, now);
            if (o->listed && o->state != S_ON) wait = min(wait, past(now, o->next_at) ? 0 : o->next_at - now);
            if (o->listed && o->due_any) {
                if (past(now, o->answer_at)) {
                    for (i = 0; i < g_nnets; i++) if (o->due[i]) { if (uses(o, &g_nets[i])) { announce(o, i, o->due[i], OUR_TTL); o->said[i] = now; } o->due[i] = 0; }
                    o->due_any = FALSE;
                } else wait = min(wait, o->answer_at - now);
            }
        }
        op_put(o);
    }
    return wait;
}

static void hear(void)
{
    int i, second, n, size;
    for (i = 0; i < g_nnets; i++)
        for (second = 0; second < 2; second++) {
            SOCKET s = second ? g_nets[i].q : g_nets[i].s;
            int many;
            for (many = 0; s != INVALID_SOCKET && many < 200; many++) {
                struct sockaddr_in from;
                size = sizeof(from);
                n = recvfrom(s, (char *)g_in, PACKET, 0, (struct sockaddr *)&from, &size);
                if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK) break;
                if (n > 0 && from.sin_family == AF_INET) heard(i, second, g_in, (DWORD)n, &from);
            }
        }
}

static DWORD WINAPI worker(LPVOID self)
{
    WSADATA wsa;
    int i;
    DWORD idle = GetTickCount();
    BOOL up = !WSAStartup(MAKEWORD(2, 2), &wsa);
    for (;;) {
        DWORD wait, now = GetTickCount();
        AcquireSRWLockExclusive(&g_lock);
        if (!up) while (g_ops) finish(g_ops, WSASYSNOTREADY, NULL, FALSE);
        if (g_ops) idle = now;
        else if (now - idle > 5000 || !up) break;             /* (with the lock) */
        hear();
        wait = steps(GetTickCount());
        ReleaseSRWLockExclusive(&g_lock);
        WaitForSingleObject(g_wake, g_ops ? wait : 1000);
    }
    for (i = 0; i < g_nnets; i++) net_close(&g_nets[i]);
    g_nnets = 0;
    g_running = g_looked = FALSE;
    ReleaseSRWLockExclusive(&g_lock);
    if (up) WSACleanup();
    FreeLibraryAndExitThread(self, 0);
}

/* puts a request in the list and sees to it that someone works on it */
static DWORD start(op *o, void **id)
{
    HMODULE self = NULL;
    HANDLE t;
    DWORD e = 0, now = GetTickCount();
    AcquireSRWLockExclusive(&g_lock);
    if (!g_wake) g_wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!g_in) g_in = get(PACKET);
    if (!g_out) g_out = get(PACKET);
    if (!g_wake || !g_in || !g_out) e = ERROR_NOT_ENOUGH_MEMORY;
    if (!e && !g_running) {
        LARGE_INTEGER c;
        QueryPerformanceCounter(&c);
        g_seed = c.LowPart ^ GetCurrentProcessId() * 2654435761u;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)(void *)worker, &self)) e = GetLastError();
        else if ((t = CreateThread(NULL, 0, worker, self, 0, NULL))) { CloseHandle(t); g_running = TRUE; }
        else { e = GetLastError(); FreeLibrary(self); }
    }
    if (!e) {
        do o->id = InterlockedIncrement(&g_ids); while (!o->id);
        if (id) *id = (void *)(ULONG_PTR)(DWORD)o->id;
        o->refs = 1;
        o->listed = TRUE;
        o->began = now;
        o->next_at = now + dice(o->kind == OP_SERVICE ? 250 : 20);              /* 8.1; 5.2 says 20 to 120 ms, against storms after a power cut */
        o->next = g_ops;
        g_ops = o;
        SetEvent(g_wake);
    }
    ReleaseSRWLockExclusive(&g_lock);
    if (e) { o->refs = 1; op_put(o); }
    return e;
}

static op *op_new(int kind, DWORD iface, void *cb, void *ctx)
{
    op *o = get(sizeof(*o));
    if (o) { o->kind = kind; o->iface = iface; o->cb = cb; o->ctx = ctx; }
    return o;
}

static DWORD answer_of(DWORD e, DWORD good) { if (e) { SetLastError(e); return e; } return good; }

/* a request with a DNS_SERVICE_CANCEL: its number is put there before anything can call back */
static DWORD start_with(op *o, PDNS_SERVICE_CANCEL cancel)
{
    if (cancel) cancel->reserved = NULL;
    return answer_of(start(o, cancel ? &cancel->reserved : NULL), PENDING);
}

static DWORD cancel_it(PDNS_SERVICE_CANCEL cancel, int kind)
{
    op *o;
    DWORD e = ERROR_INVALID_PARAMETER;
    if (!cancel || !cancel->reserved) return answer_of(e, 0);
    AcquireSRWLockExclusive(&g_lock);
    if ((o = op_by((LONG)(ULONG_PTR)cancel->reserved, kind)) && !(kind == OP_SERVICE && o->state != S_PROBE)) { finish(o, ERROR_CANCELLED, NULL, TRUE); e = 0; }
    else if ((LONG)(ULONG_PTR)cancel->reserved <= g_ids) e = ERROR_CANCELLED;                 /* over already */
    ReleaseSRWLockExclusive(&g_lock);
    return answer_of(e, 0);
}

/* ---- the functions ------------------------------------------------------------------------------ */
VX_EXPORT DNS_STATUS WINAPI vx_DnsServiceBrowse(PDNS_SERVICE_BROWSE_REQUEST q, PDNS_SERVICE_CANCEL cancel)
{
    op *o;
    VX_TRACE("DnsServiceBrowse");
    if (!q || !cancel || (q->Version != 1 && q->Version != 2) || !q->QueryName || !q->pBrowseCallback) return answer_of(ERROR_INVALID_PARAMETER, 0);
    if (!(o = op_new(OP_BROWSE, q->InterfaceIndex, (void *)q->pBrowseCallback, q->pQueryContext))) return answer_of(ERROR_NOT_ENOUGH_MEMORY, 0);
    o->v2 = q->Version == 2;
    o->type = T_PTR;
    if (!mw_text(q->QueryName, o->name)) { drop(o); return answer_of(ERROR_INVALID_PARAMETER, 0); }
    return start_with(o, cancel);
}
VX_EXPORT DNS_STATUS WINAPI vx_DnsServiceBrowseCancel(PDNS_SERVICE_CANCEL cancel)
{
    VX_TRACE("DnsServiceBrowseCancel");
    return cancel_it(cancel, OP_BROWSE);
}

VX_EXPORT DNS_STATUS WINAPI vx_DnsServiceResolve(PDNS_SERVICE_RESOLVE_REQUEST q, PDNS_SERVICE_CANCEL cancel)
{
    op *o;
    VX_TRACE("DnsServiceResolve");
    if (!q || !cancel || q->Version != 1 || !q->QueryName || !q->pResolveCompletionCallback) return answer_of(ERROR_INVALID_PARAMETER, 0);
    if (!(o = op_new(OP_RESOLVE, q->InterfaceIndex, (void *)q->pResolveCompletionCallback, q->pQueryContext))) return answer_of(ERROR_NOT_ENOUGH_MEMORY, 0);
    o->type = T_SRV;
    if (!mw_text(q->QueryName, o->name)) { drop(o); return answer_of(ERROR_INVALID_PARAMETER, 0); }
    return start_with(o, cancel);
}
VX_EXPORT DNS_STATUS WINAPI vx_DnsServiceResolveCancel(PDNS_SERVICE_CANCEL cancel)
{
    VX_TRACE("DnsServiceResolveCancel");
    return cancel_it(cancel, OP_RESOLVE);
}

/* TXT data: "key=value" strings, each with its length; an empty one if there are none (RFC 6763, 6) */
static BOOL txt_of(op *o, const DNS_SERVICE_INSTANCE *s)
{
    DWORD i, n = 0;
    int k, v;
    if (!(o->txt = get(s->dwPropertyCount * 256 + 1))) return FALSE;
    for (i = 0; i < s->dwPropertyCount; i++) {
        char *to = (char *)o->txt + n + 1;
        if (!s->keys || !s->keys[i] || !s->keys[i][0]) return FALSE;
        k = WideCharToMultiByte(CP_UTF8, 0, s->keys[i], (int)vx_wcslen(s->keys[i]), to, 255, NULL, NULL);
        if (!k) return FALSE;
        if (s->values && s->values[i]) {
            if (k == 255) return FALSE;
            to[k++] = '=';
            if (s->values[i][0]) {
                v = k < 255 ? WideCharToMultiByte(CP_UTF8, 0, s->values[i], (int)vx_wcslen(s->values[i]), to + k, 255 - k, NULL, NULL) : 0;
                if (!v) return FALSE;
                k += v;
            }
        }
        o->txt[n] = (BYTE)k;
        n += (DWORD)k + 1;
    }
    o->txt_n = n ? n : 1;
    return o->txt_n < 8000;
}

VX_EXPORT DNS_STATUS WINAPI vx_DnsServiceRegister(PDNS_SERVICE_REGISTER_REQUEST q, PDNS_SERVICE_CANCEL cancel)
{
    const DNS_SERVICE_INSTANCE *s;
    WCHAR host[MAX_COMPUTERNAME_LENGTH + 8];
    DWORD n = MAX_COMPUTERNAME_LENGTH + 1;
    op *o;
    BOOL ok;
    VX_TRACE("DnsServiceRegister");
    if (!q || q->Version != 1 || !(s = q->pServiceInstance) || !s->pszInstanceName || !q->pRegisterCompletionCallback) return answer_of(ERROR_INVALID_PARAMETER, 0);
    if (q->unicastEnabled) return answer_of(ERROR_NOT_SUPPORTED, 0);
    if (!(o = op_new(OP_SERVICE, q->InterfaceIndex, (void *)q->pRegisterCompletionCallback, q->pQueryContext))) return answer_of(ERROR_NOT_ENOUGH_MEMORY, 0);
    if (!s->pszHostName || !s->pszHostName[0]) {
        if (!GetComputerNameW(host, &n)) n = 0;
        vx_wcscpyn(host + n, L".local", 7);
    }
    o->inst = copy_as(s, s->pszInstanceName, s->pszHostName && s->pszHostName[0] ? s->pszHostName : host);
    if ((o->asked_name = get(wbytes(s->pszInstanceName)))) vx_memcpy(o->asked_name, s->pszInstanceName, wbytes(s->pszInstanceName));
    ok = o->inst && o->asked_name && mw_text(o->inst->pszInstanceName, o->name) && mw_text(o->inst->pszHostName, o->host) && txt_of(o, s);
    if (ok) {                                                 /* "instance", "_type", "_tcp", "local" at least */
        const BYTE *t = o->name + 1 + o->name[0];
        vx_memcpy(o->kind_name, t, mw_len(t));
        ok = t[0] > 1 && t[1] == '_' && (t += t[0] + 1, t[0] == 4 && t[1] == '_') && t[5];
    }
    if (!ok) { o->refs = 1; op_put(o); return answer_of(ERROR_INVALID_PARAMETER, 0); }
    return start_with(o, cancel);
}

VX_EXPORT DNS_STATUS WINAPI vx_DnsServiceDeRegister(PDNS_SERVICE_REGISTER_REQUEST q, PDNS_SERVICE_CANCEL cancel)
{
    op *o, *hit = NULL;
    DWORD e = 0;
    VX_TRACE("DnsServiceDeRegister");
    if (!q || cancel || q->Version != 1 || !q->pServiceInstance || !q->pServiceInstance->pszInstanceName) return answer_of(ERROR_INVALID_PARAMETER, 0);
    AcquireSRWLockExclusive(&g_lock);
    for (o = g_ops; o && !hit; o = o->next)                   /* under the name it was given, or got */
        if (o->kind == OP_SERVICE && o->state != S_LEAVE && o->iface == q->InterfaceIndex &&
            (!vx_wcsicmp(o->asked_name, q->pServiceInstance->pszInstanceName) || !vx_wcsicmp(o->inst->pszInstanceName, q->pServiceInstance->pszInstanceName))) hit = o;
    if (hit) {
        hit->cb = (void *)q->pRegisterCompletionCallback;
        hit->ctx = q->pQueryContext;
        hit->state = S_LEAVE;
        hit->next_at = GetTickCount();
        SetEvent(g_wake);
    } else e = ERROR_NOT_FOUND;
    ReleaseSRWLockExclusive(&g_lock);
    return answer_of(e, PENDING);
}
VX_EXPORT DNS_STATUS WINAPI vx_DnsServiceRegisterCancel(PDNS_SERVICE_CANCEL cancel)
{
    VX_TRACE("DnsServiceRegisterCancel");
    return cancel_it(cancel, OP_SERVICE);
}

VX_EXPORT DNS_STATUS WINAPI vx_DnsStartMulticastQuery(PMDNS_QUERY_REQUEST q, PMDNS_QUERY_HANDLE h)
{
    op *o;
    VX_TRACE("DnsStartMulticastQuery");
    if (!q || !h || q->Version != 1 || !q->Query || !q->QueryType || !q->pQueryCallback) return answer_of(ERROR_INVALID_PARAMETER, 0);
    if (!(o = op_new(OP_QUERY, q->InterfaceIndex, (void *)q->pQueryCallback, q->pQueryContext))) return answer_of(ERROR_NOT_ENOUGH_MEMORY, 0);
    o->type = q->QueryType;
    o->handle = h;
    if (!mw_text(q->Query, o->name)) { drop(o); return answer_of(ERROR_INVALID_PARAMETER, 0); }
    vx_memset(h, 0, sizeof(*h));
    vx_wcscpyn(h->nameBuf, q->Query, DNS_MAX_NAME_BUFFER_LENGTH);
    h->wType = q->QueryType;
    return answer_of(start(o, &h->pSubscription), 0);
}

VX_EXPORT DNS_STATUS WINAPI vx_DnsStopMulticastQuery(PMDNS_QUERY_HANDLE h)
{
    op *o;
    event *e;
    BOOL busy = TRUE;
    VX_TRACE("DnsStopMulticastQuery");
    if (!h || !h->pSubscription) return answer_of(ERROR_INVALID_PARAMETER, 0);
    AcquireSRWLockExclusive(&g_lock);
    if ((o = op_by((LONG)(ULONG_PTR)h->pSubscription, OP_QUERY))) {
        InterlockedIncrement(&o->refs);
        while ((e = o->first)) { o->first = e->next; event_free(o->kind, e); }
        o->last = NULL;
        unlist(o);
    }
    ReleaseSRWLockExclusive(&g_lock);
    if (!o) return answer_of(ERROR_INVALID_PARAMETER, 0);
    while (busy) {                                            /* the program may free everything after this: no callback runs any more */
        AcquireSRWLockExclusive(&g_lock);
        busy = o->telling && o->teller != GetCurrentThreadId();
        ReleaseSRWLockExclusive(&g_lock);
        if (busy) Sleep(1);
    }
    h->pSubscription = NULL;
    op_put(o);
    return 0;
}
