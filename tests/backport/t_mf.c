/* mfplat: the video functions that Windows 7 moved there from Vista's evr.dll
 * (SDL3 looks MFGetStrideForBitmapInfoHeader up for cameras) */
#include "bp.h"
#include <mfapi.h>
#include <mfidl.h>
#define mf L"mfplat.dll"
#define FCC(a, b, c, d) ((DWORD)(a) | (DWORD)(b) << 8 | (DWORD)(c) << 16 | (DWORD)(d) << 24)

/* an item on Windows 8's queue for work side by side (5): it has to run (an event-driven capture stops without a word otherwise) */
typedef struct { IMFAsyncCallback i; HANDLE ran; DWORD queue; } back;
static HRESULT STDMETHODCALLTYPE b_qi(IMFAsyncCallback *t, REFIID iid, void **o) { *o = t; return S_OK; }
static ULONG STDMETHODCALLTYPE b_ref(IMFAsyncCallback *t) { return 2; }
static HRESULT STDMETHODCALLTYPE b_par(IMFAsyncCallback *t, DWORD *f, DWORD *q) { *f = 0; *q = ((back *)t)->queue; return S_OK; }
static HRESULT STDMETHODCALLTYPE b_run(IMFAsyncCallback *t, IMFAsyncResult *r) { SetEvent(((back *)t)->ran); return S_OK; }
static void t_queue(void)
{
    static IMFAsyncCallbackVtbl vt = { b_qi, b_ref, b_ref, b_par, b_run };
    FN(mf, MFStartup, HRESULT, (ULONG, DWORD));
    FN(mf, MFShutdown, HRESULT, (void));
    FN(mf, MFPutWorkItem2, HRESULT, (DWORD, LONG, IMFAsyncCallback *, IUnknown *));
    FN(mf, MFPutWorkItemEx2, HRESULT, (DWORD, LONG, IMFAsyncResult *));
    FN(mf, MFPutWaitingWorkItem, HRESULT, (HANDLE, LONG, IMFAsyncResult *, unsigned __int64 *));
    FN(mf, MFCreateAsyncResult, HRESULT, (IUnknown *, IMFAsyncCallback *, IUnknown *, IMFAsyncResult **));
    back b = { { &vt }, CreateEventW(NULL, FALSE, FALSE, NULL), 5 };
    IMFAsyncResult *r = NULL;
    HANDLE ev;
    unsigned __int64 key;
    if (!pMFStartup || !pMFPutWorkItem2 || !pMFPutWorkItemEx2 || !pMFPutWaitingWorkItem || !pMFCreateAsyncResult) return;
    if (pMFStartup(bp_os() >= 601 ? 0x20070 : 0x10070, 0)) return;
    EQ(pMFPutWorkItem2(5, 0, &b.i, NULL), 0); EQ(WaitForSingleObject(b.ran, 3000), WAIT_OBJECT_0);
    EQ(pMFCreateAsyncResult(NULL, &b.i, NULL, &r), 0);
    if (r) {
        EQ(pMFPutWorkItemEx2(5, 0, r), 0); EQ(WaitForSingleObject(b.ran, 3000), WAIT_OBJECT_0);
        ev = CreateEventW(NULL, FALSE, TRUE, NULL);
        EQ(pMFPutWaitingWorkItem(ev, 0, r, &key), 0); EQ(WaitForSingleObject(b.ran, 3000), WAIT_OBJECT_0);
        r->lpVtbl->Release(r);
        CloseHandle(ev);
    }
    pMFShutdown();
    CloseHandle(b.ran);
}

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
    t_queue();
}

/* mf: Windows 7's transcode profile (Zoom's mfAdapter.dll does not load without it) */
#include <mfapi.h>
#include <mfidl.h>
#include <mfobjects.h>
typedef struct prof prof;
typedef struct {
    HRESULT (WINAPI *QueryInterface)(prof *, REFIID, void **);
    ULONG (WINAPI *AddRef)(prof *);
    ULONG (WINAPI *Release)(prof *);
    HRESULT (WINAPI *Set0)(prof *, IMFAttributes *); HRESULT (WINAPI *Get0)(prof *, IMFAttributes **);
    HRESULT (WINAPI *Set1)(prof *, IMFAttributes *); HRESULT (WINAPI *Get1)(prof *, IMFAttributes **);
    HRESULT (WINAPI *Set2)(prof *, IMFAttributes *); HRESULT (WINAPI *Get2)(prof *, IMFAttributes **);
} prof_vtbl;
struct prof { const prof_vtbl *v; };

