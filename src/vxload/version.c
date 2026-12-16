/* version.c - what the program reads in the registry: the Windows version it is
 * told, and on 7 and 8 that WinINet may use TLS 1.2.
 *
 * A version setting changes what GetVersionEx, RtlGetVersion and
 * VerifyVersionInfo report (kernelvx writes it into the PEB). Programs and
 * installers also read HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion
 * (CurrentBuild, ProductName, DisplayVersion, ...), often through Windows'
 * own DLLs (advapi32, shlwapi, .NET). All of that ends in NtQueryValueKey
 * (by name) or NtEnumerateValueKey (listing the key): while the PEB says
 * another version than the real one, those values of that key are answered
 * from the PEB, the way that Windows itself would show them. Nothing else is
 * touched, and nothing at all without a version setting. */
#include "vxload_int.h"
#include "../common/releases.h"

typedef NTSTATUS (NTAPI *qvk_fn)(HANDLE, PUNICODE_STRING, KEY_VALUE_INFORMATION_CLASS, PVOID, ULONG, PULONG);
static void *g_real_qvk;

/* is the program told another version than the real one? */
BOOL version_told(ULONG *maj, ULONG *min, ULONG *bld)
{
    vx_peb_version(maj, min, bld);
    return *maj != VX_KUSER_NT_MAJOR || *min != VX_KUSER_NT_MINOR ||
           (g_real_build && *bld != g_real_build);
}

enum { V_CURVER, V_BUILD, V_BUILDNUM, V_MAJORNUM, V_MINORNUM, V_CSD, V_CSDBUILD, V_PRODUCT, V_EDITION,
       V_RELEASEID, V_DISPLAYVER, V_UBR, V_BUILDLAB, V_BUILDLABEX, V_INSTTYPE, V_COUNT };
static const WCHAR *g_vnames[V_COUNT] = { L"CurrentVersion", L"CurrentBuild", L"CurrentBuildNumber",
    L"CurrentMajorVersionNumber", L"CurrentMinorVersionNumber", L"CSDVersion", L"CSDBuildNumber", L"ProductName",
    L"EditionID", L"ReleaseId", L"DisplayVersion", L"UBR", L"BuildLab", L"BuildLabEx", L"InstallationType" };

/* HKLM\SOFTWARE\[Wow6432Node\]Microsoft\Windows NT\CurrentVersion ? */
static BOOL is_cv_key(HANDLE key)
{
    static const WCHAR pre[] = L"\\REGISTRY\\MACHINE\\SOFTWARE\\", suf[] = L"\\Microsoft\\Windows NT\\CurrentVersion";
    union { KEY_NAME_INFORMATION k; BYTE b[sizeof(KEY_NAME_INFORMATION) + 400]; } u;
    ULONG got = 0, n, i, np = sizeof(pre) / sizeof(WCHAR) - 1, ns = sizeof(suf) / sizeof(WCHAR) - 1;
    if (NtQueryKey(key, KeyNameInformation, &u, sizeof(u) - 2, &got) < 0) return FALSE;
    n = u.k.NameLength / sizeof(WCHAR);
    if (n != np - 1 + ns && n != np + 11 + ns) return FALSE;     /* "SOFTWARE" or "SOFTWARE\Wow6432Node" */
    if (n == np + 11 + ns)
        for (i = 0; i < 11; i++) if (vx_low(u.k.Name[np + i]) != L"wow6432node"[i]) return FALSE;
    for (i = 0; i < np - 1; i++) if (vx_low(u.k.Name[i]) != vx_low(pre[i])) return FALSE;
    for (i = 0; i < ns; i++) if (vx_low(u.k.Name[n - ns + i]) != vx_low(suf[i])) return FALSE;
    return TRUE;
}

static void wcat(WCHAR *d, SIZE_T cch, const WCHAR *s) { SIZE_T n = wlen(d); while (*s && n + 1 < cch) d[n++] = *s++; d[n] = 0; }
static void wnum(WCHAR *d, SIZE_T cch, ULONG v)
{
    WCHAR t[12];
    int n = 0;
    do { t[n++] = (WCHAR)('0' + v % 10); v /= 10; } while (v);
    while (n) { WCHAR c[2] = { t[--n], 0 }; wcat(d, cch, c); }
}

