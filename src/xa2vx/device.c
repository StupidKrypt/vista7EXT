/* device.c - where the sound of xa2vx goes: Windows' own sound system (WASAPI, from Vista on).
 *
 * FAudio mixes in the rate and channels the program chose for its mastering voice. A shared stream
 * must have the rate and channels Windows mixes in (Microsoft Learn, IAudioClient::Initialize);
 * the flag for Windows to convert came with later versions. So the conversion is done here, the same way
 * on every Windows: channels by their speakers' places, the rate by drawing lines between samples
 * (FAudio's own way), and the kind of number.
 *
 * One thread per mastering voice makes and hands over the sound. If the device goes (headphones pulled
 * out), it opens the new default one; while there is none, the sound is still made in step with the clock
 * and thrown away, because games wait for their buffers to end. A program that chose one device is told
 * instead (OnCriticalError), as on Windows. */
#define COBJMACROS
#include "xa2vx.h"
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>

DEFINE_GUID(vx_IID_IAudioClient, 0x1CB9AD4C, 0xDBFA, 0x4c32, 0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2);
DEFINE_GUID(vx_IID_IAudioRenderClient, 0xF294ACFC, 0x3146, 0x4483, 0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2);
DEFINE_GUID(vx_IID_IMMDeviceEnumerator, 0xA95664D2, 0x9614, 0x4F35, 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6);
DEFINE_GUID(vx_CLSID_MMDeviceEnumerator, 0xBCDE0395, 0xE52F, 0x467C, 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E);

#define MAXCH 64
#define KIND_FLOAT 0
#define KIND_16 1
#define KIND_32 2

typedef struct {
    FAudio *audio;
    UINT32 rate, ch, mask, quantum;     /* what FAudio makes: quantum frames at a time */
    float *mix;                         /* one quantum, after the last frame of the one before */
    double pos, step;                   /* in mix, in frames */
    /* the device */
    IMMDevice *dev;
    IAudioClient *client;
    IAudioRenderClient *render;
    UINT32 frames, dch, drate, dframe;
    int kind;
    float gain[MAXCH][MAXCH];           /* [device channel][channel of the mix] */
    WCHAR id[256];                      /* "": the default one, whichever that is */
    HANDLE thread, stop, ready, go, event;
    HRESULT opened;
    void (*lost)(void *ctx, HRESULT hr);
    void *lost_ctx;
} device;

/* COM on whatever thread this is */
static BOOL com_in(void) { return SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED)); }
static void com_out(BOOL in) { if (in) CoUninitialize(); }

/* the device of this id, "" the default one */
static HRESULT find(const WCHAR *id, IMMDevice **out)
{
    IMMDeviceEnumerator *e;
    HRESULT hr = CoCreateInstance(&vx_CLSID_MMDeviceEnumerator, NULL, CLSCTX_INPROC_SERVER, &vx_IID_IMMDeviceEnumerator, (void **)&e);
    *out = NULL;
    if (FAILED(hr)) return hr;
    hr = id[0] ? IMMDeviceEnumerator_GetDevice(e, id, out) : IMMDeviceEnumerator_GetDefaultAudioEndpoint(e, eRender, eConsole, out);
    IMMDeviceEnumerator_Release(e);
    return hr;
}

static UINT32 mask_of(UINT32 ch)
{
    static const UINT32 m[9] = { 0, 0x4, 0x3, 0xB, 0x33, 0x37, 0x3F, 0x13F, 0x63F };
    return ch < 9 ? m[ch] : 0;
}

static UINT32 format_mask(const WAVEFORMATEX *f)
{
    UINT32 m = f->wFormatTag == WAVE_FORMAT_EXTENSIBLE && f->cbSize >= 22 ? ((const WAVEFORMATEXTENSIBLE *)f)->dwChannelMask : 0;
    return m ? m : mask_of(f->nChannels);
}

HRESULT xa2_device_format(const WCHAR *id, UINT32 *ch, UINT32 *rate, UINT32 *mask)
{
    BOOL in = com_in();
    IMMDevice *d;
    IAudioClient *c = NULL;
    WAVEFORMATEX *f = NULL;
    HRESULT hr = find(id, &d);
    if (SUCCEEDED(hr)) {
        if (SUCCEEDED(hr = IMMDevice_Activate(d, &vx_IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&c)) &&
            SUCCEEDED(hr = IAudioClient_GetMixFormat(c, &f))) {
            *ch = f->nChannels;
            *rate = f->nSamplesPerSec;
            *mask = format_mask(f);
            CoTaskMemFree(f);
        }
        if (c) IAudioClient_Release(c);
        IMMDevice_Release(d);
    }
    com_out(in);
    return hr;
}

