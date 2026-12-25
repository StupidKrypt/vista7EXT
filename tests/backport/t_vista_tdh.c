/* tdh: TdhFormatProperty (Windows 7). Each line is what Windows 7's and 8.1's own tdh.dll answers. */
#include "bp.h"
static const struct { USHORT in, out, len, cb; BYTE ps; const char *d; ULONG err; USHORT used; const WCHAR *text; } t[] = {
#define BAD 15005, 0, NULL
#define SHORT_ ERROR_BUFFER_OVERFLOW, 0, NULL
    /* text */
    { 1, 1, 0, 12, 8, "h\0i\0\0\0x\0y\0z\0", 0, 6, L"hi" }, { 1, 1, 3, 12, 8, "h\0i\0j\0k\0\0\0\0", 0, 6, L"hij" }, { 1, 1, 0, 4, 8, "h\0i\0\0\0", BAD }, { 1, 1, 9, 6, 8, "h\0i\0\0\0", SHORT_ },
    { 2, 1, 0, 6, 8, "hi\0xyz", 0, 3, L"hi" }, { 2, 0, 3, 6, 8, "hijklm", 0, 3, L"hij" }, { 2, 1, 0, 2, 8, "hi", BAD }, { 2, 1, 7, 6, 8, "hijklm", SHORT_ }, { 2, 1, 0, 3, 8, "hi", 0, 3, L"hi" }, { 1, 1, 0, 4, 8, "h\0\0", 0, 4, L"h" },
    { 300, 1, 0, 10, 8, "\4\0a\0b\0c\0", 0, 6, L"ab" }, { 300, 1, 0, 5, 8, "\4\0a\0b\0", SHORT_ }, { 300, 1, 0, 1, 8, "\0", SHORT_ }, { 300, 1, 0, 2, 8, "\0\0", 0, 2, L"" },
    { 301, 1, 0, 6, 8, "\3\0abcd", 0, 5, L"abc" }, { 302, 1, 0, 10, 8, "\0\4a\0b\0c\0", 0, 6, L"ab" }, { 303, 1, 0, 6, 8, "\0\3abcd", 0, 5, L"abc" },
    { 304, 1, 0, 6, 8, "a\0b\0c\0", 0, 6, L"abc" }, { 305, 1, 0, 3, 8, "abc", 0, 3, L"abc" }, { 306, 0, 0, 4, 8, "A\0B\0", 0, 2, L"A" }, { 307, 0, 0, 2, 8, "AB", 0, 1, L"A" }, { 306, 1, 2, 4, 8, "A\0B\0", 0, 4, L"AB" },
    /* numbers */
    { 3, 3, 1, 4, 8, "\x82", 0, 1, L"-126" }, { 4, 4, 1, 4, 8, "\x82", 0, 1, L"130" }, { 4, 16, 1, 4, 8, "\xAB", 0, 1, L"0xAB" }, { 4, 13, 2, 4, 8, "\xAB", BAD },
    { 5, 5, 2, 4, 8, "\x47\xC8", 0, 2, L"-14265" }, { 6, 6, 2, 4, 8, "\x47\xC8", 0, 2, L"51271" }, { 6, 17, 2, 4, 8, "\xAB\xCD", 0, 2, L"0xCDAB" }, { 6, 22, 2, 4, 8, "\0\x50", 0, 2, L"80" }, { 6, 0, 2, 1, 8, "\1", SHORT_ },
    { 7, 7, 4, 4, 8, "\xFE\xFF\xFF\xFF", 0, 4, L"-2" }, { 8, 8, 4, 4, 8, "\xFE\xFF\xFF\xFF", 0, 4, L"4294967294" }, { 8, 18, 4, 4, 8, "\xFE\xFF\xFF\xFF", 0, 4, L"0xFFFFFFFE" }, { 8, 8, 0, 4, 8, "\1\0\0\0", BAD }, { 8, 8, 4, 3, 8, "\1\0\0", SHORT_ },
    { 8, 23, 4, 4, 8, "\12\0\0\1", 0, 4, L"10.0.0.1" }, { 8, 29, 4, 4, 8, "\5\0\0\0", 0, 4, L"0x5" }, { 20, 0, 4, 4, 8, "\2\0\0\0", 0, 4, L"0x2" }, { 21, 0, 0, 8, 8, "\0\0\0\0\1\0\0\0", 0, 8, L"0x100000000" }, { 21, 0, 8, 8, 8, "\0\0\0\0\0\0\0\0", 0, 8, L"0x0" },
    { 9, 9, 8, 8, 8, "\0\0\0\0\0\0\0\x80", 0, 8, L"-9223372036854775808" }, { 10, 10, 8, 8, 8, "\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF", 0, 8, L"18446744073709551615" }, { 10, 19, 8, 8, 8, "\1\0\0\0\2\0\0\0", 0, 8, L"0x200000001" },
    { 11, 11, 4, 4, 8, "\0\0\300\77", 0, 4, L"1.500000" }, { 11, 11, 4, 4, 8, "\315\314\314\075", 0, 4, L"0.100000" }, { 12, 12, 8, 8, 8, "\0\0\0\0\0\0\xF0\xBF", 0, 8, L"-1.000000" }, { 12, 12, 8, 8, 8, "\0\0\0\40\137\240\2\102", 0, 8, L"10000000000.000000" }, { 12, 12, 4, 8, 8, "\0\0\0\0\0\0\0\0", BAD },
    { 13, 13, 0, 4, 8, "\2\0\0\0", 0, 4, L"true" }, { 13, 0, 4, 4, 8, "\0\0\0\0", 0, 4, L"false" }, { 13, 0, 1, 3, 8, "\0\0\0", SHORT_ },
    { 16, 0, 4, 8, 4, "\1\0\0\0\2\0\0\0", 0, 4, L"0x1" }, { 16, 0, 8, 8, 8, "\1\0\0\0\2\0\0\0", 0, 8, L"0x200000001" }, { 16, 0, 4, 8, 8, "\1\0\0\0\2\0\0\0", BAD }, { 308, 0, 4, 8, 4, "\1\0\0\0\2\0\0\0", 0, 4, L"0x1" },
    /* bytes, addresses, SIDs */
    { 14, 15, 3, 4, 8, "\xAB\xCD\xEF\1", 0, 3, L"0xABCDEF" }, { 14, 15, 0, 4, 8, "\1\2\3\4", 0, 0, L"" }, { 14, 15, 5, 4, 8, "\1\2\3\4", SHORT_ }, { 14, 24, 16, 16, 8, "\40\1\15\270\0\0\0\0\0\0\0\0\0\0\0\1", 0, 16, L"2001:db8::1" },
    { 14, 25, 16, 16, 8, "\2\0\0\x50\12\0\0\1\0\0\0\0\0\0\0\0", 0, 16, L"10.0.0.1:80" }, { 14, 25, 28, 28, 8, "\27\0\0\x50\0\0\0\0\40\1\15\270\0\0\0\0\0\0\0\0\0\0\0\1\3\0\0\0", 0, 28, L"[2001:db8::1%3]:80" }, { 14, 25, 4, 8, 8, "\2\0\0\x50\12\0\0\1", 0, 4, L"0.0.0.0:80" }, { 14, 25, 4, 8, 8, "\7\0\0\x50\12\0\0\1", 0, 4, L"0x07000050" },
    { 15, 14, 16, 16, 8, "\xAB\xCD\xEF\xBC\xAB\xCD\xEF\xBC\1\2\3\4\5\6\7\10", 0, 16, L"{bcefcdab-cdab-bcef-0102-030405060708}" }, { 15, 14, 0, 16, 8, "0123456789abcdef", BAD },
    { 19, 0, 0, 16, 8, "\1\2\0\0\0\0\0\5\40\0\0\0\40\2\0\0", 0, 16, L"S-1-5-32-544" }, { 19, 0, 0, 12, 8, "\1\2\0\0\0\0\0\5\40\0\0\0", SHORT_ }, { 19, 0, 0, 12, 8, "\11\1\0\0\0\0\0\5\22\0\0\0", 0, 12, L"0x090100000000000512000000" },
    { 310, 0, 0, 20, 4, "\1\0\0\0\0\0\0\0\1\1\0\0\0\0\0\5\22\0\0\0", 0, 20, L"\\\\NT AUTHORITY\\SYSTEM" }, { 310, 0, 0, 8, 8, "\0\0\0\0\0\0\0\0", 0, 4, L"0" }, { 310, 0, 0, 12, 4, "\1\0\0\0\0\0\0\0\1\1\0\0", SHORT_ },
    { 309, 0, 0, 11, 8, "\3\0\0\0\1\2\3\4\5\6\7", 0, 7, L"0x010203" }, { 309, 0, 0, 8, 8, "\5\0\0\0\1\2\3\4", SHORT_ }, { 309, 0, 0, 8, 8, "\5\0\0\1\1\2\3\4", BAD }, { 309, 0, 0, 3, 8, "\0\0\0", SHORT_ },
    /* times */
    { 17, 0, 0, 8, 8, "\0\0\0\0\0\0\0\0", 0, 8, L"1601-01-01T00:00:00.000000000Z" }, { 17, 0, 0, 8, 8, "\x80\x3E\xD5\xDE\xB1\x9D\1\1", 0, 8, L"1830-10-14T10:53:48.792793600Z" }, { 17, 0, 0, 7, 8, "\0\0\0\0\0\0\0", SHORT_ },
    { 18, 0, 0, 16, 8, "\xD9\7\2\0\5\0\15\0\27\0\37\0\36\0\x7B\0", 0, 16, L"2009-02-13T23:31:30.123Z" },
    /* no such error; types it does not know */
    { 8, 30, 4, 4, 8, "\377\377\377\177", 0, 4, L"Unknown Win32 Error code: 0x7fffffff" }, { 20, 31, 4, 4, 8, "\1\0\7\370", 0, 4, L"Unknown NTSTATUS Error code: 0xf8070001" }, { 0, 0, 4, 4, 8, "\0\0\0\0", BAD }, { 25, 0, 4, 4, 8, "\0\0\0\0", ERROR_NOT_SUPPORTED, 0, NULL },
};

