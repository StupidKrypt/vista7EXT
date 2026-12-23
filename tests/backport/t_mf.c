/* mfplat: the video functions that Windows 7 moved there from Vista's evr.dll
 * (SDL3 looks MFGetStrideForBitmapInfoHeader up for cameras) */
#include "bp.h"
#define mf L"mfplat.dll"
#define FCC(a, b, c, d) ((DWORD)(a) | (DWORD)(b) << 8 | (DWORD)(c) << 16 | (DWORD)(d) << 24)

void t_mf(void)
{
    static const char *moved[] = { "MFConvertColorInfoFromDXVA", "MFConvertColorInfoToDXVA", "MFConvertFromFP16Array", "MFConvertToFP16Array",
        "MFCopyImage", "MFCreateVideoMediaType", "MFCreateVideoMediaTypeFromBitMapInfoHeader", "MFCreateVideoMediaTypeFromSubtype",
        "MFCreateVideoMediaTypeFromVideoInfoHeader", "MFCreateVideoMediaTypeFromVideoInfoHeader2", "MFGetPlaneSize",
        "MFGetStrideForBitmapInfoHeader", "MFGetUncompressedVideoFormat", "MFInitVideoFormat", "MFInitVideoFormat_RGB" };
    FN(mf, MFGetStrideForBitmapInfoHeader, HRESULT, (DWORD, DWORD, LONG *));
    FN(mf, MFGetPlaneSize, HRESULT, (DWORD, DWORD, DWORD, DWORD *));
    FN(mf, MFCopyImage, HRESULT, (BYTE *, LONG, const BYTE *, LONG, DWORD, DWORD));
    LONG stride = 0;
    DWORD size = 0;
    BYTE from[32], to[32];
    int i;
    for (i = 0; i < 15; i++) if (!bp_wine) bp_check(bp_get(mf, moved[i]) != NULL, moved[i], __LINE__, i);
    if (pMFGetStrideForBitmapInfoHeader) {
        EQ(pMFGetStrideForBitmapInfoHeader(FCC('Y','U','Y','2'), 640, &stride), 0); EQ(stride, 1280);
        EQ(pMFGetStrideForBitmapInfoHeader(FCC('N','V','1','2'), 640, &stride), 0); EQ(stride, 640);
        OK(FAILED(pMFGetStrideForBitmapInfoHeader(FCC('v','x','n','o'), 640, &stride)));
    }
    if (pMFGetPlaneSize) { EQ(pMFGetPlaneSize(FCC('N','V','1','2'), 640, 480, &size), 0); EQ(size, 640 * 480 * 3 / 2); }
    if (pMFCopyImage) {
        for (i = 0; i < 32; i++) { from[i] = (BYTE)i; to[i] = 0xEE; }
        EQ(pMFCopyImage(to, 16, from, 8, 5, 2), 0);
        OK(to[0] == 0 && to[4] == 4 && to[5] == 0xEE && to[16] == 8 && to[20] == 12 && to[21] == 0xEE);
    }
}
