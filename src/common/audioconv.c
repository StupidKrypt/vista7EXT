/* audioconv.c - IAudioClient2 and 3 for Windows before 10; Windows Vista:
 * sound streams that Windows converts.
 *
 * IAudioClient3 (Windows 10): a program that asks a device for it and has no
 * other way is silent without it (Spotify: "can't play this right now"). It is
 * an IAudioClient with the engine's period told and chosen in frames. Before
 * Windows 10 the engine has one period only, the device's; Windows 10 says the
 * same of a driver that has no other: default, shortest and longest are that
 * one, in steps of itself. IAudioClient2 (Windows 8): stream properties and
 * offloading to the hardware, which Vista and 7 do not have; from Windows 8 on
 * those calls go to Windows.
 *
 * AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM lets a program give IAudioClient::
 * Initialize its own sample rate and format in shared mode. Vista knows only
 * the device's mix format and answers E_INVALIDARG; a program that counts on it
 * (SDL 2 and 3: Counter-Strike 2, whose sound is made at 44100 Hz) lists the
 * device, opens no stream and is silent.
 *
 * The enumerator a program gets is wrapped, so are its devices and their
 * IAudioClient. All calls go on to Windows, until a program asks for the
 * conversion: then Windows' stream has the mix format, and what the program
 * writes is converted on its way (a windowed sinc, 32 taps or more). Sizes and
 * paddings are told in the program's frames, rounded so that what is free
 * always fits. Only playback: recording that is to be converted fails as before.
 *
 * Microsoft Learn: IAudioClient, IAudioRenderClient, AUDCLNT_STREAMFLAGS_XXX. */
#include "vx.h"
#include <objbase.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmreg.h>
#include "audioconv.h"

#define CONVERT 0x80000000u                                  /* AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM */
#define QUALITY 0x08000000u                                  /* AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY */
#define TOO_LARGE ((HRESULT)0x88890006)
#define OUT_OF_ORDER ((HRESULT)0x88890007)
#define UNSUPPORTED ((HRESULT)0x88890008)
#define BAD_SIZE ((HRESULT)0x88890009)
#define SILENT 2u
#define OPEN_ALREADY ((HRESULT)0x88890002)                   /* AUDCLNT_E_ALREADY_INITIALIZED */
#define BAD_PERIOD ((HRESULT)0x88890020)                     /* AUDCLNT_E_INVALID_DEVICE_PERIOD */

#define IID(n, a, b, c, d0, d1, d2, d3, d4, d5, d6, d7) static const GUID n = { a, b, c, { d0, d1, d2, d3, d4, d5, d6, d7 } }
IID(k_unknown, 0x00000000, 0x0000, 0x0000, 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46);
IID(k_enumerator, 0xa95664d2, 0x9614, 0x4f35, 0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6);
IID(k_collection, 0x0bd7a1be, 0x7a1a, 0x44db, 0x83, 0x97, 0xcc, 0x53, 0x92, 0x38, 0x7b, 0x5e);
IID(k_device, 0xd666063f, 0x1587, 0x4e43, 0x81, 0xf1, 0xb9, 0x48, 0xe8, 0x07, 0x36, 0x3f);
IID(k_endpoint, 0x1be09788, 0x6894, 0x4089, 0x85, 0x86, 0x9a, 0x2a, 0x6c, 0x26, 0x5a, 0xc5);
IID(k_client, 0x1cb9ad4c, 0xdbfa, 0x4c32, 0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2);
IID(k_client2, 0x726778cd, 0xf60a, 0x4eda, 0x82, 0xde, 0xe4, 0x76, 0x10, 0xcd, 0x78, 0xaa);
IID(k_client3, 0x7ed4ee07, 0x8e67, 0x4cd4, 0x8c, 0x1a, 0x2b, 0x7a, 0x59, 0x87, 0xad, 0x42);
IID(k_render, 0xf294acfc, 0x3146, 0x4483, 0xa7, 0xbf, 0xad, 0xdc, 0xa7, 0xc2, 0x60, 0xe2);

