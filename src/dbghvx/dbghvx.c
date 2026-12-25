/* dbghvx.dll - dbghelp companion for Windows Vista and 7: a few functions of Windows 7's,
 * and Windows 8's for functions built into others.
 *
 * Crash helpers that programs bring along import them (mgwhelp.dll, in GIMP and
 * others), and then the program does not start. Many programs have a newer
 * dbghelp.dll of their own: that one is used, and this never loaded
 * (companions.h, VX_FEW).
 *
 * dbghelp.h; Microsoft Learn, SymSetContext: the context is set by the
 * instruction's address, and setting the same one again "fails" without an error. */
#include "../common/vx.h"
#include <dbghelp.h>

#if VX_OS < 601
VX_EXPORT BOOL WINAPI vx_SymSetScopeFromAddr(HANDLE process, ULONG64 address)
{
    IMAGEHLP_STACK_FRAME f;
    VX_TRACE("SymSetScopeFromAddr");
    vx_memset(&f, 0, sizeof(f));
    f.InstructionOffset = address;
    SetLastError(ERROR_SUCCESS);
    return SymSetContext(process, &f, NULL) || GetLastError() == ERROR_SUCCESS;
}

VX_EXPORT BOOL WINAPI vx_SymSetScopeFromIndex(HANDLE process, ULONG64 base, DWORD index)
{
    SYMBOL_INFO s;
    VX_TRACE("SymSetScopeFromIndex");
    vx_memset(&s, 0, sizeof(s));
    s.SizeOfStruct = sizeof(s);
    s.MaxNameLen = 1;
    return SymFromIndex(process, base, index, &s) && vx_SymSetScopeFromAddr(process, s.Address);
}

VX_EXPORT BOOL WINAPI vx_EnumerateLoadedModulesEx(HANDLE process, PENUMLOADED_MODULES_CALLBACK64 cb, PVOID ctx)
{
    VX_TRACE("EnumerateLoadedModulesEx");
    return EnumerateLoadedModules64(process, cb, ctx);
}

VX_EXPORT BOOL WINAPI vx_EnumerateLoadedModulesExW(HANDLE process, PENUMLOADED_MODULES_CALLBACKW64 cb, PVOID ctx)
{
    VX_TRACE("EnumerateLoadedModulesExW");
    return EnumerateLoadedModulesW64(process, cb, ctx);
}

/* The types whose name fits a mask. Vista lists all types (SymEnumTypes) and has the comparison, too.
 * As in Windows 7: "module!mask", the module counts only without a base address; no mask, all types;
 * capitals count unless the program has set SYMOPT_CASE_INSENSITIVE. */
