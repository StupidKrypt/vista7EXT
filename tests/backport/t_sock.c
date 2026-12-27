/* ws2_32: sockets with a file name for an address (AF_UNIX), Windows 10's; on these Windows VistaExt makes
 * them out of a TCP connection inside the PC (src/ws2vx/ws2vx.c). Nobody else may get into one: a stranger
 * who finds the TCP port is turned away, and the program never sees them. */
#include "bp.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#define ws L"ws2_32.dll"
typedef struct { unsigned short af; char path[108]; } un_t;

static FARPROC w32(const char *n) { return GetProcAddress(GetModuleHandleW(ws), n); }

/* the port behind a listening socket: Windows' own function says it, as netstat would */
static USHORT port_of(SOCKET s)
{
    struct sockaddr_in in;
    int n = sizeof(in);
    int (WINAPI *name)(SOCKET, struct sockaddr *, int *) = (void *)w32("getsockname");
    in.sin_port = 0;
    name(s, (struct sockaddr *)&in, &n);
    return in.sin_port;
}

static SOCKET stranger(USHORT port)
{
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in in;
    vx_memset(&in, 0, sizeof(in));
    in.sin_family = AF_INET;
    in.sin_addr.s_addr = htonl(0x7F000001);
    in.sin_port = port;
    if (connect(s, (struct sockaddr *)&in, sizeof(in))) { closesocket(s); return INVALID_SOCKET; }
    return s;
}

/* the other side was closed on: recv says 0 or an error within two seconds */
static BOOL shut(SOCKET s)
{
    char c;
    DWORD ms = 2000;
    int r;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char *)&ms, sizeof(ms));
    r = recv(s, &c, 1, 0);
    return r == 0 || (r < 0 && WSAGetLastError() != WSAETIMEDOUT);
}

/* MSG_PUSH_IMMEDIATE (0x20), a hint Vista refuses with WSAEOPNOTSUPP and Windows 7 takes (measured on both): Bun reads
 * nothing with it to see whether a new connection stands, and gave up every one (opencode, 2026-12-25). It takes recv from
 * wsock32.dll, by number and on demand. */
static void t_push(void)
{
    FN(ws, recv, int, (SOCKET, char *, int, int));
    FN(ws, WSARecv, int, (SOCKET, WSABUF *, DWORD, DWORD *, DWORD *, WSAOVERLAPPED *, void *));
    FARPROC (WINAPI *gpa)(HMODULE, LPCSTR) = (void *)bp_get(k32, "GetProcAddress");
    int (WINAPI *old)(SOCKET, char *, int, int) = (void *)gpa(LoadLibraryW(L"wsock32.dll"), (LPCSTR)16);
    SOCKET l, c, d;
    struct sockaddr_in in;
    int n = sizeof(in), i;
    u_long on = 1;
    char b[8];
    WSABUF w = { sizeof(b), b };
    DWORD got = 0, fl = 0x20;
    if (!bp_vx && bp_os() < 601) { INFO(L"  info  Vista's own refuses MSG_PUSH_IMMEDIATE\r\n"); return; }
    vx_memset(&in, 0, sizeof(in));
    in.sin_family = AF_INET;
    in.sin_addr.s_addr = htonl(0x7F000001);
    l = socket(AF_INET, SOCK_STREAM, 0);
    bind(l, (struct sockaddr *)&in, sizeof(in)); listen(l, 1); getsockname(l, (struct sockaddr *)&in, &n);
    c = stranger(in.sin_port);
    d = accept(l, NULL, NULL);
    ioctlsocket(c, FIONBIO, &on);
    EQ(precv(c, NULL, 0, 0x20), SOCKET_ERROR); EQ(WSAGetLastError(), WSAEWOULDBLOCK);
    EQ(pWSARecv(c, &w, 1, &got, &fl, NULL, NULL), SOCKET_ERROR); EQ(WSAGetLastError(), WSAEWOULDBLOCK);
    OK(old != NULL);
    if (old) { EQ(old(c, NULL, 0, 0x20), SOCKET_ERROR); EQ(WSAGetLastError(), WSAEWOULDBLOCK); }
    send(d, "abcdef", 6, 0);
    for (i = 0; i < 100 && precv(c, b, 1, MSG_PEEK) != 1; i++) Sleep(10);
    EQ(precv(c, b, 2, 0x20 | MSG_PEEK), 2); EQ(b[0], 'a');              /* the other flags still count */
    EQ(precv(c, b, 2, 0x20), 2); EQ(b[1], 'b');
    if (old) { EQ(old(c, b, 2, 0x20), 2); EQ(b[1], 'd'); }
    fl = 0x20; w.len = 2;
    EQ(pWSARecv(c, &w, 1, &got, &fl, NULL, NULL), 0); EQ(got, 2); EQ(b[1], 'f');
    if (!bp_wine) { EQ(precv(c, b, 1, 0x40), SOCKET_ERROR); EQ(WSAGetLastError(), WSAEOPNOTSUPP); }     /* a flag nobody knows stays refused */
    closesocket(d); closesocket(c); closesocket(l);
}

