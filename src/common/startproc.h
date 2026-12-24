/* startproc.h - starting a program whose header asks for a newer Windows,
 * without changing the program's file.
 *
 * Windows refuses such a program ("not a valid Win32 application", error 193;
 * Windows 8: 216) in the process that starts it: CreateProcess has the kernel
 * make the new process, gets its description back, and compares the Windows
 * version the program asks for with the real one. Here the description is
 * corrected before CreateProcess sees it. Nothing of the program or of the
 * new process is changed.
 *
 * Programs that VistaExt runs also have an entry "Debugger" in their Image
 * File Execution Options that names vxrun.exe, for when something else starts
 * them (src/vxrun/vxrun.c). Windows looks at it first: the call fails, hands
 * back that registry key, and CreateProcess would start vxrun. A process that
 * corrects the description itself does not need that: it asks again without.
 *
 * Both users stand in NtCreateUserProcess: vxload by its code in ntdll (it
 * comes before kernel32), vxrun by the import of its own kernel32. ntdll only.
 *
 * Layouts (the same on Vista SP2, 7 SP1 and 8, x86 and x64; measured with
 * out/night/exp1.c): PS_ATTRIBUTE_LIST, PS_CREATE_INFO and, as attribute 6,
 * SECTION_IMAGE_INFORMATION. The includer has windows.h and winternl.h. */
#ifndef VX_STARTPROC_H
#define VX_STARTPROC_H
#include "ntinternals.h"

typedef NTSTATUS (NTAPI *vx_cup_fn)(PHANDLE, PHANDLE, ACCESS_MASK, ACCESS_MASK, PVOID, PVOID, ULONG, ULONG, PVOID, PVOID, PVOID);

typedef struct { ULONG_PTR id, size, value; ULONG_PTR *got; } vx_ps_attr;
typedef struct { SIZE_T size; vx_ps_attr a[1]; } vx_ps_attrs;
typedef struct {
    SIZE_T size;
    ULONG state;                              /* 0 to begin with; 5: "use the Debugger entry" */
    union {
        ULONG flags;                          /* to begin with */
        HANDLE ifeo;                          /* state 5: the program's Image File Execution Options */
        ULONG_PTR all[16];                    /* (to begin with, the second ULONG: the access to the file that CreateProcess needs) */
    } u;
} vx_ps_create;
#define VX_PS_STATE_DEBUGGER 5
/* In the flags: "leave the Debugger entry alone", as kernel32 asks it for a
 * debugger's own start (read from each kernel32). Vista and 7: a field of two
 * bits with the value 2. Windows 8 and later: one bit; Vista and 7 ignore that. */
#define VX_PS_SKIP_DEBUGGER(f) (VX_KUSER_NT_MAJOR == 6 && VX_KUSER_NT_MINOR < 2 ? ((f) & ~0x300u) | 0x200u : (f) | 4u)
#define VX_STATUS_DEBUGGER   ((NTSTATUS)0xC0000039)          /* STATUS_OBJECT_PATH_INVALID */

/* does the key's "Debugger" name vxrun? (another tool's entry is left to work) */
static BOOL vx_debugger_is_vxrun(HANDLE key)
{
    static const WCHAR name[] = L"Debugger", run[] = L"\\vxrun";
    union { KEY_VALUE_PARTIAL_INFORMATION i; BYTE b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 700]; } v;
    UNICODE_STRING us;
    ULONG got, n, i, k;
    const WCHAR *d = (const WCHAR *)v.i.Data;
    us.Buffer = (PWSTR)name;
    us.Length = sizeof(name) - sizeof(WCHAR);
    us.MaximumLength = sizeof(name);
    if (NtQueryValueKey(key, &us, KeyValuePartialInformation, &v, sizeof(v), &got) < 0 || v.i.Type != REG_SZ) return FALSE;
    n = v.i.DataLength / sizeof(WCHAR);
    for (i = 0; i < n && d[i]; i++) {
        for (k = 0; run[k] && i + k < n && (d[i + k] | 32) == (run[k] | 32); k++) ;
        if (!run[k]) return TRUE;
    }
    return FALSE;
}

/* The entry of a Visual C++ setup of Microsoft's that refuses Vista (register.c,
 * vxp_redists): vxrun answers for that one, so it is to be started also by the
 * programs VistaExt runs (setups, mostly). vxrun itself starts the real one. */
