/* Small functions of Windows 8 to 11: dbghelp's inline frames, dxgi, tbs. Sections "inline", "few", "com8", "win8", "multi". */
#define COBJMACROS
#include "bp.h"
#include <dbghelp.h>
#include <bcrypt.h>
#include <objbase.h>
#include <sddl.h>
#include <uxtheme.h>
#define dbg L"dbghelp.dll"

static int g_n;
static BOOL CALLBACK sym(PSYMBOL_INFO s, ULONG size, PVOID ctx) { g_n++; return TRUE; }
static BOOL CALLBACK symw(PSYMBOL_INFOW s, ULONG size, PVOID ctx) { g_n++; return TRUE; }

void t_inline(void)
{
    FN(dbg, SymInitialize, BOOL, (HANDLE, PCSTR, BOOL));
    FN(dbg, SymCleanup, BOOL, (HANDLE));
    FN(dbg, SymFromAddr, BOOL, (HANDLE, DWORD64, PDWORD64, PSYMBOL_INFO));
    FN(dbg, SymEnumSymbols, BOOL, (HANDLE, ULONG64, PCSTR, PSYM_ENUMERATESYMBOLS_CALLBACK, PVOID));
    FN(dbg, SymFunctionTableAccess64, PVOID, (HANDLE, DWORD64));
    FN(dbg, SymGetModuleBase64, DWORD64, (HANDLE, DWORD64));
    FN(dbg, SymAddrIncludeInlineTrace, DWORD, (HANDLE, DWORD64));
    FN(dbg, SymQueryInlineTrace, BOOL, (HANDLE, DWORD64, DWORD, DWORD64, DWORD64, DWORD *, DWORD *));
    FN(dbg, SymCompareInlineTrace, DWORD, (HANDLE, DWORD64, DWORD, DWORD64, DWORD64, DWORD64));
    FN(dbg, SymFromInlineContext, BOOL, (HANDLE, DWORD64, ULONG, PDWORD64, PSYMBOL_INFO));
    FN(dbg, SymFromInlineContextW, BOOL, (HANDLE, DWORD64, ULONG, PDWORD64, PSYMBOL_INFOW));
    FN(dbg, SymGetLineFromInlineContext, BOOL, (HANDLE, DWORD64, ULONG, DWORD64, PDWORD, PIMAGEHLP_LINE64));
    FN(dbg, SymGetLineFromInlineContextW, BOOL, (HANDLE, DWORD64, ULONG, DWORD64, PDWORD, PIMAGEHLP_LINEW64));
    FN(dbg, SymSetScopeFromInlineContext, BOOL, (HANDLE, ULONG64, ULONG));
    FN(dbg, SymEnumSymbolsEx, BOOL, (HANDLE, ULONG64, PCSTR, PSYM_ENUMERATESYMBOLS_CALLBACK, PVOID, DWORD));
    FN(dbg, SymEnumSymbolsExW, BOOL, (HANDLE, ULONG64, PCWSTR, PSYM_ENUMERATESYMBOLS_CALLBACKW, PVOID, DWORD));
    FN(dbg, StackWalkEx, BOOL, (DWORD, HANDLE, HANDLE, LPSTACKFRAME_EX, PVOID, PREAD_PROCESS_MEMORY_ROUTINE64, PFUNCTION_TABLE_ACCESS_ROUTINE64, PGET_MODULE_BASE_ROUTINE64, PTRANSLATE_ADDRESS_ROUTINE64, DWORD));
    HANDLE me = GetCurrentProcess();
    FN(dbg, SymLoadModuleExW, DWORD64, (HANDLE, HANDLE, PCWSTR, PCWSTR, DWORD64, DWORD, void *, DWORD));
    FN(dbg, SymFromName, BOOL, (HANDLE, PCSTR, PSYMBOL_INFO));
    DWORD64 at, other, base, d1 = 9, d2 = 9;
    WCHAR path[MAX_PATH], *e;
    struct { SYMBOL_INFO s; char more[200]; } a, b;
    struct { SYMBOL_INFOW s; WCHAR more[200]; } w;
    DWORD ctx = 7, frame = 7, d;
    int n;
    if (!pSymFromInlineContextW || !pStackWalkEx || !pSymInitialize || !pSymInitialize(me, NULL, TRUE)) return;
    /* dbgmod.dll beside this program, whose .pdb names its functions (dbgmod.txt) */
    GetModuleFileNameW(NULL, path, MAX_PATH);
    for (e = path + vx_wcslen(path); e[-1] != '\\'; e--) ;
    vx_wcscpyn(e, L"dbgmod.dll", 32);
    base = pSymLoadModuleExW(me, NULL, path, L"dbgmod", 0x10000000, 0, NULL, 0); EQ(base, 0x10000000);
    vx_memset(&a, 0, sizeof(a)); a.s.SizeOfStruct = sizeof(a.s); a.s.MaxNameLen = 200;
    OK(pSymFromName(me, "dbgmod!start", &a.s)); other = a.s.Address;
    OK(pSymFromName(me, "dbgmod!vx_use", &a.s)); at = a.s.Address + 1;
    EQ(pSymAddrIncludeInlineTrace(me, at), 0);
    vx_memset(&a, 0, sizeof(a)); a.s.SizeOfStruct = sizeof(a.s); a.s.MaxNameLen = 200; b = a;
    vx_memset(&w, 0, sizeof(w)); w.s.SizeOfStruct = sizeof(w.s); w.s.MaxNameLen = 200;
    OK(pSymFromAddr(me, at, &d1, &a.s)); OK(pSymFromInlineContext(me, at, 0, &d2, &b.s));
    EQ(d1, d2); EQ(a.s.Address, b.s.Address); OK(!vx_strcmp(a.s.Name, b.s.Name)); EQ(d2, 1); OK(!vx_strcmp(b.s.Name, "vx_use"));
    d2 = 9; OK(pSymFromInlineContextW(me, at, 0xFFFFFFFF, &d2, &w.s)); EQ(d1, d2); EQ(w.s.Address, a.s.Address); EQ(w.s.Name[0], (BYTE)a.s.Name[0]);
    if (bp_vx) {
        FAILS(pSymFromInlineContext(me, at, 5, &d2, &b.s), ERROR_INVALID_PARAMETER);
        OK(!pSymQueryInlineTrace(me, at, 0, 0, at, &ctx, &frame)); EQ(ctx, 0); EQ(frame, 0);
        EQ(pSymCompareInlineTrace(me, at, 0, 1, at, 1), 1); EQ(pSymCompareInlineTrace(me, at, 0, 1, other, 1), 5); EQ(pSymCompareInlineTrace(me, at, 0, 1, at, 2), 5); EQ(pSymCompareInlineTrace(me, at, 5, 1, at, 1), 0);
    }
    { IMAGEHLP_LINE64 l; IMAGEHLP_LINEW64 lw; vx_memset(&l, 0, sizeof(l)); l.SizeOfStruct = sizeof(l); vx_memset(&lw, 0, sizeof(lw)); lw.SizeOfStruct = sizeof(lw);
      OK(pSymGetLineFromInlineContext(me, at, 0, 0, &d, &l)); EQ(l.LineNumber, 6); OK(pSymGetLineFromInlineContextW(me, at, 0, 0, &d, &lw)); EQ(lw.LineNumber, 6);
      OK(!pSymGetLineFromInlineContext(me, 0x10, 0, 0, &d, &l)); OK(!pSymGetLineFromInlineContextW(me, 0x10, 0, 0, &d, &lw)); }
    if (bp_vx) FAILS(pSymSetScopeFromInlineContext(me, at, 5), ERROR_INVALID_PARAMETER);
    g_n = 0; OK(pSymEnumSymbols(me, base, "*", sym, NULL)); n = g_n; OK(n >= 5);
    g_n = 0; OK(pSymEnumSymbolsEx(me, base, "*", sym, NULL, 1)); EQ(g_n, n);
    g_n = 0; OK(pSymEnumSymbolsExW(me, base, L"*", symw, NULL, 1)); EQ(g_n, n);
    {   /* this stack, by both: the same frames */
        CONTEXT c;
        STACKFRAME_EX f;
        BOOL found = FALSE;
        vx_memset(&c, 0, sizeof(c)); vx_memset(&f, 0, sizeof(f));
        RtlCaptureContext(&c);
        f.StackFrameSize = sizeof(f);
        f.AddrPC.Mode = f.AddrStack.Mode = f.AddrFrame.Mode = AddrModeFlat;
#ifdef _WIN64
        f.AddrPC.Offset = c.Rip; f.AddrStack.Offset = c.Rsp; f.AddrFrame.Offset = c.Rbp;
#define MACHINE IMAGE_FILE_MACHINE_AMD64
#else
        f.AddrPC.Offset = c.Eip; f.AddrStack.Offset = c.Esp; f.AddrFrame.Offset = c.Ebp;
#define MACHINE IMAGE_FILE_MACHINE_I386
#endif
        for (n = 0; n < 50 && pStackWalkEx(MACHINE, me, GetCurrentThread(), &f, &c, NULL, pSymFunctionTableAccess64, pSymGetModuleBase64, NULL, 1) && f.AddrPC.Offset; n++)
            if (pSymGetModuleBase64(me, f.AddrPC.Offset) == (DWORD_PTR)GetModuleHandleW(NULL)) found = TRUE;
        INFO(L"  %d frames\r\n", n);
        OK(n >= (bp_wine ? 1 : 2)); OK(found); EQ(f.StackFrameSize, sizeof(f));
    }
    pSymCleanup(me);
}

