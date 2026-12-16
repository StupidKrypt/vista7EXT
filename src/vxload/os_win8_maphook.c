/* vxload: the part for Windows 8 (build.sh builds it into that build
 * only; see vxload.c for the rest). */
#include "vxload_int.h"
#include "../common/ntinternals.h"

/* ---- rewriting a DLL's imports as soon as it is mapped (Windows 8) --------
 * After every successful mapping into this process of an image from
 * outside the Windows folder, its import names are rewritten, before the
 * loader resolves them. The Windows folder is recognised by the same kind
 * of name the mapping reports (\Device\HarddiskVolumeN\Windows\...): the
 * folder ntdll itself was mapped from, one level up. */
typedef NTSTATUS (NTAPI *mvs_fn)(HANDLE, HANDLE, PVOID *, ULONG_PTR, SIZE_T, const LARGE_INTEGER *, SIZE_T *,
                                 SECTION_INHERIT, ULONG, ULONG);
static void *g_real_mvs;
static WCHAR g_winnt[300];
static SIZE_T g_winnt_len;
typedef union { UNICODE_STRING us; BYTE raw[sizeof(UNICODE_STRING) + 1040]; } mapped_name;

static BOOL name_of_mapping(void *base, mapped_name *nb)
{
    return NtQueryVirtualMemory(NtCurrentProcess(), base, (MEMORY_INFORMATION_CLASS)2 /* MemoryMappedFilenameInformation */,
                                nb, sizeof(*nb) - sizeof(WCHAR), NULL) >= 0 && nb->us.Buffer && nb->us.Length;
}

static BOOL windows_folder_nt(void)
{
    LDR_DATA_TABLE_ENTRY *nt = find_module(L"ntdll.dll");
    mapped_name nb;
    SIZE_T n, i, cut = 0, seen = 0;
    if (!nt || !name_of_mapping(nt->DllBase, &nb)) return FALSE;
    n = nb.us.Length / sizeof(WCHAR);
    for (i = n; i > 0; i--) if (nb.us.Buffer[i - 1] == '\\' && ++seen == 2) { cut = i - 1; break; }   /* drop \System32\ntdll.dll */
    if (!cut || cut >= sizeof(g_winnt) / sizeof(WCHAR)) return FALSE;
    for (i = 0; i < cut; i++) g_winnt[i] = nb.us.Buffer[i];
    g_winnt[cut] = 0;
    g_winnt_len = cut;
    return TRUE;
}

static BOOL in_windows_nt(const UNICODE_STRING *u)
{
    SIZE_T i, n = u->Length / sizeof(WCHAR);
    if (!g_winnt_len || n <= g_winnt_len) return !g_winnt_len;          /* unknown: never touched */
    for (i = 0; i < g_winnt_len; i++) if (vx_low(u->Buffer[i]) != vx_low(g_winnt[i])) return FALSE;
    return u->Buffer[g_winnt_len] == '\\' && !vx_windows_temp_rest(u->Buffer + g_winnt_len, n - g_winnt_len);
}

/* Is the whole image there? A program can also map a part of one, and
 * Windows does: shell32 looks at the first 64 KB of an .exe (what kind is it?).
 * Its import table is then not in memory, and nobody loads it from there. */
#ifndef SEC_IMAGE_NO_EXECUTE
#define SEC_IMAGE_NO_EXECUTE 0x11000000
#endif

static BOOL whole_image(void *base, const LARGE_INTEGER *off, const SIZE_T *view)
{
    const IMAGE_DOS_HEADER *d = base;
    const IMAGE_NT_HEADERS *nh;
#ifdef _WIN64
    const WORD want_magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
#else
    const WORD want_magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC;
#endif
    if (!view || *view < 0x1000 || (off && off->QuadPart)) return FALSE;
    if (d->e_magic != IMAGE_DOS_SIGNATURE || d->e_lfanew <= 0 || (SIZE_T)d->e_lfanew + sizeof(*nh) > *view) return FALSE;
    nh = (const IMAGE_NT_HEADERS *)((const BYTE *)base + d->e_lfanew);
    if (nh->Signature != IMAGE_NT_SIGNATURE || nh->OptionalHeader.Magic != want_magic) return FALSE;
    return nh->OptionalHeader.SizeOfImage <= *view;
}

