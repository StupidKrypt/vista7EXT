/* websockvx.dll - websocket.dll (Windows 8) for Windows Vista and 7: the
 * WebSocket protocol without a network. .NET's WebSocket classes, IIS and
 * servers built on http.sys use it; the program does the sending and receiving.
 *
 * Microsoft Learn, "WebSocket Protocol Component API": a program queues
 * operations (WebSocketSend, WebSocketReceive) and then asks what to do next
 * (WebSocketGetAction): put these bytes on the wire, read bytes into this
 * buffer, this operation is done. Each answer is followed by
 * WebSocketCompleteAction. What Learn leaves open - which error, in what order,
 * which header first - is done as the websocket.dll of Windows 8, 10 and 11
 * answers (tests/backport/t_ws.c runs against both).
 *
 * Two things are not as there. A pong never goes between two parts of a frame
 * of ours, which would spoil the stream (Windows puts it there when a ping comes
 * while a large message is being sent), and lengths of 4 GB and more are
 * counted in full.
 *
 * What comes from the other side is only read inside the receive buffer: the
 * program says how much it put there, never more than was asked for. */
#include "wsframe.h"

typedef struct { CHAR *name; ULONG nname; CHAR *value; ULONG nvalue; } ws_header;
typedef struct { ULONG type; PVOID value; ULONG size; } ws_property;
typedef union {
    struct { BYTE *p; ULONG n; } data;
    struct { BYTE *reason; ULONG n; USHORT status; } close;
} ws_buffer;

/* websocket.h */
#define E_WS_OPERATION   ((HRESULT)0x83760001)       /* E_INVALID_PROTOCOL_OPERATION */
#define E_WS_FORMAT      ((HRESULT)0x83760002)       /* E_INVALID_PROTOCOL_FORMAT */
#define E_WS_EXTENSION   ((HRESULT)0x83760003)
#define E_WS_SUBPROTOCOL ((HRESULT)0x83760004)
#define E_WS_VERSION     ((HRESULT)0x83760005)
#define E_WS_STATE       ((HRESULT)0x8000000E)       /* E_ILLEGAL_METHOD_CALL */
#define T_UTF8       0x80000000u
#define T_UTF8_PART  0x80000001u
#define T_BIN        0x80000002u
#define T_BIN_PART   0x80000003u
#define T_CLOSE      0x80000004u
#define T_PING       0x80000005u
#define T_PONG       0x80000006u
enum { A_NONE, A_SEND, A_SENT, A_READ, A_RECEIVED };
enum { P_RBUF, P_SBUF, P_NOMASK, P_BUFFER, P_NOUTF8, P_KEEPALIVE, P_VERSIONS };

typedef struct op {
    struct op *next;
    void *ctx;
    BYTE *p;                    /* the program's memory; it stays valid until the operation is done */
    ULONG n;
    ULONG64 done;               /* sending: bytes of head and data gone */
    BYTE first;                 /* the frame's first byte */
    BYTE nextra, extra[4];      /* data that is not the program's: a close code, "ping" */
    BYTE head[14], nhead;       /* written when its turn comes */
    BYTE mask[4];
    BOOL sent;
} op;

#define WS_MAGIC 0x4B535856u    /* "VXSK" */
#define CTL 144                 /* room behind the buffers for a pong: .NET leaves so much */
typedef struct {
    DWORD magic;
    CRITICAL_SECTION cs;
    BOOL server, nomask, noutf8;
    enum { NEW, BEGUN, OPEN, FAILED, ABORTED } state;
    ULONG rsize, ssize;
    BYTE *mem, *own;            /* receive buffer, send buffer, CTL; own: ours to free */
    /* handshake */
    char key[25];
    char *subs, *exts;          /* what the client offered, as it stands in the header */
    ULONG nsubs, nexts;
    void *headers;              /* given to the program, until the handshake is over */
    /* sending */
    op *sendq, **sendend;
    BOOL s_out;                 /* an answer about sending is with the program */
    ULONG s_bytes;              /* so many bytes of it, when it is A_SEND */
    BOOL wire;                  /* bytes for the network are with the program */
    BOOL part, closed;          /* a message of ours is unfinished; our close is queued */
    BYTE part_op;
    /* receiving */
    op *recvq, **recvend;
    int r_out;                  /* A_...: the answer about receiving that is with the program */
    ULONG r_bytes;              /* A_READ: so much was asked for; A_RECEIVED: so much goes from the buffer */
    ULONG start, end;           /* what lies in the receive buffer */
    BOOL in_frame, in_msg, got_close, dead;
    wsf_head f;
    ULONG64 left;               /* of the frame's data */
    DWORD pos;                  /* place in the mask */
    BYTE msg_first;             /* the message's first byte: opcode and reserved bits */
    DWORD utf8;
    /* pongs */
    BOOL ping;                  /* one is to be answered */
    BYTE pdata[125], np;
    BOOL p_out, p_recv;         /* the pong is with the program; fetched from the receive queue */
} ws;

