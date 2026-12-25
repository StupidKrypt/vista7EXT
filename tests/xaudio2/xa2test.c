/* xa2vx.dll (XAudio2 2.8/2.9) on a sound card that is not there: this program registers its own
 * MMDeviceEnumerator, whose "device" writes into memory. Nothing is ever heard. The test moves the
 * device's clock itself (advance), so what comes out is the same on every run. */
#define INITGUID
#define COBJMACROS
#include <windows.h>
#include <objbase.h>
#include <mmreg.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <xaudio2.h>
#include <xaudio2fx.h>
#include <xapo.h>
#include <x3daudio.h>
/* xaudio2fx.h's settings of the reverb: 2.9's, and 2.8's without SideDelay */
#pragma pack(push, 1)
typedef struct { float WetDryMix; UINT32 ReflectionsDelay; BYTE ReverbDelay, RearDelay, SideDelay, PositionLeft, PositionRight, PositionMatrixLeft, PositionMatrixRight,
    EarlyDiffusion, LateDiffusion, LowEQGain, LowEQCutoff, HighEQGain, HighEQCutoff; float RoomFilterFreq, RoomFilterMain, RoomFilterHF, ReflectionsGain, ReverbGain,
    DecayTime, Density, RoomSize; BOOL DisableLateField; } reverb29;
typedef struct { float WetDryMix; UINT32 ReflectionsDelay; BYTE ReverbDelay, RearDelay, PositionLeft, PositionRight, PositionMatrixLeft, PositionMatrixRight,
    EarlyDiffusion, LateDiffusion, LowEQGain, LowEQCutoff, HighEQGain, HighEQCutoff; float RoomFilterFreq, RoomFilterMain, RoomFilterHF, ReflectionsGain, ReverbGain,
    DecayTime, Density, RoomSize; BOOL DisableLateField; } reverb28;
typedef struct { float *pPeakLevels, *pRMSLevels; UINT32 ChannelCount; } levels;          /* XAUDIO2FX_VOLUMEMETER_LEVELS */
#pragma pack(pop)
extern int __cdecl printf(const char *, ...);
extern double __cdecl sin(double);
extern double __cdecl fabs(double);
int _fltused = 0;
static int bad;
static void ck(BOOL ok, const char *what) { printf("%s: %s\n", ok ? "ok" : "FAIL", what); if (!ok) bad++; }
static void ckhr(HRESULT hr, HRESULT want, const char *what) { ck(hr == want, what); if (hr != want) printf("   got %08lx\n", (unsigned long)hr); }

/* ---- the fake device ---------------------------------------------------------- */
static WAVEFORMATEXTENSIBLE mix;
#define ROOM 1920
#define MAXREC (48000 * 8)
static BYTE rec[MAXREC * 8 * 4];                    /* what was "played" */
static LONG nrec, used;
static BYTE hold[ROOM * 64];
static HANDLE ev, done;
static LONG live, activated;                        /* objects not given back; streams opened */
static HRESULT fail_find, fail_padding;
static WCHAR asked[256];
static int started;

static ULONG WINAPI add1(void *p) { return InterlockedIncrement(&live); }
static ULONG WINAPI rel1(void *p) { return InterlockedDecrement(&live); }
static HRESULT WINAPI qi1(void *p, REFIID i, void **o) { *o = p; add1(p); return S_OK; }
static HRESULT WINAPI nope(void) { return E_NOTIMPL; }

static HRESULT WINAPI r_get(void *p, UINT32 n, BYTE **o) { if (used + (LONG)n > ROOM) return AUDCLNT_E_BUFFER_TOO_LARGE; *o = hold; return S_OK; }
static HRESULT WINAPI r_put(void *p, UINT32 n, DWORD f)
{
    LONG at = nrec, fr = mix.Format.nBlockAlign;
    if (at + (LONG)n <= MAXREC) { memcpy(rec + at * fr, hold, n * fr); nrec += n; }
    used += n;
    SetEvent(done);
    return S_OK;
}
static void *rvt[] = { qi1, add1, rel1, r_get, r_put }, *render = rvt;

static HRESULT WINAPI c_init(void *p, AUDCLNT_SHAREMODE m, DWORD fl, REFERENCE_TIME d, REFERENCE_TIME per, const WAVEFORMATEX *f, const GUID *g)
{
    if (m != AUDCLNT_SHAREMODE_SHARED || (fl & ~AUDCLNT_STREAMFLAGS_EVENTCALLBACK) || per) return E_INVALIDARG;     /* what Vista takes */
    if (f->nChannels != mix.Format.nChannels || f->nSamplesPerSec != mix.Format.nSamplesPerSec || f->wBitsPerSample != mix.Format.wBitsPerSample) return AUDCLNT_E_UNSUPPORTED_FORMAT;
    used = 0;
    InterlockedIncrement(&activated);
    return S_OK;
}
static HRESULT WINAPI c_size(void *p, UINT32 *n) { *n = ROOM; return S_OK; }
static HRESULT WINAPI c_pad(void *p, UINT32 *n) { *n = used; return fail_padding; }
static HRESULT WINAPI c_mix(void *p, WAVEFORMATEX **f) { *f = CoTaskMemAlloc(sizeof(mix)); memcpy(*f, &mix, sizeof(mix)); return S_OK; }
static HRESULT WINAPI c_start(void *p) { started = 1; return S_OK; }
static HRESULT WINAPI c_stop(void *p) { started = 0; return S_OK; }
static HRESULT WINAPI c_event(void *p, HANDLE h) { ev = h; return S_OK; }
static HRESULT WINAPI c_serv(void *p, REFIID i, void **o) { *o = &render; add1(0); return S_OK; }
static void *cvt[] = { qi1, add1, rel1, c_init, c_size, nope, c_pad, nope, c_mix, nope, c_start, c_stop, nope, c_event, c_serv }, *client = cvt;

