/* gdivx.dll - gdi32 companion for Windows Vista and 7. Added, from Windows 8:
 *
 *   D3DKMTOpenAdapterFromLuid   a graphics card's kernel handle from its LUID
 *   D3DKMTEnumAdapters          every graphics card (at most 16), opened
 *
 * Discord's voice module imports the first and does not load without it.
 * Vista and 7 have the same handles, but give them out by display name
 * (D3DKMTOpenAdapterFromGdiDisplayName, which also says the card's LUID and
 * which of its outputs that is). So both go through the display names.
 * A card whose driver is not a Vista one (XPDM) has no such handle: those
 * names fail with STATUS_INVALID_PARAMETER and are passed over.
 * Microsoft Learn: d3dkmthk.h, the three functions and their structures.
 * Everything else is forwarded to gdi32. */
#include "../common/vx.h"
#include "../common/fontalias.h"

typedef UINT kmt_handle;
typedef struct { WCHAR DeviceName[32]; kmt_handle hAdapter; LUID AdapterLuid; UINT VidPnSourceId; } kmt_by_name;
typedef struct { LUID AdapterLuid; kmt_handle hAdapter; } kmt_by_luid;
typedef struct { kmt_handle hAdapter; } kmt_close;
typedef struct { kmt_handle hAdapter; LUID AdapterLuid; ULONG NumOfSources; BOOL bPrecisePresentRegionsPreferred; } kmt_info;
#define MAX_CARDS 16
typedef struct { ULONG NumAdapters; kmt_info Adapters[MAX_CARDS]; } kmt_enum;

LONG WINAPI D3DKMTOpenAdapterFromGdiDisplayName(kmt_by_name *);
LONG WINAPI D3DKMTCloseAdapter(const kmt_close *);

#define VX_STATUS_INVALID_PARAMETER ((LONG)0xC000000DL)

static void close_card(kmt_handle h)
{
    kmt_close c;
    c.hAdapter = h;
    D3DKMTCloseAdapter(&c);
}

/* The next display name that a card with a kernel handle stands behind,
 * opened (*i: where to go on). FALSE: no more. */
static BOOL next_output(DWORD *i, kmt_by_name *o)
{
    DISPLAY_DEVICEW d;
    for (;;) {
        ZeroMemory(&d, sizeof(d));
        d.cb = sizeof(d);
        if (!EnumDisplayDevicesW(NULL, (*i)++, &d, 0)) return FALSE;
        if (d.StateFlags & DISPLAY_DEVICE_MIRRORING_DRIVER) continue;
        ZeroMemory(o, sizeof(*o));
        vx_wcscpyn(o->DeviceName, d.DeviceName, 32);
        if (D3DKMTOpenAdapterFromGdiDisplayName(o) >= 0) return TRUE;
    }
}

static BOOL same_luid(const LUID *a, const LUID *b) { return a->LowPart == b->LowPart && a->HighPart == b->HighPart; }

#if VX_OS < 602
VX_EXPORT LONG WINAPI vx_D3DKMTOpenAdapterFromLuid(kmt_by_luid *a)
{
    kmt_by_name o;
    DWORD i = 0;
    VX_TRACE("D3DKMTOpenAdapterFromLuid");
    if (!a) return VX_STATUS_INVALID_PARAMETER;
    while (next_output(&i, &o)) {
        if (same_luid(&o.AdapterLuid, &a->AdapterLuid)) { a->hAdapter = o.hAdapter; return 0; }
        close_card(o.hAdapter);
    }
    return VX_STATUS_INVALID_PARAMETER;
}

VX_EXPORT LONG WINAPI vx_D3DKMTEnumAdapters(kmt_enum *e)
{
    kmt_by_name o;
    DWORD i = 0;
    ULONG n = 0, k;
    UINT seen_vidpn[MAX_CARDS];
    VX_TRACE("D3DKMTEnumAdapters");
    if (!e) return VX_STATUS_INVALID_PARAMETER;
    ZeroMemory(e->Adapters, sizeof(e->Adapters));
    ZeroMemory(seen_vidpn, sizeof(seen_vidpn));
    while (next_output(&i, &o)) {
        for (k = 0; k < n && !same_luid(&e->Adapters[k].AdapterLuid, &o.AdapterLuid); k++) ;
        if (k < n || n == MAX_CARDS) {          /* another output of a card already listed */
            close_card(o.hAdapter);
            if (k < n && o.VidPnSourceId < 32 && !(seen_vidpn[k] & (1u << o.VidPnSourceId))) {
                seen_vidpn[k] |= (1u << o.VidPnSourceId);
                e->Adapters[k].NumOfSources++;
            } else if (k < n && o.VidPnSourceId >= 32) {
                e->Adapters[k].NumOfSources++;
            }
            continue;
        }
        e->Adapters[n].hAdapter = o.hAdapter;
        e->Adapters[n].AdapterLuid = o.AdapterLuid;
        e->Adapters[n].NumOfSources = 1;
        if (o.VidPnSourceId < 32) seen_vidpn[n] = (1u << o.VidPnSourceId);
        n++;
    }
    e->NumAdapters = n;
    return 0;
}
#endif

