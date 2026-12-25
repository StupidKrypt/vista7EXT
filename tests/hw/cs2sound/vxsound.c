/* vxsound.c - does sound come out, the way a game with SDL3 makes it (Counter-Strike 2)?
 *
 *   vxsound info                     the sound devices, their formats, volume
 *   vxsound ways                     every way SDL3 asks WASAPI for a stream: is it taken, and does the
 *                                    device's own level meter move when a quiet tone is played?
 *   vxsound client3                  the stream as Spotify opens it (IAudioClient3, Windows 10), and what Microsoft's
 *                                    documentation says of IAudioClient2 and IAudioClient3
 *   vxsound sdl <SDL3.dll> <driver> [<rate>]  the same tone through SDL3 itself (driver: wasapi or directsound)
 *   vxsound watch <seconds>          only the device's level meter, once a second (another program plays)
 *
 * "watch" looks at the sound device only, never at the game. No C runtime. */
#include "../../../src/common/vx.h"
#include "../../../src/common/console.h"
#define COBJMACROS
#include <objbase.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <propidl.h>
#include <mmreg.h>

#define G(n, a, b, c, d0, d1, d2, d3, d4, d5, d6, d7) static const GUID n = { a, b, c, { d0, d1, d2, d3, d4, d5, d6, d7 } }
G(k_enum, 0xbcde0395, 0xe52f, 0x467c, 0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e);
G(k_ienum, 0xa95664d2, 0x9614, 0x4f35, 0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6);
G(k_client, 0x1cb9ad4c, 0xdbfa, 0x4c32, 0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2);
G(k_unk, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46);
G(k_client2, 0x726778cd, 0xf60a, 0x4eda, 0x82, 0xde, 0xe4, 0x76, 0x10, 0xcd, 0x78, 0xaa);
G(k_client3, 0x7ed4ee07, 0x8e67, 0x4cd4, 0x8c, 0x1a, 0x2b, 0x7a, 0x59, 0x87, 0xad, 0x42);
G(k_simple, 0x87ce5498, 0x68d6, 0x44e5, 0x92, 0x15, 0x6d, 0xa4, 0x7e, 0xf8, 0x83, 0xd8);
G(k_channels, 0x93014887, 0x242d, 0x4068, 0x8a, 0x15, 0xcf, 0x5e, 0x93, 0xb9, 0x0f, 0xe3);
G(k_render, 0xf294acfc, 0x3146, 0x4483, 0xa7, 0xbf, 0xad, 0xdc, 0xa7, 0xc2, 0x60, 0xe2);
G(k_volume, 0x5cdf2c82, 0x841e, 0x4546, 0x97, 0x22, 0x0c, 0xf7, 0x40, 0x78, 0x22, 0x9a);
G(k_meter, 0xc02216f6, 0x8c67, 0x4b5b, 0x9d, 0x00, 0xd0, 0x08, 0xe7, 0x3e, 0x00, 0x64);
static const PROPERTYKEY k_name = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };

/* (their own declarations: only the functions used, in their places) */
typedef struct meter { struct { HRESULT (WINAPI *qi)(struct meter *, REFIID, void **); ULONG (WINAPI *ref)(struct meter *); ULONG (WINAPI *rel)(struct meter *);
    HRESULT (WINAPI *peak)(struct meter *, float *); } *v; } meter;
typedef struct volume { struct { void *a[9]; HRESULT (WINAPI *scalar)(struct volume *, float *); void *b[5]; HRESULT (WINAPI *mute)(struct volume *, BOOL *); } *v; } volume;

static IMMDeviceEnumerator *g_en;
static IMMDevice *g_dev;
static meter *g_meter;

