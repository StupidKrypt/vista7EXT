/* sspi.c - secur32 / sspicli: Windows 7's functions for "authentication identities".
 *
 * An identity is a user name, a domain and a password for the SSPI functions
 * (AcquireCredentialsHandle takes it as pAuthData). Windows 7 lets a program make,
 * copy, save and wipe one without knowing what is in it (Microsoft Learn, sspi.h:
 * SspiEncodeStringsAsAuthIdentity and the others). What Windows 7 and 8.1 make is the
 * structure Vista's packages take as well, SEC_WINNT_AUTH_IDENTITY_EX, with all
 * its strings behind it in one block; the same is made here. The results were compared
 * with those two Windows' own sspicli.dll, function by function.
 *
 * Encrypted: Vista's packages do not know such an identity (Windows 7 takes it).
 * SspiEncryptAuthIdentity takes the "Unicode" and "ANSI" marks away here, so
 * that Vista refuses it instead of trying the scrambled password at the server. */
#include "../common/vx.h"
#include <rpc.h>
#include <sspi.h>
#include <ntsecapi.h>

#ifndef RTL_ENCRYPT_MEMORY_SIZE         /* ntsecapi.h */
#define RTL_ENCRYPT_MEMORY_SIZE      8
#define RTL_ENCRYPT_OPTION_SAME_LOGON 2
#endif

typedef SEC_WINNT_AUTH_IDENTITY_EXW ID;

#define F_CHARS     (SEC_WINNT_AUTH_IDENTITY_ANSI | SEC_WINNT_AUTH_IDENTITY_UNICODE)
#define F_ONEBLOCK  SEC_WINNT_AUTH_IDENTITY_MARSHALLED     /* Windows 7 sets it in what it makes; Vista's packages refuse one that has it */
#define F_ENCRYPTED 0x10u       /* SEC_WINNT_AUTH_IDENTITY_FLAGS_PROCESS_ENCRYPTED */
#define F_LOGON     0x20u       /* ..._SYSTEM_PROTECTED: for all programs of this sign-in */
#define F_COPY      0x10000u    /* ..._RESERVED: made by SspiCopyAuthIdentity, its password has room to be encrypted */
#define CHARS_KEPT  8           /* while encrypted, F_CHARS lies this many bits higher */
#define E_TOKEN     ((SECURITY_STATUS)SEC_E_INVALID_TOKEN)

enum { USER, DOMAIN_, PASSWORD, PACKAGES, PARTS };
typedef struct { const void *s[PARTS]; ULONG n[PARTS]; ULONG flags; ULONG cs; } view;      /* cs: bytes per character */

static BOOL is_ex(const void *p) { return *(const ULONG *)p == SEC_WINNT_AUTH_IDENTITY_VERSION; }

/* the flags of either form (the first ULONG of the older form is half of a pointer) */
static ULONG *flags_of(void *p) { return is_ex(p) ? &((ID *)p)->Flags : &((SEC_WINNT_AUTH_IDENTITY_W *)p)->Flags; }

static void look(const void *p, view *v)
{
    if (is_ex(p)) {
        const ID *x = p;
        v->s[USER] = x->User;             v->n[USER] = x->UserLength;
        v->s[DOMAIN_] = x->Domain;        v->n[DOMAIN_] = x->DomainLength;
        v->s[PASSWORD] = x->Password;     v->n[PASSWORD] = x->PasswordLength;
        v->s[PACKAGES] = x->PackageList;  v->n[PACKAGES] = x->PackageListLength;
        v->flags = x->Flags;
    } else {
        const SEC_WINNT_AUTH_IDENTITY_W *x = p;
        v->s[USER] = x->User;             v->n[USER] = x->UserLength;
        v->s[DOMAIN_] = x->Domain;        v->n[DOMAIN_] = x->DomainLength;
        v->s[PASSWORD] = x->Password;     v->n[PASSWORD] = x->PasswordLength;
        v->s[PACKAGES] = NULL;            v->n[PACKAGES] = 0;
        v->flags = x->Flags;
    }
    if (v->flags & F_ENCRYPTED) v->flags |= (v->flags >> CHARS_KEPT) & F_CHARS;
    v->cs = (v->flags & SEC_WINNT_AUTH_IDENTITY_ANSI) ? 1 : 2;
}

