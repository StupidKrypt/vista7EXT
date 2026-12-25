/* mdnswire.h - names and records of DNS messages (RFC 1035, 4.1), as mDNS sends
 * them (RFC 6762, 18). Everything here may come from anyone on the network:
 * nothing is read outside [msg, msg + size), and pointers in names only lead
 * backwards, so that none goes round in circles. */
#ifndef VX_MDNSWIRE_H
#define VX_MDNSWIRE_H
#include "../common/vx.h"

#define MW_NAME 256                     /* a name: length bytes and labels, ends in a 0 (255 at most) */
#define T_A 1
#define T_PTR 12
#define T_TXT 16
#define T_AAAA 28
#define T_SRV 33
#define T_ANY 255

static inline WORD mw_16(const BYTE *p) { return (WORD)(p[0] << 8 | p[1]); }
static inline DWORD mw_32(const BYTE *p) { return (DWORD)mw_16(p) << 16 | mw_16(p + 2); }
static inline void mw_put16(BYTE *p, DWORD v) { p[0] = (BYTE)(v >> 8); p[1] = (BYTE)v; }
static inline void mw_put32(BYTE *p, DWORD v) { mw_put16(p, v >> 16); mw_put16(p + 2, v & 0xFFFF); }

static inline DWORD mw_len(const BYTE *name)
{
    DWORD n = 0;
    while (name[n]) n += name[n] + 1u;
    return n + 1;
}

static inline BYTE mw_low(BYTE c) { return c >= 'A' && c <= 'Z' ? (BYTE)(c + 32) : c; }

/* the same name? (length bytes are below 64, so they are not mistaken for letters) */
static inline BOOL mw_same(const BYTE *a, const BYTE *b)
{
    DWORD n = mw_len(a), i;
    if (mw_len(b) != n) return FALSE;
    for (i = 0; i < n; i++) if (mw_low(a[i]) != mw_low(b[i])) return FALSE;
    return TRUE;
}

/* the name at <at>, without compression; returns how many bytes it takes there, 0 if it is none */
static DWORD mw_name(const BYTE *msg, DWORD size, DWORD at, BYTE out[MW_NAME])
{
    DWORD n = 0, used = 0, from = at, k;
    for (;;) {
        if (at >= size) return 0;
        k = msg[at];
        if (!k) { out[n] = 0; return used ? used : at + 1 - from; }
        if ((k & 0xC0) == 0xC0) {
            DWORD to;
            if (at + 2 > size) return 0;
            to = mw_16(msg + at) & 0x3FFF;
            if (!used) used = at + 2 - from;
            if (to >= at) return 0;
            at = to;
            size = at + 256 < size ? at + 256 : size;        /* (longer than any name) */
            continue;
        }
        if (k > 63 || at + 1 + k > size || n + k + 2 > MW_NAME) return 0;
        vx_memcpy(out + n, msg + at, k + 1);
        n += k + 1;
        at += k + 1;
    }
}

static BOOL mw_is(const char *u, const char *low)
{
    for (; *low; u++, low++) if (mw_low((BYTE)*u) != (BYTE)*low) return FALSE;
    return TRUE;
}

/* L"My printer._ipp._tcp.local" as labels. What stands before a service's type is one label,
 * dots and all (RFC 6763, 4.3); elsewhere a dot ends one, "\." does not. */
static BOOL mw_text(const WCHAR *text, BYTE out[MW_NAME])
{
    char u[1024];
    int len = WideCharToMultiByte(CP_UTF8, 0, text, -1, u, sizeof(u), NULL, NULL), i, one = 0, start, dot;
    DWORD n = 0, k = 0;
    if (len <= 1) return FALSE;
    len--;
    if (u[len - 1] == '.' && len > 1 && u[len - 2] != '\\') len--;
    u[len] = 0;
    for (i = len - 6; i > 0; i--)                            /* the last "._tcp." or "._udp." */
        if (mw_is(u + i, "._tcp.") || mw_is(u + i, "._udp.")) {
            start = i;
            while (start > 0 && u[start - 1] != '.') start--;
            if (start > 1 && u[start] == '_') {
                one = start - 1;                             /* the dot before "_ipp" */
                dot = one;
                while (dot > 0 && u[dot - 1] != '.') dot--;
                if (one - dot == 4 && mw_is(u + dot, "_sub")) one = 0;        /* a subtype: "_x._sub._ipp._tcp" */
            }
            break;
        }
    out[0] = 0;
    for (i = 0; i <= len; i++) {
        BYTE c = (BYTE)u[i];
        if (i == len || (c == '.' && (i == one || i > one))) {
            if (!k || n + 1 >= MW_NAME) return FALSE;
            out[n] = (BYTE)k;
            n += k + 1;
            k = 0;
            if (i == len) break;
            continue;
        }
        if (c == '\\' && i + 1 < len && (u[i + 1] == '.' || u[i + 1] == '\\')) c = (BYTE)u[++i];
        if (k == 63 || n + k + 2 >= MW_NAME) return FALSE;
        out[n + ++k] = c;
    }
    out[n] = 0;
    return TRUE;
}