static HRESULT device(void)
{
    HRESULT hr = CoCreateInstance(&k_enum, NULL, CLSCTX_INPROC_SERVER, &k_ienum, (void **)&g_en);
    if (SUCCEEDED(hr)) hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(g_en, eRender, eConsole, &g_dev);
    if (SUCCEEDED(hr)) hr = IMMDevice_Activate(g_dev, &k_meter, CLSCTX_ALL, NULL, (void **)&g_meter);
    return hr;
}

static DWORD thousandths(float f) { return f <= 0 ? 0 : (DWORD)(f * 1000 + 0.5f); }

static DWORD level(void)
{
    float f = 0;
    return g_meter && SUCCEEDED(g_meter->v->peak(g_meter, &f)) ? thousandths(f) : 0;
}

static DWORD number(const WCHAR *p) { DWORD v = 0; while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0'); return v; }

static double sine(double x)              /* sin(2 pi x), x in [0,1) */
{
    double a, a2;
    if (x > 0.5) return -sine(x - 0.5);
    if (x > 0.25) x = 0.5 - x;
    a = x * 6.283185307179586; a2 = a * a;
    return a * (1 - a2 / 6 * (1 - a2 / 20 * (1 - a2 / 42 * (1 - a2 / 72))));
}

static void show(const WCHAR *what, const WAVEFORMATEX *f)
{
    con_print(L"  %s: tag %04x, %u channels, %u Hz, %u bits", what, f->wFormatTag, f->nChannels, f->nSamplesPerSec, f->wBitsPerSample);
    if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE) con_print(L", sub %08x, mask %x", ((const WAVEFORMATEXTENSIBLE *)f)->SubFormat.Data1, ((const WAVEFORMATEXTENSIBLE *)f)->dwChannelMask);
    con_write(L"\r\n");
}

static int info(void)
{
    IMMDeviceCollection *col;
    IMMDevice *d;
    WCHAR *def = NULL, *id;
    UINT n = 0, i;
    if (FAILED(IMMDeviceEnumerator_EnumAudioEndpoints(g_en, eRender, DEVICE_STATE_ACTIVE, &col))) return 1;
    IMMDevice_GetId(g_dev, &def);
    IMMDeviceCollection_GetCount(col, &n);
    for (i = 0; i < n; i++) {
        IPropertyStore *ps;
        IAudioClient *c;
        WAVEFORMATEX *f;
        volume *vol;
        PROPVARIANT v;
        if (FAILED(IMMDeviceCollection_Item(col, i, &d))) continue;
        id = NULL;
        IMMDevice_GetId(d, &id);
        vx_memset(&v, 0, sizeof(v));
        if (SUCCEEDED(IMMDevice_OpenPropertyStore(d, STGM_READ, &ps))) { IPropertyStore_GetValue(ps, &k_name, &v); IPropertyStore_Release(ps); }
        con_print(L"device: %s%s\r\n", v.vt == VT_LPWSTR ? v.pwszVal : L"?", id && def && !lstrcmpW(id, def) ? L"   (the default)" : L"");
        if (SUCCEEDED(IMMDevice_Activate(d, &k_client, CLSCTX_ALL, NULL, (void **)&c))) {
            REFERENCE_TIME a = 0, b = 0;
            if (SUCCEEDED(IAudioClient_GetMixFormat(c, &f))) { show(L"mix format", f); CoTaskMemFree(f); }
            IAudioClient_GetDevicePeriod(c, &a, &b);
            con_print(L"  period %u, at least %u (100 ns)\r\n", (DWORD)a, (DWORD)b);
            IAudioClient_Release(c);
        }
        if (SUCCEEDED(IMMDevice_Activate(d, &k_volume, CLSCTX_ALL, NULL, (void **)&vol))) {
            float f1 = 0;
            BOOL m = FALSE;
            vol->v->scalar(vol, &f1); vol->v->mute(vol, &m);
            con_print(L"  volume %u of 1000%s\r\n", thousandths(f1), m ? L", MUTED" : L"");
        }
    }
    return 0;
}