/* D3DKMT_ENUMADAPTERS2 (Windows 10 1507): dynamic-length adapter array.
 * D3DKMT_ADAPTERINFO2 has { hAdapter, AdapterLuid, NumOfSources, bPrecisePresentRegionsPreferred }
 * (identical layout to kmt_info). */
typedef struct { ULONG NumAdapters; kmt_info *pAdapters; } kmt_enum2;

VX_EXPORT LONG WINAPI vx_D3DKMTEnumAdapters2(kmt_enum2 *e)
{
    kmt_by_name o;
    DWORD i = 0;
    kmt_info tmp[MAX_CARDS];
    UINT seen_vidpn[MAX_CARDS];
    ULONG n = 0, k, copy_n;
    VX_TRACE("D3DKMTEnumAdapters2");
    if (!e) return VX_STATUS_INVALID_PARAMETER;
    ZeroMemory(tmp, sizeof(tmp));
    ZeroMemory(seen_vidpn, sizeof(seen_vidpn));
    while (next_output(&i, &o)) {
        for (k = 0; k < n && !same_luid(&tmp[k].AdapterLuid, &o.AdapterLuid); k++) ;
        if (k < n || n == MAX_CARDS) {
            close_card(o.hAdapter);
            if (k < n && o.VidPnSourceId < 32 && !(seen_vidpn[k] & (1u << o.VidPnSourceId))) {
                seen_vidpn[k] |= (1u << o.VidPnSourceId);
                tmp[k].NumOfSources++;
            } else if (k < n && o.VidPnSourceId >= 32) {
                tmp[k].NumOfSources++;
            }
            continue;
        }
        tmp[n].hAdapter = o.hAdapter;
        tmp[n].AdapterLuid = o.AdapterLuid;
        tmp[n].NumOfSources = 1;
        if (o.VidPnSourceId < 32) seen_vidpn[n] = (1u << o.VidPnSourceId);
        n++;
    }
    if (!e->pAdapters) {
        for (k = 0; k < n; k++) close_card(tmp[k].hAdapter);
        e->NumAdapters = n;
        return 0;
    }
    if (e->NumAdapters < n) {
        for (k = 0; k < n; k++) close_card(tmp[k].hAdapter);
        e->NumAdapters = n;
        return (LONG)0xC0000023L; /* STATUS_BUFFER_TOO_SMALL */
    }
    copy_n = n;
    for (k = 0; k < copy_n; k++) e->pAdapters[k] = tmp[k];
    e->NumAdapters = copy_n;
    return 0;
}

/* D3DKMTGetMultiPlaneOverlayCaps (Windows 8.1): how many overlay planes a
 * card's output has. Chromium asks before it shows video on one; Discord's
 * video-codec-probe.exe imports it. These Windows have no overlay planes
 * (their drivers are WDDM 1.0 to 1.2): STATUS_NOT_SUPPORTED, which Chromium
 * takes as "none". Windows 8.1 (the Windows 8 build runs there too) answers
 * itself. */
VX_EXPORT LONG WINAPI vx_D3DKMTGetMultiPlaneOverlayCaps(void *caps)
{
    VX_TRACE("D3DKMTGetMultiPlaneOverlayCaps");
#if VX_OS >= 602
    {
        static LONG (WINAPI *own)(void *);
        static LONG looked;
        if (!looked) {
            own = (LONG (WINAPI *)(void *))(void *)GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "D3DKMTGetMultiPlaneOverlayCaps");
            looked = 1;
        }
        if (own) return own(caps);
    }