static void view_strings(view *v, PCWSTR user, PCWSTR domain, PCWSTR password)
{
    vx_memset(v, 0, sizeof(*v));
    v->s[USER] = user;         v->n[USER] = user ? (ULONG)vx_wcslen(user) : 0;
    v->s[DOMAIN_] = domain;    v->n[DOMAIN_] = domain ? (ULONG)vx_wcslen(domain) : 0;
    v->s[PASSWORD] = password; v->n[PASSWORD] = password ? (ULONG)vx_wcslen(password) : 0;
    v->flags = SEC_WINNT_AUTH_IDENTITY_UNICODE;
    v->cs = 2;
}

/* RtlEncryptMemory takes blocks of eight bytes */
static ULONG room(ULONG bytes) { return (bytes + RTL_ENCRYPT_MEMORY_SIZE - 1) & ~(ULONG)(RTL_ENCRYPT_MEMORY_SIZE - 1); }

static ID *build(const view *v, ULONG flags)
{
    SIZE_T cb = sizeof(ID);
    ID *x;
    BYTE *at;
    const void *to[PARTS];
    int i;
    /* (each ends in a zero; the password's place is a multiple of eight, and lies at one) */
    for (i = 0; i < PARTS; i++) {
        if (v->n[i] > 0x100000) return NULL;
        cb += 16 + room((v->n[i] + 1) * v->cs);
    }
    if (!(x = LocalAlloc(LPTR, cb))) return NULL;
    at = (BYTE *)(x + 1);
    for (i = 0; i < PARTS; i++) {
        to[i] = NULL;
        if (!v->s[i]) continue;
        at = (BYTE *)(((ULONG_PTR)at + 7) & ~(ULONG_PTR)7);
        vx_memcpy(at, v->s[i], i == PASSWORD && (flags & F_ENCRYPTED) ? room(v->n[i] * v->cs) : v->n[i] * v->cs);
        to[i] = at;
        at += room((v->n[i] + 1) * v->cs);
    }
    x->Version = SEC_WINNT_AUTH_IDENTITY_VERSION;
    x->Length = sizeof(*x);
    x->User = (void *)to[USER];            x->UserLength = to[USER] ? v->n[USER] : 0;
    x->Domain = (void *)to[DOMAIN_];       x->DomainLength = to[DOMAIN_] ? v->n[DOMAIN_] : 0;
    x->Password = (void *)to[PASSWORD];    x->PasswordLength = to[PASSWORD] ? v->n[PASSWORD] : 0;
    x->PackageList = (void *)to[PACKAGES]; x->PackageListLength = to[PACKAGES] ? v->n[PACKAGES] : 0;
    x->Flags = flags;
    return x;
}

static WCHAR *text(const void *s, ULONG n, ULONG cs)
{
    int need = cs == 1 && n ? MultiByteToWideChar(CP_ACP, 0, s, (int)n, NULL, 0) : (int)n;
    WCHAR *w = need < 0 ? NULL : LocalAlloc(LPTR, ((SIZE_T)need + 1) * sizeof(WCHAR));
    if (!w) return NULL;
    if (cs == 1 && n) MultiByteToWideChar(CP_ACP, 0, s, (int)n, w, need);
    else vx_memcpy(w, s, n * sizeof(WCHAR));
    return w;
}

static void wipe_free(WCHAR *w)
{
    if (!w) return;
    SecureZeroMemory(w, vx_wcslen(w) * sizeof(WCHAR));
    LocalFree(w);
}

VX_EXPORT void SEC_ENTRY vx_SspiLocalFree(void *p) { if (p) LocalFree(p); }

VX_EXPORT BOOLEAN SEC_ENTRY vx_SspiIsAuthIdentityEncrypted(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id)
{
    return id && (*flags_of(id) & (F_ENCRYPTED | F_LOGON)) != 0;
}

