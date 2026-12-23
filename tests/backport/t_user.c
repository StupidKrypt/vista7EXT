/* user32: the display configuration, DPI awareness, small ones */
#include "bp.h"
#define u32 L"user32.dll"

static void t_display(void)
{
    FN(u32, GetDisplayConfigBufferSizes, LONG, (UINT32, UINT32 *, UINT32 *));
    FN(u32, QueryDisplayConfig, LONG, (UINT32, UINT32 *, DISPLAYCONFIG_PATH_INFO *, UINT32 *, DISPLAYCONFIG_MODE_INFO *, DISPLAYCONFIG_TOPOLOGY_ID *));
    FN(u32, DisplayConfigGetDeviceInfo, LONG, (DISPLAYCONFIG_DEVICE_INFO_HEADER *));
    static DISPLAYCONFIG_PATH_INFO p[64];
    static DISPLAYCONFIG_MODE_INFO m[128];
    UINT32 np = 99, nm = 99, i, a, b;
    DISPLAYCONFIG_TOPOLOGY_ID topo = 0;
    if (!pGetDisplayConfigBufferSizes || !pQueryDisplayConfig || !pDisplayConfigGetDeviceInfo) return;
    if (bp_wine && (FARPROC)(void *)pQueryDisplayConfig == GetProcAddress(GetModuleHandleW(u32), "QueryDisplayConfig")) return;  /* Wine's own */
    if (pGetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) == ERROR_NOT_SUPPORTED) {
        INFO(L"  info    display configuration: not with this display driver (XPDM)\r\n");
        a = 64; b = 128;
        EQ(pQueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &a, p, &b, m, NULL), ERROR_NOT_SUPPORTED);
        return;
    }
    EQ(pGetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm), 0);
    OK(np >= 1 && nm >= np + 1);
    EQ(pGetDisplayConfigBufferSizes(0, &a, &b), ERROR_INVALID_PARAMETER);
    EQ(pGetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, NULL, &b), ERROR_INVALID_PARAMETER);
    a = 0; b = 128;
    EQ(pQueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &a, p, &b, m, NULL), ERROR_INVALID_PARAMETER);
    a = 64; b = 1;
    EQ(pQueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &a, p, &b, m, NULL), ERROR_INSUFFICIENT_BUFFER);
    a = 64; b = 128;
    EQ(pQueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &a, NULL, &b, m, NULL), ERROR_INVALID_PARAMETER);
    EQ(pQueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &a, p, &b, m, &topo), ERROR_INVALID_PARAMETER);
    EQ(pQueryDisplayConfig(QDC_DATABASE_CURRENT, &a, p, &b, m, NULL), ERROR_INVALID_PARAMETER);
    a = 64; b = 128;
    EQ(pQueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &a, p, &b, m, NULL), 0);
    EQ(a, np); EQ(b, nm);
    for (i = 0; i < a; i++) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME s;
        DISPLAYCONFIG_TARGET_DEVICE_NAME t;
        DISPLAYCONFIG_ADAPTER_NAME n;
        DISPLAYCONFIG_TARGET_PREFERRED_MODE pm;
        DEVMODEW dm;
        LONG r;
        UINT32 si = p[i].sourceInfo.modeInfoIdx, ti = p[i].targetInfo.modeInfoIdx;
        EQ(p[i].flags & 1, 1); EQ(p[i].sourceInfo.statusFlags & 1, 1); EQ(p[i].targetInfo.statusFlags & 1, 1);
        EQ(p[i].targetInfo.targetAvailable, TRUE);
        OK(si < b && ti < b && si != ti);
        EQ(m[si].infoType, 1); EQ(m[ti].infoType, 2);
        EQ(m[si].id, p[i].sourceInfo.id); EQ(m[ti].id, p[i].targetInfo.id);
        vx_memset(&s, 0, sizeof(s));
        s.header.type = 1; s.header.size = sizeof(s); s.header.adapterId = p[i].sourceInfo.adapterId; s.header.id = p[i].sourceInfo.id;
        EQ(pDisplayConfigGetDeviceInfo(&s.header), 0);
        vx_memset(&dm, 0, sizeof(dm));
        dm.dmSize = sizeof(dm);
        OK(EnumDisplaySettingsW(s.viewGdiDeviceName, ENUM_CURRENT_SETTINGS, &dm));
        EQ(m[si].sourceMode.width, dm.dmPelsWidth); EQ(m[si].sourceMode.height, dm.dmPelsHeight);
        EQ(m[si].sourceMode.position.x, dm.dmPosition.x);
        EQ(m[si].sourceMode.pixelFormat, dm.dmBitsPerPel == 32 ? 4 : dm.dmBitsPerPel == 16 ? 2 : m[si].sourceMode.pixelFormat);
        vx_memset(&t, 0, sizeof(t));
        t.header.type = 2; t.header.size = sizeof(t); t.header.adapterId = p[i].targetInfo.adapterId; t.header.id = p[i].targetInfo.id;
        EQ(pDisplayConfigGetDeviceInfo(&t.header), 0);
        vx_memset(&n, 0, sizeof(n));
        n.header.type = 4; n.header.size = sizeof(n); n.header.adapterId = p[i].targetInfo.adapterId;
        r = pDisplayConfigGetDeviceInfo(&n.header);
        if (r || !bp_wine) OK(r == ERROR_GEN_FAILURE ? bp_vx && bp_os() < 601 || bp_wine : !vx_wcsnicmp(n.adapterDevicePath, L"\\\\?\\", 4));
        vx_memset(&pm, 0, sizeof(pm));
        pm.header = t.header; pm.header.type = 3; pm.header.size = sizeof(pm);
        r = pDisplayConfigGetDeviceInfo(&pm.header);
        INFO(L"  info    %s %ux%u %u/%u Hz, technology %d, monitor \"%s\" %x %x %s\r\n", s.viewGdiDeviceName, m[si].sourceMode.width, m[si].sourceMode.height,
             p[i].targetInfo.refreshRate.Numerator, p[i].targetInfo.refreshRate.Denominator, p[i].targetInfo.outputTechnology,
             t.monitorFriendlyDeviceName, t.edidManufactureId, t.edidProductCodeId, t.monitorDevicePath);
        INFO(L"  info    best mode: %d, %ux%u; card %s\r\n", r, pm.width, pm.height, n.adapterDevicePath);
        INFO(L"  info    size %ux%u total %ux%u pixel %u standard %u scaling %u rotation %u; ids %u %u luid %u\r\n",
             m[ti].targetMode.targetVideoSignalInfo.activeSize.cx, m[ti].targetMode.targetVideoSignalInfo.activeSize.cy,
             m[ti].targetMode.targetVideoSignalInfo.totalSize.cx, m[ti].targetMode.targetVideoSignalInfo.totalSize.cy,
             (UINT)m[ti].targetMode.targetVideoSignalInfo.pixelRate, m[ti].targetMode.targetVideoSignalInfo.videoStandard, p[i].targetInfo.scaling, p[i].targetInfo.rotation,
             p[i].sourceInfo.id, p[i].targetInfo.id, p[i].sourceInfo.adapterId.LowPart);
        s.header.size = 8;
        if (!bp_wine) EQ(pDisplayConfigGetDeviceInfo(&s.header), ERROR_GEN_FAILURE);
        s.header.size = sizeof(s); s.header.id = 777;
        r = pDisplayConfigGetDeviceInfo(&s.header);
        if (!bp_wine) EQ(r, ERROR_GEN_FAILURE);
        s.header.id = p[i].sourceInfo.id; s.header.adapterId.LowPart ^= 0x5555;
        r = pDisplayConfigGetDeviceInfo(&s.header);
        if (!bp_wine) EQ(r, ERROR_GEN_FAILURE);
        s.header.type = 9;
        EQ(pDisplayConfigGetDeviceInfo(&s.header), bp_wine ? pDisplayConfigGetDeviceInfo(&s.header) : ERROR_INVALID_PARAMETER);
    }
    a = 64; b = 128;
    EQ(pQueryDisplayConfig(QDC_DATABASE_CURRENT, &a, p, &b, m, &topo), 0);
    INFO(L"  info    topology %d\r\n", topo);
}

