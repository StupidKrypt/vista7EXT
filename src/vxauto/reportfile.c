/* reportfile.c - automatic error reports: what a report contains.
 *
 * A folder of its own for each, in the diagnostics folder (common/diag.h):
 *   errors\<date time program>\report.txt   what happened, in words, and
 *                              everything known that helps to find out why
 *                   crash.dmp  for a debugger      } made by vxwatch.exe
 *                   stack.txt  the same in words   } (vxwatch/dump.c)
 *                   logs\      the logs a setup wrote while it ran
 * It can hold what the user was doing (command lines, message boxes, memory),
 * so only that user and administrators may read it. Files of the user are
 * read with the user's own rights (the program's token), never the service's.
 * At most MAX_REPORTS of them and MAX_BYTES are kept; the oldest go first. */
#include "reports.h"
#include "cpufeat.h"
#include "../common/prereq.h"
#include "../common/private.h"
#include "../common/anticheat.h"
#include <tlhelp32.h>
#include <sddl.h>
#include <userenv.h>
#include <psapi.h>

#define MAX_REPORTS 40
#define MAX_BYTES   (200ull << 20)
#define LOG_FILES   8
#define LOG_TAIL    (256 * 1024)
#define DUMP_MS     25000            /* (the program waits 30 s for its answer) */

/* ---- the folder --------------------------------------------------------------- */
static BOOL errors_dir(WCHAR *d)
{
    if (!vx_diag_dir(d)) return FALSE;
    vx_wcscatn(d, L"\\errors", MAX_PATH);
    return CreateDirectoryW(d, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
}

/* SYSTEM and administrators: all; the program's user: read */
static PSECURITY_DESCRIPTOR user_only(HANDLE token)
{
    BYTE b[256];
    DWORD n;
    WCHAR *sid = NULL, sddl[400];
    PSECURITY_DESCRIPTOR sd = NULL;
    vx_wcscpyn(sddl, L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)", 400);
    if (token && GetTokenInformation(token, TokenUser, b, sizeof(b), &n) && ConvertSidToStringSidW(((TOKEN_USER *)b)->User.Sid, &sid)) {
        vx_wcscatn(sddl, L"(A;OICI;0x1200a9;;;", 400);
        vx_wcscatn(sddl, sid, 400);
        vx_wcscatn(sddl, L")", 400);
        LocalFree(sid);
    }
    return ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, NULL) ? sd : NULL;
}

BOOL report_folder(proc *p)
{
    WCHAR d[MAX_PATH], name[80], when[40], tail[8];
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, FALSE };
    SIZE_T base;
    BOOL ok = FALSE;
    int i;
    if (p->dir[0]) return TRUE;
    vx_private_again();                     /* (somebody may have an account here since) */
    if (!errors_dir(d)) { logf(L"error reports: their folder cannot be made (error %u)", GetLastError()); return FALSE; }
    time_text(now_ft(), when, L"\\%04u-%02u-%02u %02u.%02u.%02u ");
    vx_wcscpyn(name, base_name(p->exe), 60);             /* (a file's name: fit for a folder's) */
    if (vx_wcslen(d) + vx_wcslen(when) + vx_wcslen(name) + 30 > MAX_PATH) return FALSE;
    vx_wcscatn(d, when, MAX_PATH);
    vx_wcscatn(d, name, MAX_PATH);
    base = vx_wcslen(d);
    while (base && (d[base - 1] == ' ' || d[base - 1] == '.')) d[--base] = 0;
    if (!(sa.lpSecurityDescriptor = user_only(p->token))) return FALSE;
    for (i = 2; i < 30 && !(ok = CreateDirectoryW(d, &sa)) && GetLastError() == ERROR_ALREADY_EXISTS; i++) {
        wsprintfW(tail, L" (%d)", i);
        d[base] = 0;
        vx_wcscatn(d, tail, MAX_PATH);
    }
    LocalFree(sa.lpSecurityDescriptor);
    if (ok) vx_wcscpyn(p->dir, d, MAX_PATH);
    else logf(L"%s: the report's folder cannot be made (error %u)", d, GetLastError());
    return ok;
}

static void in_dir(WCHAR *out /* MAX_PATH + 80 */, const WCHAR *dir, const WCHAR *name)
{
    vx_wcscpyn(out, dir, MAX_PATH);
    vx_wcscatn(out, L"\\", MAX_PATH + 80);
    vx_wcscatn(out, name, MAX_PATH + 80);
}

void report_append(const WCHAR *dir, const WCHAR *t)
{
    WCHAR f[MAX_PATH + 80];
    in_dir(f, dir, L"report.txt");
    vx_append_utf8(f, t);
}

/* ---- keeping them few ----------------------------------------------------------- */
static ULONGLONG folder_size(const WCHAR *dir, BOOL del)
{
    WCHAR f[MAX_PATH + 80];
    WIN32_FIND_DATAW fd;
    ULONGLONG n = 0;
    HANDLE h;
    in_dir(f, dir, L"*");
    if ((h = FindFirstFileW(f, &fd)) == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!vx_wcsicmp(fd.cFileName, L".") || !vx_wcsicmp(fd.cFileName, L"..")) continue;
        in_dir(f, dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;       /* (none of ours) */
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) n += vx_wcslen(f) < MAX_PATH ? folder_size(f, del) : 0;
        else {
            n += ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            if (del) DeleteFileW(f);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (del) RemoveDirectoryW(dir);
    return n;
}

void report_drop(proc *p)
{
    if (p->dir[0]) folder_size(p->dir, TRUE);
    p->dir[0] = 0;
}

static void oldest_go(void)
{
    static WCHAR names[MAX_REPORTS * 4][100];
    WCHAR d[MAX_PATH], f[MAX_PATH + 80], t[100];
    WIN32_FIND_DATAW fd;
    ULONGLONG all = 0;
    HANDLE h;
    int n = 0, i, j;
    if (!errors_dir(d)) return;
    in_dir(f, d, L"*");
    if ((h = FindFirstFileW(f, &fd)) == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] < '0' || fd.cFileName[0] > '9' ||
            vx_wcslen(fd.cFileName) >= 100) continue;
        vx_wcscpyn(names[n++], fd.cFileName, 100);
    } while (n < MAX_REPORTS * 4 && FindNextFileW(h, &fd));
    FindClose(h);
    for (i = 1; i < n; i++)                              /* newest first (the names start with the date) */
        for (j = i; j && vx_wcsicmp(names[j - 1], names[j]) < 0; j--) {
            vx_wcscpyn(t, names[j], 100); vx_wcscpyn(names[j], names[j - 1], 100); vx_wcscpyn(names[j - 1], t, 100);
        }
    for (i = 0; i < n; i++) {
        in_dir(f, d, names[i]);
        all += folder_size(f, FALSE);
        if (i && (i >= MAX_REPORTS || all > MAX_BYTES)) folder_size(f, TRUE);
    }
}

