/* ntvx - ntdll's Rtl and Ldr functions of Windows 7 to 10 that programs ask for by
 * name: extended thread contexts and thread selectors (crash reports: Microsoft's
 * dbghelp and dbgcore, which programs bring along), delay-loaded DLLs, packed data,
 * app container names. Expected answers: measured on Windows 7, 8 and 8.1
 * (tests/backport/t_sys.c). */
#include "ntvx_int.h"
#include "../common/xpress.h"

/* ---- extended contexts ------------------------------------------------------------
 * A CONTEXT with a table behind it that says where its parts are. Windows 7 brought
 * it for AVX registers; Vista keeps none of those for a thread, so there the parts are the
 * CONTEXT alone, laid out as Windows 7 does without extended state. */
typedef struct { LONG off; ULONG len; } chunk;
typedef struct { chunk all, legacy, xstate; } context_ex;
#define X86_CONTEXT        0x00010000u
#define X64_CONTEXT        0x00100000u
#define X86_CONTEXT_SIZE   716u
#define X86_CONTEXT_SHORT  204u             /* without the SSE registers (CONTEXT_EXTENDED_REGISTERS, 0x20) */

#if VX_OS < 601
static NTSTATUS context_size(ULONG flags, ULONG *size, ULONG *align)
{
#ifdef _WIN64
    if ((flags & X64_CONTEXT) == X64_CONTEXT) { *size = sizeof(CONTEXT); *align = 16; }
    else
#endif
    if (flags & X86_CONTEXT) { *size = X86_CONTEXT_SIZE; *align = 4; }
    else return ST_INVALID_PARAMETER;
    return flags & 0x40 ? ST_NOT_SUPPORTED : 0;         /* CONTEXT_XSTATE */
}

VX_EXPORT NTSTATUS NTAPI vx_RtlGetExtendedContextLength(ULONG flags, ULONG *len)
{
    ULONG size, align;
    NTSTATUS st = context_size(flags, &size, &align);
    VX_TRACE("RtlGetExtendedContextLength");
    if (st < 0) return st;
    *len = size + sizeof(context_ex) + align - 1;
    return 0;
}

VX_EXPORT NTSTATUS NTAPI vx_RtlInitializeExtendedContext(PVOID mem, ULONG flags, context_ex **out)
{
    ULONG size, align;
    NTSTATUS st = context_size(flags, &size, &align);
    BYTE *c = (BYTE *)(((ULONG_PTR)mem + align - 1) & ~(ULONG_PTR)(align - 1));
    context_ex *ex = (context_ex *)(c + size);
    VX_TRACE("RtlInitializeExtendedContext");
    if (st < 0) return st;
    ex->all.off = ex->legacy.off = -(LONG)size;
    ex->all.len = size + sizeof(*ex);
    ex->legacy.len = size == X86_CONTEXT_SIZE && !(flags & 0x20) ? X86_CONTEXT_SHORT : size;
    ex->xstate.off = sizeof(*ex) + 1;
    ex->xstate.len = 0;
    if (size == X86_CONTEXT_SIZE) *(ULONG *)c = flags;
    else ((CONTEXT *)c)->ContextFlags = flags;
    *out = ex;
    return 0;
}

VX_EXPORT CONTEXT *NTAPI vx_RtlLocateLegacyContext(context_ex *ex, ULONG *len)
{
    VX_TRACE("RtlLocateLegacyContext");
    if (len) *len = ex->legacy.len;
    return (CONTEXT *)((BYTE *)ex + ex->legacy.off);
}

VX_EXPORT PVOID NTAPI vx_RtlLocateExtendedFeature(context_ex *ex, ULONG id, ULONG *len)
{
    VX_TRACE("RtlLocateExtendedFeature");
    return NULL;
}
VX_EXPORT void NTAPI vx_RtlSetExtendedFeaturesMask(context_ex *ex, ULONG64 mask) { VX_TRACE("RtlSetExtendedFeaturesMask"); }
VX_EXPORT ULONG64 NTAPI vx_RtlGetExtendedFeaturesMask(context_ex *ex) { VX_TRACE("RtlGetExtendedFeaturesMask"); return 0; }
VX_EXPORT ULONG64 NTAPI vx_RtlGetEnabledExtendedFeatures(ULONG64 mask) { VX_TRACE("RtlGetEnabledExtendedFeatures"); return 0; }
#define ExLength vx_RtlGetExtendedContextLength
#define ExInit   vx_RtlInitializeExtendedContext
#define ExLocate vx_RtlLocateExtendedFeature
#else
NTSTATUS NTAPI RtlGetExtendedContextLength(ULONG, ULONG *);
PVOID NTAPI RtlLocateExtendedFeature(CONTEXT_EX *, ULONG, ULONG *);
#define ExLength RtlGetExtendedContextLength
#define ExInit(m, f, o) RtlInitializeExtendedContext(m, f, (CONTEXT_EX **)(o))
#define ExLocate(e, i, l) RtlLocateExtendedFeature((CONTEXT_EX *)(e), i, l)
#endif

