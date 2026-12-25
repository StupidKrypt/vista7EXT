/* Huffman codes for the packers: see huffman.h. The usual way: the two lightest of the
 * leaves and subtrees are joined until one tree is left. */
#include "vx.h"
#include "huffman.h"

static void sift(ULONG *a, unsigned i, unsigned n)
{
    ULONG v = a[i];
    unsigned c;
    for (; (c = 2 * i + 1) < n; i = c) {
        if (c + 1 < n && a[c + 1] > a[c]) c++;
        if (a[c] <= v) break;
        a[i] = a[c];
    }
    a[i] = v;
}

void vx_huff_lengths(const ULONG *freq, unsigned n, unsigned max, BYTE *len, ULONG *work)
{
    ULONG *leaf = work, *weight = work + n, *up = work + 2 * n;     /* up: 2 * used entries, leaves first */
    unsigned count[33], i, used = 0, l, t, made, b;
    ULONG room;
    for (i = 0; i < n; i++) { len[i] = 0; if (freq[i]) leaf[used++] = freq[i] << 10 | i; }
    if (!used) return;
    if (used == 1) { len[leaf[0] & 1023] = 1; return; }
    for (i = used / 2; i--; ) sift(leaf, i, used);
    for (i = used; --i; ) { ULONG v = leaf[0]; leaf[0] = leaf[i]; leaf[i] = v; sift(leaf, 0, i); }
    for (l = t = made = 0; made < used - 1; made++) {
        ULONG sum = 0;
        for (i = 0; i < 2; i++) {
            if (l < used && (t == made || leaf[l] >> 10 <= weight[t])) { sum += leaf[l] >> 10; up[l++] = made; }
            else { sum += weight[t]; up[used + t++] = made; }
        }
        weight[made] = sum;
    }
    /* depths, from the root down (weight[] is free now) */
    for (i = 0; i < 33; i++) count[i] = 0;
    weight[used - 2] = 0;
    for (i = used - 2; i--; ) weight[i] = weight[up[used + i]] + 1;
    for (i = 0; i < used; i++) { b = weight[up[i]] + 1; count[b > max ? max : b]++; }
    /* codes that were cut need room: longer ones for some of the others */
    for (room = 0, b = 1; b <= max; b++) room += (ULONG)count[b] << (max - b);
    while (room > 1u << max) {
        for (b = max - 1; !count[b]; b--) ;
        count[b]--; count[b + 1] += 2; count[max]--;
        room--;
    }
    for (i = 0, b = max; b; b--) for (t = count[b]; t; t--) len[leaf[i++] & 1023] = (BYTE)b;
}

void vx_huff_codes(const BYTE *len, unsigned n, USHORT *code)
{
    unsigned count[17], next[17], i;
    for (i = 0; i < 17; i++) count[i] = 0;
    for (i = 0; i < n; i++) count[len[i]]++;
    count[0] = 0;
    for (next[0] = 0, i = 1; i < 17; i++) next[i] = (next[i - 1] + count[i - 1]) << 1;
    for (i = 0; i < n; i++) code[i] = len[i] ? (USHORT)next[len[i]]++ : 0;
}

BOOL vx_huff_sort(vx_huff_dec *d, const BYTE *len, unsigned n, BOOL whole)
{
    USHORT at[17];
    ULONG i, fill = 0;
    for (i = 0; i < 16; i++) d->count[i] = 0;
    for (i = 0; i < n; i++) d->count[len[i]]++;
    d->count[0] = 0;
    for (at[1] = 0, i = 1; i < 16; i++) { fill += (ULONG)d->count[i] << (15 - i); at[i + 1] = at[i] + d->count[i]; }
    if (whole ? fill != 1u << 15 : fill > 1u << 15) return FALSE;
    for (i = 0; i < n; i++) if (len[i]) d->sorted[at[len[i]]++] = (USHORT)i;
    return TRUE;
}