static NTSTATUS real_qvk(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS cls, PVOID buf, ULONG len, PULONG res)
{
    return ((qvk_fn)g_real_qvk)(key, name, cls, buf, len, res);
}

/* the real string value (for the edition) */
static BOOL real_sz(HANDLE key, const WCHAR *vname, WCHAR *out, SIZE_T cch)
{
    union { KEY_VALUE_PARTIAL_INFORMATION i; BYTE b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 200]; } v;
    UNICODE_STRING us;
    ULONG got, n, i;
    ustr(&us, vname, wlen(vname));
    out[0] = 0;
    if (real_qvk(key, &us, KeyValuePartialInformation, &v, sizeof(v) - 2, &got) < 0 || v.i.Type != REG_SZ) return FALSE;
    n = v.i.DataLength / sizeof(WCHAR);
    for (i = 0; i < n && i + 1 < cch && ((WCHAR *)v.i.Data)[i]; i++) out[i] = ((WCHAR *)v.i.Data)[i];
    out[i] = 0;
    return TRUE;
}

static BOOL has(const WCHAR *s, const WCHAR *w)
{
    SIZE_T i, j;
    for (i = 0; s[i]; i++) {
        for (j = 0; w[j] && s[i + j] && vx_low(s[i + j]) == vx_low(w[j]); j++) ;
        if (!w[j]) return TRUE;
    }
    return FALSE;
}

/* the value as the told Windows has it: type and data (FALSE: it has none) */
static BOOL fake_value(HANDLE key, int which, ULONG maj, ULONG min, ULONG bld, ULONG *type, BYTE *data, ULONG *size)
{
    WCHAR *w = (WCHAR *)data, ed[64];
    const vx_release *r = vx_find_release(bld);
    BOOL ten = maj >= 10;
    *type = REG_SZ;
    w[0] = 0;
    switch (which) {
    case V_CURVER:                          /* Windows 10 and 11 still say 6.3 here */
        if (ten) wcat(w, 64, L"6.3");
        else { wnum(w, 64, maj); wcat(w, 64, L"."); wnum(w, 64, min); }
        break;
    case V_BUILD: case V_BUILDNUM: wnum(w, 64, bld); break;
    case V_MAJORNUM: case V_MINORNUM:
        if (!ten) return FALSE;
        *type = REG_DWORD; *(ULONG *)data = which == V_MAJORNUM ? maj : min; *size = 4;
        return TRUE;
    case V_CSD: {
        const UNICODE_STRING *c = (const UNICODE_STRING *)(vx_peb() + VX_PEB_CSDSTR);
        SIZE_T k;
        if (!c->Length || !c->Buffer) return FALSE;
        for (k = 0; k < c->Length / sizeof(WCHAR) && k < 63; k++) w[k] = c->Buffer[k];
        w[k] = 0;
        break;
    }
    case V_CSDBUILD: return FALSE;           /* only the real Vista/7 have it: then not asked here */
    case V_EDITION: case V_PRODUCT: {
        const WCHAR *e;                      /* the edition, carried over to the told Windows */
        real_sz(key, L"EditionID", ed, 64);
        if (ten) {
            e = has(ed, L"Enterprise") ? L"Enterprise" : (has(ed, L"Home") || has(ed, L"Starter")) ? L"Home" : L"Pro";
            if (which == V_EDITION) wcat(w, 64, e[0] == 'P' ? L"Professional" : e[0] == 'H' ? L"Core" : L"Enterprise");
            /* Windows 11 too says "Windows 10" here; programs go by the build */
            else { wcat(w, 64, L"Windows 10 "); wcat(w, 64, e); }
        } else {
            if (which == V_EDITION) { wcat(w, 64, ed); break; }
            e = has(ed, L"Enterprise") ? L"Enterprise" : has(ed, L"Ultimate") ? L"Ultimate" :
                has(ed, L"HomePremium") ? L"Home Premium" : has(ed, L"HomeBasic") ? L"Home Basic" :
                has(ed, L"Starter") ? L"Starter" : L"Professional";
            if (maj == 6 && min == 0) { wcat(w, 64, L"Windows Vista (TM) "); if (e[0] == 'P') e = L"Business"; }
            else if (maj == 6 && min == 1) wcat(w, 64, L"Windows 7 ");
            else if (maj == 6 && min == 2) { wcat(w, 64, L"Windows 8 "); if (e[0] != 'E') e = L"Pro"; }
            else { wcat(w, 64, L"Windows 8.1 "); if (e[0] != 'E') e = L"Pro"; }
            wcat(w, 64, e);
        }
        break;
    }
    case V_RELEASEID: case V_DISPLAYVER:
        if (!ten || !r) return FALSE;
        wcat(w, 64, which == V_RELEASEID ? r->rel : r->disp);
        break;
    case V_UBR:
        if (!ten) return FALSE;
        *type = REG_DWORD; *(ULONG *)data = r ? r->ubr : 0; *size = 4;
        return TRUE;
    case V_INSTTYPE:                         /* Windows 7 and later have it ("Client"); Vista not */
        if (!ten && maj == 6 && min == 0) return FALSE;
        if (!real_sz(key, L"InstallationType", w, 64) || !w[0]) { w[0] = 0; wcat(w, 64, L"Client"); }
        break;
    case V_BUILDLAB: case V_BUILDLABEX:
        if (r && r->lab && ten) wcat(w, 64, r->lab);
        else { wnum(w, 64, bld); wcat(w, 64, L".winmain.000000-0000"); }
        if (which == V_BUILDLABEX) {                    /* "19041.1.amd64fre.vb_release.191206-1406" */
            WCHAR t[96] = L"";
            SIZE_T k = 0;
            wnum(t, 96, bld);
            wcat(t, 96, sizeof(void *) == 8 ? L".1.amd64fre" : L".1.x86fre");
            while (w[k] && w[k] != '.') k++;
            wcat(t, 96, w + k);
            w[0] = 0;
            wcat(w, 64, t);
        }
        break;
    }
    *size = (ULONG)((wlen(w) + 1) * sizeof(WCHAR));
    return TRUE;
}
#if VX_OS >= 601
/* ---- TLS 1.2 in WinINet ------------------------------------------------------
 * Windows 7 and 8 have TLS 1.1 and 1.2, but Windows' network functions use
 * them by default only from 8.1 on (Microsoft Learn, WinHTTP option flags,
 * WINHTTP_OPTION_SECURE_PROTOCOLS; winhtvx does the same for WinHTTP). Most
 * servers accept nothing older, so a program made for Windows 10 that uses
 * WinINet cannot reach them (Spotify's setup: error 57). WinINet reads what
 * to use from "SecureProtocols" in Internet Settings: the programs VistaExt
 * runs find 1.1 and 1.2 switched on there. Nothing is written; every other
 * program, and Internet Explorer, keeps the PC's own setting, and a policy
 * (Software\Policies\...) stays as the administrator set it. */
