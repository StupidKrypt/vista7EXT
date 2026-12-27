/* runtimes.c - `vxctl runtimes get [--from <folder>] | remove | status`
 *
 * Vista only (src/common/runtimes.h): Microsoft's newest Visual C++ runtime
 * (14.44.35211) and d3dcompiler_47.dll, for the programs VistaExt runs, as
 * copies under VistaExt's names in System32 (and SysWOW64 on 64-bit Vista).
 *
 *   get       [--only vcredist|d3dcompiler] the two parts are independent: the
 *             Visual C++ runtime (VC_redist) and the shader compiler (KB4019990).
 *             Downloads Microsoft's files (or takes them from --from <folder>),
 *             checks every one's SHA-256 before anything is unpacked, unpacks
 *             them, checks each DLL's machine and version, and puts the copies
 *             in place. Copies that are there and right already are kept and
 *             nothing is downloaded.
 *   remove    deletes the copies (a copy in use: renamed aside, deleted at the
 *             next restart) and the list.
 *   status    which copies are there.
 *
 * Exit codes: 0 done, 1 not needed on this Windows (or a copy missing, for
 * status), 2 a download failed or a file is missing from --from, 3 a file's
 * SHA-256 differs, 4 unpacking failed, 5 not run as administrator. A part
 * whose files came and unpacked is put in place even if the other part failed
 * (the exit code then says what failed).
 * The copies' full paths go to runtimes.txt in VistaExt's folder (OEM code
 * page, one a line), which uninstall.cmd reads. */
#include "runtimes_int.h"
#include <sddl.h>
#include "../common/console.h"
#include "../common/change.h"
#include "../common/diag.h"

typedef struct { const WCHAR *orig, *priv; BOOL x64only; } rtdll;
static const rtdll g_dlls[] = {
#define VX_RTDLL(dll, priv, x64only) { VX_W(#dll) L".dll", VX_W(#priv) L".dll", x64only },
    VX_RTDLLS
#undef VX_RTDLL
    { NULL, NULL, FALSE }
};
static const vx_rt_download g_dl[] = VX_RT_DOWNLOADS;
#define NDL (sizeof(g_dl) / sizeof(g_dl[0]))

#if VX_OS < 601
/* the system folders that get copies: [0] the native one (System32), [1]
 * SysWOW64 on 64-bit Windows ("" on 32-bit) */
static void sys_dirs(WCHAR native[MAX_PATH], WCHAR wow[MAX_PATH])
{
    GetSystemDirectoryW(native, MAX_PATH);
    wow[0] = 0;
#ifdef _WIN64
    if (!GetSystemWow64DirectoryW(wow, MAX_PATH)) wow[0] = 0;
#endif
}

static BOOL is64(void)
{
#ifdef _WIN64
    return TRUE;
#else
    return FALSE;
#endif
}

/* VistaExt's folder, in the 64-bit Program Files (as the setup's vx_folder) */
static void vx_dir(WCHAR *out)
{
    HKEY k;
    DWORD t = 0, n = (MAX_PATH - 20) * sizeof(WCHAR);
    out[0] = 0;
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion", 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        if (RegQueryValueExW(k, L"ProgramFilesDir", NULL, &t, (BYTE *)out, &n) || t != REG_SZ) n = 0;
        out[n / sizeof(WCHAR)] = 0;
        RegCloseKey(k);
    }
    if (!out[0]) GetEnvironmentVariableW(L"ProgramFiles", out, MAX_PATH);
    vx_wcscatn(out, L"\\VistaExt", MAX_PATH);
}

static void join(WCHAR *out, const WCHAR *dir, const WCHAR *name)
{
    vx_wcscpyn(out, dir, MAX_PATH);
    vx_wcscatn(out, L"\\", MAX_PATH);
    vx_wcscatn(out, name, MAX_PATH);
}

/* can this process write the system folder? (On Vista: only elevated.) Asked
 * by trying, so a 45 MB download never ends in "access denied". */
static BOOL can_write_system(void)
{
    WCHAR dirs[2][MAX_PATH], p[MAX_PATH];
    HANDLE f;
    sys_dirs(dirs[0], dirs[1]);
    join(p, dirs[0], L"vxrt-write-test.tmp");
    f = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    CloseHandle(f);
    return TRUE;
}

static BOOL is_d3dc(const rtdll *d) { return !vx_wcsicmp(d->orig, L"d3dcompiler_47.dll"); }