/* a stream as SDL3 opens it (SDL_wasapi.c, mgmtthrtask_PrepDevice), a tone for a second */
static BOOL way(const WCHAR *name, DWORD flags, DWORD rate)
{
    IAudioClient *c = NULL;
    IAudioRenderClient *r = NULL;
    WAVEFORMATEX *f = NULL;
    HANDLE ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    UINT32 size = 0, pad;
    DWORD t0, events = 0, late = 0, done = 0, most = 0, i, ch, l;
    double ph = 0;
    BYTE *b;
    const WCHAR *at = L"Activate";
    HRESULT hr = IMMDevice_Activate(g_dev, &k_client, CLSCTX_ALL, NULL, (void **)&c);
    if (SUCCEEDED(hr)) { at = L"GetMixFormat"; hr = IAudioClient_GetMixFormat(c, &f); }
    if (SUCCEEDED(hr)) {
        if (rate) { f->nSamplesPerSec = rate; f->nAvgBytesPerSec = rate * f->nBlockAlign; }
        at = L"Initialize"; hr = IAudioClient_Initialize(c, AUDCLNT_SHAREMODE_SHARED, flags, 0, 0, f, NULL);
    }
    if (SUCCEEDED(hr) && (flags & AUDCLNT_STREAMFLAGS_EVENTCALLBACK)) { at = L"SetEventHandle"; hr = IAudioClient_SetEventHandle(c, ev); }
    if (SUCCEEDED(hr)) { at = L"GetBufferSize"; hr = IAudioClient_GetBufferSize(c, &size); }
    if (SUCCEEDED(hr)) { at = L"GetService"; hr = IAudioClient_GetService(c, &k_render, (void **)&r); }
    if (SUCCEEDED(hr)) { at = L"Start"; hr = IAudioClient_Start(c); }
    if (SUCCEEDED(hr)) {
        at = L"playing";
        for (t0 = GetTickCount(); GetTickCount() - t0 < 1000 && SUCCEEDED(hr); ) {
            if (WaitForSingleObject(ev, flags & AUDCLNT_STREAMFLAGS_EVENTCALLBACK ? 200 : 5) == WAIT_OBJECT_0) events++; else late++;
            if (FAILED(hr = IAudioClient_GetCurrentPadding(c, &pad))) break;
            if (pad < size) {
                if (FAILED(hr = IAudioRenderClient_GetBuffer(r, size - pad, &b))) break;
                for (i = 0; i < size - pad; i++) {
                    float s = (float)(0.05 * sine(ph));
                    ph += 440.0 / f->nSamplesPerSec; if (ph >= 1) ph -= 1;
                    for (ch = 0; ch < f->nChannels; ch++) if (f->wBitsPerSample == 32) ((float *)b)[i * f->nChannels + ch] = s; else ((short *)b)[i * f->nChannels + ch] = (short)(s * 32767);
                }
                hr = IAudioRenderClient_ReleaseBuffer(r, size - pad, 0);
                done += size - pad;
            }
            if ((l = level()) > most) most = l;
        }
    }
    if (FAILED(hr)) con_print(L"  FAIL %s: %s 0x%08X\r\n", name, at, hr);
    else con_print(L"  %s %s: %u Hz, buffer %u, %u events (%u waits without), %u frames taken, level %u of 1000\r\n", most > 5 ? L"ok  " : L"FAIL", name, f->nSamplesPerSec, size, events, late, done, most);
    if (c) { IAudioClient_Stop(c); if (r) IAudioRenderClient_Release(r); IAudioClient_Release(c); }
    if (f) CoTaskMemFree(f);
    CloseHandle(ev);
    Sleep(300);
    return SUCCEEDED(hr) && most > 5;
}

