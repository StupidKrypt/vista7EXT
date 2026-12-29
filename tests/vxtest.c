/* Test program: imports newer-Windows functions straight from kernel32 and
 * user32, like a modern program would. On real Vista (and under the test's
 * fake "Vista" system folder) it only loads after vxpatch. */
#include "../src/common/vx.h"
#include "../src/common/console.h"
#include <objbase.h>
#ifndef JOB_OBJECT_UILIMIT_HANDLES                    /* (Wine's headers have not) */
#define JOB_OBJECT_UILIMIT_HANDLES 0x01
#define JOB_OBJECT_UILIMIT_DESKTOP 0x40
#endif
#include <winternl.h>
#include <oleauto.h>
#include <wbemcli.h>
#include <shlobj.h>
#include <propsys.h>
#include <dbghelp.h>
#include <wintrust.h>
#include <softpub.h>
#include <mmdeviceapi.h>
#include <audioclient.h>

/* The functions are declared by the SDK headers; the test links them
 * against its own import library that says they live in kernel32/user32. */

LONG WINAPI GetCurrentPackageFullName(UINT32 *, PWSTR);   /* appmodel.h */
void WINAPI RtlGetNtVersionNumbers(DWORD *, DWORD *, DWORD *);
DWORD WINAPI SHGetValueW(HKEY, LPCWSTR, LPCWSTR, DWORD *, void *, DWORD *);   /* shlwapi: a Windows DLL reads it */

static int fails;
#define CHECK(c, what) do { if (c) con_print(L"  ok    %s\r\n", what); else { con_print(L"  FAIL  %s\r\n", what); fails++; } } while (0)

static volatile LONG g_flag;
static SYNCHRONIZATION_BARRIER g_barrier;
static volatile LONG g_through;

static volatile LONG g_two, g_woke;
static DWORD WINAPI sleeper(LPVOID unused)
{
    LONG zero = 0;
    WaitOnAddress(&g_two, &zero, sizeof(zero), 5000);
    InterlockedIncrement(&g_woke);
    return 0;
}

static DWORD WINAPI waker(LPVOID p)
{
    Sleep(100);
    InterlockedExchange(&g_flag, 1);
    WakeByAddressAll((PVOID)&g_flag);
    return 0;
}

static DWORD WINAPI barrier_thread(LPVOID p)
{
    EnterSynchronizationBarrier(&g_barrier, 0);
    InterlockedIncrement(&g_through);
    return 0;
}

/* ---- /expectall: the same version everywhere a program may look ---------- */
#define CVKEY L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion"
static BOOL reg_sz(const WCHAR *name, WCHAR *out, DWORD cch)
{
    HKEY k;
    DWORD type, cb = (cch - 1) * sizeof(WCHAR);
    LONG r;
    out[0] = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, CVKEY, 0, KEY_QUERY_VALUE, &k)) return FALSE;
    r = RegQueryValueExW(k, name, NULL, &type, (BYTE *)out, &cb);
    RegCloseKey(k);
    if (r || type != REG_SZ) { out[0] = 0; return FALSE; }
    out[cb / sizeof(WCHAR)] = 0;
    return TRUE;
}

static BOOL reg_dw(const WCHAR *name, DWORD *v)
{
    HKEY k;
    DWORD type, cb = sizeof(*v);
    LONG r;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, CVKEY, 0, KEY_QUERY_VALUE, &k)) return FALSE;
    r = RegQueryValueExW(k, name, NULL, &type, (BYTE *)v, &cb);
    RegCloseKey(k);
    return !r && type == REG_DWORD;
}

static BOOL starts(const WCHAR *s, const WCHAR *p) { return !vx_wcsnicmp(s, p, vx_wcslen(p)); }
static BOOL has(const WCHAR *s, const WCHAR *w)
{
    SIZE_T n = vx_wcslen(w);
    for (; s && *s; s++) if (!vx_wcsnicmp(s, w, n)) return TRUE;
    return FALSE;
}

static const WCHAR *product_prefix(DWORD maj, DWORD min)
{
    if (maj >= 10) return L"Windows 10";       /* also Windows 11: Windows itself says "Windows 10" here */
    if (maj == 6 && min == 3) return L"Windows 8.1";
    if (maj == 6 && min == 2) return L"Windows 8";
    if (maj == 6 && min == 1) return L"Windows 7";
    return L"Windows Vista";
}

static void check_everywhere(DWORD maj, DWORD min, DWORD build)
{
    WCHAR want[32], v[260];
    DWORD a = 0, b = 0, c = 0, d;
    wsprintfW(want, L"%u", build);
    RtlGetNtVersionNumbers(&a, &b, &c);
    con_print(L"  info  RtlGetNtVersionNumbers %u.%u.%u\r\n", a, b, c & 0xFFFF);
    CHECK(a == maj && b == min && (c & 0xFFFF) == build, L"RtlGetNtVersionNumbers reports the chosen version");
    reg_sz(L"CurrentBuildNumber", v, 260);
    con_print(L"  info  registry CurrentBuildNumber %s\r\n", v);
    CHECK(!vx_wcsicmp(v, want), L"registry: CurrentBuildNumber is the chosen build");
    reg_sz(L"CurrentBuild", v, 260);
    /* Server 2008 SP2's updates to 2020 make Vista build 6003 and leave
     * CurrentBuild at 6002 (Windows' own values, read on Vista SP2 x64 with
     * KB4534303): asked for this Windows' own version, that is what it says */
    if (maj == 6 && !min && build == 6003 && !vx_wcsicmp(v, L"6002"))
        con_print(L"  info  registry CurrentBuild 6002, as Windows leaves it at build 6003\r\n");
    else CHECK(!vx_wcsicmp(v, want), L"registry: CurrentBuild is the chosen build");
    reg_sz(L"CurrentVersion", v, 260);
    con_print(L"  info  registry CurrentVersion %s\r\n", v);
    if (maj >= 10) {
        CHECK(!vx_wcsicmp(v, L"6.3"), L"registry: CurrentVersion 6.3, as Windows 10/11 have it");
        CHECK(reg_dw(L"CurrentMajorVersionNumber", &d) && d == maj, L"registry: CurrentMajorVersionNumber");
        CHECK(reg_dw(L"CurrentMinorVersionNumber", &d) && d == min, L"registry: CurrentMinorVersionNumber");
        reg_sz(L"DisplayVersion", v, 260);
        con_print(L"  info  registry DisplayVersion %s\r\n", v);
    } else {
        WCHAR cv[16];
        wsprintfW(cv, L"%u.%u", maj, min);
        CHECK(!vx_wcsicmp(v, cv), L"registry: CurrentVersion is the chosen version");
        CHECK(!reg_dw(L"CurrentMajorVersionNumber", &d), L"registry: no CurrentMajorVersionNumber (only Windows 10+ has it)");
    }
    reg_sz(L"ProductName", v, 260);
    con_print(L"  info  registry ProductName %s\r\n", v);
    CHECK(starts(v, product_prefix(maj, min)), L"registry: ProductName names the chosen Windows");
    {   /* read through a Windows DLL (shlwapi -> advapi32 -> ntdll) */
        DWORD type, cb = sizeof(v);
        v[0] = 0;
        SHGetValueW(HKEY_LOCAL_MACHINE, CVKEY, L"CurrentBuildNumber", &type, v, &cb);
        CHECK(!vx_wcsicmp(v, want), L"registry through Windows' shlwapi: CurrentBuildNumber is the chosen build");
    }
    {   /* WMI: Win32_OperatingSystem */
        IWbemLocator *loc = NULL;
        IWbemServices *svc = NULL;
        IEnumWbemClassObject *en = NULL;
        IWbemClassObject *o = NULL;
        ULONG got = 0;
        VARIANT var;
        BOOL ver = FALSE, bld = FALSE, cap = FALSE;
        BSTR ns = SysAllocString(L"ROOT\\CIMV2"), wql = SysAllocString(L"WQL"),
             q = SysAllocString(L"SELECT Version, BuildNumber, Caption FROM Win32_OperatingSystem");
        WCHAR wv[40];
        wsprintfW(wv, L"%u.%u.%u", maj, min, build);
        CoInitializeEx(NULL, COINIT_MULTITHREADED);
        CoInitializeSecurity(NULL, -1, NULL, NULL, RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE, NULL);
        if (SUCCEEDED(CoCreateInstance(&CLSID_WbemLocator, NULL, CLSCTX_INPROC_SERVER, &IID_IWbemLocator, (void **)&loc)) &&
            SUCCEEDED(loc->lpVtbl->ConnectServer(loc, ns, NULL, NULL, NULL, 0, NULL, NULL, &svc)) &&
            SUCCEEDED(CoSetProxyBlanket((IUnknown *)svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL, RPC_C_AUTHN_LEVEL_CALL,
                                        RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE)) &&
            SUCCEEDED(svc->lpVtbl->ExecQuery(svc, wql, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, NULL, &en)) &&
            SUCCEEDED(en->lpVtbl->Next(en, 20000, 1, &o, &got)) && got == 1) {
            VariantInit(&var);
            if (SUCCEEDED(o->lpVtbl->Get(o, L"Version", 0, &var, NULL, NULL)) && V_VT(&var) == VT_BSTR) {
                con_print(L"  info  WMI Version %s\r\n", V_BSTR(&var));
                ver = !vx_wcsicmp(V_BSTR(&var), wv);
            }
            VariantClear(&var);
            if (SUCCEEDED(o->lpVtbl->Get(o, L"BuildNumber", 0, &var, NULL, NULL)) && V_VT(&var) == VT_BSTR)
                bld = !vx_wcsicmp(V_BSTR(&var), want);
            VariantClear(&var);
            if (SUCCEEDED(o->lpVtbl->Get(o, L"Caption", 0, &var, NULL, NULL)) && V_VT(&var) == VT_BSTR) {
                con_print(L"  info  WMI Caption %s\r\n", V_BSTR(&var));
                cap = has(V_BSTR(&var), maj >= 10 ? (build >= 22000 ? L"Windows 11" : L"Windows 10") : product_prefix(maj, min));
            }
            VariantClear(&var);
            o->lpVtbl->Release(o);
        } else con_print(L"  info  WMI query failed\r\n");
        CHECK(ver, L"WMI Win32_OperatingSystem.Version is the chosen version");
        CHECK(bld, L"WMI Win32_OperatingSystem.BuildNumber is the chosen build");
        CHECK(cap, L"WMI Win32_OperatingSystem.Caption names the chosen Windows");
        if (en) en->lpVtbl->Release(en);
        if (svc) svc->lpVtbl->Release(svc);
        if (loc) loc->lpVtbl->Release(loc);
        SysFreeString(ns); SysFreeString(wql); SysFreeString(q);
    }
}

/* ---- behaviour checks --------------------------------------------------------
 * Each function is checked against what Microsoft documents for it. impl()
 * gives VistaExt's own implementation (NULL where this build forwards the
 * name to Windows), any() whichever one a program gets: Windows' own where
 * it has one, which then also confirms the expected answers. */
/* a DLL of VistaExt's: it carries the ownership marker (src/common/dll.rc,
 * RCDATA 100), which Windows' own DLLs of the same name (combase on 8) lack */
static BOOL vistaext_module(HMODULE m)
{
    HRSRC r = FindResourceW(m, MAKEINTRESOURCEW(100), (LPCWSTR)RT_RCDATA);
    HGLOBAL g = r ? LoadResource(m, r) : NULL;
    const char *s = g ? (const char *)LockResource(g) : NULL;
    static const char mark[] = "\nVistaExt-owned-file";
    DWORD i;
    if (!s || SizeofResource(m, r) < sizeof(mark) - 1) return FALSE;
    for (i = 0; i < sizeof(mark) - 1; i++) if (s[i] != mark[i]) return FALSE;
    return TRUE;
}

static FARPROC impl(const WCHAR *dll, const char *name)
{
    HMODULE m = LoadLibraryW(dll);
    FARPROC p = m ? GetProcAddress(m, name) : NULL;
    MEMORY_BASIC_INFORMATION mbi;
    if (!p || !vistaext_module(m)) return NULL;
    if (!VirtualQuery((void *)p, &mbi, sizeof(mbi)) || mbi.AllocationBase != (void *)m) return NULL;
    return p;                                   /* code inside the companion: VistaExt's own */
}

static struct { LONG (WINAPI *f)(HKEY, BOOL, DWORD, HANDLE, BOOL); HKEY key; HANDLE ev; LONG r; } g_notify;
static DWORD WINAPI notify_from_thread(LPVOID unused)
{
    g_notify.r = g_notify.f(g_notify.key, TRUE, REG_NOTIFY_CHANGE_LAST_SET | 0x10000000, g_notify.ev, TRUE);
    return 0;
}

static FARPROC any(const WCHAR *dll, const char *name)
{
    HMODULE m = GetModuleHandleW(dll);
    if (!m) m = LoadLibraryW(dll);
    return m ? GetProcAddress(m, name) : NULL;
}

static BOOL CALLBACK count_module(PCSTR name, DWORD64 base, ULONG size, PVOID n) { ++*(DWORD *)n; return TRUE; }
static BOOL on_wine(void) { return GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != NULL; }

/* What parts of Discord (discord_utils, discord_voice), Spotify and the Epic
 * Games Launcher import, and would not load without. */
/* a text for DirectWrite's font fallback (IDWriteTextAnalysisSource) */
typedef struct { const void *const *vtbl; const WCHAR *t; UINT32 n; } dw_source;
static HRESULT STDMETHODCALLTYPE dw_query(dw_source *s, REFIID iid, void **out) { *out = s; return S_OK; }
static ULONG STDMETHODCALLTYPE dw_ref(dw_source *s) { return 1; }
static HRESULT STDMETHODCALLTYPE dw_text(dw_source *s, UINT32 pos, const WCHAR **t, UINT32 *n)
{
    *t = pos < s->n ? s->t + pos : NULL;
    *n = pos < s->n ? s->n - pos : 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE dw_before(dw_source *s, UINT32 pos, const WCHAR **t, UINT32 *n)
{
    *t = pos && pos <= s->n ? s->t : NULL;
    *n = pos && pos <= s->n ? pos : 0;
    return S_OK;
}
static int STDMETHODCALLTYPE dw_reading(dw_source *s) { return 0; }
static HRESULT STDMETHODCALLTYPE dw_locale(dw_source *s, UINT32 pos, UINT32 *n, const WCHAR **l) { *n = s->n - pos; *l = L"en-us"; return S_OK; }
static HRESULT STDMETHODCALLTYPE dw_numbers(dw_source *s, UINT32 pos, UINT32 *n, void **o) { *n = s->n - pos; *o = NULL; return S_OK; }
static const void *const g_dw_source[8] = {
    (void *)dw_query, (void *)dw_ref, (void *)dw_ref, (void *)dw_text, (void *)dw_before, (void *)dw_reading, (void *)dw_locale, (void *)dw_numbers
};

/* Functions added for programs made for Windows 7-11 (kernel32, ntdll, user32,
 * and names found in another DLL than VistaExt has them in). */
static void test_newer_apis(void)
{
    FARPROC p;
    /* time zones by year: the same as the forms without Ex for the current zone */
    {
        BOOL (WINAPI *toloc)(const void *, const SYSTEMTIME *, SYSTEMTIME *) = (void *)any(L"kernel32.dll", "SystemTimeToTzSpecificLocalTimeEx");
        BOOL (WINAPI *toutc)(const void *, const SYSTEMTIME *, SYSTEMTIME *) = (void *)any(L"kernel32.dll", "TzSpecificLocalTimeToSystemTimeEx");
        SYSTEMTIME utc = { 2024, 7, 0, 15, 12, 30, 0, 0 }, a, b, back;
        CHECK(toloc && toutc, L"SystemTimeToTzSpecificLocalTimeEx and TzSpecificLocalTimeToSystemTimeEx are found through kernel32");
        if (toloc && toutc) {
            CHECK(toloc(NULL, &utc, &a) && SystemTimeToTzSpecificLocalTime(NULL, &utc, &b) &&
                  a.wHour == b.wHour && a.wMinute == b.wMinute && a.wDay == b.wDay, L"SystemTimeToTzSpecificLocalTimeEx: the current zone's time");
            CHECK(toutc(NULL, &a, &back) && back.wHour == utc.wHour && back.wMinute == utc.wMinute && back.wDay == utc.wDay,
                  L"TzSpecificLocalTimeToSystemTimeEx: back to the same UTC time");
        }
    }
    /* the sort version: the current one is valid, another major one is not */
    {
        DWORD (WINAPI *valid)(NLS_FUNCTION, LPCWSTR, NLSVERSIONINFOEX *) = (void *)any(L"kernel32.dll", "IsValidNLSVersion");
        NLSVERSIONINFOEX v;
        CHECK(valid != NULL, L"IsValidNLSVersion is found through kernel32");
        memset(&v, 0, sizeof(v));
        v.dwNLSVersionInfoSize = sizeof(v);
        if (valid && GetNLSVersionEx(COMPARE_STRING, L"en-US", &v)) {
            CHECK(valid(COMPARE_STRING, L"en-US", &v), L"IsValidNLSVersion: the current sort version is valid");
            v.dwNLSVersion += 0x10000;
            CHECK(!valid(COMPARE_STRING, L"en-US", &v), L"IsValidNLSVersion: another one is not");
        }
    }
    /* the space on the system drive in allocation units */
    {
        typedef struct { ULONGLONG u[11]; DWORD spc, bps; } dsi_t;
        HRESULT (WINAPI *dsi)(LPCWSTR, dsi_t *) = (void *)any(L"kernel32.dll", "GetDiskSpaceInformationW");
        dsi_t d;
        WCHAR root[MAX_PATH] = L"C:\\";
        if (GetSystemDirectoryW(root, MAX_PATH) >= 3) root[3] = 0;     /* "C:\" of the system drive */
        CHECK(dsi != NULL, L"GetDiskSpaceInformationW is found through kernel32");
        if (dsi) {
            memset(&d, 0xCC, sizeof(d));
            CHECK(dsi(root, &d) == S_OK && d.bps && d.spc && d.u[3] && d.u[4] <= d.u[3] && d.u[1] <= d.u[0] &&
                  d.u[6] == d.u[0] - d.u[1], L"GetDiskSpaceInformationW: units, sizes and what is used fit together");
            CHECK(dsi(L"Q:\\no\\such\\volume\\", &d) != S_OK, L"GetDiskSpaceInformationW: no such volume");
        }
    }
    p = any(L"kernel32.dll", "ReadDirectoryChangesExW");
    CHECK(p && !((BOOL (WINAPI *)(HANDLE, void *, DWORD, BOOL, DWORD, DWORD *, void *, void *, int))p)(NULL, NULL, 0, FALSE, 1, NULL, NULL, NULL, 2) &&
          GetLastError() == ERROR_NOT_SUPPORTED, L"ReadDirectoryChangesExW: the extended records are refused, for the plain ones");
    {
        HRESULT (WINAPI *guest)(USHORT, BOOL *) = (void *)any(L"kernel32.dll", "IsWow64GuestMachineSupported");
        BOOL b = TRUE, wow = FALSE;
        SYSTEM_INFO si;
        GetNativeSystemInfo(&si);
        CHECK(guest && guest(0xAA64, &b) == S_OK && !b, L"IsWow64GuestMachineSupported: no ARM64 programs");
        if (guest) CHECK(guest(IMAGE_FILE_MACHINE_I386, &b) == S_OK && b == (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64),
                         L"IsWow64GuestMachineSupported: 32-bit programs exactly on 64-bit Windows");
        (void)wow;
    }
    {
        BOOL (WINAPI *crit)(HANDLE, PBOOL) = (void *)any(L"kernel32.dll", "IsProcessCritical");
        BOOL c = TRUE;
        CHECK(crit && crit(GetCurrentProcess(), &c) && !c, L"IsProcessCritical: this program is not critical");
    }
    p = any(L"kernel32.dll", "IsEnclaveTypeSupported");
    CHECK(p && !((BOOL (WINAPI *)(DWORD))p)(1) && GetLastError() == ERROR_NOT_SUPPORTED, L"IsEnclaveTypeSupported: no enclaves");
    {
        BOOL (WINAPI *vhd)(PBOOL) = (void *)any(L"kernel32.dll", "IsNativeVhdBoot");
        BOOL b = TRUE, wow = FALSE, r;
        IsWow64Process(GetCurrentProcess(), &wow);
        SetLastError(0);
        r = vhd && vhd(&b);
        /* Windows 8 and 8.1's own (VistaExt leaves it to them) fails in a
         * 32-bit program on 64-bit Windows, with ERROR_INVALID_PARAMETER:
         * seen in the VMs, both versions, Dec 2026 */
        if (vhd && !r && wow && VX_KUSER_NT_MAJOR == 6 && VX_KUSER_NT_MINOR >= 2 && GetLastError() == ERROR_INVALID_PARAMETER)
            con_print(L"  info  IsNativeVhdBoot: Windows' own fails in 32-bit programs on 64-bit Windows 8 and 8.1 (error 87)\r\n");
        else
            CHECK(r && !b, L"IsNativeVhdBoot: not started from a virtual disk");
    }
    /* app-model names: the package's parts and back */
    {
        LONG (WINAPI *idf)(PCWSTR, UINT32, UINT32 *, BYTE *) = (void *)any(L"kernel32.dll", "PackageIdFromFullName");
        LONG (WINAPI *fid)(const void *, UINT32 *, PWSTR) = (void *)any(L"kernel32.dll", "PackageFullNameFromId");
        LONG (WINAPI *npf)(PCWSTR, UINT32 *, PWSTR, UINT32 *, PWSTR) = (void *)any(L"kernel32.dll", "PackageNameAndPublisherIdFromFamilyName");
        LONG (WINAPI *fmt)(PCWSTR, PCWSTR, UINT32 *, PWSTR) = (void *)any(L"kernel32.dll", "FormatApplicationUserModelId");
        LONG (WINAPI *prs)(PCWSTR, UINT32 *, PWSTR, UINT32 *, PWSTR) = (void *)any(L"kernel32.dll", "ParseApplicationUserModelId");
        static const WCHAR full[] = L"Microsoft.WindowsTerminal_1.18.2822.0_x64__8wekyb3d8bbwe";
        BYTE buf[512];
        WCHAR a[128], b[128];
        UINT32 n = sizeof(buf), na, nb;
        CHECK(idf && fid && npf && fmt && prs, L"PackageFullNameFromId, PackageNameAndPublisherIdFromFamilyName, Format/ParseApplicationUserModelId are found through kernel32");
        if (idf && fid && idf(full, 0, &n, buf) == ERROR_SUCCESS) {
            na = 0;
            CHECK(fid(buf, &na, NULL) == ERROR_INSUFFICIENT_BUFFER && na == ARRAYSIZE(full), L"PackageFullNameFromId: the length");
            na = ARRAYSIZE(a);
            CHECK(fid(buf, &na, a) == ERROR_SUCCESS && !lstrcmpW(a, full), L"PackageFullNameFromId: the name it was made from");
        }
        if (npf) {
            na = ARRAYSIZE(a); nb = ARRAYSIZE(b);
            CHECK(npf(L"Microsoft.WindowsTerminal_8wekyb3d8bbwe", &na, a, &nb, b) == ERROR_SUCCESS &&
                  !lstrcmpW(a, L"Microsoft.WindowsTerminal") && !lstrcmpW(b, L"8wekyb3d8bbwe") && na == 26 && nb == 14,
                  L"PackageNameAndPublisherIdFromFamilyName: both parts");
            na = 1; nb = 1;
            CHECK(npf(L"Microsoft.WindowsTerminal_8wekyb3d8bbwe", &na, a, &nb, b) == ERROR_INSUFFICIENT_BUFFER && na == 26 && nb == 14,
                  L"PackageNameAndPublisherIdFromFamilyName: the lengths");
            CHECK(npf(L"nounderscore", &na, a, &nb, b) == ERROR_INVALID_PARAMETER, L"PackageNameAndPublisherIdFromFamilyName: not a family name");
        }
        if (fmt && prs) {
            na = ARRAYSIZE(a);
            CHECK(fmt(L"Microsoft.WindowsTerminal_8wekyb3d8bbwe", L"App", &na, a) == ERROR_SUCCESS &&
                  !lstrcmpW(a, L"Microsoft.WindowsTerminal_8wekyb3d8bbwe!App"), L"FormatApplicationUserModelId");
            na = ARRAYSIZE(b); nb = 8;
            CHECK(prs(a, &na, b, &nb, a + 100) == ERROR_SUCCESS && !lstrcmpW(b, L"Microsoft.WindowsTerminal_8wekyb3d8bbwe") &&
                  !lstrcmpW(a + 100, L"App"), L"ParseApplicationUserModelId");
            CHECK(fmt(L"Microsoft.WindowsTerminal_8wekyb3d8bbwe", L"no!", &na, a) == ERROR_INVALID_PARAMETER,
                  L"FormatApplicationUserModelId: not an application id");
        }
    }
    /* a thread pool's stack sizes: what was set is what is asked */
    {
        typedef struct { SIZE_T reserve, commit; } st_t;
        BOOL (WINAPI *set)(PTP_POOL, st_t *) = (void *)any(L"kernel32.dll", "SetThreadpoolStackInformation");
        BOOL (WINAPI *qry)(PTP_POOL, st_t *) = (void *)any(L"kernel32.dll", "QueryThreadpoolStackInformation");
        PTP_POOL pool = CreateThreadpool(NULL);
        st_t s = { 1 << 20, 64 << 10 }, q = { 0, 0 };
        CHECK(set && qry, L"Set/QueryThreadpoolStackInformation are found through kernel32");
        if (set && qry && pool)
            CHECK(set(pool, &s) && qry(pool, &q) && q.reserve == s.reserve && q.commit == s.commit, L"QueryThreadpoolStackInformation gives what was set");
        if (pool) CloseThreadpool(pool);
    }
    /* ntdll */
    {
        BOOLEAN (NTAPI *zero)(const void *, SIZE_T) = (void *)any(L"ntdll.dll", "RtlIsZeroMemory");
        NTSTATUS (NTAPI *to8)(STRING *, const UNICODE_STRING *, BOOLEAN) = (void *)any(L"ntdll.dll", "RtlUnicodeStringToUTF8String");
        NTSTATUS (NTAPI *to16)(UNICODE_STRING *, const STRING *, BOOLEAN) = (void *)any(L"ntdll.dll", "RtlUTF8StringToUnicodeString");
        void (NTAPI *free8)(STRING *) = (void *)any(L"ntdll.dll", "RtlFreeUTF8String");
        BOOLEAN (NTAPI *cur)(HANDLE) = (void *)any(L"ntdll.dll", "RtlIsCurrentProcess");
        static const BYTE zeros[37], one[37] = { [36] = 1 };
        static const WCHAR w[] = { 'a', 0xE4, 0x20AC, 0xD83D, 0xDE00, 0 };
        UNICODE_STRING us = { sizeof(w) - 2, sizeof(w), (PWSTR)w }, back = { 0, 0, NULL };
        STRING u8 = { 0, 0, NULL };
        CHECK(zero && zero(zeros, sizeof(zeros)) && !zero(one, sizeof(one)) && zero(one + 1, 35), L"RtlIsZeroMemory");
        CHECK(to8 && to16 && free8, L"RtlUnicodeStringToUTF8String, RtlUTF8StringToUnicodeString, RtlFreeUTF8String are found through ntdll");
        if (to8 && to16 && free8) {
            CHECK(to8(&u8, &us, TRUE) == 0 && u8.Length == 10 && !memcmp(u8.Buffer, "a\xC3\xA4\xE2\x82\xAC\xF0\x9F\x98\x80", 10),
                  L"RtlUnicodeStringToUTF8String: a new string with the text");
            CHECK(to16(&back, &u8, TRUE) == 0 && back.Length == us.Length && !memcmp(back.Buffer, w, us.Length),
                  L"RtlUTF8StringToUnicodeString: the same text again");
            free8(&u8);
            CHECK(!u8.Buffer, L"RtlFreeUTF8String");
            if (back.Buffer) HeapFree(GetProcessHeap(), 0, back.Buffer);
        }
        CHECK(cur && cur(GetCurrentProcess()) && !cur(NULL), L"RtlIsCurrentProcess");
    }
    /* user32 */
    p = any(L"user32.dll", "GetDialogDpiChangeBehavior");
    CHECK(p && ((int (WINAPI *)(HWND))p)(GetDesktopWindow()) == 0, L"GetDialogDpiChangeBehavior: the default");
    /* names Windows 10 has in another DLL than VistaExt (tools/gen.py CROSS) */
    {
        DWORD (WINAPI *etz)(DWORD, DYNAMIC_TIME_ZONE_INFORMATION *) = (void *)any(L"advapi32.dll", "EnumDynamicTimeZoneInformation");
        BOOL (WINAPI *ctm)(HANDLE, PSID, DWORD, PBOOL) = (void *)any(L"kernel32.dll", "CheckTokenMembershipEx");
        /* (powrvx is a VX_FEW companion: a program's imports of powrprof reach it,
         * GetProcAddress on powrprof gets Windows' answer. So: powrvx, as an
         * import rewritten by VistaExt finds it; build.sh's fewcheck makes sure
         * the name is one VistaExt rewrites) */
        int (WINAPI *role)(ULONG) = (void *)any(L"powrvx.dll", "PowerDeterminePlatformRoleEx");
        DYNAMIC_TIME_ZONE_INFORMATION tz;
        SID_IDENTIFIER_AUTHORITY world = { SECURITY_WORLD_SID_AUTHORITY };
        PSID everyone = NULL;
        BOOL member = FALSE;
        CHECK(etz && etz(0, &tz) == ERROR_SUCCESS && tz.TimeZoneKeyName[0], L"advapi32!EnumDynamicTimeZoneInformation: the first zone");
        AllocateAndInitializeSid(&world, 1, SECURITY_WORLD_RID, 0, 0, 0, 0, 0, 0, 0, &everyone);
        CHECK(ctm && everyone && ctm(NULL, everyone, 0, &member) && member, L"kernel32!CheckTokenMembershipEx: everyone is in Everyone");
        if (everyone) FreeSid(everyone);
        CHECK(role && role(2) >= 0 && role(2) <= 8, L"powrvx!PowerDeterminePlatformRoleEx (powrprof's imports): a platform role");
    }
    /* what Edge Update (Omaha) looks up at run time: without OOBEComplete its
     * install from Edge's .msi stopped with 0x8007007F */
    {
        BOOL (WINAPI *oobe)(BOOL *) = (void *)any(L"kernel32.dll", "OOBEComplete");
        LONG (NTAPI *fam)(DWORD *, DWORD *, WCHAR *, WCHAR *) = (void *)any(L"ntdll.dll", "RtlConvertDeviceFamilyInfoToString");
        BOOL done = FALSE;
        DWORD nfam = 0, nform = 0;
        WCHAR f1[32], f2[32];
        CHECK(oobe && oobe(&done) && done, L"kernel32!OOBEComplete: Windows' setup is done");
        CHECK(oobe && !oobe(NULL) && GetLastError() == ERROR_INVALID_PARAMETER, L"OOBEComplete: no place for the answer, an error");
        CHECK(fam && fam(&nfam, &nform, NULL, NULL) == (LONG)0xC0000023 && nfam == sizeof(L"Windows.Desktop") && nform == sizeof(L"Unknown"),
              L"ntdll!RtlConvertDeviceFamilyInfoToString: the sizes it needs");
        nfam = sizeof(f1); nform = sizeof(f2);
        CHECK(fam && fam(&nfam, &nform, f1, f2) == 0 && !lstrcmpW(f1, L"Windows.Desktop") && !lstrcmpW(f2, L"Unknown"),
              L"RtlConvertDeviceFamilyInfoToString: Windows.Desktop, Unknown");
    }
}


/* ActivateAudioInterfaceAsync's caller (Windows 8): an agile completion
 * handler, told on another thread (Wine's uuid library lacks these two) */
static const GUID k_iid_aa_handler = { 0x41d949ab, 0x9862, 0x444a, { 0x80, 0xf6, 0xc2, 0x61, 0x33, 0x4d, 0xa5, 0xeb } };
static const GUID k_iid_audioclient = { 0x1cb9ad4c, 0xdbfa, 0x4c32, { 0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2 } };
typedef struct { IActivateAudioInterfaceCompletionHandler h; HANDLE done; DWORD thread; LONG calls; } aa_handler;
static HRESULT STDMETHODCALLTYPE aa_qi(IActivateAudioInterfaceCompletionHandler *t, REFIID iid, void **out)
{
    if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &IID_IAgileObject) ||
        IsEqualIID(iid, &k_iid_aa_handler)) { *out = t; return S_OK; }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE aa_ref(IActivateAudioInterfaceCompletionHandler *t) { return 1; }
