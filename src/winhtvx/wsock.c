/* wsock.c - the WebSocket functions of WinHTTP (Windows 8) for Vista and 7,
 * over a connection of our own (ws_int.h says why).
 *
 * Microsoft Learn: WinHttpWebSocketCompleteUpgrade, ...Send, ...Receive,
 * ...Shutdown, ...Close, ...QueryCloseStatus, WINHTTP_WEB_SOCKET_ASYNC_RESULT,
 * the options WINHTTP_OPTION_WEB_SOCKET_...; what they leave open is as in
 * Windows 8.1's winhttp.dll (tests/vm/ws/scripts.h has what it answers).
 *
 * Reading: one reader at a time, a thread of the pool or, on a synchronous
 * handle, the caller. It reads into a buffer of the socket's own and hands on
 * under the lock, so a receive that is cancelled never writes into the
 * program's memory afterwards. Writing: whoever holds <wire> writes, in this
 * order: the rest of a frame, a pong, the program's message, the close frame.
 * It tries first; only what does not go at once is left to a thread of the pool
 * (as in Windows: a small message is sent and reported before Send returns).
 * So the reader never waits for the other side to read. */
#include "ws_int.h"
#if VX_OS < 602

#define IN_ROOM 0x4000
enum { OP_SEND = WINHTTP_WEB_SOCKET_SEND_OPERATION, OP_RECEIVE = WINHTTP_WEB_SOCKET_RECEIVE_OPERATION, OP_CLOSE = WINHTTP_WEB_SOCKET_CLOSE_OPERATION,
       OP_SHUTDOWN = WINHTTP_WEB_SOCKET_SHUTDOWN_OPERATION, OP_NONE = 99 };
enum { C_NONE, C_WANTED, C_WRITING, C_SENT };

typedef struct sock {
    struct sock *next;
    DWORD id;                           /* for timers: a number is not used again, an address is */
    volatile LONG refs;
    volatile LONG gone;
    conn *c;
    BOOL async;
    WINHTTP_STATUS_CALLBACK cb;
    DWORD cbflags;
    DWORD_PTR ctx;
    CRITICAL_SECTION cs;
    DWORD dead;                         /* what ended the connection; every later call says it again */
    /* reading */
    BOOL reading;
    BYTE *in; DWORD in_at, in_n;
    wsf_head f; BOOL in_frame; ULONG64 left; DWORD pos;
    BYTE kind;                          /* of the message under way: WS_TEXT, WS_BIN, 0 */
    DWORD utf8;
    BOOL got_close; USHORT code; BYTE why[123]; DWORD why_n;
    BOOL r_on; BYTE *r_buf; DWORD r_len, r_got; int r_type; DWORD r_err; HANDLE r_ev;
    /* writing */
    volatile LONG wire;
    BYTE *out; DWORD out_at, out_n;     /* sealed, on its way */
    BOOL pong; BYTE pong_data[125]; DWORD pong_n;
    BOOL w_on, w_begun; const BYTE *w_buf; DWORD w_len, w_at; int w_type; DWORD w_err; HANDLE w_ev;
    BYTE w_mask[4];
    BYTE kind_out;                      /* of the message the program is in the middle of */
    DWORD last_sent;
    /* closing */
    int c_state; BOOL c_shutdown; BYTE c_data[125]; DWORD c_n;
    BOOL x_on, x_done; DWORD x_err; HANDLE x_ev;
    BOOL x_late;                        /* the time for the other side's close is over */
    DWORD close_ms, alive_ms;
    HANDLE timer, alive;
} sock;
static sock *g_socks;
static SRWLOCK g_lock = SRWLOCK_INIT;

static sock *find_sock(HINTERNET h, DWORD id)
{
    sock *w;
    if (!g_socks) return NULL;
    AcquireSRWLockShared(&g_lock);
    for (w = g_socks; w && (id ? w->id != id : (HINTERNET)w != h); w = w->next) ;
    if (w) InterlockedIncrement(&w->refs);
    ReleaseSRWLockShared(&g_lock);
    return w;
}

