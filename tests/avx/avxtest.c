/* src/kernelvx/avxemu.c against a processor that has AVX2, FMA and F16C: every opcode of the three VEX maps with random
 * registers, memory and numbers, done by both.
 *     avxtest [rounds]
 * Then as a program meets it: an "illegal instruction" (AVX-512's UD-like bytes cannot be had where AVX works, so
 * the handler is called by RaiseException's record). */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
BOOL in_sandbox(void) { return FALSE; }
#include "../../src/kernelvx/avxemu.c"

typedef struct { BYTE y[16][32]; ULONGLONG g[16]; DWORD mx, pad; ULONGLONG fl; } state;
static state g_in, g_out, g_emu;
static BYTE g_mem0[512] __attribute__((aligned(64))), g_mem1[512] __attribute__((aligned(64))), g_mem[512] __attribute__((aligned(64)));
void native(state *s, const void *code) __asm__("native");
extern BYTE native_fail[] __asm__("native_fail");
static volatile int g_native, g_fault;

#ifdef _WIN64
enum { REGS = 16 };
#define Y(op, a, b) "  vmovdqu " a ", " b "\n"
#define ALL16(M) M(0) M(1) M(2) M(3) M(4) M(5) M(6) M(7) M(8) M(9) M(10) M(11) M(12) M(13) M(14) M(15)
#define LD(n) "  vmovdqu 32*" #n "(%rbx), %ymm" #n "\n"
#define ST(n) "  vmovdqu %ymm" #n ", 32*" #n "(%rbx)\n"
#define SAVE(n) "  movups %xmm" #n ", 16*(" #n "-6)(%rsp)\n"
#define BACK(n) "  movups 16*(" #n "-6)(%rsp), %xmm" #n "\n"
#define HIGH(M) M(6) M(7) M(8) M(9) M(10) M(11) M(12) M(13) M(14) M(15)
__asm__(".text\nnative:\n  pushq %rbx\n  pushq %rsi\n  pushq %rdi\n  pushq %rbp\n  subq $200, %rsp\n" HIGH(SAVE)
        "  movq %rcx, %rbx\n  movq %rdx, %rbp\n  stmxcsr 644(%rbx)\n  ldmxcsr 640(%rbx)\n" ALL16(LD)
        "  pushq 648(%rbx)\n  popfq\n"
        "  movq 512(%rbx), %rax\n  movq 520(%rbx), %rcx\n  movq 528(%rbx), %rdx\n  movq 560(%rbx), %rsi\n  movq 568(%rbx), %rdi\n"
        "  movq 576(%rbx), %r8\n  movq 584(%rbx), %r9\n  movq 592(%rbx), %r10\n  movq 600(%rbx), %r11\n"
        "  call *%rbp\n"
        "native_fail_ok:\n  pushfq\n  popq 648(%rbx)\n"
        "  movq %rax, 512(%rbx)\n  movq %rcx, 520(%rbx)\n  movq %rdx, 528(%rbx)\n  movq %rsi, 560(%rbx)\n  movq %rdi, 568(%rbx)\n"
        "  movq %r8, 576(%rbx)\n  movq %r9, 584(%rbx)\n  movq %r10, 592(%rbx)\n  movq %r11, 600(%rbx)\n" ALL16(ST)
        "  stmxcsr 640(%rbx)\n  ldmxcsr 644(%rbx)\n  vzeroupper\n" HIGH(BACK)
        "  addq $200, %rsp\n  popq %rbp\n  popq %rdi\n  popq %rsi\n  popq %rbx\n  ret\n"
        "native_fail:\n  addq $8, %rsp\n  jmp native_fail_ok\n");