/* ---- channels --------------------------------------------------------------- */
#define FL 0x1
#define FR 0x2
#define FC 0x4
#define LFE 0x8
#define BL 0x10
#define BR 0x20
#define BC 0x100
#define SL 0x200
#define SR 0x400

static UINT32 speaker(UINT32 mask, UINT32 i)          /* the i-th channel's; 0: none said */
{
    UINT32 b;
    for (b = 1; b; b <<= 1) if ((mask & b) && !i--) return b;
    return 0;
}

static void add(device *d, UINT32 to, UINT32 dmask, UINT32 from, float g)
{
    UINT32 i;
    for (i = 0; i < d->dch; i++) if (speaker(dmask, i) == to) d->gain[i][from] += g;
}

static void gains(device *d, UINT32 dmask)
{
    UINT32 i, s;
    vx_memset(d->gain, 0, sizeof(d->gain));
    if (d->dch == d->ch) { for (i = 0; i < d->ch; i++) d->gain[i][i] = 1; return; }
    if (d->dch == 1) { for (i = 0; i < d->ch; i++) d->gain[0][i] = 1.0f / d->ch; return; }
    if (!(dmask & (FL | FR)) || !d->mask) {           /* no places known: one to one */
        for (i = 0; i < d->ch && i < d->dch; i++) d->gain[i][i] = 1;
        return;
    }
    for (i = 0; i < d->ch; i++) {
        s = speaker(d->mask, i);
        if (d->ch == 1) { add(d, FL, dmask, i, 1); add(d, FR, dmask, i, 1); }
        else if (s & dmask) add(d, s, dmask, i, 1);
        else if (s == FC) { add(d, FL, dmask, i, 0.7071f); add(d, FR, dmask, i, 0.7071f); }
        else if (s == BL && (dmask & SL)) add(d, SL, dmask, i, 1);
        else if (s == BR && (dmask & SR)) add(d, SR, dmask, i, 1);
        else if (s == SL && (dmask & BL)) add(d, BL, dmask, i, 1);
        else if (s == SR && (dmask & BR)) add(d, BR, dmask, i, 1);
        else if (s == BL || s == SL || s == 0x40) add(d, FL, dmask, i, 0.7071f);
        else if (s == BR || s == SR || s == 0x80) add(d, FR, dmask, i, 0.7071f);
        else if (s == BC) { add(d, FL, dmask, i, 0.5f); add(d, FR, dmask, i, 0.5f); }
        /* (the low-frequency channel is an extra: left out without its speaker, as is usual) */
    }
}

/* ---- the sound --------------------------------------------------------------- */
/* n frames for the device (out NULL: made and thrown away) */
static void make(device *d, BYTE *out, UINT32 n)
{
    UINT32 f, i, c;
    for (f = 0; f < n; f++) {
        UINT32 at;
        float t;
        while (d->pos >= d->quantum) {                /* mix[0]: the last frame of the quantum before, mix[1..]: this one's */
            vx_memcpy(d->mix, d->mix + (SIZE_T)d->quantum * d->ch, d->ch * sizeof(float));
            vx_memset(d->mix + d->ch, 0, (SIZE_T)d->quantum * d->ch * sizeof(float));
            FAudio_INTERNAL_UpdateEngine(d->audio, d->mix + d->ch);
            d->pos -= d->quantum;
        }
        at = (UINT32)d->pos;
        t = (float)(d->pos - at);
        if (out) for (i = 0; i < d->dch; i++) {
            const float *a = d->mix + (SIZE_T)at * d->ch, *b = a + d->ch;
            float v = 0;
            for (c = 0; c < d->ch; c++) if (d->gain[i][c] != 0) v += d->gain[i][c] * (d->step == 1 ? b[c] : a[c] + (b[c] - a[c]) * t);
            if (d->kind == KIND_FLOAT) ((float *)out)[i] = v;
            else {
                if (!(v > -1)) v = -1;                /* (also what is no number) */
                if (v > 1) v = 1;
                if (d->kind == KIND_16) ((SHORT *)out)[i] = (SHORT)(v * 32767);
                else ((LONG *)out)[i] = (LONG)((double)v * 2147483647.0);
            }
        }
        if (out) out += d->dframe;
        d->pos += d->step;
    }
}

