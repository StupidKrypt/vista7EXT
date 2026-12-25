/* t_ws.c - websocket.dll: the WebSocket protocol without a network.
 * What is expected was read off the websocket.dll of Windows 8, 10 and 11 (all
 * three answer alike); RFC 6455 has the frames of its own examples (5.7). */
#include "bp.h"

typedef struct { char *name; ULONG nname; char *value; ULONG nvalue; } HDR;
typedef struct { ULONG type; void *v; ULONG n; } PROP;
typedef union { struct { BYTE *p; ULONG n; } d; struct { BYTE *p; ULONG n; USHORT st; } c; } BUF;
typedef void *WSH;
#define OPERATION ((HRESULT)0x83760001)
#define FORMAT    ((HRESULT)0x83760002)
#define STATE     ((HRESULT)0x8000000E)
#define BAD       E_INVALIDARG
#define FNS X(HRESULT, WebSocketCreateClientHandle, (PROP *, ULONG, WSH *)) X(HRESULT, WebSocketCreateServerHandle, (PROP *, ULONG, WSH *)) \
    X(HRESULT, WebSocketBeginClientHandshake, (WSH, const char **, ULONG, const char **, ULONG, HDR *, ULONG, HDR **, ULONG *)) \
    X(HRESULT, WebSocketEndClientHandshake, (WSH, HDR *, ULONG, ULONG *, ULONG *, ULONG *)) \
    X(HRESULT, WebSocketBeginServerHandshake, (WSH, const char *, const char **, ULONG, HDR *, ULONG, HDR **, ULONG *)) \
    X(HRESULT, WebSocketEndServerHandshake, (WSH)) X(HRESULT, WebSocketSend, (WSH, ULONG, BUF *, void *)) X(HRESULT, WebSocketReceive, (WSH, BUF *, void *)) \
    X(HRESULT, WebSocketGetAction, (WSH, ULONG, BUF *, ULONG *, ULONG *, ULONG *, void **, void **)) X(void, WebSocketCompleteAction, (WSH, void *, ULONG)) \
    X(void, WebSocketAbortHandle, (WSH)) X(void, WebSocketDeleteHandle, (WSH)) X(HRESULT, WebSocketGetGlobalProperty, (ULONG, void *, ULONG *))
#define X(r, n, a) typedef r (WINAPI *n##_t) a; static n##_t n;
FNS
#undef X
static BYTE big[70000];

static HDR H(const char *n, const char *v) { HDR h; h.name = (char *)n; h.nname = (ULONG)vx_strlen(n); h.value = (char *)v; h.nvalue = (ULONG)vx_strlen(v); return h; }
static BOOL same(const void *a, const void *b, SIZE_T n) { while (n--) if (((const BYTE *)a)[n] != ((const BYTE *)b)[n]) return FALSE; return TRUE; }
static BOOL is(HDR *h, const char *n, const char *v)
{
    return h->nname == vx_strlen(n) && same(h->name, n, h->nname) && (!v || (h->nvalue == vx_strlen(v) && same(h->value, v, h->nvalue)));
}

/* a pair after the handshake: the one asked for is returned */
static WSH pair(BOOL server, PROP *p, ULONG np)
{
    WSH c = NULL, s = NULL;
    HDR *a = NULL, *r = NULL, q[8];
    ULONG n = 0, m = 0, i;
    EQ(WebSocketCreateClientHandle(server ? NULL : p, server ? 0 : np, &c), S_OK);
    EQ(WebSocketCreateServerHandle(server ? p : NULL, server ? np : 0, &s), S_OK);
    q[0] = H("Host", "x");
    EQ(WebSocketBeginClientHandshake(c, NULL, 0, NULL, 0, q, 1, &a, &n), S_OK);
    for (i = 0; i < n && i < 7; i++) q[i + 1] = a[i];
    EQ(WebSocketBeginServerHandshake(s, NULL, NULL, 0, q, n + 1, &r, &m), S_OK);
    EQ(WebSocketEndClientHandshake(c, r, m, NULL, NULL, NULL), S_OK);
    EQ(WebSocketEndServerHandshake(s), S_OK);
    WebSocketDeleteHandle(server ? c : s);
    return server ? s : c;
}

/* the next answer: what it was is in g */
static struct { HRESULT hr; ULONG act, type, n; void *app, *ctx; BUF b[4]; } g;
static ULONG next(WSH h, ULONG queues, ULONG room)
{
    g.act = g.type = 99; g.n = room; g.app = (void *)0x77; g.ctx = NULL;
    vx_memset(g.b, 0, sizeof(g.b));
    g.hr = WebSocketGetAction(h, queues, g.b, &g.n, &g.act, &g.type, &g.app, &g.ctx);
    return g.act;
}
static void done(WSH h, ULONG n) { WebSocketCompleteAction(h, g.ctx, n); }

/* all that is sent, unmasked: a client's frame is made readable here */
static BYTE wire[80000];
static ULONG g_wire;
static void flush(WSH h, void *app)
{
    ULONG i, k;
    g_wire = 0;
    for (k = 0; k < 60 && next(h, 1, 4) == 1; k++) {
        ULONG n = 0;
        EQ(g.app, app);
        for (i = 0; i < g.n; i++) { vx_memcpy(wire + g_wire, g.b[i].d.p, g.b[i].d.n); g_wire += g.b[i].d.n; n += g.b[i].d.n; }
        done(h, n);
    }
    EQ(g.hr, S_OK); EQ(g.act, 2); EQ(g.type, 0); EQ(g.n, 0); EQ(g.app, app);
    done(h, 0);
    EQ(next(h, 1, 4), 0); EQ(g.app, 0x77); EQ(g.ctx, 0);
}
/* one frame in wire[]: its first byte and data (from *data on); FALSE: something is wrong with it */
static BOOL frame(BYTE first, BOOL masked, ULONG64 len, BYTE **data)
{
    ULONG at = 2, i;
    ULONG64 n = wire[1] & 127;
    BYTE *mask;
    if (g_wire < 2 || wire[0] != first || (wire[1] >> 7) != masked) return FALSE;
    if (n == 126) { n = wire[2] << 8 | wire[3]; at = 4; if (n < 126) return FALSE; }
    else if (n == 127) { for (n = 0; at < 10; at++) n = n << 8 | wire[at]; if (n < 65536) return FALSE; }
    mask = wire + at;
    if (masked) at += 4;
    if (n != len || g_wire != at + n) return FALSE;
    for (i = 0; masked && i < n; i++) wire[at + i] ^= mask[i & 3];
    *data = wire + at;
    return TRUE;
}
static HRESULT send(WSH h, ULONG type, const void *p, ULONG n, void *app) { BUF b; b.d.p = (BYTE *)p; b.d.n = n; return WebSocketSend(h, type, &b, app); }
static HRESULT close_(WSH h, USHORT st, const void *p, ULONG n) { BUF b; b.c.p = (BYTE *)p; b.c.n = n; b.c.st = st; return WebSocketSend(h, 0x80000004, &b, (void *)5); }

