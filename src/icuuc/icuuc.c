/* icuuc.dll for Windows Vista, 7, 8 and 8.1 (added in Windows 10 1703).
 *
 * Implements real Win32 NLS + Unicode (UTF-8 / UTF-16LE / UTF-16BE / UTF-32LE /
 * UTF-32BE / ISO-8859-* / Windows-125x / East Asian & DOS code pages) ucnv_*
 * character conversion for Qt 6.11+, Electron/Chromium tools, and ICU consumers. */
#include "../common/vx.h"

typedef int UErrorCode;
typedef unsigned char UBool;
typedef unsigned short UChar;
#define U_ZERO_ERROR 0
#define U_ILLEGAL_ARGUMENT_ERROR 1
#define U_FILE_ACCESS_ERROR 4
#define U_INDEX_OUTOFBOUNDS_ERROR 8
#define U_INVALID_CHAR_FOUND 10
#define U_TRUNCATED_CHAR_FOUND 11
#define U_ILLEGAL_CHAR_FOUND 12
#define U_BUFFER_OVERFLOW_ERROR 15
#define U_FAILURE(e) ((e) > U_ZERO_ERROR)

typedef void (__cdecl *ToUCallback)(const void *, void *, const char *, INT32, int, UErrorCode *);
typedef void (__cdecl *FromUCallback)(const void *, void *, const UChar *, INT32, INT32, int, UErrorCode *);

VX_EXPORT void __cdecl vxc_UCNV_TO_U_CALLBACK_SUBSTITUTE(const void *context, void *args, const char *units, INT32 length,
                                                         int reason, UErrorCode *err);
VX_EXPORT void __cdecl vxc_UCNV_FROM_U_CALLBACK_SUBSTITUTE(const void *context, void *args, const UChar *units, INT32 length,
                                                           INT32 code_point, int reason, UErrorCode *err);

enum {
    KIND_NLS = 0,
    KIND_UTF8,
    KIND_UTF16LE,
    KIND_UTF16BE,
    KIND_UTF32LE,
    KIND_UTF32BE
};

typedef struct {
    const char *name;
    UINT cp;
    BYTE kind;
    signed char min_b, max_b;
} conv_desc;

static const conv_desc g_convs[] = {
    { "UTF-8", 65001, KIND_UTF8, 1, 4 },
    { "UTF-16LE", 1200, KIND_UTF16LE, 2, 2 },
    { "UTF-16BE", 1201, KIND_UTF16BE, 2, 2 },
    { "UTF-16", 1200, KIND_UTF16LE, 2, 2 },
    { "UTF-32LE", 12000, KIND_UTF32LE, 4, 4 },
    { "UTF-32BE", 12001, KIND_UTF32BE, 4, 4 },
    { "UTF-32", 12000, KIND_UTF32LE, 4, 4 },
    { "US-ASCII", 20127, KIND_NLS, 1, 1 },
    { "ISO-8859-1", 28591, KIND_NLS, 1, 1 },
    { "ISO-8859-2", 28592, KIND_NLS, 1, 1 },
    { "ISO-8859-3", 28593, KIND_NLS, 1, 1 },
    { "ISO-8859-4", 28594, KIND_NLS, 1, 1 },
    { "ISO-8859-5", 28595, KIND_NLS, 1, 1 },
    { "ISO-8859-6", 28596, KIND_NLS, 1, 1 },
    { "ISO-8859-7", 28597, KIND_NLS, 1, 1 },
    { "ISO-8859-8", 28598, KIND_NLS, 1, 1 },
    { "ISO-8859-9", 28599, KIND_NLS, 1, 1 },
    { "ISO-8859-13", 28603, KIND_NLS, 1, 1 },
    { "ISO-8859-15", 28605, KIND_NLS, 1, 1 },
    { "windows-1250", 1250, KIND_NLS, 1, 1 },
    { "windows-1251", 1251, KIND_NLS, 1, 1 },
    { "windows-1252", 1252, KIND_NLS, 1, 1 },
    { "windows-1253", 1253, KIND_NLS, 1, 1 },
    { "windows-1254", 1254, KIND_NLS, 1, 1 },
    { "windows-1255", 1255, KIND_NLS, 1, 1 },
    { "windows-1256", 1256, KIND_NLS, 1, 1 },
    { "windows-1257", 1257, KIND_NLS, 1, 1 },
    { "windows-1258", 1258, KIND_NLS, 1, 1 },
    { "windows-874", 874, KIND_NLS, 1, 1 },
    { "Shift_JIS", 932, KIND_NLS, 1, 2 },
    { "GBK", 936, KIND_NLS, 1, 2 },
    { "EUC-KR", 949, KIND_NLS, 1, 2 },
    { "Big5", 950, KIND_NLS, 1, 2 },
    { "GB18030", 54936, KIND_NLS, 1, 4 },
    { "EUC-JP", 20932, KIND_NLS, 1, 3 },
    { "ISO-2022-JP", 50220, KIND_NLS, 1, 4 },
    { "KOI8-R", 20866, KIND_NLS, 1, 1 },
    { "KOI8-U", 21866, KIND_NLS, 1, 1 },
    { "macintosh", 10000, KIND_NLS, 1, 1 },
    { "IBM437", 437, KIND_NLS, 1, 1 },
    { "IBM850", 850, KIND_NLS, 1, 1 },
    { "IBM852", 852, KIND_NLS, 1, 1 },
    { "IBM866", 866, KIND_NLS, 1, 1 }
};
#define NCONVS ((INT32)(sizeof(g_convs) / sizeof(g_convs[0])))

