/* xa2vx.dll - XAudio2 2.8 and 2.9 (xaudio2_8.dll of Windows 8, xaudio2_9.dll of Windows 10) for the
 * Windows that lack them: games' sound. The mixing is FAudio's (third_party/faudio), the way to the sound
 * card is in device.c; here are XAudio2's own interfaces around them.
 *
 * Both versions have the same interfaces (another IID each) and the same functions; the reverb's settings
 * have one byte more in 2.9 (SideDelay) and, unlike FAudio's, end with DisableLateField; the size tells which
 * ones a program uses.
 *
 * What cannot be done answers as Windows does for what it does not know: xWMA and XMA2 sounds
 * (AUDCLNT_E_UNSUPPORTED_FORMAT); they need Microsoft's decoders. */
#define COBJMACROS
#include "xa2vx.h"
#include "../../third_party/faudio/include/FAPOFX.h"
#include "../../third_party/faudio/include/FAudioFX.h"
#include "../../third_party/faudio/include/F3DAudio.h"

#define E_XA2_CALL   ((HRESULT)0x88960001)            /* XAUDIO2_E_INVALID_CALL */
#define E_XA2_EFFECT ((HRESULT)0x88960003)            /* XAUDIO2_E_XAPO_CREATION_FAILED */
#define E_XA2_FORMAT ((HRESULT)0x88890008)            /* AUDCLNT_E_UNSUPPORTED_FORMAT */
#define E_NO_DEVICE  HRESULT_FROM_WIN32(ERROR_NOT_FOUND)

static const GUID iid_xaudio28 = { 0x60d8dac8, 0x5aa1, 0x4e8e, { 0xb5, 0x97, 0x2f, 0x5e, 0x28, 0x83, 0xd4, 0x84 } };
static const GUID iid_xaudio29 = { 0x2b02e3cf, 0x2e0b, 0x4ec3, { 0xbe, 0x45, 0x1b, 0x2a, 0x3f, 0xe7, 0x21, 0x0d } };
static const GUID iid_extension = { 0x84ac29bb, 0xd619, 0x44d2, { 0xb1, 0x97, 0xe4, 0xac, 0xf7, 0xdf, 0x3e, 0xd6 } };
static const GUID iid_xapo = { 0xa410b984, 0x9839, 0x4819, { 0xa0, 0xbe, 0x28, 0x56, 0xae, 0x6b, 0x3a, 0xdb } };
static const GUID iid_params = { 0x26d95c66, 0x80f2, 0x499a, { 0xad, 0x54, 0x5a, 0xe7, 0xf0, 0x1c, 0x6d, 0x98 } };
static const GUID iid_unknown = { 0, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };

static BOOL same(REFIID a, const GUID *b) { return !memcmp(a, b, sizeof(GUID)); }
static void * FAUDIOCALL mem_new(size_t n) { return CoTaskMemAlloc(n ? n : 1); }
static void FAUDIOCALL mem_free(void *p) { CoTaskMemFree(p); }
static void * FAUDIOCALL mem_more(void *p, size_t n) { return CoTaskMemRealloc(p, n); }
static void *zeroed(SIZE_T n) { void *p = CoTaskMemAlloc(n); if (p) vx_memset(p, 0, n); return p; }

/* ---- a program's effect (IXAPO), as FAudio wants it ------------------------------ */
typedef struct { HRESULT (WINAPI *qi)(void *, REFIID, void **); ULONG (WINAPI *add)(void *); ULONG (WINAPI *rel)(void *); } unk_vt;
typedef struct {
    unk_vt u;
    HRESULT (WINAPI *props)(void *, FAPORegistrationProperties **);
    HRESULT (WINAPI *in_ok)(void *, const FAudioWaveFormatEx *, const FAudioWaveFormatEx *, FAudioWaveFormatEx **);
    HRESULT (WINAPI *out_ok)(void *, const FAudioWaveFormatEx *, const FAudioWaveFormatEx *, FAudioWaveFormatEx **);
    HRESULT (WINAPI *init)(void *, const void *, UINT32);
    void (WINAPI *reset)(void *);
    HRESULT (WINAPI *lock)(void *, UINT32, const FAPOLockForProcessBufferParameters *, UINT32, const FAPOLockForProcessBufferParameters *);
    void (WINAPI *unlock)(void *);
    void (WINAPI *process)(void *, UINT32, const FAPOProcessBufferParameters *, UINT32, FAPOProcessBufferParameters *, BOOL);
    UINT32 (WINAPI *in_frames)(void *, UINT32);
    UINT32 (WINAPI *out_frames)(void *, UINT32);
} xapo_vt;
typedef struct { unk_vt u; void (WINAPI *set)(void *, const void *, UINT32); void (WINAPI *get)(void *, void *, UINT32); } param_vt;
typedef struct { const xapo_vt *vt; } xapo;
typedef struct { const param_vt *vt; } xparam;

typedef struct { FAPO f; volatile LONG refs; xapo *x; xparam *p; } theirs;      /* f first */