static HRESULT WINAPI d_act(void *p, REFIID i, DWORD c, PROPVARIANT *v, void **o) { *o = &client; add1(0); return S_OK; }
static void *dvt[] = { qi1, add1, rel1, d_act, nope, nope, nope }, *dev = dvt;

static HRESULT WINAPI e_def(void *p, EDataFlow f, ERole r, IMMDevice **o) { *o = NULL; if (fail_find) return fail_find; asked[0] = 0; *o = (IMMDevice *)&dev; add1(0); return S_OK; }
static HRESULT WINAPI e_get(void *p, const WCHAR *id, IMMDevice **o) { *o = NULL; if (fail_find) return fail_find; lstrcpynW(asked, id, 256); *o = (IMMDevice *)&dev; add1(0); return S_OK; }
static void *evt[] = { qi1, add1, rel1, nope, e_def, e_get, nope, nope }, *enumr = evt;
static HRESULT WINAPI f_make(void *p, IUnknown *u, REFIID i, void **o) { *o = &enumr; add1(0); return S_OK; }
static HRESULT WINAPI f_qi(void *p, REFIID i, void **o) { *o = p; return S_OK; }
static ULONG WINAPI f_ref(void *p) { return 2; }
static void *fvt[] = { f_qi, f_ref, f_ref, f_make, nope }, *factory = fvt;

static void set_mix(UINT32 rate, UINT32 ch, UINT32 mask, BOOL flt)
{
    memset(&mix, 0, sizeof(mix));
    mix.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    mix.Format.nChannels = ch;
    mix.Format.nSamplesPerSec = rate;
    mix.Format.wBitsPerSample = flt ? 32 : 16;
    mix.Format.nBlockAlign = ch * mix.Format.wBitsPerSample / 8;
    mix.Format.nAvgBytesPerSec = rate * mix.Format.nBlockAlign;
    mix.Format.cbSize = 22;
    mix.Samples.wValidBitsPerSample = mix.Format.wBitsPerSample;
    mix.dwChannelMask = mask;
    mix.SubFormat = flt ? KSDATAFORMAT_SUBTYPE_IEEE_FLOAT : KSDATAFORMAT_SUBTYPE_PCM;
}
/* n more frames are played; FALSE: nobody made any */
static BOOL advance(LONG n)
{
    while (n > 0) {
        LONG k = n > 480 ? 480 : n;
        ResetEvent(done);
        used -= k;
        SetEvent(ev);
        if (WaitForSingleObject(done, 5000)) return FALSE;
        n -= k;
    }
    return TRUE;
}
static float at(LONG f, UINT32 c) { return mix.Format.wBitsPerSample == 32 ? ((float *)rec)[f * mix.Format.nChannels + c] : ((SHORT *)rec)[f * mix.Format.nChannels + c] / 32768.0f; }
static BOOL near_(double a, double b, double e) { return fabs(a - b) <= e; }
/* upward zero crossings from frame a to b of a channel, and the peak */
static int waves(LONG a, LONG b, UINT32 c) { int n = 0; for (; a + 1 < b; a++) if (at(a, c) < 0 && at(a + 1, c) >= 0) n++; return n; }
static double peak(LONG a, LONG b, UINT32 c) { double m = 0; for (; a < b; a++) if (fabs(at(a, c)) > m) m = fabs(at(a, c)); return m; }

/* ---- the program's callbacks ------------------------------------------------------- */
static LONG n_bstart, n_bend, n_loop, n_stream, n_pstart, n_pend, n_need, n_eng, n_engend, n_crit;
static void *lastctx; static HRESULT critical;
static void WINAPI vc_ps(void *t, UINT32 n) { n_pstart++; n_need = n; }
static void WINAPI vc_pe(void *t) { n_pend++; }
static void WINAPI vc_se(void *t) { n_stream++; }
static void WINAPI vc_bs(void *t, void *c) { n_bstart++; lastctx = c; }
static void WINAPI vc_be(void *t, void *c) { n_bend++; lastctx = c; }
static void WINAPI vc_le(void *t, void *c) { n_loop++; }
static void WINAPI vc_er(void *t, void *c, HRESULT h) { }
static void *vcvt[] = { vc_ps, vc_pe, vc_se, vc_bs, vc_be, vc_le, vc_er }, *vcb = vcvt;
static void WINAPI ec_s(void *t) { n_eng++; }
static void WINAPI ec_e(void *t) { n_engend++; }
static void WINAPI ec_c(void *t, HRESULT h) { n_crit++; critical = h; }
static void *ecbvt[] = { ec_s, ec_e, ec_c }, *ecb = ecbvt;

