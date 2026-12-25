/* cfgmgrvx.dll - cfgmgr32 companion for Windows Vista and 7.
 *
 * CM_Register_Notification (Windows 8): Vista and 7 report the same events
 * to windows (RegisterDeviceNotification, WM_DEVICECHANGE). So the callback
 * registrations share one hidden window on a thread of its own
 * (src/common/notifywnd.c), which calls them as Windows 8 calls them from
 * one of its threads:
 *  - device interfaces (a class, or all classes): arrival and removal. The
 *    window takes all interface classes once and hands each event to the
 *    registrations it matches, so each gets every event once;
 *  - a device handle: query-remove (a callback answering ERROR_CANCELLED
 *    vetoes it, as on Windows 8), remove failed, remove pending, remove
 *    complete, and the device's custom events;
 *  - device instances (enumerated/started/removed): Vista and 7 have no such
 *    notification, so that filter fails with CR_CALL_NOT_IMPLEMENTED.
 * Unregistering runs on the window's thread, so no callback of it is running
 * or still to come once it returns. */
#include "../common/vx.h"
#include <setupapi.h>

typedef DWORD CONFIGRET;
#define MAX_DEVICE_ID_LEN 200
#define CFG L"cfgmgr32.dll"
#define CR_SUCCESS               0x00
#define CR_OUT_OF_MEMORY         0x02
#define CR_INVALID_POINTER       0x03
#define CR_INVALID_FLAG          0x04
#define CR_INVALID_DEVNODE       0x05
#define CR_INVALID_DATA          0x1F
#define CR_BUFFER_SMALL          0x1A
#define CR_NO_SUCH_DEVNODE       0x0D
#define CR_NO_SUCH_VALUE         0x25
#define CR_ACCESS_DENIED         0x33
#define CR_CALL_NOT_IMPLEMENTED  0x34
#define CR_INVALID_PROPERTY      0x35

#define CR_FAILURE               0x13
#define CR_NO_SUCH_DEVICE_INTERFACE 0x37

/* CM_NOTIFY_FILTER / CM_NOTIFY_EVENT_DATA (cfgmgr32.h, Windows 8) */
#define VX_FILTER_INTERFACE 0
#define VX_FILTER_HANDLE    1
#define VX_FILTER_INSTANCE  2
#define VX_ALL_INTERFACE_CLASSES 0x1
#define VX_ALL_DEVICE_INSTANCES  0x2
typedef struct {
    DWORD cbSize, Flags;
    int FilterType;
    DWORD Reserved;
    union { GUID ClassGuid; HANDLE hTarget; WCHAR InstanceId[200]; } u;
} VX_CM_NOTIFY_FILTER;
typedef DWORD (CALLBACK *cm_cb)(HANDLE notify, PVOID ctx, int action, PVOID data, DWORD size);
/* actions */
#define A_IF_ARRIVAL 0
#define A_IF_REMOVAL 1
#define A_QUERYREMOVE 2
#define A_QUERYREMOVEFAILED 3
#define A_REMOVEPENDING 4
#define A_REMOVECOMPLETE 5
#define A_CUSTOMEVENT 6

/* WM_DEVICECHANGE (dbt.h) */
#define DBT_ARRIVAL          0x8000
#define DBT_QUERYREMOVE      0x8001
#define DBT_QUERYREMOVEFAIL  0x8002
#define DBT_REMOVEPENDING    0x8003
#define DBT_REMOVECOMPLETE   0x8004
#define DBT_CUSTOM           0x8006
#define DBT_TYP_INTERFACE    5
#define DBT_TYP_HANDLE       6
#define BROADCAST_QUERY_DENY 0x424D5144
typedef struct { DWORD size, type, reserved; GUID cls; WCHAR name[1]; } VX_DEV_IF;
typedef struct { DWORD size, type, reserved; HANDLE handle; HANDLE hdevnotify; GUID event; LONG nameoff; BYTE data[1]; } VX_DEV_HANDLE;

typedef struct vx_creg {
    struct vx_creg *next, *dead;
    DWORD magic;
    int type;
    BOOL all;
    GUID cls;
    HANDLE target;
    HANDLE hdn;                     /* Windows' registration (device handles) */
    cm_cb cb;
    PVOID ctx;
} vx_creg;
#define VX_CREG_MAGIC 0x47455243u   /* "CREG" */

static LRESULT CALLBACK cwnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp);
static vx_notifywnd g_cw = { L"VistaExtDeviceNotify", cwnd_proc, NULL, FALSE };
static vx_creg *g_cregs, *g_cdead;   /* touched only on the window's thread */
static int g_cdelivering;
static HANDLE g_all_if;             /* the window's all-interface-classes registration */
#define WM_VX_ADD    (WM_APP + 1)
#define WM_VX_REMOVE (WM_APP + 2)

