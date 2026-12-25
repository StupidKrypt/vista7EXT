/* dxcore.dll (private name dxcrvx.dll) - DXCore adapter enumeration for
 * Windows Vista, 7 and 8, backed dynamically by System32's dxgi.dll.
 *
 * Implements IDXCoreAdapterFactory, IDXCoreAdapterList, and IDXCoreAdapter
 * over DXGI 1.1 (CreateDXGIFactory1 / EnumAdapters1 / GetDesc1) with fallback
 * to DXGI 1.0 (CreateDXGIFactory / EnumAdapters / GetDesc) on Vista SP2
 * systems without the Platform Update. */
#include "../common/vx.h"
#include <objbase.h>
#include <dxgi.h>
#include <dxcore_interface.h>

#define VX_DXGI_ERROR_INVALID_CALL ((HRESULT)0x887A0001L)
#define VX_DXGI_ERROR_NOT_FOUND    ((HRESULT)0x887A0002L)
#define VX_DXGI_ERROR_UNSUPPORTED  ((HRESULT)0x887A0004L)

#define MAX_DXCORE_ADAPTERS 64u

/* Local GUID definitions so this DLL needs no -luuid import library. */
static const GUID g_iid_unknown        = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID g_iid_dxcore_factory = { 0x78ee5945, 0xc36e, 0x4b13, { 0xa6, 0x69, 0x00, 0x5d, 0xd1, 0x1c, 0x0f, 0x06 } };
static const GUID g_iid_dxcore_list    = { 0x526c7776, 0x40e9, 0x459b, { 0xb7, 0x11, 0xf3, 0x2a, 0xd7, 0x6d, 0xfc, 0x28 } };
static const GUID g_iid_dxcore_adapter = { 0xf0db4c7f, 0xfe5a, 0x42a2, { 0xbd, 0x62, 0xf2, 0xa6, 0xcf, 0x6f, 0xc8, 0x3e } };

static const GUID g_attr_d3d11_graphics     = { 0x8c47866b, 0x7583, 0x450d, { 0xf0, 0xf0, 0x6b, 0xad, 0xa8, 0x95, 0xaf, 0x4b } };
static const GUID g_attr_d3d12_graphics     = { 0x0c9ece4d, 0x2f6e, 0x4f01, { 0x8c, 0x96, 0xe8, 0x9e, 0x33, 0x1b, 0x47, 0xb1 } };
static const GUID g_attr_d3d12_core_compute = { 0x248e2800, 0xa793, 0x4724, { 0xab, 0xaa, 0x23, 0xa6, 0xde, 0x1b, 0xe0, 0x90 } };

static const GUID g_iid_dxgi_factory  = { 0x7b7166ec, 0x21c7, 0x44ae, { 0xb2, 0x1a, 0xc9, 0xae, 0x32, 0x1a, 0xe3, 0x69 } };
static const GUID g_iid_dxgi_factory1 = { 0x770aae78, 0xf26f, 0x4dba, { 0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87 } };
static const GUID g_iid_dxgi_device   = { 0x54ec77fa, 0x1377, 0x44e6, { 0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c } };

static inline void *cr_zalloc(SIZE_T n)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1);
}

static inline void cr_free(void *p)
{
    if (p) HeapFree(GetProcessHeap(), 0, p);
}

static BOOL guid_eq(const GUID *a, const GUID *b)
{
    const uint32_t *pa;
    const uint32_t *pb;
    if (!a || !b) return FALSE;
    pa = (const uint32_t *)a;
    pb = (const uint32_t *)b;
    return pa[0] == pb[0] && pa[1] == pb[1] && pa[2] == pb[2] && pa[3] == pb[3];
}

/* ---- Dynamic System32 dxgi.dll loader ------------------------------------- */

typedef HRESULT (WINAPI *pfn_create_dxgi_factory)(REFIID riid, void **ppFactory);

static INIT_ONCE g_dxgi_once = INIT_ONCE_STATIC_INIT;
static HMODULE g_dxgi_mod;
static pfn_create_dxgi_factory g_create_factory1;
static pfn_create_dxgi_factory g_create_factory0;

/* Direct3D 12 of others (VX_D3D12_BACKEND, src/d3d12/d3d12.c): there only if it can make a device on this PC. With
 * no place for the device D3D12CreateDevice only says so (Microsoft Learn: S_FALSE). Asked once, when a program asks. */
static INIT_ONCE g_d3d12_once = INIT_ONCE_STATIC_INIT;
static BOOL g_has_d3d12;

static BOOL CALLBACK ask_d3d12_once(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    static const GUID iid_device = { 0x189819f1, 0x1db6, 0x4b57, { 0xbe, 0x54, 0x18, 0x21, 0x33, 0x9b, 0x85, 0xf7 } };
    HRESULT (WINAPI *make)(IUnknown *, int, REFIID, void **);
    WCHAR path[MAX_PATH];
    HMODULE m;
    HRESULT r;
    DWORD n = GetEnvironmentVariableW(L"VX_D3D12_BACKEND", path, MAX_PATH);
    if (!n || n >= MAX_PATH || (n == 1 && path[0] == L'0')) return TRUE;
    if (!(m = LoadLibraryW(path)) || !(make = (void *)GetProcAddress(m, "D3D12CreateDevice"))) {
        VX_TRACE("VX_D3D12_BACKEND: no Direct3D 12 in that file");
        return TRUE;
    }
    r = make(NULL, 0xb000 /* D3D_FEATURE_LEVEL_11_0 */, &iid_device, NULL);
    g_has_d3d12 = SUCCEEDED(r);
    if (!g_has_d3d12) VX_TRACE("VX_D3D12_BACKEND: it cannot use this PC's graphics card");
    return TRUE;
}

