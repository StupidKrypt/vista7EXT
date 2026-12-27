/* validate.c - dnsapi: Windows 7's DnsValidateServerStatus and DnsGetProxyInformation, for Vista.
 *
 * DnsValidateServerStatus asks one DNS server for one name, first by UDP, then by TCP, and says what
 * came of it (Microsoft Learn, windns.h: the DNS_VALSVR_ values). DnsQuery takes only
 * IPv4 servers and does not tell the two ways apart, so the question is sent from here (RFC 1035).
 *
 * DnsGetProxyInformation reads the "name resolution policy table", which came with Windows
 * 7. Without rules in it Windows 7 and 8.1 answer as here: the default settings
 * for a name, and no rule for all names. */
#include "../common/vx.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windns.h>
#include <ntsecapi.h>

#if VX_OS < 601
enum { ST_OK, ST_INVALID_ADDR, ST_INVALID_NAME, ST_UNREACHABLE, ST_NO_RESPONSE, ST_NO_AUTH, ST_REFUSED, ST_NO_TCP = 0x10, ST_UNKNOWN = 0xFF };

/* a question for the name's address; 0: no such name can be */
static int question(const WCHAR *name, BYTE *q)
{
    char s[260];
    int n = WideCharToMultiByte(CP_UTF8, 0, name, -1, s, sizeof(s), NULL, NULL) - 1, i, at = 12, len = 12;
    if (n <= 0) return 0;
    if (n > 1 && s[n - 1] == '.') n--;                  /* "name." */
    if (n > 253) return 0;
    vx_memset(q, 0, 12);
    if (!RtlGenRandom(q, 2)) return 0;
    q[2] = 1;                                           /* RD: the server may ask others */
    q[5] = 1;
    if (!(n == 1 && s[0] == '.')) {
        len = at++;
        for (i = 0; i <= n; i++) {
            if (i < n && s[i] != '.') {
                if ((BYTE)s[i] <= ' ') return 0;
                q[at++] = (BYTE)s[i];
                continue;
            }
            if (at - len - 1 < 1 || at - len - 1 > 63) return 0;
            q[len] = (BYTE)(at - len - 1);
            len = at++;
        }
        at = len;
    }
    q[at] = 0;
    q[at + 1] = 0; q[at + 2] = 1;                       /* A */
    q[at + 3] = 0; q[at + 4] = 1;                       /* IN */
    return at + 5;
}

/* the answer to this question? -1: it is not */
static int verdict(const BYTE *q, int nq, const BYTE *a, int na)
{
    int i;
    if (na < nq || a[0] != q[0] || a[1] != q[1] || !(a[2] & 0x80)) return -1;
    for (i = 12; i < nq; i++) {
        BYTE x = q[i], y = a[i];
        if (x >= 'A' && x <= 'Z') x |= 32;
        if (y >= 'A' && y <= 'Z') y |= 32;
        if (x != y) return -1;
    }
    switch (a[3] & 15) {
    case 0:  return (a[2] & 4) || (a[3] & 0x80) ? ST_OK : ST_NO_AUTH;     /* its own name (AA), or it asks others (RA) */
    case 3:  return ST_NO_AUTH;                         /* no such name */
    case 5:  return ST_REFUSED;
    default: return ST_UNKNOWN;
    }
}

static BOOL ready(SOCKET s, BOOL to_write, int ms)
{
    fd_set f, bad;
    struct timeval t;
    FD_ZERO(&f); FD_SET(s, &f);
    FD_ZERO(&bad); FD_SET(s, &bad);
    t.tv_sec = ms / 1000;
    t.tv_usec = ms % 1000 * 1000;
    return select(0, to_write ? NULL : &f, to_write ? &f : NULL, &bad, &t) > 0 && !__WSAFDIsSet(s, &bad);
}

static int by_udp(const SOCKADDR *to, int nto, const BYTE *q, int nq, BYTE *a, int cap)
{
    SOCKET s = socket(to->sa_family, SOCK_DGRAM, IPPROTO_UDP);
    int r = ST_NO_RESPONSE, i, n;
    if (s == INVALID_SOCKET) return ST_UNREACHABLE;
    if (connect(s, to, nto)) r = ST_UNREACHABLE;
    for (i = 0; i < 3 && r == ST_NO_RESPONSE; i++) {
        DWORD t0 = GetTickCount(), wait = 1000u << i, gone;
        if (send(s, (const char *)q, nq, 0) != nq) { r = ST_UNREACHABLE; break; }
        while ((gone = GetTickCount() - t0) < wait && ready(s, FALSE, (int)(wait - gone))) {
            if ((n = recv(s, (char *)a, cap, 0)) < 0 && WSAGetLastError() != WSAEMSGSIZE) { r = ST_UNREACHABLE; break; }       /* "no such port" came back */
            if ((n = verdict(q, nq, a, n < 0 ? cap : n)) >= 0) { r = n; break; }
        }
    }
    closesocket(s);
    return r;
}

