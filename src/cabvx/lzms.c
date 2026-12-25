/* cabvx - LZMS, one block.
 *
 * What the format looks like comes from 7-Zip's CPP/7zip/Compress/LzmsDecoder.cpp and .h
 * (Copyright (C) Igor Pavlov, LGPL-2.1-or-later): the numbers of symbols and states, the
 * tables, the order of the decisions, the rule for x86 code. The code here is written anew,
 * with every read and write checked, and the packer is VistaExt's own (THIRD_PARTY.md).
 *
 * Two streams share a block. From the front, 16 bits at a time: yes/no decisions, range
 * coded with a chance learned from the last 64 decisions in the same situation. From the
 * end, backwards: Huffman codes, made anew every so many symbols from how often each one
 * came, and plain bits. A block is a row of: a byte; a repeat from <back> bytes before; or
 * a repeat of differences ("delta": tables of numbers). Before packing, addresses in
 * x86 code are made absolute, so that calls to one place look the same. */
#include "cabvx_int.h"
#if VX_OS < 602
#include "../common/huffman.h"
#include "../common/lzfind.h"

#define NPOS 799
#define NLEN 54
static const BYTE pos_runs[31] = { 8, 0, 9, 7, 10, 15, 15, 20, 20, 30, 33, 40, 42, 45, 60, 73, 80, 85, 95, 105, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
static const BYTE len_more[NLEN] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2,
                                     2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 4, 5, 5, 6, 7, 8, 9, 10, 16, 30 };

typedef struct { ULONGLONG last; ULONG zeros; } chance;         /* the last 64 decisions, and how many were "no" */
typedef struct { ULONG n, every, left; ULONG freq[NPOS]; BYTE len[NPOS]; USHORT code[NPOS]; vx_huff_dec d; } table;    /* code: packing; the sorted symbols: unpacking */
enum { S_MAIN, S_MATCH, S_LZ, S_DELTA = S_LZ + 3, S_ALL = S_DELTA + 3 };
static const BYTE state_mask[S_ALL] = { 15, 31, 63, 63, 63, 63, 63, 63 };
typedef struct {
    ULONG pos_base[NPOS], len_base[NLEN];
    BYTE pos_more[NPOS];
    BOOL packs;
    ULONG state[S_ALL];
    chance chances[S_ALL][64];
    table lit, pos, len, power, delta;
    ULONG back[4]; ULONGLONG dback[4];      /* the last places (dback: with the power above bit 32) */
    ULONG before;                           /* the item before: 0 a byte, 1 a repeat, 2 differences */
    ULONG huff[VX_HUFF_WORK(NPOS)];
    LONG seen[65536];                       /* x86 */
} model;

static void remake(model *m, table *t)
{
    vx_huff_lengths(t->freq, t->n, 15, t->len, m->huff);
    if (m->packs) vx_huff_codes(t->len, t->n, t->code);
    else { t->d.sorted = t->code; vx_huff_sort(&t->d, t->len, t->n, TRUE); }
}
static void start_table(model *m, table *t, ULONG n, ULONG every)
{
    ULONG i;
    t->n = n; t->every = t->left = every;
    for (i = 0; i < n; i++) t->freq[i] = 1;
    remake(m, t);
}
static void count(model *m, table *t, ULONG sym)
{
    ULONG i;
    t->freq[sym]++;
    if (--t->left) return;
    remake(m, t);
    t->left = t->every;
    for (i = 0; i < t->n; i++) t->freq[i] = (t->freq[i] >> 1) + 1;
}

static ULONG slot(const ULONG *base, ULONG n, ULONG v)      /* the last one that begins at v or before */
{
    ULONG lo = 0, hi = n, mid;
    while (hi - lo > 1) { mid = (lo + hi) / 2; if (base[mid] <= v) lo = mid; else hi = mid; }
    return lo;
}

static void start_model(model *m, ULONG size, BOOL packs)
{
    ULONG i, j, n, at;
    m->packs = packs;
    for (i = n = 0; i < 31; i++) for (j = 0; j < pos_runs[i]; j++) m->pos_more[n++] = (BYTE)i;
    for (i = 0, at = 1; i < NPOS; i++) { m->pos_base[i] = at; at += 1u << m->pos_more[i]; }
    for (i = 0, at = 1; i < NLEN; i++) { m->len_base[i] = at; at += 1u << len_more[i]; }
    for (i = 0; i < S_ALL; i++) {
        m->state[i] = 0;
        for (j = 0; j < 64; j++) { m->chances[i][j].last = 0x55555555; m->chances[i][j].zeros = 48; }
    }
    for (i = 0; i < 4; i++) m->back[i] = m->dback[i] = i + 1;
    m->before = 0;
    n = size < 2 ? 0 : slot(m->pos_base, NPOS, size - 1) + 1;
    if (n < 2) n = 2;
    start_table(m, &m->lit, 256, 1024);
    start_table(m, &m->len, NLEN, 512);
    start_table(m, &m->power, 8, 512);
    start_table(m, &m->pos, n, 1024);
    start_table(m, &m->delta, n, 1024);
}

