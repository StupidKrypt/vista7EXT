/* qpc.c - QueryPerformanceCounter for Vista and 7, as fast as on Windows 10.
 *
 * Programs for Windows 10 read this counter all the time (browsers, Rust, .NET, games: several times a frame, a task, a
 * lock), because there it is one instruction, about 20 ns. Vista asks a timer on the mainboard (ACPI or HPET) through
 * the kernel: 1 to 6 us a call. The processors made since about 2008 have a counter that runs at a constant rate in
 * every state ("invariant TSC"), which is what Windows 10 uses. Here it carries the time on between two readings of the real
 * counter, which is still asked every 2^25 cycles (about 10 ms):
 *
 *   - Same start, same frequency: values can be compared with those of other processes, of Windows (DXGI, DWM, WASAPI),
 *     and QueryPerformanceFrequency stays right. They differ by some microseconds at most.
 *   - It never goes back: a new reading that lies behind what was told already is made up for by running a little slower.
 *   - The rate is measured (over 20 ms at first, then ever longer; until then the real counter answers). If it does not hold
 *     any more - after sleep, a move of a virtual machine -, everything begins again with the real counter.
 *   - No constant rate, or several processor sockets: the real counter, always. So where that is fast already (Windows 7 on
 *     many PCs). VX_NO_FAST_COUNTER=1 switches it off.
 *
 * Intel SDM vol. 3, 18.17 (time-stamp counter, invariant TSC: CPUID 80000007h EDX bit 8); Microsoft Learn, "Acquiring
 * high-resolution time stamps". */
#include "../common/vx.h"

