/* kernel32's functions of Windows 10 and 11 (src/kernelvx/new11.c, absent.c) */
#include "bp.h"
#include <winioctl.h>

static HMODULE g_kb(void) { return LoadLibraryW(L"kernelbase.dll"); }

/* a junction (needs no right): name -> target */
static BOOL junction(const WCHAR *name, const WCHAR *target)
{
    struct { DWORD tag; WORD len, res, so, sl, po, pl; WCHAR path[600]; } *b = (void *)VirtualAlloc(NULL, 4096, MEM_COMMIT, PAGE_READWRITE);
    WCHAR nt[300];
    HANDLE h;
    DWORD n;
    BOOL ok;
    if (!CreateDirectoryW(name, NULL)) return FALSE;
    wsprintfW(nt, L"\\??\\%s", target);
    b->tag = 0xA0000003;
    b->so = 0; b->sl = (WORD)(vx_wcslen(nt) * 2);
    b->po = b->sl + 2; b->pl = (WORD)(vx_wcslen(target) * 2);
    vx_memcpy(b->path, nt, b->sl);
    vx_memcpy((BYTE *)b->path + b->po, target, b->pl);
    b->len = (WORD)(8 + b->po + b->pl + 2);
    h = CreateFileW(name, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    ok = DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, b, b->len + 8, NULL, 0, &n, NULL);
    CloseHandle(h);
    VirtualFree(b, 0, MEM_RELEASE);
    return ok;
}
static WCHAR *in_tmp(const WCHAR *name)
{
    static WCHAR b[4][MAX_PATH];
    static int i;
    WCHAR *p = b[i++ & 3];
    vx_wcscpyn(p, bp_tmp, MAX_PATH); vx_wcscatn(p, name, MAX_PATH);
    return p;
}
static BOOL there(const WCHAR *name) { return GetFileAttributesW(in_tmp(name)) != INVALID_FILE_ATTRIBUTES; }
static void make(const WCHAR *name, const char *text)
{
    DWORD n;
    HANDLE f = CreateFileW(in_tmp(name), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(f, text, lstrlenA(text), &n, NULL);
    CloseHandle(f);
}
#define NOFILE(call, err) do { HANDLE h_; SetLastError(0xBEEF); h_ = (call); bp_check(h_ == INVALID_HANDLE_VALUE && GetLastError() == (err), #call, __LINE__, GetLastError()); if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_); } while (0)

void t_files11(void)
{
    FN(k32, CreateDirectory2W, HANDLE, (LPCWSTR, DWORD, DWORD, INT, LPSECURITY_ATTRIBUTES));
    FN(k32, CreateDirectory2A, HANDLE, (LPCSTR, DWORD, DWORD, INT, LPSECURITY_ATTRIBUTES));
    FN(k32, RemoveDirectory2W, BOOL, (LPCWSTR, INT));
    FN(k32, RemoveDirectory2A, BOOL, (LPCSTR, INT));
    FN(k32, DeleteFile2W, BOOL, (LPCWSTR, DWORD));
    FN(k32, DeleteFile2A, BOOL, (LPCSTR, DWORD));
    FN(k32, AreShortNamesEnabled, BOOL, (HANDLE, BOOL *));
    HANDLE h;
    WIN32_FILE_ATTRIBUTE_DATA d;
    char a[MAX_PATH];
    BOOL b = 7, link;
    {   /* what a run that failed left */
        static const WCHAR *const old[] = { L"one\\file", L"one\\file2", L"ansi", L"a", L"b", L"c", L"map", L"a long name.text" };
        static const WCHAR *const dirs[] = { L"link", L"one\\three", L"one\\in", L"one", L"two", L"ansi", L"d" };
        int i;
        for (i = 0; i < 8; i++) { SetFileAttributesW(in_tmp(old[i]), FILE_ATTRIBUTE_NORMAL); DeleteFileW(in_tmp(old[i])); }
        for (i = 0; i < 7; i++) RemoveDirectoryW(in_tmp(dirs[i]));
    }
    if (pCreateDirectory2W && pRemoveDirectory2W && pDeleteFile2W) {
        h = pCreateDirectory2W(in_tmp(L"one"), FILE_LIST_DIRECTORY | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, NULL);
        OK(h != INVALID_HANDLE_VALUE); OK(there(L"one"));
        { BY_HANDLE_FILE_INFORMATION i; OK(GetFileInformationByHandle(h, &i) && (i.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)); }
        FAILS(RemoveDirectoryW(in_tmp(L"one")), ERROR_SHARING_VIOLATION);               /* the handle is there, and does not share deleting */
        CloseHandle(h);
        NOFILE(pCreateDirectory2W(in_tmp(L"one"), 1, 7, 0, NULL), ERROR_ALREADY_EXISTS);
        NOFILE(pCreateDirectory2W(in_tmp(L"none\\two"), 1, 7, 0, NULL), ERROR_PATH_NOT_FOUND);
        NOFILE(pCreateDirectory2W(in_tmp(L"none\\two"), 1, 7, 1, NULL), ERROR_PATH_NOT_FOUND);
        NOFILE(pCreateDirectory2W(in_tmp(L"two"), 1, 7, 0x40, NULL), ERROR_INVALID_PARAMETER);
        h = pCreateDirectory2W(in_tmp(L"one\\in\\"), 1, 7, 1, NULL);
        OK(h != INVALID_HANDLE_VALUE); CloseHandle(h); OK(there(L"one\\in"));
        make(L"one\\file", "x"); make(L"one\\file2", "x");
        OK(pDeleteFile2W(in_tmp(L"one\\file"), 0x10000)); OK(!there(L"one\\file"));
        FAILS(pDeleteFile2W(in_tmp(L"one\\file"), 0x10000), ERROR_FILE_NOT_FOUND);
        FAILS(pDeleteFile2W(in_tmp(L"one\\file"), 0), ERROR_FILE_NOT_FOUND);
        FAILS(pDeleteFile2W(in_tmp(L"one\\in"), 0x10000), ERROR_ACCESS_DENIED);
        FAILS(pDeleteFile2W(in_tmp(L"one\\file2"), 3), ERROR_INVALID_PARAMETER);
        FAILS(pRemoveDirectory2W(in_tmp(L"one"), 1), ERROR_DIR_NOT_EMPTY);
        link = junction(in_tmp(L"link"), in_tmp(L"one"));
        if (!bp_wine) OK(link);
        if (link && there(L"link\\file2")) {
            /* through the link only without the flag; the link itself can go */
            NOFILE(pCreateDirectory2W(in_tmp(L"link\\three"), 1, 7, 1, NULL), 4395); OK(!there(L"one\\three"));
            FAILS(pDeleteFile2W(in_tmp(L"link\\file2"), 0x10000), 4395); OK(there(L"one\\file2"));
            FAILS(pRemoveDirectory2W(in_tmp(L"link\\in"), 1), 4395); OK(there(L"one\\in"));
            h = pCreateDirectory2W(in_tmp(L"link\\three"), 1, 7, 0, NULL); OK(h != INVALID_HANDLE_VALUE); CloseHandle(h);
            OK(pRemoveDirectory2W(in_tmp(L"link\\three"), 0));
            OK(pRemoveDirectory2W(in_tmp(L"link"), 1)); OK(!there(L"link")); OK(there(L"one\\file2"));
        } else { INFO(L"  no junctions here\r\n"); RemoveDirectoryW(in_tmp(L"link")); }
        OK(pDeleteFile2W(in_tmp(L"one\\file2"), 0));
        OK(pRemoveDirectory2W(in_tmp(L"one\\in"), 1)); OK(pRemoveDirectory2W(in_tmp(L"one"), 0)); OK(!there(L"one"));
        WideCharToMultiByte(CP_ACP, 0, in_tmp(L"ansi"), -1, a, MAX_PATH, NULL, NULL);
        h = pCreateDirectory2A(a, 1, 7, 1, NULL); OK(h != INVALID_HANDLE_VALUE); CloseHandle(h);
        OK(pRemoveDirectory2A(a, 1)); make(L"ansi", "x"); OK(pDeleteFile2A(a, 0x10000));
    }
    if (pAreShortNamesEnabled) {
        h = CreateFileW(bp_tmp, 0, 7, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        OK(pAreShortNamesEnabled(h, &b)); OK(b == TRUE || b == FALSE);
        CloseHandle(h);
        if (!bp_wine) {     /* the proof: a file with a long name, and whether it has a short one */
            WCHAR s[MAX_PATH];
            make(L"a long name.text", "x");
            GetShortPathNameW(in_tmp(L"a long name.text"), s, MAX_PATH);
            EQ(!b, !vx_wcsicmp(s + vx_wcslen(s) - 16, L"a long name.text"));
            DeleteFileW(in_tmp(L"a long name.text"));
        }
        FAILS(pAreShortNamesEnabled(NULL, &b), ERROR_INVALID_HANDLE);
    }
    {   /* ...FromApp */
        FN(k32, CreateFileFromAppW, HANDLE, (LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE));
        FN(k32, CopyFileFromAppW, BOOL, (LPCWSTR, LPCWSTR, BOOL));
        FN(k32, MoveFileFromAppW, BOOL, (LPCWSTR, LPCWSTR));
        FN(k32, DeleteFileFromAppW, BOOL, (LPCWSTR));
        FN(k32, CreateDirectoryFromAppW, BOOL, (LPCWSTR, LPSECURITY_ATTRIBUTES));
        FN(k32, RemoveDirectoryFromAppW, BOOL, (LPCWSTR));
        FN(k32, SetFileAttributesFromAppW, BOOL, (LPCWSTR, DWORD));
        FN(k32, GetFileAttributesExFromAppW, BOOL, (LPCWSTR, INT, PVOID));
        FN(k32, ReplaceFileFromAppW, BOOL, (LPCWSTR, LPCWSTR, LPCWSTR, DWORD, PVOID, PVOID));
        FN(k32, FindFirstFileExFromAppW, HANDLE, (LPCWSTR, INT, PVOID, INT, PVOID, DWORD));
        WIN32_FIND_DATAW fd;
        if (pCreateFileFromAppW) {
            h = pCreateFileFromAppW(in_tmp(L"a"), GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL); OK(h != INVALID_HANDLE_VALUE); CloseHandle(h);
            OK(pCopyFileFromAppW(in_tmp(L"a"), in_tmp(L"b"), TRUE)); FAILS(pCopyFileFromAppW(in_tmp(L"a"), in_tmp(L"b"), TRUE), ERROR_FILE_EXISTS);
            OK(pMoveFileFromAppW(in_tmp(L"b"), in_tmp(L"c"))); OK(!there(L"b") && there(L"c"));
            make(L"c", "new"); OK(pReplaceFileFromAppW(in_tmp(L"a"), in_tmp(L"c"), NULL, 0, NULL, NULL)); OK(!there(L"c"));
            OK(pGetFileAttributesExFromAppW(in_tmp(L"a"), 0, &d)); EQ(d.nFileSizeLow, 3);
            OK(pSetFileAttributesFromAppW(in_tmp(L"a"), FILE_ATTRIBUTE_READONLY)); FAILS(pDeleteFileFromAppW(in_tmp(L"a")), ERROR_ACCESS_DENIED);
            OK(pSetFileAttributesFromAppW(in_tmp(L"a"), FILE_ATTRIBUTE_NORMAL));
            h = pFindFirstFileExFromAppW(in_tmp(L"a*"), 1, &fd, 0, NULL, 2); OK(h != INVALID_HANDLE_VALUE); OK(!vx_wcsicmp(fd.cFileName, L"a")); FindClose(h);
            OK(pDeleteFileFromAppW(in_tmp(L"a")));
            OK(pCreateDirectoryFromAppW(in_tmp(L"d"), NULL)); OK(pRemoveDirectoryFromAppW(in_tmp(L"d")));
        }
    }
}

static volatile LONG g_apc;
static void CALLBACK apc(ULONG_PTR v) { g_apc += (LONG)v; }

/* the places and time zones Windows lists */
static BOOL (WINAPI *g_geo)(DWORD, void *, LPARAM);
static int g_geos, g_inner;
static BOOL CALLBACK geo_in(PWSTR n, LPARAM lp) { return ++g_inner < 3; }
static BOOL CALLBACK geo_out(PWSTR n, LPARAM lp) { if (!g_geos++) OK(g_geo(16, (void *)geo_in, 0)); return g_geos < 5; }
static void lists(void)
{
    FN(L"kernel32.dll", EnumSystemGeoNames, BOOL, (DWORD, void *, LPARAM));
    FN(L"advapi32.dll", EnumDynamicTimeZoneInformation, DWORD, (DWORD, void *));
    if (pEnumSystemGeoNames && !bp_wine) {                  /* (a call inside a call) */
        g_geo = pEnumSystemGeoNames;
        OK(pEnumSystemGeoNames(16, (void *)geo_out, 0)); EQ(g_inner, 3); EQ(g_geos, 5);
    }
    if (pEnumDynamicTimeZoneInformation) {                  /* none without its name, however long that is */
        DYNAMIC_TIME_ZONE_INFORMATION z;
        DWORD i;
        for (i = 0; !pEnumDynamicTimeZoneInformation(i, &z); i++)
            if (!z.StandardName[0] || !z.DaylightName[0]) { INFO(L"  %s has no name\r\n", z.TimeZoneKeyName); OK(!"a time zone has its name"); }
        OK(i > 50);
    }
}

void t_new11(void)
{
    FN(k32, QueryVirtualMemoryInformation, BOOL, (HANDLE, PVOID, INT, PVOID, SIZE_T, SIZE_T *));
    FN(k32, QueueUserAPC2, BOOL, (PAPCFUNC, HANDLE, ULONG_PTR, INT));
    FN(k32, SetProcessValidCallTargets, BOOL, (HANDLE, PVOID, SIZE_T, ULONG, PVOID));
    FN(k32, GetThreadEnabledXStateFeatures, DWORD64, (void));
    FN(k32, EnableProcessOptionalXStateFeatures, BOOL, (DWORD64));
    FN(k32, GetNumaNodeProcessorMask2, BOOL, (USHORT, PGROUP_AFFINITY, USHORT, PUSHORT));
    FN(k32, SetSystemTimeAdjustmentPrecise, BOOL, (DWORD64, BOOL));
    FN(k32, QueryAuxiliaryCounterFrequency, HRESULT, (PULONGLONG));
    FN(k32, GetCommPorts, ULONG, (PULONG, ULONG, PULONG));
    FN(k32, OpenCommPort, HANDLE, (ULONG, DWORD, DWORD));
    FN(k32, GetDeveloperDriveEnablementState, INT, (void));
    FN(k32, IsProcessInIsolatedContainer, HRESULT, (BOOL *));
    FN(k32, IsProcessInWDAGContainer, HRESULT, (PVOID, BOOL *));
    FN(k32, GetSystemWow64Directory2W, UINT, (PWSTR, UINT, WORD));
    FN(k32, GlobalAddAtomExW, ATOM, (LPCWSTR, DWORD));
    FN(k32, CeipIsOptedIn, BOOL, (void));
    FN(k32, QueryOptionalDelayLoadedAPI, BOOL, (HMODULE, LPCSTR, LPCSTR, DWORD));
    struct { PVOID base; ULONG prot, flags; SIZE_T size, commit; } r;
    SIZE_T n = 0;
    BYTE *p;
    HANDLE f, m;
    BOOL b;
    if (pQueryVirtualMemoryInformation) {
        p = VirtualAlloc(NULL, 0x20000, MEM_RESERVE, PAGE_READWRITE);
        VirtualAlloc(p + 0x3000, 0x2000, MEM_COMMIT, PAGE_READONLY);
        VirtualAlloc(p + 0x9000, 0x1000, MEM_COMMIT, PAGE_READWRITE);
        OK(pQueryVirtualMemoryInformation(GetCurrentProcess(), p + 0x4567, 0, &r, sizeof(r), &n));
        EQ(n, sizeof(r)); EQ(r.base, p); EQ(r.prot, PAGE_READWRITE); EQ(r.flags & 0x3F, 1); EQ(r.size, 0x20000); EQ(r.commit, 0x3000);
        FAILS(pQueryVirtualMemoryInformation(GetCurrentProcess(), p, 0, &r, 8, &n), ERROR_BAD_LENGTH);
        FAILS(pQueryVirtualMemoryInformation(GetCurrentProcess(), p, 7, &r, sizeof(r), &n), ERROR_INVALID_PARAMETER);
        VirtualFree(p, 0, MEM_RELEASE);
        OK(!pQueryVirtualMemoryInformation(GetCurrentProcess(), p, 0, &r, sizeof(r), &n));
        OK(pQueryVirtualMemoryInformation(GetCurrentProcess(), GetModuleHandleW(NULL), 0, &r, sizeof(r), NULL)); EQ(r.flags & 0x3F, 4); EQ(r.base, GetModuleHandleW(NULL));
        m = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 0x5000, NULL);
        p = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0); p[0] = 1;
        OK(pQueryVirtualMemoryInformation(GetCurrentProcess(), p, 0, &r, sizeof(r), &n)); EQ(r.flags & 0x3F, 8); EQ(r.size, 0x5000); EQ(r.commit, 0);
        UnmapViewOfFile(p); CloseHandle(m);
        make(L"map", "mapped");
        f = CreateFileW(in_tmp(L"map"), GENERIC_READ, 7, NULL, OPEN_EXISTING, 0, NULL);
        m = CreateFileMappingW(f, NULL, PAGE_WRITECOPY, 0, 0, NULL);
        p = MapViewOfFile(m, FILE_MAP_COPY, 0, 0, 0);
        OK(pQueryVirtualMemoryInformation(GetCurrentProcess(), p, 0, &r, sizeof(r), &n)); EQ(r.flags & 0x3F, 2); EQ(r.commit, 0x1000);
        p[0] = 1;
        OK(pQueryVirtualMemoryInformation(GetCurrentProcess(), p, 0, &r, sizeof(r), &n)); EQ(r.commit, 0x1000);
        UnmapViewOfFile(p); CloseHandle(m); CloseHandle(f); DeleteFileW(in_tmp(L"map"));
    }
    if (pQueueUserAPC2) {
        OK(pQueueUserAPC2(apc, GetCurrentThread(), 5, 0)); EQ(g_apc, 0); EQ(SleepEx(0, TRUE), WAIT_IO_COMPLETION); EQ(g_apc, 5);
        if (bp_vx) { FAILS(pQueueUserAPC2(apc, GetCurrentThread(), 5, 1), ERROR_NOT_SUPPORTED); EQ(g_apc, 5); }
    }
    if (pSetProcessValidCallTargets && bp_vx) { struct { ULONG_PTR off, flags; } t = { 0, 1 }; FAILS(pSetProcessValidCallTargets(GetCurrentProcess(), GetModuleHandleW(NULL), 0x1000, 1, &t), ERROR_INVALID_PARAMETER); }
    if (pGetThreadEnabledXStateFeatures) { EQ(pGetThreadEnabledXStateFeatures() & 3, 3); OK(pEnableProcessOptionalXStateFeatures(3)); if (bp_vx) FAILS(pEnableProcessOptionalXStateFeatures(1ULL << 40), ERROR_NOT_SUPPORTED); }
    if (pGetNumaNodeProcessorMask2) {
        GROUP_AFFINITY g[4];
        USHORT need = 9;
        DWORD_PTR mine, all;
        vx_memset(g, 0, sizeof(g));
        GetProcessAffinityMask(GetCurrentProcess(), &mine, &all);
        OK(pGetNumaNodeProcessorMask2(0, g, 4, &need)); EQ(need, 1); OK(g[0].Mask && !(g[0].Mask & ~all)); EQ(g[0].Group, 0);
        FAILS(pGetNumaNodeProcessorMask2(0, NULL, 0, &need), ERROR_INSUFFICIENT_BUFFER); EQ(need, 1);
        FAILS(pGetNumaNodeProcessorMask2(500, g, 4, &need), ERROR_INVALID_PARAMETER);
    }
    if (pSetSystemTimeAdjustmentPrecise) FAILS(pSetSystemTimeAdjustmentPrecise(0x100000000ULL * 5, FALSE), bp_vx ? ERROR_INVALID_PARAMETER : ERROR_PRIVILEGE_NOT_HELD);   /* never one that would work */
    if (pQueryAuxiliaryCounterFrequency && bp_vx) { ULONGLONG u; EQ(pQueryAuxiliaryCounterFrequency(&u), E_NOTIMPL); }
    if (pGetCommPorts) {
        ULONG ports[64], found = 99, e = pGetCommPorts(ports, 64, &found), i;
        OK(e == ERROR_SUCCESS || e == ERROR_FILE_NOT_FOUND);
        INFO(L"  %u serial ports, result %u\r\n", found, e);
        if (!e) { OK(found > 0 && found <= 64); for (i = 0; i < found && i < 64; i++) { WCHAR w[16], to[MAX_PATH]; wsprintfW(w, L"COM%u", ports[i]); OK(QueryDosDeviceW(w, to, MAX_PATH) != 0); }
                  EQ(pGetCommPorts(NULL, 0, &found), ERROR_MORE_DATA); OK(found > 0); }
        NOFILE(pOpenCommPort(250, GENERIC_READ, 0), ERROR_FILE_NOT_FOUND);
        NOFILE(pOpenCommPort(1, GENERIC_READ, FILE_FLAG_DELETE_ON_CLOSE), ERROR_INVALID_PARAMETER);
    }
    if (pGetDeveloperDriveEnablementState && bp_vx) EQ(pGetDeveloperDriveEnablementState(), 2);
    if (pIsProcessInIsolatedContainer) { b = 7; EQ(pIsProcessInIsolatedContainer(&b), S_OK); EQ(b, FALSE); b = 7; EQ(pIsProcessInWDAGContainer(NULL, &b), S_OK); EQ(b, FALSE); }
    if (pGetSystemWow64Directory2W) {
        WCHAR w[MAX_PATH], v[MAX_PATH];
        UINT k = GetSystemWow64DirectoryW(v, MAX_PATH);
        w[0] = 0; EQ(pGetSystemWow64Directory2W(w, MAX_PATH, IMAGE_FILE_MACHINE_I386), k); if (k) OK(!vx_wcsicmp(v, w));
        EQ(pGetSystemWow64Directory2W(w, MAX_PATH, IMAGE_FILE_MACHINE_ARMNT), 0);
    }
    if (pGlobalAddAtomExW) { ATOM a = pGlobalAddAtomExW(L"vx bptest", 0); OK(a >= 0xC000); EQ(GlobalFindAtomW(L"vx bptest"), a); GlobalDeleteAtom(a); }
    if (pCeipIsOptedIn) { b = pCeipIsOptedIn(); OK(b == TRUE || b == FALSE); INFO(L"  CEIP %u\r\n", b); }
    if (pQueryOptionalDelayLoadedAPI && bp_vx) {
        OK(pQueryOptionalDelayLoadedAPI(GetModuleHandleW(NULL), "version.dll", "GetFileVersionInfoSizeW", 0));
        FAILS(pQueryOptionalDelayLoadedAPI(GetModuleHandleW(NULL), "version.dll", "NoSuchFunction", 0), ERROR_PROC_NOT_FOUND);
        OK(!pQueryOptionalDelayLoadedAPI(GetModuleHandleW(NULL), "vxnone.dll", "X", 0));
    }
    lists();
}

