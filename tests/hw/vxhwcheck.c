/* vxhwcheck - the helper of the hardware test kit (tests/hw/RUN-TESTS.cmd).
 * What a batch file cannot do well on Vista, 7 and 8, each a command:
 *   stamp                        date and time for a folder name (2026-12-21_1405)
 *   updates                      the Windows updates VistaExt needs that are missing
 *                                (common/prereq.h, as the VistaExt window lists them)
 *   dlls [name ...]              which DLLs modern programs look for are here, with versions
 *   files <manifest> <prefix>|<dir>[|<dir>...] ...
 *                                VistaExt's files compared with the kit's list
 *                                ("<sha256> <size> <path>" lines), each looked
 *                                for in the folders its rule names; exit: how many differ
 *   app <seconds> <program> [arguments]
 *                                start a program, watch it, close it again
 *                                exit 0 running or ended well, 1 ended with an error,
 *                                2 crashed, 3 did not start
 *   stats                        VistaExt's running programs: memory, handles, threads
 *   awake <seconds> <file>       keep the PC from sleeping while <file> is there
 *   minutes                      minutes since 2000-01-01 (UTC), for the batch
 *                                file's arithmetic (set /a): how long it has run
 * Everything goes to standard output, for the results folder. */
#define _WIN32_WINNT 0x0600
#include <windows.h>
#include <tlhelp32.h>
/* psapi.dll's GetProcessMemoryInfo: the kit runs on a plain Vista, without
 * VistaExt, and kernel32 has it (K32GetProcessMemoryInfo) only from Windows 7 */
#define PSAPI_VERSION 1
#include <psapi.h>
#include <bcrypt.h>
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include "../../src/common/prereq.h"

/* (not in Wine's headers; kernel32 and psapi have them since XP SP1) */
BOOL WINAPI GetProcessHandleCount(HANDLE, PDWORD);
typedef struct {
    DWORD cb, PageFaultCount;
    SIZE_T PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage,
           QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage, PrivateUsage;
} PROCESS_MEMORY_COUNTERS_EX;

static WCHAR g_buf[32768];

static DWORD num(const WCHAR *s)
{
    DWORD n = 0;
    while (*s >= '0' && *s <= '9') n = n * 10 + (DWORD)(*s++ - '0');
    return n;
}

static BOOL same64(const char *a, const char *b)
{
    int i;
    for (i = 0; i < 64; i++) if (a[i] != b[i]) return FALSE;
    return TRUE;
}

static void out(const WCHAR *fmt, ...)
{
    WCHAR line[2048];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfW(line, fmt, ap);
    va_end(ap);
    con_write(line);
}

static void now(WCHAR *t)
{
    SYSTEMTIME s;
    GetLocalTime(&s);
    wsprintfW(t, L"%02u:%02u:%02u", s.wHour, s.wMinute, s.wSecond);
}

/* ---- updates -------------------------------------------------------------- */
static int cmd_updates(void)
{
    int n = prereq_list(g_buf, sizeof(g_buf) / sizeof(g_buf[0]), FALSE);
    WCHAR *p = g_buf, *e;
    BOOL first = TRUE;
    if (!n) { out(L"No updates VistaExt needs are missing.\r\n"); return 0; }
    /* paragraphs: the first line is what it is */
    while (*p) {
        for (e = p; *e && *e != '\n'; e++) ;
        if (e == p) { first = TRUE; p++; continue; }
        out(first ? L"MISSING %.*s\r\n" : L"    %.*s\r\n", (int)(e - p), p);
        first = FALSE;
        p = *e ? e + 1 : e;
    }
    return n;
}

