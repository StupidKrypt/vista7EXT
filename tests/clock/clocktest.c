/* The fast QueryPerformanceCounter (src/kernelvx/qpc.c), with a timer made here: 3.58 MHz, slow (about 2 us a call), read from
 * the same processor counter with an offset, so that it can be compared, stopped, set back. */
#include <windows.h>
static ULONGLONG raw_tsc(void) { unsigned a, d; __asm__ volatile ("lfence; rdtsc" : "=a"(a), "=d"(d)); return (ULONGLONG)d << 32 | a; }
static volatile LONGLONG g_tsc_off, g_q_off;                 /* what a sleep changes */
static volatile LONG g_calls, g_stall, g_quick;
static ULONGLONG g_hz;                                       /* cycles per second */
static double g_scale;
static volatile DWORD g_other_tid; static LONGLONG g_other_off;   /* that thread runs on a core with a counter of its own */
static ULONGLONG test_tsc(void) { return raw_tsc() + g_tsc_off + (g_other_tid && GetCurrentThreadId() == g_other_tid ? g_other_off : 0); }
static volatile DWORD g_hold_tid; static volatile LONG g_held; static HANDLE g_go;     /* that thread stops while it reads the timer */
static LONGLONG truth(void) { return (LONGLONG)((double)(raw_tsc() & 0xFFFFFFFFFFFFull) * g_scale) + g_q_off; }
static BOOL slow_counter(LARGE_INTEGER *q)
{
    ULONGLONG t = raw_tsc();
    InterlockedIncrement(&g_calls);
    if (g_hold_tid && GetCurrentThreadId() == g_hold_tid) { g_held = 1; WaitForSingleObject(g_go, INFINITE); }
    if (g_stall == 2 || (g_stall && g_calls % 6 == 1)) Sleep(3);         /* another thread runs in the middle of it: before, */
    if (g_quick) { while (raw_tsc() - t < g_hz / 20000000) ; q->QuadPart = truth(); return TRUE; }
    while (raw_tsc() - t < g_hz / 1000000) ;
    q->QuadPart = truth();
    t = raw_tsc() - g_hz / 1000000;
    if (g_stall == 1 && g_calls % 6 == 4) Sleep(3);          /* ... and after the reading */
    while (raw_tsc() - t < g_hz / 500000) ;
    return TRUE;
}
static BOOL g_constant = TRUE;
#define VX_TSC() test_tsc()
#define VX_REAL_COUNTER(q) slow_counter(q)
#define VX_CONSTANT_TSC() g_constant
#include "../../src/kernelvx/qpc.c"

int __cdecl printf(const char *, ...);
static int bad;
static void ok(int good, const char *what, double v) { printf("  %s  %s (%.3f)\n", good ? "ok  " : "FAIL", what, v); if (!good) bad++; }
static LONGLONG fast(void) { LARGE_INTEGER q; vx_QueryPerformanceCounter(&q); return q.QuadPart; }
static volatile LONG g_stop, g_back, g_across;
static volatile LONGLONG g_most;
static LONGLONG load(volatile LONGLONG *p) { return InterlockedCompareExchange64(p, 0, 0); }
static DWORD WINAPI reader(void *arg)
{
    LONGLONG last = 0, v, m, seen;
    while (!g_stop) {
        seen = load(&g_most);
        v = fast();
        if (v < last) InterlockedIncrement(&g_back);
        if (v < seen - 1) InterlockedIncrement(&g_across);
        last = v;
        while ((m = load(&g_most)) < v && InterlockedCompareExchange64(&g_most, v, m) != m) ;
    }
    return 0;
}
/* the furthest it is from the truth for ms */
static double furthest_once(int ms)
{
    ULONGLONG end = raw_tsc() + g_hz / 1000 * ms, a, b;
    LONGLONG d, worst = 0;
    while (raw_tsc() < end) {
        LONGLONG t0 = truth(), f, t1;
        a = raw_tsc(); f = fast(); b = raw_tsc();
        t1 = truth();
        if (b - a > g_hz / 20000) continue;                  /* (interrupted) */
        d = f < t0 ? t0 - f : f > t1 ? f - t1 : 0;
        if (d > worst) worst = d;
    }
    return worst / 3.579545;                                  /* us */
}
/* A reading that other work disturbed four times is told as ahead by up to its own length (NARROW cycles; qpc.c, both), so that time
 * never goes back, and is right again with the next one: seen once in ten runs on a busy PC. So: never further than that, and right
 * in one of three. An error that stays fails all three. */