static char c_send, c_recv, c_pong;         /* what an action context points to */

static void *get(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
static void put(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

static ws *enter(ws *w)
{
    if (!w || w->magic != WS_MAGIC) return NULL;
    EnterCriticalSection(&w->cs);
    return w;
}
static HRESULT leave(ws *w, HRESULT r) { LeaveCriticalSection(&w->cs); return r; }

/* ---- handles ------------------------------------------------------------------ */
static HRESULT create(BOOL server, const ws_property *p, ULONG n, ws **out)
{
    ULONG i, v;
    BYTE *given = NULL;
    ws *w;
    if (!out || (n && !p)) return E_INVALIDARG;
    if (!(w = get(sizeof(*w)))) return E_OUTOFMEMORY;
    w->server = server;
    w->rsize = 4096;
    w->ssize = server ? 16 : 4096;
    for (i = 0; i < n; i++) {
        if (!p[i].value || p[i].type > P_NOUTF8 || (p[i].type != P_BUFFER && p[i].size != sizeof(ULONG))) goto bad;
        if (p[i].type == P_BUFFER) {               /* the value is a pointer; its size counts for nothing */
            given = *(BYTE **)p[i].value;
            if ((ULONG_PTR)given & 7) goto bad;
            continue;
        }
        v = *(const ULONG *)p[i].value;
        if (p[i].type == P_RBUF) { if (v < 256) goto bad; w->rsize = v; }
        if (p[i].type == P_SBUF) w->ssize = v;
        if (p[i].type == P_NOMASK) w->nomask = v != 0;
        if (p[i].type == P_NOUTF8) w->noutf8 = v != 0;
    }
    if (w->ssize < 16) { w->ssize = 16; given = NULL; }
    /* its own memory is taken when the handshake is over: nothing says how large the program's is
     * (ALLOCATED_BUFFER), only that both sizes and some more fit in it */
    w->mem = given;
    InitializeCriticalSection(&w->cs);
    w->sendend = &w->sendq;
    w->recvend = &w->recvq;
    w->magic = WS_MAGIC;
    *out = w;
    return S_OK;
bad:
    put(w);
    return E_INVALIDARG;
}

static HRESULT open(ws *w)
{
    if (!w->mem) {
        ULONG64 n = (ULONG64)w->rsize + w->ssize + CTL;
        if (n > 0x7FFFFFFF || !(w->mem = w->own = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)n))) return E_OUTOFMEMORY;
    }
    put(w->headers);
    w->headers = NULL;
    w->state = OPEN;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_WebSocketCreateClientHandle(const ws_property *p, ULONG n, ws **out) { VX_TRACE("WebSocketCreateClientHandle"); return create(FALSE, p, n, out); }
VX_EXPORT HRESULT WINAPI vx_WebSocketCreateServerHandle(const ws_property *p, ULONG n, ws **out) { VX_TRACE("WebSocketCreateServerHandle"); return create(TRUE, p, n, out); }

/* the operations that wait are answered once more, as done, and nothing else happens */
VX_EXPORT void WINAPI vx_WebSocketAbortHandle(ws *w)
{
    if (!enter(w)) return;
    w->state = ABORTED;
    w->ping = FALSE;
    leave(w, S_OK);
}

VX_EXPORT void WINAPI vx_WebSocketDeleteHandle(ws *w)
{
    op *o;
    if (!enter(w)) return;
    w->magic = 0;
    while ((o = w->sendq)) { w->sendq = o->next; put(o); }
    while ((o = w->recvq)) { w->recvq = o->next; put(o); }
    put(w->own); put(w->subs); put(w->exts); put(w->headers);
    leave(w, S_OK);
    DeleteCriticalSection(&w->cs);
    put(w);
}

VX_EXPORT HRESULT WINAPI vx_WebSocketGetGlobalProperty(ULONG type, void *value, ULONG *size)
{
    ULONG v = 13, n, room;
    HKEY k;
    if (!size || (type != P_KEEPALIVE && type != P_VERSIONS)) return E_INVALIDARG;
    room = *size;
    *size = sizeof(v);
    if (!value) return E_INVALIDARG;
    if (room < sizeof(v)) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    if (type == P_KEEPALIVE) {
        v = 30000;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\WebSocket", 0, KEY_QUERY_VALUE, &k) == ERROR_SUCCESS) {
            DWORD t, got;
            n = sizeof(got);
            if (RegQueryValueExW(k, L"KeepaliveInterval", NULL, &t, (BYTE *)&got, &n) == ERROR_SUCCESS && t == REG_DWORD && n == sizeof(got)) v = got;
            RegCloseKey(k);
        }
        if (v < 15000) v = 15000;
    }
    *(ULONG *)value = v;
    return S_OK;
}

