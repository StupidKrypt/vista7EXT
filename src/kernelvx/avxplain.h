/* avxplain.h - the ordinary instructions between AVX ones, for avxemu.c (which includes this).
 *
 * An exception costs thirty times what an instruction done in software does, and a loop that uses AVX has a few ordinary
 * instructions in every round: count, compare, jump. Left to the processor they cost a new exception each round. So
 * the usual ones are done here too, and a whole loop takes one exception.
 *
 * Only whole numbers in registers and memory, jumps, and what leaves the stack pointer where it was or higher: below
 * it, Windows keeps the exception that is being handled. Everything else (LOCK, SSE, x87, system calls, segments,
 * a memory access that fails) is not touched: FALSE, and the processor does it, with nothing changed before.
 * tests/avx/plain.h compares each with the processor. */
typedef struct {
    ULONG_PTR lo, hi;               /* where the code may go on: elsewhere avx_exception() has to look first */
    ULONG_PTR sp;                   /* the stack pointer at the exception */
} plain_ctx;

enum { F_CF = 1, F_PF = 4, F_AF = 0x10, F_ZF = 0x40, F_SF = 0x80, F_OF = 0x800, ARITH = F_CF | F_PF | F_AF | F_ZF | F_SF | F_OF };

static DWORD szp(ULONGLONG r, int bits)
{
    DWORD b = (DWORD)r & 0xFF;
    b ^= b >> 4;
    return (((0x9669 >> (b & 15)) & 1) ? F_PF : 0) | (r ? 0 : F_ZF) | (((r >> (bits - 1)) & 1) ? F_SF : 0);
}
static ULONGLONG cut_to(ULONGLONG x, int n) { return n == 8 ? x : n == 4 ? (DWORD)x : n == 2 ? (WORD)x : (BYTE)x; }
static LONGLONG signed_of(ULONGLONG x, int n) { return n == 8 ? (LONGLONG)x : n == 4 ? (LONG)x : n == 2 ? (SHORT)x : (signed char)x; }

/* add, or, adc, sbb, and, sub, xor, cmp */
static ULONGLONG arith(int op, ULONGLONG a, ULONGLONG b, int n, DWORD *fl)
{
    int bits = n * 8;
    DWORD f = 0, cin = (op == 2 || op == 3) ? *fl & F_CF : 0;
    ULONGLONG r, o;
    switch (op) {
    case 0: case 2:
        r = cut_to(a + b + cin, n);
        if (r < a || (cin && r == a)) f |= F_CF;
        o = (a ^ r) & (b ^ r);
        f |= (DWORD)(a ^ b ^ r) & F_AF;
        break;
    case 3: case 5: case 7:
        r = cut_to(a - b - cin, n);
        if (a < b || (cin && a == b)) f |= F_CF;
        o = (a ^ b) & (a ^ r);
        f |= (DWORD)(a ^ b ^ r) & F_AF;
        break;
    case 1: r = a | b; o = 0; break;
    case 4: r = a & b; o = 0; break;
    default: r = a ^ b; o = 0; break;
    }
    if ((o >> (bits - 1)) & 1) f |= F_OF;
    *fl = (*fl & ~ARITH) | f | szp(r, bits);
    return r;
}

static BOOL condition(int cc, DWORD f)
{
    BOOL y;
    switch (cc >> 1) {
    case 0: y = (f & F_OF) != 0; break;
    case 1: y = (f & F_CF) != 0; break;
    case 2: y = (f & F_ZF) != 0; break;
    case 3: y = (f & (F_CF | F_ZF)) != 0; break;
    case 4: y = (f & F_SF) != 0; break;
    case 5: y = (f & F_PF) != 0; break;
    case 6: y = !(f & F_SF) != !(f & F_OF); break;
    default: y = (f & F_ZF) || !(f & F_SF) != !(f & F_OF); break;
    }
    return y != (cc & 1);
}