static double furthest(int ms)
{
    double most = NARROW * 1e6 / g_hz + 6, d = 0;
    int i;
    for (i = 0; i < 3; i++) {
        d = furthest_once(ms);
        if (d >= 6) printf("  note  %.3f us off, once more\n", d);
        if (d < 6 || d > most) break;
    }
    return d;
}
static double cost(int n) { ULONGLONG t = raw_tsc(); int i; for (i = 0; i < n; i++) fast(); return (double)(raw_tsc() - t) / n * 1e9 / g_hz; }
static void run(int threads, int ms, const char *what)
{
    HANDLE h[8]; int i; char b[200];
    g_stop = g_back = g_across = 0; g_most = 0;
    for (i = 0; i < threads; i++) h[i] = CreateThread(NULL, 0, reader, NULL, 0, NULL);
    Sleep(ms); g_stop = 1;
    for (i = 0; i < threads; i++) { WaitForSingleObject(h[i], INFINITE); CloseHandle(h[i]); }
    wsprintfA(b, "%s: no thread sees it go back", what); ok(!g_back, b, g_back);
    wsprintfA(b, "%s: nor one behind another", what); ok(!g_across, b, g_across);
}
static DWORD WINAPI holder(void *arg) { g_hold_tid = GetCurrentThreadId(); while (!g_held) fast(); g_hold_tid = 0; return 0; }
static volatile LONG g_asked; static volatile LONGLONG g_from, g_to;
static DWORD WINAPI asker(void *arg)
{
    LONGLONG v, last = 0; int i;
    ULONGLONG end = raw_tsc() + g_hz / 5;
    g_from = fast();
    for (i = 0; raw_tsc() < end; i++) { v = fast(); if (v < last) InterlockedIncrement(&g_back); last = v; g_asked = i; }
    g_to = last;
    return 0;
}
/* a thread that has the clock in its hands stops; the others go on */
static void stopped(BOOL killed)
{
    HANDLE h, a; DWORD t; LONGLONG was = truth(); char b[120]; double d;
    g_go = CreateEventW(NULL, TRUE, FALSE, NULL); g_held = 0; g_back = 0; g_asked = 0;
    h = CreateThread(NULL, 0, holder, NULL, 0, &t);
    while (!g_held) Sleep(1);
    if (killed) { TerminateThread(h, 0); g_hold_tid = 0; }
    a = CreateThread(NULL, 0, asker, NULL, 0, &t);
    t = WaitForSingleObject(a, 3000);
    wsprintfA(b, "a thread %s while it reads the timer: the others still get the time", killed ? "is ended" : "stops"); ok(t == 0, b, g_asked);
    if (t) { TerminateThread(a, 0); InterlockedExchange(&g_busy, 0); }
    ok(!g_back, "... it does not go back", g_back);
    d = (g_to - g_from) / 3579.545; ok(t || (d > 190 && d < 215), "... and goes on; ms of 200", d);
    d = furthest(50); ok(t || d < 10, "... as the timer says; us off", d);
    if (!killed) { SetEvent(g_go); WaitForSingleObject(h, 3000); d = furthest(300); ok(d < 6, "... also when it runs again; us off", d); }
    CloseHandle(h); CloseHandle(a);
}
static int test(int argc, char **argv)
{
    LARGE_INTEGER f, a, b;
    ULONGLONG t;
    LONG c;
    double d;
    QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); t = raw_tsc(); Sleep(300); QueryPerformanceCounter(&b);
    g_hz = (ULONGLONG)((double)(raw_tsc() - t) * f.QuadPart / (b.QuadPart - a.QuadPart));
    g_scale = 3579545.0 / g_hz;
    if (argc > 1) {                                           /* no constant counter: the timer itself */
        g_constant = FALSE;
        c = g_calls; Sleep(150); fast(); Sleep(150); cost(1000);
        ok(g_calls - c >= 1000, "without a constant counter: always the timer", g_calls - c);
        return bad != 0;
    }
#if STRETCH_BITS < 25
    run(4, 3000, "a new reading all the time");
    run(2, 3000, "... two threads");
    g_stall = 1; run(4, 4000, "... and others run in the middle of it"); g_stall = 0;
    return bad != 0;
