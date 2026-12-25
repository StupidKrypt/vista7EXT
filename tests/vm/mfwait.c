/* mfwait [mfpvx.dll]: MFPutWaitingWorkItem (Windows 8), black box: with no argument Windows' own (8, 8.1), else VistaExt's.
 *   clang --target=x86_64-w64-windows-gnu ... -lkernel32 -lole32 (tests/vm/cases/mfwait.cmd says what runs it)
 * Prints a line for each check, "RESULT: n passed, m failed", exit code m. */
#define COBJMACROS
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <mfapi.h>
#include <mferror.h>

static int g_ok, g_bad;
static volatile LONG g_calls, g_status = -1;
static HANDLE g_ran;
#define CHECK(c, n) do { if (c) { g_ok++; con_print(L"ok   %s\r\n", n); } else { g_bad++; con_print(L"FAIL %s\r\n", n); } } while (0)

static HRESULT WINAPI qi(IMFAsyncCallback *t, REFIID r, void **o) { *o = t; return S_OK; }
static ULONG WINAPI ref(IMFAsyncCallback *t) { return 2; }
static HRESULT WINAPI params(IMFAsyncCallback *t, DWORD *f, DWORD *q) { *f = 0; *q = MFASYNC_CALLBACK_QUEUE_MULTITHREADED; return S_OK; }
static HRESULT WINAPI invoke(IMFAsyncCallback *t, IMFAsyncResult *r) { g_status = IMFAsyncResult_GetStatus(r); InterlockedIncrement(&g_calls); SetEvent(g_ran); return S_OK; }
static IMFAsyncCallbackVtbl g_vt = { qi, ref, ref, params, invoke };
static IMFAsyncCallback g_cb = { &g_vt };

int wmain(int argc, WCHAR **argv)
{
    HMODULE own = LoadLibraryW(L"mfplat.dll"), m = argc > 1 ? LoadLibraryW(argv[1]) : own;
    HRESULT (WINAPI *start)(ULONG, DWORD) = (void *)GetProcAddress(own, "MFStartup");
    HRESULT (WINAPI *result)(IUnknown *, IMFAsyncCallback *, IUnknown *, IMFAsyncResult **) = (void *)GetProcAddress(own, "MFCreateAsyncResult");
    HRESULT (WINAPI *put)(HANDLE, LONG, IMFAsyncResult *, MFWORKITEM_KEY *) = (void *)GetProcAddress(m, "MFPutWaitingWorkItem");
    HRESULT (WINAPI *cancel)(MFWORKITEM_KEY) = (void *)GetProcAddress(m, "MFCancelWorkItem");
    HRESULT (WINAPI *later)(IMFAsyncCallback *, IUnknown *, INT64, MFWORKITEM_KEY *) = (void *)GetProcAddress(m, "MFScheduleWorkItem");
    HANDLE ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    IMFAsyncResult *r = NULL;
    MFWORKITEM_KEY key = 0, key2 = 0;
    HRESULT hr;
    int i, n;
    g_ran = CreateEventW(NULL, FALSE, FALSE, NULL);
    CHECK(put && cancel, L"MFPutWaitingWorkItem and MFCancelWorkItem are there");
    if (!put || !cancel) goto end;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    hr = start(0x00020070, 0);
    if (hr == MF_E_BAD_STARTUP_VERSION) hr = start(0x00010070, 0);
    CHECK(hr == S_OK && result(NULL, &g_cb, NULL, &r) == S_OK, L"Media Foundation starts");
    if (!r) goto end;

    hr = put(ev, 0, r, &key);
    CHECK(hr == S_OK && key, L"an item that waits for an event is taken, with a key");
    CHECK(WaitForSingleObject(g_ran, 300) == WAIT_TIMEOUT, L"it does not run before the event");
    SetEvent(ev);
    CHECK(WaitForSingleObject(g_ran, 3000) == 0 && g_status == S_OK, L"it runs once the event is set");
    SetEvent(ev);
    CHECK(WaitForSingleObject(g_ran, 300) == WAIT_TIMEOUT && g_calls == 1, L"once only");
    ResetEvent(ev);
    hr = cancel(key);
    con_print(L"info cancel after it ran: 0x%08X\r\n", hr);
    CHECK(hr == (HRESULT)0xC00D36D5, L"cancelling it afterwards: MF_E_NOT_FOUND");

    g_calls = 0;
    CHECK(put(ev, 0, r, &key) == S_OK && put(ev, 0, r, &key2) == S_OK && key != key2, L"two items have two keys");
    CHECK(cancel(key) == S_OK && cancel(key2) == S_OK, L"both are cancelled");
    SetEvent(ev);
    Sleep(500);
    con_print(L"info callbacks after cancelling: %d, status 0x%08X\r\n", g_calls, g_status);
    CHECK(g_calls == 2 && g_status == (HRESULT)0xC00D36ED, L"each cancelled item calls back once, with MF_E_OPERATION_CANCELLED");
    ResetEvent(g_ran);
    IMFAsyncResult_SetStatus(r, S_OK);
    ResetEvent(ev);

    CHECK(put(ev, 0, r, NULL) == S_OK, L"no key wanted: taken too");
    SetEvent(ev);
    CHECK(WaitForSingleObject(g_ran, 3000) == 0, L"... and runs");
    hr = put(NULL, 0, r, &key);
    con_print(L"info no event: 0x%08X\r\n", hr);
    if (argc > 1) CHECK(FAILED(hr), L"no event: refused");

    /* the keys of Windows' own timed items still work with the same MFCancelWorkItem */
    ResetEvent(g_ran);
    CHECK(later && later(&g_cb, NULL, -5000, &key) == S_OK && cancel(key) == S_OK, L"a timed item of Windows' own is cancelled by its key");

    for (i = 0, g_calls = 0; i < 300; i++) {                /* many, with a race between the event and cancelling */
        if (put(ev, 0, r, &key) != S_OK) break;
        SetEvent(ev);
        cancel(key);
        ResetEvent(ev);
        for (n = 0; n < 2000 && g_calls <= i; n++) Sleep(n > 50);
    }
    Sleep(500);
    con_print(L"info %d callbacks\r\n", g_calls);
    CHECK(i == 300 && g_calls == 300, L"300 items set off and cancelled at the same moment: each calls back once");
end:
    con_print(L"RESULT: %d passed, %d failed\r\n", g_ok, g_bad);
    return g_bad;
}