/* Windows 10: with a choice of the parts to be stored close together, which the older
 * Windows never do */
VX_EXPORT NTSTATUS NTAPI vx_RtlGetExtendedContextLength2(ULONG flags, ULONG *len, ULONG64 compaction)
{
    VX_TRACE("RtlGetExtendedContextLength2");
    return ExLength(flags, len);
}
VX_EXPORT NTSTATUS NTAPI vx_RtlInitializeExtendedContext2(PVOID mem, ULONG flags, context_ex **out, ULONG64 compaction)
{
    VX_TRACE("RtlInitializeExtendedContext2");
    return ExInit(mem, flags, out);
}
VX_EXPORT PVOID NTAPI vx_RtlLocateExtendedFeature2(context_ex *ex, ULONG id, const void *config, ULONG *len)
{
    VX_TRACE("RtlLocateExtendedFeature2");
    return ExLocate(ex, id, len);
}

#if VX_OS < 602
VX_EXPORT NTSTATUS NTAPI vx_RtlCopyContext(CONTEXT *to, DWORD flags, CONTEXT *from)
{
    typedef BOOL (WINAPI *copy_fn)(CONTEXT *, DWORD, CONTEXT *);
    static copy_fn copy;
    DWORD saved = GetLastError();
    NTSTATUS st = 0;
    VX_TRACE("RtlCopyContext");
    if (!copy && !(copy = (copy_fn)(void *)ntvx_kernel("CopyContext"))) return ST_NOT_IMPLEMENTED;
    if (!copy(to, flags, from)) st = ntvx_status(GetLastError());
    SetLastError(saved);
    return st;
}
#endif

/* ---- a 32-bit thread's selectors ----------------------------------------------------
 * (kernelvx has kernel32's form of it.) */
#if VX_OS < 601 && defined(_WIN64)
#include "../common/wow64sel.h"
VX_EXPORT NTSTATUS NTAPI vx_RtlWow64GetThreadSelectorEntry(HANDLE thread, PVOID info, ULONG len, ULONG *ret)
{
    struct { ULONG selector; ULONG entry[2]; } *d = info;
    NTSTATUS st;
    VX_TRACE("RtlWow64GetThreadSelectorEntry");
    if (len != sizeof(*d)) return ST_INFO_LENGTH_MISMATCH;
    if ((st = wow64_selector(thread, d->selector, d->entry)) >= 0 && ret) *ret = sizeof(d->entry);
    return st;
}
#endif

/* ---- delay-loaded DLLs, DLL folders ------------------------------------------------- */
#if VX_OS < 602
VX_EXPORT PVOID NTAPI vx_LdrResolveDelayLoadedAPI(PVOID base, const void *desc, PVOID fail_dll, PVOID fail_sys, PVOID *thunk, ULONG flags)
{
    typedef PVOID (WINAPI *fn_t)(PVOID, const void *, PVOID, PVOID, PVOID *, DWORD);
    static fn_t fn;
    VX_TRACE("LdrResolveDelayLoadedAPI");
    if (!fn) fn = (fn_t)(void *)ntvx_kernel("ResolveDelayLoadedAPI");
    return fn ? fn(base, desc, fail_dll, fail_sys, thunk, flags) : NULL;
}

