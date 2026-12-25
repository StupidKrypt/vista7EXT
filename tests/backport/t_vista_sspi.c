/* Windows 7's SSPI functions for "authentication identities" (secur32, credui). What is expected
 * was seen with Windows 7's and 8.1's own DLLs; the same checks pass there ("own"). */
#include "bp.h"
#include <rpc.h>
#include <sspi.h>
#define sec L"secur32.dll"
#define TOK 0x80090308u
#define ST(x) ((DWORD)(x))
typedef SEC_WINNT_AUTH_IDENTITY_EXW EX;

BOOL bp_vista_only(void)
{
    if (!bp_vx) return TRUE;
    if (bp_load(L"svx.dll")) return TRUE;
    /* (that Vista's build does have it: run.sh) */
    INFO(L"  not in this build: Windows has them\r\n");
    return FALSE;
}

static BOOL same(const WCHAR *a, const WCHAR *b) { return a && b ? !vx_wcscmp(a, b) : a == b; }
static BOOL span(const WCHAR *s, ULONG n, const WCHAR *want) { return want ? s && n == vx_wcslen(want) && !vx_wcsnicmp(s, want, n) : !n; }

static void t_prompting(void)
{
    FN(L"credui.dll", SspiIsPromptingNeeded, BOOLEAN, (ULONG));
    static const DWORD yes[] = { 5, 86, 1265, 1326, 1330, 1907, 2242, 0x80070005, 0x8007052E, 0x8009030C, 0x8009030E, 0x80090361,
                                 0xC0000022, 0xC000006A, 0xC000006D, 0xC0000071, 0xC0000224, 0xC0000388, 0xC000042D };
    static const DWORD no[] = { 0, 1, 2, 53, 87, 1327, 1331, 1909, 0x80070057, 0x80090308, 0x80090322, 0xC000006E, 0xC0000234 };
    unsigned i;
    if (!pSspiIsPromptingNeeded) return;
    for (i = 0; i < sizeof(yes) / 4; i++) { BOOL r = pSspiIsPromptingNeeded(yes[i]); bp_check(r, "prompting needed", __LINE__, yes[i]); }
    for (i = 0; i < sizeof(no) / 4; i++) { BOOL r = pSspiIsPromptingNeeded(no[i]); bp_check(!r, "no prompting", __LINE__, no[i]); }
}

