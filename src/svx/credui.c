/* credui.c - credui.dll: Windows 7's SspiPromptForCredentials and SspiIsPromptingNeeded.
 *
 * SspiPromptForCredentials is CredUIPromptForWindowsCredentials, which Vista has, with an
 * "authentication identity" (sspi.c) in and out instead of its packed buffer (Microsoft
 * Learn, sspi.h). The window, and who may see what is typed there, is Vista's. */
#include "../common/vx.h"
#include <rpc.h>
#include <sspi.h>
#include <ntsecapi.h>
#include <wincred.h>
#include <objbase.h>

#ifndef CREDUIWIN_CHECKBOX              /* wincred.h, Windows Vista */
#define CREDUIWIN_CHECKBOX              0x2
#endif
#ifndef CRED_PACK_PROTECTED_CREDENTIALS
#define CRED_PACK_PROTECTED_CREDENTIALS 0x1
#endif

SECURITY_STATUS SEC_ENTRY vx_SspiEncodeStringsAsAuthIdentity(PCWSTR, PCWSTR, PCWSTR, PSEC_WINNT_AUTH_IDENTITY_OPAQUE *);
SECURITY_STATUS SEC_ENTRY vx_SspiPrepareForCredWrite(PSEC_WINNT_AUTH_IDENTITY_OPAQUE, PCWSTR, PULONG, PCWSTR *, PCWSTR *, PUCHAR *, PULONG);

/* Would other credentials help after this error? The list is what Windows 7's and 8.1's
 * function says yes to, of all Win32, NTSTATUS and security errors (they agree). */
VX_EXPORT BOOLEAN SEC_ENTRY vx_SspiIsPromptingNeeded(unsigned long e)
{
    static const WORD win[] = { ERROR_ACCESS_DENIED, ERROR_INVALID_PASSWORD, ERROR_DOWNGRADE_DETECTED, ERROR_LOGON_FAILURE, ERROR_PASSWORD_EXPIRED,
                                ERROR_PASSWORD_MUST_CHANGE, 2242 /* NERR_PasswordExpired */ };
    static const DWORD other[] = { SEC_E_LOGON_DENIED, SEC_E_NO_CREDENTIALS, SEC_E_NO_CONTEXT,
                                   0xC0000022, 0xC000006A, 0xC000006D, 0xC0000071, 0xC0000224, 0xC0000388, 0xC000042D };
    unsigned i;
    DWORD w = (e >> 16) == 0x8007 ? e & 0xFFFF : e;
    VX_TRACE("SspiIsPromptingNeeded");
    for (i = 0; i < sizeof(win) / sizeof(*win); i++) if (w == win[i]) return TRUE;
    for (i = 0; i < sizeof(other) / sizeof(*other); i++) if (e == other[i]) return TRUE;
    return FALSE;
}

/* the number of a security package for the window: which kinds of credentials it offers */
static ULONG package_number(PCWSTR package)
{
    static char negotiate[] = "Negotiate";
    char name[64];
    LSA_STRING s;
    HANDLE lsa;
    ULONG id = 0;
    int n = package ? WideCharToMultiByte(CP_ACP, 0, package, -1, name, sizeof(name), NULL, NULL) : 0;
    if (LsaConnectUntrusted(&lsa) < 0) return 0;
    s.Buffer = name;
    s.Length = (USHORT)(n > 0 ? n - 1 : 0);
    s.MaximumLength = (USHORT)(s.Length + 1);
    if (!s.Length || LsaLookupAuthenticationPackage(lsa, &s, &id) < 0) {
        s.Buffer = negotiate;
        s.Length = sizeof(negotiate) - 1;
        s.MaximumLength = sizeof(negotiate);
        if (LsaLookupAuthenticationPackage(lsa, &s, &id) < 0) id = 0;
    }
    LsaDeregisterLogonProcess(lsa);
    return id;
}

static void *zero_free(void *p, SIZE_T n)
{
    if (p) { SecureZeroMemory(p, n); LocalFree(p); }
    return NULL;
}

