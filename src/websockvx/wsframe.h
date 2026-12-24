/* wsframe.h - RFC 6455 in small: the head of a frame, the mask, the check of
 * UTF-8 across frames, and the answer to a key. For websockvx.c (websocket.dll)
 * and winhtvx's WebSockets. Everything read here comes from the other side of a
 * connection: each function takes how much there is and never reads past it. */
#ifndef VX_WSFRAME_H
#define VX_WSFRAME_H
#include "../common/vx.h"

__declspec(dllimport) BOOLEAN WINAPI SystemFunction036(PVOID buf, ULONG len);        /* RtlGenRandom (advapi32) */

enum { WS_CONT = 0, WS_TEXT = 1, WS_BIN = 2, WS_CLOSE = 8, WS_PING = 9, WS_PONG = 10 };

typedef struct {
    BYTE op, rsv, fin, masked;          /* rsv: the bits as they lie in the byte (0x70) */
    BYTE mask[4];
    ULONG64 len;
    DWORD head;                         /* bytes of the head itself */
} wsf_head;

/* 1: a whole head, 0: more bytes are needed, -1: not allowed */
static int wsf_parse(const BYTE *p, SIZE_T n, wsf_head *h)
{
    DWORD at = 2, i, more;
    if (n < 2) return 0;
    h->fin = p[0] >> 7;
    h->rsv = p[0] & 0x70;
    h->op = p[0] & 15;
    h->masked = p[1] >> 7;
    h->len = p[1] & 127;
    if (h->op >= 8 && (h->len > 125 || !h->fin)) return -1;           /* 5.5: control frames are short and whole */
    more = h->len == 126 ? 2 : h->len == 127 ? 8 : 0;
    if (more) {
        if (n < 2 + more) return 0;
        for (h->len = 0, i = 0; i < more; i++) h->len = h->len << 8 | p[at++];
        /* 5.2: the shortest form, and the highest bit of 64 is 0 */
        if (h->len < (more == 2 ? 126u : 65536u) || h->len >> 63) return -1;
    }
    if (h->masked) {
        if (n < at + 4) return 0;
        for (i = 0; i < 4; i++) h->mask[i] = p[at++];
    }
    h->head = at;
    return 1;
}

/* writes the head of a frame (14 bytes at most), returns its length */
static DWORD wsf_build(BYTE *p, BYTE first, ULONG64 len, const BYTE *mask)
{
    DWORD at = 2, i, more = len < 126 ? 0 : len < 65536 ? 2 : 8;
    p[0] = first;
    p[1] = (BYTE)((mask ? 0x80 : 0) | (more == 0 ? (BYTE)len : more == 2 ? 126 : 127));
    for (i = more; i--; ) p[at++] = (BYTE)(len >> (8 * i));
    for (i = 0; mask && i < 4; i++) p[at++] = mask[i];
    return at;
}

/* from[0] is byte number <pos> of the frame's data (only its lowest bits count) */
static void wsf_mask(BYTE *to, const BYTE *from, SIZE_T n, const BYTE *mask, DWORD pos)
{
    SIZE_T i;
    for (i = 0; i < n; i++) to[i] = from[i] ^ mask[(pos + i) & 3];
}

/* ---- UTF-8 (RFC 3629), piece by piece: 0 at the start, WSF_BAD: never valid again.
 * The state: how many bytes are to come (bits 0-1), and the range of the next (bits 8-23) */
#define WSF_BAD 0xFFFFFFFFu
static DWORD wsf_utf8(DWORD st, const BYTE *p, SIZE_T n)
{
    for (; n && st != WSF_BAD; n--) {
        BYTE c = *p++, lo = 0x80, hi = 0xBF, left;
        if (st) {
            if (c < (BYTE)(st >> 8) || c > (BYTE)(st >> 16)) return WSF_BAD;
            left = (BYTE)((st & 3) - 1);
        } else if (c < 0x80) continue;
        else if (c < 0xC2 || c > 0xF4) return WSF_BAD;
        else {
            left = c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
            if (c == 0xE0) lo = 0xA0;             /* overlong */
            if (c == 0xED) hi = 0x9F;             /* halves of UTF-16 pairs */
            if (c == 0xF0) lo = 0x90;
            if (c == 0xF4) hi = 0x8F;             /* past U+10FFFF */
        }
        st = left ? left | (DWORD)lo << 8 | (DWORD)hi << 16 : 0;
    }
    return st;
}

/* close codes that may stand in a frame, as Windows 8 to 11 take them */
static BOOL wsf_code(USHORT c) { return (c >= 1000 && c <= 1003) || (c >= 1007 && c <= 1011) || c >= 3000; }

