/* t_mdns.c - services on the local network: DnsServiceBrowse, ...Resolve, ...Register,
 * DnsStartMulticastQuery. The other side is written here with plain sockets, on this
 * PC's loopback only (nothing reaches the network), with its packets put together by
 * hand (RFC 1035, 6762, 6763), so that the DLL is not checked against itself. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include "bp.h"
#include <windns.h>
#include <iphlpapi.h>

#define DNS L"dnsapi.dll"
#define PENDING 9506

/* ---- the other side ---- */
typedef struct { BYTE b[1500]; int n; struct sockaddr_in from; } packet;
static packet g_got[64];
static volatile LONG g_n;
static SOCKET g_s = INVALID_SOCKET, g_other = INVALID_SOCKET;
static volatile LONG g_mode, g_stop;
enum { QUIET, SERVICE, BARE, THIEF };

static int str(BYTE *p, const char *s) { int n = lstrlenA(s); p[0] = (BYTE)n; vx_memcpy(p + 1, s, n); return n + 1; }
static int w16(BYTE *p, int v) { p[0] = (BYTE)(v >> 8); p[1] = (BYTE)v; return 2; }
static int name3(BYTE *p, const char *a, const char *b, const char *c) { int n = 0; if (a) n += str(p, a); if (b) n += str(p + n, b); if (c) n += str(p + n, c); p[n++] = 0; return n; }
static int rec(BYTE *p, int type, int cls, int ttl, const BYTE *d, int len) { w16(p, type); w16(p + 2, cls); w16(p + 4, 0); w16(p + 6, ttl); w16(p + 8, len); vx_memcpy(p + 10, d, len); return 10 + len; }
static BOOL holds(const BYTE *b, int n, const char *what, int len)
{
    int i, k;
    for (i = 0; i + len <= n; i++) { for (k = 0; k < len && b[i + k] == (BYTE)what[k]; k++) ; if (k == len) return TRUE; }
    return FALSE;
}
static void shout(const BYTE *b, int n)
{
    struct sockaddr_in to = { 0 };
    to.sin_family = AF_INET; to.sin_port = htons(5353); to.sin_addr.s_addr = htonl(0xE00000FB);
    sendto(g_s, (const char *)b, n, 0, (struct sockaddr *)&to, sizeof(to));
}