/* ---- an effect of the program's own: twice as loud --------------------------------- */
static LONG x_refs = 1, x_locked, x_calls, x_params; static float x_gain = 2;
static HRESULT WINAPI x_qi(void *t, REFIID i, void **o);
static ULONG WINAPI x_add(void *t) { return InterlockedIncrement(&x_refs); }
static ULONG WINAPI x_rel(void *t) { return InterlockedDecrement(&x_refs); }
static HRESULT WINAPI x_props(void *t, XAPO_REGISTRATION_PROPERTIES **p)
{
    *p = CoTaskMemAlloc(sizeof(**p)); memset(*p, 0, sizeof(**p));
    (*p)->Flags = 0x1f;                              /* in place, and all things equal */
    (*p)->MinInputBufferCount = (*p)->MaxInputBufferCount = (*p)->MinOutputBufferCount = (*p)->MaxOutputBufferCount = 1;
    return S_OK;
}
static HRESULT WINAPI x_ok(void *t, const WAVEFORMATEX *a, const WAVEFORMATEX *b, WAVEFORMATEX **s) { return S_OK; }
static HRESULT WINAPI x_init(void *t, const void *d, UINT32 n) { return S_OK; }
static void WINAPI x_reset(void *t) { }
static UINT32 x_ch;
static HRESULT WINAPI x_lock(void *t, UINT32 a, const XAPO_LOCKFORPROCESS_BUFFER_PARAMETERS *i, UINT32 b, const XAPO_LOCKFORPROCESS_BUFFER_PARAMETERS *o)
{ x_locked++; x_ch = i->pFormat->nChannels; return S_OK; }
static void WINAPI x_unlock(void *t) { x_locked--; }
static void WINAPI x_process(void *t, UINT32 a, const XAPO_PROCESS_BUFFER_PARAMETERS *i, UINT32 b, XAPO_PROCESS_BUFFER_PARAMETERS *o, BOOL on)
{
    UINT32 k;
    x_calls++;
    if (on) for (k = 0; k < i->ValidFrameCount * x_ch; k++) ((float *)o->pBuffer)[k] = ((float *)i->pBuffer)[k] * x_gain;
    o->ValidFrameCount = i->ValidFrameCount; o->BufferFlags = i->BufferFlags;
}
static UINT32 WINAPI x_frames(void *t, UINT32 n) { return n; }
static void *xvt[] = { x_qi, x_add, x_rel, x_props, x_ok, x_ok, x_init, x_reset, x_lock, x_unlock, x_process, x_frames, x_frames }, *myfx = xvt;
static void WINAPI x_set(void *t, const void *d, UINT32 n) { x_params++; if (n == 4) x_gain = *(const float *)d; }
static void WINAPI x_get(void *t, void *d, UINT32 n) { if (n == 4) *(float *)d = x_gain; }
static void *xpvt[] = { x_qi, x_add, x_rel, x_set, x_get }, *myparams = xpvt;
static HRESULT WINAPI x_qi(void *t, REFIID i, void **o)
{
    *o = IsEqualGUID(i, &IID_IUnknown) || IsEqualGUID(i, &IID_IXAPO) ? (void *)&myfx : IsEqualGUID(i, &IID_IXAPOParameters) ? (void *)&myparams : NULL;
    if (!*o) return E_NOINTERFACE;
    x_add(t);
    return S_OK;
}

/* ---- sounds ------------------------------------------------------------------------- */
static WAVEFORMATEX pcm(UINT32 rate, WORD ch, WORD bits)
{
    WAVEFORMATEX f = { WAVE_FORMAT_PCM, ch, rate, rate * ch * bits / 8, ch * bits / 8, bits, 0 };
    return f;
}
static SHORT tone[48000], flat[48000];
static void make_tone(UINT32 rate, double hz) { int i; for (i = 0; i < 48000; i++) tone[i] = (SHORT)(16384 * sin(6.283185307179586 * hz * i / rate)); }

static HRESULT (WINAPI *Create)(IXAudio2 **, UINT32, UINT32);
static HRESULT (WINAPI *Reverb)(IUnknown **);
static HRESULT (WINAPI *Meter)(IUnknown **);
static HRESULT (__cdecl *CreateFX_)(REFCLSID, IUnknown **, const void *, UINT32);
static HRESULT (__cdecl *X3DInit)(UINT32, float, BYTE *);
static void (__cdecl *X3DCalc)(const BYTE *, const X3DAUDIO_LISTENER *, const X3DAUDIO_EMITTER *, UINT32, X3DAUDIO_DSP_SETTINGS *);

