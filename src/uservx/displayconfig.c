/* uservx - the display configuration (Windows 7), for Vista.
 *
 * Programs ask it for the monitors' names, exact refresh rates and which
 * card a monitor hangs on (Qt 6, SDL 3, players, games). Vista knows all of
 * that in other places, and only the answers are put together here:
 *   which outputs are in use, position, size, rate   EnumDisplayDevices, EnumDisplaySettingsEx
 *   the card's LUID and the output's number on it    D3DKMTOpenAdapterFromGdiDisplayName (Vista's gdi32)
 *   the monitor's name, maker and best mode          its EDID, which Windows keeps in the registry
 * What Vista does not tell is said to be unknown: the connector is
 * DISPLAYCONFIG_OUTPUT_TECHNOLOGY_OTHER, the signal has no pixel clock.
 * Only outputs in use are listed, for QDC_ALL_PATHS too (Windows 7 also lists the
 * ones that could be used). Changing the configuration stays refused:
 * ChangeDisplaySettingsEx does that on Vista.
 * Results and errors as Microsoft Learn describes them and Windows 7 gives them
 * (tests/backport/t_user.c runs on both). */
#include "../common/vx.h"

#if VX_OS < 601
#define MAX_OUT 16

typedef struct {
    WCHAR gdi[32];              /* \\.\DISPLAY1 */
    WCHAR card[128];            /* the card's device path */
    WCHAR monitor[128];         /* the monitor's device path */
    LUID luid;
    UINT32 source, target;
    DEVMODEW mode;
} output;

typedef struct { WCHAR DeviceName[32]; UINT hAdapter; LUID AdapterLuid; UINT VidPnSourceId; } kmt_open;
typedef struct { UINT hAdapter; } kmt_close;

/* FALSE: an old (XPDM) driver, which has no such thing. Windows 7 refuses all of
 * these functions there (ERROR_NOT_SUPPORTED; seen with its standard VGA driver). */
static BOOL card_of(output *o)
{
    static LONG (WINAPI *p_open)(kmt_open *);
    static LONG (WINAPI *p_close)(const kmt_close *);
    kmt_open k;
    kmt_close c;
    if (!p_open) {
        HMODULE g = GetModuleHandleW(L"gdi32.dll");
        p_close = (void *)GetProcAddress(g, "D3DKMTCloseAdapter");
        p_open = (void *)GetProcAddress(g, "D3DKMTOpenAdapterFromGdiDisplayName");
    }
    vx_memset(&k, 0, sizeof(k));
    vx_wcscpyn(k.DeviceName, o->gdi, 32);
    if (!p_open || !p_close || p_open(&k) < 0) return FALSE;
    o->luid = k.AdapterLuid;
    o->source = k.VidPnSourceId;
    c.hAdapter = k.hAdapter;
    p_close(&c);
    return TRUE;
}

/* one entry per monitor in use; two monitors showing the same are two entries with one source */
static DWORD find_outputs(output *out)
{
    DISPLAY_DEVICEW d, m;
    DWORD i, j, n = 0;
    for (i = 0; n < MAX_OUT; i++) {
        output o;
        DWORD first = n;
        vx_memset(&d, 0, sizeof(d));
        d.cb = sizeof(d);
        if (!EnumDisplayDevicesW(NULL, i, &d, 0)) break;
        if (!(d.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) || (d.StateFlags & DISPLAY_DEVICE_MIRRORING_DRIVER)) continue;
        vx_memset(&o, 0, sizeof(o));
        vx_wcscpyn(o.gdi, d.DeviceName, 32);
        o.mode.dmSize = sizeof(o.mode);
        if (!EnumDisplaySettingsExW(o.gdi, ENUM_CURRENT_SETTINGS, &o.mode, 0)) continue;
        if (!card_of(&o)) continue;
        vx_memset(&m, 0, sizeof(m));
        m.cb = sizeof(m);
        if (EnumDisplayDevicesW(NULL, i, &m, 1 /* EDD_GET_DEVICE_INTERFACE_NAME */)) vx_wcscpyn(o.card, m.DeviceID, 128);
        for (j = 0; n < MAX_OUT; j++) {
            vx_memset(&m, 0, sizeof(m));
            m.cb = sizeof(m);
            if (!EnumDisplayDevicesW(o.gdi, j, &m, 1)) break;
            if (!(m.StateFlags & DISPLAY_DEVICE_ACTIVE)) continue;
            out[n] = o;
            vx_wcscpyn(out[n].monitor, m.DeviceID, 128);
            out[n].target = (o.source << 8) | j;
            n++;
        }
        if (n == first && n < MAX_OUT) {        /* a driver that names no monitor still shows a picture */
            out[n] = o;
            out[n].target = o.source << 8;
            n++;
        }
    }
    return n;
}