static int ways(void)
{
    static const DWORD rates[] = { 44100, 48000, 22050, 96000 };
    const DWORD ev = AUDCLNT_STREAMFLAGS_EVENTCALLBACK, conv = 0x80000000u /* AUTOCONVERTPCM */ | 0x08000000u /* SRC_DEFAULT_QUALITY */;
    WCHAR n[80];
    int bad = 0, i;
    bad += !way(L"its own rate, no events", 0, 0);
    bad += !way(L"its own rate, events (SDL3 when the rates are the same)", ev, 0);
    for (i = 0; i < 4; i++) {
        wsprintfW(n, L"%u Hz, events, Windows converts (SDL3 when they differ)", rates[i]);
        bad += !way(n, ev | conv, rates[i]);
    }
    con_print(L"ways: %d failed\r\n", bad);
    return bad;
}

/* ---- IAudioClient3 ---- */
static int g_bad;
static void check(BOOL ok, const WCHAR *what, HRESULT hr)
{
    con_print(L"  %s client3: %s (0x%08X)\r\n", ok ? L"ok  " : L"FAIL", what, hr);
    if (!ok) g_bad++;
}

/* a tone for a second on a stream that is open; how loud the device got */
static DWORD tone(IAudioClient3 *c, const WAVEFORMATEX *f, HRESULT *res)
{
    IAudioRenderClient *r = NULL;
    HANDLE ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    UINT32 size = 0, pad, i, ch;
    DWORD t0, most = 0, l;
    double ph = 0;
    BYTE *b;
    HRESULT hr = IAudioClient3_SetEventHandle(c, ev);
    if (SUCCEEDED(hr)) hr = IAudioClient3_GetBufferSize(c, &size);
    if (SUCCEEDED(hr)) hr = IAudioClient3_GetService(c, &k_render, (void **)&r);
    if (SUCCEEDED(hr)) hr = IAudioClient3_Start(c);
    for (t0 = GetTickCount(); GetTickCount() - t0 < 1000 && SUCCEEDED(hr); ) {
        WaitForSingleObject(ev, 200);
        if (FAILED(hr = IAudioClient3_GetCurrentPadding(c, &pad))) break;
        if (pad < size && SUCCEEDED(hr = IAudioRenderClient_GetBuffer(r, size - pad, &b))) {
            for (i = 0; i < size - pad; i++) {
                float s = (float)(0.05 * sine(ph));
                ph += 440.0 / f->nSamplesPerSec; if (ph >= 1) ph -= 1;
                for (ch = 0; ch < f->nChannels; ch++) ((float *)b)[i * f->nChannels + ch] = s;
            }
            hr = IAudioRenderClient_ReleaseBuffer(r, size - pad, 0);
        }
        if ((l = level()) > most) most = l;
    }
    IAudioClient3_Stop(c);
    if (r) IAudioRenderClient_Release(r);
    CloseHandle(ev);
    Sleep(300);
    *res = hr;
    return most;
}