/* the data of a close frame that came: FALSE when it is not allowed. status 1005: it has none */
static BOOL wsf_close(const BYTE *p, DWORD n, USHORT *status)
{
    *status = 1005;
    if (!n) return TRUE;
    if (n < 2 || n > 125) return FALSE;
    *status = (USHORT)(p[0] << 8 | p[1]);
    return wsf_code(*status) && wsf_utf8(0, p + 2, n - 2) == 0;
}

/* ---- the handshake ---------------------------------------------------------- */
static void wsf_base64(const BYTE *p, DWORD n, char *to)       /* n / 3 * 4 characters and a 0 */
{
    static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    DWORD i, v;
    for (i = 0; i < n; i += 3) {
        v = (DWORD)p[i] << 16 | (i + 1 < n ? p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        *to++ = abc[v >> 18]; *to++ = abc[v >> 12 & 63];
        *to++ = i + 1 < n ? abc[v >> 6 & 63] : '=';
        *to++ = i + 2 < n ? abc[v & 63] : '=';
    }
    *to = 0;
}

static BOOL wsf_newkey(char key[25])
{
    BYTE r[16];
    if (!SystemFunction036(r, sizeof(r))) return FALSE;
    wsf_base64(r, sizeof(r), key);
    return TRUE;
}

/* SHA-1 (FIPS 180-4) of up to 119 bytes: two blocks at most */
static BOOL wsf_sha1(const BYTE *p, DWORD n, BYTE out[20])
{
    DWORD h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 }, w[80], a, b, c, d, e, f, t, i, k, blocks = n < 56 ? 1 : 2;
    BYTE m[128];
    if (n > 119) return FALSE;
    vx_memset(m, 0, sizeof(m));
    vx_memcpy(m, p, n);
    m[n] = 0x80;
    m[blocks * 64 - 2] = (BYTE)(n * 8 >> 8);
    m[blocks * 64 - 1] = (BYTE)(n * 8);
#define ROL(x, s) ((x) << (s) | (x) >> (32 - (s)))
    for (k = 0; k < blocks; k++) {
        for (i = 0; i < 16; i++) w[i] = (DWORD)m[k * 64 + i * 4] << 24 | m[k * 64 + i * 4 + 1] << 16 | m[k * 64 + i * 4 + 2] << 8 | m[k * 64 + i * 4 + 3];
        for (; i < 80; i++) { t = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16]; w[i] = ROL(t, 1); }
        a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4];
        for (i = 0; i < 80; i++) {
            if (i < 20) f = ((b & c) | (~b & d)) + 0x5A827999;
            else if (i < 40) f = (b ^ c ^ d) + 0x6ED9EBA1;
            else if (i < 60) f = ((b & c) | (b & d) | (c & d)) + 0x8F1BBCDC;
            else f = (b ^ c ^ d) + 0xCA62C1D6;
            t = ROL(a, 5) + f + e + w[i];
            e = d; d = c; c = ROL(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
#undef ROL
    for (i = 0; i < 20; i++) out[i] = (BYTE)(h[i / 4] >> (24 - 8 * (i & 3)));
    return TRUE;
}

/* Sec-WebSocket-Accept for a key (at most 83 characters, a proper one has 24) */
static BOOL wsf_accept(const char *key, DWORD n, char out[29])
{
    static const char guid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    BYTE m[120], d[20];
    if (n > 83) return FALSE;
    vx_memcpy(m, key, n);
    vx_memcpy(m + n, guid, 36);
    if (!wsf_sha1(m, n + 36, d)) return FALSE;
    wsf_base64(d, 20, out);
    return TRUE;
}

static char wsf_low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static BOOL wsf_same(const char *a, DWORD na, const char *b, DWORD nb)          /* letters big or small */
{
    DWORD i;
    if (na != nb) return FALSE;
    for (i = 0; i < na; i++) if (wsf_low(a[i]) != wsf_low(b[i])) return FALSE;
    return TRUE;
}

/* the next part of a list "a, b ,c": FALSE at its end */
static BOOL wsf_part(const char **p, const char *end, const char **item, DWORD *n)
{
    const char *s = *p, *e;
    while (s < end && (*s == ' ' || *s == '\t' || *s == ',')) s++;
    if (s == end) return FALSE;
    for (e = s; e < end && *e != ','; e++) ;
    *p = e;
    while (e > s && (e[-1] == ' ' || e[-1] == '\t')) e--;
    *item = s;
    *n = (DWORD)(e - s);
    return TRUE;
}

static BOOL wsf_has(const char *list, DWORD n, const char *what)
{
    const char *p = list, *item;
    DWORD k;
    while (wsf_part(&p, list + n, &item, &k)) if (wsf_same(item, k, what, (DWORD)vx_strlen(what))) return TRUE;
    return FALSE;
}
#endif