static IXAudio2 *xa; static IXAudio2MasteringVoice *mv;
static BOOL open_(UINT32 ch, UINT32 rate, const WCHAR *id)
{
    HRESULT hr;
    nrec = 0; xa = NULL; mv = NULL;
    if (FAILED(hr = Create(&xa, 0, XAUDIO2_DEFAULT_PROCESSOR))) { ckhr(hr, S_OK, "XAudio2Create"); return FALSE; }
    hr = IXAudio2_CreateMasteringVoice(xa, &mv, ch, rate, 0, id, NULL, AudioCategory_GameEffects);
    if (hr) { ckhr(hr, S_OK, "CreateMasteringVoice"); IXAudio2_Release(xa); return FALSE; }
    WaitForSingleObject(done, 5000);                 /* the device's first fill */
    return TRUE;
}
static void close_(const char *what)
{
    char b[100];
    ULONG r;
    IXAudio2MasteringVoice_DestroyVoice(mv);
    r = IXAudio2_Release(xa);
    wsprintfA(b, "%s: everything is given back, the device stopped", what);
    ck(!r && !live && !started, b);
    if (r || live) printf("   %lu, %ld\n", (unsigned long)r, live);
}
static IXAudio2SourceVoice *play(const WAVEFORMATEX *f, const void *d, UINT32 n, UINT32 loops, const XAUDIO2_VOICE_SENDS *s, const XAUDIO2_EFFECT_CHAIN *c)
{
    IXAudio2SourceVoice *v = NULL;
    XAUDIO2_BUFFER b;
    HRESULT hr = IXAudio2_CreateSourceVoice(xa, &v, f, 0, 2.0f, (IXAudio2VoiceCallback *)&vcb, s, c);
    if (hr) { ckhr(hr, S_OK, "CreateSourceVoice"); return NULL; }
    memset(&b, 0, sizeof(b));
    b.Flags = XAUDIO2_END_OF_STREAM; b.AudioBytes = n; b.pAudioData = d; b.LoopCount = loops; b.pContext = &tone;
    if ((hr = IXAudio2SourceVoice_SubmitSourceBuffer(v, &b, NULL))) ckhr(hr, S_OK, "SubmitSourceBuffer");
    if ((hr = IXAudio2SourceVoice_Start(v, 0, XAUDIO2_COMMIT_NOW))) ckhr(hr, S_OK, "Start");
    return v;
}

static void formats(void)
{
    static const struct { UINT32 mch, mrate, drate, dch, mask; BOOL flt; const char *what; } t[] = {
        { 0, 0, 48000, 2, 3, TRUE, "stereo 48 kHz" }, { 0, 0, 44100, 2, 3, TRUE, "stereo 44.1 kHz" }, { 2, 44100, 48000, 2, 3, TRUE, "44.1 kHz on a 48 kHz device" },
        { 1, 48000, 48000, 2, 3, TRUE, "mono on a stereo device" }, { 6, 48000, 48000, 2, 3, TRUE, "5.1 on a stereo device" }, { 2, 48000, 48000, 6, 0x3f, TRUE, "stereo on a 5.1 device" },
        { 0, 0, 48000, 2, 3, FALSE, "a 16-bit device" }, { 2, 22050, 96000, 2, 3, TRUE, "22 kHz on a 96 kHz device" }, { 2, 48000, 48000, 1, 4, TRUE, "stereo on a mono device" },
    };
    int i;
    for (i = 0; i < (int)(sizeof(t) / sizeof(*t)); i++) {
        WAVEFORMATEX f = pcm(24000, 1, 16);
        IXAudio2SourceVoice *v;
        XAUDIO2_VOICE_DETAILS d;
        LONG a, n;
        char b[120];
        double p;
        set_mix(t[i].drate, t[i].dch, t[i].mask, t[i].flt);
        make_tone(24000, 440);
        if (!open_(t[i].mch, t[i].mrate, NULL)) continue;
        IXAudio2MasteringVoice_GetVoiceDetails(mv, &d);
        wsprintfA(b, "%s: the mastering voice is as asked", t[i].what);
        ck(d.InputChannels == (t[i].mch ? t[i].mch : t[i].dch) && d.InputSampleRate == (t[i].mrate ? t[i].mrate : t[i].drate), b);
        v = play(&f, tone, 48000 * 2, 0, NULL, NULL);
        wsprintfA(b, "%s: the device is fed", t[i].what);
        ck(advance(t[i].drate), b);
        a = t[i].drate / 5; n = t[i].drate / 2;
        wsprintfA(b, "%s: 440 Hz stay 440 Hz", t[i].what);
        ck(abs(waves(a, a + n, 0) - 220) <= 1, b);
        p = peak(a, a + n, 0);
        wsprintfA(b, "%s: as loud as it was (%d of 1000)", t[i].what, (int)(p * 1000));
        ck(p > 0.33 && p < 0.52, b);
        if (t[i].dch >= 2) { wsprintfA(b, "%s: left and right", t[i].what); ck(near_(peak(a, a + n, 1), p, 0.001), b); }
        if (v) IXAudio2SourceVoice_DestroyVoice(v);
        close_(t[i].what);
    }
}