/* a register's n bytes; without a REX prefix 4 to 7 are AH, CH, DH, BH */
static ULONGLONG reg_get(CONTEXT *c, int r, int n, BOOL rex)
{
    if (n == 1 && !rex && r >= 4) return (BYTE)(*gpr(c, r - 4) >> 8);
    return cut_to(*gpr(c, r), n);
}
static void reg_put(CONTEXT *c, int r, int n, BOOL rex, ULONGLONG x)
{
    ULONG_PTR *p = gpr(c, n == 1 && !rex && r >= 4 ? r - 4 : r);
    if (n == 8) *p = (ULONG_PTR)x;
    else if (n == 4) *p = (DWORD)x;
    else if (n == 2) *p = (*p & ~(ULONG_PTR)0xFFFF) | (WORD)x;
    else if (!rex && r >= 4) *p = (*p & ~(ULONG_PTR)0xFF00) | (ULONG_PTR)(BYTE)x << 8;
    else *p = (*p & ~(ULONG_PTR)0xFF) | (BYTE)x;
}
static LONG le32(const BYTE *p) { return *(const LONG UNALIGNED *)p; }

/* d->i holds the instruction's bytes (got of them) */
static BOOL plain_step(insn *d, CONTEXT *c, int got, const plain_ctx *w)
{
    const BYTE *p = d->i, *m;
    ULONG_PTR *ip = ip_of(c), next, ea = 0, to = 0;
    ULONGLONG a = 0, b, r;
    DWORD fl = c->EFlags;
    BOOL o16 = FALSE, rex = FALSE, has_mod = FALSE, mem = FALSE, rip = FALSE, jump = FALSE;
    int W = 0, R = 0, X = 0, B = 0, op, n, reg = 0, rm = 0, imm = 0, two_ = 0, x;
    for (; *p == 0x66 || *p == 0x2E || *p == 0x3E; p++) { if (*p == 0x66) o16 = TRUE; if (p - d->i > 10) return FALSE; }    /* (compilers fill up with these) */
#ifdef _WIN64
    if ((*p & 0xF0) == 0x40) { rex = TRUE; W = *p >> 3 & 1; R = (*p & 4) << 1; X = (*p & 2) << 2; B = (*p & 1) << 3; p++; }
#endif
    op = *p++;
    if (op == 0x0F) { two_ = 1; op = *p++; }
    n = W ? 8 : o16 ? 2 : 4;

    /* which have a ModRM byte, which a number behind it */
    if (two_) {
        if (op == 0x1F || (op >= 0x40 && op <= 0x4F) || (op >= 0x90 && op <= 0x9F) || op == 0xAF || op == 0xB6 || op == 0xB7 || op == 0xBE || op == 0xBF) has_mod = TRUE;
        else if (op >= 0x80 && op <= 0x8F) { if (o16) return FALSE; }
        else return FALSE;
        if (op >= 0x90 && op <= 0x9F) n = 1;
    } else if (op < 0x40) {
        if ((op & 7) > 5) return FALSE;
        has_mod = (op & 7) < 4;
        if (!(op & 1)) n = 1;
        if (!has_mod) imm = n == 1 ? 1 : n == 2 ? 2 : 4;
    } else switch (op) {
#ifdef _WIN64
        case 0x63:
            if (!W) return FALSE;
            has_mod = TRUE;
            break;
#endif
        case 0x69: has_mod = TRUE; imm = n == 2 ? 2 : 4; break;
        case 0x6B: case 0x83: case 0xC1: has_mod = TRUE; imm = 1; break;
        case 0x80: case 0xC0: case 0xC6: has_mod = TRUE; imm = 1; n = 1; break;
        case 0x81: case 0xC7: has_mod = TRUE; imm = n == 2 ? 2 : 4; break;
        case 0x84: case 0x88: case 0x8A: case 0xD0: case 0xD2: case 0xFE: case 0xF6: n = 1; has_mod = TRUE; break;
        case 0x85: case 0x89: case 0x8B: case 0x8D: case 0xD1: case 0xD3: case 0xF7: case 0xFF: has_mod = TRUE; break;
        case 0xA8: n = 1; imm = 1; break;
        case 0xA9: imm = n == 2 ? 2 : 4; break;
        case 0x90:
            if (B) return FALSE;
            break;
        case 0xEB: imm = 1; break;
        case 0xE9: if (o16) return FALSE; imm = 4; break;
        case 0xE8: if (o16) return FALSE; imm = 4; break;
        case 0xC3: if (o16) return FALSE; break;
        default:
            if (op >= 0x70 && op <= 0x7F) { imm = 1; break; }
            if (op >= 0xB8 && op <= 0xBF) { imm = W ? 8 : n == 2 ? 2 : 4; break; }
            if (op >= 0xB0 && op <= 0xB7) { n = 1; imm = 1; break; }
            if (op >= 0x50 && op <= 0x5F) { if (o16) return FALSE; break; }
#ifndef _WIN64
            if (op >= 0x40 && op <= 0x4F) break;            /* INC, DEC */
#endif
            return FALSE;
    }
    if (two_ && op >= 0x80 && op <= 0x8F) imm = 4;

    if (has_mod) {
        int mod = *p >> 6, lo = *p & 7;
        reg = ((*p >> 3) & 7) | R;
        p++;
        if (mod == 3) rm = lo | B;
        else {
            mem = TRUE;
            if (lo == 4) {
                int s = *p >> 6, ix = ((*p >> 3) & 7) | X, bs = *p & 7;
                p++;
                if (bs == 5 && !mod) { ea = (ULONG_PTR)(LONG_PTR)le32(p); p += 4; }
                else ea = *gpr(c, bs | B);
                if (ix != 4) ea += *gpr(c, ix) << s;
            } else if (lo == 5 && !mod) { ea = (ULONG_PTR)(LONG_PTR)le32(p); p += 4; rip = sizeof(void *) == 8; }
            else ea = *gpr(c, lo | B);
            if (mod == 1) ea += (LONG_PTR)(signed char)*p++;
            else if (mod == 2) { ea += (LONG_PTR)le32(p); p += 4; }
        }
    }
    if (!two_ && (op == 0xF6 || op == 0xF7) && (reg & 7) < 2) imm = n == 1 ? 1 : n == 2 ? 2 : 4;       /* TEST */
    m = p;
    p += imm;
    x = (int)(p - d->i);
    if (x > got || x > 15) return FALSE;
    next = *ip + x;
    if (rip) ea += next;
    b = imm == 1 ? (ULONGLONG)(LONGLONG)(signed char)*m : imm == 2 ? (ULONGLONG)(LONGLONG)*(const SHORT UNALIGNED *)m :
        imm == 4 ? (ULONGLONG)(LONGLONG)le32(m) : imm == 8 ? *(const ULONGLONG UNALIGNED *)m : 0;

    d->bad = FALSE;
    d->raised = 0;
#define GET(to, n)  do { if (mem) { to = 0; if (!rd(d, &to, ea, n)) return FALSE; } else to = reg_get(c, rm, n, rex); } while (0)
#define SET(x)      do { r = (x); if (mem) { if ((ea < w->sp && ea > w->sp - 0x10000) || !wr(d, ea, &r, n)) return FALSE; } else { if (!keeps(rm, n, r)) return FALSE; reg_put(c, rm, n, rex, r); } } while (0)
/* the stack pointer: whole, and never below where it was */
#define keeps(r_, n_, x_) (((r_) != 4 || ((n_) == 1 && !rex)) || ((n_) == (int)sizeof(void *) && (ULONG_PTR)(x_) >= w->sp))
    if (two_) {
        if (op == 0x1F) goto done;
        if (op >= 0x80 && op <= 0x8F) { if (condition(op & 15, fl)) { to = next + (LONG_PTR)(LONGLONG)b; jump = TRUE; } goto done; }
        if (op >= 0x90 && op <= 0x9F) { SET(condition(op & 15, fl)); goto done; }
        if (op >= 0x40 && op <= 0x4F) {
            GET(a, n);
            r = condition(op & 15, fl) ? a : reg_get(c, reg, n, rex);
        } else if (op == 0xAF) { GET(a, n); b = reg_get(c, reg, n, rex); goto multiply; }
        else {
            GET(a, op & 1 ? 2 : 1);
            r = op >= 0xBE ? cut_to((ULONGLONG)signed_of(a, op & 1 ? 2 : 1), n) : a;
        }
        if (!keeps(reg, n, r)) return FALSE;
        reg_put(c, reg, n, rex, r);
        goto done;
    }
    if (op < 0x40) {
        int o = op >> 3;
        switch (op & 6) {
        case 0: GET(a, n); r = arith(o, a, reg_get(c, reg, n, rex), n, &fl); if (o != 7) SET(r); break;
        case 2: GET(a, n); r = arith(o, reg_get(c, reg, n, rex), a, n, &fl); if (o != 7) { if (!keeps(reg, n, r)) return FALSE; reg_put(c, reg, n, rex, r); } break;
        default: r = arith(o, reg_get(c, 0, n, TRUE), cut_to(b, n), n, &fl); if (o != 7) reg_put(c, 0, n, TRUE, r); break;
        }
        goto done;
    }
    switch (op) {
#ifdef _WIN64
    case 0x63: GET(a, 4); r = (ULONGLONG)(LONGLONG)(LONG)a; if (!keeps(reg, 8, r)) return FALSE; reg_put(c, reg, 8, rex, r); break;
#else
    case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
    case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F:
        rm = op & 7; reg = op >> 3 & 1; goto incdec;
#endif
    case 0x69: case 0x6B: GET(a, n); b = cut_to(b, n);
multiply: {
            /* CF and OF: the product does not fit; the other flags are undefined (this processor's: as they were or by the result) */
            LONGLONG s = signed_of(a, n), t = signed_of(b, n);
            BOOL over;
            if (n == 8) {
                u128 q = mul(s < 0 ? 0 - (ULONGLONG)s : (ULONGLONG)s, t < 0 ? 0 - (ULONGLONG)t : (ULONGLONG)t);
                BOOL neg = (s < 0) != (t < 0);
                r = neg ? 0 - q.l : q.l;
                over = q.h || (neg ? q.l > 1ULL << 63 : q.l >> 63);
            } else { r = (ULONGLONG)(s * t); over = signed_of(r, n) != (LONGLONG)r; r = cut_to(r, n); }
            fl = (fl & ~(F_CF | F_OF)) | (over ? F_CF | F_OF : 0);
            if (!keeps(reg, n, r)) return FALSE;
            reg_put(c, reg, n, rex, r);
        }
        break;
    case 0x80: case 0x81: case 0x83:
        GET(a, n); r = arith(reg & 7, a, cut_to(b, n), n, &fl); if ((reg & 7) != 7) SET(r); break;
    case 0x84: case 0x85: GET(a, n); arith(4, a, reg_get(c, reg, n, rex), n, &fl); break;
    case 0x88: case 0x89: SET(reg_get(c, reg, n, rex)); break;
    case 0x8A: case 0x8B: GET(a, n); if (!keeps(reg, n, a)) return FALSE; reg_put(c, reg, n, rex, a); break;
    case 0x8D: if (!mem) return FALSE; r = cut_to(ea, n); if (!keeps(reg, n, r)) return FALSE; reg_put(c, reg, n, rex, r); break;
    case 0x90: break;
    case 0xA8: case 0xA9: arith(4, reg_get(c, 0, n, TRUE), cut_to(b, n), n, &fl); break;
    case 0xC0: case 0xC1: case 0xD0: case 0xD1: case 0xD2: case 0xD3: {
            int k = (op < 0xD0 ? (int)b : op < 0xD2 ? 1 : (int)*gpr(c, 1)) & (n == 8 ? 63 : 31), bits = n * 8, o = reg & 7;
            DWORD f = 0;
            if (o < 4 || o == 6 || k > bits) return FALSE;          /* (rotations; a count beyond a small register) */
            GET(a, n);
            if (!k) { if (!mem && n == 4) reg_put(c, rm, 4, rex, a); break; }
            if (o == 4) { r = cut_to(k > 63 ? 0 : a << k, n); if ((a >> (bits - k)) & 1) f |= F_CF; if (((r >> (bits - 1)) & 1) != (f & F_CF)) f |= F_OF; }
            else if (o == 5) { r = k > 63 ? 0 : a >> k; if ((a >> (k - 1)) & 1) f |= F_CF; if ((a >> (bits - 1)) & 1) f |= F_OF; }
            else { LONGLONG s = signed_of(a, n); r = cut_to((ULONGLONG)(s >> k), n); if ((s >> (k - 1)) & 1) f |= F_CF; }
            fl = (fl & ~ARITH) | f | szp(r, bits);
            SET(r);
        }
        break;
    case 0xC6: case 0xC7: if (reg & 7) return FALSE; SET(cut_to(b, n)); break;
    case 0xF6: case 0xF7:
        GET(a, n);
        if ((reg & 7) < 2) arith(4, a, cut_to(b, n), n, &fl);
        else if ((reg & 7) == 2) SET(cut_to(~a, n));
        else if ((reg & 7) == 3) { r = arith(5, 0, a, n, &fl); SET(r); }
        else return FALSE;
        break;
    case 0xFE: case 0xFF:
        if ((reg & 7) > 1) return FALSE;            /* (calls and jumps through a table: rare in a loop) */
        reg &= 7;
#ifndef _WIN64
incdec:
#endif
        GET(a, n);
        r = arith(reg ? 5 : 0, a, 1, n, &fl);
        fl = (fl & ~F_CF) | (c->EFlags & F_CF);
        SET(r);
        break;
    case 0xE8:
        a = next;
        if (*gpr(c, 4) - sizeof(void *) < w->sp || (to = next + (LONG_PTR)(LONGLONG)b) < w->lo || to >= w->hi || !wr(d, *gpr(c, 4) - sizeof(void *), &a, sizeof(void *))) return FALSE;
        *gpr(c, 4) -= sizeof(void *);
        jump = TRUE;
        break;
    case 0xC3:
        if (!rd(d, &a, *gpr(c, 4), sizeof(void *)) || (ULONG_PTR)a < w->lo || (ULONG_PTR)a >= w->hi) return FALSE;
        *gpr(c, 4) += sizeof(void *);
        to = (ULONG_PTR)a; jump = TRUE;
        break;
    case 0xE9: case 0xEB: to = next + (LONG_PTR)(LONGLONG)b; jump = TRUE; break;
    default:
        if (op >= 0x70 && op <= 0x7F) { if (condition(op & 15, fl)) { to = next + (LONG_PTR)(LONGLONG)b; jump = TRUE; } }
        else if (op >= 0xB8) { rm = (op & 7) | B; if (rm == 4) return FALSE; reg_put(c, rm, n, rex, cut_to(b, n)); }
        else if (op >= 0xB0 && op <= 0xB7) reg_put(c, (op & 7) | B, 1, rex, cut_to(b, 1));
        else if (op >= 0x58) {                      /* POP */
            rm = (op & 7) | B;
            if (rm == 4 || !rd(d, &a, *gpr(c, 4), sizeof(void *))) return FALSE;
            *gpr(c, 4) += sizeof(void *);
            *gpr(c, rm) = (ULONG_PTR)a;
        } else {                                    /* PUSH */
            a = *gpr(c, (op & 7) | B);
            if (*gpr(c, 4) - sizeof(void *) < w->sp || !wr(d, *gpr(c, 4) - sizeof(void *), &a, sizeof(void *))) return FALSE;
            *gpr(c, 4) -= sizeof(void *);
        }
    }
done:
    if (jump) {
        if (to < w->lo || to >= w->hi) return FALSE;
        next = to;
    }
    c->EFlags = fl;
    *ip = next;
    return TRUE;
#undef GET
#undef SET
#undef keeps
}