#endif
    {
        LONG back = 0, across = 0;
        int i, was = bad;
        for (i = 0; i < 60; i++) {                            /* from the timer to the processor's counter, 60 times */
            g_state = UNDECIDED;
            g_stop = g_back = g_across = 0; g_most = 0;
            { HANDLE h[4]; int k; for (k = 0; k < 4; k++) h[k] = CreateThread(NULL, 0, reader, NULL, 0, NULL);
              Sleep(35); g_stop = 1; for (k = 0; k < 4; k++) { WaitForSingleObject(h[k], INFINITE); CloseHandle(h[k]); } }
            back += g_back; across += g_across;
        }
        ok(!back, "60 starts: no thread sees it go back", back);
        ok(!across, "60 starts: nor one behind another", across);
        ok(g_state == FAST, "... and it was in use by then", g_state);
        g_state = UNDECIDED;
    }
    d = furthest(400);
    ok(d < 6, "while it learns: as the timer says; us off", d);
    run(4, 400, "from the start");
    c = g_calls; d = cost(2000000);
    ok(d < 150, "ns a call (the timer: 2000)", d);
    ok(g_calls - c < 200, "the timer is asked now and then", g_calls - c);
    d = furthest(3000); ok(d < 6, "never far from the timer; us off", d);
    run(4, 2000, "four threads");
    g_stall = 1; run(4, 2000, "others run in the middle of a reading");
    d = furthest(1000); ok(d < 10, "... and it stays right; us off", d);
    g_stall = 2; for (c = 0; c < 6; c++) { Sleep(15); fast(); }
    g_stall = 0; d = furthest(50); ok(d < 10, "no reading undisturbed for a while: right after it; us off", d);
    Sleep(1500); d = furthest(500); ok(d < 6, "after a pause; us off", d);
    /* sleep: the processor's counter begins again, the timer went on */
    g_tsc_off = -(LONGLONG)raw_tsc() + (LONGLONG)g_hz * 400; g_q_off += 3579545LL * 60;
    d = furthest(1000); ok(d < 6, "after sleep, the processor's counter begins again; us off", d);
    c = g_calls; d = cost(1000000); ok(d < 150, "... and fast again; ns", d);
    /* sleep: the processor's counter stood still */
    g_q_off += 3579545LL * 3600;
    Sleep(50); fast(); fast();
    d = furthest(1000); ok(d < 6, "after sleep, the processor's counter stood still; us off", d);
    c = g_calls; d = cost(1000000); ok(d < 150, "... and fast again; ns", d);
    /* the timer itself set back (some do after sleep) */
    g_q_off -= 3579545LL * 1800; Sleep(50); fast(); fast();
    d = furthest(1000); ok(d < 6, "after the timer was set back; us off", d);
    /* the timer a little behind (28 us): made up for by and by */
    g_first.tsc -= g_hz * 300; g_first.count -= 3579545LL * 300;     /* (the rate measured for 5 minutes already) */
    g_quick = 1;                                             /* (a slow one is made up for by its own length) */
    fast(); g_q_off -= 100;                                  /* read without a pause: after one of 10 ms it is right anyway */
    {
        ULONGLONG end = raw_tsc() + g_hz * 3;
        LONGLONG last = 0, v, back = 0;
        while (raw_tsc() < end) { v = fast(); if (v < last) back++; last = v; }
        ok(!back, "the timer a little behind: it does not go back", (double)back);
    }
    d = furthest(500); ok(d < 6, "... and made up for; us off", d);
    g_quick = 0;
    /* the processor's counter stood still for 20 ms */
    g_q_off += 3579545LL / 50; Sleep(50); fast(); fast();
    d = furthest(1000); ok(d < 6, "after a short stop of the processor's counter; us off", d);
    run(4, 1000, "at the end");
    stopped(FALSE);
    d = cost(1000000); ok(d < 150, "... and fast again; ns", d);
    run(4, 500, "after that");
    stopped(TRUE);
    InterlockedExchange(&g_busy, 0);
    /* two cores with counters 1.7 ms apart: seen, and the timer from then on */
    g_state = UNDECIDED; run(2, 100, "again");
    ok(g_state == FAST, "in use", g_state);
    g_other_off = g_hz / 600; g_stop = g_back = g_across = 0; g_most = 0;
    { HANDLE h[2]; int k; for (k = 0; k < 2; k++) h[k] = CreateThread(NULL, 0, reader, NULL, k ? CREATE_SUSPENDED : 0, k ? (DWORD *)&g_other_tid : NULL);
      ResumeThread(h[1]); Sleep(1500);
      ok(g_state == REAL, "two processors' counters do not agree: the timer", g_state);
      g_stop = 1; for (k = 0; k < 2; k++) { WaitForSingleObject(h[k], INFINITE); CloseHandle(h[k]); } }
    d = furthest(100); ok(d < 10, "... as the timer says; us off", d);
    run(4, 500, "from then on");
    printf("%d failed\n", bad);
    return bad != 0;
}
void __cdecl __getmainargs(int *, char ***, char ***, int, int *);
int __cdecl fflush(void *);
void mainCRTStartup(void)
{
    int argc, info = 0, r;
    char **argv, **env;
    __getmainargs(&argc, &argv, &env, 0, &info);
    r = test(argc, argv);
    fflush(NULL);
    ExitProcess(r);
}