static void playing(void)
{
    WAVEFORMATEX f = pcm(48000, 1, 16);
    IXAudio2SourceVoice *v;
    XAUDIO2_VOICE_STATE s;
    XAUDIO2_PERFORMANCE_DATA pd;
    LONG a;
    float x, m[2];
    int i;
    set_mix(48000, 2, 3, TRUE);
    for (i = 0; i < 48000; i++) flat[i] = 16384;
    if (!open_(0, 0, NULL)) return;
    ckhr(IXAudio2_RegisterForCallbacks(xa, (IXAudio2EngineCallback *)&ecb), S_OK, "the program's engine callback");
    n_bstart = n_bend = n_loop = n_stream = n_pstart = n_pend = n_eng = n_engend = 0;
    v = play(&f, flat, 4800 * 2, 2, NULL, NULL);
    a = nrec;
    IXAudio2SourceVoice_GetState(v, &s, 0);
    ck(s.BuffersQueued == 1, "one buffer is queued");
    advance(9600);
    IXAudio2SourceVoice_GetState(v, &s, 0);
    ck(s.BuffersQueued == 1 && s.SamplesPlayed >= 9120 && s.SamplesPlayed <= 10080, "the position while it plays");
    ck(near_(at(nrec - 100, 0), 0.5, 0.01) && near_(at(nrec - 100, 1), 0.5, 0.01), "a steady value comes through on both sides");
    ckhr(IXAudio2SourceVoice_SetVolume(v, 0.5f, XAUDIO2_COMMIT_NOW), S_OK, "SetVolume");
    IXAudio2SourceVoice_GetVolume(v, &x); ck(x == 0.5f, "GetVolume");
    advance(1920); ck(near_(at(nrec - 100, 0), 0.25, 0.01), "half as loud");
    IXAudio2MasteringVoice_SetVolume(mv, 0.5f, XAUDIO2_COMMIT_NOW);
    advance(960); ck(near_(at(nrec - 100, 0), 0.125, 0.01), "the mastering voice's volume");
    m[0] = 1; m[1] = 0;
    ckhr(IXAudio2SourceVoice_SetOutputMatrix(v, NULL, 1, 2, m, XAUDIO2_COMMIT_NOW), S_OK, "SetOutputMatrix");
    advance(960); ck(near_(at(nrec - 100, 0), 0.125, 0.01) && at(nrec - 100, 1) == 0, "only on the left");
    advance(9600);
    ck(n_bstart == 1 && n_bend == 1 && n_loop == 2 && n_stream == 1, "buffer start and end, two loops, the stream's end are told once each");
    if (n_loop != 2 || n_bend != 1) printf("   %ld %ld %ld %ld\n", n_bstart, n_bend, n_loop, n_stream);
    ck(lastctx == &tone, "with the program's context");
    ck(n_pstart && n_pstart == n_pend, "each pass of the voice is told");
    ck(n_eng > 20 && n_eng == n_engend, "each pass of the engine is told");
    IXAudio2SourceVoice_GetState(v, &s, 0);
    ck(s.BuffersQueued == 0, "nothing queued at the end");
    ck(at(nrec - 100, 0) == 0, "silence after it");
    IXAudio2_GetPerformanceData(xa, &pd); ck(pd.TotalSourceVoiceCount == 1, "performance data counts the voice");
    IXAudio2_UnregisterForCallbacks(xa, (IXAudio2EngineCallback *)&ecb);
    i = n_eng; advance(960); ck(n_eng == i, "an engine callback taken back is quiet");
    IXAudio2_StopEngine(xa); advance(960); ckhr(IXAudio2_StartEngine(xa), S_OK, "the engine stops and starts");
    /* operation sets: together, when committed */
    IXAudio2SourceVoice_SetVolume(v, 0.75f, 5); IXAudio2SourceVoice_GetVolume(v, &x); ck(x == 0.5f, "an operation set waits");
    ckhr(IXAudio2_CommitChanges(xa, 5), S_OK, "CommitChanges"); advance(960);
    IXAudio2SourceVoice_GetVolume(v, &x); ck(x == 0.75f, "and is done when committed");
    IXAudio2SourceVoice_SetFrequencyRatio(v, 1.5f, 0); IXAudio2SourceVoice_GetFrequencyRatio(v, &x); ck(x == 1.5f, "the pitch");
    IXAudio2SourceVoice_DestroyVoice(v);
    /* left over voices go with the engine */
    play(&f, flat, 4800 * 2, XAUDIO2_LOOP_INFINITE, NULL, NULL); advance(960);
    mv = mv;
    { ULONG r = IXAudio2_Release(xa); ck(!r && !live && !started, "releasing the engine alone ends everything"); }
}

