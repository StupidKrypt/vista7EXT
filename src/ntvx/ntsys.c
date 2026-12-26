/* ntvx - system calls of Windows 7 to 11, made of the ones the older kernel has.
 *
 * Each does what the newer call does as far as this kernel can, and answers with
 * the status Windows gives for what it cannot. Checked against Windows 7, 8 and
 * 8.1, where they have the call (tests/backport/t_sys.c); the names and
 * arguments are those of the public headers (Wine's winternl.h, and the driver
 * kit's documentation of the older calls these extend). What needs a newer
 * kernel (partitions, enclaves, IoRing, hot patching, process state changes) is not
 * here: a program that does not find it takes its other way. */
#include "ntvx_int.h"

/* ---- memory ------------------------------------------------------------------ */
typedef struct { DWORD64 type; DWORD64 value; } ext_param;       /* MEM_EXTENDED_PARAMETER */

/* what is mapped when the caller does not say how much: all behind the offset */
static SIZE_T view_of(HANDLE section, ULONGLONG off, SIZE_T asked)
{
    struct { PVOID base; ULONG attrs; LARGE_INTEGER size; } b;  /* SECTION_BASIC_INFORMATION */
    if (!asked && NtQuerySection(section, 0, &b, sizeof(b), NULL) >= 0 && (ULONGLONG)b.size.QuadPart > off)
        asked = (SIZE_T)((ULONGLONG)b.size.QuadPart - off);
    return (asked + 0xFFF) & ~(SIZE_T)0xFFF;
}

/* NtMapViewOfSectionEx (Windows 10 1803): the older call with extended parameters,
 * which kernelvx's MapViewOfFile3 knows (vmem.c says which there are). */
VX_EXPORT NTSTATUS NTAPI vx_NtMapViewOfSectionEx(HANDLE section, HANDLE proc, PVOID *base, LARGE_INTEGER *off, SIZE_T *size,
                                                 ULONG type, ULONG prot, ext_param *ext, ULONG n)
{
    typedef PVOID (WINAPI *map3_fn)(HANDLE, HANDLE, PVOID, ULONG64, SIZE_T, ULONG, ULONG, ext_param *, ULONG);
    static map3_fn map3;
    DWORD saved = GetLastError();
    ULONGLONG from = off ? (ULONGLONG)off->QuadPart : 0;
    NTSTATUS st;
    PVOID p;
    VX_TRACE("NtMapViewOfSectionEx");
    if (!base || !size) return ST_ACCESS_VIOLATION;
    if (type & 0x44000) return ST_NOT_SUPPORTED;            /* placeholders: Windows 10's kernel only */
    if (!n) return NtMapViewOfSection(section, proc, base, 0, 0, off, size, 1 /* ViewShare */, type, prot);
    if (!proc) return ST_INVALID_HANDLE;                    /* (MapViewOfFile3 takes it for this process) */
    if (!map3) map3 = (map3_fn)(void *)ntvx_kernel("MapViewOfFile3");
    p = map3 ? map3(section, proc, *base, from, *size, type, prot, ext, n) : NULL;
    st = p ? 0 : map3 ? ntvx_status(GetLastError()) : ST_NOT_IMPLEMENTED;
    SetLastError(saved);
    if (p) { *base = p; *size = view_of(section, from, *size); }
    return st;
}

/* NtCreateSectionEx (Windows 10 1809). Its extended parameters name a NUMA node, which
 * is a wish and is dropped, or things only that kernel has. */
VX_EXPORT NTSTATUS NTAPI vx_NtCreateSectionEx(HANDLE *out, ACCESS_MASK access, OBJECT_ATTRIBUTES *oa, LARGE_INTEGER *size,
                                              ULONG prot, ULONG attrs, HANDLE file, ext_param *ext, ULONG n)
{
    ULONG i;
    VX_TRACE("NtCreateSectionEx");
    if (n && !ext) return ST_INVALID_PARAMETER;
    for (i = 0; i < n; i++) {
        BYTE type = (BYTE)ext[i].type;
        if (!type || type > 6) return ST_INVALID_PARAMETER;
        if (type != 2 /* MemExtendedParameterNumaNode */) return ST_NOT_SUPPORTED;
    }
    return NtCreateSection(out, access, oa, size, prot, attrs, file);
}

