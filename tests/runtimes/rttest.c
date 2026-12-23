/* rttest [/load | /version] - a program built "with a newer Visual C++": it imports
 * msvcp140_atomic_wait.dll (and on x64 vcruntime140_1.dll), which Vista's
 * VS 2017 runtime does not have.
 *   (no argument)  calls __std_parallel_algorithms_hw_threads(); exit 0 if it
 *                  says one or more
 *   /load          LoadLibraryW("msvcp140_codecvt_ids.dll"), through VistaExt's
 *                  kernel32 stand-in (kernelvx.dll's LoadLibraryW, as a program
 *                  VistaExt runs calls it); exit 0 if the module loaded is VistaExt's copy
 *                  (mscpcvvx.dll), 1 otherwise; prints the file loaded
 *   /version       the file version of msvcp140.dll, asked by name as OBS Studio
 *                  does before anything else (libobs/util/platform-windows.c,
 *                  get_dll_ver: version.dll's functions by GetProcAddress; it wants 14.40 or
 *                  newer): the W, A, Ex and full-path ways must all say what
 *                  the copy (mscpvx.dll) says, with a size that fits; exit 0 if so,
 *                  also that shell32.dll's version is still its own */
#include <windows.h>

unsigned int __stdcall __std_parallel_algorithms_hw_threads(void);
#ifdef _WIN64
void __CxxFrameHandler4(void);
void *volatile g_keep = (void *)__CxxFrameHandler4;      /* imported, never called */
#endif
typedef HMODULE (WINAPI *llw_fn)(LPCWSTR);

static void say(const char *s)
{
    DWORD n = 0;
    while (s[n]) n++;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &n, NULL);
}

typedef DWORD (WINAPI *szw_fn)(LPCWSTR, LPDWORD);
typedef DWORD (WINAPI *sza_fn)(LPCSTR, LPDWORD);
typedef DWORD (WINAPI *szxw_fn)(DWORD, LPCWSTR, LPDWORD);
typedef DWORD (WINAPI *szxa_fn)(DWORD, LPCSTR, LPDWORD);
typedef BOOL (WINAPI *giw_fn)(LPCWSTR, DWORD, DWORD, LPVOID);
typedef BOOL (WINAPI *gia_fn)(LPCSTR, DWORD, DWORD, LPVOID);
typedef BOOL (WINAPI *gixw_fn)(DWORD, LPCWSTR, DWORD, DWORD, LPVOID);
typedef BOOL (WINAPI *gixa_fn)(DWORD, LPCSTR, DWORD, DWORD, LPVOID);
typedef BOOL (WINAPI *vqv_fn)(LPCVOID, LPCWSTR, LPVOID *, PUINT);

/* the version of <name>, with version.dll's functions as <gpa> finds them (kernel32's
 * GetProcAddress, or VistaExt's, which a program it runs calls); how: 0 W, 1 A, 2 ExW, 3 ExA */
typedef FARPROC (WINAPI *gpa_fn)(HMODULE, LPCSTR);
static BOOL version_of(gpa_fn gpa, HMODULE m, const WCHAR *name, int how, VS_FIXEDFILEINFO *out)
{
    static BYTE d[65536];
    char a[MAX_PATH];
    DWORD h, n = 0;
    BOOL ok = FALSE;
    VS_FIXEDFILEINFO *f = NULL;
    UINT len = 0;
    vqv_fn q = (vqv_fn)(void *)gpa(m, "VerQueryValueW");
    WideCharToMultiByte(CP_ACP, 0, name, -1, a, MAX_PATH, NULL, NULL);
    if (how == 0) n = ((szw_fn)(void *)gpa(m, "GetFileVersionInfoSizeW"))(name, &h);
    if (how == 1) n = ((sza_fn)(void *)gpa(m, "GetFileVersionInfoSizeA"))(a, &h);
    if (how == 2) n = ((szxw_fn)(void *)gpa(m, "GetFileVersionInfoSizeExW"))(0, name, &h);
    if (how == 3) n = ((szxa_fn)(void *)gpa(m, "GetFileVersionInfoSizeExA"))(0, a, &h);
    if (!n || n > sizeof(d)) return FALSE;
    if (how == 0) ok = ((giw_fn)(void *)gpa(m, "GetFileVersionInfoW"))(name, 0, n, d);
    if (how == 1) ok = ((gia_fn)(void *)gpa(m, "GetFileVersionInfoA"))(a, 0, n, d);
    if (how == 2) ok = ((gixw_fn)(void *)gpa(m, "GetFileVersionInfoExW"))(0, name, 0, n, d);
    if (how == 3) ok = ((gixa_fn)(void *)gpa(m, "GetFileVersionInfoExA"))(0, a, 0, n, d);
    if (!ok || !q(d, L"\\", (LPVOID *)&f, &len) || !f) return FALSE;
    *out = *f;
    return TRUE;
}