#endif
    if (!caps) return VX_STATUS_INVALID_PARAMETER;
    return (LONG)0xC00000BBL;                       /* STATUS_NOT_SUPPORTED */
}

/* ---- GDI font family aliasing for Win10/11 fonts missing on Vista/7/8 ---- */
static SRWLOCK g_font_cache_lock = SRWLOCK_INIT;
static const WCHAR *g_font_resolved[sizeof(g_vx_font_aliases) / sizeof(g_vx_font_aliases[0])];
static BYTE g_font_checked[sizeof(g_vx_font_aliases) / sizeof(g_vx_font_aliases[0])];

static int CALLBACK font_enum_cb(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type, LPARAM lp)
{
    *(BOOL *)lp = TRUE;
    return 0;
}

static BOOL gdi_font_exists(HDC hdc, const WCHAR *name)
{
    LOGFONTW lf;
    BOOL found = FALSE;
    ZeroMemory(&lf, sizeof(lf));
    lf.lfCharSet = DEFAULT_CHARSET;
    vx_wcscpyn(lf.lfFaceName, name, LF_FACESIZE);
    EnumFontFamiliesExW(hdc, &lf, (FONTENUMPROCW)font_enum_cb, (LPARAM)&found, 0);
    return found;
}

static const WCHAR *resolve_gdi_font(const WCHAR *face)
{
    const vx_font_alias_entry *al = vx_find_font_alias(face);
    UINT idx;
    const WCHAR *res;
    if (!al) return face;
    idx = (UINT)(al - g_vx_font_aliases);
    AcquireSRWLockShared(&g_font_cache_lock);
    if (g_font_checked[idx]) {
        res = g_font_resolved[idx];
        ReleaseSRWLockShared(&g_font_cache_lock);
        return res ? res : face;
    }
    ReleaseSRWLockShared(&g_font_cache_lock);

    AcquireSRWLockExclusive(&g_font_cache_lock);
    if (!g_font_checked[idx]) {
        HDC hdc = GetDC(NULL);
        const WCHAR *picked = NULL;
        if (hdc) {
            if (gdi_font_exists(hdc, al->want)) picked = al->want;
            else if (al->fallback1 && gdi_font_exists(hdc, al->fallback1)) picked = al->fallback1;
            else if (al->fallback2 && gdi_font_exists(hdc, al->fallback2)) picked = al->fallback2;
            else picked = L"Segoe UI";
            ReleaseDC(NULL, hdc);
            g_font_resolved[idx] = picked;
            g_font_checked[idx] = 1;
        }
    }
    res = g_font_resolved[idx];
    ReleaseSRWLockExclusive(&g_font_cache_lock);
    return res ? res : face;
}

/* a program that brings its fonts: a name that had another font put in its place may be there now */
static void fonts_added(void)
{
    UINT i;
    AcquireSRWLockExclusive(&g_font_cache_lock);
    for (i = 0; i < sizeof(g_font_checked); i++)
        if (g_font_checked[i] && g_font_resolved[i] != g_vx_font_aliases[i].want) g_font_checked[i] = 0;
    ReleaseSRWLockExclusive(&g_font_cache_lock);
}
VX_EXPORT int WINAPI vx_AddFontResourceExW(LPCWSTR file, DWORD fl, PVOID res)
{
    int n = AddFontResourceExW(file, fl, res);
    if (n) fonts_added();
    return n;
}
VX_EXPORT int WINAPI vx_AddFontResourceExA(LPCSTR file, DWORD fl, PVOID res)
{
    int n = AddFontResourceExA(file, fl, res);
    if (n) fonts_added();
    return n;
}
VX_EXPORT int WINAPI vx_AddFontResourceW(LPCWSTR file)
{
    int n = AddFontResourceW(file);
    if (n) fonts_added();
    return n;
}
VX_EXPORT int WINAPI vx_AddFontResourceA(LPCSTR file)
{
    int n = AddFontResourceA(file);
    if (n) fonts_added();
    return n;
}
VX_EXPORT HANDLE WINAPI vx_AddFontMemResourceEx(PVOID font, DWORD cb, PVOID res, DWORD *n)
{
    HANDLE h = AddFontMemResourceEx(font, cb, res, n);
    if (h) fonts_added();
    return h;
}

