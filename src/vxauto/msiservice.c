/* msiservice.c - Vista and 7: Windows Installer may make symbolic links.
 *
 * Packages for newer Windows do (the EA app's: "EA Desktop" is a link to the folder
 * of the version). Their steps run in Windows Installer's service, and a service has
 * only the privileges its configuration lists. SeCreateSymbolicLinkPrivilege
 * is in that list since Windows 8; on Vista and 7 the step fails with error 1314
 * and all is rolled back. So the list here gets that one entry, as on Windows 8,
 * while VistaExt is on. (The service already has the privileges that matter:
 * SeTcb, SeRestore, SeTakeOwnership, SeLoadDriver.) It counts from the service's
 * next start; it ends by itself ten minutes after the last installation.
 *
 * Microsoft Learn: SERVICE_REQUIRED_PRIVILEGES_INFO, CreateSymbolicLink. */
#include "vxauto_int.h"

#if VX_OS < 602
#define ADDED L"InstallerLinks"         /* HKLM\SOFTWARE\VistaExt: the entry is VistaExt's */

void installer_links(BOOL on)
{
    static const WCHAR priv[] = L"SeCreateSymbolicLinkPrivilege";
    SC_HANDLE m, s = NULL;
    SERVICE_REQUIRED_PRIVILEGES_INFOW *q = NULL, set;
    DWORD cb = 0, i, o = 0;
    WCHAR *list = NULL;
    BOOL has = FALSE;
    if (!on && !vx_setting(ADDED, 0)) return;              /* (not VistaExt's: it stays) */
    if (!(m = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT))) return;
    if (!(s = OpenServiceW(m, L"msiserver", SERVICE_QUERY_CONFIG | SERVICE_CHANGE_CONFIG))) {
        logf(L"Windows Installer's service: its privileges cannot be changed (error %u)", GetLastError());
        goto done;
    }
    QueryServiceConfig2W(s, SERVICE_CONFIG_REQUIRED_PRIVILEGES_INFO, NULL, 0, &cb);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || !(q = HeapAlloc(GetProcessHeap(), 0, cb)) ||
        !QueryServiceConfig2W(s, SERVICE_CONFIG_REQUIRED_PRIVILEGES_INFO, (BYTE *)q, cb, &cb)) goto done;
    if (!q->pmszRequiredPrivileges || !q->pmszRequiredPrivileges[0]) goto done;           /* no list: it has them all */
    if (!(list = HeapAlloc(GetProcessHeap(), 0, cb + sizeof(priv) + sizeof(WCHAR)))) goto done;
    {   /* all but that one, and then that one */
        const WCHAR *p = q->pmszRequiredPrivileges;
        for (; *p; p += vx_wcslen(p) + 1) {
            if (!vx_wcsicmp(p, priv)) { has = TRUE; continue; }
            for (i = 0; p[i]; i++) list[o++] = p[i];
            list[o++] = 0;
        }
    }
    if (has == on) goto done;
    if (on) for (i = 0; i < sizeof(priv) / sizeof(WCHAR); i++) list[o++] = priv[i];
    list[o] = 0;
    set.pmszRequiredPrivileges = list;
    if (on) set_dword(ADDED, 1);
    if (ChangeServiceConfig2W(s, SERVICE_CONFIG_REQUIRED_PRIVILEGES_INFO, &set)) {
        logw(on ? L"Windows Installer may make symbolic links now, as on Windows 8"
                : L"Windows Installer's privileges are Windows' own again");
        if (!on) set_dword(ADDED, 0);
    } else {
        logf(L"Windows Installer's service: its privileges could not be changed (error %u)", GetLastError());
        if (on) set_dword(ADDED, 0);
    }
done:
    if (list) HeapFree(GetProcessHeap(), 0, list);
    if (q) HeapFree(GetProcessHeap(), 0, q);
    if (s) CloseServiceHandle(s);
    CloseServiceHandle(m);
}
#else
void installer_links(BOOL on) { }
#endif
