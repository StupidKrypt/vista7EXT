/* icuuc.dll for Windows Vista, 7, 8 and 8.1, which have no ICU (Windows 10
 * 1703 added it to System32).
 *
 * Qt 6.11 and later import ICU's converter functions from Windows' icuuc.dll
 * in Qt6Core.dll (qBittorrent, MuseScore, Prism Launcher, DuckStation:
 * 2026-12-11); without the DLL no Qt 6 program of these can start at all.
 * Qt uses ICU only for text encodings it has no code of its own for: UTF-8,
 * UTF-16, UTF-32, Latin-1 and the system code page are Qt's own (Qt source,
 * qstringconverter.cpp). Here ICU has no converters: ucnv_open says so
 * (U_FILE_ACCESS_ERROR, what ICU says for a name it has no data for) and the
 * list of converters is empty, so Qt behaves exactly as a Qt built without
 * ICU, a configuration Qt supports: QStringConverter knows only its own
 * encodings. Nothing is pretended: no converter is ever handed out, so the
 * functions that take one only see NULL.
 *
 * Programs VistaExt does not run never see this DLL, nor do programs that
 * ship an icuuc.dll of their own (companions.h, VX_NEWDLLS). Signatures: ICU's
 * unicode/ucnv.h and ucnv_err.h; Windows' ICU exports them unversioned and
 * __cdecl (U_EXPORT2). */
#include "../common/vx.h"

typedef int UErrorCode;                     /* > 0: failure */
typedef unsigned char UBool;
typedef unsigned short UChar;
#define U_ZERO_ERROR 0
#define U_ILLEGAL_ARGUMENT_ERROR 1
#define U_FILE_ACCESS_ERROR 4
#define U_FAILURE(e) ((e) > U_ZERO_ERROR)

typedef void (__cdecl *ToUCallback)(const void *, void *, const char *, INT32, int, UErrorCode *);
typedef void (__cdecl *FromUCallback)(const void *, void *, const UChar *, INT32, INT32, int, UErrorCode *);

static void no_converter(UErrorCode *err)
{
    if (err && !U_FAILURE(*err)) *err = U_ILLEGAL_ARGUMENT_ERROR;
}

VX_EXPORT void *__cdecl vxc_ucnv_open(const char *name, UErrorCode *err)
{
    VX_TRACE("ucnv_open: no ICU converters on this Windows");
    if (err && !U_FAILURE(*err)) *err = U_FILE_ACCESS_ERROR;
    return NULL;
}

VX_EXPORT void __cdecl vxc_ucnv_close(void *cnv) { }
VX_EXPORT void __cdecl vxc_ucnv_reset(void *cnv) { }

VX_EXPORT const char *__cdecl vxc_ucnv_getName(const void *cnv, UErrorCode *err) { no_converter(err); return NULL; }

/* no such name in any standard: NULL, and no error (as ICU) */
VX_EXPORT const char *__cdecl vxc_ucnv_getStandardName(const char *name, const char *standard, UErrorCode *err) { return NULL; }

VX_EXPORT INT32 __cdecl vxc_ucnv_countAvailable(void) { return 0; }
VX_EXPORT const char *__cdecl vxc_ucnv_getAvailableName(INT32 n) { return NULL; }

VX_EXPORT signed char __cdecl vxc_ucnv_getMaxCharSize(const void *cnv) { return 1; }

VX_EXPORT void __cdecl vxc_ucnv_toUnicode(void *cnv, UChar **target, const UChar *target_limit, const char **source,
                                          const char *source_limit, INT32 *offsets, UBool flush, UErrorCode *err)
{
    no_converter(err);
}

VX_EXPORT void __cdecl vxc_ucnv_fromUnicode(void *cnv, char **target, const char *target_limit, const UChar **source,
                                            const UChar *source_limit, INT32 *offsets, UBool flush, UErrorCode *err)
{
    no_converter(err);
}

VX_EXPORT INT32 __cdecl vxc_ucnv_toUCountPending(const void *cnv, UErrorCode *err) { no_converter(err); return -1; }
VX_EXPORT INT32 __cdecl vxc_ucnv_fromUCountPending(const void *cnv, UErrorCode *err) { no_converter(err); return -1; }

VX_EXPORT void __cdecl vxc_ucnv_getToUCallBack(const void *cnv, ToUCallback *action, const void **context)
{
    if (action) *action = NULL;
    if (context) *context = NULL;
}

VX_EXPORT void __cdecl vxc_ucnv_getFromUCallBack(const void *cnv, FromUCallback *action, const void **context)
{
    if (action) *action = NULL;
    if (context) *context = NULL;
}

VX_EXPORT void __cdecl vxc_ucnv_setToUCallBack(void *cnv, ToUCallback action, const void *context,
                                               ToUCallback *old_action, const void **old_context, UErrorCode *err)
{
    vxc_ucnv_getToUCallBack(cnv, old_action, old_context);
    no_converter(err);
}

VX_EXPORT void __cdecl vxc_ucnv_setFromUCallBack(void *cnv, FromUCallback action, const void *context,
                                                 FromUCallback *old_action, const void **old_context, UErrorCode *err)
{
    vxc_ucnv_getFromUCallBack(cnv, old_action, old_context);
    no_converter(err);
}

/* used only inside a conversion, which never happens here */
VX_EXPORT void __cdecl vxc_ucnv_cbToUWriteUChars(void *args, const UChar *source, INT32 length, INT32 offset, UErrorCode *err)
{
    no_converter(err);
}

VX_EXPORT void __cdecl vxc_ucnv_cbFromUWriteUChars(void *args, const UChar **source, const UChar *source_limit, INT32 offset,
                                                   UErrorCode *err)
{
    no_converter(err);
}

/* ICU's own callbacks, which programs pass to ucnv_setTo/FromUCallBack by address */
VX_EXPORT void __cdecl vxc_UCNV_TO_U_CALLBACK_SUBSTITUTE(const void *context, void *args, const char *units, INT32 length,
                                                         int reason, UErrorCode *err) { }
VX_EXPORT void __cdecl vxc_UCNV_FROM_U_CALLBACK_SUBSTITUTE(const void *context, void *args, const UChar *units, INT32 length,
                                                           INT32 code_point, int reason, UErrorCode *err) { }

VX_EXPORT const char *__cdecl vxc_ucnv_getDefaultName(void) { return "UTF-8"; }
VX_EXPORT int __cdecl vxc_ucnv_compareNames(const char *a, const char *b) { return (!a || !b) ? (a != b) : vx_stricmp(a, b); }
VX_EXPORT unsigned short __cdecl vxc_ucnv_countAliases(const char *alias, UErrorCode *err) { (void)alias; (void)err; return 0; }
VX_EXPORT const char *__cdecl vxc_ucnv_getAlias(const char *alias, unsigned short n, UErrorCode *err) { (void)alias; (void)n; (void)err; return NULL; }
VX_EXPORT const char *__cdecl vxc_u_errorName(UErrorCode code)
{
    switch (code) {
    case U_ZERO_ERROR: return "U_ZERO_ERROR";
    case U_ILLEGAL_ARGUMENT_ERROR: return "U_ILLEGAL_ARGUMENT_ERROR";
    case U_FILE_ACCESS_ERROR: return "U_FILE_ACCESS_ERROR";
    default: return "U_ERROR";
    }
}