VX_EXPORT SECURITY_STATUS SEC_ENTRY vx_SspiValidateAuthIdentity(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id)
{
    view v;
    int i;
    VX_TRACE("SspiValidateAuthIdentity");
    if (!id) return E_TOKEN;
    look(id, &v);
    if (!(v.flags & F_CHARS)) return E_TOKEN;
    for (i = 0; i < PARTS; i++) if (v.n[i] && !v.s[i]) return E_TOKEN;
    return SEC_E_OK;
}

VX_EXPORT void SEC_ENTRY vx_SspiZeroAuthIdentity(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id)
{
    view v;
    if (!id) return;
    look(id, &v);
    if (v.s[PASSWORD] && v.n[PASSWORD]) SecureZeroMemory((void *)v.s[PASSWORD], (SIZE_T)v.n[PASSWORD] * v.cs);
}

VX_EXPORT void SEC_ENTRY vx_SspiFreeAuthIdentity(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id)
{
    VX_TRACE("SspiFreeAuthIdentity");
    if (!id) return;
    vx_SspiZeroAuthIdentity(id);
    LocalFree(id);
}

VX_EXPORT SECURITY_STATUS SEC_ENTRY vx_SspiEncodeStringsAsAuthIdentity(PCWSTR user, PCWSTR domain, PCWSTR password,
                                                                       PSEC_WINNT_AUTH_IDENTITY_OPAQUE *out)
{
    view v;
    const WCHAR *s;
    VX_TRACE("SspiEncodeStringsAsAuthIdentity");
    if (!out) return E_TOKEN;
    *out = NULL;
    if (!user && !domain && !password) return E_TOKEN;
    /* "@@E...": what Windows 7 writes for an identity with a list of packages; not a name */
    if (user && user[0] == '@' && user[1] == '@' && user[2] == 'E') return SEC_E_UNSUPPORTED_FUNCTION;
    view_strings(&v, user, domain, password);
    if (user && !domain) {                                       /* "domain\user" */
        for (s = user; *s && *s != '\\'; s++) ;
        if (*s) {
            v.s[DOMAIN_] = user;  v.n[DOMAIN_] = (ULONG)(s - user);
            v.s[USER] = s + 1;    v.n[USER] = (ULONG)vx_wcslen(s + 1);
        }
    }
    *out = build(&v, SEC_WINNT_AUTH_IDENTITY_UNICODE);
    return *out ? SEC_E_OK : SEC_E_INSUFFICIENT_MEMORY;
}

/* an identity with a list of packages has no form of three plain strings:
 * to leave the list out would allow what the program excluded */
VX_EXPORT SECURITY_STATUS SEC_ENTRY vx_SspiEncodeAuthIdentityAsStrings(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id, PCWSTR *user,
                                                                       PCWSTR *domain, PCWSTR *password)
{
    view v;
    WCHAR *w[3] = { NULL, NULL, NULL };
    int i;
    VX_TRACE("SspiEncodeAuthIdentityAsStrings");
    if (!id || !user || !domain || !password) return E_TOKEN;
    *user = *domain = *password = NULL;
    look(id, &v);
    if (v.flags & (F_ENCRYPTED | F_LOGON)) return E_TOKEN;
    if (v.n[PACKAGES]) return SEC_E_UNSUPPORTED_FUNCTION;
    for (i = USER; i <= PASSWORD; i++) {
        if (!v.s[i] || (w[i] = text(v.s[i], v.n[i], v.cs))) continue;
        for (i = 0; i < 3; i++) wipe_free(w[i]);
        return SEC_E_INSUFFICIENT_MEMORY;
    }
    *user = w[USER]; *domain = w[DOMAIN_]; *password = w[PASSWORD];
    return SEC_E_OK;
}

VX_EXPORT SECURITY_STATUS SEC_ENTRY vx_SspiCopyAuthIdentity(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id, PSEC_WINNT_AUTH_IDENTITY_OPAQUE *out)
{
    view v;
    VX_TRACE("SspiCopyAuthIdentity");
    if (!out) return E_TOKEN;
    *out = NULL;
    if (vx_SspiValidateAuthIdentity(id)) return E_TOKEN;
    look(id, &v);
    /* (encrypted: the flags as they stand, with the marks still away) */
    if (!(*out = build(&v, (*flags_of(id) & ~F_ONEBLOCK) | F_COPY))) return SEC_E_INSUFFICIENT_MEMORY;
    if (!is_ex(id)) {                   /* the older form stays that (it is the shorter one) */
        ID x = *(ID *)*out;
        SEC_WINNT_AUTH_IDENTITY_W *o = *out;
        o->User = x.User;         o->UserLength = x.UserLength;
        o->Domain = x.Domain;     o->DomainLength = x.DomainLength;
        o->Password = x.Password; o->PasswordLength = x.PasswordLength;
        o->Flags = x.Flags;
    }
    return SEC_E_OK;
}