/* 0, or the error; the caller frees *o */
static LONG outputs(output **o, DWORD *n)
{
    if (!(*o = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, MAX_OUT * sizeof(output)))) return ERROR_NOT_ENOUGH_MEMORY;
    if ((*n = find_outputs(*o))) return ERROR_SUCCESS;
    HeapFree(GetProcessHeap(), 0, *o);
    return ERROR_NOT_SUPPORTED;
}

static void rate_of(DWORD hz, DISPLAYCONFIG_RATIONAL *r)
{
    if (hz <= 1) hz = 60;                       /* 0 and 1: "the hardware's default" */
    switch (hz) {                               /* GDI cuts the video rates (59.94...) down */
    case 23: case 29: case 59: case 119: case 143: case 239:
        r->Numerator = (hz + 1) * 1000; r->Denominator = 1001; break;
    default:
        r->Numerator = hz; r->Denominator = 1;
    }
}

static BOOL same_source(const output *a, const output *b)
{
    return a->luid.LowPart == b->luid.LowPart && a->luid.HighPart == b->luid.HighPart && a->source == b->source;
}

/* QDC_ALL_PATHS, QDC_ONLY_ACTIVE_PATHS or QDC_DATABASE_CURRENT, exactly one */
static BOOL good_flags(UINT32 f) { return f == QDC_ALL_PATHS || f == QDC_ONLY_ACTIVE_PATHS || f == QDC_DATABASE_CURRENT; }

static UINT32 mode_count(const output *o, DWORD n)
{
    UINT32 modes = n;
    DWORD i, k;
    for (i = 0; i < n; i++) {
        for (k = 0; k < i && !same_source(&o[k], &o[i]); k++) ;
        if (k == i) modes++;
    }
    return modes;
}

VX_EXPORT LONG WINAPI vx_GetDisplayConfigBufferSizes(UINT32 f, UINT32 *np, UINT32 *nm)
{
    output *o;
    DWORD n;
    LONG err;
    VX_TRACE("GetDisplayConfigBufferSizes");
    if (!np || !nm || !good_flags(f)) return ERROR_INVALID_PARAMETER;
    if ((err = outputs(&o, &n))) return err;
    *np = n;
    *nm = mode_count(o, n);
    HeapFree(GetProcessHeap(), 0, o);
    return ERROR_SUCCESS;
}

