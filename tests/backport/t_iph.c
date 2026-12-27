/* t_iph.c - iphlpapi's hints on the connection and its other new functions, and secur32's
 * QueryContextAttributesEx, against what Windows' older functions say. */
#define COBJMACROS
#define SECURITY_WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include "bp.h"
#include <iphlpapi.h>
#include <netioapi.h>
#include <objbase.h>
#include <initguid.h>
#include <netlistmgr.h>
#include <sspi.h>
#define IPH L"iphlpapi.dll"
typedef struct { int level, cost; BOOLEAN approaching, over, roaming; } hint;
static volatile LONG g_calls;
static hint g_hint;
static void *g_ctx;
static void WINAPI changed(void *ctx, hint h) { g_ctx = ctx; g_hint = h; InterlockedIncrement(&g_calls); }
static void WINAPI other(PVOID ctx, PMIB_IPINTERFACE_ROW row, MIB_NOTIFICATION_TYPE t) { }

void t_iph(void)
{
    FN(IPH, GetNetworkConnectivityHint, DWORD, (hint *));
    FN(IPH, GetNetworkConnectivityHintForInterface, DWORD, (ULONG, hint *));
    FN(IPH, NotifyNetworkConnectivityHintChange, DWORD, (void *, void *, BOOLEAN, HANDLE *));
    FN(IPH, CancelMibChangeNotify2, DWORD, (HANDLE));
    FN(IPH, GetDefaultCompartmentId, DWORD, (void));
    FN(IPH, GetIfEntry2Ex, DWORD, (int, PMIB_IF_ROW2));
    FN(IPH, GetTcpStatisticsEx2, DWORD, (void *, DWORD));
    FN(IPH, GetUdpStatisticsEx2, DWORD, (void *, DWORD));
    HMODULE real = LoadLibraryW(IPH);
    ULONG (WINAPI *notify)(ADDRESS_FAMILY, void *, void *, BOOLEAN, HANDLE *) = (void *)GetProcAddress(real, "NotifyIpInterfaceChange");
    DWORD (WINAPI *entry)(PMIB_IF_ROW2) = (void *)GetProcAddress(real, "GetIfEntry2");
    DWORD (WINAPI *tcp)(PMIB_TCPSTATS, DWORD) = (void *)GetProcAddress(real, "GetTcpStatisticsEx");
    DWORD (WINAPI *udp)(PMIB_UDPSTATS, DWORD) = (void *)GetProcAddress(real, "GetUdpStatisticsEx");
    DWORD (WINAPI *best)(DWORD, DWORD *) = (void *)GetProcAddress(real, "GetBestInterface");
    if (pGetNetworkConnectivityHint && pGetNetworkConnectivityHintForInterface) {
        hint h;
        INetworkListManager *m;
        NLM_CONNECTIVITY c = 0;
        DWORD i = 0;
        vx_memset(&h, 0xEE, sizeof(h));
        CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);       /* (the answer does not depend on the thread's COM) */
        EQ(pGetNetworkConnectivityHint(NULL), ERROR_INVALID_PARAMETER);
        EQ(pGetNetworkConnectivityHint(&h), 0);
        OK(h.level >= 0 && h.level <= 5 && h.cost >= 0 && h.cost <= 3 && h.approaching < 2 && h.over < 2 && h.roaming < 2);
        if (CoCreateInstance(&CLSID_NetworkListManager, NULL, CLSCTX_ALL, &IID_INetworkListManager, (void **)&m) == S_OK) {
            INetworkListManager_GetConnectivity(m, &c);
            EQ(h.level, c & (NLM_CONNECTIVITY_IPV4_INTERNET | NLM_CONNECTIVITY_IPV6_INTERNET) ? 3 : c ? 2 : 1);
            INetworkListManager_Release(m);
        }
        CoUninitialize();
        OK(pGetNetworkConnectivityHintForInterface(0x7FFFFFF0, &h) != 0);
        if (!best(0x08080808, &i)) {                          /* the way out, if there is one */
            EQ(pGetNetworkConnectivityHintForInterface(i, &h), 0);
            OK(h.level >= 1 && h.level <= 5);
        }
    }
    if (pNotifyNetworkConnectivityHintChange && pCancelMibChangeNotify2) {
        HANDLE h = NULL, h2 = NULL;
        hint now;
        int i;
        EQ(pNotifyNetworkConnectivityHintChange(NULL, NULL, TRUE, &h), ERROR_INVALID_PARAMETER);
        EQ(pNotifyNetworkConnectivityHintChange((void *)changed, (void *)0x77, TRUE, &h), 0);
        for (i = 0; i < 100 && !g_calls; i++) Sleep(50);
        EQ(g_calls, 1); OK(g_ctx == (void *)0x77);
        pGetNetworkConnectivityHint(&now);
        EQ(g_hint.level, now.level); EQ(g_hint.cost, now.cost);
        EQ(pCancelMibChangeNotify2(h), 0);
        EQ(pNotifyNetworkConnectivityHintChange((void *)changed, NULL, FALSE, &h), 0);
        Sleep(300);
        EQ(pCancelMibChangeNotify2(h), 0);
        EQ(g_calls, 1);
        if (notify && !notify(AF_UNSPEC, (void *)other, NULL, FALSE, &h2)) EQ(pCancelMibChangeNotify2(h2), 0);      /* Windows' own still go to Windows */
    }
    if (pGetDefaultCompartmentId) EQ(pGetDefaultCompartmentId(), 1);
    if (pGetIfEntry2Ex && entry) {
        static MIB_IF_ROW2 a, b;
        DWORD i = 0, e;
        best(0x0100007F, &i);
        a.InterfaceIndex = b.InterfaceIndex = i;
        e = entry(&a);
        EQ(pGetIfEntry2Ex(0, &b), e); EQ(b.InterfaceLuid.Value, a.InterfaceLuid.Value); EQ(b.Mtu, a.Mtu); OK(!lstrcmpW(a.Alias, b.Alias));
        vx_memset(&b, 0, sizeof(b)); b.InterfaceIndex = i;
        EQ(pGetIfEntry2Ex(2, &b), e); EQ(b.InterfaceLuid.Value, a.InterfaceLuid.Value);
        EQ(pGetIfEntry2Ex(9, &b), ERROR_INVALID_PARAMETER); EQ(pGetIfEntry2Ex(0, NULL), ERROR_INVALID_PARAMETER);
    }
    if (pGetTcpStatisticsEx2 && pGetUdpStatisticsEx2) {
        struct { DWORD v[9]; DWORD64 in, out; DWORD l[4]; DWORD end; } t;
        struct { DWORD64 in; DWORD np, err; DWORD64 out; DWORD addrs; DWORD end; } u;
        MIB_TCPSTATS o, o2;
        MIB_UDPSTATS p, p2;
        t.end = u.end = 0xABCD;
        EQ(tcp(&o, AF_INET), 0); EQ(pGetTcpStatisticsEx2(&t, AF_INET), 0); EQ(tcp(&o2, AF_INET), 0);
        EQ(t.v[1], o.dwRtoMin); EQ(t.v[3], o.dwMaxConn); OK(t.v[4] >= o.dwActiveOpens && t.v[4] <= o2.dwActiveOpens);
        OK(t.in >= o.dwInSegs && t.in <= o2.dwInSegs && t.out >= o.dwOutSegs && t.out <= o2.dwOutSegs); OK(t.l[0] >= o.dwRetransSegs && t.l[0] <= o2.dwRetransSegs);
        EQ(t.end, 0xABCD);
        EQ(udp(&p, AF_INET), 0); EQ(pGetUdpStatisticsEx2(&u, AF_INET), 0); EQ(udp(&p2, AF_INET), 0);
        OK(u.in >= p.dwInDatagrams && u.in <= p2.dwInDatagrams && u.out >= p.dwOutDatagrams && u.out <= p2.dwOutDatagrams); EQ(u.end, 0xABCD);
        OK(pGetTcpStatisticsEx2(&t, 99) != 0); EQ(pGetTcpStatisticsEx2(NULL, AF_INET), ERROR_INVALID_PARAMETER);
    }
    {   /* a context of NTLM with itself, as far as its first step */
        HMODULE m = bp_vx ? bp_load(L"netvx.dll") : LoadLibraryW(L"secur32.dll");
        SECURITY_STATUS (WINAPI *ex)(PCtxtHandle, ULONG, void *, ULONG) = m ? (void *)GetProcAddress(m, "QueryContextAttributesExW") : NULL;
        SECURITY_STATUS (WINAPI *exa)(PCtxtHandle, ULONG, void *, ULONG) = m ? (void *)GetProcAddress(m, "QueryContextAttributesExA") : NULL;
        CredHandle cred;
        CtxtHandle ctx;
        TimeStamp ts;
        BYTE room[4096];
        SecBuffer b = { sizeof(room), SECBUFFER_TOKEN, room };
        SecBufferDesc d = { SECBUFFER_VERSION, 1, &b };
        ULONG attr;
        HMODULE s = LoadLibraryW(L"secur32.dll");
        PSecurityFunctionTableW (WINAPI *table)(void) = (void *)GetProcAddress(s, "InitSecurityInterfaceW");
        PSecurityFunctionTableW f = table();
        if (bp_vx) OK(ex && exa);                            /* (these Windows do not have them) */
        if (ex && exa && f->AcquireCredentialsHandleW(NULL, (WCHAR *)L"NTLM", SECPKG_CRED_OUTBOUND, NULL, NULL, NULL, NULL, &cred, &ts) == 0) {
            SECURITY_STATUS st = f->InitializeSecurityContextW(&cred, NULL, NULL, 0, 0, SECURITY_NATIVE_DREP, NULL, 0, &ctx, &d, &attr, &ts);
            if (st == SEC_I_CONTINUE_NEEDED) {
                SecPkgContext_Sizes z1, z2;
                vx_memset(&z1, 0, sizeof(z1)); vx_memset(&z2, 0, sizeof(z2));
                st = f->QueryContextAttributesW(&ctx, SECPKG_ATTR_SIZES, &z1);
                EQ(ex(&ctx, SECPKG_ATTR_SIZES, &z2, sizeof(z2)), st); EQ(z2.cbMaxToken, z1.cbMaxToken);
                EQ(exa(&ctx, SECPKG_ATTR_SIZES, &z2, sizeof(z2)), st);
                OK(ex(&ctx, SECPKG_ATTR_SIZES, &z2, 4) != 0);
                {   /* what a TLS connection has: too small a place is said to be that, before anything is written */
                    static const ULONG kinds[] = { 26 /* endpoint bindings */, 35 /* ALPN */, 0x64 /* the cipher */ };
                    BYTE one[4] = { 0xAA, 0xAA, 0xAA, 0xAA };
                    unsigned q;
                    if (bp_vx) for (q = 0; q < 3; q++) { EQ(ex(&ctx, kinds[q], one, 4), SEC_E_BUFFER_TOO_SMALL); EQ(exa(&ctx, kinds[q], one, 4), SEC_E_BUFFER_TOO_SMALL); }
                }
                f->DeleteSecurityContext(&ctx);
            }
            f->FreeCredentialsHandle(&cred);
        }
    }
}