/* PTR for "Raum 1.2 \u00fc", with SRV, TXT, A, AAAA unless <bare>; names compressed as others do */
static int service(BYTE *b, int ttl, BOOL bare)
{
    BYTE d[300];
    int n = 12, type, host = 0, k;
    vx_memset(b, 0, 12);
    b[2] = 0x84;
    type = n;
    n += name3(b + n, "_vxt", "_tcp", "local");
    k = str(d, "Raum 1.2 \xc3\xbc"); d[k++] = 0xC0; d[k++] = (BYTE)type;
    n += rec(b + n, 12, 1, ttl, d, k);
    w16(b + 6, 1);
    if (!bare) {
        int inst = n - k;                                     /* the PTR's data */
        w16(b + 10, 4);
        b[n++] = 0xC0; b[n++] = (BYTE)inst;
        w16(d, 1); w16(d + 2, 2); w16(d + 4, 8465); k = 6 + str(d + 6, "Drucker"); d[k++] = 0xC0; d[k++] = (BYTE)(type + 10);
        n += rec(b + n, 33, 0x8001, ttl, d, k);
        host = n - k + 6;
        b[n++] = 0xC0; b[n++] = (BYTE)inst;
        k = str(d, "path=/a=b"); k += str(d + k, "flag"); k += str(d + k, "leer="); k += str(d + k, "=nichts");
        n += rec(b + n, 16, 0x8001, ttl, d, k);
        b[n++] = 0xC0; b[n++] = (BYTE)host;
        n += rec(b + n, 1, 0x8001, ttl, (const BYTE *)"\x0a\x01\x02\x03", 4);
        b[n++] = 0xC0; b[n++] = (BYTE)host;
        n += rec(b + n, 28, 0x8001, ttl, (const BYTE *)"\xfe\x80\0\0\0\0\0\0\0\0\0\0\0\0\0\x07", 16);
    }
    return n;
}
/* only what was asked: SRV and TXT first, the address when it is asked for */
static int piece(BYTE *b, const packet *q)
{
    BYTE d[100];
    int n = 12, k;
    vx_memset(b, 0, 12);
    b[2] = 0x84;
    w16(b + 6, 1);
    if (holds(q->b, q->n, "\x05Tisch\x05local\x00\x00\x01", 15)) { n += name3(b + n, "Tisch", "local", NULL); return n + rec(b + n, 1, 0x8001, 120, (const BYTE *)"\x0a\x09\x08\x07", 4); }
    if (!holds(q->b, q->n, "\x04" "Tuch\x04_vxt", 10)) return 0;
    w16(b + 6, 2);
    n += name3(b + n, "Tuch", "_vxt", "_tcp") - 1; n += name3(b + n, "local", NULL, NULL);
    w16(d, 0); w16(d + 2, 0); w16(d + 4, 99); k = 6 + name3(d + 6, "Tisch", "local", NULL);
    n += rec(b + n, 33, 0x8001, 120, d, k);
    n += name3(b + n, "Tuch", "_vxt", "_tcp") - 1; n += name3(b + n, "local", NULL, NULL);
    d[0] = 0;
    return n + rec(b + n, 16, 0x8001, 120, d, 1);
}
/* "that name is mine": another SRV for "Meins" (but not for "Meins (2)") */
static int thief(BYTE *b, const packet *q)
{
    BYTE d[100];
    int n = 12, k;
    if (!holds(q->b, q->n, "\x05Meins\x04_vxo", 11)) return 0;
    vx_memset(b, 0, 12);
    b[2] = 0x84;
    w16(b + 6, 1);
    n += name3(b + n, "Meins", "_vxo", "_tcp") - 1; n += name3(b + n, "local", NULL, NULL);
    w16(d, 0); w16(d + 2, 0); w16(d + 4, 1); k = 6 + name3(d + 6, "anderer", "local", NULL);
    return n + rec(b + n, 33, 0x8001, 120, d, k);
}

static DWORD WINAPI other_side(LPVOID x)
{
    while (!g_stop) {
        packet p;
        int size = sizeof(p.from), n = 0;
        static BYTE b[1500];
        p.n = recvfrom(g_s, (char *)p.b, sizeof(p.b), 0, (struct sockaddr *)&p.from, &size);
        if (p.n < 12 || p.from.sin_addr.s_addr != htonl(INADDR_LOOPBACK) || !holds(p.b, p.n, "\x04_vx", 4)) {
            if (!(p.n > 12 && holds(p.b, p.n, "Tisch", 5))) continue;
        }
        if (!(p.b[2] & 0x80)) {
            if (g_mode == SERVICE && holds(p.b, p.n, "\x04_vxt\x04_tcp", 10) && !holds(p.b, p.n, "Raum", 4)) n = service(b, 120, FALSE);
            else if (g_mode == BARE) n = piece(b, &p);
            else if (g_mode == THIEF) n = thief(b, &p);
        }
        if (g_n < 64) { g_got[g_n] = p; InterlockedIncrement(&g_n); }
        if (n) shout(b, n);
    }
    return 0;
}

/* waits for a packet from place <at> on that is a question (or an answer) and holds <what> */
static int wait_packet(int at, BOOL answer, const char *what, int len, DWORD ms)
{
    DWORD t = GetTickCount();
    for (;;) {
        for (; at < g_n; at++) if (!!(g_got[at].b[2] & 0x80) == answer && holds(g_got[at].b, g_got[at].n, what, len)) return at;
        if (GetTickCount() - t > ms) return -1;
        Sleep(10);
    }
}