/* NtReadVirtualMemoryEx (Windows 11): flags for reading live kernel memory apart, the old call */
VX_EXPORT NTSTATUS NTAPI vx_NtReadVirtualMemoryEx(HANDLE proc, const void *from, PVOID to, SIZE_T n, SIZE_T *got, ULONG flags)
{
    VX_TRACE("NtReadVirtualMemoryEx");
    if (flags) return ST_INVALID_PARAMETER;
    return NtReadVirtualMemory(proc, from, to, n, got);
}

#if VX_OS < 602
/* flag 1 is a hint (a boost for pages just unmapped); nothing here is a placeholder */
VX_EXPORT NTSTATUS NTAPI vx_NtUnmapViewOfSectionEx(HANDLE proc, PVOID base, ULONG flags)
{
    VX_TRACE("NtUnmapViewOfSectionEx");
    if (flags & ~1u) return ST_INVALID_PARAMETER_N(3);
    return NtUnmapViewOfSection(proc, base);
}

/* Class 0, VmPrefetchInformation, is what PrefetchVirtualMemory is made of. */
VX_EXPORT NTSTATUS NTAPI vx_NtSetInformationVirtualMemory(HANDLE proc, int cls, ULONG_PTR n, MEMORY_RANGE_ENTRY *r, PVOID info, ULONG len)
{
    typedef BOOL (WINAPI *fetch_fn)(HANDLE, ULONG_PTR, MEMORY_RANGE_ENTRY *, ULONG);
    static fetch_fn fetch;
    PROCESS_BASIC_INFORMATION pb;
    DWORD saved = GetLastError();
    NTSTATUS st;
    ULONG_PTR i;
    VX_TRACE("NtSetInformationVirtualMemory");
    if (cls) return ST_INVALID_PARAMETER_N(2);
    if (!n) return ST_INVALID_PARAMETER_N(3);
    if (len != sizeof(ULONG)) return ST_INVALID_PARAMETER_N(6);
    if (!r || !info) return ST_ACCESS_VIOLATION;
    if (*(ULONG *)info) return ST_INVALID_PARAMETER_N(5);
    for (i = 0; i < n; i++)
        if (!r[i].NumberOfBytes || (ULONG_PTR)r[i].VirtualAddress + r[i].NumberOfBytes < (ULONG_PTR)r[i].VirtualAddress)
            return ST_INVALID_PARAMETER_N(4);
    if ((st = NtQueryInformationProcess(proc, ProcessBasicInformation, &pb, sizeof(pb), NULL)) < 0) return st;
    if (!fetch) fetch = (fetch_fn)(void *)ntvx_kernel("PrefetchVirtualMemory");
    if (fetch) fetch(proc, n, r, 0);        /* only ever a hint */
    SetLastError(saved);
    return 0;
}
#endif

/* ---- timers, thread calls ----------------------------------------------------- */
#if VX_OS < 601
/* NtSetTimerEx (Windows 7), class 0: a timer that may come later by TolerableDelay,
 * to wake the processor less often. Vista's come at their time. */
typedef struct {
    LARGE_INTEGER due;
    PTIMER_APC_ROUTINE apc;
    PVOID ctx, wake;                        /* wake: why the PC should be woken; NULL: it should not */
    ULONG period, tolerable;
    BOOLEAN *was;
} coalescable;

VX_EXPORT NTSTATUS NTAPI vx_NtSetTimerEx(HANDLE timer, int cls, PVOID info, ULONG len)
{
    coalescable *c = info;
    VX_TRACE("NtSetTimerEx");
    if (cls) return ST_INVALID_INFO_CLASS;
    if (len != sizeof(*c)) return ST_INFO_LENGTH_MISMATCH;
    if (c->period > 0x7FFFFFFF) return ST_INVALID_PARAMETER_N(3);
    return NtSetTimer(timer, &c->due, c->apc, c->ctx, c->wake != NULL, c->period, c->was);
}