static BOOL has_d3d12(void)
{
    InitOnceExecuteOnce(&g_d3d12_once, ask_d3d12_once, NULL, NULL);
    return g_has_d3d12;
}

static BOOL CALLBACK load_dxgi_once(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    WCHAR path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (n && n < MAX_PATH - 12) {
        vx_wcscatn(path, L"\\dxgi.dll", MAX_PATH);
        g_dxgi_mod = LoadLibraryW(path);
        if (g_dxgi_mod) {
            g_create_factory1 = (pfn_create_dxgi_factory)(void *)GetProcAddress(g_dxgi_mod, "CreateDXGIFactory1");
            g_create_factory0 = (pfn_create_dxgi_factory)(void *)GetProcAddress(g_dxgi_mod, "CreateDXGIFactory");
        }
    }
    return TRUE;
}

static void ensure_dxgi_loaded(void)
{
    InitOnceExecuteOnce(&g_dxgi_once, load_dxgi_once, NULL, NULL);
}

/* ---- Adapter snapshot from DXGI ------------------------------------------- */

typedef struct {
    LUID     luid;
    uint32_t vendor_id;
    uint32_t device_id;
    uint32_t subsys_id;
    uint32_t revision;
    uint64_t dedicated_video_mem;
    uint64_t dedicated_system_mem;
    uint64_t shared_system_mem;
    uint64_t driver_version;
    uint32_t dxgi_flags;
    uint8_t  is_hardware;
    uint8_t  is_integrated;
    char     description[388]; /* 128 UTF-16 code units -> <= 384 UTF-8 bytes + NUL */
    uint32_t description_size; /* includes NUL terminator */
} adapter_info;

static void fill_utf8_description(const WCHAR *src, SIZE_T src_max, char *dst, SIZE_T dst_cap, uint32_t *out_size)
{
    SIZE_T wlen = 0;
    int n;
    while (wlen < src_max && src[wlen] != 0) wlen++;
    if (wlen == 0) {
        dst[0] = '\0';
        *out_size = 1;
        return;
    }
    n = WideCharToMultiByte(CP_UTF8, 0, src, (int)wlen, dst, (int)(dst_cap - 1), NULL, NULL);
    if (n <= 0) {
        dst[0] = '\0';
        *out_size = 1;
        return;
    }
    if ((SIZE_T)n >= dst_cap) n = (int)(dst_cap - 1);
    dst[n] = '\0';
    *out_size = (uint32_t)(n + 1);
}

