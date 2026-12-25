/* ws_int.h - WebSockets of WinHTTP for Vista and 7 (Windows 8 brought them).
 *
 * Windows' own connection cannot be used: Vista's WinHTTP takes an answer "101"
 * for one that more will follow and waits, and 7's sends "Connection: Keep-Alive"
 * whatever the program asked for (seen on both). So a request that the program
 * marks with WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET is made here, over a
 * connection of our own: wsnet.c the connection (sockets, proxy, TLS by way of
 * SSPI, the certificate), wsreq.c the request and its answer, wsock.c the
 * WebSocket. The program's handle stays Windows' own: it keeps headers and
 * options, and all other requests go to Windows as before. */
#ifndef VX_WS_INT_H
#define VX_WS_INT_H
#define SECURITY_WIN32
#include "../common/vx.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <sspi.h>
#include <schannel.h>
#include "../websockvx/wsframe.h"

#define ERR_TIMEOUT  ERROR_WINHTTP_TIMEOUT
#define ERR_CONN     ERROR_WINHTTP_CONNECTION_ERROR
#define ERR_ANSWER   ERROR_WINHTTP_INVALID_SERVER_RESPONSE
#define ERR_STATE    ERROR_WINHTTP_INCORRECT_HANDLE_STATE
#define ERR_TYPE     ERROR_WINHTTP_INCORRECT_HANDLE_TYPE
#define ERR_CANCEL   ERROR_WINHTTP_OPERATION_CANCELLED

void *ws_alloc(SIZE_T n);               /* zeroed */
void ws_free(void *p);
WCHAR *ws_dup(const WCHAR *s);
static inline int ws_cmp(const void *a, const void *b, SIZE_T n)
{
    const BYTE *x = a, *y = b;
    for (; n; n--, x++, y++) if (*x != *y) return *x < *y ? -1 : 1;
    return 0;
}
static inline void ws_move(void *to, const void *from, SIZE_T n)          /* they may overlap, <to> first */
{
    BYTE *t = to;
    const BYTE *f = from;
    while (n--) *t++ = *f++;
}

/* ---- what the program set on a handle and Windows does not give back (winhtvx.c) ---- */
typedef struct note {
    struct note *next;
    HINTERNET h;
    WINHTTP_STATUS_CALLBACK cb;
    DWORD cbflags;
    BYTE has_cb, async, sent, has_policy, has_proto, has_proxy, has_cert;
    DWORD disable, enable, policy, proto;         /* options 63, 79, 88, 84 */
    DWORD room_in, room_out;                      /* 122, 123 (0: not set) */
    PCCERT_CONTEXT cert;                          /* 47 */
    WINHTTP_PROXY_INFO proxy;                     /* 38 */
    WCHAR *user[2], *pass[2];                     /* WinHttpSetCredentials, Basic: of the server, of the proxy */
} note;
/* a copy of one field: FALSE when the handle has no note */
BOOL note_read(HINTERNET h, void (*take)(const note *n, void *to), void *to);
HINTERNET ws_parent(HINTERNET h);

/* ---- wsnet.c ------------------------------------------------------------------- */
typedef struct conn {
    SOCKET s;
    HANDLE stop;                        /* set: everything that waits on this connection ends */
    HANDLE rev, wev;                    /* the ends of one read and one write */
    BOOL tls, eof;
    CredHandle cred;
    CtxtHandle ctx;
    BOOL has_cred, has_ctx;
    SecPkgContext_StreamSizes sz;
    PCCERT_CONTEXT cert;                /* the server's */
    BYTE *enc; DWORD enc_n, enc_room;   /* came in, not yet decrypted */
    BYTE *plain; DWORD plain_n;         /* decrypted (inside enc), not yet taken */
    BYTE *extra; DWORD extra_n;         /* what lies behind it */
    BYTE *back; DWORD back_at, back_n;  /* read too far, given back */
    DWORD secure;                       /* what was wrong with the certificate (WINHTTP_CALLBACK_STATUS_FLAG_...) */
    DWORD send_ms, recv_ms;             /* 0xFFFFFFFF: without end */
    SOCKADDR_STORAGE local, remote;
} conn;
typedef struct { DWORD ignore, proto; PCCERT_CONTEXT client; BOOL revocation; } tls_how;