static HRESULT STDMETHODCALLTYPE aa_done(IActivateAudioInterfaceCompletionHandler *t, IActivateAudioInterfaceAsyncOperation *op)
{
    aa_handler *a = (aa_handler *)t;
    a->thread = GetCurrentThreadId();
    InterlockedIncrement(&a->calls);
    SetEvent(a->done);
    return S_OK;
}
static IActivateAudioInterfaceCompletionHandlerVtbl aa_vtbl = { aa_qi, aa_ref, aa_ref, aa_done };

static HANDLE g_http_done;
static void CALLBACK http_status(void *h, DWORD_PTR ctx, DWORD status, void *info, DWORD len) { SetEvent(g_http_done); }

/* functions Microsoft's import libraries ask for by number */
static void test_numbers(void)
{
    static const struct { int n; const char *name; } xi[] = { { 2, "XInputGetState" }, { 3, "XInputSetState" }, { 4, "XInputGetCapabilities" },
        { 5, "XInputEnable" }, { 7, "XInputGetBatteryInformation" }, { 8, "XInputGetKeystroke" }, { 10, "XInputGetAudioDeviceIds" }, { 100, "XInputGetStateEx" } };
    HMODULE x, m, dev;
    unsigned i, same = 0;
    FARPROC f;
    if (VX_KUSER_NT_MAJOR == 6 && VX_KUSER_NT_MINOR >= 2) return;                    /* Windows 8 has both itself */
    x = LoadLibraryW(L"xinpvx.dll"); m = LoadLibraryW(L"mmdvx.dll"); dev = LoadLibraryW(L"mmdevapi.dll");
    for (i = 0; i < 8; i++) same += x && (f = GetProcAddress(x, xi[i].name)) && f == GetProcAddress(x, (LPCSTR)(ULONG_PTR)xi[i].n);
    CHECK(same == 8, L"xinput1_4: its functions have Windows' numbers");
    f = m ? GetProcAddress(m, "ActivateAudioInterfaceAsync") : NULL;
    CHECK(f && GetProcAddress(m, (LPCSTR)17) == f, L"mmdvx: ActivateAudioInterfaceAsync is number 17");
    CHECK(f && dev && GetProcAddress(dev, (LPCSTR)17) == f, L"mmdevapi #17 (delay-loaded: Chromium, xaudio2_9redist) is ActivateAudioInterfaceAsync");
}

