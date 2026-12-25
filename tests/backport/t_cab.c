/* t_cab.c - the Compression API (cabinet.dll, Windows 8) and Xpress in RtlCompressBuffer.
 * Real data in both directions:
 *   cab-win81.bin   what Windows 8.1 packed (cabdata/, kept with the tests)
 *   cab-vx64.bin, cab-vx32.bin   what VistaExt packed: written by this test when it runs on
 *                   VistaExt's cabvx.dll, unpacked by it everywhere, Windows 8.1 included
 * They lie one folder above the program. */
#include "bp.h"
#include "cabgen.h"
typedef struct { PVOID (__cdecl *a)(PVOID, SIZE_T); void (__cdecl *f)(PVOID, PVOID); PVOID u; } routines;
typedef BOOL (WINAPI *create_t)(DWORD, routines *, HANDLE *);
typedef BOOL (WINAPI *handle_t)(HANDLE);
typedef BOOL (WINAPI *code_t)(HANDLE, const void *, SIZE_T, void *, SIZE_T, SIZE_T *);
typedef BOOL (WINAPI *set_t)(HANDLE, DWORD, const void *, SIZE_T);
typedef BOOL (WINAPI *query_t)(HANDLE, DWORD, void *, SIZE_T);
static create_t CC, CD; static handle_t XC, XD, RC, RD; static code_t C, D; static set_t SC, SD; static query_t QC, QD;
#define RAW 0x20000000u
#define ROOM (5u << 20)
static BYTE *g_in, *g_out, *g_back;             /* ROOM bytes each, then a page that nobody may touch */
static BOOL g_ours, g_no_xpress;                 /* the second: Windows' own cabinet.dll under Wine, whose ntdll has no Xpress */
#define LEFT_OUT(a) (g_no_xpress && (((a) & 15) == 3 || ((a) & 15) == 4))