/* ---- what the DLL tells ---- */
typedef struct { DWORD status; WCHAR text[300]; WORD type; DWORD ttl; int records, kinds; BOOL null; DWORD at; } told;
static told g_told[32];
static volatile LONG g_tn;
static void note_records(DWORD status, PDNS_RECORD r, void *ctx)
{
    told *t = &g_told[g_tn & 31];
    PDNS_RECORD p;
    vx_memset(t, 0, sizeof(*t));
    t->status = status; t->null = !r; t->at = GetTickCount();
    for (p = r; p; p = p->pNext) {
        t->records++;
        if (p->wType < 32) t->kinds |= 1 << p->wType; else t->kinds |= 1;
        if (p == r) {
            t->type = p->wType; t->ttl = p->dwTtl;
            if (p->wType == 12) vx_wcscpyn(t->text, (WCHAR *)p->Data.PTR.pNameHost, 300);
            if (p->wType == 1) wsprintfW(t->text, L"%08x", ntohl(p->Data.A.IpAddress));
        }
    }
    if (r) DnsRecordListFree(r, DnsFreeRecordList);
    if (ctx != (void *)0x1234) t->status = 0xBAD;
    InterlockedIncrement(&g_tn);
}
static void WINAPI browsed(DWORD status, void *ctx, PDNS_RECORD r) { note_records(status, r, ctx); }
static void WINAPI browsed2(void *ctx, PDNS_QUERY_RESULT q) { note_records((DWORD)q->QueryStatus, q->pQueryRecords, ctx); }
static PMDNS_QUERY_HANDLE g_handle;
static void WINAPI queried(void *ctx, PMDNS_QUERY_HANDLE h, PDNS_QUERY_RESULT q) { g_handle = h; note_records((DWORD)q->QueryStatus, q->pQueryRecords, ctx); }
static DNS_SERVICE_INSTANCE *volatile g_inst;
static void WINAPI instance(DWORD status, void *ctx, PDNS_SERVICE_INSTANCE s)
{
    told *t = &g_told[g_tn & 31];
    vx_memset(t, 0, sizeof(*t));
    t->status = ctx == (void *)0x1234 ? status : 0xBAD; t->null = !s; t->at = GetTickCount();
    if (s) vx_wcscpyn(t->text, s->pszInstanceName, 300);
    g_inst = s;
    InterlockedIncrement(&g_tn);
}
static BOOL wait_told(LONG n, DWORD ms) { DWORD t = GetTickCount(); while (g_tn < n && GetTickCount() - t < ms) Sleep(5); return g_tn >= n; }

static DWORD loopback_index(void)
{
    static BYTE room[32768];
    ULONG n = sizeof(room);
    IP_ADAPTER_ADDRESSES *a = (void *)room;
    ULONG (WINAPI *gaa)(ULONG, ULONG, PVOID, PIP_ADAPTER_ADDRESSES, PULONG) = (void *)GetProcAddress(LoadLibraryW(L"iphlpapi.dll"), "GetAdaptersAddresses");
    if (!gaa || gaa(AF_INET, 0, NULL, a, &n)) return 0;
    for (; a; a = a->Next) if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) return a->IfIndex;
    return 0;
}
static SOCKET listener(WORD port)
{
    SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = { 0 };
    struct ip_mreq m;
    IN_ADDR lo;
    BOOL yes = TRUE;
    DWORD ms = 200;
    lo.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (char *)&yes, sizeof(yes));
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char *)&ms, sizeof(ms));
    if (!port) a.sin_addr = lo;
    if (bind(s, (struct sockaddr *)&a, sizeof(a))) return INVALID_SOCKET;
    m.imr_multiaddr.s_addr = htonl(0xE00000FB);
    m.imr_interface = lo;
    if (port && setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, (char *)&m, sizeof(m))) return INVALID_SOCKET;
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, (char *)&lo, sizeof(lo));
    return s;
}