static void test_activate_audio(void)
{
    typedef HRESULT (WINAPI *act_t)(LPCWSTR, REFIID, PROPVARIANT *, IActivateAudioInterfaceCompletionHandler *,
                                    IActivateAudioInterfaceAsyncOperation **);
    act_t act = (act_t)impl(L"mmdvx.dll", "ActivateAudioInterfaceAsync");
    static aa_handler a;                                /* (not on the stack: it is released after it was told) */
    IActivateAudioInterfaceAsyncOperation *op = NULL;
    HRESULT hr, res = E_FAIL;
    IUnknown *got = (IUnknown *)1;
    /* Discord Phoenix's discord_media_core.dll imports it from mmdevapi (Vista, 7; Windows 8 has it itself) */
    if (VX_KUSER_NT_MAJOR == 6 && VX_KUSER_NT_MINOR >= 2) return;
    CHECK(act != NULL, L"mmdvx: ActivateAudioInterfaceAsync (Windows 8's, for mmdevapi's imports)");
    CHECK(any(L"mmdvx.dll", "DllGetClassObject") != NULL, L"mmdvx: mmdevapi's own functions forwarded");
    if (!act) return;
    a.h.lpVtbl = &aa_vtbl;
    a.done = CreateEventW(NULL, TRUE, FALSE, NULL);
    a.thread = 0;
    a.calls = 0;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    hr = act(L"{E6327CAD-DCEC-4949-AE8A-991E976A79D2}", &k_iid_audioclient, NULL, &a.h, &op);
    CHECK(hr == S_OK && op, L"ActivateAudioInterfaceAsync: the default speakers (DEVINTERFACE_AUDIO_RENDER) are asked for");
    if (hr == S_OK && op) {
        DWORD w = WaitForSingleObject(a.done, 10000);
        CHECK(!w && a.calls == 1 && a.thread != GetCurrentThreadId(),
              L"ActivateAudioInterfaceAsync: the handler is told once, on another thread");
        hr = op->lpVtbl->GetActivateResult(op, &res, &got);
        con_print(L"  info  ActivateAudioInterfaceAsync: 0x%08x (0x%08x is \"no such device\")\r\n", (UINT)res, (UINT)HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
        CHECK(hr == S_OK && (SUCCEEDED(res) ? got != NULL : got == NULL) && res != E_NOTIMPL,
              L"GetActivateResult: an IAudioClient, or Windows' reason (no audio device)");
        if (SUCCEEDED(res) && got) {
            IAudioClient *ac = NULL;
            CHECK(SUCCEEDED(got->lpVtbl->QueryInterface(got, &k_iid_audioclient, (void **)&ac)) && ac,
                  L"GetActivateResult: what it gives is an IAudioClient");
            if (ac) ac->lpVtbl->Release(ac);
            got->lpVtbl->Release(got);
        }
        op->lpVtbl->Release(op);
    }
    op = (IActivateAudioInterfaceAsyncOperation *)1;
    CHECK(FAILED(act(L"{E6327CAD-DCEC-4949-AE8A-991E976A79D2}", &k_iid_audioclient, NULL, NULL, &op)),
          L"ActivateAudioInterfaceAsync: no handler, an error");
    CHECK(FAILED(act(NULL, &k_iid_audioclient, NULL, &a.h, &op)), L"ActivateAudioInterfaceAsync: no device, an error");
    /* Windows 10's process loopback ("VAD\\Process_Loopback"): told it fails */
    ResetEvent(a.done);
    op = NULL;
    hr = act(L"VAD\\Process_Loopback", &k_iid_audioclient, NULL, &a.h, &op);
    if (hr == S_OK && op) {
        res = S_OK; got = (IUnknown *)1;
        WaitForSingleObject(a.done, 10000);
        CHECK(op->lpVtbl->GetActivateResult(op, &res, &got) == S_OK && FAILED(res) && !got,
              L"ActivateAudioInterfaceAsync: Windows 10's process loopback fails through the handler");
        op->lpVtbl->Release(op);
    } else CHECK(FAILED(hr), L"ActivateAudioInterfaceAsync: Windows 10's process loopback fails");
    CoUninitialize();
    CloseHandle(a.done);
}

static void test_program_imports(void)
{
    typedef struct { UINT h; LUID luid; ULONG sources; BOOL ppr; } info_t;
    typedef struct { ULONG n; info_t a[16]; } enum_t;
    typedef struct { LUID luid; UINT h; } open_t;
    LONG (WINAPI *en)(enum_t *) = (LONG (WINAPI *)(enum_t *))any(L"gdi32.dll", "D3DKMTEnumAdapters");
    LONG (WINAPI *op)(open_t *) = (LONG (WINAPI *)(open_t *))any(L"gdi32.dll", "D3DKMTOpenAdapterFromLuid");
    LONG (WINAPI *cl)(const UINT *) = (LONG (WINAPI *)(const UINT *))any(L"gdi32.dll", "D3DKMTCloseAdapter");
    HRESULT (WINAPI *inc)(HANDLE *) = (HRESULT (WINAPI *)(HANDLE *))any(L"ole32.dll", "CoIncrementMTAUsage");
    HRESULT (WINAPI *dec)(HANDLE) = (HRESULT (WINAPI *)(HANDLE))any(L"ole32.dll", "CoDecrementMTAUsage");
    FARPROC p;
    HMODULE m;

    CHECK(en && op, L"D3DKMTEnumAdapters and D3DKMTOpenAdapterFromLuid are found through gdi32");
    if (en && op && cl) {
        static enum_t e;
        open_t o;
        ULONG i, good = 0;
        LONG st = en(&e);
        con_print(L"  info  D3DKMTEnumAdapters: 0x%08x, %u card(s) with a Vista driver\r\n", (UINT)st, st ? 0 : e.n);
        for (i = 0; !st && i < e.n && i < 16; i++) {
            o.luid = e.a[i].luid;
            o.h = 0;
            if (!op(&o) && o.h) { good++; cl(&o.h); }
            cl(&e.a[i].h);
        }
        CHECK(st || good == e.n, L"D3DKMTOpenAdapterFromLuid opens each card D3DKMTEnumAdapters lists");
        o.luid.LowPart = 0xFFFFFFF0; o.luid.HighPart = 0x7FFFFFF0; o.h = 0;
        CHECK(op(&o) < 0, L"D3DKMTOpenAdapterFromLuid: an unknown card is refused");
    }

    /* Windows 8.1: Discord's video-codec-probe.exe imports it (Chromium asks
     * whether a card can show video on an overlay plane) */
    p = any(L"gdi32.dll", "D3DKMTGetMultiPlaneOverlayCaps");
    CHECK(p != NULL, L"D3DKMTGetMultiPlaneOverlayCaps is found through gdi32");
    if (p) {
        struct { UINT h, src, planes, rgb, yuv, caps; float stretch, shrink; } c;
        vx_memset(&c, 0xAB, sizeof(c));
        c.h = 0; c.src = 0;
        CHECK(((LONG (WINAPI *)(void *))p)(&c) < 0, L"D3DKMTGetMultiPlaneOverlayCaps: no overlay planes here (an error)");
        CHECK(((LONG (WINAPI *)(void *))p)(NULL) < 0, L"D3DKMTGetMultiPlaneOverlayCaps: no place for the answer, an error");
    }

    test_activate_audio();
    test_numbers();
    {
        FARPROC own = impl(L"bcryvx.dll", "BCryptHash");
        CHECK(own && any(L"ncryvx.dll", "BCryptHash") == own && any(L"ncryvx.dll", "BCryptCreateHash") == impl(L"bcryvx.dll", "BCryptCreateHash"),
              L"ncrypt's BCrypt functions are VistaExt's (the Rockstar Games Launcher asks there)");
    }

    CHECK(inc && dec, L"CoIncrementMTAUsage and CoDecrementMTAUsage are found through ole32");
    if (inc && dec) {
        HANDLE c = NULL;
        HRESULT hr = inc(&c);
        CHECK(hr == S_OK && c, L"CoIncrementMTAUsage (ole32)");
        if (hr == S_OK) CHECK(dec(c) == S_OK, L"CoDecrementMTAUsage (ole32)");
    }

    if ((m = LoadLibraryW(L"d3d11.dll"))) {
        void *out = (void *)1;
        p = GetProcAddress(m, "CreateDirect3D11DeviceFromDXGIDevice");
        CHECK(p != NULL, L"CreateDirect3D11DeviceFromDXGIDevice is found through d3d11");
        if (p) CHECK(FAILED(((HRESULT (WINAPI *)(void *, void **))p)(NULL, &out)), L"CreateDirect3D11DeviceFromDXGIDevice: no device, no wrapper");
    } else con_print(L"  info  (no d3d11.dll here)\r\n");

    p = any(L"advapi32.dll", "EnableTraceEx2");
    CHECK(p != NULL, L"EnableTraceEx2 is found through advapi32");
    if (p && !on_wine()) {
        typedef ULONG (WINAPI *et2_fn)(ULONG64, const GUID *, ULONG, UCHAR, ULONGLONG, ULONGLONG, ULONG, void *);
        typedef ULONG (WINAPI *st_fn)(ULONG64 *, LPCWSTR, void *);
        typedef ULONG (WINAPI *ct_fn)(ULONG64, LPCWSTR, void *, ULONG);
        /* Microsoft-Windows-Kernel-Process, on every Windows from Vista on */
        static const GUID prov = { 0x22fb2cd6, 0x0e7b, 0x422b, { 0xa0, 0xc7, 0x2f, 0xad, 0x1f, 0xd0, 0xe7, 0x16 } };
        static struct { struct { ULONG size, u1; ULONG64 u2, ts; GUID g; ULONG clock, flags; } w;   /* WNODE_HEADER */
                        ULONG bufsize, minb, maxb, maxfile, mode, flush, enable; LONG age;
                        ULONG nb, freeb, lost, written, lostlog, lostrt; HANDLE thread; ULONG logname, name; WCHAR names[256]; } t;
        st_fn start = (st_fn)any(L"advapi32.dll", "StartTraceW");
        ct_fn control = (ct_fn)any(L"advapi32.dll", "ControlTraceW");
        ULONG64 h = 0;
        ULONG r;
        CHECK(((et2_fn)p)(0, NULL, 1, 4, 0, 0, 0, NULL) == ERROR_INVALID_PARAMETER, L"EnableTraceEx2: no session, no provider");
        ZeroMemory(&t, sizeof(t));
        t.w.size = sizeof(t); t.w.flags = 0x00020000 /* WNODE_FLAG_TRACED_GUID */; t.w.clock = 1;
        t.mode = 0x100 /* EVENT_TRACE_REAL_TIME_MODE */; t.name = (ULONG)((BYTE *)t.names - (BYTE *)&t);
        r = start ? start(&h, L"vxtest-trace", &t) : ERROR_PROC_NOT_FOUND;
        if (r) con_print(L"  info  (no trace session of its own: error %u)\r\n", r);
        else {
            CHECK(((et2_fn)p)(h, &prov, 1, 4, 0x10, 0, 0, NULL) == 0, L"EnableTraceEx2 switches a provider on for a session");
            CHECK(((et2_fn)p)(h, &prov, 0, 0, 0, 0, 0, NULL) == 0, L"EnableTraceEx2 switches it off again");
            control(h, NULL, &t, 1 /* EVENT_TRACE_CONTROL_STOP */);
        }
    }

    if (GetModuleHandleW(L"vxload.dll") && VX_KUSER_NT_MINOR >= 1) {     /* WinINet finds TLS 1.2 switched on (in memory, 7 and 8) */
        HKEY k;
        DWORD v = 0, n = sizeof(v), t = 0;
        LONG r = RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings", 0, KEY_READ, &k);
        if (!r) {
            r = RegQueryValueExW(k, L"SecureProtocols", NULL, &t, (BYTE *)&v, &n);
            RegCloseKey(k);
            CHECK(!r && t == REG_DWORD && n == 4 && (v & 0xA00) == 0xA00, L"Internet Settings: TLS 1.1 and 1.2 are on for this program");
        }
    }
    {   /* a thread in background mode: Chromium ends itself at a priority it does not know (4, for a 32-bit program on 64-bit Vista and 7) */
        int i, p, worst = -99;
        HANDLE t = GetCurrentThread();
        for (i = 0; i < 2000; i++) {
            SetThreadPriority(t, 0x00010000 /* THREAD_MODE_BACKGROUND_BEGIN */);
            if (i % 100 == 0) Sleep(1);
            p = GetThreadPriority(t);
            SetThreadPriority(t, 0x00020000 /* ..._END */);
            if (p > worst) worst = p;
        }
        con_print(L"  info  highest priority told in background mode: %d\r\n", worst);
        CHECK(worst < 3, L"GetThreadPriority: a thread in background mode has no priority that Chromium does not know");
        {   /* ... and its real priority is no higher than before (a 32-bit program on 64-bit Vista and 7: up to 15) */
            LONG (WINAPI *q)(HANDLE, int, PVOID, ULONG, PULONG) = (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread");
            struct { LONG status; void *teb; void *pid, *tid; ULONG_PTR affinity; LONG now, base; } b = {0};
            ULONG io = 99;
            SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL);
            SetThreadPriority(t, 0x00010000);
            q(t, 0 /* ThreadBasicInformation */, &b, sizeof(b), NULL);
            q(t, 22 /* ThreadIoPriority */, &io, sizeof(io), NULL);
            SetThreadPriority(t, 0x00020000);
            p = GetThreadPriority(t);
            SetThreadPriority(t, THREAD_PRIORITY_NORMAL);
            con_print(L"  info  background mode: base %d, disk %u; afterwards %d\r\n", b.base, io, p);
            CHECK(b.base <= 0 && (io == 0 || on_wine()) /* (Wine has no disk priorities) */, L"SetThreadPriority: background mode lowers a thread's priority");
            CHECK(p == THREAD_PRIORITY_BELOW_NORMAL, L"... and its end gives back the priority from before");
        }
    }
    {   /* Windows 10's private functions of user32 have numbers that are named functions here (Edge on Vista: SetRectEmpty) */
        HMODULE u = GetModuleHandleW(L"user32.dll");
        IMAGE_EXPORT_DIRECTORY *ed = (void *)((BYTE *)u + ((IMAGE_NT_HEADERS *)((BYTE *)u + ((IMAGE_DOS_HEADER *)u)->e_lfanew))->OptionalHeader.DataDirectory[0].VirtualAddress);
        DWORD *names = (DWORD *)((BYTE *)u + ed->AddressOfNames), i, n = 0, maj10 = 0;
        WORD *ords = (WORD *)((BYTE *)u + ed->AddressOfNameOrdinals);
        ULONG maj, min, bld;
        FARPROC p;
        for (i = 0; i < ed->NumberOfNames; i++) if (!lstrcmpA((char *)u + names[i], "SetRectEmpty")) n = ed->Base + ords[i];
        vx_peb_version(&maj, &min, &bld); maj10 = maj >= 10;
        p = n ? GetProcAddress(u, MAKEINTRESOURCEA(n)) : NULL;
        if (maj10) CHECK(n && !p && GetLastError() == ERROR_INVALID_ORDINAL, L"user32: a named function's number is none of Windows 10's private functions");
        else CHECK(p && p == GetProcAddress(u, "SetRectEmpty"), L"user32: numbers are Windows' own for a program not told Windows 10");
    }
    {   /* Windows 10's dark mode numbers in uxtheme mean something else here */
        ULONG maj, min, bld;
        vx_peb_version(&maj, &min, &bld);
        if (maj >= 10 && (m = LoadLibraryW(L"uxtheme.dll"))) {
            CHECK(!GetProcAddress(m, MAKEINTRESOURCEA(133)) && GetLastError() == ERROR_INVALID_ORDINAL && !GetProcAddress(m, MAKEINTRESOURCEA(135)),
                  L"uxtheme: no dark mode functions by number");
            CHECK(GetProcAddress(m, "OpenThemeData") != NULL, L"uxtheme: its own functions are there");
        } else con_print(L"  info  (dark mode numbers: only for a program told Windows 10)\r\n");
    }
    {   /* a part of a program's image, as shell32 maps it to see what kind it is (Windows 8: vxload's map hook) */
        WCHAR me[MAX_PATH];
        HANDLE fh, sec = NULL;
        BYTE *v = NULL;
        GetModuleFileNameW(NULL, me, MAX_PATH);
        fh = CreateFileW(me, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
        if (fh != INVALID_HANDLE_VALUE) sec = CreateFileMappingW(fh, NULL, PAGE_READONLY | SEC_IMAGE, 0, 0, NULL);
        if (sec) v = MapViewOfFile(sec, FILE_MAP_READ, 0, 0, 0x1000);
        CHECK(v && v[0] == 'M' && v[1] == 'Z', L"the first page of a program's image can be mapped alone");
        if (v) UnmapViewOfFile(v);
        if (sec) CloseHandle(sec);
        if (fh != INVALID_HANDLE_VALUE) CloseHandle(fh);
    }
    {   /* Chromium 110 and later: IDWriteFactory3, told Windows 10 */
        static const GUID iid_f  = { 0xb859ee5a, 0xd838, 0x4b5b, { 0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48 } };
        static const GUID iid_f2 = { 0x0439fc60, 0xca44, 0x4994, { 0x8d, 0xee, 0x3a, 0x9a, 0xf7, 0xb7, 0x32, 0xec } };
        static const GUID iid_f3 = { 0x9a1b41c3, 0xd3bb, 0x466a, { 0x87, 0xfc, 0xfe, 0x67, 0x55, 0x6a, 0x3b, 0x65 } };
        HRESULT (WINAPI *mk)(int, REFIID, IUnknown **) = (void *)GetProcAddress(LoadLibraryW(L"dwrite.dll"), "DWriteCreateFactory");
        IUnknown *f = NULL, *f2 = NULL, *f3 = NULL, *co = NULL, *set = (IUnknown *)1;
        if (mk && SUCCEEDED(mk(0, &iid_f, &f)) && f) {
            OSVERSIONINFOW v = { sizeof(v) };
            GetVersionExW(&v);
            if (SUCCEEDED(f->lpVtbl->QueryInterface(f, &iid_f3, (void **)&f3)) && f3) {
                void **t = *(void ***)f3;
                CHECK(SUCCEEDED(((HRESULT (STDMETHODCALLTYPE *)(void *, IUnknown **, BOOL))t[3])(f3, &co, FALSE)) && co &&
                      ((UINT (STDMETHODCALLTYPE *)(void *))(*(void ***)co)[3])(co) > 0,
                      L"DirectWrite: IDWriteFactory3 gives Windows' font families");
                if (co) co->lpVtbl->Release(co);
                {   HRESULT hr = ((HRESULT (STDMETHODCALLTYPE *)(void *, IUnknown **))t[35])(f3, &set);
                    CHECK(SUCCEEDED(hr) ? set != NULL : !set, L"DirectWrite: GetSystemFontSet works or says no");
                    if (SUCCEEDED(hr) && set) set->lpVtbl->Release(set); }
                f3->lpVtbl->Release(f3);
            } else CHECK(v.dwMajorVersion < 10, L"DirectWrite: a program told Windows 10 gets an IDWriteFactory3");
            /* Chromium 152 and later: IDWriteFactory2 and its font fallback */
            if (SUCCEEDED(f->lpVtbl->QueryInterface(f, &iid_f2, (void **)&f2)) && f2) {
                static const struct { WCHAR t[4]; UINT len, mapped; BOOL found; const WCHAR *what; } T[] = {
                    { { 'a', 'b', 'c', 0 }, 3, 3, TRUE, L"Latin" },
                    { { 0x05D0, 0x05D1, 0 }, 2, 2, TRUE, L"Hebrew" },
                    { { 0x4E2D, 0x6587, 0 }, 2, 2, TRUE, L"Chinese" },
                    { { 0xDBFF, 0xDFF0, 0 }, 2, 2, FALSE, L"a character no font has" },
                };
                IUnknown *fb = NULL;
                int k;
                CHECK(SUCCEEDED(((HRESULT (STDMETHODCALLTYPE *)(void *, IUnknown **))(*(void ***)f2)[26])(f2, &fb)) && fb,
                      L"DirectWrite: IDWriteFactory2 has a font fallback");
                for (k = 0; fb && k < 4; k++) {
                    dw_source src = { g_dw_source, T[k].t, T[k].len };
                    IUnknown *font = NULL;
                    UINT32 n = 0;
                    FLOAT sc = 0;
                    BOOL has = FALSE;
                    HRESULT hr = ((HRESULT (STDMETHODCALLTYPE *)(void *, void *, UINT32, UINT32, void *, const WCHAR *, int, int, int, UINT32 *, IUnknown **, FLOAT *))
                                  (*(void ***)fb)[3])(fb, &src, 0, T[k].len, NULL, L"Segoe UI", 400, 0, 5, &n, &font, &sc);
                    if (font) ((HRESULT (STDMETHODCALLTYPE *)(void *, UINT32, BOOL *))(*(void ***)font)[12])(font, T[k].t[0], &has);
                    con_print(L"  info  font fallback for %s: 0x%08x, %u characters, font %d\r\n", T[k].what, (UINT)hr, n, font != NULL);
                    /* (which scripts there are fonts for depends on the Windows) */
                    CHECK(SUCCEEDED(hr) && n == T[k].mapped && (!font || has) && (T[k].found || !font) && (k || font),
                          L"DirectWrite: the font fallback names a font that has the characters, or none");
                    if (font) font->lpVtbl->Release(font);
                }
                if (fb) fb->lpVtbl->Release(fb);
                f2->lpVtbl->Release(f2);
            } else CHECK(v.dwMajorVersion < 10, L"DirectWrite: a program told Windows 10 gets an IDWriteFactory2");
            f->lpVtbl->Release(f);
        }
    }
    {   /* Steam: algorithm pseudo-handles (Windows 10) */
        typedef LONG (WINAPI *hash_fn)(ULONG_PTR, BYTE *, ULONG, BYTE *, ULONG, BYTE *, ULONG);
        typedef LONG (WINAPI *rnd_fn)(ULONG_PTR, BYTE *, ULONG, ULONG);
        typedef LONG (WINAPI *symkey_fn)(ULONG_PTR, void **, BYTE *, ULONG, BYTE *, ULONG, ULONG);
        typedef LONG (WINAPI *crypt_fn)(void *, BYTE *, ULONG, void *, BYTE *, ULONG, BYTE *, ULONG, ULONG *, ULONG);
        typedef LONG (WINAPI *pbk_fn)(ULONG_PTR, BYTE *, ULONG, BYTE *, ULONG, ULONGLONG, BYTE *, ULONG, ULONG);
        typedef LONG (WINAPI *pair_fn)(ULONG_PTR, void **, ULONG, ULONG);
        typedef LONG (WINAPI *one_fn)(void *);
        rnd_fn rnd = (rnd_fn)any(L"bcrypt.dll", "BCryptGenRandom");
        hash_fn hash = (hash_fn)any(L"bcrypt.dll", "BCryptHash");
        symkey_fn sym = (symkey_fn)any(L"bcrypt.dll", "BCryptGenerateSymmetricKey");
        crypt_fn enc = (crypt_fn)any(L"bcrypt.dll", "BCryptEncrypt");
        pbk_fn pbk = (pbk_fn)any(L"bcrypt.dll", "BCryptDeriveKeyPBKDF2");
        pair_fn pair = (pair_fn)any(L"bcrypt.dll", "BCryptGenerateKeyPair");
        one_fn delkey = (one_fn)any(L"bcrypt.dll", "BCryptDestroyKey");
        /* FIPS 180 "abc"; RFC 4231 case 2; FIPS 197 C.1; RFC 6070, 4096 rounds */
        static const BYTE sha[32] = { 0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad };
        static const BYTE mac[32] = { 0x5b,0xdc,0xc1,0x46,0xbf,0x60,0x75,0x4e,0x6a,0x04,0x24,0x26,0x08,0x95,0x75,0xc7,0x5a,0x00,0x3f,0x08,0x9d,0x27,0x39,0x83,0x9d,0xec,0x58,0xb9,0x64,0xec,0x38,0x43 };
        static const BYTE aes[16] = { 0x69,0xc4,0xe0,0xd8,0x6a,0x7b,0x04,0x30,0xd8,0xcd,0xb7,0x80,0x70,0xb4,0xc5,0x5a };
        static const BYTE pbo[20] = { 0x4b,0x00,0x79,0x01,0xb7,0x65,0x48,0x9a,0xbe,0xad,0x49,0xd9,0x26,0xf7,0x21,0xd0,0x65,0xa4,0x29,0xc1 };
        BYTE a[32], b[32], k16[16], pt[16];
        void *key = NULL;
        ULONG got = 0, q;
        CHECK(rnd && hash && sym && enc && pbk && pair && delkey, L"BCryptHash and BCryptDeriveKeyPBKDF2 are found through bcrypt");
        if (rnd && hash && sym && enc && pbk && pair && delkey) {
            ZeroMemory(a, 32); ZeroMemory(b, 32);
            CHECK(!rnd(0x81, a, 32, 0) && !rnd(0x81, b, 32, 0) && memcmp(a, b, 32), L"BCryptGenRandom with BCRYPT_RNG_ALG_HANDLE");
            CHECK(!hash(0x41, NULL, 0, (BYTE *)"abc", 3, a, 32) && !memcmp(a, sha, 32), L"BCryptHash: SHA-256 by pseudo-handle");
            CHECK(!hash(0xB1, (BYTE *)"Jefe", 4, (BYTE *)"what do ya want for nothing?", 28, a, 32) && !memcmp(a, mac, 32),
                  L"BCryptHash: HMAC-SHA-256 by pseudo-handle");
            for (q = 0; q < 16; q++) { k16[q] = (BYTE)q; pt[q] = (BYTE)(q * 0x11); }
            CHECK(!sym(0x1B1, &key, NULL, 0, k16, 16, 0) && key && !enc(key, pt, 16, NULL, NULL, 0, a, 16, &got, 0) && got == 16 && !memcmp(a, aes, 16),
                  L"AES-ECB key by pseudo-handle, without a buffer of its own");
            if (key) CHECK(!delkey(key), L"BCryptDestroyKey");
            CHECK(!pbk(0xA1, (BYTE *)"password", 8, (BYTE *)"salt", 4, 4096, a, 20, 0) && !memcmp(a, pbo, 20), L"BCryptDeriveKeyPBKDF2 (HMAC-SHA-1)");
            {   /* the same with a provider for hashes that are used again (Windows 8's flag) */
                NTSTATUS (WINAPI *open)(void **, LPCWSTR, LPCWSTR, ULONG) = (void *)any(L"bcrypt.dll", "BCryptOpenAlgorithmProvider");
                NTSTATUS (WINAPI *shut)(void *, ULONG) = (void *)any(L"bcrypt.dll", "BCryptCloseAlgorithmProvider");
                void *alg = NULL;
                memset(a, 0, sizeof(a));
                CHECK(open && shut && !open(&alg, L"SHA1", NULL, 0x28) && !pbk((ULONG_PTR)alg, (BYTE *)"password", 8, (BYTE *)"salt", 4, 4096, a, 20, 0) &&
                      !memcmp(a, pbo, 20), L"... and with a provider opened for reusable hashes");
                if (alg) shut(alg, 0);
            }
            key = NULL;
            CHECK(!pair(0xF1, &key, 256, 0) && key, L"an ECDSA key pair by the pseudo-handle without a curve");
            if (key) delkey(key);
        }
    }
    {   /* Spotify's launcher: a service on the local network */
        typedef struct { LPWSTR inst, host; DWORD *ip4; void *ip6; WORD port, prio, weight; DWORD n; PWSTR *k, *v; DWORD ifi; } svc_t;
        svc_t *(WINAPI *make)(PCWSTR, PCWSTR, const DWORD *, const void *, WORD, WORD, WORD, DWORD, const PCWSTR *, const PCWSTR *) =
            (void *)any(L"dnsapi.dll", "DnsServiceConstructInstance");
        void (WINAPI *freeit)(svc_t *) = (void *)any(L"dnsapi.dll", "DnsServiceFreeInstance");
        CHECK(make && freeit && any(L"dnsapi.dll", "DnsServiceRegister") && any(L"dnsapi.dll", "DnsServiceDeRegister"),
              L"DnsServiceRegister and its helpers are found through dnsapi");
        if (make && freeit) {
            static const PCWSTR k[] = { L"CPath", L"VERSION" }, v[] = { L"/", L"1.0" };
            static const BYTE six[16] = { 0xfe, 0x80, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14 };
            DWORD ip = 0x0100007F, b;
            svc_t *i = make(L"vxtest._http._tcp.local", L"vxtest.local", &ip, six, 8080, 1, 2, 2, k, v);
            CHECK(i && !lstrcmpW(i->inst, L"vxtest._http._tcp.local") && !lstrcmpW(i->host, L"vxtest.local") && i->ip4 && *i->ip4 == ip &&
                  i->port == 8080 && i->prio == 1 && i->weight == 2 && i->n == 2 && !lstrcmpW(i->k[1], L"VERSION") &&
                  !lstrcmpW(i->v[0], L"/") && !lstrcmpW(i->v[1], L"1.0") && !i->ifi, L"DnsServiceConstructInstance: the description");
            for (b = 0; i && b < 16 && ((BYTE *)i->ip6)[b] == six[b]; b++) ;
            CHECK(b == 16, L"DnsServiceConstructInstance: the IPv6 address");
            if (i) freeit(i);
        }
    }
    {   /* a newer dbghelp.dll (Epic Games Launcher) */
        LONG (WINAPI *to16)(PWSTR, ULONG, PULONG, const char *, ULONG) = (void *)any(L"ntdll.dll", "RtlUTF8ToUnicodeN");
        LONG (WINAPI *to8)(char *, ULONG, PULONG, PCWSTR, ULONG) = (void *)any(L"ntdll.dll", "RtlUnicodeToUTF8N");
        static const char u8[] = "a\xC3\xA4\xE2\x82\xAC\xF0\x9F\x98\x80z";       /* a, a-umlaut, euro, U+1F600, z */
        static const WCHAR u16[] = { 'a', 0xE4, 0x20AC, 0xD83D, 0xDE00, 'z', 0 };
        static const WCHAR lone[] = { 'a', 0xD83D, 'b' };
        WCHAR w[16];
        char c[32];
        ULONG n = 0, n2 = 0;
        CHECK(to16 && to8, L"RtlUTF8ToUnicodeN and RtlUnicodeToUTF8N are found through ntdll");
        if (to16 && to8) {
            CHECK(to16(NULL, 0, &n, u8, sizeof(u8)) == 0 && n == sizeof(u16) && to16(w, sizeof(w), &n2, u8, sizeof(u8)) == 0 &&
                  n2 == n && !lstrcmpW(w, u16), L"RtlUTF8ToUnicodeN: size, and the text");
            CHECK(to8(NULL, 0, &n, u16, sizeof(u16)) == 0 && n == sizeof(u8) && to8(c, sizeof(c), &n2, u16, sizeof(u16)) == 0 &&
                  n2 == n && !lstrcmpA(c, u8), L"RtlUnicodeToUTF8N: size, and the text");
            CHECK(to16(w, sizeof(w), &n, "a\xFF" "b", 3) == 0x107 && n == 6 && w[0] == 'a' && w[1] == 0xFFFD && w[2] == 'b',
                  L"RtlUTF8ToUnicodeN: a wrong byte becomes U+FFFD");
            CHECK(to8(c, sizeof(c), &n, lone, sizeof(lone)) == 0x107 && n == 5 && !memcmp(c, "a\xEF\xBF\xBD" "b", 5),
                  L"RtlUnicodeToUTF8N: half a pair becomes U+FFFD");
            CHECK(to16(w, 4, &n, "abc", 3) == (LONG)0xC0000023 && n == 4, L"RtlUTF8ToUnicodeN: too small a buffer");
            CHECK(to16(NULL, 0, NULL, "a", 1) == (LONG)0xC000000D && to16(w, 4, &n, NULL, 1) == (LONG)0xC00000F2,
                  L"RtlUTF8ToUnicodeN: wrong parameters");
        }
    }

    if (!on_wine()) {
        m = LoadLibraryW(L"api-ms-win-security-sddl-ansi-l1-1-0.dll");
        CHECK(m && GetProcAddress(m, "ConvertSidToStringSidA"), L"api-ms-win-security-sddl-ansi-l1-1-0 has ConvertSidToStringSidA");
        m = LoadLibraryW(L"api-ms-win-shcore-obsolete-l1-1-0.dll");
        CHECK(m && GetProcAddress(m, "CommandLineToArgvW"), L"api-ms-win-shcore-obsolete-l1-1-0 has CommandLineToArgvW");
        m = LoadLibraryW(L"api-ms-win-core-winrt-error-l1-1-1.dll");
        CHECK(m && GetProcAddress(m, "RoOriginateLanguageException"), L"api-ms-win-core-winrt-error-l1-1-1 has RoOriginateLanguageException");
        /* a program asks for a set to learn what Windows can do: one that is in
         * no list of VistaExt's must not be found, whatever its name begins with */
        CHECK(!LoadLibraryW(L"api-ms-win-core-nosuchset-l1-1-0.dll") && GetLastError() == ERROR_MOD_NOT_FOUND, L"an API set nobody has is not found");
        CHECK(!GetModuleHandleW(L"ext-ms-win-nosuchset-l1-1-0.dll"), L"... and has no module");
        m = LoadLibraryW(L"api-ms-win-service-winsvc-l1-1-0.dll");
        {
            SC_HANDLE (WINAPI *open)(LPCSTR, LPCSTR, DWORD) = m ? (void *)GetProcAddress(m, "OpenSCManagerA") : NULL;
            SC_HANDLE sc = open ? open(NULL, NULL, SC_MANAGER_CONNECT) : NULL;
            CHECK(sc != NULL, L"api-ms-win-service-winsvc-l1-1-0: OpenSCManagerA opens the service manager");
            if (sc) CloseServiceHandle(sc);
        }
    }
}

/* apartments: thread A asks without COM, then joins the MTA and stays in
 * it until thread B (also in the MTA) has asked; so no thread ever uses an
 * apartment another one could end under it */
typedef HRESULT (WINAPI *rgai_fn)(UINT64 *);
static struct { rgai_fn f; UINT64 none_id, a_id, b_id; HRESULT none_hr, a_hr, b_hr; HANDLE a_in, b_done; } g_apt;

static DWORD WINAPI apt_a(LPVOID unused)
{
    g_apt.none_hr = g_apt.f(&g_apt.none_id);
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    g_apt.a_hr = g_apt.f(&g_apt.a_id);
    SetEvent(g_apt.a_in);
    WaitForSingleObject(g_apt.b_done, 10000);
    CoUninitialize();
    return 0;
}

static DWORD WINAPI apt_b(LPVOID unused)
{
    WaitForSingleObject(g_apt.a_in, 10000);
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    g_apt.b_hr = g_apt.f(&g_apt.b_id);
    CoUninitialize();
    SetEvent(g_apt.b_done);
    return 0;
}

static volatile LONG g_power_calls;
static volatile ULONG g_power_type;
static ULONG CALLBACK power_cb(PVOID ctx, ULONG type, PVOID setting)
{
    g_power_type = type;
    InterlockedIncrement(&g_power_calls);
    return 0;
}

typedef struct { ULONG v; LONG status; ULONG64 opts; PVOID recs; PVOID res; } dns_res_t;
static HANDLE g_dns_ev, g_wh_ev;
static volatile LONG g_dns_done;
static volatile DWORD g_wh_status, g_wh_error;
static void WINAPI dns_cb(PVOID ctx, dns_res_t *r) { g_dns_done = 1; SetEvent(g_dns_ev); }
typedef void *HINTERNET_;
static void CALLBACK wh_cb(HINTERNET_ h, DWORD_PTR ctx, DWORD status, LPVOID info, DWORD len)
{
    if (status == 0x00200000 && info) g_wh_error = ((DWORD *)info)[sizeof(DWORD_PTR) / sizeof(DWORD)];   /* WINHTTP_ASYNC_RESULT.dwError */
    g_wh_status = status;
    SetEvent(g_wh_ev);
}

static volatile LONG g_tp_fired;
static void CALLBACK tp_timer_cb(PTP_CALLBACK_INSTANCE i, PVOID c, PTP_TIMER t) { InterlockedIncrement(&g_tp_fired); }
static void CALLBACK tp_wait_cb(PTP_CALLBACK_INSTANCE i, PVOID c, PTP_WAIT w, TP_WAIT_RESULT r) { InterlockedIncrement(&g_tp_fired); }
static DWORD WINAPI wait_on(LPVOID ev) { WaitForSingleObject((HANDLE)ev, 20000); return 0; }

static DWORD CALLBACK device_cb(HANDLE n, PVOID ctx, int action, PVOID data, DWORD size) { return 0; }

/* a shortcut with an application ID, as programs for Windows 7 and later make
 * theirs (Vista has no such property: olevx/shelllink.c) */
static void shortcut_check(void)
{
    static const PROPERTYKEY id = { { 0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 } }, 5 };
    IShellLinkW *sl = NULL;
    IPropertyStore *ps = NULL;
    IPersistFile *pf = NULL;
    PROPVARIANT v;
    WCHAR path[MAX_PATH], exe[MAX_PATH], got[MAX_PATH] = L"";
    HRESULT hr, hs = E_FAIL, hc = E_FAIL, hf = E_FAIL;
    BOOL init = SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED));
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    GetTempPathW(MAX_PATH - 20, path);
    vx_wcscatn(path, L"vxtest-id.lnk", MAX_PATH);
    hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl);
    if (SUCCEEDED(hr) && SUCCEEDED(hr = sl->lpVtbl->QueryInterface(sl, &IID_IPropertyStore, (void **)&ps))) {
        sl->lpVtbl->SetPath(sl, exe);
        PropVariantInit(&v);
        v.vt = VT_LPWSTR;
        v.pwszVal = (LPWSTR)L"VistaExt.Test";
        hs = ps->lpVtbl->SetValue(ps, &id, &v);
        hc = ps->lpVtbl->Commit(ps);
        if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
            hf = pf->lpVtbl->Save(pf, path, TRUE);
            pf->lpVtbl->Release(pf);
        }
        ps->lpVtbl->Release(ps);
    }
    if (sl) sl->lpVtbl->Release(sl);
    con_print(L"  info  shortcut with an application ID: store 0x%08X, SetValue 0x%08X, Commit 0x%08X, Save 0x%08X\r\n", hr, hs, hc, hf);
    if (SUCCEEDED(hr)) {
        /* Vista's own answer is an error; olevx corrects it (not there under Wine,
         * where only those imports are rewritten that Wine lacks) */
        if (FAILED(hc) && !GetModuleHandleW(L"olevx.dll")) con_print(L"  info  olevx is not loaded: that is Windows' own answer\r\n");
        else CHECK(SUCCEEDED(hs) && SUCCEEDED(hc) && SUCCEEDED(hf), L"a shortcut with an application ID can be made");
        sl = NULL; pf = NULL;
        if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl)) &&
            SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void **)&pf)) && SUCCEEDED(pf->lpVtbl->Load(pf, path, 0)))
            sl->lpVtbl->GetPath(sl, got, MAX_PATH, NULL, 0);
        GetLongPathNameW(got, got, MAX_PATH);                /* (the program can have been started by its short path) */
        GetLongPathNameW(exe, exe, MAX_PATH);
        CHECK(!vx_wcsicmp(got, exe), L"... and leads to its program");
        if (pf) pf->lpVtbl->Release(pf);
        if (sl) sl->lpVtbl->Release(sl);
        DeleteFileW(path);
    }
    if (init) CoUninitialize();
}