/* NtQueueApcThreadEx (Windows 7): with memory set aside before (NtAllocateReserveObject),
 * so that it cannot fail for lack of it. Vista takes the memory at the call. */
VX_EXPORT NTSTATUS NTAPI vx_NtQueueApcThreadEx(HANDLE thread, HANDLE reserve, PNTAPCFUNC fn, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c)
{
    DWORD saved = GetLastError(), flags;
    VX_TRACE("NtQueueApcThreadEx");
    if (reserve && !GetHandleInformation(reserve, &flags)) { SetLastError(saved); return ST_INVALID_HANDLE; }
    return NtQueueApcThread(thread, fn, a, b, c);
}

VX_EXPORT NTSTATUS NTAPI vx_NtOpenKeyTransactedEx(HANDLE *key, ACCESS_MASK access, OBJECT_ATTRIBUTES *oa, ULONG options, HANDLE tx)
{
    VX_TRACE("NtOpenKeyTransactedEx");      /* the options: as in NtOpenKeyEx (ntvx.c) */
    return NtOpenKeyTransacted(key, access, oa, tx);
}
#define QueueApcEx vx_NtQueueApcThreadEx
#else
#define QueueApcEx NtQueueApcThreadEx
#endif

/* NtQueueApcThreadEx2 (Windows 11). Flag 1, a "special" call that interrupts a running
 * thread, and 0x10000, which passes that thread's state, need Windows 10's kernel. */
VX_EXPORT NTSTATUS NTAPI vx_NtQueueApcThreadEx2(HANDLE thread, HANDLE reserve, ULONG flags, PNTAPCFUNC fn, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c)
{
    VX_TRACE("NtQueueApcThreadEx2");
    if (flags & ~0x10001u) return ST_INVALID_PARAMETER;
    if (flags) return ST_NOT_SUPPORTED;
    return QueueApcEx(thread, reserve, fn, a, b, c);
}

/* NtAlertMultipleThreadByThreadId (Windows 11): one call for many */
#if VX_OS < 602
NTSTATUS NTAPI vx_NtAlertThreadByThreadId(HANDLE id);
#define AlertOne vx_NtAlertThreadByThreadId
#else
#define AlertOne NtAlertThreadByThreadId
#endif
VX_EXPORT NTSTATUS NTAPI vx_NtAlertMultipleThreadByThreadId(HANDLE *ids, ULONG n, PVOID boost, PVOID more)
{
    NTSTATUS st = 0, one;
    ULONG i;
    VX_TRACE("NtAlertMultipleThreadByThreadId");
    if (n && !ids) return ST_ACCESS_VIOLATION;
    for (i = 0; i < n; i++) if ((one = AlertOne(ids[i])) < 0 && !st) st = one;
    return st;
}

/* NtContinueEx (Windows 10): the second argument is the old one (a BOOLEAN: test for alerts)
 * or a structure of a type (what the jump is for: only shadow stacks want to know) and flags. */
VX_EXPORT NTSTATUS NTAPI vx_NtContinueEx(CONTEXT *ctx, PVOID arg)
{
    struct { int type; ULONG flags; } *a = arg;
    VX_TRACE("NtContinueEx");
    if ((ULONG_PTR)arg <= 0xFF) return NtContinue(ctx, arg != NULL);
    if (a->type < 0 || a->type > 3 || (a->flags & ~3u)) return ST_INVALID_PARAMETER;
    return NtContinue(ctx, (BOOLEAN)(a->flags & 1));
}

/* No second clock (HPET-like, of a sound card) is known to this kernel. */
VX_EXPORT NTSTATUS NTAPI vx_NtConvertBetweenAuxiliaryCounterAndPerformanceCounter(ULONG back, ULONGLONG *in, ULONGLONG *out, ULONGLONG *error)
{
    VX_TRACE("NtConvertBetweenAuxiliaryCounterAndPerformanceCounter");
    return ST_NOT_SUPPORTED;
}
VX_EXPORT NTSTATUS NTAPI vx_NtQueryAuxiliaryCounterFrequency(ULONGLONG *freq)
{
    VX_TRACE("NtQueryAuxiliaryCounterFrequency");
    return ST_NOT_SUPPORTED;
}