#else
enum { REGS = 8 };
#define ALL8(M) M(0) M(1) M(2) M(3) M(4) M(5) M(6) M(7)
#define LD(n) "  vmovdqu 32*" #n "(%ebx), %ymm" #n "\n"
#define ST(n) "  vmovdqu %ymm" #n ", 32*" #n "(%ebx)\n"
__asm__(".text\nnative:\n  pushl %ebx\n  pushl %esi\n  pushl %edi\n  pushl %ebp\n  movl 20(%esp), %ebx\n  movl 24(%esp), %ebp\n"
        "  stmxcsr 644(%ebx)\n  ldmxcsr 640(%ebx)\n" ALL8(LD) "  pushl 648(%ebx)\n  popfl\n"
        "  movl 512(%ebx), %eax\n  movl 520(%ebx), %ecx\n  movl 528(%ebx), %edx\n  movl 560(%ebx), %esi\n  movl 568(%ebx), %edi\n"
        "  call *%ebp\n"
        "native_fail_ok:\n  pushfl\n  popl 648(%ebx)\n"
        "  movl %eax, 512(%ebx)\n  movl %ecx, 520(%ebx)\n  movl %edx, 528(%ebx)\n  movl %esi, 560(%ebx)\n  movl %edi, 568(%ebx)\n" ALL8(ST)
        "  stmxcsr 640(%ebx)\n  ldmxcsr 644(%ebx)\n  vzeroupper\n  popl %ebp\n  popl %edi\n  popl %esi\n  popl %ebx\n  ret\n"
        "native_fail:\n  addl $4, %esp\n  jmp native_fail_ok\n");
#endif

static LONG CALLBACK on_fault(EXCEPTION_POINTERS *ep)
{
    if (!g_native) return EXCEPTION_CONTINUE_SEARCH;
    g_fault = ep->ExceptionRecord->ExceptionCode;
    *ip_of(ep->ContextRecord) = (ULONG_PTR)native_fail;
    return EXCEPTION_CONTINUE_EXECUTION;
}

static ULONGLONG g_seed = 88172645463325252ULL;
static DWORD rnd(void) { g_seed ^= g_seed << 13; g_seed ^= g_seed >> 7; g_seed ^= g_seed << 17; return (DWORD)(g_seed >> 16); }

static void fill(BYTE *b, int n)
{
    static const DWORD fs[] = { 0, 0x80000000, 0x3F800000, 0xBF800000, 0x7F800000, 0xFF800000, 0x7FC00000, 0x7FA00001, 1, 0x00800000,
                                0x7F7FFFFF, 0x4F000000, 0xCF000000, 0x3F000000, 0x40490FDB, 0x33800000, 0x477FE000, 0x38800000 };
    int i, kind = rnd() % 7;
    for (i = 0; i + 8 <= n; i += 8) {
        DWORD *d = (DWORD *)(b + i);
        double *g = (double *)(b + i);
        switch (kind) {
        case 0: case 1: d[0] = rnd(); d[1] = rnd(); break;
        case 2: d[0] = fs[rnd() % 18]; d[1] = fs[rnd() % 18]; break;
        case 3: *(float *)&d[0] = (float)((int)(rnd() % 20001) - 10000) / 16; *(float *)&d[1] = (float)(int)rnd() / 65536; break;
        case 4: *g = (double)((int)(rnd() % 200001) - 100000) / 64; break;
        case 5: d[0] = rnd() % 70; d[1] = rnd() % 3 ? 0 : rnd() % 70; break;       /* counts, indexes */
        case 6: d[0] = rnd(); d[1] = (rnd() & 0x800FFFFF) | (1023 - 8 + rnd() % 16) << 20; break;     /* doubles near 1 */
        }
    }
}

static BOOL writes_gpr(int map, int op) { return map == 1 ? op == 0x50 || op == 0xD7 || op == 0xC5 || op == 0x2C || op == 0x2D || op == 0x7E : map == 3 && op >= 0x14 && op <= 0x17; }
/* general registers only: these work without Windows' help; newer sets no program for Windows 10 may take for granted */
static BOOL not_avx(int map, int op, int pp)
{
    if (map == 2) return op >= 0xF0 || (op >= 0x50 && op <= 0x53) /* VNNI */ || op == 0xCF /* GFNI */ || op == 0xB4 || op == 0xB5 || op == 0x72 || op == 0xB0 || op == 0xB1 ||
                         (op >= 0xD2 && op <= 0xDA) || op == 0x49 || op == 0x4B || (op >= 0x5C && op <= 0x5E);
    if (map == 3) return op == 0xF0 || op == 0xCE || op == 0xCF || (op >= 0x30 && op <= 0x33) || (op >= 0x48 && op <= 0x49) || op >= 0xD0 && op != 0xDF || (op >= 0x5C && op <= 0x5F) || (op >= 0x68 && op <= 0x7F);
    return (op >= 0x41 && op <= 0x4B) || (op >= 0x90 && op <= 0x99);        /* AVX-512's masks */
}
static BOOL same(const void *a, const void *b, int n)
{
    int i;
    for (i = 0; i < n; i++) if (((const BYTE *)a)[i] != ((const BYTE *)b)[i]) return FALSE;
    return TRUE;
}

