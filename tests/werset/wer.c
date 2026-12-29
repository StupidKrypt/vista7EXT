/* As Direct3D 12's D3D12Core.dll (the Agility SDK, which games bring): the error reporting functions through
 * ext-ms-win-wer-reporting-l1-1-0.dll, a name Vista and 7 lack. A report is made and thrown away, never sent. */
#include <windows.h>
#include <werapi.h>
__declspec(dllimport) HRESULT WINAPI WerReportAddDump(HREPORT, HANDLE, HANDLE, int, void *, void *, DWORD);     /* (not in Wine's header) */

void start(void)
{
    WER_REPORT_INFORMATION i;
    HREPORT h = NULL;
    HRESULT hr;
    unsigned n;
    volatile void *keep[] = { (void *)WerReportSubmit, (void *)WerReportAddDump };
    for (n = 0; n < sizeof(i); n++) ((volatile char *)&i)[n] = 0;
    i.dwSize = sizeof(i);
    lstrcpyW(i.wzFriendlyEventName, L"VistaExt test");
    if (!keep[0] || !keep[1]) ExitProcess(2);
    if (FAILED(hr = WerReportCreate(L"VistaExtTest", WerReportNonCritical, &i, &h)) || !h) ExitProcess(3);
    if (FAILED(WerReportSetParameter(h, 0, L"Name", L"Value"))) ExitProcess(4);
    if (FAILED(WerReportCloseHandle(h))) ExitProcess(5);
    ExitProcess(0);
}