void t_few(void)
{
    FN(L"dxgi.dll", DXGIDisableVBlankVirtualization, HRESULT, (void));
    FN(L"tbs.dll", Tbsi_Get_TCG_Log_Ex, UINT32, (UINT32, BYTE *, UINT32 *));
    if (pDXGIDisableVBlankVirtualization) EQ(pDXGIDisableVBlankVirtualization(), S_OK);
    if (pTbsi_Get_TCG_Log_Ex) {
        UINT32 n = 0, r = pTbsi_Get_TCG_Log_Ex(0, NULL, &n);
        INFO(L"  the log: %x, %u bytes\r\n", r, n);
        OK(r != 0 || n != 0);
        if (bp_vx) { EQ(pTbsi_Get_TCG_Log_Ex(0, NULL, NULL), 0x80284003); EQ(pTbsi_Get_TCG_Log_Ex(1, NULL, &n), 0x80284011); EQ(pTbsi_Get_TCG_Log_Ex(9, NULL, &n), 0x80284002); }
    }
}

/* Windows 8's of COM, advapi32, shcore, uxtheme, powrprof and httpapi */
static HRESULT WINAPI peek(void *ctx, UINT_PTR at, UINT32 n, BYTE *to) { if (ctx) return E_FAIL; vx_memcpy(to, (void *)at, n); return S_OK; }
static HRESULT WINAPI peek2(void *ctx, ULONG64 at, UINT32 n, BYTE *to) { vx_memcpy(to, (void *)(UINT_PTR)at, n); return S_OK; }

