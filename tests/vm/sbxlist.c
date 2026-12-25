/* sbxlist.c - are a program's children really in a sandbox, and how do they do?
 * (tests/vm/cases/sandbox*.cmd, gecko.cmd). Nothing is changed.
 *
 *   sbxlist <part of the path> [/brief]
 *   sbxlist /map <process number>       where its private memory is: the ten largest pieces, and sums
 *
 * One line for each process whose program's path has that part (or whose file name is it):
 *   pid, parent, kind (--type= and --utility-sub-type=, Gecko's kind; "browser": none),
 *   box=<yes|part|no>  integrity  restricting SIDs  the user denied?  in a job?  its own desktop?
 *   private memory in KB, handles, GDI and user objects, threads, CPU seconds, NOSANDBOX if its
 *   command line switches the sandbox off
 * "yes": integrity low or untrusted, a restricted token and a job. "part": some of them.
 * Last line: "sandboxed: <n> of <children>"; exit code <n>; 200 on an error. */
#include <windows.h>
#include <winternl.h>
#include <tlhelp32.h>
#define PSAPI_VERSION 1                    /* Vista has these in psapi.dll only */
#include <psapi.h>

/* (not in Wine's headers) */
typedef struct {
    DWORD cb, faults;
    SIZE_T peak_ws, ws, peak_paged, paged, peak_np, np, pagefile, peak_pagefile, PrivateUsage;
} counters_ex;
WINBASEAPI BOOL WINAPI GetProcessHandleCount(HANDLE, PDWORD);
WINUSERAPI DWORD WINAPI GetGuiResources(HANDLE, DWORD);
#ifndef GR_GDIOBJECTS
#define GR_GDIOBJECTS  0
#define GR_USEROBJECTS 1
#endif