/* ---- files --------------------------------------------------------------------- */
/* NtQueryInformationByName (Windows 10 1703): what GetFileInformationByName (kernelvx) tells,
 * asked with an NT path. */
VX_EXPORT NTSTATUS NTAPI vx_NtQueryInformationByName(OBJECT_ATTRIBUTES *oa, IO_STATUS_BLOCK *io, PVOID buf, ULONG len, int cls)
{
    typedef BOOL (WINAPI *info_fn)(PCWSTR, int, PVOID, DWORD);
    static info_fn info;
    static const struct { int nt, win; ULONG size; } known[] = {
        { 68, 0, 72 }, { 70, 1, 96 }, { 71, 2, 4 }, { 77, 3, 104 },     /* FileStat, FileStatLx, FileCaseSensitive, FileStatBasic */
    };
    static const WCHAR any[] = L"\\\\?\\GLOBALROOT";
    DWORD saved = GetLastError();
    const UNICODE_STRING *name;
    struct { UNICODE_STRING s; WCHAR room[1]; } *dir = NULL;
    ULONG need = 0, at = 0;
    NTSTATUS st;
    WCHAR *path;
    BOOL ok;
    int i;
    VX_TRACE("NtQueryInformationByName");
    for (i = 0; i < (int)(sizeof(known) / sizeof(*known)) && known[i].nt != cls; i++) { }
    if (i == sizeof(known) / sizeof(*known)) return ST_INVALID_INFO_CLASS;
    if (len < known[i].size) return ST_INFO_LENGTH_MISMATCH;
    if (!oa || !io || !buf || !(name = oa->ObjectName)) return ST_ACCESS_VIOLATION;
    if (!info && !(info = (info_fn)(void *)ntvx_kernel("GetFileInformationByName"))) return ST_NOT_IMPLEMENTED;
    if (oa->RootDirectory) {                /* a name below an open folder */
        NtQueryObject(oa->RootDirectory, 1 /* ObjectNameInformation */, NULL, 0, &need);
        if (!need) return ST_INVALID_HANDLE;
        if (!(dir = HeapAlloc(GetProcessHeap(), 0, need))) return (NTSTATUS)0xC0000017;
        if ((st = NtQueryObject(oa->RootDirectory, 1, dir, need, &need)) < 0) { HeapFree(GetProcessHeap(), 0, dir); return st; }
    }
    path = HeapAlloc(GetProcessHeap(), 0, sizeof(any) + (dir ? dir->s.Length + 2 : 0) + name->Length + 2);
    if (!path) { if (dir) HeapFree(GetProcessHeap(), 0, dir); return (NTSTATUS)0xC0000017; }
    if (!dir && name->Length >= 8 && !vx_wcsnicmp(name->Buffer, L"\\??\\", 4)) {
        vx_memcpy(path, name->Buffer, name->Length);
        path[1] = '\\';
        at = name->Length / 2;
    } else {
        at = sizeof(any) / 2 - 1;
        vx_memcpy(path, any, sizeof(any));
        if (dir) {
            vx_memcpy(path + at, dir->s.Buffer, dir->s.Length);
            at += dir->s.Length / 2;
            if (name->Length && path[at - 1] != '\\') path[at++] = '\\';
        }
        vx_memcpy(path + at, name->Buffer, name->Length);
        at += name->Length / 2;
    }
    path[at] = 0;
    ok = info(path, known[i].win, buf, len);
    st = ok ? 0 : ntvx_status(GetLastError());
    if (ok) { io->Information = known[i].size; io->Status = 0; }
    if (dir) HeapFree(GetProcessHeap(), 0, dir);
    HeapFree(GetProcessHeap(), 0, path);
    SetLastError(saved);
    return st;
}