/* gives bytes from "the network" to the read that is asked for */
static void feed(WSH h, const void *p, ULONG n)
{
    EQ(next(h, 2, 4), 3); EQ(g.hr, S_OK); EQ(g.type, 0); EQ(g.n, 1);
    OK(g.b[0].d.p && g.b[0].d.n >= n);
    if (g.act != 3 || g.b[0].d.n < n) return;
    vx_memcpy(g.b[0].d.p, p, n);
    done(h, n);
}
static void got(WSH h, ULONG type, const void *p, ULONG n, void *app, int line)
{
    next(h, 2, 4);
    bp_check(g.hr == S_OK && g.act == 4 && g.type == type && g.n == 1 && g.app == app && g.b[0].d.n == n && same(g.b[0].d.p, p, n), "what came is right", line, g.hr ? g.hr : g.type);
    done(h, 0);
}
#define GOT(h, type, s, app) got(h, type, s, sizeof(s) - 1, (void *)(app), __LINE__)
#define NOTHING(h) EQ(next(h, 3, 4), 0)

/* a client gets these bytes: the first receive must fail with this, and all later ones with STATE */
static void refused(const char *p, ULONG n, HRESULT want, int line)
{
    WSH h = pair(FALSE, NULL, 0);
    EQ(WebSocketReceive(h, NULL, (void *)1), S_OK);
    feed(h, p, n);
    next(h, 2, 4);
    bp_check(g.hr == want && g.act == 4 && g.n == 0 && g.app == (void *)1 && !g.ctx, "is refused", line, g.hr);
    NOTHING(h);
    EQ(WebSocketReceive(h, NULL, (void *)2), S_OK);
    next(h, 2, 4);
    EQ(g.hr, STATE);
    NOTHING(h);
    WebSocketDeleteHandle(h);
}
#define REFUSED(s) refused(s, sizeof(s) - 1, FORMAT, __LINE__)

static void handles(void)
{
    static BYTE mem[9000] __attribute__((aligned(8)));
    BYTE *at = mem;
    ULONG v = 256, z = 16, i, w[4] = { 0 };
    WSH h = NULL;
    PROP p;
    EQ(WebSocketCreateClientHandle(NULL, 1, &h), BAD);
#define TRY(srv, t, val, size, want) do { p.type = t; p.v = val; p.n = size; h = NULL; \
        EQ(srv ? WebSocketCreateServerHandle(&p, 1, &h) : WebSocketCreateClientHandle(&p, 1, &h), want); if (h) WebSocketDeleteHandle(h); } while (0)
    TRY(0, 0, &v, 4, S_OK);
    TRY(0, 0, &v, 8, BAD);
    v = 255; TRY(0, 0, &v, 4, BAD);
    v = 100; TRY(0, 1, &v, 4, S_OK);
    v = 16; TRY(1, 1, &v, 4, S_OK);
    v = 1; TRY(0, 2, &v, 4, S_OK);
    TRY(0, 2, &v, 1, BAD);
    TRY(0, 4, &v, 4, S_OK);
    TRY(0, 3, &at, sizeof(at), S_OK);
    at++; TRY(0, 3, &at, sizeof(at), BAD);
    v = 30000; TRY(1, 5, &v, 4, BAD);
    TRY(0, 7, &v, 4, BAD);
    EQ(WebSocketGetGlobalProperty(5, w, &z), S_OK); EQ(z, 4); EQ(w[0], 30000);
    z = 4; EQ(WebSocketGetGlobalProperty(6, w, &z), S_OK); EQ(z, 4); EQ(w[0], 13);
    z = 2; EQ(WebSocketGetGlobalProperty(5, w, &z), HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)); EQ(z, 4);
    EQ(WebSocketGetGlobalProperty(6, NULL, &z), BAD);
    for (i = 0; i < 9; i++) if (i != 5 && i != 6) { z = 16; EQ(WebSocketGetGlobalProperty(i, w, &z), BAD); EQ(z, 16); }
}