static int32_t FAPOCALL t_add(void *f) { return InterlockedIncrement(&((theirs *)f)->refs); }
static int32_t FAPOCALL t_rel(void *f)
{
    theirs *t = f;
    LONG r = InterlockedDecrement(&t->refs);
    if (!r) {
        t->x->vt->u.rel(t->x);
        if (t->p) t->p->vt->u.rel(t->p);
        CoTaskMemFree(t);
    }
    return r;
}
#define X (((theirs *)f)->x)
static uint32_t FAPOCALL t_props(void *f, FAPORegistrationProperties **p) { return X->vt->props(X, p); }
static uint32_t FAPOCALL t_in(void *f, const FAudioWaveFormatEx *o, const FAudioWaveFormatEx *i, FAudioWaveFormatEx **s) { return X->vt->in_ok(X, o, i, s); }
static uint32_t FAPOCALL t_out(void *f, const FAudioWaveFormatEx *i, const FAudioWaveFormatEx *o, FAudioWaveFormatEx **s) { return X->vt->out_ok(X, i, o, s); }
static uint32_t FAPOCALL t_init(void *f, const void *d, uint32_t n) { return X->vt->init(X, d, n); }
static void FAPOCALL t_reset(void *f) { X->vt->reset(X); }
static uint32_t FAPOCALL t_lock(void *f, uint32_t ni, const FAPOLockForProcessBufferParameters *i, uint32_t no, const FAPOLockForProcessBufferParameters *o)
{ return X->vt->lock(X, ni, i, no, o); }
static void FAPOCALL t_unlock(void *f) { X->vt->unlock(X); }
static void FAPOCALL t_process(void *f, uint32_t ni, const FAPOProcessBufferParameters *i, uint32_t no, FAPOProcessBufferParameters *o, int32_t on)
{ X->vt->process(X, ni, i, no, o, on); }
static uint32_t FAPOCALL t_inf(void *f, uint32_t n) { return X->vt->in_frames(X, n); }
static uint32_t FAPOCALL t_outf(void *f, uint32_t n) { return X->vt->out_frames(X, n); }
static void FAPOCALL t_set(void *f, const void *d, uint32_t n) { theirs *t = f; if (t->p) t->p->vt->set(t->p, d, n); }
static void FAPOCALL t_get(void *f, void *d, uint32_t n) { theirs *t = f; if (t->p) t->p->vt->get(t->p, d, n); }
#undef X

static theirs *wrap_effect(IUnknown *u)
{
    static const FAPO table = { t_add, t_rel, t_props, t_in, t_out, t_init, t_reset, t_lock, t_unlock, t_process, t_inf, t_outf, t_set, t_get };
    theirs *t;
    if (!u || !(t = zeroed(sizeof(*t)))) return NULL;
    if (FAILED(IUnknown_QueryInterface(u, &iid_xapo, (void **)&t->x)) || !t->x) { CoTaskMemFree(t); return NULL; }
    if (FAILED(IUnknown_QueryInterface(u, &iid_params, (void **)&t->p))) t->p = NULL;
    t->f = table;
    t->refs = 1;
    return t;
}

/* a chain as FAudio wants it; the caller frees it (chain_done). FALSE: *hr says why */
static BOOL chain_for(const XAUDIO2_EFFECT_CHAIN *c, FAudioEffectChain *out, HRESULT *hr)
{
    UINT32 i;
    out->EffectCount = 0;
    out->pEffectDescriptors = NULL;
    *hr = E_INVALIDARG;
    if (!c->EffectCount || !c->pEffectDescriptors || c->EffectCount > 256) return FALSE;
    *hr = E_OUTOFMEMORY;
    if (!(out->pEffectDescriptors = zeroed(c->EffectCount * sizeof(*out->pEffectDescriptors)))) return FALSE;
    for (i = 0; i < c->EffectCount; i++) {
        theirs *t = wrap_effect(c->pEffectDescriptors[i].pEffect);
        if (!t || !c->pEffectDescriptors[i].OutputChannels || c->pEffectDescriptors[i].OutputChannels > XAUDIO2_MAX_AUDIO_CHANNELS) {
            if (t) t_rel(t);
            *hr = E_INVALIDARG;
            return FALSE;
        }
        out->pEffectDescriptors[i].pEffect = &t->f;
        out->pEffectDescriptors[i].InitialState = c->pEffectDescriptors[i].InitialState;
        out->pEffectDescriptors[i].OutputChannels = c->pEffectDescriptors[i].OutputChannels;
        out->EffectCount++;
    }
    *hr = S_OK;
    return TRUE;
}

static void chain_done(FAudioEffectChain *c)
{
    UINT32 i;
    for (i = 0; i < c->EffectCount; i++) t_rel(c->pEffectDescriptors[i].pEffect);
    if (c->pEffectDescriptors) CoTaskMemFree(c->pEffectDescriptors);
}

/* ---- FAudio's effects, as programs want them (IXAPO, IXAPOParameters) ------------- */
typedef struct { const xapo_vt *vt; const param_vt *pvt; volatile LONG refs; FAPO *f; BOOL reverb;
                 BYTE now[sizeof(FAudioFXReverbParameters9) + 4]; } ours;             /* now: the reverb's settings as the program gave them, in 2.9's form */
#define OUR(p) ((ours *)((BYTE *)(p) - offsetof(ours, pvt)))