static int version_mode(void)
{
    HMODULE kvx = LoadLibraryW(L"kernelvx.dll"), win = LoadLibraryW(L"version.dll");
    gpa_fn vx = kvx ? (gpa_fn)(void *)GetProcAddress(kvx, "GetProcAddress") : NULL;
    VS_FIXEDFILEINFO copy, got;
    WCHAR full[MAX_PATH];
    char line[160];
    int how, bad = 0;
    if (!vx || !win || !version_of(GetProcAddress, win, L"mscpvx.dll", 0, &copy)) { say("no kernelvx.dll, or no copy\r\n"); return 2; }
    GetSystemDirectoryW(full, MAX_PATH);
    lstrcatW(full, L"\\MSVCP140.dll");
    for (how = 0; how < 8; how++) {
        const WCHAR *name = how < 4 ? L"msvcp140.dll" : full;
        BOOL ok = version_of(vx, win, name, how & 3, &got);
        wsprintfA(line, "%ls, way %d: %u.%u.%u\r\n", name, how & 3, ok ? HIWORD(got.dwFileVersionMS) : 0,
                  ok ? LOWORD(got.dwFileVersionMS) : 0, ok ? HIWORD(got.dwFileVersionLS) : 0);
        say(line);
        bad += !ok || got.dwFileVersionMS != copy.dwFileVersionMS || got.dwFileVersionLS != copy.dwFileVersionLS;
    }
    if (!version_of(GetProcAddress, win, L"shell32.dll", 0, &copy) || !version_of(vx, win, L"shell32.dll", 0, &got) ||
        got.dwFileVersionMS != copy.dwFileVersionMS || got.dwFileVersionLS != copy.dwFileVersionLS) { say("shell32.dll changed\r\n"); bad++; }
    return bad ? 1 : 0;
}

void start(void)
{
    WCHAR *c = GetCommandLineW(), file[MAX_PATH];
    char line[MAX_PATH + 16];
    unsigned n;
    HMODULE m, kvx;
    llw_fn llw;
    int i;
    for (; *c; c++) if (c[0] == '/' && (c[1] == 'l' || c[1] == 'v')) break;
    if (*c && c[1] == 'v') ExitProcess(version_mode());
    if (!*c) {
        n = __std_parallel_algorithms_hw_threads();
        wsprintfA(line, "hardware threads: %u\r\n", n);
        say(line);
        ExitProcess(n ? 0 : 1);
    }
    if (!(kvx = LoadLibraryW(L"kernelvx.dll")) || !(llw = (llw_fn)(void *)GetProcAddress(kvx, "LoadLibraryW"))) {
        say("kernelvx.dll not found\r\n");
        ExitProcess(2);
    }
    m = llw(L"msvcp140_codecvt_ids.dll");
    if (!m || !GetModuleFileNameW(m, file, MAX_PATH)) { say("not loaded\r\n"); ExitProcess(1); }
    wsprintfA(line, "loaded: %ls\r\n", file);
    say(line);
    for (i = lstrlenW(file); i > 0 && file[i - 1] != '\\'; i--) ;
    ExitProcess(lstrcmpiW(file + i, L"mscpcvvx.dll") ? 1 : 0);
}