static void sock_put(sock *w)
{
    HINTERNET h = (HINTERNET)w;
    if (InterlockedDecrement(&w->refs)) return;
    if (w->cb && (w->cbflags & WINHTTP_CALLBACK_FLAG_HANDLES)) w->cb(h, w->ctx, WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING, &h, sizeof(h));
    conn_free(w->c);
    if (w->r_ev) CloseHandle(w->r_ev);
    if (w->w_ev) CloseHandle(w->w_ev);
    if (w->x_ev) CloseHandle(w->x_ev);
    ws_free(w->in);
    ws_free(w->out);
    DeleteCriticalSection(&w->cs);
    ws_free(w);
}

/* ---- telling the program (never under the lock) ---------------------------------- */
static void tell(sock *w, DWORD status, void *info, DWORD len)
{
    if (w->cb && (w->cbflags & status)) w->cb((HINTERNET)w, w->ctx, status, info, len);
}

static void tell_error(sock *w, int op, DWORD e)
{
    WINHTTP_WEB_SOCKET_ASYNC_RESULT a;
    vx_memset(&a, 0, sizeof(a));
    a.AsyncResult.dwError = e;
    a.Operation = (WINHTTP_WEB_SOCKET_OPERATION)op;
    tell(w, WINHTTP_CALLBACK_STATUS_REQUEST_ERROR, &a, sizeof(a));
}

/* what came to its end; collected under the lock, told after it */
typedef struct { BOOL sent, received, closed, shut; DWORD sent_err, received_err, closed_err, shut_err; WINHTTP_WEB_SOCKET_STATUS s, r; } ends;

static void end_send(sock *w, ends *x, DWORD e)
{
    if (!w->w_on) return;
    w->w_on = FALSE;
    w->w_err = e;
    x->sent = TRUE;
    x->sent_err = e;
    x->s.dwBytesTransferred = w->w_len;
    x->s.eBufferType = (WINHTTP_WEB_SOCKET_BUFFER_TYPE)w->w_type;
}
static void end_receive(sock *w, ends *x, DWORD e, DWORD n, int type)
{
    if (!w->r_on) return;
    w->r_on = FALSE;
    w->r_err = e;
    w->r_got = n;
    w->r_type = type;
    x->received = TRUE;
    x->received_err = e;
    x->r.dwBytesTransferred = n;
    x->r.eBufferType = (WINHTTP_WEB_SOCKET_BUFFER_TYPE)type;
}
static void end_close(sock *w, ends *x, DWORD e)
{
    HANDLE t = w->timer;
    if (!w->x_on) return;
    w->x_on = FALSE;
    w->x_done = TRUE;
    w->x_err = e;
    w->timer = NULL;
    if (t) DeleteTimerQueueTimer(NULL, t, NULL);
    x->closed = TRUE;
    x->closed_err = e;
}
static void end_shutdown(sock *w, ends *x, DWORD e)
{
    if (!w->c_shutdown) return;
    w->c_shutdown = FALSE;
    w->w_err = e;
    x->shut = TRUE;
    x->shut_err = e;
}

/* the connection is of no use any more */
static void die(sock *w, ends *x, DWORD e)
{
    if (!w->dead) w->dead = e;
    end_send(w, x, w->dead);
    end_receive(w, x, w->dead, 0, 0);
    end_shutdown(w, x, w->dead);
    end_close(w, x, w->x_late ? ERR_TIMEOUT : w->dead);
    conn_stop(w->c);
}

static void announce(sock *w, const ends *x)
{
    if (!w->async) {
        if (x->sent || x->shut) SetEvent(w->w_ev);
        if (x->received) SetEvent(w->r_ev);
        if (x->closed) SetEvent(w->x_ev);
        return;
    }
    if (x->sent) { if (x->sent_err) tell_error(w, OP_SEND, x->sent_err); else tell(w, WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE, (void *)&x->s, sizeof(x->s)); }
    if (x->received) { if (x->received_err) tell_error(w, OP_RECEIVE, x->received_err); else tell(w, WINHTTP_CALLBACK_STATUS_READ_COMPLETE, (void *)&x->r, sizeof(x->r)); }
    if (x->shut) { if (x->shut_err) tell_error(w, OP_SHUTDOWN, x->shut_err); else tell(w, WINHTTP_CALLBACK_STATUS_SHUTDOWN_COMPLETE, NULL, 0); }
    if (x->closed) { if (x->closed_err) tell_error(w, OP_CLOSE, x->closed_err); else tell(w, WINHTTP_CALLBACK_STATUS_CLOSE_COMPLETE, NULL, 0); }
}

