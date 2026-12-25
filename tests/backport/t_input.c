/* ninput.dll: gestures from what pointers did (src/ninvx). Section "input". */
#include "bp.h"
#include <interactioncontext.h>
typedef struct { UINT32 t; float d; } CSP;
#define FNS(X) \
    X(CreateInteractionContext, (HINTERACTIONCONTEXT *)) X(DestroyInteractionContext, (HINTERACTIONCONTEXT)) \
    X(RegisterOutputCallbackInteractionContext, (HINTERACTIONCONTEXT, INTERACTION_CONTEXT_OUTPUT_CALLBACK, void *)) \
    X(GetPropertyInteractionContext, (HINTERACTIONCONTEXT, UINT32, UINT32 *)) X(SetPropertyInteractionContext, (HINTERACTIONCONTEXT, UINT32, UINT32)) \
    X(GetInteractionConfigurationInteractionContext, (HINTERACTIONCONTEXT, UINT32, void *)) X(SetInteractionConfigurationInteractionContext, (HINTERACTIONCONTEXT, UINT32, const void *)) \
    X(GetInertiaParameterInteractionContext, (HINTERACTIONCONTEXT, UINT32, float *)) X(SetInertiaParameterInteractionContext, (HINTERACTIONCONTEXT, UINT32, float)) \
    X(GetMouseWheelParameterInteractionContext, (HINTERACTIONCONTEXT, UINT32, float *)) X(SetMouseWheelParameterInteractionContext, (HINTERACTIONCONTEXT, UINT32, float)) \
    X(GetCrossSlideParameterInteractionContext, (HINTERACTIONCONTEXT, UINT32, float *)) X(SetCrossSlideParametersInteractionContext, (HINTERACTIONCONTEXT, UINT32, const CSP *)) \
    X(SetPivotInteractionContext, (HINTERACTIONCONTEXT, float, float, float)) X(AddPointerInteractionContext, (HINTERACTIONCONTEXT, UINT32)) \
    X(RemovePointerInteractionContext, (HINTERACTIONCONTEXT, UINT32)) X(GetStateInteractionContext, (HINTERACTIONCONTEXT, const POINTER_INFO *, UINT32 *)) \
    X(ProcessPointerFramesInteractionContext, (HINTERACTIONCONTEXT, UINT32, UINT32, const POINTER_INFO *)) X(BufferPointerPacketsInteractionContext, (HINTERACTIONCONTEXT, UINT32, const POINTER_INFO *)) \
    X(ProcessBufferedPacketsInteractionContext, (HINTERACTIONCONTEXT)) X(ProcessInertiaInteractionContext, (HINTERACTIONCONTEXT)) \
    X(StopInteractionContext, (HINTERACTIONCONTEXT)) X(ResetInteractionContext, (HINTERACTIONCONTEXT))
#define DECL(n, a) static HRESULT (WINAPI *p##n) a;
FNS(DECL)

static INTERACTION_CONTEXT_OUTPUT g_out[200];
static int g_n;
static void CALLBACK told(void *data, const INTERACTION_CONTEXT_OUTPUT *o) { if (data == (void *)0x55 && g_n < 200) g_out[g_n++] = *o; }
static int count(UINT32 id, UINT32 flags) { int i, k = 0; for (i = 0; i < g_n; i++) if (g_out[i].interactionId == id && g_out[i].interactionFlags == flags) k++; return k; }
static void show(const WCHAR *what)
{
    int i;
    INFO(L"  %s:", what);
    for (i = 0; i < g_n && i < 24; i++) INFO(L" %u/%u", g_out[i].interactionId, g_out[i].interactionFlags);
    INFO(L"\r\n");
}
static BOOL near_(float a, double b) { double d = a - b; return d < 0.02 && d > -0.02; }