/* ---- encrypted in memory --------------------------------------------------
 * Only a copy can be, as on Windows 7 and 8.1: elsewhere the password need not have
 * the room. Options are Windows 8's (SspiEncryptAuthIdentityEx). */
#define OPT_SAME_LOGON   1
#define OPT_SAME_PROCESS 2

static SECURITY_STATUS crypt_password(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id, ULONG opt, BOOL encrypt)
{
    view v;
    ULONG *f, how = opt == OPT_SAME_LOGON ? RTL_ENCRYPT_OPTION_SAME_LOGON : 0, mark = opt == OPT_SAME_LOGON ? F_LOGON : 0, n;
    if (opt != OPT_SAME_LOGON && opt != OPT_SAME_PROCESS) return SEC_E_UNSUPPORTED_FUNCTION;
    if (vx_SspiValidateAuthIdentity(id)) return E_TOKEN;
    f = flags_of(id);
    if (!(*f & F_COPY)) return E_TOKEN;
    if (encrypt == !!(*f & F_ENCRYPTED)) return SEC_E_OK;        /* it is already */
    if (!encrypt && (*f & F_LOGON) != mark) return E_TOKEN;      /* the other way */
    look(id, &v);
    n = room(v.n[PASSWORD] * v.cs);
    if (n && (encrypt ? RtlEncryptMemory((void *)v.s[PASSWORD], n, how) : RtlDecryptMemory((void *)v.s[PASSWORD], n, how)) < 0)
        return SEC_E_INTERNAL_ERROR;
    if (encrypt) *f = (*f & ~F_CHARS) | F_ENCRYPTED | mark | (*f & F_CHARS) << CHARS_KEPT;
    else *f = (*f & ~(F_ENCRYPTED | F_LOGON | F_CHARS << CHARS_KEPT)) | (*f >> CHARS_KEPT & F_CHARS);
    return SEC_E_OK;
}

VX_EXPORT SECURITY_STATUS SEC_ENTRY vx_SspiEncryptAuthIdentity(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id)
{
    VX_TRACE("SspiEncryptAuthIdentity");
    return crypt_password(id, OPT_SAME_PROCESS, TRUE);
}

VX_EXPORT SECURITY_STATUS SEC_ENTRY vx_SspiDecryptAuthIdentity(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id)
{
    return crypt_password(id, OPT_SAME_PROCESS, FALSE);
}

VX_EXPORT SECURITY_STATUS SEC_ENTRY vx_SspiEncryptAuthIdentityEx(ULONG options, PSEC_WINNT_AUTH_IDENTITY_OPAQUE id)
{
    VX_TRACE("SspiEncryptAuthIdentityEx");
    return crypt_password(id, options, TRUE);
}

VX_EXPORT SECURITY_STATUS SEC_ENTRY vx_SspiDecryptAuthIdentityEx(ULONG options, PSEC_WINNT_AUTH_IDENTITY_OPAQUE id)
{
    return crypt_password(id, options, FALSE);
}

/* ---- as one block of bytes -------------------------------------------------
 * Eleven ULONGs, SEC_WINNT_AUTH_IDENTITY_EX as a 32-bit program has it with places in
 * the block instead of pointers, then the strings and four zero bytes. 32- and 64-bit
 * programs, Windows 7 and later read it alike. */
enum { M_VERSION, M_LENGTH, M_USER, M_NUSER, M_DOMAIN, M_NDOMAIN, M_PASSWORD, M_NPASSWORD, M_FLAGS, M_PACKAGES, M_NPACKAGES, M_COUNT };
#define M_HEADER (M_COUNT * sizeof(ULONG))
static const BYTE m_at[PARTS] = { M_USER, M_DOMAIN, M_PASSWORD, M_PACKAGES };