static BOOL right_file(const WCHAR *path, const rtdll *d, BOOL x64)
{
    return rt_pe_is(path, x64 ? IMAGE_FILE_MACHINE_AMD64 : IMAGE_FILE_MACHINE_I386,
                    is_d3dc(d) ? VX_RT_D3DC_MS : VX_RT_VERSION_MS, is_d3dc(d) ? VX_RT_D3DC_LS : VX_RT_VERSION_LS);
}

/* parts: VX_RT_VCREDIST (1) and VX_RT_KB (2), as a mask */
static int part_of(const rtdll *d) { return is_d3dc(d) ? VX_RT_KB : VX_RT_VCREDIST; }

/* every copy of these parts there and right? */
static BOOL all_right(int parts)
{
    WCHAR dirs[2][MAX_PATH], p[MAX_PATH];
    const rtdll *d;
    int k;
    sys_dirs(dirs[0], dirs[1]);
    for (k = 0; k < 2; k++) {
        BOOL x64 = k == 0 && is64();
        if (!dirs[k][0]) continue;
        for (d = g_dlls; d->orig; d++) {
            if ((d->x64only && !x64) || !(part_of(d) & parts)) continue;
            join(p, dirs[k], d->priv);
            if (!right_file(p, d, x64)) return FALSE;
        }
    }
    return TRUE;
}

/* a file the system folder may have in use: replaced through a new name, the
 * old one renamed aside and deleted at the next restart (as install.cmd) */
static BOOL out_of_the_way(const WCHAR *path)
{
    WCHAR aside[MAX_PATH + 16];
    int i;
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES || DeleteFileW(path)) return TRUE;
    for (i = 1; i < 100; i++) {
        wsprintfW(aside, L"%s.vxold%d", path, i);
        if (GetFileAttributesW(aside) != INVALID_FILE_ATTRIBUTES && !DeleteFileW(aside)) continue;
        if (MoveFileExW(path, aside, 0)) {
            MoveFileExW(aside, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
            return TRUE;
        }
    }
    return FALSE;
}

static BOOL place(const WCHAR *from, const WCHAR *to)
{
    WCHAR tmp[MAX_PATH + 8];
    wsprintfW(tmp, L"%s.vxnew", to);
    if (!CopyFileW(from, tmp, FALSE)) return FALSE;
    if (MoveFileExW(tmp, to, MOVEFILE_REPLACE_EXISTING)) return TRUE;
    if (out_of_the_way(to) && MoveFileExW(tmp, to, 0)) return TRUE;
    DeleteFileW(tmp);
    return FALSE;
}