/* what the window gave back -> an identity */
static DWORD unpack(void *blob, ULONG cb, PSEC_WINNT_AUTH_IDENTITY_OPAQUE *out)
{
    DWORD nu = 0, nd = 0, np = 0, e;
    WCHAR *b, *d, *p;
    SIZE_T all;
    if (!CredUnPackAuthenticationBufferW(CRED_PACK_PROTECTED_CREDENTIALS, blob, cb, NULL, &nu, NULL, &nd, NULL, &np) &&
        (e = GetLastError()) != ERROR_INSUFFICIENT_BUFFER) return e;
    if (nu > 0x10000 || nd > 0x10000 || np > 0x10000) return ERROR_INVALID_DATA;
    all = ((SIZE_T)nu + nd + np + 3) * sizeof(WCHAR);
    if (!(b = LocalAlloc(LPTR, all))) return ERROR_NOT_ENOUGH_MEMORY;
    d = b + nu + 1;
    p = d + nd + 1;
    if (CredUnPackAuthenticationBufferW(CRED_PACK_PROTECTED_CREDENTIALS, blob, cb, b, &nu, d, &nd, p, &np))
        e = (DWORD)vx_SspiEncodeStringsAsAuthIdentity(b, *d ? d : NULL, p, out);
    else e = GetLastError();
    zero_free(b, all);
    return e;
}

/* save what was typed, as the window's box says (docs: by this function, unless the caller does) */
static DWORD keep(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id, PCWSTR target)
{
    CREDENTIALW c;
    PCWSTR to = NULL, user = NULL;
    BYTE *blob = NULL;
    DWORD e;
    vx_memset(&c, 0, sizeof(c));
    if ((e = (DWORD)vx_SspiPrepareForCredWrite(id, target, &c.Type, &to, &user, &blob, &c.CredentialBlobSize))) return e;
    c.TargetName = (WCHAR *)to;
    c.UserName = (WCHAR *)user;
    c.CredentialBlob = blob;
    c.Persist = CRED_PERSIST_ENTERPRISE;
    if (!CredWriteW(&c, 0)) e = GetLastError();
    LocalFree((void *)to);
    LocalFree((void *)user);
    zero_free(blob, c.CredentialBlobSize);
    return e;
}

SECURITY_STATUS SEC_ENTRY vx_SspiEncodeAuthIdentityAsStrings(PSEC_WINNT_AUTH_IDENTITY_OPAQUE, PCWSTR *, PCWSTR *, PCWSTR *);

/* the names the window starts with */
static DWORD pack(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id, void **blob, DWORD *cb)
{
    PCWSTR user = NULL, domain = NULL, pw = NULL;
    WCHAR *full = NULL;
    SIZE_T n;
    DWORD e = (DWORD)vx_SspiEncodeAuthIdentityAsStrings(id, &user, &domain, &pw);
    if (e) return e;
    n = (user ? vx_wcslen(user) : 0) + (domain ? vx_wcslen(domain) : 0) + 2;
    if (!(full = LocalAlloc(LPTR, n * sizeof(WCHAR)))) e = ERROR_NOT_ENOUGH_MEMORY;
    else {
        if (domain && *domain) { vx_wcscpyn(full, domain, n); vx_wcscatn(full, L"\\", n); }
        if (user) vx_wcscatn(full, user, n);
        CredPackAuthenticationBufferW(0, full, pw ? (WCHAR *)pw : (WCHAR *)L"", NULL, cb);
        if (!*cb) e = GetLastError();
        else if (!(*blob = LocalAlloc(LPTR, *cb))) e = ERROR_NOT_ENOUGH_MEMORY;
        else if (!CredPackAuthenticationBufferW(0, full, pw ? (WCHAR *)pw : (WCHAR *)L"", *blob, cb)) {
            e = GetLastError();
            *blob = zero_free(*blob, *cb);
        }
        LocalFree(full);
    }
    LocalFree((void *)user);
    LocalFree((void *)domain);
    if (pw) zero_free((void *)pw, vx_wcslen(pw) * sizeof(WCHAR));
    return e;
}