typedef struct { DWORD attr; PVOID p; SIZE_T n; } wca;
static void t_small(void)
{
    FN(u32, SetWindowCompositionAttribute, BOOL, (HWND, wca *));
    FN(u32, IsTopLevelWindow, BOOL, (HWND));
    FN(u32, InjectMouseInput, BOOL, (const void *, int));
    HWND h = CreateWindowExW(0, L"static", L"bp", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100, NULL, NULL, NULL, NULL);
    HWND c = CreateWindowExW(0, L"static", L"", WS_CHILD, 0, 0, 20, 10, h, NULL, NULL, NULL);
    DWORD accent[4] = { 3, 0, 0, 0 };
    wca d = { 19, accent, sizeof(accent) };
    if (pSetWindowCompositionAttribute) {
        BOOL r;
        SetLastError(0);
        r = pSetWindowCompositionAttribute(h, &d);
        INFO(L"  info    accent policy: %d, error %u\r\n", r, GetLastError());
        if (!bp_wine) EQ(!!r, bp_os() >= 602);          /* Windows 8 has it, 7 not */
        d.attr = 77;
        if (!bp_wine) OK(!pSetWindowCompositionAttribute(h, &d));
    }
    if (pIsTopLevelWindow) { EQ(pIsTopLevelWindow(h), TRUE); EQ(pIsTopLevelWindow(c), FALSE); EQ(pIsTopLevelWindow((HWND)1), FALSE); }
    if (pInjectMouseInput && bp_vx) FAILS(pInjectMouseInput(NULL, 0), ERROR_NOT_SUPPORTED);
    DestroyWindow(h);
}

