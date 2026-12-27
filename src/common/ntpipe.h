/* ntpipe.h - a request to VistaExt's service with ntdll only.
 *
 * For the two places where Windows' own functions cannot be used: vxload
 * (runs before kernel32 is loaded) and a program that is crashing (kernelvx:
 * its heap may be damaged; nothing here uses one). Everything else goes
 * through vx_pipe_call (pipeclient.c); the rules are the same:
 *  - the pipe must belong to SYSTEM (or Administrators): the service sets it
 *    so ("O:SY"), and no program without administrator rights can create an
 *    object owned by them. A pipe of that name someone else made first is
 *    never written to, so it can never impersonate this program (that needs
 *    data read from it first);
 *  - every step has a time limit.
 * The includer has windows.h and winternl.h. */
#ifndef VX_NTPIPE_H
#define VX_NTPIPE_H
#include "pipename.h"

static BOOL ntpipe_is_vistaext(HANDLE h)
{
    static const BYTE sys[] = { 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0 };                      /* S-1-5-18 */
    static const BYTE adm[] = { 1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 0x20, 2, 0, 0 };       /* S-1-5-32-544 */
    ULONG_PTR sdbuf[64];
    PSID owner = NULL;
    BOOLEAN def;
    ULONG need = 0, i, n;
    const BYTE *o;
    if (NtQuerySecurityObject(h, OWNER_SECURITY_INFORMATION, sdbuf, sizeof(sdbuf), &need) < 0 ||
        RtlGetOwnerSecurityDescriptor(sdbuf, &owner, &def) < 0 || !owner) return FALSE;
    o = owner;
    n = o[1] == 1 ? sizeof(sys) : o[1] == 2 ? sizeof(adm) : 0;
    if (!n) return FALSE;
    for (i = 0; i < n; i++) if (o[i] != (n == sizeof(sys) ? sys : adm)[i]) return FALSE;
    return TRUE;
}

/* one transfer on the (asynchronous) pipe handle, waited for until the
 * deadline; on time-out it is cancelled and its end waited for (the buffer
 * is on the caller's stack) */
static BOOL ntpipe_io(HANDLE h, HANDLE ev, BOOL write, void *buf, ULONG len, LARGE_INTEGER *timeout)
{
    IO_STATUS_BLOCK io;
    NTSTATUS st;
    io.Status = 0x103;                               /* STATUS_PENDING */
    st = write ? NtWriteFile(h, ev, NULL, NULL, &io, buf, len, NULL, NULL)
               : NtReadFile(h, ev, NULL, NULL, &io, buf, len, NULL, NULL);
    if (st == 0x103) {
        if (NtWaitForSingleObject(ev, FALSE, timeout) != 0) {          /* not signalled: timed out */
            IO_STATUS_BLOCK c;
            NtCancelIoFile(h, &c);
            NtWaitForSingleObject(ev, FALSE, NULL);
            return FALSE;
        }
        st = io.Status;
    }
    return st >= 0;
}

/* Sends <req> (chars characters, the ending 0 included) and waits for the
 * answer, which means it is done (what it says does not matter here).
 * connect_ms: how long to try while every instance is busy; answer_ms: the
 * limit for the exchange; impersonate: the service may act as this program
 * (file work that is this user's), else it can only see who asks. */
static BOOL ntpipe_tell(WCHAR *req, ULONG chars, ULONG connect_ms, ULONG answer_ms, BOOL impersonate)
{
    static const WCHAR pipe[] = L"\\??\\pipe\\VistaExt";
    BYTE rep[128];
    UNICODE_STRING us;
    OBJECT_ATTRIBUTES oa;
    SECURITY_QUALITY_OF_SERVICE qos;
    IO_STATUS_BLOCK io;
    LARGE_INTEGER wait, limit;
    HANDLE h = NULL, ev = NULL;
    BOOL ok = FALSE;
    ULONG waited;
    us.Buffer = (PWSTR)pipe;
    us.Length = sizeof(pipe) - sizeof(WCHAR);
    us.MaximumLength = sizeof(pipe);
    InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
    qos.Length = sizeof(qos);
    qos.ImpersonationLevel = impersonate ? SecurityImpersonation : SecurityIdentification;
    qos.ContextTrackingMode = SECURITY_STATIC_TRACKING;
    qos.EffectiveOnly = FALSE;
    oa.SecurityQualityOfService = &qos;
    wait.QuadPart = -10 * 10000;                     /* 10 ms */
    for (waited = 0; ; waited += 10) {
        NTSTATUS st = NtCreateFile(&h, VX_PIPE_ASK, &oa, &io, NULL, 0, 0, FILE_OPEN,
                                   FILE_NON_DIRECTORY_FILE, NULL, 0);
        if (st >= 0) break;
        h = NULL;
        /* every instance busy: the service makes the next one right away */
        if ((st != (NTSTATUS)0xC00000AE /* STATUS_PIPE_BUSY */ && st != (NTSTATUS)0xC00000AC /* PIPE_NOT_AVAILABLE */) ||
            waited >= connect_ms) return FALSE;
        NtDelayExecution(FALSE, &wait);
    }
    if (ntpipe_is_vistaext(h) && NtCreateEvent(&ev, 0x1F0003 /* EVENT_ALL_ACCESS */, NULL, NotificationEvent, FALSE) >= 0) {
        limit.QuadPart = -(LONGLONG)answer_ms * 10000;
        ok = ntpipe_io(h, ev, TRUE, req, chars * sizeof(WCHAR), &limit) && ntpipe_io(h, ev, FALSE, rep, sizeof(rep), &limit);
        NtClose(ev);
    }
    NtClose(h);
    return ok;
}

/* text at the end of req (bounded; returns the new length) */
static ULONG ntpipe_add(WCHAR *req, ULONG k, ULONG max, const WCHAR *s, ULONG n)
{
    ULONG i;
    for (i = 0; i < n && s[i] && k < max - 1; i++) req[k++] = s[i];
    req[k] = 0;
    return k;
}

static ULONG ntpipe_num(WCHAR *req, ULONG k, ULONG max, ULONG_PTR v)
{
    WCHAR t[24];
    ULONG n = 24;
    do { t[--n] = (WCHAR)('0' + v % 10); v /= 10; } while (v);
    return ntpipe_add(req, k, max, t + n, 24 - n);
}
#endif
