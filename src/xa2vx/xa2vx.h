/* xa2vx.h - between xa2vx.c (XAudio2's interfaces) and device.c (the sound card) */
#ifndef VX_XA2VX_H
#define VX_XA2VX_H
#include "../common/vx.h"
#include <objbase.h>
#include <mmreg.h>
#include <audioclient.h>
#include <xaudio2.h>
#include "../../third_party/faudio/src/FAudio_internal.h"

/* what device.c has to know when FAudio opens the device, on the thread that makes the mastering voice */
typedef struct {
    WCHAR id[256];                                   /* "": the default device */
    void (*lost)(void *ctx, HRESULT hr);
    void *ctx;
    HRESULT hr;                                      /* out */
} engine_open;
engine_open *xa2_opening(void);

HRESULT xa2_device_format(const WCHAR *id, UINT32 *ch, UINT32 *rate, UINT32 *mask);
void xa2_device_go(void *platform);                  /* the mastering voice is finished: the sound may start */
#endif