static BYTE *guarded(void)
{
    BYTE *p = VirtualAlloc(NULL, ROOM + 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    DWORD old;
    if (p) VirtualProtect(p + ROOM, 4096, PAGE_NOACCESS, &old);
    return p;
}

static HANDLE beside(const WCHAR *name, BOOL write)
{
    WCHAR p[MAX_PATH + 40];
    DWORD n = GetModuleFileNameW(NULL, p, MAX_PATH), up = 2;
    while (n && up) if (p[--n] == '\\') up--;
    p[n + 1] = 0;
    vx_wcscatn(p, name, MAX_PATH + 40);
    return CreateFileW(p, write ? GENERIC_WRITE : GENERIC_READ, write ? 0 : FILE_SHARE_READ, NULL, write ? CREATE_ALWAYS : OPEN_EXISTING, 0, NULL);
}

/* a file of packed data: everything comes out right, nothing reaches past the ends */
static void unpack_file(const WCHAR *name)
{
    HANDLE f = beside(name, FALSE), d;
    cab_rec rec;
    DWORD w, right = 0, wrong = 0;
    SIZE_T got;
    if (f == INVALID_HANDLE_VALUE) { INFO(L"  absent  %s\r\n", name); bp_absent++; return; }
    while (ReadFile(f, &rec, sizeof(rec), &w, NULL) && w == sizeof(rec)) {
        if (rec.magic != CAB_MAGIC || rec.packed > ROOM || rec.size > ROOM) { OK(!"a file of packed data"); break; }
        ReadFile(f, g_out + ROOM - rec.packed, rec.packed, &w, NULL);
        if (LEFT_OUT(rec.algo)) continue;
        got = 0;
        CD(rec.algo, NULL, &d);
        if (D(d, g_out + ROOM - rec.packed, rec.packed, g_back + ROOM - rec.size, rec.size, &got) && got == rec.size &&
            cab_sum(g_back + ROOM - rec.size, rec.size) == rec.sum) right++;
        else { wrong++; INFO(L"  not right: algorithm %x, kind %u, %u bytes (error %u)\r\n", rec.algo, rec.kind, rec.size, GetLastError()); }
        XD(d);
    }
    CloseHandle(f);
    INFO(L"  %s: %u unpacked, %u not\r\n", name, right, wrong);
    EQ(wrong, 0); OK(right > 20);
}

static ULONG get32(const BYTE *p) { return p[0] | p[1] << 8 | p[2] << 16 | (ULONG)p[3] << 24; }

/* The container, field by field. TRUE: it is as Windows makes it */
static BOOL container(const BYTE *p, SIZE_T n, DWORD algo, ULONG size, ULONG block)
{
    ULONG at = 24, left = size, crc = 0, i, k;
    if (n < 28 || get32(p) != 0xC0E5510A || p[4] != 24 || p[5] || p[7] != algo || get32(p + 8) != size || get32(p + 12) ||
        get32(p + 16) != (size < block ? size : block) || get32(p + 20)) return FALSE;
    for (i = 0; i < 24; i++) for (crc ^= i == 6 ? 0 : p[i], k = 0; k < 8; k++) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
    if (p[6] != (BYTE)crc) return FALSE;
    for (; left; left -= left < block ? left : block) {
        if (at + 4 > n) return FALSE;
        at += 4 + get32(p + at);
    }
    return at == n;
}

static const ULONG sizes[] = { 1, 2, 3, 7, 40, 100, 1000, 32767, 32768, 32769, 65535, 65536, 65537, 100000, 1048577, 3500000 };
static void round_trips(void)
{
    HANDLE f = INVALID_HANDLE_VALUE, h, d;
    ULONG algo, s, k, level;
    DWORD w;
    if (g_ours) f = beside(sizeof(void *) == 8 ? L"cab-vx64.bin" : L"cab-vx32.bin", TRUE);
    for (algo = 2; algo < 12; algo++) {
        DWORD a = algo < 6 ? algo : (algo - 4) | RAW;
        ULONG block = (a & 15) == 2 ? 32768 : (a & 15) == 5 ? 65536 : 1u << 30;
        if (algo >= 10) break;
        if (LEFT_OUT(a)) continue;
        OK(CC(a, NULL, &h)); OK(CD(a, NULL, &d));
        for (level = 0; level < ((a & 15) == 3 || (a & 15) == 4 ? 2u : 1u); level++) for (k = 0; k < GEN_KINDS; k++) for (s = 0; s < sizeof(sizes) / sizeof(*sizes); s++) {
            ULONG n = sizes[s];
            SIZE_T got = 0, need = 0, back = 0;
            BYTE *in = g_in + ROOM - n, *out;
            cab_rec rec = { CAB_MAGIC, a, k, n };
            if (level && (n > 100000 || !SC(h, 2, &level, 4))) continue;
            if (n > 1000000 && k != 0 && k != 3 && k != 2) continue;
            if (a & RAW && n > block) { if (!k) { FAILS(C(h, in, n, g_out, ROOM, &got), ERROR_BUFFER_OVERFLOW); EQ(got, block); } continue; }
            cab_gen(in, n, (int)k);
            rec.sum = cab_sum(in, n);
            FAILS(C(h, in, n, NULL, 0, &need), ERROR_INSUFFICIENT_BUFFER);
            EQ(need, n + (a & RAW ? ((a & 15) == 2 ? 12 : 0) : 32 + ((n - 1) / block + 1) * ((a & 15) == 2 ? 20 : 8)));
            out = g_out + ROOM - need;                      /* so much is enough, and nothing goes past it */
            if (!C(h, in, n, out, need, &got)) { OK(!"packs into the size it asked for"); continue; }
            OK(got <= need);
            if (k == 0 && n >= 1000) OK(got < n * 3 / 4);
            if (k == 2 && n >= 1000) OK(got < n / 3);
            if (!(a & RAW)) OK(container(out, got, a, n, block));
            if (!D(d, out, got, g_back + ROOM - n, n, &back) || back != n || cab_sum(g_back + ROOM - n, n) != rec.sum) {
                INFO(L"  algorithm %x, kind %u, %u bytes\r\n", a, k, n); OK(!"comes back as it was");
            } else bp_oks++;
            rec.packed = (ULONG)got;
            if (f != INVALID_HANDLE_VALUE) { WriteFile(f, &rec, sizeof(rec), &w, NULL); WriteFile(f, out, rec.packed, &w, NULL); }
        }
        OK(XC(h)); OK(XD(d));
    }
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
}

static void answers(void)
{
    static const DWORD no[] = { 0, 6, 7, 0x100, 0x102, 0x40000002, 0x80000002, RAW };
    HANDLE h = (HANDLE)0x55, d, h2;
    DWORD v[2], i, a;
    SIZE_T got, full;
    routines half = { 0 };
    for (i = 0; i < sizeof(no) / sizeof(*no); i++) { FAILS(CC(no[i], NULL, &h), ERROR_INVALID_PARAMETER); FAILS(CD(no[i], NULL, &h), ERROR_INVALID_PARAMETER); }
    EQ(h, 0x55);
    FAILS(CC(3, NULL, NULL), ERROR_INVALID_PARAMETER); FAILS(CD(3, NULL, NULL), ERROR_INVALID_PARAMETER);
    FAILS(CC(3, &half, &h), ERROR_INVALID_PARAMETER);
    FAILS(XC(NULL), ERROR_INVALID_HANDLE); FAILS(XD(NULL), ERROR_INVALID_HANDLE); FAILS(RC(NULL), ERROR_INVALID_HANDLE); FAILS(RD(NULL), ERROR_INVALID_HANDLE);
    FAILS(QC(NULL, 1, v, 4), ERROR_INVALID_HANDLE); FAILS(SC(NULL, 1, v, 4), ERROR_INVALID_HANDLE);
    FAILS(QD(NULL, 1, v, 4), ERROR_INVALID_HANDLE); FAILS(SD(NULL, 1, v, 4), ERROR_INVALID_HANDLE);
    /* the block size: only LZMS has one to set */
    CC(5, NULL, &h); CD(5, NULL, &d);
    v[0] = v[1] = 0xCCCCCCCC; OK(QC(h, 1, v, 4)); EQ(v[0], 65536); EQ(v[1], 0xCCCCCCCC);
    FAILS(QC(h, 1, v, 2), ERROR_BAD_LENGTH); FAILS(QC(h, 1, v, 8), ERROR_BAD_LENGTH); FAILS(QC(h, 1, v, 0), ERROR_INVALID_PARAMETER); FAILS(QC(h, 1, NULL, 4), ERROR_INVALID_PARAMETER);
    FAILS(QC(h, 0, v, 4), ERROR_UNSUPPORTED_TYPE); FAILS(QC(h, 2, v, 4), ERROR_UNSUPPORTED_TYPE); FAILS(QC(h, 3, v, 4), ERROR_UNSUPPORTED_TYPE);
    FAILS(QD(d, 1, v, 4), ERROR_UNSUPPORTED_TYPE); FAILS(SD(d, 1, v, 4), ERROR_UNSUPPORTED_TYPE);
    v[0] = 65535; FAILS(SC(h, 1, v, 4), ERROR_INVALID_DATA); v[0] = 0x4000001; FAILS(SC(h, 1, v, 4), ERROR_INVALID_DATA); v[0] = 0; FAILS(SC(h, 1, v, 4), ERROR_INVALID_DATA);
    v[0] = 1048576; OK(SC(h, 1, v, 4)); v[0] = 0; OK(QC(h, 1, v, 4)); EQ(v[0], 1048576);
    cab_gen(g_in, 3500000, 0);
    OK(C(h, g_in, 3500000, g_out, ROOM, &full)); OK(container(g_out, full, 5, 3500000, 1048576));
    OK(D(d, g_out, full, g_back, 3500000, &got)); EQ(cab_sum(g_back, 3500000), cab_sum(g_in, 3500000));
    XC(h); XD(d);
    for (a = 2; a < 5; a++) { if (LEFT_OUT(a)) continue; CC(a, NULL, &h); v[0] = 65536; FAILS(SC(h, 1, v, 4), ERROR_UNSUPPORTED_TYPE); FAILS(QC(h, 1, v, 4), ERROR_UNSUPPORTED_TYPE); XC(h); }

    /* the level, 0 or 1: only the two Xpress compressors have one; 1 packs harder */
    cab_gen(g_in, 300000, 0);
    for (a = 2; a < 10; a++) {
        DWORD algo = a < 6 ? a : (a - 4) | RAW;
        if (LEFT_OUT(algo)) continue;
        CC(algo, NULL, &h); CD(algo, NULL, &d);
        v[0] = v[1] = 0xCCCCCCCC;
        FAILS(QD(d, 2, v, 4), ERROR_UNSUPPORTED_TYPE); FAILS(SD(d, 2, v, 4), ERROR_UNSUPPORTED_TYPE);
        FAILS(QC(h, 2, v, 0), ERROR_INVALID_PARAMETER);
        if ((algo & 15) != 3 && (algo & 15) != 4) { FAILS(QC(h, 2, v, 4), ERROR_UNSUPPORTED_TYPE); v[0] = 1; FAILS(SC(h, 2, v, 4), ERROR_UNSUPPORTED_TYPE); FAILS(SC(h, 2, v, 2), ERROR_UNSUPPORTED_TYPE); }
        else {
            SIZE_T quick = 0, best = 0;
            OK(QC(h, 2, v, 4)); EQ(v[0], 0); EQ(v[1], 0xCCCCCCCC);
            FAILS(QC(h, 2, v, 2), ERROR_BAD_LENGTH); FAILS(QC(h, 2, v, 8), ERROR_BAD_LENGTH); FAILS(SC(h, 2, v, 8), ERROR_BAD_LENGTH);
            OK(C(h, g_in, 300000, g_out, ROOM, &quick));
            v[0] = 1; OK(SC(h, 2, v, 4)); v[0] = 2; FAILS(SC(h, 2, v, 4), ERROR_INVALID_DATA); OK(QC(h, 2, v, 4)); EQ(v[0], 1);
            OK(C(h, g_in, 300000, g_out, ROOM, &best)); OK(best < quick);
            vx_memset(g_back, 0, 300000); OK(D(d, g_out, best, g_back, 300000, &got)); EQ(cab_sum(g_back, 300000), cab_sum(g_in, 300000));
            v[0] = 0; OK(SC(h, 2, v, 4)); OK(C(h, g_in, 300000, g_out, ROOM, &best)); EQ(best, quick);
        }
        XC(h); XD(d);
    }

    cab_gen(g_in, 5000, 0);
    for (a = 2; a < 6; a++) {
        if (LEFT_OUT(a)) continue;
        CC(a, NULL, &h); CD(a, NULL, &d);
        got = 77; FAILS(C(h, g_in, 0, g_out, ROOM, &got), ERROR_INVALID_PARAMETER); EQ(got, 77);
        got = 77; FAILS(C(NULL, g_in, 5000, g_out, ROOM, &got), ERROR_INVALID_HANDLE); EQ(got, 77);
        FAILS(C(d, g_in, 5000, g_out, ROOM, &got), ERROR_INVALID_HANDLE); FAILS(D(h, g_in, 5000, g_out, ROOM, &got), ERROR_INVALID_HANDLE);
        FAILS(XC(d), ERROR_INVALID_HANDLE); FAILS(XD(h), ERROR_INVALID_HANDLE); FAILS(RC(d), ERROR_INVALID_HANDLE); FAILS(RD(h), ERROR_INVALID_HANDLE);
        OK(C(h, g_in, 5000, g_out, ROOM, &full)); OK(RC(h)); OK(RD(d)); OK(C(h, g_in, 5000, g_out, ROOM, NULL));
        got = 0; FAILS(C(h, g_in, 5000, g_out, 10, &got), ERROR_INSUFFICIENT_BUFFER); OK(got >= 5000);
        got = 0; FAILS(C(h, g_in, 5000, g_out, full - 1, &got), ERROR_INSUFFICIENT_BUFFER); OK(got >= 5000);
        OK(C(h, g_in, 5000, g_out, ROOM, &full));
        got = 0; OK(D(d, g_out, full, g_back, ROOM, &got)); EQ(got, 5000);
        got = 0; OK(D(d, g_out, full + 7, g_back, 5000, &got)); EQ(got, 5000); OK(D(d, g_out, full, g_back, 5000, NULL));
        got = 0; FAILS(D(d, g_out, full, g_back, 4999, &got), ERROR_INSUFFICIENT_BUFFER); EQ(got, 5000);
        got = 0; FAILS(D(d, g_out, full, NULL, 0, &got), ERROR_INSUFFICIENT_BUFFER); EQ(got, 5000);
        got = 0; FAILS(D(d, g_out, 0, g_back, 1000, &got), ERROR_INSUFFICIENT_BUFFER); EQ(got, 65543 + 1000 * (a == 2 ? 21 : 9));
        for (i = 1; i < full; i += i < 40 ? 1 : 97) FAILS(D(d, g_out, i, g_back, 5000, &got), ERROR_BAD_COMPRESSION_BUFFER);
        for (i = 0; i < 24; i++) { g_out[i] ^= 1; FAILS(D(d, g_out, full, g_back, 5000, &got), ERROR_BAD_COMPRESSION_BUFFER); g_out[i] ^= 1; }
        CD(a == 5 ? 2 : 5, NULL, &h2); FAILS(D(h2, g_out, full, g_back, 5000, &got), ERROR_BAD_COMPRESSION_BUFFER); XD(h2);        /* another algorithm's */
        OK(D(d, g_out, full, g_back, 5000, &got)); EQ(cab_sum(g_back, 5000), cab_sum(g_in, 5000));
        XC(h); XD(d);
        CC(a | RAW, NULL, &h); CD(a | RAW, NULL, &d);
        got = 77; FAILS(D(d, g_out, 100, g_back, 0, &got), ERROR_INVALID_PARAMETER); EQ(got, 77);
        if (a > 2) { got = 0; FAILS(D(d, g_out, 0, g_back, 1000, &got), ERROR_INSUFFICIENT_BUFFER); EQ(got, 1000); }
        else { FAILS(D(d, g_out, 100, g_back, 32769, &got), ERROR_BUFFER_OVERFLOW); EQ(got, 32768); }
        XC(h); XD(d);
    }
}

/* the program's own memory */
static int g_given, g_freed, g_refuse;
static PVOID __cdecl give(PVOID u, SIZE_T n) { if (u != &g_given || (g_refuse && g_given + 1 >= g_refuse)) return NULL; g_given++; return HeapAlloc(GetProcessHeap(), 0, n); }
static void __cdecl take(PVOID u, PVOID p) { if (u == &g_given && p) { g_freed++; HeapFree(GetProcessHeap(), 0, p); } }
static void memory(void)
{
    routines rt = { give, take, &g_given };
    HANDLE h, d;
    SIZE_T n, got;
    DWORD a;
    cab_gen(g_in, 200000, 3);
    for (a = 2; a < 6; a++) {
        if (LEFT_OUT(a)) continue;
        g_given = g_freed = g_refuse = 0;
        OK(CC(a, &rt, &h)); OK(CD(a, &rt, &d));
        OK(C(h, g_in, 200000, g_out, ROOM, &n)); OK(D(d, g_out, n, g_back, 200000, &got));
        OK(XC(h)); OK(XD(d));
        OK(g_given >= 2); EQ(g_given, g_freed);
        g_given = g_freed = 0; g_refuse = 1; FAILS(CC(a, &rt, &h), ERROR_NOT_ENOUGH_MEMORY); FAILS(CD(a, &rt, &d), ERROR_NOT_ENOUGH_MEMORY); EQ(g_freed, 0);
        g_refuse = 2; FAILS(CC(a, &rt, &h), ERROR_NOT_ENOUGH_MEMORY); EQ(g_given, g_freed);
    }
}

/* MSZIP, block mode: a full block goes on in the next one, a shorter one ends that */
static void in_turn(void)
{
    static const ULONG n[] = { 32768, 32768, 5000, 5000 };
    HANDLE h, d;
    SIZE_T len[4], got;
    ULONG i;
    CC(2 | RAW, NULL, &h); CD(2 | RAW, NULL, &d);
    cab_gen(g_in, 32768, 0);
    for (i = 0; i < 4; i++) OK(C(h, g_in, n[i], g_out + i * 40000, 40000, &len[i]));
    for (i = 0; i < 4; i++) { vx_memset(g_back, 0, 32768); OK(D(d, g_out + i * 40000, len[i], g_back, n[i], &got)); EQ(got, n[i]); EQ(cab_sum(g_back, n[i]), cab_sum(g_in, n[i])); }
    XC(h); XD(d);
}

static void damaged(void)
{
    HANDLE h, d;
    SIZE_T full, got;
    ULONG a, i, k, x = 4711, refused, n = 40000;
    cab_gen(g_in, n, 5);
    for (a = 2; a < 10; a++) {
        DWORD algo = a < 6 ? a : (a - 4) | RAW;
        ULONG size = algo == (2 | RAW) ? 32768 : n;
        BYTE *p, *q = g_back + ROOM - size;
        if (LEFT_OUT(algo)) continue;
        CC(algo, NULL, &h); CD(algo, NULL, &d);
        OK(C(h, g_in, size, g_out, ROOM / 2, &full));
        for (i = refused = 0; i < 600; i++) {
            SIZE_T len = i % 3 ? full : full - (x >> 7) % (full / 2);
            p = g_out + ROOM - len;                         /* what ends at a forbidden page */
            vx_memcpy(p, g_out, len);
            for (k = 0; k < 1 + i % 5; k++) { x = x * 1103515245u + 12345; p[(algo & RAW ? 0 : 24) + (x >> 8) % (len - 24)] ^= (BYTE)(x >> 3) | 1; }
            got = 0;
            if (!D(d, p, len, q, size, &got)) refused++;
            else OK(got == size);
            RD(d);
        }
        INFO(L"  algorithm %x: %u of 600 damaged ones refused\r\n", algo, refused);
        OK(refused > (g_ours ? 200u : 100u));      /* (Windows takes more damaged MSZIP than VistaExt does) */
        OK(D(d, g_out, full, q, size, &got)); EQ(cab_sum(q, size), cab_sum(g_in, size));
        XC(h); XD(d);
    }
}

static void by_ntdll(void)
{
    const WCHAR *nt = g_no_xpress ? L"ntdll81.dll" : L"ntdll.dll";      /* (Windows 8.1's under Wine, beside the program) */
    ULONG a = 0, b = 0, f, k, s, n, got;
    BYTE *work = VirtualAlloc(NULL, 4u << 20, MEM_COMMIT, PAGE_READWRITE);
    FN(nt, RtlGetCompressionWorkSpaceSize, ULONG, (USHORT, ULONG *, ULONG *));
    FN(nt, RtlCompressBuffer, ULONG, (USHORT, BYTE *, ULONG, BYTE *, ULONG, ULONG, ULONG *, PVOID));
    FN(nt, RtlDecompressBuffer, ULONG, (USHORT, BYTE *, ULONG, BYTE *, ULONG, ULONG *));
    FN(nt, RtlDecompressBufferEx, ULONG, (USHORT, BYTE *, ULONG, BYTE *, ULONG, ULONG *, PVOID));
    if (!pRtlGetCompressionWorkSpaceSize || !pRtlCompressBuffer || !pRtlDecompressBuffer || !pRtlDecompressBufferEx) return;
    EQ(pRtlGetCompressionWorkSpaceSize(2, &a, &b), 0); OK(a > 0); EQ(b, 4096);
    EQ(pRtlGetCompressionWorkSpaceSize(0, &a, &b), 0xC000000D); EQ(pRtlGetCompressionWorkSpaceSize(1, &a, &b), 0xC000000D);
    EQ(pRtlGetCompressionWorkSpaceSize(5, &a, &b), 0xC000025F); EQ(pRtlGetCompressionWorkSpaceSize(0x203, &a, &b), 0xC00000BB); EQ(pRtlGetCompressionWorkSpaceSize(0x304, &a, &b), 0xC00000BB);
    EQ(pRtlCompressBuffer(5, g_in, 100, g_out, 1000, 4096, &got, work), 0xC000025F); EQ(pRtlCompressBuffer(0x203, g_in, 100, g_out, 1000, 4096, &got, work), 0xC00000BB);
    for (f = 2; f < 5; f++) for (k = 0; k < 2; k++) {
        USHORT form = (USHORT)(f | k << 8);
        EQ(pRtlGetCompressionWorkSpaceSize(form, &a, &b), 0);
        OK(a < 4u << 20);
        for (s = 0; s < 40; s++) {
            static const ULONG sz[] = { 100, 5000, 65536, 65537, 200000 };
            ULONG room, back = 0;
            n = sz[s % 5]; if (s / 5 >= GEN_KINDS) break;
            cab_gen(g_in, n, (int)(s / 5));
            room = n + n / 8 + 600;
            got = 0; { LONG st = pRtlCompressBuffer(form, g_in, n, g_out + ROOM - room, room, 4096, &got, work + (4u << 20) - ((a + 7) & ~7u)); OK(st == 0 || st == 0x117); }        /* STATUS_BUFFER_ALL_ZEROS */
            vx_memcpy(g_out, g_out + ROOM - room, got);
            vx_memcpy(g_out + ROOM - got, g_out, got);
            if (f == 4) EQ(pRtlDecompressBuffer((USHORT)f, g_back, n, g_out + ROOM - got, got, &back), 0xC00000E8);
            else { EQ(pRtlDecompressBuffer((USHORT)f, g_back + ROOM - n, n, g_out + ROOM - got, got, &back), 0); EQ(back, n); EQ(cab_sum(g_back + ROOM - n, n), cab_sum(g_in, n)); }
            vx_memset(g_back + ROOM - n, 0, n);
            back = 0; EQ(pRtlDecompressBufferEx((USHORT)f, g_back + ROOM - n, n, g_out + ROOM - got, got, &back, work), 0); EQ(back, n); EQ(cab_sum(g_back + ROOM - n, n), cab_sum(g_in, n));
            if (f > 2) { EQ(pRtlCompressBuffer(form, g_in, n, g_out + ROOM - got + 1, got - 1, 4096, &back, work), 0xC0000023); EQ(pRtlCompressBuffer(form, g_in, n, g_out, 0, 4096, &back, work), 0xC0000023); }
        }
    }
    {   /* ends in three equal bytes: the last code is also the end mark's */
        static const BYTE tail[] = "abcdefghijkabcdefghijkxyxyxyzzzz";
        for (n = 5; n < 32; n++) for (k = 0; k < 40; k++) {
            ULONG back = 0, len = 300 + k;
            cab_gen(g_in, len, 0); vx_memcpy(g_in + len, tail, n); vx_memset(g_in + len + n, 'q', 4);
            EQ(pRtlCompressBuffer(4, g_in, len + n + 4, g_out, 5000, 4096, &got, work), 0);
            EQ(pRtlDecompressBufferEx(4, g_back, len + n + 4, g_out, got, &back, work), 0); EQ(back, len + n + 4);
        }
        cab_gen(g_in, 2000, 0);
        for (n = 1; n < 1900; n++) {
            ULONG back = 0;
            BYTE was[4];
            vx_memcpy(was, g_in + n, 4); vx_memset(g_in + n, g_in[n - 1], 3);
            pRtlCompressBuffer(4, g_in, n + 3, g_out, 5000, 4096, &got, work);
            pRtlDecompressBufferEx(4, g_back, n + 3, g_out, got, &back, work);
            if (back != n + 3) { EQ(back, n + 3); break; }
            vx_memcpy(g_in + n, was, 4);
        }
    }
    VirtualFree(work, 0, MEM_RELEASE);
}

/* a program that looks the functions up, by name or by number (VistaExt's GetProcAddress) */
static void looked_up(HMODULE ours)
{
    HMODULE k = bp_load(L"kernelvx.dll"), w = LoadLibraryW(L"cabinet.dll");
    FARPROC (WINAPI *gpa)(HMODULE, LPCSTR) = k ? (void *)GetProcAddress(k, "GetProcAddress") : NULL;
    OK(gpa != NULL);
    if (!gpa) return;
    EQ(gpa(w, "SetCompressorInformation"), GetProcAddress(ours, "SetCompressorInformation"));
    EQ(gpa(w, "ResetDecompressor"), GetProcAddress(ours, "ResetDecompressor"));
    EQ(gpa(w, (LPCSTR)30), GetProcAddress(ours, "CreateCompressor")); EQ(gpa(w, (LPCSTR)43), GetProcAddress(ours, "Decompress")); EQ(gpa(w, (LPCSTR)45), GetProcAddress(ours, "CloseDecompressor"));
    EQ(gpa(w, "FDICreate"), GetProcAddress(w, "FDICreate")); EQ(gpa(w, (LPCSTR)20), GetProcAddress(w, (LPCSTR)20));
}

void t_cab(void)
{
    HMODULE m = NULL;
    if (bp_vx && (m = bp_load(L"cabvx.dll"))) g_ours = TRUE;
    else if (bp_wine && GetEnvironmentVariableW(L"BP_CAB_REAL", NULL, 0)) g_no_xpress = TRUE;
    else if (bp_wine) { INFO(L"  (Wine's own is a stub: left out)\r\n"); return; }
    if (!m) { m = LoadLibraryW(L"cabinet.dll"); if (bp_vx) INFO(L"  Windows' own: VistaExt adds nothing here\r\n"); }
#define G(v, name) if (!(v = (void *)GetProcAddress(m, name))) { INFO(L"  absent  the Compression API\r\n"); bp_absent++; return; }
    G(CC, "CreateCompressor") G(CD, "CreateDecompressor") G(XC, "CloseCompressor") G(XD, "CloseDecompressor") G(RC, "ResetCompressor") G(RD, "ResetDecompressor")
    G(C, "Compress") G(D, "Decompress") G(SC, "SetCompressorInformation") G(SD, "SetDecompressorInformation") G(QC, "QueryCompressorInformation") G(QD, "QueryDecompressorInformation")
    g_in = guarded(); g_out = guarded(); g_back = guarded();
    if (!g_in || !g_out || !g_back) { OK(!"memory"); return; }
    answers();
    memory();
    in_turn();
    round_trips();
    unpack_file(L"cab-win81.bin"); unpack_file(L"cab-vx64.bin"); unpack_file(L"cab-vx32.bin");
    damaged();
    if (!g_no_xpress || LoadLibraryExW(L"ntdll81.dll", NULL, DONT_RESOLVE_DLL_REFERENCES)) by_ntdll();
    if (g_ours) looked_up(m);
}