static BYTE *g_code;
static int g_traps, g_passed, g_tried, g_bad, g_done_ops;
static BYTE g_seen[4][256], g_told[4][256];

static void emulate(int *res)
{
    static BYTE cb[sizeof(CONTEXT) + 16], db[sizeof(insn) + 16];
    static uppers u;
    CONTEXT *c = (CONTEXT *)(((ULONG_PTR)cb + 15) & ~(ULONG_PTR)15);
    insn *d = (insn *)(((ULONG_PTR)db + 15) & ~(ULONG_PTR)15);
    int i;
    vx_memset(c, 0, sizeof(*c));
#ifdef _WIN64
    v128 *lo = (v128 *)c->FltSave.XmmRegisters;
    c->MxCsr = g_in.mx;
#else
    BYTE *lo = (BYTE *)(c->ExtendedRegisters + 160);
    *(DWORD *)(c->ExtendedRegisters + 24) = g_in.mx;
#endif
    for (i = 0; i < REGS; i++) {
        vx_memcpy((BYTE *)lo + 16 * i, g_in.y[i], 16);
        vx_memcpy(&u.r[i], g_in.y[i] + 16, 16);
        *gpr(c, i) = (ULONG_PTR)g_in.g[i];
    }
    c->EFlags = (DWORD)g_in.fl;
    *ip_of(c) = (ULONG_PTR)g_code;
    *res = avx_step(d, c, &u);
    g_emu = g_in;
    for (i = 0; i < REGS; i++) {
        vx_memcpy(g_emu.y[i], (BYTE *)lo + 16 * i, 16);
        vx_memcpy(g_emu.y[i] + 16, &u.r[i], 16);
        g_emu.g[i] = *gpr(c, i);
    }
    g_emu.fl = c->EFlags;
#ifdef _WIN64
    g_emu.mx = c->MxCsr;
#else
    g_emu.mx = *(DWORD *)(c->ExtendedRegisters + 24);
#endif
    if (*res > 0 && *ip_of(c) != (ULONG_PTR)g_code + d->len) *res = -9;
}

