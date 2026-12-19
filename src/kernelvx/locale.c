/* kernelvx - languages and time zones. */
#include "kernelvx_int.h"

#if VX_OS < 601
/* CompareStringEx: SORT_DIGITSASNUMBERS ("a2" before "a10") is Windows 7's.
 * Vista refuses it, and a program that does not expect a failure sorts at
 * random; without the flag the order is the plain alphabetical one. */
VX_EXPORT int WINAPI vx_CompareStringEx(LPCWSTR loc, DWORD flags, LPCWCH a, int al, LPCWCH b, int bl,
                                        LPNLSVERSIONINFO v, LPVOID r, LPARAM p)
{
    return CompareStringEx(loc, flags & ~(DWORD)SORT_DIGITSASNUMBERS, a, al, b, bl, v, r, p);
}
#endif

/* ---- locale ---------------------------------------------------------------- */
#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
/* ResolveLocaleName (Windows 7): the specific locale that best matches a
 * name. Vista's LocaleNameToLCID knows specific names ("de-AT") but not
 * every language-only one ("de"), nor names with unknown parts ("en-XX").
 * So: drop parts from the end until a name is known; if only the language
 * is left and Vista doesn't know it alone, find the language among the
 * installed locales. Then ConvertDefaultLocale (Vista) turns a language into
 * its default locale ("de" -> "de-DE", "en" -> "en-US"), as Windows 7 does. */
typedef struct { const WCHAR *lang; SIZE_T n; LCID lcid; } lang_find;

static BOOL CALLBACK find_lang(LPWSTR name, DWORD flags, LPARAM lp)
{
    lang_find *f = (lang_find *)lp;
    if (!vx_wcsnicmp(name, f->lang, f->n) && (name[f->n] == '-' || !name[f->n])) {
        f->lcid = LocaleNameToLCID(name, 0);
        if (f->lcid) return FALSE;                    /* found: stop */
    }
    return TRUE;
}

