/* copydiag.c - "Copy diagnostics automatically": what VistaExt saves about problems is copied to one USB
 * drive the user has chosen, or to a folder.
 *
 * Done by the icon, as the signed-in user: it can read and write what that user can, no more. When:
 *   - a report or snapshot appeared in the diagnostics folder and nothing was added for SETTLE_MS
 *   - the chosen drive is plugged in
 *   - the icon starts, and "Copy now"
 * Only files that are new or changed are copied; nothing is ever deleted there. Crash dumps (a program's memory) stay on the PC. No polling: Windows tells
 * about new names in the folder (not about every line added to a log).
 * A drive is known by its volume's serial number: its letter can change, and another stick gets nothing.
 *   <drive or folder>\VistaExt Diagnostics\<PC name>\...
 * The choice: HKCU\SOFTWARE\VistaExt\Tray, CopyMode (0 off, 1 drive, 2 folder), CopyTo, CopyVolume. */
#include "vxtray_int.h"
#include "../common/diag.h"
#include "../common/ui.h"
#include <shellapi.h>
#include <shlobj.h>

#define KEY_TRAY  L"SOFTWARE\\VistaExt\\Tray"
#define SETTLE_MS 30000                      /* a report's crash dump takes up to 25 s */
#define ARRIVE_MS 3000
#define MAX_DRIVES 16

/* how a drive is connected (winioctl.h, IOCTL_STORAGE_QUERY_PROPERTY; not in Wine's headers) */
#define VX_STORAGE_QUERY 0x002D1400
#define VX_BUS_USB 7
typedef struct { DWORD property, query; BYTE more[4]; } storage_query;                   /* 0, 0: the device's description */
typedef struct { DWORD version, size; BYTE type, modifier, removable, queueing; DWORD vendor, product, revision, serial, bus; } storage_device;

typedef struct { DWORD mode, serial; WCHAR to[MAX_PATH]; } choice;
typedef struct { int why; choice c; DWORD copied, reports, failed, error; WCHAR to[MAX_PATH]; } job;

static HWND g_owner;
static HANDLE g_watch = INVALID_HANDLE_VALUE;
static BOOL g_running, g_again;
static int g_next;                           /* why the copy that waits is made */
static BOOL g_told;                          /* a failure was told; not again until one works */
static struct { WCHAR root[4]; DWORD serial; } g_drives[MAX_DRIVES];
static int g_ndrives;

/* ---- the choice ---- */
static void read_choice(choice *c)
{
    HKEY k;
    DWORD cb, type;
    vx_memset(c, 0, sizeof(*c));
    if (RegOpenKeyExW(HKEY_CURRENT_USER, KEY_TRAY, 0, KEY_QUERY_VALUE, &k)) return;
    cb = sizeof(DWORD);
    if (RegQueryValueExW(k, L"CopyMode", NULL, &type, (BYTE *)&c->mode, &cb) || type != REG_DWORD || c->mode > 2) c->mode = 0;
    cb = sizeof(DWORD);
    if (RegQueryValueExW(k, L"CopyVolume", NULL, &type, (BYTE *)&c->serial, &cb) || type != REG_DWORD) c->serial = 0;
    cb = sizeof(c->to) - sizeof(WCHAR);
    if (RegQueryValueExW(k, L"CopyTo", NULL, &type, (BYTE *)c->to, &cb) || type != REG_SZ) c->to[0] = 0;
    c->to[MAX_PATH - 1] = 0;
    RegCloseKey(k);
    if ((c->mode == 1 && !c->serial) || (c->mode == 2 && !c->to[0])) c->mode = 0;
}

static void save_choice(const choice *c)
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, KEY_TRAY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL)) return;
    RegSetValueExW(k, L"CopyMode", 0, REG_DWORD, (const BYTE *)&c->mode, sizeof(DWORD));
    RegSetValueExW(k, L"CopyVolume", 0, REG_DWORD, (const BYTE *)&c->serial, sizeof(DWORD));
    RegSetValueExW(k, L"CopyTo", 0, REG_SZ, (const BYTE *)c->to, (DWORD)(vx_wcslen(c->to) + 1) * sizeof(WCHAR));
    RegCloseKey(k);
}