static const struct { const char *alias; INT32 idx; } g_aliases[] = {
    { "utf8", 0 }, { "csutf8", 0 }, { "utf16le", 1 }, { "utf16be", 2 }, { "utf16", 3 },
    { "ucs2", 1 }, { "utf32le", 4 }, { "utf32be", 5 }, { "utf32", 6 }, { "ascii", 7 },
    { "usascii", 7 }, { "ansi_x3.4-1968", 7 }, { "646", 7 },
    { "latin1", 8 }, { "iso88591", 8 }, { "88591", 8 }, { "cp819", 8 },
    { "latin2", 9 }, { "iso88592", 9 }, { "latin3", 10 }, { "latin4", 11 },
    { "cyrillic", 12 }, { "arabic", 13 }, { "greek", 14 }, { "hebrew", 15 },
    { "latin5", 16 }, { "iso88599", 16 }, { "latin7", 17 }, { "latin9", 18 }, { "latin0", 18 },
    { "cp1250", 19 }, { "cp1251", 20 }, { "cp1252", 21 }, { "win1252", 21 },
    { "cp1253", 22 }, { "cp1254", 23 }, { "cp1255", 24 }, { "cp1256", 25 },
    { "cp1257", 26 }, { "cp1258", 27 }, { "cp874", 28 }, { "tis620", 28 },
    { "sjis", 29 }, { "cp932", 29 }, { "mskanji", 29 }, { "csshiftjis", 29 },
    { "cp936", 30 }, { "gb2312", 30 }, { "euccn", 30 },
    { "cp949", 31 }, { "ksc5601", 31 }, { "ks_c_5601-1987", 31 },
    { "cp950", 32 }, { "csbig5", 32 }, { "big5hkscs", 32 },
    { "gb180302000", 33 }, { "eucjp", 34 }, { "cp20932", 34 },
    { "iso2022jp", 35 }, { "csiso2022jp", 35 }, { "koi8r", 36 }, { "koi8u", 37 },
    { "mac", 38 }, { "xmacroman", 38 }, { "cp437", 39 }, { "437", 39 },
    { "cp850", 40 }, { "850", 40 }, { "cp852", 41 }, { "cp866", 42 }, { "866", 42 }
};

typedef struct {
    const conv_desc *d;
    BYTE to_buf[4];
    INT32 to_len;
    UChar from_hi;
    UBool has_hi;
    ToUCallback to_cb;
    const void *to_ctx;
    FromUCallback from_cb;
    const void *from_ctx;
} ucnv_obj;

static void norm_name(const char *s, char *out, int cap)
{
    int n = 0;
    while (s && *s && n < cap - 1) {
        char c = *s++;
        if (c == '-' || c == '_' || c == ' ') continue;
        if (c >= 'A' && c <= 'Z') c += 32;
        out[n++] = c;
    }
    out[n] = 0;
}

