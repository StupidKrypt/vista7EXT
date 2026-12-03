/* GetAddrInfoExW without waiting, as src/ws2vx/ws2vx.c does it on Vista and 7:
 * event, routine, polling, cancelling, errors, and many at once. Always
 * VistaExt's own code, also where Windows (or Wine) has these functions. */
#include "../../src/common/vx.h"
#undef VX_NATIVE
#define VX_NATIVE(...)
#include "../../src/ws2vx/ws2vx.c"
#include "../../src/common/console.h"

static int fails;
static void check(BOOL ok, const WCHAR *what)
{
    con_print(L"%s: %s\r\n", ok ? L"PASS" : L"FAIL", what);
    if (!ok) fails++;
}

typedef struct { OVERLAPPED ov; PADDRINFOEXW res; volatile LONG calls; DWORD err; DWORD tid; HANDLE ev; BOOL ptr_ok; } job;

static void CALLBACK done_cb(DWORD err, DWORD bytes, LPWSAOVERLAPPED ov)
{
    job *j = CONTAINING_RECORD(ov, job, ov);
    j->err = err;
    j->tid = GetCurrentThreadId();
    j->ptr_ok = ov->Pointer == &j->res;
    InterlockedIncrement(&j->calls);
    SetEvent(j->ev);
}

#define MANY 200
static job g_jobs[MANY];
static volatile LONG g_cancelled;

int wmain(int argc, WCHAR **argv)
{
    WSADATA wd;
    static job a, b, c, d;
    HANDLE h, old;
    INT r;
    int i, answered = 0, cancelled = 0, bad = 0;
    WSAStartup(MAKEWORD(2, 2), &wd);

    a.ov.hEvent = CreateEventW(NULL, TRUE, TRUE, NULL);      /* (set: a lookup must reset it) */
    r = vx_GetAddrInfoExW(L"localhost", L"80", NS_DNS, NULL, NULL, &a.res, NULL, &a.ov, NULL, &h);
    check(r == WSA_IO_PENDING, L"event: pending");
    check(WaitForSingleObject(a.ov.hEvent, 20000) == WAIT_OBJECT_0, L"event: set when done");
    check(vx_GetAddrInfoExOverlappedResult(&a.ov) == 0 && a.res, L"event: an answer, result 0");
    check(vx_GetAddrInfoExCancel(&h) == WSA_INVALID_HANDLE, L"event: cancelling a finished lookup gives WSA_INVALID_HANDLE");
    if (a.res) FreeAddrInfoExW(a.res);

    b.ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    r = vx_GetAddrInfoExW(L"localhost", NULL, NS_DNS, NULL, NULL, &b.res, NULL, &b.ov, done_cb, &h);
    check(r == WSA_IO_PENDING && WaitForSingleObject(b.ev, 20000) == WAIT_OBJECT_0, L"routine: called");
    check(!b.err && b.res && b.ptr_ok && b.tid != GetCurrentThreadId(), L"routine: error 0, the caller's ppResult, another thread");
    if (b.res) FreeAddrInfoExW(b.res);

    c.ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    r = vx_GetAddrInfoExW(L"no such name.invalid", NULL, NS_DNS, NULL, NULL, &c.res, NULL, &c.ov, done_cb, NULL);
    check(r == WSA_IO_PENDING && WaitForSingleObject(c.ev, 60000) == WAIT_OBJECT_0 && c.err && !c.res, L"unknown name: an error, no answer");

    /* cancelled with a routine: it is called once, never on this thread inside the call */
    d.ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    r = vx_GetAddrInfoExW(L"slow-name.invalid", NULL, NS_DNS, NULL, NULL, &d.res, NULL, &d.ov, done_cb, &h);
    old = h;
    r = vx_GetAddrInfoExCancel(&h);
    check(WaitForSingleObject(d.ev, 20000) == WAIT_OBJECT_0 && d.calls == 1 && (r ? d.err != WSA_E_CANCELLED : d.err == WSA_E_CANCELLED),
          L"cancelled: completed once, with WSA_E_CANCELLED");
    check(vx_GetAddrInfoExCancel(&old) == WSA_INVALID_HANDLE, L"cancelled twice: WSA_INVALID_HANDLE");

    a.ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    check(vx_GetAddrInfoExW(L"localhost", NULL, NS_DNS, NULL, NULL, &a.res, NULL, &a.ov, done_cb, NULL) == WSAEINVAL, L"event and routine: WSAEINVAL");
    check(vx_GetAddrInfoExW(NULL, NULL, NS_DNS, NULL, NULL, &a.res, NULL, &a.ov, NULL, NULL) == WSAHOST_NOT_FOUND, L"no name: WSAHOST_NOT_FOUND");
    check(vx_GetAddrInfoExCancel(NULL) == WSA_INVALID_HANDLE, L"no handle: WSA_INVALID_HANDLE");

    /* many at once, every second one cancelled */
    for (i = 0; i < MANY; i++) {
        g_jobs[i].ev = CreateEventW(NULL, TRUE, FALSE, NULL);
        if (vx_GetAddrInfoExW(L"localhost", NULL, NS_DNS, NULL, NULL, &g_jobs[i].res, NULL, &g_jobs[i].ov, done_cb, &h) != WSA_IO_PENDING) bad++;
        else if (i & 1) vx_GetAddrInfoExCancel(&h);
    }
    for (i = 0; i < MANY; i++) {
        if (WaitForSingleObject(g_jobs[i].ev, 60000)) { bad++; continue; }
        if (g_jobs[i].err == WSA_E_CANCELLED && !g_jobs[i].res) cancelled++;
        else if (!g_jobs[i].err && g_jobs[i].res) { answered++; FreeAddrInfoExW(g_jobs[i].res); }
        else bad++;
    }
    Sleep(500);
    for (i = 0; i < MANY; i++) if (g_jobs[i].calls != 1) bad++;
    con_print(L"  %d answered, %d cancelled, %d wrong\r\n", answered, cancelled, bad);
    check(!bad && answered + cancelled == MANY && answered >= MANY / 2, L"200 at once: each completed exactly once");
    check(!g_lookups, L"no lookup is left on the list");
    return fails;
}
