/* dbghelp's SymEnumTypesByName (Windows 7), on dbgmod.dll beside this program */
#include "bp.h"
#include <dbghelp.h>
#define dbg L"dbghelp.dll"

static int g_n, g_apple, g_stop;
static BOOL CALLBACK one(PSYMBOL_INFO s, ULONG size, PVOID ctx)
{
    g_n++;
    if (!vx_strcmp(s->Name, "vx_apple")) { g_apple++; OK(s->Size == 16 && size == 16 && s->ModBase == 0x10000000); }
    OK(ctx == &g_n);
    return !g_stop;
}
static BOOL CALLBACK onew(PSYMBOL_INFOW s, ULONG size, PVOID ctx)
{
    g_n++;
    if (!vx_wcscmp(s->Name, L"vx_apple")) { g_apple++; OK(s->Size == 16 && size == 16); }
    return !g_stop;
}

void t_dbg(void)
{
    /* the numbers are what Windows 7's own dbghelp.dll finds */
    static const struct { const char *mask; int n, apple; } t[] = { { NULL, 9, 3 }, { "", 9, 3 }, { "*", 9, 3 }, { "vx_*", 9, 3 }, { "vx_p*", 6, 0 }, { "VX_P*", 0, 0 }, { "vx_a*", 3, 3 }, { "dbgmod!vx_a*", 3, 3 }, { "nomod!vx_a*", 3, 3 }, { "nope*", 0, 0 }, { "vx_[a]*", 3, 3 }, { "!vx_a*", 3, 3 } };
    if (bp_vx && bp_wine && !bp_load(L"svx.dll")) { INFO(L"  Windows 7 has it, here it would be Wine's\r\n"); return; }
    FN(dbg, SymEnumTypesByName, BOOL, (HANDLE, ULONG64, PCSTR, PSYM_ENUMERATESYMBOLS_CALLBACK, PVOID));
    FN(dbg, SymEnumTypesByNameW, BOOL, (HANDLE, ULONG64, PCWSTR, PSYM_ENUMERATESYMBOLS_CALLBACKW, PVOID));
    FN(dbg, SymInitializeW, BOOL, (HANDLE, PCWSTR, BOOL));
    FN(dbg, SymLoadModuleExW, DWORD64, (HANDLE, HANDLE, PCWSTR, PCWSTR, DWORD64, DWORD, void *, DWORD));
    FN(dbg, SymSetOptions, DWORD, (DWORD));
    FN(dbg, SymCleanup, BOOL, (HANDLE));
    WCHAR dir[MAX_PATH], w[64], *p;
    HANDLE me = GetCurrentProcess();
    ULONG64 b;
    unsigned i;
    int all;
    BOOL real = !bp_builtin(dbg);
    if (!pSymEnumTypesByName || !pSymEnumTypesByNameW || !pSymInitializeW) return;
    GetModuleFileNameW(NULL, dir, MAX_PATH);
    for (p = dir + vx_wcslen(dir); p[-1] != '\\'; p--) ;
    *p = 0;
    OK(pSymInitializeW(me, dir, FALSE));
    vx_wcscatn(dir, L"dbgmod.dll", MAX_PATH);
    b = pSymLoadModuleExW(me, NULL, dir, L"dbgmod", 0x10000000, 0, NULL, 0);
    EQ(b, 0x10000000);
    for (i = 0; i < sizeof(t) / sizeof(*t); i++) {
        BOOL r;
        g_n = g_apple = 0;
        r = pSymEnumTypesByName(me, b, t[i].mask, one, &g_n);
        if (bp_wine && bp_vx && !real && !r) { INFO(L"  Wine's dbghelp lists no types here\r\n"); break; }
        OK(r);
        if (bp_wine && bp_vx && !real) { if (t[i].n) OK(g_n); else EQ(g_n, 0); OK(!g_apple == !t[i].apple); }      /* (Wine's lists each type once) */
        else if (bp_vx) { OK(t[i].n ? g_n >= t[i].n : !g_n); OK(!g_apple == !t[i].apple); }      /* (Vista's lists some types once more) */
        else { EQ(g_n, t[i].n); EQ(g_apple, t[i].apple); }
        all = g_n;
        MultiByteToWideChar(CP_ACP, 0, t[i].mask ? t[i].mask : "", -1, w, 64);
        g_n = 0; OK(pSymEnumTypesByNameW(me, b, t[i].mask ? w : NULL, onew, &g_n)); EQ(g_n, all);
    }
    FAILS(pSymEnumTypesByName(me, 0, "vx_*", one, &g_n), ERROR_INVALID_PARAMETER);
    g_n = 0; OK(pSymEnumTypesByName(me, 0, "dbg*!vx_*", one, &g_n)); OK(g_n);
    g_n = 0; OK(pSymEnumTypesByNameW(me, 0, L"dbgmod!vx_*", onew, &g_n)); OK(g_n);
    g_n = 0; OK(!pSymEnumTypesByName(me, 0, "nomod!vx_*", one, &g_n)); EQ(g_n, 0);
    EQ(pSymLoadModuleExW(me, NULL, dir, L"dbgmod2", 0x20000000, 0, NULL, 0), 0x20000000);
    g_stop = 1; g_n = 0; pSymEnumTypesByName(me, b, "vx_*", one, &g_n); EQ(g_n, 1);
#define STOPS (g_n == 1 || (!(bp_vx && bp_vista_only()) && g_n == 2))
    g_n = 0; pSymEnumTypesByName(me, 0, "dbgmod!vx_*", one, &g_n); OK(STOPS);      /* (Windows 7 stops only the module it is in; Microsoft Learn: the enumeration) */
    g_n = 0; pSymEnumTypesByName(me, 0, "dbg*!vx_*", one, &g_n); OK(STOPS); g_stop = 0;     /* (two modules) */
    if (pSymSetOptions) { pSymSetOptions(SYMOPT_CASE_INSENSITIVE); g_n = 0; pSymEnumTypesByName(me, b, "VX_P*", one, &g_n); OK(g_n); }
    g_n = 0; OK(!pSymEnumTypesByName(me, 0x5000, "vx_*", one, &g_n)); EQ(g_n, 0);
    if (pSymCleanup) pSymCleanup(me);
}
