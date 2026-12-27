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
 *   - Nobody waits for another thread: one that is stopped (a profiler, a garbage collector) or ended while it reads the
 *     real counter only means that the others read it themselves until it goes on.
 *   - No constant rate, several processor sockets, or cores whose counters turn out not to agree: the real counter, always. So where that is fast already (Windows 7 on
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
/* from here on: the last one is g_slot[g_gen & 1]. The next goes into the other, then g_gen counts on: whoever copies one and
 * finds g_gen unchanged has it whole, and there is never a moment without one. Written under g_busy */
typedef struct { ULONGLONG tsc; LONGLONG count; ULONGLONG rate; } point;
static point g_slot[2];
static volatile LONG g_gen;
static volatile LONG g_stuck;               /* g_gen + 1 when a thread waited in vain for the one that has g_busy */
static LONG g_odd;                          /* readings that say the cores' counters do not agree; under g_busy */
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
static ULONGLONG g_best = NARROW;           /* the shortest reading so far; under g_busy */
static BOOL both(ULONGLONG *tsc, LONGLONG *count, ULONGLONG *took)
{
    LARGE_INTEGER q;
    ULONGLONG a, b;
    int i;
    for (i = 0; i < 4; i++) {
        a = VX_TSC();
        VX_REAL_COUNTER(&q);
        b = VX_TSC();
        *count = q.QuadPart;
        *tsc = b;
        *took = (b - a) / 2;                /* it was read about in the middle */
        if (b - a < g_best) g_best = b - a;
        if (b - a <= g_best + (g_best >> 1)) return TRUE;
    }
    *took = b - a;                          /* (disturbed: it may have been read right at the start, and no point may lie behind) */
    return b - a < NARROW;
}

static ULONGLONG ahead(ULONGLONG cycles, ULONGLONG rate) { return cycles * rate >> SHIFT; }       /* cycles <= 2^25 */

/* What the real counter says, for a caller who gets it while the time runs from a point: a later point may lie behind the
 * real counter by as much as its reading (half of one and a half) and the rate are uncertain, so that much less is told;
 * and never less than <low>, what may have been told already. */
static LONG g_margin;                       /* (one number for all points; written before g_state is FAST) */
static LONGLONG told_raw(LONGLONG count, LONGLONG low)
{
    count -= g_margin;
    return count < low ? low : count;
}

static void set_point(ULONGLONG tsc, LONGLONG count, ULONGLONG rate)
{
    point *p = &g_slot[(g_gen + 1) & 1];
    p->tsc = tsc; p->count = count; p->rate = rate;
    __asm__ volatile ("" ::: "memory");                       /* (these processors write in order) */
    InterlockedIncrement(&g_gen);
}

static void begin_again(ULONGLONG tsc, LONGLONG count)
{
    g_first.tsc = tsc; g_first.count = count; g_rate = 0;
    InterlockedExchange(&g_state, LEARNING);
}

/* The processor's counter should have gone on by as much as the real one did. If it is more than about 0.1 ms off, time and
 * again, the thread moves between cores with counters of their own. (Only looked at over a short time: after sleep both
 * may be anywhere.) TRUE: enough of that */
static BOOL disagree(const point *at, ULONGLONG tsc, LONGLONG count)
{
    LONGLONG real = count - at->count, by;
    BOOL back = tsc < at->tsc;
    ULONGLONG c = back ? at->tsc - tsc : tsc - at->tsc;
    if (real < 0 || real > (LONGLONG)ahead(1u << 27, at->rate)) return FALSE;
    by = c > 1u << 27 ? (LONGLONG)ahead(1u << 27, at->rate) * 2 : (LONGLONG)ahead(c, at->rate);
    if (back) by = -by;
    by -= real;
    if (by < 0) by = -by;
    if (by > (LONGLONG)ahead(1u << 18, at->rate)) g_odd += 8;
    else if (g_odd) g_odd--;
    return g_odd >= 64;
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
    point at;
    if (InterlockedCompareExchange(&g_busy, 1, 0)) return FALSE;
    sound = both(&tsc, &count, &took);
    *out = count;
    if (g_state == LEARNING) {
        if (sound) {
            rate = measure(tsc, count, &broken);
            if (broken) begin_again(tsc, count);
            else if (rate) {
                g_rate = rate;
                g_margin = (LONG)ahead(g_best + (1u << 13), rate) + 1;
                set_point(tsc, count + (LONGLONG)ahead(2 * took, rate) + 1, rate);           /* (not behind any value told before) */
                InterlockedExchange(&g_state, FAST);
            }
        }
        InterlockedExchange(&g_busy, 0);
        return TRUE;
    }
    /* what may have been told already */
    at = g_slot[g_gen & 1];
    c = tsc - at.tsc;
    if (tsc < at.tsc) c = 0;
    low = at.count + (LONGLONG)ahead(c < STRETCH ? c : STRETCH, at.rate) + 1;
    if (!sound) {                                                 /* later, then */
        *out = told_raw(*out, low);
        InterlockedExchange(&g_busy, 0);
        return TRUE;
    }
    if (disagree(&at, tsc, count)) {                              /* the real counter from now on, once it is not behind */
        if (count < low) *out = low;
        else InterlockedExchange(&g_state, REAL);
        InterlockedExchange(&g_busy, 0);
        return TRUE;
    }
    rate = measure(tsc, count, &broken);
    count += (LONGLONG)ahead(took, rate);
    if (broken || (tsc < at.tsc && at.tsc - tsc > 1u << 20) || low - count > 1 << 16) {
        /* The real counter from now on, once it is not behind what was told: until then the time stands still, and each call
         * comes here again. (Seconds behind, it is another counter: a virtual machine that was put back.) */
        if (*out < low && low - *out < 1 << 24) *out = low;
        else begin_again(tsc, count);
        InterlockedExchange(&g_busy, 0);
        return TRUE;
    }
    g_rate = rate;
    if (count < low) {
        late = (ULONGLONG)(low - count) << (SHIFT - STRETCH_BITS);          /* made up for until the next one */
        rate -= late < rate >> 6 ? late : rate >> 6;
        count = low;
    }
    set_point(tsc, count, rate);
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

/* The time for a new reading, but another thread is at it and does not come to an end: the real counter, though never less
 * than what may have been told already (renew has the same limit). */
static BOOL without_waiting(const point *at, LARGE_INTEGER *q)
{
    LONGLONG low = at->count + (LONGLONG)ahead(STRETCH, at->rate) + 1;
    if (!VX_REAL_COUNTER(q)) return FALSE;
    q->QuadPart = told_raw(q->QuadPart, low);
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_QueryPerformanceCounter(LARGE_INTEGER *q)
{
    LONG s, gen;
    ULONGLONG since = 0;
    if (!q) return VX_REAL_COUNTER(q);
    for (;;) {
        s = g_state;
        if (s == FAST) {
            ULONGLONG tsc;
            LONGLONG count;
            point at;
            gen = g_gen;
            __asm__ volatile ("" ::: "memory");                   /* (these processors read in order) */
            at = g_slot[gen & 1];
            tsc = VX_TSC();                                       /* (lfence: after the reads above) */
            __asm__ volatile ("" ::: "memory");
            if (g_gen != gen) continue;                           /* (another one has got further: no waiting) */
            if (tsc - at.tsc < STRETCH) { q->QuadPart = at.count + (LONGLONG)ahead(tsc - at.tsc, at.rate); return TRUE; }
            if (at.tsc - tsc < 1u << 20) { q->QuadPart = at.count; return TRUE; }           /* (another core's, a trace behind) */
            if (renew(&count)) { q->QuadPart = count; return TRUE; }
            /* another thread is at it. It takes some microseconds, unless it was stopped just there */
            if (g_stuck == gen + 1) return without_waiting(&at, q);
            if (!since) since = tsc;
            if (tsc - since > NARROW) { g_stuck = gen + 1; return without_waiting(&at, q); }
            __asm__ volatile ("pause");
            continue;
        }
        if (s == REAL) return VX_REAL_COUNTER(q);
        if (s == UNDECIDED) decide();
        else {
            /* learning: the real counter; every so often a look whether the rate is known */
            LONGLONG count;
            ULONGLONG c = VX_TSC() - g_first.tsc;
            if (c >= LEARN && renew(&count)) { q->QuadPart = count; return TRUE; }
            if (!VX_REAL_COUNTER(q)) return FALSE;
            if (g_state == FAST) continue;                        /* (it was stopped here; the others are further) */
            return TRUE;
        }
        return VX_REAL_COUNTER(q);
    }
}
#endif