static void close_device(device *d)
{
    if (d->client) IAudioClient_Stop(d->client);
    if (d->render) IAudioRenderClient_Release(d->render);
    if (d->client) IAudioClient_Release(d->client);
    if (d->dev) IMMDevice_Release(d->dev);
    d->render = NULL; d->client = NULL; d->dev = NULL;
}

static BOOL number_kind(const WAVEFORMATEX *f, int *kind)
{
    WORD tag = f->wFormatTag;
    if (tag == WAVE_FORMAT_EXTENSIBLE && f->cbSize >= 22) tag = (WORD)((const WAVEFORMATEXTENSIBLE *)f)->SubFormat.Data1;
    if (tag == WAVE_FORMAT_IEEE_FLOAT && f->wBitsPerSample == 32) *kind = KIND_FLOAT;
    else if (tag == WAVE_FORMAT_PCM && f->wBitsPerSample == 16) *kind = KIND_16;
    else if (tag == WAVE_FORMAT_PCM && f->wBitsPerSample == 32) *kind = KIND_32;
    else return FALSE;
    return f->nChannels && f->nChannels <= MAXCH && f->nSamplesPerSec && f->nBlockAlign == f->nChannels * (f->wBitsPerSample / 8);
}

/* the room the device has now, filled */
static HRESULT fill(device *d)
{
    UINT32 used = 0;
    BYTE *p;
    HRESULT hr = IAudioClient_GetCurrentPadding(d->client, &used);
    if (FAILED(hr) || used >= d->frames) return hr;
    if (FAILED(hr = IAudioRenderClient_GetBuffer(d->render, d->frames - used, &p))) return hr;
    make(d, p, d->frames - used);
    return IAudioRenderClient_ReleaseBuffer(d->render, d->frames - used, 0);
}

static HRESULT open_device(device *d)
{
    WAVEFORMATEX *f = NULL;
    HRESULT hr;
    if (FAILED(hr = find(d->id, &d->dev))) return hr;
    if (SUCCEEDED(hr = IMMDevice_Activate(d->dev, &vx_IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&d->client)) &&
        SUCCEEDED(hr = IAudioClient_GetMixFormat(d->client, &f))) {
        if (!number_kind(f, &d->kind)) hr = AUDCLNT_E_UNSUPPORTED_FORMAT;
        else {
            d->dch = f->nChannels;
            d->drate = f->nSamplesPerSec;
            d->dframe = f->nBlockAlign;
            d->step = (double)d->rate / d->drate;
            gains(d, format_mask(f));
            /* 40 ms: Windows takes 10 ms at a time, and says when */
            if (SUCCEEDED(hr = IAudioClient_Initialize(d->client, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 400000, 0, f, NULL)) &&
                SUCCEEDED(hr = IAudioClient_SetEventHandle(d->client, d->event)) &&
                SUCCEEDED(hr = IAudioClient_GetBufferSize(d->client, &d->frames)))
                hr = IAudioClient_GetService(d->client, &vx_IID_IAudioRenderClient, (void **)&d->render);
        }
    }
    if (f) CoTaskMemFree(f);
    if (FAILED(hr)) close_device(d);
    return hr;
}

static DWORD WINAPI sound_thread(void *arg)
{
    device *d = arg;
    HANDLE w[2] = { d->stop, d->event };
    BOOL in = com_in(), told = FALSE;
    DWORD last, tried;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    d->opened = open_device(d);
    SetEvent(d->ready);
    if (FAILED(d->opened)) { com_out(in); return 0; }
    w[1] = d->go;                                     /* (FAudio's mastering voice is not finished yet) */
    if (WaitForMultipleObjects(2, w, FALSE, INFINITE) == WAIT_OBJECT_0) { close_device(d); com_out(in); return 0; }
    w[1] = d->event;
    if (FAILED(fill(d)) || FAILED(IAudioClient_Start(d->client))) close_device(d);
    last = tried = GetTickCount();
    for (;;) {
        /* (the time limit: Windows' event may stay away, on Vista among others) */
        if (WaitForMultipleObjects(2, w, FALSE, 20) == WAIT_OBJECT_0) break;
        if (d->client) {
            HRESULT hr = fill(d);
            if (SUCCEEDED(hr)) continue;
            close_device(d);
            last = tried = GetTickCount();
            if (d->id[0] && !told) { told = TRUE; if (d->lost) d->lost(d->lost_ctx, 0x88960004 /* XAUDIO2_E_DEVICE_INVALIDATED */); }
        } else {
            DWORD now = GetTickCount(), ms = now - last;
            last = now;
            d->step = (double)d->rate / 48000;
            make(d, NULL, 48 * (ms > 200 ? 200 : ms));
            if (now - tried < 1000 || told) continue;
            tried = now;
            if (SUCCEEDED(open_device(d)) && (FAILED(fill(d)) || FAILED(IAudioClient_Start(d->client)))) close_device(d);
        }
    }
    close_device(d);
    com_out(in);
    return 0;
}