static HRESULT WINAPI o_qi(void *t, REFIID iid, void **out)
{
    ours *o = t;
    if (!out) return E_POINTER;
    *out = same(iid, &iid_unknown) || same(iid, &iid_xapo) ? (void *)o : same(iid, &iid_params) ? (void *)&o->pvt : NULL;
    if (!*out) return E_NOINTERFACE;
    InterlockedIncrement(&o->refs);
    return S_OK;
}
static ULONG WINAPI o_add(void *t) { return InterlockedIncrement(&((ours *)t)->refs); }
static ULONG WINAPI o_rel(void *t)
{
    ours *o = t;
    LONG r = InterlockedDecrement(&o->refs);
    if (!r) { o->f->Release(o->f); CoTaskMemFree(o); }
    return r;
}
#define F (((ours *)t)->f)
static HRESULT WINAPI o_props(void *t, FAPORegistrationProperties **p) { return F->GetRegistrationProperties(F, p); }
static HRESULT WINAPI o_in(void *t, const FAudioWaveFormatEx *o, const FAudioWaveFormatEx *i, FAudioWaveFormatEx **s) { return F->IsInputFormatSupported(F, o, i, s); }
static HRESULT WINAPI o_out(void *t, const FAudioWaveFormatEx *i, const FAudioWaveFormatEx *o, FAudioWaveFormatEx **s) { return F->IsOutputFormatSupported(F, i, o, s); }
static HRESULT WINAPI o_init(void *t, const void *d, UINT32 n);
static void WINAPI o_reset(void *t) { F->Reset(F); }
static HRESULT WINAPI o_lock(void *t, UINT32 ni, const FAPOLockForProcessBufferParameters *i, UINT32 no, const FAPOLockForProcessBufferParameters *o)
{ return F->LockForProcess(F, ni, i, no, o); }
static void WINAPI o_unlock(void *t) { F->UnlockForProcess(F); }
static void WINAPI o_process(void *t, UINT32 ni, const FAPOProcessBufferParameters *i, UINT32 no, FAPOProcessBufferParameters *o, BOOL on) { F->Process(F, ni, i, no, o, on); }
static UINT32 WINAPI o_inf(void *t, UINT32 n) { return F->CalcInputFrames(F, n); }
static UINT32 WINAPI o_outf(void *t, UINT32 n) { return F->CalcOutputFrames(F, n); }
#undef F
static HRESULT WINAPI p_qi(void *p, REFIID iid, void **out) { return o_qi(OUR(p), iid, out); }
static ULONG WINAPI p_add(void *p) { return o_add(OUR(p)); }
static ULONG WINAPI p_rel(void *p) { return o_rel(OUR(p)); }

/* The reverb's settings: FAudio's 2.9 form has no DisableLateField at the end; 2.8's has that, but no SideDelay. */
#define LARGE sizeof(FAudioFXReverbParameters9)
#define SIDE offsetof(FAudioFXReverbParameters9, SideDelay)
#define FORM29 (LARGE + 4)
#define FORM28 (LARGE + 3)
static BOOL take(ours *o, const void *d, UINT32 n, FAudioFXReverbParameters9 *f)
{
    BOOL no_late;
    if (n == FORM29) vx_memcpy(o->now, d, n);
    else if (n == FORM28) {
        vx_memcpy(o->now, d, SIDE);
        o->now[SIDE] = FAUDIOFX_REVERB_DEFAULT_7POINT1_SIDE_DELAY;
        vx_memcpy(o->now + SIDE + 1, (const BYTE *)d + SIDE, n - SIDE);
    } else return FALSE;
    vx_memcpy(f, o->now, LARGE);
    vx_memcpy(&no_late, o->now + LARGE, 4);
    if (no_late) f->ReverbGain = FAUDIOFX_REVERB_MIN_REVERB_GAIN;                   /* not heard */
    return TRUE;
}
static HRESULT WINAPI o_init(void *t, const void *d, UINT32 n)
{
    ours *o = t;
    FAudioFXReverbParameters9 f;
    if (!o->reverb || !d) return o->f->Initialize(o->f, d, n);
    return take(o, d, n, &f) ? o->f->Initialize(o->f, &f, LARGE) : E_INVALIDARG;
}
static void WINAPI p_set(void *p, const void *d, UINT32 n)
{
    ours *o = OUR(p);
    FAudioFXReverbParameters9 f;
    if (!d) return;
    if (o->reverb) { if (take(o, d, n, &f)) o->f->SetParameters(o->f, &f, LARGE); }
    else if (((FAPOBase *)o->f)->m_uParameterBlockByteSize == n) o->f->SetParameters(o->f, d, n);       /* (FAudio only asserts the size) */
}
static void WINAPI p_get(void *p, void *d, UINT32 n)
{
    ours *o = OUR(p);
    if (!d) return;
    if (!o->reverb) { if (((FAPOBase *)o->f)->m_uParameterBlockByteSize == n) o->f->GetParameters(o->f, d, n); }
    else if (n == FORM29) vx_memcpy(d, o->now, n);
    else if (n == FORM28) {
        vx_memcpy(d, o->now, SIDE);
        vx_memcpy((BYTE *)d + SIDE, o->now + SIDE + 1, n - SIDE);
    }
}