/* ---- drives ---- */
/* a USB stick, or a hard disk on USB (which Windows calls fixed) */
static BOOL usb_drive(WCHAR letter)
{
    WCHAR root[4] = { letter, ':', '\\', 0 }, dev[7] = { '\\', '\\', '.', '\\', letter, ':', 0 };
    UINT t = GetDriveTypeW(root);
    storage_query q;
    union { storage_device d; BYTE room[1024]; } b;
    DWORD got = 0;
    HANDLE h;
    BOOL usb = FALSE;
    if (letter < 'C' || (t != DRIVE_REMOVABLE && t != DRIVE_FIXED)) return FALSE;       /* (A:, B: floppy disks) */
    h = CreateFileW(dev, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    vx_memset(&q, 0, sizeof(q));
    if (DeviceIoControl(h, VX_STORAGE_QUERY, &q, sizeof(q), &b, sizeof(b), &got, NULL) && got >= sizeof(b.d))
        usb = b.d.bus == VX_BUS_USB;
    CloseHandle(h);
    return usb;
}

static BOOL volume_of(const WCHAR *root, WCHAR *label, DWORD cch, DWORD *serial)
{
    label[0] = 0;
    return GetVolumeInformationW(root, label, cch, serial, NULL, NULL, NULL, 0) && *serial;
}

static BOOL find_drive(DWORD serial, WCHAR *root)
{
    DWORD have = GetLogicalDrives(), s;
    WCHAR label[MAX_PATH + 1], c;
    for (c = 'C'; c <= 'Z'; c++) {
        if (!(have >> (c - 'A') & 1) || !usb_drive(c)) continue;
        root[0] = c; root[1] = ':'; root[2] = '\\'; root[3] = 0;
        if (volume_of(root, label, MAX_PATH + 1, &s) && s == serial) return TRUE;
    }
    return FALSE;
}

/* ---- copying ---- */
static BOOL add(WCHAR *path, const WCHAR *name)
{
    SIZE_T n = vx_wcslen(path);
    if (n + vx_wcslen(name) + 2 > MAX_PATH) return FALSE;
    if (n && path[n - 1] != '\\') vx_wcscatn(path, L"\\", MAX_PATH);
    vx_wcscatn(path, name, MAX_PATH);
    return TRUE;
}

static ULONGLONG number(const FILETIME *t) { return ((ULONGLONG)t->dwHighDateTime << 32) | t->dwLowDateTime; }

/* there already, as it is here (FAT keeps times to 2 seconds) */
static BOOL same(const WCHAR *to, const WIN32_FIND_DATAW *fd)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    ULONGLONG x, y;
    if (!GetFileAttributesExW(to, GetFileExInfoStandard, &a) || a.nFileSizeLow != fd->nFileSizeLow || a.nFileSizeHigh != fd->nFileSizeHigh) return FALSE;
    x = number(&a.ftLastWriteTime); y = number(&fd->ftLastWriteTime);
    return (x > y ? x - y : y - x) <= 20000000;
}

static BOOL gone(DWORD e)                    /* no use to go on: the drive is out, full or write-protected */
{
    return e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL || e == ERROR_NOT_READY || e == ERROR_WRITE_PROTECT || e == ERROR_NO_SUCH_DEVICE ||
           e == ERROR_DEV_NOT_EXIST || e == ERROR_BAD_NETPATH || e == ERROR_NETNAME_DELETED || e == ERROR_DEVICE_NOT_CONNECTED || e == ERROR_PATH_NOT_FOUND;
}