VX_EXPORT SECURITY_STATUS SEC_ENTRY vx_SspiMarshalAuthIdentity(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id, unsigned long *len, char **out)
{
    view v;
    ULONG h[M_COUNT], cb = M_HEADER;
    BYTE *b;
    int i;
    VX_TRACE("SspiMarshalAuthIdentity");
    if (!len || !out) return E_TOKEN;
    *len = 0;
    *out = NULL;
    if (vx_SspiValidateAuthIdentity(id)) return E_TOKEN;
    look(id, &v);
    if (v.flags & (F_ENCRYPTED | F_LOGON)) return E_TOKEN;
    vx_memset(h, 0, sizeof(h));
    h[M_VERSION] = SEC_WINNT_AUTH_IDENTITY_VERSION;
    h[M_LENGTH] = M_HEADER;
    h[M_FLAGS] = v.flags | F_ONEBLOCK;
    for (i = 0; i < PARTS; i++) {
        if (!v.s[i]) continue;
        if (v.n[i] > 0x100000) return E_TOKEN;
        h[m_at[i]] = cb;
        h[m_at[i] + 1] = v.n[i];
        cb += v.n[i] * v.cs;
    }
    if (!(b = LocalAlloc(LPTR, cb + 4))) return SEC_E_INSUFFICIENT_MEMORY;
    vx_memcpy(b, h, sizeof(h));
    for (i = 0; i < PARTS; i++) if (v.s[i]) vx_memcpy(b + h[m_at[i]], v.s[i], v.n[i] * v.cs);
    *len = cb + 4;
    *out = (char *)b;
    return SEC_E_OK;
}

VX_EXPORT SECURITY_STATUS SEC_ENTRY vx_SspiUnmarshalAuthIdentity(unsigned long len, char *in, PSEC_WINNT_AUTH_IDENTITY_OPAQUE *out)
{
    view v;
    ULONG h[M_COUNT];
    int i;
    VX_TRACE("SspiUnmarshalAuthIdentity");
    if (!out) return E_TOKEN;
    *out = NULL;
    if (!in || len < M_HEADER) return E_TOKEN;
    vx_memcpy(h, in, sizeof(h));
    if (h[M_VERSION] != SEC_WINNT_AUTH_IDENTITY_VERSION || h[M_LENGTH] < M_HEADER || !(h[M_FLAGS] & F_CHARS) ||
        (h[M_FLAGS] & (F_ENCRYPTED | F_LOGON))) return E_TOKEN;
    vx_memset(&v, 0, sizeof(v));
    v.flags = h[M_FLAGS];
    v.cs = (v.flags & SEC_WINNT_AUTH_IDENTITY_ANSI) ? 1 : 2;
    for (i = 0; i < PARTS; i++) {
        ULONG at = h[m_at[i]], n = h[m_at[i] + 1];
        if (!at) { if (n) return E_TOKEN; continue; }
        if (at < M_HEADER || at > len || n > (len - at) / v.cs) return E_TOKEN;
        v.s[i] = in + at;
        v.n[i] = n;
    }
    *out = build(&v, v.flags & F_CHARS);
    return *out ? SEC_E_OK : SEC_E_INSUFFICIENT_MEMORY;
}

/* ---- comparing, packages, names ------------------------------------------- */
static BOOL same_text(const view *a, const view *b, int part, BOOL any_case)
{
    WCHAR *x = text(a->s[part] ? a->s[part] : L"", a->s[part] ? a->n[part] : 0, a->cs);
    WCHAR *y = text(b->s[part] ? b->s[part] : L"", b->s[part] ? b->n[part] : 0, b->cs);
    BOOL same = x && y && CompareStringOrdinal(x, -1, y, -1, any_case) == CSTR_EQUAL;
    wipe_free(x);
    wipe_free(y);
    return same;
}

