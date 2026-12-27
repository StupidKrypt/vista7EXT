/* What Claude's setup does with its package, step by step (tests/deploy/run.sh; in a VM: tests/vm/cases/deploy.cmd):
 *     deploy <folder with VistaExt's DLLs, or "-" for the program's own imports> <package> <bad package> [7|8: whose way of WinRT] [the real package's family name] */
#define COBJMACROS
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <objbase.h>
#include <wincrypt.h>
#include <shellapi.h>
typedef void *HSTR;
typedef struct { UINT32 reserved, arch; UINT64 version; PWSTR name, publisher, resource, pubid; } pkg_id;
static WCHAR g_dir[MAX_PATH];
static int g_bad, g_told, g_told_status;
static HRESULT g_com;                   /* can the handler make COM calls? */
static HRESULT (WINAPI *mk)(const WCHAR *, UINT32, HSTR *);
static const WCHAR *(WINAPI *txt)(HSTR, UINT32 *);
static HRESULT (WINAPI *factory)(HSTR, REFIID, void **);
static HRESULT (WINAPI *activate)(HSTR, void **);
#define G(n, a, b, c, d, e, f, g, h, i, j, k) static const GUID n = { a, b, c, { d, e, f, g, h, i, j, k } }
G(i_mgr, 0x9A7D4B65, 0x5E8F, 0x4FC7, 0xA2, 0xE5, 0x7F, 0x69, 0x25, 0xCB, 0x8B, 0x53);
G(i_mgr6, 0x0847E909, 0x53CD, 0x4E4F, 0x83, 0x2E, 0x57, 0xD1, 0x80, 0xF6, 0xE4, 0x47);
G(i_mgr7, 0xF26654F2, 0x0000, 0x0000, 0, 0, 0, 0, 0, 0, 0, 1);
G(i_info, 0x00000036, 0x0000, 0x0000, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
G(i_urif, 0x44A9796F, 0x723E, 0x4FDF, 0xA2, 0x18, 0x03, 0x3E, 0x75, 0xB0, 0xC0, 0x84);
G(i_act, 0x2E941141, 0x7F97, 0x4756, 0xBA, 0x1D, 0x9D, 0xEC, 0xDE, 0x89, 0x4A, 0x3D);
G(c_act, 0x45BA127D, 0x10A8, 0x46EA, 0x8A, 0xB7, 0x56, 0xEA, 0x90, 0x78, 0x94, 0x3C);
#define V(o, n, ...) ((HRESULT (STDMETHODCALLTYPE *)(void *, ##__VA_ARGS__))(*(void ***)(o))[n])

static void ok(BOOL good, const WCHAR *what, DWORD v) { con_print(L"  %s  %s (0x%08x)\r\n", good ? L"ok  " : L"FAIL", what, v); if (!good) g_bad++; }
static void *from(const WCHAR *dll, const WCHAR *own, const char *fn)
{
    WCHAR p[MAX_PATH];
    HMODULE m;
    void *f;
    if (g_dir[0] == '-') m = LoadLibraryW(dll);
    else { wsprintfW(p, L"%s\\%s", g_dir, own); m = LoadLibraryExW(p, NULL, LOAD_WITH_ALTERED_SEARCH_PATH); }
    f = m ? (void *)GetProcAddress(m, fn) : NULL;
    /* the way Go programs (Claude's setup) find everything: by the DLL of Windows and VistaExt's GetProcAddress */
    if (f && g_dir[0] != '-' && (m = LoadLibraryW(dll)) && vx_wcsicmp(own, L"combvx.dll")) {
        static FARPROC (WINAPI *ask)(HMODULE, LPCSTR);
        if (!ask) { wsprintfW(p, L"%s\\kernelvx.dll", g_dir); ask = (void *)GetProcAddress(LoadLibraryExW(p, NULL, LOAD_WITH_ALTERED_SEARCH_PATH), "GetProcAddress"); }
        ok((void *)ask(m, fn) == f, L"... found by GetProcAddress too", (DWORD)fn[0]);
        f = (void *)ask(m, fn);
    }
    if (!f && (m = LoadLibraryW(dll))) f = (void *)GetProcAddress(m, fn);       /* (Windows' own, where it has it) */
    if (!f && (m = LoadLibraryW(L"kernelbase.dll"))) f = (void *)GetProcAddress(m, fn);
    if (!f) { con_print(L"  FAIL  %s has no %S (error %u)\r\n", own, fn, GetLastError()); ExitProcess(9); }
    return f;
}
static HSTR S(const WCHAR *s) { HSTR h = NULL; if (s[0]) mk(s, (UINT32)vx_wcslen(s), &h); return h; }
static const WCHAR *T(HSTR h) { UINT32 n; return h ? txt(h, &n) : L""; }
static void drop(void *o) { if (o) ((IUnknown *)o)->lpVtbl->Release(o); }

/* a delegate for the end of an operation */
static HRESULT STDMETHODCALLTYPE d_query(void *o, REFIID i, void **out) { *out = o; return S_OK; }
static ULONG STDMETHODCALLTYPE d_ref(void *o) { return 2; }
static HRESULT STDMETHODCALLTYPE d_call(void *o, void *op, int status) { ULONG_PTR c; g_com = CoGetContextToken(&c); g_told++; g_told_status = status; return S_OK; }
static void *g_vt[] = { (void *)d_query, (void *)d_ref, (void *)d_ref, (void *)d_call }, *g_handler = g_vt;

/* waits as the setup does: its status by IAsyncInfo. Returns the error */
static HRESULT done(void *op, HRESULT hr, WCHAR *said)
{
    void *info = NULL, *res = NULL;
    HRESULT err = E_FAIL, e2 = 1;
    HSTR s = NULL;
    int st = 0, i;
    said[0] = 0;
    if (FAILED(hr) || !op) return FAILED(hr) ? hr : E_POINTER;
    g_told = 0;
    V(op, 8, void *)(op, &g_handler);
    ((IUnknown *)op)->lpVtbl->QueryInterface(op, &i_info, &info);
    for (i = 0; i < 6000 && !st; i++) { V(info, 7, int *)(info, &st); if (!st) Sleep(20); }
    V(info, 8, HRESULT *)(info, &err);
    for (i = 0; i < 100 && !g_told; i++) Sleep(10);
    ok(g_told == 1 && g_told_status == st, L"... the end is told once, with the same status", (DWORD)st);
    if (g_com) ok(FALSE, L"... on a thread that can make COM calls", (DWORD)g_com);
    if (SUCCEEDED(V(op, 10, void **)(op, &res)) && res) {
        V(res, 6, HSTR *)(res, &s); vx_wcscpyn(said, T(s), 400);
        V(res, 8, HRESULT *)(res, &e2);
        ok(e2 == err, L"... and the result says the same", (DWORD)e2);
        drop(res);
    } else ok(FALSE, L"GetResults", 0);
    drop(info); drop(op);
    return err;
}
static int packages(void *m, const WCHAR *family, WCHAR *full, DWORD *ver)
{
    void *list = NULL, *it = NULL, *p, *id;
    BYTE has = 0;
    WORD v[4];
    HSTR s;
    int n = 0;
    HRESULT hr = V(m, 12, HSTR, void **)(m, NULL, &list);         /* FindPackagesByUserSecurityId("") */
    if (FAILED(hr) || !list) { ok(FALSE, L"FindPackagesByUserSecurityId", (DWORD)hr); return -1; }
    V(list, 6, void **)(list, &it);
    for (V(it, 7, BYTE *)(it, &has); has; V(it, 8, BYTE *)(it, &has)) {
        V(it, 6, void **)(it, &p); V(p, 6, void **)(p, &id);
        V(id, 13, HSTR *)(id, &s);
        if (!vx_wcsicmp(T(s), family)) { n++; V(id, 12, HSTR *)(id, &s); vx_wcscpyn(full, T(s), 200); V(id, 7, WORD *)(id, v); *ver = (DWORD)v[0] << 16 | v[1]; }
        drop(id); drop(p);
    }
    drop(it); drop(list);
    return n;
}

int wmain(int argc, WCHAR **argv)
{
    static WCHAR said[400], path[MAX_PATH + 20], full[200], line[600], who[300];
    LONG (WINAPI *family_of)(const pkg_id *, UINT32 *, PWSTR);
    BOOL (WINAPI *query)(DWORD, const void *, DWORD, DWORD, DWORD, DWORD *, DWORD *, DWORD *, HCERTSTORE *, HCRYPTMSG *, const void **);
    BOOL (WINAPI *start)(LPCWSTR, LPWSTR, void *, void *, BOOL, DWORD, void *, LPCWSTR, STARTUPINFOW *, PROCESS_INFORMATION *);
    HRESULT (WINAPI *create)(REFCLSID, IUnknown *, DWORD, REFIID, void **);
    void *m = NULL, *m6 = NULL, *uf = NULL, *uri = NULL, *op = NULL, *am = NULL, *x = NULL;
    WCHAR fam[80] = L"";
    UINT32 n = 80;
    DWORD ver = 0, content = 0, pid = 1, cb;
    HCERTSTORE store = NULL;
    HCRYPTMSG msg = NULL;
    HRESULT hr;
    pkg_id id = { 0 };
    if (argc < 4) return 2;
    vx_wcscpyn(g_dir, argv[1], MAX_PATH);
    family_of = argv[4] && argv[4][0] == '8' ? (void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "PackageFamilyNameFromId") : from(L"kernel32.dll", L"kernelvx.dll", "PackageFamilyNameFromId");
    start = from(L"kernel32.dll", L"kernelvx.dll", "CreateProcessW");
    query = from(L"crypt32.dll", L"cryvx.dll", "CryptQueryObject");
    create = from(L"ole32.dll", L"olevx.dll", "CoCreateInstance");
#define RT(f) from(L"combase.dll", argc > 4 && argv[4][0] == '8' ? L"olevx.dll" : L"combvx.dll", f)
    factory = RT("RoGetActivationFactory"); activate = RT("RoActivateInstance");
    mk = argc > 4 && argv[4][0] == '8' ? (void *)GetProcAddress(LoadLibraryW(L"combase.dll"), "WindowsCreateString") : RT("WindowsCreateString");
    txt = argc > 4 && argv[4][0] == '8' ? (void *)GetProcAddress(LoadLibraryW(L"combase.dll"), "WindowsGetStringRawBuffer") : RT("WindowsGetStringRawBuffer");
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);           /* (a window's thread, and nothing else has COM) */

    id.arch = 9; id.version = 1ULL << 48;
    id.name = L"Microsoft.X"; id.publisher = L"CN=Microsoft Corporation, O=Microsoft Corporation, L=Redmond, S=Washington, C=US";
    if (family_of) {
        ok(!family_of(&id, &n, fam) && !vx_wcscmp(fam, L"Microsoft.X_8wekyb3d8bbwe") && n == 26, L"family name from the publisher (Microsoft's)", n);
        id.name = L"Claude"; id.publisher = L"CN=\"Anthropic, PBC\", O=\"Anthropic, PBC\", L=San Francisco, S=California, C=US"; n = 80;
        ok(!family_of(&id, &n, fam) && !vx_wcscmp(fam, L"Claude_94vygtma8pxzg"), L"... another", n);
    }
    ok(query(CERT_QUERY_OBJECT_FILE, argv[2], CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED_EMBED, CERT_QUERY_FORMAT_FLAG_ALL, 0, NULL, &content, NULL, &store, &msg, NULL) && content == 10 && store && msg,
       L"who signed the package file: the signature is found", GetLastError());
    if (msg) {
        BYTE *b = NULL;
        PCCERT_CONTEXT c;
        cb = 0;
        CryptMsgGetParam(msg, CMSG_SIGNER_CERT_INFO_PARAM, 0, NULL, &cb); b = HeapAlloc(GetProcessHeap(), 0, cb);
        CryptMsgGetParam(msg, CMSG_SIGNER_CERT_INFO_PARAM, 0, b, &cb);
        c = CertGetSubjectCertificateFromStore(store, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, (CERT_INFO *)b);
        if (c) CertGetNameStringW(c, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, NULL, who, 300);
        ok(!vx_wcscmp(who, L"Test, Maker") || argc > 5, who, 0);
    }
    GetModuleFileNameW(NULL, path, MAX_PATH);
    ok(!query(CERT_QUERY_OBJECT_FILE, path, CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED_EMBED, CERT_QUERY_FORMAT_FLAG_ALL, 0, NULL, &content, NULL, NULL, NULL, NULL), L"... none in an unsigned program", GetLastError());

    hr = activate(S(L"Windows.Management.Deployment.PackageManager"), &x);
    ok(hr == S_OK && x, L"PackageManager", (DWORD)hr);
    if (!x) return 1;
    ((IUnknown *)x)->lpVtbl->QueryInterface(x, &i_mgr, &m); ((IUnknown *)x)->lpVtbl->QueryInterface(x, &i_mgr6, &m6); drop(x);
    ok(m && m6 && ((IUnknown *)m)->lpVtbl->QueryInterface(m, &i_mgr7, &x) == E_NOINTERFACE, L"its interfaces, and no others", 0);
    hr = factory(S(L"Windows.Foundation.Uri"), &i_urif, &uf);
    ok(hr == S_OK && uf, L"Uri's factory", (DWORD)hr);
    if (!uf) return 1;
    wsprintfW(path, L"%s", argv[2]);
    hr = V(uf, 6, HSTR, void **)(uf, S(path), &uri);
    ok(hr == S_OK && uri, L"a Uri from the file's path", (DWORD)hr);
    { void *u2 = NULL; ok(FAILED(V(uf, 6, HSTR, void **)(uf, S(L"no scheme here"), &u2)) && !u2, L"... not from anything", 0); }

    ok(!packages(m, L"Test.Maker_none", full, &ver), L"packages of a name that is not there", 0);
    hr = V(m6, 6, HSTR, void **)(m6, S(L"Test.Maker_none"), &op);
    ok(done(op, hr, said) == (HRESULT)0x80073CF1 && said[0], L"making one that is not there everybody's: not found", 0);

    hr = V(m, 6, void *, void *, DWORD, void **)(m, uri, NULL, 0x40001, &op);
    hr = done(op, hr, said);
    ok(hr == S_OK, said[0] ? said : L"AddPackageAsync: installed", (DWORD)hr);
    if (argc > 5) vx_wcscpyn(fam, argv[5], 80); else vx_wcscpyn(fam, L"Test.Maker_", 80);
    if (argc <= 5) { WCHAR f2[80]; id.name = L"Test.Maker"; id.publisher = L"CN=\"Test, Maker\", O=VistaExt tests, C=US"; n = 80; vx_wcscpyn(fam, L"Test.Maker_1nzsvthxe9vjy", 80); if (family_of) { family_of(&id, &n, f2); ok(!vx_wcscmp(f2, fam), f2, n); } }
    ok(packages(m, fam, full, &ver) == 1 && ver >= 0x10000, full, ver);
    {   /* a file of ours in its folder is gone if it is installed anew */
        DWORD t;
        HANDLE f;
        ExpandEnvironmentStringsW(argc > 5 ? L"%ProgramW6432%\\VistaExt Apps\\Claude\\vxmark.txt" : L"%ProgramW6432%\\VistaExt Apps\\Test.Maker\\vxmark.txt", line, 300);
        f = CreateFileW(line, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        t = GetTickCount(); hr = V(m, 9, void *, void *, void **)(m, uri, NULL, &op); hr = done(op, hr, said); t = GetTickCount() - t;
        ok(hr == S_OK && f != INVALID_HANDLE_VALUE && DeleteFileW(line), L"the same file again: done already; ms", t);
    }
    hr = V(m6, 6, HSTR, void **)(m6, S(fam), &op);
    ok(done(op, hr, said) == S_OK, L"ProvisionPackageForAllUsersAsync: it is", 0);

    /* its program by its package's name */
    {
        HANDLE r, w;
        SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
        STARTUPINFOW si = { sizeof(si) };
        PROCESS_INFORMATION pi;
        char out[600];
        WCHAR wide[600];
        CreatePipe(&r, &w, &sa, 0);
        si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = si.hStdError = w;
        wsprintfW(line, L"cmd.exe /c echo shell:AppsFolder\\%s!%s", fam, argc > 5 ? L"Claude" : L"App");
        cb = 0;
        if (start(NULL, line, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) { WaitForSingleObject(pi.hProcess, 20000); PeekNamedPipe(r, out, 599, &cb, NULL, NULL); }
        out[cb] = 0; MultiByteToWideChar(CP_OEMCP, 0, out, -1, wide, 600);
        for (n = 0; wide[n] && wide[n] != '\r'; n++) ;
        wide[n] = 0;
        ok(wide[0] == '"' && wide[2] == ':' && n > 10 && wide[n - 2] == 'e', wide, n);
    }
    hr = create(&c_act, NULL, CLSCTX_ALL, &i_act, &am);
    ok(hr == S_OK && am, L"ApplicationActivationManager", (DWORD)hr);
    if (am) {
        hr = V(am, 3, LPCWSTR, LPCWSTR, int, DWORD *)(am, L"Nobody_8wekyb3d8bbwe!App", NULL, 0, &pid);
        ok(FAILED(hr) && !pid, L"... a program that is not there", (DWORD)hr);
        drop(am);
    }

    drop(uri); uri = NULL;
    V(uf, 6, HSTR, void **)(uf, S(argv[3]), &uri);
    hr = V(m, 6, void *, void *, DWORD, void **)(m, uri, NULL, 0, &op);
    hr = done(op, hr, said);
    ok(hr == (HRESULT)0x80073CF9 && said[0], said, (DWORD)hr);

    if (argc <= 5) {
        hr = V(m, 8, HSTR, void **)(m, S(full), &op);
        ok(done(op, hr, said) == S_OK, L"RemovePackageAsync", (DWORD)hr);
        ok(!packages(m, fam, line, &ver), L"... and it is gone", 0);
        op = NULL; hr = V(m, 8, HSTR, void **)(m, S(full), &op);
        ok(hr == (HRESULT)0x80073CF1 && !op, L"... it is not there to be removed again", (DWORD)hr);
        drop(uri); uri = NULL;
        V(uf, 6, HSTR, void **)(uf, S(argv[2]), &uri);
        hr = V(m, 6, void *, void *, DWORD, void **)(m, uri, NULL, 0, &op);
        ok(done(op, hr, said) == S_OK && packages(m, fam, full, &ver) == 1, L"installed again after it was removed: really", 0);
        hr = V(m, 8, HSTR, void **)(m, S(full), &op); done(op, hr, said);
        /* as .NET and JavaScript write an address: %C3%A9 is one letter */
        CreateDirectoryW(L"C:\\Jos\u00e9 1", NULL);
        CopyFileW(argv[2], L"C:\\Jos\u00e9 1\\p.msix", FALSE);
        drop(uri); uri = NULL;
        V(uf, 6, HSTR, void **)(uf, S(L"file:///C:/Jos%C3%A9%201/p.msix"), &uri);
        hr = V(m, 6, void *, void *, DWORD, void **)(m, uri, NULL, 0, &op);
        ok(done(op, hr, said) == S_OK && packages(m, fam, full, &ver) == 1, L"from a folder with an accent in its name", 0);
        hr = V(m, 8, HSTR, void **)(m, S(full), &op); done(op, hr, said);
    }
    drop(m); drop(m6);
    con_print(L"%d failed\r\n", g_bad);
    return g_bad != 0;
}
