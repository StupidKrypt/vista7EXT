/* lzma.h - the beginning of an LZMA stream (NSIS installers are mostly packed with it). */
#ifndef VX_LZMA_H
#define VX_LZMA_H
/* <in>: the settings (1 byte), the dictionary's size (4), the data. Up to <want> bytes into <out>;
 * returns how many there are (fewer: it ended, or is damaged from there on). */
DWORD vx_lzma(const BYTE *in, DWORD n, BYTE *out, DWORD want);
#endif