static DWORD g_t;
static UINT32 g_frame;
static POINTER_INFO ptr(UINT32 id, UINT32 type, UINT32 flags, int x, int y)
{
    POINTER_INFO p;
    LARGE_INTEGER f;
    vx_memset(&p, 0, sizeof(p));
    p.pointerType = type; p.pointerId = id; p.frameId = g_frame; p.pointerFlags = flags;
    p.ptPixelLocation.x = p.ptPixelLocationRaw.x = x; p.ptPixelLocation.y = p.ptPixelLocationRaw.y = y;
    p.ptHimetricLocation.x = p.ptHimetricLocationRaw.x = x * 2540 / 96; p.ptHimetricLocation.y = p.ptHimetricLocationRaw.y = y * 2540 / 96;
    p.dwTime = g_t; p.historyCount = 1;
    QueryPerformanceFrequency(&f);
    p.PerformanceCount = (UINT64)f.QuadPart * g_t / 1000;
    return p;
}
#define DOWN (POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_PRIMARY | POINTER_FLAG_FIRSTBUTTON | POINTER_FLAG_NEW)
#define RIGHT (POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_PRIMARY | POINTER_FLAG_SECONDBUTTON)
#define MOVE (POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_PRIMARY | POINTER_FLAG_FIRSTBUTTON)
#define UP (POINTER_FLAG_UP | POINTER_FLAG_INRANGE | POINTER_FLAG_PRIMARY)
static void one(HINTERACTIONCONTEXT c, UINT32 type, UINT32 flags, int x, int y, DWORD later)
{
    POINTER_INFO p;
    g_t += later; g_frame++;
    p = ptr(1, type, flags, x, y);
    if (pProcessPointerFramesInteractionContext(c, 1, 1, &p)) OK(!"ProcessPointerFrames");
}
static void two(HINTERACTIONCONTEXT c, UINT32 f1, int x1, int y1, UINT32 f2, int x2, int y2, DWORD later)
{
    POINTER_INFO p[2];
    g_t += later; g_frame++;
    p[0] = ptr(1, PT_TOUCH, f1, x1, y1); p[1] = ptr(2, PT_TOUCH, f2, x2, y2);
    if (pProcessPointerFramesInteractionContext(c, 1, 2, p)) OK(!"ProcessPointerFrames");
}
static HINTERACTIONCONTEXT with(UINT32 id, UINT32 flags, UINT32 id2, UINT32 flags2)
{
    HINTERACTIONCONTEXT c = NULL;
    INTERACTION_CONTEXT_CONFIGURATION conf[2] = { { id, flags }, { id2, flags2 } };
    EQ(pCreateInteractionContext(&c), S_OK);
    EQ(pSetPropertyInteractionContext(c, 3, 0), S_OK);
    EQ(pSetInteractionConfigurationInteractionContext(c, id2 ? 2 : 1, conf), S_OK);
    EQ(pRegisterOutputCallbackInteractionContext(c, told, (void *)0x55), S_OK);
    g_n = 0;
    g_t += 5000;
    return c;
}
static void pump(DWORD ms)
{
    DWORD t = GetTickCount();
    MSG m;
    while (GetTickCount() - t < ms) { while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m); Sleep(5); }
}

