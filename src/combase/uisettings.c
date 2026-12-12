/* uisettings.c - Windows.UI.ViewManagement.UISettings with IUISettings3
 * (Windows 10), for Vista, 7, 8 and 8.1.
 *
 * Qt 6 programs read the system colours through it (C++/WinRT,
 * qwindowstheme.cpp: UISettings().GetColorValue(UIColorType::Accent) and the
 * six shades, Foreground and Background for dark mode), while their window
 * plugin starts, outside any error handling. Without the class (Vista, 7) the
 * C++/WinRT activation throws and nothing catches it; Windows 8's own class has
 * only IUISettings, and Qt 6.9 then calls GetColorValue through a NULL
 * pointer. Either way the program ends before its first window (Flameshot 15,
 * Qt 6.9.3, on 7 and 8.1, 2026-12-11).
 *
 * What it answers, from what these Windows have:
 *   IUISettings     the same system values Windows 8's class reports
 *                   (GetSystemMetrics, SystemParametersInfo, GetSysColor)
 *   GetColorValue   Background, Foreground: the window and window-text colours
 *                   (so a high-contrast black scheme reads as dark, as it is).
 *                   Accent: DWM's accent colour as Qt itself reads it
 *                   (HKCU\Software\Microsoft\Windows\DWM "AccentColor",
 *                   0xAABBGGRR), else DWM's colorization colour (Vista and
 *                   later, with Aero), else the selection colour. Its shades:
 *                   what Qt computes itself when it has no UISettings
 *                   (QColor::lighter(120) and darker(120), one after another),
 *                   so a program gets the palette Qt would make anyway.
 *                   Complement: "not supported" on Windows 10 too (Microsoft
 *                   Learn, UIColorType): E_INVALIDARG, as for unknown values.
 *   ColorValuesChanged  accepted, never raised (the handler is not kept).
 * Not IUISettings2 and later (text scale, auto-hiding scroll bars...):
 * E_NOINTERFACE, which callers of a Windows 10 class must handle.
 *
 * In VistaExt's combase on Vista and 7, in olevx on Windows 8 and 8.1 (before
 * Windows' own class there, for RoGetActivationFactory and RoActivateInstance). One object for the process, never freed.
 * Interfaces and the order of their methods: Wine's
 * windows.ui.viewmanagement.idl; Color {A, R, G, B}: windows.ui.idl. */
#include "../common/vx.h"
#include <objbase.h>

#ifndef SPI_GETMESSAGEDURATION
#define SPI_GETMESSAGEDURATION 0x2016       /* winuser.h of the Windows SDK (Vista and later); Wine's lacks it */
#endif

typedef void *HSTR;
typedef struct { BYTE a, r, g, b; } wincolor;            /* Windows.UI.Color */
typedef struct { float w, h; } winsize;                  /* Windows.Foundation.Size */

static const GUID iid_inspectable = { 0xAF86E2E0, 0xB12D, 0x4C6A, { 0x9C, 0x5A, 0xD7, 0xAA, 0x65, 0x10, 0x1E, 0x90 } },
    iid_agile = { 0x94EA2B94, 0xE9CC, 0x49E0, { 0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90 } },
    iid_factory = { 0x00000035, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } },
    iid_settings = { 0x85361600, 0x1C63, 0x4627, { 0xBC, 0xB1, 0x3A, 0x89, 0xE0, 0xBC, 0x9C, 0x55 } },
    iid_settings3 = { 0x03021BE4, 0x5254, 0x4781, { 0x81, 0x94, 0x51, 0x68, 0xF7, 0xD0, 0x6D, 0x7B } };

/* the object: IUISettings (its identity) and IUISettings3 */
typedef struct { const void *const *vt; const void *const *vt3; } settings;
extern const void *const vt_settings[19], *const vt_settings3[9];
static settings g_obj = { vt_settings, vt_settings3 };

static HRESULT obj_query(REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
        IsEqualIID(iid, &iid_settings)) *out = &g_obj.vt;
    else if (IsEqualIID(iid, &iid_settings3)) *out = &g_obj.vt3;
    else { *out = NULL; return E_NOINTERFACE; }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE s_query(void *i, REFIID iid, void **out) { return obj_query(iid, out); }