#define VX_IFEO_REDIST L"VistaExtRedist"
static BOOL vx_debugger_answers(HANDLE key)
{
#ifdef VX_STARTPROC_VXRUN
    return FALSE;
#else
    static const WCHAR name[] = VX_IFEO_REDIST;
    BYTE b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 16];
    UNICODE_STRING us;
    ULONG got;
    us.Buffer = (PWSTR)name;
    us.Length = sizeof(name) - sizeof(WCHAR);
    us.MaximumLength = sizeof(name);
    return NtQueryValueKey(key, &us, KeyValuePartialInformation, b, sizeof(b), &got) >= 0;
#endif
}

/* Windows 8.1: a program whose header asks for 6.3 or later must have a
 * security cookie in its load configuration, or its process ends while it
 * starts, with STATUS_INVALID_IMAGE_FORMAT (mingw-w64 bug 968, "Subsystem
 * version >= 6.3 requires IMAGE_LOAD_CONFIG_DIRECTORY::SecurityCookie != 0";
 * seen in VistaExt's 8.1 test VM, x86 and x64: even a program that asks for
 * exactly 6.3, with no VistaExt). Programs made with Microsoft's compiler
 * have one; those made with other tools often not. (Read from 8.1's x86
 * ntdll, 6.3.9600: for a DLL its loader compares Major/MinorSubsystemVersion
 * of the module's header in memory, >= 6.3, with the answer of its cookie
 * set-up; where it checks the program itself was not found, so both copies
 * below are set.) For such a program whose header asks for a newer Windows,
 * the new process's own copy
 * of the version (its program's header in its memory: a private copy of that
 * page, the file stays as it is; and the PEB's copy, ImageSubsystemMajor/
 * MinorVersion) says 6.2, before its first thread runs (CreateProcess makes
 * it suspended). A program with a cookie is left as it is.
 * Returns TRUE only when the child needs that and cannot be reached from
 * here: a 32-bit process (WoW64) cannot change a 64-bit process's page
 * protection (32-bit ntdll has NtWow64Read/WriteVirtualMemory64, no protect).
 * vx_start then has Windows start it through the program's vxrun entry,
 * whose vxrun is the 64-bit one (installed from the native build). */
#ifndef _WIN64
typedef NTSTATUS (NTAPI *vx_wqip64_fn)(HANDLE, ULONG, PVOID, ULONG, PULONG);
typedef NTSTATUS (NTAPI *vx_wrvm64_fn)(HANDLE, ULONG64, PVOID, ULONG64, PULONG64);
static BOOL vx_child64_needs_fix(HANDLE proc)
{
    static const WCHAR nt[] = L"ntdll.dll";
    struct { LONG status; ULONG pad; ULONG64 peb, affinity; LONG prio; ULONG pad2; ULONG64 pid, parent; } pbi;   /* PROCESS_BASIC_INFORMATION, 64-bit */
    UNICODE_STRING us;
    ANSI_STRING fq, fr;
    HMODULE h = NULL;
    vx_wqip64_fn qip = NULL;
    vx_wrvm64_fn rvm = NULL;
    ULONG64 image = 0, cookie = 0, got;
    ULONG lfanew = 0, dir[2] = { 0, 0 };
    USHORT magic = 0, ver[2] = { 0, 0 };
    us.Buffer = (PWSTR)nt;
    us.Length = sizeof(nt) - sizeof(WCHAR);
    us.MaximumLength = sizeof(nt);
    fq.Buffer = (PCHAR)"NtWow64QueryInformationProcess64";
    fq.Length = fq.MaximumLength = 32;
    fr.Buffer = (PCHAR)"NtWow64ReadVirtualMemory64";
    fr.Length = fr.MaximumLength = 26;
    if (LdrGetDllHandle(NULL, 0, &us, &h) < 0 || !h ||
        LdrGetProcedureAddress(h, &fq, 0, (void **)&qip) < 0 || !qip ||
        LdrGetProcedureAddress(h, &fr, 0, (void **)&rvm) < 0 || !rvm ||
        qip(proc, ProcessBasicInformation, &pbi, sizeof(pbi), NULL) < 0 || !pbi.peb ||
        rvm(proc, pbi.peb + 0x10, &image, 8, &got) < 0 || !image ||
        rvm(proc, image + 0x3C, &lfanew, 4, &got) < 0 || !lfanew || lfanew > 0x1000 ||
        rvm(proc, image + lfanew + 24, &magic, 2, &got) < 0 || magic != 0x20B ||
        rvm(proc, image + lfanew + 24 + 48, ver, 4, &got) < 0)
        return FALSE;                                       /* (not known: left as before) */
    if (ver[0] < 6 || (ver[0] == 6 && ver[1] < 3)) return FALSE;
    if (rvm(proc, image + lfanew + 24 + 112 + 10 * 8, dir, 8, &got) >= 0 && dir[0] && dir[1] >= 0x60)
        rvm(proc, image + dir[0] + 0x58, &cookie, 8, &got);
    return !cookie;
}
#endif