static UINT parse_cp_num(const char *norm)
{
    const char *p = norm;
    UINT v = 0;
    if (p[0] == 'c' && p[1] == 'p') p += 2;
    else if (p[0] == 'i' && p[1] == 'b' && p[2] == 'm') p += 3;
    else if (p[0] == 'w' && p[1] == 'i' && p[2] == 'n' && p[3] == 'd' && p[4] == 'o' && p[5] == 'w' && p[6] == 's') p += 7;
    if (!*p) return 0;
    while (*p >= '0' && *p <= '9') { v = v * 10 + (UINT)(*p - '0'); p++; }
    return *p ? 0 : v;
}

static const conv_desc *lookup_conv(const char *name)
{
    char a[64], b[64];
    INT32 i;
    UINT cp;
    if (!name || !name[0]) return &g_convs[0];
    norm_name(name, a, sizeof(a));
    for (i = 0; i < NCONVS; i++) {
        norm_name(g_convs[i].name, b, sizeof(b));
        if (!vx_strcmp(a, b)) return &g_convs[i];
    }
    for (i = 0; i < (INT32)(sizeof(g_aliases) / sizeof(g_aliases[0])); i++) {
        norm_name(g_aliases[i].alias, b, sizeof(b));
        if (!vx_strcmp(a, b)) return &g_convs[g_aliases[i].idx];
    }
    if ((cp = parse_cp_num(a))) {
        for (i = 0; i < NCONVS; i++) if (g_convs[i].cp == cp) return &g_convs[i];
    }
    return NULL;
}

VX_EXPORT void *__cdecl vxc_ucnv_open(const char *name, UErrorCode *err)
{
    const conv_desc *d;
    ucnv_obj *c;
    if (err && U_FAILURE(*err)) return NULL;
    if (!(d = lookup_conv(name))) {
        if (err) *err = U_FILE_ACCESS_ERROR;
        return NULL;
    }
    if (d->kind == KIND_NLS && !IsValidCodePage(d->cp)) {
        if (err) *err = U_FILE_ACCESS_ERROR;
        return NULL;
    }
    if (!(c = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*c)))) {
        if (err) *err = U_FILE_ACCESS_ERROR;
        return NULL;
    }
    c->d = d;
    c->to_cb = vxc_UCNV_TO_U_CALLBACK_SUBSTITUTE;
    c->from_cb = vxc_UCNV_FROM_U_CALLBACK_SUBSTITUTE;
    return c;
}

VX_EXPORT void __cdecl vxc_ucnv_close(void *cnv)
{
    if (cnv) HeapFree(GetProcessHeap(), 0, cnv);
}

VX_EXPORT void __cdecl vxc_ucnv_resetToUnicode(void *cnv)
{
    ucnv_obj *c = (ucnv_obj *)cnv;
    if (c) c->to_len = 0;
}

VX_EXPORT void __cdecl vxc_ucnv_resetFromUnicode(void *cnv)
{
    ucnv_obj *c = (ucnv_obj *)cnv;
    if (c) { c->has_hi = 0; c->from_hi = 0; }
}

VX_EXPORT void __cdecl vxc_ucnv_reset(void *cnv)
{
    vxc_ucnv_resetToUnicode(cnv);
    vxc_ucnv_resetFromUnicode(cnv);
}

VX_EXPORT const char *__cdecl vxc_ucnv_getName(const void *cnv, UErrorCode *err)
{
    const ucnv_obj *c = (const ucnv_obj *)cnv;
    if (err && U_FAILURE(*err)) return NULL;
    if (!c) { if (err) *err = U_ILLEGAL_ARGUMENT_ERROR; return NULL; }
    return c->d->name;
}

VX_EXPORT const char *__cdecl vxc_ucnv_getStandardName(const char *name, const char *standard, UErrorCode *err)
{
    const conv_desc *d;
    (void)standard;
    if (err && U_FAILURE(*err)) return NULL;
    d = lookup_conv(name);
    return d ? d->name : NULL;
}

VX_EXPORT int __cdecl vxc_ucnv_compareNames(const char *n1, const char *n2)
{
    char a[64], b[64];
    norm_name(n1, a, sizeof(a));
    norm_name(n2, b, sizeof(b));
    return vx_strcmp(a, b);
}

VX_EXPORT INT32 __cdecl vxc_ucnv_countAvailable(void) { return NCONVS; }
VX_EXPORT const char *__cdecl vxc_ucnv_getAvailableName(INT32 n)
{
    return (n >= 0 && n < NCONVS) ? g_convs[n].name : NULL;
}

VX_EXPORT signed char __cdecl vxc_ucnv_getMaxCharSize(const void *cnv)
{
    const ucnv_obj *c = (const ucnv_obj *)cnv;
    return c ? c->d->max_b : 1;
}