static void handshake(void)
{
    static const char *subs[] = { "chat", "super" }, *exts[] = { "foo", "bar; x=1" }, *space[] = { "a b" }, *twice[] = { "chat", "chat" }, *empty[] = { "" }, *foo[] = { "foo" }, *zip[] = { "zip" };
    static const char key[] = "dGhlIHNhbXBsZSBub25jZQ==", accept[] = "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=";          /* RFC 6455, 1.3 */
    HDR *a, *r, q[10];
    ULONG n = 0, m, i;
    WSH c, s;
    char k1[24];
    EQ(WebSocketCreateClientHandle(NULL, 0, &c), S_OK);
    EQ(WebSocketSend(c, 0x80000000, NULL, NULL), STATE);
    EQ(WebSocketReceive(c, NULL, NULL), STATE);
    EQ((next(c, 3, 4), g.hr), STATE); EQ(g.act, 99); EQ(g.n, 4);
    EQ(WebSocketEndClientHandshake(c, q, 0, NULL, NULL, NULL), STATE);
    EQ(WebSocketEndServerHandshake(c), STATE);
    q[0] = H("Host", "example");
    EQ(WebSocketBeginClientHandshake(c, subs, 2, exts, 2, q, 1, &a, &n), S_OK);
    EQ(n, 6);
    if (n == 6) {
        OK(is(a, "Sec-WebSocket-Key", NULL) && a[0].nvalue == 24 && a[0].value[22] == '=' && a[0].value[23] == '=');
        OK(is(a + 1, "Connection", "Upgrade")); OK(is(a + 3, "Sec-WebSocket-Version", "13"));
        OK(is(a + 4, "Sec-WebSocket-Protocol", "chat, super")); OK(is(a + 5, "Sec-WebSocket-Extensions", "foo, bar; x=1"));
        vx_memcpy(k1, a[0].value, 24);
    }
    EQ(WebSocketBeginClientHandshake(c, subs, 2, exts, 2, q, 1, &a, &n), FORMAT);
    WebSocketDeleteHandle(c);
    EQ(WebSocketCreateClientHandle(NULL, 0, &c), S_OK);
    EQ(WebSocketBeginClientHandshake(c, NULL, 0, NULL, 0, NULL, 0, &a, &n), S_OK);
    EQ(n, 4); OK(n && !same(k1, a[0].value, 24));                                         /* another key every time */
    WebSocketDeleteHandle(c);
#define BEGIN(s1, n1, e1, m1, want) do { EQ(WebSocketCreateClientHandle(NULL, 0, &c), S_OK); \
        EQ(WebSocketBeginClientHandshake(c, s1, n1, e1, m1, q, 1, &a, &n), want); WebSocketDeleteHandle(c); } while (0)
    BEGIN(space, 1, NULL, 0, FORMAT); BEGIN(twice, 2, NULL, 0, FORMAT); BEGIN(empty, 1, NULL, 0, FORMAT);
    BEGIN(NULL, 1, NULL, 0, BAD); BEGIN(NULL, 0, empty, 1, FORMAT); BEGIN(subs, 0, NULL, 0, S_OK);

    /* the server's half */
#define START() (q[0] = H("Host", "x"), q[1] = H("Connection", "Upgrade"), q[2] = H("Upgrade", "websocket"), q[3] = H("Sec-WebSocket-Version", "13"), \
                 q[4] = H("Sec-WebSocket-Key", key), q[5] = H("Sec-WebSocket-Protocol", "chat, super"), q[6] = H("Sec-WebSocket-Extensions", "foo, bar"))
#define SERVER(sub, ex, nex, nq, want) do { EQ(WebSocketCreateServerHandle(NULL, 0, &s), S_OK); r = NULL; m = 77; \
        EQ(WebSocketBeginServerHandshake(s, sub, ex, nex, q, nq, &r, &m), want); if (r) { OK(is(r, "Sec-WebSocket-Accept", accept)); OK(is(r + 1, "Connection", "Upgrade")); } } while (0)
#define SERVER_END(want) do { EQ(WebSocketEndServerHandshake(s), want); WebSocketDeleteHandle(s); } while (0)
    START();
    SERVER(NULL, NULL, 0, 5, S_OK); EQ(m, 3);
    EQ(WebSocketSend(s, 0x80000000, NULL, NULL), STATE);
    SERVER_END(S_OK);
    SERVER("super", foo, 1, 7, S_OK); EQ(m, 5); if (m == 5) { OK(is(r + 3, "Sec-WebSocket-Protocol", "super")); OK(is(r + 4, "Sec-WebSocket-Extensions", "foo")); } SERVER_END(S_OK);
    SERVER("other", NULL, 0, 7, (HRESULT)0x83760004); EQ(m, 77); SERVER_END(STATE);
    SERVER("chat", NULL, 0, 5, (HRESULT)0x83760004); SERVER_END(STATE);
    SERVER(NULL, zip, 1, 7, (HRESULT)0x83760003); SERVER_END(STATE);
    SERVER(NULL, NULL, 0, 4, FORMAT); SERVER_END(STATE);
    q[1] = H("connection", "keep-alive, upgrade"); q[2] = H("UPGRADE", "WebSocket"); SERVER(NULL, NULL, 0, 5, S_OK); SERVER_END(S_OK);
    q[1] = H("Connection", "keep-alive"); SERVER(NULL, NULL, 0, 5, FORMAT); SERVER_END(STATE);
    START(); q[2] = H("Upgrade", "foo"); SERVER(NULL, NULL, 0, 5, FORMAT); SERVER_END(STATE);
    START(); q[3] = H("Sec-WebSocket-Version", "8"); SERVER(NULL, NULL, 0, 5, (HRESULT)0x83760005); SERVER_END(STATE);
    START(); q[0] = H("X", "y"); SERVER(NULL, NULL, 0, 5, FORMAT); SERVER_END(STATE);

    /* the client's end, with one thing changed in each answer */
    for (i = 0; i < 22; i++) {
        static const struct { const char *name, *value; HRESULT want; ULONG ne, e0, sub; } t[] = {
            { NULL, NULL, S_OK, 0, 9, ~0u }, { "Sec-WebSocket-Accept", "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=", FORMAT }, { "Sec-WebSocket-Accept", NULL, FORMAT }, { "Upgrade", NULL, FORMAT },
            { "Connection", NULL, FORMAT }, { "Upgrade", "WEBSOCKET", S_OK, 0, 9, ~0u }, { "Connection", "close", FORMAT }, { "Connection", "foo, upgrade", S_OK, 0, 9, ~0u },
            { "Upgrade", "websocket, foo", FORMAT }, { "Sec-WebSocket-Protocol", "super", S_OK, 0, 9, 1 }, { "Sec-WebSocket-Protocol", "SUPER", S_OK, 0, 9, 1 },
            { "Sec-WebSocket-Protocol", "zzz", FORMAT }, { "Sec-WebSocket-Protocol", "", FORMAT }, { "Sec-WebSocket-Protocol", "chat, super", FORMAT },
            { "Sec-WebSocket-Extensions", "foo", S_OK, 1, 0, ~0u }, { "Sec-WebSocket-Extensions", "bar; x=1, foo", S_OK, 2, 1, ~0u }, { "Sec-WebSocket-Extensions", "zip", FORMAT },
            { "Sec-WebSocket-Extensions", "bar; x=2", FORMAT }, { "Sec-WebSocket-Extensions", "bar", FORMAT }, { "Sec-WebSocket-Accept", "", FORMAT },
            { "Sec-WebSocket-Accept", "s3pPLMBiTxaQ9kYGzzhZRbK+xOo", FORMAT }, { "Sec-WebSocket-Extensions", "foo", S_OK, 1, 0, ~0u },
        };
        ULONG x[3] = { 9, 9, 9 }, nx = i == 21 ? 1 : 3, sub = 77, j;
        HDR h[8];
        EQ(WebSocketCreateClientHandle(NULL, 0, &c), S_OK);
        EQ(WebSocketCreateServerHandle(NULL, 0, &s), S_OK);
        q[0] = H("Host", "x");
        EQ(WebSocketBeginClientHandshake(c, subs, 2, exts, 2, q, 1, &a, &n), S_OK);
        for (j = 0; j < n; j++) q[j + 1] = a[j];
        EQ(WebSocketBeginServerHandshake(s, NULL, NULL, 0, q, n + 1, &r, &m), S_OK);
        for (j = n = 0; j < m; j++) if (!t[i].name || !is(r + j, t[i].name, NULL)) h[n++] = r[j];
        if (t[i].value) h[n++] = H(t[i].name, t[i].value);
        bp_check(WebSocketEndClientHandshake(c, h, n, x, &nx, &sub) == t[i].want, "the answer is taken or not", 1000 + i, sub);
        if (t[i].want == S_OK) { EQ(nx, t[i].ne); EQ(x[0], t[i].e0); EQ(sub, t[i].sub); }
        else { EQ(nx, 3); EQ(sub, 77); }
        EQ(WebSocketEndClientHandshake(c, h, n, x, &nx, &sub), STATE);
        EQ(WebSocketSend(c, 0x80000000, NULL, NULL), t[i].want ? STATE : S_OK);
        WebSocketDeleteHandle(c); WebSocketDeleteHandle(s);
    }
}