VX_EXPORT NTSTATUS NTAPI vx_LdrResolveDelayLoadsFromDll(PVOID base, PCSTR dll, ULONG flags)
{
    typedef HRESULT (WINAPI *fn_t)(PVOID, LPCSTR, DWORD);
    static fn_t fn;
    HRESULT hr;
    VX_TRACE("LdrResolveDelayLoadsFromDll");
    if (!fn && !(fn = (fn_t)(void *)ntvx_kernel("ResolveDelayLoadsFromDll"))) return ST_NOT_IMPLEMENTED;
    hr = fn(base, dll, flags);                                  /* (its failures are statuses already) */
    return hr == E_INVALIDARG ? ST_INVALID_PARAMETER : hr;
}

VX_EXPORT NTSTATUS NTAPI vx_LdrAddDllDirectory(const UNICODE_STRING *dir, PVOID *cookie)
{
    typedef PVOID (WINAPI *fn_t)(PCWSTR);
    static fn_t fn;
    DWORD saved = GetLastError();
    NTSTATUS st = 0;
    WCHAR *z;
    VX_TRACE("LdrAddDllDirectory");
    if (!dir || !cookie) return ST_INVALID_PARAMETER;
    if (!fn && !(fn = (fn_t)(void *)ntvx_kernel("AddDllDirectory"))) return ST_NOT_IMPLEMENTED;
    if (!(z = HeapAlloc(GetProcessHeap(), 0, dir->Length + 2))) return (NTSTATUS)0xC0000017;
    vx_memcpy(z, dir->Buffer, dir->Length);
    z[dir->Length / 2] = 0;
    if (!(*cookie = fn(z))) {
        DWORD err = GetLastError();
        st = err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND ? (NTSTATUS)0xC0000034 : ntvx_status(err);
    }
    HeapFree(GetProcessHeap(), 0, z);
    SetLastError(saved);
    return st;
}

VX_EXPORT NTSTATUS NTAPI vx_LdrRemoveDllDirectory(PVOID cookie)
{
    typedef BOOL (WINAPI *fn_t)(PVOID);
    static fn_t fn;
    DWORD saved = GetLastError();
    BOOL ok;
    VX_TRACE("LdrRemoveDllDirectory");
    if (!cookie) return ST_INVALID_PARAMETER;
    if (!fn && !(fn = (fn_t)(void *)ntvx_kernel("RemoveDllDirectory"))) return ST_NOT_IMPLEMENTED;
    ok = fn(cookie);
    SetLastError(saved);
    return ok ? 0 : ST_INVALID_PARAMETER;
}

VX_EXPORT NTSTATUS NTAPI vx_LdrSetDefaultDllDirectories(ULONG flags)
{
    typedef BOOL (WINAPI *fn_t)(DWORD);
    static fn_t fn;
    DWORD saved = GetLastError();
    BOOL ok;
    VX_TRACE("LdrSetDefaultDllDirectories");
    if (!fn && !(fn = (fn_t)(void *)ntvx_kernel("SetDefaultDllDirectories"))) return ST_NOT_IMPLEMENTED;
    ok = fn(flags);
    SetLastError(saved);
    return ok ? 0 : ST_INVALID_PARAMETER;
}

/* ---- packed data --------------------------------------------------------------------- */
VX_EXPORT NTSTATUS NTAPI vx_RtlDecompressBufferEx(USHORT format, BYTE *out, ULONG nout, BYTE *in, ULONG nin, ULONG *got, PVOID work)
{
    VX_TRACE("RtlDecompressBufferEx");
    switch (format & 0xFF) {
    case 0: case 1: return ST_INVALID_PARAMETER;
    case 2: return RtlDecompressBuffer(format, out, nout, in, nin, got);
    case 3: return xpress_unpack(out, nout, in, nin, got);
    case 4: return xpress_huff_unpack(out, nout, in, nin, got);
    }
    return (NTSTATUS)0xC000025FL;                               /* STATUS_UNSUPPORTED_COMPRESSION */
}

/* Vista's and 7's know LZNT1 (2) and answer "unsupported" to Xpress (3) and Xpress with
 * Huffman codes (4), which Windows 8 added. Everything else stays with Windows. */
#define ENGINE_MAX 0x100
static BOOL xpress_format(USHORT format) { return (format & 0xFF) == 3 || (format & 0xFF) == 4; }
static BOOL xpress_engine(USHORT format) { return (format & 0xFF00) == 0 || (format & 0xFF00) == ENGINE_MAX; }

