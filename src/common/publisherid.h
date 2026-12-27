/* publisherid.h - the 13 letters at the end of a package's family name: the first 64 bits of the SHA-256 of the publisher
 * (as the manifest writes it, in UTF-16), and a 0 bit, in Crockford's base 32. Known pairs: tests/deploy. */
#ifndef VX_PUBLISHERID_H
#define VX_PUBLISHERID_H
#include "vx.h"

#define PUBLISHER_ID 14         /* with the 0 */

static DWORD pid_ror(DWORD v, int n) { return v >> n | v << (32 - n); }
static void pid_block(DWORD *h, const BYTE *p)
{
    static const DWORD k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74,
        0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d,
        0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e,
        0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
        0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
    DWORD w[64], s[8], a, b;
    int i;
    for (i = 0; i < 16; i++) w[i] = (DWORD)p[i * 4] << 24 | (DWORD)p[i * 4 + 1] << 16 | (DWORD)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (; i < 64; i++) w[i] = w[i - 16] + w[i - 7] + (pid_ror(w[i - 15], 7) ^ pid_ror(w[i - 15], 18) ^ w[i - 15] >> 3) + (pid_ror(w[i - 2], 17) ^ pid_ror(w[i - 2], 19) ^ w[i - 2] >> 10);
    for (i = 0; i < 8; i++) s[i] = h[i];
    for (i = 0; i < 64; i++) {
        a = s[7] + (pid_ror(s[4], 6) ^ pid_ror(s[4], 11) ^ pid_ror(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + k[i] + w[i];
        b = (pid_ror(s[0], 2) ^ pid_ror(s[0], 13) ^ pid_ror(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        s[7] = s[6]; s[6] = s[5]; s[5] = s[4]; s[4] = s[3] + a; s[3] = s[2]; s[2] = s[1]; s[1] = s[0]; s[0] = a + b;
    }
    for (i = 0; i < 8; i++) h[i] += s[i];
}
static void publisher_id(const WCHAR *publisher, WCHAR *out /* PUBLISHER_ID */)
{
    static const char letters[] = "0123456789abcdefghjkmnpqrstvwxyz";
    DWORD h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    SIZE_T n = vx_wcslen(publisher) * sizeof(WCHAR), i;
    const BYTE *p = (const BYTE *)publisher;
    BYTE b[128];
    int k, last;
    ULONGLONG v;
    for (i = n; i >= 64; i -= 64, p += 64) pid_block(h, p);
    vx_memset(b, 0, sizeof(b));
    vx_memcpy(b, p, i);
    b[i] = 0x80;
    last = i < 56 ? 56 : 120;
    for (k = 0; k < 8; k++) b[last + k] = (BYTE)((ULONGLONG)n * 8 >> (56 - 8 * k));
    pid_block(h, b);
    if (last == 120) pid_block(h, b + 64);
    v = (ULONGLONG)h[0] << 32 | h[1];
    for (k = 0; k < 12; k++) out[k] = letters[v >> (59 - 5 * k) & 31];
    out[12] = letters[(v & 15) << 1];
    out[13] = 0;
}
#endif