typedef HANDLE (WINAPI *rdn_fn)(HANDLE, LPVOID, DWORD);
typedef BOOL (WINAPI *udn_fn)(HANDLE);

static BOOL same_guid(const GUID *a, const GUID *b)
{
    const BYTE *x = (const BYTE *)a, *y = (const BYTE *)b;
    int i;
    for (i = 0; i < (int)sizeof(GUID); i++) if (x[i] != y[i]) return FALSE;
    return TRUE;
}

static void reap(void)
{
    vx_creg *r;
    if (!--g_cdelivering)
        while (g_cdead) { r = g_cdead; g_cdead = r->dead; HeapFree(GetProcessHeap(), 0, r); }
}

/* an interface event to every matching registration */
static void deliver_interface(int action, const VX_DEV_IF *d)
{
    SIZE_T n = 0, size;
    BYTE *ev;
    vx_creg *r;
    while ((SIZE_T)((const BYTE *)&d->name[n] - (const BYTE *)d) < d->size && d->name[n]) n++;
    size = 8 + sizeof(GUID) + (n + 1) * sizeof(WCHAR);
    if (!(ev = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size))) return;
    *(DWORD *)ev = VX_FILTER_INTERFACE;                   /* FilterType, Reserved */
    vx_memcpy(ev + 8, &d->cls, sizeof(GUID));             /* ClassGuid */
    vx_memcpy(ev + 8 + sizeof(GUID), d->name, n * sizeof(WCHAR));   /* SymbolicLink */
    g_cdelivering++;
    for (r = g_cregs; r; r = r->next)
        if (r->magic == VX_CREG_MAGIC && r->type == VX_FILTER_INTERFACE && (r->all || same_guid(&r->cls, &d->cls)))
            r->cb((HANDLE)r, r->ctx, action, ev, (DWORD)size);
    reap();
    HeapFree(GetProcessHeap(), 0, ev);
}

/* a device-handle event to its registration; FALSE = vetoed */
static BOOL deliver_handle(int action, const VX_DEV_HANDLE *d)
{
    vx_creg *r;
    BOOL ok = TRUE;
    BYTE *ev = NULL;
    DWORD size = 8 + sizeof(GUID) + 8, datasize = 0;
    if (action == A_CUSTOMEVENT) {
        /* EventGuid, NameOffset, DataSize, Data[] */
        datasize = d->size > (DWORD)((const BYTE *)d->data - (const BYTE *)d) ? d->size - (DWORD)((const BYTE *)d->data - (const BYTE *)d) : 0;
        size = 8 + sizeof(GUID) + 8 + datasize;
    }
    if (!(ev = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size < 8 + sizeof(GUID) + 8 ? 8 + sizeof(GUID) + 8 : size))) return TRUE;
    *(DWORD *)ev = VX_FILTER_HANDLE;
    if (action == A_CUSTOMEVENT) {
        vx_memcpy(ev + 8, &d->event, sizeof(GUID));
        *(LONG *)(ev + 8 + sizeof(GUID)) = d->nameoff;
        *(DWORD *)(ev + 12 + sizeof(GUID)) = datasize;
        if (datasize) vx_memcpy(ev + 16 + sizeof(GUID), d->data, datasize);
    }
    g_cdelivering++;
    for (r = g_cregs; r; r = r->next)
        if (r->magic == VX_CREG_MAGIC && r->type == VX_FILTER_HANDLE && r->hdn == d->hdevnotify)
            if (r->cb((HANDLE)r, r->ctx, action, ev, size) == ERROR_CANCELLED && action == A_QUERYREMOVE) ok = FALSE;
    reap();
    HeapFree(GetProcessHeap(), 0, ev);
    return ok;
}

