/* frames.c - IDXGISwapChain2's waitable object before Windows 8.1: "a waitable handle that signals when the DXGI
 * adapter has finished presenting a new frame". Programs wait for it before each frame they draw, so that no more
 * than one (SetMaximumFrameLatency) is on its way; some look at it without waiting and leave the
 * window alone while it is not signalled (OBS). Signalled at once, it would promise a free queue
 * that is not free, and Present would block instead.
 *
 * As in Windows 8.1 it is a semaphore (16 at most). A thread, made when the program asks for the handle, counts
 * each presented frame off when it has been shown: DwmFlush "waits for any queued DirectX changes that were
 * queued by the calling application to be drawn to the screen"; without the Desktop Window Manager (Vista and 7
 * can turn it off; full screen) it is the next vertical blank of the chain's screen. */
#include "dxvx_int.h"

#define MAX_FRAMES 16
struct dx_frames {
    LONG refs;                  /* the chain's and the thread's */
    HANDLE sem, work;
    volatile LONG stop;
    CRITICAL_SECTION lock;
    struct { IDXGIOutput *screen; UINT blanks; } q[MAX_FRAMES];     /* oldest first; screen NULL: ask the window manager */
    UINT n;
};
static HRESULT (WINAPI *g_dwm_flush)(void);
static HRESULT (WINAPI *g_dwm_on)(BOOL *);

static void drop(dx_frames *f)
{
    if (InterlockedDecrement(&f->refs)) return;
    while (f->n) { f->n--; DX_REL(f->q[f->n].screen); }
    CloseHandle(f->sem);
    CloseHandle(f->work);
    DeleteCriticalSection(&f->lock);
    dx_free(f);
}

static void one_blank(IDXGIOutput *screen)
{
    if (FAILED(screen ? screen->lpVtbl->WaitForVBlank(screen) : g_dwm_flush ? g_dwm_flush() : E_NOTIMPL)) Sleep(16);    /* (a sleeping screen) */
}

static DWORD WINAPI counter(void *arg)
{
    dx_frames *f = (dx_frames *)arg;
    while (WaitForSingleObject(f->work, INFINITE) == WAIT_OBJECT_0 && !f->stop) {
        for (;;) {
            IDXGIOutput *screen = NULL;
            UINT blanks = 0, done = 0, i;
            EnterCriticalSection(&f->lock);
            if (f->n) {
                blanks = f->q[0].blanks;
                screen = f->q[0].screen;
                /* a frame that waits for no blank is replaced by the next one: they are done together */
                for (done = 1; done < f->n && !blanks && !f->q[done].blanks; done++) DX_REL(f->q[done].screen);
                for (i = done; i < f->n; i++) f->q[i - done] = f->q[i];
                f->n -= done;
            }
            LeaveCriticalSection(&f->lock);
            if (!done || f->stop) { DX_REL(screen); break; }
            for (i = 0; i < (blanks ? blanks : 1) && !f->stop; i++) one_blank(screen);
            DX_REL(screen);
            while (done--) ReleaseSemaphore(f->sem, 1, NULL);       /* (fails at 16: a program that does not wait) */
        }
    }
    drop(f);
    return 0;
}

dx_frames *dx_frames_new(UINT latency)
{
    dx_frames *f = dx_zalloc(sizeof(*f));
    HANDLE t = NULL;
    if (!f) return NULL;
    if (!g_dwm_flush) {
        HMODULE d = dx_system(L"dwmapi.dll");
        if (d) g_dwm_on = (HRESULT (WINAPI *)(BOOL *))(void *)GetProcAddress(d, "DwmIsCompositionEnabled");
        if (d) g_dwm_flush = (HRESULT (WINAPI *)(void))(void *)GetProcAddress(d, "DwmFlush");
    }
    InitializeCriticalSection(&f->lock);
    f->refs = 2;
    f->sem = CreateSemaphoreW(NULL, (LONG)latency, MAX_FRAMES, NULL);
    f->work = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (f->sem && f->work) t = CreateThread(NULL, 64 * 1024, counter, f, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (t) { CloseHandle(t); return f; }
    if (f->sem) CloseHandle(f->sem);
    if (f->work) CloseHandle(f->work);
    DeleteCriticalSection(&f->lock);
    dx_free(f);
    return NULL;
}

/* "When you are done with the handle, use CloseHandle": the program's own */
HANDLE dx_frames_handle(dx_frames *f)
{
    HANDLE h = NULL;
    DuplicateHandle(GetCurrentProcess(), f->sem, GetCurrentProcess(), &h, 0, FALSE, DUPLICATE_SAME_ACCESS);
    return h;
}

void dx_frames_more(dx_frames *f, UINT n) { while (n--) ReleaseSemaphore(f->sem, 1, NULL); }

void dx_frames_shown(dx_frames *f, IDXGISwapChain *sc, UINT sync, BOOL no_blank)
{
    IDXGIOutput *screen = NULL;
    BOOL full = FALSE, dwm = FALSE;
    sc->lpVtbl->GetFullscreenState(sc, &full, NULL);
    if (no_blank) ;                                 /* (swapchain.c, blank_due) */
    else if (full || !g_dwm_on || FAILED(g_dwm_on(&dwm)) || !dwm) sc->lpVtbl->GetContainingOutput(sc, &screen);
    EnterCriticalSection(&f->lock);
    if (f->n < MAX_FRAMES) {
        f->q[f->n].screen = screen;
        f->q[f->n++].blanks = sync;
        screen = NULL;
    }
    LeaveCriticalSection(&f->lock);
    DX_REL(screen);                                 /* (16 on their way already: the program does not wait) */
    SetEvent(f->work);
}

void dx_frames_end(dx_frames *f)
{
    InterlockedExchange(&f->stop, 1);
    SetEvent(f->work);
    drop(f);
}