static void remove_tree(const WCHAR *dir)
{
    WCHAR pat[MAX_PATH], p[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    join(pat, dir, L"*");
    if ((h = FindFirstFileW(pat, &fd)) != INVALID_HANDLE_VALUE) {
        do {
            if (fd.cFileName[0] == '.') continue;
            join(p, dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {        /* a link: itself, not what it leads to */
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveDirectoryW(p); else DeleteFileW(p);
            } else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_tree(p);
            else DeleteFileW(p);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}

/* A new folder that only administrators can write to, in Windows' own Temp (a
 * folder in ProgramData could belong to any user, who could then exchange a
 * checked file before it is copied into System32). */
static BOOL private_folder(WCHAR *out)
{
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, FALSE };
    WCHAR win[MAX_PATH];
    UINT n = GetSystemWindowsDirectoryW(win, MAX_PATH - 60);
    BOOL ok = FALSE;
    int i;
    if (!n || n >= MAX_PATH - 60 ||
        !ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)", SDDL_REVISION_1,
                                                              &sa.lpSecurityDescriptor, NULL)) return FALSE;
    for (i = 0; i < 16 && !ok; i++) {
        wsprintfW(out, L"%s\\Temp\\VistaExt.%u.%u", win, GetCurrentProcessId(), GetTickCount() + (DWORD)i);
        ok = CreateDirectoryW(out, &sa);
    }
    LocalFree(sa.lpSecurityDescriptor);
    return ok;
}

static BOOL write_list(void)
{
    WCHAR dirs[2][MAX_PATH], p[MAX_PATH], list[MAX_PATH];
    const rtdll *d;
    HANDLE f;
    int k;
    BOOL ok = TRUE;
    vx_dir(list);
    CreateDirectoryW(list, NULL);
    vx_wcscatn(list, L"\\" VX_RT_LIST, MAX_PATH);
    f = CreateFileW(list, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    sys_dirs(dirs[0], dirs[1]);
    for (k = 0; k < 2; k++) {
        if (!dirs[k][0]) continue;
        for (d = g_dlls; d->orig; d++) {
            char line[MAX_PATH * 2 + 4];
            DWORD put;
            int n;
            if (d->x64only && !(k == 0 && is64())) continue;
            join(p, dirs[k], d->priv);
            if (!right_file(p, d, k == 0 && is64())) continue;
            n = WideCharToMultiByte(CP_OEMCP, 0, p, -1, line, sizeof(line) - 2, NULL, NULL);
            if (n <= 0) { ok = FALSE; continue; }
            line[n - 1] = '\r'; line[n] = '\n';
            ok &= WriteFile(f, line, n + 1, &put, NULL);
        }
    }
    CloseHandle(f);
    return ok;
}

int vx_runtimes_get(const WCHAR *from_dir, int parts)
{
    WCHAR work[MAX_PATH], stage[2][MAX_PATH], dirs[2][MAX_PATH], src[MAX_PATH], dst[MAX_PATH];
    WCHAR files[NDL][MAX_PATH];
    BOOL want[NDL];
    const rtdll *d;
    unsigned i;
    int k, rc = 0, ok_parts;
    if (!parts) parts = VX_RT_VCREDIST | VX_RT_KB;
    if (all_right(parts)) { con_print(L"Microsoft's runtimes for the programs VistaExt runs are already there.\r\n"); return 0; }
    /* what this Windows needs: 64-bit Vista both runtimes and the x64 update
     * (it has the 32-bit d3dcompiler_47.dll too), 32-bit Vista the x86 ones */
    for (i = 0; i < NDL; i++)
        want[i] = (g_dl[i].kind & parts) &&
                  (is64() ? (g_dl[i].kind == VX_RT_VCREDIST || g_dl[i].arch == VX_RT_X64) : g_dl[i].arch == VX_RT_X86);
    if (!can_write_system()) { con_print(L"Run this as administrator.\r\n"); return 5; }

    if (!private_folder(work)) { con_print(L"No folder for the downloads could be made (error %d).\r\n", (int)GetLastError()); return 2; }
    ok_parts = parts;
    for (i = 0; i < NDL; i++) {
        if (!want[i]) continue;
        join(files[i], from_dir ? from_dir : work, g_dl[i].file);
        if (from_dir) {
            /* a copy in the private folder: what is checked is what is unpacked */
            WCHAR given[MAX_PATH];
            vx_wcscpyn(given, files[i], MAX_PATH);
            join(files[i], work, g_dl[i].file);
            if (!CopyFileW(given, files[i], FALSE)) {
                con_print(GetFileAttributesW(given) == INVALID_FILE_ATTRIBUTES ? L"Missing: %s\r\n" : L"Cannot be read: %s\r\n", given);
                ok_parts &= ~g_dl[i].kind;
                rc = 2;
            } else SetFileAttributesW(files[i], FILE_ATTRIBUTE_NORMAL);
        } else if (!rt_sha256_ok(files[i], g_dl[i].sha256)) {
            con_print(L"Downloading %s ...\r\n", g_dl[i].file);
            if (!rt_download(g_dl[i].url, files[i])) {
                con_print(L"The download failed: %s\r\n", g_dl[i].url);
                ok_parts &= ~g_dl[i].kind;
                rc = 2;
            }
        }
    }
    /* every file checked before anything is unpacked: a wrong file stops
     * everything (it is not a network hiccup) */
    for (i = 0; i < NDL; i++) {
        if (!want[i] || !(ok_parts & g_dl[i].kind) || rt_sha256_ok(files[i], g_dl[i].sha256)) continue;
        con_print(L"%s is not the expected file (its SHA-256 differs): nothing was installed.\r\n", files[i]);
        remove_tree(work);
        return 3;
    }

    join(stage[0], work, L"x64");
    join(stage[1], work, L"x86");
    for (k = 0; k < 2; k++) { remove_tree(stage[k]); CreateDirectoryW(stage[k], NULL); }
    for (i = 0; i < NDL; i++) {
        BOOL ok;
        if (!want[i] || !(ok_parts & g_dl[i].kind)) continue;
        con_print(L"Unpacking %s ...\r\n", g_dl[i].file);
        if (g_dl[i].kind == VX_RT_VCREDIST) ok = rt_unpack_vcredist(files[i], stage[g_dl[i].arch == VX_RT_X64 ? 0 : 1]);
        else ok = g_dl[i].arch == VX_RT_X64 ? rt_unpack_kb(files[i], stage[0], stage[1]) : rt_unpack_kb(files[i], NULL, stage[1]);
        if (!ok) { con_print(L"Unpacking %s failed.\r\n", g_dl[i].file); ok_parts &= ~g_dl[i].kind; rc = 4; }
    }
    /* every DLL of a part checked before any of that part is put in place */
    for (k = 0; k < 2; k++) {
        BOOL x64 = k == 0;
        if (x64 && !is64()) continue;
        for (d = g_dlls; d->orig; d++) {
            if ((d->x64only && !x64) || !(ok_parts & part_of(d))) continue;
            join(src, stage[k], d->orig);
            if (!right_file(src, d, x64)) { con_print(L"Not the expected file: %s\r\n", src); ok_parts &= ~part_of(d); rc = 4; }
        }
    }
    sys_dirs(dirs[0], dirs[1]);
    for (k = 0; k < 2; k++) {
        /* stage[0] (x64) feeds System32 on 64-bit Vista; on 32-bit Vista
         * System32 gets stage[1] (x86) */
        const WCHAR *from = is64() ? stage[k] : stage[1];
        BOOL x64 = k == 0 && is64();
        if (!dirs[k][0]) continue;
        for (d = g_dlls; d->orig; d++) {
            if ((d->x64only && !x64) || !(ok_parts & part_of(d))) continue;
            join(src, from, d->orig);
            join(dst, dirs[k], d->priv);
            if (!place(src, dst)) { con_print(L"Could not write %s\r\n", dst); rc = 4; }
        }
    }
    if (ok_parts && !write_list()) con_print(L"Warning: could not write %s.\r\n", VX_RT_LIST);
    remove_tree(work);
    if (ok_parts & parts & VX_RT_VCREDIST)
        con_print(L"Microsoft's Visual C++ runtime 14.44 is in place for the programs VistaExt runs.\r\n");
    if (ok_parts & parts & VX_RT_KB)
        con_print(L"Microsoft's shader compiler (d3dcompiler_47) is in place for the programs VistaExt runs.\r\n");
    return rc;
}

int vx_runtimes_remove(void)
{
    WCHAR dirs[2][MAX_PATH], p[MAX_PATH], list[MAX_PATH];
    const rtdll *d;
    int k, left = 0;
    if (!can_write_system()) { con_print(L"Run this as administrator.\r\n"); return 5; }
    /* by VistaExt's own names in both folders (also when the list is lost) */
    sys_dirs(dirs[0], dirs[1]);
    for (k = 0; k < 2; k++) {
        if (!dirs[k][0]) continue;
        for (d = g_dlls; d->orig; d++) {
            join(p, dirs[k], d->priv);
            if (!out_of_the_way(p)) { con_print(L"Could not remove %s\r\n", p); left++; }
        }
    }
    vx_dir(list);
    vx_wcscatn(list, L"\\" VX_RT_LIST, MAX_PATH);
    DeleteFileW(list);
    return left ? 4 : 0;
}

int vx_runtimes_status(void)
{
    WCHAR dirs[2][MAX_PATH], p[MAX_PATH];
    const rtdll *d;
    int k, missing = 0;
    sys_dirs(dirs[0], dirs[1]);
    for (k = 0; k < 2; k++) {
        BOOL x64 = k == 0 && is64();
        if (!dirs[k][0]) continue;
        for (d = g_dlls; d->orig; d++) {
            BOOL ok;
            if (d->x64only && !x64) continue;
            join(p, dirs[k], d->priv);
            ok = right_file(p, d, x64);
            missing += !ok;
            con_print(L"%s  %s (%s)\r\n", ok ? L"there  " : L"MISSING", p, d->orig);
        }
    }
    return missing ? 1 : 0;
}
#else
int vx_runtimes_get(const WCHAR *from_dir, int parts)
{
    con_print(L"Not needed on this Windows: Microsoft's own Visual C++ setup and KB4019990 install here.\r\n");
    return 1;
}
int vx_runtimes_remove(void) { return 0; }
int vx_runtimes_status(void) { return vx_runtimes_get(NULL, 0); }
#endif