void report_tidy(void)
{
    static SRWLOCK one = SRWLOCK_INIT;                   /* (names is one for all) */
    AcquireSRWLockExclusive(&one);
    oldest_go();
    ReleaseSRWLockExclusive(&one);
}

/* ---- the program's file ------------------------------------------------------------ */
typedef struct { WORD machine, subsystem, maj, min; BOOL ok; } pe_head;

static pe_head head_of(const WCHAR *exe)
{
    pe_head r = { 0, 0, 0, 0, FALSE };
    BYTE b[1024];
    DWORD got = 0, nt;
    HANDLE f = CreateFileW(exe, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return r;
    if (ReadFile(f, b, sizeof(b), &got, NULL) && got >= 0x40 && b[0] == 'M' && b[1] == 'Z' && (nt = *(DWORD *)(b + 0x3C)) < got &&
        got - nt >= 0x60 && *(DWORD *)(b + nt) == IMAGE_NT_SIGNATURE) {
        r.machine = *(WORD *)(b + nt + 4);
        r.maj = *(WORD *)(b + nt + 24 + 48);             /* the Windows version it asks for (the same place in both kinds) */
        r.min = *(WORD *)(b + nt + 24 + 50);
        r.subsystem = *(WORD *)(b + nt + 24 + 68);
        r.ok = TRUE;
    }
    CloseHandle(f);
    return r;
}

void pe_kind(const WCHAR *exe, BOOL *gui, BOOL *is64)
{
    pe_head h = head_of(exe);
    *gui = h.subsystem == IMAGE_SUBSYSTEM_WINDOWS_GUI;
    *is64 = h.machine == IMAGE_FILE_MACHINE_AMD64;
}

static void version_of(const WCHAR *path, WCHAR *out)
{
    DWORD h, n = GetFileVersionInfoSizeW(path, &h);
    BYTE *d;
    VS_FIXEDFILEINFO *fi;
    UINT l;
    out[0] = 0;
    if (!n || n > 1 << 20 || !(d = HeapAlloc(GetProcessHeap(), 0, n))) return;
    if (GetFileVersionInfoW(path, 0, n, d) && VerQueryValueW(d, L"\\", (void **)&fi, &l) && l >= sizeof(*fi))
        wsprintfW(out, L"%u.%u.%u.%u", HIWORD(fi->dwFileVersionMS), LOWORD(fi->dwFileVersionMS), HIWORD(fi->dwFileVersionLS),
                  LOWORD(fi->dwFileVersionLS));
    HeapFree(GetProcessHeap(), 0, d);
}

/* ---- the processor -------------------------------------------------------------------- */
static void cpuid(DWORD leaf, DWORD sub, DWORD *r)
{
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(sub));
}

static const WCHAR *const cpu_names[VX_CPU_N] = { L"SSE3", L"SSSE3", L"SSE4.1", L"SSE4.2", L"POPCNT", L"AES", L"AVX", L"AVX2", L"BMI",
                                                  L"AVX-512", L"MOVBE", L"RDRAND", L"SHA" };

/* has: programs can use it; off: the processor has it, Windows has it off (cpufeat.h) */
static void cpu_has(BOOL *has, BOOL *off)
{
    DWORD a[4], b[4] = { 0, 0, 0, 0 }, top[4];
    cpuid(0, 0, top);
    cpuid(1, 0, a);
    if (top[0] >= 7) cpuid(7, 0, b);
    vx_cpu_from_regs(a[2], b[1], has, off);
}

static void cpu_name(WCHAR *out /* 60 */)
{
    DWORD r[4], i, k;
    char b[49];
    const char *s = b;
    cpuid(0x80000000, 0, r);
    out[0] = 0;
    if (r[0] < 0x80000004) return;
    for (i = 0; i < 3; i++) { cpuid(0x80000002 + i, 0, r); for (k = 0; k < 16; k++) b[i * 16 + k] = ((char *)r)[k]; }
    b[48] = 0;
    while (*s == ' ') s++;
    for (i = 0; s[i]; i++) out[i] = (WCHAR)(BYTE)s[i];
    out[i] = 0;
}

/* Which instruction set does the instruction belong to that this processor
 * refused? -1: not known, -2: meant to stop the program (UD2, which compilers
 * put where a program must not come). Intel SDM volume 2, appendix A. */
