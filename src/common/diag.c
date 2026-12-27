/* The diagnostics folder (see diag.h). */
#include "vx.h"
#include "private.h"
#include "diag.h"
#include <shlobj.h>
#include <sddl.h>
#include <aclapi.h>
#ifndef PROTECTED_DACL_SECURITY_INFORMATION
#define PROTECTED_DACL_SECURITY_INFORMATION 0x80000000L   /* winnt.h; missing from Wine's headers */
#endif

static const char g_readme[] =
    "VistaExt Diagnostics\r\n"
    "====================\r\n"
    "\r\n"
    "VistaExt writes what goes wrong on this PC into this folder, as it happens:\r\n"
    "\r\n"
    "  errors\\          error reports, a folder each, made when a setup or program\r\n"
    "                   VistaExt runs crashes, cannot start, or ends with an\r\n"
    "                   error. Start with report.txt in the newest one. Turn\r\n"
    "                   them off in the menu of the icon next to the clock\r\n"
    "  programs.log     which setups and programs ran, and how they ended\r\n"
    "  events.log       Windows' own error reports (a program crashed, hung, or\r\n"
    "                   could not start), whether VistaExt runs that program,\r\n"
    "                   and whether a VistaExt file was involved\r\n"
    "  decisions.log    which programs VistaExt set up, and which it left\r\n"
    "                   alone because they run on this Windows by themselves\r\n"
    "  report-<date>\\   a full snapshot, made with \"Save diagnostics\" in the\r\n"
    "                   VistaExt window (Start menu) or the tray icon's menu;\r\n"
    "                   it also has each user's crash log\r\n"
    "\r\n"
    "To report a problem: use the program until it goes wrong, click\r\n"
    "\"Save diagnostics\", then copy this whole folder (for example to a USB\r\n"
    "stick) and send it. Every user can read and copy it, except the error\r\n"
    "reports of other users; only VistaExt (as administrator) writes to it.\r\n"
    "\r\n"
    "Privacy: user names, the PC's name, e-mail addresses, passwords and account\r\n"
    "numbers are replaced by *** as far as VistaExt recognizes them. The names of\r\n"
    "programs stay, and so does what those wrote. crash.dmp files are memory of\r\n"
    "programs that crashed and can contain what you were doing in them, such as web\r\n"
    "pages: do not send them to anybody you do not trust. Look through the rest,\r\n"
    "and delete what you do not want to share, before sending it.\r\n"
    "\r\n"
    "Uninstalling VistaExt keeps this folder. Delete it when you no longer need it.\r\n";

/* Owner Administrators; SYSTEM and Administrators full control, Users read
 * and list (inherited by everything inside); protected: nothing inherited
 * from ProgramData, where every user may create files. */
#define DIAG_SDDL L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1200a9;;;BU)"

/* A regular file with one name: not a link a user planted. */
static BOOL plain_file(HANDLE f)
{
    BY_HANDLE_FILE_INFORMATION fi;
    return GetFileInformationByHandle(f, &fi) && fi.nNumberOfLinks == 1 &&
           !(fi.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY));
}

/* Is the folder (opened without following a link) VistaExt's already:
 * owned by Administrators, with a protected access list? */
static BOOL already_ours(HANDLE h)
{
    PSECURITY_DESCRIPTOR sd = NULL;
    PSID owner = NULL;
    SECURITY_DESCRIPTOR_CONTROL ctl = 0;
    DWORD rev;
    BOOL ok = FALSE;
    if (GetSecurityInfo(h, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, NULL, NULL,
                        NULL, &sd) != ERROR_SUCCESS) return FALSE;
    ok = owner && IsWellKnownSid(owner, WinBuiltinAdministratorsSid) && GetSecurityDescriptorControl(sd, &ctl, &rev) &&
         (ctl & SE_DACL_PROTECTED);
    LocalFree(sd);
    return ok;
}

/* Make <d> VistaExt's. Created with the protected list. One that is there
 * already and is not VistaExt's (made by a user before VistaExt was
 * installed, or a link planted there) is moved aside - never changed by
 * name, which a link swapped in between would redirect - and a new one is
 * made: nothing a user put there comes along. */