/* both sides have said goodbye */
static void maybe_closed(sock *w, ends *x)
{
    if (w->x_on && w->c_state == C_SENT && w->got_close) { conn_bye(w->c); end_close(w, x, 0); }
}

/* ---- writing ------------------------------------------------------------------------ */
/* a frame of the side's own, whole, sealed into <out> */
static DWORD control(sock *w, BYTE op, const BYTE *data, DWORD n)
{
    BYTE *p = w->out + conn_front(w->c), mask[4];
    DWORD k;
    if (!SystemFunction036(mask, 4)) return ERROR_WINHTTP_INTERNAL_ERROR;
    k = wsf_build(p, 0x80 | op, n, mask);
    wsf_mask(p + k, data, n, mask, 0);
    w->out_at = 0;
    return conn_seal(w->c, w->out, k + n, &w->out_n);
}

/* (under the lock) the next piece into <out>; FALSE: there is none */
static BOOL next_piece(sock *w, ends *x, DWORD *err)
{
    BYTE *p = w->out + conn_front(w->c);
    DWORD room = conn_piece(w->c), k = 0, n;
    *err = 0;
    if (w->w_on && w->w_begun) {
        if (w->w_at == w->w_len) { w->w_begun = FALSE; end_send(w, x, 0); return FALSE; }        /* it is out */
    } else {
        if (w->c_state == C_WRITING) { w->c_state = C_SENT; end_shutdown(w, x, 0); maybe_closed(w, x); return FALSE; }
        if (w->pong) { w->pong = FALSE; *err = control(w, WS_PONG, w->pong_data, w->pong_n); return TRUE; }
        if (!w->w_on) {
            if (w->c_state != C_WANTED) return FALSE;
            w->c_state = C_WRITING;
            *err = control(w, WS_CLOSE, w->c_data, w->c_n);
            return TRUE;
        }
        w->w_begun = TRUE;
        w->w_at = 0;
        if (!SystemFunction036(w->w_mask, 4)) { *err = ERROR_WINHTTP_INTERNAL_ERROR; return TRUE; }
        {
            BOOL text = w->w_type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE || w->w_type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE;
            BOOL last = w->w_type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE || w->w_type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE;
            BYTE op = w->kind_out ? WS_CONT : text ? WS_TEXT : WS_BIN;
            k = wsf_build(p, (BYTE)((last ? 0x80 : 0) | op), w->w_len, w->w_mask);
            w->kind_out = last ? 0 : text ? WS_TEXT : WS_BIN;
        }
    }
    n = min(room - k, w->w_len - w->w_at);
    wsf_mask(p + k, w->w_buf + w->w_at, n, w->w_mask, w->w_at);
    w->w_at += n;
    w->out_at = 0;
    *err = conn_seal(w->c, w->out, k + n, &w->out_n);
    return TRUE;
}

static DWORD WINAPI writer(LPVOID p);

/* writes what there is to write; <mine>: the caller has <wire> already and may wait */
static void pump(sock *w, BOOL mine)
{
    BOOL wait = mine;
    for (;;) {
        ends x;
        DWORD e = 0, k;
        BOOL more = TRUE, any;
        vx_memset(&x, 0, sizeof(x));
        if (!mine && InterlockedCompareExchange(&w->wire, 1, 0)) return;            /* who has it looks again before leaving */
        mine = FALSE;
        while (more) {
            while (!e && w->out_n) {
                if (w->dead) { e = w->dead; break; }
                e = wait ? conn_send(w->c, w->out + w->out_at, w->out_n, &k) : conn_try(w->c, w->out + w->out_at, w->out_n, &k);
                if (!e && !k) {
                    if (wait) { e = ERR_CONN; break; }
                    InterlockedIncrement(&w->refs);
                    if (w->async && QueueUserWorkItem(writer, w, WT_EXECUTELONGFUNCTION)) return;               /* it goes on, with <wire> */
                    sock_put(w);
                    wait = TRUE;
                    continue;
                }
                w->out_at += k;
                w->out_n -= k;
                w->last_sent = GetTickCount();
            }
            EnterCriticalSection(&w->cs);
            if (!e && !(e = w->dead)) more = next_piece(w, &x, &e);
            if (e) { w->out_n = 0; die(w, &x, e == ERR_CANCEL && w->dead ? w->dead : e); more = FALSE; }
            LeaveCriticalSection(&w->cs);
        }
        any = x.sent || x.shut || x.closed || x.received;
        InterlockedExchange(&w->wire, 0);
        if (any) announce(w, &x);
        EnterCriticalSection(&w->cs);                                                /* something new meanwhile? */
        more = !w->dead && (w->pong || w->w_on || w->c_state == C_WANTED || w->c_state == C_WRITING);
        LeaveCriticalSection(&w->cs);
        if (!more) return;
    }
}