void t_com8(void)
{
    static const GUID link = { 0x00021401, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
    const WCHAR *const dll[2] = { L"ole32.dll", L"combase.dll" };
    HANDLE ev[2] = { CreateEventW(NULL, TRUE, FALSE, NULL), CreateEventW(NULL, TRUE, TRUE, NULL) };
    DWORD i, t;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    /* (Windows 8 has these itself: with VistaExt's build for it in Wine they would be Wine's) */
    for (i = bp_vx && bp_wine && !bp_load(L"romvx.dll") ? 2 : 0; i < 2; i++) {
        FN(dll[i], CoWaitForMultipleObjects, HRESULT, (DWORD, DWORD, ULONG, const HANDLE *, DWORD *));
        FN(dll[i], CoCreateInstanceFromApp, HRESULT, (REFCLSID, IUnknown *, DWORD, PVOID, DWORD, MULTI_QI *));
        FN(dll[i], CoAllowUnmarshalerCLSID, HRESULT, (REFCLSID));
        if (pCoWaitForMultipleObjects) {
            for (t = 0; t < 4; t++) {
                if (bp_os() >= 603 && !bp_wine && t == 1) continue;       /* 8.1's own: CO_E_NOT_SUPPORTED (all of them, on a thread with windows) */
                DWORD at = 9;
                EQ(pCoWaitForMultipleObjects(t, 100, 2, ev, &at), S_OK); EQ(at, 1);
                EQ(pCoWaitForMultipleObjects(t, 20, 1, ev, &at), RPC_S_CALLPENDING);
            }
            EQ(pCoWaitForMultipleObjects(0x10, 0, 1, ev, &t), E_INVALIDARG);
            if (bp_vx) EQ(pCoWaitForMultipleObjects(0, 0, 57, ev, &t), E_INVALIDARG);
        }
        if (pCoCreateInstanceFromApp && (bp_wine || bp_os() < 603)) {       /* (8.1's own makes only what Store apps may have) */
            MULTI_QI q = { &IID_IUnknown, NULL, E_FAIL };
            EQ(pCoCreateInstanceFromApp(&link, NULL, CLSCTX_INPROC_SERVER, NULL, 1, &q), S_OK); EQ(q.hr, S_OK); OK(q.pItf);
            if (q.pItf) IUnknown_Release(q.pItf);
            q.pItf = NULL; OK(FAILED(pCoCreateInstanceFromApp(&IID_IUnknown, NULL, CLSCTX_INPROC_SERVER, NULL, 1, &q))); OK(!q.pItf);
        }
        if (pCoAllowUnmarshalerCLSID) EQ(pCoAllowUnmarshalerCLSID(&link), S_OK);
    }
    {
        FN(L"ole32.dll", OleGetClipboardWithEnterpriseInfo, HRESULT, (IDataObject **, PWSTR *, PWSTR *, PWSTR *, PWSTR *));
        if (pOleGetClipboardWithEnterpriseInfo) {
            IDataObject *d = NULL;
            PWSTR a = (PWSTR)1, b = a, c = a, e = a;
            HRESULT hr = pOleGetClipboardWithEnterpriseInfo(&d, &a, &b, &c, &e);
            INFO(L"  clipboard: %x\r\n", hr); EQ(hr == S_OK, d != NULL); if (d) IDataObject_Release(d);
            if (bp_vx) OK(!a && !b && !c && !e);
        }
    }
    if (bp_wine || (bp_vx && bp_load(L"romvx.dll"))) {}        /* (Wine has only stubs that end the program) */
    else { FN(L"combase.dll", RoClearError, HRESULT, (void)); FN(L"combase.dll", RoReportUnhandledError, HRESULT, (void *)); if (bp_vx && pRoClearError && bp_os() < 603 /* 8.1 has its own, which ends a program without an error to report */) { EQ(pRoClearError(), S_OK); EQ(pRoReportUnhandledError(NULL), S_OK); } }
    {
        FN(L"combase.dll", WindowsCreateString, HRESULT, (PCWSTR, UINT32, void **));
        FN(L"combase.dll", WindowsDeleteString, HRESULT, (void *));
        FN(L"combase.dll", WindowsGetStringRawBuffer, PCWSTR, (void *, UINT32 *));
        FN(L"combase.dll", WindowsReplaceString, HRESULT, (void *, void *, void *, void **));
        FN(L"combase.dll", WindowsInspectString, HRESULT, (UINT_PTR, USHORT, PVOID, PVOID, UINT32 *, UINT_PTR *));
        FN(L"combase.dll", WindowsInspectString2, HRESULT, (ULONG64, USHORT, PVOID, PVOID, UINT32 *, ULONG64 *));
        static const WCHAR *const c[][4] = { { L"a-b--c", L"-", L"++", L"a++b++++c" }, { L"aaaaa", L"aa", L"b", L"bba" }, { L"xyz", L"xyz", L"", L"" }, { L"abc", L"abcd", L"q", L"abc" }, { L"", L"a", L"b", L"" }, { L"zab", L"ab", L"", L"z" } };
        USHORT mine = sizeof(void *) == 8 ? IMAGE_FILE_MACHINE_AMD64 : IMAGE_FILE_MACHINE_I386;
        void *s, *w, *r, *o;
        UINT32 n;
        UINT_PTR at;
        if (pWindowsReplaceString && !(bp_vx && bp_wine && !bp_load(L"romvx.dll"))) {
            for (i = 0; i < 6; i++) {
                pWindowsCreateString(c[i][0], (UINT32)vx_wcslen(c[i][0]), &s); pWindowsCreateString(c[i][1], (UINT32)vx_wcslen(c[i][1]), &w); pWindowsCreateString(c[i][2], (UINT32)vx_wcslen(c[i][2]), &r);
                EQ(pWindowsReplaceString(s, w, r, &o), S_OK); OK(!vx_wcscmp(pWindowsGetStringRawBuffer(o, &n), c[i][3])); EQ(n, vx_wcslen(c[i][3]));
                pWindowsDeleteString(o); pWindowsDeleteString(s); pWindowsDeleteString(w); pWindowsDeleteString(r);
            }
            pWindowsCreateString(L"abc", 3, &s);
            EQ(pWindowsReplaceString(s, NULL, s, &o), E_INVALIDARG);
            if (pWindowsInspectString) {
                EQ(pWindowsInspectString((UINT_PTR)s, mine, peek, NULL, &n, &at), S_OK); EQ(n, 3); EQ(at, pWindowsGetStringRawBuffer(s, NULL));
                EQ(pWindowsInspectString((UINT_PTR)s, mine, peek, (void *)1, &n, &at), E_FAIL); EQ(n, 0); EQ(at, 0);
                EQ(pWindowsInspectString((UINT_PTR)s, 0x1234, peek, NULL, &n, &at), E_INVALIDARG);
            }
            if (pWindowsInspectString2) {
                ULONG64 at2 = 0;
                { struct { UINT32 f, n, a, b, p; } h32 = { 1, 5, 0, 0, 0x89ABCDEF }; EQ(pWindowsInspectString2((UINT_PTR)&h32, IMAGE_FILE_MACHINE_I386, peek2, NULL, &n, &at2), S_OK); EQ(n, 5); OK(at2 == 0x89ABCDEF); }
            }
            pWindowsDeleteString(s);
        }
    }
    /* A program without a package asks for its package's data (Microsoft.Data.Sqlite does, in ShareX): Windows 8 to 11 have the
     * classes, and Current fails with "no package identity". "Class not registered" is what such programs do not expect. */
    {
        FN(L"combase.dll", RoGetActivationFactory, HRESULT, (void *, REFIID, void **));
        FN(L"combase.dll", WindowsCreateString, HRESULT, (PCWSTR, UINT32, void **));
        FN(L"combase.dll", WindowsDeleteString, HRESULT, (void *));
        typedef struct { HRESULT (WINAPI *qi)(void *, REFIID, void **); ULONG (WINAPI *add)(void *); ULONG (WINAPI *rel)(void *); void *insp[3];
                         HRESULT (WINAPI *current)(void *, void **); } statics;
        static const GUID data = { 0x5612147B, 0xE843, 0x45E3, { 0x94, 0xD8, 0x06, 0x16, 0x9E, 0x3C, 0x8E, 0x17 } }, /* IApplicationDataStatics */
            package = { 0x4E534BDF, 0x2960, 0x4878, { 0x97, 0xA4, 0x96, 0x24, 0xDE, 0xB7, 0x2F, 0x2D } },            /* IPackageStatics */
            factory = { 0x00000035, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };                                        /* IActivationFactory */
        static const WCHAR *const cls[] = { L"Windows.Storage.ApplicationData", L"Windows.ApplicationModel.Package" };
        for (i = 0; pRoGetActivationFactory && i < 2 && !(bp_wine && (!bp_vx || !bp_load(L"romvx.dll"))); i++) {
            const GUID *own = i ? &package : &data, *other = i ? &data : &package;
            void *h = NULL, *o = NULL, *f = NULL, *cur = (void *)1;
            pWindowsCreateString(cls[i], (UINT32)vx_wcslen(cls[i]), &h);
            EQ(pRoGetActivationFactory(h, own, &o), S_OK); OK(o);
            if (o) {
                EQ((*(statics **)o)->current(o, &cur), (HRESULT)0x80073D54); OK(!cur);
                EQ((*(statics **)o)->qi(o, other, &f), E_NOINTERFACE); OK(!f);
                (*(statics **)o)->rel(o);
            }
            EQ(pRoGetActivationFactory(h, &factory, &f), S_OK); OK(f);
            if (f) { EQ((*(statics **)f)->qi(f, own, &o), S_OK); if (o) (*(statics **)o)->rel(o); (*(statics **)f)->rel(f); }
            pWindowsDeleteString(h);
        }
    }
    CloseHandle(ev[0]); CloseHandle(ev[1]);
    CoUninitialize();
}

void t_win8(void)
{
    if (bp_vx && !bp_load(L"romvx.dll")) { INFO(L"  not in this build: Windows 8 has them\r\n"); return; }
    {
        FN(L"advapi32.dll", LsaOpenPolicy, LONG, (PVOID, PVOID, ULONG, HANDLE *)); FN(L"advapi32.dll", LsaFreeMemory, LONG, (PVOID)); FN(L"advapi32.dll", LsaClose, LONG, (HANDLE));
        FN(L"advapi32.dll", LsaLookupSids2, LONG, (HANDLE, ULONG, ULONG, PSID *, PVOID *, PVOID *));
        FN(L"advapi32.dll", LsaGetAppliedCAPIDs, LONG, (PVOID, PSID **, ULONG *)); FN(L"advapi32.dll", LsaQueryCAPs, LONG, (PSID *, ULONG, PVOID *, ULONG *));
        FN(L"advapi32.dll", GetAppContainerAce, BOOL, (PACL, DWORD, PVOID *, DWORD *));
        typedef struct { INT use; struct { USHORT len, max; PWSTR name; } s; LONG domain; } NAME;
        BYTE sid[SECURITY_MAX_SID_SIZE], oa[64];
        DWORD n = sizeof(sid);
        PSID p = sid, *ids = (PSID *)1;
        HANDLE pol = NULL;
        PVOID dom = NULL, nam = NULL;
        ULONG k = 9;
        vx_memset(oa, 0, sizeof(oa));
        CreateWellKnownSid(WinLocalSystemSid, NULL, sid, &n);
        if (pLsaLookupSids2 && !pLsaOpenPolicy(NULL, oa, 0x800, &pol)) {
            EQ(pLsaLookupSids2(pol, 0x80000000, 1, &p, &dom, &nam), 0); OK(nam && ((NAME *)nam)->s.len > 0 && ((NAME *)nam)->use == SidTypeWellKnownGroup);
            pLsaFreeMemory(dom); pLsaFreeMemory(nam); pLsaClose(pol);
        }
        if (pLsaGetAppliedCAPIDs) { EQ(pLsaGetAppliedCAPIDs(NULL, &ids, &k), 0); EQ(k, 0); k = 9; EQ(pLsaQueryCAPs(NULL, 0, &dom, &k), 0); EQ(k, 0); }
        if (pGetAppContainerAce) {
            /* made by hand: older Windows does not read "AC" in a descriptor's text */
            struct { SID s; DWORD more[7]; } app = { { SID_REVISION, 2, { { 0, 0, 0, 0, 0, 15 } }, { 2 } }, { 1 } };
            BYTE buf[256];
            PACL acl = (PACL)buf;
            PVOID ace, want;
            InitializeAcl(acl, sizeof(buf), ACL_REVISION);
            AddAccessAllowedAce(acl, ACL_REVISION, GENERIC_ALL, sid);
            FAILS(pGetAppContainerAce(acl, 0, &ace, &n), ERROR_NOT_FOUND);
            AddAccessAllowedAce(acl, ACL_REVISION, GENERIC_READ, &app); AddAccessAllowedAce(acl, ACL_REVISION, GENERIC_ALL, sid);
            GetAce(acl, 1, &want);
            OK(pGetAppContainerAce(acl, 0, &ace, &n)); EQ(ace, want); EQ(n, 1); OK(!pGetAppContainerAce(acl, 2, &ace, &n));
        }
    }
    {
        FN(L"shcore.dll", SetProcessReference, void, (IUnknown *)); FN(L"shcore.dll", GetProcessReference, HRESULT, (IUnknown **));
        IUnknown *u = NULL, *got = NULL;
        if (pSetProcessReference && pGetProcessReference) {
            CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
            OK(FAILED(pGetProcessReference(&got))); OK(!got);
            CreateStreamOnHGlobal(NULL, TRUE, (IStream **)&u);
            pSetProcessReference(u);
            EQ(pGetProcessReference(&got), S_OK); EQ(got, u); if (got) IUnknown_Release(got);
            pSetProcessReference(NULL); IUnknown_Release(u);
            CoUninitialize();
        }
    }
    {
        FN(L"uxtheme.dll", GetThemeAnimationProperty, HRESULT, (HANDLE, INT, INT, INT, PVOID, DWORD, DWORD *)); FN(L"uxtheme.dll", GetThemeAnimationTransform, HRESULT, (HANDLE, INT, INT, DWORD, PVOID, DWORD, DWORD *));
        FN(L"uxtheme.dll", GetThemeTimingFunction, HRESULT, (HANDLE, INT, PVOID, DWORD, DWORD *));
        BYTE b[64];
        DWORD n = 9;
        if (pGetThemeAnimationProperty) {
            EQ(pGetThemeAnimationProperty(NULL, 1, 1, 1, b, 64, &n), E_HANDLE); EQ(pGetThemeAnimationTransform(NULL, 1, 1, 0, b, 64, &n), E_HANDLE); EQ(pGetThemeTimingFunction(NULL, 1, b, 64, &n), E_HANDLE);
            if (bp_vx) { EQ(pGetThemeTimingFunction((HANDLE)0x55, 1, b, 64, &n), HRESULT_FROM_WIN32(ERROR_NOT_FOUND)); EQ(n, 0); }
        }
    }
    {
        FN(L"powrprof.dll", PowerIsSettingRangeDefined, BOOLEAN, (const GUID *, const GUID *)); FN(L"powrprof.dll", PowerSettingAccessCheckEx, DWORD, (DWORD, const GUID *, REGSAM));
        static const GUID video = { 0x7516b95f, 0xf776, 0x4464, { 0x8c, 0x53, 0x06, 0x16, 0x7f, 0x40, 0xcc, 0x99 } }, off = { 0x3c0bc021, 0xc8a8, 0x4e07, { 0xa9, 0x73, 0x6b, 0x14, 0xcb, 0xcb, 0x2b, 0x7e } };
        static const GUID buttons = { 0x4f971e89, 0xeebd, 0x4455, { 0xa8, 0xde, 0x9e, 0x59, 0x04, 0x0e, 0x73, 0x47 } }, button = { 0x7648efa3, 0xdd9c, 0x4e3e, { 0xb5, 0x66, 0x50, 0xf9, 0x29, 0x38, 0x62, 0x80 } };
        if (pPowerIsSettingRangeDefined && !bp_wine) { EQ(pPowerIsSettingRangeDefined(&video, &off), TRUE); EQ(pPowerIsSettingRangeDefined(&buttons, &button), FALSE); EQ(pPowerSettingAccessCheckEx(0, &off, KEY_READ), 0); }
    }
    {
        FN(L"httpapi.dll", HttpPrepareUrl, ULONG, (PVOID, ULONG, PCWSTR, PWSTR *));
        static const WCHAR *const u[][2] = { { L"HTTP://Example.COM:80/A b?C", L"http://example.com:80/A b?C" }, { L"http://b\x00FC" L"cher.example:8080/x", L"http://xn--bcher-kva.example:8080/x" }, { L"https://name", L"https://name/" }, { L"http://+:80/x/", L"http://+:80/x/" }, { L"http://[::1]:80/", L"http://[::1]:80/" } };
        PWSTR o;
        unsigned i;
        if (pHttpPrepareUrl) {
            for (i = 0; i < 5; i++) { ULONG r = (o = NULL, pHttpPrepareUrl(NULL, 0, u[i][0], &o)); INFO(L"  %s -> %u %s\r\n", u[i][0], r, o ? o : L"-"); if (bp_vx) { EQ(r, 0); OK(o && !vx_wcscmp(o, u[i][1])); } if (o) HeapFree(GetProcessHeap(), 0, o); }
            EQ(pHttpPrepareUrl(NULL, 1, u[0][0], &o), ERROR_INVALID_PARAMETER); OK(pHttpPrepareUrl(NULL, 0, L"nothing", &o) != 0); OK(pHttpPrepareUrl(NULL, 0, L"http://:80/", &o) != 0);
        }
    }
}

/* Windows 8.1's hashes in a row: BCryptCreateMultiHash, BCryptProcessMultiOperations */
typedef struct { ULONG i; INT op; PUCHAR p; ULONG n; } MOP;
static int bp_memcmp(const BYTE *a, const BYTE *b, int n) { while (n--) if (*a++ != *b++) return 1; return 0; }
void t_multi(void)
{
#define bc L"bcrypt.dll"
    FN(bc, BCryptOpenAlgorithmProvider, LONG, (HANDLE *, LPCWSTR, LPCWSTR, ULONG)); FN(bc, BCryptCloseAlgorithmProvider, LONG, (HANDLE, ULONG));
    FN(bc, BCryptGetProperty, LONG, (HANDLE, LPCWSTR, PUCHAR, ULONG, ULONG *, ULONG));
    FN(bc, BCryptCreateMultiHash, LONG, (HANDLE, HANDLE *, ULONG, PUCHAR, ULONG, PUCHAR, ULONG, ULONG)); FN(bc, BCryptProcessMultiOperations, LONG, (HANDLE, INT, PVOID, ULONG, ULONG));
    FN(bc, BCryptDestroyHash, LONG, (HANDLE)); FN(bc, BCryptDuplicateHash, LONG, (HANDLE, HANDLE *, PUCHAR, ULONG, ULONG));
    FN(bc, BCryptHash, LONG, (HANDLE, PUCHAR, ULONG, PUCHAR, ULONG, PUCHAR, ULONG));
    static const BYTE abc[32] = { 0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23, 0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad };       /* FIPS 180-2 */
    static const BYTE none[32] = { 0xe3, 0xb0, 0xc4, 0x42, 0x98, 0xfc, 0x1c, 0x14, 0x9a, 0xfb, 0xf4, 0xc8, 0x99, 0x6f, 0xb9, 0x24, 0x27, 0xae, 0x41, 0xe4, 0x64, 0x9b, 0x93, 0x4c, 0xa4, 0x95, 0x99, 0x1b, 0x78, 0x52, 0xb8, 0x55 };
    static const BYTE jefe[32] = { 0x5b, 0xdc, 0xc1, 0x46, 0xbf, 0x60, 0x75, 0x4e, 0x6a, 0x04, 0x24, 0x26, 0x08, 0x95, 0x75, 0xc7, 0x5a, 0x00, 0x3f, 0x08, 0x9d, 0x27, 0x39, 0x83, 0x9d, 0xec, 0x58, 0xb9, 0x64, 0xec, 0x38, 0x43 };      /* RFC 4231, 2 */
    BYTE d[4][32], obj[4096];
    struct { ULONG object, element; } len = { 0, 0 };
    HANDLE a = NULL, h = NULL, h2 = NULL;
    ULONG n;
    MOP op[] = { { 0, 1, (PUCHAR)"a", 1 }, { 2, 1, (PUCHAR)"abc", 3 }, { 0, 1, (PUCHAR)"bc", 2 }, { 0, 2, d[0], 32 }, { 1, 2, d[1], 32 }, { 2, 2, d[2], 32 }, { 0, 1, (PUCHAR)"abc", 3 }, { 0, 2, d[3], 32 } };
    if (!pBCryptCreateMultiHash || !pBCryptProcessMultiOperations) return;
    EQ(pBCryptOpenAlgorithmProvider(&a, L"SHA256", NULL, 0x40), 0);
    EQ(pBCryptGetProperty(a, L"MultiObjectLength", (PUCHAR)&len, 8, &n, 0), 0); EQ(n, 8); OK(len.element); INFO(L"  object %u + n * %u\r\n", len.object, len.element);
    EQ(pBCryptGetProperty(a, L"MultiObjectLength", (PUCHAR)&len, 4, &n, 0), (LONG)0xC0000023);
    EQ(pBCryptGetProperty(a, L"HashDigestLength", (PUCHAR)&n, 4, &n, 0), 0);
    EQ(pBCryptCreateMultiHash(a, &h, 3, NULL, 0, NULL, 0, 0), 0);
    vx_memset(d, 0, sizeof(d));
    EQ(pBCryptProcessMultiOperations(h, 1, op, sizeof(op), 0), 0);
    OK(!bp_memcmp(d[0], abc, 32)); OK(!bp_memcmp(d[1], none, 32)); OK(!bp_memcmp(d[2], abc, 32)); OK(!bp_memcmp(d[3], abc, 32));
    /* a copy goes on from where the first is */
    EQ(pBCryptProcessMultiOperations(h, 1, op, sizeof(*op), 0), 0);
    EQ(pBCryptDuplicateHash(h, &h2, NULL, 0, 0), 0);
    vx_memset(d, 0, sizeof(d));
    if (h2) { EQ(pBCryptProcessMultiOperations(h2, 1, op + 2, 2 * sizeof(*op), 0), 0); OK(!bp_memcmp(d[0], abc, 32)); EQ(pBCryptDestroyHash(h2), 0); }
    vx_memset(d, 0, sizeof(d));
    EQ(pBCryptProcessMultiOperations(h, 1, op + 2, 2 * sizeof(*op), 0), 0); OK(!bp_memcmp(d[0], abc, 32));
    /* wrong ones */
    { MOP bad = { 3, 1, (PUCHAR)"a", 1 }; OK(pBCryptProcessMultiOperations(h, 1, &bad, sizeof(bad), 0) < 0); bad.i = 0; bad.op = 9; OK(pBCryptProcessMultiOperations(h, 1, &bad, sizeof(bad), 0) < 0); }
    OK(pBCryptProcessMultiOperations(h, 2, op, sizeof(op), 0) < 0); OK(pBCryptProcessMultiOperations(h, 1, op, sizeof(op) - 1, 0) < 0);
    { MOP two[2] = { { 0, 2, d[0], 32 }, { 1, 2, d[1], 31 } }; OK(pBCryptProcessMultiOperations(h, 1, two, sizeof(two), 0) < 0); }
    EQ(pBCryptDestroyHash(h), 0);
    h = NULL; OK(pBCryptCreateMultiHash(a, &h, 0, NULL, 0, NULL, 0, 0) < 0);
    n = len.object + 3 * len.element;
    if (n <= sizeof(obj)) {
        OK(pBCryptCreateMultiHash(a, &h, 3, obj, n - 1, NULL, 0, 0) < 0);
        EQ(pBCryptCreateMultiHash(a, &h, 3, obj, n, NULL, 0, 0x20), 0);
        vx_memset(d, 0, sizeof(d)); EQ(pBCryptProcessMultiOperations(h, 1, op, sizeof(op), 0), 0); OK(!bp_memcmp(d[3], abc, 32)); EQ(pBCryptDestroyHash(h), 0);
    }
    pBCryptCloseAlgorithmProvider(a, 0);
    {   /* HMAC: one key for all */
        static const char text[] = "what do ya want for nothing?";
        MOP m[] = { { 1, 1, (PUCHAR)text, 28 }, { 1, 2, d[1], 32 }, { 0, 1, (PUCHAR)text, 28 }, { 0, 2, d[0], 32 } };
        EQ(pBCryptOpenAlgorithmProvider(&a, L"SHA256", NULL, 0x40 | 8), 0);
        vx_memset(d, 0, sizeof(d));
        EQ(pBCryptCreateMultiHash(a, &h, 2, NULL, 0, (PUCHAR)"Jefe", 4, 0), 0); EQ(pBCryptProcessMultiOperations(h, 1, m, sizeof(m), 0), 0);
        OK(!bp_memcmp(d[0], jefe, 32)); OK(!bp_memcmp(d[1], jefe, 32));
        EQ(pBCryptDestroyHash(h), 0); pBCryptCloseAlgorithmProvider(a, 0);
    }
    if (pBCryptHash && bp_vx) {        /* the pseudo-handle of SHA-256 (Windows 10) */
        EQ(pBCryptCreateMultiHash((HANDLE)0x41, &h, 3, NULL, 0, NULL, 0, 0), 0);
        vx_memset(d, 0, sizeof(d)); EQ(pBCryptProcessMultiOperations(h, 1, op, sizeof(op), 0), 0); OK(!bp_memcmp(d[2], abc, 32)); EQ(pBCryptDestroyHash(h), 0);
    }
}