/* ---- the handshake -------------------------------------------------------------- */
#define L_(s) s, sizeof(s) - 1

/* the one header of this name: 0 none, 1 one, 2 more */
static int find(const ws_header *h, ULONG n, const char *name, ULONG nname, const char **v, ULONG *nv)
{
    ULONG i;
    int found = 0;
    *v = NULL;
    *nv = 0;
    for (i = 0; i < n; i++)
        if (h[i].name && wsf_same(h[i].name, h[i].nname, name, nname)) {
            const char *p = h[i].value;
            ULONG k = p ? h[i].nvalue : 0;
            while (k && (*p == ' ' || *p == '\t')) { p++; k--; }
            while (k && (p[k - 1] == ' ' || p[k - 1] == '\t')) k--;
            *v = p; *nv = k;
            found = found ? 2 : 1;
        }
    return found;
}

static BOOL token(const char *s, ULONG n)          /* RFC 2616, 2.2 */
{
    static const char no[] = "()<>@,;:\\\"/[]?={} \t";
    ULONG i, k;
    for (i = 0; i < n; i++) {
        if ((BYTE)s[i] <= 32 || (BYTE)s[i] >= 127) return FALSE;
        for (k = 0; no[k]; k++) if (s[i] == no[k]) return FALSE;
    }
    return n != 0;
}

/* an extension: a token, and perhaps parameters behind a ';' */
static BOOL extension(const char *s, ULONG n)
{
    ULONG i, name = n;
    for (i = 0; i < n; i++) {
        if ((BYTE)s[i] < 32 || (BYTE)s[i] >= 127 || s[i] == ',') return FALSE;
        if (s[i] == ';' && name == n) name = i;
    }
    while (name && s[name - 1] == ' ') name--;
    return token(s, name);
}

/* "a, b": the names in one line; NULL: no memory, *r is set */
static char *join(const char *const *v, ULONG n, BOOL ext, ULONG *len, HRESULT *r)
{
    SIZE_T all = 1;
    ULONG i, k, at = 0;
    char *s;
    for (i = 0; i < n; i++) {
        if (!v[i]) { *r = E_INVALIDARG; return NULL; }
        k = (ULONG)vx_strlen(v[i]);
        if (ext ? !extension(v[i], k) : !token(v[i], k)) { *r = E_WS_FORMAT; return NULL; }
        all += k + 2;
    }
    if (all > 0x100000) { *r = E_INVALIDARG; return NULL; }
    if (!(s = get(all))) { *r = E_OUTOFMEMORY; return NULL; }
    for (i = 0; i < n; i++) {
        k = (ULONG)vx_strlen(v[i]);
        if (!ext && wsf_has(s, at, v[i])) { put(s); *r = E_WS_FORMAT; return NULL; }      /* the same twice */
        if (at) { s[at++] = ','; s[at++] = ' '; }
        vx_memcpy(s + at, v[i], k);
        at += k;
    }
    *len = at;
    return s;
}

/* the headers for the program, all in one block that is ours */
static HRESULT give(ws *w, const ws_header *h, ULONG n, ws_header **out, ULONG *count)
{
    SIZE_T all = n * sizeof(*h);
    ULONG i;
    ws_header *b;
    char *to;
    for (i = 0; i < n; i++) all += h[i].nname + h[i].nvalue + 2;
    if (!(b = get(all))) return E_OUTOFMEMORY;
    to = (char *)(b + n);
    for (i = 0; i < n; i++) {
        b[i] = h[i];
        b[i].name = to; vx_memcpy(to, h[i].name, h[i].nname); to += h[i].nname + 1;
        b[i].value = to; vx_memcpy(to, h[i].value, h[i].nvalue); to += h[i].nvalue + 1;
    }
    put(w->headers);
    w->headers = b;
    *out = b;
    *count = n;
    return S_OK;
}
#define SET(name_, v, nv) do { h[n].name = (CHAR *)name_; h[n].nname = sizeof(name_) - 1; h[n].value = (CHAR *)(v); h[n++].nvalue = (nv); } while (0)