static int instruction_set(const BYTE *b, DWORD n, BOOL is64)
{
    DWORD i = 0;
    BOOL f2 = FALSE, f3 = FALSE, p66 = FALSE;
    for (; i < n && (b[i] == 0x66 || b[i] == 0xF2 || b[i] == 0xF3 || (b[i] & 0xE7) == 0x26 || b[i] == 0x64 || b[i] == 0x65); i++) {
        f2 |= b[i] == 0xF2;
        f3 |= b[i] == 0xF3;
        p66 |= b[i] == 0x66;
    }
    if (is64 && i < n && (b[i] & 0xF0) == 0x40) i++;           /* REX */
    if (i + 3 > n) return -1;
    if ((b[i] == 0xC5 || b[i] == 0xC4) && (is64 || b[i + 1] >= 0xC0)) {
        if (b[i] == 0xC4 && (b[i + 1] & 0x1F) == 2 && i + 3 < n && (b[i + 3] >= 0xF2 && b[i + 3] <= 0xF7)) return VX_CPU_BMI;
        if (b[i] == 0xC4 && (b[i + 1] & 0x1F) >= 2 && b[i + 2] & 4 && i + 3 < n && (b[i + 1] & 0x1F) == 2 && b[i + 3] >= 0x78) return VX_CPU_AVX2;
        return VX_CPU_AVX;
    }
    if (b[i] == 0x62 && (is64 || b[i + 1] >= 0xC0)) return VX_CPU_AVX512;
    if (b[i] != 0x0F) return -1;
    switch (b[i + 1]) {
    case 0x0B: case 0xB9: case 0xFF: return -2;
    case 0xB8: return f3 ? VX_CPU_POPCNT : -1;
    case 0xC7: return b[i + 2] >= 0xF0 && b[i + 2] < 0xF8 ? VX_CPU_RDRAND : -1;
    case 0x7C: case 0x7D: case 0xD0: return p66 || f2 ? VX_CPU_SSE3 : -1;
    case 0xF0: return f2 ? VX_CPU_SSE3 : -1;
    case 0x12: case 0x16: return f2 || f3 ? VX_CPU_SSE3 : -1;
    case 0x38:
        if (b[i + 2] <= 0x0B || (b[i + 2] >= 0x1C && b[i + 2] <= 0x1E)) return VX_CPU_SSSE3;
        if (b[i + 2] == 0x37) return VX_CPU_SSE42;
        if (b[i + 2] >= 0x10 && b[i + 2] <= 0x41) return VX_CPU_SSE41;
        if (b[i + 2] >= 0xC8 && b[i + 2] <= 0xCD) return VX_CPU_SHA;
        if (b[i + 2] >= 0xDB && b[i + 2] <= 0xDF) return VX_CPU_AES;
        if (b[i + 2] == 0xF0 || b[i + 2] == 0xF1) return f2 ? VX_CPU_SSE42 : VX_CPU_MOVBE;
        return -1;
    case 0x3A:
        if (b[i + 2] == 0x0F) return VX_CPU_SSSE3;
        if (b[i + 2] >= 0x60 && b[i + 2] <= 0x63) return VX_CPU_SSE42;
        if (b[i + 2] == 0xDF || b[i + 2] == 0x44) return VX_CPU_AES;
        if (b[i + 2] >= 0x08 && b[i + 2] <= 0x42) return VX_CPU_SSE41;
    }
    return -1;
}

/* ---- the dump ------------------------------------------------------------------------------ */
static HANDLE new_file_in(const WCHAR *dir, const WCHAR *name, BOOL inherit)
{
    WCHAR f[MAX_PATH + 80];
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    in_dir(f, dir, name);
    return CreateFileW(f, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, inherit ? &sa : NULL, CREATE_NEW, 0, NULL);
}

/* vxwatch /dump, of the program's own kind (32/64-bit), as the program's user;
 * it inherits the three handles it works with, and nothing else */
/* A dump that was ended half way leaves the program's threads suspended (MiniDumpWriteDump stops them all, and a
 * suspension outlives who made it): the program would stay for ever, without a sign of life. One suspension less for
 * each thread; one that runs is not changed by it. */
static void resume_threads(DWORD pid)
{
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0), t;
    THREADENTRY32 te;
    if (s == INVALID_HANDLE_VALUE) return;
    te.dwSize = sizeof(te);
    if (Thread32First(s, &te)) do {
        if (te.th32OwnerProcessID != pid || !(t = OpenThread(THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID))) continue;
        ResumeThread(t);
        CloseHandle(t);
    } while (Thread32Next(s, &te));
    CloseHandle(s);
}

void report_dump(proc *p, DWORD tid, ULONG_PTR ep)
{
    WCHAR exe[MAX_PATH], win[MAX_PATH], cmd[MAX_PATH + 200], num[24];
    STARTUPINFOEXW si;
    PROCESS_INFORMATION pi;
    HANDLE token = starting_token(p), hs[3], wait[2];
    SIZE_T n = 0;
    void *env = NULL;
    BOOL wow = FALSE, made = FALSE;
    int i;
    hs[0] = NULL;
    if (!token) { logf(L"%s: no dump (its user's rights are not to be had)", p->exe); return; }
    IsWow64Process(p->h, &wow);
    GetWindowsDirectoryW(win, MAX_PATH - 40);
    vx_wcscpyn(exe, win, MAX_PATH);
    vx_wcscatn(exe, wow ? L"\\SysWOW64\\vxwatch.exe" : L"\\System32\\vxwatch.exe", MAX_PATH);
    if (!DuplicateHandle(GetCurrentProcess(), p->h, GetCurrentProcess(), &hs[0], PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, TRUE, 0)) {
        CloseHandle(token);
        return;
    }
    hs[1] = new_file_in(p->dir, L"crash.dmp", TRUE);
    hs[2] = new_file_in(p->dir, L"stack.txt", TRUE);
    vx_memset(&si, 0, sizeof(si));
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.lpDesktop = (WCHAR *)L"winsta0\\default";
    InitializeProcThreadAttributeList(NULL, 1, 0, &n);
    si.lpAttributeList = HeapAlloc(GetProcessHeap(), 0, n);
    if (hs[1] != INVALID_HANDLE_VALUE && hs[2] != INVALID_HANDLE_VALUE && si.lpAttributeList &&
        InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &n)) {
        UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, hs, sizeof(hs), NULL, NULL);
        wsprintfW(cmd, L"\"%s\" /dump", exe);
        for (i = 0; i < 6; i++) {
            ULONG_PTR v = i == 0 ? (ULONG_PTR)hs[0] : i == 1 ? p->pid : i == 2 ? tid : i == 3 ? ep : (ULONG_PTR)hs[i - 3];
            num[0] = 0;
            vx_cat_num(num, 24, v);
            vx_wcscatn(cmd, L" ", MAX_PATH + 200);
            vx_wcscatn(cmd, num, MAX_PATH + 200);
        }
        CreateEnvironmentBlock(&env, token, FALSE);
        if (CreateProcessAsUserW(token, exe, cmd, NULL, NULL, TRUE, CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                                 env, win, &si.StartupInfo, &pi)) {
            wait[0] = pi.hProcess; wait[1] = g_stop;
            if (WaitForMultipleObjects(2, wait, FALSE, DUMP_MS) != WAIT_OBJECT_0) {
                TerminateProcess(pi.hProcess, 1);
                WaitForSingleObject(pi.hProcess, 5000);
                resume_threads(p->pid);
                logf(L"%s: the dump took too long; as much as there is, is kept", p->exe);
            }
            made = TRUE;
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        } else logf(L"%s: no dump (%s did not start, error %u)", p->exe, exe, GetLastError());
        if (env) DestroyEnvironmentBlock(env);
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    if (si.lpAttributeList) HeapFree(GetProcessHeap(), 0, si.lpAttributeList);
    for (i = 0; i < 3; i++) if (hs[i] && hs[i] != INVALID_HANDLE_VALUE) CloseHandle(hs[i]);
    CloseHandle(token);
    if (made) {
        WCHAR f[MAX_PATH + 80];
        in_dir(f, p->dir, L"stack.txt");
        vx_private_file(f);
    }
    if (!made) {
        WCHAR f[MAX_PATH + 80];
        in_dir(f, p->dir, L"crash.dmp"); DeleteFileW(f);
        in_dir(f, p->dir, L"stack.txt"); DeleteFileW(f);
    }
}