#if VX_OS < 602
#ifndef VX_TSC
static __inline ULONGLONG read_tsc(void) { DWORD a, d; __asm__ volatile ("lfence\n\trdtsc" : "=a"(a), "=d"(d)); return (ULONGLONG)d << 32 | a; }
static BOOL constant_tsc(void)
{
    DWORD a = 0x80000000, b, c, d;
    ULONG node = 0;
    __asm__ volatile ("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    if (a < 0x80000007) return FALSE;
    a = 0x80000007;
    __asm__ volatile ("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    return (d & 0x100) && !(GetNumaHighestNodeNumber(&node) && node);
}
#define VX_TSC() read_tsc()
#define VX_REAL_COUNTER(q) QueryPerformanceCounter(q)
#define VX_CONSTANT_TSC() constant_tsc()
#endif

#define SHIFT 38                            /* rates: counts per 2^38 cycles */
#ifndef STRETCH_BITS
#define STRETCH_BITS 25
#endif
#define STRETCH (1u << STRETCH_BITS)        /* cycles from one reading of the real counter to the next */
#define LEARN (1u << 26)                    /* cycles before the rate is known well enough */
#define NARROW (1u << 17)                   /* a reading that took longer (another thread ran) says nothing */
enum { UNDECIDED, REAL, LEARNING, FAST };
static volatile LONG g_state;
static volatile LONG g_seq;                 /* odd: g_at is being written */
static struct { ULONGLONG tsc; LONGLONG count; ULONGLONG rate; } g_at;           /* from here on */
static struct { ULONGLONG tsc; LONGLONG count; } g_first;                        /* what the rate is measured from; under g_busy */
static ULONGLONG g_rate;                    /* the last one measured */
static volatile LONG g_busy;

static ULONGLONG divide(ULONGLONG n, ULONGLONG d)
{
#ifdef _WIN64
    return n / d;
#else
    ULONGLONG q = 0, r = 0;                 /* (32-bit code has no 64-bit division here) */
    int i;
    for (i = 63; i >= 0; i--) { r = r << 1 | (n >> i & 1); if (r >= d) { r -= d; q |= 1ULL << i; } }
    return q;
#endif
}

/* the real counter and the processor's at the same moment. FALSE: never undisturbed */
static BOOL both(ULONGLONG *tsc, LONGLONG *count, ULONGLONG *took)
{
    LARGE_INTEGER q;
    ULONGLONG a, b;
    static ULONGLONG best = NARROW;         /* the shortest so far; under g_busy */
    int i;
    for (i = 0; i < 4; i++) {
        a = VX_TSC();
        VX_REAL_COUNTER(&q);
        b = VX_TSC();
        *count = q.QuadPart;
        *tsc = b;
        *took = (b - a) / 2;                /* it was read about in the middle */
        if (b - a < best) best = b - a;
        if (b - a <= best + (best >> 1)) return TRUE;
    }
    return b - a < NARROW;
}

static ULONGLONG ahead(ULONGLONG cycles, ULONGLONG rate) { return cycles * rate >> SHIFT; }       /* cycles <= 2^25 */

static void begin_again(ULONGLONG tsc, LONGLONG count)
{
    g_first.tsc = tsc; g_first.count = count; g_rate = 0;
    InterlockedExchange(&g_state, LEARNING);
}

/* the rate from g_first to here. 0: not known yet; TRUE in *broken: it is no longer what it was */
static ULONGLONG measure(ULONGLONG tsc, LONGLONG count, BOOL *broken)
{
    ULONGLONG c = tsc - g_first.tsc, n = (ULONGLONG)(count - g_first.count), r;
    *broken = tsc < g_first.tsc || count < g_first.count;
    if (*broken || c < LEARN) return g_rate;
    while (n >> 25) { n >>= 1; c >>= 1; }
    if (!n) { *broken = TRUE; return 0; }
    r = divide(n << SHIFT, c);
    if (r >> 37) { *broken = TRUE; return 0; }
    if (g_rate && (r > g_rate ? r - g_rate : g_rate - r) > g_rate >> 10) *broken = TRUE;
    return r;
}

/* reads the real counter, and starts anew from there (one thread at a time). FALSE: another is at it, or it was disturbed */
static BOOL renew(LONGLONG *out)
{
    ULONGLONG tsc, took, c, rate, late;
    LONGLONG count, low;
    BOOL broken, sound;
    if (InterlockedCompareExchange(&g_busy, 1, 0)) return FALSE;
    sound = both(&tsc, &count, &took);
    *out = count;
    if (g_state == LEARNING) {
        if (sound) {
            rate = measure(tsc, count, &broken);
            if (broken) begin_again(tsc, count);
            else if (rate) {
                InterlockedIncrement(&g_seq);
                g_at.tsc = tsc; g_at.count = count + (LONGLONG)ahead(2 * took, rate) + 1; g_at.rate = g_rate = rate;     /* (not behind any value told before) */
                InterlockedIncrement(&g_seq);
                InterlockedExchange(&g_state, FAST);
            }
        }
        InterlockedExchange(&g_busy, 0);
        return TRUE;
    }
    /* what may have been told already */
    c = tsc - g_at.tsc;
    if (tsc < g_at.tsc) c = 0;
    low = g_at.count + (LONGLONG)ahead(c < STRETCH ? c : STRETCH, g_at.rate) + 1;
    if (!sound) {                                                 /* later, then */
        if (*out < low) *out = low;
        InterlockedExchange(&g_busy, 0);
        return TRUE;
    }
    rate = measure(tsc, count, &broken);
    count += (LONGLONG)ahead(took, rate);
    if (broken || (tsc < g_at.tsc && g_at.tsc - tsc > 1u << 20) || low - count > 1 << 16) {
        begin_again(tsc, count);
        InterlockedExchange(&g_busy, 0);
        return TRUE;
    }
    g_rate = rate;
    if (count < low) {
        late = (ULONGLONG)(low - count) << (SHIFT - STRETCH_BITS);          /* made up for until the next one */
        rate -= late < rate >> 6 ? late : rate >> 6;
        count = low;
    }
    InterlockedIncrement(&g_seq);
    g_at.tsc = tsc; g_at.count = count; g_at.rate = rate;
    InterlockedIncrement(&g_seq);
    *out = count;
    InterlockedExchange(&g_busy, 0);
    return TRUE;
}

static void decide(void)
{
    LARGE_INTEGER q;
    ULONGLONG t, tsc, took;
    LONGLONG count;
    DWORD e = GetLastError();
    LONG s = REAL;
    int i;
    if (InterlockedCompareExchange(&g_busy, 1, 0)) return;
    if (g_state == UNDECIDED) {
        if (VX_CONSTANT_TSC() && !GetEnvironmentVariableW(L"VX_NO_FAST_COUNTER", NULL, 0)) {
            t = VX_TSC();
            for (i = 0; i < 8; i++) VX_REAL_COUNTER(&q);
            if (VX_TSC() - t > 8 * 300) s = LEARNING;             /* 100 ns a call or more */
        }
        if (s == LEARNING && both(&tsc, &count, &took)) begin_again(tsc, count);
        else if (s == REAL) InterlockedExchange(&g_state, REAL);
    }
    InterlockedExchange(&g_busy, 0);
    SetLastError(e);
}

/* TRUE: reading it costs next to nothing (sysinfo.c) */
BOOL counter_is_fast(void) { return g_state == FAST; }

VX_EXPORT BOOL WINAPI vx_QueryPerformanceCounter(LARGE_INTEGER *q)
{
    LONG s, seq, tries;
    if (!q) return VX_REAL_COUNTER(q);
    for (tries = 0;; tries++) {
        s = g_state;
        if (s == FAST) {
            ULONGLONG tsc, from, rate;
            LONGLONG count;
            seq = g_seq;
            __asm__ volatile ("" ::: "memory");                   /* (these processors read in order) */
            from = g_at.tsc; count = g_at.count; rate = g_at.rate;
            tsc = VX_TSC();                                       /* (lfence: after the reads above) */
            __asm__ volatile ("" ::: "memory");
            if (!(seq & 1) && g_seq == seq) {
                if (tsc - from < STRETCH) { q->QuadPart = count + (LONGLONG)ahead(tsc - from, rate); return TRUE; }
                if (from - tsc < 1u << 20) { q->QuadPart = count; return TRUE; }        /* (another core's, a trace behind) */
                if (renew(&count)) { q->QuadPart = count; return TRUE; }
            }
            if (tries > 50) SwitchToThread(); else __asm__ volatile ("pause");
            continue;
        }
        if (s == REAL) return VX_REAL_COUNTER(q);
        if (s == UNDECIDED) decide();
        else {
            /* learning: the real counter; every so often a look whether the rate is known */
            LONGLONG count;
            ULONGLONG c = VX_TSC() - g_first.tsc;
            if (c >= LEARN && renew(&count)) { q->QuadPart = count; return TRUE; }
        }
        return VX_REAL_COUNTER(q);
    }
}
#endif
