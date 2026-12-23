/* curltest.c - a program's own libcurl.dll (Schannel) from here: curltest.exe <url> ...
 * Prints curl's log and the result of each. The programs that bring libcurl (OBS Studio ...) load
 * secur32.dll at run time and take its functions from InitSecurityInterface.
 * With VistaExt's secvx.dll (Vista's build) beside it, libcurl gets that one's functions, as vxload
 * does it: the same connection under Wine (run.sh). */
#define SECURITY_WIN32
#include <windows.h>
#include <sspi.h>
#include <schannel.h>
typedef int (*setopt_fn)(void *, int, ...);
static void put(const char *s, DWORD n) { DWORD w; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, NULL); }
static void say(const char *s) { put(s, lstrlenA(s)); }
static int dbg(void *h, int type, char *d, size_t n, void *u) { if (type == 0) { put("  ", 2); put(d, (DWORD)n); } return 0; }
static size_t body(char *d, size_t a, size_t b, void *u) { *(size_t *)u += a * b; return a * b; }

/* ---- secvx.dll in the place of secur32.dll's functions (src/vxload/tls.c) */
static const void *const *g_mine;
static const char *const g_names[] = {
#define SEC_FN(name, ret, params, args) #name,
#include "../../src/secvx/secur32.inc"
#undef SEC_FN
};
static FARPROC WINAPI gpa(HMODULE m, const char *n)
{
    int i;
    if ((ULONG_PTR)n > 0xFFFF && m == GetModuleHandleA("secur32.dll"))
        for (i = 0; i < sizeof(g_names) / sizeof(g_names[0]); i++) if (!lstrcmpA(n, g_names[i])) return (FARPROC)g_mine[i];
    return GetProcAddress(m, n);
}
static void take_secvx(HMODULE curl)
{
    HMODULE v = LoadLibraryA("secvx.dll"), s = LoadLibraryA("secur32.dll"); int i;
    static void *real[sizeof(g_names) / sizeof(g_names[0])];
    const void *const *(WINAPI *init)(void *const *);
    BYTE *b = (BYTE *)curl; IMAGE_NT_HEADERS *nt = (void *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew); IMAGE_IMPORT_DESCRIPTOR *d; DWORD old;
    if (!v) return;
    for (i = 0; i < sizeof(g_names) / sizeof(g_names[0]); i++) real[i] = (void *)GetProcAddress(s, g_names[i]);
    init = (void *)GetProcAddress(v, "VxSecInit"); g_mine = init(real);
    for (d = (void *)(b + nt->OptionalHeader.DataDirectory[1].VirtualAddress); d->Name; d++) {
        IMAGE_THUNK_DATA *t = (void *)(b + d->FirstThunk);
        for (; t->u1.Function; t++) if (t->u1.Function == (ULONG_PTR)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetProcAddress")) {
            VirtualProtect(t, sizeof(*t), PAGE_READWRITE, &old); t->u1.Function = (ULONG_PTR)gpa; say("TLS by secvx.dll\r\n");
        }
    }
}
void mainCRTStartup(void)
{
    HMODULE m = LoadLibraryA("libcurl.dll");
    int argc, i, bad = 0, insecure = 0; char line[1200], a[900]; WCHAR **v = CommandLineToArgvW(GetCommandLineW(), &argc);
    void *(*init)(void); int (*perform)(void *); const char *(*err)(int); void (*done)(void *); setopt_fn set; int (*info)(void *, int, ...);
    if (!m) { wsprintfA(line, "libcurl.dll does not load: %u\r\n", GetLastError()); say(line); ExitProcess(9); }
    take_secvx(m);
    init = (void *)GetProcAddress(m, "curl_easy_init"); perform = (void *)GetProcAddress(m, "curl_easy_perform");
    err = (void *)GetProcAddress(m, "curl_easy_strerror"); done = (void *)GetProcAddress(m, "curl_easy_cleanup");
    set = (setopt_fn)(void *)GetProcAddress(m, "curl_easy_setopt"); info = (void *)GetProcAddress(m, "curl_easy_getinfo");
    for (i = 1; i < argc; i++) {
        void *h; int r; long code = 0; size_t got = 0;
        if (!lstrcmpW(v[i], L"/insecure")) { insecure = 1; continue; }
        h = init();
        WideCharToMultiByte(CP_ACP, 0, v[i], -1, a, sizeof(a), NULL, NULL);
        set(h, 10002, a); set(h, 41, 1L); set(h, 20094, dbg);           /* URL, VERBOSE, DEBUGFUNCTION */
        set(h, 20011, body); set(h, 10001, &got); set(h, 13, 30L);      /* WRITEFUNCTION, WRITEDATA, TIMEOUT */
        set(h, 216, 8L); set(h, 52, 1L);                                /* SSL_OPTIONS: REVOKE_BEST_EFFORT (as OBS); FOLLOWLOCATION */
        if (insecure) { set(h, 64, 0L); set(h, 81, 0L); }               /* SSL_VERIFYPEER, SSL_VERIFYHOST */
        r = perform(h);
        info(h, 0x200002, &code);
        wsprintfA(line, "%s: %s: %s, HTTP %d, %u bytes\r\n", r ? "FAIL" : "PASS", a, err(r), code, (UINT)got); say(line);
        if (r) bad++;
        done(h);
    }
    ExitProcess(bad);
}