static HRESULT offer(uint32_t r, FAPO *f, BOOL reverb, IUnknown **out)
{
    static const xapo_vt vt = { { o_qi, o_add, o_rel }, o_props, o_in, o_out, o_init, o_reset, o_lock, o_unlock, o_process, o_inf, o_outf };
    static const param_vt pvt = { { p_qi, p_add, p_rel }, p_set, p_get };
    ours *o;
    *out = NULL;
    if (r) return (HRESULT)r;
    if (!(o = zeroed(sizeof(*o)))) { f->Release(f); return E_OUTOFMEMORY; }
    o->vt = &vt;
    o->pvt = &pvt;
    o->refs = 1;
    o->f = f;
    o->reverb = reverb;
    if (reverb) f->GetParameters(f, o->now, LARGE);
    *out = (IUnknown *)o;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_CreateAudioReverb(IUnknown **out)
{
    FAPO *f = NULL;
    uint32_t r;
    if (!out) return E_POINTER;
    r = FAudioCreateReverb9WithCustomAllocatorEXT(&f, 0, mem_new, mem_free, mem_more);
    return offer(r, f, TRUE, out);
}

VX_EXPORT HRESULT WINAPI vx_CreateAudioVolumeMeter(IUnknown **out)
{
    FAPO *f = NULL;
    uint32_t r;
    if (!out) return E_POINTER;
    r = FAudioCreateVolumeMeterWithCustomAllocatorEXT(&f, 0, mem_new, mem_free, mem_more);
    return offer(r, f, FALSE, out);
}

VX_EXPORT HRESULT __cdecl vxc_CreateFX(REFCLSID clsid, IUnknown **out, const void *init, UINT32 n)
{
    FAPO *f = NULL;
    uint32_t r;
    if (!out || !clsid) return E_POINTER;
    r = FAPOFX_CreateFXWithCustomAllocatorEXT((const FAudioGUID *)clsid, &f, init, n, mem_new, mem_free, mem_more);
    return offer(r, f, FALSE, out);
}

VX_EXPORT HRESULT __cdecl vxc_X3DAudioInitialize(UINT32 mask, float speed, BYTE *handle)
{
    if (!handle) return E_POINTER;
    return (HRESULT)F3DAudioInitialize8(mask, speed, handle);
}
VX_EXPORT void __cdecl vxc_X3DAudioCalculate(const BYTE *handle, const void *listener, const void *emitter, UINT32 flags, void *dsp)
{
    if (handle && listener && emitter && dsp) F3DAudioCalculate((BYTE *)handle, listener, emitter, flags, dsp);
}

/* ---- the engine ---------------------------------------------------------------------- */
typedef struct engine engine;
typedef struct voice {
    const void *const *vt;                                  /* first: what the program has */
    FAudioVoice *v;
    engine *e;
    FAudioVoiceCallback cb;
    IXAudio2VoiceCallback *user;
    struct voice *next;
} voice;
typedef struct listener { FAudioEngineCallback cb; IXAudio2EngineCallback *user; struct listener *next; } listener;

struct engine {
    const void *const *vt;
    const void *const *ext;
    volatile LONG refs;
    FAudio *fa;
    CRITICAL_SECTION cs;                                    /* the two lists */
    voice *voices;
    listener *listeners;
    voice *master;
};
#define EXT(p) ((engine *)((BYTE *)(p) - offsetof(engine, ext)))

static DWORD g_opening = TLS_OUT_OF_INDEXES;
engine_open *xa2_opening(void) { return g_opening == TLS_OUT_OF_INDEXES ? NULL : TlsGetValue(g_opening); }

/* callbacks: FAudio's to the program's */
#define USER(c) (((voice *)((BYTE *)(c) - offsetof(voice, cb)))->user)
static void FAUDIOCALL c_bend(FAudioVoiceCallback *c, void *x) { IXAudio2VoiceCallback_OnBufferEnd(USER(c), x); }
static void FAUDIOCALL c_bstart(FAudioVoiceCallback *c, void *x) { IXAudio2VoiceCallback_OnBufferStart(USER(c), x); }
static void FAUDIOCALL c_loop(FAudioVoiceCallback *c, void *x) { IXAudio2VoiceCallback_OnLoopEnd(USER(c), x); }
static void FAUDIOCALL c_send(FAudioVoiceCallback *c) { IXAudio2VoiceCallback_OnStreamEnd(USER(c)); }
static void FAUDIOCALL c_err(FAudioVoiceCallback *c, void *x, uint32_t e) { IXAudio2VoiceCallback_OnVoiceError(USER(c), x, (HRESULT)e); }
static void FAUDIOCALL c_pend(FAudioVoiceCallback *c) { IXAudio2VoiceCallback_OnVoiceProcessingPassEnd(USER(c)); }
static void FAUDIOCALL c_pstart(FAudioVoiceCallback *c, uint32_t n) { IXAudio2VoiceCallback_OnVoiceProcessingPassStart(USER(c), n); }
static void FAUDIOCALL l_err(FAudioEngineCallback *c, uint32_t e) { IXAudio2EngineCallback_OnCriticalError(((listener *)c)->user, (HRESULT)e); }
static void FAUDIOCALL l_end(FAudioEngineCallback *c) { IXAudio2EngineCallback_OnProcessingPassEnd(((listener *)c)->user); }
static void FAUDIOCALL l_start(FAudioEngineCallback *c) { IXAudio2EngineCallback_OnProcessingPassStart(((listener *)c)->user); }

static void device_lost(void *ctx, HRESULT hr)               /* (on the sound's thread) */
{
    engine *e = ctx;
    IXAudio2EngineCallback *u[16];
    listener *l;
    int n = 0;
    EnterCriticalSection(&e->cs);
    for (l = e->listeners; l && n < 16; l = l->next) u[n++] = l->user;
    LeaveCriticalSection(&e->cs);
    while (n--) IXAudio2EngineCallback_OnCriticalError(u[n], hr);
}

/* the voices a voice sends to */
static BOOL sends_for(const XAUDIO2_VOICE_SENDS *s, FAudioVoiceSends *out)
{
    UINT32 i;
    out->SendCount = 0;
    out->pSends = NULL;
    if (!s->SendCount) return TRUE;
    if (!s->pSends || s->SendCount > 1024 || !(out->pSends = zeroed(s->SendCount * sizeof(*out->pSends)))) return FALSE;
    for (i = 0; i < s->SendCount; i++) {
        voice *v = (voice *)s->pSends[i].pOutputVoice;
        if (!v || (v->v->type != FAUDIO_VOICE_MASTER && v->v->type != FAUDIO_VOICE_SUBMIX)) { CoTaskMemFree(out->pSends); out->pSends = NULL; return FALSE; }
        out->pSends[i].Flags = s->pSends[i].Flags;
        out->pSends[i].pOutputVoice = v->v;
    }
    out->SendCount = s->SendCount;
    return TRUE;
}

#define V (((voice *)This)->v)
#define TO(d) ((d) ? ((voice *)(d))->v : NULL)
#define SOUND_ONLY if (V->type != FAUDIO_VOICE_SOURCE && V->type != FAUDIO_VOICE_SUBMIX) return E_XA2_CALL
static void WINAPI v_details(void *This, FAudioVoiceDetails *d) { FAudioVoice_GetVoiceDetails(V, d); }
static HRESULT WINAPI v_sends(void *This, const XAUDIO2_VOICE_SENDS *s)
{
    FAudioVoiceSends to;
    HRESULT hr;
    SOUND_ONLY;
    if (!s) return FAudioVoice_SetOutputVoices(V, NULL);
    if (!sends_for(s, &to)) return E_INVALIDARG;
    hr = FAudioVoice_SetOutputVoices(V, &to);
    if (to.pSends) CoTaskMemFree(to.pSends);
    return hr;
}
static HRESULT WINAPI v_chain(void *This, const XAUDIO2_EFFECT_CHAIN *c)
{
    FAudioEffectChain f;
    HRESULT hr;
    if (!c) return FAudioVoice_SetEffectChain(V, NULL);
    if (chain_for(c, &f, &hr)) hr = FAudioVoice_SetEffectChain(V, &f);
    chain_done(&f);
    return hr;
}
#define EFFECT(i) ((i) < V->effects.count)
static HRESULT WINAPI v_on(void *This, UINT32 i, UINT32 set) { return EFFECT(i) ? FAudioVoice_EnableEffect(V, i, set) : E_XA2_CALL; }
static HRESULT WINAPI v_off(void *This, UINT32 i, UINT32 set) { return EFFECT(i) ? FAudioVoice_DisableEffect(V, i, set) : E_XA2_CALL; }
static void WINAPI v_state(void *This, UINT32 i, BOOL *on) { if (EFFECT(i)) FAudioVoice_GetEffectState(V, i, (int32_t *)on); else *on = FALSE; }
static HRESULT WINAPI v_setfx(void *This, UINT32 i, const void *p, UINT32 n, UINT32 set)
{ return EFFECT(i) && p && n ? FAudioVoice_SetEffectParameters(V, i, p, n, set) : E_XA2_CALL; }
static HRESULT WINAPI v_getfx(void *This, UINT32 i, void *p, UINT32 n) { return EFFECT(i) && p ? FAudioVoice_GetEffectParameters(V, i, p, n) : E_XA2_CALL; }
static HRESULT WINAPI v_setfilter(void *This, const FAudioFilterParameters *p, UINT32 set)
{
    SOUND_ONLY;
    return p && (V->flags & FAUDIO_VOICE_USEFILTER) ? FAudioVoice_SetFilterParameters(V, p, set) : E_XA2_CALL;
}
static void WINAPI v_getfilter(void *This, FAudioFilterParameters *p)
{
    if (V->type != FAUDIO_VOICE_MASTER && (V->flags & FAUDIO_VOICE_USEFILTER)) FAudioVoice_GetFilterParameters(V, p);
    else { p->Type = FAudioLowPassFilter; p->Frequency = 1; p->OneOverQ = 1; }
}
static HRESULT WINAPI v_setoutf(void *This, void *to, const FAudioFilterParameters *p, UINT32 set) { SOUND_ONLY; return p ? FAudioVoice_SetOutputFilterParameters(V, TO(to), p, set) : E_XA2_CALL; }
static void WINAPI v_getoutf(void *This, void *to, FAudioFilterParameters *p) { if (V->type != FAUDIO_VOICE_MASTER) FAudioVoice_GetOutputFilterParameters(V, TO(to), p); }
static HRESULT WINAPI v_setvol(void *This, float x, UINT32 set) { return x == x ? FAudioVoice_SetVolume(V, x, set) : E_XA2_CALL; }
static void WINAPI v_getvol(void *This, float *x) { FAudioVoice_GetVolume(V, x); }
static HRESULT WINAPI v_setchan(void *This, UINT32 n, const float *x, UINT32 set) { SOUND_ONLY; return x ? FAudioVoice_SetChannelVolumes(V, n, x, set) : E_XA2_CALL; }
static void WINAPI v_getchan(void *This, UINT32 n, float *x) { if (V->type != FAUDIO_VOICE_MASTER && n == V->outputChannels) FAudioVoice_GetChannelVolumes(V, n, x); }
static HRESULT WINAPI v_setmatrix(void *This, void *to, UINT32 s, UINT32 d, const float *m, UINT32 set) { SOUND_ONLY; return m ? FAudioVoice_SetOutputMatrix(V, TO(to), s, d, m, set) : E_XA2_CALL; }
static void WINAPI v_getmatrix(void *This, void *to, UINT32 s, UINT32 d, float *m) { if (V->type != FAUDIO_VOICE_MASTER) FAudioVoice_GetOutputMatrix(V, TO(to), s, d, m); }

static void unlink_voice(voice *v)
{
    voice **p;
    EnterCriticalSection(&v->e->cs);
    for (p = &v->e->voices; *p; p = &(*p)->next) if (*p == v) { *p = v->next; break; }
    if (v->e->master == v) v->e->master = NULL;
    LeaveCriticalSection(&v->e->cs);
    CoTaskMemFree(v);
}
static void WINAPI v_destroy(void *This)
{
    /* (one that others still send to stays, as in XAudio2) */
    if (!FAudioVoice_DestroyVoiceSafeEXT(V)) unlink_voice(This);
    else VX_TRACE("XAudio2: a voice that others still send to is not destroyed");
}

static HRESULT WINAPI s_start(void *This, UINT32 f, UINT32 set) { return FAudioSourceVoice_Start(V, f, set); }
static HRESULT WINAPI s_stop(void *This, UINT32 f, UINT32 set) { return FAudioSourceVoice_Stop(V, f, set); }
static HRESULT WINAPI s_submit(void *This, const FAudioBuffer *b, const FAudioBufferWMA *w)
{ return b && b->pAudioData && b->AudioBytes ? FAudioSourceVoice_SubmitSourceBuffer(V, b, w) : E_XA2_CALL; }
static HRESULT WINAPI s_flush(void *This) { return FAudioSourceVoice_FlushSourceBuffers(V); }
static HRESULT WINAPI s_disc(void *This) { return FAudioSourceVoice_Discontinuity(V); }
static HRESULT WINAPI s_exit(void *This, UINT32 set) { return FAudioSourceVoice_ExitLoop(V, set); }
static void WINAPI s_state(void *This, FAudioVoiceState *s, UINT32 f) { FAudioSourceVoice_GetState(V, s, f); }
static HRESULT WINAPI s_setratio(void *This, float r, UINT32 set) { return r == r ? FAudioSourceVoice_SetFrequencyRatio(V, r, set) : E_XA2_CALL; }
static void WINAPI s_getratio(void *This, float *r) { FAudioSourceVoice_GetFrequencyRatio(V, r); }
static HRESULT WINAPI s_rate(void *This, UINT32 r)
{ return r >= XAUDIO2_MIN_SAMPLE_RATE && r <= XAUDIO2_MAX_SAMPLE_RATE ? FAudioSourceVoice_SetSourceSampleRate(V, r) : E_INVALIDARG; }
static HRESULT WINAPI m_mask(void *This, DWORD *m) { return m ? FAudioMasteringVoice_GetChannelMask(V, (uint32_t *)m) : E_POINTER; }

#define VOICE v_details, v_sends, v_chain, v_on, v_off, v_state, v_setfx, v_getfx, v_setfilter, v_getfilter, v_setoutf, v_getoutf, \
              v_setvol, v_getvol, v_setchan, v_getchan, v_setmatrix, v_getmatrix, v_destroy
static const void *const source_vt[] = { VOICE, s_start, s_stop, s_submit, s_flush, s_disc, s_exit, s_state, s_setratio, s_getratio, s_rate };
static const void *const submix_vt[] = { VOICE };
static const void *const master_vt[] = { VOICE, m_mask };

static voice *new_voice(engine *e, const void *const *vt, IXAudio2VoiceCallback *user)
{
    static const FAudioVoiceCallback cb = { c_bend, c_bstart, c_loop, c_send, c_err, c_pend, c_pstart };
    voice *v = zeroed(sizeof(*v));
    if (!v) return NULL;
    v->vt = vt;
    v->e = e;
    v->user = user;
    v->cb = cb;
    return v;
}
static void link_voice(voice *v)
{
    EnterCriticalSection(&v->e->cs);
    v->next = v->e->voices;
    v->e->voices = v;
    LeaveCriticalSection(&v->e->cs);
}

/* the kinds of sound FAudio plays by itself */
static BOOL plays(const WAVEFORMATEX *f)
{
    WORD tag = f->wFormatTag;
    if (!f->nChannels || f->nChannels > XAUDIO2_MAX_AUDIO_CHANNELS || f->nSamplesPerSec < XAUDIO2_MIN_SAMPLE_RATE ||
        f->nSamplesPerSec > XAUDIO2_MAX_SAMPLE_RATE) return FALSE;
    if (tag == WAVE_FORMAT_ADPCM) return f->nChannels <= 2 && f->nBlockAlign >= 7 * f->nChannels + f->nChannels;
    if (tag == WAVE_FORMAT_EXTENSIBLE) {
        static const GUID rest = { 0, 0, 0x10, { 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 } };
        const WAVEFORMATEXTENSIBLE *x = (const WAVEFORMATEXTENSIBLE *)f;
        if (f->cbSize < 22 || memcmp((const BYTE *)&x->SubFormat + 4, (const BYTE *)&rest + 4, 12)) return FALSE;
        tag = (WORD)x->SubFormat.Data1;
    }
    if (f->nBlockAlign != f->nChannels * (f->wBitsPerSample / 8)) return FALSE;
    if (tag == WAVE_FORMAT_PCM) return f->wBitsPerSample == 8 || f->wBitsPerSample == 16 || f->wBitsPerSample == 24 || f->wBitsPerSample == 32;
    return tag == WAVE_FORMAT_IEEE_FLOAT && f->wBitsPerSample == 32;
}

static HRESULT WINAPI e_qi(void *This, REFIID iid, void **out)
{
    engine *e = This;
    if (!out) return E_POINTER;
    *out = same(iid, &iid_unknown) || same(iid, &iid_xaudio28) || same(iid, &iid_xaudio29) ? (void *)e : same(iid, &iid_extension) ? (void *)&e->ext : NULL;
    if (!*out) return E_NOINTERFACE;
    InterlockedIncrement(&e->refs);
    return S_OK;
}
static ULONG WINAPI e_add(void *This) { return InterlockedIncrement(&((engine *)This)->refs); }
static ULONG WINAPI e_rel(void *This)
{
    engine *e = This;
    LONG r = InterlockedDecrement(&e->refs);
    if (r) return r;
    /* the sound's thread first: it uses everything else. Then FAudio destroys what is left. */
    if (e->fa->platform) { FAudio_PlatformQuit(e->fa->platform); e->fa->platform = NULL; }
    FAudio_Release(e->fa);
    while (e->voices) { voice *v = e->voices; e->voices = v->next; CoTaskMemFree(v); }
    while (e->listeners) { listener *l = e->listeners; e->listeners = l->next; CoTaskMemFree(l); }
    DeleteCriticalSection(&e->cs);
    CoTaskMemFree(e);
    return 0;
}

static HRESULT WINAPI e_listen(void *This, IXAudio2EngineCallback *u)
{
    engine *e = This;
    listener *l;
    if (!u) return E_INVALIDARG;
    if (!(l = zeroed(sizeof(*l)))) return E_OUTOFMEMORY;
    l->cb.OnCriticalError = l_err;
    l->cb.OnProcessingPassEnd = l_end;
    l->cb.OnProcessingPassStart = l_start;
    l->user = u;
    EnterCriticalSection(&e->cs);
    l->next = e->listeners;
    e->listeners = l;
    LeaveCriticalSection(&e->cs);
    return FAudio_RegisterForCallbacks(e->fa, &l->cb);
}
static void WINAPI e_unlisten(void *This, IXAudio2EngineCallback *u)
{
    engine *e = This;
    listener **p, *l = NULL;
    EnterCriticalSection(&e->cs);
    for (p = &e->listeners; *p; p = &(*p)->next) if ((*p)->user == u) { l = *p; *p = l->next; break; }
    LeaveCriticalSection(&e->cs);
    if (!l) return;
    FAudio_UnregisterForCallbacks(e->fa, &l->cb);
    CoTaskMemFree(l);
}

/* the parts all three kinds of voice have */
typedef struct { FAudioVoiceSends sends; FAudioEffectChain chain; const FAudioVoiceSends *s; const FAudioEffectChain *c; } parts;
static HRESULT parts_for(parts *p, const XAUDIO2_VOICE_SENDS *s, const XAUDIO2_EFFECT_CHAIN *c)
{
    HRESULT hr = S_OK;
    vx_memset(p, 0, sizeof(*p));
    if (s) { if (!sends_for(s, &p->sends)) return E_INVALIDARG; p->s = &p->sends; }
    if (c) { if (!chain_for(c, &p->chain, &hr)) return hr; p->c = &p->chain; }
    return S_OK;
}
static void parts_done(parts *p) { chain_done(&p->chain); if (p->sends.pSends) CoTaskMemFree(p->sends.pSends); }

static HRESULT WINAPI e_source(void *This, void **out, const WAVEFORMATEX *f, UINT32 flags, float ratio, IXAudio2VoiceCallback *cb,
                               const XAUDIO2_VOICE_SENDS *s, const XAUDIO2_EFFECT_CHAIN *c)
{
    engine *e = This;
    voice *v;
    parts p;
    HRESULT hr;
    if (!out || !f) return E_INVALIDARG;
    *out = NULL;
    if (!e->master) return E_XA2_CALL;
    if (!plays(f)) { VX_TRACE("XAudio2: a kind of sound that is not played (xWMA, XMA2 or none)"); return E_XA2_FORMAT; }
    if (!(ratio >= XAUDIO2_MIN_FREQ_RATIO && ratio <= XAUDIO2_MAX_FREQ_RATIO)) return E_INVALIDARG;
    if (!(v = new_voice(e, source_vt, cb))) return E_OUTOFMEMORY;
    if (SUCCEEDED(hr = parts_for(&p, s, c)))
        hr = FAudio_CreateSourceVoice(e->fa, &v->v, (const FAudioWaveFormatEx *)f, flags, ratio, cb ? &v->cb : NULL, p.s, p.c);
    parts_done(&p);
    if (FAILED(hr) || !v->v) { CoTaskMemFree(v); return FAILED(hr) ? hr : E_FAIL; }
    link_voice(v);
    *out = v;
    return S_OK;
}

static HRESULT WINAPI e_submix(void *This, void **out, UINT32 ch, UINT32 rate, UINT32 flags, UINT32 stage, const XAUDIO2_VOICE_SENDS *s, const XAUDIO2_EFFECT_CHAIN *c)
{
    engine *e = This;
    voice *v;
    parts p;
    HRESULT hr;
    if (!out) return E_INVALIDARG;
    *out = NULL;
    if (!e->master) return E_XA2_CALL;
    if (!ch || ch > XAUDIO2_MAX_AUDIO_CHANNELS || rate < XAUDIO2_MIN_SAMPLE_RATE || rate > XAUDIO2_MAX_SAMPLE_RATE) return E_INVALIDARG;
    if (!(v = new_voice(e, submix_vt, NULL))) return E_OUTOFMEMORY;
    if (SUCCEEDED(hr = parts_for(&p, s, c))) hr = FAudio_CreateSubmixVoice(e->fa, &v->v, ch, rate, flags, stage, p.s, p.c);
    parts_done(&p);
    if (FAILED(hr) || !v->v) { CoTaskMemFree(v); return FAILED(hr) ? hr : E_FAIL; }
    link_voice(v);
    *out = v;
    return S_OK;
}

/* Windows 10 also names devices "\\?\SWD#MMDEVAPI#{0.0.0.00000000}.{...}#{...}": the part in the middle is the id */
static void device_id(const WCHAR *from, WCHAR *to)
{
    static const WCHAR mark[] = L"MMDEVAPI#";
    const WCHAR *p;
    UINT32 i;
    to[0] = 0;
    if (!from) return;
    for (p = from; *p; p++) if (!vx_wcsnicmp(p, mark, 9)) { from = p + 9; break; }
    vx_wcscpyn(to, from, 256);
    if (*p) for (i = 0; to[i]; i++) if (to[i] == '#') to[i] = 0;
}

static HRESULT WINAPI e_master(void *This, void **out, UINT32 ch, UINT32 rate, UINT32 flags, const WCHAR *id, const XAUDIO2_EFFECT_CHAIN *c, UINT32 category)
{
    engine *e = This;
    engine_open o;
    voice *v;
    parts p;
    UINT32 dch, drate, mask;
    HRESULT hr;
    if (!out) return E_INVALIDARG;
    *out = NULL;
    if (e->master) return E_XA2_CALL;
    if (ch > XAUDIO2_MAX_AUDIO_CHANNELS || (rate && (rate < XAUDIO2_MIN_SAMPLE_RATE || rate > XAUDIO2_MAX_SAMPLE_RATE))) return E_INVALIDARG;
    vx_memset(&o, 0, sizeof(o));
    device_id(id, o.id);
    o.lost = device_lost;
    o.ctx = e;
    if (FAILED(hr = xa2_device_format(o.id, &dch, &drate, &mask))) {
        VX_TRACE("XAudio2: no sound device");
        return hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND) ? E_NO_DEVICE : hr;
    }
    if (!ch) ch = dch;
    if (!rate) rate = drate;
    if (!(v = new_voice(e, master_vt, NULL))) return E_OUTOFMEMORY;
    /* (effects of the mastering voice are told how much comes at a time before FAudio knows it) */
    e->fa->updateSize = (e->fa->initFlags & FAUDIO_1024_QUANTUM) ? (UINT32)(rate * 64.0 / 3000.0) : rate / 100;
    if (SUCCEEDED(hr = parts_for(&p, NULL, c))) {
        TlsSetValue(g_opening, &o);
        hr = FAudio_CreateMasteringVoice(e->fa, &v->v, ch, rate, flags, 0, p.c);
        TlsSetValue(g_opening, NULL);
        if (FAILED(hr) && FAILED(o.hr)) hr = o.hr;
    }
    parts_done(&p);
    if (FAILED(hr) || !v->v) { CoTaskMemFree(v); return FAILED(hr) ? hr : E_FAIL; }
    if (ch == dch && mask) e->fa->mixFormat.dwChannelMask = mask;
    link_voice(v);
    e->master = v;
    xa2_device_go(e->fa->platform);
    *out = v;
    return S_OK;
}