static int client3(void)
{
    IAudioClient3 *c = NULL, *c2 = NULL;
    IAudioClient *old = NULL;
    IUnknown *u = NULL, *u2 = NULL;
    WAVEFORMATEX *f = NULL, *cur = NULL, bad;
    REFERENCE_TIME def = 0, least = 0, lo = 0, hi = 0;
    UINT32 d = 0, fu = 0, mi = 0, ma = 0, n = 0;
    AudioClientProperties p = { sizeof(p), FALSE, AudioCategory_Other };
    BOOL off = 2;
    DWORD l, ev = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
    HRESULT hr = IMMDevice_Activate(g_dev, &k_client3, CLSCTX_ALL, NULL, (void **)&c);
    check(SUCCEEDED(hr) && c, L"the device gives it", hr);
    if (FAILED(hr) || !c) return g_bad;
    /* Spotify: the mix format, the device's period as both lengths */
    hr = IAudioClient3_GetMixFormat(c, &f); check(SUCCEEDED(hr), L"GetMixFormat", hr);
    if (FAILED(hr)) return g_bad;
    hr = IAudioClient3_IsFormatSupported(c, AUDCLNT_SHAREMODE_SHARED, f, &cur); check(hr == S_OK, L"the mix format is supported", hr);
    hr = IAudioClient3_GetDevicePeriod(c, &def, &least);
    check(SUCCEEDED(hr) && def > 0, L"GetDevicePeriod", hr);
    /* asked before the stream is open */
    hr = IAudioClient3_GetSharedModeEnginePeriod(c, f, &d, &fu, &mi, &ma);
    check(hr == S_OK && fu && mi && mi <= d && d <= ma && !(d % fu) && !(mi % fu), L"GetSharedModeEnginePeriod: periods that fit together", hr);
    con_print(L"  info periods in frames: %u, in steps of %u, %u to %u; the device's %u us\r\n", d, fu, mi, ma, (DWORD)def / 10);
    { DWORD want = (DWORD)MulDiv((int)def, f->nSamplesPerSec, 10000000); check(d + 16 >= want && d <= want + 16, L"... the usual one is the device's", 0); }
    check(IAudioClient3_GetSharedModeEnginePeriod(c, NULL, &d, &fu, &mi, &ma) == E_POINTER, L"... no format: E_POINTER", 0);
    bad = *f; bad.wFormatTag = 0x7777; bad.cbSize = 0;
    hr = IAudioClient3_GetSharedModeEnginePeriod(c, &bad, &d, &fu, &mi, &ma); check(FAILED(hr), L"... a format nobody knows is refused", hr);
    IAudioClient3_GetSharedModeEnginePeriod(c, f, &d, &fu, &mi, &ma);
    cur = NULL;
    hr = IAudioClient3_GetCurrentSharedModeEnginePeriod(c, &cur, &n);
    check(hr == S_OK && cur && cur->nSamplesPerSec == f->nSamplesPerSec && n >= mi && n <= ma, L"GetCurrentSharedModeEnginePeriod", hr);
    if (cur) CoTaskMemFree(cur);
    hr = IAudioClient3_IsOffloadCapable(c, AudioCategory_Other, &off); check(hr == S_OK && (off == FALSE || off == TRUE), L"IsOffloadCapable", hr);
    hr = IAudioClient3_SetClientProperties(c, &p); check(hr == S_OK, L"SetClientProperties", hr);
    check(FAILED(IAudioClient3_SetClientProperties(c, NULL)), L"... without any is refused", 0);
    hr = IAudioClient3_GetBufferSizeLimits(c, f, TRUE, &lo, &hi); con_print(L"  info GetBufferSizeLimits: 0x%08X\r\n", hr);
    /* COM's rules: one identity, each interface leads to the others */
    hr = IAudioClient3_QueryInterface(c, &k_client, (void **)&old); check(hr == S_OK && old, L"it is an IAudioClient too", hr);
    if (old) {
        IAudioClient_QueryInterface(old, &k_unk, (void **)&u); IAudioClient3_QueryInterface(c, &k_unk, (void **)&u2);
        check(u && u == u2, L"... the same object", 0);
        if (u) IUnknown_Release(u);
        if (u2) IUnknown_Release(u2);
        IAudioClient_Release(old);
    }
    hr = IAudioClient3_QueryInterface(c, &k_client2, (void **)&c2); check(hr == S_OK && c2, L"it is an IAudioClient2 too", hr);
    if (c2) IAudioClient3_Release(c2);
    hr = IAudioClient3_Initialize(c, AUDCLNT_SHAREMODE_SHARED, ev, def, def, f, NULL);
    check(hr == S_OK, L"Initialize as Spotify does (the device's period given for a shared stream)", hr);
    if (SUCCEEDED(hr)) {
        void *s = NULL;
        l = tone(c, f, &hr); check(SUCCEEDED(hr) && l > 5, L"... and it is heard", hr);
        hr = IAudioClient3_GetService(c, &k_simple, &s); check(hr == S_OK, L"ISimpleAudioVolume", hr); if (s) IUnknown_Release((IUnknown *)s);
        s = NULL;
        hr = IAudioClient3_GetService(c, &k_channels, &s); check(hr == S_OK, L"IAudioStreamVolume", hr); if (s) IUnknown_Release((IUnknown *)s);
        hr = IAudioClient3_InitializeSharedAudioStream(c, ev, d, f, NULL); check(hr == (HRESULT)0x88890002, L"open already: AUDCLNT_E_ALREADY_INITIALIZED", hr);
    }
    IAudioClient3_Release(c);
    /* the low latency way */
    c = NULL;
    hr = IMMDevice_Activate(g_dev, &k_client3, CLSCTX_ALL, NULL, (void **)&c);
    if (SUCCEEDED(hr)) {
        hr = IAudioClient3_InitializeSharedAudioStream(c, ev, ma + fu, f, NULL); check(hr == (HRESULT)0x88890020, L"a period too long: AUDCLNT_E_INVALID_DEVICE_PERIOD", hr);
        hr = IAudioClient3_InitializeSharedAudioStream(c, ev, d, NULL, NULL); check(hr == E_POINTER, L"no format: E_POINTER", hr);
        hr = IAudioClient3_InitializeSharedAudioStream(c, ev, mi, f, NULL); check(hr == S_OK, L"InitializeSharedAudioStream with the shortest period", hr);
        if (SUCCEEDED(hr)) { l = tone(c, f, &hr); check(SUCCEEDED(hr) && l > 5, L"... and it is heard", hr); }
        IAudioClient3_Release(c);
    }
    /* Windows 8's alone */
    c = NULL;
    hr = IMMDevice_Activate(g_dev, &k_client2, CLSCTX_ALL, NULL, (void **)&c);
    check(hr == S_OK && c, L"the device gives an IAudioClient2", hr);
    if (c) { hr = ((IAudioClient2 *)c)->lpVtbl->SetClientProperties((IAudioClient2 *)c, &p); check(hr == S_OK, L"... SetClientProperties", hr); IAudioClient3_Release(c); }
    CoTaskMemFree(f);
    con_print(L"client3: %d failed\r\n", g_bad);
    return g_bad;
}