static DWORD WINAPI writer(LPVOID p)
{
    pump(p, TRUE);
    sock_put(p);
    return 0;
}

/* ---- reading ------------------------------------------------------------------------ */
enum { F_MORE, F_IDLE, F_TOLD, F_PONG, F_BAD };

/* (under the lock) takes what lies in the buffer, as far as it is wanted */
static int feed(sock *w, ends *x)
{
    for (;;) {
        DWORD n = w->in_n - w->in_at, k;
        const BYTE *p = w->in + w->in_at;
        if (!w->r_on && !w->x_on) return F_IDLE;
        if (w->got_close) return F_IDLE;
        if (!w->in_frame) {
            int r = wsf_parse(p, n, &w->f);
            if (r < 0) return F_BAD;
            if (!r) return F_MORE;
            if (w->f.masked || w->f.rsv) return F_BAD;                               /* 5.1, 5.2 */
            if (w->f.op < 8) {
                if (w->f.op > WS_BIN || (w->f.op == WS_CONT) != (w->kind != 0)) return F_BAD;
                if (w->f.op) { w->kind = w->f.op; w->utf8 = 0; }
            } else if (w->f.op > WS_PONG) return F_BAD;
            w->in_at += w->f.head;
            w->in_frame = TRUE;
            w->left = w->f.len;
            continue;
        }
        if (w->f.op >= 8) {
            k = (DWORD)w->left;                                                      /* (125 at most) */
            if (n < k) return F_MORE;
            w->in_at += k;
            w->in_frame = FALSE;
            if (w->f.op == WS_PING) { vx_memcpy(w->pong_data, p, k); w->pong_n = k; w->pong = TRUE; return F_PONG; }      /* 5.5.3: only the last must be answered */
            if (w->f.op == WS_PONG) continue;
            if (!wsf_close(p, k, &w->code)) return F_BAD;
            w->why_n = k > 2 ? k - 2 : 0;
            vx_memcpy(w->why, p + 2, w->why_n);
            w->got_close = TRUE;
            end_receive(w, x, 0, 0, WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE);
            maybe_closed(w, x);
            return F_TOLD;
        }
        if (w->left && !n) return F_MORE;
        k = w->left < n ? (DWORD)w->left : n;
        if (w->r_on && k > w->r_len) k = w->r_len;
        if (w->kind == WS_TEXT && w->r_on && (w->utf8 = wsf_utf8(w->utf8, p, k)) == WSF_BAD) return F_BAD;
        if (w->r_on) vx_memcpy(w->r_buf, p, k);
        w->in_at += k;
        w->left -= k;
        {
            BOOL over = !w->left, last = over && w->f.fin, text = w->kind == WS_TEXT, wanted = w->r_on;
            if (over) w->in_frame = FALSE;
            if (last) { w->kind = 0; if (wanted && text && w->utf8) return F_BAD; }
            if (!wanted || (!k && !last)) continue;                                  /* (closing: thrown away. An empty part: nothing to tell) */
            end_receive(w, x, 0, k, last ? (text ? WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE : WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE)
                                         : (text ? WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE : WINHTTP_WEB_SOCKET_BINARY_FRAGMENT_BUFFER_TYPE));
            return F_TOLD;
        }
    }
}