/* NtNotifyChangeDirectoryFileEx (Windows 10 1709): class 1 are the plain records; the
 * others (kernelvx, ReadDirectoryChangesExW) no file system here reports. */
VX_EXPORT NTSTATUS NTAPI vx_NtNotifyChangeDirectoryFileEx(HANDLE dir, HANDLE ev, PIO_APC_ROUTINE apc, PVOID ctx, IO_STATUS_BLOCK *io,
                                                          PVOID buf, ULONG len, ULONG filter, BOOLEAN tree, int cls)
{
    VX_TRACE("NtNotifyChangeDirectoryFileEx");
    if (cls == 1) return NtNotifyChangeDirectoryFile(dir, ev, apc, ctx, io, buf, len, filter, tree);
    return cls == 2 || cls == 3 ? ST_NOT_SUPPORTED : ST_INVALID_INFO_CLASS;
}

/* ---- objects -------------------------------------------------------------------- */
/* Registry transactions of their own (Windows 10 1607); before, the registry takes
 * those of the transaction manager, which every Windows since Vista has. */
VX_EXPORT NTSTATUS NTAPI vx_NtCreateRegistryTransaction(HANDLE *tx, ACCESS_MASK access, OBJECT_ATTRIBUTES *oa, ULONG options)
{
    VX_TRACE("NtCreateRegistryTransaction");
    if (options) return ST_INVALID_PARAMETER;
    return NtCreateTransaction(tx, access, oa, NULL, NULL, 0, 0, 0, NULL, NULL);
}
VX_EXPORT NTSTATUS NTAPI vx_NtOpenRegistryTransaction(HANDLE *tx, ACCESS_MASK access, OBJECT_ATTRIBUTES *oa)
{
    typedef NTSTATUS (NTAPI *open_fn)(HANDLE *, ACCESS_MASK, OBJECT_ATTRIBUTES *, GUID *, HANDLE);
    open_fn open = (open_fn)(void *)GetProcAddress(GetModuleHandleW(NTDLL), "NtOpenTransaction");
    VX_TRACE("NtOpenRegistryTransaction");
    return open ? open(tx, access, oa, NULL, NULL) : ST_NOT_IMPLEMENTED;
}
VX_EXPORT NTSTATUS NTAPI vx_NtCommitRegistryTransaction(HANDLE tx, ULONG flags)
{
    VX_TRACE("NtCommitRegistryTransaction");
    if (flags) return ST_INVALID_PARAMETER;
    return NtCommitTransaction(tx, TRUE);
}
VX_EXPORT NTSTATUS NTAPI vx_NtRollbackRegistryTransaction(HANDLE tx, ULONG flags)
{
    VX_TRACE("NtRollbackRegistryTransaction");
    if (flags) return ST_INVALID_PARAMETER;
    return NtRollbackTransaction(tx, TRUE);
}

#if VX_OS < 602
/* the "shadow" folder is where an app container's names are looked for next; there are none here */
VX_EXPORT NTSTATUS NTAPI vx_NtCreateDirectoryObjectEx(HANDLE *dir, ACCESS_MASK access, OBJECT_ATTRIBUTES *oa, HANDLE shadow, ULONG flags)
{
    VX_TRACE("NtCreateDirectoryObjectEx");
    if (shadow || flags) return ST_NOT_SUPPORTED;
    return NtCreateDirectoryObject(dir, access, oa);
}

/* flag 1 only frees the caller from giving it back */
VX_EXPORT NTSTATUS NTAPI vx_NtAddAtomEx(PCWSTR name, ULONG len, RTL_ATOM *atom, ULONG flags)
{
    VX_TRACE("NtAddAtomEx");
    if (flags & ~1u) return ST_INVALID_PARAMETER;
    return NtAddAtom(name, len, atom);
}

/* NtFilterTokenEx (Windows 8): claims (facts about user and PC from a domain) do not
 * exist in the older tokens; without them it is NtFilterToken. */