/* ---- dlls ----------------------------------------------------------------- */
static const WCHAR *const g_dlls[] = {
    L"ntdll", L"kernel32", L"kernelbase", L"user32", L"gdi32", L"advapi32", L"shell32", L"shlwapi", L"ole32", L"oleaut32",
    L"combase", L"shcore", L"version", L"dbghelp", L"userenv", L"powrprof", L"wtsapi32", L"setupapi", L"cfgmgr32",
    L"bcrypt", L"bcryptprimitives", L"ncrypt", L"crypt32", L"secur32", L"sspicli", L"schannel", L"winhttp", L"wininet",
    L"ws2_32", L"iphlpapi", L"dnsapi", L"urlmon", L"dwmapi", L"uxtheme", L"comctl32", L"windowscodecs", L"propsys",
    L"uiautomationcore", L"d3d9", L"d3d10", L"d3d10_1", L"d3d11", L"d3d12", L"dxgi", L"d2d1", L"dwrite", L"dcomp",
    L"d3dcompiler_43", L"d3dcompiler_46", L"d3dcompiler_47", L"opengl32", L"vulkan-1", L"xinput1_3", L"xinput1_4",
    L"xinput9_1_0", L"xaudio2_7", L"xaudio2_8", L"xaudio2_9", L"mmdevapi", L"audioses", L"winmm", L"ksuser",
    L"mfplat", L"mf", L"mfreadwrite", L"evr", L"msmpeg2vdec", L"ucrtbase", L"msvcrt", L"vcruntime140", L"vcruntime140_1",
    L"msvcp140", L"msvcp140_1", L"msvcp140_2", L"msvcp140_atomic_wait", L"concrt140", L"vcomp140", L"mscoree", L"msi",
    L"api-ms-win-crt-runtime-l1-1-0", L"api-ms-win-core-synch-l1-2-0", L"api-ms-win-core-path-l1-1-0",
    L"api-ms-win-core-winrt-l1-1-0", L"api-ms-win-shcore-scaling-l1-1-1",
    /* VistaExt's copies of Microsoft's newest runtime (vxctl runtimes) */
    L"vcrtvx", L"vcrt1vx", L"vcrtthvx", L"mscpvx", L"mscp1vx", L"mscp2vx", L"mscpawvx", L"mscpcvvx", L"concrtvx",
    L"vccorvx", L"vcompvx", L"d3dcvx",
};

static BOOL file_version(const WCHAR *path, WCHAR *ver)
{
    DWORD h, n = GetFileVersionInfoSizeW(path, &h);
    VS_FIXEDFILEINFO *fi;
    UINT len;
    void *b;
    ver[0] = 0;
    if (!n || !(b = HeapAlloc(GetProcessHeap(), 0, n))) return FALSE;
    if (GetFileVersionInfoW(path, 0, n, b) && VerQueryValueW(b, L"\\", (void **)&fi, &len) && len >= sizeof(*fi))
        wsprintfW(ver, L"%u.%u.%u.%u", HIWORD(fi->dwFileVersionMS), LOWORD(fi->dwFileVersionMS),
                  HIWORD(fi->dwFileVersionLS), LOWORD(fi->dwFileVersionLS));
    HeapFree(GetProcessHeap(), 0, b);
    return ver[0] != 0;
}

static void dll_line(const WCHAR *dir, const WCHAR *name)
{
    WCHAR path[MAX_PATH], file[80], ver[64];
    WIN32_FILE_ATTRIBUTE_DATA a;
    SIZE_T n = vx_wcslen(name);
    wsprintfW(file, n > 4 && !vx_wcsicmp(name + n - 4, L".dll") ? L"%s" : L"%s.dll", name);
    wsprintfW(path, L"%s\\%s", dir, file);
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a)) { out(L"  %-38s absent\r\n", file); return; }
    file_version(path, ver);
    out(L"  %-38s present  %-18s %u bytes\r\n", file, ver[0] ? ver : L"(no version)", a.nFileSizeLow);
}

static int cmd_dlls(int argc, WCHAR **argv)
{
    WCHAR win[MAX_PATH], dir[MAX_PATH];
    const WCHAR *sub[2] = { L"System32", L"SysWOW64" };
    int s, i;
    GetWindowsDirectoryW(win, MAX_PATH);
    for (s = 0; s < 2; s++) {
        wsprintfW(dir, L"%s\\%s", win, sub[s]);
        if (GetFileAttributesW(dir) == INVALID_FILE_ATTRIBUTES) continue;
        out(L"%s:\r\n", dir);
        for (i = 0; i < (int)(sizeof(g_dlls) / sizeof(g_dlls[0])); i++) dll_line(dir, g_dlls[i]);
        for (i = 0; i < argc; i++) dll_line(dir, argv[i]);
    }
    return 0;
}

/* ---- files ---------------------------------------------------------------- */
static BOOL sha256_of(const WCHAR *path, char *hex, DWORD *size)
{
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_HASH_HANDLE hh = NULL;
    static BYTE chunk[65536];
    static BYTE obj[4096];                  /* Vista makes none itself (Windows 7 does): it needs 286 bytes or so */
    BYTE digest[32];
    DWORD got, i;
    BOOL ok = FALSE;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    *size = GetFileSize(f, NULL);
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) >= 0 && BCryptCreateHash(alg, &hh, obj, sizeof(obj), NULL, 0, 0) >= 0) {
        while (ReadFile(f, chunk, sizeof(chunk), &got, NULL) && got) BCryptHashData(hh, chunk, got, 0);
        if (BCryptFinishHash(hh, digest, 32, 0) >= 0) {
            for (i = 0; i < 32; i++) { hex[2 * i] = "0123456789abcdef"[digest[i] >> 4]; hex[2 * i + 1] = "0123456789abcdef"[digest[i] & 15]; }
            hex[64] = 0;
            ok = TRUE;
        }
    }
    if (hh) BCryptDestroyHash(hh);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(f);
    return ok;
}

