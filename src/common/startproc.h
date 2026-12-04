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
    if (words > 16) words = 16;
    for (i = 0; i < words; i++) was[i] = ci->u.all[i];
    st = real(ph, th, pa, ta, poa, toa, pf, tf, params, info, attrs);
    if (fixed) *fixed = FALSE;
    if (st == VX_STATUS_DEBUGGER && words && ci->state == VX_PS_STATE_DEBUGGER && vx_debugger_is_vxrun(ci->u.ifeo)) {
        NtClose(ci->u.ifeo);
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
            }
        }
    return st;
}
#endif