#define TLS_11_12 0xA00u
static BOOL is_inet_key(HANDLE key)
{
    static const WCHAR suf[] = L"\\Microsoft\\Windows\\CurrentVersion\\Internet Settings", pol[] = L"\\Policies";
    union { KEY_NAME_INFORMATION k; BYTE b[sizeof(KEY_NAME_INFORMATION) + 600]; } u;
    ULONG got = 0, n, i, ns = sizeof(suf) / sizeof(WCHAR) - 1, np = sizeof(pol) / sizeof(WCHAR) - 1;
    if (NtQueryKey(key, KeyNameInformation, &u, sizeof(u) - 2, &got) < 0) return FALSE;
    n = u.k.NameLength / sizeof(WCHAR);
    if (n < ns + np) return FALSE;
    for (i = 0; i < ns; i++) if (vx_low(u.k.Name[n - ns + i]) != vx_low(suf[i])) return FALSE;
    for (i = 0; i < np && vx_low(u.k.Name[n - ns - np + i]) == vx_low(pol[i]); i++) ;
    return i < np;
}

static BOOL tls_value(HANDLE key, PUNICODE_STRING name, ULONG *value)
{
    union { KEY_VALUE_PARTIAL_INFORMATION i; BYTE b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8]; } v;
    ULONG got;
    NTSTATUS st;
    if (!is_inet_key(key)) return FALSE;
    st = real_qvk(key, name, KeyValuePartialInformation, &v, sizeof(v), &got);
    if (st == VX_NOT_FOUND) { *value = 0x80 | TLS_11_12; return TRUE; }          /* not set: TLS 1.0 to 1.2 */
    if (st < 0 || v.i.Type != REG_DWORD || v.i.DataLength != 4) return FALSE;
    *value = *(ULONG *)v.i.Data | TLS_11_12;
    return TRUE;
}
#endif