static void copy_tree(const WCHAR *from, const WCHAR *to, const WCHAR *mask, int depth, job *j)
{
    WIN32_FIND_DATAW fd;
    WCHAR *p = HeapAlloc(GetProcessHeap(), 0, 2 * MAX_PATH * sizeof(WCHAR)), *q = p + MAX_PATH;
    HANDLE h;
    if (!p) return;
    vx_wcscpyn(p, from, MAX_PATH);
    if (!add(p, mask) || (h = FindFirstFileW(p, &fd)) == INVALID_HANDLE_VALUE) { HeapFree(GetProcessHeap(), 0, p); return; }      /* (another user's report: not readable) */
    if (!CreateDirectoryW(to, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) { j->failed++; j->error = GetLastError(); }
    else do {
        BOOL new_report;
        if (!vx_wcsicmp(fd.cFileName, L".") || !vx_wcsicmp(fd.cFileName, L"..") || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        vx_wcscpyn(p, from, MAX_PATH); vx_wcscpyn(q, to, MAX_PATH);
        if (!add(p, fd.cFileName) || !add(q, fd.cFileName)) { j->failed++; j->error = ERROR_FILENAME_EXCED_RANGE; continue; }
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (depth < 8 && mask[0] == '*' && !mask[1]) copy_tree(p, q, mask, depth + 1, j); continue; }
        if (vx_wcslen(fd.cFileName) > 4 && !vx_wcsicmp(fd.cFileName + vx_wcslen(fd.cFileName) - 4, L".dmp")) continue;
        if (same(q, &fd)) continue;
        new_report = !vx_wcsicmp(fd.cFileName, L"report.txt") && GetFileAttributesW(q) == INVALID_FILE_ATTRIBUTES;
        if (CopyFileW(p, q, FALSE)) { j->copied++; j->reports += new_report; }
        else {
            DWORD e = GetLastError();
            if (e == ERROR_ACCESS_DENIED || e == ERROR_SHARING_VIOLATION) {
                HANDLE r = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
                if (r == INVALID_HANDLE_VALUE) continue;                 /* not this user's, or being written: next time */
                CloseHandle(r);
            }
            j->failed++; j->error = e;
        }
    } while (!(j->failed && gone(j->error)) && FindNextFileW(h, &fd));
    FindClose(h);
    HeapFree(GetProcessHeap(), 0, p);
}

/* why = COPY_...; the result is in j */
static void copy_all(job *j)
{
    WCHAR from[MAX_PATH], to[MAX_PATH], pc[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD n = MAX_COMPUTERNAME_LENGTH + 1;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);      /* (no "insert a disk") */
    if (j->c.mode == 1) { if (!find_drive(j->c.serial, j->to)) { j->failed = 1; j->error = ERROR_NOT_READY; return; } }
    else vx_wcscpyn(j->to, j->c.to, MAX_PATH);
    vx_wcscpyn(to, j->to, MAX_PATH);
    if (!GetComputerNameW(pc, &n)) vx_wcscpyn(pc, L"PC", 3);
    if (GetFileAttributesW(to) == INVALID_FILE_ATTRIBUTES || !add(to, L"VistaExt Diagnostics")) { j->failed = 1; j->error = ERROR_PATH_NOT_FOUND; return; }
    if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, from)) return;
    add(from, L"VistaExt Diagnostics");
    if (!vx_wcsnicmp(to, from, vx_wcslen(from))) { j->failed = 1; j->error = ERROR_INVALID_PARAMETER; return; }      /* (into itself) */
    CreateDirectoryW(to, NULL);
    if (!add(to, pc)) { j->failed = 1; j->error = ERROR_FILENAME_EXCED_RANGE; return; }
    copy_tree(from, to, L"*", 0, j);
    if (j->failed && gone(j->error)) return;
    if (vx_shared_folder(VX_FOLDER_PROGRAMDATA, from) && add(from, L"VistaExt") && add(to, L"logs")) copy_tree(from, to, L"*.log", 0, j);
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, from)) && add(from, L"VistaExt") && add(to, L"user")) {
        copy_tree(from, to, L"*.log", 0, j);
    }
}

static DWORD WINAPI copier(LPVOID p)
{
    copy_all(p);
    if (!PostMessageW(g_owner, WM_COPIED, 0, (LPARAM)p)) HeapFree(GetProcessHeap(), 0, p);
    return 0;
}

static void start(int why)
{
    job *j;
    HANDLE t;
    if (g_running) { g_again = TRUE; if (why > g_next) g_next = why; return; }
    if (!(j = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*j)))) return;
    read_choice(&j->c);
    j->why = why;
    if (j->c.mode && (t = CreateThread(NULL, 0, copier, j, 0, NULL))) { CloseHandle(t); g_running = TRUE; }
    else HeapFree(GetProcessHeap(), 0, j);
}

static void soon(int why, DWORD ms)
{
    if (why > g_next) g_next = why;
    SetTimer(g_owner, ID_COPY, ms, NULL);
}

void copy_timer(void)
{
    int why = g_next;
    KillTimer(g_owner, ID_COPY);
    g_next = 0;
    start(why);
}