/* ---- what FAudio asks of its platform ------------------------------------------- */
static void drop(device *d)
{
    if (d->thread) CloseHandle(d->thread);
    if (d->stop) CloseHandle(d->stop);
    if (d->ready) CloseHandle(d->ready);
    if (d->go) CloseHandle(d->go);
    if (d->event) CloseHandle(d->event);
    if (d->mix) CoTaskMemFree(d->mix);
    CoTaskMemFree(d);
}

void FAudio_PlatformInit(FAudio *audio, uint32_t flags, uint32_t index, FAudioWaveFormatExtensible *f, uint32_t *update, void **out)
{
    engine_open *o = xa2_opening();
    device *d;
    *out = NULL;
    FAudio_INTERNAL_InitSIMDFunctions(IsProcessorFeaturePresent(PF_XMMI64_INSTRUCTIONS_AVAILABLE), 0);
    if (!o || !f->Format.nChannels || f->Format.nChannels > MAXCH || !(d = CoTaskMemAlloc(sizeof(*d)))) return;
    vx_memset(d, 0, sizeof(*d));
    d->audio = audio;
    d->ch = f->Format.nChannels;
    d->rate = f->Format.nSamplesPerSec;
    d->mask = f->dwChannelMask;
    d->quantum = (flags & FAUDIO_1024_QUANTUM) ? (UINT32)(d->rate * 64.0 / 3000.0) : d->rate / 100;
    d->pos = d->quantum;                             /* the first frame needs a quantum */
    vx_wcscpyn(d->id, o->id, 256);
    d->lost = o->lost;
    d->lost_ctx = o->ctx;
    d->mix = CoTaskMemAlloc(((SIZE_T)d->quantum + 2) * d->ch * sizeof(float));
    d->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    d->ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    d->go = CreateEventW(NULL, TRUE, FALSE, NULL);
    d->event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (d->mix && d->go && d->stop && d->ready && d->event && d->quantum) {
        vx_memset(d->mix, 0, ((SIZE_T)d->quantum + 2) * d->ch * sizeof(float));
        *update = d->quantum;
        if ((d->thread = CreateThread(NULL, 0, sound_thread, d, 0, NULL))) {
            WaitForSingleObject(d->ready, INFINITE);
            o->hr = d->opened;
            if (SUCCEEDED(d->opened)) { *out = d; return; }
            WaitForSingleObject(d->thread, INFINITE);
        }
    }
    drop(d);
}

void xa2_device_go(void *p) { SetEvent(((device *)p)->go); }

void FAudio_PlatformQuit(void *p)
{
    device *d = p;
    SetEvent(d->stop);
    WaitForSingleObject(d->thread, INFINITE);
    drop(d);
}

void FAudio_PlatformAddRef(void) { }
void FAudio_PlatformRelease(void) { }
uint32_t FAudio_PlatformGetDeviceCount(void) { return 1; }
/* (rate and channels are always settled in xa2vx.c, which knows the device) */
uint32_t FAudio_PlatformGetDeviceDetails(uint32_t index, FAudioDeviceDetails *details) { return FAUDIO_E_INVALID_CALL; }

FAudioMutex FAudio_PlatformCreateMutex(void)
{
    CRITICAL_SECTION *c = CoTaskMemAlloc(sizeof(*c));
    if (c) InitializeCriticalSection(c);
    return c;
}
void FAudio_PlatformLockMutex(FAudioMutex m) { if (m) EnterCriticalSection(m); }
void FAudio_PlatformUnlockMutex(FAudioMutex m) { if (m) LeaveCriticalSection(m); }
void FAudio_PlatformDestroyMutex(FAudioMutex m)
{
    if (!m) return;
    DeleteCriticalSection(m);
    CoTaskMemFree(m);
}
uint64_t FAudio_PlatformGetThreadID(void) { return GetCurrentThreadId(); }
void FAudio_sleep(uint32_t ms) { Sleep(ms); }
uint32_t FAudio_timems(void) { return GetTickCount(); }