/* ---- a setup's own logs ------------------------------------------------------------------------ */
typedef struct { WCHAR path[MAX_PATH]; ULONGLONG when; } found;
typedef struct { found f[LOG_FILES]; int n, looked; ULONGLONG since; const WCHAR *begins; } finder;

static BOOL ends_i(const WCHAR *s, const WCHAR *e)
{
    SIZE_T a = vx_wcslen(s), b = vx_wcslen(e);
    return a >= b && !vx_wcsicmp(s + a - b, e);
}

static BOOL has_i(const WCHAR *s, const WCHAR *w)
{
    SIZE_T n = vx_wcslen(w);
    for (; *s; s++) if (!vx_wcsnicmp(s, w, n)) return TRUE;
    return FALSE;
}

/* (as the user) */
static void find_logs(const WCHAR *dir, int depth, finder *x)
{
    WCHAR f[MAX_PATH + 80];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    if (vx_wcslen(dir) > MAX_PATH - 20) return;
    in_dir(f, dir, L"*");
    if ((h = FindFirstFileW(f, &fd)) == INVALID_HANDLE_VALUE) return;
    do {
        ULONGLONG w = ((ULONGLONG)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
        int i, old = 0;
        if (fd.cFileName[0] == '.' || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        in_dir(f, dir, fd.cFileName);
        if (vx_wcslen(f) >= MAX_PATH) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (depth) find_logs(f, depth - 1, x); continue; }
        if (w < x->since || !(ends_i(fd.cFileName, L".log") || (ends_i(fd.cFileName, L".txt") && has_i(fd.cFileName, L"log"))) ||
            (x->begins && vx_wcsnicmp(fd.cFileName, x->begins, vx_wcslen(x->begins)))) continue;
        for (i = 0; i < x->n && vx_wcsicmp(x->f[i].path, f); i++) ;
        if (i < x->n) continue;
        if (x->n < LOG_FILES) i = x->n++;
        else {                                             /* the newest ones are kept */
            for (i = 1; i < LOG_FILES; i++) if (x->f[i].when < x->f[old].when) old = i;
            if (x->f[old].when >= w) continue;
            i = old;
        }
        vx_wcscpyn(x->f[i].path, f, MAX_PATH);
        x->f[i].when = w;
    } while (++x->looked < 5000 && FindNextFileW(h, &fd));
    FindClose(h);
}

/* the end of a file of the user's, into the report's "logs" */
static void copy_log(const proc *p, const WCHAR *path, int number)
{
    WCHAR dir[MAX_PATH + 80], to[MAX_PATH + 200], name[110], pre[8];
    HANDLE f = INVALID_HANDLE_VALUE, o;
    LARGE_INTEGER size, at;
    BYTE *buf, bom[2] = { 0, 0 };
    DWORD got = 0, w;
    if (!(buf = HeapAlloc(GetProcessHeap(), 0, LOG_TAIL))) return;
    if (ImpersonateLoggedOnUser(p->token)) {
        f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
        if (f != INVALID_HANDLE_VALUE && GetFileType(f) == FILE_TYPE_DISK && GetFileSizeEx(f, &size)) {
            ReadFile(f, bom, 2, &w, NULL);
            at.QuadPart = size.QuadPart > LOG_TAIL ? (size.QuadPart - LOG_TAIL) & ~1ll : 0;
            if (!SetFilePointerEx(f, at, NULL, FILE_BEGIN) || !ReadFile(f, buf, LOG_TAIL, &got, NULL)) got = 0;
        }
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        RevertToSelf();
    }
    if (got) {
        in_dir(dir, p->dir, L"logs");
        CreateDirectoryW(dir, NULL);
        vx_wcscpyn(name, base_name(path), 100);
        in_dir(to, dir, name);
        if (GetFileAttributesW(to) != INVALID_FILE_ATTRIBUTES) {
            wsprintfW(pre, L"%d-", number);
            vx_wcscpyn(name, pre, 110);
            vx_wcscatn(name, base_name(path), 100);
        }
        if (vx_wcslen(dir) < MAX_PATH && (o = new_file_in(dir, name, FALSE)) != INVALID_HANDLE_VALUE) {
            if (at.QuadPart && bom[0] == 0xFF && bom[1] == 0xFE) WriteFile(o, bom, 2, &w, NULL);      /* still UTF-16 */
            WriteFile(o, buf, got, &w, NULL);
            CloseHandle(o);
            in_dir(to, dir, name);
            if (vx_private_file(to) < 0) DeleteFileW(to);      /* (not cleaned: not kept) */
        }
    }
    HeapFree(GetProcessHeap(), 0, buf);
}

/* a variable of the user's environment */
static void user_env(const WCHAR *env, const WCHAR *name, WCHAR *out)
{
    SIZE_T n = vx_wcslen(name);
    out[0] = 0;
    for (; env && *env; env += vx_wcslen(env) + 1)
        if (!vx_wcsnicmp(env, name, n) && env[n] == '=') { vx_wcscpyn(out, env + n + 1, MAX_PATH); return; }
}

static void setup_logs(const proc *p, text *t)
{
    finder *x;
    WCHAR d[MAX_PATH];
    void *env = NULL;
    int i;
    if (!p->token) return;
    if (p->log[0]) copy_log(p, p->log, 0);
    if (!(x = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*x)))) return;
    x->since = p->started;
    CreateEnvironmentBlock(&env, p->token, FALSE);
    if (ImpersonateLoggedOnUser(p->token)) {
        user_env(env, L"TEMP", d);
        if (d[0]) find_logs(d, 2, x);
        user_env(env, L"LOCALAPPDATA", d);
        if (d[0]) {
            vx_wcscatn(d, L"\\SquirrelTemp", MAX_PATH);
            find_logs(d, 1, x);
            user_env(env, L"LOCALAPPDATA", d);
            x->begins = L"Squirrel";                       /* <program>\SquirrelSetup.log */
            find_logs(d, 1, x);
            x->begins = NULL;
        }
        GetWindowsDirectoryW(d, MAX_PATH - 10);            /* setups for every user, if this one may look */
        vx_wcscatn(d, L"\\Temp", MAX_PATH);
        find_logs(d, 1, x);
        RevertToSelf();
    }
    if (env) DestroyEnvironmentBlock(env);
    if (x->n || p->log[0]) t_add(t, L"\r\nLogs written while it ran (their last part is in the folder \"logs\")\r\n");
    if (p->log[0]) { t_add(t, L"  "); t_add(t, p->log); t_add(t, L"\r\n"); }
    for (i = 0; i < x->n; i++) {
        if (p->log[0] && !vx_wcsicmp(x->f[i].path, p->log)) continue;
        copy_log(p, x->f[i].path, i + 1);
        t_add(t, L"  ");
        t_add(t, x->f[i].path);
        t_add(t, L"\r\n");
    }
    HeapFree(GetProcessHeap(), 0, x);
}

