/* div64.c - division of 64-bit numbers for the 32-bit build, which the compiler calls by this name. It is usually
 * part of the compiler's runtime library, which VistaExt is built without. */
#ifdef __i386__
unsigned long long __cdecl __udivdi3(unsigned long long n, unsigned long long d)
{
    unsigned int hi = (unsigned int)(n >> 32), lo = (unsigned int)n, q1, q0, r, d0 = (unsigned int)d;
    unsigned long long q = 0, bit = 1;
    if (!(d >> 32)) {                                  /* digit by digit, in base 2^32 */
        __asm__("divl %4" : "=a"(q1), "=d"(r) : "a"(hi), "d"(0), "r"(d0) : "cc");
        __asm__("divl %4" : "=a"(q0), "=d"(r) : "a"(lo), "d"(r), "r"(d0) : "cc");
        return (unsigned long long)q1 << 32 | q0;
    }
    while (d < n && !(d >> 63)) { d <<= 1; bit <<= 1; }
    for (; bit; bit >>= 1, d >>= 1) if (n >= d) { n -= d; q |= bit; }
    return q;
}
#endif