static void populate_info_from_desc1(adapter_info *info, const DXGI_ADAPTER_DESC1 *d, uint64_t drv_ver)
{
    BOOL is_sw;
    vx_memset(info, 0, sizeof(*info));
    info->luid                 = d->AdapterLuid;
    info->vendor_id            = d->VendorId;
    info->device_id            = d->DeviceId;
    info->subsys_id            = d->SubSysId;
    info->revision             = d->Revision;
    info->dedicated_video_mem  = (uint64_t)d->DedicatedVideoMemory;
    info->dedicated_system_mem = (uint64_t)d->DedicatedSystemMemory;
    info->shared_system_mem    = (uint64_t)d->SharedSystemMemory;
    info->driver_version       = drv_ver;
    info->dxgi_flags           = d->Flags;

    is_sw = ((d->Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) ||
            (d->VendorId == 0x1414u && d->DeviceId == 0x008cu);
    info->is_hardware = is_sw ? 0 : 1;

    if (!info->is_hardware) {
        info->is_integrated = 0;
    } else if (info->dedicated_video_mem == 0) {
        info->is_integrated = 1;
    } else if (info->vendor_id == 0x8086u && info->dedicated_video_mem <= ((uint64_t)128u * 1024u * 1024u)) {
        info->is_integrated = 1;
    } else {
        info->is_integrated = 0;
    }

    fill_utf8_description(d->Description, 128, info->description, sizeof(info->description), &info->description_size);
}

static BOOL grow_info_array(adapter_info **arr, uint32_t *cap, uint32_t needed)
{
    uint32_t ncap;
    adapter_info *narr;
    if (needed <= *cap) return TRUE;
    ncap = *cap ? (*cap * 2u) : 4u;
    while (ncap < needed) ncap *= 2u;
    if (ncap > MAX_DXCORE_ADAPTERS) ncap = MAX_DXCORE_ADAPTERS;
    narr = (adapter_info *)cr_zalloc((SIZE_T)ncap * sizeof(adapter_info));
    if (!narr) return FALSE;
    if (*arr && *cap) {
        vx_memcpy(narr, *arr, (SIZE_T)(*cap) * sizeof(adapter_info));
        cr_free(*arr);
    }
    *arr = narr;
    *cap = ncap;
    return TRUE;
}

static void snapshot_from_factory1(IDXGIFactory1 *fac1, adapter_info **out_items, uint32_t *out_count)
{
    adapter_info *items = NULL;
    uint32_t count = 0;
    uint32_t cap = 0;
    UINT idx;

    for (idx = 0; idx < MAX_DXCORE_ADAPTERS; idx++) {
        IDXGIAdapter1 *adp1 = NULL;
        DXGI_ADAPTER_DESC1 desc1;
        LARGE_INTEGER umd_ver;
        HRESULT hr = fac1->lpVtbl->EnumAdapters1(fac1, idx, &adp1);
        if (FAILED(hr) || !adp1) break;

        vx_memset(&desc1, 0, sizeof(desc1));
        hr = adp1->lpVtbl->GetDesc1(adp1, &desc1);
        umd_ver.QuadPart = 0;
        if (SUCCEEDED(hr)) {
            if (FAILED(adp1->lpVtbl->CheckInterfaceSupport(adp1, &g_iid_dxgi_device, &umd_ver)))
                umd_ver.QuadPart = 0;
            if (grow_info_array(&items, &cap, count + 1u)) {
                populate_info_from_desc1(&items[count], &desc1, (uint64_t)umd_ver.QuadPart);
                count++;
            }
        }
        adp1->lpVtbl->Release(adp1);
    }

    *out_items = items;
    *out_count = count;
}

static void snapshot_from_factory0(IDXGIFactory *fac0, adapter_info **out_items, uint32_t *out_count)
{
    adapter_info *items = NULL;
    uint32_t count = 0;
    uint32_t cap = 0;
    UINT idx;

    for (idx = 0; idx < MAX_DXCORE_ADAPTERS; idx++) {
        IDXGIAdapter *adp0 = NULL;
        DXGI_ADAPTER_DESC desc0;
        DXGI_ADAPTER_DESC1 desc1;
        LARGE_INTEGER umd_ver;
        HRESULT hr = fac0->lpVtbl->EnumAdapters(fac0, idx, &adp0);
        if (FAILED(hr) || !adp0) break;

        vx_memset(&desc0, 0, sizeof(desc0));
        hr = adp0->lpVtbl->GetDesc(adp0, &desc0);
        umd_ver.QuadPart = 0;
        if (SUCCEEDED(hr)) {
            if (FAILED(adp0->lpVtbl->CheckInterfaceSupport(adp0, &g_iid_dxgi_device, &umd_ver)))
                umd_ver.QuadPart = 0;
            vx_memset(&desc1, 0, sizeof(desc1));
            vx_memcpy(desc1.Description, desc0.Description, sizeof(desc0.Description));
            desc1.VendorId              = desc0.VendorId;
            desc1.DeviceId              = desc0.DeviceId;
            desc1.SubSysId              = desc0.SubSysId;
            desc1.Revision              = desc0.Revision;
            desc1.DedicatedVideoMemory  = desc0.DedicatedVideoMemory;
            desc1.DedicatedSystemMemory = desc0.DedicatedSystemMemory;
            desc1.SharedSystemMemory    = desc0.SharedSystemMemory;
            desc1.AdapterLuid           = desc0.AdapterLuid;
            desc1.Flags                 = 0;
            if (grow_info_array(&items, &cap, count + 1u)) {
                populate_info_from_desc1(&items[count], &desc1, (uint64_t)umd_ver.QuadPart);
                count++;
            }
        }
        adp0->lpVtbl->Release(adp0);
    }

    *out_items = items;
    *out_count = count;
}

static void snapshot_dxgi_adapters(adapter_info **out_items, uint32_t *out_count)
{
    *out_items = NULL;
    *out_count = 0;

    ensure_dxgi_loaded();

    if (g_create_factory1) {
        IDXGIFactory1 *fac1 = NULL;
        if (SUCCEEDED(g_create_factory1(&g_iid_dxgi_factory1, (void **)&fac1)) && fac1) {
            snapshot_from_factory1(fac1, out_items, out_count);
            fac1->lpVtbl->Release(fac1);
            return;
        }
    }
    if (g_create_factory0) {
        IDXGIFactory *fac0 = NULL;
        if (SUCCEEDED(g_create_factory0(&g_iid_dxgi_factory, (void **)&fac0)) && fac0) {
            snapshot_from_factory0(fac0, out_items, out_count);
            fac0->lpVtbl->Release(fac0);
        }
    }
}

static BOOL adapter_supports_attribute(const adapter_info *info, const GUID *attr)
{
    (void)info;
    if (!attr) return FALSE;
    if (guid_eq(attr, &g_attr_d3d11_graphics)) return TRUE;
    if (guid_eq(attr, &g_attr_d3d12_graphics) || guid_eq(attr, &g_attr_d3d12_core_compute))
        return has_d3d12();
    return FALSE;
}

/* ---- Forward declarations of COM object structs --------------------------- */

typedef struct dxcore_reg {
    uint32_t cookie;
    IUnknown *object;
    DXCoreNotificationType type;
    PFN_DXCORE_NOTIFICATION_CALLBACK callback;
    void *context;
    struct dxcore_reg *next;
} dxcore_reg;

typedef struct dxcore_factory {
    const IDXCoreAdapterFactoryVtbl *lpVtbl;
    LONG refs;
    CRITICAL_SECTION cs;
    uint32_t next_cookie;
    dxcore_reg *regs;
} dxcore_factory;

typedef struct dxcore_adapter {
    const IDXCoreAdapterVtbl *lpVtbl;
    LONG refs;
    dxcore_factory *factory;
    adapter_info info;
    uint64_t reservation_local;
    uint64_t reservation_nonlocal;
} dxcore_adapter;

typedef struct dxcore_adapter_list {
    const IDXCoreAdapterListVtbl *lpVtbl;
    LONG refs;
    dxcore_factory *factory;
    CRITICAL_SECTION cs;
    uint32_t count;
    dxcore_adapter **adapters;
} dxcore_adapter_list;

static const IDXCoreAdapterFactoryVtbl g_factory_vtbl;
static const IDXCoreAdapterListVtbl    g_list_vtbl;
static const IDXCoreAdapterVtbl        g_adapter_vtbl;

static dxcore_adapter *create_adapter_obj(dxcore_factory *fac, const adapter_info *info)
{
    dxcore_adapter *adp = (dxcore_adapter *)cr_zalloc(sizeof(dxcore_adapter));
    if (!adp) return NULL;
    adp->lpVtbl = &g_adapter_vtbl;
    adp->refs = 1;
    adp->factory = fac;
    fac->lpVtbl->AddRef((IDXCoreAdapterFactory *)fac);
    vx_memcpy(&adp->info, info, sizeof(adapter_info));
    return adp;
}

/* ---- IDXCoreAdapter implementation ---------------------------------------- */

static HRESULT STDMETHODCALLTYPE adp_query_interface(IDXCoreAdapter *iface, REFIID riid, void **ppv)
{
    dxcore_adapter *self = (dxcore_adapter *)iface;
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!riid) return E_INVALIDARG;
    if (guid_eq(riid, &g_iid_unknown) || guid_eq(riid, &g_iid_dxcore_adapter)) {
        InterlockedIncrement(&self->refs);
        *ppv = iface;
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE adp_add_ref(IDXCoreAdapter *iface)
{
    dxcore_adapter *self = (dxcore_adapter *)iface;
    return (ULONG)InterlockedIncrement(&self->refs);
}

static ULONG STDMETHODCALLTYPE adp_release(IDXCoreAdapter *iface)
{
    dxcore_adapter *self = (dxcore_adapter *)iface;
    LONG n = InterlockedDecrement(&self->refs);
    if (n == 0) {
        if (self->factory) self->factory->lpVtbl->Release((IDXCoreAdapterFactory *)self->factory);
        cr_free(self);
    }
    return (ULONG)n;
}

static BOOL STDMETHODCALLTYPE adp_is_valid(IDXCoreAdapter *iface)
{
    (void)iface;
    return TRUE;
}

static BOOL STDMETHODCALLTYPE adp_is_attribute_supported(IDXCoreAdapter *iface, REFGUID attribute)
{
    dxcore_adapter *self = (dxcore_adapter *)iface;
    return adapter_supports_attribute(&self->info, attribute);
}

static BOOL STDMETHODCALLTYPE adp_is_property_supported(IDXCoreAdapter *iface, DXCoreAdapterProperty property)
{
    (void)iface;
    switch (property) {
    case InstanceLuid:
    case DriverVersion:
    case DriverDescription:
    case HardwareID:
    case KmdModelVersion:
    case ComputePreemptionGranularity:
    case GraphicsPreemptionGranularity:
    case DedicatedAdapterMemory:
    case DedicatedSystemMemory:
    case SharedSystemMemory:
    case AcgCompatible:
    case IsHardware:
    case IsIntegrated:
    case IsDetachable:
    case HardwareIDParts:
        return TRUE;
    default:
        return FALSE;
    }
}

static HRESULT adapter_property_size(const dxcore_adapter *self, DXCoreAdapterProperty property, size_t *out_size)
{
    switch (property) {
    case InstanceLuid:
        *out_size = sizeof(LUID);
        return S_OK;
    case DriverVersion:
    case DedicatedAdapterMemory:
    case DedicatedSystemMemory:
    case SharedSystemMemory:
        *out_size = sizeof(uint64_t);
        return S_OK;
    case DriverDescription:
        *out_size = (size_t)self->info.description_size;
        return S_OK;
    case HardwareID:
        *out_size = sizeof(DXCoreHardwareID);
        return S_OK;
    case KmdModelVersion:
        *out_size = sizeof(uint32_t);
        return S_OK;
    case ComputePreemptionGranularity:
    case GraphicsPreemptionGranularity:
        *out_size = sizeof(uint16_t);
        return S_OK;
    case AcgCompatible:
    case IsHardware:
    case IsIntegrated:
    case IsDetachable:
        *out_size = sizeof(uint8_t);
        return S_OK;
    case HardwareIDParts:
        *out_size = sizeof(DXCoreHardwareIDParts);
        return S_OK;
    default:
        *out_size = 0;
        return VX_DXGI_ERROR_INVALID_CALL;
    }
}

static HRESULT STDMETHODCALLTYPE adp_get_property_size(IDXCoreAdapter *iface, DXCoreAdapterProperty property, size_t *buffer_size)
{
    dxcore_adapter *self = (dxcore_adapter *)iface;
    if (!buffer_size) return E_POINTER;
    return adapter_property_size(self, property, buffer_size);
}

static HRESULT STDMETHODCALLTYPE adp_get_property(IDXCoreAdapter *iface, DXCoreAdapterProperty property, size_t buffer_size, void *buffer)
{
    dxcore_adapter *self = (dxcore_adapter *)iface;
    size_t req = 0;
    HRESULT hr;

    if (!buffer) return E_POINTER;
    hr = adapter_property_size(self, property, &req);
    if (FAILED(hr)) return hr;
    if (buffer_size < req) return E_INVALIDARG;

    switch (property) {
    case InstanceLuid:
        vx_memcpy(buffer, &self->info.luid, sizeof(LUID));
        return S_OK;
    case DriverVersion:
        vx_memcpy(buffer, &self->info.driver_version, sizeof(uint64_t));
        return S_OK;
    case DriverDescription:
        vx_memcpy(buffer, self->info.description, self->info.description_size);
        return S_OK;
    case HardwareID: {
        DXCoreHardwareID hwid;
        hwid.vendorID = self->info.vendor_id;
        hwid.deviceID = self->info.device_id;
        hwid.subSysID = self->info.subsys_id;
        hwid.revision = self->info.revision;
        vx_memcpy(buffer, &hwid, sizeof(hwid));
        return S_OK;
    }
    case KmdModelVersion: {
#if VX_OS < 601
        uint32_t ver = 1000u; /* WDDM 1.0 (Vista) */
#elif VX_OS < 602
        uint32_t ver = 1100u; /* WDDM 1.1 (Windows 7) */
#else
        uint32_t ver = (VX_KUSER_NT_MINOR >= 3) ? 1300u : 1200u; /* WDDM 1.3 (Win8.1) / 1.2 (Win8.0) */
#endif
        vx_memcpy(buffer, &ver, sizeof(ver));
        return S_OK;
    }
    case ComputePreemptionGranularity:
    case GraphicsPreemptionGranularity: {
        uint16_t gran = 0u; /* DMA buffer boundary */
        vx_memcpy(buffer, &gran, sizeof(gran));
        return S_OK;
    }
    case DedicatedAdapterMemory:
        vx_memcpy(buffer, &self->info.dedicated_video_mem, sizeof(uint64_t));
        return S_OK;
    case DedicatedSystemMemory:
        vx_memcpy(buffer, &self->info.dedicated_system_mem, sizeof(uint64_t));
        return S_OK;
    case SharedSystemMemory:
        vx_memcpy(buffer, &self->info.shared_system_mem, sizeof(uint64_t));
        return S_OK;
    case AcgCompatible:
    case IsDetachable:
        *(uint8_t *)buffer = 0u;
        return S_OK;
    case IsHardware:
        *(uint8_t *)buffer = self->info.is_hardware ? 1u : 0u;
        return S_OK;
    case IsIntegrated:
        *(uint8_t *)buffer = self->info.is_integrated ? 1u : 0u;
        return S_OK;
    case HardwareIDParts: {
        DXCoreHardwareIDParts parts;
        parts.vendorID    = self->info.vendor_id;
        parts.deviceID    = self->info.device_id;
        parts.subSystemID = (self->info.subsys_id >> 16) & 0xFFFFu;
        parts.subVendorID = self->info.subsys_id & 0xFFFFu;
        parts.revisionID  = self->info.revision;
        vx_memcpy(buffer, &parts, sizeof(parts));
        return S_OK;
    }
    default:
        return VX_DXGI_ERROR_INVALID_CALL;
    }
}

static BOOL STDMETHODCALLTYPE adp_is_query_state_supported(IDXCoreAdapter *iface, DXCoreAdapterState state)
{
    (void)iface;
    return (state == IsDriverUpdateInProgress || state == AdapterMemoryBudget) ? TRUE : FALSE;
}

static uint64_t segment_budget(const dxcore_adapter *self, DXCoreSegmentGroup seg)
{
    if (seg == Local)
        return self->info.dedicated_video_mem ? self->info.dedicated_video_mem : self->info.shared_system_mem;
    return self->info.shared_system_mem;
}

static HRESULT STDMETHODCALLTYPE adp_query_state(IDXCoreAdapter *iface, DXCoreAdapterState state,
                                                 size_t state_details_size, const void *state_details,
                                                 size_t buffer_size, void *buffer)
{
    dxcore_adapter *self = (dxcore_adapter *)iface;
    if (!buffer) return E_POINTER;

    if (state == IsDriverUpdateInProgress) {
        if (state_details_size != 0 || state_details != NULL || buffer_size < sizeof(uint8_t))
            return E_INVALIDARG;
        *(uint8_t *)buffer = 0u;
        return S_OK;
    }

    if (state == AdapterMemoryBudget) {
        const DXCoreAdapterMemoryBudgetNodeSegmentGroup *grp;
        DXCoreAdapterMemoryBudget out;
        uint64_t budget;

        if (!state_details || state_details_size != sizeof(DXCoreAdapterMemoryBudgetNodeSegmentGroup) ||
            buffer_size < sizeof(DXCoreAdapterMemoryBudget))
            return E_INVALIDARG;

        grp = (const DXCoreAdapterMemoryBudgetNodeSegmentGroup *)state_details;
        if (grp->nodeIndex != 0) return E_INVALIDARG;
        if (grp->segmentGroup != Local && grp->segmentGroup != NonLocal) return E_INVALIDARG;

        budget = segment_budget(self, grp->segmentGroup);
        out.budget = budget;
        out.currentUsage = 0;
        out.availableForReservation = budget >> 1;
        out.currentReservation = (grp->segmentGroup == Local) ? self->reservation_local : self->reservation_nonlocal;
        vx_memcpy(buffer, &out, sizeof(out));
        return S_OK;
    }

    return VX_DXGI_ERROR_INVALID_CALL;
}

static BOOL STDMETHODCALLTYPE adp_is_set_state_supported(IDXCoreAdapter *iface, DXCoreAdapterState state)
{
    (void)iface;
    return (state == AdapterMemoryBudget) ? TRUE : FALSE;
}

static HRESULT STDMETHODCALLTYPE adp_set_state(IDXCoreAdapter *iface, DXCoreAdapterState state,
                                               size_t state_details_size, const void *state_details,
                                               size_t buffer_size, const void *buffer)
{
    dxcore_adapter *self = (dxcore_adapter *)iface;
    const DXCoreAdapterMemoryBudgetNodeSegmentGroup *grp;
    uint64_t requested;
    uint64_t max_res;

    if (state != AdapterMemoryBudget) return VX_DXGI_ERROR_INVALID_CALL;
    if (!state_details || state_details_size != sizeof(DXCoreAdapterMemoryBudgetNodeSegmentGroup) ||
        !buffer || buffer_size != sizeof(uint64_t))
        return E_INVALIDARG;

    grp = (const DXCoreAdapterMemoryBudgetNodeSegmentGroup *)state_details;
    if (grp->nodeIndex != 0) return E_INVALIDARG;
    if (grp->segmentGroup != Local && grp->segmentGroup != NonLocal) return E_INVALIDARG;

    vx_memcpy(&requested, buffer, sizeof(requested));
    max_res = segment_budget(self, grp->segmentGroup) >> 1;
    if (requested > max_res) return E_INVALIDARG;

    if (grp->segmentGroup == Local) self->reservation_local = requested;
    else self->reservation_nonlocal = requested;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE adp_get_factory(IDXCoreAdapter *iface, REFIID riid, void **ppv)
{
    dxcore_adapter *self = (dxcore_adapter *)iface;
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!riid) return E_INVALIDARG;
    return self->factory->lpVtbl->QueryInterface((IDXCoreAdapterFactory *)self->factory, riid, ppv);
}

static const IDXCoreAdapterVtbl g_adapter_vtbl = {
    adp_query_interface,
    adp_add_ref,
    adp_release,
    adp_is_valid,
    adp_is_attribute_supported,
    adp_is_property_supported,
    adp_get_property,
    adp_get_property_size,
    adp_is_query_state_supported,
    adp_query_state,
    adp_is_set_state_supported,
    adp_set_state,
    adp_get_factory,
};

/* ---- IDXCoreAdapterList implementation ------------------------------------ */

static HRESULT STDMETHODCALLTYPE list_query_interface(IDXCoreAdapterList *iface, REFIID riid, void **ppv)
{
    dxcore_adapter_list *self = (dxcore_adapter_list *)iface;
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!riid) return E_INVALIDARG;
    if (guid_eq(riid, &g_iid_unknown) || guid_eq(riid, &g_iid_dxcore_list)) {
        InterlockedIncrement(&self->refs);
        *ppv = iface;
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE list_add_ref(IDXCoreAdapterList *iface)
{
    dxcore_adapter_list *self = (dxcore_adapter_list *)iface;
    return (ULONG)InterlockedIncrement(&self->refs);
}

static ULONG STDMETHODCALLTYPE list_release(IDXCoreAdapterList *iface)
{
    dxcore_adapter_list *self = (dxcore_adapter_list *)iface;
    LONG n = InterlockedDecrement(&self->refs);
    if (n == 0) {
        uint32_t i;
        if (self->adapters) {
            for (i = 0; i < self->count; i++) {
                if (self->adapters[i])
                    self->adapters[i]->lpVtbl->Release((IDXCoreAdapter *)self->adapters[i]);
            }
            cr_free(self->adapters);
        }
        if (self->factory) self->factory->lpVtbl->Release((IDXCoreAdapterFactory *)self->factory);
        DeleteCriticalSection(&self->cs);
        cr_free(self);
    }
    return (ULONG)n;
}

static HRESULT STDMETHODCALLTYPE list_get_adapter(IDXCoreAdapterList *iface, uint32_t index, REFIID riid, void **ppv)
{
    dxcore_adapter_list *self = (dxcore_adapter_list *)iface;
    dxcore_adapter *adp;
    HRESULT hr;

    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!riid) return E_INVALIDARG;

    EnterCriticalSection(&self->cs);
    if (index >= self->count) {
        LeaveCriticalSection(&self->cs);
        return E_INVALIDARG;
    }
    adp = self->adapters[index];
    hr = adp->lpVtbl->QueryInterface((IDXCoreAdapter *)adp, riid, ppv);
    LeaveCriticalSection(&self->cs);
    return hr;
}

static uint32_t STDMETHODCALLTYPE list_get_adapter_count(IDXCoreAdapterList *iface)
{
    dxcore_adapter_list *self = (dxcore_adapter_list *)iface;
    return self->count;
}

static BOOL STDMETHODCALLTYPE list_is_stale(IDXCoreAdapterList *iface)
{
    (void)iface;
    return FALSE;
}

static HRESULT STDMETHODCALLTYPE list_get_factory(IDXCoreAdapterList *iface, REFIID riid, void **ppv)
{
    dxcore_adapter_list *self = (dxcore_adapter_list *)iface;
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!riid) return E_INVALIDARG;
    return self->factory->lpVtbl->QueryInterface((IDXCoreAdapterFactory *)self->factory, riid, ppv);
}

static BOOL STDMETHODCALLTYPE list_is_pref_supported(IDXCoreAdapterList *iface, DXCoreAdapterPreference preference)
{
    (void)iface;
    return (preference == Hardware || preference == MinimumPower || preference == HighPerformance) ? TRUE : FALSE;
}

static int compare_adapters_by_pref(const dxcore_adapter *a, const dxcore_adapter *b,
                                    uint32_t num_prefs, const DXCoreAdapterPreference *prefs)
{
    uint32_t i;
    for (i = 0; i < num_prefs; i++) {
        switch (prefs[i]) {
        case Hardware:
            if (a->info.is_hardware != b->info.is_hardware)
                return a->info.is_hardware ? -1 : 1;
            break;
        case MinimumPower: {
            int ra = a->info.is_hardware ? (a->info.is_integrated ? 2 : 1) : 0;
            int rb = b->info.is_hardware ? (b->info.is_integrated ? 2 : 1) : 0;
            if (ra != rb) return (ra > rb) ? -1 : 1;
            if (a->info.dedicated_video_mem != b->info.dedicated_video_mem)
                return (a->info.dedicated_video_mem < b->info.dedicated_video_mem) ? -1 : 1;
            break;
        }
        case HighPerformance: {
            int ra = a->info.is_hardware ? (a->info.is_integrated ? 1 : 2) : 0;
            int rb = b->info.is_hardware ? (b->info.is_integrated ? 1 : 2) : 0;
            if (ra != rb) return (ra > rb) ? -1 : 1;
            if (a->info.dedicated_video_mem != b->info.dedicated_video_mem)
                return (a->info.dedicated_video_mem > b->info.dedicated_video_mem) ? -1 : 1;
            break;
        }
        default:
            break;
        }
    }
    return 0;
}

static HRESULT STDMETHODCALLTYPE list_sort(IDXCoreAdapterList *iface, uint32_t num_preferences,
                                           const DXCoreAdapterPreference *preferences)
{
    dxcore_adapter_list *self = (dxcore_adapter_list *)iface;
    uint32_t i;

    if (num_preferences == 0 || !preferences) return E_INVALIDARG;
    for (i = 0; i < num_preferences; i++) {
        if (!list_is_pref_supported(iface, preferences[i])) return E_INVALIDARG;
    }

    EnterCriticalSection(&self->cs);
    /* Stable insertion sort */
    for (i = 1; i < self->count; i++) {
        dxcore_adapter *key = self->adapters[i];
        uint32_t j = i;
        while (j > 0 && compare_adapters_by_pref(key, self->adapters[j - 1], num_preferences, preferences) < 0) {
            self->adapters[j] = self->adapters[j - 1];
            j--;
        }
        self->adapters[j] = key;
    }
    LeaveCriticalSection(&self->cs);
    return S_OK;
}

static const IDXCoreAdapterListVtbl g_list_vtbl = {
    list_query_interface,
    list_add_ref,
    list_release,
    list_get_adapter,
    list_get_adapter_count,
    list_is_stale,
    list_get_factory,
    list_sort,
    list_is_pref_supported,
};

/* ---- IDXCoreAdapterFactory implementation --------------------------------- */

static HRESULT STDMETHODCALLTYPE fac_query_interface(IDXCoreAdapterFactory *iface, REFIID riid, void **ppv)
{
    dxcore_factory *self = (dxcore_factory *)iface;
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!riid) return E_INVALIDARG;
    if (guid_eq(riid, &g_iid_unknown) || guid_eq(riid, &g_iid_dxcore_factory)) {
        InterlockedIncrement(&self->refs);
        *ppv = iface;
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE fac_add_ref(IDXCoreAdapterFactory *iface)
{
    dxcore_factory *self = (dxcore_factory *)iface;
    return (ULONG)InterlockedIncrement(&self->refs);
}

static ULONG STDMETHODCALLTYPE fac_release(IDXCoreAdapterFactory *iface)
{
    dxcore_factory *self = (dxcore_factory *)iface;
    LONG n = InterlockedDecrement(&self->refs);
    if (n == 0) {
        dxcore_reg *r = self->regs;
        while (r) {
            dxcore_reg *next = r->next;
            cr_free(r);
            r = next;
        }
        DeleteCriticalSection(&self->cs);
        cr_free(self);
    }
    return (ULONG)n;
}

static HRESULT STDMETHODCALLTYPE fac_create_adapter_list(IDXCoreAdapterFactory *iface,
                                                         uint32_t num_attributes,
                                                         const GUID *filter_attributes,
                                                         REFIID riid, void **ppv)
{
    dxcore_factory *self = (dxcore_factory *)iface;
    adapter_info *snap = NULL;
    uint32_t snap_count = 0;
    uint32_t match_count = 0;
    uint32_t i, k;
    dxcore_adapter_list *list;

    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!riid) return E_INVALIDARG;
    if (num_attributes > 0 && !filter_attributes) return E_INVALIDARG;
    if (!guid_eq(riid, &g_iid_unknown) && !guid_eq(riid, &g_iid_dxcore_list))
        return E_NOINTERFACE;

    snapshot_dxgi_adapters(&snap, &snap_count);

    for (i = 0; i < snap_count; i++) {
        BOOL ok = TRUE;
        for (k = 0; k < num_attributes; k++) {
            if (!adapter_supports_attribute(&snap[i], &filter_attributes[k])) {
                ok = FALSE;
                break;
            }
        }
        if (ok) match_count++;
    }

    list = (dxcore_adapter_list *)cr_zalloc(sizeof(dxcore_adapter_list));
    if (!list) {
        cr_free(snap);
        return E_OUTOFMEMORY;
    }
    list->lpVtbl = &g_list_vtbl;
    list->refs = 1;
    list->factory = self;
    self->lpVtbl->AddRef(iface);
    InitializeCriticalSection(&list->cs);

    if (match_count > 0) {
        uint32_t out_idx = 0;
        list->adapters = (dxcore_adapter **)cr_zalloc((SIZE_T)match_count * sizeof(dxcore_adapter *));
        if (!list->adapters) {
            list_release((IDXCoreAdapterList *)list);
            cr_free(snap);
            return E_OUTOFMEMORY;
        }
        for (i = 0; i < snap_count; i++) {
            BOOL ok = TRUE;
            for (k = 0; k < num_attributes; k++) {
                if (!adapter_supports_attribute(&snap[i], &filter_attributes[k])) {
                    ok = FALSE;
                    break;
                }
            }
            if (ok) {
                dxcore_adapter *adp = create_adapter_obj(self, &snap[i]);
                if (!adp) {
                    list->count = out_idx;
                    list_release((IDXCoreAdapterList *)list);
                    cr_free(snap);
                    return E_OUTOFMEMORY;
                }
                list->adapters[out_idx++] = adp;
            }
        }
        list->count = out_idx;
    }

    cr_free(snap);
    *ppv = list;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE fac_get_adapter_by_luid(IDXCoreAdapterFactory *iface,
                                                         REFLUID adapter_luid,
                                                         REFIID riid, void **ppv)
{
    dxcore_factory *self = (dxcore_factory *)iface;
    adapter_info *snap = NULL;
    uint32_t snap_count = 0;
    uint32_t i;

    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!riid || !adapter_luid) return E_INVALIDARG;
    if (!guid_eq(riid, &g_iid_unknown) && !guid_eq(riid, &g_iid_dxcore_adapter))
        return E_NOINTERFACE;

    snapshot_dxgi_adapters(&snap, &snap_count);
    for (i = 0; i < snap_count; i++) {
        if (snap[i].luid.LowPart == adapter_luid->LowPart &&
            snap[i].luid.HighPart == adapter_luid->HighPart) {
            dxcore_adapter *adp = create_adapter_obj(self, &snap[i]);
            cr_free(snap);
            if (!adp) return E_OUTOFMEMORY;
            *ppv = adp;
            return S_OK;
        }
    }
    cr_free(snap);
    return E_INVALIDARG;
}

static BOOL STDMETHODCALLTYPE fac_is_notif_supported(IDXCoreAdapterFactory *iface, DXCoreNotificationType type)
{
    (void)iface;
    return (type == AdapterListStale || type == AdapterNoLongerValid || type == AdapterBudgetChange) ? TRUE : FALSE;
}

static HRESULT STDMETHODCALLTYPE fac_register_event_notif(IDXCoreAdapterFactory *iface,
                                                          IUnknown *dxcore_object,
                                                          DXCoreNotificationType type,
                                                          PFN_DXCORE_NOTIFICATION_CALLBACK callback,
                                                          void *callback_context,
                                                          uint32_t *event_cookie)
{
    dxcore_factory *self = (dxcore_factory *)iface;
    const GUID *expected_iid;
    void *check = NULL;
    dxcore_reg *reg;
    uint32_t cookie;

    if (!event_cookie) return E_POINTER;
    *event_cookie = 0;
    if (!dxcore_object || !callback) return E_INVALIDARG;
    if (!fac_is_notif_supported(iface, type)) return VX_DXGI_ERROR_UNSUPPORTED;

    expected_iid = (type == AdapterListStale) ? &g_iid_dxcore_list : &g_iid_dxcore_adapter;
    if (FAILED(dxcore_object->lpVtbl->QueryInterface(dxcore_object, expected_iid, &check)) || !check)
        return E_INVALIDARG;
    ((IUnknown *)check)->lpVtbl->Release((IUnknown *)check);

    reg = (dxcore_reg *)cr_zalloc(sizeof(dxcore_reg));
    if (!reg) return E_OUTOFMEMORY;

    EnterCriticalSection(&self->cs);
    cookie = ++self->next_cookie;
    if (cookie == 0) cookie = ++self->next_cookie;
    reg->cookie   = cookie;
    reg->object   = dxcore_object;
    reg->type     = type;
    reg->callback = callback;
    reg->context  = callback_context;
    reg->next     = self->regs;
    self->regs    = reg;
    LeaveCriticalSection(&self->cs);

    *event_cookie = cookie;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE fac_unregister_event_notif(IDXCoreAdapterFactory *iface, uint32_t event_cookie)
{
    dxcore_factory *self = (dxcore_factory *)iface;
    dxcore_reg **pp;

    if (event_cookie == 0) return E_INVALIDARG;

    EnterCriticalSection(&self->cs);
    for (pp = &self->regs; *pp; pp = &(*pp)->next) {
        if ((*pp)->cookie == event_cookie) {
            dxcore_reg *dead = *pp;
            *pp = dead->next;
            LeaveCriticalSection(&self->cs);
            cr_free(dead);
            return S_OK;
        }
    }
    LeaveCriticalSection(&self->cs);
    return E_INVALIDARG;
}

static const IDXCoreAdapterFactoryVtbl g_factory_vtbl = {
    fac_query_interface,
    fac_add_ref,
    fac_release,
    fac_create_adapter_list,
    fac_get_adapter_by_luid,
    fac_is_notif_supported,
    fac_register_event_notif,
    fac_unregister_event_notif,
};

/* ---- Exported entry point ------------------------------------------------- */

VX_EXPORT HRESULT WINAPI vx_DXCoreCreateAdapterFactory(REFIID riid, void **ppv)
{
    dxcore_factory *fac;

    VX_TRACE("DXCoreCreateAdapterFactory");
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!riid) return E_INVALIDARG;
    if (!guid_eq(riid, &g_iid_unknown) && !guid_eq(riid, &g_iid_dxcore_factory))
        return E_NOINTERFACE;

    fac = (dxcore_factory *)cr_zalloc(sizeof(dxcore_factory));
    if (!fac) return E_OUTOFMEMORY;
    fac->lpVtbl = &g_factory_vtbl;
    fac->refs = 1;
    InitializeCriticalSection(&fac->cs);

    *ppv = fac;
    return S_OK;
}