VX_EXPORT signed char __cdecl vxc_ucnv_getMinCharSize(const void *cnv)
{
    const ucnv_obj *c = (const ucnv_obj *)cnv;
    return c ? c->d->min_b : 1;
}

static INT32 utf8_expected(BYTE b0)
{
    if (b0 < 0x80) return 1;
    if ((b0 & 0xE0) == 0xC0) return 2;
    if ((b0 & 0xF0) == 0xE0) return 3;
    if ((b0 & 0xF8) == 0xF0) return 4;
    return 1;
}

static DWORD decode_utf8(const BYTE *b, INT32 len)
{
    if (len == 1) return b[0];
    if (len == 2 && (b[1] & 0xC0) == 0x80) {
        DWORD cp = ((DWORD)(b[0] & 0x1F) << 6) | (b[1] & 0x3F);
        return cp >= 0x80 ? cp : 0xFFFD;
    }
    if (len == 3 && (b[1] & 0xC0) == 0x80 && (b[2] & 0xC0) == 0x80) {
        DWORD cp = ((DWORD)(b[0] & 0x0F) << 12) | ((DWORD)(b[1] & 0x3F) << 6) | (b[2] & 0x3F);
        return (cp >= 0x800 && !(cp >= 0xD800 && cp <= 0xDFFF)) ? cp : 0xFFFD;
    }
    if (len == 4 && (b[1] & 0xC0) == 0x80 && (b[2] & 0xC0) == 0x80 && (b[3] & 0xC0) == 0x80) {
        DWORD cp = ((DWORD)(b[0] & 0x07) << 18) | ((DWORD)(b[1] & 0x3F) << 12) | ((DWORD)(b[2] & 0x3F) << 6) | (b[3] & 0x3F);
        return (cp >= 0x10000 && cp <= 0x10FFFF) ? cp : 0xFFFD;
    }
    return 0xFFFD;
}

static UBool emit_cp(DWORD cp, UChar **dst, const UChar *dst_end, INT32 *offsets, INT32 off)
{
    if (cp <= 0xFFFF) {
        if (*dst >= dst_end) return 0;
        if (offsets) offsets[0] = off;
        *(*dst)++ = (UChar)cp;
        return 1;
    }
    if (cp > 0x10FFFF) cp = 0xFFFD;
    if (*dst + 1 >= dst_end) return 0;
    cp -= 0x10000;
    if (offsets) { offsets[0] = off; offsets[1] = off; }
    *(*dst)++ = (UChar)(0xD800 + (cp >> 10));
    *(*dst)++ = (UChar)(0xDC00 + (cp & 0x3FF));
    return 1;
}