VX_EXPORT LONG WINAPI vx_QueryDisplayConfig(UINT32 f, UINT32 *np, DISPLAYCONFIG_PATH_INFO *p, UINT32 *nm, DISPLAYCONFIG_MODE_INFO *m,
                                            DISPLAYCONFIG_TOPOLOGY_ID *topology)
{
    output *o;
    DWORD n, i, k;
    UINT32 used = 0, sources = 0;
    LONG err;
    VX_TRACE("QueryDisplayConfig");
    if (!np || !nm || !p || !m || !*np || !*nm || !good_flags(f)) return ERROR_INVALID_PARAMETER;
    if ((f == QDC_DATABASE_CURRENT) != (topology != NULL)) return ERROR_INVALID_PARAMETER;
    if ((err = outputs(&o, &n))) return err;
    if (*np < n || *nm < mode_count(o, n)) {
        HeapFree(GetProcessHeap(), 0, o);
        return ERROR_INSUFFICIENT_BUFFER;
    }
    vx_memset(p, 0, n * sizeof(*p));
    vx_memset(m, 0, mode_count(o, n) * sizeof(*m));
    for (i = 0; i < n; i++) {
        const DEVMODEW *d = &o[i].mode;
        BOOL turned = d->dmDisplayOrientation == DMDO_90 || d->dmDisplayOrientation == DMDO_270;
        DISPLAYCONFIG_VIDEO_SIGNAL_INFO *v;
        for (k = 0; k < i && !same_source(&o[k], &o[i]); k++) ;
        if (k < i) p[i].sourceInfo.modeInfoIdx = p[k].sourceInfo.modeInfoIdx;
        else {
            m[used].infoType = DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE;
            m[used].id = o[i].source;
            m[used].adapterId = o[i].luid;
            m[used].sourceMode.width = d->dmPelsWidth;
            m[used].sourceMode.height = d->dmPelsHeight;
            m[used].sourceMode.pixelFormat = d->dmBitsPerPel == 8 ? DISPLAYCONFIG_PIXELFORMAT_8BPP : d->dmBitsPerPel <= 16 ? DISPLAYCONFIG_PIXELFORMAT_16BPP
                                           : d->dmBitsPerPel == 24 ? DISPLAYCONFIG_PIXELFORMAT_24BPP : DISPLAYCONFIG_PIXELFORMAT_32BPP;
            m[used].sourceMode.position.x = d->dmPosition.x;
            m[used].sourceMode.position.y = d->dmPosition.y;
            p[i].sourceInfo.modeInfoIdx = used++;
            sources++;
        }
        p[i].flags = DISPLAYCONFIG_PATH_ACTIVE;
        p[i].sourceInfo.adapterId = o[i].luid;
        p[i].sourceInfo.id = o[i].source;
        p[i].sourceInfo.statusFlags = DISPLAYCONFIG_SOURCE_IN_USE;
        p[i].targetInfo.adapterId = o[i].luid;
        p[i].targetInfo.id = o[i].target;
        p[i].targetInfo.modeInfoIdx = used;
        p[i].targetInfo.outputTechnology = DISPLAYCONFIG_OUTPUT_TECHNOLOGY_OTHER;
        p[i].targetInfo.rotation = d->dmDisplayOrientation <= 3 ? d->dmDisplayOrientation + 1 : DISPLAYCONFIG_ROTATION_IDENTITY;
        p[i].targetInfo.scaling = DISPLAYCONFIG_SCALING_IDENTITY;
        rate_of(d->dmDisplayFrequency, &p[i].targetInfo.refreshRate);
        p[i].targetInfo.scanLineOrdering = (d->dmDisplayFlags & DM_INTERLACED) ? DISPLAYCONFIG_SCANLINE_ORDERING_INTERLACED : DISPLAYCONFIG_SCANLINE_ORDERING_PROGRESSIVE;
        p[i].targetInfo.targetAvailable = TRUE;
        p[i].targetInfo.statusFlags = DISPLAYCONFIG_TARGET_IN_USE;
        m[used].infoType = DISPLAYCONFIG_MODE_INFO_TYPE_TARGET;
        m[used].id = o[i].target;
        m[used].adapterId = o[i].luid;
        v = &m[used].targetMode.targetVideoSignalInfo;
        v->vSyncFreq = p[i].targetInfo.refreshRate;
        v->activeSize.cx = turned ? d->dmPelsHeight : d->dmPelsWidth;
        v->activeSize.cy = turned ? d->dmPelsWidth : d->dmPelsHeight;
        v->totalSize = v->activeSize;
        v->videoStandard = 255;                 /* D3DKMDT_VSS_OTHER */
        v->scanLineOrdering = p[i].targetInfo.scanLineOrdering;
        used++;
    }
    *np = n;
    *nm = used;
    if (topology) *topology = n > sources ? DISPLAYCONFIG_TOPOLOGY_CLONE : n > 1 ? DISPLAYCONFIG_TOPOLOGY_EXTEND : DISPLAYCONFIG_TOPOLOGY_EXTERNAL;
    HeapFree(GetProcessHeap(), 0, o);
    return ERROR_SUCCESS;
}