static HRESULT WINAPI e_start(void *This) { return FAudio_StartEngine(((engine *)This)->fa); }
static void WINAPI e_stop(void *This) { FAudio_StopEngine(((engine *)This)->fa); }
static HRESULT WINAPI e_commit(void *This, UINT32 set) { return FAudio_CommitOperationSet(((engine *)This)->fa, set); }
static void WINAPI e_perf(void *This, FAudioPerformanceData *d) { FAudio_GetPerformanceData(((engine *)This)->fa, d); }
static void WINAPI e_debug(void *This, const void *c, void *r) { }
static HRESULT WINAPI x_qi(void *p, REFIID iid, void **out) { return e_qi(EXT(p), iid, out); }
static ULONG WINAPI x_add(void *p) { return e_add(EXT(p)); }
static ULONG WINAPI x_rel(void *p) { return e_rel(EXT(p)); }
static void WINAPI x_quantum(void *p, UINT32 *num, UINT32 *den)
{
    engine *e = EXT(p);
    if (num) *num = (e->fa->initFlags & FAUDIO_1024_QUANTUM) ? 64 : 1;
    if (den) *den = (e->fa->initFlags & FAUDIO_1024_QUANTUM) ? 3000 : 100;
}
static void WINAPI x_processor(void *p, UINT32 *cpu) { if (cpu) *cpu = 1; }