VX_EXPORT void __cdecl vxc_ucnv_toUnicode(void *cnv, UChar **target, const UChar *target_limit, const char **source,
                                          const char *source_limit, INT32 *offsets, UBool flush, UErrorCode *err)
{
    ucnv_obj *c = (ucnv_obj *)cnv;
    const BYTE *src, *src_start, *src_end;
    UChar *dst;
    if (!err || U_FAILURE(*err)) return;
    if (!c || !target || !*target || !target_limit || !source || !*source || !source_limit ||
        *target > target_limit || *source > source_limit) {
        *err = U_ILLEGAL_ARGUMENT_ERROR;
        return;
    }
    src = src_start = (const BYTE *)*source;
    src_end = (const BYTE *)source_limit;
    dst = *target;
    if (c->d->kind == KIND_UTF8) {
        while (src < src_end || (flush && c->to_len > 0)) {
            if (c->to_len > 0) {
                INT32 need = utf8_expected(c->to_buf[0]);
                while (c->to_len < need && src < src_end) c->to_buf[c->to_len++] = *src++;
                if (c->to_len < need) break;
                {
                    DWORD cp = decode_utf8(c->to_buf, need);
                    if (!emit_cp(cp, &dst, target_limit, offsets ? offsets + (dst - *target) : NULL, (INT32)(src - src_start) - 1)) {
                        *err = U_BUFFER_OVERFLOW_ERROR; break;
                    }
                    c->to_len = 0;
                }
                continue;
            }
            {
                INT32 need = utf8_expected(*src);
                if (src_end - src < need) {
                    if (!flush) {
                        while (src < src_end) c->to_buf[c->to_len++] = *src++;
                        break;
                    }
                    while (src < src_end && c->to_len < 4) c->to_buf[c->to_len++] = *src++;
                    if (!emit_cp(0xFFFD, &dst, target_limit, offsets ? offsets + (dst - *target) : NULL, (INT32)(src - src_start) - 1)) {
                        *err = U_BUFFER_OVERFLOW_ERROR; break;
                    }
                    c->to_len = 0;
                    continue;
                }
                if (dst + (need == 4 ? 1 : 0) >= target_limit) { *err = U_BUFFER_OVERFLOW_ERROR; break; }
                emit_cp(decode_utf8(src, need), &dst, target_limit, offsets ? offsets + (dst - *target) : NULL, (INT32)(src - src_start));
                src += need;
            }
        }
    } else if (c->d->kind == KIND_UTF16LE || c->d->kind == KIND_UTF16BE ||
               c->d->kind == KIND_UTF32LE || c->d->kind == KIND_UTF32BE) {
        INT32 unit = (c->d->kind == KIND_UTF16LE || c->d->kind == KIND_UTF16BE) ? 2 : 4;
        BOOL be = (c->d->kind == KIND_UTF16BE || c->d->kind == KIND_UTF32BE);
        while (src < src_end || (flush && c->to_len > 0)) {
            while (c->to_len < unit && src < src_end) c->to_buf[c->to_len++] = *src++;
            if (c->to_len < unit) {
                if (flush && c->to_len > 0) {
                    if (dst >= target_limit) { *err = U_BUFFER_OVERFLOW_ERROR; break; }
                    *dst++ = 0xFFFD; c->to_len = 0;
                }
                break;
            }
            if (unit == 2) {
                if (dst >= target_limit) { *err = U_BUFFER_OVERFLOW_ERROR; break; }
                *dst++ = be ? ((UChar)c->to_buf[0] << 8 | c->to_buf[1]) : ((UChar)c->to_buf[1] << 8 | c->to_buf[0]);
            } else {
                DWORD cp = be ? ((DWORD)c->to_buf[0] << 24 | (DWORD)c->to_buf[1] << 16 | (DWORD)c->to_buf[2] << 8 | c->to_buf[3])
                              : ((DWORD)c->to_buf[3] << 24 | (DWORD)c->to_buf[2] << 16 | (DWORD)c->to_buf[1] << 8 | c->to_buf[0]);
                if (!emit_cp(cp, &dst, target_limit, NULL, 0)) { *err = U_BUFFER_OVERFLOW_ERROR; break; }
            }
            c->to_len = 0;
        }
    } else {
        while (src < src_end) {
            BYTE tmp[4];
            int step = 1;
            if (c->d->max_b > 1 && IsDBCSLeadByteEx(c->d->cp, *src)) {
                if (src + 1 >= src_end) {
                    if (!flush) { c->to_buf[0] = *src++; c->to_len = 1; break; }
                } else step = 2;
            }
            if (dst >= target_limit) { *err = U_BUFFER_OVERFLOW_ERROR; break; }
            tmp[0] = *src; if (step == 2) tmp[1] = src[1];
            {
                WCHAR w[4];
                int got = MultiByteToWideChar(c->d->cp, 0, (const char *)tmp, step, w, 4);
                if (got > 0) {
                    if (dst + got > target_limit) { *err = U_BUFFER_OVERFLOW_ERROR; break; }
                    for (int k = 0; k < got; k++) *dst++ = (UChar)w[k];
                } else {
                    *dst++ = 0xFFFD;
                }
            }
            src += step;
        }
        if (flush && c->to_len > 0 && !U_FAILURE(*err)) {
            if (dst >= target_limit) *err = U_BUFFER_OVERFLOW_ERROR;
            else { *dst++ = 0xFFFD; c->to_len = 0; }
        }
    }
    *source = (const char *)src;
    *target = dst;
}