/* reads until nobody wants anything any more. The caller has set <reading>. */
static void read_on(sock *w)
{
    for (;;) {
        ends x;
        DWORD e = 0, n;
        int r;
        vx_memset(&x, 0, sizeof(x));
        EnterCriticalSection(&w->cs);
        r = w->dead ? F_IDLE : feed(w, &x);
        if (r == F_BAD) die(w, &x, ERR_ANSWER);
        if (r == F_IDLE) { w->reading = FALSE; LeaveCriticalSection(&w->cs); return; }
        LeaveCriticalSection(&w->cs);
        if (r == F_PONG) { pump(w, FALSE); continue; }
        if (r != F_MORE) {
            announce(w, &x);
            continue;                                        /* (the next receive may be there already) */
        }
        if (w->in_at) {                                      /* only this thread touches the buffer */
            ws_move(w->in, w->in + w->in_at, w->in_n - w->in_at);
            w->in_n -= w->in_at;
            w->in_at = 0;
        }
        e = conn_read(w->c, w->in + w->in_n, IN_ROOM - w->in_n, &n);
        if (e || !n) {
            EnterCriticalSection(&w->cs);
            die(w, &x, e ? e : ERR_CONN);
            LeaveCriticalSection(&w->cs);
            announce(w, &x);
        } else w->in_n += n;
    }
}
static DWORD WINAPI reader(LPVOID p)
{
    read_on(p);
    sock_put(p);
    return 0;
}

/* (<reading> has just been set) */
static void start_reader(sock *w)
{
    if (!w->async) { read_on(w); return; }
    InterlockedIncrement(&w->refs);
    if (!QueueUserWorkItem(reader, w, WT_EXECUTELONGFUNCTION)) reader(w);
}

/* ---- the handle ------------------------------------------------------------------------ */
static VOID CALLBACK keep_alive(PVOID id, BOOLEAN fired)
{
    sock *w = find_sock(NULL, (DWORD)(DWORD_PTR)id);
    BOOL on;
    if (!w) return;
    EnterCriticalSection(&w->cs);
    on = !w->dead && !w->got_close && w->c_state == C_NONE && !w->pong && !w->w_on && GetTickCount() - w->last_sent + 1000 > w->alive_ms;
    if (on) { w->pong = TRUE; w->pong_n = 0; }              /* a pong nobody asked for, as Windows 8.1 sends (RFC 6455, 5.5.3) */
    LeaveCriticalSection(&w->cs);
    if (on) pump(w, FALSE);
    sock_put(w);
}

static VOID CALLBACK too_late(PVOID id, BOOLEAN fired)
{
    sock *w = find_sock(NULL, (DWORD)(DWORD_PTR)id);
    ends x;
    if (!w) return;
    vx_memset(&x, 0, sizeof(x));
    EnterCriticalSection(&w->cs);
    if (w->x_on) { w->x_late = TRUE; die(w, &x, ERR_TIMEOUT); }
    LeaveCriticalSection(&w->cs);
    announce(w, &x);
    sock_put(w);
}

static DWORD registry_ms(void)          /* Learn, option flags: the default interval can be set on the PC */
{
    HKEY k;
    DWORD v = 0, n = sizeof(v), type = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\WebSocket", 0, KEY_QUERY_VALUE, &k)) return 30000;
    if (RegQueryValueExW(k, L"KeepaliveInterval", NULL, &type, (BYTE *)&v, &n) || type != REG_DWORD) v = 0;
    RegCloseKey(k);
    return v >= 15000 ? v : 30000;
}

HINTERNET sock_new(taken *t, DWORD_PTR ctx)
{
    static volatile LONG ids;
    sock *w = ws_alloc(sizeof(*w));
    HINTERNET h = (HINTERNET)w;
    if (!w) goto no;
    InitializeCriticalSection(&w->cs);
    w->in = ws_alloc(IN_ROOM);
    w->out = ws_alloc(conn_room(t->c));
    w->r_ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    w->w_ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    w->x_ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!w->in || !w->out || !w->r_ev || !w->w_ev || !w->x_ev) {
        w->refs = 1;
        sock_put(w);
        goto no;
    }
    w->id = (DWORD)InterlockedIncrement(&ids);
    w->refs = 1;
    w->c = t->c;
    w->c->recv_ms = INFINITE;                                /* a WebSocket may be silent for as long as it likes */
    w->async = t->async;
    w->cb = t->cb;
    w->cbflags = t->cbflags;
    w->ctx = ctx;
    w->close_ms = 10000;
    w->alive_ms = registry_ms();
    w->last_sent = GetTickCount();
    AcquireSRWLockExclusive(&g_lock);
    w->next = g_socks;
    g_socks = w;
    ReleaseSRWLockExclusive(&g_lock);
    if (!CreateTimerQueueTimer(&w->alive, NULL, keep_alive, (PVOID)(DWORD_PTR)w->id, w->alive_ms, w->alive_ms, WT_EXECUTEDEFAULT)) w->alive = NULL;
    if (w->cb && (w->cbflags & WINHTTP_CALLBACK_FLAG_HANDLES)) w->cb(h, w->ctx, WINHTTP_CALLBACK_STATUS_HANDLE_CREATED, &h, sizeof(h));
    return h;