static void sending(void)
{
    static const ULONG sizes[] = { 0, 1, 125, 126, 4082, 4088, 4089, 5000, 65535, 65536, 70000 };
    static const USHORT yes[] = { 1000, 1001, 1002, 1003, 1007, 1008, 1009, 1010, 1011, 3000, 3999, 4000, 4999, 5000 }, no[] = { 0, 999, 1004, 1006, 1012, 1013, 1014, 1015, 2999 };
    BYTE *d, m1[4], m2[4];
    ULONG i, v, one = 1;
    PROP p;
    WSH h = pair(FALSE, NULL, 0);
    NOTHING(h);
    EQ(send(h, 0x80000000, "Hello", 5, (void *)7), S_OK);
    EQ(send(h, 0x80000002, "xy", 2, (void *)8), S_OK);
    EQ(next(h, 2, 4), 0);
    EQ((next(h, 1, 0), g.hr), BAD); EQ((next(h, 0, 4), g.hr), BAD); EQ((next(h, 4, 4), g.hr), BAD);
    EQ(next(h, 3, 4), 1); EQ(g.app, 7); EQ(g.type, 0); EQ(g.n, 1);
    {
        void *first = g.ctx;
        vx_memcpy(wire, g.b[0].d.p, 11); g_wire = g.b[0].d.n;
        vx_memcpy(m1, wire + 2, 4);
        OK(frame(0x81, TRUE, 5, &d) && same(d, "Hello", 5));
        EQ(next(h, 1, 4), 0);                                       /* one at a time */
        WebSocketCompleteAction(h, first, 11);
    }
    EQ(next(h, 1, 4), 2); EQ(g.app, 7); done(h, 0);
    flush(h, (void *)8);
    vx_memcpy(m2, wire + 2, 4);
    OK(!same(m1, m2, 4)); OK(frame(0x82, TRUE, 2, &d) && same(d, "xy", 2));
    for (i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) {
        EQ(send(h, 0x80000002, big, sizes[i], (void *)9), S_OK);
        flush(h, (void *)9);
        OK(frame(0x82, TRUE, sizes[i], &d) && same(d, big, sizes[i]));
    }
    EQ(WebSocketSend(h, 0x80000000, NULL, (void *)9), S_OK); flush(h, (void *)9); OK(frame(0x81, TRUE, 0, &d));
    /* parts */
    EQ(send(h, 0x80000001, "Hel", 3, (void *)1), S_OK); flush(h, (void *)1); OK(frame(0x01, TRUE, 3, &d) && same(d, "Hel", 3));
    EQ(send(h, 0x80000002, "x", 1, (void *)1), FORMAT); EQ(send(h, 0x80000003, "x", 1, (void *)1), FORMAT);
    EQ(WebSocketSend(h, 0x80000005, NULL, (void *)2), S_OK); flush(h, (void *)2); OK(frame(0x89, TRUE, 4, &d) && same(d, "ping", 4));
    EQ(send(h, 0x80000001, "", 0, (void *)1), S_OK); flush(h, (void *)1); OK(frame(0x00, TRUE, 0, &d));
    EQ(send(h, 0x80000000, "lo", 2, (void *)1), S_OK); flush(h, (void *)1); OK(frame(0x80, TRUE, 2, &d) && same(d, "lo", 2));
    EQ(WebSocketSend(h, 0x80000006, NULL, (void *)2), S_OK); flush(h, (void *)2); OK(frame(0x8A, TRUE, 0, &d));
    EQ(send(h, 0x80000005, "x", 1, NULL), BAD); EQ(send(h, 0x80000006, "x", 1, NULL), BAD);
    EQ(send(h, 0x80000007, "x", 1, NULL), BAD); EQ(send(h, 1, "x", 1, NULL), BAD); EQ(send(h, 0x200, "x", 1, NULL), BAD);
    EQ(send(h, 0x102, "x", 1, NULL), FORMAT); EQ(send(h, 0x112, "x", 1, NULL), FORMAT);
    EQ(send(h, 0x182, "x", 1, (void *)3), S_OK); flush(h, (void *)3); OK(frame(0xC1, TRUE, 1, &d) && *d == 'x');         /* an extension's */
    EQ(send(h, 0x80000002, NULL, 5, NULL), FORMAT);
    NOTHING(h);
    /* not all of it went out: the operation is over */
    EQ(send(h, 0x80000002, big, 5, (void *)4), S_OK);
    EQ(next(h, 1, 4), 1); done(h, 3); EQ(next(h, 1, 4), 2); EQ(g.app, 4); done(h, 0); NOTHING(h);
    WebSocketDeleteHandle(h);

    h = pair(TRUE, NULL, 0);
    EQ(send(h, 0x80000000, "Hello", 5, (void *)1), S_OK);
    EQ(next(h, 1, 4), 1); EQ(g.n, 2); EQ(g.b[0].d.n, 2); OK(same(g.b[0].d.p, "\x81\x05", 2)); EQ(g.b[1].d.n, 5);
    done(h, 7); EQ(next(h, 1, 4), 2); done(h, 0);
    EQ(send(h, 0x80000000, "Hello", 5, (void *)1), S_OK);
    EQ(next(h, 1, 1), 1); EQ(g.n, 1); EQ(g.b[0].d.n, 2); done(h, 2); EQ(next(h, 1, 1), 1); EQ(g.n, 1); EQ(g.b[0].d.n, 5); done(h, 5); EQ(next(h, 1, 1), 2); done(h, 0);
    for (i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) {
        EQ(send(h, 0x80000002, big, sizes[i], (void *)9), S_OK); flush(h, (void *)9); OK(frame(0x82, FALSE, sizes[i], &d) && same(d, big, sizes[i]));
    }
    EQ(close_(h, 1000, "why", 3), S_OK); flush(h, (void *)5); OK(frame(0x88, FALSE, 5, &d) && same(d, "\x03\xE8why", 5));
    EQ(close_(h, 1000, "why", 3), FORMAT); EQ(send(h, 0x80000002, big, 5, NULL), FORMAT);
    EQ(WebSocketSend(h, 0x80000005, NULL, (void *)3), S_OK); flush(h, (void *)3); OK(frame(0x89, FALSE, 4, &d));
    WebSocketDeleteHandle(h);

    for (i = 0; i < sizeof(yes) / 2 + sizeof(no) / 2 + 5; i++) {
        USHORT st = i < sizeof(yes) / 2 ? yes[i] : no[(i - sizeof(yes) / 2) % (sizeof(no) / 2)];
        h = pair(FALSE, NULL, 0);
        if (i < sizeof(yes) / 2) {
            EQ(close_(h, st, "r", 1), S_OK); flush(h, (void *)5);
            OK(frame(0x88, TRUE, 3, &d) && d[0] == (st >> 8) && d[1] == (BYTE)st && d[2] == 'r');
        } else if (i < sizeof(yes) / 2 + sizeof(no) / 2) { EQ(close_(h, st, "r", 1), FORMAT); EQ(close_(h, st, NULL, 0), FORMAT); }
        else switch (i - sizeof(yes) / 2 - sizeof(no) / 2) {
        case 0: EQ(close_(h, 1005, "r", 1), FORMAT); EQ(close_(h, 1005, NULL, 0), S_OK); flush(h, (void *)5); OK(frame(0x88, TRUE, 0, &d)); break;
        case 1: EQ(WebSocketSend(h, 0x80000004, NULL, (void *)5), S_OK); flush(h, (void *)5); OK(frame(0x88, TRUE, 0, &d)); break;
        case 2: EQ(close_(h, 1000, big, 124), FORMAT); EQ(close_(h, 1000, big, 123), S_OK); flush(h, (void *)5); OK(frame(0x88, TRUE, 125, &d) && same(d + 2, big, 123)); break;
        case 3: EQ(close_(h, 1000, NULL, 3), FORMAT); break;
        case 4: EQ(close_(h, 1000, NULL, 0), S_OK); flush(h, (void *)5); OK(frame(0x88, TRUE, 2, &d)); break;
        }
        WebSocketDeleteHandle(h);
    }
    /* small send buffer; no mask */
    v = 16; p.type = 1; p.v = &v; p.n = 4;
    h = pair(FALSE, &p, 1); EQ(send(h, 0x80000002, big, 300, (void *)9), S_OK); flush(h, (void *)9); OK(frame(0x82, TRUE, 300, &d) && same(d, big, 300));
    EQ(close_(h, 1000, big, 123), S_OK); flush(h, (void *)5); OK(frame(0x88, TRUE, 125, &d) && same(d + 2, big, 123)); WebSocketDeleteHandle(h);
    p.type = 2; p.v = &one;
    h = pair(FALSE, &p, 1); EQ(send(h, 0x80000002, big, 3, (void *)9), S_OK); flush(h, (void *)9); OK(g_wire == 9 && same(wire, "\x82\x83\0\0\0\0", 6) && same(wire + 6, big, 3)); WebSocketDeleteHandle(h);
}