static void *get(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
static void put(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

/* ---- the conversion ---- */
#define PHASES 256
#define MAX_CH 8
enum { F32, S16, S24, S32, U8 };
typedef struct {
    DWORD in, out;                                           /* rates, without their common factor */
    DWORD at;                                                /* the next output's place after the newest frame, in 1/out */
    int in_ch, out_ch, kind, in_size, taps, head;
    float *filter;                                           /* [PHASES + 1][taps] */
    float *past;                                             /* [out_ch][2 * taps]: each frame twice, so a run is in one piece */
} conv;

static double sine(double x)                                 /* sin(pi x) */
{
    double s = 1, a, b;
    if (x < 0) { x = -x; s = -1; }
    while (x >= 2) x -= 2;
    if (x >= 1) { x -= 1; s = -s; }
    if (x > 0.5) x = 1 - x;
    a = x * 3.14159265358979323846; b = a * a;
    return s * a * (1 - b / 6 * (1 - b / 20 * (1 - b / 42 * (1 - b / 72 * (1 - b / 110 * (1 - b / 156))))));
}
static double cosine(double x) { return sine(x + 0.5); }     /* cos(pi x) */

static BOOL conv_make(conv *c, DWORD in, DWORD out)
{
    DWORD a = in, b = out, t;
    double cut, sum, w, x;
    int p, i;
    while (b) { t = a % b; a = b; b = t; }
    c->in = in / a; c->out = out / a;
    c->taps = 32;
    if (in > out) c->taps = 32 * (int)((in + out - 1) / out);
    if (c->taps > 512) return FALSE;
    cut = (in > out ? (double)out / in : 1.0) * 0.92;
    c->filter = get((PHASES + 1) * c->taps * sizeof(float));
    c->past = get(c->out_ch * 2 * c->taps * sizeof(float));
    if (!c->filter || !c->past) return FALSE;
    for (p = 0; p <= PHASES; p++) {
        float *f = c->filter + p * c->taps;
        for (sum = 0, i = 0; i < c->taps; i++) {             /* tap i: the frame i after the oldest */
            x = i - (c->taps / 2 - 1) - (double)p / PHASES;
            w = x / (c->taps / 2);
            w = w <= -1 || w >= 1 ? 0 : 0.42 + 0.5 * cosine(w) + 0.08 * cosine(2 * w);
            w *= x > -1e-9 && x < 1e-9 ? cut : sine(cut * x) / (3.14159265358979323846 * x);
            f[i] = (float)w;
            sum += w;
        }
        for (i = 0; i < c->taps; i++) f[i] = (float)(f[i] / sum);
    }
    return TRUE;
}

static void conv_reset(conv *c)
{
    c->at = 0; c->head = 0;
    if (c->past) vx_memset(c->past, 0, c->out_ch * 2 * c->taps * sizeof(float));
}

static float sample(const conv *c, const BYTE *p)
{
    switch (c->kind) {
    case F32: return *(const float *)p;
    case S16: return *(const short *)p / 32768.0f;
    case S24: return (int)((DWORD)p[0] << 8 | (DWORD)p[1] << 16 | (DWORD)p[2] << 24) / 2147483648.0f;
    case S32: return *(const int *)p / 2147483648.0f;
    default:  return (*p - 128) / 128.0f;
    }
}

/* n frames to out (NULL: only counted, nothing changes); how many come out */
static DWORD conv_run(conv *c, const BYTE *in, DWORD n, float *out)
{
    DWORD made = 0, at = c->at, i;
    int k, ch;
    for (i = 0; i < n; i++) {
        if (out) {
            float s[MAX_CH], v[MAX_CH];
            for (ch = 0; ch < c->in_ch; ch++) s[ch] = in ? sample(c, in + ch * c->in_size) : 0;
            if (in) in += c->in_ch * c->in_size;
            for (ch = 0; ch < c->out_ch; ch++) v[ch] = ch < c->in_ch ? s[ch] : 0;
            if (c->in_ch == 1 && c->out_ch > 1) v[1] = s[0];
            else if (c->in_ch > c->out_ch) {                 /* fewer speakers: the others go to the front ones */
                for (ch = c->out_ch; ch < c->in_ch; ch++) {
                    if (c->out_ch == 1) v[0] += s[ch];
                    else if (ch == 2 && c->in_ch != 4) { v[0] += s[ch] * 0.707f; v[1] += s[ch] * 0.707f; }      /* centre */
                    else if (ch != 3 || c->in_ch == 4) v[ch & 1] += s[ch] * 0.707f;                             /* (3: the bass) */
                }
                if (c->out_ch == 1) v[0] /= c->in_ch;
            }
            for (ch = 0; ch < c->out_ch; ch++) c->past[ch * 2 * c->taps + c->head] = c->past[ch * 2 * c->taps + c->head + c->taps] = v[ch];
            if (++c->head == c->taps) c->head = 0;
        }
        for (; at < c->out; at += c->in, made++) if (out) {
            float x = (float)at * PHASES / c->out, y;
            int p = (int)x;
            const float *f;
            if (p >= PHASES) p = PHASES - 1;
            x -= p;
            f = c->filter + p * c->taps;
            for (ch = 0; ch < c->out_ch; ch++) {
                const float *h = c->past + ch * 2 * c->taps + c->head;
                float lo = 0, hi = 0;
                for (k = 0; k < c->taps; k++) { lo += h[k] * f[k]; hi += h[k] * f[k + c->taps]; }
                y = lo + (hi - lo) * x;
                *out++ = y;
            }
        }
        at -= c->out;
    }
    if (out) c->at = at;
    return made;
}

/* ---- the stream ---- */
typedef struct {
    IAudioClient3 iface;                                     /* (begins as IAudioClient and IAudioClient2 do) */
    LONG ref;
    IAudioClient *real;
    IAudioClient2 *real2;                                    /* Windows 8 and later */
    BOOL playback;
    conv *c;                                                 /* set: this stream is converted */
    UINT32 real_size, size;                                  /* the buffer, in Windows' and in the program's frames */
} client;
typedef struct {
    IAudioRenderClient iface;
    LONG ref;
    client *of;
    IAudioRenderClient *real;
    BYTE *room;
    UINT32 lent;
} render;

static IAudioClient3Vtbl client_vtbl;
static IAudioRenderClientVtbl render_vtbl;

static void conv_free(conv *c) { if (c) { put(c->filter); put(c->past); put(c); } }

/* Windows' frames in the program's; up: rounded up */
static UINT32 frames(const conv *c, UINT32 n, BOOL up)
{
    double d = (double)n * c->in / c->out;
    UINT32 r = (UINT32)(int)d;
    return up && (double)r < d ? r + 1 : r;
}

static BOOL read_format(const WAVEFORMATEX *f, int *kind)
{
    DWORD tag = f->wFormatTag;
    if (tag == WAVE_FORMAT_EXTENSIBLE && f->cbSize >= 22) tag = ((const WAVEFORMATEXTENSIBLE *)f)->SubFormat.Data1;
    if (tag == WAVE_FORMAT_IEEE_FLOAT && f->wBitsPerSample == 32) *kind = F32;
    else if (tag != WAVE_FORMAT_PCM) return FALSE;
    else if (f->wBitsPerSample == 16) *kind = S16;
    else if (f->wBitsPerSample == 24) *kind = S24;
    else if (f->wBitsPerSample == 32) *kind = S32;
    else if (f->wBitsPerSample == 8) *kind = U8;
    else return FALSE;
    return f->nChannels >= 1 && f->nChannels <= MAX_CH && f->nSamplesPerSec >= 4000 && f->nSamplesPerSec <= 384000 &&
           f->nBlockAlign == f->nChannels * f->wBitsPerSample / 8;
}

static HRESULT STDMETHODCALLTYPE cl_qi(IAudioClient3 *t, REFIID iid, void **out)
{
    client *o = (client *)t;
    if (!out) return E_POINTER;
    if (IsEqualGUID(iid, &k_unknown) || IsEqualGUID(iid, &k_client) || IsEqualGUID(iid, &k_client2) || IsEqualGUID(iid, &k_client3)) { InterlockedIncrement(&o->ref); *out = t; return S_OK; }
    return o->real->lpVtbl->QueryInterface(o->real, iid, out);
}
static ULONG STDMETHODCALLTYPE cl_addref(IAudioClient3 *t) { return (ULONG)InterlockedIncrement(&((client *)t)->ref); }
static ULONG STDMETHODCALLTYPE cl_release(IAudioClient3 *t)
{
    client *o = (client *)t;
    LONG r = InterlockedDecrement(&o->ref);
    if (!r) { if (o->real2) o->real2->lpVtbl->Release(o->real2); o->real->lpVtbl->Release(o->real); conv_free(o->c); put(o); }
    return (ULONG)r;
}

static HRESULT STDMETHODCALLTYPE cl_init(IAudioClient3 *t, AUDCLNT_SHAREMODE mode, DWORD flags, REFERENCE_TIME length, REFERENCE_TIME period,
                                         const WAVEFORMATEX *f, const GUID *session)
{
    client *o = (client *)t;
    IAudioClient *r = o->real;
    WAVEFORMATEX *mix = NULL;
    conv *c = NULL;
    HRESULT hr;
    int kind, mixkind;
    if (!(flags & CONVERT) || mode != AUDCLNT_SHAREMODE_SHARED || !f || !o->playback || (flags & AUDCLNT_STREAMFLAGS_LOOPBACK) || o->c)
        return r->lpVtbl->Initialize(r, mode, flags, length, period, f, session);
    flags &= ~(CONVERT | QUALITY);
    if (FAILED(hr = r->lpVtbl->GetMixFormat(r, &mix))) return hr;
    if (!read_format(f, &kind)) { CoTaskMemFree(mix); return UNSUPPORTED; }
    if (!read_format(mix, &mixkind) || mixkind != F32) { CoTaskMemFree(mix); return r->lpVtbl->Initialize(r, mode, flags, length, period, f, session); }
    if (kind == F32 && f->nChannels == mix->nChannels && f->nSamplesPerSec == mix->nSamplesPerSec) {      /* nothing to convert */
        hr = r->lpVtbl->Initialize(r, mode, flags, length, period, mix, session);
        CoTaskMemFree(mix);
        return hr;
    }
    VX_TRACE("IAudioClient: a stream that is converted");
    hr = E_OUTOFMEMORY;
    if ((c = get(sizeof(*c)))) {
        c->in_ch = f->nChannels; c->out_ch = mix->nChannels; c->kind = kind; c->in_size = f->wBitsPerSample / 8;
        if (conv_make(c, f->nSamplesPerSec, mix->nSamplesPerSec)) hr = r->lpVtbl->Initialize(r, mode, flags, length, period, mix, session);
    }
    if (SUCCEEDED(hr)) hr = r->lpVtbl->GetBufferSize(r, &o->real_size);
    CoTaskMemFree(mix);
    if (FAILED(hr)) { conv_free(c); return hr; }
    o->size = frames(c, o->real_size, FALSE);
    o->c = c;
    return hr;
}
static HRESULT STDMETHODCALLTYPE cl_size(IAudioClient3 *t, UINT32 *n)
{
    client *o = (client *)t;
    HRESULT hr = o->real->lpVtbl->GetBufferSize(o->real, n);
    if (SUCCEEDED(hr) && o->c) *n = o->size;
    return hr;
}
static HRESULT STDMETHODCALLTYPE cl_latency(IAudioClient3 *t, REFERENCE_TIME *l) { client *o = (client *)t; return o->real->lpVtbl->GetStreamLatency(o->real, l); }
static HRESULT STDMETHODCALLTYPE cl_padding(IAudioClient3 *t, UINT32 *n)
{
    client *o = (client *)t;
    HRESULT hr = o->real->lpVtbl->GetCurrentPadding(o->real, n);
    if (SUCCEEDED(hr) && o->c) { *n = frames(o->c, *n, TRUE); if (*n > o->size) *n = o->size; }
    return hr;
}
static HRESULT STDMETHODCALLTYPE cl_supported(IAudioClient3 *t, AUDCLNT_SHAREMODE m, const WAVEFORMATEX *f, WAVEFORMATEX **like) { client *o = (client *)t; return o->real->lpVtbl->IsFormatSupported(o->real, m, f, like); }
static HRESULT STDMETHODCALLTYPE cl_mix(IAudioClient3 *t, WAVEFORMATEX **f) { client *o = (client *)t; return o->real->lpVtbl->GetMixFormat(o->real, f); }
static HRESULT STDMETHODCALLTYPE cl_period(IAudioClient3 *t, REFERENCE_TIME *a, REFERENCE_TIME *b) { client *o = (client *)t; return o->real->lpVtbl->GetDevicePeriod(o->real, a, b); }
static HRESULT STDMETHODCALLTYPE cl_start(IAudioClient3 *t) { client *o = (client *)t; return o->real->lpVtbl->Start(o->real); }
static HRESULT STDMETHODCALLTYPE cl_stop(IAudioClient3 *t) { client *o = (client *)t; return o->real->lpVtbl->Stop(o->real); }
static HRESULT STDMETHODCALLTYPE cl_reset(IAudioClient3 *t)
{
    client *o = (client *)t;
    HRESULT hr = o->real->lpVtbl->Reset(o->real);
    if (hr == S_OK && o->c) conv_reset(o->c);
    return hr;
}
static HRESULT STDMETHODCALLTYPE cl_event(IAudioClient3 *t, HANDLE h) { client *o = (client *)t; return o->real->lpVtbl->SetEventHandle(o->real, h); }
static HRESULT STDMETHODCALLTYPE cl_service(IAudioClient3 *t, REFIID iid, void **out)
{
    client *o = (client *)t;
    render *r;
    HRESULT hr = o->real->lpVtbl->GetService(o->real, iid, out);
    if (FAILED(hr) || !o->c || !IsEqualGUID(iid, &k_render)) return hr;
    r = get(sizeof(*r));
    if (r) r->room = get((SIZE_T)(o->size + 1) * o->c->in_ch * o->c->in_size);
    if (!r || !r->room) { ((IUnknown *)*out)->lpVtbl->Release((IUnknown *)*out); *out = NULL; put(r); return E_OUTOFMEMORY; }
    r->iface.lpVtbl = &render_vtbl; r->ref = 1; r->of = o; r->real = *out;
    cl_addref(t);
    *out = &r->iface;
    return hr;
}
/* IAudioClient2 */
static HRESULT STDMETHODCALLTYPE cl_offload(IAudioClient3 *t, AUDIO_STREAM_CATEGORY cat, BOOL *can)
{
    client *o = (client *)t;
    if (o->real2) return o->real2->lpVtbl->IsOffloadCapable(o->real2, cat, can);
    if (!can) return E_POINTER;
    *can = FALSE;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE cl_properties(IAudioClient3 *t, const AudioClientProperties *p)
{
    client *o = (client *)t;
    if (!p) return E_POINTER;
    if (o->real2) {
        AudioClientProperties mine = { 0 };                  /* (Windows 8's ends before Options, and knows fewer categories) */
        HRESULT hr = o->real2->lpVtbl->SetClientProperties(o->real2, p);
        if (SUCCEEDED(hr) || p->cbSize < 12) return hr;
        mine.cbSize = 12; mine.bIsOffload = p->bIsOffload;
        mine.eCategory = (int)p->eCategory > AudioCategory_GameChat ? AudioCategory_Other : p->eCategory;
        return o->real2->lpVtbl->SetClientProperties(o->real2, &mine);
    }
    if (p->cbSize < 12) return E_INVALIDARG;
    return p->bIsOffload ? AUDCLNT_E_ENDPOINT_OFFLOAD_NOT_CAPABLE : S_OK;
}
static HRESULT STDMETHODCALLTYPE cl_limits(IAudioClient3 *t, const WAVEFORMATEX *f, BOOL event, REFERENCE_TIME *least, REFERENCE_TIME *most)
{
    client *o = (client *)t;
    if (o->real2) return o->real2->lpVtbl->GetBufferSizeLimits(o->real2, f, event, least, most);
    return f && least && most ? AUDCLNT_E_OFFLOAD_MODE_ONLY : E_POINTER;
}

/* IAudioClient3: the engine's one period, in frames of a rate */
static HRESULT period(client *o, DWORD rate, UINT32 *n)
{
    REFERENCE_TIME usual, least;
    HRESULT hr = o->real->lpVtbl->GetDevicePeriod(o->real, &usual, &least);
    if (SUCCEEDED(hr)) *n = (UINT32)MulDiv((int)usual, (int)rate, 10000000);
    return SUCCEEDED(hr) && !*n ? E_FAIL : hr;
}
static HRESULT STDMETHODCALLTYPE cl_periods(IAudioClient3 *t, const WAVEFORMATEX *f, UINT32 *usual, UINT32 *step, UINT32 *least, UINT32 *most)
{
    client *o = (client *)t;
    WAVEFORMATEX *like = NULL;
    UINT32 n = 0;
    HRESULT hr;
    if (!f || !usual || !step || !least || !most) return E_POINTER;
    hr = o->real->lpVtbl->IsFormatSupported(o->real, AUDCLNT_SHAREMODE_SHARED, f, &like);
    if (like) CoTaskMemFree(like);
    if (hr != S_OK) return FAILED(hr) ? hr : UNSUPPORTED;
    if (SUCCEEDED(hr = period(o, f->nSamplesPerSec, &n))) *usual = *step = *least = *most = n;
    return hr;
}
static HRESULT STDMETHODCALLTYPE cl_now(IAudioClient3 *t, WAVEFORMATEX **f, UINT32 *n)
{
    client *o = (client *)t;
    HRESULT hr;
    if (!f || !n) return E_POINTER;
    *f = NULL;
    if (FAILED(hr = o->real->lpVtbl->GetMixFormat(o->real, f))) return hr;
    if (FAILED(hr = period(o, (*f)->nSamplesPerSec, n))) { CoTaskMemFree(*f); *f = NULL; }
    return hr;
}
static HRESULT STDMETHODCALLTYPE cl_shared(IAudioClient3 *t, DWORD flags, UINT32 frames_each, const WAVEFORMATEX *f, const GUID *session)
{
    client *o = (client *)t;
    UINT32 n = 0;
    HRESULT hr;
    if (!f) return E_POINTER;
    if (SUCCEEDED(o->real->lpVtbl->GetBufferSize(o->real, &n))) return OPEN_ALREADY;
    if (FAILED(hr = period(o, f->nSamplesPerSec, &n))) return hr;
    if (frames_each != n) return BAD_PERIOD;
    return cl_init(t, AUDCLNT_SHAREMODE_SHARED, flags, 0, 0, f, session);        /* (0: the shortest buffer this period can have) */
}
static IAudioClient3Vtbl client_vtbl = { cl_qi, cl_addref, cl_release, cl_init, cl_size, cl_latency, cl_padding, cl_supported, cl_mix, cl_period,
                                         cl_start, cl_stop, cl_reset, cl_event, cl_service, cl_offload, cl_properties, cl_limits,
                                         cl_periods, cl_now, cl_shared };

static ULONG STDMETHODCALLTYPE re_addref(IAudioRenderClient *t) { return (ULONG)InterlockedIncrement(&((render *)t)->ref); }
static HRESULT STDMETHODCALLTYPE re_qi(IAudioRenderClient *t, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    if (IsEqualGUID(iid, &k_unknown) || IsEqualGUID(iid, &k_render)) { re_addref(t); *out = t; return S_OK; }
    return ((render *)t)->real->lpVtbl->QueryInterface(((render *)t)->real, iid, out);
}
static ULONG STDMETHODCALLTYPE re_release(IAudioRenderClient *t)
{
    render *r = (render *)t;
    LONG n = InterlockedDecrement(&r->ref);
    if (!n) { r->real->lpVtbl->Release(r->real); cl_release(&r->of->iface); put(r->room); put(r); }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE re_get(IAudioRenderClient *t, UINT32 n, BYTE **out)
{
    render *r = (render *)t;
    UINT32 used;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (r->lent) return OUT_OF_ORDER;
    if (FAILED(hr = cl_padding(&r->of->iface, &used))) return hr;
    if (n > r->of->size - used) return TOO_LARGE;
    r->lent = n;
    if (n) *out = r->room;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE re_put(IAudioRenderClient *t, UINT32 n, DWORD flags)
{
    render *r = (render *)t;
    BYTE *to;
    DWORD made;
    HRESULT hr;
    if (!n) { r->lent = 0; return S_OK; }
    if (!r->lent) return OUT_OF_ORDER;
    if (n > r->lent) return BAD_SIZE;
    made = conv_run(r->of->c, NULL, n, NULL);
    if (made) {
        if (FAILED(hr = r->real->lpVtbl->GetBuffer(r->real, made, &to))) { r->lent = 0; return hr; }
        conv_run(r->of->c, flags & SILENT ? NULL : r->room, n, (float *)to);
        hr = r->real->lpVtbl->ReleaseBuffer(r->real, made, 0);
    } else {
        float none[MAX_CH];                                  /* (too few frames for one of Windows': kept) */
        conv_run(r->of->c, flags & SILENT ? NULL : r->room, n, none);
        hr = S_OK;
    }
    r->lent = 0;
    return hr;
}
static IAudioRenderClientVtbl render_vtbl = { re_qi, re_addref, re_release, re_get, re_put };

IUnknown *vx_audio_client(IMMDevice *d, IUnknown *real)
{
    client *o = get(sizeof(*o));
    IMMEndpoint *e = NULL;
    EDataFlow flow = eCapture;
    if (!o) return real;
    if (SUCCEEDED(d->lpVtbl->QueryInterface(d, &k_endpoint, (void **)&e))) { e->lpVtbl->GetDataFlow(e, &flow); e->lpVtbl->Release(e); }
    o->iface.lpVtbl = &client_vtbl; o->ref = 1; o->real = (IAudioClient *)real; o->playback = flow == eRender;
#if VX_OS >= 602
    if (FAILED(real->lpVtbl->QueryInterface(real, &k_client2, (void **)&o->real2))) o->real2 = NULL;
#endif
    return (IUnknown *)&o->iface;
}

/* IMMDevice::Activate, with the clients this Windows lacks */
HRESULT vx_audio_activate(IMMDevice *d, REFIID iid, DWORD ctx, PROPVARIANT *p, void **out)
{
    HRESULT hr = d->lpVtbl->Activate(d, iid, ctx, p, out), h;
    BOOL newer = iid && (IsEqualGUID(iid, &k_client2) || IsEqualGUID(iid, &k_client3));
    if (!out || !iid) return hr;
    if (hr == E_NOINTERFACE && newer) {
        VX_TRACE("IMMDevice: an IAudioClient2 or 3");
        *out = NULL;
        if (FAILED(h = d->lpVtbl->Activate(d, &k_client, ctx, p, out)) || !*out) return hr;
        *out = vx_audio_client(d, *out);
        if (((IAudioClient3 *)*out)->lpVtbl == &client_vtbl) return h;
        ((IUnknown *)*out)->lpVtbl->Release((IUnknown *)*out);                   /* (no memory for ours) */
        *out = NULL;
        return E_OUTOFMEMORY;
    }
#if VX_OS < 601
    if (SUCCEEDED(hr) && *out && IsEqualGUID(iid, &k_client)) *out = vx_audio_client(d, *out);
#endif
#if VX_OS >= 602
    /* (Windows 8's own knows no properties made for 8.1 and later: cl_properties) */
    if (SUCCEEDED(hr) && *out && IsEqualGUID(iid, &k_client2)) *out = vx_audio_client(d, *out);
#endif
    return hr;
}

/* ---- the way there: enumerator, collection, device ---- */
typedef struct { void *vtbl; LONG ref; IUnknown *real; const GUID *iid; } way;
static IMMDeviceVtbl device_vtbl;
static IMMDeviceCollectionVtbl collection_vtbl;
static IMMDeviceEnumeratorVtbl enumerator_vtbl;

static void *wrap(void *real, void *vtbl, const GUID *iid)
{
    way *w = real ? get(sizeof(*w)) : NULL;
    if (!w) return real;
    w->vtbl = vtbl; w->ref = 1; w->real = real; w->iid = iid;
    return w;
}
static HRESULT STDMETHODCALLTYPE w_qi(void *t, REFIID iid, void **out)
{
    way *w = t;
    if (!out) return E_POINTER;
    if (IsEqualGUID(iid, &k_unknown) || IsEqualGUID(iid, w->iid)) { InterlockedIncrement(&w->ref); *out = t; return S_OK; }
    return w->real->lpVtbl->QueryInterface(w->real, iid, out);
}
static ULONG STDMETHODCALLTYPE w_addref(void *t) { return (ULONG)InterlockedIncrement(&((way *)t)->ref); }
static ULONG STDMETHODCALLTYPE w_release(void *t)
{
    way *w = t;
    LONG r = InterlockedDecrement(&w->ref);
    if (!r) { w->real->lpVtbl->Release(w->real); put(w); }
    return (ULONG)r;
}
#define REAL(type) type *r = (type *)((way *)t)->real

static HRESULT STDMETHODCALLTYPE d_activate(IMMDevice *t, REFIID iid, DWORD ctx, PROPVARIANT *p, void **out)
{
    REAL(IMMDevice);
    return vx_audio_activate(r, iid, ctx, p, out);
}
static HRESULT STDMETHODCALLTYPE d_props(IMMDevice *t, DWORD a, IPropertyStore **s) { REAL(IMMDevice); return r->lpVtbl->OpenPropertyStore(r, a, s); }
static HRESULT STDMETHODCALLTYPE d_id(IMMDevice *t, LPWSTR *s) { REAL(IMMDevice); return r->lpVtbl->GetId(r, s); }
static HRESULT STDMETHODCALLTYPE d_state(IMMDevice *t, DWORD *s) { REAL(IMMDevice); return r->lpVtbl->GetState(r, s); }
static IMMDeviceVtbl device_vtbl = { (void *)w_qi, (void *)w_addref, (void *)w_release, d_activate, d_props, d_id, d_state };

static HRESULT made(HRESULT hr, IMMDevice **d)
{
    if (SUCCEEDED(hr) && d) *d = wrap(*d, &device_vtbl, &k_device);
    return hr;
}
static HRESULT STDMETHODCALLTYPE c_count(IMMDeviceCollection *t, UINT *n) { REAL(IMMDeviceCollection); return r->lpVtbl->GetCount(r, n); }
static HRESULT STDMETHODCALLTYPE c_item(IMMDeviceCollection *t, UINT i, IMMDevice **d) { REAL(IMMDeviceCollection); return made(r->lpVtbl->Item(r, i, d), d); }
static IMMDeviceCollectionVtbl collection_vtbl = { (void *)w_qi, (void *)w_addref, (void *)w_release, c_count, c_item };

static HRESULT STDMETHODCALLTYPE e_enum(IMMDeviceEnumerator *t, EDataFlow f, DWORD m, IMMDeviceCollection **c)
{
    REAL(IMMDeviceEnumerator);
    HRESULT hr = r->lpVtbl->EnumAudioEndpoints(r, f, m, c);
    if (SUCCEEDED(hr) && c) *c = wrap(*c, &collection_vtbl, &k_collection);
    return hr;
}
static HRESULT STDMETHODCALLTYPE e_default(IMMDeviceEnumerator *t, EDataFlow f, ERole o, IMMDevice **d) { REAL(IMMDeviceEnumerator); return made(r->lpVtbl->GetDefaultAudioEndpoint(r, f, o, d), d); }
static HRESULT STDMETHODCALLTYPE e_device(IMMDeviceEnumerator *t, LPCWSTR id, IMMDevice **d) { REAL(IMMDeviceEnumerator); return made(r->lpVtbl->GetDevice(r, id, d), d); }
static HRESULT STDMETHODCALLTYPE e_tell(IMMDeviceEnumerator *t, IMMNotificationClient *n) { REAL(IMMDeviceEnumerator); return r->lpVtbl->RegisterEndpointNotificationCallback(r, n); }
static HRESULT STDMETHODCALLTYPE e_untell(IMMDeviceEnumerator *t, IMMNotificationClient *n) { REAL(IMMDeviceEnumerator); return r->lpVtbl->UnregisterEndpointNotificationCallback(r, n); }
static IMMDeviceEnumeratorVtbl enumerator_vtbl = { (void *)w_qi, (void *)w_addref, (void *)w_release, e_enum, e_default, e_device, e_tell, e_untell };

static const GUID k_class = { 0xbcde0395, 0xe52f, 0x467c, { 0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e } };   /* MMDeviceEnumerator */
void vx_audio_made(REFCLSID clsid, REFIID iid, void **out)
{
    if (IsEqualGUID(clsid, &k_class) && iid && IsEqualGUID(iid, &k_enumerator)) *out = wrap(*out, &enumerator_vtbl, &k_enumerator);
}
BOOL vx_audio_class(REFCLSID clsid) { return IsEqualGUID(clsid, &k_class); }