/* the chance (of 64) that the next decision is "no", and what it was */
static ULONG expect(const model *m, ULONG s) { ULONG z = m->chances[s][m->state[s]].zeros; return z ? z < 64 ? z : 63 : 1; }
static void learn(model *m, ULONG s, ULONG yes)
{
    chance *c = &m->chances[s][m->state[s]];
    c->zeros += (ULONG)(c->last >> 63) - yes;
    c->last = c->last << 1 | yes;
    m->state[s] = (m->state[s] << 1 | yes) & state_mask[s];
}

/* the i-th of the last places comes to the front (right after such an item its own place does not count) */
static ULONG again(ULONG *b, ULONG i) { ULONG v = b[i]; for (; i; i--) b[i] = b[i - 1]; return b[0] = v; }
static ULONGLONG again_d(ULONGLONG *b, ULONG i) { ULONGLONG v = b[i]; for (; i; i--) b[i] = b[i - 1]; return b[0] = v; }

/* Addresses in x86 code: relative ones that Windows' packer made absolute (<undo>: back).
 * Only near a place where the same address was used before within 64 KB, and near the last such place. */
static void x86_code(BYTE *p, ULONG size, LONG *seen, BOOL undo)
{
    LONG i, end = (LONG)size - 16, near_last = -1024;
    if (size <= 17) return;
    for (i = 0; i < 65536; i++) seen[i] = -65536;
    for (i = 1; i < end; i++) {
        const BYTE *c = p + i;
        BYTE *a;
        LONG reach = 1023, op;
        ULONG v;
        switch (*c) {
        case 0x48:                                      /* mov rax/rcx, [rip + x]; lea r, [rip + x] */
            if ((c[2] & 7) != 5 || !(c[1] == 0x8D || (c[1] == 0x8B && (c[2] == 0x05 || c[2] == 0x0D)))) continue;
            op = 3; break;
        case 0x4C:                                      /* lea r8.., [rip + x] */
            if ((c[2] & 7) != 5 || c[1] != 0x8D) continue;
            op = 3; break;
        case 0xE8: op = 1; reach = 511; break;          /* call */
        case 0xE9: i += 4; continue;                    /* jmp: left as it is */
        case 0xF0: if (c[1] != 0x83 || c[2] != 0x05) continue; op = 3; break;       /* lock add [x], imm8 */
        case 0xFF: if (c[1] != 0x15) continue; op = 2; break;                       /* call [x] */
        default: continue;
        }
        a = p + i + op;
        v = a[0] | a[1] << 8 | a[2] << 16 | (ULONG)a[3] << 24;
        if (i - near_last <= reach) {
            ULONG to = undo ? v - (ULONG)i : v + (ULONG)i;
            a[0] = (BYTE)to; a[1] = (BYTE)(to >> 8); a[2] = (BYTE)(to >> 16); a[3] = (BYTE)(to >> 24);
            if (undo) v = to;
        }
        v = (v + (ULONG)i) & 0xFFFF;
        i += op + 3;
        if (i - seen[v] <= 65535) near_last = i;
        seen[v] = i;
    }
}

/* ---- unpacking ----------------------------------------------------------------------- */
typedef struct {
    const BYTE *in; ULONG n;
    ULONG at, range, code;                  /* from the front */
    LONG end; ULONG bits; int have;         /* from the end: what lies before <end> is still to come */
    BOOL past;
} source;

static BOOL yes(model *m, source *r, ULONG s)
{
    ULONG bound;
    BOOL v;
    if (r->range <= 0xFFFF) {
        r->range <<= 16; r->code <<= 16;
        if (r->n - r->at < 2) r->past = TRUE;
        else { r->code |= r->in[r->at] | r->in[r->at + 1] << 8; r->at += 2; }
    }
    bound = (r->range >> 6) * expect(m, s);
    v = r->code >= bound;
    if (v) { r->range -= bound; r->code -= bound; } else r->range = bound;
    learn(m, s, v);
    return v;
}