static void receiving(void)
{
    static BYTE mem[8192 + 144 + 8] __attribute__((aligned(8))), mine[5000];
    static const char beyond4g[] = "\x82\x7F\0\0\0\x01\0\0\0\x05" "12345\x81\x01s";
    BYTE *d, *at = mem;
    ULONG i, v, one = 1;
    void *pong;
    BUF b;
    PROP p;
    WSH h = pair(FALSE, NULL, 0);
    EQ(next(h, 2, 4), 0);
    EQ(WebSocketReceive(h, NULL, (void *)1), S_OK);
    EQ(next(h, 2, 4), 3); EQ(g.app, 1); EQ(g.b[0].d.n, 4096); pong = g.ctx;
    EQ(next(h, 2, 4), 0);
    vx_memcpy(g.b, &g.b, 0); WebSocketCompleteAction(h, pong, 0);
    feed(h, "\x81\x05Hello\x82\x02\x01\x02", 11);
    GOT(h, 0x80000000, "Hello", 1); NOTHING(h);
    EQ(WebSocketReceive(h, NULL, (void *)2), S_OK); GOT(h, 0x80000002, "\x01\x02", 2);
    /* parts with a ping between them, an empty one, and a character cut in two (5.4, 5.6) */
    EQ(WebSocketReceive(h, NULL, (void *)3), S_OK);
    feed(h, "\x01\x03Hi\xC3\x89\x02" "ab\0\0\x8A\x03xyz\x80\x02\xBC!", 20);
    GOT(h, 0x80000001, "Hi\xC3", 3); NOTHING(h);
    EQ(WebSocketReceive(h, NULL, (void *)4), S_OK);
    EQ(next(h, 2, 4), 1); EQ(g.type, 0x80000005); EQ(g.n, 1); EQ(g.app, 0); pong = g.ctx;
    g_wire = g.b[0].d.n; vx_memcpy(wire, g.b[0].d.p, g_wire < 100 ? g_wire : 0); OK(frame(0x8A, TRUE, 2, &d) && same(d, "ab", 2));
    /* while the pong is on its way no frame of ours goes, afterwards it does */
    EQ(send(h, 0x80000000, "me", 2, (void *)9), S_OK); EQ(next(h, 1, 4), 0);
    WebSocketCompleteAction(h, pong, 8);
    GOT(h, 0x80000000, "\xBC!", 4);
    flush(h, (void *)9); OK(frame(0x81, TRUE, 2, &d) && same(d, "me", 2));
    /* three pings before a text: all are answered, in order; then the send queue gives one, too */
    EQ(WebSocketReceive(h, NULL, (void *)5), S_OK);
    feed(h, "\x89\0\x89\x01" "1\x89\x01" "2\x81\x01" "a\x89\x01" "3\x81\x01" "b", 17);
    for (i = 0; i < 3; i++) { EQ(next(h, 3, 4), 1); g_wire = g.b[0].d.n; vx_memcpy(wire, g.b[0].d.p, g_wire < 100 ? g_wire : 0); OK(frame(0x8A, TRUE, i != 0, &d) && (!i || *d == '0' + i)); done(h, g_wire); }
    GOT(h, 0x80000000, "a", 5); NOTHING(h);
    /* a ping while a frame of ours is half out */
    EQ(send(h, 0x80000002, big, 5000, (void *)8), S_OK);
    EQ(next(h, 1, 4), 1); pong = g.ctx; v = g.b[0].d.n; vx_memcpy(wire, g.b[0].d.p, v); g_wire = v; OK(v < 5000);
    EQ(WebSocketReceive(h, NULL, (void *)6), S_OK); GOT(h, 0x80000000, "b", 6);
    WebSocketCompleteAction(h, pong, v);
    if (bp_vx) {                                                    /* (Windows puts the pong in the middle of the frame) */
        EQ(next(h, 3, 4), 1); EQ(g.app, 8); vx_memcpy(wire + g_wire, g.b[0].d.p, g.b[0].d.n); g_wire += g.b[0].d.n; done(h, g.b[0].d.n);
        OK(frame(0x82, TRUE, 5000, &d) && same(d, big, 5000));
        EQ(next(h, 3, 4), 1); EQ(g.type, 0x80000005); done(h, g.b[0].d.n);
        EQ(next(h, 3, 4), 2); EQ(g.app, 8); done(h, 0);
    }
    WebSocketDeleteHandle(h);

    /* receiving comes before sending; a close; what may come after it and what not */
    h = pair(FALSE, NULL, 0);
    EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); EQ(send(h, 0x80000000, "x", 1, (void *)9), S_OK);
    EQ(next(h, 3, 4), 3); vx_memcpy(g.b[0].d.p, "\x88\x05\x03\xE8" "bye\x89\0\x81\x01x", 12); done(h, 12);
    EQ(next(h, 3, 4), 4); EQ(g.type, 0x80000004); EQ(g.n, 1); EQ(g.b[0].c.st, 1000); EQ(g.b[0].c.n, 3); OK(same(g.b[0].c.p, "bye", 3)); done(h, 0);
    EQ(WebSocketReceive(h, NULL, (void *)2), S_OK); EQ(next(h, 2, 4), 1); done(h, 6);
    EQ(next(h, 2, 4), 4); EQ(g.hr, OPERATION); flush(h, (void *)9);
    WebSocketDeleteHandle(h);
    h = pair(FALSE, NULL, 0);
    EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); feed(h, "\x88\0", 2);
    EQ(next(h, 2, 4), 4); EQ(g.type, 0x80000004); EQ(g.b[0].c.st, 1005); EQ(g.b[0].c.n, 0); done(h, 0);
    WebSocketDeleteHandle(h);

    REFUSED("\x88\x01\x03"); REFUSED("\x88\x02\x03\xED"); REFUSED("\x88\x02\0\0"); REFUSED("\x88\x02\x03\xF4"); REFUSED("\x88\x04\x03\xE8\xFF\xFE");
    REFUSED("\x81\x81\1\2\3\4x");                                   /* a server does not mask */
    REFUSED("\x89\x7E\0\x7E"); REFUSED("\x09\x01x"); REFUSED("\x88\x7E\0\x7E");
    REFUSED("\x80\x01x"); REFUSED("\x00\x01x");
    REFUSED("\x81\x02\xC3\x28"); REFUSED("\x81\x01\xC3"); REFUSED("\x81\x03\xED\xA0\x80"); REFUSED("\x81\x02\xC0\x80"); REFUSED("\x81\x04\xF4\x90\x80\x80"); REFUSED("\x81\x01\xFF");
    REFUSED("\x82\x7E\0\x05" "12345"); REFUSED("\x82\x7F\0\0\0\0\0\0\0\x05" "12345"); REFUSED("\x82\x7F\x80\0\0\0\0\0\0\0" "123"); REFUSED("\x82\x7F\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF" "123");
    h = pair(FALSE, NULL, 0);
    EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); feed(h, "\x01\x01x\x81\x01y", 6); GOT(h, 0x80000001, "x", 1);
    EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); next(h, 2, 4); EQ(g.hr, FORMAT);                          /* a new message inside another */
    WebSocketDeleteHandle(h);
    /* bits and kinds that only an extension uses are handed on with the frame's first byte, times two */
    h = pair(FALSE, NULL, 0);
    EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); feed(h, "\xC1\x01\xFF\x83\x01y\x41\x01x\x80\x01y", 12); GOT(h, 0x182, "\xFF", 1);
    EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); GOT(h, 0x106, "y", 1); EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); GOT(h, 0x82, "x", 1);
    EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); GOT(h, 0x100, "y", 1);
    /* a length past 4 GB: what follows is still its data (Windows counts 32 bits of it) */
    EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); feed(h, beyond4g, 18);
    next(h, 2, 4); EQ(g.act, 4); EQ(g.type, 0x80000003); EQ(g.b[0].d.n, bp_vx ? 8 : 5); done(h, 0);
    WebSocketDeleteHandle(h);

    /* a byte at a time: every head and every character is cut everywhere */
    {
        static const char s[] = "\x89\x02pq\x01\x04" "a\xC3\xBC\xE2\x80\x03\x82\xAC!\x82\x7E\0\x7E";
        char text[20];
        ULONG n = 0, bin = 0, pings = 0, k = 0;
        h = pair(FALSE, NULL, 0);
        for (i = 0; i < 700 && bin < 126; i++) {
            if (next(h, 2, 4) == 0) { EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); continue; }
            if (g.hr) { EQ(g.hr, S_OK); break; }
            if (g.act == 3) { g.b[0].d.p[0] = k < sizeof(s) - 1 ? s[k] : big[k - sizeof(s) + 1]; k++; done(h, 1); }
            else if (g.act == 1) { pings++; done(h, g.b[0].d.n); }
            else {
                if ((g.type & ~1u) == 0x80000000) { if (n + g.b[0].d.n < 20) vx_memcpy(text + n, g.b[0].d.p, g.b[0].d.n); n += g.b[0].d.n; }
                else { OK(same(g.b[0].d.p, big + bin, g.b[0].d.n)); bin += g.b[0].d.n; EQ(g.type, bin < 126 ? 0x80000003 : 0x80000002); }
                done(h, 0);
            }
        }
        EQ(pings, 1); EQ(n, 7); OK(same(text, "a\xC3\xBC\xE2\x82\xAC!", 7)); EQ(bin, 126);
        WebSocketDeleteHandle(h);
    }
    /* the program's own buffer */
    h = pair(FALSE, NULL, 0);
    b.d.p = mine; b.d.n = 255; EQ(WebSocketReceive(h, &b, (void *)1), BAD);
    b.d.n = 256; EQ(WebSocketReceive(h, &b, (void *)1), S_OK); feed(h, "\x81\x02hi\x88\x04\x03\xE8no", 10);
    EQ(next(h, 2, 4), 4); OK(g.b[0].d.p == mine && same(mine, "hi", 2)); done(h, 0);
    EQ(WebSocketReceive(h, &b, (void *)1), S_OK); EQ(next(h, 2, 4), 4); EQ(g.b[0].c.n, 2); OK(same(g.b[0].c.p, "no", 2)); done(h, 0);
    WebSocketDeleteHandle(h);
    /* the program's memory for all buffers, as .NET gives it: every answer lies in it, and nothing past 144 bytes behind them */
    p.type = 3; p.v = &at; p.n = sizeof(at);
    vx_memset(mem, 0xEE, sizeof(mem));
    h = pair(FALSE, &p, 1);
    EQ(send(h, 0x80000002, big, 9000, (void *)9), S_OK);
    while (next(h, 1, 4) == 1) { OK(g.b[0].d.p >= mem && g.b[0].d.p + g.b[0].d.n <= mem + 8192 + 144); done(h, g.b[0].d.n); }
    done(h, 0);
    EQ(WebSocketReceive(h, NULL, (void *)1), S_OK);
    vx_memcpy(mine, "\x89\x7D", 2); vx_memcpy(mine + 2, big, 125); vx_memcpy(mine + 127, "\x81\x01x", 3);
    feed(h, mine, 130);
    EQ(next(h, 2, 4), 1); OK(g.b[0].d.p >= mem && g.b[0].d.p + g.b[0].d.n <= mem + 8192 + 144); EQ(g.b[0].d.n, 131); done(h, 131);
    EQ(next(h, 2, 4), 4); OK(g.b[0].d.p >= mem && g.b[0].d.p < mem + 4096); done(h, 0);
    for (i = 8192 + 144; i < sizeof(mem) && mem[i] == 0xEE; i++) ;
    EQ(i, sizeof(mem));
    WebSocketDeleteHandle(h);

    /* a server */
    h = pair(TRUE, NULL, 0);
    EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); feed(h, "\x81\x85\x37\xfa\x21\x3d\x7f\x9f\x4d\x51\x58\x81\x01x", 14); GOT(h, 0x80000000, "Hello", 1);       /* 5.7 */
    EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); next(h, 2, 4); EQ(g.hr, FORMAT);
    WebSocketDeleteHandle(h);
    p.type = 2; p.v = &one; p.n = 4;
    h = pair(TRUE, &p, 1); EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); feed(h, "\x81\x01x", 3); GOT(h, 0x80000000, "x", 1); WebSocketDeleteHandle(h);
    p.type = 4;
    h = pair(FALSE, &p, 1); EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); feed(h, "\x81\x02\xC3\x28", 4); GOT(h, 0x80000000, "\xC3\x28", 1); WebSocketDeleteHandle(h);

    /* larger than the buffer */
    v = 256; p.type = 0; p.v = &v;
    h = pair(FALSE, &p, 1);
    {
        ULONG sent = 0, came = 0;
        for (i = 0; i < 400 && came < 5000; i++) {
            if (next(h, 2, 4) == 0) { EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); continue; }
            if (g.act == 3) {
                ULONG n = g.b[0].d.n, at0 = 0;
                OK(n <= 256);
                if (!sent) { vx_memcpy(g.b[0].d.p, "\x82\x7E\x13\x88", 4); at0 = 4; }
                n = n - at0 < 5000 - sent ? n - at0 : 5000 - sent;
                vx_memcpy(g.b[0].d.p + at0, big + sent, n); sent += n; done(h, n + at0);
            } else { OK(g.hr == S_OK && same(g.b[0].d.p, big + came, g.b[0].d.n)); came += g.b[0].d.n; EQ(g.type, came < 5000 ? 0x80000003 : 0x80000002); done(h, 0); }
        }
        EQ(came, 5000);
    }
    WebSocketDeleteHandle(h);

    /* given up */
    h = pair(FALSE, NULL, 0);
    EQ(send(h, 0x80000002, big, 4, (void *)8), S_OK); EQ(WebSocketReceive(h, NULL, (void *)1), S_OK);
    WebSocketAbortHandle(h);
    EQ(next(h, 3, 4), 4); EQ(g.hr, S_OK); EQ(g.n, 0); EQ(g.app, 1); done(h, 0);
    EQ(next(h, 3, 4), 2); EQ(g.app, 8); done(h, 0);
    NOTHING(h);
    EQ(WebSocketSend(h, 0x80000002, NULL, NULL), STATE); EQ(WebSocketReceive(h, NULL, NULL), STATE);
    WebSocketDeleteHandle(h);
    /* the program says it read more than there was room for: nothing of it is used (Windows ends the program) */
    if (bp_vx) {
        h = pair(FALSE, NULL, 0); EQ(WebSocketReceive(h, NULL, (void *)1), S_OK); EQ(next(h, 2, 4), 3); done(h, g.b[0].d.n + 1);
        next(h, 2, 4); OK(FAILED(g.hr)); WebSocketDeleteHandle(h);
        EQ(WebSocketSend(NULL, 0x80000000, NULL, NULL), BAD); WebSocketDeleteHandle(NULL);
    }
}