static BOOL vx_fix_child(HANDLE proc)
{
    PROCESS_BASIC_INFORMATION pbi;
    ULONG_PTR peb = 0, image = 0, cookie = 0;
    ULONG off_ver, lfanew = 0, dir[2] = { 0, 0 };
    USHORT magic = 0, ver[2] = { 6, 2 };
    ULONG v[2] = { 6, 2 };
    SIZE_T n, sz;
    PVOID page;
    ULONG old;
    BOOL pe64;
#ifndef _WIN64
    ULONG_PTR wow = 0, childwow = 0;
    if (NtQueryInformationProcess(NtCurrentProcess(), ProcessWow64Information, &wow, sizeof(wow), NULL) >= 0 && wow &&
        NtQueryInformationProcess(proc, ProcessWow64Information, &childwow, sizeof(childwow), NULL) >= 0 && !childwow)
        return vx_child64_needs_fix(proc);                  /* a 64-bit child of a 32-bit process */
#else
    ULONG_PTR peb32 = 0;
    if (NtQueryInformationProcess(proc, ProcessWow64Information, &peb32, sizeof(peb32), NULL) >= 0 && peb32) {
        ULONG b = 0;                                        /* a 32-bit program: its 32-bit PEB is what it reads */
        peb = peb32; off_ver = 0xB8;
        if (NtReadVirtualMemory(proc, (PVOID)(peb + 0x08), &b, sizeof(b), &n) < 0) return FALSE;
        image = b;
    } else
#endif
    {
        if (NtQueryInformationProcess(proc, ProcessBasicInformation, &pbi, sizeof(pbi), NULL) < 0 || !pbi.PebBaseAddress) return FALSE;
        peb = (ULONG_PTR)pbi.PebBaseAddress;
        off_ver = sizeof(void *) == 8 ? 0x12C : 0xB8;   /* ImageSubsystemMajorVersion */
        if (NtReadVirtualMemory(proc, (PVOID)(peb + (sizeof(void *) == 8 ? 0x10 : 0x08)), &image, sizeof(image), &n) < 0) return FALSE;
    }
    if (!image || NtReadVirtualMemory(proc, (PVOID)(image + 0x3C), &lfanew, sizeof(lfanew), &n) < 0 || !lfanew || lfanew > 0x1000 ||
        NtReadVirtualMemory(proc, (PVOID)(image + lfanew + 24), &magic, sizeof(magic), &n) < 0)
        return FALSE;
    pe64 = magic == 0x20B;
    /* the load configuration (data directory 10) and its SecurityCookie */
    if (NtReadVirtualMemory(proc, (PVOID)(image + lfanew + 24 + (pe64 ? 112 : 96) + 10 * 8), dir, sizeof(dir), &n) >= 0 &&
        dir[0] && dir[1] >= (pe64 ? 0x60u : 0x40u))
        NtReadVirtualMemory(proc, (PVOID)(image + dir[0] + (pe64 ? 0x58 : 0x3C)), &cookie, pe64 ? 8 : 4, &n);
    if (cookie) return FALSE;
    NtWriteVirtualMemory(proc, (PVOID)(peb + off_ver), v, sizeof(v), &n);
    /* Major/MinorSubsystemVersion: optional header + 48 (PE32 and PE32+) */
    page = (PVOID)(image + lfanew + 24 + 48);
    sz = sizeof(ver);
    if (NtProtectVirtualMemory(proc, &page, &sz, PAGE_READWRITE, &old) < 0) return FALSE;
    NtWriteVirtualMemory(proc, (PVOID)(image + lfanew + 24 + 48), ver, sizeof(ver), &n);
    NtProtectVirtualMemory(proc, &page, &sz, old, &old);
    return FALSE;
}

/* NtCreateUserProcess. fix: the program is one VistaExt runs, so its
 * description may be corrected. *fixed (may be NULL): it was. */