VX_EXPORT void __cdecl vxc_ucnv_fromUnicode(void *cnv, char **target, const char *target_limit, const UChar **source,
                                            const UChar *source_limit, INT32 *offsets, UBool flush, UErrorCode *err)
{
    ucnv_obj *c = (ucnv_obj *)cnv;
    const UChar *src;
    char *dst;
    (void)offsets;
    if (!err || U_FAILURE(*err)) return;
    if (!c || !target || !*target || !target_limit || !source || !*source || !source_limit ||
        *target > target_limit || *source > source_limit) {
        *err = U_ILLEGAL_ARGUMENT_ERROR;
        return;
    }
    src = *source;
    dst = *target;
    while (src < source_limit || (flush && c->has_hi)) {
        DWORD cp;
        int src_used = 0;
        if (c->has_hi) {
            if (src < source_limit && *src >= 0xDC00 && *src <= 0xDFFF) {
                cp = 0x10000u + (((DWORD)(c->from_hi - 0xD800) << 10) | (*src - 0xDC00));
                src_used = 1;
            } else cp = 0xFFFD;
        } else {
            UChar u0 = *src;
            if (u0 >= 0xD800 && u0 <= 0xDBFF) {
                if (src + 1 < source_limit) {
                    UChar u1 = src[1];
                    if (u1 >= 0xDC00 && u1 <= 0xDFFF) {
                        cp = 0x10000u + (((DWORD)(u0 - 0xD800) << 10) | (u1 - 0xDC00));
                        src_used = 2;
                    } else { cp = 0xFFFD; src_used = 1; }
                } else if (!flush) {
                    c->from_hi = u0; c->has_hi = 1; src++; break;
                } else { cp = 0xFFFD; src_used = 1; }
            } else { cp = u0; src_used = 1; }
        }
        if (c->d->kind == KIND_UTF8) {
            BYTE out[4];
            int len = cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
            if (dst + len > target_limit) { *err = U_BUFFER_OVERFLOW_ERROR; break; }
            if (len == 1) out[0] = (BYTE)cp;
            else if (len == 2) { out[0] = (BYTE)(0xC0 | (cp >> 6)); out[1] = (BYTE)(0x80 | (cp & 0x3F)); }
            else if (len == 3) { out[0] = (BYTE)(0xE0 | (cp >> 12)); out[1] = (BYTE)(0x80 | ((cp >> 6) & 0x3F)); out[2] = (BYTE)(0x80 | (cp & 0x3F)); }
            else { out[0] = (BYTE)(0xF0 | (cp >> 18)); out[1] = (BYTE)(0x80 | ((cp >> 12) & 0x3F)); out[2] = (BYTE)(0x80 | ((cp >> 6) & 0x3F)); out[3] = (BYTE)(0x80 | (cp & 0x3F)); }
            vx_memcpy(dst, out, (SIZE_T)len);
            dst += len;
        } else if (c->d->kind == KIND_UTF16LE || c->d->kind == KIND_UTF16BE) {
            UChar u16[2];
            int n16 = cp > 0xFFFF ? 2 : 1;
            BOOL be = (c->d->kind == KIND_UTF16BE);
            if (dst + n16 * 2 > target_limit) { *err = U_BUFFER_OVERFLOW_ERROR; break; }
            if (n16 == 1) u16[0] = (UChar)cp;
            else { DWORD x = cp - 0x10000; u16[0] = (UChar)(0xD800 + (x >> 10)); u16[1] = (UChar)(0xDC00 + (x & 0x3FF)); }
            for (int k = 0; k < n16; k++) {
                *dst++ = be ? (char)(u16[k] >> 8) : (char)(u16[k] & 0xFF);
                *dst++ = be ? (char)(u16[k] & 0xFF) : (char)(u16[k] >> 8);
            }
        } else if (c->d->kind == KIND_UTF32LE || c->d->kind == KIND_UTF32BE) {
            BOOL be = (c->d->kind == KIND_UTF32BE);
            if (dst + 4 > target_limit) { *err = U_BUFFER_OVERFLOW_ERROR; break; }
            if (be) {
                dst[0] = (char)(cp >> 24); dst[1] = (char)(cp >> 16); dst[2] = (char)(cp >> 8); dst[3] = (char)cp;
            } else {
                dst[0] = (char)cp; dst[1] = (char)(cp >> 8); dst[2] = (char)(cp >> 16); dst[3] = (char)(cp >> 24);
            }
            dst += 4;
        } else {
            WCHAR u16[2];
            int n16 = cp > 0xFFFF ? 2 : 1;
            char mb[8];
            int got;
            if (n16 == 1) u16[0] = (WCHAR)cp;
            else { DWORD x = cp - 0x10000; u16[0] = (WCHAR)(0xD800 + (x >> 10)); u16[1] = (WCHAR)(0xDC00 + (x & 0x3FF)); }
            got = WideCharToMultiByte(c->d->cp, 0, u16, n16, mb, sizeof(mb), NULL, NULL);
            if (got <= 0) { mb[0] = '?'; got = 1; }
            if (dst + got > target_limit) { *err = U_BUFFER_OVERFLOW_ERROR; break; }
            vx_memcpy(dst, mb, (SIZE_T)got);
            dst += got;
        }
        c->has_hi = 0;
        src += src_used;
    }
    *source = src;
    *target = dst;
}