VX_EXPORT HRESULT WINAPI vx_WebSocketBeginClientHandshake(ws *w, const char *const *subs, ULONG nsubs, const char *const *exts, ULONG nexts,
                                                          const ws_header *first, ULONG nfirst, ws_header **out, ULONG *count)
{
    ws_header h[6];
    ULONG n = 0;
    HRESULT r = S_OK;
    VX_TRACE("WebSocketBeginClientHandshake");
    if (!out || !count || (nsubs && !subs) || (nexts && !exts) || (nfirst && !first)) return E_INVALIDARG;
    if (!enter(w)) return E_INVALIDARG;
    if (w->server || w->state > BEGUN) return leave(w, E_WS_STATE);
    if (w->state == BEGUN) return leave(w, E_WS_FORMAT);
    if (nsubs && !(w->subs = join(subs, nsubs, FALSE, &w->nsubs, &r))) return leave(w, r);
    if (nexts && !(w->exts = join(exts, nexts, TRUE, &w->nexts, &r))) goto bad;
    if (!wsf_newkey(w->key)) { r = E_FAIL; goto bad; }
    SET("Sec-WebSocket-Key", w->key, 24);
    SET("Connection", "Upgrade", 7);
    SET("Upgrade", "websocket", 9);
    SET("Sec-WebSocket-Version", "13", 2);
    if (w->subs) SET("Sec-WebSocket-Protocol", w->subs, w->nsubs);
    if (w->exts) SET("Sec-WebSocket-Extensions", w->exts, w->nexts);
    if (FAILED(r = give(w, h, n, out, count))) goto bad;
    w->state = BEGUN;
    return leave(w, S_OK);
bad:
    put(w->subs); put(w->exts);
    w->subs = w->exts = NULL;
    return leave(w, r);
}

/* Upgrade: websocket and Connection: ..., Upgrade, ... */
static BOOL upgraded(const ws_header *h, ULONG n)
{
    const char *v;
    ULONG k;
    if (find(h, n, L_("Upgrade"), &v, &k) != 1 || !wsf_same(v, k, L_("websocket"))) return FALSE;
    return find(h, n, L_("Connection"), &v, &k) == 1 && wsf_has(v, k, "Upgrade");
}

/* the place of an item in a list, or -1 */
static ULONG place(const char *list, ULONG n, const char *what, ULONG nwhat)
{
    const char *p = list, *item;
    ULONG i;
    DWORD k;
    for (i = 0; list && wsf_part(&p, list + n, &item, &k); i++) if (wsf_same(item, k, what, nwhat)) return i;
    return (ULONG)-1;
}