/* rules: "<prefix>|<dir>|<dir>..."; the kit's file "<prefix><name>" belongs in
 * one of those folders (by its name). Prefix "." is for files of the kit's
 * top folder. A file no rule names is another Windows' build: left out. */
static const WCHAR *rule_for(const WCHAR *rel, int nrules, WCHAR **rules)
{
    int r;
    for (r = 0; r < nrules; r++) {
        const WCHAR *bar = rules[r];
        SIZE_T n;
        while (*bar && *bar != '|') bar++;
        n = (SIZE_T)(bar - rules[r]);
        if (n == 1 && rules[r][0] == '.') {
            const WCHAR *c;
            for (c = rel; *c && *c != '\\'; c++) ;
            if (!*c) return bar;
        } else if (n && !vx_wcsnicmp(rel, rules[r], n)) {
            const WCHAR *c;
            for (c = rel + n; *c && *c != '\\'; c++) ;
            if (!*c) return bar;        /* (not in a folder below the prefix) */
        }
    }
    return NULL;
}

static int cmd_files(int argc, WCHAR **argv)
{
    HANDLE f;
    DWORD size, got;
    char *text, *p, *e;
    int differ = 0, ok = 0, notfound = 0, skipped = 0;
    if (argc < 2) { out(L"files <manifest> <prefix>|<dir>[|<dir>...] ...\r\n"); return -1; }
    f = CreateFileW(argv[0], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) { out(L"cannot read %s\r\n", argv[0]); return -1; }
    size = GetFileSize(f, NULL);
    text = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size + 1);
    if (!text || !ReadFile(f, text, size, &got, NULL)) { CloseHandle(f); return -1; }
    CloseHandle(f);
    for (p = text; *p; p = *e ? e + 1 : e) {
        char want[65], have[65];
        WCHAR rel[MAX_PATH], path[MAX_PATH * 2], first[MAX_PATH * 2] = L"";
        const WCHAR *base, *d, *de;
        DWORD wsize = 0, hsize = 0, firstsize = 0;
        char *q;
        BOOL found = FALSE, same = FALSE;
        for (e = p; *e && *e != '\n'; e++) ;
        if (e - p < 68) continue;
        vx_memcpy(want, p, 64); want[64] = 0;
        for (q = p + 65; q < e && *q >= '0' && *q <= '9'; q++) wsize = wsize * 10 + (DWORD)(*q - '0');
        if (q >= e) continue;
        q++;
        got = MultiByteToWideChar(CP_UTF8, 0, q, (int)(e - q - (e[-1] == '\r')), rel, MAX_PATH - 1);
        rel[got] = 0;
        for (base = rel + vx_wcslen(rel); base > rel && base[-1] != '\\'; base--) ;
        if (!(d = rule_for(rel, argc - 1, argv + 1))) { skipped++; continue; }
        /* each of its places: the same file in any of them is enough */
        while (*d == '|' && !same) {
            d++;
            for (de = d; *de && *de != '|'; de++) ;
            wsprintfW(path, L"%.*s\\%s", (int)(de - d), d, base);
            d = de;
            if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) continue;
            if (!sha256_of(path, have, &hsize)) continue;
            if (!found) { vx_wcscpyn(first, path, MAX_PATH * 2); firstsize = hsize; }
            found = TRUE;
            if (hsize == wsize && same64(have, want)) same = TRUE;
        }
        if (same) { out(L"OK        %s  (%s)\r\n", rel, path); ok++; }
        else if (found) { out(L"DIFFERENT %s  (%s, %u bytes, kit has %u)\r\n", rel, first, firstsize, wsize); differ++; }
        else { out(L"NOTFOUND  %s\r\n", rel); notfound++; }
    }
    out(L"SUMMARY %d OK, %d different, %d not found, %d skipped\r\n", ok, differ, notfound, skipped);
    return differ;
}

/* ---- app ------------------------------------------------------------------ */
#define MAXP 64
typedef struct { DWORD pid[MAXP]; int n; int windows; WCHAR title[160]; } family;