static const void *const engine_vt[] = { e_qi, e_add, e_rel, e_listen, e_unlisten, e_source, e_submix, e_master, e_start, e_stop, e_commit, e_perf, e_debug };
static const void *const ext_vt[] = { x_qi, x_add, x_rel, x_quantum, x_processor };

static HRESULT create(void **out, UINT32 flags, UINT32 cpu)
{
    engine *e;
    if (!out) return E_INVALIDARG;
    *out = NULL;
    if (g_opening == TLS_OUT_OF_INDEXES) {
        DWORD t = TlsAlloc();
        if (t == TLS_OUT_OF_INDEXES) return E_OUTOFMEMORY;
        if (InterlockedCompareExchange((volatile LONG *)&g_opening, t, TLS_OUT_OF_INDEXES) != (LONG)TLS_OUT_OF_INDEXES) TlsFree(t);
    }
    if (!(e = zeroed(sizeof(*e)))) return E_OUTOFMEMORY;
    if (FAudioCOMConstructWithCustomAllocatorEXT(&e->fa, 9, mem_new, mem_free, mem_more)) { CoTaskMemFree(e); return E_OUTOFMEMORY; }
    FAudio_Initialize(e->fa, flags, cpu);
    e->vt = engine_vt;
    e->ext = ext_vt;
    e->refs = 1;
    InitializeCriticalSection(&e->cs);
    *out = e;
    VX_TRACE("XAudio2: VistaExt's (FAudio)");
    return S_OK;
}
VX_EXPORT HRESULT WINAPI vx_XAudio2Create(void **out, UINT32 flags, UINT32 cpu) { return create(out, flags, cpu); }
VX_EXPORT HRESULT WINAPI vx_XAudio2CreateWithVersionInfo(void **out, UINT32 flags, UINT32 cpu, DWORD version) { return create(out, flags, cpu); }