static HRESULT client_end(ws *w, const ws_header *h, ULONG n, ULONG *exts, ULONG *nexts, ULONG *sub)
{
    char want[29];
    const char *v, *p, *item;
    ULONG k, found = 0, which = (ULONG)-1;
    DWORD ni;
    if (!wsf_accept(w->key, 24, want)) return E_FAIL;
    if (!upgraded(h, n)) return E_WS_FORMAT;
    if (find(h, n, L_("Sec-WebSocket-Accept"), &v, &k) != 1 || k != 28) return E_WS_FORMAT;
    while (k) { k--; if (v[k] != want[k]) return E_WS_FORMAT; }              /* (here big and small letters differ) */
    switch (find(h, n, L_("Sec-WebSocket-Protocol"), &v, &k)) {
    case 1: if ((which = place(w->subs, w->nsubs, v, k)) != (ULONG)-1) break;  /* one that was not offered */
    case 2: return E_WS_FORMAT;
    }
    switch (find(h, n, L_("Sec-WebSocket-Extensions"), &v, &k)) {
    case 2: return E_WS_FORMAT;
    case 1:
        for (p = v; wsf_part(&p, v + k, &item, &ni); found++) {
            ULONG at = place(w->exts, w->nexts, item, ni);
            if (at == (ULONG)-1) return E_WS_FORMAT;
            if (exts && nexts) {
                if (found >= *nexts) return HRESULT_FROM_WIN32(ERROR_MORE_DATA);
                exts[found] = at;
            }
        }
    }
    if (nexts) *nexts = found;
    if (sub) *sub = which;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_WebSocketEndClientHandshake(ws *w, const ws_header *h, ULONG n, ULONG *exts, ULONG *nexts, ULONG *sub)
{
    HRESULT r;
    VX_TRACE("WebSocketEndClientHandshake");
    if (n && !h) return E_INVALIDARG;
    if (!enter(w)) return E_INVALIDARG;
    if (w->server || w->state != BEGUN) return leave(w, E_WS_STATE);
    r = client_end(w, h, n, exts, nexts, sub);
    if (SUCCEEDED(r)) r = open(w); else w->state = FAILED;
    return leave(w, r);
}

VX_EXPORT HRESULT WINAPI vx_WebSocketBeginServerHandshake(ws *w, const char *sub, const char *const *exts, ULONG nexts,
                                                          const ws_header *q, ULONG nq, ws_header **out, ULONG *count)
{
    ws_header h[5];
    char accept[29], *line = NULL;
    const char *v;
    ULONG k, i, n = 0, nline = 0;
    HRESULT r = E_WS_FORMAT;
    VX_TRACE("WebSocketBeginServerHandshake");
    if (!out || !count || !q || (nexts && !exts)) return E_INVALIDARG;
    if (!enter(w)) return E_INVALIDARG;
    if (!w->server || w->state > BEGUN) return leave(w, E_WS_STATE);
    if (find(q, nq, L_("Host"), &v, &k) != 1 || !upgraded(q, nq)) goto out;
    if (find(q, nq, L_("Sec-WebSocket-Version"), &v, &k) != 1) goto out;
    if (!wsf_same(v, k, L_("13"))) { r = E_WS_VERSION; goto out; }
    if (sub) {
        if (find(q, nq, L_("Sec-WebSocket-Protocol"), &v, &k) != 1 || place(v, k, sub, (ULONG)vx_strlen(sub)) == (ULONG)-1) { r = E_WS_SUBPROTOCOL; goto out; }
    }
    if (nexts) {
        if (find(q, nq, L_("Sec-WebSocket-Extensions"), &v, &k) != 1) { r = E_WS_EXTENSION; goto out; }
        for (i = 0; i < nexts; i++) if (!exts[i] || place(v, k, exts[i], (ULONG)vx_strlen(exts[i])) == (ULONG)-1) { r = E_WS_EXTENSION; goto out; }
        if (!(line = join(exts, nexts, TRUE, &nline, &r))) goto out;
    }
    if (find(q, nq, L_("Sec-WebSocket-Key"), &v, &k) != 1 || !k || !wsf_accept(v, k, accept)) { r = E_WS_FORMAT; goto out; }
    SET("Sec-WebSocket-Accept", accept, 28);
    SET("Connection", "Upgrade", 7);
    SET("Upgrade", "websocket", 9);
    if (sub) SET("Sec-WebSocket-Protocol", sub, (ULONG)vx_strlen(sub));
    if (line) SET("Sec-WebSocket-Extensions", line, nline);
    if (SUCCEEDED(r = give(w, h, n, out, count))) w->state = BEGUN;
out:
    put(line);
    return leave(w, r);
}

VX_EXPORT HRESULT WINAPI vx_WebSocketEndServerHandshake(ws *w)
{
    if (!enter(w)) return E_INVALIDARG;
    return leave(w, w->server && w->state == BEGUN ? open(w) : E_WS_STATE);
}

/* ---- operations ----------------------------------------------------------------- */
static void queue(op ***end, op *o) { **end = o; *end = &o->next; }
static void pop(op **q, op ***end)
{
    op *o = *q;
    if (!(*q = o->next)) *end = q;
    put(o);
}

VX_EXPORT HRESULT WINAPI vx_WebSocketSend(ws *w, ULONG type, const ws_buffer *b, void *ctx)
{
    op *o, t;
    BYTE kind;
    HRESULT r = E_WS_FORMAT;
    if (!enter(w)) return E_INVALIDARG;
    if (w->state != OPEN) return leave(w, E_WS_STATE);
    vx_memset(&t, 0, sizeof(t));
    t.ctx = ctx;
    if (type == T_PING || type == T_PONG) {
        if (b) return leave(w, E_INVALIDARG);
        t.first = 0x80 | (type == T_PING ? WS_PING : WS_PONG);
        if (type == T_PING) { t.nextra = 4; vx_memcpy(t.extra, "ping", 4); }
    } else if (type == T_CLOSE) {
        USHORT st = b ? b->close.status : 1005;
        t.first = 0x80 | WS_CLOSE;
        if (w->closed) goto out;
        if (b) { t.p = b->close.reason; t.n = b->close.n; }
        if (st == 1005) { if (t.n) goto out; }
        else {
            if (!wsf_code(st) || t.n > 123) goto out;
            t.nextra = 2; t.extra[0] = (BYTE)(st >> 8); t.extra[1] = (BYTE)st;
        }
    } else {
        /* the four kinds, or a frame's first byte times two: for extensions, which use what the protocol reserves */
        if (type >= T_UTF8 && type <= T_BIN_PART) {
            kind = type >= T_BIN ? WS_BIN : WS_TEXT;
            t.first = (BYTE)((type & 1 ? 0 : 0x80) | (w->part ? WS_CONT : kind));
            if (w->part && w->part_op != kind) goto out;
        } else {
            if (type > 0x1FF || type & 1) return leave(w, E_INVALIDARG);
            t.first = (BYTE)(type >> 1);
            kind = t.first & 15;
            if (!(t.first & 0x70) && (kind <= WS_BIN || (kind >= WS_CLOSE && kind <= WS_PONG))) goto out;
            if (kind < 8 && (kind == WS_CONT) != w->part) goto out;
            if (kind >= 8 && (!(t.first & 0x80) || (b && b->data.n > 125))) goto out;
        }
        if (w->closed) goto out;
        if (b) { t.p = b->data.p; t.n = b->data.n; }
    }
    if (t.n && !t.p) goto out;
    if (!(o = get(sizeof(*o)))) return leave(w, E_OUTOFMEMORY);
    *o = t;
    if ((t.first & 15) < 8) {
        w->part = !(t.first & 0x80);
        if (t.first & 15) w->part_op = t.first & 15;
    }
    if (type == T_CLOSE) w->closed = TRUE;
    queue(&w->sendend, o);
    r = S_OK;
out:
    return leave(w, r);
}

VX_EXPORT HRESULT WINAPI vx_WebSocketReceive(ws *w, const ws_buffer *b, void *ctx)
{
    op *o;
    if (!enter(w)) return E_INVALIDARG;
    if (w->state != OPEN) return leave(w, E_WS_STATE);
    if (b && b->data.n < 256) return leave(w, E_INVALIDARG);           /* a close must fit */
    if (!(o = get(sizeof(*o)))) return leave(w, E_OUTOFMEMORY);
    o->ctx = ctx;
    if (b && b->data.p) { o->p = b->data.p; o->n = b->data.n; }
    queue(&w->recvend, o);
    return leave(w, S_OK);
}

typedef struct { ws_buffer *b; ULONG room, n, action, type; void *app, *ctx; BOOL has_app; } answer;

static void one(answer *a, BYTE *p, ULONG n) { a->b[a->n].data.p = p; a->b[a->n++].data.n = n; }

/* ---- sending -------------------------------------------------------------------- */
static BOOL between(const ws *w) { return !w->sendq || !w->sendq->done || w->sendq->sent; }     /* no frame of ours is half gone */

/* a pong that is due: TRUE when it is the answer */
static BOOL pong(ws *w, answer *a, BOOL from_recv)
{
    BYTE *to = w->mem + w->rsize + w->ssize, mask[4] = { 0 };
    DWORD n;
    if (!w->ping || w->wire || !between(w)) return FALSE;
    if (!w->server && !w->nomask && !SystemFunction036(mask, 4)) return FALSE;
    n = wsf_build(to, 0x80 | WS_PONG, w->np, w->server ? NULL : mask);       /* 131 bytes at most */
    wsf_mask(to + n, w->pdata, w->np, mask, 0);
    one(a, to, n + w->np);
    w->ping = FALSE;
    w->wire = w->p_out = TRUE;
    w->p_recv = from_recv;
    a->action = A_SEND; a->type = T_PING; a->ctx = &c_pong; a->has_app = TRUE;
    return TRUE;
}

static HRESULT sending(ws *w, answer *a)
{
    op *o = w->sendq;
    ULONG64 all;
    ULONG n;
    BYTE *to = w->mem + w->rsize;
    if (w->s_out) return S_OK;
    if (w->state == OPEN && pong(w, a, FALSE)) return S_OK;
    if (!o) return S_OK;
    if (w->state == ABORTED || o->sent) {
        a->action = A_SENT; a->app = o->ctx; a->has_app = TRUE; a->ctx = &c_send;
        w->s_out = TRUE; w->s_bytes = 0;
        o->sent = TRUE;
        return S_OK;
    }
    if (w->wire) return S_OK;
    if (!o->nhead) {
        if (!w->server && !w->nomask && !SystemFunction036(o->mask, 4)) return E_FAIL;
        o->nhead = (BYTE)wsf_build(o->head, o->first, (ULONG64)o->nextra + o->n, w->server ? NULL : o->mask);
    }
    all = (ULONG64)o->nhead + o->nextra + o->n;
    n = 0;
    /* head and what is ours go through the send buffer (22 bytes at most, 16 there at least), and the
     * client's data with them, masked. A server's data is not touched and goes from where it lies. */
    while (n < w->ssize && o->done + n < all) {
        ULONG64 at = o->done + n;
        if (at < o->nhead) to[n++] = o->head[at];
        else if ((at -= o->nhead) < o->nextra) { to[n++] = o->extra[at] ^ o->mask[at & 3]; }
        else {
            ULONG k = (ULONG)(at - o->nextra), m;
            if (w->server) break;
            m = o->n - k < w->ssize - n ? o->n - k : w->ssize - n;
            wsf_mask(to + n, o->p + k, m, o->mask, (DWORD)at);
            n += m;
        }
    }
    if (n) one(a, to, n);
    if (w->server && o->done + n >= (ULONG64)o->nhead + o->nextra && a->n < a->room && o->done + n < all) {
        ULONG k = (ULONG)(o->done + n - o->nhead - o->nextra);
        one(a, o->p + k, o->n - k);
        n += o->n - k;
    }
    a->action = A_SEND; a->app = o->ctx; a->has_app = TRUE; a->ctx = &c_send;
    w->s_out = w->wire = TRUE;
    w->s_bytes = n;
    return S_OK;
}

/* ---- receiving ------------------------------------------------------------------ */
static ULONG kind_of(const ws *w, BOOL last)
{
    BYTE op = w->msg_first & 15;
    if (!(w->msg_first & 0x70) && (op == WS_TEXT || op == WS_BIN)) return (op == WS_TEXT ? T_UTF8 : T_BIN) | (last ? 0 : 1);
    return 0;
}

/* one receive operation, as far as it goes; an error ends receiving for good */
static HRESULT receiving(ws *w, answer *a)
{
    op *o = w->recvq;
    BYTE *buf = w->mem;
    if (w->r_out || (w->p_out && w->p_recv)) return S_OK;
    if (w->state == ABORTED) {
        if (!o) return S_OK;
        a->action = A_RECEIVED; a->app = o->ctx; a->has_app = TRUE; a->ctx = &c_recv;
        w->r_out = A_RECEIVED; w->r_bytes = 0;
        return S_OK;
    }
    if (!o) return S_OK;
    if (w->dead) return E_WS_STATE;
    for (;;) {
        ULONG have = w->end - w->start, n;
        BYTE *p = buf + w->start;
        BOOL last;
        if (pong(w, a, TRUE)) return S_OK;
        if (!w->in_frame) {
            BYTE k;
            int got = wsf_parse(p, have, &w->f);
            if (got < 0) return E_WS_FORMAT;
            if (!got) goto more;
            k = w->f.op;
            /* 5.1: a client masks, a server does not. (A frame without a mask is let in when the program allows it.) */
            if (w->server ? !w->f.masked && !w->nomask : w->f.masked) return E_WS_FORMAT;
            if (!w->f.rsv && k >= WS_CLOSE && k <= WS_PONG) {
                BYTE *d = p + w->f.head;
                n = (ULONG)w->f.len;                              /* 125 at most (wsf_parse) */
                if (have < w->f.head + n) goto more;
                if (w->f.masked) wsf_mask(d, d, n, w->f.mask, 0);
                w->start += w->f.head + n;
                if (k == WS_PING) {
                    /* a second ping before the first could be answered: the last one counts (5.5.3) */
                    vx_memcpy(w->pdata, d, n);
                    w->np = (BYTE)n;
                    w->ping = TRUE;
                } else if (k == WS_CLOSE) {
                    USHORT st;
                    if (w->got_close) return E_WS_OPERATION;
                    if (!wsf_close(d, n, &st)) return E_WS_FORMAT;
                    w->got_close = TRUE;
                    n = n > 2 ? n - 2 : 0;
                    if (n && o->p) { vx_memcpy(o->p, d + 2, n); d = o->p - 2; }
                    a->b[0].close.reason = n ? d + 2 : NULL;
                    a->b[0].close.n = n;
                    a->b[0].close.status = st;
                    a->n = 1;
                    a->action = A_RECEIVED; a->type = T_CLOSE; a->app = o->ctx; a->has_app = TRUE; a->ctx = &c_recv;
                    w->r_out = A_RECEIVED; w->r_bytes = 0;
                    return S_OK;
                }
                continue;
            }
            if (w->got_close) return E_WS_OPERATION;
            if (k < 8) {
                if ((k == WS_CONT) != w->in_msg) return E_WS_FORMAT;
                if (k) { w->msg_first = p[0]; w->utf8 = 0; }
                w->in_msg = !w->f.fin;
            } else if (w->in_msg) return E_WS_FORMAT;             /* an extension's own control frame, inside a message */
            else w->msg_first = p[0];
            w->start += w->f.head;
            w->in_frame = TRUE;
            w->left = w->f.len;
            w->pos = 0;
            if (!w->left && !w->f.fin) { w->in_frame = FALSE; continue; }        /* nothing in it, more to come */
            continue;
        }
        n = have;
        if (n > w->left) n = (ULONG)w->left;
        if (o->p && n > o->n) n = o->n;
        if (!n && w->left) goto more;
        if (w->f.masked) wsf_mask(p, p, n, w->f.mask, w->pos);
        last = w->f.fin && n == w->left;
        if (kind_of(w, TRUE) == T_UTF8 && !w->noutf8) {
            w->utf8 = wsf_utf8(w->utf8, p, n);
            if (w->utf8 == WSF_BAD || (last && w->utf8)) return E_WS_FORMAT;
        }
        if (o->p) vx_memcpy(o->p, p, n);
        one(a, o->p ? o->p : p, n);
        w->left -= n;
        w->pos += n;
        if (!w->left) w->in_frame = FALSE;
        a->type = kind_of(w, last);
        if (!a->type) a->type = (ULONG)(BYTE)((w->f.fin ? 0x80 : 0) | w->f.rsv | w->f.op) << 1 | (w->left ? 1 : 0);
        a->action = A_RECEIVED; a->app = o->ctx; a->has_app = TRUE; a->ctx = &c_recv;
        w->r_out = A_RECEIVED;
        w->r_bytes = n;                                           /* they stay where they are until the program has them */
        return S_OK;
    more:
        if (w->start) {                                           /* to the front: the longest head and a control frame's data (139) always fit then */
            ULONG i;
            for (i = 0; i < have; i++) buf[i] = p[i];
            w->start = 0;
            w->end = have;
        }
        if (w->end >= w->rsize) return E_WS_FORMAT;               /* (cannot be) */
        one(a, buf + w->end, w->rsize - w->end);
        a->action = A_READ; a->app = o->ctx; a->has_app = TRUE; a->ctx = &c_recv;
        w->r_out = A_READ;
        w->r_bytes = w->rsize - w->end;
        return S_OK;
    }
}

VX_EXPORT HRESULT WINAPI vx_WebSocketGetAction(ws *w, ULONG queues, ws_buffer *b, ULONG *count, ULONG *action, ULONG *type, void **app, void **ctx)
{
    answer a;
    HRESULT r = S_OK;
    if (!b || !count || !*count || !action || !type || !ctx || !queues || queues > 3) return E_INVALIDARG;
    if (!enter(w)) return E_INVALIDARG;
    if (w->state != OPEN && w->state != ABORTED) return leave(w, E_WS_STATE);
    vx_memset(&a, 0, sizeof(a));
    a.b = b;
    a.room = *count;
    if (queues & 2 && FAILED(r = receiving(w, &a))) {
        /* the operation is over with it, and nothing more is read: what follows on the wire means nothing now */
        w->dead = TRUE;
        a.n = 0; a.type = 0; a.action = A_RECEIVED; a.ctx = NULL; a.app = w->recvq->ctx; a.has_app = TRUE;
        pop(&w->recvq, &w->recvend);
    } else if (!a.action && queues & 1) r = sending(w, &a);
    *count = a.n;
    *action = a.action;
    *type = a.type;
    *ctx = a.ctx;
    if (app && a.has_app) *app = a.app;
    return leave(w, r);
}

VX_EXPORT void WINAPI vx_WebSocketCompleteAction(ws *w, void *ctx, ULONG bytes)
{
    if (!enter(w)) return;
    if (ctx == &c_pong && w->p_out) w->p_out = w->wire = FALSE;
    else if (ctx == &c_send && w->s_out) {
        op *o = w->sendq;
        w->s_out = FALSE;
        if (o->sent) pop(&w->sendq, &w->sendend);                /* it was "sent" that the program has seen */
        else {
            w->wire = FALSE;
            o->done += w->s_bytes;
            /* not all of it went out: the operation ends here */
            if (bytes != w->s_bytes || o->done == (ULONG64)o->nhead + o->nextra + o->n) o->sent = TRUE;
        }
    } else if (ctx == &c_recv && w->r_out == A_READ) {
        w->r_out = 0;
        if (bytes > w->r_bytes) w->dead = TRUE;                  /* more than there was room for: nothing there is right */
        else w->end += bytes;
    } else if (ctx == &c_recv && w->r_out == A_RECEIVED) {
        w->r_out = 0;
        w->start += w->r_bytes;
        pop(&w->recvq, &w->recvend);
    }
    leave(w, S_OK);
}