static void grow_family(family *f)
{
    PROCESSENTRY32W e;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    BOOL more = TRUE;
    int i, j;
    if (s == INVALID_HANDLE_VALUE) return;
    while (more) {          /* until nothing new: grandchildren too */
        more = FALSE;
        e.dwSize = sizeof(e);
        if (Process32FirstW(s, &e))
            do {
                for (i = 0; i < f->n && f->pid[i] != e.th32ParentProcessID; i++) ;
                for (j = 0; j < f->n && f->pid[j] != e.th32ProcessID; j++) ;
                if (i < f->n && j == f->n && f->n < MAXP && e.th32ProcessID) {
                    f->pid[f->n++] = e.th32ProcessID;
                    out(L"  it started %s (pid %u)\r\n", e.szExeFile, e.th32ProcessID);
                    more = TRUE;
                }
            } while (Process32NextW(s, &e));
    }
    CloseHandle(s);
}

static BOOL in_family(const family *f, DWORD pid)
{
    int i;
    for (i = 0; i < f->n; i++) if (f->pid[i] == pid) return TRUE;
    return FALSE;
}

static BOOL CALLBACK count_window(HWND w, LPARAM l)
{
    family *f = (family *)l;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (!IsWindowVisible(w) || !in_family(f, pid)) return TRUE;
    if (!f->windows++) GetWindowTextW(w, f->title, 160);
    return TRUE;
}

static BOOL CALLBACK close_window(HWND w, LPARAM l)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (IsWindowVisible(w) && in_family((const family *)l, pid)) PostMessageW(w, WM_CLOSE, 0, 0);
    return TRUE;
}

static void sample(HANDLE h, family *f, DWORD t, DWORD *peak)
{
    PROCESS_MEMORY_COUNTERS m;
    DWORD handles = 0;
    m.cb = sizeof(m);
    m.WorkingSetSize = 0;
    GetProcessMemoryInfo(h, &m, sizeof(m));
    GetProcessHandleCount(h, &handles);
    grow_family(f);
    f->windows = 0;
    f->title[0] = 0;
    EnumWindows(count_window, (LPARAM)f);
    if (m.WorkingSetSize / 1024 > *peak) *peak = (DWORD)(m.WorkingSetSize / 1024);
    out(L"  after %us: running, %d visible window(s)%s%s%s, working set %u KB, handles %u, processes %d\r\n", t, f->windows,
        f->title[0] ? L" (\"" : L"", f->title, f->title[0] ? L"\")" : L"", (DWORD)(m.WorkingSetSize / 1024), handles, f->n);
}

static void end_family(family *f, const WCHAR *why)
{
    int i, left = 0;
    EnumWindows(close_window, (LPARAM)f);
    for (i = 0; i < f->n; i++) {
        HANDLE p = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, f->pid[i]);
        if (!p) continue;
        if (WaitForSingleObject(p, i ? 3000 : 10000) == WAIT_TIMEOUT) { TerminateProcess(p, 1); left++; }
        CloseHandle(p);
    }
    out(left ? L"  %s: asked to close; %d process(es) did not within 10 s and were ended\r\n" : L"  %s: closed\r\n", why, left);
}

static int cmd_app(int argc, WCHAR **argv)
{
    WCHAR cmd[4096], dir[MAX_PATH], t[16];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    family f;
    DWORD secs, i, code = 0, peak = 0, start;
    int a;
    if (argc < 2) { out(L"app <seconds> <program> [arguments]\r\n"); return 3; }
    secs = (DWORD)num(argv[0]);
    wsprintfW(cmd, L"\"%s\"", argv[1]);
    for (a = 2; a < argc; a++) { vx_wcscatn(cmd, L" ", 4096); vx_wcscatn(cmd, argv[a], 4096); }
    vx_wcscpyn(dir, argv[1], MAX_PATH);
    for (i = (DWORD)vx_wcslen(dir); i && dir[i - 1] != '\\'; i--) ;
    if (i) dir[i - 1] = 0;
    now(t);
    out(L"APP %s\r\n  %s started\r\n", cmd, t);
    vx_memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, i ? dir : NULL, &si, &pi)) {
        out(L"RESULT NOSTART error %u\r\n", GetLastError());
        return 3;
    }
    CloseHandle(pi.hThread);
    vx_memset(&f, 0, sizeof(f));
    f.pid[f.n++] = pi.dwProcessId;
    start = GetTickCount();
    for (i = 1; i <= secs; i++) {
        if (WaitForSingleObject(pi.hProcess, 1000) == WAIT_OBJECT_0) break;
        if (i <= 5 || i % 5 == 0 || i == secs) sample(pi.hProcess, &f, i, &peak);
    }
    if (WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT) {
        out(L"RESULT RUNNING after %u s (peak working set %u KB)\r\n", secs, peak);
        end_family(&f, L"at the end of the watch");
        CloseHandle(pi.hProcess);
        return 0;
    }
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    grow_family(&f);
    a = code >= 0xC0000000u && code != 0xC000013Au;
    if (a) out(L"RESULT CRASHED %08X after %u ms\r\n", code, GetTickCount() - start);
    else out(L"RESULT EXITED %u after %u ms%s\r\n", code, GetTickCount() - start, f.n > 1 ? L" (it started other programs)" : L"");
    if (f.n > 1) end_family(&f, L"what it started");
    return a ? 2 : code ? 1 : 0;
}