/* The monitor's EDID: Enum\DISPLAY\<model>\<instance>\Device Parameters, from the
 * device path \\?\DISPLAY#<model>#<instance>#{...} */
static DWORD read_edid(const WCHAR *path, BYTE *edid, DWORD size)
{
    WCHAR key[256];
    DWORD i, n, parts = 0, type, cb = size;
    HKEY k;
    if (vx_wcsnicmp(path, L"\\\\?\\", 4)) return 0;
    vx_wcscpyn(key, L"SYSTEM\\CurrentControlSet\\Enum\\", 256);
    n = (DWORD)vx_wcslen(key);
    for (i = 4; path[i] && n < 220; i++) {
        if (path[i] == '#' && ++parts == 3) break;
        key[n++] = path[i] == '#' ? '\\' : path[i];
    }
    key[n] = 0;
    vx_wcscatn(key, L"\\Device Parameters", 256);
    if (parts < 3 || RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE, &k)) return 0;
    if (RegQueryValueExW(k, L"EDID", NULL, &type, edid, &cb) || type != REG_BINARY || cb < 128) cb = 0;
    RegCloseKey(k);
    return cb;
}

static void name_from_edid(const BYTE *e, WCHAR *name)
{
    DWORD d, i;
    name[0] = 0;
    for (d = 54; d <= 108; d += 18) {
        if (e[d] || e[d + 1] || e[d + 2] || e[d + 3] != 0xFC) continue;     /* the "monitor name" descriptor */
        for (i = 0; i < 13 && e[d + 5 + i] != '\n' && e[d + 5 + i]; i++) name[i] = e[d + 5 + i];
        while (i && name[i - 1] == ' ') i--;
        name[i] = 0;
        return;
    }
}