VX_EXPORT int WINAPI vx_ResolveLocaleName(LPCWSTR name, LPWSTR out, int cch)
{
    VX_TRACE("ResolveLocaleName");
    WCHAR tmp[LOCALE_NAME_MAX_LENGTH];
    LCID lcid = 0;
    SIZE_T n;
    if (cch < 0 || (cch && !out)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    if (!name) {                                       /* the user's default locale */
        if (!GetUserDefaultLocaleName(tmp, LOCALE_NAME_MAX_LENGTH)) return 0;
        name = tmp;
    }
    if (!name[0]) {                                    /* the invariant locale: "" */
        if (!cch) return 1;
        out[0] = 0;
        return 1;
    }
    n = vx_wcslen(name);
    if (n >= LOCALE_NAME_MAX_LENGTH) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    if (name != tmp) vx_wcscpyn(tmp, name, LOCALE_NAME_MAX_LENGTH);
    for (;;) {
        if ((lcid = LocaleNameToLCID(tmp, 0))) break;
        while (n && tmp[n - 1] != '-' && tmp[n - 1] != '_') n--;   /* drop the last "-part" or "_part" */
        if (!n) break;
        tmp[--n] = 0;
    }
    if (!lcid) {
        lang_find f;
        SIZE_T k = 0;
        while (name[k] && name[k] != '-') k++;
        f.lang = name; f.n = k; f.lcid = 0;
        if (k) EnumSystemLocalesEx(find_lang, 1 /* LOCALE_WINDOWS */, (LPARAM)&f, NULL);
        /* only the language is known to match: its default locale, not
         * whichever of its locales was listed first ("en-029") */
        if (f.lcid) lcid = MAKELCID(MAKELANGID(PRIMARYLANGID(LANGIDFROMLCID(f.lcid)), SUBLANG_NEUTRAL), SORT_DEFAULT);
    }
    if (!lcid) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    /* a language alone ("de", sublanguage neutral) -> its default locale */
    if (SUBLANGID(LANGIDFROMLCID(lcid)) == SUBLANG_NEUTRAL)
        lcid = ConvertDefaultLocale(MAKELCID(MAKELANGID(PRIMARYLANGID(LANGIDFROMLCID(lcid)), SUBLANG_NEUTRAL), SORT_DEFAULT));
    return LCIDToLocaleName(lcid, out, cch, 0);
}
#endif

#if VX_OS < 601
/* Vista rejects LOCALE_ALLOW_NEUTRAL_NAMES (0x08000000, added in Win7),
 * breaking .NET, Python, Qt 6, and UCRT on Vista. Strip it on retry. */
VX_EXPORT LCID WINAPI vx_LocaleNameToLCID(LPCWSTR name, DWORD flags)
{
    LCID r = LocaleNameToLCID(name, flags);
    if (!r && (flags & 0x08000000u)) r = LocaleNameToLCID(name, flags & ~0x08000000u);
    return r;
}

VX_EXPORT int WINAPI vx_LCIDToLocaleName(LCID lcid, LPWSTR name, int cch, DWORD flags)
{
    int r = LCIDToLocaleName(lcid, name, cch, flags);
    if (!r && (flags & 0x08000000u)) r = LCIDToLocaleName(lcid, name, cch, flags & ~0x08000000u);
    return r;
}
#endif

VX_EXPORT int WINAPI vx_GetUserDefaultGeoName(LPWSTR buf, int cch)
{
    int n;
    VX_TRACE("GetUserDefaultGeoName");
    if (cch < 0 || (cch > 0 && !buf)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    n = GetGeoInfoW(GetUserGeoID(GEOCLASS_NATION), GEO_ISO2, buf, cch, 0);
    if (!n) {
        if (buf && cch >= 4) { vx_wcscpyn(buf, L"001", cch); return 4; }
        if (!cch) return 4;
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
    }
    return n;
}

typedef struct {
    const WCHAR *want;
    GEOID found;
} geo_find_ctx;

static SRWLOCK g_geo_lock = SRWLOCK_INIT;
static geo_find_ctx *g_geo_cur;

static BOOL CALLBACK geo_find_cb(GEOID id)
{
    WCHAR buf[16];
    if (!g_geo_cur || !g_geo_cur->want) return FALSE;
    if (GetGeoInfoW(id, GEO_ISO2, buf, 16, 0) > 0 && !vx_wcsicmp(buf, g_geo_cur->want)) {
        g_geo_cur->found = id;
        return FALSE;
    }
    if (GetGeoInfoW(id, GEO_ISO3, buf, 16, 0) > 0 && !vx_wcsicmp(buf, g_geo_cur->want)) {
        g_geo_cur->found = id;
        return FALSE;
    }
    if (GetGeoInfoW(id, GEO_ISO_UN_NUMBER, buf, 16, 0) > 0 && !vx_wcsicmp(buf, g_geo_cur->want)) {
        g_geo_cur->found = id;
        return FALSE;
    }
    return TRUE;
}

static GEOID resolve_geo_name(LPCWSTR location)
{
    static struct { WCHAR name[16]; GEOID id; } cache[16];
    static unsigned next;
    geo_find_ctx ctx;
    unsigned i;
    if (!location || !location[0]) return GEOID_NOT_AVAILABLE;
    AcquireSRWLockShared(&g_geo_lock);
    for (i = 0; i < 16; i++) {
        if (cache[i].id && !vx_wcsicmp(cache[i].name, location)) {
            GEOID hit = cache[i].id;
            ReleaseSRWLockShared(&g_geo_lock);
            return hit;
        }
    }
    ReleaseSRWLockShared(&g_geo_lock);
    AcquireSRWLockExclusive(&g_geo_lock);
    for (i = 0; i < 16; i++) {
        if (cache[i].id && !vx_wcsicmp(cache[i].name, location)) {
            GEOID hit = cache[i].id;
            ReleaseSRWLockExclusive(&g_geo_lock);
            return hit;
        }
    }
    ctx.want = location;
    ctx.found = GEOID_NOT_AVAILABLE;
    g_geo_cur = &ctx;
    EnumSystemGeoID(GEOCLASS_NATION, 0, geo_find_cb);
    if (ctx.found == GEOID_NOT_AVAILABLE)
        EnumSystemGeoID(GEOCLASS_REGION, 0, geo_find_cb);
    g_geo_cur = NULL;
    if (ctx.found != GEOID_NOT_AVAILABLE && vx_wcslen(location) < 16) {
        unsigned slot = next++ & 15;
        vx_wcscpyn(cache[slot].name, location, 16);
        cache[slot].id = ctx.found;
    }
    ReleaseSRWLockExclusive(&g_geo_lock);
    return ctx.found;
}

VX_EXPORT int WINAPI vx_GetGeoInfoEx(PWSTR location, GEOTYPE type, PWSTR data, int cch)
{
    GEOID id;
    VX_TRACE("GetGeoInfoEx");
    if (!location || !location[0] || cch < 0 || (cch > 0 && !data)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    id = resolve_geo_name(location);
    if (id == GEOID_NOT_AVAILABLE) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    return GetGeoInfoW(id, type, data, cch, 0);
}

/* FindStringOrdinal (Windows 7) */
#define VX_FIND_STARTSWITH 0x00100000
#define VX_FIND_ENDSWITH   0x00200000
#define VX_FIND_FROMSTART  0x00400000
#define VX_FIND_FROMEND    0x00800000

#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
VX_EXPORT int WINAPI vx_FindStringOrdinal(DWORD flags, LPCWSTR src, int cs, LPCWSTR val, int cv, BOOL ic)
{
    VX_TRACE("FindStringOrdinal");
    int i;
    if (!src || !val || cs < -1 || cv < -1) { SetLastError(ERROR_INVALID_PARAMETER); return -1; }
    if (cs == -1) cs = (int)vx_wcslen(src);
    if (cv == -1) cv = (int)vx_wcslen(val);
    SetLastError(ERROR_SUCCESS);
    if (cv > cs) return -1;
    switch (flags) {
    case VX_FIND_STARTSWITH:
        return CompareStringOrdinal(src, cv, val, cv, ic) == CSTR_EQUAL ? 0 : -1;
    case VX_FIND_ENDSWITH:
        return CompareStringOrdinal(src + cs - cv, cv, val, cv, ic) == CSTR_EQUAL ? cs - cv : -1;
    case VX_FIND_FROMSTART:
        for (i = 0; i <= cs - cv; i++)
            if (CompareStringOrdinal(src + i, cv, val, cv, ic) == CSTR_EQUAL) return i;
        return -1;
    case VX_FIND_FROMEND:
        for (i = cs - cv; i >= 0; i--)
            if (CompareStringOrdinal(src + i, cv, val, cv, ic) == CSTR_EQUAL) return i;
        return -1;
    }
    SetLastError(ERROR_INVALID_FLAGS);
    return -1;
}
#endif

/* ---- time zones (Windows 8): enumerate the registry database ------------- */
typedef struct { LONG Bias, StandardBias, DaylightBias; SYSTEMTIME StandardDate, DaylightDate; } VX_REG_TZI;

static void read_sz(HKEY k, const WCHAR *v, WCHAR *out, DWORD cch)
{
    DWORD cb, type;
    if (!cch) return;
    cb = (cch - 1) * sizeof(WCHAR);
    out[0] = 0;
    if (!RegQueryValueExW(k, v, NULL, &type, (BYTE *)out, &cb) && type == REG_SZ) {
        DWORD wch = cb / sizeof(WCHAR);
        out[wch < cch ? wch : cch - 1] = 0;
    } else out[0] = 0;
}

#if VX_OS < 602
VX_EXPORT DWORD WINAPI vx_EnumDynamicTimeZoneInformation(DWORD index, PDYNAMIC_TIME_ZONE_INFORMATION tz)
{
    VX_TRACE("EnumDynamicTimeZoneInformation");
    HKEY root, k;
    WCHAR name[128];
    DWORD cch = 128, cb, type;
    VX_REG_TZI tzi;
    LONG r;
    if (!tz) return ERROR_INVALID_PARAMETER;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones",
                      0, KEY_READ, &root)) return ERROR_NO_MORE_ITEMS;
    r = RegEnumKeyExW(root, index, name, &cch, NULL, NULL, NULL, NULL);
    if (r) { RegCloseKey(root); return (DWORD)r; }
    r = RegOpenKeyExW(root, name, 0, KEY_READ, &k);
    RegCloseKey(root);
    if (r) return (DWORD)r;
    vx_memset(tz, 0, sizeof(*tz));
    vx_wcscpyn(tz->TimeZoneKeyName, name, 128);
    read_sz(k, L"Std", tz->StandardName, 32);
    read_sz(k, L"Dlt", tz->DaylightName, 32);
    cb = sizeof(tzi);
    if (!RegQueryValueExW(k, L"TZI", NULL, &type, (BYTE *)&tzi, &cb) && cb == sizeof(tzi)) {
        tz->Bias = tzi.Bias;
        tz->StandardBias = tzi.StandardBias;
        tz->DaylightBias = tzi.DaylightBias;
        tz->StandardDate = tzi.StandardDate;
        tz->DaylightDate = tzi.DaylightDate;
    }
    RegCloseKey(k);
    return ERROR_SUCCESS;
}

VX_EXPORT DWORD WINAPI vx_GetDynamicTimeZoneInformationEffectiveYears(const PDYNAMIC_TIME_ZONE_INFORMATION tz, LPDWORD first, LPDWORD last)
{
    WCHAR key[260];
    HKEY k;
    DWORD f = 0, l = 0, cb, type;
    LONG r;
    VX_TRACE("GetDynamicTimeZoneInformationEffectiveYears");
    if (!tz || !first || !last || !tz->TimeZoneKeyName[0]) return ERROR_INVALID_PARAMETER;
    *first = *last = 0;
    vx_wcscpyn(key, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones\\", 260);
    vx_wcscatn(key, tz->TimeZoneKeyName, 260);
    vx_wcscatn(key, L"\\Dynamic DST", 260);
    if ((r = RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &k))) return (DWORD)r;
    cb = sizeof(f);
    r = RegQueryValueExW(k, L"FirstEntry", NULL, &type, (BYTE *)&f, &cb);
    if (!r && type == REG_DWORD) {
        cb = sizeof(l);
        r = RegQueryValueExW(k, L"LastEntry", NULL, &type, (BYTE *)&l, &cb);
    }
    RegCloseKey(k);
    if (r || type != REG_DWORD) return ERROR_FILE_NOT_FOUND;
    *first = f;
    *last = l;
    return ERROR_SUCCESS;
}
#endif

/* ---- EnumSystemGeoNames / SetUserGeoName (Windows 10 1709+) ---------------- */
typedef struct {
    BOOL (CALLBACK *proc)(PWSTR, LPARAM);
    LPARAM data;
} geo_enum_ctx;

static SRWLOCK g_geo_enum_lock = SRWLOCK_INIT;
static geo_enum_ctx *g_geo_enum_cur;

static BOOL CALLBACK geo_enum_tramp(GEOID id)
{
    WCHAR iso[16];
    if (!g_geo_enum_cur || !g_geo_enum_cur->proc) return FALSE;
    if (GetGeoInfoW(id, GEO_ISO2, iso, 16, 0) > 0 && iso[0])
        return g_geo_enum_cur->proc(iso, g_geo_enum_cur->data);
    if (GetGeoInfoW(id, GEO_ISO_UN_NUMBER, iso, 16, 0) > 0 && iso[0])
        return g_geo_enum_cur->proc(iso, g_geo_enum_cur->data);
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_EnumSystemGeoNames(GEOCLASS cls, BOOL (CALLBACK *proc)(PWSTR, LPARAM), LPARAM data)
{
    geo_enum_ctx ctx;
    BOOL r;
    VX_TRACE("EnumSystemGeoNames");
    if (!proc) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    ctx.proc = proc;
    ctx.data = data;
    AcquireSRWLockExclusive(&g_geo_enum_lock);
    g_geo_enum_cur = &ctx;
    r = EnumSystemGeoID(cls, 0, geo_enum_tramp);
    g_geo_enum_cur = NULL;
    ReleaseSRWLockExclusive(&g_geo_enum_lock);
    return r;
}

VX_EXPORT BOOL WINAPI vx_SetUserGeoName(PWSTR name)
{
    GEOID id;
    VX_TRACE("SetUserGeoName");
    if (!name || !name[0]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    id = resolve_geo_name(name);
    if (id == GEOID_NOT_AVAILABLE) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return SetUserGeoID(id);
}

#if VX_OS < 601
/* ---- SetProcessPreferredUILanguages / GetProcessPreferredUILanguages (Win7+) ---- */
static SRWLOCK g_puil_lock = SRWLOCK_INIT;
static WCHAR *g_puil_buf;
static ULONG g_puil_cch;
static ULONG g_puil_num;

VX_EXPORT BOOL WINAPI vx_SetProcessPreferredUILanguages(DWORD flags, PCZZWSTR langs, PULONG num)
{
    VX_TRACE("SetProcessPreferredUILanguages");
    (void)flags;
    if (!langs || !langs[0]) {
        WCHAR *old;
        AcquireSRWLockExclusive(&g_puil_lock);
        old = g_puil_buf;
        g_puil_buf = NULL; g_puil_cch = 0; g_puil_num = 0;
        ReleaseSRWLockExclusive(&g_puil_lock);
        if (old) HeapFree(GetProcessHeap(), 0, old);
        if (num) *num = 0;
        return TRUE;
    }
    {
        const WCHAR *p = langs;
        ULONG cnt = 0, cch;
        WCHAR *copy, *old;
        while (*p) {
            cnt++;
            while (*p) p++;
            p++;
        }
        cch = (ULONG)(p - langs) + 1;
        copy = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, cch * sizeof(WCHAR));
        if (!copy) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
        vx_memcpy(copy, langs, cch * sizeof(WCHAR));
        AcquireSRWLockExclusive(&g_puil_lock);
        old = g_puil_buf;
        g_puil_buf = copy;
        g_puil_cch = cch;
        g_puil_num = cnt;
        ReleaseSRWLockExclusive(&g_puil_lock);
        if (old) HeapFree(GetProcessHeap(), 0, old);
        if (num) *num = cnt;
        return TRUE;
    }
}

VX_EXPORT BOOL WINAPI vx_GetProcessPreferredUILanguages(DWORD flags, PULONG num, PZZWSTR buf, PULONG cch)
{
    VX_TRACE("GetProcessPreferredUILanguages");
    if (!num || !cch) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    AcquireSRWLockShared(&g_puil_lock);
    if (g_puil_buf && g_puil_cch) {
        *num = g_puil_num;
        if (!buf || *cch < g_puil_cch) {
            *cch = g_puil_cch;
            ReleaseSRWLockShared(&g_puil_lock);
            if (!buf && *cch) return TRUE;
            SetLastError(ERROR_INSUFFICIENT_BUFFER);
            return FALSE;
        }
        vx_memcpy(buf, g_puil_buf, g_puil_cch * sizeof(WCHAR));
        *cch = g_puil_cch;
        ReleaseSRWLockShared(&g_puil_lock);
        return TRUE;
    }
    ReleaseSRWLockShared(&g_puil_lock);
    return GetUserPreferredUILanguages(flags, num, buf, cch);
}
#endif

/* ---- time zones with rules that change by year (Windows 7) ------------------
 * SystemTimeToTzSpecificLocalTimeEx and TzSpecificLocalTimeToSystemTimeEx are
 * the functions without Ex for a dynamic time zone: its rules for the year of
 * the time given. Vista has GetTimeZoneInformationForYear, which gives exactly
 * those (NULL: the current zone), and the conversion is then Vista's own. */
VX_EXPORT BOOL WINAPI vx_SystemTimeToTzSpecificLocalTimeEx(const DYNAMIC_TIME_ZONE_INFORMATION *dtz,
                                                          const SYSTEMTIME *utc, LPSYSTEMTIME local)
{
    TIME_ZONE_INFORMATION tz;
    VX_TRACE("SystemTimeToTzSpecificLocalTimeEx");
    if (!utc || !local) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!GetTimeZoneInformationForYear(utc->wYear, (DYNAMIC_TIME_ZONE_INFORMATION *)dtz, &tz)) return FALSE;
    return SystemTimeToTzSpecificLocalTime(&tz, utc, local);
}

VX_EXPORT BOOL WINAPI vx_TzSpecificLocalTimeToSystemTimeEx(const DYNAMIC_TIME_ZONE_INFORMATION *dtz,
                                                          const SYSTEMTIME *local, LPSYSTEMTIME utc)
{
    TIME_ZONE_INFORMATION tz;
    VX_TRACE("TzSpecificLocalTimeToSystemTimeEx");
    if (!utc || !local) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!GetTimeZoneInformationForYear(local->wYear, (DYNAMIC_TIME_ZONE_INFORMATION *)dtz, &tz)) return FALSE;
    return TzSpecificLocalTimeToSystemTime(&tz, local, utc);
}

