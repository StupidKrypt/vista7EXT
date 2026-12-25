/* Languages as Windows 7 describes them, which .NET 5 to 11 ask for at their start (section "locale"). Windows 7's own functions
 * pass the same checks (tests/vm/cases/backport.cmd), but for the lines marked: its data is newer than Vista's. */
#include "bp.h"

static int g_n, g_en, g_dede, g_alt;
static BOOL CALLBACK each(LPWSTR n, DWORD f, LPARAM lp)
{
    g_n++;
    if (!vx_wcscmp(n, L"en")) g_en++;
    if (!vx_wcscmp(n, L"de-DE")) g_dede++;
    for (; *n; n++) if (*n == '_') g_alt++;
    return g_n < (int)lp;
}

void t_locale(void)
{
    FN(L"kernel32.dll", GetLocaleInfoEx, int, (PCWSTR, DWORD, PWSTR, int));
    FN(L"kernel32.dll", GetCalendarInfoEx, int, (PCWSTR, DWORD, PCWSTR, DWORD, PWSTR, int, DWORD *));
    FN(L"kernel32.dll", IsValidLocaleName, BOOL, (PCWSTR));
    FN(L"kernel32.dll", LocaleNameToLCID, LCID, (PCWSTR, DWORD));
    FN(L"kernel32.dll", LCIDToLocaleName, int, (LCID, PWSTR, int, DWORD));
    FN(L"kernel32.dll", ResolveLocaleName, int, (PCWSTR, PWSTR, int));
    FN(L"kernel32.dll", EnumSystemLocalesEx, BOOL, (BOOL (CALLBACK *)(LPWSTR, DWORD, LPARAM), DWORD, LPARAM, void *));
    static const struct { const WCHAR *loc; DWORD type; const WCHAR *is; } s[] = {
        { L"en-US", 0x71, L"0" }, { L"EN-us", 0x5c, L"en-US" }, { L"en-US", 0x72, L"English (United States)" }, { L"de-DE", 0x73, L"Deutsch (Deutschland)" },
        { L"en-US", 0x74, L"0" }, { L"de-DE", 0x74, L"1" }, { L"de-DE", 0x75, L"1" }, { L"tr-TR", 0x75, L"2" }, { L"de-DE", 0x76, L"%" }, { L"en-US", 0x77, L"\x2030" },
        { L"en-US", 0x78, L"MMMM dd" }, { L"de-DE", 0x78, L"dd MMMM" }, { L"ja-JP", 0x78, L"M'\x6708'd'\x65E5'" }, { L"en-US", 0x79, L"h:mm tt" }, { L"de-DE", 0x79, L"HH:mm" },
        { L"ar-SA", 0x70, L"1" }, { L"he-IL", 0x70, L"1" }, { L"ja-JP", 0x70, L"2" }, { L"fr-FR", 0x70, L"0" }, { L"fr-FR", 0x7b, L"fr-FR" }, { L"", 0x71, L"0" }, { L"", 0x7b, L"" },
        { L"en", 0x5c, L"en" }, { L"EN", 0x5c, L"en" }, { L"en", 0x71, L"1" }, { L"en", 0x6d, L"" }, { L"en", 0x6e, L"en-US" }, { L"en", 0x7b, L"en-US" }, { L"en", 0x59, L"en" }, { L"en", 0x5a, L"US" },
        { L"en", 2, L"English" }, { L"en", 0x72, L"English" }, { L"de", 0x73, L"Deutsch" }, { L"de", 0x1001, L"German" }, { L"de", 0x1f, L"dd.MM.yyyy" }, { L"de", 0x79, L"HH:mm" },
        { L"zh-hans", 0x5c, L"zh-Hans" }, { L"zh-Hans", 0x6d, L"zh" }, { L"zh-Hans", 0x7b, L"zh-CN" }, { L"zh-Hant", 0x7b, L"zh-HK" }, { L"nb", 0x6d, L"no" }, { L"no", 0x7b, L"nb-NO" }, { L"sr-Latn", 0x6d, L"sr" },
    };
    static const struct { const WCHAR *name; LCID neutral, specific; } l[] = {
        { L"en", 9, 0x409 }, { L"de", 7, 0x407 }, { L"zh-Hans", 4, 0x804 }, { L"zh-Hant", 0x7c04, 0xc04 }, { L"zh", 0x7804, 0x804 }, { L"no", 0x14, 0x414 }, { L"nb", 0x7c14, 0x414 }, { L"nn", 0x7814, 0x814 },
        { L"bs", 0x781a, 0x141a }, { L"hr", 0x1a, 0x41a }, { L"az-Cyrl", 0x742c, 0x82c }, { L"dsb", 0x7c2e, 0x82e }, { L"en-US", 0x409, 0x409 }, { L"de-DE_phoneb", 0x10407, 0x10407 },
    };
    static const WCHAR *const bad[] = { L"xx", L"xx-YY", L"en-DE", L"-", L"x-y", L"e", L"en-" };
    WCHAR b[200];
    DWORD d, i;
    int n;
    if (bp_wine && !(bp_vx && bp_vista_only())) return;   /* (Wine's languages are its own) */
    if (bp_os() > 601 && !bp_wine) return;                /* (8 and 8.1: Windows' own, with newer data) */
    if (!pGetLocaleInfoEx || !pGetCalendarInfoEx || !pResolveLocaleName) return;
    for (i = 0; i < sizeof(s) / sizeof(*s); i++) {
        if (!bp_vx && bp_os() < 601) break;               /* Vista's own knows none of it */
        if (!bp_vx && bp_os() > 601) break;               /* (8 and 8.1 have newer data) */
        if (bp_wine && s[i].type == 0x1f) continue;       /* (newer data) */
        b[0] = 0; n = pGetLocaleInfoEx(s[i].loc, s[i].type | LOCALE_NOUSEROVERRIDE, b, 200);
        if (n != (int)vx_wcslen(s[i].is) + 1 || vx_wcscmp(b, s[i].is)) INFO(L"  %s %x: '%s' (%d), not '%s'\r\n", s[i].loc, s[i].type, b, n, s[i].is);
        OK(n == (int)vx_wcslen(s[i].is) + 1); OK(!vx_wcscmp(b, s[i].is));
        EQ(pGetLocaleInfoEx(s[i].loc, s[i].type, NULL, 0), n);
    }
    if (!bp_vx && bp_os() != 601) return;
    d = 9; EQ(pGetLocaleInfoEx(L"en-US", 0x71 | LOCALE_RETURN_NUMBER, (PWSTR)&d, 2), 2); EQ(d, 0);
    d = 9; EQ(pGetLocaleInfoEx(L"en", 0x71 | LOCALE_RETURN_NUMBER, (PWSTR)&d, 2), 2); EQ(d, 1);
    d = 9; EQ(pGetLocaleInfoEx(L"ar-SA", 0x70 | LOCALE_RETURN_NUMBER, (PWSTR)&d, 2), 2); EQ(d, 1);
    SetLastError(0); EQ(pGetLocaleInfoEx(L"en-US", 0x71 | LOCALE_RETURN_NUMBER, (PWSTR)&d, 1), 0); EQ(GetLastError(), ERROR_INSUFFICIENT_BUFFER);
    SetLastError(0); EQ(pGetLocaleInfoEx(L"en-US", 0x72, b, 5), 0); EQ(GetLastError(), ERROR_INSUFFICIENT_BUFFER);
    SetLastError(0); EQ(pGetLocaleInfoEx(L"en-US", 0x72 | LOCALE_RETURN_NUMBER, (PWSTR)&d, 2), 0); EQ(GetLastError(), ERROR_INVALID_FLAGS);
    for (i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        if (bp_wine && i < 3) continue;                  /* (Windows 10's rule: any well-formed name; and en-DE is there) */
        SetLastError(0); EQ(pGetLocaleInfoEx(bad[i], 0x71, b, 200), 0); EQ(GetLastError(), ERROR_INVALID_PARAMETER);
        EQ(pIsValidLocaleName(bad[i]), FALSE); EQ(pLocaleNameToLCID(bad[i], 0x08000000), 0);
    }
    for (i = 0; i < sizeof(l) / sizeof(*l); i++) {
        EQ(pIsValidLocaleName(l[i].name), TRUE);
        EQ(pLocaleNameToLCID(l[i].name, 0x08000000), l[i].neutral);
        EQ(pLocaleNameToLCID(l[i].name, 0), l[i].specific);
        n = pLCIDToLocaleName(l[i].neutral, b, 85, 0x08000000); EQ(n, vx_wcslen(l[i].name) + 1); OK(!vx_wcscmp(b, l[i].name));
    }
    EQ(pResolveLocaleName(L"zh-Hant", b, 85), 6); OK(!vx_wcscmp(b, L"zh-HK"));
    n = pResolveLocaleName(L"sr", b, 85); OK(n > 7 && !vx_wcsnicmp(b, L"sr-Latn-", 8));
    n = pResolveLocaleName(L"bs", b, 85); OK(n && !vx_wcscmp(b, L"bs-Latn-BA"));
    /* the calendar's month and day */
    EQ(pGetCalendarInfoEx(L"de-DE", 1, NULL, 0x38, b, 200, NULL), 8); OK(!vx_wcscmp(b, L"dd MMMM"));
    EQ(pGetCalendarInfoEx(L"en-US", 1, NULL, 0x38, NULL, 0, NULL), 8);
    EQ(pGetCalendarInfoEx(L"de", 1, NULL, 0x15, b, 200, NULL), 7); OK(!vx_wcscmp(b, L"Januar"));
    SetLastError(0); EQ(pGetCalendarInfoEx(L"en-US", 1, NULL, 0x38, b, 3, NULL), 0); EQ(GetLastError(), ERROR_INSUFFICIENT_BUFFER);
    OK(!pGetCalendarInfoEx(L"xx-YY", 1, NULL, 0x38, b, 200, NULL));
    /* the lists */
    EQ(pEnumSystemLocalesEx(each, 0x10, 10000, NULL), TRUE); INFO(L"  neutral: %d\r\n", g_n); OK(g_n > 100 && g_en == 1 && !g_dede);
    g_n = g_en = g_dede = g_alt = 0;
    EQ(pEnumSystemLocalesEx(each, 0x20, 10000, NULL), TRUE); INFO(L"  specific: %d\r\n", g_n); OK(g_n > 150 && !g_en && g_dede == 1 && !g_alt);
    g_n = g_en = g_dede = g_alt = 0;
    EQ(pEnumSystemLocalesEx(each, 0x30, 3, NULL), TRUE); EQ(g_n, 3);
}
