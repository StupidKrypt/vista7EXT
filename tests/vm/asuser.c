/* asuser <program> [arguments]: starts it in a real account of its own, "vxuser", an
 * administrator as most people's account is: Windows signs it in and gives the
 * program the token UAC gives (type 3 = limited), on the same desktop.
 * limited.c only imitates that token. Made in the test VMs only.
 * Prints the token's type, elevation and integrity. Exit code: 0 started, 250-254 not. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <lm.h>

static WCHAR *rest(void)
{
    WCHAR *c = GetCommandLineW();
    if (*c == '"') { c++; while (*c && *c != '"') c++; if (*c) c++; }
    else while (*c && *c != ' ') c++;
    while (*c == ' ') c++;
    return c;
}

int wmain(int argc, WCHAR **argv)
{
    static WCHAR name[] = L"vxuser", pass[] = L"Vx-test-12", line[1200];
    static union { TOKEN_MANDATORY_LABEL l; BYTE b[100]; } il;
    static union { SID s; BYTE b[SECURITY_MAX_SID_SIZE]; } admins;
    WCHAR group[128], dom[128];
    DWORD n = sizeof(admins), g = 128, d = 128, type = 0, e = 9;
    SID_NAME_USE use;
    USER_INFO_1 u;
    LOCALGROUP_MEMBERS_INFO_3 m;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    HANDLE tok;
    NET_API_STATUS st;
    (void)argv;
    if (argc < 2) return 254;
    vx_memset(&u, 0, sizeof(u));
    u.usri1_name = name; u.usri1_password = pass; u.usri1_priv = USER_PRIV_USER; u.usri1_flags = UF_SCRIPT | UF_DONT_EXPIRE_PASSWD;
    st = NetUserAdd(NULL, 1, (BYTE *)&u, NULL);
    if (st && st != NERR_UserExists) { con_print(L"asuser: no account: error %u\r\n", st); return 253; }
    if (!CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, &admins, &n) ||
        !LookupAccountSidW(NULL, &admins, group, &g, dom, &d, &use)) return 252;
    m.lgrmi3_domainandname = name;
    st = NetLocalGroupAddMembers(NULL, group, 3, (BYTE *)&m, 1);
    if (st && st != ERROR_MEMBER_IN_ALIAS) { con_print(L"asuser: not in the group: error %u\r\n", st); return 252; }
    vx_memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    vx_wcscpyn(line, rest(), 1200);
    if (!CreateProcessWithLogonW(name, L".", pass, LOGON_WITH_PROFILE, NULL, line, 0, NULL, L"C:\\", &si, &pi)) {
        con_print(L"asuser: %s: error %u\r\n", line, GetLastError());
        return 251;
    }
    if (!OpenProcessToken(pi.hProcess, TOKEN_QUERY, &tok)) { con_print(L"asuser: started, its token: error %u\r\n", GetLastError()); return 0; }
    GetTokenInformation(tok, TokenElevationType, &type, sizeof(type), &n);
    GetTokenInformation(tok, TokenElevation, &e, sizeof(e), &n);
    n = 0;
    if (GetTokenInformation(tok, TokenIntegrityLevel, &il, sizeof(il), &n)) n = *GetSidSubAuthority(il.l.Label.Sid, 0);
    con_print(L"asuser: type %u, elevated %u, integrity 0x%x\r\n", type, e, n);
    return 0;
}