static NTSTATUS vx_start(vx_cup_fn real, PHANDLE ph, PHANDLE th, ACCESS_MASK pa, ACCESS_MASK ta, PVOID poa, PVOID toa, ULONG pf,
                         ULONG tf, PVOID params, PVOID info, PVOID attrs, BOOL fix, BOOL *fixed)
{
    vx_ps_create *ci = info;
    vx_ps_attrs *al = attrs;
    ULONG_PTR was[16];
    SIZE_T i, n, words = ci && ci->size > FIELD_OFFSET(vx_ps_create, u) ? (ci->size - FIELD_OFFSET(vx_ps_create, u)) / sizeof(ULONG_PTR) : 0;
    NTSTATUS st;
    BOOL via_vxrun = FALSE;
    if (words > 16) words = 16;
    for (i = 0; i < words; i++) was[i] = ci->u.all[i];
    st = real(ph, th, pa, ta, poa, toa, pf, tf, params, info, attrs);
    if (fixed) *fixed = FALSE;
    if (st == VX_STATUS_DEBUGGER && words && ci->state == VX_PS_STATE_DEBUGGER && vx_debugger_is_vxrun(ci->u.ifeo) &&
        !vx_debugger_answers(ci->u.ifeo)) {
        NtClose(ci->u.ifeo);
        via_vxrun = TRUE;
        /* All of it as CreateProcess had it: the key's handle also lies over the
         * access to the file. Without that, whoever has no administrator rights
         * got "access denied" (CreateProcess reads the file to see whether the
         * program needs them). */
        ci->state = 0;
        for (i = 0; i < words; i++) ci->u.all[i] = was[i];
        ci->u.flags = VX_PS_SKIP_DEBUGGER(ci->u.flags);
        st = real(ph, th, pa, ta, poa, toa, pf, tf, params, info, attrs);
        /* still? Then this is an ordinary failure: CreateProcess must never be
         * told to use the entry, or vxrun would start vxrun without end. */
        if (st == VX_STATUS_DEBUGGER && ci->state == VX_PS_STATE_DEBUGGER) {
            NtClose(ci->u.ifeo);
            ci->u.ifeo = NULL;
            ci->state = 0;
            st = (NTSTATUS)0xC00000BB;                     /* STATUS_NOT_SUPPORTED */
        }
    }
    if (st < 0 || !fix || !al || al->size < sizeof(SIZE_T)) return st;
    n = (al->size - sizeof(SIZE_T)) / sizeof(vx_ps_attr);
    for (i = 0; i < n; i++)
        if ((al->a[i].id & 0xFFFF) == 6 && al->a[i].size >= 0x30) {
#ifdef _WIN64
            USHORT *v = (USHORT *)(al->a[i].value + 0x24);             /* SubSystemVersion: minor, major */
#else
            USHORT *v = (USHORT *)(al->a[i].value + 0x14);
#endif
            if (v[1] > VX_KUSER_NT_MAJOR || (v[1] == VX_KUSER_NT_MAJOR && v[0] > VX_KUSER_NT_MINOR)) {
                v[1] = (USHORT)VX_KUSER_NT_MAJOR;
                v[0] = (USHORT)VX_KUSER_NT_MINOR;
                if (fixed) *fixed = TRUE;
                if (VX_KUSER_NT_MAJOR == 6 && VX_KUSER_NT_MINOR == 3 && vx_fix_child(*ph) && via_vxrun) {
                    /* 8.1, a 64-bit program without a cookie started by a
                     * 32-bit one: this process cannot correct it. The new
                     * process has not run (its first thread is suspended):
                     * it ends, and Windows is asked again without leaving the
                     * Debugger entry out, so that CreateProcess starts the
                     * 64-bit vxrun, which can. The image's file and section
                     * handles of the start that ended are closed (state 6:
                     * PsCreateSuccess; CreateProcess would close them). */
                    NtTerminateProcess(*ph, (NTSTATUS)0xC000007B);
                    if (th && *th) NtClose(*th);
                    NtClose(*ph);
                    *ph = NULL;
                    if (th) *th = NULL;
                    if (ci->state == 6 && words >= 3) {
                        if (ci->u.all[1]) NtClose((HANDLE)ci->u.all[1]);
                        if (ci->u.all[2]) NtClose((HANDLE)ci->u.all[2]);
                    }
                    ci->state = 0;
                    for (i = 0; i < words; i++) ci->u.all[i] = was[i];
                    if (fixed) *fixed = FALSE;
                    return real(ph, th, pa, ta, poa, toa, pf, tf, params, info, attrs);
                }
            }
        }
    return st;
}
#endif
