/* kernelvx - shared memory, and telling Windows about memory in use. */
#include "kernelvx_int.h"
#include <winternl.h>

/* ---- shared memory ----------------------------------------------------------
 * Windows before 8.1 ignores the access list (DACL) of an UNNAMED section.
 * Programs that protect shared memory with an empty DACL, so that a read-only
 * handle can never be made writable again (Chromium, Electron: Brave,
 * Discord, ...), check this and stop ("CHECK" crash) when it can, or refuse
 * what a page's process sent. Chromium itself used to name such sections on
 * Windows 7 for exactly this reason (109, platform_shared_memory_region_win.cc),
 * but skips that when it believes it runs on Windows 10. So: an unnamed
 * section created with a DACL gets a name, which makes Vista/7 apply the DACL.
 *
 * The name is in an object directory of this process's own, which has no name
 * itself: only who has its handle finds anything in it, and that is nobody
 * else. A sandboxed child has no right to put a name where Windows keeps
 * them (BaseNamedObjects), but this it may; Chromium's pages make such
 * sections all the time. */
typedef LONG (WINAPI *rtl_dacl_fn)(PSECURITY_DESCRIPTOR, PBOOLEAN, PACL *, PBOOLEAN);

static BOOL has_dacl(LPSECURITY_ATTRIBUTES sa)
{
    static rtl_dacl_fn get;
    BOOLEAN present = FALSE, def = FALSE;
    PACL dacl = NULL;
    if (!sa || !sa->lpSecurityDescriptor) return FALSE;
    if (!get) get = (rtl_dacl_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetDaclSecurityDescriptor");
    if (!get || get(sa->lpSecurityDescriptor, &present, &dacl, &def) < 0) return FALSE;
    return present && dacl;
}

/* The directory; NULL: none. Its own access list lets everybody in, with the
 * lowest integrity label ("D:NO_ACCESS_CONTROL S:(ML;;NW;;;S-1-16-0)"): Chromium
 * takes the last rights from a page's process, and its integrity level, only
 * after the start, when the directory may be there already. */
static HANDLE own_directory(void)
{
    static const struct {
        BYTE revision, zero; WORD control; DWORD owner, group, sacl, dacl;               /* SECURITY_DESCRIPTOR_RELATIVE */
        BYTE acl_revision, acl_zero; WORD acl_size, ace_count, acl_zero2;                /* ACL */
        BYTE ace_type, ace_flags; WORD ace_size; DWORD mask; BYTE sid[12];               /* SYSTEM_MANDATORY_LABEL_ACE */
    } all = { 1, 0, SE_SELF_RELATIVE | SE_DACL_PRESENT | SE_SACL_PRESENT, 0, 0, 20, 0,
              ACL_REVISION, 0, 28, 1, 0,
              0x11, 0, 20, 1 /* NO_WRITE_UP */, { 1, 1, 0, 0, 0, 0, 0, 16, 0, 0, 0, 0 } };
    static HANDLE volatile dir;
    HANDLE h = NULL;
    OBJECT_ATTRIBUTES oa;
    if (dir) return dir;
    InitializeObjectAttributes(&oa, NULL, 0, NULL, (void *)&all);
    if (NtCreateDirectoryObject(&h, 0xF000F /* DIRECTORY_ALL_ACCESS */, &oa) < 0) return NULL;
    if (InterlockedCompareExchangePointer((void *volatile *)&dir, h, NULL)) CloseHandle(h);      /* another thread was first */
    return dir;
}

/* CreateFileMapping without a name, with one of VistaExt's; NULL: not made.
 * The access each protection gives is kernel32's (read from Vista's). */
static HANDLE named_section(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD prot, DWORD hi, DWORD lo, DWORD numa)
{
    static volatile LONG counter;
    const DWORD page = prot & 0x7FFFFF, sec = prot & 0xFF800000;
    WCHAR name[8];
    UNICODE_STRING us = { sizeof(name), sizeof(name), name };
    OBJECT_ATTRIBUTES oa;
    LARGE_INTEGER size;
    HANDLE dir = own_directory(), h = NULL;
    DWORD n = (DWORD)InterlockedIncrement(&counter);
    int i;
    if (!dir) return NULL;
    for (i = 0; i < 8; i++, n >>= 4) name[i] = L"0123456789abcdef"[n & 15];
    InitializeObjectAttributes(&oa, &us, sa->bInheritHandle ? OBJ_INHERIT : 0, dir, sa->lpSecurityDescriptor);
    size.u.LowPart = lo;
    size.u.HighPart = (LONG)hi;
    return NtCreateSection(&h, STANDARD_RIGHTS_REQUIRED | SECTION_QUERY | SECTION_MAP_READ |
                               (page == PAGE_READWRITE || page == PAGE_EXECUTE_READWRITE ? SECTION_MAP_WRITE : 0) |
                               (page >= PAGE_EXECUTE ? SECTION_MAP_EXECUTE : 0),
                           &oa, hi | lo ? &size : NULL, page, (sec ? sec : SEC_COMMIT) | (numa == (DWORD)-1 ? 0 : numa + 1),
                           file == INVALID_HANDLE_VALUE ? NULL : file) < 0 ? NULL : h;
}

static HANDLE create_mapping(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD prot, DWORD hi, DWORD lo, LPCWSTR name,
                             DWORD numa, BOOL use_numa)
{
    typedef HANDLE (WINAPI *numa_fn)(HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD, LPCWSTR, DWORD);
    static numa_fn numa_create;
    HANDLE h;
#if VX_OS >= 602
    if (VX_KUSER_NT_MINOR < 3 && !name && has_dacl(sa)) {
#else
    if (!name && has_dacl(sa)) {
#endif
        if ((h = named_section(file, sa, prot, hi, lo, use_numa ? numa : (DWORD)-1))) { SetLastError(ERROR_SUCCESS); return h; }
        /* (what is wrong with the request says Windows' own function) */
        VX_TRACE("CreateFileMapping: made without a name, this Windows ignores its access list");
    }
    if (use_numa && !numa_create) numa_create = (numa_fn)(void *)GetProcAddress(GetModuleHandleW(K32), "CreateFileMappingNumaW");
    if (use_numa && numa_create) return numa_create(file, sa, prot, hi, lo, name, numa);
    return CreateFileMappingW(file, sa, prot, hi, lo, name);
}

VX_EXPORT HANDLE WINAPI vx_CreateFileMappingW(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD prot, DWORD hi, DWORD lo, LPCWSTR name)
{
    return create_mapping(file, sa, prot, hi, lo, name, 0, FALSE);
}

VX_EXPORT HANDLE WINAPI vx_CreateFileMappingNumaW(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD prot, DWORD hi, DWORD lo,
                                                  LPCWSTR name, DWORD numa)
{
    return create_mapping(file, sa, prot, hi, lo, name, numa, TRUE);
}

VX_EXPORT HANDLE WINAPI vx_CreateFileMappingA(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD prot, DWORD hi, DWORD lo, LPCSTR name)
{
    if (name || !has_dacl(sa)) return CreateFileMappingA(file, sa, prot, hi, lo, name);
    return create_mapping(file, sa, prot, hi, lo, NULL, 0, FALSE);
}

/* Windows 8 / 10 forms of the same */
VX_EXPORT HANDLE WINAPI vx_CreateFileMappingFromApp(HANDLE file, LPSECURITY_ATTRIBUTES sa, ULONG prot, ULONG64 max, LPCWSTR name)
{
    VX_TRACE("CreateFileMappingFromApp");
    return create_mapping(file, sa, prot, (DWORD)(max >> 32), (DWORD)max, name, 0, FALSE);
}

VX_EXPORT HANDLE WINAPI vx_OpenFileMappingFromApp(ULONG access, BOOL inherit, LPCWSTR name)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, OpenFileMappingFromApp, HANDLE, (ULONG, BOOL, LPCWSTR), (access, inherit, name));
#endif
    VX_TRACE("OpenFileMappingFromApp");
    return OpenFileMappingW(access, inherit, name);
}

