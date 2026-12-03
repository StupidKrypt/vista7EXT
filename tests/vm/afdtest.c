/* afdtest: waits for a socket the way Rust's mio, wepoll and others do, through
 * the socket driver itself (\Device\Afd, IOCTL_AFD_POLL), with several ways to
 * open it, and says what each answers. Not connected to anything: a socket
 * that listens on 127.0.0.1 and one that connects to it. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <winternl.h>

#define AFD_POLL 0x00012024
typedef struct { LONGLONG timeout; ULONG n, exclusive; struct { HANDLE h; ULONG events; LONG status; } s[1]; } poll_info;
typedef struct { union { LONG st; PVOID p; }; ULONG_PTR info; } iosb;
typedef struct { ULONG len; HANDLE root; UNICODE_STRING *name; ULONG attr; PVOID sd, qos; } objattr;
typedef LONG (WINAPI *ncf_fn)(HANDLE *, ULONG, objattr *, iosb *, PVOID, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
typedef LONG (WINAPI *ndc_fn)(HANDLE, HANDLE, PVOID, PVOID, iosb *, ULONG, PVOID, ULONG, PVOID, ULONG);

static ndc_fn g_ioctl;

static void ask(const WCHAR *what, HANDLE dev, SOCKET target)
{
    poll_info *p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*p));   /* (never freed: it may still be waited for) */
    iosb *i = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*i));
    HANDLE ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    LONG st;
    p->timeout = 0x7FFFFFFFFFFFFFFFLL;
    p->n = 1;
    p->s[0].h = (HANDLE)target;
    p->s[0].events = 0x104 | 0x1F;                       /* send, receive, connect failed... */
    i->st = 0x103;
    st = g_ioctl(dev, ev, NULL, NULL, i, AFD_POLL, p, sizeof(*p), p, sizeof(*p));
    if (st == 0x103) st = WaitForSingleObject(ev, 3000) ? 0x102 : i->st;
    con_print(L"  %s: 0x%08X, events 0x%X\r\n", what, st, p->s[0].events);
}

int wmain(int argc, WCHAR **argv)
{
    static const struct { ULONG access; const WCHAR *what; } how[] = {
        { SYNCHRONIZE, L"SYNCHRONIZE" }, { SYNCHRONIZE | FILE_READ_DATA, L"+ read" }, { SYNCHRONIZE | FILE_WRITE_DATA, L"+ write" },
        { SYNCHRONIZE | GENERIC_READ | GENERIC_WRITE, L"+ generic read and write" } };
    static const WCHAR *const names[] = { L"\\Device\\Afd\\Mio", L"\\Device\\Afd", L"\\Device\\Afd\\Endpoint" };
    ncf_fn create = (ncf_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtCreateFile");
    WSADATA wd;
    SOCKET ls, c;
    struct sockaddr_in a = { 0 };
    int n = sizeof(a), k, j;
    u_long one = 1;
    g_ioctl = (ndc_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtDeviceIoControlFile");
    WSAStartup(0x202, &wd);
    ls = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, 0, WSA_FLAG_OVERLAPPED);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = 0x0100007F;
    bind(ls, (void *)&a, sizeof(a));
    listen(ls, 5);
    getsockname(ls, (void *)&a, &n);
    c = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, 0, WSA_FLAG_OVERLAPPED);
    ioctlsocket(c, FIONBIO, &one);
    n = connect(c, (void *)&a, sizeof(a));
    con_print(L"connect: %d, error %d\r\n", n, WSAGetLastError());
    Sleep(200);
    for (j = 0; j < 3; j++)
        for (k = 0; k < 4; k++) {
            UNICODE_STRING us;
            objattr oa = { sizeof(oa), NULL, &us, 0, NULL, NULL };
            iosb i;
            HANDLE h = NULL;
            LONG st;
            us.Buffer = (PWSTR)names[j];
            us.Length = (USHORT)(vx_wcslen(names[j]) * 2);
            us.MaximumLength = us.Length;
            st = create(&h, how[k].access, &oa, &i, NULL, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, 1 /* FILE_OPEN */, 0, NULL, 0);
            con_print(L"%s, %s: opened 0x%08X\r\n", names[j], how[k].what, st);
            if (st < 0) continue;
            ask(L"poll the connected socket", h, c);
            {   /* what mio does with it before the first poll */
                HANDLE port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 1);
                DWORD e1 = CreateIoCompletionPort(h, port, 2, 0) ? 0 : GetLastError(), e2;
                e2 = SetFileCompletionNotificationModes(h, FILE_SKIP_SET_EVENT_ON_HANDLE) ? 0 : GetLastError();
                con_print(L"  completion port: error %u, FILE_SKIP_SET_EVENT_ON_HANDLE: error %u\r\n", e1, e2);
            }
        }
    con_print(L"through a socket:\r\n");
    ask(L"through the same socket", (HANDLE)c, c);
    ask(L"through another socket", (HANDLE)ls, c);
    return 0;
}