static const BYTE bad1[] = "\0\0\x84\0\0\0\0\x01\0\0\0\0\xC0\x0C\0\x0C\0\x01\0\0\0\x78\0\x02\xC0\x0C";       /* a name that points at itself */
static const BYTE bad2[] = "\0\0\x84\0\0\0\0\x05\0\0\0\0\x04_vxt\x04_tcp\x05local\0\0\x0C\0\x01\0\0\0\x78\xFF\xFF\x01x";      /* more data than there is */
static const BYTE bad3[] = "\0\0\x84\0\0\0\0\x01\0\0\0\0\x04_vxt\x04_tcp\x05local\0\0\x0C\0\x01\0\0\0\x78\0\x03\xC0\x40\x40";      /* data that leads out of the message */

static void mdns(void)
{
    FN(DNS, DnsServiceBrowse, DNS_STATUS, (PDNS_SERVICE_BROWSE_REQUEST, PDNS_SERVICE_CANCEL));
    FN(DNS, DnsServiceBrowseCancel, DNS_STATUS, (PDNS_SERVICE_CANCEL));
    FN(DNS, DnsServiceResolve, DNS_STATUS, (PDNS_SERVICE_RESOLVE_REQUEST, PDNS_SERVICE_CANCEL));
    FN(DNS, DnsServiceResolveCancel, DNS_STATUS, (PDNS_SERVICE_CANCEL));
    FN(DNS, DnsServiceRegister, DNS_STATUS, (PDNS_SERVICE_REGISTER_REQUEST, PDNS_SERVICE_CANCEL));
    FN(DNS, DnsServiceDeRegister, DNS_STATUS, (PDNS_SERVICE_REGISTER_REQUEST, PDNS_SERVICE_CANCEL));
    FN(DNS, DnsServiceRegisterCancel, DNS_STATUS, (PDNS_SERVICE_CANCEL));
    FN(DNS, DnsServiceConstructInstance, PDNS_SERVICE_INSTANCE, (PCWSTR, PCWSTR, PIP4_ADDRESS, PIP6_ADDRESS, WORD, WORD, WORD, DWORD, PCWSTR *, PCWSTR *));
    FN(DNS, DnsServiceCopyInstance, PDNS_SERVICE_INSTANCE, (PDNS_SERVICE_INSTANCE));
    FN(DNS, DnsServiceFreeInstance, void, (PDNS_SERVICE_INSTANCE));
    FN(DNS, DnsStartMulticastQuery, DNS_STATUS, (PMDNS_QUERY_REQUEST, PMDNS_QUERY_HANDLE));
    FN(DNS, DnsStopMulticastQuery, DNS_STATUS, (PMDNS_QUERY_HANDLE));
    static MDNS_QUERY_HANDLE mh;
    static BYTE b[1500];
    DNS_SERVICE_BROWSE_REQUEST br = { 0 };
    DNS_SERVICE_RESOLVE_REQUEST rr = { 0 };
    DNS_SERVICE_REGISTER_REQUEST sr = { 0 };
    MDNS_QUERY_REQUEST mr = { 0 };
    DNS_SERVICE_CANCEL c = { 0 }, c2 = { 0 };
    PDNS_SERVICE_INSTANCE s, s2;
    PCWSTR keys[2] = { L"tief", L"an" }, values[2] = { L"grün", NULL };
    WSADATA wsa;
    DWORD lo, t;
    HANDLE th;
    LONG told0;
    int at, n;
    if (!pDnsServiceBrowse || !pDnsServiceBrowseCancel || !pDnsServiceResolve || !pDnsServiceResolveCancel || !pDnsServiceRegister || !pDnsServiceDeRegister ||
        !pDnsServiceRegisterCancel || !pDnsServiceConstructInstance || !pDnsServiceCopyInstance || !pDnsServiceFreeInstance || !pDnsStartMulticastQuery || !pDnsStopMulticastQuery) return;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    g_s = listener(5353);
    g_other = listener(0);
    lo = loopback_index();
    OK(g_s != INVALID_SOCKET && g_other != INVALID_SOCKET && lo);
    if (g_s == INVALID_SOCKET || !lo) return;
    g_stop = 0;
    th = CreateThread(NULL, 0, other_side, NULL, 0, NULL);

    /* what is no request */
    br.Version = 1; br.InterfaceIndex = lo; br.QueryName = L"_vxt._tcp.local"; br.pBrowseCallback = browsed; br.pQueryContext = (void *)0x1234;
    EQ(pDnsServiceBrowse(NULL, &c), ERROR_INVALID_PARAMETER);
    br.Version = 7; EQ(pDnsServiceBrowse(&br, &c), ERROR_INVALID_PARAMETER); br.Version = 1;
    br.QueryName = NULL; EQ(pDnsServiceBrowse(&br, &c), ERROR_INVALID_PARAMETER);
    br.QueryName = L"_vxt._tcp.local";
    EQ(pDnsServiceBrowseCancel(NULL), ERROR_INVALID_PARAMETER);

    /* finding: once for each service, whatever is on the line */
    g_mode = SERVICE;
    EQ(pDnsServiceBrowse(&br, &c), PENDING);
    OK(wait_told(1, 3000));
    EQ(g_told[0].status, 0); EQ(g_told[0].type, 12);
    OK(!lstrcmpW(g_told[0].text, L"Raum 1.2 \u00fc._vxt._tcp.local"));
    EQ(g_told[0].records, 5); EQ(g_told[0].kinds, 1 << 12 | 1 << 16 | 1 << 1 | 1 << 28 | 1);
    at = wait_packet(0, FALSE, "\x04_vxt\x04_tcp\x05local\0\0\x0C\x80\x01", 21, 1000);
    OK(at >= 0);                                              /* 5.4: the first question asks for an answer to it alone */
    at = wait_packet(0, FALSE, "Raum 1.2", 8, 3000);          /* 7.1: the next one says what is known */
    OK(at >= 0 && !g_got[at].b[2] && g_got[at].b[7] == 1);
    shout(bad1, sizeof(bad1) - 1); shout(bad2, sizeof(bad2) - 1); shout(bad3, sizeof(bad3) - 1); shout(bad2, 13);
    n = service(b, 120, FALSE); shout(b, n);                  /* nothing new */
    Sleep(300);
    EQ(g_tn, 1);
    n = service(b, 0, TRUE); shout(b, n);                     /* farewell */
    OK(wait_told(2, 1000)); EQ(g_told[1].status, 0); EQ(g_told[1].ttl, 0); EQ(g_told[1].records, 1);
    n = service(b, 120, TRUE); shout(b, n);                   /* and back */
    OK(wait_told(3, 1000)); EQ(g_told[2].ttl, 120);
    EQ(pDnsServiceBrowseCancel(&c), 0);
    OK(wait_told(4, 1000)); EQ(g_told[3].status, ERROR_CANCELLED); OK(g_told[3].null);
    OK(pDnsServiceBrowseCancel(&c) != 0);
    shout(b, service(b, 0, TRUE)); Sleep(100);
    EQ(g_tn, 4);

    /* the second form */
    g_tn = 0;
    br.Version = 2; br.pBrowseCallbackV2 = (void *)browsed2;
    EQ(pDnsServiceBrowse(&br, &c), PENDING);
    OK(wait_told(1, 3000)); EQ(g_told[0].status, 0); EQ(g_told[0].type, 12);
    EQ(pDnsServiceBrowseCancel(&c), 0);
    OK(wait_told(2, 1000)); EQ(g_told[1].status, ERROR_CANCELLED);

    /* one service: everything in one answer */
    g_tn = 0;
    rr.Version = 1; rr.InterfaceIndex = lo; rr.QueryName = L"Raum 1.2 \u00fc._vxt._tcp.local"; rr.pResolveCompletionCallback = instance; rr.pQueryContext = (void *)0x1234;
    rr.Version = 2; EQ(pDnsServiceResolve(&rr, &c), ERROR_INVALID_PARAMETER); rr.Version = 1;
    g_mode = QUIET;
    EQ(pDnsServiceResolve(&rr, &c), PENDING);
    Sleep(100); n = service(b, 120, FALSE); shout(b, n);
    OK(wait_told(1, 3000)); EQ(g_told[0].status, 0);
    if ((s = g_inst)) {
        OK(!lstrcmpW(s->pszInstanceName, L"Raum 1.2 \u00fc._vxt._tcp.local")); OK(!lstrcmpW(s->pszHostName, L"Drucker.local"));
        EQ(s->wPriority, 1); EQ(s->wWeight, 2); EQ(s->wPort, 8465); EQ(s->dwInterfaceIndex, lo);
        OK(s->ip4Address && *s->ip4Address == 0x0302010A); OK(s->ip6Address && ((BYTE *)s->ip6Address)[15] == 7 && ((BYTE *)s->ip6Address)[0] == 0xfe);
        EQ(s->dwPropertyCount, 3);
        if (s->dwPropertyCount == 3) {
            OK(!lstrcmpW(s->keys[0], L"path") && !lstrcmpW(s->values[0], L"/a=b"));
            OK(!lstrcmpW(s->keys[1], L"flag") && !s->values[1]);
            OK(!lstrcmpW(s->keys[2], L"leer") && s->values[2] && !s->values[2][0]);
        }
        pDnsServiceFreeInstance(s);
    }
    shout(b, n); Sleep(100); EQ(g_tn, 1);                     /* that was all */
    /* bit by bit: the address has to be asked for */
    g_tn = 0; g_inst = NULL; g_mode = BARE;
    rr.QueryName = L"Tuch._vxt._tcp.local";
    EQ(pDnsServiceResolve(&rr, &c), PENDING);
    OK(wait_told(1, 5000)); EQ(g_told[0].status, 0);
    if ((s = g_inst)) { OK(!lstrcmpW(s->pszHostName, L"Tisch.local")); EQ(s->wPort, 99); OK(s->ip4Address && *s->ip4Address == 0x0708090A); OK(!s->ip6Address); EQ(s->dwPropertyCount, 0); pDnsServiceFreeInstance(s); }
    /* cancelled, and never there */
    g_tn = 0; g_mode = QUIET;
    rr.QueryName = L"Niemand._vxt._tcp.local";
    EQ(pDnsServiceResolve(&rr, &c), PENDING); Sleep(100);
    EQ(pDnsServiceResolveCancel(&c), 0);
    OK(wait_told(1, 1000)); EQ(g_told[0].status, ERROR_CANCELLED); OK(g_told[0].null);
    t = GetTickCount();
    EQ(pDnsServiceResolve(&rr, &c), PENDING);
    OK(wait_told(2, 15000)); OK(g_told[1].status != 0 && g_told[1].null && g_told[1].at - t > 2000);

    /* any question */
    g_tn = 0; g_mode = BARE;
    mr.Version = 1; mr.Query = L"Tisch.local"; mr.QueryType = 1; mr.InterfaceIndex = lo; mr.pQueryCallback = queried; mr.pQueryContext = (void *)0x1234;
    EQ(pDnsStartMulticastQuery(NULL, &mh), ERROR_INVALID_PARAMETER);
    EQ(pDnsStartMulticastQuery(&mr, &mh), 0);
    OK(wait_told(1, 3000)); EQ(g_told[0].status, 0); EQ(g_told[0].type, 1); OK(!lstrcmpW(g_told[0].text, L"0a090807")); OK(g_handle == &mh);
    EQ(pDnsStopMulticastQuery(&mh), 0);
    OK(pDnsStopMulticastQuery(&mh) != 0);
    Sleep(50); EQ(g_tn, 1);

    /* offering: the name is tried three times, then told to all */
    g_tn = 0; g_mode = QUIET; at = g_n;
    s = pDnsServiceConstructInstance(L"Mein Dienst v1.0._vxo._tcp.local", L"vxhost.local", NULL, NULL, 4711, 3, 4, 2, keys, values);
    OK(s != NULL);
    s2 = pDnsServiceCopyInstance(s);
    OK(s2 && s2 != s && !lstrcmpW(s2->pszInstanceName, s->pszInstanceName) && s2->pszInstanceName != s->pszInstanceName && s2->wPort == 4711 && !lstrcmpW(s2->values[0], L"grün") && !s2->values[1]);
    if (s2) pDnsServiceFreeInstance(s2);
    sr.Version = 1; sr.InterfaceIndex = lo; sr.pServiceInstance = s; sr.pRegisterCompletionCallback = instance; sr.pQueryContext = (void *)0x1234;
    EQ(pDnsServiceRegister(NULL, NULL), ERROR_INVALID_PARAMETER);
    EQ(pDnsServiceRegister(&sr, &c), PENDING);
    OK(wait_told(1, 5000)); EQ(g_told[0].status, 0); OK(!lstrcmpW(g_told[0].text, L"Mein Dienst v1.0._vxo._tcp.local"));
    if (g_inst) pDnsServiceFreeInstance(g_inst);
    for (n = 0, t = at; (int)t < g_n; t++) if (!(g_got[t].b[2] & 0x80) && g_got[t].b[9] == 2 && holds(g_got[t].b, g_got[t].n, "\x10Mein Dienst v1.0\x04_vxo\x04_tcp\x05local\0\0\xff", 36)) n++;
    EQ(n, 3);
    at = wait_packet(at, TRUE, "\x10Mein Dienst v1.0", 17, 1000);
    OK(at >= 0);
    if (at >= 0) {
        const packet *p = &g_got[at];
        OK(!p->b[0] && !p->b[1] && p->b[2] == 0x84 && !p->b[5]);
        OK(holds(p->b, p->n, "\0\x21\x80\x01", 4)); OK(holds(p->b, p->n, "\0\x03\0\x04\x12\x67\x06vxhost\x05local", 19));
        OK(holds(p->b, p->n, "\x0atief=gr\xc3\xbcn\x02" "an", 14)); OK(holds(p->b, p->n, "\x09_services\x07_dns-sd\x04_udp\x05local\0\0\x0c\0\x01", 33));
        OK(holds(p->b, p->n, "\x06vxhost\x05local\0\0\x01\x80\x01\0\0\0\x78\0\x04\x7f\0\0\x01", 28));
    }
    Sleep(1300); at = g_n;
    /* asked by a plain DNS client: an answer to it alone, as DNS has them */
    vx_memset(b, 0, 12); b[0] = 0x12; b[1] = 0x34; b[5] = 1; n = 12; n += name3(b + n, "_vxo", "_tcp", "local"); n += w16(b + n, 12); n += w16(b + n, 1);
    {
        struct sockaddr_in to = { 0 };
        packet p;
        to.sin_family = AF_INET; to.sin_port = htons(5353); to.sin_addr.s_addr = htonl(0xE00000FB);
        sendto(g_other, (char *)b, n, 0, (struct sockaddr *)&to, sizeof(to));
        t = 1000; setsockopt(g_other, SOL_SOCKET, SO_RCVTIMEO, (char *)&t, sizeof(t));
        p.n = recv(g_other, (char *)p.b, sizeof(p.b), 0);
        OK(p.n > n && p.b[0] == 0x12 && p.b[1] == 0x34 && p.b[2] == 0x84 && p.b[5] == 1);
        OK(p.n > n && holds(p.b, p.n, "\0\x0c\0\x01\0\0\0\x0a", 8) && !holds(p.b, p.n, "\x80\x01", 2) && holds(p.b, p.n, "\0\x21\0\x01", 4));
    }
    /* and as mDNS has it: to all; not when the asker knows it */
    b[0] = b[1] = 0;
    shout(b, n);
    OK((at = wait_packet(at, TRUE, "\x10Mein Dienst v1.0", 17, 1500)) >= 0);
    Sleep(1100); at = g_n;
    n += name3(b + n, "_vxo", "_tcp", "local");
    { BYTE d[60]; int k = str(d, "Mein Dienst v1.0"); k += name3(d + k, "_vxo", "_tcp", "local"); n += rec(b + n, 12, 1, 120, d, k); b[7] = 1; }
    shout(b, n);
    OK(wait_packet(at, TRUE, "\x10Mein Dienst v1.0", 17, 500) < 0);
    /* this PC finds it too, in the same program */
    told0 = g_tn;
    br.Version = 1; br.pBrowseCallback = browsed; br.QueryName = L"_vxo._tcp.local";
    EQ(pDnsServiceBrowse(&br, &c2), PENDING);
    OK(wait_told(told0 + 1, 3000)); OK(!lstrcmpW(g_told[told0].text, L"Mein Dienst v1.0._vxo._tcp.local"));
    pDnsServiceBrowseCancel(&c2); wait_told(told0 + 2, 1000);
    OK(pDnsServiceRegisterCancel(&c) != 0);                   /* it is not pending any more */
    /* gone */
    at = g_n; told0 = g_tn;
    EQ(pDnsServiceDeRegister(&sr, NULL), PENDING);
    OK(wait_told(told0 + 1, 2000)); EQ(g_told[told0].status, 0); OK(!lstrcmpW(g_told[told0].text, L"Mein Dienst v1.0._vxo._tcp.local"));
    if (g_inst) pDnsServiceFreeInstance(g_inst);
    OK(wait_packet(at, TRUE, "\0\x0c\0\x01\0\0\0\0", 8, 1000) >= 0);
    OK(pDnsServiceDeRegister(&sr, NULL) != PENDING);
    if (s) pDnsServiceFreeInstance(s);

    /* a name someone has */
    g_tn = 0; g_mode = THIEF;
    s = pDnsServiceConstructInstance(L"Meins._vxo._tcp.local", NULL, NULL, NULL, 1, 0, 0, 0, NULL, NULL);
    sr.pServiceInstance = s;
    EQ(pDnsServiceRegister(&sr, &c), PENDING);
    OK(wait_told(1, 5000)); EQ(g_told[0].status, 0); OK(!lstrcmpW(g_told[0].text, L"Meins (2)._vxo._tcp.local"));
    if (g_inst) pDnsServiceFreeInstance(g_inst);
    EQ(pDnsServiceDeRegister(&sr, NULL), PENDING); OK(wait_told(2, 2000));
    if (g_inst) pDnsServiceFreeInstance(g_inst);
    /* given up while it is tried */
    g_tn = 0; g_mode = QUIET;
    EQ(pDnsServiceRegister(&sr, &c), PENDING);
    EQ(pDnsServiceRegisterCancel(&c), 0);
    OK(wait_told(1, 1000)); EQ(g_told[0].status, ERROR_CANCELLED);
    if (s) pDnsServiceFreeInstance(s);
    g_stop = 1;
    WaitForSingleObject(th, 2000);
    closesocket(g_s); closesocket(g_other);
}

/* two of these at once (run.sh: x64 and x86) would hear, and answer, each other */
void t_mdns(void)
{
    HANDLE m = CreateMutexW(NULL, FALSE, L"bptest mdns");
    WaitForSingleObject(m, 60000);
    mdns();
    ReleaseMutex(m);
    CloseHandle(m);
}