static LRESULT CALLBACK cwnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    vx_creg *r, **pp;
    switch (msg) {
    case WM_VX_ADD: {               /* lp: the registration; returns a CONFIGRET */
        rdn_fn rdn = (rdn_fn)(void *)vx_user32("RegisterDeviceNotificationW");
        r = (vx_creg *)lp;
        if (!rdn) return CR_FAILURE;
        if (r->type == VX_FILTER_INTERFACE && !g_all_if) {
            VX_DEV_IF f;
            vx_memset(&f, 0, sizeof(f));
            f.size = sizeof(f);
            f.type = DBT_TYP_INTERFACE;
            if (!(g_all_if = rdn(h, &f, 0 /* WINDOW_HANDLE */ | 4 /* DEVICE_NOTIFY_ALL_INTERFACE_CLASSES */))) return CR_FAILURE;
        } else if (r->type == VX_FILTER_HANDLE) {
            VX_DEV_HANDLE f;
            vx_memset(&f, 0, sizeof(f));
            f.size = sizeof(f);
            f.type = DBT_TYP_HANDLE;
            f.handle = r->target;
            if (!(r->hdn = rdn(h, &f, 0))) return GetLastError() == ERROR_INVALID_HANDLE ? CR_INVALID_DATA : CR_FAILURE;
        }
        r->magic = VX_CREG_MAGIC;
        r->next = g_cregs;
        g_cregs = r;
        return CR_SUCCESS;
    }
    case WM_VX_REMOVE:              /* lp: the registration; returns a CONFIGRET */
        for (pp = &g_cregs; *pp; pp = &(*pp)->next) {
            if (*pp != (vx_creg *)lp) continue;
            r = *pp;
            *pp = r->next;
            if (r->hdn) {
                udn_fn udn = (udn_fn)(void *)vx_user32("UnregisterDeviceNotification");
                if (udn) udn(r->hdn);
            }
            r->magic = 0;
            if (g_cdelivering) { r->dead = g_cdead; g_cdead = r; }
            else HeapFree(GetProcessHeap(), 0, r);
            return CR_SUCCESS;
        }
        return CR_INVALID_DATA;
    case WM_DEVICECHANGE: {
        const DWORD *hdr = (const DWORD *)lp;           /* DEV_BROADCAST_HDR: size, type */
        if (!hdr || hdr[0] < 8) break;
        if (hdr[1] == DBT_TYP_INTERFACE && hdr[0] >= sizeof(VX_DEV_IF) && (wp == DBT_ARRIVAL || wp == DBT_REMOVECOMPLETE))
            deliver_interface(wp == DBT_ARRIVAL ? A_IF_ARRIVAL : A_IF_REMOVAL, (const VX_DEV_IF *)lp);
        else if (hdr[1] == DBT_TYP_HANDLE && hdr[0] >= FIELD_OFFSET(VX_DEV_HANDLE, data)) {
            int a = wp == DBT_QUERYREMOVE ? A_QUERYREMOVE : wp == DBT_QUERYREMOVEFAIL ? A_QUERYREMOVEFAILED :
                    wp == DBT_REMOVEPENDING ? A_REMOVEPENDING : wp == DBT_REMOVECOMPLETE ? A_REMOVECOMPLETE :
                    wp == DBT_CUSTOM ? A_CUSTOMEVENT : -1;
            if (a >= 0 && !deliver_handle(a, (const VX_DEV_HANDLE *)lp)) return BROADCAST_QUERY_DENY;
        }
        return TRUE;
    }
    }
    return vx_defproc(h, msg, wp, lp);
}

VX_EXPORT CONFIGRET WINAPI vx_CM_Register_Notification(PVOID filter, PVOID ctx, PVOID cb, HANDLE *h)
{
    VX_TRACE("CM_Register_Notification");
    VX_CM_NOTIFY_FILTER *f = filter;
    vx_creg *r;
    HWND w;
    CONFIGRET cr;
    if (!filter || !cb || !h) return CR_INVALID_POINTER;
    *h = NULL;
    if (f->cbSize != sizeof(VX_CM_NOTIFY_FILTER) || f->Reserved) return CR_INVALID_DATA;
    switch (f->FilterType) {
    case VX_FILTER_INTERFACE:
        if (f->Flags & ~VX_ALL_INTERFACE_CLASSES) return CR_INVALID_FLAG;
        break;
    case VX_FILTER_HANDLE:
        if (f->Flags || !f->u.hTarget || f->u.hTarget == INVALID_HANDLE_VALUE) return f->Flags ? CR_INVALID_FLAG : CR_INVALID_DATA;
        break;
    case VX_FILTER_INSTANCE:
        VX_TRACE("CM_Register_Notification: device-instance events do not exist on this Windows");
        return CR_CALL_NOT_IMPLEMENTED;
    default:
        return CR_INVALID_DATA;
    }
    if (!g_cw.module) g_cw.module = GetModuleHandleW(L"cfgmgrvx.dll");
    if (!(w = vx_notify_window(&g_cw))) return CR_FAILURE;
    if (!(r = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*r)))) return CR_OUT_OF_MEMORY;
    r->type = f->FilterType;
    r->all = f->FilterType == VX_FILTER_INTERFACE && (f->Flags & VX_ALL_INTERFACE_CLASSES);
    if (f->FilterType == VX_FILTER_INTERFACE) r->cls = f->u.ClassGuid;
    else r->target = f->u.hTarget;
    r->cb = (cm_cb)cb;
    r->ctx = ctx;
    if ((cr = (CONFIGRET)vx_send(w, WM_VX_ADD, 0, (LPARAM)r)) != CR_SUCCESS) { HeapFree(GetProcessHeap(), 0, r); return cr; }
    *h = (HANDLE)r;
    return CR_SUCCESS;
}