void t_transcode(void)
{
    static const GUID iid = { 0x4adfdba3, 0x7ab0, 0x4953, { 0xa6, 0x2b, 0x46, 0x1e, 0x7f, 0xf3, 0xda, 0x1e } };
    static const GUID unknown = { 0, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } }, key = { 1, 2, 3, { 4 } };
    static const GUID wma9 = { 0x162, 0, 0x10, { 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 } }, wma8 = { 0x161, 0, 0x10, { 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 } },
                      aac = { 0x1610, 0, 0x10, { 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 } }, none = { 0x7777, 0, 0x10, { 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 } };
    static const struct { const GUID *g; const WCHAR *name; } kinds[] = { { &wma8, L"WMA 8" }, { &wma9, L"WMA 9 Pro" }, { &aac, L"AAC" }, { &none, L"none" } };
    HRESULT (WINAPI *attrs)(IMFAttributes **, UINT32) = (void *)GetProcAddress(LoadLibraryW(mf), "MFCreateAttributes");
    HRESULT (WINAPI *start)(ULONG, DWORD) = (void *)GetProcAddress(LoadLibraryW(mf), "MFStartup");
    FN(L"mf.dll", MFCreateTranscodeProfile, HRESULT, (prof **));
    FN(L"mf.dll", MFTranscodeGetAudioOutputAvailableTypes, HRESULT, (const GUID *, DWORD, IMFAttributes *, IMFCollection **));
    FN(L"mf.dll", MFCreateTranscodeTopology, HRESULT, (PVOID, PCWSTR, prof *, PVOID *));
    FN(L"mf.dll", MFCreateAggregateSource, HRESULT, (PVOID, PVOID *));
    FN(L"mfplay.dll", MFPCreateMediaPlayer, HRESULT, (PCWSTR, BOOL, DWORD, PVOID, HWND, PVOID *));
    IMFAttributes *a = NULL, *b;
    IMFCollection *c;
    PVOID x;
    prof *p = NULL;
    UINT32 v;
    DWORD n;
    HRESULT hr;
    unsigned i;
    if (!attrs || !start || !pMFCreateTranscodeProfile || bp_wine) return;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    EQ(start(bp_os() == 600 ? 0x10070 : 0x20070, 0), 0);
    EQ(pMFCreateTranscodeProfile(&p), 0);
    EQ(p->v->QueryInterface(p, &iid, &x), 0); EQ(x, p); p->v->Release(p);
    EQ(p->v->QueryInterface(p, &unknown, &x), 0); ((IUnknown *)x)->lpVtbl->Release(x);
    b = (IMFAttributes *)5;
    hr = p->v->Get0(p, &b);
    INFO(L"  nothing set: %x %p\r\n", hr, b);
    EQ(hr, 0); EQ(b, 0);
    attrs(&a, 1);
    a->lpVtbl->SetUINT32(a, &key, 7);
    EQ(p->v->Set0(p, a), 0); EQ(p->v->Set1(p, a), 0); EQ(p->v->Set2(p, a), 0);
    a->lpVtbl->SetUINT32(a, &key, 8);
    for (i = 0; i < 3; i++) {
        b = NULL; v = 0;
        EQ((i == 0 ? p->v->Get0 : i == 1 ? p->v->Get1 : p->v->Get2)(p, &b), 0);
        if (b) { b->lpVtbl->GetUINT32(b, &key, &v); INFO(L"  changed after it was set: %u, same object %d\r\n", v, b == a); b->lpVtbl->Release(b); }
    }
    hr = p->v->Set0(p, NULL);
    INFO(L"  set to nothing: %x\r\n", hr);
    b = NULL; hr = p->v->Get0(p, &b); INFO(L"  then: %x %p\r\n", hr, b); if (b) b->lpVtbl->Release(b);
    INFO(L"  get into nothing: %x\r\n", p->v->Get0(p, NULL));
    if (pMFTranscodeGetAudioOutputAvailableTypes) for (i = 0; i < 4; i++) {
        c = NULL; n = 0;
        hr = pMFTranscodeGetAudioOutputAvailableTypes(kinds[i].g, 0x3F /* all, also async and hardware */, NULL, &c);
        if (c) { c->lpVtbl->GetElementCount(c, &n); }
        INFO(L"  %s: %x, %u types\r\n", kinds[i].name, hr, n);
        if (i < 2) { EQ(hr, 0); OK(n > 5); }
        if (i == 3) EQ((DWORD)hr, 0xC00D36D5);
        if (n) {
            IMFMediaType *t = NULL;
            GUID g;
            static const GUID sub = { 0xf7e34c9a, 0x42e8, 0x4714, { 0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5 } };
            c->lpVtbl->GetElement(c, 0, (IUnknown **)&t);
            t->lpVtbl->GetGUID(t, &sub, &g);
            EQ(g.Data1, kinds[i].g->Data1);
            t->lpVtbl->Release(t);
        }
        if (c) c->lpVtbl->Release(c);
    }
    if (pMFCreateTranscodeTopology && bp_os() == 600) { x = &x; OK(pMFCreateTranscodeTopology(p, L"C:\\x.mp4", p, &x) < 0); EQ(x, 0); }
    if (pMFCreateAggregateSource && bp_os() == 600) { x = &x; OK(pMFCreateAggregateSource(p, &x) < 0); EQ(x, 0); }
    if (pMFPCreateMediaPlayer && bp_os() == 600) { x = &x; OK(pMFPCreateMediaPlayer(NULL, FALSE, 0, NULL, NULL, &x) < 0); EQ(x, 0); }
    a->lpVtbl->Release(a);
    EQ(p->v->Release(p), 0);
}