VX_EXPORT NTSTATUS NTAPI vx_RtlGetCompressionWorkSpaceSize(USHORT format, ULONG *pack, ULONG *unpack)
{
    VX_TRACE("RtlGetCompressionWorkSpaceSize");
    if (!xpress_format(format)) return RtlGetCompressionWorkSpaceSize(format, pack, unpack);
    if (!xpress_engine(format)) return ST_NOT_SUPPORTED;
    *pack = ((format & 0xFF) == 3 ? XPRESS_WORK : XPRESS_HUFF_WORK) + 3;        /* (3: the program's memory may lie anywhere) */
    *unpack = (format & 0xFF) == 3 ? 0 : 5161;                                  /* what 8 says; not used here */
    return 0;
}

VX_EXPORT NTSTATUS NTAPI vx_RtlCompressBuffer(USHORT format, BYTE *in, ULONG nin, BYTE *out, ULONG nout, ULONG chunk, ULONG *got, PVOID work)
{
    void *w = (void *)(((ULONG_PTR)work + 3) & ~(ULONG_PTR)3);
    VX_TRACE("RtlCompressBuffer");
    if (!xpress_format(format)) return RtlCompressBuffer(format, in, nin, out, nout, chunk, got, work);
    if (!xpress_engine(format)) return ST_NOT_SUPPORTED;
    if ((format & 0xFF) == 4) return xpress_huff_pack(out, nout, in, nin, got, format & ENGINE_MAX, w);
    if (!nin) return XP_SMALL;                                                  /* (as 8 answers) */
    return xpress_pack(out, nout, in, nin, got, format & ENGINE_MAX, w);
}

VX_EXPORT NTSTATUS NTAPI vx_RtlDecompressBuffer(USHORT format, BYTE *out, ULONG nout, BYTE *in, ULONG nin, ULONG *got)
{
    VX_TRACE("RtlDecompressBuffer");
    if ((format & 0xFF) == 3) return xpress_unpack(out, nout, in, nin, got);
    if ((format & 0xFF) == 4) return (NTSTATUS)0xC00000E8L;                     /* STATUS_INVALID_USER_BUFFER: it needs RtlDecompressBufferEx */
    return RtlDecompressBuffer(format, out, nout, in, nin, got);
}

/* CRC-32C (Castagnoli) and CRC-64/NVME: that is what Windows 8's two are, measured */
VX_EXPORT ULONG NTAPI vx_RtlCrc32(const void *p, SIZE_T n, ULONG crc)
{
    const BYTE *b = p;
    int i;
    VX_TRACE("RtlCrc32");
    for (crc = ~crc; n; n--) for (crc ^= *b++, i = 0; i < 8; i++) crc = crc >> 1 ^ (crc & 1 ? 0x82F63B78u : 0);
    return ~crc;
}
VX_EXPORT ULONG64 NTAPI vx_RtlCrc64(const void *p, SIZE_T n, ULONG64 crc)
{
    const BYTE *b = p;
    int i;
    VX_TRACE("RtlCrc64");
    for (crc = ~crc; n; n--) for (crc ^= *b++, i = 0; i < 8; i++) crc = crc >> 1 ^ (crc & 1 ? 0x9A6C9329AC4BC9B5ull : 0);
    return ~crc;
}

VX_EXPORT BOOLEAN NTAPI vx_RtlQueryUnbiasedInterruptTime(ULONG64 *t)
{
    typedef BOOL (WINAPI *fn_t)(ULONG64 *);
    static fn_t fn;
    VX_TRACE("RtlQueryUnbiasedInterruptTime");
    if (!t || (!fn && !(fn = (fn_t)(void *)ntvx_kernel("QueryUnbiasedInterruptTime")))) return FALSE;
    return fn(t) != 0;
}

/* ---- app containers --------------------------------------------------------------------
 * S-1-15-2-... names a package, S-1-15-3-... something it may do. No process is in a
 * container before Windows 8; the names can still be made. */
static BOOL of_app(PSID sid, ULONG first)
{
    static const BYTE app[6] = { 0, 0, 0, 0, 0, 15 };
    int i;
    if (!sid || !IsValidSid(sid)) return FALSE;
    for (i = 0; i < 6; i++) if (GetSidIdentifierAuthority(sid)->Value[i] != app[i]) return FALSE;
    return *GetSidSubAuthorityCount(sid) && *GetSidSubAuthority(sid, 0) == first;
}
VX_EXPORT BOOLEAN NTAPI vx_RtlIsPackageSid(PSID sid)    { VX_TRACE("RtlIsPackageSid"); return (BOOLEAN)of_app(sid, 2); }
VX_EXPORT BOOLEAN NTAPI vx_RtlIsCapabilitySid(PSID sid) { VX_TRACE("RtlIsCapabilitySid"); return (BOOLEAN)of_app(sid, 3); }

