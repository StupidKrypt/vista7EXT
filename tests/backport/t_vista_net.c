/* ntdll's RtlEthernet... (Windows 7) and dnsapi's DnsValidateServerStatus, DnsGetProxyInformation */
#include "bp.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#define nt L"ntdll.dll"
#define dn L"dnsapi.dll"

static void t_ethernet(void)
{
    static const BYTE mac[6] = { 0xAB, 1, 0x2c, 0, 0xff, 9 };
    static const struct { const char *s; LONG st; int end; } t[] = {
        { "AB-01-2C-00-FF-09", 0, 17 }, { "ab-01-2c-00-ff-09", 0, 17 }, { "ab-01-2c-00-ff-09xyz", 0, 17 }, { "ab-01-2c-00-ff-09 ", 0, 17 },
        { "ab012c00ff09", -1, 2 }, { "ab-1-2c-0-ff-9", -1, 5 }, { "ab-01-2c-00-ff-", -1, 15 }, { "ab-01-2c-00-ff-09-11", -1, 17 }, { "", -1, 0 }, { " ab-01", -1, 0 },
        { "ab-01-2c-00-ff-009", -1, 17 }, { "ab-01-2c-00-ff-1g", -1, 16 }, { "abc-01-2c-00-ff-09", -1, 2 }, { "ab-01-2g-00-ff-09", -1, 7 }, { "ab-01-2c-00-ff-0", -1, 16 }, { "ab--01-2c-00-ff-09", -1, 4 }, { "0xab-01", -1, 1 } };
    FN(nt, RtlEthernetAddressToStringA, char *, (const void *, char *));
    FN(nt, RtlEthernetAddressToStringW, WCHAR *, (const void *, WCHAR *));
    FN(nt, RtlEthernetStringToAddressA, LONG, (const char *, const char **, void *));
    FN(nt, RtlEthernetStringToAddressW, LONG, (const WCHAR *, const WCHAR **, void *));
    char a[18];
    WCHAR w[40];
    BYTE o[8];
    unsigned i, k;
    if (!pRtlEthernetAddressToStringA || !pRtlEthernetAddressToStringW || !pRtlEthernetStringToAddressA || !pRtlEthernetStringToAddressW) return;
    OK(pRtlEthernetAddressToStringA(mac, a) == a + 17); OK(!vx_strcmp(a, "AB-01-2C-00-FF-09"));
    OK(pRtlEthernetAddressToStringW(mac, w) == w + 17); OK(!vx_wcscmp(w, L"AB-01-2C-00-FF-09"));
    for (i = 0; i < sizeof(t) / sizeof(*t); i++) {
        const char *e = NULL;
        const WCHAR *we = NULL;
        LONG want = t[i].st ? (LONG)0xC000000D : 0;
        for (k = 0; k < 8; k++) o[k] = 0xCC;
        EQ(pRtlEthernetStringToAddressA(t[i].s, &e, o), want); EQ(e - t[i].s, t[i].end);
        for (k = 0; k < 6; k++) if (o[k] != (want ? 0xCC : mac[k])) break;
        EQ(k, 6); EQ(o[6], 0xCC);
        MultiByteToWideChar(CP_ACP, 0, t[i].s, -1, w, 40);
        for (k = 0; k < 8; k++) o[k] = 0xCC;
        EQ(pRtlEthernetStringToAddressW(w, &we, o), want); EQ(we - w, t[i].end);
        for (k = 0; k < 6; k++) if (o[k] != (want ? 0xCC : mac[k])) break;
        EQ(k, 6);
    }
    if (bp_vx && bp_vista_only()) { const char *e; EQ(pRtlEthernetStringToAddressA("ab-01-2c", &e, o), (LONG)0xC000000D); }      /* (Windows 7: success, and the rest is what lay there) */
}

/* a DNS server of our own on 127.0.0.1, which answers by the name asked for */
static SOCKET g_udp, g_tcp;
static volatile LONG g_asked_udp, g_asked_tcp;
static int answer(BYTE *b, int n, BOOL tcp)
{
    BYTE c = b[13];                                     /* the name's first letter */
    if (c == 's' || (tcp && c == 't')) return 0;        /* silent; no TCP */
    b[2] = 0x81 | (c == 'a' || c == 't' ? 4 : 0);
    b[3] = (c == 'r' ? 5 : c == 'n' ? 3 : c == 'f' ? 2 : 0) | (c == 'o' ? 0x80 : 0);
    if (c == 'x') b[0] ^= 1;                            /* the answer to another question */
    return n;
}
static DWORD WINAPI udp_server(void *x)
{
    BYTE b[600];
    SOCKADDR_IN a;
    int na = sizeof(a), n;
    while ((n = recvfrom(g_udp, (char *)b, sizeof(b), 0, (SOCKADDR *)&a, &na)) > 0) {
        InterlockedIncrement(&g_asked_udp);
        if ((n = answer(b, n, FALSE))) sendto(g_udp, (char *)b, n, 0, (SOCKADDR *)&a, na);
        na = sizeof(a);
    }
    return 0;
}
static DWORD WINAPI tcp_server(void *x)
{
    BYTE b[602];
    SOCKET s;
    int n;
    while ((s = accept(g_tcp, NULL, NULL)) != INVALID_SOCKET) {
        InterlockedIncrement(&g_asked_tcp);
        n = recv(s, (char *)b, sizeof(b), 0);
        if (n > 14 && (n = answer(b + 2, n - 2, TRUE))) send(s, (char *)b, n + 2, 0);
        closesocket(s);
    }
    return 0;
}