/* packages: no desktop program is in one */
void t_package(void)
{
    typedef struct { UINT32 res, arch; UINT64 ver; PWSTR name, pub, rid, pid; } pkg;
    FN(k32, GetCurrentPackagePath2, LONG, (INT, UINT32 *, PWSTR));
    FN(k32, GetCurrentPackageInfo2, LONG, (UINT32, INT, UINT32 *, BYTE *, UINT32 *));
    FN(k32, GetPackagePathByFullName2, LONG, (PCWSTR, INT, UINT32 *, PWSTR));
    FN(k32, GetStagedPackagePathByFullName2, LONG, (PCWSTR, INT, UINT32 *, PWSTR));
    FN(k32, GetApplicationUserModelIdFromToken, LONG, (HANDLE, UINT32 *, PWSTR));
    FN(k32, GetStagedPackageOrigin, LONG, (PCWSTR, INT *));
    FN(k32, VerifyPackageRelativeApplicationId, LONG, (PCWSTR));
    FN(k32, VerifyApplicationUserModelId, LONG, (PCWSTR));
    FN(k32, VerifyPackageId, LONG, (const pkg *));
#define PKG L"No.Such.Package_1.2.3.4_x64__8wekyb3d8bbwe"
    UINT32 n = 0, c = 0;
    INT o;
    HANDLE t;
    if (pGetCurrentPackagePath2) { EQ(pGetCurrentPackagePath2(0, &n, NULL), 15700); EQ(pGetCurrentPackagePath2(1, &n, NULL), 15700); }
    n = 0;
    if (pGetCurrentPackageInfo2) EQ(pGetCurrentPackageInfo2(0x10, 0, &n, NULL, &c), 15700);
    n = 0;
    if (pGetPackagePathByFullName2 && !(bp_wine && pGetPackagePathByFullName2(PKG, 0, &n, NULL) == 15700)) EQ(pGetPackagePathByFullName2(PKG, 0, &n, NULL), ERROR_NOT_FOUND);
    n = 0;
    if (pGetStagedPackagePathByFullName2 && !(bp_wine && pGetStagedPackagePathByFullName2(PKG, 0, &n, NULL) == 15700)) EQ(pGetStagedPackagePathByFullName2(PKG, 0, &n, NULL), ERROR_NOT_FOUND);
    if (pGetStagedPackageOrigin) { EQ(pGetStagedPackageOrigin(PKG, &o), ERROR_NOT_FOUND); EQ(pGetStagedPackageOrigin(L"x", &o), ERROR_INVALID_PARAMETER); }
    if (pGetApplicationUserModelIdFromToken && OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) { n = 0; EQ(pGetApplicationUserModelIdFromToken(t, &n, NULL), 15703); CloseHandle(t); }
    if (pVerifyPackageRelativeApplicationId) { EQ(pVerifyPackageRelativeApplicationId(L"App.One"), 0); EQ(pVerifyPackageRelativeApplicationId(L"App One"), ERROR_INVALID_PARAMETER); EQ(pVerifyPackageRelativeApplicationId(L""), ERROR_INVALID_PARAMETER); }
    if (pVerifyApplicationUserModelId) { EQ(pVerifyApplicationUserModelId(L"No.Such.Package_8wekyb3d8bbwe!App"), 0); EQ(pVerifyApplicationUserModelId(L"No.Such.Package_8wekyb3d8bbwe"), ERROR_INVALID_PARAMETER); }
    if (pVerifyPackageId) {
        pkg p = { 0, 9, 1, L"No.Such.Package", NULL, NULL, L"8wekyb3d8bbwe" };
        EQ(pVerifyPackageId(&p), bp_vx ? 0 : pVerifyPackageId(&p)); p.arch = 77; EQ(pVerifyPackageId(&p), ERROR_INVALID_PARAMETER);
    }
}
