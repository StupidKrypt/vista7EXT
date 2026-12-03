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
    VX_TRACE("D3DKMTEnumAdapters");
    if (!e) return VX_STATUS_INVALID_PARAMETER;
    ZeroMemory(e->Adapters, sizeof(e->Adapters));
    while (next_output(&i, &o)) {
        for (k = 0; k < n && !same_luid(&e->Adapters[k].AdapterLuid, &o.AdapterLuid); k++) ;
        if (k < n || n == MAX_CARDS) {          /* another output of a card already listed */
            close_card(o.hAdapter);
            if (k < n) e->Adapters[k].NumOfSources++;
            continue;
        }
        e->Adapters[n].hAdapter = o.hAdapter;
        e->Adapters[n].AdapterLuid = o.AdapterLuid;
        e->Adapters[n].NumOfSources = 1;
        n++;
    }
    e->NumAdapters = n;
    return 0;
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD r, LPVOID p)
{
    if (r == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        vx_pin((void *)DllMainCRTStartup);
    }
    return TRUE;
}
