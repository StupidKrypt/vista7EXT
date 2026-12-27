/* audioconv.h - IAudioClient2 and 3 before Windows 10; Windows Vista: sound
 * streams that Windows converts (audioconv.c) */
#ifndef VX_AUDIOCONV_H
#define VX_AUDIOCONV_H
/* an object CoCreateInstance has made: the device enumerator is wrapped */
void vx_audio_made(REFCLSID clsid, REFIID iid, void **out);
BOOL vx_audio_class(REFCLSID clsid);      /* one vx_audio_made has something for */
#ifdef __mmdeviceapi_h__
/* device d's IAudioClient, wrapped (takes over the reference) */
IUnknown *vx_audio_client(IMMDevice *d, IUnknown *real);
/* d->Activate, with the clients this Windows lacks */
HRESULT vx_audio_activate(IMMDevice *d, REFIID iid, DWORD ctx, PROPVARIANT *p, void **out);
#endif
#endif
