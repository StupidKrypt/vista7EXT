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
    iid_async_info = { 0x00000036, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } },
    iid_async_bool = { 0xcdb5efb3, 0x5788, 0x509d, { 0x9b, 0xe1, 0x71, 0xcc, 0xb8, 0xa3, 0x36, 0x2a } },
    iid_vec_hstr = { 0x2f13c006, 0xa03a, 0x5f69, { 0xb0, 0x90, 0x75, 0xa4, 0x3e, 0x33, 0x42, 0x3e } },
    iid_settings = { 0x85361600, 0x1C63, 0x4627, { 0xBC, 0xB1, 0x3A, 0x89, 0xE0, 0xBC, 0x9C, 0x55 } },
    iid_settings2 = { 0xBAD82401, 0x2721, 0x44F9, { 0xBB, 0x91, 0x2B, 0xB2, 0x28, 0xBE, 0x44, 0x2F } },
    iid_settings3 = { 0x03021BE4, 0x5254, 0x4781, { 0x81, 0x94, 0x51, 0x68, 0xF7, 0xD0, 0x6D, 0x7B } },
    iid_settings4 = { 0x52BB3002, 0x919B, 0x4D6B, { 0x9B, 0x78, 0x8D, 0xD6, 0x6F, 0xF4, 0xB9, 0x3B } },
    iid_settings5 = { 0x5349D588, 0x0CB5, 0x5F05, { 0xBD, 0x34, 0x70, 0x6B, 0x32, 0x31, 0xF0, 0xBD } },
    iid_acc_settings = { 0xFE0E8147, 0xC4C0, 0x4562, { 0xB9, 0x62, 0x13, 0x27, 0xB5, 0x2A, 0xD5, 0xB9 } },
    iid_uiview = { 0xC63657F6, 0x8850, 0x470D, { 0x88, 0xF8, 0x45, 0x5E, 0x16, 0xEA, 0x2C, 0x26 } },
    iid_uiview_statics = { 0x595C97A5, 0xF8F6, 0x41CF, { 0xB0, 0xFB, 0xAA, 0xCD, 0xB8, 0x1F, 0xD5, 0xF6 } },
    iid_uiview_interop = { 0x3694DBF9, 0x8F68, 0x44BE, { 0x8F, 0xF5, 0x19, 0x5C, 0x98, 0xED, 0xE8, 0xA6 } },
    iid_glob_statics = { 0x01BF4326, 0xED37, 0x4E96, { 0xB0, 0xE9, 0xC1, 0x34, 0x0D, 0x1E, 0xA1, 0x58 } },
    iid_gcap_statics = { 0x2224A540, 0x5974, 0x49AA, { 0xB2, 0x32, 0x08, 0x82, 0x53, 0x6F, 0x4C, 0xB5 } },
    iid_kcred_statics = { 0x6AAC468B, 0x0EF1, 0x4CE0, { 0x82, 0x90, 0x41, 0x06, 0xDA, 0x6A, 0x63, 0xB5 } };

typedef HRESULT (WINAPI *mkstr_fn)(const WCHAR *, UINT32, HSTR *);
static mkstr_fn g_mkstr;

/* the object: IUISettings (its identity), IUISettings2, IUISettings3, IUISettings4, IUISettings5 */
typedef struct {
    const void *const *vt;
    const void *const *vt2;
    const void *const *vt3;
    const void *const *vt4;
    const void *const *vt5;
} settings;
extern const void *const vt_settings[19], *const vt_settings2[9], *const vt_settings3[9], *const vt_settings4[9], *const vt_settings5[9];
static settings g_obj = { vt_settings, vt_settings2, vt_settings3, vt_settings4, vt_settings5 };

static HRESULT obj_query(REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
        IsEqualIID(iid, &iid_settings)) *out = &g_obj.vt;
    else if (IsEqualIID(iid, &iid_settings2)) *out = &g_obj.vt2;
    else if (IsEqualIID(iid, &iid_settings3)) *out = &g_obj.vt3;
    else if (IsEqualIID(iid, &iid_settings4)) *out = &g_obj.vt4;
    else if (IsEqualIID(iid, &iid_settings5)) *out = &g_obj.vt5;
    else { *out = NULL; return E_NOINTERFACE; }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE s_query(void *i, REFIID iid, void **out) { return obj_query(iid, out); }