void t_sock(void)
{
    FN(ws, socket, SOCKET, (int, int, int));
    FN(ws, bind, int, (SOCKET, const void *, int));
    FN(ws, connect, int, (SOCKET, const void *, int));
    FN(ws, accept, SOCKET, (SOCKET, void *, int *));
    FN(ws, setsockopt, int, (SOCKET, int, int, const char *, int));
    FN(ws, closesocket, int, (SOCKET));
    FN(ws, getpeername, int, (SOCKET, void *, int *));
    FN(ws, getsockname, int, (SOCKET, void *, int *));
    WSADATA wd;
    un_t a, b;
    WCHAR file[MAX_PATH];
    SOCKET l, c, d, x, y;
    USHORT port;
    u_long on = 1;
    int n, i;
    char buf[8];
    WSAStartup(0x202, &wd);
    t_push();
    l = psocket(1, SOCK_STREAM, 0);
    if (l == INVALID_SOCKET) { INFO(L"  no AF_UNIX here (%d)\r\n", WSAGetLastError()); return; }
    vx_memset(&a, 0, sizeof(a));
    a.af = 1;
    vx_wcscpyn(file, bp_tmp, MAX_PATH);
    vx_wcscatn(file, L"s.sock", MAX_PATH);
    WideCharToMultiByte(CP_UTF8, 0, file, -1, a.path, sizeof(a.path), NULL, NULL);
    DeleteFileW(file);
    EQ(pbind(l, &a, sizeof(a)), 0);
    EQ(listen(l, 8), 0);
    OK(GetFileAttributesW(file) != INVALID_FILE_ATTRIBUTES);
    y = psocket(1, SOCK_STREAM, 0);
    EQ(pbind(y, &a, sizeof(a)), SOCKET_ERROR); EQ(WSAGetLastError(), WSAEADDRINUSE);
    pclosesocket(y);

    /* who is at the other end: nobody yet; then the listener's file */
    c = psocket(1, SOCK_STREAM, 0);
    n = sizeof(b);
    EQ(pgetpeername(c, &b, &n), SOCKET_ERROR); EQ(WSAGetLastError(), WSAENOTCONN);
    EQ(pconnect(c, &a, sizeof(a)), 0);
    d = paccept(l, NULL, NULL);
    vx_memset(&b, 0, sizeof(b)); n = sizeof(b);
    EQ(pgetpeername(c, &b, &n), 0); EQ(b.af, 1);
    n = 4;
    EQ(pgetsockname(l, &b, &n), SOCKET_ERROR); EQ(WSAGetLastError(), WSAEFAULT);
    pclosesocket(c); pclosesocket(d);

    /* its own people: twice, and one who has said all and gone before the door is opened */
    for (i = 0; i < 2; i++) {
        c = psocket(1, SOCK_STREAM, 0);
        EQ(pconnect(c, &a, sizeof(a)), 0);
        n = sizeof(b); b.af = 9;
        d = paccept(l, &b, &n);
        OK(d != INVALID_SOCKET); EQ(b.af, 1);
        EQ(send(c, "hello", 5, 0), 5); EQ(recv(d, buf, 5, MSG_WAITALL), 5); OK(buf[0] == 'h' && buf[4] == 'o');
        EQ(send(d, "yes", 3, 0), 3); EQ(recv(c, buf, 3, MSG_WAITALL), 3); EQ(buf[0], 'y');
        pclosesocket(c); pclosesocket(d);
    }
    c = psocket(1, SOCK_STREAM, 0);
    EQ(pconnect(c, &a, sizeof(a)), 0);
    EQ(send(c, "bye", 3, 0), 3);
    pclosesocket(c);
    d = paccept(l, NULL, NULL);
    OK(d != INVALID_SOCKET); EQ(recv(d, buf, 3, MSG_WAITALL), 3); EQ(buf[0], 'b');
    pclosesocket(d);

    /* a listener by a name without a folder: it is found after the program has changed its folder too */
    {
        un_t rel, abs;
        WCHAR was[MAX_PATH], f2[MAX_PATH], win[MAX_PATH];
        SOCKET l2 = psocket(1, SOCK_STREAM, 0);
        GetCurrentDirectoryW(MAX_PATH, was); GetWindowsDirectoryW(win, MAX_PATH);
        vx_memset(&rel, 0, sizeof(rel)); vx_memset(&abs, 0, sizeof(abs)); rel.af = abs.af = 1;
        vx_memcpy(rel.path, "rel.sock", 9);
        vx_wcscpyn(f2, bp_tmp, MAX_PATH); vx_wcscatn(f2, L"rel.sock", MAX_PATH);
        WideCharToMultiByte(CP_UTF8, 0, f2, -1, abs.path, sizeof(abs.path), NULL, NULL);
        DeleteFileW(f2);
        SetCurrentDirectoryW(bp_tmp);
        EQ(pbind(l2, &rel, sizeof(rel)), 0); EQ(listen(l2, 8), 0);
        SetCurrentDirectoryW(win);
        c = psocket(1, SOCK_STREAM, 0);
        EQ(pconnect(c, &abs, sizeof(abs)), 0);
        on = 1; ioctlsocket(l2, FIONBIO, &on); Sleep(50);
        d = paccept(l2, NULL, NULL);
        OK(d != INVALID_SOCKET);
        pclosesocket(d); pclosesocket(c); pclosesocket(l2);
        SetCurrentDirectoryW(was); DeleteFileW(f2);
    }
    if (!bp_vx) { INFO(L"  (Windows' own: no TCP port to look for)\r\n"); goto done; }
    port = port_of(l);
    OK(port != 0);
    /* a stranger first, then a friend: only the friend comes in */
    x = stranger(port);
    OK(x != INVALID_SOCKET);
    c = psocket(1, SOCK_STREAM, 0);
    EQ(pconnect(c, &a, sizeof(a)), 0);
    EQ(send(c, "me", 2, 0), 2); send(x, "no", 2, 0);
    d = paccept(l, NULL, NULL);
    OK(d != INVALID_SOCKET); EQ(recv(d, buf, 2, MSG_WAITALL), 2); EQ(buf[0], 'm');
    OK(shut(x));
    pclosesocket(c); pclosesocket(d); closesocket(x);
    /* a stranger alone, the program does not wait: nobody is there */
    ioctlsocket(l, FIONBIO, &on);
    x = stranger(port);
    Sleep(50);
    EQ(paccept(l, NULL, NULL), INVALID_SOCKET); EQ(WSAGetLastError(), WSAEWOULDBLOCK);
    OK(shut(x));
    closesocket(x);
    /* and by AcceptEx, as Go programs do it: the last step fails for a stranger */
    on = 0;
    ioctlsocket(l, FIONBIO, &on);
    for (i = 0; i < 2; i++) {
        GUID g = WSAID_ACCEPTEX;
        LPFN_ACCEPTEX ax = NULL;
        DWORD got = 0;
        char ad[2 * (sizeof(struct sockaddr_storage) + 16)];
        OVERLAPPED ov;
        int r, e;
        WSAIoctl(l, SIO_GET_EXTENSION_FUNCTION_POINTER, &g, sizeof(g), &ax, sizeof(ax), &got, NULL, NULL);
        if (!ax) { OK(ax != NULL); break; }
        d = psocket(1, SOCK_STREAM, 0);
        vx_memset(&ov, 0, sizeof(ov));
        ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
        r = ax(l, d, ad, 0, sizeof(struct sockaddr_storage) + 16, sizeof(struct sockaddr_storage) + 16, &got, &ov);
        OK(r || WSAGetLastError() == WSA_IO_PENDING);
        c = INVALID_SOCKET; x = INVALID_SOCKET;
        if (i) x = stranger(port);
        else { c = psocket(1, SOCK_STREAM, 0); EQ(pconnect(c, &a, sizeof(a)), 0); }
        EQ(WaitForSingleObject(ov.hEvent, 3000), 0);
        r = psetsockopt(d, SOL_SOCKET, SO_UPDATE_ACCEPT_CONTEXT, (char *)&l, sizeof(l));
        e = WSAGetLastError();
        if (i) { EQ(r, SOCKET_ERROR); EQ(e, WSAECONNABORTED); } else EQ(r, 0);
        CloseHandle(ov.hEvent);
        pclosesocket(d); if (c != INVALID_SOCKET) pclosesocket(c); if (x != INVALID_SOCKET) closesocket(x);
    }
    /* the program ended without removing the file, and somebody else has its port now: no connection */
    x = socket(AF_INET, SOCK_STREAM, 0);
    {
        HANDLE h = CreateFileW(file, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        DWORD put, other = 4;                                   /* (another program's number: Windows' own process) */
        SetFilePointer(h, 8, NULL, FILE_BEGIN);
        OK(WriteFile(h, &other, 4, &put, NULL));
        CloseHandle(h);
        EQ(pconnect(c = psocket(1, SOCK_STREAM, 0), &a, sizeof(a)), SOCKET_ERROR); EQ(WSAGetLastError(), WSAECONNREFUSED);
        pclosesocket(c);
    }
    closesocket(x);
done:
    pclosesocket(l);
    DeleteFileW(file);
    /* no file, no connection */
    c = psocket(1, SOCK_STREAM, 0);
    EQ(pconnect(c, &a, sizeof(a)), SOCKET_ERROR); EQ(WSAGetLastError(), WSAECONNREFUSED);
    pclosesocket(c);
}