void t_sspi(void)
{
    static const struct { const WCHAR *u, *d, *p, *u2, *d2, *p2; } enc[] = {
        { L"user", L"dom", L"secret", L"user", L"dom", L"secret" }, { L"dom\\user", NULL, L"secret", L"user", L"dom", L"secret" },
        { L"user@dom", NULL, L"secret", L"user@dom", NULL, L"secret" }, { L"dom\\user", L"other", L"p", L"dom\\user", L"other", L"p" },
        { L"user", NULL, NULL, L"user", NULL, NULL }, { NULL, NULL, L"p", NULL, NULL, L"p" }, { L"", L"", L"", L"", L"", L"" } };
    static const struct { const WCHAR *spn, *host; } hosts[] = {
        { L"http/host.com:80", L"host.com" }, { L"host", L"host" }, { L"", L"" }, { L"ldap/dc.x.com/x.com", L"dc.x.com" }, { L"HOST/a/b/c", L"a" },
        { L"a@b", L"a" }, { L"/x", L"x" }, { L"x/", L"" }, { L"http://www.x.com/p", L"" } };
    PVOID a = NULL, b = NULL, c = NULL;
    PWSTR u, d, p;
    EX *x;
    SEC_WINNT_AUTH_IDENTITY_W old;
    BYTE *bytes;
    ULONG n, type, size;
    BOOLEAN su, si;
    DWORD *h;
    unsigned i;
    FN(sec, SspiEncodeStringsAsAuthIdentity, LONG, (PCWSTR, PCWSTR, PCWSTR, PVOID *));
    FN(sec, SspiEncodeAuthIdentityAsStrings, LONG, (PVOID, PWSTR *, PWSTR *, PWSTR *));
    FN(sec, SspiFreeAuthIdentity, void, (PVOID));
    FN(sec, SspiLocalFree, void, (PVOID));
    FN(sec, SspiZeroAuthIdentity, void, (PVOID));
    FN(sec, SspiValidateAuthIdentity, LONG, (PVOID));
    FN(sec, SspiIsAuthIdentityEncrypted, BOOLEAN, (PVOID));
    FN(sec, SspiCopyAuthIdentity, LONG, (PVOID, PVOID *));
    FN(sec, SspiEncryptAuthIdentity, LONG, (PVOID));
    FN(sec, SspiDecryptAuthIdentity, LONG, (PVOID));
    LONG (WINAPI *enc_ex)(ULONG, PVOID) = (void *)bp_get(sec, "SspiEncryptAuthIdentityEx"), (WINAPI *dec_ex)(ULONG, PVOID) = (void *)bp_get(sec, "SspiDecryptAuthIdentityEx");      /* (Windows 8) */
    FN(sec, SspiMarshalAuthIdentity, LONG, (PVOID, ULONG *, BYTE **));
    FN(sec, SspiUnmarshalAuthIdentity, LONG, (ULONG, BYTE *, PVOID *));
    FN(sec, SspiCompareAuthIdentities, LONG, (PVOID, PVOID, BOOLEAN *, BOOLEAN *));
    FN(sec, SspiExcludePackage, LONG, (PVOID, PCWSTR, PVOID *));
    FN(sec, SspiGetTargetHostName, LONG, (PCWSTR, PWSTR *));
    FN(sec, SspiPrepareForCredRead, LONG, (PVOID, PCWSTR, ULONG *, PWSTR *));
    FN(sec, SspiPrepareForCredWrite, LONG, (PVOID, PCWSTR, ULONG *, PWSTR *, PWSTR *, BYTE **, ULONG *));
    if (!bp_vista_only()) return;
    t_prompting();
    if (!pSspiEncodeStringsAsAuthIdentity || !pSspiEncodeAuthIdentityAsStrings || !pSspiFreeAuthIdentity || !pSspiLocalFree || !pSspiCompareAuthIdentities || !pSspiExcludePackage || !pSspiDecryptAuthIdentity || !pSspiPrepareForCredWrite) return;

    /* strings -> identity -> strings; the identity is the documented structure */
    EQ(ST(pSspiEncodeStringsAsAuthIdentity(NULL, NULL, NULL, &a)), TOK);
    for (i = 0; i < sizeof(enc) / sizeof(*enc); i++) {
        a = NULL;
        EQ(pSspiEncodeStringsAsAuthIdentity(enc[i].u, enc[i].d, enc[i].p, &a), 0);
        if (!(x = a)) continue;
        EQ(x->Version, 0x200); EQ(x->Length, sizeof(EX)); EQ(x->Flags, bp_vx ? 2 : 6);        /* (Vista takes no identity with 4 in its flags) */
        OK(span(x->User, x->UserLength, enc[i].u2)); OK(!x->User == !enc[i].u2);
        OK(span(x->Domain, x->DomainLength, enc[i].d2)); OK(!x->Domain == !enc[i].d2);
        OK(span(x->Password, x->PasswordLength, enc[i].p2)); OK(!x->Password == !enc[i].p2);
        EQ(pSspiValidateAuthIdentity(a), 0); EQ(pSspiIsAuthIdentityEncrypted(a), 0);
        u = d = p = (PWSTR)1;
        EQ(pSspiEncodeAuthIdentityAsStrings(a, &u, &d, &p), 0);
        OK(same(u, enc[i].u2)); OK(same(d, enc[i].d2)); OK(same(p, enc[i].p2));
        pSspiLocalFree(u); pSspiLocalFree(d); pSspiLocalFree(p);
        pSspiFreeAuthIdentity(a);
    }
    pSspiFreeAuthIdentity(NULL); pSspiLocalFree(NULL); pSspiZeroAuthIdentity(NULL);

    /* the older structure of the program's own, also in ANSI; neither marked: not valid */
    vx_memset(&old, 0, sizeof(old));
    old.User = (USHORT *)"me"; old.UserLength = 2; old.Password = (USHORT *)"pw"; old.PasswordLength = 2; old.Flags = SEC_WINNT_AUTH_IDENTITY_ANSI;
    EQ(pSspiValidateAuthIdentity(&old), 0);
    EQ(pSspiEncodeAuthIdentityAsStrings(&old, &u, &d, &p), 0); OK(same(u, L"me")); OK(same(d, NULL)); OK(same(p, L"pw"));
    pSspiLocalFree(u); pSspiLocalFree(p);
    EQ(pSspiCopyAuthIdentity(&old, &b), 0);
    if (b) { SEC_WINNT_AUTH_IDENTITY_W *o = b; EQ(o->UserLength, 2); EQ(o->PasswordLength, 2); EQ(o->Flags & 3, SEC_WINNT_AUTH_IDENTITY_ANSI); OK(o->User != old.User); pSspiFreeAuthIdentity(b); }
    old.Flags = 0;
    EQ(ST(pSspiValidateAuthIdentity(&old)), TOK); EQ(ST(pSspiCopyAuthIdentity(&old, &b)), TOK);

    /* copies, and encrypting them in memory */
    EQ(pSspiEncodeStringsAsAuthIdentity(L"user", L"dom", L"a longer secret", &a), 0);
    b = c = NULL;
    EQ(pSspiCopyAuthIdentity(a, &b), 0);
    EQ(ST(pSspiEncryptAuthIdentity(a)), TOK);                                   /* only a copy can be */
    if (b) {
        EX *y = b;
        EQ(pSspiEncryptAuthIdentity(b), 0); EQ(pSspiIsAuthIdentityEncrypted(b), 1); EQ(pSspiEncryptAuthIdentity(b), 0);
        EQ(pSspiValidateAuthIdentity(b), 0);
        if (!bp_wine) OK(vx_wcsnicmp(y->Password, L"a longer secret", 15));   /* it is (Wine's RtlEncryptMemory does nothing) */
        EQ(ST(pSspiEncodeAuthIdentityAsStrings(b, &u, &d, &p)), TOK);
        EQ(ST(pSspiMarshalAuthIdentity(b, &n, &bytes)), TOK);
        EQ(ST(pSspiCompareAuthIdentities(a, b, &su, &si)), TOK);
        EQ(pSspiCopyAuthIdentity(b, &c), 0);                                    /* a copy of it stays encrypted */
        EQ(pSspiDecryptAuthIdentity(b), 0); EQ(pSspiIsAuthIdentityEncrypted(b), 0); EQ(pSspiDecryptAuthIdentity(b), 0);
        EQ(pSspiCompareAuthIdentities(a, b, &su, &si), 0); EQ(su, 1); EQ(si, 1);
        if (c) {
            EQ(pSspiIsAuthIdentityEncrypted(c), 1); EQ(pSspiDecryptAuthIdentity(c), 0);
            EQ(pSspiCompareAuthIdentities(a, c, &su, &si), 0); EQ(si, 1);
            pSspiFreeAuthIdentity(c);
        }
        if (enc_ex && dec_ex) {     /* what is encrypted one way is not decrypted the other */
            EQ(enc_ex(1, b), 0); if (bp_vx) EQ(ST(dec_ex(2, b)), TOK); EQ(pSspiIsAuthIdentityEncrypted(b), 1); EQ(dec_ex(1, b), 0); EQ(pSspiIsAuthIdentityEncrypted(b), 0);
            EQ(pSspiCompareAuthIdentities(a, b, &su, &si), 0); EQ(si, 1);
        }
        pSspiFreeAuthIdentity(b);
    }

    /* compared: names in any case, passwords exactly */
    EQ(pSspiEncodeStringsAsAuthIdentity(L"USER", L"Dom", L"other", &b), 0);
    EQ(pSspiCompareAuthIdentities(a, b, &su, &si), 0); EQ(su, 1); EQ(si, 0);
    EQ(pSspiCompareAuthIdentities(a, NULL, &su, &si), 0); EQ(su, 0); EQ(si, 0);
    EQ(pSspiCompareAuthIdentities(NULL, NULL, &su, &si), 0); EQ(su, 1); EQ(si, 1);
    EQ(pSspiCompareAuthIdentities(a, b, NULL, NULL), 0);
    pSspiFreeAuthIdentity(b);
    pSspiZeroAuthIdentity(a);
    x = a; EQ(x->PasswordLength, 15); EQ(((WCHAR *)x->Password)[0], 0); EQ(((WCHAR *)x->Password)[14], 0); OK(span(x->User, x->UserLength, L"user"));
    pSspiFreeAuthIdentity(a);

    /* as bytes: the same for every Windows and for 32 and 64 bits */
    EQ(pSspiEncodeStringsAsAuthIdentity(L"user", L"dom", L"secret", &a), 0);
    n = 0; bytes = NULL;
    EQ(pSspiMarshalAuthIdentity(a, &n, &bytes), 0); EQ(n, 74);
    if (bytes) {
        static const DWORD want[11] = { 0x200, 44, 44, 4, 52, 3, 58, 6, 6, 0, 0 };
        h = (DWORD *)bytes;
        for (i = 0; i < 11; i++) EQ(h[i], want[i]);
        OK(!vx_wcsnicmp((WCHAR *)(bytes + 44), L"userdomsecret", 13));
        EQ(pSspiUnmarshalAuthIdentity(n, bytes, &b), 0);
        EQ(pSspiCompareAuthIdentities(a, b, &su, &si), 0); EQ(si, 1);
        pSspiFreeAuthIdentity(b);
        EQ(ST(pSspiUnmarshalAuthIdentity(10, bytes, &b)), TOK); EQ(ST(pSspiUnmarshalAuthIdentity(0, bytes, &b)), TOK);
        if (bp_vx) {                    /* places outside the block (Windows' are not asked: they may read there) */
            h[2] = 70; h[3] = 100; EQ(ST(pSspiUnmarshalAuthIdentity(n, bytes, &b)), TOK);
            h[2] = 0xFFFFFFF0; h[3] = 4; EQ(ST(pSspiUnmarshalAuthIdentity(n, bytes, &b)), TOK);
            h[2] = 44; h[3] = 0x80000001; EQ(ST(pSspiUnmarshalAuthIdentity(n, bytes, &b)), TOK);
        }
        pSspiLocalFree(bytes);
    }

    /* packages left out */
    b = c = NULL;
    EQ(pSspiExcludePackage(a, L"NTLM", &b), 0);
    if ((x = b)) {
        OK(span(x->PackageList, x->PackageListLength, L"!NTLM")); OK(span(x->User, x->UserLength, L"user"));
        EQ(pSspiExcludePackage(b, L"Kerberos", &c), 0);
        if ((x = c)) { OK(span(x->PackageList, x->PackageListLength, L"!NTLM,!Kerberos")); pSspiFreeAuthIdentity(c); }
        EQ(pSspiExcludePackage(b, L"NTLM", &c), 0);
        if ((x = c)) { OK(span(x->PackageList, x->PackageListLength, L"!NTLM")); pSspiFreeAuthIdentity(c); }
        pSspiFreeAuthIdentity(b);
    }
    b = NULL;
    EQ(pSspiExcludePackage(NULL, L"ntlm", &b), 0);
    if ((x = b)) { OK(!x->User && !x->Password); OK(span(x->PackageList, x->PackageListLength, L"!ntlm")); pSspiFreeAuthIdentity(b); }

    /* names for the credential store */
    for (i = 0; i < sizeof(hosts) / sizeof(*hosts); i++) {
        u = NULL;
        EQ(pSspiGetTargetHostName(hosts[i].spn, &u), 0); OK(same(u, hosts[i].host)); pSspiLocalFree(u);
    }
    u = d = NULL; bytes = NULL;
    EQ(pSspiPrepareForCredRead(a, L"http/host.com:80", &type, &u), 0); EQ(type, 2); OK(same(u, L"host.com")); pSspiLocalFree(u);
    EQ(pSspiPrepareForCredRead(a, NULL, &type, &u), 0); OK(same(u, L"dom\\user")); pSspiLocalFree(u);
    EQ(pSspiPrepareForCredWrite(a, L"mytarget", &type, &u, &d, &bytes, &size), 0);
    EQ(type, 2); OK(same(u, L"mytarget")); OK(same(d, L"dom\\user")); EQ(size, 12); OK(bytes && !vx_wcsnicmp((WCHAR *)bytes, L"secret", 6));
    pSspiLocalFree(u); pSspiLocalFree(d); pSspiLocalFree(bytes);
    pSspiFreeAuthIdentity(a);

    {   /* and the packages take it: NTLM's client half, for which no server is needed */
        CredHandle cred;
        CtxtHandle ctx;
        TimeStamp ts;
        SecBuffer o = { 0, SECBUFFER_TOKEN, NULL };
        SecBufferDesc od = { SECBUFFER_VERSION, 1, &o };
        ULONG attr;
        FN(sec, AcquireCredentialsHandleW, LONG, (WCHAR *, WCHAR *, ULONG, void *, void *, void *, void *, CredHandle *, TimeStamp *));
        FN(sec, InitializeSecurityContextW, LONG, (CredHandle *, CtxtHandle *, WCHAR *, ULONG, ULONG, ULONG, SecBufferDesc *, ULONG, CtxtHandle *, SecBufferDesc *, ULONG *, TimeStamp *));
        FN(sec, FreeCredentialsHandle, LONG, (CredHandle *));
        FN(sec, DeleteSecurityContext, LONG, (CtxtHandle *));
        FN(sec, FreeContextBuffer, LONG, (void *));
        if (bp_wine || !pAcquireCredentialsHandleW || !pInitializeSecurityContextW) return;
        a = b = NULL;
        EQ(pSspiEncodeStringsAsAuthIdentity(L"user", L"dom", L"secret", &a), 0);
        EQ(pAcquireCredentialsHandleW(NULL, (WCHAR *)L"NTLM", SECPKG_CRED_OUTBOUND, NULL, a, NULL, NULL, &cred, &ts), 0);
        EQ(pInitializeSecurityContextW(&cred, NULL, (WCHAR *)L"http/x", ISC_REQ_ALLOCATE_MEMORY, 0, SECURITY_NATIVE_DREP, NULL, 0, &ctx, &od, &attr, &ts), SEC_I_CONTINUE_NEEDED);
        OK(o.cbBuffer > 8 && !vx_stricmp(o.pvBuffer, "NTLMSSP"));
        if (o.pvBuffer) pFreeContextBuffer(o.pvBuffer);
        pDeleteSecurityContext(&ctx); pFreeCredentialsHandle(&cred);
        /* encrypted: Windows 7 takes it; Vista must refuse and not try the scrambled password */
        EQ(pSspiCopyAuthIdentity(a, &b), 0); EQ(pSspiEncryptAuthIdentity(b), 0);
        i = pAcquireCredentialsHandleW(NULL, (WCHAR *)L"NTLM", SECPKG_CRED_OUTBOUND, NULL, b, NULL, NULL, &cred, &ts);
        INFO(L"  encrypted identity: %x\r\n", i);
        OK(bp_vx ? i != 0 : i == 0);
        if (!i) pFreeCredentialsHandle(&cred);
        pSspiFreeAuthIdentity(b); pSspiFreeAuthIdentity(a);
    }
}

BOOL bp_builtin(const WCHAR *dll)
{
    const char *m = (const char *)GetModuleHandleW(dll);
    return bp_wine && m && *(const DWORD *)(m + 0x40) == 0x656E6957;
}