/* ---- stats ---------------------------------------------------------------- */
static int cmd_stats(void)
{
    PROCESSENTRY32W e;
    WCHAR t[16];
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    int n = 0;
    if (s == INVALID_HANDLE_VALUE) return 1;
    now(t);
    e.dwSize = sizeof(e);
    if (Process32FirstW(s, &e))
        do {
            PROCESS_MEMORY_COUNTERS_EX m;
            DWORD handles = 0;
            HANDLE p;
            if (vx_wcsnicmp(e.szExeFile, L"vx", 2) && vx_wcsicmp(e.szExeFile, L"msifix.exe") && vx_wcsnicmp(e.szExeFile, L"VistaExt", 8))
                continue;
            if (!vx_wcsicmp(e.szExeFile, L"vxhwcheck.exe")) continue;
            vx_memset(&m, 0, sizeof(m));
            m.cb = sizeof(m);
            p = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, e.th32ProcessID);
            if (!p) p = OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, e.th32ProcessID);
            if (p) {
                GetProcessMemoryInfo(p, (PROCESS_MEMORY_COUNTERS *)&m, sizeof(m));
                GetProcessHandleCount(p, &handles);
                CloseHandle(p);
            }
            out(L"%s %s pid %u ws %u KB private %u KB handles %u threads %u\r\n", t, e.szExeFile, e.th32ProcessID,
                (DWORD)(m.WorkingSetSize / 1024), (DWORD)(m.PrivateUsage / 1024), handles, e.cntThreads);
            n++;
        } while (Process32NextW(s, &e));
    CloseHandle(s);
    if (!n) out(L"%s no VistaExt program is running\r\n", t);
    return 0;
}

/* ---- awake ---------------------------------------------------------------- */
static int cmd_awake(int argc, WCHAR **argv)
{
    DWORD secs = argc > 0 ? (DWORD)num(argv[0]) : 0, i;
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
    for (i = 0; i < secs; i += 5) {
        if (argc > 1 && GetFileAttributesW(argv[1]) == INVALID_FILE_ATTRIBUTES) break;
        Sleep(5000);
    }
    SetThreadExecutionState(ES_CONTINUOUS);
    return 0;
}

int wmain(int argc, WCHAR **argv)
{
    WCHAR t[32];
    SYSTEMTIME s;
    if (argc < 2) {
        out(L"vxhwcheck stamp | updates | dlls [name ...] | files <manifest> <prefix>|<dir>... | app <seconds> <program> [args] | stats | awake <seconds> <file> | minutes\r\n");
        return -1;
    }
    if (!vx_wcsicmp(argv[1], L"stamp")) {
        GetLocalTime(&s);
        wsprintfW(t, L"%04u-%02u-%02u_%02u%02u\r\n", s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute);
        out(L"%s", t);
        return 0;
    }
    if (!vx_wcsicmp(argv[1], L"minutes")) {
        FILETIME ft;
        ULARGE_INTEGER u;
        GetSystemTimeAsFileTime(&ft);
        u.LowPart = ft.dwLowDateTime;
        u.HighPart = ft.dwHighDateTime;
        /* 2000-01-01 is 125911584000000000 in FILETIME units */
        out(L"%u\r\n", (DWORD)((u.QuadPart - 125911584000000000ULL) / 600000000ULL));
        return 0;
    }
    if (!vx_wcsicmp(argv[1], L"updates")) return cmd_updates();
    if (!vx_wcsicmp(argv[1], L"dlls")) return cmd_dlls(argc - 2, argv + 2);
    if (!vx_wcsicmp(argv[1], L"files")) return cmd_files(argc - 2, argv + 2);
    if (!vx_wcsicmp(argv[1], L"app")) return cmd_app(argc - 2, argv + 2);
    if (!vx_wcsicmp(argv[1], L"stats")) return cmd_stats();
    if (!vx_wcsicmp(argv[1], L"awake")) return cmd_awake(argc - 2, argv + 2);
    out(L"unknown command %s\r\n", argv[1]);
    return -1;
}