VX_EXPORT NTSTATUS NTAPI vx_NtFilterTokenEx(HANDLE token, ULONG flags, TOKEN_GROUPS *deny, TOKEN_PRIVILEGES *drop, TOKEN_GROUPS *restrict_to,
                                            ULONG nuser, UNICODE_STRING *user, ULONG ndevice, UNICODE_STRING *device, TOKEN_GROUPS *device_groups,
                                            PVOID user_attrs, PVOID device_attrs, TOKEN_GROUPS *device_restrict, HANDLE *out)
{
    VX_TRACE("NtFilterTokenEx");
    if (nuser || ndevice || device_groups || user_attrs || device_attrs || device_restrict) return ST_NOT_SUPPORTED;
    return NtFilterToken(token, flags, deny, drop, restrict_to, out);
}

/* No state has been published here, and none can be: only names Windows made can be
 * written to, and it made none. (The name is masked; its lowest four bits are its version, 1.) */
VX_EXPORT NTSTATUS NTAPI vx_NtUpdateWnfStateData(const ULONGLONG *name, const void *buf, ULONG len, const void *type, const void *scope,
                                                 ULONG stamp, ULONG check)
{
    VX_TRACE("NtUpdateWnfStateData");
    if (!name) return ST_ACCESS_VIOLATION;
    return ((*name ^ 0x41C64E6DA3BC0074ull) & 15) == 1 ? (NTSTATUS)0xC0000034 : ST_INVALID_PARAMETER;
}
#endif

/* ---- files -------------------------------------------------------------------
 * NtSetInformationFile with the classes of Windows 10: FileDispositionInformationEx (64),
 * FileRenameInformationEx (65) and FileLinkInformationEx (72), whose first field holds flags where the
 * older class (13, 10, 11) has a BOOLEAN (driver kit, ntifs.h). Older kernels answer
 * STATUS_INVALID_INFO_CLASS, to a 32-bit program on 64-bit Vista STATUS_NOT_IMPLEMENTED (measured).
 * Bun asks ntdll itself and takes the older way only after STATUS_INVALID_PARAMETER: "EINVAL, rm" for
 * each folder that is not empty. POSIX semantics (the name goes at once, though others have the file
 * open) are only this kernel's to give: the name goes with the last handle, as kernelvx's
 * SetFileInformationByHandle has it (file.c). */
#define DISP_DELETE   0x01
#define DISP_ON_CLOSE 0x08
#define DISP_READONLY 0x10          /* delete it also if it is read-only */
#define REPLACE_IT    0x01
typedef struct { LARGE_INTEGER t[4]; ULONG attrs; } basic_info;                          /* FILE_BASIC_INFORMATION */
typedef struct { union { BOOLEAN replace; ULONG flags; } u; HANDLE root; ULONG len; WCHAR name[1]; } name_info;

static NTSTATUS set_attrs(HANDLE h, ULONG attrs)
{
    IO_STATUS_BLOCK io;
    basic_info b;
    vx_memset(&b, 0, sizeof(b));                            /* (a time of 0 stays as it is) */
    b.attrs = attrs ? attrs : FILE_ATTRIBUTE_NORMAL;
    return NtSetInformationFile(h, &io, &b, sizeof(b), 4 /* FileBasicInformation */);
}

static NTSTATUS dispose(HANDLE h, IO_STATUS_BLOCK *io, const ULONG *flags, ULONG len)
{
    IO_STATUS_BLOCK i2;
    basic_info b;
    BOOLEAN gone;
    BOOL changed = FALSE;
    NTSTATUS st;
    if (len < sizeof(ULONG)) return ST_INFO_LENGTH_MISMATCH;
    if (*flags & DISP_ON_CLOSE) return ST_NOT_SUPPORTED;    /* changes how the file was opened */
    gone = (*flags & DISP_DELETE) != 0;
    if (gone && (*flags & DISP_READONLY) && NtQueryInformationFile(h, &i2, &b, sizeof(b), 4) >= 0 && (b.attrs & FILE_ATTRIBUTE_READONLY))
        changed = set_attrs(h, b.attrs & ~FILE_ATTRIBUTE_READONLY) >= 0;
    st = NtSetInformationFile(h, io, &gone, sizeof(gone), 13 /* FileDispositionInformation */);
    if (st < 0 && changed) set_attrs(h, b.attrs);
    return st;
}