/* CreateFileMapping2 (Windows 10 1809) */
VX_EXPORT HANDLE WINAPI vx_CreateFileMapping2(HANDLE file, LPSECURITY_ATTRIBUTES sa, ULONG access, ULONG prot, ULONG attrs,
                                              ULONG64 max, PCWSTR name, PVOID ext, ULONG next)
{
    HANDLE h;
    /* Downgrade SEC_IMAGE_NO_EXECUTE (0x11000000) to SEC_IMAGE (0x01000000)
     * without stripping valid SEC_NOCACHE (0x10000000); strip SEC_PARTITION_OWNER_HANDLE (0x40000). */
    DWORD clean_attrs = attrs & ~(ULONG)0x00040000u;
    DWORD desired;
    if ((clean_attrs & 0x11000000u) == 0x11000000u) clean_attrs &= ~0x10000000u;
    desired = prot | clean_attrs;
    VX_TRACE("CreateFileMapping2");
    (void)ext; (void)next;
    h = create_mapping(file, sa, desired, (DWORD)(max >> 32), (DWORD)max, name, 0, FALSE);
    if (h && access && (access & SECTION_ALL_ACCESS) != SECTION_ALL_ACCESS) {
        DWORD e = GetLastError();
        HANDLE dup = NULL;
        if (DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &dup, access, sa ? sa->bInheritHandle : FALSE, 0)) {
            CloseHandle(h);
            h = dup;
            SetLastError(e);
        }
    }
    return h;
}