/* labels as text, dots in a label as they are (as Windows shows an instance's name) */
static void mw_show(const BYTE *name, WCHAR out[MW_NAME])
{
    char u[MW_NAME];
    DWORD n = 0, k;
    while (*name && n + *name + 1 < MW_NAME) {
        if (n) u[n++] = '.';
        for (k = *name++; k; k--) u[n++] = (char)*name++;
    }
    u[n] = 0;
    if (!MultiByteToWideChar(CP_UTF8, 0, u, -1, out, MW_NAME)) out[0] = 0;
}

/* a record of a message */
typedef struct { BYTE name[MW_NAME]; WORD type, cls; DWORD ttl, data, len; int section; } mw_rr;
typedef struct { const BYTE *msg; DWORD size, at; WORD left[4]; int section; } mw_walk;

static BOOL mw_begin(mw_walk *w, const BYTE *msg, DWORD size)
{
    int i;
    if (size < 12) return FALSE;
    w->msg = msg; w->size = size; w->at = 12; w->section = 0;
    for (i = 0; i < 4; i++) w->left[i] = mw_16(msg + 4 + 2 * i);
    return TRUE;
}

/* the next one: questions (section 0) have a name, type and class only. FALSE: the end, or not understood */
static BOOL mw_next(mw_walk *w, mw_rr *r)
{
    DWORD n;
    while (w->section < 4 && !w->left[w->section]) w->section++;
    if (w->section > 3) return FALSE;
    w->left[w->section]--;
    r->section = w->section;
    n = mw_name(w->msg, w->size, w->at, r->name);
    if (!n || w->at + n + 4 > w->size) return FALSE;
    w->at += n;
    r->type = mw_16(w->msg + w->at);
    r->cls = mw_16(w->msg + w->at + 2);
    w->at += 4;
    r->ttl = r->data = r->len = 0;
    if (!w->section) return TRUE;
    if (w->at + 6 > w->size) return FALSE;
    r->ttl = mw_32(w->msg + w->at);
    r->len = mw_16(w->msg + w->at + 4);
    r->data = w->at + 6;
    if (r->data + r->len > w->size) return FALSE;
    w->at = r->data + r->len;
    return TRUE;
}

/* a record's data without compression: at most <room> bytes into <out>; -1: too long or damaged */
static int mw_data(const mw_walk *w, const mw_rr *r, BYTE *out, DWORD room)
{
    DWORD head = r->type == T_SRV ? 6 : 0, used;
    BYTE name[MW_NAME];
    if (r->type != T_SRV && r->type != T_PTR) {
        if (r->len > room) return -1;
        vx_memcpy(out, w->msg + r->data, r->len);
        return (int)r->len;
    }
    if (r->len <= head) return -1;
    used = mw_name(w->msg, w->size, r->data + head, name);
    if (used != r->len - head || head + mw_len(name) > room) return -1;
    vx_memcpy(out, w->msg + r->data, head);
    vx_memcpy(out + head, name, mw_len(name));
    return (int)(head + mw_len(name));
}

/* a message being made */
typedef struct { BYTE *b; DWORD n, room; } mw_msg;
static void mw_new(mw_msg *m, WORD id, WORD flags)
{
    vx_memset(m->b, 0, 12);
    mw_put16(m->b, id);
    mw_put16(m->b + 2, flags);
    m->n = 12;
}
static inline void mw_count(mw_msg *m, int section) { mw_put16(m->b + 4 + 2 * section, mw_16(m->b + 4 + 2 * section) + 1u); }
static BOOL mw_ask(mw_msg *m, const BYTE *name, WORD type, WORD cls)
{
    DWORD n = mw_len(name);
    if (m->n + n + 4 > m->room) return FALSE;
    vx_memcpy(m->b + m->n, name, n);
    mw_put16(m->b + m->n + n, type);
    mw_put16(m->b + m->n + n + 2, cls);
    m->n += n + 4;
    mw_count(m, 0);
    return TRUE;
}
static BOOL mw_add(mw_msg *m, int section, const BYTE *name, WORD type, WORD cls, DWORD ttl, const BYTE *data, DWORD len)
{
    DWORD n = mw_len(name);
    BYTE *p = m->b + m->n + n;
    if (m->n + n + 10 + len > m->room) return FALSE;
    vx_memcpy(m->b + m->n, name, n);
    mw_put16(p, type);
    mw_put16(p + 2, cls);
    mw_put32(p + 4, ttl);
    mw_put16(p + 8, len);
    vx_memcpy(p + 10, data, len);
    m->n += n + 10 + len;
    mw_count(m, section);
    return TRUE;
}
#endif