/* which version value (-1: none, or no version told). Only names of the
 * lengths the 15 have go further (3 UBR, 8 BuildLab, 9 EditionID/ReleaseId,
 * 10, 11, 12, 14, 16 InstallationType, 18, 25) */
static int version_value(const UNICODE_STRING *name, ULONG *maj, ULONG *min, ULONG *bld)
{
    static const ULONG lengths = (1u << 3) | (1u << 8) | (1u << 9) | (1u << 10) | (1u << 11) | (1u << 12) | (1u << 14) |
                                 (1u << 16) | (1u << 18) | (1u << 25);
    int i;
    if (name && name->Buffer && name->Length && name->Length < 64 && ((lengths >> (name->Length / sizeof(WCHAR))) & 1) &&
        version_told(maj, min, bld))
        for (i = 0; i < V_COUNT; i++) if (ueq(name, g_vnames[i])) return i;
    return -1;
}

static NTSTATUS answer(PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS cls, PVOID buf, ULONG len, PULONG res, ULONG type,
                       const BYTE *data, ULONG size);

static NTSTATUS NTAPI hook_qvk(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS cls, PVOID buf, ULONG len, PULONG res)
{
    ULONG maj = 0, min = 0, bld = 0, type, size = 0;
    BYTE data[160];
    int which = version_value(name, &maj, &min, &bld);
    if (g_trace) {
        static LONG calls;
        if (name && name->Buffer && InterlockedIncrement(&calls) <= 40) trace_w("NtQueryValueKey", name->Buffer, name->Length / 2);
    }
#if VX_OS >= 601
    if (which < 0 && name && name->Buffer && name->Length == 30 && cls != KeyValueBasicInformation && ueq(name, L"SecureProtocols") &&
        (cls == KeyValueFullInformation || cls == KeyValuePartialInformation || cls == KeyValuePartialInformationAlign64) &&
        tls_value(key, name, (ULONG *)data)) {
        type = REG_DWORD;
        size = 4;
        trace("registry: TLS 1.1 and 1.2 are on for this program", NULL, NULL);
        goto reply;
    }
#endif
    if (which < 0 || (cls != KeyValueBasicInformation && cls != KeyValueFullInformation &&
                      cls != KeyValuePartialInformation && cls != KeyValuePartialInformationAlign64) ||
        !is_cv_key(key))
        return real_qvk(key, name, cls, buf, len, res);
    if (which == V_CSDBUILD && maj == 6 && min <= 1) return real_qvk(key, name, cls, buf, len, res);
    if (!fake_value(key, which, maj, min, bld, &type, data, &size)) return VX_NOT_FOUND;
    trace("registry: version value answered from the PEB", NULL, NULL);
#if VX_OS >= 601
reply:
#endif
    return answer(name, cls, buf, len, res, type, data, size);
}