/* ---- the text ------------------------------------------------------------------------------------- */
static void title(text *t, const WCHAR *s) { t_add(t, L"\r\n"); t_add(t, s); t_add(t, L"\r\n"); }
static void item(text *t, const WCHAR *name, const WCHAR *v) { t_add(t, name); t_add(t, v); t_add(t, L"\r\n"); }

/* text with its own lines, each a little to the right */
static void lines(text *t, const WCHAR *s)
{
    WCHAR b[401];
    int n = 0;
    for (;; s++) {
        if (!*s || *s == '\n' || n == 400) {
            b[n] = 0;
            if (n) { t_add(t, L"  "); t_add(t, b); t_add(t, L"\r\n"); }
            n = 0;
        }
        if (!*s) return;
        if (*s != '\n' && *s != '\r') b[n++] = *s;
    }
}

static void to_text(void *ctx, const WCHAR *line)
{
    text *t = ctx;
    if (t->n > 20000) return;                              /* (a program with very many DLLs) */
    t_add(t, L"  ");
    t_add(t, line);
    t_add(t, L"\r\n");
}

static BOOL runtime_dll(const WCHAR *s)
{
    static const WCHAR *const names[] = { L"msvcp", L"msvcr", L"vcruntime", L"concrt", L"mfc1", L"vcomp1", L"vccorlib" };
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) if (has_i(s, names[i])) return TRUE;
    return FALSE;
}

#if VX_OS < 601
/* VistaExt's copy of Microsoft's newest runtime (vxctl runtimes): <copy> in System32 */
static BOOL rt_copy_in_system(const WCHAR *copy)
{
    WCHAR p[MAX_PATH];
    UINT n = GetSystemDirectoryW(p, MAX_PATH);
    if (!n || n > MAX_PATH - 20) return FALSE;
    vx_wcscatn(p, L"\\", MAX_PATH);
    vx_wcscatn(p, copy, MAX_PATH);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}
#endif

/* the Universal C Runtime, an update of Windows before 10 (prereq.h) */
static BOOL needs_ucrt(const WCHAR *miss) { return has_i(miss, L"api-ms-win-crt-") || has_i(miss, L"ucrtbase.dll"); }

/* what to do next, for somebody who is not a programmer */
static void advice(const proc *p, int why, const WCHAR *miss, int set, BOOL has_set, BOOL off_set, const WCHAR *where, text *t)
{
    WCHAR guard[64];
    if (p->again && p->refused)
        lines(t, L"Start it again: it refused this Windows. VistaExt only watched it, because it starts here by itself; from now on "
                 L"it tells it the newer Windows you chose.");
    else if (p->again)
        lines(t, L"Start it again: VistaExt only watched it, because it starts on this Windows by itself. It has set it up now, so it "
                 L"finds what it looked for.");
#if VX_OS < 601
    /* Vista: Microsoft's own setup of the newest runtime does not install
     * here; VistaExt has it for the programs it runs (runtimes.h) */
    if (miss[0] && (runtime_dll(miss) || has_i(miss, L"d3dcompiler_47"))) {
        if (rt_copy_in_system(has_i(miss, L"d3dcompiler_47") ? L"d3dcvx.dll" : L"mscpvx.dll"))
            lines(t, L"VistaExt has Microsoft's newest Visual C++ runtime for the programs it runs: open the program with "
                     L"VistaExt (right-click, Open with VistaExt).");
        else
            lines(t, L"VistaExt can get Microsoft's newest Visual C++ runtime: open VistaExt, More options, Missing updates.");
    }
#else
    if (miss[0] && runtime_dll(miss))
        lines(t, L"Install the Microsoft Visual C++ runtime this program needs (its maker's page says which one; for a 32-bit "
                 L"program the x86 one, also on 64-bit Windows), then start it again.");
#endif
    if (needs_ucrt(miss))
        lines(t, L"Install Microsoft's Universal C Runtime (update KB2999226), then start it again. VistaExt cannot add "
                 L"that. It is on Windows Update, support.microsoft.com and catalog.update.microsoft.com.");
    if (set >= 0 && !has_set && off_set) {
        WCHAR mod[MAX_PATH];
        SIZE_T k;
        /* where it stopped: "module+0x..." */
        vx_wcscpyn(mod, where ? where : L"", MAX_PATH);
        for (k = 0; mod[k] && mod[k] != '+'; k++) ;
        mod[k] = 0;
        t_f(t, L"  This processor has %s, but this Windows cannot use it (Windows 7 with Service Pack 1 and later can). "
               L"%s%s uses it without asking. VistaExt cannot add that.\r\n", cpu_names[set], mod[0] ? mod : L"The program",
            mod[0] ? L" (where it stopped)" : L"");
        if (mod[0] && vx_wcsicmp(mod, base_name(p->exe)))
            lines(t, L"If that is a graphics driver's file (nvwgf2umx.dll, nvd3dum.dll, atiumdag.dll, igdumd64.dll...), every "
                     L"program that uses the graphics card that way stops there: another version of the driver, or the "
                     L"program's setting to turn off hardware acceleration, can help.");
        else
            lines(t, L"Look for a version of the program for older processors or older Windows.");
        return;
    }
    if (set >= 0 && !has_set) {
        t_f(t, L"  This processor has no %s, and the program uses it without asking. VistaExt cannot add that.\r\n", cpu_names[set]);
        lines(t, L"Look for an older version of the program, or one for older processors.");
        return;
    }
    if (why == WHY_NO_START && !miss[0])
        lines(t, L"Windows could not load it, although VistaExt finds nothing missing now. If it was installed a moment ago, start it again.");
    if (IS_SETUP(p)) {
        lines(t, p->said[0] ? L"Read the messages it showed (below): they often name what is missing."
                            : L"If it said what is missing (an update, .NET, the Visual C++ runtime), install that first.");
        lines(t, L"The logs it wrote (folder \"logs\") usually have the reason near their end.");
        if (p->kind == 'w' && !p->again)
            lines(t, L"It ran as it is. If it refused this Windows, right-click it and choose \"Open with VistaExt\".");
    } else if (why == WHY_CRASH && where && vx_in_anticheat(where, p->exe, guard)) {
        t_f(t, L"  It stopped in %s, a part of the game's anti-cheat. VistaExt does not change an anti-cheat, and telling the "
               L"game another version of Windows does not help there.\r\n", guard);
        lines(t, L"Only the game's maker can make it run on this Windows: ask them, and look on their page which versions of "
                 L"Windows the game is made for.");
    } else if (!needs_ucrt(miss)) {
        lines(t, L"Try it again told another Windows version: hold Shift, right-click the program, \"VistaExt settings...\".");
        if (why == WHY_CRASH) lines(t, L"If that does not help, an older version of the program often does.");
    }
    lines(t, L"To have it looked at, send this whole folder. Look through it first: it can contain file names, what you typed "
             L"into the program, and parts of its memory.");
}