no:
    conn_free(t->c);
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return NULL;
}

BOOL sock_is(HINTERNET h)
{
    sock *w = find_sock(h, 0);
    if (w) sock_put(w);
    return w != NULL;
}

BOOL sock_close(HINTERNET h)
{
    sock **pp, *w;
    ends x;
    HANDLE t;
    if (!g_socks) return FALSE;
    AcquireSRWLockExclusive(&g_lock);
    for (pp = &g_socks; *pp && (HINTERNET)*pp != h; pp = &(*pp)->next) ;
    if ((w = *pp)) *pp = w->next;
    ReleaseSRWLockExclusive(&g_lock);
    if (!w) return FALSE;
    vx_memset(&x, 0, sizeof(x));
    EnterCriticalSection(&w->cs);
    t = w->alive;
    w->alive = NULL;
    die(w, &x, ERR_CANCEL);
    LeaveCriticalSection(&w->cs);
    if (t) DeleteTimerQueueTimer(NULL, t, NULL);
    announce(w, &x);
    sock_put(w);
    return TRUE;
}

BOOL sock_callback(HINTERNET h, WINHTTP_STATUS_CALLBACK cb, DWORD flags, WINHTTP_STATUS_CALLBACK *old)
{
    sock *w = find_sock(h, 0);
    if (!w) return FALSE;
    EnterCriticalSection(&w->cs);
    *old = w->cb;
    w->cb = cb;
    w->cbflags = flags;
    LeaveCriticalSection(&w->cs);
    sock_put(w);
    return TRUE;
}

BOOL sock_set(HINTERNET h, DWORD option, LPVOID buf, DWORD len, BOOL *ret)
{
    sock *w = find_sock(h, 0);
    DWORD e = 0, v;
    if (!w) return FALSE;
    if (option == WINHTTP_OPTION_CONTEXT_VALUE) {
        if (!buf || len != sizeof(DWORD_PTR)) e = ERROR_INSUFFICIENT_BUFFER; else w->ctx = *(DWORD_PTR *)buf;
    } else if (option == WINHTTP_OPTION_WEB_SOCKET_CLOSE_TIMEOUT || option == WINHTTP_OPTION_WEB_SOCKET_KEEPALIVE_INTERVAL) {
        if (!buf || len != sizeof(DWORD)) e = ERROR_INVALID_PARAMETER;
        else if (v = *(DWORD *)buf, option == WINHTTP_OPTION_WEB_SOCKET_CLOSE_TIMEOUT) w->close_ms = v;
        else if (v < 15000) e = ERROR_INVALID_PARAMETER;
        else {
            EnterCriticalSection(&w->cs);
            w->alive_ms = v;
            if (w->alive) ChangeTimerQueueTimer(NULL, w->alive, v, v);
            LeaveCriticalSection(&w->cs);
        }
    } else e = ERR_TYPE;
    sock_put(w);
    SetLastError(e);
    *ret = !e;
    return TRUE;
}

BOOL sock_get(HINTERNET h, DWORD option, LPVOID buf, LPDWORD len, BOOL *ret)
{
    sock *w = find_sock(h, 0);
    DWORD e = 0;
    if (!w) return FALSE;
    if (!len || option == WINHTTP_OPTION_WEB_SOCKET_CLOSE_TIMEOUT || option == WINHTTP_OPTION_WEB_SOCKET_KEEPALIVE_INTERVAL) e = ERROR_INVALID_PARAMETER;
    else if (option == WINHTTP_OPTION_CONTEXT_VALUE) {
        if (!buf || *len < sizeof(DWORD_PTR)) e = ERROR_INSUFFICIENT_BUFFER; else *(DWORD_PTR *)buf = w->ctx;
        *len = sizeof(DWORD_PTR);
    } else if (option == WINHTTP_OPTION_HANDLE_TYPE) {
        if (!buf || *len < sizeof(DWORD)) e = ERROR_INSUFFICIENT_BUFFER; else *(DWORD *)buf = 5 /* WINHTTP_HANDLE_TYPE_WEBSOCKET */;
        *len = sizeof(DWORD);
    } else e = ERR_TYPE;
    sock_put(w);
    SetLastError(e);
    *ret = !e;
    return TRUE;
}