/* What the rebuild of December 2026 found wrong (docs/REBUILD.md, "Found on the way") */
static void rebuild_checks(void)
{
    FARPROC f;
    /* events with an activity but no related one: Vista's own call refuses them */
    if ((f = any(L"advapi32.dll", "EventWriteTransfer"))) {
        typedef struct { USHORT id; BYTE ver, chan, level, op; USHORT task; ULONGLONG kw; } descr;
        static const GUID prov = { 0x5b2d1f10, 0x7c11, 0x4c0e, { 0x9a, 1, 2, 3, 4, 5, 6, 7 } }, act = { 1, 2, 3, { 4 } };
        ULONG (WINAPI *ewt)(ULONGLONG, const descr *, const GUID *, const GUID *, ULONG, void *) = (void *)f;
        ULONG (WINAPI *reg)(const GUID *, void *, void *, ULONGLONG *) = (void *)any(L"advapi32.dll", "EventRegister");
        ULONG (WINAPI *unreg)(ULONGLONG) = (void *)any(L"advapi32.dll", "EventUnregister");
        ULONG (WINAPI *idc)(ULONG, GUID *) = (void *)any(L"advapi32.dll", "EventActivityIdControl");
        descr d = { 1, 0, 0, 4, 0, 0, 0 };
        GUID before, after;
        ULONGLONG h = 0;
        if (reg && unreg && idc && !reg(&prov, NULL, NULL, &h)) {
            idc(1 /* get */, &before);
            CHECK(!ewt(h, &d, NULL, NULL, 0, NULL), L"EventWriteTransfer without any activity");
            CHECK(!ewt(h, &d, &act, NULL, 0, NULL), L"... with an activity and no related one");
            idc(1, &after);
            CHECK(IsEqualGUID(&before, &after), L"... and the thread's own activity is as before");
            unreg(h);
        }
    }

    /* a registry link itself, not the key it leads to */
    if ((f = any(L"ntdll.dll", "ZwOpenKeyEx"))) {
        LONG (WINAPI *oke)(HANDLE *, DWORD, OBJECT_ATTRIBUTES *, ULONG) = (void *)f;
        LONG (WINAPI *qvk)(HANDLE, UNICODE_STRING *, int, void *, ULONG, ULONG *) = (void *)any(L"ntdll.dll", "NtQueryValueKey");
        static WCHAR path[] = L"\\Registry\\Machine\\System\\CurrentControlSet", val[] = L"SymbolicLinkValue";
        UNICODE_STRING p = { sizeof(path) - 2, sizeof(path), path }, v = { sizeof(val) - 2, sizeof(val), val };
        OBJECT_ATTRIBUTES oa;
        HANDLE k = NULL;
        BYTE out[512];
        ULONG got;
        LONG st;
        InitializeObjectAttributes(&oa, &p, OBJ_CASE_INSENSITIVE | 0x100 /* OBJ_OPENLINK */, NULL, NULL);
        st = oke(&k, KEY_QUERY_VALUE, &oa, 0);
        CHECK(st >= 0 && qvk(k, &v, 2, out, sizeof(out), &got) >= 0, L"ZwOpenKeyEx with OBJ_OPENLINK opens the link itself");
        if (k) CloseHandle(k);
    }

    /* two handles, one object? */
    {
        HMODULE set = LoadLibraryW(L"api-ms-win-core-handle-l1-1-0.dll");
        BOOL (WINAPI *cmp)(HANDLE, HANDLE) = set ? (void *)GetProcAddress(set, "CompareObjectHandles") : NULL;
        CHECK(cmp, L"CompareObjectHandles is in its API set");
        if (cmp && on_wine()) con_print(L"  info  Wine's list of handles has no objects: CompareObjectHandles not tried\r\n");
        else if (cmp) {
            HANDLE e1 = CreateEventW(NULL, TRUE, FALSE, NULL), e2 = CreateEventW(NULL, TRUE, FALSE, NULL), d = NULL;
            HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, GetCurrentProcessId());
            DuplicateHandle(GetCurrentProcess(), e1, GetCurrentProcess(), &d, EVENT_MODIFY_STATE, FALSE, 0);
            CHECK(cmp(e1, d) && cmp(e1, e1), L"... true for a second handle of the same event");
            SetLastError(0);
            CHECK(!cmp(e1, e2) && GetLastError() == 1656 /* ERROR_NOT_SAME_OBJECT */, L"... false for another event");
            CHECK(cmp(GetCurrentProcess(), p) && !cmp(p, e1), L"... true for this process, by a handle that may only wait");
            CloseHandle(d);
            SetLastError(0);
            CHECK(!cmp(e1, NULL) && GetLastError() == ERROR_INVALID_HANDLE, L"... false for no handle");
            CloseHandle(e1); CloseHandle(e2); CloseHandle(p);
        }
    }

    /* a function VistaExt has in one of its DLLs, reached by way of an API set */
    {
        HMODULE set = LoadLibraryW(L"api-ms-win-core-com-l1-1-0.dll");
        HRESULT (WINAPI *at)(int *, int *) = set ? (void *)GetProcAddress(set, "CoGetApartmentType") : NULL;
        int t, q;
        CHECK(at && at(&t, &q) != E_INVALIDARG, L"CoGetApartmentType is in its API set");
    }

    /* imported from dbghelp, which has it since Windows 7 */
    {
        DWORD n = 0;
        CHECK(EnumerateLoadedModulesEx(GetCurrentProcess(), count_module, &n) && n > 3, L"EnumerateLoadedModulesEx lists this program's DLLs");
    }

    /* Windows 7's folder for programs of one user (Inno Setup's "autopf") */
    if ((f = any(L"shell32.dll", "SHGetKnownFolderPath"))) {
        static const GUID up = { 0x5CD7AEE2, 0x2219, 0x4A67, { 0xB8, 0x5D, 0x6C, 0x9C, 0xE1, 0x56, 0x60, 0xCB } };
        WCHAR *path = NULL;
        HRESULT hr = ((HRESULT (WINAPI *)(const GUID *, DWORD, HANDLE, WCHAR **))(void *)f)(&up, 0x8000 /* KF_FLAG_CREATE */, NULL, &path);
        DWORD a = hr == S_OK ? GetFileAttributesW(path) : INVALID_FILE_ATTRIBUTES;
        CHECK(a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) &&
              lstrlenW(path) > 9 && !lstrcmpiW(path + lstrlenW(path) - 9, L"\\Programs"),
              L"SHGetKnownFolderPath: the folder for programs of one user");
        CoTaskMemFree(path);
    }

    /* a known folder that is not on a disk */
    if ((f = any(L"shell32.dll", "SHGetKnownFolderIDList"))) {
        static const GUID computer = { 0x0AC0837C, 0xBBF8, 0x452A, { 0x85, 0x0D, 0x79, 0xD0, 0x8E, 0x66, 0x7C, 0xA7 } };
        void *pidl = NULL;
        HRESULT hr = ((HRESULT (WINAPI *)(const GUID *, DWORD, HANDLE, void **))(void *)f)(&computer, 0, NULL, &pidl);
        CHECK(SUCCEEDED(hr) && pidl, L"SHGetKnownFolderIDList of Computer");
        if (pidl) CoTaskMemFree(pidl);
    }

    /* (Chromium, Rust and Go programs do not start without it) */
    if ((f = any(L"bcryptprimitives.dll", "ProcessPrng"))) {
        BYTE a[32] = { 0 }, b[32] = { 0 };
        BOOL (WINAPI *pp)(BYTE *, SIZE_T) = (void *)f;
        CHECK(pp(a, 32) && pp(b, 32) && memcmp(a, b, 32), L"ProcessPrng gives random numbers");
    } else CHECK(FALSE, L"bcryptprimitives has ProcessPrng");

    /* the TLS part, loaded, dropped and loaded again: redirected the second time, too */
    {
        static const WCHAR *const dll[2] = { L"secur32.dll", L"sspicli.dll" };
        int i;
        for (i = 0; i < 2; i++) {
            BYTE first[8], *p;
            HMODULE m = GetModuleHandleW(dll[i]);
            if (m || !(m = LoadLibraryW(dll[i])) || !(p = (BYTE *)GetProcAddress(m, "AcquireCredentialsHandleW"))) continue;
            CopyMemory(first, p, 8);
            FreeLibrary(m);
            if (!(m = LoadLibraryW(dll[i])) || !(p = (BYTE *)GetProcAddress(m, "AcquireCredentialsHandleW"))) continue;
            /* (a jump's distance differs if the DLL got another address) */
            CHECK(p[0] == first[0] && p[1] == first[1], i ? L"sspicli loaded again is as the first time" : L"secur32 loaded again is as the first time");
        }
    }

    /* a lookup with a time limit */
    if ((f = any(L"ws2_32.dll", "GetAddrInfoExW"))) {
        int (WINAPI *start)(WORD, void *) = (void *)any(L"ws2_32.dll", "WSAStartup");
        struct { LONG sec, usec; } limit = { 10, 0 };
        BYTE data[512];
        void *res = NULL;
        if (start && !start(0x202, data) && !on_wine()) {       /* (Windows takes a limit only with an OVERLAPPED) */
            OVERLAPPED ov = { 0 };
            DWORD t0 = GetTickCount();
            int e;
            ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
            e = ((int (WINAPI *)(PCWSTR, PCWSTR, DWORD, GUID *, void *, void **, void *, OVERLAPPED *, void *, HANDLE *))(void *)f)
                (L"127.0.0.1", NULL, 0, NULL, NULL, &res, &limit, &ov, NULL, NULL);
            if (e == ERROR_IO_PENDING) WaitForSingleObject(ov.hEvent, 15000);
            con_print(L"  (GetAddrInfoExW: %d, then 0x%x, after %u ms)\r\n", e, (DWORD)ov.Internal, GetTickCount() - t0);
            CHECK((!e || e == ERROR_IO_PENDING) && res, L"GetAddrInfoExW with a timeout");
            CloseHandle(ov.hEvent);
        }
    }

    /* device properties by key: the first device, its own name asked for */
    {
        typedef struct { GUID g; ULONG pid; } key;
        static const key inst = { { 0x78c34fc8, 0x104a, 0x4aca, { 0x9e, 0xa4, 0x52, 0x4d, 0x52, 0x99, 0x6e, 0x57 } }, 256 };
        static const key none = { { 0x78c34fc8, 0x104a, 0x4aca, { 0x9e, 0xa4, 0x52, 0x4d, 0x52, 0x99, 0x6e, 0x58 } }, 77 };
        DWORD (WINAPI *lst)(PCWSTR, WCHAR *, ULONG, ULONG) = (void *)any(L"cfgmgr32.dll", "CM_Get_Device_ID_ListW");
        DWORD (WINAPI *lsz)(ULONG *, PCWSTR, ULONG) = (void *)any(L"cfgmgr32.dll", "CM_Get_Device_ID_List_SizeW");
        DWORD (WINAPI *loc)(DWORD *, WCHAR *, ULONG) = (void *)any(L"cfgmgr32.dll", "CM_Locate_DevNodeW");
        DWORD (WINAPI *prop)(DWORD, const key *, ULONG *, BYTE *, ULONG *, ULONG) = (void *)any(L"cfgmgr32.dll", "CM_Get_DevNode_PropertyW");
        DWORD (WINAPI *ifp)(PCWSTR, const key *, ULONG *, BYTE *, ULONG *, ULONG) = (void *)any(L"cfgmgr32.dll", "CM_Get_Device_Interface_PropertyW");
        ULONG n = 0, type = 0, cb = 0;
        DWORD dev = 0, e;
        WCHAR *ids, got[201];
        if (!on_wine() && lst && lsz && loc && !lsz(&n, NULL, 0) && n > 1 && (ids = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (n + 1) * sizeof(WCHAR)))) {
            if (!lst(NULL, ids, n, 0) && !loc(&dev, ids, 1 /* not present ones, too */)) {
                con_print(L"  info  the device %s\r\n", ids);
                e = prop ? prop(dev, &inst, &type, NULL, &cb, 0) : 0xFFFF;
                CHECK(e == 0x1A && cb == (vx_wcslen(ids) + 1) * sizeof(WCHAR), L"CM_Get_DevNode_Property says how much room it needs (CR_BUFFER_SMALL)");
                cb = sizeof(got);
                e = prop ? prop(dev, &inst, &type, (BYTE *)got, &cb, 0) : 0xFFFF;
                CHECK(!e && type == 0x12 && !vx_wcsicmp(got, ids), L"... and gives the device's name");
                cb = sizeof(got);
                CHECK(prop && prop(dev, &none, &type, (BYTE *)got, &cb, 0) == 0x25, L"... a property it has not: CR_NO_SUCH_VALUE");
                cb = sizeof(got);
                e = ifp ? ifp(L"\\\\?\\no#such#device", &inst, &type, (BYTE *)got, &cb, 0) : 0;
                con_print(L"  info  an interface that is not there: 0x%X\r\n", e);
                CHECK(e, L"CM_Get_Device_Interface_Property of an interface that is not there fails");
                {   /* several at once (Windows 10; the Epic Games launcher) */
                    typedef struct { key k; int store; PCWSTR locale; } compkey;
                    typedef struct { compkey k; ULONG type, size; void *buf; } property;
                    HRESULT (WINAPI *all)(int, PCWSTR, ULONG, ULONG, const compkey *, ULONG *, const property **) = (void *)any(L"cfgmgr32.dll", "DevGetObjectProperties");
                    void (WINAPI *done)(ULONG, const property *) = (void *)any(L"cfgmgr32.dll", "DevFreeObjectProperties");
                    compkey want[3] = { { none, 0, NULL }, { inst, 0, NULL }, { none, 0, NULL } };
                    const property *p = NULL;
                    ULONG m = 0;
                    HRESULT hr = all ? all(3 /* device */, ids, 0, 3, want, &m, &p) : E_FAIL;
                    CHECK(hr == S_OK && m == 3 && p && p[1].type == 0x12 && p[1].size == (vx_wcslen(ids) + 1) * sizeof(WCHAR) && !vx_wcsicmp(p[1].buf, ids) &&
                          !p[0].type && !p[2].type && p[2].k.k.pid == 77, L"DevGetObjectProperties: three at once, two of them empty");
                    if (done) done(m, p);
                    m = 9; p = NULL;
                    CHECK(all && all(3, L"NO\\SUCH\\DEVICE", 0, 1, want, &m, &p) == (HRESULT)0x80070002, L"DevGetObjectProperties: no such device");
                }
            }
            HeapFree(GetProcessHeap(), 0, ids);
        }
    }
}