typedef struct { int format, channels, freq; } spec;
static int sdl(const WCHAR *dll, const WCHAR *driver, DWORD rate)
{
    HMODULE m = LoadLibraryExW(dll, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    static float buf[96000 / 10 * 2];
    char name[32];
    spec s = { 0x8120, 2, rate };
    void *st;
    double ph = 0;
    DWORD t0, most = 0, l, i;
    int left = -1;
    const char *drv;
#define F(ret, n, args) ret (*n) args = (void *)GetProcAddress(m, #n)
    if (!m) { con_print(L"  FAIL %s cannot be loaded (error %u)\r\n", dll, GetLastError()); return 1; }
    {
        F(BYTE, SDL_SetHint, (const char *, const char *)); F(BYTE, SDL_Init, (DWORD)); F(const char *, SDL_GetError, (void)); F(const char *, SDL_GetCurrentAudioDriver, (void));
        F(void *, SDL_OpenAudioDeviceStream, (DWORD, const spec *, void *, void *)); F(BYTE, SDL_ResumeAudioStreamDevice, (void *)); F(BYTE, SDL_PutAudioStreamData, (void *, const void *, int));
        F(int, SDL_GetAudioStreamQueued, (void *)); F(void, SDL_DestroyAudioStream, (void *)); F(void, SDL_Quit, (void)); F(DWORD, SDL_GetAudioStreamDevice, (void *));
        F(BYTE, SDL_GetAudioDeviceFormat, (DWORD, spec *, int *));
        if (!SDL_Init || !SDL_OpenAudioDeviceStream) { con_write(L"  FAIL not an SDL3\r\n"); return 1; }
        WideCharToMultiByte(CP_ACP, 0, driver, -1, name, sizeof(name), NULL, NULL);
        SDL_SetHint("SDL_AUDIO_DRIVER", name);
        if (!SDL_Init(0x10)) { con_print(L"  FAIL SDL3 %s: SDL_Init: %S\r\n", driver, SDL_GetError()); return 1; }
        drv = SDL_GetCurrentAudioDriver();
        if (!(st = SDL_OpenAudioDeviceStream(0xFFFFFFFFu, &s, NULL, NULL))) { con_print(L"  FAIL SDL3 %s, asked for %u Hz: open: %S\r\n", driver, rate, SDL_GetError()); SDL_Quit(); return 1; }
        {
            spec d = { 0 };
            int fr = 0;
            SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(st), &d, &fr);
            con_print(L"  SDL3 %S: format %04x, %d channels, %d Hz, %d frames at a time\r\n", drv, d.format, d.channels, d.freq, fr);
        }
        if (rate > 96000) rate = 96000;
        for (i = 0; i < rate / 10 * 2; i += 2) { buf[i] = buf[i + 1] = (float)(0.05 * sine(ph)); ph += 440.0 / rate; if (ph >= 1) ph -= 1; }
        for (i = 0; i < 15; i++) SDL_PutAudioStreamData(st, buf, rate / 10 * 2 * sizeof(float));
        SDL_ResumeAudioStreamDevice(st);
        for (t0 = GetTickCount(); GetTickCount() - t0 < 2500 && (left = SDL_GetAudioStreamQueued(st)) > 0; Sleep(5)) if ((l = level()) > most) most = l;
        con_print(L"  %s SDL3 %s, asked for %u Hz: %u ms, %d bytes not played, level %u of 1000\r\n", most > 5 && left <= 0 ? L"ok  " : L"FAIL", driver, rate, GetTickCount() - t0, left, most);
        SDL_DestroyAudioStream(st);
        SDL_Quit();
    }
    return !(most > 5 && left <= 0);
}