/* ---- the functions ------------------------------------------------------------------------ */
VX_EXPORT HINTERNET WINAPI vx_WinHttpWebSocketCompleteUpgrade(HINTERNET h, DWORD_PTR ctx)
{
    taken t;
    DWORD e;
    HINTERNET w;
    VX_TRACE("WinHttpWebSocketCompleteUpgrade");
    if (!h) { SetLastError(ERROR_INVALID_HANDLE); return NULL; }
    if (sock_is(h)) { SetLastError(ERR_TYPE); return NULL; }
    if ((e = req_take(h, &t))) { SetLastError(e); return NULL; }
    if ((w = sock_new(&t, ctx))) SetLastError(0);
    return w;
}

VX_EXPORT DWORD WINAPI vx_WinHttpWebSocketSend(HINTERNET h, WINHTTP_WEB_SOCKET_BUFFER_TYPE type, PVOID buf, DWORD len)
{
    sock *w;
    DWORD e = 0;
    BYTE kind;
    VX_TRACE("WinHttpWebSocketSend");
    if (!(w = find_sock(h, 0))) return ERROR_INVALID_HANDLE;
    kind = type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE || type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE ? WS_TEXT : WS_BIN;
    EnterCriticalSection(&w->cs);
    if (w->dead) e = w->dead;
    else if ((DWORD)type > WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE || (!buf && len)) e = ERROR_INVALID_PARAMETER;
    else if (w->w_on || w->c_state != C_NONE || w->x_on || w->x_done) e = ERROR_INVALID_OPERATION;
    else if (w->kind_out && w->kind_out != kind) e = ERROR_INVALID_PARAMETER;       /* one message is of one kind */
    else {
        w->w_on = TRUE;
        w->w_begun = FALSE;
        w->w_buf = buf;
        w->w_len = len;
        w->w_at = 0;
        w->w_type = type;
    }
    LeaveCriticalSection(&w->cs);
    if (!e) {
        pump(w, FALSE);
        if (!w->async) { WaitForSingleObject(w->w_ev, INFINITE); e = w->w_err; }
    }
    sock_put(w);
    return e;
}

VX_EXPORT DWORD WINAPI vx_WinHttpWebSocketReceive(HINTERNET h, PVOID buf, DWORD len, DWORD *got, WINHTTP_WEB_SOCKET_BUFFER_TYPE *type)
{
    sock *w;
    DWORD e = 0;
    BOOL run = FALSE;
    VX_TRACE("WinHttpWebSocketReceive");
    if (!(w = find_sock(h, 0))) return ERROR_INVALID_HANDLE;
    EnterCriticalSection(&w->cs);
    if (!buf || !len || (!w->async && (!got || !type))) e = ERROR_INVALID_PARAMETER;
    else if (w->dead) e = w->dead;
    else if (w->r_on || w->got_close || w->x_on || w->x_done) e = ERROR_INVALID_OPERATION;
    else {
        w->r_on = TRUE;
        w->r_buf = buf;
        w->r_len = len;
        run = !w->reading;
        w->reading = TRUE;
    }
    LeaveCriticalSection(&w->cs);
    if (!e) {
        if (run) start_reader(w);
        if (!w->async) {
            WaitForSingleObject(w->r_ev, INFINITE);
            if (!(e = w->r_err)) { *got = w->r_got; *type = (WINHTTP_WEB_SOCKET_BUFFER_TYPE)w->r_type; }
        }
    }
    sock_put(w);
    return e;
}