VX_EXPORT INT32 __cdecl vxc_ucnv_toUChars(void *cnv, UChar *dest, INT32 dest_cap, const char *src, INT32 src_len, UErrorCode *err)
{
    UChar *t;
    const char *s;
    INT32 len;
    UErrorCode e2 = U_ZERO_ERROR;
    if (!err || U_FAILURE(*err)) return 0;
    if (!cnv || (!dest && dest_cap > 0) || dest_cap < 0 || !src) { *err = U_ILLEGAL_ARGUMENT_ERROR; return 0; }
    len = src_len < 0 ? (INT32)vx_strlen(src) : src_len;
    vxc_ucnv_resetToUnicode(cnv);
    s = src;
    if (dest_cap == 0) {
        UChar scratch[64];
        INT32 total = 0;
        while (s < src + len) {
            t = scratch;
            e2 = U_ZERO_ERROR;
            vxc_ucnv_toUnicode(cnv, &t, scratch + 64, &s, src + len, NULL, 1, &e2);
            total += (INT32)(t - scratch);
            if (e2 != U_BUFFER_OVERFLOW_ERROR) { if (U_FAILURE(e2)) *err = e2; break; }
        }
        *err = total > 0 ? U_BUFFER_OVERFLOW_ERROR : *err;
        return total;
    }
    t = dest;
    vxc_ucnv_toUnicode(cnv, &t, dest + dest_cap, &s, src + len, NULL, 1, err);
    {
        INT32 wrote = (INT32)(t - dest);
        if (!U_FAILURE(*err)) {
            if (wrote < dest_cap) dest[wrote] = 0;
            else *err = U_ZERO_ERROR;
        } else if (*err == U_BUFFER_OVERFLOW_ERROR) {
            UChar scratch[64];
            INT32 extra = 0;
            while (s < src + len) {
                UChar *st = scratch;
                e2 = U_ZERO_ERROR;
                vxc_ucnv_toUnicode(cnv, &st, scratch + 64, &s, src + len, NULL, 1, &e2);
                extra += (INT32)(st - scratch);
                if (e2 != U_BUFFER_OVERFLOW_ERROR) break;
            }
            return wrote + extra;
        }
        return wrote;
    }
}

VX_EXPORT INT32 __cdecl vxc_ucnv_fromUChars(void *cnv, char *dest, INT32 dest_cap, const UChar *src, INT32 src_len, UErrorCode *err)
{
    char *t;
    const UChar *s;
    INT32 len;
    if (!err || U_FAILURE(*err)) return 0;
    if (!cnv || (!dest && dest_cap > 0) || dest_cap < 0 || !src) { *err = U_ILLEGAL_ARGUMENT_ERROR; return 0; }
    if (src_len < 0) { for (len = 0; src[len]; len++) ; } else len = src_len;
    vxc_ucnv_resetFromUnicode(cnv);
    s = src;
    if (dest_cap == 0) {
        char scratch[64];
        INT32 total = 0;
        while (s < src + len) {
            UErrorCode e2 = U_ZERO_ERROR;
            t = scratch;
            vxc_ucnv_fromUnicode(cnv, &t, scratch + 64, &s, src + len, NULL, 1, &e2);
            total += (INT32)(t - scratch);
            if (e2 != U_BUFFER_OVERFLOW_ERROR) { if (U_FAILURE(e2)) *err = e2; break; }
        }
        if (total > 0) *err = U_BUFFER_OVERFLOW_ERROR;
        return total;
    }
    t = dest;
    vxc_ucnv_fromUnicode(cnv, &t, dest + dest_cap, &s, src + len, NULL, 1, err);
    {
        INT32 wrote = (INT32)(t - dest);
        if (!U_FAILURE(*err) && wrote < dest_cap) dest[wrote] = 0;
        else if (*err == U_BUFFER_OVERFLOW_ERROR) {
            char scratch[64];
            INT32 extra = 0;
            while (s < src + len) {
                UErrorCode e2 = U_ZERO_ERROR;
                char *st = scratch;
                vxc_ucnv_fromUnicode(cnv, &st, scratch + 64, &s, src + len, NULL, 1, &e2);
                extra += (INT32)(st - scratch);
                if (e2 != U_BUFFER_OVERFLOW_ERROR) break;
            }
            return wrote + extra;
        }
        return wrote;
    }
}