static void try_one(int map, int op, int pp, int l, int w, int form)
{
    static const BYTE gprs[] = { 0, 1, 2, 6, 7, 8, 9, 10, 11 };
    BYTE *c = g_code;
    int reg = rnd() % REGS, rm = rnd() % REGS, v = form & 1 ? rnd() % REGS : 0, ix = -1, res, i, imm = rnd() & 255, len;
    BOOL mem = form & 2, gather = map == 2 && op >= 0x90 && op <= 0x93, sib = gather || (form & 4), ok;
    const char *what = NULL;
    if (map == 3 && op <= 1 && !w) return;           /* AMD's take it; Intel's manual: invalid. Passed on */
    /* BMI's and the mask registers' write any general register, this test's own too; they are not AVX */
    if ((map == 2 && op >= 0xF0) || (map == 3 && op == 0xF0) || (map == 1 && op >= 0x90 && op <= 0x99)) return;
    if (map == 1 && op == 0x77) { v = 0; mem = FALSE; }
    if (writes_gpr(map, op)) { reg = gprs[rnd() % (REGS == 8 ? 5 : 9)]; if (op == 0x7E || map == 3) { rm = reg; reg = rnd() % REGS; } }
    if ((map == 1 && (op == 0x2A || op == 0x6E || op == 0xC4)) || (map == 3 && (op == 0x20 || op == 0x22))) rm = gprs[rnd() % (REGS == 8 ? 5 : 9)];
    if (map == 1 && op == 0xAE) { reg = 2 + (form & 1); v = 0; mem = TRUE; }
    for (i = 0; i < REGS; i++) fill(g_in.y[i], 32);
    fill(g_mem0, 512);
    for (i = 0; i < 16; i++) g_in.g[i] = (ULONGLONG)rnd() << 32 | rnd();
    if (map == 3 && (op == 0x60 || op == 0x61)) { g_in.g[0] = rnd() % 20; g_in.g[2] = rnd() % 20; }
    g_in.g[7] = (ULONG_PTR)g_mem + 192;
    if (mem || gather) { g_in.g[6] = (ULONG_PTR)g_mem + 128; g_in.g[2] = rnd() % 5; }
#ifndef _WIN64
    for (i = 0; i < 16; i++) g_in.g[i] = (DWORD)g_in.g[i];
#endif
    g_in.mx = 0x1F80 | (rnd() % 4 ? 0 : (rnd() & 3) << 13) | (rnd() % 8 ? 0 : 0x8040);
    if (!(rnd() % 6)) g_in.mx &= ~((rnd() & 63) << 7);
    if (!(rnd() % 6)) g_in.mx |= rnd() & 63;
    if (map == 1 && op == 0xAE) *(DWORD *)(g_mem0 + 128) = 0x1F80 | (rnd() & 0x603F);
    g_in.fl = 0x202 | (rnd() & 0x8D5);
    if (gather) {
        ix = rnd() % REGS;
        if (REGS == 8 ? ix == 4 : ix == 4) ix = 5;
        for (i = 0; i < 8; i++) ((DWORD *)g_in.y[ix])[i] = op & 1 ? (i & 1 ? 0 : rnd() % 16) : (DWORD)((int)(rnd() % 24) - 8);
        mem = TRUE;
    }
    /* VEX, three bytes always but for the plain case */
    if (map == 1 && !w && (rnd() & 1) && (rm < 8 || mem)) { *c++ = 0xC5; *c++ = (BYTE)((reg < 8) << 7 | ((~v & 15) << 3) | l << 2 | pp); }
    else {
        *c++ = 0xC4;
        *c++ = (BYTE)((reg < 8) << 7 | (mem && ix >= 8 ? 0 : 0x40) | (mem || rm < 8 ? 0x20 : 0) | map);
        *c++ = (BYTE)(w << 7 | ((~v & 15) << 3) | l << 2 | pp);
    }
    *c++ = (BYTE)op;
    if (map != 1 || op != 0x77) {
        if (!mem) *c++ = (BYTE)(0xC0 | (reg & 7) << 3 | (rm & 7));
        else if (sib) {
            if (ix < 0) ix = 2;                     /* [rsi + rdx * 4 + 32] */
            *c++ = (BYTE)(0x44 | (reg & 7) << 3);
            *c++ = (BYTE)((gather ? rnd() % 3 : 2) << 6 | (ix & 7) << 3 | 6);
            *c++ = 32;
        } else *c++ = (BYTE)((reg & 7) << 3 | 6);   /* [rsi] */
        if (map == 3 || (map == 1 && ((op >= 0x70 && op <= 0x73) || op == 0xC2 || (op >= 0xC4 && op <= 0xC6)))) *c++ = (BYTE)imm;
    }
    len = (int)(c - g_code);
    *c = 0xC3;
    vx_memcpy(g_mem, g_mem0, 512);
    g_out = g_in;
    g_fault = 0; g_native = 1;
    native(&g_out, g_code);
    g_native = 0;
    vx_memcpy(g_mem1, g_mem, 512);
    vx_memcpy(g_mem, g_mem0, 512);
    if (g_fault >= (int)0xC000008C && g_fault <= (int)0xC0000093 || g_fault == (int)0xC00002B4 || g_fault == (int)0xC00002B5) {
        /* the program wants this exception: ours must pass it on with everything as it was */
        g_traps++;
        emulate(&res);
        if (res || !same(&g_in, &g_emu, sizeof(g_in)) || !same(g_mem, g_mem0, 512)) { g_bad++; if (g_told[0][op]++ < 2) con_print(L"  FAIL  map %d op %02x pp %d: an exception of the program's, not passed on (%x, %d)\r\n", map, op, pp, g_fault, res); }
        return;
    }
    if (g_fault) return;                            /* not an instruction (or its memory must be aligned) */
    g_tried++;
    g_seen[map][op] |= 1;
    emulate(&res);
    if (not_avx(map, op, pp) && !res) return;
    if (!res && !(g_in.mx & 0x800)) { g_passed++; if (same(&g_in, &g_emu, sizeof(g_in)) && same(g_mem, g_mem0, 512)) return; }
    if (res <= 0) what = "not done";
    else {
        for (i = 0; i < REGS && !what; i++) {
            ok = same(g_out.y[i], g_emu.y[i], 32);
            if (!ok) what = "a vector register differs";
        }
        for (i = 0; i < REGS && !what; i++) if (i != 3 && i != 4 && i != 5 && i < 12 && g_out.g[i] != g_emu.g[i]) what = "a general register differs";
        if (!what && !same(g_mem, g_mem1, 512)) what = "memory differs";
        if (!what && ((g_out.fl ^ g_emu.fl) & 0x8D5)) what = "flags differ";
        if (!what && g_out.mx != g_emu.mx) what = "MXCSR differs";
        g_seen[map][op] |= 2;
    }
    if (what) {
        g_bad++;
        if (g_told[map][op]++ < 2) {
            WCHAR hex[64];
            for (i = 0; i < len; i++) { hex[i * 3] = L"0123456789abcdef"[g_code[i] >> 4]; hex[i * 3 + 1] = L"0123456789abcdef"[g_code[i] & 15]; hex[i * 3 + 2] = ' '; }
            hex[i * 3] = 0;
            con_print(L"  FAIL  map %d op %02x pp %d l %d w %d: %S  (%s) mxcsr %x: %x %x\r\n", map, op, pp, l, w, what, hex, g_in.mx, g_out.mx, g_emu.mx);
        }
    }
}

