/* pipeclient.c - asking VistaExt's service (\\.\pipe\VistaExt).
 *
 * Every client (kernelvx before a child process starts, the tray icon,
 * VistaExt's window, vxauto on the command line) goes through this:
 *  - the pipe must belong to VistaExt's service: its owner is SYSTEM, which
 *    the service sets when it creates the pipe ("O:SY"), and which no
 *    program without administrator rights can give an object it creates.
 *    A pipe of that name someone else created first (while the service was
 *    stopped) is never written to - so it can never impersonate the client:
 *    impersonation needs data read from the client first.
 *  - the client lets the service impersonate it only where the service
 *    must act as the client (impersonate TRUE: PREPARE, file work as that
 *    user); otherwise only identify it (the service checks who asks).
 *  - the whole exchange is bounded (connect, write, read): a busy or hung
 *    service never makes the program wait longer than timeout_ms.
 * Microsoft Learn: CreateFile (SECURITY_SQOS_PRESENT), GetSecurityInfo,
 * "Named Pipe Security and Access Rights", ImpersonateNamedPipeClient. */
#include "vx.h"
#include "pipename.h"
#include <aclapi.h>

#define VX_PIPE L"\\\\.\\pipe\\VistaExt"

/* the pipe's owner: SYSTEM (or Administrators, for a service that runs
 * with an administrator's token in a test) */
static BOOL pipe_is_vistaext(HANDLE h)
{
    PSECURITY_DESCRIPTOR sd = NULL;
    PSID owner = NULL;
    BOOL ok = FALSE;
    if (GetSecurityInfo(h, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &owner, NULL, NULL, NULL, &sd) != ERROR_SUCCESS)
        return FALSE;
    ok = owner && (IsWellKnownSid(owner, WinLocalSystemSid) || IsWellKnownSid(owner, WinBuiltinAdministratorsSid));
    LocalFree(sd);
    return ok;
}

/* one overlapped transfer, waited for until "until" (GetTickCount) */
static BOOL transfer(HANDLE h, HANDLE ev, BOOL write, void *buf, DWORD len, DWORD *done, DWORD until)
{
    OVERLAPPED ov;
    BOOL ok;
    LONG left;
    vx_memset(&ov, 0, sizeof(ov));
    ov.hEvent = ev;
    ResetEvent(ev);
    ok = write ? WriteFile(h, buf, len, done, &ov) : ReadFile(h, buf, len, done, &ov);
    if (ok) return TRUE;
    {
        DWORD err = GetLastError();
        if (!write && err == ERROR_MORE_DATA) {
            GetOverlappedResult(h, &ov, done, FALSE);
            return TRUE;
        }
        if (err != ERROR_IO_PENDING) return FALSE;
    }
    left = (LONG)(until - GetTickCount());
    if (WaitForSingleObject(ev, left > 0 ? (DWORD)left : 0) != WAIT_OBJECT_0) {
        CancelIo(h);
        GetOverlappedResult(h, &ov, done, TRUE);      /* the buffer is free only once the I/O is over */
        SetLastError(ERROR_TIMEOUT);
        return FALSE;
    }
    if (!GetOverlappedResult(h, &ov, done, FALSE)) {
        if (!write && GetLastError() == ERROR_MORE_DATA) return TRUE;
        return FALSE;
    }
    return TRUE;
}

BOOL vx_pipe_call(const WCHAR *req, WCHAR *rep, DWORD cch, DWORD timeout_ms, BOOL impersonate)
{
    DWORD until = GetTickCount() + timeout_ms, got = 0, mode = PIPE_READMODE_MESSAGE;
    HANDLE h = INVALID_HANDLE_VALUE, ev = NULL;
    BOOL ok = FALSE;
    if (rep && cch) rep[0] = 0;
    for (;;) {
        LONG left;
        h = CreateFileW(VX_PIPE, VX_PIPE_ASK, 0, NULL, OPEN_EXISTING,
                        FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT |
                        (impersonate ? SECURITY_IMPERSONATION : SECURITY_IDENTIFICATION), NULL);
        if (h != INVALID_HANDLE_VALUE) break;
        left = (LONG)(until - GetTickCount());
        /* every instance busy: the service makes the next one at once */
        if (GetLastError() != ERROR_PIPE_BUSY || left <= 0 || !WaitNamedPipeW(VX_PIPE, (DWORD)left)) return FALSE;
    }
    if (!pipe_is_vistaext(h)) {
        VX_TRACE("pipe: not VistaExt's service (its owner is not SYSTEM); nothing sent");
        SetLastError(ERROR_ACCESS_DENIED);
        goto out;
    }
    SetNamedPipeHandleState(h, &mode, NULL, NULL);
    if (!(ev = CreateEventW(NULL, TRUE, FALSE, NULL))) goto out;
    if (!transfer(h, ev, TRUE, (void *)req, (DWORD)((vx_wcslen(req) + 1) * sizeof(WCHAR)), &got, until)) goto out;
    got = 0;
    if (rep && cch > 1) {
        if (!transfer(h, ev, FALSE, rep, (cch - 1) * sizeof(WCHAR), &got, until)) goto out;
        rep[got / sizeof(WCHAR)] = 0;
    }
    ok = TRUE;
out:
    if (ev) CloseHandle(ev);
    CloseHandle(h);
    return ok;
}