static void out(const char *s) { DWORD w; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &w, NULL); }
static void num(ULONG_PTR v) { char b[24]; int n = 23; b[23] = 0; do b[--n] = (char)('0' + v % 10); while (v /= 10); out(b + n); }
static void outw(const WCHAR *s) { char b[700]; int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, b, sizeof(b), NULL, NULL); if (n > 0) out(b); }
static WCHAR low(WCHAR c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static const WCHAR *find(const WCHAR *s, const WCHAR *part)
{
    int i;
    for (; *s; s++) {
        for (i = 0; part[i] && low(s[i]) == low(part[i]); i++) ;
        if (!part[i]) return s;
    }
    return NULL;
}

/* another process's own notes about its start (RTL_USER_PROCESS_PARAMETERS, the same
 * places from Vista to 11); a 64-bit sbxlist reads a 32-bit program's 64-bit copy */
#ifdef _WIN64
enum { PEB_PARAMS = 0x20, PP_CMD = 0x70, PP_DESKTOP = 0xC0 };
#else
enum { PEB_PARAMS = 0x10, PP_CMD = 0x40, PP_DESKTOP = 0x78 };
#endif

static BOOL note(HANDLE h, int which, WCHAR *to, SIZE_T cch)
{
    PROCESS_BASIC_INFORMATION bi;
    BYTE *params = NULL;
    UNICODE_STRING u;
    SIZE_T n;
    to[0] = 0;
    if (NtQueryInformationProcess(h, ProcessBasicInformation, &bi, sizeof(bi), NULL) < 0 || !bi.PebBaseAddress ||
        !ReadProcessMemory(h, (BYTE *)bi.PebBaseAddress + PEB_PARAMS, &params, sizeof(params), &n) || !params ||
        !ReadProcessMemory(h, params + which, &u, sizeof(u), &n) || !u.Buffer) return FALSE;
    if (u.Length > (cch - 1) * sizeof(WCHAR)) u.Length = (USHORT)((cch - 1) * sizeof(WCHAR));
    if (!ReadProcessMemory(h, u.Buffer, to, u.Length, &n)) { to[0] = 0; return FALSE; }
    to[u.Length / sizeof(WCHAR)] = 0;
    return TRUE;
}

/* the word after a switch */
static BOOL after(const WCHAR *cmd, const WCHAR *what, WCHAR *to, int cch)
{
    const WCHAR *p = find(cmd, what);
    int i = 0;
    to[0] = 0;
    if (!p) return FALSE;
    for (p += lstrlenW(what); *p && *p != ' ' && *p != '"' && i < cch - 1; p++) to[i++] = *p;
    to[i] = 0;
    return TRUE;
}

static void *info(HANDLE t, TOKEN_INFORMATION_CLASS c)
{
    static BYTE buf[6][8192];
    static int k;
    DWORD n;
    BYTE *b = buf[k++ % 6];
    return GetTokenInformation(t, c, b, 8192, &n) ? b : NULL;
}

static void hex(ULONG_PTR v) { char b[20]; int n = 19; b[19] = 0; do b[--n] = "0123456789abcdef"[v & 15]; while (v >>= 4); out(b + n); }

/* what a process must have commit for: private memory, and pages of images that may be written */
static void map(DWORD pid)
{
    static struct { BYTE *at; SIZE_T kb; DWORD type, protect; WCHAR file[MAX_PATH]; } top[11];
    MEMORY_BASIC_INFORMATION m;
    SIZE_T priv = 0, image = 0, other = 0;
    BYTE *p = NULL;
    int i, j;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!h) { out("map: cannot open\r\n"); return; }
    while (VirtualQueryEx(h, p, &m, sizeof(m)) == sizeof(m)) {
        BOOL writes = (m.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
        if (m.State == MEM_COMMIT) {
            if (m.Type == MEM_PRIVATE) priv += m.RegionSize / 1024;
            else if (m.Type == MEM_IMAGE && writes) image += m.RegionSize / 1024;
            else other += m.RegionSize / 1024;
            if (m.Type == MEM_PRIVATE || writes) {
                for (i = 10; i > 0 && top[i - 1].kb < m.RegionSize / 1024; i--) top[i] = top[i - 1];
                if (i < 10) {
                    top[i].at = m.BaseAddress; top[i].kb = m.RegionSize / 1024; top[i].type = m.Type; top[i].protect = m.Protect;
                    top[i].file[0] = 0;
                    if (m.Type != MEM_PRIVATE) GetMappedFileNameW(h, m.BaseAddress, top[i].file, MAX_PATH);
                }
            }
        }
        if (p + m.RegionSize <= p) break;
        p = (BYTE *)m.BaseAddress + m.RegionSize;
    }
    out("map of "); num(pid); out(": private "); num(priv); out(" KB, writable images "); num(image); out(" KB, other "); num(other); out(" KB\r\n");
    for (j = 0; j < 10 && top[j].kb; j++) {
        out("  "); hex((ULONG_PTR)top[j].at); out(" "); num(top[j].kb); out(" KB type "); hex(top[j].type); out(" protect "); hex(top[j].protect);
        out(" "); outw(top[j].file); out("\r\n");
    }
    CloseHandle(h);
}

void mainCRTStartup(void)
{
    static WCHAR part[MAX_PATH], path[1024], cmd[16000], a[400], b[200];
    WCHAR *c = GetCommandLineW(), *p;
    PROCESSENTRY32W e;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0), h, t;
    DWORD boxed = 0, kids = 0, i;
    BOOL brief = FALSE;
    /* past its own name; then the part, with or without quotes */
    if (*c == '"') { for (c++; *c && *c != '"'; c++) ; if (*c) c++; } else while (*c && *c != ' ') c++;
    while (*c == ' ') c++;
    if ((p = (WCHAR *)find(c, L"/map ")) == c) { DWORD v = 0; for (p += 5; *p >= '0' && *p <= '9'; p++) v = v * 10 + *p - '0'; map(v); ExitProcess(0); }
    if ((p = (WCHAR *)find(c, L" /brief"))) { brief = TRUE; *p = 0; }
    if (*c == '"') { c++; for (i = 0; c[i] && c[i] != '"' && i < MAX_PATH - 1; i++) part[i] = c[i]; }
    else for (i = 0; c[i] && i < MAX_PATH - 1; i++) part[i] = c[i];
    while (i && part[i - 1] == ' ') i--;
    part[i] = 0;
    e.dwSize = sizeof(e);
    if (!part[0] || s == INVALID_HANDLE_VALUE || !Process32FirstW(s, &e)) ExitProcess(200);
    do {
        DWORD rid = 0xFFFFFFFF, sids = 0, denied = 0, n = 1024;
        BOOL job = FALSE, kid, off;
        counters_ex m = { 0 };
        FILETIME x1, x2, k, u;
        h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, e.th32ProcessID);
        if (!h) h = OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, e.th32ProcessID);
        if (!h) { if (!lstrcmpiW(e.szExeFile, part)) { out("pid "); num(e.th32ProcessID); out(" cannot be opened, error "); num(GetLastError()); out("\r\n"); } continue; }
        if (!QueryFullProcessImageNameW(h, 0, path, &n)) path[0] = 0;
        if (lstrcmpiW(e.szExeFile, part) && !find(path, part)) { CloseHandle(h); continue; }
        if (!note(h, PP_CMD, cmd, 16000)) cmd[0] = 0;
        out("pid "); num(e.th32ProcessID); out(" parent "); num(e.th32ParentProcessID); out(" "); outw(e.szExeFile);
        /* Chromium: --type=; Gecko: -contentproc ... <kind> at the end */
        kid = after(cmd, L"--type=", a, 400);
        if (kid && after(cmd, L"--utility-sub-type=", b, 200)) { lstrcatW(a, L":"); lstrcatW(a, b); }
        if (!kid && find(cmd, L"-contentproc")) {
            int j = lstrlenW(cmd);
            while (j && cmd[j - 1] == ' ') cmd[--j] = 0;
            while (j && cmd[j - 1] != ' ') j--;
            lstrcpynW(a, cmd + j, 100);
            kid = TRUE;
        }
        out(" "); if (kid) outw(a); else out(cmd[0] ? "browser" : "unknown");
        off = find(cmd, L"no-sandbox") != NULL;
        IsProcessInJob(h, NULL, &job);
        if (OpenProcessToken(h, TOKEN_QUERY, &t)) {
            TOKEN_MANDATORY_LABEL *l = info(t, TokenIntegrityLevel);
            TOKEN_GROUPS *g = info(t, TokenRestrictedSids);
            TOKEN_USER *w = info(t, TokenUser);
            if (l) rid = *GetSidSubAuthority(l->Label.Sid, *GetSidSubAuthorityCount(l->Label.Sid) - 1);
            if (g) sids = g->GroupCount;
            if (w) denied = (w->User.Attributes & SE_GROUP_USE_FOR_DENY_ONLY) != 0;
            CloseHandle(t);
        }
        if (kid) {
            BOOL lowered = rid < 0x2000, all = lowered && sids && job;
            kids++;
            if (all) boxed++;
            out(all ? " box=yes" : lowered || sids ? " box=part" : " box=no");
        }
        out(rid == 0xFFFFFFFF ? " integrity=?" : rid < 0x1000 ? " untrusted" : rid < 0x2000 ? " low" : rid < 0x3000 ? " medium" : rid < 0x4000 ? " high" : " system");
        out(" sids="); num(sids);
        if (denied) out(" user-denied");
        out(job ? " job" : " nojob");
        if (note(h, PP_DESKTOP, b, 200) && b[0] && !find(b, L"winsta0\\default")) { out(" desktop="); outw(b); }
        if (off) out(" NOSANDBOX");
        if (!brief) {
            m.cb = sizeof(m);
            if (GetProcessMemoryInfo(h, (PROCESS_MEMORY_COUNTERS *)&m, sizeof(m))) { out(" private="); num(m.PrivateUsage / 1024); }
            if (GetProcessHandleCount(h, &n)) { out(" handles="); num(n); }
            out(" gdi="); num(GetGuiResources(h, GR_GDIOBJECTS));
            out(" user="); num(GetGuiResources(h, GR_USEROBJECTS));
            out(" threads="); num(e.cntThreads);
            if (GetProcessTimes(h, &x1, &x2, &k, &u)) {
                /* (in units of 429.5 s and of 0.1 us: no 64-bit division without a runtime library) */
                DWORD secs = (k.dwHighDateTime + u.dwHighDateTime) * 429 + k.dwLowDateTime / 10000000 + u.dwLowDateTime / 10000000;
                out(" cpu="); num(secs);
            }
        }
        out("\r\n");
        CloseHandle(h);
    } while (Process32NextW(s, &e));
    out("sandboxed: "); num(boxed); out(" of "); num(kids); out("\r\n");
    ExitProcess(boxed);
}