VX_EXPORT INT32 __cdecl vxc_ucnv_toUCountPending(const void *cnv, UErrorCode *err)
{
    const ucnv_obj *c = (const ucnv_obj *)cnv;
    if (err && U_FAILURE(*err)) return -1;
    if (!c) { if (err) *err = U_ILLEGAL_ARGUMENT_ERROR; return -1; }
    return c->to_len;
}

VX_EXPORT INT32 __cdecl vxc_ucnv_fromUCountPending(const void *cnv, UErrorCode *err)
{
    const ucnv_obj *c = (const ucnv_obj *)cnv;
    if (err && U_FAILURE(*err)) return -1;
    if (!c) { if (err) *err = U_ILLEGAL_ARGUMENT_ERROR; return -1; }
    return c->has_hi ? 1 : 0;
}

VX_EXPORT void __cdecl vxc_ucnv_getToUCallBack(const void *cnv, ToUCallback *action, const void **context)
{
    const ucnv_obj *c = (const ucnv_obj *)cnv;
    if (action) *action = c ? c->to_cb : NULL;
    if (context) *context = c ? c->to_ctx : NULL;
}

VX_EXPORT void __cdecl vxc_ucnv_getFromUCallBack(const void *cnv, FromUCallback *action, const void **context)
{
    const ucnv_obj *c = (const ucnv_obj *)cnv;
    if (action) *action = c ? c->from_cb : NULL;
    if (context) *context = c ? c->from_ctx : NULL;
}

VX_EXPORT void __cdecl vxc_ucnv_setToUCallBack(void *cnv, ToUCallback action, const void *context,
                                               ToUCallback *old_action, const void **old_context, UErrorCode *err)
{
    ucnv_obj *c = (ucnv_obj *)cnv;
    vxc_ucnv_getToUCallBack(cnv, old_action, old_context);
    if (!c) { if (err && !U_FAILURE(*err)) *err = U_ILLEGAL_ARGUMENT_ERROR; return; }
    c->to_cb = action ? action : vxc_UCNV_TO_U_CALLBACK_SUBSTITUTE;
    c->to_ctx = context;
}

VX_EXPORT void __cdecl vxc_ucnv_setFromUCallBack(void *cnv, FromUCallback action, const void *context,
                                                 FromUCallback *old_action, const void **old_context, UErrorCode *err)
{
    ucnv_obj *c = (ucnv_obj *)cnv;
    vxc_ucnv_getFromUCallBack(cnv, old_action, old_context);
    if (!c) { if (err && !U_FAILURE(*err)) *err = U_ILLEGAL_ARGUMENT_ERROR; return; }
    c->from_cb = action ? action : vxc_UCNV_FROM_U_CALLBACK_SUBSTITUTE;
    c->from_ctx = context;
}

VX_EXPORT void __cdecl vxc_ucnv_cbToUWriteUChars(void *args, const UChar *source, INT32 length, INT32 offset, UErrorCode *err)
{
    (void)args; (void)source; (void)length; (void)offset; (void)err;
}

VX_EXPORT void __cdecl vxc_ucnv_cbFromUWriteUChars(void *args, const UChar **source, const UChar *source_limit, INT32 offset,
                                                   UErrorCode *err)
{
    (void)args; (void)source; (void)source_limit; (void)offset; (void)err;
}

VX_EXPORT void __cdecl vxc_ucnv_cbFromUWriteBytes(void *args, const char *source, INT32 length, INT32 offset, UErrorCode *err)
{
    (void)args; (void)source; (void)length; (void)offset; (void)err;
}

VX_EXPORT void __cdecl vxc_UCNV_TO_U_CALLBACK_SUBSTITUTE(const void *context, void *args, const char *units, INT32 length,
                                                         int reason, UErrorCode *err) { }
VX_EXPORT void __cdecl vxc_UCNV_FROM_U_CALLBACK_SUBSTITUTE(const void *context, void *args, const UChar *units, INT32 length,
                                                           INT32 code_point, int reason, UErrorCode *err) { }
