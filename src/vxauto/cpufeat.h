/* Which instructions programs can use here, from the processor's CPUID
 * answers (leaf 1 ECX, leaf 7 EBX): has[] - the processor has it and Windows
 * lets programs use it; off[] - the processor has it, but Windows has not
 * turned it on. That is AVX and what builds on it on Windows Vista and 7
 * before SP1, which save no AVX state (OSXSAVE clear): a program that uses
 * them all the same stops with an illegal instruction, on a processor that
 * has them. (tests/cpufeat) */
#ifndef VX_CPUFEAT_H
#define VX_CPUFEAT_H

enum { VX_CPU_SSE3, VX_CPU_SSSE3, VX_CPU_SSE41, VX_CPU_SSE42, VX_CPU_POPCNT, VX_CPU_AES, VX_CPU_AVX, VX_CPU_AVX2, VX_CPU_BMI,
       VX_CPU_AVX512, VX_CPU_MOVBE, VX_CPU_RDRAND, VX_CPU_SHA, VX_CPU_N };

static void vx_cpu_from_regs(DWORD ecx1, DWORD ebx7, BOOL *has, BOOL *off)
{
    BOOL os_avx = (ecx1 >> 27) & 1, avx = (ecx1 >> 28) & 1, avx2 = avx && (ebx7 >> 5) & 1, avx512 = avx && (ebx7 >> 16) & 1;
    int i;
    for (i = 0; i < VX_CPU_N; i++) off[i] = FALSE;
    has[VX_CPU_SSE3] = ecx1 & 1;
    has[VX_CPU_SSSE3] = (ecx1 >> 9) & 1;
    has[VX_CPU_SSE41] = (ecx1 >> 19) & 1;
    has[VX_CPU_SSE42] = (ecx1 >> 20) & 1;
    has[VX_CPU_MOVBE] = (ecx1 >> 22) & 1;
    has[VX_CPU_POPCNT] = (ecx1 >> 23) & 1;
    has[VX_CPU_AES] = (ecx1 >> 25) & 1;
    has[VX_CPU_RDRAND] = (ecx1 >> 30) & 1;
    has[VX_CPU_BMI] = (ebx7 >> 3) & 1;
    has[VX_CPU_SHA] = (ebx7 >> 29) & 1;
    has[VX_CPU_AVX] = avx && os_avx;
    has[VX_CPU_AVX2] = avx2 && os_avx;
    has[VX_CPU_AVX512] = avx512 && os_avx;
    off[VX_CPU_AVX] = avx && !os_avx;
    off[VX_CPU_AVX2] = avx2 && !os_avx;
    off[VX_CPU_AVX512] = avx512 && !os_avx;
}

#endif