static int watch(DWORD s)
{
    DWORD i, k, l, most, loud = 0;
    SYSTEMTIME t;
    for (i = 0; i < s; i++) {
        for (most = 0, k = 0; k < 20; k++, Sleep(50)) if ((l = level()) > most) most = l;
        if (most > 1) loud++;
        GetLocalTime(&t);
        con_print(L"%02u:%02u:%02u  level %u\r\n", t.wHour, t.wMinute, t.wSecond, most);
    }
    con_print(L"seconds with sound: %u of %u\r\n", loud, s);
    return 0;
}


int wmain(int argc, WCHAR **argv)
{
    HRESULT hr;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (argc > 2 && !vx_wcsicmp(argv[1], L"wait")) {
        DWORD t0 = GetTickCount(), s = number(argv[2]);
        while (FAILED(hr = device()) && GetTickCount() - t0 < s * 1000) Sleep(500);
    } else hr = device();
    if (FAILED(hr)) { con_print(L"FAIL no sound device: 0x%08X\r\n", hr); return 9; }
    if (argc > 1 && !vx_wcsicmp(argv[1], L"wait")) return 0;
    if (argc > 1 && !vx_wcsicmp(argv[1], L"info")) return info();
    if (argc > 1 && !vx_wcsicmp(argv[1], L"ways")) return ways();
    if (argc > 1 && !vx_wcsicmp(argv[1], L"client3")) return client3();
    if (argc > 3 && !vx_wcsicmp(argv[1], L"sdl")) return sdl(argv[2], argv[3], argc > 4 ? number(argv[4]) : 48000);
    if (argc > 2 && !vx_wcsicmp(argv[1], L"watch")) return watch(number(argv[2]));
    con_write(L"vxsound info | ways | sdl <SDL3.dll> <driver> [<rate>] | watch <seconds> | wait <seconds>\r\n");
    return 2;
}