static NTSTATUS name_it(HANDLE h, IO_STATUS_BLOCK *io, const name_info *n, ULONG len, int cls)
{
    name_info *c;
    NTSTATUS st;
    if (len < sizeof(*c)) return ST_INFO_LENGTH_MISMATCH;
    if (!(c = HeapAlloc(GetProcessHeap(), 0, len))) return (NTSTATUS)0xC0000017L;        /* STATUS_NO_MEMORY */
    vx_memcpy(c, n, len);
    c->u.flags = 0;
    c->u.replace = (n->u.flags & REPLACE_IT) != 0;
    st = NtSetInformationFile(h, io, c, len, cls);
    HeapFree(GetProcessHeap(), 0, c);
    return st;
}

VX_EXPORT NTSTATUS NTAPI vx_NtSetInformationFile(HANDLE h, IO_STATUS_BLOCK *io, PVOID info, ULONG len, FILE_INFORMATION_CLASS cls)
{
    NTSTATUS st = NtSetInformationFile(h, io, info, len, cls);
    if ((st != ST_INVALID_INFO_CLASS && st != ST_NOT_IMPLEMENTED) || !io || !info) return st;
    switch ((int)cls) {
    case 64: VX_TRACE("NtSetInformationFile: delete, the older way"); return dispose(h, io, info, len);
    case 65: VX_TRACE("NtSetInformationFile: rename, the older way"); return name_it(h, io, info, len, 10);
    case 72: VX_TRACE("NtSetInformationFile: link, the older way"); return name_it(h, io, info, len, 11);
    }
    return st;
}
VX_EXPORT NTSTATUS NTAPI vx_ZwSetInformationFile(HANDLE h, IO_STATUS_BLOCK *io, PVOID info, ULONG len, FILE_INFORMATION_CLASS cls)
{
    return vx_NtSetInformationFile(h, io, info, len, cls);
}

#if VX_OS < 601
/* ---- NtCreateThreadEx with an empty name ------------------------------------------------------------------
 * Programs made with Zig (OpenTUI, opencode's screen) start their threads with object attributes whose name
 * is an empty string. Windows 7 reads that as "no name"; Vista answers STATUS_OBJECT_NAME_INVALID (measured
 * on both, 2026-12-25). Ask again without the name then; a real name stays refused as before. */
VX_EXPORT NTSTATUS NTAPI vx_NtCreateThreadEx(HANDLE *h, ACCESS_MASK access, OBJECT_ATTRIBUTES *oa, HANDLE proc, PRTL_THREAD_START_ROUTINE start, void *arg,
                                             ULONG flags, ULONG_PTR zero, SIZE_T commit, SIZE_T reserve, PS_ATTRIBUTE_LIST *attrs)
{
    NTSTATUS st = NtCreateThreadEx(h, access, oa, proc, start, arg, flags, zero, commit, reserve, attrs);
    if (st == (NTSTATUS)0xC0000033 && oa && oa->ObjectName && !oa->ObjectName->Length) {
        OBJECT_ATTRIBUTES o = *oa;
        o.ObjectName = NULL;
        VX_TRACE("NtCreateThreadEx: an empty name");
        st = NtCreateThreadEx(h, access, &o, proc, start, arg, flags, zero, commit, reserve, attrs);
    }
    return st;
}
VX_EXPORT NTSTATUS NTAPI vx_ZwCreateThreadEx(HANDLE *h, ACCESS_MASK access, OBJECT_ATTRIBUTES *oa, HANDLE proc, PRTL_THREAD_START_ROUTINE start, void *arg,
                                             ULONG flags, ULONG_PTR zero, SIZE_T commit, SIZE_T reserve, PS_ATTRIBUTE_LIST *attrs)
{
    return vx_NtCreateThreadEx(h, access, oa, proc, start, arg, flags, zero, commit, reserve, attrs);
}
#endif