void t_tdh(void)
{
    static BYTE info[512];
    static struct { ULONG name, flag, count, type; struct { ULONG text, value; } e[4]; WCHAR s[4][8]; } map =
        { 0, 1, 4, 0, { { 48, 1 }, { 64, 2 }, { 80, 4 }, { 96, 6 } }, { L"One ", L"Two ", L"Four ", L"Six " } };
    static const struct { ULONG flag, v, err; const WCHAR *text; } m[] = {
        { 1, 1, 0, L"One " }, { 1, 6, 0, L"Six " }, { 1, 3, 15005 }, { 2, 3, 0, L"One |Two |Six " }, { 2, 9, 0, L"One " }, { 2, 0, 15005 }, { 2, 8, 15005 }, { 4, 1, 50 }, { 3, 1, 50 },
        { 8, 4, 0, L"Four " }, { 72, 4, 0, L"Four " }, { 16, 4, 0, L"Two " }, { 16, 6, 0, L"One |Two " }, { 16, 1, 15005 }, { 40, 6, 0, L"One |Two " }, { 32, 1, 50 }, { 48, 2, 50 } };
    FN(L"tdh.dll", TdhFormatProperty, ULONG, (void *, void *, ULONG, USHORT, USHORT, USHORT, USHORT, const void *, ULONG *, WCHAR *, USHORT *));
    WCHAR b[400];
    ULONG n, r;
    USHORT u;
    unsigned i;
    if (!bp_vista_only() || !pTdhFormatProperty) return;
    for (i = 0; i < sizeof(t) / sizeof(*t); i++) {
        n = sizeof(b); u = 0xEEEE; b[0] = 0;
        r = pTdhFormatProperty(info, NULL, t[i].ps, t[i].in, t[i].out, t[i].len, t[i].cb, t[i].d, &n, b, &u);
        if (r != t[i].err || (!r && (u != t[i].used || vx_wcscmp(b, t[i].text) || n != 2 * vx_wcslen(b) + 2)) || (r && (n != sizeof(b) || u != 0xEEEE)))
            { INFO(L"  line %u (type %u as %u): %u used %u size %u '%s', not %u used %u '%s'\r\n", i, t[i].in, t[i].out, r, u, n, b, t[i].err, t[i].used, t[i].text ? t[i].text : L"");
              bp_check(FALSE, "TdhFormatProperty", __LINE__, i); }
        else bp_oks++;
    }
    for (i = 0; i < sizeof(m) / sizeof(*m); i++) {
        map.flag = m[i].flag; n = sizeof(b); b[0] = 0;
        r = pTdhFormatProperty(info, &map, 8, 8, 8, 4, 4, &m[i].v, &n, b, &u);
        if (r != m[i].err || (!r && (u != 4 || vx_wcscmp(b, m[i].text)))) { INFO(L"  map %u, value %u: %u '%s'\r\n", m[i].flag, m[i].v, r, b); bp_check(FALSE, "a value map", __LINE__, r); }
        else bp_oks++;
    }
    n = 10; EQ(pTdhFormatProperty(info, &map, 8, 1, 1, 0, 8, L"abc", &n, b, &u), ERROR_NOT_SUPPORTED);
    /* the size asked for, and wrong inputs */
    n = 0; EQ(pTdhFormatProperty(info, NULL, 8, 8, 8, 4, 4, "\5\0\0\0", &n, NULL, &u), ERROR_INSUFFICIENT_BUFFER); EQ(n, 4);
    n = 2; EQ(pTdhFormatProperty(info, NULL, 8, 8, 8, 4, 4, "\5\0\0\0", &n, b, &u), ERROR_INSUFFICIENT_BUFFER); EQ(n, 4);
    EQ(pTdhFormatProperty(info, NULL, 8, 8, 8, 4, 4, "\5\0\0\0", &n, b, &u), 0);
    n = 100; EQ(pTdhFormatProperty(NULL, NULL, 8, 8, 8, 4, 4, "\5\0\0\0", &n, b, &u), ERROR_INVALID_PARAMETER);
    EQ(pTdhFormatProperty(info, NULL, 5, 8, 8, 4, 4, "\5\0\0\0", &n, b, &u), ERROR_INVALID_PARAMETER);
    EQ(pTdhFormatProperty(info, NULL, 8, 1, 1, 0, 0, L"", &n, b, &u), ERROR_INVALID_PARAMETER);
    {   /* long text and much data go through the heap */
        static BYTE big[4000];
        static WCHAR out[8100];
        n = sizeof(out); EQ(pTdhFormatProperty(info, NULL, 8, 14, 15, 4000, 4000, big, &n, out, &u), 0); EQ(n, 2 * 8003); EQ(u, 4000); EQ(out[8001], '0'); EQ(out[8002], 0);
    }
    n = sizeof(b); EQ(pTdhFormatProperty(info, NULL, 8, 8, 30, 4, 4, "\5\0\0\0", &n, b, &u), 0); INFO(L"  error 5: '%s'\r\n", b); OK(b[0] && b[vx_wcslen(b) - 1] > ' ');
    n = sizeof(b); EQ(pTdhFormatProperty(info, NULL, 8, 7, 32, 4, 4, "\5\0\7\200", &n, b, &u), 0); INFO(L"  0x80070005: '%s'\r\n", b);
    n = sizeof(b); EQ(pTdhFormatProperty(info, NULL, 8, 20, 31, 4, 4, "\5\0\0\300", &n, b, &u), 0); INFO(L"  0xC0000005: '%s'\r\n", b);
}