static void fill(source *r)                 /* at least 16 bits; made-up ones when there are none left */
{
    if (r->have >= 16) return;
    r->end -= 2;
    if (r->end >= 0) r->bits |= (ULONG)(r->in[r->end] | r->in[r->end + 1] << 8) << (16 - r->have);
    r->have += 16;
}
static ULONG take(source *r, ULONG n)       /* at most 30 */
{
    ULONG v = 0;
    if (n > 16) { v = take(r, n - 16) << 16; n = 16; }
    if (!n) return 0;
    fill(r);
    v |= r->bits >> (32 - n);
    r->bits <<= n; r->have -= (int)n;
    return v;
}
static ULONG symbol(model *m, source *r, table *t)
{
    ULONG first = 0, index = 0, n, code, sym;
    fill(r);
    for (n = 1; ; n++) {                    /* (a full set of codes of 15 bits at the most: one always fits) */
        code = r->bits >> (32 - n);
        if (code - first < t->d.count[n]) break;
        index += t->d.count[n];
        first = (first + t->d.count[n]) << 1;
    }
    sym = t->d.sorted[index + code - first];
    r->bits <<= n; r->have -= (int)n;
    count(m, t, sym);
    return sym;
}
/* have the two streams met? */
static BOOL crossed(const source *r) { return r->past || r->end + 2 * (r->have / 16) < (LONG)r->at; }

static ULONG which(model *m, source *r, ULONG s) { return !yes(m, r, s + 1) ? 0 : !yes(m, r, s + 2) ? 1 : 2; }

NTSTATUS lzms_unpack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, void *work)
{
    model *m = work;
    source r;
    ULONG at = 0, len, s, back, power, i;
    if (nin < 8 || (nin & 1) || nin > 0x7FFFFFFE || nout > 0x7FFFFFFF) return XP_BAD;
    r.in = in; r.n = nin; r.at = 4; r.range = 0xFFFFFFFFu; r.past = FALSE;
    r.code = (ULONG)(in[0] | in[1] << 8) << 16 | in[2] | in[3] << 8;
    r.end = (LONG)nin; r.bits = 0; r.have = 0;
    if (r.code == 0xFFFFFFFFu) return XP_BAD;
    start_model(m, nout, FALSE);
    while (at < nout) {
        if (!yes(m, &r, S_MAIN)) {
            s = symbol(m, &r, &m->lit);
            if (crossed(&r)) return XP_BAD;
            out[at++] = (BYTE)s;
            m->before = 0;
            continue;
        }
        if (!yes(m, &r, S_MATCH)) {
            if (!yes(m, &r, S_LZ)) {
                s = symbol(m, &r, &m->pos);
                back = m->pos_base[s] + take(&r, m->pos_more[s]);
                for (i = 3; i; i--) m->back[i] = m->back[i - 1];
                m->back[0] = back;
            } else back = again(m->back, which(m, &r, S_LZ) + (m->before == 1));
            s = symbol(m, &r, &m->len);
            len = m->len_base[s] + take(&r, len_more[s]);
            if (crossed(&r) || len > nout - at || back > at) return XP_BAD;
            for (; len; len--, at++) out[at] = out[at - back];
            m->before = 1;
        } else {
            ULONGLONG d;
            if (!yes(m, &r, S_DELTA)) {
                power = symbol(m, &r, &m->power);
                s = symbol(m, &r, &m->delta);
                d = (ULONGLONG)power << 32 | (m->pos_base[s] + take(&r, m->pos_more[s]));
                for (i = 3; i; i--) m->dback[i] = m->dback[i - 1];
                m->dback[0] = d;
            } else d = again_d(m->dback, which(m, &r, S_DELTA) + (m->before == 2));
            power = (ULONG)(d >> 32); back = (ULONG)d;
            s = symbol(m, &r, &m->len);
            len = m->len_base[s] + take(&r, len_more[s]);
            if (crossed(&r) || len > nout - at || back > at >> power || (back << power) + (1u << power) > at) return XP_BAD;
            back <<= power;
            for (i = 1u << power; len; len--, at++) out[at] = (BYTE)(out[at - i] + out[at - back] - out[at - back - i]);
            m->before = 2;
        }
    }
    if (r.range <= 0xFFFF) {
        r.code <<= 16;
        if (r.n - r.at < 2) return XP_BAD;
        r.code |= r.in[r.at] | r.in[r.at + 1] << 8;
        r.at += 2;
    }
    if (r.code || crossed(&r)) return XP_BAD;           /* it ends at nought: something was damaged */
    x86_code(out, nout, m->seen, TRUE);
    return 0;
}

/* ---- packing ------------------------------------------------------------------------- */
typedef struct {
    BYTE *out;
    ULONG at, end;                          /* free: from at to end */
    ULONGLONG low; ULONG range, held, nheld;        /* held: a word that a carry may still change, and the 0xFFFFs after it */
    ULONG bits; int have;
    BOOL first, full;
} sink;