static ULONG STDMETHODCALLTYPE s_refs(void *i) { return 2; }
static HRESULT STDMETHODCALLTYPE s_iids(void *i, ULONG *n, GUID **list)
{
    if (!n || !list) return E_POINTER;
    *n = 0;
    if (!(*list = (GUID *)CoTaskMemAlloc(2 * sizeof(GUID)))) return E_OUTOFMEMORY;
    (*list)[0] = iid_settings;
    (*list)[1] = iid_settings3;
    *n = 2;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE s_name(void *i, HSTR *s) { if (!s) return E_POINTER; *s = NULL; return S_OK; }   /* (NULL: the empty string) */
static HRESULT STDMETHODCALLTYPE s_trust(void *i, int *t) { if (!t) return E_POINTER; *t = 0; return S_OK; }      /* BaseTrust */

/* ---- IUISettings ---- */
static HRESULT size_of(winsize *v, int cx, int cy)
{
    if (!v) return E_POINTER;
    v->w = (float)GetSystemMetrics(cx);
    v->h = (float)GetSystemMetrics(cy);
    return S_OK;
}
static HRESULT spi_uint(UINT32 *v, UINT what, UINT32 dflt)
{
    UINT x = 0;
    if (!v) return E_POINTER;
    *v = SystemParametersInfoW(what, 0, &x, 0) ? x : dflt;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE s_hand(void *i, int *v)
{
    BOOL right = FALSE;
    if (!v) return E_POINTER;
    /* menus open to the left of the pen: a right-handed user (Tablet PC settings) */
    SystemParametersInfoW(SPI_GETMENUDROPALIGNMENT, 0, &right, 0);
    *v = right ? 1 : 0;                                  /* RightHanded : LeftHanded */
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE s_cursor(void *i, winsize *v) { return size_of(v, SM_CXCURSOR, SM_CYCURSOR); }
static HRESULT STDMETHODCALLTYPE s_sbsize(void *i, winsize *v) { return size_of(v, SM_CXVSCROLL, SM_CYHSCROLL); }
static HRESULT STDMETHODCALLTYPE s_sbarrow(void *i, winsize *v) { return size_of(v, SM_CXHSCROLL, SM_CYVSCROLL); }
static HRESULT STDMETHODCALLTYPE s_sbthumb(void *i, winsize *v) { return size_of(v, SM_CXHTHUMB, SM_CYVTHUMB); }
static HRESULT STDMETHODCALLTYPE s_msgtime(void *i, UINT32 *v) { return spi_uint(v, SPI_GETMESSAGEDURATION, 5); }
static HRESULT STDMETHODCALLTYPE s_anim(void *i, BYTE *v)
{
    BOOL on = TRUE;
    if (!v) return E_POINTER;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
    *v = on ? 1 : 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE s_caretbrowse(void *i, BYTE *v) { if (!v) return E_POINTER; *v = 0; return S_OK; }   /* (a browser's own setting) */
static HRESULT STDMETHODCALLTYPE s_caretblink(void *i, UINT32 *v) { if (!v) return E_POINTER; *v = GetCaretBlinkTime(); return S_OK; }
static HRESULT STDMETHODCALLTYPE s_caretwidth(void *i, UINT32 *v) { return spi_uint(v, SPI_GETCARETWIDTH, 1); }
static HRESULT STDMETHODCALLTYPE s_dblclick(void *i, UINT32 *v) { if (!v) return E_POINTER; *v = GetDoubleClickTime(); return S_OK; }
static HRESULT STDMETHODCALLTYPE s_hover(void *i, UINT32 *v) { return spi_uint(v, SPI_GETMOUSEHOVERTIME, 400); }

static wincolor from_ref(COLORREF c)
{
    wincolor w;
    w.a = 255; w.r = GetRValue(c); w.g = GetGValue(c); w.b = GetBValue(c);
    return w;
}

/* DWM's accent (8 and later write it), else its colorization colour, else the selection colour */
static wincolor accent(void)
{
    DWORD v = 0, cb = sizeof(v), type = 0;
    HKEY k;
    if (!RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", 0, KEY_QUERY_VALUE, &k)) {
        LONG r = RegQueryValueExW(k, L"AccentColor", NULL, &type, (BYTE *)&v, &cb);
        RegCloseKey(k);
        if (!r && type == REG_DWORD && cb == sizeof(v)) return from_ref(v & 0xFFFFFF);   /* 0xAABBGGRR */
    }
    {
        WCHAR p[MAX_PATH];
        UINT n = GetSystemDirectoryW(p, MAX_PATH);
        HMODULE dwm;
        HRESULT (WINAPI *color)(DWORD *, BOOL *) = NULL;
        BOOL (WINAPI *composing)(BOOL *) = NULL;
        BOOL on = FALSE, opaque;
        if (n && n < MAX_PATH - 12) {
            vx_wcscatn(p, L"\\dwmapi.dll", MAX_PATH);
            if ((dwm = LoadLibraryW(p))) {
                color = (HRESULT (WINAPI *)(DWORD *, BOOL *))(void *)GetProcAddress(dwm, "DwmGetColorizationColor");
                composing = (BOOL (WINAPI *)(BOOL *))(void *)GetProcAddress(dwm, "DwmIsCompositionEnabled");
                /* (dwmapi stays loaded: Windows' own UI keeps it in every process anyway) */
                if (color && composing && SUCCEEDED(((HRESULT (WINAPI *)(BOOL *))composing)(&on)) && on &&
                    SUCCEEDED(color(&v, &opaque))) {
                    wincolor w;
                    w.a = 255; w.r = (BYTE)(v >> 16); w.g = (BYTE)(v >> 8); w.b = (BYTE)v;   /* 0xAARRGGBB */
                    return w;
                }
            }
        }
    }
    return from_ref(GetSysColor(COLOR_HIGHLIGHT));
}

/* QColor::lighter / darker: in HSV, the value times f/100 (lighter: a value
 * past 255 takes saturation away instead), the hue kept */
static void to_hsv(wincolor c, int *h, int *s, int *v)
{
    int mx = c.r > c.g ? (c.r > c.b ? c.r : c.b) : (c.g > c.b ? c.g : c.b);
    int mn = c.r < c.g ? (c.r < c.b ? c.r : c.b) : (c.g < c.b ? c.g : c.b);
    int d = mx - mn;
    *v = mx;
    *s = mx ? d * 255 / mx : 0;
    if (!d) { *h = -1; return; }
    if (mx == c.r) *h = (60 * (c.g - c.b) / d + 360) % 360;
    else if (mx == c.g) *h = 60 * (c.b - c.r) / d + 120;
    else *h = 60 * (c.r - c.g) / d + 240;
}
static wincolor from_hsv(int h, int s, int v)
{
    wincolor w;
    int f, p, q, t;
    w.a = 255;
    if (h < 0 || !s) { w.r = w.g = w.b = (BYTE)v; return w; }
    f = (h % 60) * 255 / 60;
    p = v * (255 - s) / 255;
    q = v * (255 - s * f / 255) / 255;
    t = v * (255 - s * (255 - f) / 255) / 255;
    switch (h / 60) {
    case 0: w.r = (BYTE)v; w.g = (BYTE)t; w.b = (BYTE)p; break;
    case 1: w.r = (BYTE)q; w.g = (BYTE)v; w.b = (BYTE)p; break;
    case 2: w.r = (BYTE)p; w.g = (BYTE)v; w.b = (BYTE)t; break;
    case 3: w.r = (BYTE)p; w.g = (BYTE)q; w.b = (BYTE)v; break;
    case 4: w.r = (BYTE)t; w.g = (BYTE)p; w.b = (BYTE)v; break;
    default: w.r = (BYTE)v; w.g = (BYTE)p; w.b = (BYTE)q; break;
    }
    return w;
}
static wincolor shade(wincolor c, int steps)             /* > 0: lighter(120) that often; < 0: darker(120) */
{
    int h, s, v;
    if (!steps) return c;                                /* the accent itself, exactly */
    to_hsv(c, &h, &s, &v);
    for (; steps > 0; steps--) {
        v = v * 120 / 100;
        if (v > 255) { s -= v - 255; if (s < 0) s = 0; v = 255; }
    }
    for (; steps < 0; steps++) v = v * 100 / 120;
    return from_hsv(h, s, v);
}

static HRESULT STDMETHODCALLTYPE s_element(void *i, int element, wincolor *out)
{
    static const signed char sys[13] = { COLOR_ACTIVECAPTION, COLOR_BACKGROUND, COLOR_BTNFACE, COLOR_BTNTEXT, COLOR_CAPTIONTEXT,
                                         COLOR_GRAYTEXT, COLOR_HIGHLIGHT, COLOR_HIGHLIGHTTEXT, COLOR_HOTLIGHT, COLOR_INACTIVECAPTION,
                                         COLOR_INACTIVECAPTIONTEXT, COLOR_WINDOW, COLOR_WINDOWTEXT };
    if (!out) return E_POINTER;
    if (element >= 0 && element < 13) { *out = from_ref(GetSysColor(sys[element])); return S_OK; }
    if (element == 1000) { *out = accent(); return S_OK; }                  /* AccentColor */
    return E_INVALIDARG;            /* the Windows 10 text/non-text levels: not made up here */
}

/* ---- IUISettings3 (its this: the second pointer of the object) ---- */
static HRESULT STDMETHODCALLTYPE s3_color(void *i, int type, wincolor *out)
{
    if (!out) return E_POINTER;
    switch (type) {
    case 0: *out = from_ref(GetSysColor(COLOR_WINDOW)); return S_OK;        /* Background */
    case 1: *out = from_ref(GetSysColor(COLOR_WINDOWTEXT)); return S_OK;    /* Foreground */
    case 2: case 3: case 4: case 5: case 6: case 7: case 8:                  /* AccentDark3 ... Accent ... AccentLight3 */
        *out = shade(accent(), type - 5);
        return S_OK;
    }
    return E_INVALIDARG;                                                     /* Complement, unknown */
}
static volatile LONG g_token;
static HRESULT STDMETHODCALLTYPE s3_add(void *i, void *handler, INT64 *token)
{
    if (!handler || !token) return E_INVALIDARG;
    *token = InterlockedIncrement(&g_token);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE s3_remove(void *i, INT64 token) { return S_OK; }

const void *const vt_settings[19] = {
    (void *)s_query, (void *)s_refs, (void *)s_refs, (void *)s_iids, (void *)s_name, (void *)s_trust,
    (void *)s_hand, (void *)s_cursor, (void *)s_sbsize, (void *)s_sbarrow, (void *)s_sbthumb,
    (void *)s_msgtime, (void *)s_anim, (void *)s_caretbrowse, (void *)s_caretblink, (void *)s_caretwidth,
    (void *)s_dblclick, (void *)s_hover, (void *)s_element
};
const void *const vt_settings3[9] = {
    (void *)s_query, (void *)s_refs, (void *)s_refs, (void *)s_iids, (void *)s_name, (void *)s_trust,
    (void *)s3_color, (void *)s3_add, (void *)s3_remove
};

/* ---- the class factory (IActivationFactory) ---- */
typedef struct { const void *const *vt; } factory;
static HRESULT STDMETHODCALLTYPE f_query(factory *f, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
           IsEqualIID(iid, &iid_factory) ? f : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}
static HRESULT STDMETHODCALLTYPE f_iids(factory *f, ULONG *n, GUID **list)
{
    if (!n || !list) return E_POINTER;
    *n = 0; *list = NULL;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE f_activate(factory *f, void **out) { return obj_query(&iid_inspectable, out); }
static const void *const vt_factory[7] = {
    (void *)f_query, (void *)s_refs, (void *)s_refs, (void *)f_iids, (void *)s_name, (void *)s_trust, (void *)f_activate
};
static factory g_factory = { vt_factory };

static BOOL is_class(const WCHAR *cls, UINT32 n)
{
    static const WCHAR name[] = L"Windows.UI.ViewManagement.UISettings";
    return cls && n == sizeof(name) / sizeof(WCHAR) - 1 && !vx_wcsicmp(cls, name);
}

/* RoGetActivationFactory: REGDB_E_CLASSNOTREG for any other class */
HRESULT uisettings_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out)
{
    if (!is_class(cls, n)) return REGDB_E_CLASSNOTREG;
    VX_TRACE("Windows Runtime: UISettings, with Windows 10's colour values");
    return f_query(&g_factory, iid, out);
}

/* RoActivateInstance */
HRESULT uisettings_make(const WCHAR *cls, UINT32 n, void **out)
{
    if (!is_class(cls, n)) return REGDB_E_CLASSNOTREG;
    VX_TRACE("Windows Runtime: a UISettings");
    return obj_query(&iid_inspectable, out);
}