static void t_dns(void)
{
    static const struct { const WCHAR *name; DWORD st; } t[] = { { L"auth.test", 0 }, { L"others.test", 0 }, { L"auth.test.", 0 }, { L"plain.test", 5 }, { L"nx.test", 5 }, { L"refused.test", 6 }, { L"fail.test", 0xFF },
        { L"tcpless.test", 0x10 }, { L"", 2 }, { L"a..b", 2 }, { L"0123456789012345678901234567890123456789012345678901234567890123.test", 2 }, { L"xother.test", 4 }, { L"silent.test", 4 } };
    typedef struct { ULONG version; int type; WCHAR *name; } PI;
    FN(dn, DnsValidateServerStatus, LONG, (void *, PCWSTR, DWORD *));
    FN(dn, DnsGetProxyInformation, DWORD, (PCWSTR, PI *, PI *, void *, void *));
    FN(dn, DnsFreeProxyName, void, (PWSTR));
    SOCKADDR_IN a = { AF_INET }, bad;
    WSADATA wd;
    int na = sizeof(a);
    DWORD st;
    unsigned i;
    PI one = { 1, 77, (WCHAR *)1 }, all = { 1, 77, (WCHAR *)1 };
    if (!bp_vista_only()) return;
    if (pDnsGetProxyInformation && pDnsFreeProxyName) {
        EQ(pDnsGetProxyInformation(L"example.test", &one, &all, NULL, NULL), 0);
        EQ(pDnsGetProxyInformation(L"example.test", &one, &all, NULL, NULL), 0); EQ(one.type, 1); OK(!one.name); EQ(all.type, 3); OK(!all.name);
        EQ(pDnsGetProxyInformation(NULL, &one, NULL, NULL, NULL), ERROR_INVALID_PARAMETER);
        one.version = 2; EQ(pDnsGetProxyInformation(L"example.test", &one, NULL, NULL, NULL), ERROR_INVALID_PARAMETER);
        pDnsFreeProxyName(NULL);
    }
    if (!pDnsValidateServerStatus || (bp_wine && !bp_vx)) return;
    WSAStartup(MAKEWORD(2, 2), &wd);
    a.sin_addr.s_addr = htonl(0x7F000001);
    g_udp = socket(AF_INET, SOCK_DGRAM, 0);
    {   /* one port, free for TCP and UDP: another program may have the UDP one of the first pick */
        int k, r = -1;
        for (k = 0; k < 20 && r; k++) {
            if (k) closesocket(g_tcp);
            g_tcp = socket(AF_INET, SOCK_STREAM, 0);
            a.sin_port = 0; na = sizeof(a);
            if (bind(g_tcp, (SOCKADDR *)&a, sizeof(a)) || getsockname(g_tcp, (SOCKADDR *)&a, &na)) continue;
            r = bind(g_udp, (SOCKADDR *)&a, sizeof(a));
        }
        EQ(r, 0); EQ(listen(g_tcp, 5), 0);
    }
    CloseHandle(CreateThread(NULL, 0, udp_server, NULL, 0, NULL)); CloseHandle(CreateThread(NULL, 0, tcp_server, NULL, 0, NULL));
    for (i = 0; i < sizeof(t) / sizeof(*t); i++) {
        DWORD t0 = GetTickCount();
        LONG r;
        st = 0xEE;
        r = pDnsValidateServerStatus(&a, t[i].name, &st);
        if (r || st != t[i].st || !bp_vx) INFO(L"  '%s': %d, status %x in %u ms\r\n", t[i].name, r, st, GetTickCount() - t0);
        if (bp_vx) { EQ(r, 0); EQ(st, t[i].st); }       /* (whether Windows' own keeps to our port is not known) */
    }
    if (bp_vx) { EQ(g_asked_tcp, 4); OK(g_asked_udp >= 13); }
    if (bp_vx) {        /* 253 characters are the longest name */
        WCHAR big[260];
        for (i = 0; i < 254; i++) big[i] = i % 64 == 63 ? '.' : 'a';
        big[254] = 0; EQ(pDnsValidateServerStatus(&a, big, &st), 0); EQ(st, 2);
        big[253] = 0; EQ(pDnsValidateServerStatus(&a, big, &st), 0); EQ(st, 0);
    }
    bad = a; bad.sin_addr.s_addr = 0; EQ(pDnsValidateServerStatus(&bad, L"auth.test", &st), 0); EQ(st, 1);
    bad.sin_addr.s_addr = 0xFFFFFFFF; EQ(pDnsValidateServerStatus(&bad, L"auth.test", &st), 0); EQ(st, 1);
    if (bp_vx) { EQ(pDnsValidateServerStatus(NULL, L"auth.test", &st), ERROR_INVALID_PARAMETER); }
    closesocket(g_udp); closesocket(g_tcp);
    if (bp_vx) {        /* nobody listens there now */
        EQ(pDnsValidateServerStatus(&a, L"auth.test", &st), 0); INFO(L"  closed port: status %x\r\n", st); OK(st == 3 || (bp_wine && st == 4));
    }
    WSACleanup();
}

void t_net(void)
{
    t_ethernet();
    t_dns();
}