VX_EXPORT SECURITY_STATUS SEC_ENTRY vx_SspiCompareAuthIdentities(PSEC_WINNT_AUTH_IDENTITY_OPAQUE a, PSEC_WINNT_AUTH_IDENTITY_OPAQUE b,
                                                                 PBOOLEAN same_user, PBOOLEAN same_identity)
{
    view x, y;
    BOOLEAN user, all;
    VX_TRACE("SspiCompareAuthIdentities");
    if (same_user) *same_user = FALSE;
    if (same_identity) *same_identity = FALSE;
    if (!a || !b) user = all = !a && !b;
    else {
        if (vx_SspiValidateAuthIdentity(a) || vx_SspiValidateAuthIdentity(b) ||
            vx_SspiIsAuthIdentityEncrypted(a) || vx_SspiIsAuthIdentityEncrypted(b)) return E_TOKEN;
        look(a, &x);
        look(b, &y);
        user = same_text(&x, &y, USER, TRUE) && same_text(&x, &y, DOMAIN_, TRUE);
        all = user && same_text(&x, &y, PASSWORD, FALSE) && same_text(&x, &y, PACKAGES, TRUE);
    }
    if (same_user) *same_user = user;
    if (same_identity) *same_identity = all;
    return SEC_E_OK;
}

/* is "!name" in the list (separated by commas)? */
static BOOL listed(const WCHAR *list, const WCHAR *name)
{
    SIZE_T n = vx_wcslen(name);
    for (;;) {
        if (*list == '!' && !vx_wcsnicmp(list + 1, name, n) && (!list[n + 1] || list[n + 1] == ',')) return TRUE;
        while (*list && *list != ',') list++;
        if (!*list++) return FALSE;
    }
}

VX_EXPORT SECURITY_STATUS SEC_ENTRY vx_SspiExcludePackage(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id, PCWSTR package, PSEC_WINNT_AUTH_IDENTITY_OPAQUE *out)
{
    view v, w;
    WCHAR *old = NULL, *list, *part[PASSWORD + 1] = { NULL, NULL, NULL };
    SIZE_T n;
    int i;
    SECURITY_STATUS r = SEC_E_INSUFFICIENT_MEMORY;
    VX_TRACE("SspiExcludePackage");
    if (!out) return E_TOKEN;
    *out = NULL;
    if (!package) return E_TOKEN;
    if (id) {
        if (vx_SspiValidateAuthIdentity(id) || vx_SspiIsAuthIdentityEncrypted(id)) return E_TOKEN;
        look(id, &v);
        if (v.n[PACKAGES] && !(old = text(v.s[PACKAGES], v.n[PACKAGES], v.cs))) return r;
    } else view_strings(&v, NULL, NULL, NULL);
    n = (old ? vx_wcslen(old) : 0) + vx_wcslen(package) + 3;
    if (!(list = LocalAlloc(LPTR, n * sizeof(WCHAR)))) { LocalFree(old); return r; }
    if (old) vx_wcscpyn(list, old, n);
    if (!old || !listed(old, package)) {
        if (old) vx_wcscatn(list, L",", n);
        vx_wcscatn(list, L"!", n);
        vx_wcscatn(list, package, n);
    }
    view_strings(&w, NULL, NULL, NULL);
    for (i = USER; i <= PASSWORD; i++) {
        if (!v.s[i]) continue;
        if (!(part[i] = text(v.s[i], v.n[i], v.cs))) goto done;
        w.s[i] = part[i];
        w.n[i] = (ULONG)vx_wcslen(part[i]);
    }
    w.s[PACKAGES] = list;
    w.n[PACKAGES] = (ULONG)vx_wcslen(list);
    if ((*out = build(&w, SEC_WINNT_AUTH_IDENTITY_UNICODE))) r = SEC_E_OK;
done:
    for (i = USER; i <= PASSWORD; i++) wipe_free(part[i]);
    LocalFree(list);
    LocalFree(old);
    return r;
}

/* "http/host.com:80" -> "host.com", "host" -> "host" */
VX_EXPORT SECURITY_STATUS SEC_ENTRY vx_SspiGetTargetHostName(PCWSTR target, PWSTR *host)
{
    const WCHAR *s, *e;
    VX_TRACE("SspiGetTargetHostName");
    if (!host) return E_TOKEN;
    *host = NULL;
    if (!target) return E_TOKEN;
    for (s = target; *s && *s != '/'; s++) ;
    s = *s ? s + 1 : target;
    for (e = s; *e && *e != '/' && *e != ':' && *e != '@'; e++) ;
    if (!(*host = LocalAlloc(LPTR, (e - s + 1) * sizeof(WCHAR)))) return SEC_E_INSUFFICIENT_MEMORY;
    vx_memcpy(*host, s, (e - s) * sizeof(WCHAR));
    return SEC_E_OK;
}