/* last: it stays for the process */
static void t_dpi(void)
{
    FN(u32, SetProcessDpiAwarenessContext, BOOL, (HANDLE));
    FN(u32, GetProcessDpiAwarenessInternal, BOOL, (HANDLE, int *));
    FN(u32, SetProcessDpiAwarenessInternal, BOOL, (int));
    int v = 9;
    if (!pSetProcessDpiAwarenessContext) return;
    OK(pSetProcessDpiAwarenessContext((HANDLE)(LONG_PTR)-4));
    FAILS(pSetProcessDpiAwarenessContext((HANDLE)(LONG_PTR)-2), ERROR_ACCESS_DENIED);
    if (pGetProcessDpiAwarenessInternal) { OK(pGetProcessDpiAwarenessInternal(GetCurrentProcess(), &v)); EQ(v, 2); }
    if (pSetProcessDpiAwarenessInternal) FAILS(pSetProcessDpiAwarenessInternal(1), ERROR_ACCESS_DENIED);
    if (bp_vx) {        /* shcore's functions know of it */
        HMODULE sh = bp_load(bp_os() < 602 ? L"shcrvx.dll" : L"shcrvx.dll");
        HRESULT (WINAPI *get)(HANDLE, int *) = sh ? (void *)GetProcAddress(sh, "GetProcessDpiAwareness") : NULL;
        HRESULT (WINAPI *set)(int) = sh ? (void *)GetProcAddress(sh, "SetProcessDpiAwareness") : NULL;
        OK(get && set);
        if (get && set) { v = 9; EQ(get(NULL, &v), S_OK); EQ(v, 2); EQ(set(1), E_ACCESSDENIED); }
    }
}

void t_user(void)
{
    t_display();
    t_small();
    t_dpi();
}