#define TYPES_BY_NAME(X, T, INFO, CB, MCB, S) \
struct types##X { const T *mask, *mod; CB cb; PVOID ctx; HANDLE process; BOOL capitals, stop, some; }; \
static BOOL CALLBACK type##X(INFO s, ULONG size, PVOID p) \
{ \
    struct types##X *t = p; \
    if (t->mask && *t->mask && !SymMatchString##X(s->Name, t->mask, t->capitals)) return TRUE; \
    if (t->cb(s, size, t->ctx)) return TRUE; \
    t->stop = TRUE; \
    return FALSE; \
} \
static BOOL CALLBACK module##X(MCB name, DWORD64 base, PVOID p) \
{ \
    struct types##X *t = p; \
    if (*t->mod && !SymMatchString##X(name, t->mod, FALSE)) return TRUE; \
    if (S(t->process, base, type##X, t)) t->some = TRUE; \
    return !t->stop; \
} \
VX_EXPORT BOOL WINAPI vx_SymEnumTypesByName##X(HANDLE process, ULONG64 base, const T *mask, CB cb, PVOID ctx) \
{ \
    struct types##X t = { mask, NULL, cb, ctx, process, !(SymGetOptions() & SYMOPT_CASE_INSENSITIVE) }; \
    const T *p = mask; \
    T mod[MAX_PATH]; \
    VX_TRACE("SymEnumTypesByName"); \
    while (p && *p && *p != '!') p++; \
    if (p && *p) t.mask = p + 1; else p = NULL; \
    if (!cb || (!base && !p) || p - mask >= MAX_PATH) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; } \
    if (base) return S(process, base, type##X, &t); \
    vx_memcpy(mod, mask, (p - mask) * sizeof(T)); \
    mod[p - mask] = 0; \
    t.mod = mod; \
    return SymEnumerateModules64_##X(process, module##X, &t) && t.some; \
}
#define SymEnumerateModules64_A SymEnumerateModules64
#define SymEnumerateModules64_W SymEnumerateModulesW64
#define vx_SymEnumTypesByNameA vx_SymEnumTypesByName
TYPES_BY_NAME(A, char, PSYMBOL_INFO, PSYM_ENUMERATESYMBOLS_CALLBACK, PCSTR, SymEnumTypes)
TYPES_BY_NAME(W, WCHAR, PSYMBOL_INFOW, PSYM_ENUMERATESYMBOLS_CALLBACKW, PCWSTR, SymEnumTypesW)
#endif

/* ---- inline frames (Windows 8) -------------------------------------------------------
 * dbghelp of Vista and 7 does not read from a .pdb which functions were built into which:
 * for it no address lies in such a one, and that is the answer. A program then has the
 * stack it had before Windows 8. */
#define NO_INLINE(ctx) ((ctx) == INLINE_FRAME_CONTEXT_INIT || (ctx) == INLINE_FRAME_CONTEXT_IGNORE)
#define NONE(ctx) do { if (!NO_INLINE(ctx)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; } } while (0)

VX_EXPORT DWORD WINAPI vx_SymAddrIncludeInlineTrace(HANDLE process, DWORD64 address) { VX_TRACE("SymAddrIncludeInlineTrace"); return 0; }

VX_EXPORT BOOL WINAPI vx_SymQueryInlineTrace(HANDLE process, DWORD64 start, DWORD start_ctx, DWORD64 start_ret, DWORD64 cur, DWORD *ctx, DWORD *frame)
{
    VX_TRACE("SymQueryInlineTrace");
    if (ctx) *ctx = INLINE_FRAME_CONTEXT_INIT;
    if (frame) *frame = 0;
    SetLastError(ERROR_NOT_FOUND);
    return FALSE;
}

VX_EXPORT DWORD WINAPI vx_SymCompareInlineTrace(HANDLE process, DWORD64 a, DWORD ctx, DWORD64 ret_a, DWORD64 b, DWORD64 ret_b)
{
    DWORD64 da = 0, db = 0;
    SYMBOL_INFO sa, sb;
    VX_TRACE("SymCompareInlineTrace");
    if (!NO_INLINE(ctx)) return 0;                  /* SYM_INLINE_COMP_ERROR */
    vx_memset(&sa, 0, sizeof(sa));
    sa.SizeOfStruct = sizeof(sa);
    sa.MaxNameLen = 1;
    vx_memcpy(&sb, &sa, sizeof(sb));
    if (!SymFromAddr(process, a, &da, &sa) || !SymFromAddr(process, b, &db, &sb)) return 0;
    return sa.Address == sb.Address && ret_a == ret_b ? 1 : 5;      /* ..._IDENTICAL, ..._DIFFERENT */
}

VX_EXPORT BOOL WINAPI vx_SymFromInlineContext(HANDLE process, DWORD64 address, ULONG ctx, PDWORD64 displacement, PSYMBOL_INFO s)
{ VX_TRACE("SymFromInlineContext"); NONE(ctx); return SymFromAddr(process, address, displacement, s); }
VX_EXPORT BOOL WINAPI vx_SymFromInlineContextW(HANDLE process, DWORD64 address, ULONG ctx, PDWORD64 displacement, PSYMBOL_INFOW s)
{ VX_TRACE("SymFromInlineContextW"); NONE(ctx); return SymFromAddrW(process, address, displacement, s); }
VX_EXPORT BOOL WINAPI vx_SymGetLineFromInlineContext(HANDLE process, DWORD64 address, ULONG ctx, DWORD64 base, PDWORD displacement, PIMAGEHLP_LINE64 line)
{ VX_TRACE("SymGetLineFromInlineContext"); NONE(ctx); return SymGetLineFromAddr64(process, address, displacement, line); }
VX_EXPORT BOOL WINAPI vx_SymGetLineFromInlineContextW(HANDLE process, DWORD64 address, ULONG ctx, DWORD64 base, PDWORD displacement, PIMAGEHLP_LINEW64 line)
{ VX_TRACE("SymGetLineFromInlineContextW"); NONE(ctx); return SymGetLineFromAddrW64(process, address, displacement, line); }

VX_EXPORT BOOL WINAPI vx_SymSetScopeFromInlineContext(HANDLE process, ULONG64 address, ULONG ctx)
{
    VX_TRACE("SymSetScopeFromInlineContext");
    NONE(ctx);
#if VX_OS < 601
    return vx_SymSetScopeFromAddr(process, address);
#else
    return SymSetScopeFromAddr(process, address);
#endif
}

/* STACKFRAME_EX is a STACKFRAME64 with two fields more; the flags (SYM_STKWALK_...) only
 * change what Windows 8 does by itself */
VX_EXPORT BOOL WINAPI vx_StackWalkEx(DWORD machine, HANDLE process, HANDLE thread, LPSTACKFRAME_EX frame, PVOID context, PREAD_PROCESS_MEMORY_ROUTINE64 read,
                                     PFUNCTION_TABLE_ACCESS_ROUTINE64 table, PGET_MODULE_BASE_ROUTINE64 base, PTRANSLATE_ADDRESS_ROUTINE64 translate, DWORD flags)
{
    BOOL ok;
    VX_TRACE("StackWalkEx");
    ok = StackWalk64(machine, process, thread, (STACKFRAME64 *)frame, context, read, table, base, translate);
    if (ok && frame->StackFrameSize >= sizeof(*frame) && frame->InlineFrameContext != INLINE_FRAME_CONTEXT_IGNORE) frame->InlineFrameContext = INLINE_FRAME_CONTEXT_INIT;
    return ok;
}

/* the options (1 the default, 2 those built in as well): the built-in ones are not known */
VX_EXPORT BOOL WINAPI vx_SymEnumSymbolsEx(HANDLE process, ULONG64 base, PCSTR mask, PSYM_ENUMERATESYMBOLS_CALLBACK cb, PVOID ctx, DWORD options)
{ VX_TRACE("SymEnumSymbolsEx"); return SymEnumSymbols(process, base, mask, cb, ctx); }
VX_EXPORT BOOL WINAPI vx_SymEnumSymbolsExW(HANDLE process, ULONG64 base, PCWSTR mask, PSYM_ENUMERATESYMBOLS_CALLBACKW cb, PVOID ctx, DWORD options)
{ VX_TRACE("SymEnumSymbolsExW"); return SymEnumSymbolsW(process, base, mask, cb, ctx); }