static void ok_(BOOL good, const WCHAR *what, DWORD v)
{
    con_print(L"  %s  %s (0x%08x)\r\n", good ? L"ok  " : L"FAIL", what, v);
    if (!good) g_bad++;
}

/* the handler, as Windows calls it */
static DWORD g_as = 0xC000001D;
static LONG raise(CONTEXT *c, EXCEPTION_RECORD *e)
{
    EXCEPTION_POINTERS ep = { e, c };
    vx_memset(e, 0, sizeof(*e));
    e->ExceptionCode = g_as;
    e->ExceptionAddress = (void *)*ip_of(c);
    return avx_exception(&ep);
}
static void in_a_program(void)
{
    static BYTE cb[sizeof(CONTEXT) + 16];
    CONTEXT *c = (CONTEXT *)(((ULONG_PTR)cb + 15) & ~(ULONG_PTR)15);
    EXCEPTION_RECORD e;
    BYTE *page = VirtualAlloc(NULL, 8192, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    LONG r;
    DWORD old;
    /* vmovdqu ymm0,[esi]; vpaddb ymm0,ymm0,ymm0; vmovdqu [edi],ymm0; vzeroupper; ret */
    static const BYTE four[] = { 0xC5, 0xFE, 0x6F, 0x06, 0xC5, 0xFD, 0xFC, 0xC0, 0xC5, 0xFE, 0x7F, 0x07, 0xC5, 0xF8, 0x77, 0xC3 };
    int i, bad = 0;
    vx_memset(c, 0, sizeof(*c));
    c->ContextFlags = CONTEXT_ALL;
    vx_memcpy(page + 4096 - sizeof(four), four, sizeof(four));
    VirtualProtect(page + 4096, 4096, PAGE_NOACCESS, &old);
    for (i = 0; i < 32; i++) g_mem[i] = (BYTE)(i * 3);
    *gpr(c, 6) = (ULONG_PTR)g_mem; *gpr(c, 7) = (ULONG_PTR)g_mem + 64;
    *ip_of(c) = (ULONG_PTR)page + 4096 - sizeof(four);
    SetLastError(1234);
    r = raise(c, &e);
    for (i = 0; i < 32; i++) bad += g_mem[64 + i] != (BYTE)(i * 6);
    ok_(r == EXCEPTION_CONTINUE_EXECUTION && *ip_of(c) == (ULONG_PTR)page + 4095 && !bad && GetLastError() == 1234,
        L"four in a row at the end of the memory, up to the RET", (DWORD)r);
    *ip_of(c) = (ULONG_PTR)page + 4096 - sizeof(four);
    *gpr(c, 6) = (ULONG_PTR)page + 4096 - 16;       /* 16 of the 32 bytes are there */
    r = raise(c, &e);
    ok_(r == EXCEPTION_CONTINUE_SEARCH && e.ExceptionCode == 0xC0000005 && !e.ExceptionInformation[0] && e.ExceptionInformation[1] == (ULONG_PTR)page + 4096 &&
        *ip_of(c) == (ULONG_PTR)page + 4096 - sizeof(four), L"memory that is not there: an access violation, at its address, for reading", e.ExceptionCode);
    *ip_of(c) = (ULONG_PTR)page + 4096 - sizeof(four) + 8;
    *gpr(c, 7) = (ULONG_PTR)page + 4096 - 16;
    vx_memcpy(page, page + 4096 - 16, 16);
    r = raise(c, &e);
    ok_(r == EXCEPTION_CONTINUE_SEARCH && e.ExceptionCode == 0xC0000005 && e.ExceptionInformation[0] == 1 && same(page, page + 4096 - 16, 16),
        L"... for writing: likewise, and nothing is written", e.ExceptionCode);
    page[0] = 0x0F; page[1] = 0x0B;                 /* UD2 */
    *ip_of(c) = (ULONG_PTR)page;
    r = raise(c, &e);
    ok_(r == EXCEPTION_CONTINUE_SEARCH && e.ExceptionCode == 0xC000001D, L"UD2 stays an illegal instruction", e.ExceptionCode);
}

#define DLLS L"dlls\\"          /* (run.sh starts it in its folder) */
#ifdef _WIN64
#define ARCH L"-x86_64.dll"
#else
#define ARCH L"-i386.dll"
#endif
/* never in a protected process */
static void guards(void)
{
    LONG (WINAPI *notify)(ULONG, void *, void *, void **) = (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification");
    static BYTE cb[sizeof(CONTEXT) + 16];
    CONTEXT *c = (CONTEXT *)(((ULONG_PTR)cb + 15) & ~(ULONG_PTR)15);
    static const BYTE one_[] = { 0xC5, 0xFD, 0xFC, 0xC0, 0xC3 };
    EXCEPTION_RECORD e;
    void *cookie;
    HMODULE enc, plain;
    ULONG_PTR end;
    vx_memset(c, 0, sizeof(*c));
    c->ContextFlags = CONTEXT_ALL;
    vx_memcpy(g_code, one_, sizeof(one_));
    ok_(!notify(0, (void *)on_dll, NULL, &cookie) && !guard_loaded() && !guard_folder(), L"nothing protected here", 0);
    ok_(!file_guarded(GetModuleHandleW(NULL)) && !file_guarded(GetModuleHandleW(L"kernel32.dll")) && !file_guarded(GetModuleHandleW(L"ntdll.dll")), L"ordinary code is not taken for encrypted", 0);
    enc = LoadLibraryW(DLLS L"enc" ARCH);
    ok_(enc && file_guarded(enc) && guarded((ULONG_PTR)enc + 0x1010) && !guarded((ULONG_PTR)g_code), L"encrypted code is seen, other code goes on", GetLastError());
    *ip_of(c) = (ULONG_PTR)g_code;
    ok_(raise(c, &e) == EXCEPTION_CONTINUE_EXECUTION, L"done before", e.ExceptionCode);
    /* XGETBV where Windows has not switched it on: the Epic Games Launcher asks because the processor has AVX2 */
    vx_memcpy(g_code + 64, "\x0F\x01\xD0\xC3", 4);
    *ip_of(c) = (ULONG_PTR)g_code + 64;
    *gpr(c, 0) = *gpr(c, 2) = (ULONG_PTR)-1; *gpr(c, 1) = 0;
    g_as = 0xC0000096;                              /* so says Vista (0F 01 is LGDT's, too) */
    ok_(raise(c, &e) == EXCEPTION_CONTINUE_EXECUTION && *ip_of(c) == (ULONG_PTR)g_code + 67 && *gpr(c, 0) == 3 && !*gpr(c, 2), L"XGETBV says SSE and no AVX", e.ExceptionCode);
    *ip_of(c) = (ULONG_PTR)g_code + 64;
    *gpr(c, 0) = 0; *gpr(c, 1) = 0; g_as = 0xC000001D;
    ok_(raise(c, &e) == EXCEPTION_CONTINUE_EXECUTION && *gpr(c, 0) == 3, L"also as an illegal instruction", e.ExceptionCode);
    *ip_of(c) = (ULONG_PTR)g_code + 64;
    *gpr(c, 1) = 5;
    ok_(raise(c, &e) == EXCEPTION_CONTINUE_SEARCH && *ip_of(c) == (ULONG_PTR)g_code + 64, L"another register of it: passed on", e.ExceptionCode);
    plain = LoadLibraryW(L"cabinet.dll");           /* one that comes and goes: what follows it there is looked at anew */
    end = (ULONG_PTR)plain + 0x1010;
    ok_(plain && !known_fine(end) && !guarded(end) && known_fine(end), L"a module is looked at once", GetLastError());
    ok_(FreeLibrary(plain) && !GetModuleHandleW(L"cabinet.dll") && !known_fine(end), L"and forgotten when it is unloaded", 0);
    plain = LoadLibraryW(DLLS L"BEClient_test" ARCH);
    *ip_of(c) = (ULONG_PTR)g_code;
    ok_(plain && raise(c, &e) == EXCEPTION_CONTINUE_SEARCH && *ip_of(c) == (ULONG_PTR)g_code && e.ExceptionCode == 0xC000001D && (guard_loaded() || guard_folder()) /* sees it among the loaded ones */,
        L"an anti-cheat's DLL is loaded: passed on from then on", GetLastError());
}

#include "plain.h"

int wmain(int argc, WCHAR **argv)
{
    int rounds = argc > 1 ? (int)(argv[1][0] - '0') * 10 : 20, map, op, pp, l, w, k, ops = 0, done = 0;
    DWORD r[4], lo = 0, hi;
    cpuid(1, r);
    if (r[2] & 1 << 27) __asm__ volatile(".byte 0x0F, 0x01, 0xD0" : "=a"(lo), "=d"(hi) : "c"(0));
    if ((lo & 6) != 6 || !(r[2] & 1 << 12) || !(r[2] & 1 << 29)) { con_print(L"  this processor has no AVX2 with FMA and F16C: not compared\r\n"); return 0; }
    g_code = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!avx_init()) { con_print(L"  FAIL  avx_init\r\n"); return 1; }
    g_fls = FlsAlloc(free_uppers);
    AddVectoredExceptionHandler(1, avx_exception);
    AddVectoredExceptionHandler(1, on_fault);
    for (map = 1; map <= 3; map++) for (op = 0; op < 256; op++, vx_memset(g_keys, 0, sizeof(g_keys)) /* random numbers would fill it */) for (pp = 0; pp < 4; pp++) for (l = 0; l < 2; l++) for (w = 0; w < 2; w++)
        for (k = 0; k < 8 * (g_seen[map][op] ? rounds : 2); k++) try_one(map, op, pp, l, w, k & 7);
    for (map = 1; map <= 3; map++) for (op = 0; op < 256; op++) { ops += g_seen[map][op] != 0; done += (g_seen[map][op] & 2) != 0; }
    ok_(g_tried > 100000 && done > 250 && !g_bad, L"the same as the processor; different", g_bad);
    con_print(L"        (%d instructions tried, %d opcodes of this processor's %d; %d exceptions, %d passed on)\r\n", g_tried, done, ops, g_traps, g_passed);
    in_a_program();
    plains();
    guards();
    return g_bad != 0;
}
