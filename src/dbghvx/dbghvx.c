/* dbghvx.dll - dbghelp companion for Windows Vista: a few functions of Windows 7's.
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