/* Windows' own text for an exit code that is one of its error numbers */
static void system_words(DWORD code, WCHAR *out, DWORD cch)
{
    DWORD n;
    out[0] = 0;
    /* only numbers few programs use for something of their own */
    if (!((code >= 1601 && code <= 1654) || code == 740 || code == 193 || code == 14001 || (code & 0xFFFF0000) == 0x80070000)) return;
    n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code, 0, out, cch, NULL);
    while (n && (out[n - 1] == '\r' || out[n - 1] == '\n' || out[n - 1] == ' ')) out[--n] = 0;
}

static void this_pc(text *t)
{
    void (WINAPI *nums)(DWORD *, DWORD *, DWORD *) =
        (void (WINAPI *)(DWORD *, DWORD *, DWORD *))(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetNtVersionNumbers");
    DWORD maj = 0, min = 0, build = 0, i;
    OSVERSIONINFOEXW v;
    MEMORYSTATUSEX m;
    BOOL has[VX_CPU_N], off[VX_CPU_N], any = FALSE;
    WCHAR name[60], ver[64] = L"", me[MAX_PATH], *miss;
    if (nums) nums(&maj, &min, &build);
    vx_memset(&v, 0, sizeof(v));
    v.dwOSVersionInfoSize = sizeof(v);
    GetVersionExW((OSVERSIONINFOW *)&v);
    title(t, L"This PC");
    t_f(t, L"  Windows       %s, %u.%u.%u%s%s, %s\r\n", maj == 6 && min == 0 ? L"Vista" : maj == 6 && min == 1 ? L"7" : maj == 6 && min == 2 ? L"8" :
        maj == 6 && min == 3 ? L"8.1" : L"(newer)", maj, min, build & 0xFFFF, v.szCSDVersion[0] ? L" " : L"", v.szCSDVersion,
        sizeof(void *) == 8 ? L"64-bit" : L"32-bit");
    cpu_name(name);
    t_f(t, L"  Processor     %s\r\n", name[0] ? name : L"?");
    cpu_has(has, off);
    t_add(t, L"  It has no     ");
    for (i = 0; i < VX_CPU_N; i++) if (!has[i] && !off[i]) { if (any) t_add(t, L", "); t_add(t, cpu_names[i]); any = TRUE; }
    t_add(t, any ? L"\r\n" : L"(nothing programs commonly use)\r\n");
    for (i = 0, any = FALSE; i < VX_CPU_N; i++) if (off[i]) {
        t_add(t, any ? L", " : L"  Windows has off ");
        t_add(t, cpu_names[i]);
        any = TRUE;
    }
    if (any) t_add(t, L" (the processor has them; this Windows cannot use them)\r\n");
    m.dwLength = sizeof(m);
    if (GlobalMemoryStatusEx(&m)) t_f(t, L"  Memory        %u MB, %u MB free\r\n", (DWORD)(m.ullTotalPhys >> 20), (DWORD)(m.ullAvailPhys >> 20));
    GetModuleFileNameW(NULL, me, MAX_PATH);
    version_of(me, name);
    vx_global_version(ver, 64);
    t_f(t, L"  VistaExt      %s, programs are told %s\r\n", name[0] ? name : L"?", ver[0] ? ver : L"this Windows' own version");
    if (!(miss = HeapAlloc(GetProcessHeap(), 0, PREREQ_CCH * sizeof(WCHAR)))) return;
    if (prereq_missing(miss, PREREQ_CCH)) {
        title(t, L"Updates this Windows lacks and programs often need");
        lines(t, miss);
    }
    HeapFree(GetProcessHeap(), 0, miss);
}

/* the last lines of VistaExt.log that name the program, by its full path (by
 * its file name alone, a report about Brave's setup.exe listed Firefox's) */
static void own_log(const proc *p, text *t)
{
    static const DWORD most = 128 * 1024;
    HANDLE f = CreateFileW(g_logpath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    WCHAR *b = vx_private_copy(p->exe);        /* as the log has it */
    char *u8;
    WCHAR *w, *s, *e, *hit[30];
    DWORD size, got, n = 0, i;
    int len;
    if (f == INVALID_HANDLE_VALUE || !b) { if (f != INVALID_HANDLE_VALUE) CloseHandle(f); if (b) HeapFree(GetProcessHeap(), 0, b); return; }
    size = GetFileSize(f, NULL);
    if (size > most) SetFilePointer(f, (LONG)(size - most), NULL, FILE_BEGIN);
    u8 = HeapAlloc(GetProcessHeap(), 0, most);
    w = HeapAlloc(GetProcessHeap(), 0, (most + 1) * sizeof(WCHAR));
    if (u8 && w && ReadFile(f, u8, most, &got, NULL) && (len = MultiByteToWideChar(CP_UTF8, 0, u8, (int)got, w, (int)most)) > 0) {
        w[len] = 0;
        for (s = w; *s; s = e) {
            for (e = s; *e && *e != '\n'; e++) ;
            if (*e) *e++ = 0;
            if (has_i(s, b)) hit[n++ % 30] = s;
        }
        if (n) title(t, L"VistaExt's own log about it");
        for (i = n > 30 ? n - 30 : 0; i < n; i++) lines(t, hit[i % 30]);
    }
    if (u8) HeapFree(GetProcessHeap(), 0, u8);
    if (w) HeapFree(GetProcessHeap(), 0, w);
    HeapFree(GetProcessHeap(), 0, b);
    CloseHandle(f);
}

/* a copy of the program's notes whose texts are sure to end: the program
 * wrote them, perhaps while it was going wrong */
static vx_watch *notes_of(const proc *p)
{
    vx_watch *w;
    int i;
    if (!p->block || !(w = HeapAlloc(GetProcessHeap(), 0, sizeof(*w)))) return NULL;
    vx_memcpy(w, p->block, sizeof(*w));
    w->where[sizeof(w->where) / sizeof(WCHAR) - 1] = 0;
    w->message[sizeof(w->message) / sizeof(WCHAR) - 1] = 0;
    for (i = 0; i < VX_MISSING; i++) w->missing[i][VX_MISSING_TEXT - 1] = 0;
    if (w->nbytes > sizeof(w->bytes)) w->nbytes = sizeof(w->bytes);
    return w;
}

/* can it start, with and without VistaExt? (as the user) */
static void needs(const proc *p, WCHAR *miss, SIZE_T cch, text *t)
{
    vxp_stats st = { 0 };
    miss[0] = 0;
    if (!p->token || !ImpersonateLoggedOnUser(p->token)) return;
    if (vxp_runs_natively(p->exe, miss, cch)) miss[0] = 0;
    vxp_process_file(p->exe, VXP_DRYRUN, to_text, t, &st);
    RevertToSelf();
    vxp_cache_flush();
}

/* What a program that VistaExt runs lacked when it could not start: not what it
 * would lack without VistaExt (most of that is there), but what Windows named in its
 * event log: "dwmapi.dll!DwmInvalidateIconicBitmaps" as the faulting module, or the
 * sentence of its message box, in the user's language (after the last " : "). */
static void windows_named(const WCHAR *events, WCHAR *out, SIZE_T cch)
{
    static const WCHAR mod[] = L"faulting module: ", box[] = L"  Application Popup, event ";
    const WCHAR *s, *e, *from;
    out[0] = 0;
    for (s = events; s && *s; s++)
        if (!vx_wcsnicmp(s, mod, 17)) {
            BOOL function = FALSE;
            for (from = e = s + 17; *e && *e != '\r' && *e != ' '; e++) if (*e == '!') function = TRUE;
            if (function) { vx_wcscpyn(out, from, (SIZE_T)(e - from) + 1 < cch ? (SIZE_T)(e - from) + 1 : cch); return; }
        }
    for (s = events; s && *s; s++)
        if (!vx_wcsnicmp(s, box, 27)) {
            while (*s && *s != '\n') s++;
            if (!*s) return;
            for (from = e = s + 1; *e && *e != '\r'; e++) if (e[0] == ' ' && e[1] == ':' && e[2] == ' ') from = e + 3;
            while (e > from && (e[-1] == ' ' || e[-1] == '.')) e--;
            vx_wcscpyn(out, from, (SIZE_T)(e - from) + 1 < cch ? (SIZE_T)(e - from) + 1 : cch);
            return;
        }
}

/* a command line, without the passwords on it (cleaned by itself: its quotes are its own) */
void t_command(text *t, const WCHAR *cmd)
{
    WCHAR *c = vx_private_copy(cmd);
    if (!c) return;
    t_add(t, c);
    HeapFree(GetProcessHeap(), 0, c);
}

void report_write(proc *p, int why, const WCHAR *tree, const WCHAR *events, WCHAR *sentence, SIZE_T cch)
{
    text t = { NULL, 0, 0 }, need = { NULL, 0, 0 };
    const WCHAR *b = base_name(p->exe), *words = crash_words(p->code);
    WCHAR when[24], end[24], s[600], ver[64] = L"", layer[600] = L"", miss[400] = L"", alone[400] = L"";
    vx_watch *n = notes_of(p);
    DWORD ran = (DWORD)((p->ended_at - p->started) / 10000), code = p->code, i;
    BOOL has[VX_CPU_N], off[VX_CPU_N], package = p->kind == 'i';
    WCHAR cpu_why[100] = L"";
    pe_head h = { 0, 0, 0, 0, FALSE };
    int set = -1;

    cpu_has(has, off);
    if (n && crash_really(code, (DWORD)n->code) != code) words = crash_words(code = (DWORD)n->code);
    if (n && n->nbytes && (DWORD)n->code == 0xC000001D) set = instruction_set(n->bytes, n->nbytes, p->is64);
    if (p->crashed && n && n->code && !crash_code(code)) { code = (DWORD)n->code; words = crash_words(code); }
    if (p->token && ImpersonateLoggedOnUser(p->token)) {
        h = head_of(p->exe);
        version_of(p->exe, ver);
        RevertToSelf();
    }
    if (!package && (why == WHY_NO_START || why == WHY_EARLY || code == 0xC06D007E || code == 0xC06D007F)) needs(p, miss, 400, &need);
    vx_wcscpyn(alone, miss, 400);
    if (miss[0] && (p->kind == 'm' || p->kind == 's') && has_i(miss, L"!") && !needs_ucrt(miss)) windows_named(events, miss, 400);

    /* what happened, in a sentence */
    if (set >= 0) wsprintfW(cpu_why, L"it uses %s, which the processor has and this Windows cannot run", cpu_names[set]);
    switch (why) {
    case WHY_NO_START: wsprintfW(sentence, L"%.60s could not start: %.150s.", b, needs_ucrt(miss) ? L"it needs Microsoft's Universal C Runtime (update KB2999226)" :
                                   miss[0] ? miss : words ? words : L"Windows could not load it"); break;
    case WHY_CRASH:    wsprintfW(sentence, L"%.60s stopped unexpectedly: %.150s.", b, set >= 0 && !has[set] ? (off[set] ? cpu_why : L"it needs a newer processor") :
                                 words ? words : L"it ended with an error"); break;
    case WHY_SETUP:    wsprintfW(sentence, package ? L"The package %.60s was not installed (Windows Installer code %d)." :
                                 L"The setup %.60s ended with an error (code %d).", b, p->code); break;
    default:           wsprintfW(sentence, L"%.60s closed right after it started (code %d).", b, p->code);
    }

    t_add(&t, L"VistaExt error report\r\n=====================\r\n");
    title(&t, L"What happened");
    lines(&t, sentence);
    if (why == WHY_SETUP) {
        system_words(p->code, s, 500);
        if (s[0]) { t_add(&t, L"  Windows' words for that number: "); t_add(&t, s); t_add(&t, L"\r\n"); }
    }
    if (n && n->message[0]) item(&t, L"  Its last message: ", n->message);
    title(&t, L"What you can do");
    advice(p, why, miss, set, set >= 0 && has[set], set >= 0 && off[set], n ? n->where : NULL, &t);

    title(&t, L"The program");
    item(&t, L"  File          ", p->exe);
    if (h.ok)
        t_f(&t, L"  Kind          %s, %s, made for Windows %u.%u%s%s\r\n", h.machine == IMAGE_FILE_MACHINE_AMD64 ? L"64-bit" :
            h.machine == IMAGE_FILE_MACHINE_I386 ? L"32-bit" : L"for another processor", p->gui ? L"with windows" : L"console", h.maj, h.min,
            ver[0] ? L", version " : L"", ver);
    t_f(&t, L"  VistaExt      %s\r\n", p->kind == 'w' ? L"watches it (a setup that runs by itself; nothing of it is changed)" :
        p->kind == 's' ? L"runs it (a setup)" : p->kind == 'm' ? L"runs it" :
        p->kind == 'i' ? L"looked at it first (a package)" :
        p->kind == 'p' ? L"did not run it (failed before starting)" : L"does not run it (another program it runs started it)");
    if (p->token && ImpersonateLoggedOnUser(p->token)) {             /* (this user's own setting comes before the machine's) */
        vx_lookup_layer(p->exe, layer, 600);
        RevertToSelf();
    } else vx_lookup_layer(p->exe, layer, 600);
    if (layer[0]) item(&t, L"  Settings      ", layer);
    time_text(p->started, when, L"%04u-%02u-%02u %02u:%02u:%02u");
    time_text(p->ended_at, end, L"%04u-%02u-%02u %02u:%02u:%02u");
    t_f(&t, L"  Started       %s\r\n  Ended         %s, after %u.%u s\r\n", when, end, ran / 1000, ran % 1000 / 100);
    if (p->kind == 'p' && !p->code) t_add(&t, L"  Exit code     (did not start)\r\n");
    else t_f(&t, L"  Exit code     %d (0x%08X)%s%s\r\n", p->code, p->code, crash_words(p->code) ? L": " : L"", crash_words(p->code) ? crash_words(p->code) : L"");
    if (p->cmd[0]) { t_add(&t, L"  Command line  "); t_command(&t, p->cmd); t_add(&t, L"\r\n"); }

    if (n && (n->where[0] || n->nbytes)) {
        title(&t, p->crashed || why == WHY_CRASH ? L"Where it stopped" : L"The last error inside it (it may have dealt with that one)");
        t_f(&t, L"  Error         0x%08X%s%s\r\n", n->code, crash_words((DWORD)n->code) ? L", " : L"", crash_words((DWORD)n->code) ? crash_words((DWORD)n->code) : L"");
        item(&t, L"  Place         ", n->where[0] ? n->where : L"?");
        if (n->nbytes) {
            t_add(&t, L"  Instruction  ");
            for (i = 0; i < n->nbytes; i++) t_f(&t, L" %02x", n->bytes[i]);
            if (set == -2) t_add(&t, L"  (put there to stop the program: a check inside it failed)");
            else if (set >= 0) t_f(&t, L"  (%s: %s)", cpu_names[set], has[set] ? L"this processor has it" :
                                                  off[set] ? L"this processor has it, this Windows cannot use it" : L"this processor does not have it");
            t_add(&t, L"\r\n");
        }
        if (p->crashed) t_add(&t, L"  More in stack.txt, and for a debugger in crash.dmp (if they are there; that one is a piece of the program's memory: VistaExt does not copy it to other drives).\r\n");
    }
    if (p->said[0]) { title(&t, L"Messages it showed"); lines(&t, p->said); }
    if (n && n->nmissing) {
        title(&t, L"What it asked Windows for while running, and did not get (the last one is at the end; programs often ask in vain and go on)");
        for (i = n->nmissing > VX_MISSING ? n->nmissing - VX_MISSING : 0; i < n->nmissing; i++)
            if (n->missing[i % VX_MISSING][0]) item(&t, L"  ", n->missing[i % VX_MISSING]);
    }
    if (need.p) {
        title(&t, L"What it needs at start, and what VistaExt does about it");
        item(&t, L"  Without VistaExt: ", alone[0] ? alone : L"nothing it needs at start is missing");
        t_add(&t, need.p);
    }
    if (tree) { title(&t, L"What ran (the one this report is about has a >)"); t_add(&t, tree); }
    if (IS_SETUP(p)) setup_logs(p, &t);
    if (events && events[0]) { title(&t, L"Windows' own error log"); t_add(&t, events); }
    own_log(p, &t);
    this_pc(&t);
    if (t.p) report_append(p->dir, t.p);
    t_free(&t);
    t_free(&need);
    if (n) HeapFree(GetProcessHeap(), 0, n);
}