/* a copy ended: what to tell; FALSE: nothing */
BOOL copy_done(LPARAM lp, WCHAR *text, DWORD cch, BOOL *bad)
{
    job *j = (job *)lp;
    WCHAR line[MAX_PATH + 160];
    BOOL tell = FALSE;
    g_running = FALSE;
    *bad = j->failed != 0;
    if (j->failed) {
        /* the chosen drive is not plugged in: normal, unless the user asked */
        BOOL away = j->c.mode == 1 && !j->to[0];
        if (j->why == COPY_NOW || (!away && !g_told)) {
            if (away) vx_wcscpyn(line, L"The USB drive you chose is not plugged in. Diagnostics are copied when it is.", MAX_PATH + 160);
            else if (j->error == ERROR_DISK_FULL || j->error == ERROR_HANDLE_DISK_FULL) wsprintfW(line, L"There is not enough space on %.200s", j->to);
            else wsprintfW(line, L"%u file(s) could not be copied to %.200s (error %u). VistaExt tries again later.", j->failed, j->to, j->error);
            tell = TRUE;
        }
        if (!away) g_told = TRUE;
    } else {
        g_told = FALSE;
        if (j->reports) wsprintfW(line, L"%u new error report(s) copied to %.200s", j->reports, j->to);
        else if (j->copied) wsprintfW(line, L"%u file(s) copied to %.200s", j->copied, j->to);
        else wsprintfW(line, L"Everything is on %.200s already", j->to);
        tell = j->reports || j->why == COPY_NOW || (j->why == COPY_ARRIVED && j->copied);
    }
    if (tell) vx_wcscpyn(text, line, cch);
    HeapFree(GetProcessHeap(), 0, j);
    if (g_again) { int why = g_next; g_again = FALSE; g_next = 0; start(why); }
    return tell;
}

/* ---- when ---- */
/* new names in the diagnostics folder; it may not be there yet (looked for again when the icon wakes) */
HANDLE copy_watch(void)
{
    choice c;
    read_choice(&c);
    if (!c.mode) {
        if (g_watch != INVALID_HANDLE_VALUE) { FindCloseChangeNotification(g_watch); g_watch = INVALID_HANDLE_VALUE; }
    } else if (g_watch == INVALID_HANDLE_VALUE) {
        WCHAR d[MAX_PATH];
        if (vx_shared_folder(VX_FOLDER_PROGRAMDATA, d) && add(d, L"VistaExt Diagnostics"))
            g_watch = FindFirstChangeNotificationW(d, TRUE, FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_FILE_NAME);
    }
    return g_watch == INVALID_HANDLE_VALUE ? NULL : g_watch;
}

void copy_changed(void)
{
    if (!FindNextChangeNotification(g_watch)) { FindCloseChangeNotification(g_watch); g_watch = INVALID_HANDLE_VALUE; }
    soon(COPY_NEW, SETTLE_MS);
}

void copy_arrived(void)                      /* a drive came (WM_DEVICECHANGE) */
{
    choice c;
    read_choice(&c);
    if (c.mode) soon(COPY_ARRIVED, ARRIVE_MS);
}

void copy_init(HWND owner)
{
    choice c;
    g_owner = owner;
    read_choice(&c);
    if (c.mode) soon(COPY_NEW, ARRIVE_MS);
}

/* ---- the menu ---- */
HMENU copy_menu(void)
{
    HMENU m = CreatePopupMenu();
    WCHAR label[MAX_PATH + 1], line[MAX_PATH + 80], c;
    DWORD have = GetLogicalDrives(), serial;
    UINT old = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    BOOL seen = FALSE;
    choice now;
    int i;
    read_choice(&now);
    AppendMenuW(m, MF_STRING, IDM_COPYOFF, L"&Off");
    if (!now.mode) CheckMenuRadioItem(m, IDM_COPYOFF, IDM_COPYOFF, IDM_COPYOFF, MF_BYCOMMAND);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    for (g_ndrives = 0, c = 'C'; c <= 'Z' && g_ndrives < MAX_DRIVES; c++) {
        WCHAR *root = g_drives[g_ndrives].root;
        if (!(have >> (c - 'A') & 1) || !usb_drive(c)) continue;
        root[0] = c; root[1] = ':'; root[2] = '\\'; root[3] = 0;
        if (!volume_of(root, label, MAX_PATH + 1, &serial)) continue;                  /* (an empty card reader) */
        for (i = 0; label[i]; i++) if (label[i] == '&') label[i] = '+';
        g_drives[g_ndrives].serial = serial;
        wsprintfW(line, L"To USB drive %c: %.100s", c, label);
        i = IDM_COPYDRV + g_ndrives++;
        AppendMenuW(m, MF_STRING, i, line);
        if (now.mode == 1 && now.serial == serial) { seen = TRUE; CheckMenuRadioItem(m, i, i, i, MF_BYCOMMAND); }
    }
    if (now.mode == 1 && !seen) {
        wsprintfW(line, L"To USB drive %.100s (not plugged in)", now.to);
        AppendMenuW(m, MF_STRING | MF_GRAYED, IDM_COPYGONE, line);
        CheckMenuRadioItem(m, IDM_COPYGONE, IDM_COPYGONE, IDM_COPYGONE, MF_BYCOMMAND);
    } else if (!g_ndrives) AppendMenuW(m, MF_STRING | MF_GRAYED, IDM_COPYGONE, L"No USB drive is plugged in");
    if (now.mode == 2) {
        for (i = 0; now.to[i]; i++) if (now.to[i] == '&') now.to[i] = '+';
        wsprintfW(line, L"To &folder: %.200s...", now.to);
    } else vx_wcscpyn(line, L"To a &folder...", 40);
    AppendMenuW(m, MF_STRING, IDM_COPYDIR, line);
    if (now.mode == 2) CheckMenuRadioItem(m, IDM_COPYDIR, IDM_COPYDIR, IDM_COPYDIR, MF_BYCOMMAND);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | (now.mode ? 0 : MF_GRAYED), IDM_COPYNOW, L"&Copy now");
    SetErrorMode(old);
    return m;
}

