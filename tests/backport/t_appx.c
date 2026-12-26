/* WinVerifyTrust and packages (src/wintrvx/appx.c). The packages (tests/msix/make.py, w_*.msix) lie in ..\appx, seen from this
 * program. Their maker is a stranger to the PC: "the chain ends in a root that is not trusted" is what a good one gets. */
#include "bp.h"
#include <wintrust.h>
#include <softpub.h>
static LONG (WINAPI *g_ask)(HWND, GUID *, void *);

static DWORD ask(const WCHAR *file, BOOL handle, DWORD state)
{
    static GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    WCHAR p[MAX_PATH + 40], *q = p;
    WINTRUST_FILE_INFO f;
    WINTRUST_DATA d;
    DWORD r, r2;
    LARGE_INTEGER five, at = { { 0 } };
    vx_memset(&f, 0, sizeof(f)); vx_memset(&d, 0, sizeof(d));
    GetModuleFileNameW(NULL, p, MAX_PATH);
    for (WCHAR *s = p; *s; s++) if (*s == '\\') q = s;
    wsprintfW(q, L"\\..\\appx\\%s", file);
    if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) return 2;
    f.cbStruct = sizeof(f); f.pcwszFilePath = p;
    five.QuadPart = 5;
    if (handle) {
        f.hFile = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        SetFilePointerEx(f.hFile, five, NULL, FILE_BEGIN);
    }
    d.cbStruct = sizeof(d); d.dwUIChoice = WTD_UI_NONE; d.dwUnionChoice = WTD_CHOICE_FILE; d.pFile = &f;
    d.dwStateAction = state; d.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
    r = (DWORD)g_ask(NULL, &action, &d);
    if (state == WTD_STATEACTION_VERIFY) {
        OK(d.hWVTStateData != NULL);
        d.dwStateAction = WTD_STATEACTION_CLOSE;
        r2 = (DWORD)g_ask(NULL, &action, &d);
        EQ(r2, 0);
    } else OK(f.pgKnownSubject == NULL);
    if (handle) {
        (void)at;
        CloseHandle(f.hFile);
    }
    return r;
}

void t_appx(void)
{
    FN(L"wintrust.dll", WinVerifyTrust, LONG, (HWND, GUID *, void *));
    static const WCHAR *bad[] = { L"w_local.msix", L"w_dir.msix", L"w_gap.msix", L"w_map.msix" };
    unsigned i;
    if (!(g_ask = (void *)pWinVerifyTrust) || bp_wine) return;
    if (!bp_vx) { EQ(ask(L"w_good.msix", FALSE, 0), 0x800B0003); return; }      /* Windows does not know them */
    EQ(ask(L"w_good.msix", FALSE, 0), 0x800B0109);
    EQ(ask(L"w_good.msix", TRUE, 0), 0x800B0109);
    EQ(ask(L"w_good.msix", FALSE, WTD_STATEACTION_VERIFY), 0x800B0109);
    EQ(ask(L"w_packed.msix", FALSE, 0), 0x800B0109);
    for (i = 0; i < 4; i++) {
        DWORD r = ask(bad[i], FALSE, 0);
        if (r != 0x80096010) INFO(L"  %s: 0x%x\r\n", bad[i], r);
        EQ(r, 0x80096010);
    }
    OK(ask(L"w_note.msix", FALSE, 0) != 0x800B0109 && ask(L"w_note.msix", FALSE, 0));
    OK(ask(L"w_after.msix", FALSE, 0) != 0x800B0109 && ask(L"w_after.msix", FALSE, 0));
    INFO(L"  not signed: 0x%x\r\n", ask(L"w_unsigned.msix", FALSE, 0));
    OK(ask(L"w_unsigned.msix", FALSE, 0) != 0 && ask(L"w_unsigned.msix", FALSE, 0) != 0x800B0109);
}