VX_EXPORT CONFIGRET WINAPI vx_CM_Unregister_Notification(HANDLE h)
{
    VX_TRACE("CM_Unregister_Notification");
    if (!h) return CR_INVALID_POINTER;
    if (!g_cw.hwnd) return CR_INVALID_DATA;
    return (CONFIGRET)vx_send(g_cw.hwnd, WM_VX_REMOVE, 0, (LPARAM)h);
}

#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
VX_EXPORT DWORD WINAPI vx_CM_MapCrToWin32Err(CONFIGRET cr, DWORD dflt)
{
    VX_TRACE("CM_MapCrToWin32Err");
    switch (cr) {
    case CR_SUCCESS: return ERROR_SUCCESS;
    case CR_OUT_OF_MEMORY: return ERROR_NOT_ENOUGH_MEMORY;
    case CR_INVALID_POINTER: return ERROR_INVALID_USER_BUFFER;
    case CR_INVALID_FLAG: return ERROR_INVALID_FLAGS;
    case CR_INVALID_DEVNODE: case CR_INVALID_DATA: case CR_INVALID_PROPERTY: return ERROR_INVALID_DATA;
    case CR_BUFFER_SMALL: return ERROR_INSUFFICIENT_BUFFER;
    case CR_NO_SUCH_DEVNODE: case CR_NO_SUCH_VALUE: return ERROR_NOT_FOUND;
    case CR_ACCESS_DENIED: return ERROR_ACCESS_DENIED;
    case CR_CALL_NOT_IMPLEMENTED: return ERROR_CALL_NOT_IMPLEMENTED;
    }
    return dflt;
}

#endif

/* ---- device properties by key -----------------------------------------------
 * Windows 7's cfgmgr32 has them; Vista's has not, but its setupapi gives the same
 * properties for a device or an interface in a "device information set". hidapi and
 * SDL (game controllers) ask cfgmgr32. setupapi is loaded when first asked for. */
typedef struct { GUID fmtid; ULONG pid; } VX_DEVPROPKEY;
static struct {
    HDEVINFO (WINAPI *create)(const GUID *, HWND);
    BOOL (WINAPI *destroy)(HDEVINFO);
    BOOL (WINAPI *open)(HDEVINFO, PCWSTR, HWND, DWORD, PSP_DEVINFO_DATA);
    BOOL (WINAPI *open_if)(HDEVINFO, PCWSTR, DWORD, PSP_DEVICE_INTERFACE_DATA);
    BOOL (WINAPI *get)(HDEVINFO, PSP_DEVINFO_DATA, const VX_DEVPROPKEY *, ULONG *, BYTE *, DWORD, DWORD *, DWORD);
    BOOL (WINAPI *get_if)(HDEVINFO, PSP_DEVICE_INTERFACE_DATA, const VX_DEVPROPKEY *, ULONG *, BYTE *, DWORD, DWORD *, DWORD);
    HMODULE dll;
} g_su;

