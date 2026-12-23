/* dxvx_int.h - what the files of dxvx.dll share. dxvx.c says how it works. */
#ifndef DXVX_INT_H
#define DXVX_INT_H
#include "../common/vx.h"
#include <objbase.h>
#include <dxgi1_6.h>

#define DXE_INVALID_CALL ((HRESULT)0x887A0001L)     /* DXGI_ERROR_INVALID_CALL */
#define DXE_NOT_FOUND    ((HRESULT)0x887A0002L)     /* DXGI_ERROR_NOT_FOUND */
#define DXE_UNSUPPORTED  ((HRESULT)0x887A0004L)     /* DXGI_ERROR_UNSUPPORTED */
#define FL_WAITABLE ((UINT)DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT)
#define FL_TEARING  ((UINT)DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING)

#define DX_REL(o) do { if (o) { ((IUnknown *)(o))->lpVtbl->Release((IUnknown *)(o)); (o) = NULL; } } while (0)
static inline void *dx_zalloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
static inline void dx_free(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

extern const GUID dx_iid_unk, dx_iid_fac0, dx_iid_sc0;
BOOL dx_one_of(REFIID iid, const GUID *list, int n);
HMODULE dx_system(const WCHAR *dll);                /* a DLL of System32, loaded */

/* ---- Entries of Windows' own vtables, pointed at dxvx (hook.c) */
typedef HRESULT (STDMETHODCALLTYPE *dx_qi_fn)(void *, REFIID, void **);
BOOL dx_hook(void *obj, UINT slot, void *to);       /* <obj>'s class: method <slot> is <to> from now on */
BOOL dx_hook_qi(void *obj, void *to);               /* QueryInterface, also through the object's IUnknown */
void *dx_was(void *obj, void *to);                  /* the method that <to> stands in for, for this object */

/* ---- An interface Windows' object lacks (hook.c): "tear-off". The program sees one more interface
 * of the same object: QueryInterface, AddRef and Release are the object's own, so its identity
 * (IUnknown), its reference count and its end are Windows'. One per object. */
typedef struct dx_tear dx_tear;
struct dx_tear {
    const void *const *vt;                          /* what the program calls */
    IUnknown *real;                                 /* Windows' object; MUST stay 2nd (DX_GO_ON). No reference: it holds this one */
    const void *const *hold_vt;                     /* the IUnknown its private data holds */
    LONG refs;
    void (*done)(dx_tear *);                        /* the object is gone */
    dx_tear *next;
};
HRESULT STDMETHODCALLTYPE dx_tear_qi(dx_tear *t, REFIID iid, void **out);
ULONG STDMETHODCALLTYPE dx_tear_addref(dx_tear *t);
ULONG STDMETHODCALLTYPE dx_tear_release(dx_tear *t);
dx_tear *dx_find(void *real);
/* the one of <real> (an IDXGIObject), made if there is none: size bytes, zeroed, then init. NULL: no memory */
dx_tear *dx_tear_of(void *real, SIZE_T size, void (*init)(dx_tear *));

/* A method the object has: with its own pointer in place of the tear-off's, on to its vtable. */
#ifdef _WIN64
#define DX_GO_ON(n) __attribute__((naked)) static void go_on_##n(void) \
    { __asm__ volatile("movq 8(%%rcx), %%rcx\n\tmovq (%%rcx), %%rax\n\tjmpq *%c0(%%rax)" : : "i"((n) * 8)); }
#else
#define DX_GO_ON(n) __attribute__((naked)) static void go_on_##n(void) \
    { __asm__ volatile("movl 4(%%esp), %%eax\n\tmovl 4(%%eax), %%eax\n\tmovl %%eax, 4(%%esp)\n\t" \
                       "movl (%%eax), %%ecx\n\tjmpl *%c0(%%ecx)" : : "i"((n) * 4)); }
#endif
_Static_assert(offsetof(dx_tear, real) == sizeof(void *), "dx_tear.real");

/* ---- Swap chains (swapchain.c). Called for every new one: <lost> are the flags the program asked for
 * and Windows' chain does not have; <flip> is the flip model it asked for (DXGI_SWAP_EFFECT_FLIP_...) where the
 * chain copies instead, else 0; <no_card>: this PC has no graphics driver. */
HRESULT dx_chain_made(IDXGISwapChain *sc, UINT lost, UINT flip, BOOL no_card);

/* ---- The waitable object (frames.c) */
typedef struct dx_frames dx_frames;
dx_frames *dx_frames_new(UINT latency);
HANDLE dx_frames_handle(dx_frames *f);
void dx_frames_more(dx_frames *f, UINT n);
void dx_frames_shown(dx_frames *f, IDXGISwapChain *sc, UINT sync, BOOL no_blank);      /* after each Present */
void dx_frames_end(dx_frames *f);

#endif