/* "domain\user", or the name as it is */
static WCHAR *full_name(const view *v)
{
    WCHAR *u = text(v->s[USER] ? v->s[USER] : L"", v->s[USER] ? v->n[USER] : 0, v->cs), *d, *f;
    SIZE_T n;
    if (!u || !v->s[DOMAIN_] || !v->n[DOMAIN_]) return u;
    if ((d = text(v->s[DOMAIN_], v->n[DOMAIN_], v->cs))) {
        n = vx_wcslen(d) + vx_wcslen(u) + 2;
        if ((f = LocalAlloc(LPTR, n * sizeof(WCHAR)))) {
            vx_wcscpyn(f, d, n);
            vx_wcscatn(f, L"\\", n);
            vx_wcscatn(f, u, n);
        }
        LocalFree(d);
    } else f = NULL;
    LocalFree(u);
    return f;
}

static SECURITY_STATUS cred_names(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id, PCWSTR target, ULONG *type, WCHAR **to, WCHAR **user)
{
    view v;
    SECURITY_STATUS r;
    if (vx_SspiValidateAuthIdentity(id) || vx_SspiIsAuthIdentityEncrypted(id)) return E_TOKEN;
    look(id, &v);
    if (!(*user = full_name(&v))) return SEC_E_INSUFFICIENT_MEMORY;
    /* a certificate's name (CredMarshalCredential) */
    *type = (*user)[0] == '@' && (*user)[1] == '@' && (*user)[2] == 'B' ? 3 /* CRED_TYPE_DOMAIN_CERTIFICATE */ : 2 /* ..._PASSWORD */;
    if (target) r = vx_SspiGetTargetHostName(target, to);
    else r = (*to = text(*user, (ULONG)vx_wcslen(*user), 2)) ? SEC_E_OK : SEC_E_INSUFFICIENT_MEMORY;
    if (r) { LocalFree(*user); *user = NULL; }
    return r;
}

VX_EXPORT SECURITY_STATUS SEC_ENTRY vx_SspiPrepareForCredRead(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id, PCWSTR target, PULONG type, PCWSTR *cred_target)
{
    WCHAR *user = NULL, *to = NULL;
    SECURITY_STATUS r;
    VX_TRACE("SspiPrepareForCredRead");
    if (!type || !cred_target) return E_TOKEN;
    *type = 0;
    *cred_target = NULL;
    if ((r = cred_names(id, target, type, &to, &user))) return r;
    LocalFree(user);
    *cred_target = to;
    return SEC_E_OK;
}

VX_EXPORT SECURITY_STATUS SEC_ENTRY vx_SspiPrepareForCredWrite(PSEC_WINNT_AUTH_IDENTITY_OPAQUE id, PCWSTR target, PULONG type, PCWSTR *cred_target,
                                                               PCWSTR *cred_user, PUCHAR *blob, PULONG size)
{
    WCHAR *user = NULL, *to = NULL, *pw = NULL;
    view v;
    SECURITY_STATUS r;
    VX_TRACE("SspiPrepareForCredWrite");
    if (!type || !cred_target || !cred_user || !blob || !size) return E_TOKEN;
    *type = *size = 0;
    *cred_target = *cred_user = NULL;
    *blob = NULL;
    if ((r = cred_names(id, target, type, &to, &user))) return r;
    look(id, &v);
    if (v.s[PASSWORD] && !(pw = text(v.s[PASSWORD], v.n[PASSWORD], v.cs))) { LocalFree(to); LocalFree(user); return SEC_E_INSUFFICIENT_MEMORY; }
    *cred_target = to;
    *cred_user = user;
    *blob = (BYTE *)pw;
    *size = pw ? (ULONG)(vx_wcslen(pw) * sizeof(WCHAR)) : 0;
    return SEC_E_OK;
}