static BOOL secure_dir(const WCHAR *d)
{
    PSECURITY_DESCRIPTOR sd = NULL;
    SECURITY_ATTRIBUTES sa;
    BOOL ok = FALSE;
    HANDLE h;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(DIAG_SDDL, SDDL_REVISION_1, &sd, NULL)) return FALSE;
    h = CreateFileW(d, READ_CONTROL, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        BY_HANDLE_FILE_INFORMATION fi;
        BOOL mine = GetFileInformationByHandle(h, &fi) && (fi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                    !(fi.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && already_ours(h);
        CloseHandle(h);
        if (mine) { LocalFree(sd); return TRUE; }
        {   /* not VistaExt's: out of the way (a link is moved as the link) */
            WCHAR aside[MAX_PATH + 40];
            vx_wcscpyn(aside, d, MAX_PATH + 40);
            vx_wcscatn(aside, L".old-", MAX_PATH + 40);
            vx_cat_num(aside, MAX_PATH + 40, GetTickCount());
            if (!MoveFileExW(d, aside, 0) && !RemoveDirectoryW(d)) { LocalFree(sd); return FALSE; }
        }
    }
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = sd;
    sa.bInheritHandle = FALSE;
    ok = CreateDirectoryW(d, &sa);           /* fails if one was put there meanwhile: then not used */
    LocalFree(sd);
    return ok;
}

static void write_new(const WCHAR *path, const char *text, DWORD len)
{
    HANDLE f = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    DWORD w;
    if (f == INVALID_HANDLE_VALUE) return;
    WriteFile(f, "\xEF\xBB\xBF", 3, &w, NULL);
    WriteFile(f, text, len, &w, NULL);
    CloseHandle(f);
}

/* A shared folder's path (Microsoft Learn: SHGetKnownFolderPath, Vista and
 * later; SHGetFolderPath is its deprecated wrapper). The string Windows
 * allocates is freed with CoTaskMemFree, looked up in ole32 (which the call
 * itself loads), so the programs using this need not import ole32. */
static const GUID g_fid_programdata = { 0x62AB5D82, 0xFDC1, 0x4DC3, { 0xA9, 0xDD, 0x07, 0x0D, 0x1D, 0x49, 0x5D, 0x97 } };
static const GUID g_fid_commonprograms = { 0x0139D44E, 0x6AFE, 0x49F2, { 0x86, 0x90, 0x3D, 0xAF, 0xCA, 0xE6, 0xFF, 0xB8 } };

BOOL vx_shared_folder(int which, WCHAR *out)
{
    PWSTR p = NULL;
    HMODULE ole;
    void (WINAPI *free_fn)(LPVOID);
    BOOL ok;
    out[0] = 0;
    ok = SUCCEEDED(SHGetKnownFolderPath(which == VX_FOLDER_COMMON_PROGRAMS ? &g_fid_commonprograms : &g_fid_programdata,
                                        0, NULL, &p)) && p && vx_wcslen(p) < MAX_PATH;
    if (ok) vx_wcscpyn(out, p, MAX_PATH);
    if (p && (ole = GetModuleHandleW(L"ole32.dll")) &&
        (free_fn = (void (WINAPI *)(LPVOID))(void *)GetProcAddress(ole, "CoTaskMemFree")))
        free_fn(p);
    return ok;
}

BOOL vx_diag_dir(WCHAR *out)
{
    WCHAR readme[MAX_PATH + 20];
    if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, out)) return FALSE;
    vx_wcscatn(out, L"\\VistaExt Diagnostics", MAX_PATH);
    /* each time (one look at the folder): an administrator may have deleted it since, as its README says, and
     * then any user can put one of their own there, or a link, which the service would write and delete through */
    if (!secure_dir(out)) return FALSE;
    vx_wcscpyn(readme, out, MAX_PATH + 20);
    vx_wcscatn(readme, L"\\README.txt", MAX_PATH + 20);
    if (GetFileAttributesW(readme) == INVALID_FILE_ATTRIBUTES) write_new(readme, g_readme, sizeof(g_readme) - 1);
    return TRUE;
}

/* append; with <only_plain>, a file that is a link (or has several names)
 * is not written through */
static void append(const WCHAR *path, const WCHAR *text, BOOL only_plain)
{
    WCHAR old[MAX_PATH + 90];
    char *u8;
    int len;
    HANDLE f;
    DWORD w, flags = only_plain ? FILE_FLAG_OPEN_REPARSE_POINT : 0;
    WCHAR *t = vx_private_copy(text);          /* reports and logs are sent to others: no names, no passwords */
    if (!t) return;
    len = WideCharToMultiByte(CP_UTF8, 0, t, -1, NULL, 0, NULL, NULL);
    if (len <= 1 || !(u8 = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)len))) { HeapFree(GetProcessHeap(), 0, t); return; }
    WideCharToMultiByte(CP_UTF8, 0, t, -1, u8, len, NULL, NULL);
    HeapFree(GetProcessHeap(), 0, t);
    f = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, flags, NULL);
    if (f != INVALID_HANDLE_VALUE && only_plain && !plain_file(f)) { CloseHandle(f); f = INVALID_HANDLE_VALUE; }
    if (f != INVALID_HANDLE_VALUE) {
        DWORD hi = 0, sz = GetFileSize(f, &hi);
        if ((sz != INVALID_FILE_SIZE || GetLastError() == NO_ERROR) && (hi || sz > 2u * 1024 * 1024)) {   /* keep one older file */
            CloseHandle(f);
            vx_wcscpyn(old, path, MAX_PATH + 90);
            vx_wcscatn(old, L".old", MAX_PATH + 90);
            MoveFileExW(path, old, MOVEFILE_REPLACE_EXISTING);
            f = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, flags, NULL);
            if (f != INVALID_HANDLE_VALUE && only_plain && !plain_file(f)) { CloseHandle(f); f = INVALID_HANDLE_VALUE; }
        }
    }
    if (f != INVALID_HANDLE_VALUE) {
        DWORD hi = 0, sz = GetFileSize(f, &hi);
        if (sz == 0 && hi == 0) WriteFile(f, "\xEF\xBB\xBF", 3, &w, NULL);
        WriteFile(f, u8, (DWORD)len - 1, &w, NULL);
        CloseHandle(f);
    }
    HeapFree(GetProcessHeap(), 0, u8);
}

void vx_diag_append(const WCHAR *name, const WCHAR *text)
{
    WCHAR path[MAX_PATH + 80];
    if (!vx_diag_dir(path)) return;
    vx_wcscatn(path, L"\\", MAX_PATH + 80);
    vx_wcscatn(path, name, MAX_PATH + 80);
    append(path, text, TRUE);
}

void vx_append_utf8(const WCHAR *path, const WCHAR *text) { append(path, text, FALSE); }