/* two ends of VistaExt's (or Windows') talk to each other through noise: random sizes, cut anywhere */
static DWORD g_seed = 12345;
static DWORD rnd(void) { g_seed = g_seed * 1103515245 + 12345; return g_seed >> 8; }
static void garbage(void)
{
    BYTE junk[300];
    ULONG round, i, k, errs = 0;
    /* the buffers end where the memory does: a step past them ends the test */
    BYTE *page = VirtualAlloc(NULL, 0x20000, MEM_RESERVE, PAGE_NOACCESS), *at = page + 0x10000 - (256 + 16 + 144);
    OK(VirtualAlloc(page, 0x10000, MEM_COMMIT, PAGE_READWRITE) != NULL);
    for (round = 0; round < 3000; round++) {
        WSH h;
        ULONG v = 256;
        PROP p[2];
        p[0].type = 0; p[0].v = &v; p[0].n = 4;
        p[1].type = 3; p[1].v = &at; p[1].n = 256 + 16 + 144;
        if (WebSocketCreateServerHandle(p, 2, &h)) break;
        {   HDR q[5], *r;
            q[0] = H("Host", "x"); q[1] = H("Connection", "Upgrade"); q[2] = H("Upgrade", "websocket"); q[3] = H("Sec-WebSocket-Version", "13"); q[4] = H("Sec-WebSocket-Key", "dGhlIHNhbXBsZSBub25jZQ==");
            WebSocketBeginServerHandshake(h, NULL, NULL, 0, q, 5, &r, &k); WebSocketEndServerHandshake(h); }
        for (k = 0; k < 40; k++) {
            if (next(h, 2, 4) == 0) { if (WebSocketReceive(h, NULL, NULL)) break; continue; }
            if (g.hr) { errs++; break; }
            if (g.act == 3) {
                ULONG n = rnd() % (g.b[0].d.n + 1);
                for (i = 0; i < n; i++) junk[i] = (BYTE)rnd();
                if (n > 1) { static const BYTE op[] = { 0x81, 0x82, 1, 2, 0, 0x80, 0x88, 0x89 }; junk[0] = op[rnd() & 7]; junk[1] |= 0x80; if (rnd() & 1) junk[1] &= 0x8F; }
                vx_memcpy(g.b[0].d.p, junk, n); done(h, n);
            } else if (g.act == 1) done(h, g.b[0].d.n);
            else { if (g.n != 1 || g.b[0].d.n > 256) { OK(g.b[0].d.n <= 256); break; } done(h, 0); }
        }
        WebSocketDeleteHandle(h);
    }
    EQ(round, 3000); OK(errs > 500);
    VirtualFree(page, 0, MEM_RELEASE);
}

void t_ws(void)
{
    ULONG i;
    if (bp_vx && !bp_load(L"combvx.dll")) { INFO(L"  only in the builds for Vista and 7\r\n"); return; }
    if (!bp_vx && !LoadLibraryW(L"websocket.dll")) { INFO(L"  this Windows has no websocket.dll\r\n"); return; }
#define X(r, n, a) n = (n##_t)(void *)bp_get(L"websocket.dll", #n); if (!n) return;
    FNS
#undef X
    for (i = 0; i < sizeof(big); i++) big[i] = (BYTE)(i * 7 + (i >> 8));
    handles();
    handshake();
    sending();
    receiving();
    garbage();
}
