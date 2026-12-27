/* zip.c against a zip made by python (run.sh: every kind of block, long and short repeats), and how long it takes:
 *     unpack <file>      prints name, size and CRC-32 of each entry; a last line with the time */
#include "../../src/msifix/msix.h"
#include "../../src/common/console.h"
static DWORD g_crc, g_table[256];
static BOOL sum(void *ctx, const BYTE *d, DWORD n) { (void)ctx; while (n--) g_crc = g_table[(BYTE)(g_crc ^ *d++)] ^ g_crc >> 8; return TRUE; }
static BOOL none(void *ctx, const BYTE *d, DWORD n) { (void)ctx; (void)d; (void)n; return TRUE; }
int wmain(int argc, WCHAR **argv)
{
    static zip z;
    LARGE_INTEGER size;
    DWORD i, k, t;
    HANDLE f = argc > 1 ? CreateFileW(argv[1], GENERIC_READ, 1, NULL, 3, 0, NULL) : INVALID_HANDLE_VALUE;
    for (i = 0; i < 256; i++) { DWORD c = i; for (k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ c >> 1 : c >> 1; g_table[i] = c; }
    if (f == INVALID_HANDLE_VALUE || !GetFileSizeEx(f, &size) || !zip_open(&z, f, 0, size.QuadPart)) { con_print(L"not opened\r\n"); return 1; }
    if (argc == 2) for (i = 0; i < z.n; i++) {
        g_crc = ~0u;
        k = zip_read(&z, i, sum, NULL);
        con_print(L"%s %u %08x %d\r\n", zip_name(&z, i), (DWORD)z.e[i].size, ~g_crc, k);
    }
    t = GetTickCount();
    if (argc > 2) for (i = 0; i < z.n; i++) if (zip_read(&z, i, none, NULL)) con_print(L"damaged: %s\r\n", zip_name(&z, i));
    con_print(L"time: %u ms\r\n", GetTickCount() - t);
    return 0;
}
