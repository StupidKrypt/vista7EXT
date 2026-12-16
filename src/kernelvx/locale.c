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
        while (n && tmp[n - 1] != '-') n--;            /* drop the last "-part" */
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

VX_EXPORT int WINAPI vx_GetUserDefaultGeoName(LPWSTR buf, int cch)
{
    VX_TRACE("GetUserDefaultGeoName");
    int n = GetGeoInfoW(GetUserGeoID(GEOCLASS_NATION), GEO_ISO2, buf, cch, 0);
    if (!n) {
        if (buf && cch >= 4) { vx_wcscpyn(buf, L"001", cch); return 4; }
        if (!buf || !cch) return 4;
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
    }
    return n;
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
    if (!src || !val) { SetLastError(ERROR_INVALID_PARAMETER); return -1; }
    if (cs < 0) cs = (int)vx_wcslen(src);
    if (cv < 0) cv = (int)vx_wcslen(val);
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
    if (r) { RegCloseKey(root); return ERROR_NO_MORE_ITEMS; }
    r = RegOpenKeyExW(root, name, 0, KEY_READ, &k);
    RegCloseKey(root);
    if (r) return r;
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

#if VX_OS < 602
VX_EXPORT DWORD WINAPI vx_GetDynamicTimeZoneInformationEffectiveYears(const PDYNAMIC_TIME_ZONE_INFORMATION tz, LPDWORD first, LPDWORD last)
{
    VX_TRACE("GetDynamicTimeZoneInformationEffectiveYears");
    if (!tz || !first || !last) return ERROR_INVALID_PARAMETER;
    *first = *last = 0;
    return ERROR_FILE_NOT_FOUND;
}
#endif