VX_EXPORT HFONT WINAPI vx_CreateFontIndirectW(const LOGFONTW *lf)
{
    LOGFONTW copy;
    WCHAR face[LF_FACESIZE + 1];
    const WCHAR *mapped;
    if (lf && lf->lfFaceName[0]) {
        SIZE_T i;
        for (i = 0; i < LF_FACESIZE && lf->lfFaceName[i]; i++) face[i] = lf->lfFaceName[i];
        face[i] = 0;
        mapped = resolve_gdi_font(face);
        if (mapped != face && vx_wcsicmp(mapped, face)) {
            copy = *lf;
            vx_wcscpyn(copy.lfFaceName, mapped, LF_FACESIZE);
            return CreateFontIndirectW(&copy);
        }
    }
    return CreateFontIndirectW(lf);
}

VX_EXPORT HFONT WINAPI vx_CreateFontIndirectExW(const ENUMLOGFONTEXDVW *elf)
{
    ENUMLOGFONTEXDVW copy;
    WCHAR face[LF_FACESIZE + 1];
    const WCHAR *mapped;
    if (elf && elf->elfEnumLogfontEx.elfLogFont.lfFaceName[0]) {
        SIZE_T i;
        for (i = 0; i < LF_FACESIZE && elf->elfEnumLogfontEx.elfLogFont.lfFaceName[i]; i++)
            face[i] = elf->elfEnumLogfontEx.elfLogFont.lfFaceName[i];
        face[i] = 0;
        mapped = resolve_gdi_font(face);
        if (mapped != face && vx_wcsicmp(mapped, face)) {
            copy = *elf;
            vx_wcscpyn(copy.elfEnumLogfontEx.elfLogFont.lfFaceName, mapped, LF_FACESIZE);
            return CreateFontIndirectExW(&copy);
        }
    }
    return CreateFontIndirectExW(elf);
}

VX_EXPORT HFONT WINAPI vx_CreateFontW(int h, int w, int esc, int ori, int wt, DWORD it, DWORD ul, DWORD so,
                                      DWORD cs, DWORD op, DWORD cp, DWORD q, DWORD paf, LPCWSTR face)
{
    return CreateFontW(h, w, esc, ori, wt, it, ul, so, cs, op, cp, q, paf, face ? resolve_gdi_font(face) : NULL);
}

VX_EXPORT HFONT WINAPI vx_CreateFontIndirectA(const LOGFONTA *lf)
{
    LOGFONTA copy;
    char aface[LF_FACESIZE + 1];
    WCHAR wface[LF_FACESIZE + 1];
    const WCHAR *mapped;
    if (lf && lf->lfFaceName[0] && !vx_shim_off(VX_SHIM_NO_FONTALIAS)) {
        SIZE_T i;
        for (i = 0; i < LF_FACESIZE && lf->lfFaceName[i]; i++) aface[i] = lf->lfFaceName[i];
        aface[i] = 0;
        if (MultiByteToWideChar(CP_ACP, 0, aface, -1, wface, LF_FACESIZE + 1)) {
            mapped = resolve_gdi_font(wface);
            if (mapped != wface && vx_wcsicmp(mapped, wface)) {
                int r;
                copy = *lf;
                r = WideCharToMultiByte(CP_ACP, 0, mapped, -1, copy.lfFaceName, LF_FACESIZE, NULL, NULL);
                if (r > 0) {
                    copy.lfFaceName[LF_FACESIZE - 1] = 0;
                    return CreateFontIndirectA(&copy);
                }
            }
        }
    }
    return CreateFontIndirectA(lf);
}

VX_EXPORT HFONT WINAPI vx_CreateFontA(int h, int w, int esc, int ori, int wt, DWORD it, DWORD ul, DWORD so,
                                      DWORD cs, DWORD op, DWORD cp, DWORD q, DWORD paf, LPCSTR face)
{
    WCHAR wface[LF_FACESIZE];
    char aface[LF_FACESIZE];
    const WCHAR *mapped;
    if (face && face[0] && MultiByteToWideChar(CP_ACP, 0, face, -1, wface, LF_FACESIZE)) {
        mapped = resolve_gdi_font(wface);
        if (mapped != wface && vx_wcsicmp(mapped, wface) &&
            WideCharToMultiByte(CP_ACP, 0, mapped, -1, aface, LF_FACESIZE, NULL, NULL))
            return CreateFontA(h, w, esc, ori, wt, it, ul, so, cs, op, cp, q, paf, aface);
    }
    return CreateFontA(h, w, esc, ori, wt, it, ul, so, cs, op, cp, q, paf, face);
}