static void carry_on(sink *w)
{
    if ((ULONG)w->low < 0xFFFF0000u || w->low >> 32) {
        ULONG v = w->held, over = (ULONG)(w->low >> 32);
        do {
            v = (v + over) & 0xFFFF;
            if (w->first) w->first = FALSE;             /* (the first word is always nought: it is not written) */
            else if (w->end - w->at < 2) w->full = TRUE;
            else { w->out[w->at] = (BYTE)v; w->out[w->at + 1] = (BYTE)(v >> 8); w->at += 2; }
            v = 0xFFFF;
        } while (--w->nheld);
        w->held = (ULONG)w->low >> 16;
    }
    w->nheld++;
    w->low = (w->low & 0xFFFF) << 16;
}
static void say(model *m, sink *w, ULONG s, ULONG v)
{
    ULONG bound;
    if (w->range <= 0xFFFF) { w->range <<= 16; carry_on(w); }
    bound = (w->range >> 6) * expect(m, s);
    if (v) { w->low += bound; w->range -= bound; } else w->range = bound;
    learn(m, s, v);
}
static void give(sink *w, ULONG v, ULONG n)
{
    if (n > 16) { give(w, v >> 16, n - 16); v &= 0xFFFF; n = 16; }
    w->bits = w->bits << n | v;
    if ((w->have += (int)n) < 16) return;
    w->have -= 16;
    if (w->end - w->at < 2) { w->full = TRUE; return; }
    v = w->bits >> w->have;
    w->end -= 2;
    w->out[w->end] = (BYTE)v; w->out[w->end + 1] = (BYTE)(v >> 8);
}
static void tell(model *m, sink *w, table *t, ULONG sym) { give(w, t->code[sym], t->len[sym]); count(m, t, sym); }

#define FAR_BACK (1u << 20)
static ULONG chain_window(ULONG block) { ULONG w = 1024; while (w < block && w < FAR_BACK) w <<= 1; return w; }

/* the packer works on a copy of the block, for x86_code */
SIZE_T lzms_work(BOOL pack, ULONG block)
{
    return sizeof(model) + (pack ? LZ_FIND_WORK(chain_window(block)) * sizeof(ULONG) + block : 0);
}

NTSTATUS lzms_pack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got, void *work)
{
    model *m = work;
    ULONG *chains = (ULONG *)(m + 1), window = chain_window(nin), at = 0, i, tail;
    BYTE *p = (BYTE *)(chains + LZ_FIND_WORK(window));
    lz_find f;
    sink w = { out };
    vx_memcpy(p, in, nin);
    x86_code(p, nin, m->seen, FALSE);
    start_model(m, nin, TRUE);
    lz_start(&f, p, nin, window, 48, chains);
    w.end = nout & ~1u; w.range = 0xFFFFFFFFu; w.nheld = 1; w.first = TRUE;
    while (at < nin && !w.full) {
        ULONG back = 0, len = lz_longest(&f, at, nin - at, &back), best = 0, which_ = 0, j = m->before == 1, other, s;
        if (len == 3 && back > 4096) len = 0;                       /* three bytes cost less than such a place */
        for (i = 0; i < 3; i++) if (m->back[i + j] <= at) {
            ULONG l = lz_same(p + at, p + at - m->back[i + j], nin - at);
            if (l > best) { best = l; which_ = i; }
        }
        if (best < 2) best = 0;
        if (best && best + 2 >= len) len = 0; else best = 0;
        if (len && len < 32 && nin - at > len && lz_longest(&f, at + 1, nin - at - 1, &other) > len + 1) len = 0;
        if (!len && !best) {
            say(m, &w, S_MAIN, 0);
            tell(m, &w, &m->lit, p[at++]);
            m->before = 0;
            continue;
        }
        say(m, &w, S_MAIN, 1);
        say(m, &w, S_MATCH, 0);
        if (best) {
            len = best;
            say(m, &w, S_LZ, 1);
            say(m, &w, S_LZ + 1, which_ > 0);
            if (which_) say(m, &w, S_LZ + 2, which_ > 1);
            again(m->back, which_ + j);
        } else {
            say(m, &w, S_LZ, 0);
            s = slot(m->pos_base, NPOS, back);
            tell(m, &w, &m->pos, s);
            give(&w, back - m->pos_base[s], m->pos_more[s]);
            for (i = 3; i; i--) m->back[i] = m->back[i - 1];
            m->back[0] = back;
        }
        s = slot(m->len_base, NLEN, len);
        tell(m, &w, &m->len, s);
        give(&w, len - m->len_base[s], len_more[s]);
        at += len;
        m->before = 1;
    }
    for (i = 0; i < 4; i++) carry_on(&w);
    if (w.have) give(&w, 0, 16 - w.have);
    if (w.full) return XP_SMALL;
    tail = (nout & ~1u) - w.end;
    for (i = 0; i < tail; i++) out[w.at + i] = out[w.end + i];
    *got = w.at + tail;
    return 0;
}
#endif
