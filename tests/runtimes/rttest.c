/* rttest [/load] - a program built "with a newer Visual C++": it imports
 * msvcp140_atomic_wait.dll (and on x64 vcruntime140_1.dll), which Vista's
 * VS 2017 runtime does not have.
 *   (no argument)  calls __std_parallel_algorithms_hw_threads(); exit 0 if it
 *                  says one or more
 *   /load          LoadLibraryW("msvcp140_codecvt_ids.dll"), through VistaExt's
 *                  kernel32 stand-in (kernelvx.dll's LoadLibraryW, as a program
 *                  VistaExt runs calls it); exit 0 if the module loaded is VistaExt's copy
 *                  (mscpcvvx.dll), 1 otherwise; prints the file loaded */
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

void start(void)
{
    WCHAR *c = GetCommandLineW(), file[MAX_PATH];
    char line[MAX_PATH + 16];
    unsigned n;
    HMODULE m, kvx;
    llw_fn llw;
    int i;
    for (; *c; c++) if (c[0] == '/' && c[1] == 'l') break;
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
