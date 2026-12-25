/* huffman.h - code lengths for the packers (xpress.c, cabvx) */
#ifndef VX_HUFFMAN_H
#define VX_HUFFMAN_H
/* <len>[i]: how many bits symbol i gets, 0 for one with freq 0, <max> (at most 15) at
 * the most. n <= 1024 symbols, freq < 2^22, <work>: VX_HUFF_WORK(n) numbers.
 * Among equal ones, the lower symbol and the symbol before the subtree get the
 * longer code: LZMS packs and unpacks with codes that both sides make like this. */
#define VX_HUFF_WORK(n) (4 * (n))
void vx_huff_lengths(const ULONG *freq, unsigned n, unsigned max, BYTE *len, ULONG *work);
/* the codes for these lengths, short before long, then by symbol */
void vx_huff_codes(const BYTE *len, unsigned n, USHORT *code);

/* Unpacking: the symbols in order of their codes. FALSE if the lengths are not exactly a full
 * set of codes (whole: every row of bits is a code; otherwise fewer are allowed). */
typedef struct { USHORT count[16]; USHORT *sorted; } vx_huff_dec;
BOOL vx_huff_sort(vx_huff_dec *d, const BYTE *len, unsigned n, BOOL whole);
#endif