static ULONG STDMETHODCALLTYPE s_refs(void *i) { return 2; }
static HRESULT STDMETHODCALLTYPE s_iids(void *i, ULONG *n, GUID **list)
{
    if (!n || !list) return E_POINTER;
    *n = 0;
    if (!(*list = (GUID *)CoTaskMemAlloc(5 * sizeof(GUID)))) return E_OUTOFMEMORY;
    (*list)[0] = iid_settings;
    (*list)[1] = iid_settings2;
    (*list)[2] = iid_settings3;
    (*list)[3] = iid_settings4;
    (*list)[4] = iid_settings5;
    *n = 5;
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
    if (!v) return E_POINTER;
    *v = GetSystemMetrics(SM_SWAPBUTTON) ? 0 : 1;        /* LeftHanded=0 : RightHanded=1 */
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
        static HMODULE volatile g_dwm;
        static LONG tried;
        HMODULE dwm = g_dwm;
        HRESULT (WINAPI *color)(DWORD *, BOOL *) = NULL;
        BOOL (WINAPI *composing)(BOOL *) = NULL;
        BOOL on = FALSE, opaque;
        if (!dwm && !InterlockedCompareExchange(&tried, 1, 0)) {
            WCHAR p[MAX_PATH];
            UINT n = GetSystemDirectoryW(p, MAX_PATH);
            if (n && n < MAX_PATH - 12) {
                vx_wcscatn(p, L"\\dwmapi.dll", MAX_PATH);
                dwm = LoadLibraryW(p);
                if (dwm && InterlockedCompareExchangePointer((PVOID volatile *)&g_dwm, dwm, NULL)) {
                    FreeLibrary(dwm);
                    dwm = g_dwm;
                }
            }
        }
        dwm = g_dwm;
        if (dwm) {
            color = (HRESULT (WINAPI *)(DWORD *, BOOL *))(void *)GetProcAddress(dwm, "DwmGetColorizationColor");
            composing = (BOOL (WINAPI *)(BOOL *))(void *)GetProcAddress(dwm, "DwmIsCompositionEnabled");
            if (color && composing && SUCCEEDED(((HRESULT (WINAPI *)(BOOL *))composing)(&on)) && on &&
                SUCCEEDED(color(&v, &opaque))) {
                wincolor w;
                w.a = 255; w.r = (BYTE)(v >> 16); w.g = (BYTE)(v >> 8); w.b = (BYTE)v;   /* 0xAARRGGBB */
                return w;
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

static HRESULT STDMETHODCALLTYPE f_iids(void *f, ULONG *n, GUID **list)
{
    if (!n || !list) return E_POINTER;
    *n = 0; *list = NULL;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE s2_scale(void *i, double *v)
{
    HKEY k;
    DWORD val = 100, cb = sizeof(val);
    if (!v) return E_POINTER;
    if (!RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Accessibility", 0, KEY_QUERY_VALUE, &k)) {
        if (RegQueryValueExW(k, L"TextScaleFactor", NULL, NULL, (BYTE *)&val, &cb) || val < 100 || val > 500) val = 100;
        RegCloseKey(k);
    }
    *v = (double)val / 100.0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE s4_advfx(void *i, BYTE *v) { return s_anim(i, v); }
static HRESULT STDMETHODCALLTYPE s5_autohide(void *i, BYTE *v) { if (!v) return E_POINTER; *v = 0; return S_OK; }

const void *const vt_settings[19] = {
    (void *)s_query, (void *)s_refs, (void *)s_refs, (void *)s_iids, (void *)s_name, (void *)s_trust,
    (void *)s_hand, (void *)s_cursor, (void *)s_sbsize, (void *)s_sbarrow, (void *)s_sbthumb,
    (void *)s_msgtime, (void *)s_anim, (void *)s_caretbrowse, (void *)s_caretblink, (void *)s_caretwidth,
    (void *)s_dblclick, (void *)s_hover, (void *)s_element
};
const void *const vt_settings2[9] = {
    (void *)s_query, (void *)s_refs, (void *)s_refs, (void *)s_iids, (void *)s_name, (void *)s_trust,
    (void *)s2_scale, (void *)s3_add, (void *)s3_remove
};
const void *const vt_settings3[9] = {
    (void *)s_query, (void *)s_refs, (void *)s_refs, (void *)s_iids, (void *)s_name, (void *)s_trust,
    (void *)s3_color, (void *)s3_add, (void *)s3_remove
};
const void *const vt_settings4[9] = {
    (void *)s_query, (void *)s_refs, (void *)s_refs, (void *)s_iids, (void *)s_name, (void *)s_trust,
    (void *)s4_advfx, (void *)s3_add, (void *)s3_remove
};
const void *const vt_settings5[9] = {
    (void *)s_query, (void *)s_refs, (void *)s_refs, (void *)s_iids, (void *)s_name, (void *)s_trust,
    (void *)s5_autohide, (void *)s3_add, (void *)s3_remove
};

/* ---- Additional WinRT classes: AccessibilitySettings, UIViewSettings,
 * GlobalizationPreferences, GraphicsCaptureSession, KeyCredentialManager ---- */
static HRESULT mk_str(const WCHAR *s, HSTR *out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    return g_mkstr ? g_mkstr(s ? s : L"", s ? (UINT32)vx_wcslen(s) : 0, out) : S_OK;
}

typedef struct { const void *const *vt; } iface_obj;

/* AccessibilitySettings */
static HRESULT STDMETHODCALLTYPE acc_query(void *i, REFIID iid, void **out);
static HRESULT STDMETHODCALLTYPE acc_hc(void *i, BYTE *v)
{
    HIGHCONTRASTW hc = { sizeof(hc) };
    if (!v) return E_POINTER;
    *v = (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON)) ? 1 : 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE acc_scheme(void *i, HSTR *v)
{
    HIGHCONTRASTW hc = { sizeof(hc) };
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) &&
        (hc.dwFlags & HCF_HIGHCONTRASTON) && hc.lpszDefaultScheme)
        return mk_str(hc.lpszDefaultScheme, v);
    return mk_str(L"", v);
}
static const void *const vt_acc[10] = {
    (void *)acc_query, (void *)s_refs, (void *)s_refs, (void *)f_iids, (void *)s_name, (void *)s_trust,
    (void *)acc_hc, (void *)acc_scheme, (void *)s3_add, (void *)s3_remove
};
static iface_obj g_acc = { vt_acc };
static HRESULT STDMETHODCALLTYPE acc_query(void *i, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
           IsEqualIID(iid, &iid_acc_settings) ? &g_acc : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}
static HRESULT STDMETHODCALLTYPE acc_activate(void *f, void **out) { return acc_query(&g_acc, &iid_inspectable, out); }

/* UIViewSettings (+ Statics + Interop) */
static HRESULT STDMETHODCALLTYPE uiv_query(void *i, REFIID iid, void **out);
static HRESULT STDMETHODCALLTYPE uiv_mode(void *i, int *v) { if (!v) return E_POINTER; *v = 0; return S_OK; } /* Mouse */
static const void *const vt_uiv[7] = {
    (void *)uiv_query, (void *)s_refs, (void *)s_refs, (void *)f_iids, (void *)s_name, (void *)s_trust, (void *)uiv_mode
};
static iface_obj g_uiv = { vt_uiv };
static HRESULT STDMETHODCALLTYPE uiv_query(void *i, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
           IsEqualIID(iid, &iid_uiview) ? &g_uiv : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}
typedef struct { const void *const *vt_stat; const void *const *vt_iop; } uiv_fac_obj;
static HRESULT STDMETHODCALLTYPE uiv_stat_get(void *i, void **out) { return uiv_query(&g_uiv, &iid_uiview, out); }
static HRESULT STDMETHODCALLTYPE uiv_iop_get(void *i, HWND w, REFIID iid, void **out) { return uiv_query(&g_uiv, iid, out); }
static HRESULT STDMETHODCALLTYPE uiv_fac_q(void *i, REFIID iid, void **out);
static const void *const vt_uiv_stat[7] = {
    (void *)uiv_fac_q, (void *)s_refs, (void *)s_refs, (void *)f_iids, (void *)s_name, (void *)s_trust, (void *)uiv_stat_get
};
static const void *const vt_uiv_iop[7] = {
    (void *)uiv_fac_q, (void *)s_refs, (void *)s_refs, (void *)f_iids, (void *)s_name, (void *)s_trust, (void *)uiv_iop_get
};
static uiv_fac_obj g_uiv_fac = { vt_uiv_stat, vt_uiv_iop };
static HRESULT STDMETHODCALLTYPE uiv_fac_q(void *i, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
        IsEqualIID(iid, &iid_uiview_statics)) *out = &g_uiv_fac.vt_stat;
    else if (IsEqualIID(iid, &iid_uiview_interop)) *out = &g_uiv_fac.vt_iop;
    else { *out = NULL; return E_NOINTERFACE; }
    return S_OK;
}

/* Simple IVectorView<HSTRING> (0 or 1 item) for GlobalizationPreferences */
typedef struct { const void *const *vt; WCHAR item[85]; UINT32 count; } hvec_obj;
static HRESULT STDMETHODCALLTYPE hv_q(hvec_obj *v, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
           IsEqualIID(iid, &iid_vec_hstr) ? v : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}
static SRWLOCK g_lang_lock = SRWLOCK_INIT;
static HRESULT STDMETHODCALLTYPE hv_at(hvec_obj *v, UINT32 idx, HSTR *out)
{
    WCHAR tmp[85];
    if (idx >= v->count) return E_BOUNDS;
    AcquireSRWLockShared(&g_lang_lock);
    vx_wcscpyn(tmp, v->item, 85);
    ReleaseSRWLockShared(&g_lang_lock);
    return mk_str(tmp, out);
}
static HRESULT STDMETHODCALLTYPE hv_size(hvec_obj *v, UINT32 *n) { if (!n) return E_POINTER; *n = v->count; return S_OK; }
static HRESULT STDMETHODCALLTYPE hv_idxof(hvec_obj *v, HSTR val, UINT32 *idx, BYTE *found)
{
    if (!idx || !found) return E_POINTER;
    *idx = 0; *found = 0; return S_OK;
}
static HRESULT STDMETHODCALLTYPE hv_many(hvec_obj *v, UINT32 start, UINT32 cap, HSTR *items, UINT32 *got)
{
    if (!got) return E_POINTER;
    *got = 0;
    if (start < v->count && cap > 0 && items) {
        WCHAR tmp[85];
        HRESULT hr;
        AcquireSRWLockShared(&g_lang_lock);
        vx_wcscpyn(tmp, v->item, 85);
        ReleaseSRWLockShared(&g_lang_lock);
        hr = mk_str(tmp, &items[0]);
        if (FAILED(hr)) return hr;
        *got = 1;
    }
    return S_OK;
}
static const void *const vt_hvec[10] = {
    (void *)hv_q, (void *)s_refs, (void *)s_refs, (void *)f_iids, (void *)s_name, (void *)s_trust,
    (void *)hv_at, (void *)hv_size, (void *)hv_idxof, (void *)hv_many
};
static hvec_obj g_empty_vec = { vt_hvec, L"", 0 };
static hvec_obj g_lang_vec = { vt_hvec, L"en-US", 1 };

static HRESULT STDMETHODCALLTYPE glob_q(void *i, REFIID iid, void **out);
static HRESULT STDMETHODCALLTYPE glob_empty(void *i, void **out) { if (!out) return E_POINTER; *out = &g_empty_vec; return S_OK; }
static HRESULT STDMETHODCALLTYPE glob_langs(void *i, void **out)
{
    WCHAR loc[85];
    if (!out) return E_POINTER;
    if (GetLocaleInfoW(LOCALE_USER_DEFAULT, LOCALE_SNAME, loc, 85) && loc[0]) {
        AcquireSRWLockExclusive(&g_lang_lock);
        vx_wcscpyn(g_lang_vec.item, loc, 85);
        ReleaseSRWLockExclusive(&g_lang_lock);
    }
    *out = &g_lang_vec;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE glob_region(void *i, HSTR *out)
{
    WCHAR geo[16] = L"US";
    GEOID gid = GetUserGeoID(16 /* GEOCLASS_NATION */);
    if (gid != -1) GetGeoInfoW(gid, 4 /* GEO_ISO2 */, geo, 16, 0);
    return mk_str(geo[0] ? geo : L"US", out);
}
static HRESULT STDMETHODCALLTYPE glob_week(void *i, int *day)
{
    WCHAR d[8] = L"0";
    int n = 0;
    if (!day) return E_POINTER;
    if (GetLocaleInfoW(LOCALE_USER_DEFAULT, LOCALE_IFIRSTDAYOFWEEK, d, 8)) n = d[0] - L'0';
    *day = (n >= 0 && n <= 6) ? ((n + 1) % 7) : 0;   /* Win32 0=Mon..6=Sun -> WinRT 0=Sun..6=Sat */
    return S_OK;
}
static const void *const vt_glob[12] = {
    (void *)glob_q, (void *)s_refs, (void *)s_refs, (void *)f_iids, (void *)s_name, (void *)s_trust,
    (void *)glob_empty, (void *)glob_empty, (void *)glob_empty, (void *)glob_langs,
    (void *)glob_region, (void *)glob_week
};
static iface_obj g_glob = { vt_glob };
static HRESULT STDMETHODCALLTYPE glob_q(void *i, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
           IsEqualIID(iid, &iid_glob_statics) ? &g_glob : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}

/* GraphicsCaptureSession */
static HRESULT STDMETHODCALLTYPE gcap_q(void *i, REFIID iid, void **out);
static HRESULT STDMETHODCALLTYPE gcap_sup(void *i, BYTE *v) { if (!v) return E_POINTER; *v = 0; return S_OK; }
static const void *const vt_gcap[7] = {
    (void *)gcap_q, (void *)s_refs, (void *)s_refs, (void *)f_iids, (void *)s_name, (void *)s_trust, (void *)gcap_sup
};
static iface_obj g_gcap = { vt_gcap };
static HRESULT STDMETHODCALLTYPE gcap_q(void *i, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
           IsEqualIID(iid, &iid_gcap_statics) ? &g_gcap : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}

/* KeyCredentialManager + completed IAsyncOperation<boolean> */
typedef struct { const void *const *vt_op; const void *const *vt_info; } async_bool_obj;
static HRESULT STDMETHODCALLTYPE ab_q(void *i, REFIID iid, void **out);
static HRESULT STDMETHODCALLTYPE ab_put(void *i, void *h)
{
    if (h) {
        typedef HRESULT (STDMETHODCALLTYPE *fn)(void *, void *, int);
        fn inv = (fn)(*(void *const **)h)[3];
        if (inv) inv(h, i, 1 /* AsyncStatus::Completed */);
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ab_get_h(void *i, void **h) { if (!h) return E_POINTER; *h = NULL; return S_OK; }
static HRESULT STDMETHODCALLTYPE ab_res(void *i, BYTE *v) { if (!v) return E_POINTER; *v = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE ai_id(void *i, UINT32 *id) { if (!id) return E_POINTER; *id = 1; return S_OK; }
static HRESULT STDMETHODCALLTYPE ai_st(void *i, int *st) { if (!st) return E_POINTER; *st = 1; return S_OK; }
static HRESULT STDMETHODCALLTYPE ai_ec(void *i, HRESULT *hr) { if (!hr) return E_POINTER; *hr = S_OK; return S_OK; }
static HRESULT STDMETHODCALLTYPE ai_void(void *i) { return S_OK; }
static const void *const vt_ab_op[9] = {
    (void *)ab_q, (void *)s_refs, (void *)s_refs, (void *)f_iids, (void *)s_name, (void *)s_trust,
    (void *)ab_put, (void *)ab_get_h, (void *)ab_res
};
static const void *const vt_ab_info[11] = {
    (void *)ab_q, (void *)s_refs, (void *)s_refs, (void *)f_iids, (void *)s_name, (void *)s_trust,
    (void *)ai_id, (void *)ai_st, (void *)ai_ec, (void *)ai_void, (void *)ai_void
};
static async_bool_obj g_ab = { vt_ab_op, vt_ab_info };
static HRESULT STDMETHODCALLTYPE ab_q(void *i, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
        IsEqualIID(iid, &iid_async_bool)) *out = &g_ab.vt_op;
    else if (IsEqualIID(iid, &iid_async_info)) *out = &g_ab.vt_info;
    else { *out = NULL; return E_NOINTERFACE; }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE kc_q(void *i, REFIID iid, void **out);
static HRESULT STDMETHODCALLTYPE kc_sup(void *i, void **op) { return ab_q(&g_ab, &iid_async_bool, op); }
static HRESULT STDMETHODCALLTYPE kc_un1(void *i, void **op) { if (op) *op = NULL; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE kc_un2(void *i, HSTR n, void **op) { if (op) *op = NULL; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE kc_un3(void *i, HSTR n, int opt, void **op) { if (op) *op = NULL; return E_NOTIMPL; }
static const void *const vt_kc[11] = {
    (void *)kc_q, (void *)s_refs, (void *)s_refs, (void *)f_iids, (void *)s_name, (void *)s_trust,
    (void *)kc_sup, (void *)kc_un1, (void *)kc_un3, (void *)kc_un2, (void *)kc_un2
};
static iface_obj g_kc = { vt_kc };
static HRESULT STDMETHODCALLTYPE kc_q(void *i, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
           IsEqualIID(iid, &iid_kcred_statics) ? &g_kc : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}

/* ---- generic activation factory helpers ------------------------------------- */
static HRESULT STDMETHODCALLTYPE f_query(void *f, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
           IsEqualIID(iid, &iid_factory) ? f : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}
static HRESULT STDMETHODCALLTYPE f_activate(void *f, void **out) { return obj_query(&iid_inspectable, out); }
static const void *const vt_factory[7] = {
    (void *)f_query, (void *)s_refs, (void *)s_refs, (void *)f_iids, (void *)s_name, (void *)s_trust, (void *)f_activate
};
static const void *const vt_acc_factory[7] = {
    (void *)f_query, (void *)s_refs, (void *)s_refs, (void *)f_iids, (void *)s_name, (void *)s_trust, (void *)acc_activate
};
static iface_obj g_factory = { vt_factory };
static iface_obj g_acc_factory = { vt_acc_factory };

static BOOL eq_cls(const WCHAR *cls, UINT32 n, const WCHAR *want, SIZE_T want_cch)
{
    return cls && n == want_cch && !vx_wcsicmp(cls, want);
}

/* RoGetActivationFactory: REGDB_E_CLASSNOTREG for any other class */
HRESULT uisettings_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out, void *mkstr)
{
    if (mkstr) g_mkstr = (mkstr_fn)mkstr;
    if (eq_cls(cls, n, L"Windows.UI.ViewManagement.UISettings", 36)) {
        VX_TRACE("Windows Runtime: UISettings, with Windows 10's colour values");
        return f_query(&g_factory, iid, out);
    }
    if (eq_cls(cls, n, L"Windows.UI.ViewManagement.AccessibilitySettings", 47)) {
        return IsEqualIID(iid, &iid_factory) || IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) ||
               IsEqualIID(iid, &iid_agile) ? f_query(&g_acc_factory, iid, out) : E_NOINTERFACE;
    }
    if (eq_cls(cls, n, L"Windows.UI.ViewManagement.UIViewSettings", 40))
        return uiv_fac_q(&g_uiv_fac, iid, out);
    if (eq_cls(cls, n, L"Windows.System.UserProfile.GlobalizationPreferences", 51))
        return glob_q(&g_glob, iid, out);
    if (eq_cls(cls, n, L"Windows.Graphics.Capture.GraphicsCaptureSession", 47))
        return gcap_q(&g_gcap, iid, out);
    if (eq_cls(cls, n, L"Windows.Security.Credentials.KeyCredentialManager", 49))
        return kc_q(&g_kc, iid, out);
    return REGDB_E_CLASSNOTREG;
}

/* RoActivateInstance */
HRESULT uisettings_make(const WCHAR *cls, UINT32 n, void **out)
{
    if (eq_cls(cls, n, L"Windows.UI.ViewManagement.UISettings", 36)) {
        VX_TRACE("Windows Runtime: a UISettings");
        return obj_query(&iid_inspectable, out);
    }
    if (eq_cls(cls, n, L"Windows.UI.ViewManagement.AccessibilitySettings", 47))
        return acc_query(&g_acc, &iid_inspectable, out);
    if (eq_cls(cls, n, L"Windows.UI.ViewManagement.UIViewSettings", 40))
        return uiv_query(&g_uiv, &iid_inspectable, out);
    return REGDB_E_CLASSNOTREG;
}