static BOOL take(SOCKET s, BYTE *b, int n)
{
    DWORD t0 = GetTickCount(), gone;                    /* (5 s for all of it, not for each piece) */
    int got;
    for (; n; b += got, n -= got) if ((gone = GetTickCount() - t0) >= 5000 || !ready(s, FALSE, (int)(5000 - gone)) || (got = recv(s, (char *)b, n, 0)) <= 0) return FALSE;
    return TRUE;
}

static BOOL by_tcp(const SOCKADDR *to, int nto, const BYTE *q, int nq, BYTE *a, int cap)
{
    SOCKET s = socket(to->sa_family, SOCK_STREAM, IPPROTO_TCP);
    u_long nb = 1;
    BYTE h[2];
    int n;
    BOOL ok = FALSE;
    if (s == INVALID_SOCKET) return FALSE;
    a[0] = (BYTE)(nq >> 8);                             /* (the longest name's question is 271 bytes) */
    a[1] = (BYTE)nq;
    vx_memcpy(a + 2, q, nq);
    if (!ioctlsocket(s, FIONBIO, &nb) && (!connect(s, to, nto) || WSAGetLastError() == WSAEWOULDBLOCK) && ready(s, TRUE, 5000) &&
        send(s, (const char *)a, nq + 2, 0) == nq + 2 && take(s, h, 2)) {
        n = h[0] << 8 | h[1];
        ok = take(s, a, n < cap ? n : cap) && verdict(q, nq, a, n < cap ? n : cap) == ST_OK;
    }
    closesocket(s);
    return ok;
}

VX_EXPORT DNS_STATUS WINAPI vx_DnsValidateServerStatus(SOCKADDR *server, PCWSTR name, DWORD *status)
{
    SOCKADDR_STORAGE to;
    WSADATA wd;
    BYTE *b;
    const BYTE *ip;
    int nto, nq, st, i;
    VX_TRACE("DnsValidateServerStatus");
    if (!server || !name || !status) return ERROR_INVALID_PARAMETER;
    *status = ST_INVALID_ADDR;
    vx_memset(&to, 0, sizeof(to));
    if (server->sa_family == AF_INET) {
        ip = (const BYTE *)&((SOCKADDR_IN *)server)->sin_addr;
        if (!ip[0] || ip[0] >= 224) return 0;           /* no one, or many */
        nto = sizeof(SOCKADDR_IN);
    } else if (server->sa_family == AF_INET6) {
        ip = (const BYTE *)&((SOCKADDR_IN6 *)server)->sin6_addr;
        for (i = 0; i < 16 && !ip[i]; i++) ;
        if (i == 16 || ip[0] == 0xFF) return 0;
        nto = sizeof(SOCKADDR_IN6);
    } else return 0;
    vx_memcpy(&to, server, nto);
    if (!((SOCKADDR_IN *)&to)->sin_port) ((SOCKADDR_IN *)&to)->sin_port = 53 << 8;      /* (the same place for IPv6) */
    if (!(b = LocalAlloc(LPTR, 300 + 4096))) return ERROR_NOT_ENOUGH_MEMORY;
    if (!(nq = question(name, b))) *status = ST_INVALID_NAME;
    else if (WSAStartup(MAKEWORD(2, 2), &wd)) *status = ST_UNKNOWN;
    else {
        st = by_udp((SOCKADDR *)&to, nto, b, nq, b + 300, 4096);
        if (st == ST_OK && !by_tcp((SOCKADDR *)&to, nto, b, nq, b + 300, 4096)) st = ST_NO_TCP;
        *status = st;
        WSACleanup();
    }
    LocalFree(b);
    return 0;
}

typedef struct { ULONG version; int type; PWSTR name; } proxy_info;     /* DNS_PROXY_INFORMATION */
enum { PROXY_DEFAULT_SETTINGS = 1, PROXY_DOES_NOT_EXIST = 3 };

VX_EXPORT DWORD WINAPI vx_DnsGetProxyInformation(PCWSTR host, proxy_info *info, proxy_info *all, void *done, void *ctx)
{
    VX_TRACE("DnsGetProxyInformation");
    if (!host || !info || info->version != 1 || (all && all->version != 1)) return ERROR_INVALID_PARAMETER;
    info->type = PROXY_DEFAULT_SETTINGS;
    info->name = NULL;
    if (all) { all->type = PROXY_DOES_NOT_EXIST; all->name = NULL; }
    return 0;
}

VX_EXPORT void WINAPI vx_DnsFreeProxyName(PWSTR name) { if (name) LocalFree(name); }
#endif
