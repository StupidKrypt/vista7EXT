/* defender.c - is Microsoft's antivirus program watching files right now? Its machine learning takes VistaExt for
 * malware ("Wacatac.H!ml") and removes files in the middle of an installation. Setup says so before it starts, and leaves
 * it to the user: it only reads here, and never turns protection off, adds exclusions or brings files back. */
#include "setup_int.h"

static BOOL running(const WCHAR *service)
{
    SC_HANDLE m = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT), s;
    SERVICE_STATUS st;
    BOOL ok = FALSE;
    if (!m) return FALSE;
    if ((s = OpenServiceW(m, service, SERVICE_QUERY_STATUS))) {
        ok = QueryServiceStatus(s, &st) && st.dwCurrentState == SERVICE_RUNNING;
        CloseServiceHandle(s);
    }
    CloseServiceHandle(m);
    return ok;
}

static BOOL is_set(const WCHAR *root, const WCHAR *sub, const WCHAR *value)
{
    WCHAR p[200];
    HKEY k;
    DWORD v = 0, t = 0, n = sizeof(v);
    wsprintfW(p, L"%s%s", root, sub);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, p, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    if (RegQueryValueExW(k, value, NULL, &t, (BYTE *)&v, &n) || t != REG_DWORD) v = 0;
    RegCloseKey(k);
    return v != 0;
}

/* its name, or NULL: none, or its real-time protection is off */
const WCHAR *defender_on(void)
{
    static const struct { const WCHAR *service, *name, *key, *policy; } av[] = {
        { L"MsMpSvc", L"Microsoft Security Essentials", L"SOFTWARE\\Microsoft\\Microsoft Antimalware",
          L"SOFTWARE\\Policies\\Microsoft\\Microsoft Antimalware" },
        { L"WinDefend", L"Windows Defender", L"SOFTWARE\\Microsoft\\Windows Defender",
          L"SOFTWARE\\Policies\\Microsoft\\Windows Defender" },
    };
    static const WCHAR rtp[] = L"\\Real-Time Protection", off[] = L"DisableRealtimeMonitoring", all[] = L"DisableAntiSpyware";
    int i;
    for (i = 0; i < 2; i++)
        if (running(av[i].service) && !is_set(av[i].key, rtp, off) && !is_set(av[i].policy, rtp, off) &&
            !is_set(av[i].key, L"", all) && !is_set(av[i].policy, L"", all)) return av[i].name;
    return NULL;
}
