/* kernelvx - languages as Windows 7 describes them, for Vista.
 *
 * Vista's GetLocaleInfoEx knows neither the questions Windows 7 added (is it
 * a plain language? its layout, its percent signs, its month and day...) nor
 * the plain languages themselves ("en", "zh-Hans"): only "en-US". .NET 5 to 11
 * asks both of the user's language at its start and ended without an answer
 * (ShareX on Vista, 2026-12-25). Windows is asked first, always; only what it
 * refuses is answered here, from its own texts for the language or from
 * locale7.h. A plain language stands for its usual locale ("de": "de-DE"), as
 * on Windows 7. Not answered: the OpenType tag (0x7a), the genitive names. */
#include "kernelvx_int.h"

#if VX_OS < 601
#include "locale7.h"

#define COUNT(a) (sizeof(a) / sizeof(*(a)))
#define NEUTRAL_NAMES 0x08000000u      /* LOCALE_ALLOW_NEUTRAL_NAMES */
#define NUMBER        0x20000000u      /* LOCALE_RETURN_NUMBER, CAL_RETURN_NUMBER */

static const plain_language *plain(const WCHAR *name)
{
    UINT i;
    if (name && name[0]) for (i = 0; i < COUNT(g_plain); i++) if (!vx_wcsicmp(name, g_plain[i].name)) return &g_plain[i];
    return NULL;
}

/* the locale a plain language stands for, after Windows refused the name; the error stays */
static const WCHAR *usual_locale(const WCHAR *name)
{
    DWORD e = GetLastError();
    const plain_language *p = plain(name);
    SetLastError(e);
    return p ? p->specific : NULL;
}

const WCHAR *usual_of_plain(const WCHAR *name) { const plain_language *p = plain(name); return p ? p->specific : NULL; }