static void behaviour_checks(void)
{
    WCHAR me[MAX_PATH], dir[MAX_PATH], plant[MAX_PATH], *slash = NULL, *q;
    FARPROC f;

    con_print(L"  info  behaviour checks (VistaExt's own code where it has it, else Windows')\r\n");
    GetModuleFileNameW(NULL, me, MAX_PATH);
    vx_wcscpyn(dir, me, MAX_PATH);
    for (q = dir; *q; q++) if (*q == '\\') slash = q;
    if (slash) slash[1] = 0;

    /* LOAD_LIBRARY_SEARCH_SYSTEM32: a DLL that is only in the program's
     * folder must not be found (no fallback to the normal search) */
    vx_wcscpyn(plant, dir, MAX_PATH);
    vx_wcscatn(plant, L"vxplanted.dll", MAX_PATH);
    if (CopyFileW(me, plant, FALSE)) {
        HMODULE h = LoadLibraryExW(L"vxplanted.dll", NULL, 0x800 /* LOAD_LIBRARY_SEARCH_SYSTEM32 */);
        CHECK(!h, L"LoadLibraryEx(SEARCH_SYSTEM32) does not load a same-named DLL from the program's folder");
        if (h) FreeLibrary(h);
        DeleteFileW(plant);
    } else con_print(L"  info  could not make the planted DLL (error %u)\r\n", GetLastError());

    /* SetProcessMitigationPolicy: only what this Windows can enforce */
    if ((f = impl(L"kernelvx.dll", "SetProcessMitigationPolicy"))) {
        BOOL (WINAPI *spmp)(int, PVOID, SIZE_T) = (BOOL (WINAPI *)(int, PVOID, SIZE_T))f;
        DWORD pol[2] = { 1, 0 }, none = 0;
        /* Chromium's sandbox ends a child whose protection is refused
         * (PCHECK): one this Windows lacks is left out and reported done */
        CHECK(spmp(6 /* ProcessExtensionPointDisablePolicy */, &pol[0], sizeof(DWORD)),
              L"SetProcessMitigationPolicy: a protection Vista/7 lack is left out, not refused");
        CHECK(!spmp(6, NULL, 4) && GetLastError() == ERROR_INVALID_PARAMETER, L"SetProcessMitigationPolicy: no buffer is refused");
        /* On Windows 8 these two are Windows' own answers (VistaExt passes
         * them on), and they changed with its updates: since the rollup of
         * 2023-07 (KB5028232) it refuses to make a protection weaker once it
         * is on, and DEP for a 64-bit process (Microsoft Learn,
         * SetProcessMitigationPolicy, "cannot be made less restrictive";
         * SetProcessDEPPolicy, "supported for 32-bit processes only").
         * The real version comes from KUSER_SHARED_DATA, which VistaExt does
         * not change (NtMajorVersion 0x26C, NtMinorVersion 0x270). */
        {
            const volatile ULONG *kuser = (const volatile ULONG *)(ULONG_PTR)0x7FFE0000;
            BOOL win8 = kuser[0x26C / 4] > 6 || (kuser[0x26C / 4] == 6 && kuser[0x270 / 4] >= 2);
            BOOL ok = spmp(6, &none, sizeof(none));
            if (win8) con_print(L"  info  Windows' own answer to making a protection weaker again: %s\r\n", ok ? L"done" : L"refused");
            else CHECK(ok, L"SetProcessMitigationPolicy: asking for nothing succeeds");
#ifdef _WIN64
            ok = spmp(0 /* ProcessDEPPolicy */, pol, 8);
            if (win8) con_print(L"  info  Windows' own answer to DEP for a 64-bit process: %s (error %u)\r\n", ok ? L"done" : L"refused", ok ? 0 : GetLastError());
            else CHECK(ok, L"SetProcessMitigationPolicy: DEP on, as 64-bit always has it");
#endif
        }
    }

    /* Chromium's sandbox puts each sandboxed child into its job with the job
     * list (Windows 10): VistaExt puts it there itself after CreateProcess */
    {
        LPPROC_THREAD_ATTRIBUTE_LIST list;
        SIZE_T size = 0;
        HANDLE job = CreateJobObjectW(NULL, NULL);
        BOOL (WINAPI *upta)(LPPROC_THREAD_ATTRIBUTE_LIST, DWORD, DWORD_PTR, PVOID, SIZE_T, PVOID, PSIZE_T) =
            (BOOL (WINAPI *)(LPPROC_THREAD_ATTRIBUTE_LIST, DWORD, DWORD_PTR, PVOID, SIZE_T, PVOID, PSIZE_T))
                impl(L"kernelvx.dll", "UpdateProcThreadAttribute");
        BOOL (WINAPI *cpw)(LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCWSTR,
                           LPSTARTUPINFOW, LPPROCESS_INFORMATION) =
            (BOOL (WINAPI *)(LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCWSTR,
                             LPSTARTUPINFOW, LPPROCESS_INFORMATION))impl(L"kernelvx.dll", "CreateProcessW");
        InitializeProcThreadAttributeList(NULL, 2, 0, &size);
        list = size ? HeapAlloc(GetProcessHeap(), 0, size) : NULL;
        if (upta && cpw && job && list && InitializeProcThreadAttributeList(list, 2, 0, &size)) {
            STARTUPINFOEXW si;
            PROCESS_INFORMATION pi;
            WCHAR cmd[MAX_PATH + 32], sys[MAX_PATH];
            DWORD policy = 1 /* PROCESS_CREATION_CHILD_PROCESS_RESTRICTED */;
            BOOL in = FALSE;
            GetSystemDirectoryW(sys, MAX_PATH);
            vx_wcscpyn(cmd, L"\"", MAX_PATH + 32);
            vx_wcscatn(cmd, sys, MAX_PATH + 32);
            vx_wcscatn(cmd, L"\\cmd.exe\" /c exit 7", MAX_PATH + 32);
            CHECK(upta(list, 0, 0x0002000D /* JOB_LIST */, &job, sizeof(job), NULL, NULL), L"UpdateProcThreadAttribute: a job list is taken");
            CHECK(upta(list, 0, 0x0002000E /* CHILD_PROCESS_POLICY */, &policy, sizeof(policy), NULL, NULL),
                  L"UpdateProcThreadAttribute: the child-process policy is taken (the job limits that)");
            vx_memset(&si, 0, sizeof(si));
            si.StartupInfo.cb = sizeof(si);
            si.lpAttributeList = list;
            if (cpw(NULL, cmd, NULL, NULL, FALSE, EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | CREATE_NO_WINDOW, NULL, NULL,
                    &si.StartupInfo, &pi)) {
                DWORD code = 0;
                /* Vista and 7 have no nested jobs (Microsoft Learn, "Nested
                 * Jobs": Windows 8 and later). When this test itself is in a
                 * job its children may not leave - Explorer's for programs of
                 * the Run key, the first minute after a sign-in on Vista - the
                 * child cannot join another, and VistaExt leaves it out of
                 * that job on purpose (vx_AssignProcessToJobObject). */
                JOBOBJECT_EXTENDED_LIMIT_INFORMATION x;
                const volatile ULONG *kuser = (const volatile ULONG *)(ULONG_PTR)0x7FFE0000;
                BOOL nested = kuser[0x26C / 4] > 6 || (kuser[0x26C / 4] == 6 && kuser[0x270 / 4] >= 2), mine = FALSE;
                BOOL stuck = !nested && IsProcessInJob(GetCurrentProcess(), NULL, &mine) && mine &&
                    !(QueryInformationJobObject(NULL, JobObjectExtendedLimitInformation, &x, sizeof(x), NULL) &&
                      (x.BasicLimitInformation.LimitFlags & (JOB_OBJECT_LIMIT_BREAKAWAY_OK | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK)));
                in = FALSE;
                if (stuck)
                    con_print(L"  info  this test runs in a job its children cannot leave, and this Windows has no nested jobs: the child %s in the job of its list\r\n",
                              IsProcessInJob(pi.hProcess, job, &in) && in ? L"is" : L"is not");
                else CHECK(IsProcessInJob(pi.hProcess, job, &in) && in, L"CreateProcessW: the child is in the job of its list");
                ResumeThread(pi.hThread);
                WaitForSingleObject(pi.hProcess, 10000);
                CHECK(GetExitCodeProcess(pi.hProcess, &code) && code == 7, L"... and runs when let go");
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            } else CHECK(FALSE, L"CreateProcessW with a job list starts the child");
            DeleteProcThreadAttributeList(list);
        } else con_print(L"  info  job list test not run\r\n");
        if (list) HeapFree(GetProcessHeap(), 0, list);
        if (job) CloseHandle(job);
    }

    /* Firefox's sandbox stops the program if this fails */
    if ((f = any(L"kernel32.dll", "GetProcessMitigationPolicy"))) {
        BOOL (WINAPI *gpmp)(HANDLE, int, PVOID, SIZE_T) = (BOOL (WINAPI *)(HANDLE, int, PVOID, SIZE_T))f;
        ULONGLONG two[2] = { 77, 77 }, one = 77;
        if (!on_wine()) {
            CHECK(gpmp(GetCurrentProcess(), 5 /* ProcessMitigationOptionsMask */, two, sizeof(two)),
                  L"GetProcessMitigationPolicy: Windows 10's two masks of protections");
            CHECK(gpmp(GetCurrentProcess(), 5, &one, sizeof(one)) && one == two[0] && !two[1], L"... the first is this Windows' own, the second empty");
        }
    }

    /* memory priority goes to Windows' page priority; other classes answer honestly */
    if ((f = any(L"kernel32.dll", "SetThreadInformation"))) {
        BOOL (WINAPI *sti)(HANDLE, int, PVOID, DWORD) = (BOOL (WINAPI *)(HANDLE, int, PVOID, DWORD))f;
        BOOL (WINAPI *gti)(HANDLE, int, PVOID, DWORD) = (BOOL (WINAPI *)(HANDLE, int, PVOID, DWORD))any(L"kernel32.dll", "GetThreadInformation");
        ULONG lo = 2, got = 0, normal = 5;
        BOOL set = sti(GetCurrentThread(), 0 /* ThreadMemoryPriority */, &lo, sizeof(lo));
        BOOL read = set && gti && gti(GetCurrentThread(), 0, &got, sizeof(got));
        if (!set && on_wine()) con_print(L"  info  Wine has no thread page priority (error %u)\r\n", GetLastError());
        else CHECK(set && read && got == 2, L"SetThreadInformation/GetThreadInformation: memory priority is applied and read back");
        sti(GetCurrentThread(), 0, &normal, sizeof(normal));
        SetLastError(0);
        {
            BOOL r = sti(GetCurrentThread(), 0, &lo, 2);
            DWORD e = GetLastError();
            if (!impl(L"kernelvx.dll", "SetThreadInformation"))
                con_print(L"  info  Windows' own SetThreadInformation with a wrong size: %d, error %u\r\n", r, e);
            else {
                CHECK(!r && e == ERROR_BAD_LENGTH /* as Windows 8 and 8.1 */, L"SetThreadInformation: wrong size refused");
                CHECK(!sti(GetCurrentThread(), 4, &lo, sizeof(lo)) && GetLastError() == ERROR_INVALID_PARAMETER,
                      L"SetThreadInformation: unknown class refused");
            }
        }
    }

    /* power requests: counted per request and type */
    if ((f = impl(L"kernelvx.dll", "PowerCreateRequest"))) {
        HANDLE (WINAPI *pcr)(PVOID) = (HANDLE (WINAPI *)(PVOID))f;
        BOOL (WINAPI *psr)(HANDLE, int) = (BOOL (WINAPI *)(HANDLE, int))impl(L"kernelvx.dll", "PowerSetRequest");
        BOOL (WINAPI *pcl)(HANDLE, int) = (BOOL (WINAPI *)(HANDLE, int))impl(L"kernelvx.dll", "PowerClearRequest");
        struct { ULONG ver; DWORD flags; PWSTR s; } rc = { 0, 1 /* POWER_REQUEST_CONTEXT_SIMPLE_STRING */, L"VistaExt test" };
        HANDLE r = pcr(&rc);
        BOOL ok = r != INVALID_HANDLE_VALUE && psr && pcl;
        CHECK(ok, L"PowerCreateRequest");
        if (ok) {
            CHECK(psr(r, 0) && psr(r, 1), L"PowerSetRequest: display and system");
            CHECK(pcl(r, 0), L"PowerClearRequest: display");
            CHECK(!pcl(r, 0) && GetLastError() == ERROR_INVALID_PARAMETER, L"PowerClearRequest: a type not set is refused");
            CHECK(pcl(r, 1), L"PowerClearRequest: system (the other request was still held)");
            CHECK(!psr(r, 9) && GetLastError() == ERROR_INVALID_PARAMETER, L"PowerSetRequest: unknown type refused");
            CHECK(!psr((HANDLE)(ULONG_PTR)0x1234, 0) && GetLastError() == ERROR_INVALID_HANDLE, L"PowerSetRequest: not a request handle");
            CloseHandle(r);
            {   /* one request after another for hours, as a browser makes them for videos: the closed ones make room */
                HANDLE keep[200];
                int i, bad = 0;
                for (i = 0; i < 200; i++) {
                    HANDLE q = pcr(&rc);
                    if (q == INVALID_HANDLE_VALUE || !psr(q, 0) || !pcl(q, 0)) bad++;
                    if (q != INVALID_HANDLE_VALUE) CloseHandle(q);
                    keep[i] = CreateEventW(NULL, FALSE, FALSE, NULL);      /* (the number is taken by something else) */
                }
                CHECK(!bad, L"PowerCreateRequest: 200 requests one after another");
                for (i = 0; i < 200; i++) CloseHandle(keep[i]);
                {   /* 100 open at once, set and cleared after others came */
                    HANDLE q[100];
                    for (i = 0; i < 100; i++) q[i] = pcr(&rc);
                    for (bad = 0, i = 0; i < 60; i++) if (!psr(q[i], 1)) bad++;
                    for (i = 0; i < 60; i++) if (!pcl(q[i], 1)) bad++;
                    CHECK(!bad, L"PowerCreateRequest: 100 open requests");
                    for (i = 0; i < 100; i++) CloseHandle(q[i]);
                }
            }
        }
    }

    /* ResolveLocaleName: a language alone gets its default locale */
    if ((f = any(L"kernel32.dll", "ResolveLocaleName"))) {
        int (WINAPI *rln)(LPCWSTR, LPWSTR, int) = (int (WINAPI *)(LPCWSTR, LPWSTR, int))f;
        WCHAR o[LOCALE_NAME_MAX_LENGTH];
        o[0] = 0; rln(L"en", o, LOCALE_NAME_MAX_LENGTH);
        con_print(L"  info  ResolveLocaleName en -> %s\r\n", o);
        CHECK(!vx_wcsicmp(o, L"en-US"), L"ResolveLocaleName(\"en\") is en-US");
        o[0] = 0; rln(L"de", o, LOCALE_NAME_MAX_LENGTH);
        CHECK(!vx_wcsicmp(o, L"de-DE"), L"ResolveLocaleName(\"de\") is de-DE");
        o[0] = 0; rln(L"de-AT", o, LOCALE_NAME_MAX_LENGTH);
        CHECK(!vx_wcsicmp(o, L"de-AT"), L"ResolveLocaleName(\"de-AT\") stays de-AT");
        o[0] = 'x';
        CHECK(rln(L"", o, LOCALE_NAME_MAX_LENGTH) == 1 && !o[0], L"ResolveLocaleName(\"\") is the invariant locale");
    }

    /* storage geometry and alignment from the file's real volume */
    {
        HANDLE h = CreateFileW(me, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
        ULONG si[7], al = 99;
        if (h != INVALID_HANDLE_VALUE) {
            BOOL a = GetFileInformationByHandleEx(h, (FILE_INFO_BY_HANDLE_CLASS)16 /* FileStorageInfo */, si, sizeof(si));
            DWORD ea = GetLastError();
            BOOL b = GetFileInformationByHandleEx(h, (FILE_INFO_BY_HANDLE_CLASS)17 /* FileAlignmentInfo */, &al, sizeof(al));
            DWORD eb = GetLastError();
            if (a) con_print(L"  info  FileStorageInfo: logical %u, physical %u, offset %u\r\n", si[0], si[1], si[5]);
            else con_print(L"  info  FileStorageInfo: error %u\r\n", ea);
            if (!b) con_print(L"  info  FileAlignmentInfo: error %u\r\n", eb);
            CHECK(a && si[0] >= 512 && !(si[0] & (si[0] - 1)) && si[1] >= si[0] && !(si[1] & (si[1] - 1)),
                  L"GetFileInformationByHandleEx(FileStorageInfo): real sector sizes");
            if (!b && on_wine() && eb == ERROR_INVALID_FUNCTION) con_print(L"  info  Wine has no FileAlignmentInformation\r\n");
            else CHECK(b && al < 4096, L"GetFileInformationByHandleEx(FileAlignmentInfo)");
            CloseHandle(h);
        }
    }

    /* options that came with Windows 7, of functions every Windows has */
    if ((f = any(L"kernel32.dll", "FindFirstFileExW"))) {
        HANDLE (WINAPI *fff)(LPCWSTR, int, void *, int, void *, DWORD) = (HANDLE (WINAPI *)(LPCWSTR, int, void *, int, void *, DWORD))f;
        WIN32_FIND_DATAW d;
        HANDLE h = fff(L"C:\\*", 1 /* FindExInfoBasic */, &d, 0, NULL, 2 /* LARGE_FETCH */);
        int files = 0;
        if (h != INVALID_HANDLE_VALUE) {
            do files++; while (FindNextFileW(h, &d));
            FindClose(h);
        }
        CHECK(files > 1, L"FindFirstFileExW(FindExInfoBasic, LARGE_FETCH) lists a folder");
        h = fff(L"C:\\no such folder\\*", 1, &d, 0, NULL, 2);
        CHECK(h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_PATH_NOT_FOUND, L"FindFirstFileExW: a missing folder is reported as one");
    }
    if ((f = any(L"kernel32.dll", "CompareStringEx"))) {
        int (WINAPI *cse)(LPCWSTR, DWORD, LPCWSTR, int, LPCWSTR, int, void *, void *, LPARAM) =
            (int (WINAPI *)(LPCWSTR, DWORD, LPCWSTR, int, LPCWSTR, int, void *, void *, LPARAM))f;
        CHECK(cse(L"en-US", 8 /* SORT_DIGITSASNUMBERS */, L"a", 1, L"b", 1, NULL, NULL, 0) == CSTR_LESS_THAN,
              L"CompareStringEx(SORT_DIGITSASNUMBERS) compares");
    }

    /* jobs within jobs: this program puts itself in one, then a child of its
     * own (which is in that job too) in a second. Windows 8 has nested jobs;
     * on Vista and 7 VistaExt lets a job that restricts nothing pass, and
     * never one that does */
    if ((f = any(L"kernel32.dll", "AssignProcessToJobObject"))) {
        BOOL (WINAPI *apj)(HANDLE, HANDLE) = (BOOL (WINAPI *)(HANDLE, HANDLE))f;
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION e;
        JOBOBJECT_BASIC_UI_RESTRICTIONS ui = { JOB_OBJECT_UILIMIT_DESKTOP | JOB_OBJECT_UILIMIT_HANDLES };
        HANDLE j1 = CreateJobObjectW(NULL, NULL), j2 = CreateJobObjectW(NULL, NULL), j3 = CreateJobObjectW(NULL, NULL);
        WCHAR cmd[MAX_PATH + 20];
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        BOOL in = FALSE, plain, box, r;
        vx_memset(&e, 0, sizeof(e));
        e.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(j2, JobObjectExtendedLimitInformation, &e, sizeof(e));
        SetInformationJobObject(j3, JobObjectBasicUIRestrictions, &ui, sizeof(ui));
        vx_memset(&si, 0, sizeof(si));
        si.cb = sizeof(si);
        GetSystemDirectoryW(cmd, MAX_PATH);
        vx_wcscatn(cmd, L"\\ping.exe 127.0.0.1", MAX_PATH + 20);
        if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
            r = AssignProcessToJobObject(j1, pi.hProcess);
            IsProcessInJob(pi.hProcess, NULL, &in);
            plain = apj(j2, pi.hProcess);
            box = apj(j3, pi.hProcess);
            if (!r || !in) con_print(L"  info  the first job did not work here (%u)\r\n", GetLastError());
            else {
                CHECK(plain, L"AssignProcessToJobObject: a second job without restrictions is accepted");
                CHECK(!box || IsProcessInJob(pi.hProcess, j3, &in) && in,
                      L"AssignProcessToJobObject: a job with restrictions only succeeds if it really applies");
            }
            TerminateProcess(pi.hProcess, 0);
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        }
        CloseHandle(j1); CloseHandle(j2); CloseHandle(j3);
    }

    /* PathAllocCanonicalize's flags */
    /* (the PATHCCH_ENSURE_* and CANONICALIZE_SLASHES flags are Windows 10's:
     * Windows 8's own function is only reported) */
    if ((f = any(L"kernelbase.dll", "PathAllocCanonicalize")) && !impl(L"kernelvx.dll", "PathAllocCanonicalize")) {
        HRESULT (WINAPI *pac)(PCWSTR, ULONG, PWSTR *) = (HRESULT (WINAPI *)(PCWSTR, ULONG, PWSTR *))f;
        PWSTR o = NULL;
        HRESULT hr = pac(L"C:\\a\\..\\b", 0x20, &o);
        con_print(L"  info  Windows' own PathAllocCanonicalize(ENSURE_TRAILING_SLASH): 0x%08x %s\r\n", (UINT)hr, o ? o : L"-");
        LocalFree(o); o = NULL;
        hr = pac(L"C:\\a", 0x1000, &o);
        con_print(L"  info  Windows' own PathAllocCanonicalize(unknown flag): 0x%08x\r\n", (UINT)hr);
        LocalFree(o);
    }
    if ((f = impl(L"kernelvx.dll", "PathAllocCanonicalize"))) {
        HRESULT (WINAPI *pac)(PCWSTR, ULONG, PWSTR *) = (HRESULT (WINAPI *)(PCWSTR, ULONG, PWSTR *))f;
        PWSTR o = NULL;
        HRESULT hr;
        hr = pac(L"C:\\a\\..\\b", 0x20 /* ENSURE_TRAILING_SLASH */, &o);
        CHECK(SUCCEEDED(hr) && o && !vx_wcsicmp(o, L"C:\\b\\"), L"PathAllocCanonicalize: ENSURE_TRAILING_SLASH");
        LocalFree(o); o = NULL;
        hr = pac(L"C:\\a\\.\\b", 0x10 /* ENSURE_IS_EXTENDED_LENGTH_PATH */, &o);
        CHECK(SUCCEEDED(hr) && o && !vx_wcsicmp(o, L"\\\\?\\C:\\a\\b"), L"PathAllocCanonicalize: ENSURE_IS_EXTENDED_LENGTH_PATH");
        LocalFree(o); o = NULL;
        hr = pac(L"\\\\srv\\share\\x", 0x10, &o);
        CHECK(SUCCEEDED(hr) && o && !vx_wcsicmp(o, L"\\\\?\\UNC\\srv\\share\\x"), L"PathAllocCanonicalize: extended form of a UNC path");
        LocalFree(o); o = NULL;
        hr = pac(L"C:/a/b/../c", 0x40 /* CANONICALIZE_SLASHES */, &o);
        CHECK(SUCCEEDED(hr) && o && !vx_wcsicmp(o, L"C:\\a\\c"), L"PathAllocCanonicalize: CANONICALIZE_SLASHES");
        LocalFree(o); o = NULL;
        CHECK(pac(L"C:\\a", 0x1000, &o) == E_INVALIDARG && !o, L"PathAllocCanonicalize: unknown flag refused");
    }

    /* screen-capture exclusion: Vista cannot, so it must not say it did */
    if ((f = impl(L"uservx.dll", "SetWindowDisplayAffinity"))) {
        BOOL (WINAPI *swda)(HWND, DWORD) = (BOOL (WINAPI *)(HWND, DWORD))f;
        HWND w = CreateWindowExW(0, L"STATIC", L"vxtest", WS_POPUP, 0, 0, 10, 10, NULL, NULL, NULL, NULL);
        CHECK(w && !swda(w, 1 /* WDA_MONITOR */) && GetLastError() == ERROR_NOT_SUPPORTED,
              L"SetWindowDisplayAffinity(WDA_MONITOR) fails with ERROR_NOT_SUPPORTED");
        CHECK(w && swda(w, 0), L"SetWindowDisplayAffinity(WDA_NONE) succeeds");
        if (w) DestroyWindow(w);
    }

    /* a window in the style Chromium asks for when told Windows 11 (Windows 8's
     * WS_EX_NOREDIRECTIONBITMAP): made all the same */
    if ((f = impl(L"uservx.dll", "CreateWindowExW"))) {
        HWND (WINAPI *cwx)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID) =
            (HWND (WINAPI *)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID))f;
        HWND w = cwx(0x00200000, L"STATIC", L"vxtest", WS_POPUP, 0, 0, 10, 10, NULL, NULL, NULL, NULL);
        CHECK(w != NULL, L"CreateWindowExW: a window with WS_EX_NOREDIRECTIONBITMAP is made (Chromium told Windows 11)");
        if (w) DestroyWindow(w);
        w = CreateWindowExW(0, L"STATIC", L"vxtest", WS_POPUP, 0, 0, 10, 10, NULL, NULL, NULL, NULL);
        if (w) {
            HWND c = cwx(0x00280024 /* Chromium's: also layered */, L"STATIC", L"", WS_CHILD | WS_VISIBLE | WS_DISABLED, 0, 0, 5, 5, w,
                         NULL, NULL, NULL);
            CHECK(c != NULL, L"CreateWindowExW: ... and a layered child window");
            DestroyWindow(w);
        }
    }

    /* a registry watch that outlives the thread that asked for it (Windows 8's
     * REG_NOTIFY_THREAD_AGNOSTIC, which Chromium always passes) */
    if ((f = impl(L"advapivx.dll", "RegNotifyChangeKeyValue"))) {
        HKEY k = NULL;
        g_notify.f = (LONG (WINAPI *)(HKEY, BOOL, DWORD, HANDLE, BOOL))f;
        g_notify.ev = CreateEventW(NULL, TRUE, FALSE, NULL);
        if (!RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\VistaExtTest\\notify", 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL) &&
            g_notify.ev) {
            HANDLE t;
            DWORD one = 1;
            g_notify.key = k;
            g_notify.r = -1;
            t = CreateThread(NULL, 0, notify_from_thread, NULL, 0, NULL);
            if (t) { WaitForSingleObject(t, 5000); CloseHandle(t); }
            CHECK(g_notify.r == ERROR_SUCCESS, L"RegNotifyChangeKeyValue with REG_NOTIFY_THREAD_AGNOSTIC succeeds");
            CHECK(WaitForSingleObject(g_notify.ev, 300) == WAIT_TIMEOUT, L"... its event stays unsignalled when the asking thread ends");
            RegSetValueExW(k, L"v", 0, REG_DWORD, (const BYTE *)&one, sizeof(one));
            CHECK(WaitForSingleObject(g_notify.ev, 3000) == WAIT_OBJECT_0, L"... and is signalled by a change of the key");
            RegCloseKey(k);
            RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\VistaExtTest\\notify");
        }
        if (g_notify.ev) CloseHandle(g_notify.ev);
    }

    /* apartments: threads in the MTA share one; a thread without COM has
     * none, unless the process has an MTA, which such a thread then belongs
     * to (Microsoft's "implicit MTA") */
    if ((g_apt.f = (rgai_fn)any(L"combase.dll", "RoGetApartmentIdentifier"))) {
        HANDLE ta, tb;
        g_apt.a_in = CreateEventW(NULL, TRUE, FALSE, NULL);
        g_apt.b_done = CreateEventW(NULL, TRUE, FALSE, NULL);
        ta = CreateThread(NULL, 0, apt_a, NULL, 0, NULL);
        tb = CreateThread(NULL, 0, apt_b, NULL, 0, NULL);
        WaitForSingleObject(ta, 15000); WaitForSingleObject(tb, 15000);
        CloseHandle(ta); CloseHandle(tb); CloseHandle(g_apt.a_in); CloseHandle(g_apt.b_done);
        if (on_wine() || !impl(L"combase.dll", "RoGetApartmentIdentifier"))
            con_print(L"  info  Windows' (or Wine's) own combase answers here (without COM: 0x%08x)\r\n", (UINT)g_apt.none_hr);
        else CHECK(g_apt.none_hr == CO_E_NOTINITIALIZED || (g_apt.none_hr == S_OK && g_apt.none_id == g_apt.a_id),
                   L"RoGetApartmentIdentifier without COM: none, or the implicit MTA");
        con_print(L"  info  RoGetApartmentIdentifier: no COM 0x%08x/%08x%08x, A 0x%08x/%08x%08x, B 0x%08x/%08x%08x\r\n",
                  (UINT)g_apt.none_hr, (UINT)(g_apt.none_id >> 32), (UINT)g_apt.none_id,
                  (UINT)g_apt.a_hr, (UINT)(g_apt.a_id >> 32), (UINT)g_apt.a_id,
                  (UINT)g_apt.b_hr, (UINT)(g_apt.b_id >> 32), (UINT)g_apt.b_id);
        /* Windows 8's own refuses desktop programs (ERROR_API_UNAVAILABLE): only reported */
        if (impl(L"combase.dll", "RoGetApartmentIdentifier") || on_wine())
            CHECK(g_apt.a_hr == S_OK && g_apt.b_hr == S_OK && g_apt.a_id == g_apt.b_id,
                  L"RoGetApartmentIdentifier: two threads in the MTA share one apartment");
    }

    /* ApiInformation (Windows 10): add-ons ask it while they load */
    {
        typedef struct { HRESULT (WINAPI *qi)(void *, REFIID, void **); ULONG (WINAPI *add)(void *); ULONG (WINAPI *rel)(void *);
                         void *insp[3]; void *m[8]; HRESULT (WINAPI *contract)(void *, void *, UINT16, BYTE *); } vt;
        static const GUID st = { 0x997439FE, 0xF681, 0x4A11, { 0xB4, 0x16, 0xC1, 0x3A, 0x47, 0xE8, 0xBA, 0x36 } };
        static const WCHAR cls[] = L"Windows.Foundation.Metadata.ApiInformation", con[] = L"Windows.Foundation.UniversalApiContract";
        HMODULE api = LoadLibraryW(L"api-ms-win-core-winrt-l1-1-0.dll");
        HRESULT (WINAPI *gaf)(void *, REFIID, void **) = api ? (void *)GetProcAddress(api, "RoGetActivationFactory") : NULL;
        HRESULT (WINAPI *mk)(const WCHAR *, UINT32, void **) = (void *)any(L"combase.dll", "WindowsCreateString");
        HRESULT (WINAPI *init)(int) = (void *)any(L"combase.dll", "RoInitialize");
        void *h = NULL, *c = NULL, *o = NULL;
        BYTE b = 7;
        HRESULT hr;
        if (gaf && mk && !on_wine()) {
            if (init) init(1);
            mk(cls, sizeof(cls) / 2 - 1, &h);
            mk(con, sizeof(con) / 2 - 1, &c);
            hr = gaf(h, &st, &o);
            con_print(L"  info  ApiInformation: 0x%08x\r\n", (UINT)hr);
            CHECK(hr == S_OK && o && (*(vt **)o)->contract(o, c, 1, &b) == S_OK && b == 0,
                  L"ApiInformation is there, and Windows 10's contracts are not");
            if (o) (*(vt **)o)->rel(o);
        }
    }

    /* UISettings with IUISettings3 (src/combase/uisettings.c), as C++/WinRT
     * (Qt 6's window plugin) uses it: factory, ActivateInstance, then the
     * colours. VistaExt's own entry (combvx on Vista and 7, olevx on 8), and on
     * Windows the route programs take (Wine has a UISettings of its own). */
    {
        typedef HRESULT (WINAPI *qi_fn)(void *, REFIID, void **);
        typedef struct { qi_fn qi; ULONG (WINAPI *add)(void *); ULONG (WINAPI *rel)(void *); void *insp[3];
                         HRESULT (WINAPI *activate)(void *, void **); } fvt;
        typedef struct { qi_fn qi; ULONG (WINAPI *add)(void *); ULONG (WINAPI *rel)(void *); void *insp[3];
                         HRESULT (WINAPI *color)(void *, int, BYTE *); } s3vt;
        typedef struct { qi_fn qi; ULONG (WINAPI *add)(void *); ULONG (WINAPI *rel)(void *); void *insp[3];
                         void *m[10]; HRESULT (WINAPI *dblclick)(void *, UINT32 *); void *hover;
                         HRESULT (WINAPI *element)(void *, int, BYTE *); } svt;
        static const GUID af = { 0x00000035, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } },
            s1 = { 0x85361600, 0x1C63, 0x4627, { 0xBC, 0xB1, 0x3A, 0x89, 0xE0, 0xBC, 0x9C, 0x55 } },
            s3 = { 0x03021BE4, 0x5254, 0x4781, { 0x81, 0x94, 0x51, 0x68, 0xF7, 0xD0, 0x6D, 0x7B } };
        static const WCHAR cls[] = L"Windows.UI.ViewManagement.UISettings";
        HRESULT (WINAPI *gaf)(void *, REFIID, void **) = (void *)impl(L"combvx.dll", "RoGetActivationFactory");
        HRESULT (WINAPI *mk)(const WCHAR *, UINT32, void **) = (void *)impl(L"combvx.dll", "WindowsCreateString");
        int round;
        if (!gaf) {
            gaf = (void *)impl(L"olevx.dll", "RoGetActivationFactory");
            mk = (void *)any(L"combase.dll", "WindowsCreateString");
        }
        CHECK(gaf && mk, L"UISettings: VistaExt's RoGetActivationFactory (combvx or olevx)");
        for (round = 0; round < 2 && gaf && mk; round++) {
            void *h = NULL, *fac = NULL, *ins = NULL, *set = NULL, *set3 = NULL;
            BYTE acc[4] = { 0 }, dark[4] = { 0 }, light[4] = { 0 }, fg[4] = { 0 }, win[4] = { 0 };
            UINT32 dc = 0;
            COLORREF wt = GetSysColor(COLOR_WINDOWTEXT), ww = GetSysColor(COLOR_WINDOW);
            if (round == 1) {           /* the way programs get there, on Windows */
                HMODULE api = LoadLibraryW(L"api-ms-win-core-winrt-l1-1-0.dll");
                if (on_wine() || !api || !(gaf = (void *)GetProcAddress(api, "RoGetActivationFactory"))) break;
                mk = (void *)any(L"combase.dll", "WindowsCreateString");
                if (!mk) break;
            }
            mk(cls, sizeof(cls) / 2 - 1, &h);
            if (gaf(h, &af, &fac) != S_OK || !fac) { CHECK(FALSE, round ? L"UISettings: the factory, as programs ask for it" : L"UISettings: the factory"); continue; }
            CHECK((*(fvt **)fac)->activate(fac, &ins) == S_OK && ins &&
                  (*(fvt **)ins)->qi(ins, &s1, &set) == S_OK && set && (*(fvt **)ins)->qi(ins, &s3, &set3) == S_OK && set3,
                  round ? L"UISettings (as programs get it): IUISettings and IUISettings3" : L"UISettings: IUISettings and IUISettings3");
            if (set3 && set) {
                CHECK((*(s3vt **)set3)->color(set3, 5, acc) == S_OK && acc[0] == 255 &&
                      (*(s3vt **)set3)->color(set3, 4, dark) == S_OK && (*(s3vt **)set3)->color(set3, 6, light) == S_OK &&
                      dark[1] + dark[2] + dark[3] <= acc[1] + acc[2] + acc[3] && light[1] + light[2] + light[3] >= acc[1] + acc[2] + acc[3] &&
                      (*(s3vt **)set3)->color(set3, 9, fg) == E_INVALIDARG,
                      L"UISettings: an opaque accent colour, darker and lighter shades, no Complement");
                CHECK((*(s3vt **)set3)->color(set3, 1, fg) == S_OK && fg[1] == GetRValue(wt) && fg[2] == GetGValue(wt) && fg[3] == GetBValue(wt) &&
                      (*(svt **)set)->element(set, 11, win) == S_OK && win[1] == GetRValue(ww) && win[3] == GetBValue(ww) &&
                      (*(svt **)set)->dblclick(set, &dc) == S_OK && dc == GetDoubleClickTime(),
                      L"UISettings: the system's own colours and double-click time");
            }
            if (set3) (*(fvt **)set3)->rel(set3);
            if (set) (*(fvt **)set)->rel(set);
            if (ins) (*(fvt **)ins)->rel(ins);
            (*(fvt **)fac)->rel(fac);
        }
    }

    /* the empty JsonObject VistaExt's combase has (src/combase/json.c), used
     * the way C++/WinRT makes one */
    {
        typedef HRESULT (WINAPI *create_fn)(const WCHAR *, UINT32, void **);
        typedef HRESULT (WINAPI *factory_fn)(void *, REFIID, void **);
        typedef struct { HRESULT (WINAPI *qi)(void *, REFIID, void **); ULONG (WINAPI *add)(void *); ULONG (WINAPI *rel)(void *);
                         void *insp[3]; void *m[7]; } vt;
        typedef HRESULT (WINAPI *make_fn)(void *, void **);
        static const GUID iaf = { 0x00000035, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } },
            obj = { 0x064E24DD, 0x29C2, 0x4F83, { 0x9A, 0xC1, 0x9E, 0xE1, 0x15, 0x78, 0xBE, 0xB3 } },
            val = { 0xA3219ECB, 0xF0B3, 0x4DCD, { 0xBE, 0xEE, 0x19, 0xD4, 0x8C, 0xD3, 0xED, 0x1E } };
        static const WCHAR name[] = L"Windows.Data.Json.JsonObject", other[] = L"Windows.Data.Json.JsonArray";
        factory_fn gaf = (factory_fn)impl(L"combase.dll", "RoGetActivationFactory");
        create_fn mk = (create_fn)any(L"combase.dll", "WindowsCreateString");
        const WCHAR *(WINAPI *raw)(void *, UINT32 *) = (void *)any(L"combase.dll", "WindowsGetStringRawBuffer");
        void *h = NULL, *h2 = NULL, *f = NULL, *o = NULL, *j = NULL, *v = NULL, *s = NULL, *none = &none;
        int type = -1;
        /* a string as C++/WinRT builds it itself: Windows' own layout */
        struct { UINT32 flags, len, pad[2]; const WCHAR *p; } own = { 1, sizeof(name) / 2 - 1, { 0 }, name };
        if (gaf && mk && raw) {
            struct { UINT32 flags, len, pad[2]; const WCHAR *p; LONG refs; } *made = NULL;
            void *dup = NULL;
            HRESULT (WINAPI *dupl)(void *, void **) = (void *)any(L"combase.dll", "WindowsDuplicateString");
            void *f2 = NULL;
            CHECK(gaf(&own, &iaf, &f2) == S_OK && f2, L"a Windows Runtime string the program made itself is understood");
            mk(name, sizeof(name) / 2 - 1, (void **)&made);
            CHECK(made && made->flags == 0 && made->len == sizeof(name) / 2 - 1 && made->refs == 1 && !vx_wcsicmp(made->p, name) &&
                  dupl(made, &dup) == S_OK && dup == made && made->refs == 2, L"... and one made for it has Windows' layout");
            mk(name, sizeof(name) / 2 - 1, &h);
            mk(other, sizeof(other) / 2 - 1, &h2);
            CHECK(gaf(h2, &iaf, &none) == REGDB_E_CLASSNOTREG && !none, L"Windows Runtime classes that are not there: class not registered");
            CHECK(gaf(h, &iaf, &f) == S_OK && f, L"JsonObject: activation factory");
            if (f && ((make_fn)(*(vt **)f)->m[0])(f, &o) == S_OK && o && (*(vt **)o)->qi(o, &obj, &j) == S_OK &&
                (*(vt **)j)->qi(j, &val, &v) == S_OK) {
                ((HRESULT (WINAPI *)(void *, int *))(*(vt **)v)->m[0])(v, &type);
                ((HRESULT (WINAPI *)(void *, void **))(*(vt **)v)->m[1])(v, &s);
                CHECK(type == 5 && s && !vx_wcsicmp(raw(s, NULL), L"{}"), L"JsonObject: an empty object, \"{}\"");
                (*(vt **)v)->rel(v);
                (*(vt **)j)->rel(j);
                CHECK((*(vt **)o)->rel(o) == 0, L"JsonObject: freed with its last reference");
            } else CHECK(FALSE, L"JsonObject: an empty object, \"{}\"");
        }
    }

    /* power-setting callbacks: Windows reports the current value right after
     * registering; unregistering twice fails */
    {
        /* VistaExt's (what programs get through the power-setting API set),
         * else Windows' own (Windows 8); Windows 7's own powrprof has the
         * function but refuses callbacks: only reported */
        DWORD (WINAPI *reg)(LPCGUID, DWORD, HANDLE, PVOID *) =
            (DWORD (WINAPI *)(LPCGUID, DWORD, HANDLE, PVOID *))impl(L"kernelvx.dll", "PowerSettingRegisterNotification");
        DWORD (WINAPI *unreg)(PVOID) = (DWORD (WINAPI *)(PVOID))impl(L"kernelvx.dll", "PowerSettingUnregisterNotification");
        if (reg && any(L"powrprof.dll", "PowerSettingRegisterNotification")) {
            DWORD (WINAPI *own)(LPCGUID, DWORD, HANDLE, PVOID *) =
                (DWORD (WINAPI *)(LPCGUID, DWORD, HANDLE, PVOID *))any(L"powrprof.dll", "PowerSettingRegisterNotification");
            DWORD (WINAPI *ownu)(PVOID) = (DWORD (WINAPI *)(PVOID))any(L"powrprof.dll", "PowerSettingUnregisterNotification");
            static const GUID g0 = { 0x5d3e9a59, 0xe9d5, 0x4b00, { 0xa6, 0xbd, 0xff, 0x34, 0xff, 0x51, 0x65, 0x48 } };
            struct { PVOID cb; PVOID ctx; } p0 = { (PVOID)power_cb, NULL };
            PVOID h0 = NULL;
            DWORD e0 = own(&g0, 2, (HANDLE)&p0, &h0);
            con_print(L"  info  Windows' own powrprof PowerSettingRegisterNotification (callback form): error %u\r\n", e0);
            if (!e0 && h0 && ownu) ownu(h0);
            Sleep(300);
            g_power_calls = 0;
        }
        if (!reg) reg = (DWORD (WINAPI *)(LPCGUID, DWORD, HANDLE, PVOID *))any(L"powrprof.dll", "PowerSettingRegisterNotification");
        if (!unreg) unreg = (DWORD (WINAPI *)(PVOID))any(L"powrprof.dll", "PowerSettingUnregisterNotification");
        if (reg && unreg) {
            static const GUID acdc = { 0x5d3e9a59, 0xe9d5, 0x4b00, { 0xa6, 0xbd, 0xff, 0x34, 0xff, 0x51, 0x65, 0x48 } };
            struct { PVOID cb; PVOID ctx; } p = { (PVOID)power_cb, NULL };
            PVOID h = NULL;
            DWORD e = reg(&acdc, 2 /* DEVICE_NOTIFY_CALLBACK */, (HANDLE)&p, &h), t;
            if (e) con_print(L"  info  PowerSettingRegisterNotification: error %u\r\n", e);
            CHECK(!e && h, L"PowerSettingRegisterNotification (callback form)");
            for (t = 0; !e && t < 50 && !g_power_calls; t++) Sleep(100);
            if (!g_power_calls && on_wine()) con_print(L"  info  Wine sends no power-setting notifications\r\n");
            else CHECK(g_power_calls > 0 && g_power_type == 0x8013, L"... and the current value comes right away (PBT_POWERSETTINGCHANGE)");
            CHECK(!e && unreg(h) == ERROR_SUCCESS, L"PowerSettingUnregisterNotification");
        }
    }
    if ((f = impl(L"uservx.dll", "RegisterSuspendResumeNotification"))) {
        HANDLE (WINAPI *rsr)(HANDLE, DWORD) = (HANDLE (WINAPI *)(HANDLE, DWORD))f;
        BOOL (WINAPI *ursr)(HANDLE) = (BOOL (WINAPI *)(HANDLE))impl(L"uservx.dll", "UnregisterSuspendResumeNotification");
        struct { PVOID cb; PVOID ctx; } p = { (PVOID)power_cb, NULL };
        HANDLE h = rsr((HANDLE)&p, 2 /* DEVICE_NOTIFY_CALLBACK */);
        CHECK(h != NULL, L"RegisterSuspendResumeNotification (callback form)");
        CHECK(h && ursr && ursr(h), L"UnregisterSuspendResumeNotification");
        CHECK(h && ursr && !ursr(h), L"UnregisterSuspendResumeNotification: a second time fails");
        CHECK(!rsr(NULL, 2) && GetLastError() == ERROR_INVALID_PARAMETER, L"RegisterSuspendResumeNotification: no callback refused");
    }

    /* device notifications */
    {
        typedef DWORD (WINAPI *cmr_fn)(PVOID, PVOID, PVOID, HANDLE *);
        typedef DWORD (WINAPI *cmu_fn)(HANDLE);
        cmr_fn cmr = (cmr_fn)impl(L"cfgmgrvx.dll", "CM_Register_Notification");
        cmu_fn cmu = (cmu_fn)impl(L"cfgmgrvx.dll", "CM_Unregister_Notification");
        BOOL ours = cmr != NULL;
        if (!cmr) { cmr = (cmr_fn)any(L"cfgmgr32.dll", "CM_Register_Notification"); cmu = (cmu_fn)any(L"cfgmgr32.dll", "CM_Unregister_Notification"); }
        if (cmr && cmu) {
            struct { DWORD cb, flags; int type; DWORD res; union { GUID g; HANDLE h; WCHAR id[200]; } u; } flt;
            HANDLE n = NULL;
            vx_memset(&flt, 0, sizeof(flt));
            flt.cb = sizeof(flt);
            flt.flags = 1;               /* CM_NOTIFY_FILTER_FLAG_ALL_INTERFACE_CLASSES */
            CHECK(sizeof(flt) == 416, L"(the test's CM_NOTIFY_FILTER has Windows' size)");
            CHECK(cmr(&flt, NULL, (PVOID)device_cb, &n) == 0 && n, L"CM_Register_Notification: all device interfaces");
            CHECK(n && cmu(n) == 0, L"CM_Unregister_Notification");
            if (ours) {
                CHECK(cmu(n) == 0x1F, L"CM_Unregister_Notification: a second time fails (CR_INVALID_DATA)");
                flt.type = 2;            /* device instance */
                flt.flags = 2;
                CHECK(cmr(&flt, NULL, (PVOID)device_cb, &n) == 0x34, L"CM_Register_Notification: device instances are not on this Windows (CR_CALL_NOT_IMPLEMENTED)");
                flt.type = 0;
                flt.flags = 0;
                flt.cb = 100;
                CHECK(cmr(&flt, NULL, (PVOID)device_cb, &n) == 0x1F, L"CM_Register_Notification: wrong size refused");
            }
        }
    }

    /* GetHostNameW: the name gethostname gives, in UTF-16; too small a buffer is WSAEFAULT */
    {
        typedef int (WINAPI *ghnw_fn)(PWSTR, int);
        typedef int (WINAPI *ghn_fn)(char *, int);
        typedef int (WINAPI *wsas_fn)(WORD, void *);
        typedef int (WINAPI *wsae_fn)(void);
        ghnw_fn ghnw = (ghnw_fn)any(L"ws2_32.dll", "GetHostNameW");
        ghn_fn ghn = (ghn_fn)any(L"ws2_32.dll", "gethostname");
        wsas_fn wsas = (wsas_fn)any(L"ws2_32.dll", "WSAStartup");
        wsae_fn wsae = (wsae_fn)any(L"ws2_32.dll", "WSAGetLastError");
        static BYTE wsad[512];
        if (ghnw && ghn && wsas && wsae && !wsas(0x0202, wsad)) {
            WCHAR w[257], a2w[257];
            char a[257];
            int r = ghnw(w, 257);
            con_print(L"  info  GetHostNameW: %s\r\n", r ? L"(failed)" : w);
            CHECK(!r && !ghn(a, sizeof(a)) && MultiByteToWideChar(CP_ACP, 0, a, -1, a2w, 257) && !vx_wcsicmp(w, a2w),
                  L"GetHostNameW gives the name gethostname gives");
            CHECK(ghnw(w, 1) == -1 && wsae() == 10014 /* WSAEFAULT */, L"GetHostNameW: too small a buffer is WSAEFAULT");
            {   /* a socket that programs started later do not get (a flag of Windows 7 SP1) */
                typedef UINT_PTR (WINAPI *sock_fn)(int, int, int, void *, UINT, DWORD);
                sock_fn mk = (sock_fn)any(L"ws2_32.dll", "WSASocketW");
                int (WINAPI *cl)(UINT_PTR) = (void *)any(L"ws2_32.dll", "closesocket");
                UINT_PTR s = mk ? mk(2 /* AF_INET */, 1 /* SOCK_STREAM */, 6 /* TCP */, NULL, 0, 0x01 | 0x80) : (UINT_PTR)-1;
                DWORD hf = 99;
                if (s != (UINT_PTR)-1) GetHandleInformation((HANDLE)s, &hf);
                CHECK(s != (UINT_PTR)-1 && !(hf & HANDLE_FLAG_INHERIT), L"WSASocketW: a socket that is not inherited");
                {   /* protocol 0: Vista refuses the flag with another error then (Signal) */
                    UINT_PTR s0 = mk(2, 1, 0, NULL, 0, 0x81);
                    CHECK(s0 != (UINT_PTR)-1, L"... also with protocol 0");
                    if (s0 != (UINT_PTR)-1) cl(s0);
                }
                if (s != (UINT_PTR)-1) cl(s);
            }
            {   /* what Rust's network library does with the socket driver: opened with SYNCHRONIZE only */
                typedef BOOL (WINAPI *modes_fn)(HANDLE, UCHAR);
                modes_fn modes = (modes_fn)any(L"kernel32.dll", "SetFileCompletionNotificationModes");
                HANDLE d = CreateFileW(L"\\\\.\\GLOBALROOT\\Device\\Afd\\VxTest", SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                       NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
                if (d == INVALID_HANDLE_VALUE) con_print(L"  info  the socket driver cannot be opened by name here (%u)\r\n", GetLastError());
                else {
                    CHECK(modes && modes(d, 2 /* FILE_SKIP_SET_EVENT_ON_HANDLE */), L"SetFileCompletionNotificationModes on a handle without write access");
                    CloseHandle(d);
                }
            }
        } else CHECK(ghnw != NULL, L"GetHostNameW is found through ws2_32");
    }

    /* SetThreadpoolTimerEx: TRUE only for a setting cancelled before it came due */
    {
        BOOL (WINAPI *ste)(PTP_TIMER, PFILETIME, DWORD, DWORD) =
            (BOOL (WINAPI *)(PTP_TIMER, PFILETIME, DWORD, DWORD))any(L"kernel32.dll", "SetThreadpoolTimerEx");
        PTP_TIMER t = CreateThreadpoolTimer(tp_timer_cb, NULL, NULL);
        CHECK(ste && t, L"SetThreadpoolTimerEx is found");
        if (ste && t) {
            LARGE_INTEGER d;
            FILETIME ft;
            CHECK(!ste(t, NULL, 0, 0), L"SetThreadpoolTimerEx: a timer never set was not cancelled (FALSE)");
            d.QuadPart = -100000000LL;                        /* in 10 s */
            ft.dwLowDateTime = d.LowPart; ft.dwHighDateTime = (DWORD)d.HighPart;
            SetThreadpoolTimer(t, &ft, 0, 0);
            CHECK(ste(t, NULL, 0, 0), L"SetThreadpoolTimerEx: stopping a timer due in 10 s cancels it (TRUE)");
            d.QuadPart = -10000LL;                            /* in 1 ms */
            ft.dwLowDateTime = d.LowPart; ft.dwHighDateTime = (DWORD)d.HighPart;
            g_tp_fired = 0;
            SetThreadpoolTimer(t, &ft, 0, 0);
            Sleep(300);
            CHECK(g_tp_fired == 1 && !ste(t, NULL, 0, 0), L"SetThreadpoolTimerEx: a timer that already fired was not cancelled (FALSE)");
            WaitForThreadpoolTimerCallbacks(t, TRUE);
            CloseThreadpoolTimer(t);
        }
    }

    /* SetThreadpoolWaitEx: a thread that has not ended can be proved cancelled */
    {
        BOOL (WINAPI *swe)(PTP_WAIT, HANDLE, PFILETIME, PVOID) =
            (BOOL (WINAPI *)(PTP_WAIT, HANDLE, PFILETIME, PVOID))any(L"kernel32.dll", "SetThreadpoolWaitEx");
        PTP_WAIT w = CreateThreadpoolWait(tp_wait_cb, NULL, NULL);
        HANDLE stop = CreateEventW(NULL, TRUE, FALSE, NULL), th = CreateThread(NULL, 0, wait_on, stop, 0, NULL);
        CHECK(swe && w && th, L"SetThreadpoolWaitEx is found");
        if (swe && w && th) {
            SetThreadpoolWait(w, th, NULL);
            CHECK(swe(w, NULL, NULL, NULL), L"SetThreadpoolWaitEx: stopping a wait for a running thread cancels it (TRUE)");
            g_tp_fired = 0;
            SetThreadpoolWait(w, th, NULL);
            SetEvent(stop);
            WaitForSingleObject(th, 5000);
            Sleep(300);
            CHECK(g_tp_fired == 1 && !swe(w, NULL, NULL, NULL), L"SetThreadpoolWaitEx: a wait that already ended was not cancelled (FALSE)");
            WaitForThreadpoolWaitCallbacks(w, TRUE);
            /* the program closes the ended thread's handle, and the same number
             * then names a new thread that is still running: the old wait
             * still ended (Windows gives a freed number out again first) */
            {
                HANDLE stop2 = CreateEventW(NULL, TRUE, FALSE, NULL), t2 = CreateThread(NULL, 0, wait_on, stop2, 0, NULL), t3;
                g_tp_fired = 0;
                SetThreadpoolWait(w, t2, NULL);
                SetEvent(stop2);
                WaitForSingleObject(t2, 5000);
                Sleep(300);
                CloseHandle(t2);
                ResetEvent(stop2);
                t3 = CreateThread(NULL, 0, wait_on, stop2, 0, NULL);
                if (t3 == t2)
                    CHECK(g_tp_fired == 1 && !swe(w, NULL, NULL, NULL),
                          L"SetThreadpoolWaitEx: a handle number given to another thread meanwhile is not taken for the old wait (FALSE)");
                else
                    con_print(L"  (skipped: the new thread got another handle number)\r\n");
                SetEvent(stop2);
                if (t3) { WaitForSingleObject(t3, 5000); CloseHandle(t3); }
                CloseHandle(stop2);
            }
            WaitForThreadpoolWaitCallbacks(w, TRUE);
            CloseThreadpoolWait(w);
        }
        if (th) CloseHandle(th);
        CloseHandle(stop);
    }

    /* CONTEXT helpers (Windows 7 SP1; VistaExt's on Vista) */
    if ((f = any(L"kernel32.dll", "InitializeContext"))) {
        BOOL (WINAPI *ic)(PVOID, DWORD, PCONTEXT *, PDWORD) = (BOOL (WINAPI *)(PVOID, DWORD, PCONTEXT *, PDWORD))f;
        BOOL (WINAPI *cc)(PCONTEXT, DWORD, PCONTEXT) = (BOOL (WINAPI *)(PCONTEXT, DWORD, PCONTEXT))any(L"kernel32.dll", "CopyContext");
        PVOID (WINAPI *lx)(PCONTEXT, DWORD, PDWORD) = (PVOID (WINAPI *)(PCONTEXT, DWORD, PDWORD))any(L"kernel32.dll", "LocateXStateFeature");
        BOOL (WINAPI *ic2)(PVOID, DWORD, PCONTEXT *, PDWORD, ULONG64) =
            (BOOL (WINAPI *)(PVOID, DWORD, PCONTEXT *, PDWORD, ULONG64))any(L"kernel32.dll", "InitializeContext2");
        static BYTE b1[sizeof(CONTEXT) + 64], b2[sizeof(CONTEXT) + 64];
        DWORD len = 0, l2;
        PCONTEXT c1 = NULL, c2 = NULL;
        CHECK(!ic(NULL, CONTEXT_FULL, NULL, &len) && GetLastError() == ERROR_INSUFFICIENT_BUFFER && len >= sizeof(CONTEXT),
              L"InitializeContext: the size it needs");
        l2 = sizeof(b1);
        CHECK(ic(b1, CONTEXT_FULL, &c1, &l2) && c1 && !((ULONG_PTR)c1 & (sizeof(void *) == 8 ? 15 : 3)) && c1->ContextFlags == CONTEXT_FULL,
              L"InitializeContext: an aligned CONTEXT in the buffer");
        l2 = sizeof(b2);
        if (c1 && ic(b2, CONTEXT_INTEGER, &c2, &l2) && cc) {
            c1->ContextFlags = CONTEXT_FULL;
            GetThreadContext(GetCurrentThread(), c1);
            {
                BOOL r = cc(c2, CONTEXT_FULL, c1);
                DWORD e = GetLastError();
                /* Windows 7's own accepts it (and copies what both hold): so must VistaExt's */
                con_print(L"  info  CopyContext with more flags than the destination has: %d, error %u\r\n", r, e);
                CHECK(r, L"CopyContext: more flags than the destination has are accepted, as Windows 7 does");
            }
            CHECK(cc(c2, CONTEXT_INTEGER, c1) &&
#ifdef _WIN64
                  c2->Rbx == c1->Rbx && c2->R12 == c1->R12,
#else
                  c2->Ebx == c1->Ebx && c2->Esi == c1->Esi,
#endif
                  L"CopyContext: the integer registers are copied");
        }
        if (lx && c1) CHECK(!lx(c1, 2, NULL), L"LocateXStateFeature: none without CONTEXT_XSTATE");
        if (impl(L"kernelvx.dll", "InitializeContext")) {
            len = sizeof(b1);
            CHECK(!ic(b1, CONTEXT_ALL | 0x40 /* CONTEXT_XSTATE */, &c1, &len) && GetLastError() == ERROR_NOT_SUPPORTED,
                  L"InitializeContext: no extended state on Vista (ERROR_NOT_SUPPORTED)");
        }
        if (ic2) {
            len = 0;
            CHECK(!ic2(NULL, CONTEXT_FULL, NULL, &len, 0) && GetLastError() == ERROR_INSUFFICIENT_BUFFER && len >= sizeof(CONTEXT),
                  L"InitializeContext2: the size it needs");
        }
    }

    /* Windows 7 moved OpenProcessToken into kernel32: found there on Vista too */
    CHECK(any(L"kernel32.dll", "OpenProcessToken") != NULL, L"OpenProcessToken is found through kernel32");
    {   /* questions of Windows 10 2004 about the processor (paint.net's setup: "SSE4.2 support is required") */
        BOOL (WINAPI *has)(DWORD) = (BOOL (WINAPI *)(DWORD))any(L"kernel32.dll", "IsProcessorFeaturePresent");
        DWORD r[4], x[2] = { 0, 0 };
        BOOL avx;
        __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(1), "c"(0));
        if (r[2] >> 27 & 1) __asm__ volatile(".byte 0x0f, 0x01, 0xd0" : "=a"(x[0]), "=d"(x[1]) : "c"(0));
        avx = (r[2] >> 28 & 1) && (x[0] & 6) == 6;
        CHECK(has && !has(36) == !(r[2] >> 9 & 1), L"IsProcessorFeaturePresent: SSSE3 as the processor says");
        CHECK(has && !has(37) == !(r[2] >> 19 & 1), L"IsProcessorFeaturePresent: SSE4.1 as the processor says");
        CHECK(has && !has(38) == !(r[2] >> 20 & 1), L"IsProcessorFeaturePresent: SSE4.2 as the processor says");
        CHECK(has && !has(39) == !avx, L"IsProcessorFeaturePresent: AVX only where Windows saves its registers");
        CHECK(has && (avx || !has(40)) && (avx || !has(41)), L"IsProcessorFeaturePresent: no AVX2 and AVX-512 without AVX");
        CHECK(has && has(10) && !has(5) && !has(30) && !has(1000), L"IsProcessorFeaturePresent: the others as before");
    }
    if ((f = impl(L"uservx.dll", "GetPointerPenInfoHistory"))) {
        UINT32 n = 0;
        CHECK(!((BOOL (WINAPI *)(UINT32, UINT32 *, PVOID))f)(1, &n, NULL) && GetLastError() == ERROR_INVALID_PARAMETER,
              L"GetPointerPenInfoHistory: no such pointer here");
    }
    {
        HMODULE fb = LoadLibraryW(L"api-ms-win-core-fibers-l1-1-2.dll");
        if (!fb && on_wine()) con_print(L"  info  (no VistaExt API-set files under Wine)\r\n");
        else CHECK(fb && GetProcAddress(fb, "FlsGetValue2"), L"api-ms-win-core-fibers-l1-1-2 has FlsGetValue2");
    }

    /* dcomp.dll on Vista and 7: a device of version 1 (what it draws: tests/dcomp);
     * newer ones are refused the way Chromium can take (E_ACCESSDENIED) */
    if ((f = impl(L"dcomp.dll", "DCompositionCreateDevice"))) {
        static const GUID dev = { 0xc37ea93a, 0xe7aa, 0x450d, { 0xb1, 0x6f, 0x97, 0x46, 0xcb, 0x04, 0x07, 0xf3 } };
        static const GUID desk = { 0x5f4633fe, 0x1e08, 0x4cb8, { 0x8c, 0x75, 0xce, 0x24, 0x33, 0x3f, 0x56, 0x02 } };
        HRESULT (WINAPI *mk)(void *, REFIID, void **) = (HRESULT (WINAPI *)(void *, REFIID, void **))f;
        IUnknown *o = NULL;
        CHECK(SUCCEEDED(mk(NULL, &dev, (void **)&o)) && o && !o->lpVtbl->Release(o), L"dcomp.dll: IDCompositionDevice, and it is freed");
        o = (IUnknown *)&o;
        CHECK(mk(NULL, &desk, (void **)&o) == E_NOINTERFACE && !o, L"dcomp.dll: DCompositionCreateDevice has no other interface");
        mk = (HRESULT (WINAPI *)(void *, REFIID, void **))impl(L"dcomp.dll", "DCompositionCreateDevice3");
        o = (IUnknown *)&o;
        CHECK(mk && mk(NULL, &desk, (void **)&o) == E_ACCESSDENIED && !o, L"dcomp.dll: IDCompositionDesktopDevice is denied");
    }

    /* d3d12.dll: no Direct3D 12 here, said cleanly; Windows' export numbers */
    if ((f = impl(L"d3d12.dll", "D3D12CreateDevice"))) {
        HMODULE d = GetModuleHandleW(L"d3d12.dll");
        void *dev = (void *)1;
        static const GUID iid_dev = { 0x189819f1, 0x1db6, 0x4b57, { 0xbe, 0x54, 0x18, 0x21, 0x33, 0x9b, 0x85, 0xf7 } };
        HRESULT hr = ((HRESULT (WINAPI *)(IUnknown *, int, REFIID, void **))f)(NULL, 0xb000, &iid_dev, &dev);
        CHECK(hr == (HRESULT)0x887A0004 && !dev, L"D3D12CreateDevice: DXGI_ERROR_UNSUPPORTED, no device");
        CHECK(GetProcAddress(d, MAKEINTRESOURCEA(101)) == f && GetProcAddress(d, MAKEINTRESOURCEA(102)) == GetProcAddress(d, "D3D12GetDebugInterface"),
              L"d3d12.dll: #101 is D3D12CreateDevice, #102 D3D12GetDebugInterface");
    }

    /* CreateDXGIFactory2 = CreateDXGIFactory1 with flags 0 or DEBUG */
    {
        HRESULT (WINAPI *f2)(UINT, REFIID, void **) = (HRESULT (WINAPI *)(UINT, REFIID, void **))any(L"dxgi.dll", "CreateDXGIFactory2");
        HRESULT (WINAPI *f1)(REFIID, void **) = (HRESULT (WINAPI *)(REFIID, void **))any(L"dxgi.dll", "CreateDXGIFactory1");
        static const GUID iid_f1 = { 0x770aae78, 0xf26f, 0x4dba, { 0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87 } };
        CHECK(f2 != NULL, L"CreateDXGIFactory2 is found through dxgi");
        if (f2) {
            IUnknown *a = NULL, *b = NULL;
            HRESULT h1 = f1 ? f1(&iid_f1, (void **)&a) : E_NOTIMPL, h2 = f2(0, &iid_f1, (void **)&b);
            con_print(L"  info  CreateDXGIFactory1 0x%08x, CreateDXGIFactory2 0x%08x\r\n", (UINT)h1, (UINT)h2);
            CHECK(h1 == h2 && (FAILED(h2) || b), L"CreateDXGIFactory2(0) answers as CreateDXGIFactory1");
            if (a) a->lpVtbl->Release(a);
            if (b) b->lpVtbl->Release(b);
            /* VistaExt's own answer: where it uses its own code (VX_NO_NATIVE=1);
             * otherwise it hands the call to Windows' own where there is one */
            if ((f = impl(L"dxvx.dll", "CreateDXGIFactory2")) && GetEnvironmentVariableW(L"VX_NO_NATIVE", NULL, 0)) {
                b = NULL;
                CHECK(((HRESULT (WINAPI *)(UINT, REFIID, void **))f)(2, &iid_f1, (void **)&b) == (HRESULT)0x887A0001 && !b,
                      L"CreateDXGIFactory2: an unknown flag is DXGI_ERROR_INVALID_CALL");
            }
        }
    }

    test_program_imports();
    test_newer_apis();

    /* DnsQueryEx: the local machine's own name, synchronously and with a callback */
    {
        typedef struct { ULONG v; PCWSTR name; WORD type; ULONG64 opts; PVOID servers; ULONG iface; PVOID cb; PVOID ctx; } req_t;
        DWORD (WINAPI *dqe)(req_t *, dns_res_t *, PVOID) = (DWORD (WINAPI *)(req_t *, dns_res_t *, PVOID))any(L"dnsapi.dll", "DnsQueryEx");
        void (WINAPI *rlf)(PVOID, int) = (void (WINAPI *)(PVOID, int))any(L"dnsapi.dll", "DnsRecordListFree");
        CHECK(dqe != NULL, L"DnsQueryEx is found through dnsapi");
        if (dqe && rlf) {
            req_t q;
            dns_res_t r;
            static BYTE cancel[32];
            DWORD st;
            static WCHAR me[256];
            DWORD mn = 256;
            vx_memset(&q, 0, sizeof(q)); vx_memset(&r, 0, sizeof(r));
            /* this PC by name (Windows 8's own refuses a NULL name, which Microsoft documents as "this PC") */
            GetComputerNameExW(ComputerNameDnsHostname, me, &mn);
            q.v = 1; q.name = me; q.type = 1 /* A */; r.v = 1;
            st = dqe(&q, &r, NULL);
            con_print(L"  info  DnsQueryEx (this PC, A): %u\r\n", st);
            if (st && on_wine()) con_print(L"  info  (Wine's DNS answers differently)\r\n");
            else CHECK(st == 0 && r.status == 0 && r.recs, L"DnsQueryEx: the local machine's address, synchronously");
            if (r.recs) rlf(r.recs, 1);
            vx_memset(&r, 0, sizeof(r)); r.v = 1;
            q.cb = (PVOID)dns_cb;
            g_dns_ev = CreateEventW(NULL, TRUE, FALSE, NULL);
            st = dqe(&q, &r, cancel);
            if (st == 9506 /* DNS_REQUEST_PENDING */) WaitForSingleObject(g_dns_ev, 20000);
            if (!(st == 9506 || st == 0) && on_wine()) con_print(L"  info  (Wine's DNS answers differently: %u)\r\n", st);
            else CHECK((st == 9506 && g_dns_done && r.status == 0 && r.recs) || (st == 0 && r.recs),
                       L"DnsQueryEx: the same with a completion callback");
            if (r.recs) rlf(r.recs, 1);
            CloseHandle(g_dns_ev);
            q.v = 7; r.v = 1;
            CHECK(dqe(&q, &r, NULL) == ERROR_INVALID_PARAMETER, L"DnsQueryEx: a wrong version is ERROR_INVALID_PARAMETER");
        }
    }

    /* the WinHTTP proxy resolver: ERROR_IO_PENDING, then one of its two callbacks */
    {
        typedef HINTERNET_ (WINAPI *open_fn)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
        typedef PVOID (WINAPI *ssc_fn)(HINTERNET_, PVOID, DWORD, DWORD_PTR);
        typedef DWORD (WINAPI *cpr_fn)(HINTERNET_, HINTERNET_ *);
        typedef DWORD (WINAPI *gpe_fn)(HINTERNET_, PCWSTR, PVOID, DWORD_PTR);
        typedef DWORD (WINAPI *gpr_fn)(HINTERNET_, PVOID);
        typedef void (WINAPI *fpr_fn)(PVOID);
        typedef BOOL (WINAPI *close_fn)(HINTERNET_);
        open_fn wopen = (open_fn)any(L"winhttp.dll", "WinHttpOpen");
        ssc_fn ssc = (ssc_fn)any(L"winhttp.dll", "WinHttpSetStatusCallback");
        cpr_fn cpr = (cpr_fn)any(L"winhttp.dll", "WinHttpCreateProxyResolver");
        gpe_fn gpe = (gpe_fn)any(L"winhttp.dll", "WinHttpGetProxyForUrlEx");
        gpr_fn gpr = (gpr_fn)any(L"winhttp.dll", "WinHttpGetProxyResult");
        fpr_fn fpr = (fpr_fn)any(L"winhttp.dll", "WinHttpFreeProxyResult");
        close_fn wclose = (close_fn)any(L"winhttp.dll", "WinHttpCloseHandle");
        CHECK(cpr && gpe && gpr && fpr, L"the WinHTTP proxy resolver is found through winhttp");
        if (wopen && ssc && cpr && gpe && gpr && fpr && wclose) {
            HINTERNET_ s = wopen(L"vxtest", 1 /* NO_PROXY */, NULL, NULL, 0x10000000 /* WINHTTP_FLAG_ASYNC */), res = NULL;
            struct { DWORD flags, autodetect; PCWSTR pac; PVOID r1; DWORD r2; BOOL logon; } opt = { 1 /* AUTO_DETECT */, 3 /* DHCP|DNS */, NULL, NULL, 0, TRUE };
            DWORD e;
            g_wh_ev = CreateEventW(NULL, TRUE, FALSE, NULL);
            ssc(s, (PVOID)wh_cb, 0x01000000 | 0x00200000 /* GETPROXYFORURL_COMPLETE | REQUEST_ERROR */, 0);
            CHECK(s && cpr(s, &res) == 0 && res, L"WinHttpCreateProxyResolver");
            e = res ? gpe(res, L"http://www.example.com/", &opt, 7) : 0;
            CHECK(e == ERROR_IO_PENDING, L"WinHttpGetProxyForUrlEx: ERROR_IO_PENDING");
            if (e == ERROR_IO_PENDING) {
                WaitForSingleObject(g_wh_ev, 60000);
                con_print(L"  info  proxy resolver callback 0x%08x, error %u\r\n", g_wh_status, g_wh_error);
                CHECK(g_wh_status == 0x01000000 || g_wh_status == 0x00200000, L"... and its callback comes (complete or error)");
                if (g_wh_status == 0x01000000) {
                    struct { DWORD n; PVOID e; } pr = { 0, NULL };
                    CHECK(gpr(res, &pr) == 0 && pr.n >= 1, L"WinHttpGetProxyResult");
                    fpr(&pr);
                }
            }
            if (res) wclose(res);
            if (s) wclose(s);
            CloseHandle(g_wh_ev);
        }
        if ((f = impl(L"winhtvx.dll", "WinHttpWebSocketCompleteUpgrade")))
            CHECK(!((HINTERNET_ (WINAPI *)(HINTERNET_, DWORD_PTR))f)(NULL, 0) && GetLastError() == ERROR_INVALID_HANDLE,
                  L"WinHttpWebSocketCompleteUpgrade: no request, no WebSocket");
    }

    /* AppContainers: none before Windows 8 */
    if ((f = impl(L"uenvvx.dll", "DeriveAppContainerSidFromAppContainerName"))) {
        PSID sid = (PSID)1;
        HRESULT hr = ((HRESULT (WINAPI *)(PCWSTR, PSID *))f)(L"vxtest", &sid);
        CHECK(hr == HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED) && !sid, L"DeriveAppContainerSidFromAppContainerName: no AppContainers here");
    }

    /* ... and its session with the automatic proxy (Windows 8.1) */
    if ((f = impl(L"winhtvx.dll", "WinHttpOpen"))) {
        HMODULE wh = LoadLibraryW(L"winhttp.dll");
        BOOL (WINAPI *cl)(void *) = (BOOL (WINAPI *)(void *))GetProcAddress(wh, "WinHttpCloseHandle");
        DWORD n;
        void *h = ((void *(WINAPI *)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD))f)(L"vxtest", 4, NULL, NULL, 0x10000000);
        CHECK(h != NULL, L"WinHttpOpen: the automatic proxy");
        {   /* an asynchronous session stays one: what became of a request to a closed port comes by callback */
            typedef void *HINTERNET;
            HINTERNET (WINAPI *wh_open)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD) = (void *)f;
            HINTERNET (WINAPI *wh_conn)(HINTERNET, LPCWSTR, WORD, DWORD) = (void *)any(L"winhttp.dll", "WinHttpConnect");
            HINTERNET (WINAPI *wh_req)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR *, DWORD) = (void *)any(L"winhttp.dll", "WinHttpOpenRequest");
            BOOL (WINAPI *wh_send)(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR) = (void *)any(L"winhttp.dll", "WinHttpSendRequest");
            BOOL (WINAPI *wh_close)(HINTERNET) = (void *)any(L"winhttp.dll", "WinHttpCloseHandle");
            HINTERNET s = wh_open(L"vxtest", 4, NULL, NULL, 0x10000000), c = s ? wh_conn(s, L"127.0.0.1", 9, 0) : NULL;
            HINTERNET r = c ? wh_req(c, L"GET", L"/", NULL, NULL, NULL, 0) : NULL;
            void *(WINAPI *wh_cb)(HINTERNET, void *, DWORD, DWORD_PTR) = (void *)any(L"winhttp.dll", "WinHttpSetStatusCallback");
            g_http_done = CreateEventW(NULL, TRUE, FALSE, NULL);
            if (r) wh_cb(r, (void *)http_status, 0x00200000 | 0x00400000, 0);        /* REQUEST_ERROR, SENDREQUEST_COMPLETE */
            if (r) wh_send(r, NULL, 0, NULL, 0, 0, 0);
            CHECK(r && WaitForSingleObject(g_http_done, 30000) == WAIT_OBJECT_0,
                  L"WinHttpOpen: a session asked for as asynchronous calls back (Google's updater waits for it)");
            if (r) wh_cb(r, NULL, 0xFFFFFFFF, 0);
            if (r) wh_close(r);
            if (c) wh_close(c);
            if (s) wh_close(s);
        }
        if (h && cl) CHECK(cl(h), L"... and the session can be closed");
        SetLastError(0);
        h = ((void *(WINAPI *)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD))f)(L"vxtest", 77, NULL, NULL, 0);
        n = GetLastError();
        if (!on_wine()) CHECK(!h && n == ERROR_INVALID_PARAMETER, L"... an unknown type is refused");      /* (Wine takes any) */
    }
    /* Google's updater: COM told not to handle exceptions (Vista refuses that) */
    if ((f = impl(L"olevx.dll", "CoCreateInstance"))) {
        static const GUID cls = { 0x34B, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } }, itf = { 0x15B, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
        typedef struct { void *qi, *add; ULONG (WINAPI *rel)(void *); HRESULT (WINAPI *set)(void *, int, ULONG_PTR), (WINAPI *query)(void *, int, ULONG_PTR *); } gvt;
        HRESULT ci = CoInitializeEx(NULL, COINIT_MULTITHREADED), hr;
        void *o = NULL;
        ULONG_PTR v = 99;
        hr = ((HRESULT (WINAPI *)(REFCLSID, IUnknown *, DWORD, REFIID, void **))f)(&cls, NULL, CLSCTX_INPROC_SERVER, &itf, &o);
        CHECK(hr == S_OK && o, L"CoCreateInstance: COM's global options");
        if (hr == S_OK && o) {
            CHECK((*(gvt **)o)->set(o, 1, 1) == S_OK, L"IGlobalOptions::Set(COMGLB_EXCEPTION_HANDLING)");
            if (!on_wine()) {                                       /* (Wine's accepts everything and keeps nothing) */
                CHECK((*(gvt **)o)->query(o, 1, &v) == S_OK && v == 1, L"... and Query gives it back");
                CHECK(FAILED((*(gvt **)o)->set(o, 77, 1)), L"... an unknown property is refused");
            }
            (*(gvt **)o)->rel(o);
        }
        if (SUCCEEDED(ci)) CoUninitialize();
    }
    /* Chrome's setup: key attestation (Windows 10), the TPM's version (8) */
    /* (Wine's own is a stub that ends the program: there only VistaExt's code) */
    if ((!on_wine() || GetEnvironmentVariableW(L"VX_NO_NATIVE", NULL, 0)) && (f = impl(L"ncryvx.dll", "NCryptCreateClaim"))) {
        DWORD need = 1;
        LONG st = ((LONG (WINAPI *)(ULONG_PTR, ULONG_PTR, DWORD, PVOID, PBYTE, DWORD, DWORD *, DWORD))f)(0, 0, 0, NULL, NULL, 0, &need, 0);
        CHECK(st < 0, L"NCryptCreateClaim without a key fails");
    }
    if ((f = impl(L"tbx.dll", "Tbsi_GetDeviceInfo"))) {
        UINT32 info[4] = { 9, 9, 9, 9 }, r = ((UINT32 (WINAPI *)(UINT32, PVOID))f)(sizeof(info), info);
        CHECK(r ? (r & 0xFFFF0000u) == 0x80280000u && info[0] == 9 : info[0] == 1 && info[1] == 1,
              L"Tbsi_GetDeviceInfo: TPM 1.2, or Windows' reason why there is none");
        CHECK(((UINT32 (WINAPI *)(UINT32, PVOID))f)(4, info) == 0x80284002u, L"Tbsi_GetDeviceInfo: too little room is TBS_E_BAD_PARAMETER");
    }

    /* Chromium's delay-loaded Windows 8 and 10 functions (netvx, uiavx, powrvx) */
    if ((f = impl(L"netvx.dll", "NetGetAadJoinInformation"))) {
        PVOID info = (PVOID)1;
        CHECK(((HRESULT (WINAPI *)(LPCWSTR, PVOID *))f)(NULL, &info) == S_OK && !info,
              L"NetGetAadJoinInformation: not joined (S_OK, no information)");
        CHECK(impl(L"netvx.dll", "NetFreeAadJoinInformation") != NULL && any(L"netvx.dll", "NetApiBufferFree") != NULL,
              L"netvx: NetFreeAadJoinInformation, and netapi32's own functions forwarded");
    }
    if ((f = impl(L"uiavx.dll", "UiaDisconnectProvider"))) {
        CHECK(((HRESULT (WINAPI *)(IUnknown *))f)(NULL) == E_INVALIDARG && impl(L"uiavx.dll", "UiaDisconnectAllProviders") &&
              ((HRESULT (WINAPI *)(void))impl(L"uiavx.dll", "UiaDisconnectAllProviders"))() == S_OK &&
              any(L"uiavx.dll", "UiaReturnRawElementProvider") != NULL,
              L"uiavx: UiaDisconnectProvider / UiaDisconnectAllProviders, the rest forwarded");
    }
    /* Qt 6: qwindows.dll's UI Automation notification, Qt6Core's ICU converters */
    if ((f = impl(L"uiavx.dll", "UiaRaiseNotificationEvent"))) {
        HRESULT (WINAPI *note)(PVOID, int, int, WCHAR *, WCHAR *) = (void *)f;
        CHECK(note(&f, 0, 0, NULL, NULL) == S_OK && note(NULL, 0, 0, NULL, NULL) == E_INVALIDARG,
              L"UiaRaiseNotificationEvent: succeeds (no announcement), not without a provider");
    } else CHECK(FALSE, L"uiavx has UiaRaiseNotificationEvent");
    if ((f = impl(L"icuvx.dll", "ucnv_open"))) {
        void *(__cdecl *open)(const char *, int *) = (void *)f;
        INT32 (__cdecl *count)(void) = (void *)impl(L"icuvx.dll", "ucnv_countAvailable");
        const char *(__cdecl *stdname)(const char *, const char *, int *) = (void *)impl(L"icuvx.dll", "ucnv_getStandardName");
        int err = 0, err2 = 0;
        CHECK(open("Shift_JIS", &err) == NULL && err == 4 /* U_FILE_ACCESS_ERROR */ && count && count() == 0 &&
              stdname && stdname("Shift_JIS", "MIME", &err2) == NULL && err2 == 0,
              L"icuuc: no converters (Qt keeps to its own encodings)");
        CHECK(impl(L"icuvx.dll", "UCNV_TO_U_CALLBACK_SUBSTITUTE") && impl(L"icuvx.dll", "ucnv_cbFromUWriteUChars") &&
              impl(L"icuvx.dll", "ucnv_toUnicode"), L"icuuc: all 20 functions Qt 6 imports (spot check)");
    } else CHECK(FALSE, L"icuvx.dll (icuuc) has ucnv_open");
    if ((f = impl(L"powrvx.dll", "PowerRegisterSuspendResumeNotification"))) {
        struct { PVOID cb, ctx; } sub = { (PVOID)power_cb, NULL };
        PVOID h = NULL;
        FARPROC un = impl(L"powrvx.dll", "PowerUnregisterSuspendResumeNotification");
        DWORD r = ((DWORD (WINAPI *)(DWORD, HANDLE, PVOID *))f)(2 /* DEVICE_NOTIFY_CALLBACK */, &sub, &h);
        CHECK(r == 0 && h && un && ((DWORD (WINAPI *)(PVOID))un)(h) == 0,
              L"PowerRegisterSuspendResumeNotification / Unregister (callback form)");
        CHECK(((DWORD (WINAPI *)(DWORD, HANDLE, PVOID *))f)(0, &sub, &h) == ERROR_INVALID_PARAMETER,
              L"PowerRegisterSuspendResumeNotification: only the callback form");
    }

    /* Windows 10's API-set query (Windows App SDK, Epic's D3D12Core.dll), 8.1's
     * ntdll form, and feature staging (CoreMessagingXP.dll): VistaExt's own
     * versions (Wine has its own of the first two, which a lookup finds) */
    {
        BOOL (WINAPI *isset)(PCSTR) = (void *)impl(L"kernelvx.dll", "IsApiSetImplemented");
        LONG (NTAPI *presence)(const UNICODE_STRING *, BOOLEAN *) = (void *)impl(L"ntvx.dll", "ApiSetQueryApiSetPresence");
        CHECK(any(L"api-ms-win-core-apiquery-l2-1-0.dll", "IsApiSetImplemented") != NULL, L"api-ms-win-core-apiquery-l2-1-0 has IsApiSetImplemented");
        CHECK(any(L"ntdll.dll", "ApiSetQueryApiSetPresence") != NULL, L"ApiSetQueryApiSetPresence is found through ntdll");
        CHECK(isset != NULL, L"kernelvx has IsApiSetImplemented");
        if (isset) {
            CHECK(isset("api-ms-win-core-synch-l1-2-0") && isset("ext-ms-win-core-synch-l1-2-0") && isset("API-MS-WIN-CORE-SYNCH-L1-2-0.dll"),
                  L"IsApiSetImplemented: a set that is here (the prefix, case and .dll do not count)");
            CHECK(isset("api-ms-win-core-synch"), L"IsApiSetImplemented: a set's alias (no version)");
            CHECK(!isset("api-ms-win-vx-no-such-set-l1-1-0") && !isset("api-ms-win-core-synch~Default") && !isset("api-ms-win-core-syn") && !isset(NULL) &&
                  !isset("api-ms-win-core-kernel32") && !isset("api-ms-win-core") && !isset("api-ms-win-eventing"),
                  L"IsApiSetImplemented: no such set, a named group, part of a name (also before \"-legacy-l1\"), nothing");
        }
        if (presence) {
            UNICODE_STRING s;
            BOOLEAN here = FALSE, gone = TRUE;
            WCHAR a[] = L"api-ms-win-core-synch-l1-2-0", b[] = L"api-ms-win-vx-no-such-set-l1-1-0";
            s.Buffer = a; s.Length = s.MaximumLength = sizeof(a) - sizeof(WCHAR);
            CHECK(presence(&s, &here) == 0 && here, L"ApiSetQueryApiSetPresence: a set that is here");
            s.Buffer = b; s.Length = s.MaximumLength = sizeof(b) - sizeof(WCHAR);
            CHECK(presence(&s, &gone) == 0 && !gone, L"ApiSetQueryApiSetPresence: no such set");
        }
        if ((f = impl(L"kernelvx.dll", "GetFeatureVariant"))) {
            UINT32 payload = 7;
            BOOL note = TRUE;
            int (WINAPI *state)(UINT32, int) = (void *)impl(L"kernelvx.dll", "GetFeatureEnabledState");
            CHECK(((UINT32 (WINAPI *)(UINT32, int, UINT32 *, BOOL *))f)(12345, 0, &payload, &note) == 0 && !payload && !note &&
                  state && state(12345, 0) == 0, L"feature staging: every feature in its default state, no variant");
        } else CHECK(FALSE, L"kernelvx has GetFeatureVariant");
    }

    /* the API set Edge imports RoFailFastWithErrorContext through */
    CHECK(any(L"api-ms-win-core-winrt-error-l1-1-0.dll", "RoFailFastWithErrorContext") != NULL,
          L"api-ms-win-core-winrt-error-l1-1-0 has RoFailFastWithErrorContext");
}