static BOOL setupapi(void)
{
    static volatile LONG state;             /* 0: uninit, 1: initing, 2: ok, 3: failed */
    if (state < 2) {
        if (InterlockedCompareExchange(&state, 1, 0) == 0) {
            WCHAR sp[MAX_PATH];
            UINT sn = GetSystemDirectoryW(sp, MAX_PATH - 20);
            HMODULE m = NULL;
            if (sn && sn < MAX_PATH - 20) {
                sp[sn] = '\\';
                vx_wcscpyn(sp + sn + 1, L"setupapi.dll", MAX_PATH - sn - 1);
                m = LoadLibraryExW(sp, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
            }
            g_su.dll = m;
#define F(member, name) (*(FARPROC *)&g_su.member = m ? GetProcAddress(m, name) : NULL) != NULL
            InterlockedExchange(&state, (F(create, "SetupDiCreateDeviceInfoList") && F(destroy, "SetupDiDestroyDeviceInfoList") &&
                    F(open, "SetupDiOpenDeviceInfoW") && F(open_if, "SetupDiOpenDeviceInterfaceW") &&
                    F(get, "SetupDiGetDevicePropertyW") && F(get_if, "SetupDiGetDeviceInterfacePropertyW")) ? 2 : 3);
#undef F
        } else {
            while (state == 1) Sleep(0);
        }
    }
    return state == 2;
}

/* of the device (id) or of the interface (path) */
static CONFIGRET property(PCWSTR id, PCWSTR path, const VX_DEVPROPKEY *key, ULONG *type, BYTE *buf, ULONG *size)
{
    SP_DEVINFO_DATA dev;
    SP_DEVICE_INTERFACE_DATA ifc;
    HDEVINFO set;
    DWORD need = 0, e = 0;
    BOOL found;
    if (!key || !type || !size || (*size && !buf)) return CR_INVALID_POINTER;
    if (!setupapi() || (set = g_su.create(NULL, NULL)) == INVALID_HANDLE_VALUE) return CR_FAILURE;
    dev.cbSize = sizeof(dev);
    ifc.cbSize = sizeof(ifc);
    found = path ? g_su.open_if(set, path, 0, &ifc) : g_su.open(set, id, NULL, 0, &dev);
    if (found && !(path ? g_su.get_if(set, &ifc, key, type, *size ? buf : NULL, *size, &need, 0)
                        : g_su.get(set, &dev, key, type, *size ? buf : NULL, *size, &need, 0))) e = GetLastError();
    g_su.destroy(set);
    if (!found) return path ? CR_NO_SUCH_DEVICE_INTERFACE : CR_NO_SUCH_DEVNODE;
    if (!e || e == ERROR_INSUFFICIENT_BUFFER) { *size = need; return e ? CR_BUFFER_SMALL : CR_SUCCESS; }
    if (e == ERROR_NOT_FOUND) { *size = 0; *type = 0; return CR_NO_SUCH_VALUE; }
    return e == ERROR_ACCESS_DENIED ? CR_ACCESS_DENIED : e == ERROR_INVALID_DATA ? CR_INVALID_PROPERTY : CR_FAILURE;
}

#if VX_OS < 601
static CONFIGRET id_of(DWORD dev, WCHAR *id)
{
    static CONFIGRET (WINAPI * volatile f)(DWORD, PWSTR, ULONG, ULONG);
    if (!f) f = (CONFIGRET (WINAPI *)(DWORD, PWSTR, ULONG, ULONG))(void *)GetProcAddress(GetModuleHandleW(CFG), "CM_Get_Device_IDW");
    return f ? f(dev, id, MAX_DEVICE_ID_LEN + 1, 0) : CR_FAILURE;
}

/* The forms ending in _Ex take another PC, too. Windows 8 has done away with that, and
 * setupapi would need its name where this has only a handle: not implemented. */
#define HERE(machine) do { if (machine) return CR_CALL_NOT_IMPLEMENTED; } while (0)

VX_EXPORT CONFIGRET WINAPI vx_CM_Get_DevNode_Property_ExW(DWORD dev, const VX_DEVPROPKEY *key, ULONG *type, BYTE *buf, ULONG *size, ULONG flags, HANDLE machine)
{
    WCHAR id[MAX_DEVICE_ID_LEN + 1];
    CONFIGRET cr;
    VX_TRACE("CM_Get_DevNode_PropertyW");
    if (flags) return CR_INVALID_FLAG;
    HERE(machine);
    if ((cr = id_of(dev, id))) return cr;
    return property(id, NULL, key, type, buf, size);
}
VX_EXPORT CONFIGRET WINAPI vx_CM_Get_DevNode_PropertyW(DWORD dev, const VX_DEVPROPKEY *key, ULONG *type, BYTE *buf, ULONG *size, ULONG flags)
{
    return vx_CM_Get_DevNode_Property_ExW(dev, key, type, buf, size, flags, NULL);
}

VX_EXPORT CONFIGRET WINAPI vx_CM_Get_Device_Interface_Property_ExW(PCWSTR path, const VX_DEVPROPKEY *key, ULONG *type, BYTE *buf, ULONG *size, ULONG flags, HANDLE machine)
{
    VX_TRACE("CM_Get_Device_Interface_PropertyW");
    if (flags) return CR_INVALID_FLAG;
    HERE(machine);
    return path ? property(NULL, path, key, type, buf, size) : CR_INVALID_POINTER;
}
VX_EXPORT CONFIGRET WINAPI vx_CM_Get_Device_Interface_PropertyW(PCWSTR path, const VX_DEVPROPKEY *key, ULONG *type, BYTE *buf, ULONG *size, ULONG flags)
{
    return vx_CM_Get_Device_Interface_Property_ExW(path, key, type, buf, size, flags, NULL);
}

/* The other half: which properties there are, setting them, and those of a device class
 * (setupapi.h; its names for "installer class" and "interface class" are 1 and 2, here 0 and 1). */
#ifndef CR_NO_SUCH_REGISTRY_KEY
#define CR_NO_SUCH_REGISTRY_KEY 0x2E
#endif
static CONFIGRET result(BOOL ok)
{
    DWORD e = ok ? 0 : GetLastError();
    switch (e) {
    case 0:                         return CR_SUCCESS;
    case ERROR_INSUFFICIENT_BUFFER: return CR_BUFFER_SMALL;
    case ERROR_NOT_FOUND:           return CR_NO_SUCH_VALUE;
    case ERROR_ACCESS_DENIED:       return CR_ACCESS_DENIED;
    case ERROR_INVALID_DATA:        return CR_INVALID_DATA;
    case ERROR_NOT_ENOUGH_MEMORY:   return CR_OUT_OF_MEMORY;
    case ERROR_INVALID_CLASS: case ERROR_NO_SUCH_INTERFACE_CLASS: return CR_NO_SUCH_REGISTRY_KEY;
    case ERROR_INVALID_REG_PROPERTY: return CR_INVALID_PROPERTY;
    }
    return CR_FAILURE;
}
#define SU(name, args) BOOL (WINAPI *su)args = setupapi() ? (void *)GetProcAddress(g_su.dll, name) : NULL; if (!su) return CR_FAILURE

/* one device (id) or interface (path) in a set of its own */
typedef struct { HDEVINFO set; SP_DEVINFO_DATA dev; SP_DEVICE_INTERFACE_DATA ifc; } one;
static CONFIGRET find(one *o, PCWSTR id, PCWSTR path)
{
    if (!setupapi() || (o->set = g_su.create(NULL, NULL)) == INVALID_HANDLE_VALUE) return CR_FAILURE;
    o->dev.cbSize = sizeof(o->dev);
    o->ifc.cbSize = sizeof(o->ifc);
    if (path ? g_su.open_if(o->set, path, 0, &o->ifc) : g_su.open(o->set, id, NULL, 0, &o->dev)) return CR_SUCCESS;
    g_su.destroy(o->set);
    return path ? CR_NO_SUCH_DEVICE_INTERFACE : CR_NO_SUCH_DEVNODE;
}

static CONFIGRET keys_of(PCWSTR id, PCWSTR path, VX_DEVPROPKEY *keys, ULONG *count)
{
    one o;
    CONFIGRET cr;
    DWORD need = 0;
    SU(path ? "SetupDiGetDeviceInterfacePropertyKeys" : "SetupDiGetDevicePropertyKeys", (HDEVINFO, void *, VX_DEVPROPKEY *, DWORD, DWORD *, DWORD));
    if (!count || (*count && !keys)) return CR_INVALID_POINTER;
    if ((cr = find(&o, id, path))) return cr;
    cr = result(su(o.set, path ? (void *)&o.ifc : &o.dev, *count ? keys : NULL, *count, &need, 0));
    g_su.destroy(o.set);
    if (cr == CR_SUCCESS || cr == CR_BUFFER_SMALL) *count = need;
    return cr;
}

static CONFIGRET set_one(PCWSTR id, PCWSTR path, const VX_DEVPROPKEY *key, ULONG type, const BYTE *buf, ULONG size)
{
    one o;
    CONFIGRET cr;
    SU(path ? "SetupDiSetDeviceInterfacePropertyW" : "SetupDiSetDevicePropertyW", (HDEVINFO, void *, const VX_DEVPROPKEY *, ULONG, const BYTE *, DWORD, DWORD));
    if (!key || (size && !buf)) return CR_INVALID_POINTER;
    if ((cr = find(&o, id, path))) return cr;
    cr = result(su(o.set, path ? (void *)&o.ifc : &o.dev, key, type, buf, size, 0));
    g_su.destroy(o.set);
    return cr;
}

VX_EXPORT CONFIGRET WINAPI vx_CM_Get_DevNode_Property_Keys_Ex(DWORD dev, VX_DEVPROPKEY *keys, ULONG *count, ULONG flags, HANDLE machine)
{
    WCHAR id[MAX_DEVICE_ID_LEN + 1];
    CONFIGRET cr;
    VX_TRACE("CM_Get_DevNode_Property_Keys");
    if (flags) return CR_INVALID_FLAG;
    HERE(machine);
    return (cr = id_of(dev, id)) ? cr : keys_of(id, NULL, keys, count);
}
VX_EXPORT CONFIGRET WINAPI vx_CM_Get_DevNode_Property_Keys(DWORD dev, VX_DEVPROPKEY *keys, ULONG *count, ULONG flags) { return vx_CM_Get_DevNode_Property_Keys_Ex(dev, keys, count, flags, NULL); }

VX_EXPORT CONFIGRET WINAPI vx_CM_Get_Device_Interface_Property_Keys_ExW(PCWSTR path, VX_DEVPROPKEY *keys, ULONG *count, ULONG flags, HANDLE machine)
{
    VX_TRACE("CM_Get_Device_Interface_Property_KeysW");
    if (flags) return CR_INVALID_FLAG;
    HERE(machine);
    return path ? keys_of(NULL, path, keys, count) : CR_INVALID_POINTER;
}
VX_EXPORT CONFIGRET WINAPI vx_CM_Get_Device_Interface_Property_KeysW(PCWSTR path, VX_DEVPROPKEY *keys, ULONG *count, ULONG flags) { return vx_CM_Get_Device_Interface_Property_Keys_ExW(path, keys, count, flags, NULL); }

VX_EXPORT CONFIGRET WINAPI vx_CM_Set_DevNode_Property_ExW(DWORD dev, const VX_DEVPROPKEY *key, ULONG type, const BYTE *buf, ULONG size, ULONG flags, HANDLE machine)
{
    WCHAR id[MAX_DEVICE_ID_LEN + 1];
    CONFIGRET cr;
    VX_TRACE("CM_Set_DevNode_PropertyW");
    if (flags) return CR_INVALID_FLAG;
    HERE(machine);
    return (cr = id_of(dev, id)) ? cr : set_one(id, NULL, key, type, buf, size);
}
VX_EXPORT CONFIGRET WINAPI vx_CM_Set_DevNode_PropertyW(DWORD dev, const VX_DEVPROPKEY *key, ULONG type, const BYTE *buf, ULONG size, ULONG flags) { return vx_CM_Set_DevNode_Property_ExW(dev, key, type, buf, size, flags, NULL); }

VX_EXPORT CONFIGRET WINAPI vx_CM_Set_Device_Interface_Property_ExW(PCWSTR path, const VX_DEVPROPKEY *key, ULONG type, const BYTE *buf, ULONG size, ULONG flags, HANDLE machine)
{
    VX_TRACE("CM_Set_Device_Interface_PropertyW");
    if (flags) return CR_INVALID_FLAG;
    HERE(machine);
    return path ? set_one(NULL, path, key, type, buf, size) : CR_INVALID_POINTER;
}
VX_EXPORT CONFIGRET WINAPI vx_CM_Set_Device_Interface_PropertyW(PCWSTR path, const VX_DEVPROPKEY *key, ULONG type, const BYTE *buf, ULONG size, ULONG flags) { return vx_CM_Set_Device_Interface_Property_ExW(path, key, type, buf, size, flags, NULL); }

VX_EXPORT CONFIGRET WINAPI vx_CM_Get_Class_Property_ExW(const GUID *cls, const VX_DEVPROPKEY *key, ULONG *type, BYTE *buf, ULONG *size, ULONG flags, HANDLE machine)
{
    CONFIGRET cr;
    DWORD need = 0;
    SU("SetupDiGetClassPropertyW", (const GUID *, const VX_DEVPROPKEY *, ULONG *, BYTE *, DWORD, DWORD *, DWORD));
    VX_TRACE("CM_Get_Class_PropertyW");
    if (flags & ~1u) return CR_INVALID_FLAG;
    if (!cls || !key || !type || !size || (*size && !buf)) return CR_INVALID_POINTER;
    HERE(machine);
    cr = result(su(cls, key, type, *size ? buf : NULL, *size, &need, flags + 1));
    if (cr == CR_SUCCESS || cr == CR_BUFFER_SMALL) *size = need;
    if (cr == CR_NO_SUCH_VALUE) { *size = 0; *type = 0; }
    return cr;
}
VX_EXPORT CONFIGRET WINAPI vx_CM_Get_Class_PropertyW(const GUID *cls, const VX_DEVPROPKEY *key, ULONG *type, BYTE *buf, ULONG *size, ULONG flags) { return vx_CM_Get_Class_Property_ExW(cls, key, type, buf, size, flags, NULL); }

VX_EXPORT CONFIGRET WINAPI vx_CM_Get_Class_Property_Keys_Ex(const GUID *cls, VX_DEVPROPKEY *keys, ULONG *count, ULONG flags, HANDLE machine)
{
    CONFIGRET cr;
    DWORD need = 0;
    SU("SetupDiGetClassPropertyKeys", (const GUID *, VX_DEVPROPKEY *, DWORD, DWORD *, DWORD));
    VX_TRACE("CM_Get_Class_Property_Keys");
    if (flags & ~1u) return CR_INVALID_FLAG;
    if (!cls || !count || (*count && !keys)) return CR_INVALID_POINTER;
    HERE(machine);
    cr = result(su(cls, *count ? keys : NULL, *count, &need, flags + 1));
    if (cr == CR_SUCCESS || cr == CR_BUFFER_SMALL) *count = need;
    return cr;
}
VX_EXPORT CONFIGRET WINAPI vx_CM_Get_Class_Property_Keys(const GUID *cls, VX_DEVPROPKEY *keys, ULONG *count, ULONG flags) { return vx_CM_Get_Class_Property_Keys_Ex(cls, keys, count, flags, NULL); }

VX_EXPORT CONFIGRET WINAPI vx_CM_Set_Class_Property_ExW(const GUID *cls, const VX_DEVPROPKEY *key, ULONG type, const BYTE *buf, ULONG size, ULONG flags, HANDLE machine)
{
    SU("SetupDiSetClassPropertyW", (const GUID *, const VX_DEVPROPKEY *, ULONG, const BYTE *, DWORD, DWORD));
    VX_TRACE("CM_Set_Class_PropertyW");
    if (flags & ~1u) return CR_INVALID_FLAG;
    if (!cls || !key || (size && !buf)) return CR_INVALID_POINTER;
    HERE(machine);
    return result(su(cls, key, type, buf, size, flags + 1));
}
VX_EXPORT CONFIGRET WINAPI vx_CM_Set_Class_PropertyW(const GUID *cls, const VX_DEVPROPKEY *key, ULONG type, const BYTE *buf, ULONG size, ULONG flags) { return vx_CM_Set_Class_Property_ExW(cls, key, type, buf, size, flags, NULL); }
#endif

/* ---- devquery.h (Windows 10: api-ms-win-devices-query-l1-1-0) -----------------
 * DevGetObjectProperties: several properties of one device or device interface at
 * once, from the same place. The answer is one block: the entries, then their data. A
 * property the object does not have gets an entry of the type "empty" (Microsoft
 * Learn). Other kinds of objects (containers, Bluetooth and network devices still to be
 * paired) are not known to these Windows' setupapi: not implemented. */
typedef struct { VX_DEVPROPKEY key; int store; PCWSTR locale; } VX_COMPKEY;
typedef struct { VX_COMPKEY key; ULONG type, size; PVOID buf; } VX_DEVPROPERTY;
#define OBJ_INTERFACE 1             /* DevObjectTypeDeviceInterface */
#define OBJ_DEVICE    3             /* DevObjectTypeDevice */

VX_EXPORT HRESULT WINAPI vx_DevGetObjectProperties(int kind, PCWSTR id, ULONG flags, ULONG n, const VX_COMPKEY *keys,
                                                   ULONG *count, const VX_DEVPROPERTY **out)
{
    static const VX_DEVPROPKEY any = { { 0xa8b865dd, 0x2e3d, 0x4094, { 0xad, 0x97, 0xe5, 0x93, 0xa7, 0x0c, 0x75, 0xd6 } }, 2 };   /* DEVPKEY_Device_DeviceDesc */
    VX_DEVPROPERTY *p;
    PCWSTR dev = kind == OBJ_DEVICE ? id : NULL, path = kind == OBJ_INTERFACE ? id : NULL;
    ULONG i, type, size;
    SIZE_T all = (SIZE_T)n * sizeof(*p);
    BYTE *at;
    CONFIGRET cr;
    VX_TRACE("DevGetObjectProperties");
    if (count) *count = 0;
    if (out) *out = NULL;
    if (!count || !out || !id || (n && !keys) || (!n && keys) || n > 0x10000 || (flags & ~6u)) return E_INVALIDARG;
    if ((kind != OBJ_INTERFACE && kind != OBJ_DEVICE) || (flags & 2 /* all properties */)) return E_NOTIMPL;
    size = 0;                       /* is it there at all? */
    cr = property(dev, path, &any, &type, NULL, &size);
    if (cr == CR_NO_SUCH_DEVNODE || cr == CR_NO_SUCH_DEVICE_INTERFACE) return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    for (i = 0; i < n; i++) {
        size = 0;
        if (property(dev, path, &keys[i].key, &type, NULL, &size) == CR_BUFFER_SMALL) all += (size + 15) & ~(SIZE_T)15;
    }
    all += 16;
    if (!(p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, all))) return E_OUTOFMEMORY;
    at = (BYTE *)(((ULONG_PTR)(p + n) + 15) & ~(ULONG_PTR)15);
    for (i = 0; i < n; i++) {
        p[i].key = keys[i];
        size = (ULONG)((BYTE *)p + all - at);
        if (!size || property(dev, path, &keys[i].key, &type, at, &size) != CR_SUCCESS || !size) continue;
        p[i].type = type;
        p[i].size = size;
        p[i].buf = at;
        at += (size + 15) & ~(SIZE_T)15;
        if (at > (BYTE *)p + all) at = (BYTE *)p + all;
    }
    *count = n;
    *out = p;
    return S_OK;
}

VX_EXPORT void WINAPI vx_DevFreeObjectProperties(ULONG n, const VX_DEVPROPERTY *p)
{
    (void)n;
    if (p) HeapFree(GetProcessHeap(), 0, (void *)p);
}