/* what a close frame may say. 1005 stands for one without a code */
static DWORD farewell(sock *w, USHORT code, const void *why, DWORD n)
{
    if ((!why && n) || n > 123 || (code == 1005 ? n != 0 : !wsf_code(code))) return ERROR_INVALID_PARAMETER;
    if (wsf_utf8(0, why, n)) return ERR_ANSWER;             /* (Windows 8.1's error for a reason that is not UTF-8) */
    if (w->c_state != C_NONE) return 0;
    w->c_n = 0;
    if (code != 1005) {
        w->c_data[0] = (BYTE)(code >> 8);
        w->c_data[1] = (BYTE)code;
        vx_memcpy(w->c_data + 2, why, n);
        w->c_n = n + 2;
    }
    return 0;
}

VX_EXPORT DWORD WINAPI vx_WinHttpWebSocketShutdown(HINTERNET h, USHORT code, PVOID why, DWORD n)
{
    sock *w;
    DWORD e;
    VX_TRACE("WinHttpWebSocketShutdown");
    if (!(w = find_sock(h, 0))) return ERROR_INVALID_HANDLE;
    EnterCriticalSection(&w->cs);
    if (w->dead) e = w->dead;
    else if (!(e = farewell(w, code, why, n))) {
        if (w->c_state != C_NONE || w->w_on || w->x_on || w->x_done) e = ERROR_INVALID_OPERATION;
        else { w->c_state = C_WANTED; w->c_shutdown = TRUE; }
    }
    LeaveCriticalSection(&w->cs);
    if (!e) {
        pump(w, FALSE);
        if (!w->async) { WaitForSingleObject(w->w_ev, INFINITE); e = w->w_err; }
    }
    sock_put(w);
    return e;
}

VX_EXPORT DWORD WINAPI vx_WinHttpWebSocketClose(HINTERNET h, USHORT code, PVOID why, DWORD n)
{
    sock *w;
    DWORD e;
    BOOL run = FALSE, done = FALSE;
    ends x;
    VX_TRACE("WinHttpWebSocketClose");
    if (!(w = find_sock(h, 0))) return ERROR_INVALID_HANDLE;
    vx_memset(&x, 0, sizeof(x));
    EnterCriticalSection(&w->cs);
    if ((e = farewell(w, code, why, n))) ;
    else if (w->dead) e = w->dead;
    else if (w->w_on || w->x_on || w->c_shutdown) e = ERROR_INVALID_OPERATION;
    else if (w->x_done) { x.closed = TRUE; done = TRUE; }    /* closed already: that is what was wanted */
    else {
        w->x_on = TRUE;
        end_receive(w, &x, ERR_CANCEL, 0, 0);
        if (w->c_state == C_NONE) w->c_state = C_WANTED;
        maybe_closed(w, &x);
        if (w->x_on) {
            if (!CreateTimerQueueTimer(&w->timer, NULL, too_late, (PVOID)(DWORD_PTR)w->id, w->close_ms, 0, WT_EXECUTEONLYONCE)) w->timer = NULL;
            run = !w->reading && !w->got_close;
            if (run) w->reading = TRUE;
        }
    }
    LeaveCriticalSection(&w->cs);
    if (!e) {
        announce(w, &x);
        if (!done) {
            pump(w, FALSE);
            if (run) start_reader(w);
        }
        if (!w->async) { WaitForSingleObject(w->x_ev, INFINITE); e = done ? 0 : w->x_err; }
    }
    sock_put(w);
    return e;
}

VX_EXPORT DWORD WINAPI vx_WinHttpWebSocketQueryCloseStatus(HINTERNET h, USHORT *code, PVOID why, DWORD n, DWORD *used)
{
    sock *w;
    DWORD e = 0;
    VX_TRACE("WinHttpWebSocketQueryCloseStatus");
    if (!(w = find_sock(h, 0))) return ERROR_INVALID_HANDLE;
    EnterCriticalSection(&w->cs);
    if (!code || !used || (!why && n)) e = ERROR_INVALID_PARAMETER;
    else if (!w->got_close) e = ERROR_INVALID_OPERATION;
    else {
        *code = w->code;
        *used = w->why_n;
        if (why && n < w->why_n) e = ERROR_INSUFFICIENT_BUFFER;
        else if (why) vx_memcpy(why, w->why, w->why_n);
    }
    LeaveCriticalSection(&w->cs);
    sock_put(w);
    return e;
}
#endif