static void submixes(void)
{
    WAVEFORMATEX f = pcm(48000, 1, 16);
    IXAudio2SubmixVoice *sub = NULL;
    IXAudio2SourceVoice *v;
    XAUDIO2_SEND_DESCRIPTOR sd;
    XAUDIO2_VOICE_SENDS s = { 1, &sd };
    XAUDIO2_VOICE_DETAILS d;
    if (!open_(0, 0, NULL)) return;
    ckhr(IXAudio2_CreateSubmixVoice(xa, &sub, 1, 48000, 0, 0, NULL, NULL), S_OK, "CreateSubmixVoice");
    IXAudio2SubmixVoice_SetVolume(sub, 0.5f, 0);
    sd.Flags = 0; sd.pOutputVoice = (IXAudio2Voice *)sub;
    v = play(&f, flat, 96000, XAUDIO2_LOOP_INFINITE, &s, NULL);
    advance(2880); ck(near_(at(nrec - 100, 0), 0.25, 0.01), "through a submix voice at half its volume");
    IXAudio2SubmixVoice_DestroyVoice(sub);
    IXAudio2SubmixVoice_GetVoiceDetails(sub, &d); ck(d.InputChannels == 1, "a submix voice in use is not destroyed");
    ckhr(IXAudio2SourceVoice_SetOutputVoices(v, NULL), S_OK, "SetOutputVoices: to the mastering voice");
    advance(2880); ck(near_(at(nrec - 100, 0), 0.5, 0.01), "past the submix voice");
    IXAudio2SourceVoice_DestroyVoice(v);
    IXAudio2SubmixVoice_DestroyVoice(sub);
    close_("submix");
}

static void effects(void)
{
    WAVEFORMATEX f = pcm(48000, 1, 16);
    XAUDIO2_EFFECT_DESCRIPTOR ed[2];
    XAUDIO2_EFFECT_CHAIN c = { 1, ed };
    IXAudio2SourceVoice *v;
    IUnknown *u = NULL;
    IXAPOParameters *pa = NULL;
    BOOL on;
    float g = 1.5f, pk[2] = { 0 }, rms[2] = { 0 };
    levels lv = { pk, rms, 1 };
    reverb28 r8; reverb29 r9;
    LONG a;
    if (!open_(0, 0, NULL)) return;
    ed[0].pEffect = (IUnknown *)&myfx; ed[0].InitialState = TRUE; ed[0].OutputChannels = 1;
    v = play(&f, flat, 96000, XAUDIO2_LOOP_INFINITE, NULL, &c);
    advance(2880); ck(near_(at(nrec - 100, 0), 1.0, 0.02) && x_calls, "the program's own effect: twice as loud");
    ckhr(IXAudio2SourceVoice_SetEffectParameters(v, 0, &g, 4, 0), S_OK, "SetEffectParameters");
    advance(2880); ck(near_(at(nrec - 100, 0), 0.75, 0.02) && x_params, "with other settings");
    g = 0; IXAudio2SourceVoice_GetEffectParameters(v, 0, &g, 4); ck(g == 1.5f, "GetEffectParameters");
    ckhr(IXAudio2SourceVoice_DisableEffect(v, 0, 0), S_OK, "DisableEffect");
    advance(2880); ck(near_(at(nrec - 100, 0), 0.5, 0.02), "switched off");
    on = TRUE; IXAudio2SourceVoice_GetEffectState(v, 0, &on); ck(!on, "GetEffectState");
    ck(FAILED(IXAudio2SourceVoice_EnableEffect(v, 7, 0)), "an effect that is not there");
    IXAudio2SourceVoice_DestroyVoice(v);
    ck(x_refs == 1 && !x_locked, "the program's effect is let go");
    if (x_refs != 1 || x_locked) printf("   %ld %ld\n", x_refs, x_locked);

    ckhr(Meter(&u), S_OK, "CreateAudioVolumeMeter");
    ed[0].pEffect = u;
    v = play(&f, flat, 96000, XAUDIO2_LOOP_INFINITE, NULL, &c); IUnknown_Release(u);
    advance(2880); ckhr(IXAudio2SourceVoice_GetEffectParameters(v, 0, &lv, sizeof(lv)), S_OK, "the volume meter answers");
    ck(near_(pk[0], 0.5, 0.01) && near_(rms[0], 0.5, 0.01), "with peak and average");
    IXAudio2SourceVoice_DestroyVoice(v);

    ckhr(Reverb(&u), S_OK, "CreateAudioReverb");
    ckhr(IUnknown_QueryInterface(u, &IID_IXAPOParameters, (void **)&pa), S_OK, "the reverb's settings");
    memset(&r8, 0xee, sizeof(r8)); IXAPOParameters_GetParameters(pa, &r8, sizeof(r8)); IXAPOParameters_GetParameters(pa, &r9, sizeof(r9));
    ck(r8.WetDryMix == 100 && r8.PositionLeft == r9.PositionLeft && r8.DecayTime == 1 && r9.DecayTime == 1 && !r8.DisableLateField, "in 2.8's form and in 2.9's");
    ck(sizeof(r8) == 56 && sizeof(r9) == 57, "(as large as Microsoft's)");
    IXAPOParameters_Release(pa);
    ed[0].pEffect = u;
    v = play(&f, flat, 9600, 0, NULL, &c); IUnknown_Release(u);
    IXAudio2SourceVoice_SetEffectParameters(v, 0, &r8, sizeof(r8), 0);
    r8.DecayTime = 0; IXAudio2SourceVoice_GetEffectParameters(v, 0, &r8, sizeof(r8)); ck(r8.DecayTime == 1, "set and read by a voice");
    a = nrec; advance(4800 + 2880 + 4800);
    ck(peak(a, a + 4800, 0) > 0.05, "the reverb lets the sound through");
    ck(peak(nrec - 4800, nrec, 0) > 0.001, "and it rings on after the sound");
    IXAudio2SourceVoice_DestroyVoice(v);

    /* without the late field the ringing is gone, and the settings read as they were set */
    Reverb(&u); ed[0].pEffect = u; v = play(&f, flat, 9600, 0, NULL, &c); IUnknown_Release(u);
    r9.DisableLateField = TRUE; IXAudio2SourceVoice_SetEffectParameters(v, 0, &r9, sizeof(r9), 0);
    advance(24000); memset(&r8, 0, sizeof(r8)); IXAudio2SourceVoice_GetEffectParameters(v, 0, &r8, sizeof(r8));
    ck(r8.DisableLateField == TRUE && r8.ReverbGain == r9.ReverbGain, "DisableLateField is kept");
    ck(peak(nrec - 4800, nrec, 0) < 0.0005, "and there is no late field");
    IXAudio2SourceVoice_DestroyVoice(v);

    {   /* FXEcho of xapofx (2.8's class) */
        static const GUID echo = { 0x5039D740, 0xF736, 0x449A, { 0x84, 0xD3, 0xA5, 0x62, 0x02, 0x55, 0x7B, 0x87 } }, none = { 1 };
        ckhr(CreateFX_(&echo, &u, NULL, 0), S_OK, "CreateFX: echo");
        if (u) IUnknown_Release(u);
        u = (IUnknown *)1; ck(FAILED(CreateFX_(&none, &u, NULL, 0)) && !u, "CreateFX: no such effect");
    }
    close_("effects");
}