static void lower_cookieless(BYTE *base)
{
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    BOOL pe64 = nh->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    USHORT *ss = (USHORT *)((BYTE *)&nh->OptionalHeader + 48);          /* Major/MinorSubsystemVersion */
    const IMAGE_DATA_DIRECTORY *dir = (const IMAGE_DATA_DIRECTORY *)((BYTE *)&nh->OptionalHeader + (pe64 ? 112 : 96));
    ULONG ndir = *(const ULONG *)((BYTE *)&nh->OptionalHeader + (pe64 ? 108 : 92));   /* NumberOfRvaAndSizes */
    ULONGLONG cookie = 0;
    PVOID page = ss;
    SIZE_T sz = 2 * sizeof(USHORT);
    ULONG old;
    if (VX_KUSER_NT_MAJOR != 6 || VX_KUSER_NT_MINOR != 3) return;
    if (ss[0] < 6 || (ss[0] == 6 && ss[1] < 3)) return;
    if (ndir > 10 && dir[10].VirtualAddress && dir[10].Size >= (pe64 ? 0x60u : 0x40u) &&
        dir[10].VirtualAddress + (pe64 ? 0x60u : 0x40u) <= nh->OptionalHeader.SizeOfImage)
        cookie = pe64 ? *(ULONGLONG *)(base + dir[10].VirtualAddress + 0x58) : *(ULONG *)(base + dir[10].VirtualAddress + 0x3C);
    if (cookie) return;
    if (NtProtectVirtualMemory(NtCurrentProcess(), &page, &sz, PAGE_READWRITE, &old) < 0) return;
    ss[0] = 6;
    ss[1] = 2;
    NtProtectVirtualMemory(NtCurrentProcess(), &page, &sz, old, &old);
    trace("8.1: a DLL without a security cookie that asks for 6.3 or later gets 6.2", NULL, NULL);
}

static BOOL mark_mapped_base(void *base)
{
    static RTL_SRWLOCK lock = RTL_SRWLOCK_INIT;
    static void *seen[64];
    static ULONG pos;
    ULONG i;
    RtlAcquireSRWLockExclusive(&lock);
    for (i = 0; i < 64; i++) {
        if (seen[i] == base) { RtlReleaseSRWLockExclusive(&lock); return FALSE; }
    }
    seen[pos++ & 63] = base;
    RtlReleaseSRWLockExclusive(&lock);
    return TRUE;
}

static NTSTATUS NTAPI hook_mvs(HANDLE sec, HANDLE proc, PVOID *base, ULONG_PTR zb, SIZE_T commit, const LARGE_INTEGER *off,
                               SIZE_T *view, SECTION_INHERIT inh, ULONG at, ULONG prot)
{
    NTSTATUS st = ((mvs_fn)g_real_mvs)(sec, proc, base, zb, commit, off, view, inh, at, prot);
    MEMORY_BASIC_INFORMATION mbi;
    mapped_name nb;
    if (st >= 0 && g_on && proc == NtCurrentProcess() && base && *base &&
        !(at & 0x01000000 /* SEC_IMAGE_NO_EXECUTE */) &&
        NtQueryVirtualMemory(proc, *base, MemoryBasicInformation, &mbi, sizeof(mbi), NULL) >= 0 &&
        mbi.Type == MEM_IMAGE && mbi.AllocationBase == *base &&
        !(mbi.AllocationProtect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY)) &&
        whole_image(*base, off, view) &&
        name_of_mapping(*base, &nb) && !in_windows_nt(&nb.us) &&
        mark_mapped_base(*base)) {
        trace_w("mapped:", nb.us.Buffer, nb.us.Length / sizeof(WCHAR));
        lower_cookieless(*base);
        rewrite(*base);
    }
    return st;
}

void map_hook(void)
{
    if (env_set(L"VX_NO_MAPHOOK")) return;
    if (!windows_folder_nt()) { trace("Windows folder not found: DLLs are rewritten when loaded only", NULL, NULL); return; }
    stub_hook("NtMapViewOfSection", (void *)hook_mvs, &g_real_mvs);
}
