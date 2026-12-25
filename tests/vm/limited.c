/* limited <program> [arguments]: starts it as an account without full rights
 * would (the same user, with the token UAC gives one), from a process that has
 * that token itself. Exit code: the program's; 251-254: it did not start.
 * The test VMs sign in as the built-in Administrator, who always has full
 * rights: what only goes wrong without them shows nowhere else.
 * Only an imitation: Chromium 109's sandbox gets no fonts with it on Windows 7, also
 * without VistaExt. To judge a browser, sign in for real (cases/steam-user.cmd). */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"

/* what follows this program's own name in the command line */
static WCHAR *rest(void)
{
    WCHAR *c = GetCommandLineW();
    if (*c == '"') { c++; while (*c && *c != '"') c++; if (*c) c++; }
    else while (*c && *c != ' ') c++;
    while (*c == ' ') c++;
    return c;
}

static int run(HANDLE tok, WCHAR *line)
{
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD code = 0;
    vx_memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!(tok ? CreateProcessAsUserW(tok, NULL, line, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)
              : CreateProcessW(NULL, line, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi))) {
        con_print(L"limited: %s: error %u\r\n", line, GetLastError());
        return tok ? 251 : 252;
    }
    if (WaitForSingleObject(pi.hProcess, 60000)) { TerminateProcess(pi.hProcess, 1); code = 253; }
    else GetExitCodeProcess(pi.hProcess, &code);
    return (int)code;
}

/* What it makes must belong to the user, as with UAC's own token. Otherwise it
 * belongs to the administrators, and Windows cannot even start a 32-bit program
 * without a manifest for it (error 5 on Vista). */
static BOOL give_to_user(HANDLE tok)
{
    static union { TOKEN_USER u; BYTE b[200]; } user;
    static union { ACL a; BYTE b[400]; } acl;
    SID_IDENTIFIER_AUTHORITY nt = { SECURITY_NT_AUTHORITY };
    TOKEN_DEFAULT_DACL dd;
    TOKEN_OWNER own;
    PSID sys;
    DWORD n;
    if (!GetTokenInformation(tok, TokenUser, &user, sizeof(user), &n) ||
        !AllocateAndInitializeSid(&nt, 1, SECURITY_LOCAL_SYSTEM_RID, 0, 0, 0, 0, 0, 0, 0, &sys) ||
        !InitializeAcl(&acl.a, sizeof(acl), ACL_REVISION) ||
        !AddAccessAllowedAce(&acl.a, ACL_REVISION, GENERIC_ALL, user.u.User.Sid) ||
        !AddAccessAllowedAce(&acl.a, ACL_REVISION, GENERIC_ALL, sys)) return FALSE;
    dd.DefaultDacl = &acl.a;
    own.Owner = user.u.User.Sid;
    return SetTokenInformation(tok, TokenOwner, &own, sizeof(own)) && SetTokenInformation(tok, TokenDefaultDacl, &dd, sizeof(dd));
}

int wmain(int argc, WCHAR **argv)
{
    static WCHAR line[1200], me[MAX_PATH];
    HANDLE tok, low;
    DWORD e = 1, n;
    BOOL second = argc > 1 && !vx_wcsicmp(argv[1], L"/go");
    if (argc < 2) return 254;
    if (!OpenProcessToken(GetCurrentProcess(), second ? TOKEN_QUERY : TOKEN_ALL_ACCESS, &tok)) { con_print(L"limited: no token: error %u\r\n", GetLastError()); return 254; }
    if (second) {                                  /* the second one, with the lesser token */
        WCHAR *c = rest() + 3;
        while (*c == ' ') c++;
        GetTokenInformation(tok, TokenElevation, &e, sizeof(e), &n);
        con_print(L"limited: elevated %u\r\n", e);
        vx_wcscpyn(line, c, 1200);
        return e ? 254 : run(NULL, line);
    }
    if (!CreateRestrictedToken(tok, 4 /* LUA_TOKEN */, 0, NULL, 0, NULL, 0, NULL, &low)) {
        con_print(L"limited: no lesser token: error %u\r\n", GetLastError());
        return 254;
    }
    if (!give_to_user(low)) { con_print(L"limited: its owner: error %u\r\n", GetLastError()); return 254; }
    GetModuleFileNameW(NULL, me, MAX_PATH);
    vx_wcscpyn(line, L"\"", 1200);
    vx_wcscatn(line, me, 1200);
    vx_wcscatn(line, L"\" /go ", 1200);
    vx_wcscatn(line, rest(), 1200);
    return run(low, line);
}
