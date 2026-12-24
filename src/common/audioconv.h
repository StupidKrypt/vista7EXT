/* audioconv.h - Windows Vista: sound streams that Windows converts (audioconv.c) */
#ifndef VX_AUDIOCONV_H
#define VX_AUDIOCONV_H
#if VX_OS < 601
/* an object CoCreateInstance has made: the device enumerator is wrapped */
void vx_audio_made(REFCLSID clsid, REFIID iid, void **out);
#ifdef __mmdeviceapi_h__
/* device d's IAudioClient, wrapped (takes over the reference) */
IUnknown *vx_audio_client(IMMDevice *d, IUnknown *real);
#endif
#endif
#endif