VX_EXPORT NTSTATUS NTAPI vx_RtlCheckTokenMembershipEx(HANDLE token, PSID sid, ULONG flags, BOOLEAN *member)
{
    DWORD saved = GetLastError();
    BOOL is = FALSE;
    NTSTATUS st;
    VX_TRACE("RtlCheckTokenMembershipEx");
    if (flags & ~1u) return ST_INVALID_PARAMETER;               /* 1: app containers' own groups too */
    if (!member) return ST_ACCESS_VIOLATION;
    st = CheckTokenMembership(token, sid, &is) ? 0 : ntvx_status(GetLastError());
    *member = st >= 0 && is;
    SetLastError(saved);
    return st;
}
VX_EXPORT NTSTATUS NTAPI vx_RtlCheckTokenMembership(HANDLE token, PSID sid, BOOLEAN *member)
{
    return vx_RtlCheckTokenMembershipEx(token, sid, 0, member);
}

/* Whoever is in no container may do it all: that is what Windows 8 and 8.1 answer. */
VX_EXPORT NTSTATUS NTAPI vx_RtlCheckTokenCapability(HANDLE token, PSID sid, BOOLEAN *has)
{
    VX_TRACE("RtlCheckTokenCapability");
    if (!has) return ST_ACCESS_VIOLATION;
    *has = TRUE;
    return 0;
}

/* for a token without a container: an empty name */
VX_EXPORT NTSTATUS NTAPI vx_RtlGetAppContainerNamedObjectPath(HANDLE token, PSID sid, BOOLEAN relative, UNICODE_STRING *path)
{
    static const WCHAR folder[] = L"AppContainerNamedObjects\\";
    WCHAR text[260];
    UNICODE_STRING s;
    DWORD session = 0;
    NTSTATUS st;
    VX_TRACE("RtlGetAppContainerNamedObjectPath");
    if (!path) return ST_ACCESS_VIOLATION;
    text[0] = 0;
    if (sid) {
        if (!relative) { ProcessIdToSessionId(GetCurrentProcessId(), &session); wsprintfW(text, L"\\Sessions\\%u\\", session); }
        vx_wcscatn(text, folder, 260);
        if ((st = RtlConvertSidToUnicodeString(&s, sid, TRUE)) < 0) return st;
        vx_wcscatn(text, s.Buffer, 260);
        RtlFreeUnicodeString(&s);
    }
    return RtlCreateUnicodeString(path, text) ? 0 : (NTSTATUS)0xC0000017;
}

/* the "no fence" forms leave out a memory barrier that a thread could do without */
void NTAPI vx_RtlWakeAddressAll(PVOID);
void NTAPI vx_RtlWakeAddressSingle(PVOID);
VX_EXPORT void NTAPI vx_RtlWakeAddressAllNoFence(PVOID addr)    { vx_RtlWakeAddressAll(addr); }
VX_EXPORT void NTAPI vx_RtlWakeAddressSingleNoFence(PVOID addr) { vx_RtlWakeAddressSingle(addr); }
#endif

/* Windows 10's forms of FlsGetValue and FlsSetValue */
VX_EXPORT NTSTATUS NTAPI vx_RtlFlsGetValue(ULONG i, PVOID *value)
{
    DWORD saved = GetLastError(), err;
    VX_TRACE("RtlFlsGetValue");
    *value = FlsGetValue(i);
    err = GetLastError();
    SetLastError(saved);
    return *value || !err ? 0 : ST_INVALID_PARAMETER;
}
VX_EXPORT NTSTATUS NTAPI vx_RtlFlsSetValue(ULONG i, PVOID value)
{
    DWORD saved = GetLastError();
    BOOL ok = FlsSetValue(i, value);
    VX_TRACE("RtlFlsSetValue");
    SetLastError(saved);
    return ok ? 0 : ST_INVALID_PARAMETER;
}
