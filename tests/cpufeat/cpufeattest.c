/* cpufeattest: which instructions a processor has, and which of them Windows
 * lets programs use (src/vxauto/cpufeat.h), from the processor's CPUID
 * answers. The case that matters: a processor with AVX on Windows Vista,
 * which never turns AVX on (no XSAVE support before Windows 7 SP1): an
 * error report must not say the processor lacks it (a real Vista PC with a
 * Skylake i7: "This processor has no AVX"). */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include "../../src/vxauto/cpufeat.h"

static int g_fail;
static void check(BOOL ok, const WCHAR *what)
{
    con_print(L"%s: %s\r\n", ok ? L"PASS" : L"FAIL", what);
    if (!ok) g_fail++;
}

int wmain(void)
{
    /* leaf 1 ECX: SSE3 0, SSSE3 9, SSE4.1 19, SSE4.2 20, MOVBE 22, POPCNT 23,
     * AES 25, OSXSAVE 27, AVX 28, RDRAND 30; leaf 7 EBX: BMI 3, AVX2 5, AVX-512F 16, SHA 29 */
    DWORD sky1 = 1u | 1u << 9 | 1u << 19 | 1u << 20 | 1u << 22 | 1u << 23 | 1u << 25 | 1u << 28 | 1u << 30;
    DWORD sky7 = 1u << 3 | 1u << 5;
    DWORD c2d1 = 1u | 1u << 9 | 1u << 19;          /* Core 2 (Penryn): no AVX at all */
    BOOL has[VX_CPU_N], off[VX_CPU_N];

    vx_cpu_from_regs(sky1, sky7, has, off);          /* Skylake on Vista: OSXSAVE clear */
    check(!has[VX_CPU_AVX] && off[VX_CPU_AVX], L"Skylake on Vista: AVX is the processor's, Windows has it off");
    check(!has[VX_CPU_AVX2] && off[VX_CPU_AVX2], L"Skylake on Vista: AVX2 too");
    check(!has[VX_CPU_AVX512] && !off[VX_CPU_AVX512], L"Skylake: no AVX-512 at all");
    check(has[VX_CPU_SSE42] && !off[VX_CPU_SSE42] && has[VX_CPU_BMI], L"Skylake on Vista: SSE4.2 and BMI run");

    vx_cpu_from_regs(sky1 | 1u << 27, sky7, has, off);   /* Skylake on Windows 7 SP1: OSXSAVE set */
    check(has[VX_CPU_AVX] && has[VX_CPU_AVX2] && !off[VX_CPU_AVX] && !off[VX_CPU_AVX2], L"Skylake on 7 SP1: AVX and AVX2 run");

    vx_cpu_from_regs(c2d1, 0, has, off);
    check(!has[VX_CPU_AVX] && !off[VX_CPU_AVX] && !has[VX_CPU_SSE42] && !off[VX_CPU_SSE42],
          L"Core 2: AVX and SSE4.2 are the processor's lack, not Windows'");
    con_print(g_fail ? L"%d processor check(s) failed\r\n" : L"all processor checks passed\r\n", g_fail);
    return g_fail ? 1 : 0;
}