static int give(const WCHAR *s, WCHAR *out, int cch)
{
    int n = (int)vx_wcslen(s) + 1;
    if (!cch) return n;
    if (cch < n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    vx_memcpy(out, s, n * sizeof(WCHAR));
    return n;
}

static int give_number(DWORD v, DWORD type, WCHAR *out, int cch)
{
    WCHAR t[12];
    if (type & NUMBER) {
        if (cch && cch < 2) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
        if (cch) vx_memcpy(out, &v, sizeof(v));
        return 2;
    }
    wsprintfW(t, L"%u", v);
    return give(t, out, cch);
}

/* "English (United States)", "Chinese (Simplified, PRC)" */
static void full_name(const WCHAR *loc, DWORD language, DWORD country, WCHAR *out /* 200 */)
{
    WCHAR land[90];
    SIZE_T n;
    if (!GetLocaleInfoEx(loc, language, out, 100)) out[0] = 0;
    if (!GetLocaleInfoEx(loc, country, land, 90) || !land[0]) return;
    n = vx_wcslen(out);
    if (n && out[n - 1] == ')') { out[n - 1] = 0; vx_wcscatn(out, L", ", 200); }
    else vx_wcscatn(out, L" (", 200);
    vx_wcscatn(out, land, 200);
    vx_wcscatn(out, L")", 200);
}

/* "h:mm:ss tt" without its seconds: "h:mm tt" (not inside quotes) */
static void without_seconds(WCHAR *t)
{
    WCHAR *in = t, *out = t;
    BOOL quoted = FALSE;
    for (; *in; in++) {
        if (*in == '\'') quoted = !quoted;
        if (!quoted && *in == 's') {
            while (out > t && (out[-1] == ':' || out[-1] == '.')) out--;
            continue;
        }
        *out++ = *in;
    }
    *out = 0;
}

VX_EXPORT int WINAPI vx_GetLocaleInfoEx(LPCWSTR name, DWORD type, LPWSTR out, int cch)
{
    int r = GetLocaleInfoEx(name, type, out, cch);
    DWORD e, t = type & 0xFFFFu, i;
    const plain_language *p = NULL;
    const locale_seven *s = NULL;
    WCHAR loc[LOCALE_NAME_MAX_LENGTH], text[200];
    if (r || (e = GetLastError()) == ERROR_INSUFFICIENT_BUFFER) return r;
    if (cch < 0 || (cch && !out)) return 0;
    /* the locale: a name Windows knows (NULL: the user's), or a plain language */
    if (!GetLocaleInfoEx(name, LOCALE_SNAME, loc, LOCALE_NAME_MAX_LENGTH)) {
        if (!(p = plain(name))) return 0;                         /* (its error: ERROR_INVALID_PARAMETER) */
        vx_wcscpyn(loc, p->specific, LOCALE_NAME_MAX_LENGTH);
    }
    for (i = 0; loc[i]; i++) if (loc[i] == '_') loc[i] = 0;       /* "de-DE_phoneb": of another order only */
    switch (t) {                                                   /* the numbers */
    case 0x71: SetLastError(0); return give_number(p != NULL, type, out, cch);                       /* LOCALE_INEUTRAL */
    case 0x70: case 0x74: case 0x75:                               /* LOCALE_IREADINGLAYOUT, _INEGATIVEPERCENT, _IPOSITIVEPERCENT */
        for (i = 0; i < COUNT(g_seven) && !s; i++) if (!vx_wcsicmp(loc, g_seven[i].name)) s = &g_seven[i];
        SetLastError(0);
        return give_number(!s ? 0 : t == 0x70 ? s->layout : t == 0x74 ? s->negative : s->positive, type, out, cch);
    case LOCALE_ILANGUAGE:
        if (!p) break;
        SetLastError(0);
        if (type & NUMBER) return give_number(p->lcid, type, out, cch);
        wsprintfW(text, L"%04x", p->lcid);
        return give(text, out, cch);
    }
    text[0] = 0;
    switch (t) {                                                   /* the texts */
    case 0x72: if (p) GetLocaleInfoEx(loc, 0x1001, text, 200); else full_name(loc, 0x1001, 0x1002, text); break;   /* LOCALE_SENGLISHDISPLAYNAME */
    case 0x73: if (p) GetLocaleInfoEx(loc, 4, text, 200); else full_name(loc, 4, 8, text); break;                  /* LOCALE_SNATIVEDISPLAYNAME */
    case 0x76: vx_wcscpyn(text, L"%", 200); break;                 /* LOCALE_SPERCENT */
    case 0x77: vx_wcscpyn(text, L"\x2030", 200); break;            /* LOCALE_SPERMILLE */
    case 0x78:                                                     /* LOCALE_SMONTHDAY */
        for (i = 0; i < COUNT(g_seven) && !s; i++) if (!vx_wcsicmp(loc, g_seven[i].name)) s = &g_seven[i];
        vx_wcscpyn(text, g_monthday[s ? s->monthday : !loc[0] /* the invariant one: "MMMM dd" */], 200);
        break;
    case 0x79:                                                     /* LOCALE_SSHORTTIME */
        if (!GetLocaleInfoEx(loc, LOCALE_STIMEFORMAT | (type & LOCALE_NOUSEROVERRIDE), text, 200)) return 0;
        without_seconds(text);
        break;
    case 0x7b: vx_wcscpyn(text, loc, 200); break;                  /* LOCALE_SSORTLOCALE */
    default:
        if (!p) { SetLastError(e); return 0; }
        switch (t) {
        case LOCALE_SNAME: vx_wcscpyn(text, p->name, 200); break;
        case LOCALE_SPARENT: vx_wcscpyn(text, p->parent, 200); break;
        case LOCALE_SLANGUAGE: return GetLocaleInfoEx(loc, (type & ~0xFFFFu) | 0x6f, out, cch);       /* the language without a country */
        default: return GetLocaleInfoEx(loc, type, out, cch);
        }
    }
    if (type & NUMBER) { SetLastError(ERROR_INVALID_FLAGS); return 0; }
    SetLastError(0);
    return give(text, out, cch);
}

/* CAL_SMONTHDAY; and a plain language's calendar */
VX_EXPORT int WINAPI vx_GetCalendarInfoEx(LPCWSTR name, CALID cal, LPCWSTR reserved, CALTYPE type, LPWSTR out, int cch, LPDWORD value)
{
    int r = GetCalendarInfoEx(name, cal, reserved, type, out, cch, value);
    const WCHAR *loc;
    DWORD e;
    if (r || (e = GetLastError()) == ERROR_INSUFFICIENT_BUFFER) return r;
    if ((type & 0xFFFFu) == 0x38 && !(type & NUMBER) && !value) {
        if (!(loc = usual_locale(name))) loc = name;
        if (GetCalendarInfoEx(loc, cal, reserved, CAL_SCALNAME, NULL, 0, NULL)) return vx_GetLocaleInfoEx(loc, 0x78, out, cch);
        SetLastError(e);
        return 0;
    }
    return (loc = usual_locale(name)) ? GetCalendarInfoEx(loc, cal, reserved, type, out, cch, value) : 0;
}

VX_EXPORT BOOL WINAPI vx_IsValidLocaleName(LPCWSTR name) { return IsValidLocaleName(name) || plain(name); }

/* Vista refuses the flag for plain languages, too */
VX_EXPORT LCID WINAPI vx_LocaleNameToLCID(LPCWSTR name, DWORD flags)
{
    LCID r = LocaleNameToLCID(name, flags);
    const plain_language *p;
    if (!r && (flags & NEUTRAL_NAMES)) r = LocaleNameToLCID(name, flags & ~NEUTRAL_NAMES);
    if (r || !(p = plain(name))) return r;
    return flags & NEUTRAL_NAMES ? p->lcid : LocaleNameToLCID(p->specific, 0);
}

VX_EXPORT int WINAPI vx_LCIDToLocaleName(LCID lcid, LPWSTR name, int cch, DWORD flags)
{
    UINT i;
    int r;
    if (!(flags & NEUTRAL_NAMES) || cch < 0 || (cch && !name)) return LCIDToLocaleName(lcid, name, cch, flags);
    for (i = 0; i < COUNT(g_plain); i++) if (g_plain[i].lcid == lcid) return give(g_plain[i].name, name, cch);
    r = LCIDToLocaleName(lcid, name, cch, flags);
    return r ? r : LCIDToLocaleName(lcid, name, cch, flags & ~NEUTRAL_NAMES);
}

/* LOCALE_NEUTRALDATA (0x10) and LOCALE_SPECIFICDATA (0x20): Vista refuses them, its own list is of locales only */
typedef struct { LOCALE_ENUMPROCEX fn; LPARAM lp; BOOL stopped; } each_locale;
static BOOL CALLBACK specific_one(LPWSTR name, DWORD flags, LPARAM lp)
{
    each_locale *e = (each_locale *)lp;
    const WCHAR *c;
    for (c = name; *c; c++) if (*c == '_') return TRUE;            /* another order of one of them */
    if (!e->fn(name, flags | 0x20, e->lp)) e->stopped = TRUE;
    return !e->stopped;
}

VX_EXPORT BOOL WINAPI vx_EnumSystemLocalesEx(LOCALE_ENUMPROCEX fn, DWORD flags, LPARAM lp, LPVOID reserved)
{
    each_locale e = { fn, lp, FALSE };
    WCHAR name[LOCALE_NAME_MAX_LENGTH];
    UINT i;
    if (!fn || reserved || !(flags & 0x30) || (flags & ~0x3Fu)) return EnumSystemLocalesEx(fn, flags, lp, reserved);
    if ((flags & 0x20) && !EnumSystemLocalesEx(specific_one, LOCALE_ALL, (LPARAM)&e, NULL) && !e.stopped) return FALSE;
    for (i = 0; (flags & 0x10) && i < COUNT(g_plain) && !e.stopped; i++) {
        vx_wcscpyn(name, g_plain[i].name, LOCALE_NAME_MAX_LENGTH);
        if (!fn(name, 0x11 /* LOCALE_NEUTRALDATA, LOCALE_WINDOWS */, lp)) break;
    }
    return TRUE;
}

/* The others take a plain language's name on Windows 7: once more with its
 * usual locale when Vista refuses it (none has called back by then). */
#define AGAIN(r, call) do { const WCHAR *loc_; if (!(r) && GetLastError() == ERROR_INVALID_PARAMETER && (loc_ = usual_locale(name))) { name = loc_; r = call; } } while (0)

VX_EXPORT int WINAPI vx_CompareStringEx(LPCWSTR name, DWORD flags, LPCWCH a, int al, LPCWCH b, int bl, LPNLSVERSIONINFO v, LPVOID res, LPARAM p)
{
    /* SORT_DIGITSASNUMBERS ("a2" before "a10") is Windows 7's. Vista refuses
     * it, and a program that does not expect a failure sorts at random;
     * without the flag the order is the plain alphabetical one. */
    int r = CompareStringEx(name, flags &= ~(DWORD)SORT_DIGITSASNUMBERS, a, al, b, bl, v, res, p);
    AGAIN(r, CompareStringEx(name, flags, a, al, b, bl, v, res, p));
    return r;
}
VX_EXPORT int WINAPI vx_LCMapStringEx(LPCWSTR name, DWORD flags, LPCWSTR a, int al, LPWSTR b, int bl, LPNLSVERSIONINFO v, LPVOID res, LPARAM p)
{
    int r = LCMapStringEx(name, flags, a, al, b, bl, v, res, p);
    AGAIN(r, LCMapStringEx(name, flags, a, al, b, bl, v, res, p));
    return r;
}
VX_EXPORT int WINAPI vx_FindNLSStringEx(LPCWSTR name, DWORD flags, LPCWSTR a, int al, LPCWSTR b, int bl, LPINT found, LPNLSVERSIONINFO v, LPVOID res, LPARAM p)
{
    int r = FindNLSStringEx(name, flags, a, al, b, bl, found, v, res, p);      /* (-1: not found, or an error) */
    const WCHAR *loc;
    if (r == -1 && GetLastError() == ERROR_INVALID_PARAMETER && (loc = usual_locale(name))) r = FindNLSStringEx(loc, flags, a, al, b, bl, found, v, res, p);
    return r;
}
VX_EXPORT int WINAPI vx_GetDateFormatEx(LPCWSTR name, DWORD flags, const SYSTEMTIME *t, LPCWSTR f, LPWSTR out, int cch, LPCWSTR cal)
{
    int r = GetDateFormatEx(name, flags, t, f, out, cch, cal);
    AGAIN(r, GetDateFormatEx(name, flags, t, f, out, cch, cal));
    return r;
}
VX_EXPORT int WINAPI vx_GetTimeFormatEx(LPCWSTR name, DWORD flags, const SYSTEMTIME *t, LPCWSTR f, LPWSTR out, int cch)
{
    int r = GetTimeFormatEx(name, flags, t, f, out, cch);
    AGAIN(r, GetTimeFormatEx(name, flags, t, f, out, cch));
    return r;
}
VX_EXPORT int WINAPI vx_GetNumberFormatEx(LPCWSTR name, DWORD flags, LPCWSTR value, const NUMBERFMTW *f, LPWSTR out, int cch)
{
    int r = GetNumberFormatEx(name, flags, value, f, out, cch);
    AGAIN(r, GetNumberFormatEx(name, flags, value, f, out, cch));
    return r;
}
VX_EXPORT BOOL WINAPI vx_EnumCalendarInfoExEx(CALINFO_ENUMPROCEXEX fn, LPCWSTR name, CALID cal, LPCWSTR res, CALTYPE type, LPARAM lp)
{
    BOOL r = EnumCalendarInfoExEx(fn, name, cal, res, type, lp);
    AGAIN(r, EnumCalendarInfoExEx(fn, name, cal, res, type, lp));
    return r;
}
VX_EXPORT BOOL WINAPI vx_EnumTimeFormatsEx(TIMEFMT_ENUMPROCEX fn, LPCWSTR name, DWORD flags, LPARAM lp)
{
    BOOL r = EnumTimeFormatsEx(fn, name, flags, lp);
    AGAIN(r, EnumTimeFormatsEx(fn, name, flags, lp));
    return r;
}
#endif