/* the value as KEY_VALUE_*_INFORMATION, in the caller's buffer */
static NTSTATUS answer(PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS cls, PVOID buf, ULONG len, PULONG res, ULONG type,
                       const BYTE *data, ULONG size)
{
    ULONG hdr, need, nl = name->Length;
    switch (cls) {
    case KeyValueBasicInformation:   hdr = FIELD_OFFSET(KEY_VALUE_BASIC_INFORMATION, Name); need = hdr + nl; break;
    case KeyValueFullInformation:    hdr = FIELD_OFFSET(KEY_VALUE_FULL_INFORMATION, Name); need = ((hdr + nl + 7) & ~7u) + size; break;
    case KeyValuePartialInformation: hdr = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data); need = hdr + size; break;
    default:                         hdr = 8; need = hdr + size; break;      /* ...Align64: type, length, data */
    }
    if (res) *res = need;
    if (len < hdr) return VX_TOO_SMALL;
    {
        BYTE *o = buf;
        ULONG k;
        switch (cls) {
        case KeyValueBasicInformation: {
            KEY_VALUE_BASIC_INFORMATION *b = buf;
            b->TitleIndex = 0; b->Type = type; b->NameLength = nl;
            for (k = 0; k < nl && hdr + k < len; k++) o[hdr + k] = ((BYTE *)name->Buffer)[k];
            break;
        }
        case KeyValueFullInformation: {
            KEY_VALUE_FULL_INFORMATION *f = buf;
            ULONG off = (hdr + nl + 7) & ~7u;
            f->TitleIndex = 0; f->Type = type; f->NameLength = nl; f->DataOffset = off; f->DataLength = size;
            for (k = 0; k < nl && hdr + k < len; k++) o[hdr + k] = ((BYTE *)name->Buffer)[k];
            for (k = 0; k < size && off + k < len; k++) o[off + k] = data[k];
            break;
        }
        case KeyValuePartialInformation: {
            KEY_VALUE_PARTIAL_INFORMATION *p = buf;
            p->TitleIndex = 0; p->Type = type; p->DataLength = size;
            for (k = 0; k < size && hdr + k < len; k++) o[hdr + k] = data[k];
            break;
        }
        default:
            ((ULONG *)buf)[0] = type; ((ULONG *)buf)[1] = size;
            for (k = 0; k < size && hdr + k < len; k++) o[hdr + k] = data[k];
            break;
        }
    }
    return len < need ? STATUS_BUFFER_OVERFLOW : 0;
}

/* RegEnumValue (NtEnumerateValueKey): the same values give the same data
 * when a program lists the key instead of asking for a name. advapi32's
 * RegEnumValueW asks for KeyValueFullInformation (Wine's does,
 * dlls/kernelbase/registry.c; Windows' own not checked); that and
 * KeyValueBasicInformation carry the name, and only they are changed. Values the told Windows has and this one lacks
 * (CurrentMajorVersionNumber, UBR, DisplayVersion on Vista to 8.1) are not
 * added to the list; asked for by name they are there. A value the told
 * Windows lacks (CSDVersion, told Windows 10) keeps its real data. */
typedef NTSTATUS (NTAPI *evk_fn)(HANDLE, ULONG, KEY_VALUE_INFORMATION_CLASS, PVOID, ULONG, PULONG);
static void *g_real_evk;

static NTSTATUS NTAPI hook_evk(HANDLE key, ULONG index, KEY_VALUE_INFORMATION_CLASS cls, PVOID buf, ULONG len, PULONG res)
{
    NTSTATUS st = ((evk_fn)g_real_evk)(key, index, cls, buf, len, res);
    ULONG maj, min, bld, type, size = 0, nl, hdr, k;
    WCHAR nb[32];
    BYTE data[160];
    UNICODE_STRING name;
    int which;
    if ((st != 0 && st != STATUS_BUFFER_OVERFLOW) || !buf ||
        (cls != KeyValueFullInformation && cls != KeyValueBasicInformation))
        return st;
    hdr = cls == KeyValueFullInformation ? FIELD_OFFSET(KEY_VALUE_FULL_INFORMATION, Name) : FIELD_OFFSET(KEY_VALUE_BASIC_INFORMATION, Name);
    if (len < hdr) return st;
    nl = cls == KeyValueFullInformation ? ((KEY_VALUE_FULL_INFORMATION *)buf)->NameLength : ((KEY_VALUE_BASIC_INFORMATION *)buf)->NameLength;
    if (!nl || nl > sizeof(nb) || len - hdr < nl) return st;
    for (k = 0; k < nl; k++) ((BYTE *)nb)[k] = ((BYTE *)buf)[hdr + k];
    ustr(&name, nb, nl / sizeof(WCHAR));
    if ((which = version_value(&name, &maj, &min, &bld)) < 0 || !is_cv_key(key)) return st;
    if (which == V_CSDBUILD && maj == 6 && min <= 1) return st;
    if (!fake_value(key, which, maj, min, bld, &type, data, &size)) return st;
    trace("registry: listed version value answered from the PEB", NULL, NULL);
    return answer(&name, cls, buf, len, res, type, data, size);
}

void version_hook(void)
{
    stub_hook("NtQueryValueKey", (void *)hook_qvk, &g_real_qvk);
    stub_hook("NtEnumerateValueKey", (void *)hook_evk, &g_real_evk);
}
