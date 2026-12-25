/* cfgmgr32: device properties by key (Windows 7), and what Vista has in setupapi.dll instead */
#include "bp.h"
#include <setupapi.h>
#include <cfgmgr32.h>
#define cm L"cfgmgr32.dll"

typedef struct { GUID fmtid; ULONG pid; } KEY;
/* a property of our own, on the root of the device tree: written, read and deleted again (administrators only) */
static const KEY mine = { { 0x56e3a7c1, 0x20b5, 0x4a0e, { 0x9d, 0x11, 0x56, 0x58, 0x42, 0x50, 0x43, 0x4d } }, 2 };
static const KEY class_name = { { 0x259abffc, 0x50a7, 0x47ce, { 0xaf, 0x08, 0x68, 0xc9, 0xa7, 0xd7, 0x33, 0x66 } }, 3 };  /* DEVPKEY_DeviceClass_ClassName */
static const GUID system_class = { 0x4d36e97d, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } }, no_class = { 0x12345678, 1, 2, { 3 } };

void t_cm(void)
{
    typedef void *P;
    typedef ULONG *U;
    FN(cm, CM_Locate_DevNodeW, CONFIGRET, (DWORD *, WCHAR *, ULONG));
    FN(cm, CM_Get_DevNode_PropertyW, CONFIGRET, (DWORD, const KEY *, U, P, U, ULONG));
    FN(cm, CM_Get_DevNode_Property_ExW, CONFIGRET, (DWORD, const KEY *, U, P, U, ULONG, HANDLE));
    FN(cm, CM_Get_DevNode_Property_Keys, CONFIGRET, (DWORD, KEY *, U, ULONG));
    FN(cm, CM_Get_DevNode_Property_Keys_Ex, CONFIGRET, (DWORD, KEY *, U, ULONG, HANDLE));
    FN(cm, CM_Set_DevNode_PropertyW, CONFIGRET, (DWORD, const KEY *, ULONG, const void *, ULONG, ULONG));
    FN(cm, CM_Set_DevNode_Property_ExW, CONFIGRET, (DWORD, const KEY *, ULONG, const void *, ULONG, ULONG, HANDLE));
    FN(cm, CM_Get_Device_Interface_Property_ExW, CONFIGRET, (PCWSTR, const KEY *, U, P, U, ULONG, HANDLE));
    FN(cm, CM_Get_Device_Interface_Property_KeysW, CONFIGRET, (PCWSTR, KEY *, U, ULONG));
    FN(cm, CM_Get_Device_Interface_Property_Keys_ExW, CONFIGRET, (PCWSTR, KEY *, U, ULONG, HANDLE));
    FN(cm, CM_Set_Device_Interface_PropertyW, CONFIGRET, (PCWSTR, const KEY *, ULONG, const void *, ULONG, ULONG));
    FN(cm, CM_Set_Device_Interface_Property_ExW, CONFIGRET, (PCWSTR, const KEY *, ULONG, const void *, ULONG, ULONG, HANDLE));
    FN(cm, CM_Get_Class_PropertyW, CONFIGRET, (const GUID *, const KEY *, U, P, U, ULONG));
    FN(cm, CM_Get_Class_Property_ExW, CONFIGRET, (const GUID *, const KEY *, U, P, U, ULONG, HANDLE));
    FN(cm, CM_Get_Class_Property_Keys, CONFIGRET, (const GUID *, KEY *, U, ULONG));
    FN(cm, CM_Get_Class_Property_Keys_Ex, CONFIGRET, (const GUID *, KEY *, U, ULONG, HANDLE));
    FN(cm, CM_Set_Class_PropertyW, CONFIGRET, (const GUID *, const KEY *, ULONG, const void *, ULONG, ULONG));
    FN(cm, CM_Set_Class_Property_ExW, CONFIGRET, (const GUID *, const KEY *, ULONG, const void *, ULONG, ULONG, HANDLE));
    static const char *const moved[] = { "CM_Delete_Device_Interface_KeyW", "CM_Get_DevNode_Custom_PropertyW", "CM_Is_Version_Available_Ex", "CM_Open_Device_Interface_KeyA", "CM_Open_Device_Interface_Key_ExW", "CM_Request_Device_EjectW", "CM_Request_Device_Eject_ExA" };
    DWORD root = 0, dev = 0;
    ULONG type, size, n, i, all;
    static KEY keys[300];
    BYTE b[600];
    CONFIGRET cr;
    CONFIGRET (WINAPI *child)(DWORD *, DWORD, ULONG);
    BOOL (WINAPI *version)(WORD);
    BOOL in_wine = bp_wine && bp_vx;
    if (!pCM_Locate_DevNodeW) return;
    if (!bp_wine) {                     /* (Wine's setupapi.dll has not got them) */
        for (i = 0; i < sizeof(moved) / sizeof(*moved); i++) OK(bp_get(cm, moved[i]));
        if ((version = (void *)bp_get(cm, "CM_Is_Version_Available"))) { OK(version(0x0400)); OK(!version(0x7000)); }
    }
    if (!pCM_Get_DevNode_Property_Keys || !pCM_Get_DevNode_PropertyW || !pCM_Get_Class_PropertyW || (bp_wine && !(bp_vx && bp_vista_only()))) return;
    /* wrong inputs */
    n = 0;
    EQ(pCM_Get_DevNode_Property_Keys(0, NULL, &n, 1), CR_INVALID_FLAG); EQ(pCM_Set_DevNode_PropertyW(0, &mine, 0, NULL, 0, 1), CR_INVALID_FLAG);
    EQ(pCM_Get_Device_Interface_Property_KeysW(NULL, NULL, &n, 0), CR_INVALID_POINTER);
    if (!in_wine) { EQ(pCM_Get_Class_Property_Keys(NULL, NULL, &n, 0), CR_INVALID_POINTER); EQ(pCM_Get_Class_Property_Keys(&system_class, NULL, &n, 2), CR_INVALID_FLAG); }
    OK(pCM_Get_Device_Interface_Property_KeysW(L"\\\\?\\VX#nothing#0#{12345678-0000-0000-0000-000000000000}", NULL, &n, 0));
    OK(pCM_Set_Device_Interface_PropertyW(L"\\\\?\\VX#nothing#0#{12345678-0000-0000-0000-000000000000}", &mine, 0, NULL, 0, 0));
    if (bp_vx && bp_vista_only()) {
        EQ(pCM_Get_DevNode_Property_Keys_Ex(0, NULL, &n, 0, (HANDLE)4), CR_CALL_NOT_IMPLEMENTED); EQ(pCM_Set_DevNode_Property_ExW(0, &mine, 0, NULL, 0, 0, (HANDLE)4), CR_CALL_NOT_IMPLEMENTED);
        size = 0; EQ(pCM_Get_DevNode_Property_ExW(0, &mine, &type, NULL, &size, 0, (HANDLE)4), CR_CALL_NOT_IMPLEMENTED);
    }
    /* a device: the first below the root that there is */
    child = (void *)GetProcAddress(LoadLibraryW(cm), "CM_Get_Child");
    if (!bp_wine) { EQ(pCM_Locate_DevNodeW(&root, NULL, 0), CR_SUCCESS); EQ(child(&dev, root, 0), CR_SUCCESS); }
    else {                              /* (Wine has no tree) */
        HMODULE su = LoadLibraryW(L"setupapi.dll");
        typeof(SetupDiGetClassDevsW) *devs = (void *)GetProcAddress(su, "SetupDiGetClassDevsW");
        typeof(SetupDiEnumDeviceInfo) *next = (void *)GetProcAddress(su, "SetupDiEnumDeviceInfo");
        SP_DEVINFO_DATA d = { sizeof(d) };
        if (next(devs(NULL, NULL, NULL, DIGCF_ALLCLASSES), 0, &d)) dev = d.DevInst;
    }
    if (!dev) { INFO(L"  no device here\r\n"); return; }
    n = 0; EQ(pCM_Get_DevNode_Property_Keys(dev, NULL, &n, 0), CR_BUFFER_SMALL); OK(n > 3 && n < 300); all = n;
    if (bp_vx) { n = 3; EQ(pCM_Get_DevNode_Property_Keys(dev, NULL, &n, 0), CR_INVALID_POINTER); }
    n = 1; EQ(pCM_Get_DevNode_Property_Keys(dev, keys, &n, 0), CR_BUFFER_SMALL); EQ(n, all);
    n = 300; EQ(pCM_Get_DevNode_Property_Keys(dev, keys, &n, 0), CR_SUCCESS); EQ(n, all);
    n = 300; EQ(pCM_Get_DevNode_Property_Keys_Ex(dev, keys, &n, 0, NULL), CR_SUCCESS); EQ(n, all);
    for (i = 0; i < all; i++) { size = 0; cr = pCM_Get_DevNode_PropertyW(dev, &keys[i], &type, NULL, &size, 0); if (cr != CR_BUFFER_SMALL && !(cr == CR_SUCCESS && !size)) break; }
    EQ(i, all);                         /* every one it names is there */
    /* ours */
    cr = pCM_Set_DevNode_PropertyW(dev, &mine, 7 /* DEVPROP_TYPE_UINT32 */, "\x12\x34\x56\x78", 4, 0);
    if (cr == CR_ACCESS_DENIED) INFO(L"  not an administrator: nothing is written\r\n");
    else {
        EQ(cr, CR_SUCCESS);
        size = sizeof(b); type = 0; EQ(pCM_Get_DevNode_PropertyW(dev, &mine, &type, b, &size, 0), CR_SUCCESS); EQ(type, 7); EQ(size, 4); EQ(*(DWORD *)b, 0x78563412);
        n = 300; EQ(pCM_Get_DevNode_Property_Keys(dev, keys, &n, 0), CR_SUCCESS); EQ(n, all + 1);
        EQ(pCM_Set_DevNode_Property_ExW(dev, &mine, 0, NULL, 0, 0, NULL), CR_SUCCESS);
        size = sizeof(b); EQ(pCM_Get_DevNode_PropertyW(dev, &mine, &type, b, &size, 0), CR_NO_SUCH_VALUE);
    }
    if (in_wine) return;                /* (no class properties in Wine's setupapi.dll) */
    size = 0; EQ(pCM_Get_Class_PropertyW(&system_class, &class_name, &type, NULL, &size, 0), CR_BUFFER_SMALL); EQ(size, 14);
    size = sizeof(b); EQ(pCM_Get_Class_Property_ExW(&system_class, &class_name, &type, b, &size, 0, NULL), CR_SUCCESS); EQ(type, 18); EQ(size, 14); OK(!vx_wcsicmp((WCHAR *)b, L"System"));
    size = sizeof(b); type = 5; EQ(pCM_Get_Class_PropertyW(&system_class, &mine, &type, b, &size, 0), CR_NO_SUCH_VALUE);
    n = 0; EQ(pCM_Get_Class_Property_Keys(&system_class, NULL, &n, 0), CR_BUFFER_SMALL); OK(n > 1 && n < 300); all = n;
    n = 300; EQ(pCM_Get_Class_Property_Keys_Ex(&system_class, keys, &n, 0, NULL), CR_SUCCESS); EQ(n, all);
    size = 0; cr = pCM_Get_Class_PropertyW(&no_class, &class_name, &type, NULL, &size, 0); INFO(L"  no such class: %d\r\n", cr); OK(cr);
    cr = pCM_Set_Class_PropertyW(&system_class, &mine, 7, "\1\2\3\4", 4, 0);
    if (cr != CR_ACCESS_DENIED) {
        EQ(cr, CR_SUCCESS); size = sizeof(b); EQ(pCM_Get_Class_PropertyW(&system_class, &mine, &type, b, &size, 0), CR_SUCCESS); EQ(size, 4);
        EQ(pCM_Set_Class_Property_ExW(&system_class, &mine, 0, NULL, 0, 0, NULL), CR_SUCCESS); size = 0; EQ(pCM_Get_Class_PropertyW(&system_class, &mine, &type, NULL, &size, 0), CR_NO_SUCH_VALUE);
    }
}