conn *conn_new(void);
void conn_free(conn *c);
static inline void conn_stop(conn *c) { SetEvent(c->stop); if (c->s != INVALID_SOCKET) shutdown(c->s, SD_BOTH); }
static inline BOOL conn_stopped(conn *c) { return WaitForSingleObject(c->stop, 0) == WAIT_OBJECT_0; }
typedef void (*conn_tell)(void *who, DWORD status, const WCHAR *text);
DWORD conn_open(conn *c, const WCHAR *host, INTERNET_PORT port, DWORD ms, conn_tell tell, void *who);       /* 0 or an error */
DWORD conn_tls(conn *c, const WCHAR *host, const tls_how *how);
DWORD conn_read(conn *c, void *buf, DWORD n, DWORD *got);           /* got 0: the other side has ended */
BOOL conn_unread(conn *c, const void *buf, DWORD n);
DWORD conn_piece(const conn *c);                                    /* how much one conn_seal takes at most */
DWORD conn_room(const conn *c);                                     /* and the room it needs */
/* n bytes that lie at out + conn_front(c) become what goes over the wire, at out */
DWORD conn_front(const conn *c);
DWORD conn_seal(conn *c, BYTE *out, DWORD n, DWORD *len);
DWORD conn_try(conn *c, const BYTE *p, DWORD n, DWORD *sent);       /* sent 0: not now */
DWORD conn_send(conn *c, const BYTE *p, DWORD n, DWORD *sent);      /* waits */
DWORD conn_write(conn *c, const void *p, DWORD n);                  /* all of it, sealed */
void conn_bye(conn *c);                                             /* no more will be sent */

/* ---- wsreq.c: a marked request (the functions say FALSE when the handle is not one) ---- */
BOOL req_mark(HINTERNET h);                                         /* option 114; sets the last error */
BOOL req_send(HINTERNET h, LPCWSTR headers, DWORD hlen, DWORD total, DWORD_PTR ctx, BOOL *ret);
BOOL req_receive(HINTERNET h, BOOL *ret);
BOOL req_query(HINTERNET h, DWORD what, LPCWSTR name, LPVOID buf, LPDWORD len, LPDWORD index, BOOL *ret);
BOOL req_available(HINTERNET h, LPDWORD n, BOOL *ret);
BOOL req_read(HINTERNET h, LPVOID buf, DWORD n, LPDWORD got, BOOL *ret);
BOOL req_schemes(HINTERNET h, LPDWORD all, LPDWORD first, LPDWORD target, BOOL *ret);
BOOL req_option(HINTERNET h, DWORD option, LPVOID buf, LPDWORD len, BOOL *ret);
BOOL req_is(HINTERNET h);
BOOL req_close(HINTERNET h, BOOL *ret);
/* the connection behind an answer 101 (it is the caller's then), and whom to call; or an error */
typedef struct { conn *c; BOOL async; WINHTTP_STATUS_CALLBACK cb; DWORD cbflags; } taken;
DWORD req_take(HINTERNET h, taken *t);

/* ---- wsock.c ------------------------------------------------------------------- */
HINTERNET sock_new(taken *t, DWORD_PTR ctx);
BOOL sock_is(HINTERNET h);
BOOL sock_set(HINTERNET h, DWORD option, LPVOID buf, DWORD len, BOOL *ret);
BOOL sock_get(HINTERNET h, DWORD option, LPVOID buf, LPDWORD len, BOOL *ret);
BOOL sock_callback(HINTERNET h, WINHTTP_STATUS_CALLBACK cb, DWORD flags, WINHTTP_STATUS_CALLBACK *old);
BOOL sock_close(HINTERNET h);
#endif