/* Windows 10 2004: a local file time as a local system time and back. Both
 * sides are in the same zone, so nothing is shifted (the zone only matters to
 * Windows 10's leap seconds, which these Windows do not have). */
VX_EXPORT BOOL WINAPI vx_LocalFileTimeToLocalSystemTime(const TIME_ZONE_INFORMATION *tz, const FILETIME *ft, SYSTEMTIME *st)
{
    VX_TRACE("LocalFileTimeToLocalSystemTime");
    (void)tz;
    return FileTimeToSystemTime(ft, st);
}

VX_EXPORT BOOL WINAPI vx_LocalSystemTimeToLocalFileTime(const TIME_ZONE_INFORMATION *tz, const SYSTEMTIME *st, FILETIME *ft)
{
    VX_TRACE("LocalSystemTimeToLocalFileTime");
    (void)tz;
    return SystemTimeToFileTime(st, ft);
}

/* IsValidNLSVersion (Windows 7): is a sort version a program stored (with its
 * index, for example) still the one this Windows sorts by? Only the major
 * version counts (the low byte changes with fixes that keep the order), and a
 * custom sort's GUID must be the current one. FALSE with error 0: not valid. */
VX_EXPORT DWORD WINAPI vx_IsValidNLSVersion(NLS_FUNCTION fn, LPCWSTR locale, NLSVERSIONINFOEX *ver)
{
    NLSVERSIONINFOEX cur;
    static const GUID zero;
    DWORD ok;
    VX_TRACE("IsValidNLSVersion");
    if (fn != COMPARE_STRING || !ver ||
        (ver->dwNLSVersionInfoSize != sizeof(NLSVERSIONINFOEX) &&
         ver->dwNLSVersionInfoSize != FIELD_OFFSET(NLSVERSIONINFOEX, dwEffectiveId))) {   /* the old form */
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    vx_memset(&cur, 0, sizeof(cur));
    cur.dwNLSVersionInfoSize = sizeof(cur);
    if (!GetNLSVersionEx(fn, locale, &cur)) return FALSE;
    ok = (cur.dwNLSVersion & ~0xFFu) == (ver->dwNLSVersion & ~0xFFu);
    if (ok && ver->dwNLSVersionInfoSize == sizeof(NLSVERSIONINFOEX) && !IsEqualGUID(&ver->guidCustomVersion, &zero))
        ok = IsEqualGUID(&ver->guidCustomVersion, &cur.guidCustomVersion);
    if (!ok) SetLastError(ERROR_SUCCESS);
    return ok;
}