static void errors(void)
{
    WAVEFORMATEX f = pcm(48000, 1, 16);
    IXAudio2SourceVoice *v = (void *)1;
    IXAudio2MasteringVoice *m2;
    IXAudio2 *x = NULL;
    IUnknown *q = NULL;
    XAUDIO2_BUFFER b;
    static const GUID v28 = { 0x60d8dac8, 0x5aa1, 0x4e8e, { 0xb5, 0x97, 0x2f, 0x5e, 0x28, 0x83, 0xd4, 0x84 } }, v29 = { 0x2b02e3cf, 0x2e0b, 0x4ec3, { 0xbe, 0x45, 0x1b, 0x2a, 0x3f, 0xe7, 0x21, 0x0d } };
    Create(&x, 0, 0);
    ck(FAILED(IXAudio2_CreateSourceVoice(x, &v, &f, 0, 2, NULL, NULL, NULL)) && !v, "no source voice without a mastering voice");
    ckhr(IXAudio2_QueryInterface(x, &v28, (void **)&q), S_OK, "XAudio2 2.8's interface"); IUnknown_Release(q);
    ckhr(IXAudio2_QueryInterface(x, &v29, (void **)&q), S_OK, "XAudio2 2.9's interface"); IUnknown_Release(q);
    ck(IXAudio2_QueryInterface(x, &IID_IXAPO, (void **)&q) == E_NOINTERFACE && !q, "not another one");
    fail_find = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    ck(FAILED(IXAudio2_CreateMasteringVoice(x, &m2, 0, 0, 0, NULL, NULL, 0)) && !m2, "without a sound device: an error, no crash");
    fail_find = 0;
    ckhr(IXAudio2_CreateMasteringVoice(x, &m2, 0, 0, 0, NULL, NULL, 0), S_OK, "and it works once there is one");
    IXAudio2_Release(x); ck(!live, "all given back");

    ResetEvent(done);
    if (!open_(0, 0, NULL)) return;
    ck(FAILED(IXAudio2_CreateMasteringVoice(xa, &m2, 0, 0, 0, NULL, NULL, 0)), "one mastering voice only");
    f.wFormatTag = 0x161; ckhr(IXAudio2_CreateSourceVoice(xa, &v, &f, 0, 2, NULL, NULL, NULL), AUDCLNT_E_UNSUPPORTED_FORMAT, "xWMA is refused"); f.wFormatTag = 1;
    f.wBitsPerSample = 12; ck(FAILED(IXAudio2_CreateSourceVoice(xa, &v, &f, 0, 2, NULL, NULL, NULL)), "12 bits are refused"); f.wBitsPerSample = 16;
    ck(FAILED(IXAudio2_CreateSourceVoice(xa, &v, &f, 0, 5000, NULL, NULL, NULL)), "a pitch range too large");
    v = play(&f, flat, 9600, 0, NULL, NULL);
    memset(&b, 0, sizeof(b)); ck(FAILED(IXAudio2SourceVoice_SubmitSourceBuffer(v, &b, NULL)), "an empty buffer is refused");
    ckhr(IXAudio2SourceVoice_FlushSourceBuffers(v), S_OK, "FlushSourceBuffers"); IXAudio2SourceVoice_Stop(v, 0, 0);
    IXAudio2SourceVoice_DestroyVoice(v);
    close_("errors");
}