void t_input(void)
{
    HINTERACTIONCONTEXT c;
    UINT32 v, i;
    float f;
    double x;
    BOOL all = TRUE;
    INTERACTION_CONTEXT_CONFIGURATION conf[2] = { { 0 } };
#define LOAD(n, a) if (!(p##n = (void *)bp_get(L"ninput.dll", #n))) all = FALSE;
    if (bp_vx && !bp_load(L"romvx.dll")) { INFO(L"  not in this build: Windows 8 has it\r\n"); return; }
    FNS(LOAD)
    if (!all) return;
    g_t = GetTickCount();

    /* what Windows' own answers (Wine's tests of ninput.dll, seen on Windows) */
    EQ(pCreateInteractionContext(NULL), E_POINTER); EQ(pDestroyInteractionContext(NULL), E_HANDLE);
    EQ(pCreateInteractionContext(&c), S_OK);
    for (i = 1; i <= 3; i++) { v = 9; EQ(pGetPropertyInteractionContext(c, i, &v), S_OK); EQ(v, 1); EQ(pSetPropertyInteractionContext(c, i, 0), S_OK); EQ(pGetPropertyInteractionContext(c, i, &v), S_OK); EQ(v, 0); EQ(pSetPropertyInteractionContext(c, i, 2), E_INVALIDARG); }
    EQ(pGetPropertyInteractionContext(c, 4, &v), E_INVALIDARG); EQ(pGetPropertyInteractionContext(c, 3, NULL), E_POINTER); EQ(pGetPropertyInteractionContext(NULL, 3, &v), E_HANDLE);
    EQ(pGetInteractionConfigurationInteractionContext(c, 0, conf), S_OK); EQ(pGetInteractionConfigurationInteractionContext(c, 1, NULL), E_POINTER);
    EQ(pGetInteractionConfigurationInteractionContext(c, 1, conf), E_INVALIDARG);
    EQ(pSetInteractionConfigurationInteractionContext(c, 0, NULL), E_INVALIDARG); EQ(pSetInteractionConfigurationInteractionContext(c, 1, NULL), E_POINTER);
    conf[0].interactionId = 7; EQ(pSetInteractionConfigurationInteractionContext(c, 1, conf), E_INVALIDARG);
    conf[0].interactionId = 1; conf[0].enable = 0x1F; EQ(pSetInteractionConfigurationInteractionContext(c, 1, conf), S_OK);
    conf[0].enable = 0; EQ(pGetInteractionConfigurationInteractionContext(c, 1, conf), S_OK); EQ(conf[0].enable, 0x1F);
    EQ(pBufferPointerPacketsInteractionContext(c, 0, NULL), E_INVALIDARG); EQ(pBufferPointerPacketsInteractionContext(c, 1, NULL), E_POINTER); EQ(pBufferPointerPacketsInteractionContext(NULL, 1, NULL), E_HANDLE);
    EQ(pGetStateInteractionContext(c, NULL, &v), S_OK); EQ(v, 0); EQ(pGetStateInteractionContext(c, NULL, NULL), E_POINTER);
    EQ(pProcessBufferedPacketsInteractionContext(c), S_OK); EQ(pProcessBufferedPacketsInteractionContext(NULL), E_HANDLE); EQ(pProcessInertiaInteractionContext(c), S_OK);
    /* the parameters (Windows' defaults are printed, to compare) */
    for (i = 1; i <= 6; i++) { f = 0; EQ(pGetInertiaParameterInteractionContext(c, i, &f), S_OK); INFO(L"  inertia %u: %d /1000000\r\n", i, f > 2000 ? -1 : (int)(f * 1000000)); }
    for (i = 1; i <= 6; i++) { f = 0; EQ(pGetMouseWheelParameterInteractionContext(c, i, &f), S_OK); INFO(L"  wheel %u: %d /1000\r\n", i, (int)(f * 1000)); }
    for (i = 0; i < 4; i++) { f = 0; EQ(pGetCrossSlideParameterInteractionContext(c, i, &f), S_OK); INFO(L"  cross slide %u: %d /1000\r\n", i, (int)(f * 1000)); }
    EQ(pSetInertiaParameterInteractionContext(c, 1, 0.5f), S_OK); EQ(pGetInertiaParameterInteractionContext(c, 1, &f), S_OK); OK(f == 0.5f);
    EQ(pSetMouseWheelParameterInteractionContext(c, 2, 30), S_OK); EQ(pGetMouseWheelParameterInteractionContext(c, 2, &f), S_OK); OK(f == 30);
    EQ(pGetInertiaParameterInteractionContext(c, 7, &f), E_INVALIDARG); EQ(pGetMouseWheelParameterInteractionContext(c, 0, &f), E_INVALIDARG);
    EQ(pResetInteractionContext(c), S_OK); conf[0].enable = 9; EQ(pGetInteractionConfigurationInteractionContext(c, 1, conf), S_OK); EQ(conf[0].enable, 0);
    EQ(pDestroyInteractionContext(c), S_OK);

    /* tap, double tap, right tap */
    c = with(INTERACTION_ID_TAP, 3, INTERACTION_ID_SECONDARY_TAP, 1);
    one(c, PT_TOUCH, DOWN, 100, 200, 0); EQ(g_n, 0); EQ(pGetStateInteractionContext(c, NULL, &v), S_OK); EQ(v, 1);
    one(c, PT_TOUCH, UP, 101, 200, 60);
    show(L"tap"); EQ(count(2, 0), 1); EQ(g_n, 1); EQ(g_out[0].arguments.tap.count, 1); EQ(g_out[0].inputType, PT_TOUCH); OK(near_(g_out[0].y, 200));
    EQ(pGetStateInteractionContext(c, NULL, &v), S_OK); EQ(v, 2);
    one(c, PT_TOUCH, DOWN, 102, 200, 60); one(c, PT_TOUCH, UP, 102, 200, 60);
    EQ(g_n, 2); EQ(g_out[1].arguments.tap.count, 2);
    one(c, PT_TOUCH, DOWN, 102, 200, 60); one(c, PT_TOUCH, UP, 102, 200, 60);
    EQ(g_n, 3); EQ(g_out[2].arguments.tap.count, 1);    /* a third one starts over */
    pump(700); EQ(pGetStateInteractionContext(c, NULL, &v), S_OK); EQ(v, 0);
    g_n = 0; g_t += 3000; one(c, PT_MOUSE, RIGHT, 10, 10, 0); one(c, PT_MOUSE, UP, 10, 10, 50);
    show(L"right tap"); EQ(count(3, 0), 1); EQ(g_n, 1);
    g_n = 0; g_t += 3000; one(c, PT_TOUCH, DOWN, 100, 200, 0); one(c, PT_TOUCH, MOVE, 180, 200, 40); one(c, PT_TOUCH, UP, 180, 200, 40);
    EQ(g_n, 0);                                         /* that was no tap */
    pDestroyInteractionContext(c);

    /* only the pointers that were added, when filtered */
    c = with(INTERACTION_ID_TAP, 1, 0, 0);
    pSetPropertyInteractionContext(c, 3, 1);
    one(c, PT_TOUCH, DOWN, 100, 200, 0); one(c, PT_TOUCH, UP, 100, 200, 60); EQ(g_n, 0);
    EQ(pAddPointerInteractionContext(c, 1), S_OK); g_t += 3000;
    one(c, PT_TOUCH, DOWN, 100, 200, 0); one(c, PT_TOUCH, UP, 100, 200, 60); EQ(g_n, 1);
    EQ(pRemovePointerInteractionContext(c, 1), S_OK); g_t += 3000;
    one(c, PT_TOUCH, DOWN, 100, 200, 0); one(c, PT_TOUCH, UP, 100, 200, 60); EQ(g_n, 1);
    pDestroyInteractionContext(c);

    /* hold: told while the finger rests, without further input; then a right tap */
    c = with(INTERACTION_ID_HOLD, 1, INTERACTION_ID_SECONDARY_TAP, 1);
    g_t = GetTickCount(); one(c, PT_TOUCH, DOWN, 100, 200, 0); pump(200); EQ(g_n, 0); pump(1500);
    show(L"hold"); EQ(count(4, 1), 1); g_t = GetTickCount(); one(c, PT_TOUCH, UP, 100, 200, 0);
    EQ(count(4, 2), 1); EQ(count(3, 0), 1); EQ(g_n, 3);
    g_n = 0; g_t = GetTickCount() + 3000; one(c, PT_TOUCH, DOWN, 100, 200, 0); pump(1500); one(c, PT_TOUCH, MOVE, 200, 200, 1500); one(c, PT_TOUCH, UP, 200, 200, 10);
    EQ(count(4, 1), 1); EQ(count(4, 6), 1); EQ(count(3, 0), 0);
    pDestroyInteractionContext(c);

    /* a finger moves the thing: exactly, and with the first bit taken off */
    c = with(INTERACTION_ID_MANIPULATION, 0x1 | 0x2 | 0x4 | 0x400, 0, 0);
    one(c, PT_TOUCH, DOWN, 100, 100, 0);
    for (i = 1; i <= 5; i++) one(c, PT_TOUCH, MOVE, 100 + i * 20, 100 + i * 10, 200);
    one(c, PT_TOUCH, UP, 200, 150, 500);
    show(L"move"); EQ(count(1, 1), 1); EQ(count(1, 2), 1); EQ(g_out[0].interactionFlags, 1); EQ(g_out[g_n - 1].interactionFlags, 2);
    OK(near_(g_out[g_n - 1].arguments.manipulation.cumulative.translationX, 100)); OK(near_(g_out[g_n - 1].arguments.manipulation.cumulative.translationY, 50));
    OK(near_(g_out[g_n - 1].arguments.manipulation.cumulative.scale, 1));
    for (x = 0, i = 0; i < (UINT32)g_n; i++) x += g_out[i].arguments.manipulation.delta.translationX;
    OK(near_((float)x, 100));                           /* the deltas make up the whole */
    conf[0].interactionId = 1; conf[0].enable = 0x1 | 0x2; pSetInteractionConfigurationInteractionContext(c, 1, conf);
    g_n = 0; g_t += 3000; one(c, PT_TOUCH, DOWN, 100, 100, 0);
    for (i = 1; i <= 5; i++) one(c, PT_TOUCH, MOVE, 100 + i * 20, 100 + i * 10, 200);
    one(c, PT_TOUCH, UP, 200, 150, 500);
    f = g_out[g_n - 1].arguments.manipulation.cumulative.translationX; INFO(L"  not exact: %d /1000 of 100\r\n", (int)(f * 1000));
    OK(f > 60 && f < 100); OK(near_(g_out[g_n - 1].arguments.manipulation.cumulative.translationY, 0));
    /* cancelled by the program, with and without a word; and by the system */
    g_n = 0; g_t += 3000; one(c, PT_TOUCH, DOWN, 100, 100, 0); one(c, PT_TOUCH, MOVE, 200, 100, 100);
    EQ(pStopInteractionContext(c), S_OK); EQ(count(1, 6), 1); EQ(pGetStateInteractionContext(c, NULL, &v), S_OK); EQ(v, 0);
    g_n = 0; g_t += 3000; one(c, PT_TOUCH, UP, 200, 100, 10); g_n = 0;
    one(c, PT_TOUCH, DOWN, 100, 100, 1000); one(c, PT_TOUCH, MOVE, 200, 100, 100); one(c, PT_TOUCH, POINTER_FLAG_CANCELED | POINTER_FLAG_UP, 200, 100, 10);
    OK(g_n && (g_out[g_n - 1].interactionFlags & 2));
    g_n = 0; one(c, PT_TOUCH, DOWN, 100, 100, 3000); one(c, PT_TOUCH, MOVE, 200, 100, 100); i = g_n; EQ(pResetInteractionContext(c), S_OK); EQ(g_n, i);
    pDestroyInteractionContext(c);

    /* two fingers: twice as far apart, and a quarter turn */
    c = with(INTERACTION_ID_MANIPULATION, 0x1F | 0x400, 0, 0);
    two(c, DOWN, 100, 100, DOWN & ~POINTER_FLAG_PRIMARY, 200, 100, 0);
    for (i = 1; i <= 10; i++) two(c, MOVE, 100 - i * 5, 100, MOVE, 200 + i * 5, 100, 100);
    two(c, UP, 50, 100, UP, 250, 100, 500);
    show(L"pinch"); OK(near_(g_out[g_n - 1].arguments.manipulation.cumulative.scale, 2)); OK(near_(g_out[g_n - 1].arguments.manipulation.cumulative.translationX, 0));
    x = g_out[g_n - 1].arguments.manipulation.cumulative.expansion; INFO(L"  expansion %d /1000 of 100\r\n", (int)(x * 1000)); OK(near_((float)x, 100));
    g_n = 0; g_t += 3000;
    two(c, DOWN, 100, 100, DOWN & ~POINTER_FLAG_PRIMARY, 300, 100, 0);
    two(c, MOVE, 129, 29, MOVE, 271, 171, 100); two(c, MOVE, 200, 0, MOVE, 200, 200, 100); two(c, UP, 200, 0, UP, 200, 200, 500);
    OK(near_(g_out[g_n - 1].arguments.manipulation.cumulative.rotation, 1.5708)); OK(near_(g_out[g_n - 1].arguments.manipulation.cumulative.scale, 1));
    pDestroyInteractionContext(c);

    /* thrown: it goes on, slower and slower, and stops where it was told to */
    c = with(INTERACTION_ID_MANIPULATION, 0x1 | 0x2 | 0x4 | 0x20 | 0x400, 0, 0);
    EQ(pSetInertiaParameterInteractionContext(c, 2 /* DISPLACEMENT */, 150), S_OK);
    one(c, PT_TOUCH, DOWN, 100, 100, 0);
    for (i = 1; i <= 10; i++) one(c, PT_TOUCH, MOVE, 100 + i * 10, 100, 10);
    one(c, PT_TOUCH, UP, 200, 100, 5);
    show(L"thrown"); OK(count(1, 8) >= 1); EQ(count(1, 2), 0); EQ(pGetStateInteractionContext(c, NULL, &v), S_OK); EQ(v, 1);
    f = g_out[g_n - 1].arguments.manipulation.veolcity.velocityX; INFO(L"  speed %d /1000\r\n", (int)(f * 1000)); OK(f > 0.8 && f < 1.2);
    for (i = 0; i < 300 && !count(1, 10); i++) { Sleep(10); g_n = 0; pProcessInertiaInteractionContext(c); }
    EQ(count(1, 10), 1); f = g_out[0].arguments.manipulation.cumulative.translationX; INFO(L"  it went %d /1000\r\n", (int)(f * 1000));
    { HDC dc = GetDC(NULL); x = 100 + 150.0 * GetDeviceCaps(dc, LOGPIXELSX) / 96; ReleaseDC(NULL, dc); } OK(f > x - 3 && f < x + 3);
    EQ(pGetStateInteractionContext(c, NULL, &v), S_OK); EQ(v, 0); g_n = 0; pProcessInertiaInteractionContext(c); EQ(g_n, 0);
    /* a finger that rests before it leaves throws nothing */
    g_n = 0; g_t += 3000; one(c, PT_TOUCH, DOWN, 100, 100, 0);
    for (i = 1; i <= 5; i++) one(c, PT_TOUCH, MOVE, 100 + i * 10, 100, 10);
    for (i = 1; i <= 15; i++) one(c, PT_TOUCH, MOVE, 150, 100, 10);
    one(c, PT_TOUCH, UP, 150, 100, 5);
    EQ(count(1, 8), 0); EQ(count(1, 2), 1);
    pDestroyInteractionContext(c);
    /* rails: nearly level is level */
    c = with(INTERACTION_ID_MANIPULATION, 0x1 | 0x2 | 0x4 | 0x100 | 0x400, 0, 0);
    one(c, PT_TOUCH, DOWN, 100, 100, 0); one(c, PT_TOUCH, MOVE, 150, 105, 50); one(c, PT_TOUCH, MOVE, 200, 112, 50); one(c, PT_TOUCH, UP, 200, 112, 500);
    EQ(g_out[0].arguments.manipulation.railsState, 2); OK(near_(g_out[g_n - 1].arguments.manipulation.cumulative.translationY, 0)); OK(near_(g_out[g_n - 1].arguments.manipulation.cumulative.translationX, 100));
    pDestroyInteractionContext(c);

    /* the mouse drags; a finger slides across */
    c = with(INTERACTION_ID_DRAG, 1, 0, 0);
    one(c, PT_MOUSE, DOWN, 100, 100, 0); one(c, PT_MOUSE, MOVE, 150, 100, 50); one(c, PT_MOUSE, MOVE, 170, 100, 50); one(c, PT_MOUSE, UP, 170, 100, 50);
    show(L"drag"); EQ(count(5, 1), 1); EQ(count(5, 0), 1); EQ(count(5, 2), 1); EQ(g_n, 3); OK(near_(g_out[2].x, 170));
    pDestroyInteractionContext(c);
    c = with(INTERACTION_ID_CROSS_SLIDE, 0x1 | 0x2 | 0x4 | 0x20, INTERACTION_ID_MANIPULATION, 0x1 | 0x4 | 0x400);
    { CSP p = { 0, 40 }, bad = { 5, 1 }; EQ(pSetCrossSlideParametersInteractionContext(c, 1, &bad), E_INVALIDARG); EQ(pSetCrossSlideParametersInteractionContext(c, 1, &p), S_OK); EQ(pGetCrossSlideParameterInteractionContext(c, 0, &f), S_OK); OK(f == 40); }
    one(c, PT_TOUCH, DOWN, 100, 100, 0); one(c, PT_TOUCH, MOVE, 120, 100, 50); one(c, PT_TOUCH, MOVE, 200, 100, 50); one(c, PT_TOUCH, UP, 200, 100, 50);
    show(L"cross slide"); EQ(count(6, 1), 1); EQ(count(6, 2), 1); EQ(count(1, 1), 0); EQ(g_out[0].arguments.crossSlide.flags, 0); EQ(g_out[1].arguments.crossSlide.flags, 1);
    g_n = 0; g_t += 3000; one(c, PT_TOUCH, DOWN, 100, 100, 0); one(c, PT_TOUCH, MOVE, 100, 160, 50); one(c, PT_TOUCH, UP, 100, 160, 500);
    EQ(count(6, 1), 0); EQ(count(1, 1), 1);
    pDestroyInteractionContext(c);

    /* the wheel, and what was buffered (newest first) */
    c = with(INTERACTION_ID_MANIPULATION, 0x1F, 0, 0);
    { POINTER_INFO p = ptr(1, PT_MOUSE, POINTER_FLAG_WHEEL | POINTER_FLAG_INRANGE | POINTER_FLAG_PRIMARY, 100, 100);
      p.InputData = 120; EQ(pProcessPointerFramesInteractionContext(c, 1, 1, &p), S_OK); show(L"wheel");
      for (x = 0, i = 0; i < (UINT32)g_n; i++) x += g_out[i].arguments.manipulation.delta.translationY; INFO(L"  %d /1000\r\n", (int)(x * 1000)); OK(x > 0); }
    pDestroyInteractionContext(c);
    c = with(INTERACTION_ID_TAP, 1, 0, 0);
    { POINTER_INFO p[2]; g_frame++; p[1] = ptr(1, PT_TOUCH, DOWN, 5, 5); g_t += 50; g_frame++; p[0] = ptr(1, PT_TOUCH, UP, 5, 5);
      EQ(pBufferPointerPacketsInteractionContext(c, 2, p), S_OK); EQ(g_n, 0); EQ(pProcessBufferedPacketsInteractionContext(c), S_OK); EQ(count(2, 0), 1);
      EQ(pProcessBufferedPacketsInteractionContext(c), S_OK); EQ(g_n, 1); }
    pDestroyInteractionContext(c);
}
