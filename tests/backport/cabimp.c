/* cabimp.c - a program that imports the Compression API by name, for tests/vm/cases/cab.cmd:
 * 77 when it runs on VistaExt's cabvx.dll and its data comes back as it was */
#include <windows.h>
#include <compressapi.h>
void mainCRTStartup(void)
{
    static BYTE in[70000], out[90000], back[70000]; SIZE_T n = 0, m = 0; COMPRESSOR_HANDLE c; DECOMPRESSOR_HANDLE d; UINT i, bad = 0;
    if (!GetModuleHandleW(L"cabvx.dll")) ExitProcess(4);     /* not ours: says nothing */
    for (i = 0; i < sizeof(in); i++) in[i] = (BYTE)(i * i >> 9);
    if (!CreateCompressor(COMPRESS_ALGORITHM_LZMS, NULL, &c) || !Compress(c, in, sizeof(in), out, sizeof(out), &n)) ExitProcess(1);
    if (!CreateDecompressor(COMPRESS_ALGORITHM_LZMS, NULL, &d) || !Decompress(d, out, n, back, sizeof(back), &m) || m != sizeof(in)) ExitProcess(2);
    for (i = 0; i < sizeof(in); i++) bad |= in[i] ^ back[i];
    ExitProcess(bad ? 3 : 77);
}