int wmain(int argc, WCHAR **argv)
{
    FILETIME ft;
    SRWLOCK l = SRWLOCK_INIT;
    LONG zero = 0;
    DWORD len = 0, t0;
    ULONG_PTR lo, hi;
    UINT32 plen = 0;
    OSVERSIONINFOW vi;
    HANDLE th[3];
    int i;
    FARPROC p;

    /* /wait:<seconds>: only stay running (a program in use, for the
     * uninstall and switch-off tests); it still needs VistaExt to start */
    if (argc > 1 && !vx_wcsnicmp(argv[1], L"/wait:", 6)) {
        DWORD secs = 0;
        for (i = 6; argv[1][i] >= '0' && argv[1][i] <= '9'; i++) secs = secs * 10 + (argv[1][i] - '0');
        GetSystemTimePreciseAsFileTime(&ft);
        Sleep(secs * 1000);
        return 0;
    }
    con_print(L"VistaExt self-test (%s)\r\n", sizeof(void *) == 8 ? L"64-bit" : L"32-bit");

    GetSystemTimePreciseAsFileTime(&ft);
    CHECK(ft.dwHighDateTime > 0x01D00000, L"GetSystemTimePreciseAsFileTime");

    {   /* shared memory protected by an empty DACL (what Chromium does): a
         * read-only handle must not be duplicable as writable */
        ACL acl;
        SECURITY_DESCRIPTOR sd;
        SECURITY_ATTRIBUTES sa = { sizeof(sa), &sd, FALSE };
        HANDLE sec, ro = NULL, rw = NULL;
        InitializeAcl(&acl, sizeof(acl), ACL_REVISION);
        InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
        SetSecurityDescriptorDacl(&sd, TRUE, &acl, FALSE);
        sec = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, 65536, NULL);
        CHECK(sec != NULL, L"CreateFileMappingW (unnamed, empty DACL)");
        if (sec) {
            DuplicateHandle(GetCurrentProcess(), sec, GetCurrentProcess(), &ro, FILE_MAP_READ, FALSE, 0);
            CHECK(ro && !DuplicateHandle(GetCurrentProcess(), ro, GetCurrentProcess(), &rw, FILE_MAP_WRITE, FALSE, 0),
                  L"read-only shared memory cannot be made writable (Chromium's check)");
            if (rw) CloseHandle(rw);
            if (ro) CloseHandle(ro);
            CloseHandle(sec);
        }
    }

    t0 = GetTickCount();
    CloseHandle(CreateThread(NULL, 0, waker, NULL, 0, NULL));
    while (!g_flag) WaitOnAddress(&g_flag, &zero, sizeof(zero), 5000);
    CHECK(g_flag == 1 && GetTickCount() - t0 < 4000, L"WaitOnAddress / WakeByAddressAll");
    CHECK(!WaitOnAddress(&g_flag, (PVOID)&g_flag, 4, 50) && GetLastError() == ERROR_TIMEOUT, L"WaitOnAddress timeout");
    CHECK(!WaitOnAddress(&g_flag, (PVOID)&g_flag, 4, 0) && GetLastError() == ERROR_TIMEOUT, L"WaitOnAddress with no wait");
    {   /* WakeByAddressSingle wakes one of two sleepers, WakeByAddressAll the rest */
        LONG one = 1;
        HANDLE s1 = CreateThread(NULL, 0, sleeper, NULL, 0, NULL), s2 = CreateThread(NULL, 0, sleeper, NULL, 0, NULL);
        CHECK(WaitOnAddress(&g_flag, &zero, sizeof(zero), 5000), L"WaitOnAddress returns at once when the value differs");
        Sleep(300);
        WakeByAddressSingle((PVOID)&g_two);
        Sleep(300);
        CHECK(g_woke == 1, L"WakeByAddressSingle wakes exactly one waiter");
        WakeByAddressAll((PVOID)&g_two);
        WaitForSingleObject(s1, 4000);
        WaitForSingleObject(s2, 4000);
        CHECK(g_woke == 2, L"WakeByAddressAll wakes the others");
        CloseHandle(s1); CloseHandle(s2);
        (void)one;
    }
    {   /* ntdll's own forms (Claude Code's claude.exe imports them from ntdll):
         * a relative timeout ends with STATUS_TIMEOUT, a changed value returns
         * at once, and a waiter is woken through the other form */
        LONG (NTAPI *rwait)(const volatile void *, PVOID, SIZE_T, const LARGE_INTEGER *) = (void *)any(L"ntdll.dll", "RtlWaitOnAddress");
        void (NTAPI *rwake)(PVOID) = (void *)any(L"ntdll.dll", "RtlWakeAddressAll");
        CHECK(rwait && rwake && any(L"ntdll.dll", "RtlWakeAddressSingle"), L"RtlWaitOnAddress and RtlWakeAddress* are found through ntdll");
        if (rwait && rwake) {
            LARGE_INTEGER rel;
            LONG v = 7, seven = 7, other = 8;
            DWORD t;
            rel.QuadPart = -50 * 10000;                               /* 50 ms */
            t = GetTickCount();
            {
                LONG st = rwait(&v, &seven, 4, &rel);
                t = GetTickCount() - t;
                if (st != 0x102 || t < 30) con_print(L"  info  RtlWaitOnAddress, 50 ms: 0x%08X after %u ms\r\n", st, t);
                CHECK(st == 0x102 && t >= 30, L"RtlWaitOnAddress: STATUS_TIMEOUT after a relative time");
            }
            CHECK(rwait(&v, &other, 4, NULL) == 0, L"RtlWaitOnAddress returns at once when the value differs");
            g_woke = 0;
            {
                HANDLE s = CreateThread(NULL, 0, sleeper, NULL, 0, NULL);
                Sleep(300);
                rwake((PVOID)&g_two);
                CHECK(WaitForSingleObject(s, 4000) == WAIT_OBJECT_0 && g_woke == 1, L"RtlWakeAddressAll wakes a WaitOnAddress waiter");
                CloseHandle(s);
            }
        }
    }
    {   /* precise time: finer than the 15.6 ms tick, never behind itself in
         * one thread by more than a tick, close to the normal clock */
        FILETIME a, b;
        ULONGLONG prev = 0, cur, c, distinct = 0;
        DWORD end = GetTickCount() + 100;
        BOOL close_ok = TRUE, forward = TRUE;
        while (GetTickCount() < end) {
            FILETIME b0;
            ULONGLONG c0;
            GetSystemTimeAsFileTime(&b0);
            GetSystemTimePreciseAsFileTime(&a);
            GetSystemTimeAsFileTime(&b);
            c0 = ((ULONGLONG)b0.dwHighDateTime << 32) | b0.dwLowDateTime;
            cur = ((ULONGLONG)a.dwHighDateTime << 32) | a.dwLowDateTime;
            c = ((ULONGLONG)b.dwHighDateTime << 32) | b.dwLowDateTime;
            /* between two readings of the normal clock, however long this thread was kept waiting
             * in between: not behind the first, at most a tick (15.6 ms) ahead of the second */
            if (cur + 20000 < c0 || cur > c + 160000 + 20000) close_ok = FALSE;
            if (prev && cur + 160000 < prev) forward = FALSE;
            if (cur != prev) distinct++;
            prev = cur;
        }
        CHECK(close_ok, L"GetSystemTimePreciseAsFileTime stays within a tick of the system clock");
        CHECK(forward, L"GetSystemTimePreciseAsFileTime does not go back");
        {   /* finer than the tick where the performance counter is cheap (in
             * a VM it often is not, and the normal clock is used instead) */
            LARGE_INTEGER f, q0, q1;
            int k;
            QueryPerformanceFrequency(&f);
            QueryPerformanceCounter(&q0);
            for (k = 0; k < 16; k++) QueryPerformanceCounter(&q1);
            if ((q1.QuadPart - q0.QuadPart) * 10000000 < f.QuadPart * 24)
                CHECK(distinct > 50, L"GetSystemTimePreciseAsFileTime is finer than the timer tick");
            else
                con_print(L"  info  slow performance counter here: precise time = normal clock\r\n");
        }
    }

    CHECK(GetActiveProcessorCount(0xFFFF) >= 1, L"GetActiveProcessorCount");
    GetLogicalProcessorInformationEx(RelationAll, NULL, &len);
    {
        BYTE *buf = HeapAlloc(GetProcessHeap(), 0, len);
        BOOL ok = buf && GetLogicalProcessorInformationEx(RelationAll, (void *)buf, &len);
        DWORD off = 0, cores = 0;
        while (ok && off < len) {
            SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *e = (void *)(buf + off);
            if (e->Relationship == RelationProcessorCore) cores++;
            off += e->Size;
        }
        CHECK(ok && cores >= 1, L"GetLogicalProcessorInformationEx");
    }

    CHECK(TryAcquireSRWLockExclusive(&l) && !TryAcquireSRWLockExclusive(&l), L"TryAcquireSRWLockExclusive");
    ReleaseSRWLockExclusive(&l);
    CHECK(TryAcquireSRWLockExclusive(&l), L"SRW lock released and usable again");
    ReleaseSRWLockExclusive(&l);

    CHECK(GetCurrentPackageFullName(&plen, NULL) == 15700, L"GetCurrentPackageFullName = no package");
    CHECK(FindStringOrdinal(0x00400000, L"Hello World", -1, L"world", -1, TRUE) == 6, L"FindStringOrdinal");
    GetCurrentThreadStackLimits(&lo, &hi);
    CHECK(lo < (ULONG_PTR)&lo && (ULONG_PTR)&lo < hi, L"GetCurrentThreadStackLimits");

    CHECK(InitializeSynchronizationBarrier(&g_barrier, 4, 0), L"InitializeSynchronizationBarrier");
    for (i = 0; i < 3; i++) th[i] = CreateThread(NULL, 0, barrier_thread, NULL, 0, NULL);
    Sleep(100);
    CHECK(g_through == 0, L"barrier holds threads until all arrive");
    EnterSynchronizationBarrier(&g_barrier, 0);
    WaitForMultipleObjects(3, th, TRUE, 5000);
    CHECK(g_through == 3, L"barrier releases all threads");
    DeleteSynchronizationBarrier(&g_barrier);

    CHECK(GetDpiForSystem() >= 96, L"GetDpiForSystem");
    CHECK(GetSystemMetricsForDpi(SM_CYCAPTION, 192) >= GetSystemMetrics(SM_CYCAPTION), L"GetSystemMetricsForDpi");

    CHECK(LoadLibraryExW(L"version.dll", NULL, 0x800 /* LOAD_LIBRARY_SEARCH_SYSTEM32 */) != NULL,
          L"LoadLibraryEx with LOAD_LIBRARY_SEARCH_SYSTEM32");

    /* GetProcAddress probe for a function the system kernel32 lacks */
    p = GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "AppPolicyGetProcessTerminationMethod");
    CHECK(p != NULL, L"GetProcAddress finds VistaExt additions via kernel32");

    /* msi.dll is imported by number (#88 MsiInstallProductW on every Windows):
     * number and name lead to the same function, VistaExt's */
    {
        HMODULE msi = LoadLibraryW(L"msi.dll"), mvx = LoadLibraryW(L"mvx.dll");
        FARPROC own = mvx ? GetProcAddress(mvx, "MsiInstallProductW") : NULL;
        CHECK(own && GetProcAddress(mvx, (LPCSTR)88) == own, L"mvx: MsiInstallProductW has msi's number 88");
        CHECK(own && msi && GetProcAddress(msi, "MsiInstallProductW") == own && GetProcAddress(msi, (LPCSTR)88) == own,
              L"GetProcAddress(msi.dll): VistaExt's MsiInstallProductW by name and by number");
    }

    /* a companion keeps the export numbers of the DLL it stands in for:
       programs import shell32 by number (Edge: ILFree #155, IsUserAnAdmin
       #680), and the companion must give them the same functions */
    {
        HMODULE sv = LoadLibraryW(L"shellvx.dll"), sh = GetModuleHandleW(L"shell32.dll");
        if (!sh) sh = LoadLibraryW(L"shell32.dll");
        CHECK(sv && sh &&
              GetProcAddress(sv, MAKEINTRESOURCEA(155)) == GetProcAddress(sh, "ILFree") &&
              GetProcAddress(sv, MAKEINTRESOURCEA(680)) == GetProcAddress(sh, "IsUserAnAdmin"),
              L"shellvx keeps shell32's export numbers (#155 ILFree, #680 IsUserAnAdmin)");
    }

    /* Windows 10's device-family query, looked up from ntdll the way
       Chromium-based programs do (Edge stops when it is missing) */
    {
        void (WINAPI *dfi)(ULONGLONG *, DWORD *, DWORD *) = (void (WINAPI *)(ULONGLONG *, DWORD *, DWORD *))
            GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetDeviceFamilyInfoEnum");
        ULONGLONG uap = 0;
        DWORD fam = 0, form = 99;
        if (dfi) dfi(&uap, &fam, &form);
        CHECK(dfi && fam == 3, L"RtlGetDeviceFamilyInfoEnum found via ntdll, reports a desktop");
    }

    /* What the program sees: GetVersionEx (VistaExt answers it for patched
     * programs) and the PEB fields RtlGetVersion reads on real Windows.
     * Wine's own RtlGetVersion ignores the PEB, so it is info only here. */
    {
        OSVERSIONINFOW rv;
        BYTE *peb = *(BYTE **)((BYTE *)NtCurrentTeb() + (sizeof(void *) == 8 ? 0x60 : 0x30));
        DWORD pmaj = *(ULONG *)(peb + (sizeof(void *) == 8 ? 0x118 : 0xA4));
        DWORD pmin = *(ULONG *)(peb + (sizeof(void *) == 8 ? 0x11C : 0xA8));
        DWORD pbld = *(USHORT *)(peb + (sizeof(void *) == 8 ? 0x120 : 0xAC));
        vi.dwOSVersionInfoSize = sizeof(vi);
        GetVersionExW(&vi);
        rv.dwOSVersionInfoSize = sizeof(rv);
        RtlGetVersion((void *)&rv);
        con_print(L"  info  GetVersionEx %u.%u.%u \"%s\" | PEB %u.%u.%u | Wine RtlGetVersion %u.%u.%u\r\n",
                  vi.dwMajorVersion, vi.dwMinorVersion, vi.dwBuildNumber, vi.szCSDVersion,
                  pmaj, pmin, pbld, rv.dwMajorVersion, rv.dwMinorVersion, rv.dwBuildNumber);
        con_print(L"  info  command line: %s\r\n", GetCommandLineW());
        {
            WCHAR wv[MAX_PATH] = L"(not set)";
            GetEnvironmentVariableW(L"WEBVIEW2_BROWSER_EXECUTABLE_FOLDER", wv, MAX_PATH);
            con_print(L"  info  WEBVIEW2_BROWSER_EXECUTABLE_FOLDER=%s\r\n", wv);
            wv[0] = 0;
            GetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS", wv, MAX_PATH);
            con_print(L"  info  WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS=%s\r\n", wv);
        }
        static const char *volatile cef = "libcef.dll";        /* (as a program that loads it later: run_wine.sh) */
        if (!cef) return 9;
        if (argc > 1 && !vx_wcsicmp(argv[1], L"/cmdline")) { con_print(L"%s\r\n", GetCommandLineW()); return 0; }
        if (argc > 1 && (!vx_wcsnicmp(argv[1], L"/expect:", 8) || !vx_wcsnicmp(argv[1], L"/expectall:", 11))) {
            DWORD maj = 0, min = 0, build = 0;
            BOOL all = argv[1][7] != ':';
            WCHAR *q = argv[1] + (all ? 11 : 8);
            OSVERSIONINFOEXW want;
            while (*q >= '0' && *q <= '9') maj = maj * 10 + (*q++ - '0');
            if (*q == '.') q++;
            while (*q >= '0' && *q <= '9') min = min * 10 + (*q++ - '0');
            if (*q == '.') q++;
            while (*q >= '0' && *q <= '9') build = build * 10 + (*q++ - '0');
            {
                /* Windows 8.1 itself answers 6.2.9200 to a program without its
                 * manifest (Microsoft Learn, GetVersionEx: "applications not
                 * manifested for Windows 8.1 ... will return the Windows 8 OS
                 * version value (6.2)"): what a program set to this Windows'
                 * own version sees, as without VistaExt */
                const volatile ULONG *ku = (const volatile ULONG *)(ULONG_PTR)0x7FFE0000;
                BOOL own81 = ku[0x26C / 4] == 6 && ku[0x270 / 4] == 3 && maj == 6 && min == 3 &&
                             vi.dwMajorVersion == 6 && vi.dwMinorVersion == 2 && vi.dwBuildNumber == 9200;
                if (own81) con_print(L"  info  GetVersionEx 6.2.9200: Windows 8.1's own answer to a program without its manifest\r\n");
                else CHECK(vi.dwMajorVersion == maj && vi.dwMinorVersion == min && vi.dwBuildNumber == build,
                           L"GetVersionEx reports the chosen version");
            }
            CHECK(pmaj == maj && pmin == min && pbld == build, L"PEB holds the chosen version (RtlGetVersion on Windows)");
            vx_memset(&want, 0, sizeof(want));
            want.dwOSVersionInfoSize = sizeof(want);
            want.dwMajorVersion = maj; want.dwMinorVersion = min;
            CHECK(VerifyVersionInfoW(&want, VER_MAJORVERSION | VER_MINORVERSION,
                  VerSetConditionMask(VerSetConditionMask(0, VER_MAJORVERSION, VER_GREATER_EQUAL), VER_MINORVERSION, VER_GREATER_EQUAL)),
                  L"VerifyVersionInfo(>= chosen version) is TRUE");
            want.dwMinorVersion = min + 1;
            CHECK(!VerifyVersionInfoW(&want, VER_MAJORVERSION | VER_MINORVERSION,
                  VerSetConditionMask(VerSetConditionMask(0, VER_MAJORVERSION, VER_GREATER_EQUAL), VER_MINORVERSION, VER_GREATER_EQUAL)),
                  L"VerifyVersionInfo(> chosen version) is FALSE");
            /* Windows' own DLLs are told it too: Internet Explorer 11's go new
             * ways with it, also on Windows 7 (vxload.c, hook_qit) */
            if (all) {
                typedef PVOID (WINAPI *open_fn)(LPCSTR, DWORD, LPCSTR, LPCSTR, DWORD);
                HMODULE wi = LoadLibraryW(L"wininet.dll");
                open_fn op = wi ? (open_fn)(void *)GetProcAddress(wi, "InternetOpenA") : NULL;
                DWORD app = 77, got = 0;
                HANDLE tok = NULL;
                PVOID sid = (PVOID)1;
                CHECK(op && op("vxtest", 0 /* as in the Control Panel */, NULL, NULL, 0), L"WinINet's InternetOpen works with it");
                CHECK(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok) &&
                      GetTokenInformation(tok, (TOKEN_INFORMATION_CLASS)29 /* TokenIsAppContainer */, &app, sizeof(app), &got) &&
                      !app && got == sizeof(app), L"the process token says: no app container");
                CHECK(GetTokenInformation(tok, (TOKEN_INFORMATION_CLASS)31 /* TokenAppContainerSid */, &sid, sizeof(sid), &got) && !sid,
                      L"... and has no app container SID");
                /* Windows 8's token pseudo-handles (GetCurrentProcessToken() and
                 * the others are inline: -4, -5, -6), which Edge's updater uses
                 * (os_vista_win7_token.c) */
                {
                    BYTE u1[256], u2[256], u3[256];
                    DWORD n1 = 0, n2 = 0, n3 = 0;
                    BOOL ok1 = tok && GetTokenInformation(tok, TokenUser, u1, sizeof(u1), &n1);
                    BOOL ok2 = GetTokenInformation((HANDLE)(LONG_PTR)-4, TokenUser, u2, sizeof(u2), &n2);
                    BOOL ok3 = GetTokenInformation((HANDLE)(LONG_PTR)-6, TokenUser, u3, sizeof(u3), &n3);
                    CHECK(ok1 && ok2 && EqualSid(((TOKEN_USER *)u1)->User.Sid, ((TOKEN_USER *)u2)->User.Sid),
                          L"GetTokenInformation(GetCurrentProcessToken()): the process's user");
                    CHECK(ok1 && ok3 && EqualSid(((TOKEN_USER *)u1)->User.Sid, ((TOKEN_USER *)u3)->User.Sid),
                          L"GetTokenInformation(GetCurrentThreadEffectiveToken()), not impersonating: the same");
                    CHECK(!GetTokenInformation((HANDLE)(LONG_PTR)-5, TokenUser, u3, sizeof(u3), &n3),
                          L"GetTokenInformation(GetCurrentThreadToken()), not impersonating: fails");
                }
                if (tok) CloseHandle(tok);
            }
            /* the file version of kernel32 (what Chromium checks), answered
               by versvx for programs with a version setting */
            {
                static BYTE fvi[8192];
                VS_FIXEDFILEINFO *f = NULL;
                UINT fl = 0;
                BOOL got = GetFileVersionInfoW(L"kernel32.dll", 0, sizeof(fvi), fvi) &&
                           VerQueryValueW(fvi, L"\\", (void **)&f, &fl) && f && fl >= sizeof(*f);
                if (got)
                    con_print(L"  info  kernel32 file version %u.%u.%u\r\n", HIWORD(f->dwFileVersionMS),
                              LOWORD(f->dwFileVersionMS), HIWORD(f->dwFileVersionLS));
                CHECK(got && HIWORD(f->dwFileVersionMS) == maj && LOWORD(f->dwFileVersionMS) == min &&
                      HIWORD(f->dwFileVersionLS) == build, L"kernel32's file version is the chosen version");
            }
            if (all) check_everywhere(maj, min, build);
        }
    }
    shortcut_check();
    behaviour_checks();
    rebuild_checks();
    con_print(fails ? L"%d test(s) FAILED\r\n" : L"all tests passed\r\n", fails);
    return fails;
}