VX_EXPORT unsigned long SEC_ENTRY vx_SspiPromptForCredentialsW(PCWSTR target, void *ui, unsigned long autherr, PCWSTR package,
                                                               PSEC_WINNT_AUTH_IDENTITY_OPAQUE in, PSEC_WINNT_AUTH_IDENTITY_OPAQUE *out,
                                                               int *save, unsigned long flags)
{
    CREDUI_INFOW info;
    WCHAR *text = NULL;
    SIZE_T n;
    void *start = NULL, *typed = NULL;
    DWORD ncstart = 0, e;
    ULONG pkg, ntyped = 0;
    BOOL box = save ? *save != 0 : FALSE;
    VX_TRACE("SspiPromptForCredentialsW");
    if (!out) return ERROR_INVALID_PARAMETER;
    *out = NULL;
    if (!target || (flags & ~(unsigned long)(SSPIPFC_CREDPROV_DO_NOT_SAVE | SSPIPFC_NO_CHECKBOX)) ||
        (ui && ((CREDUI_INFOW *)ui)->cbSize != sizeof(info))) return ERROR_INVALID_PARAMETER;
    vx_memset(&info, 0, sizeof(info));
    if (ui) info = *(CREDUI_INFOW *)ui;
    info.cbSize = sizeof(info);
    if (!info.pszMessageText || !*info.pszMessageText) {
        n = vx_wcslen(target) + 60;
        if (n > CREDUI_MAX_MESSAGE_LENGTH) return ERROR_INVALID_PARAMETER;
        if (!(text = LocalAlloc(LPTR, n * sizeof(WCHAR)))) return ERROR_NOT_ENOUGH_MEMORY;
        vx_wcscpyn(text, L"Enter your user name and password to connect to: ", n);
        vx_wcscatn(text, target, n);
        info.pszMessageText = text;
    }
    if (!info.pszCaptionText || !*info.pszCaptionText) info.pszCaptionText = target;
    if (in && (e = pack(in, &start, &ncstart))) { LocalFree(text); return e; }
    pkg = package_number(package);
    e = CredUIPromptForWindowsCredentialsW(&info, autherr, &pkg, start, ncstart, &typed, &ntyped, &box,
                                           (flags & SSPIPFC_NO_CHECKBOX) || !save ? 0 : CREDUIWIN_CHECKBOX);
    zero_free(start, ncstart);
    LocalFree(text);
    if (e) return e;                                            /* ERROR_CANCELLED: the user closed it */
    e = unpack(typed, ntyped, out);
    if (typed) { SecureZeroMemory(typed, ntyped); CoTaskMemFree(typed); }
    if (!e && save) {
        *save = box;
        if (box && !(flags & SSPIPFC_CREDPROV_DO_NOT_SAVE)) keep(*out, target);     /* (not saved: still typed) */
    }
    return e;
}

static WCHAR *wide(const char *s)
{
    int n = s ? MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0) : 0;
    WCHAR *w = n > 0 ? LocalAlloc(LPTR, n * sizeof(WCHAR)) : NULL;
    if (w) MultiByteToWideChar(CP_ACP, 0, s, -1, w, n);
    return w;
}

VX_EXPORT unsigned long SEC_ENTRY vx_SspiPromptForCredentialsA(PCSTR target, void *ui, unsigned long autherr, PCSTR package,
                                                               PSEC_WINNT_AUTH_IDENTITY_OPAQUE in, PSEC_WINNT_AUTH_IDENTITY_OPAQUE *out,
                                                               int *save, unsigned long flags)
{
    CREDUI_INFOW w;
    const CREDUI_INFOA *a = ui;
    WCHAR *t = wide(target), *p = wide(package);
    unsigned long r;
    if (out) *out = NULL;
    if (a && a->cbSize != sizeof(*a)) r = ERROR_INVALID_PARAMETER;
    else {
        vx_memset(&w, 0, sizeof(w));
        if (a) {
            w.cbSize = sizeof(w);
            w.hwndParent = a->hwndParent;
            w.hbmBanner = a->hbmBanner;
            w.pszMessageText = wide(a->pszMessageText);
            w.pszCaptionText = wide(a->pszCaptionText);
        }
        r = vx_SspiPromptForCredentialsW(t, a ? &w : NULL, autherr, p, in, out, save, flags);
        LocalFree((void *)w.pszMessageText);
        LocalFree((void *)w.pszCaptionText);
    }
    LocalFree(t);
    LocalFree(p);
    return r;
}