static int CALLBACK browse_start(HWND h, UINT msg, LPARAM lp, LPARAM data)
{
    if (msg == BFFM_INITIALIZED && data) SendMessageW(h, BFFM_SETSELECTIONW, TRUE, data);
    /* a path was typed that is not there: Windows would take the folder selected above it instead */
    if (msg == BFFM_VALIDATEFAILEDW) {
        ui_tell(h, TD_WARNING_ICON, L"This folder was not found", L"Check the path, or choose the folder in the list.");
        return 1;                                                /* (the dialog stays) */
    }
    return 0;
}

static BOOL choose_folder(WCHAR *path)
{
    BROWSEINFOW b;
    LPITEMIDLIST id;
    BOOL ok;
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    vx_memset(&b, 0, sizeof(b));
    b.hwndOwner = g_owner;
    b.lpszTitle = L"VistaExt copies new error reports and logs to a folder \"VistaExt Diagnostics\" in here:";
    b.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX | BIF_VALIDATE;
    b.lpfn = browse_start;
    b.lParam = path[0] ? (LPARAM)path : 0;
    SetForegroundWindow(g_owner);
    id = SHBrowseForFolderW(&b);
    ok = id && SHGetPathFromIDListW(id, path) && path[0];
    if (id) CoTaskMemFree(id);
    if (SUCCEEDED(co)) CoUninitialize();
    return ok;
}

/* TRUE: it was one of this menu's */
BOOL copy_command(int cmd)
{
    static BOOL open;                        /* (one dialog: the icon still answers while it is there) */
    WCHAR text[1000];
    choice c;
    read_choice(&c);
    if (cmd == IDM_COPYNOW) { start(COPY_NOW); return TRUE; }
    if (cmd == IDM_COPYOFF) {
        c.mode = 0;
        save_choice(&c);
        KillTimer(g_owner, ID_COPY);
        g_next = 0;
        return TRUE;
    }
    if (cmd != IDM_COPYDIR && (cmd < IDM_COPYDRV || cmd >= IDM_COPYDRV + g_ndrives)) return FALSE;
    if (open) return TRUE;
    open = TRUE;
    if (cmd == IDM_COPYDIR) {
        if (c.mode != 2) c.to[0] = 0;
        if (!choose_folder(c.to)) { open = FALSE; return TRUE; }
        c.mode = 2; c.serial = 0;
    } else {
        WCHAR label[MAX_PATH + 1];
        DWORD s;
        c.mode = 1;
        c.serial = g_drives[cmd - IDM_COPYDRV].serial;
        if (!volume_of(g_drives[cmd - IDM_COPYDRV].root, label, MAX_PATH + 1, &s)) label[0] = 0;
        vx_wcscpyn(c.to, label[0] ? label : g_drives[cmd - IDM_COPYDRV].root, MAX_PATH);
    }
    {
        WCHAR at[MAX_PATH + 24];
        if (c.mode == 1) wsprintfW(at, L"USB drive %s %.200s", g_drives[cmd - IDM_COPYDRV].root, c.to);
        else vx_wcscpyn(at, c.to, MAX_PATH);
        wsprintfW(text, L"To: %s\n\n%s", at,
               L"New error reports and VistaExt's logs are copied there from now on. They contain the names of your programs and what "
               L"those wrote into their logs. User names, e-mail addresses, passwords and account numbers are taken out, as far as VistaExt "
               L"recognizes them. Crash dumps (memory of programs) are not copied. Anyone with the drive or folder can read the files.");
    }
    if (ui_ask(NULL, NULL, L"Copy diagnostics automatically?", text, L"&Copy automatically")) {
        save_choice(&c);
        g_told = FALSE;
        start(COPY_NOW);
    }
    open = FALSE;
    return TRUE;
}