static void lost(void)
{
    WAVEFORMATEX f = pcm(48000, 1, 16);
    IXAudio2SourceVoice *v;
    LONG n, i;
    ResetEvent(done);
    if (!open_(0, 0, NULL)) return;
    IXAudio2_RegisterForCallbacks(xa, (IXAudio2EngineCallback *)&ecb);
    v = play(&f, flat, 96000, XAUDIO2_LOOP_INFINITE, NULL, NULL);
    advance(960);
    n = activated; n_crit = 0; fail_find = HRESULT_FROM_WIN32(ERROR_NOT_FOUND); fail_padding = AUDCLNT_E_DEVICE_INVALIDATED; SetEvent(ev);
    Sleep(300); i = n_eng; Sleep(300);
    ck(n_eng > i + 10, "the default device is gone: the sound goes on by the clock");
    fail_find = fail_padding = 0;
    for (i = 0; i < 50 && activated == n; i++) Sleep(100);
    ck(activated == n + 1 && !n_crit, "a new default device is taken, the program is not troubled");
    Sleep(200); ck(advance(960) && near_(at(nrec - 100, 0), 0.5, 0.01), "and it plays there");
    IXAudio2SourceVoice_DestroyVoice(v);
    close_("a lost device");

    ResetEvent(done);
    if (!open_(0, 0, L"\\\\?\\SWD#MMDEVAPI#{0.0.0.00000000}.{abc}#{e6327cad-dcec-4949-ae8a-991e976a79d2}")) return;
    ck(!lstrcmpW(asked, L"{0.0.0.00000000}.{abc}"), "a device by Windows 10's long name");
    IXAudio2_RegisterForCallbacks(xa, (IXAudio2EngineCallback *)&ecb);
    fail_padding = AUDCLNT_E_DEVICE_INVALIDATED; SetEvent(ev);
    for (i = 0; i < 50 && !n_crit; i++) Sleep(20);
    ck(n_crit == 1, "a device the program chose is gone: it is told");
    ckhr(critical, (HRESULT)0x88960004, "that the device is invalid");
    fail_padding = 0;
    close_("a chosen device");
}

static void space(void)
{
    BYTE h[20];
    X3DAUDIO_LISTENER l; X3DAUDIO_EMITTER e; X3DAUDIO_DSP_SETTINGS d;
    float m[2] = { 0 };
    memset(&l, 0, sizeof(l)); memset(&e, 0, sizeof(e)); memset(&d, 0, sizeof(d));
    l.OrientFront.z = 1; l.OrientTop.y = 1; e.OrientFront.z = 1; e.OrientTop.y = 1;
    e.Position.x = 1; e.ChannelCount = 1; e.CurveDistanceScaler = 1;
    d.SrcChannelCount = 1; d.DstChannelCount = 2; d.pMatrixCoefficients = m;
    ckhr(X3DInit(3, 343.5f, h), S_OK, "X3DAudioInitialize");
    X3DCalc(h, &l, &e, X3DAUDIO_CALCULATE_MATRIX, &d);
    ck(m[1] > m[0] && m[1] > 0.5, "X3DAudio: a sound on the right is on the right");
}

int __cdecl main(void)
{
    HMODULE x = LoadLibraryA("xa2vx.dll");
    DWORD cookie;
    HRESULT hr;
    if (!x) { printf("FAIL: xa2vx.dll does not load (%lu)\n", GetLastError()); ExitProcess(1); }
    Create = (void *)GetProcAddress(x, "XAudio2Create"); Reverb = (void *)GetProcAddress(x, "CreateAudioReverb"); Meter = (void *)GetProcAddress(x, "CreateAudioVolumeMeter");
    CreateFX_ = (void *)GetProcAddress(x, "CreateFX"); X3DInit = (void *)GetProcAddress(x, "X3DAudioInitialize"); X3DCalc = (void *)GetProcAddress(x, "X3DAudioCalculate");
    if (!Create || !Reverb || !Meter || !CreateFX_ || !X3DInit || !X3DCalc || !GetProcAddress(x, "XAudio2CreateWithVersionInfo")) { printf("FAIL: functions are missing\n"); ExitProcess(1); }
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    done = CreateEventA(NULL, FALSE, FALSE, NULL);
    hr = CoRegisterClassObject(&CLSID_MMDeviceEnumerator, (IUnknown *)&factory, CLSCTX_INPROC_SERVER, REGCLS_MULTIPLEUSE, &cookie);
    if (hr) { printf("FAIL: no fake device (%lx)\n", hr); ExitProcess(1); }
    {   /* never the real one: nothing may be heard */
        IUnknown *u = NULL;
        CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_INPROC_SERVER, &IID_IMMDeviceEnumerator, (void **)&u);
        if ((void *)u != (void *)&enumr) { printf("FAIL: the real sound device would be used\n"); ExitProcess(1); }
        IUnknown_Release(u);
    }
    space();
    formats();
    playing();
    submixes();
    effects();
    errors();
    lost();
    printf("%d failed\n", bad);
    ExitProcess(bad ? 1 : 0);
}
