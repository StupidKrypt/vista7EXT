/* cabgen.h - the made-up data the compression checks pack: the same bytes for the same
 * kind and size everywhere, so that only the packed form has to be kept. */
#ifndef CABGEN_H
#define CABGEN_H
#define GEN_KINDS 6
static void cab_gen(BYTE *p, ULONG n, int kind)
{
    static const char words[] = "the of and to in is that for it as was with be by on not he his but at are this have from or had an they which one you were all her she there would their we him been has when who will no more if out so said what up its about than into them can only other time new some could these two may first then do any like my now over such our man me even most made after also did many off before must well back through years much where your way down should because long each just state those people too mr how little good world make very year still see work life day here part such";
    ULONG i, r = 12345 + (ULONG)kind * 7919 + n;
#define NEXT (r = r * 1103515245u + 12345u, r >> 16 & 0x7FFF)
    if (kind == 5) {                                    /* text, then noise, then text */
        cab_gen(p, n / 3, 0); cab_gen(p + n / 3, n / 3, 1); cab_gen(p + n / 3 * 2, n - n / 3 * 2, 0);
        return;
    }
    for (i = 0; i < n; ) switch (kind) {
    case 0: {                                           /* words */
        ULONG at = NEXT % (sizeof(words) - 40);
        while (at && words[at - 1] != ' ') at--;
        do p[i++] = (BYTE)words[at]; while (i < n && words[at++] != ' ');
        break; }
    case 1: p[i++] = (BYTE)NEXT; break;                 /* noise */
    case 2: p[i++] = 0; break;
    case 3: {                                           /* like x86 code: calls to a few places */
        ULONG k = NEXT % 12, to, j;
        BYTE b[7];
        if (k < 4) { static const BYTE op[] = { 0xE8, 0xE9, 0xE8, 0xE8 }; to = (NEXT % 9) * 0x1357 - (i + 5); b[0] = op[k]; b[1] = (BYTE)to; b[2] = (BYTE)(to >> 8); b[3] = (BYTE)(to >> 16); b[4] = (BYTE)(to >> 24); k = 5; }
        else if (k < 6) { to = (NEXT % 5) * 0x2468 - (i + 7); b[0] = 0x48; b[1] = 0x8B; b[2] = 0x05; b[3] = (BYTE)to; b[4] = (BYTE)(to >> 8); b[5] = (BYTE)(to >> 16); b[6] = (BYTE)(to >> 24); k = 7; }
        else { for (j = 0; j < 5; j++) b[j] = (BYTE)(NEXT % 7 * 0x1B + 0x50); k = 1 + k % 4; }
        for (j = 0; j < k && i < n; j++) p[i++] = b[j];
        break; }
    case 4: {                                           /* a table of numbers that grow by about the same */
        ULONG v = (i / 8) * 1021 + NEXT % 3, w = (i / 8) * 77, j;
        for (j = 0; j < 4 && i < n; j++) p[i++] = (BYTE)(v >> 8 * j);
        for (j = 0; j < 4 && i < n; j++) p[i++] = (BYTE)(w >> 8 * j);
        break; }
    }
#undef NEXT
}
static ULONG cab_sum(const BYTE *p, ULONG n) { ULONG h = 2166136261u; while (n--) h = (h ^ *p++) * 16777619u; return h; }
/* a file of packed data is a row of these, each followed by its data */
typedef struct { ULONG magic, algo, kind, size, block, packed, sum; } cab_rec;
#define CAB_MAGIC 0x31425843u
#endif