VX_EXPORT LONG WINAPI vx_DisplayConfigGetDeviceInfo(DISPLAYCONFIG_DEVICE_INFO_HEADER *h)
{
    output *o;
    DWORD n, i;
    LONG err;
    BYTE edid[256];
    static const DWORD sizes[5] = { 0, sizeof(DISPLAYCONFIG_SOURCE_DEVICE_NAME), sizeof(DISPLAYCONFIG_TARGET_DEVICE_NAME),
                                    sizeof(DISPLAYCONFIG_TARGET_PREFERRED_MODE), sizeof(DISPLAYCONFIG_ADAPTER_NAME) };
    VX_TRACE("DisplayConfigGetDeviceInfo");
    if (!h || (int)h->type < 1 || (int)h->type > 4 ) return ERROR_INVALID_PARAMETER;
    if (h->size < sizes[h->type]) return ERROR_GEN_FAILURE;                 /* as Windows 8 */
    if ((err = outputs(&o, &n))) return err;
    for (i = 0; i < n; i++) {
        if (o[i].luid.LowPart != h->adapterId.LowPart || o[i].luid.HighPart != h->adapterId.HighPart) continue;
        if ((int)h->type == 4 || h->id == ((int)h->type == 1 ? o[i].source : o[i].target)) break;
    }
    if (i == n) { HeapFree(GetProcessHeap(), 0, o); return ERROR_GEN_FAILURE; }     /* as Windows 8 */
    switch ((int)h->type) {
    case 1:
        vx_wcscpyn(((DISPLAYCONFIG_SOURCE_DEVICE_NAME *)h)->viewGdiDeviceName, o[i].gdi, CCHDEVICENAME);
        break;
    case 4:
        /* (Vista may not tell it: then no empty name) */
        if (!o[i].card[0]) err = ERROR_GEN_FAILURE;
        else vx_wcscpyn(((DISPLAYCONFIG_ADAPTER_NAME *)h)->adapterDevicePath, o[i].card, 128);
        break;
    case 2: {
        DISPLAYCONFIG_TARGET_DEVICE_NAME *t = (DISPLAYCONFIG_TARGET_DEVICE_NAME *)h;
        t->flags.value = 0;
        t->outputTechnology = DISPLAYCONFIG_OUTPUT_TECHNOLOGY_OTHER;
        t->edidManufactureId = t->edidProductCodeId = 0;
        t->connectorInstance = 0;
        t->monitorFriendlyDeviceName[0] = 0;
        vx_wcscpyn(t->monitorDevicePath, o[i].monitor, 128);
        if (read_edid(o[i].monitor, edid, sizeof(edid))) {
            t->edidManufactureId = (UINT16)(edid[8] | edid[9] << 8);
            t->edidProductCodeId = (UINT16)(edid[10] | edid[11] << 8);
            t->flags.edidIdsValid = 1;
            name_from_edid(edid, t->monitorFriendlyDeviceName);
            t->flags.friendlyNameFromEdid = t->monitorFriendlyDeviceName[0] != 0;
        }
        break;
    }
    case 3: {                   /* the EDID's first timing is the monitor's best one */
        DISPLAYCONFIG_TARGET_PREFERRED_MODE *t = (DISPLAYCONFIG_TARGET_PREFERRED_MODE *)h;
        DISPLAYCONFIG_VIDEO_SIGNAL_INFO *v = &t->targetMode.targetVideoSignalInfo;
        const BYTE *d = edid + 54;
        DWORD clock;
        if (!read_edid(o[i].monitor, edid, sizeof(edid)) || !(clock = (d[0] | d[1] << 8) * 10000u)) { err = ERROR_GEN_FAILURE; break; }
        vx_memset(&t->targetMode, 0, sizeof(t->targetMode));
        t->width = d[2] | (d[4] & 0xF0) << 4;
        t->height = d[5] | (d[7] & 0xF0) << 4;
        v->activeSize.cx = t->width;
        v->activeSize.cy = t->height;
        v->totalSize.cx = t->width + (d[3] | (d[4] & 0x0F) << 8);
        v->totalSize.cy = t->height + (d[6] | (d[7] & 0x0F) << 8);
        v->pixelRate = clock;
        v->hSyncFreq.Numerator = v->vSyncFreq.Numerator = clock;
        v->hSyncFreq.Denominator = v->totalSize.cx;
        v->vSyncFreq.Denominator = v->totalSize.cx * v->totalSize.cy;
        v->videoStandard = 255;
        v->scanLineOrdering = (d[17] & 0x80) ? DISPLAYCONFIG_SCANLINE_ORDERING_INTERLACED : DISPLAYCONFIG_SCANLINE_ORDERING_PROGRESSIVE;
        break;
    }
    }
    HeapFree(GetProcessHeap(), 0, o);
    return err;
}

VX_EXPORT LONG WINAPI vx_DisplayConfigSetDeviceInfo(DISPLAYCONFIG_DEVICE_INFO_HEADER *h)
{
    VX_TRACE("DisplayConfigSetDeviceInfo");
    return h ? ERROR_NOT_SUPPORTED : ERROR_INVALID_PARAMETER;
}

VX_EXPORT LONG WINAPI vx_SetDisplayConfig(UINT32 np, DISPLAYCONFIG_PATH_INFO *p, UINT32 nm, DISPLAYCONFIG_MODE_INFO *m, UINT32 f)
{
    VX_TRACE("SetDisplayConfig: refused");
    return ERROR_NOT_SUPPORTED;
}
#endif
