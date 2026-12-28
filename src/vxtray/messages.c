/* messages.c - the message boxes of programs VistaExt follows.
 *
 * A setup that fails usually says why in a message box, and nowhere else. The
 * automatic error reports keep those texts. The service cannot see windows
 * (it runs in a session of its own), so the tray icon, which runs on the
 * user's desktop, reads them: the caption, the text and the buttons - never
 * anything typed into a field. It asks first whether the program is one that
 * is followed. Every other program's box is read here and goes no further,
 * unless its caption is a refused program's path (refused_program) or its
 * words say this Windows is too old ("Windows Vista is not supported",
 * ../common/refusal.h): then the service hears of it (SAYSOLD), and once the
 * program has closed it is told a newer Windows from then on.
 *
 * Windows tells about a new dialog (EVENT_SYSTEM_DIALOGSTART). That event is
 * "not sent consistently by the system" (Microsoft Learn, Event Constants),
 * and programs draw boxes of their own, so a window coming to the front
 * (EVENT_SYSTEM_FOREGROUND) is looked at as well.
 *
 * A task dialog (Vista's newer message box) has no windows for its texts:
 * they are asked for the way a screen reader does (Microsoft Active
 * Accessibility, oleacc.dll, loaded only then). */
#define COBJMACROS
#include "vxtray_int.h"
#include <oleacc.h>
#include "../common/refusal.h"

#define LOOK_MS 300                  /* a box is there before its text is */
#define TEXTS   1400                 /* characters (a request holds 1023: cut there) */

static struct { HWND w; DWORD due; } g_look[16];     /* windows to look at */
static struct { HWND w; DWORD pid; } g_seen[16];
static int g_nseen;

static void text_of(HWND w, WCHAR *out, int cch)
{
    DWORD_PTR n = 0;
    out[0] = 0;
    if (!SendMessageTimeoutW(w, WM_GETTEXT, (WPARAM)cch, (LPARAM)out, SMTO_ABORTIFHUNG | SMTO_BLOCK, 500, &n)) out[0] = 0;
    out[cch - 1] = 0;
}

typedef struct { WCHAR t[TEXTS], buttons[300]; int controls; } box;

/* ---- a task dialog's texts ---------------------------------------------------- */
static const GUID iid_accessible = { 0x618736e0, 0x3c3d, 0x11cf, { 0x81, 0x0c, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
static struct {
    HRESULT (WINAPI *from_window)(HWND, DWORD, REFIID, void **);
    HRESULT (WINAPI *children)(IAccessible *, LONG, LONG, VARIANT *, LONG *);
    void (WINAPI *free_string)(BSTR);
    HRESULT (WINAPI *variant_clear)(VARIANT *);
} g_acc;

static HMODULE load_sys_dll(const WCHAR *name)
{
    WCHAR p[MAX_PATH];
    UINT n = GetSystemDirectoryW(p, MAX_PATH);
    if (!n || n >= MAX_PATH - 20) return NULL;
    vx_wcscatn(p, L"\\", MAX_PATH);
    vx_wcscatn(p, name, MAX_PATH);
    return LoadLibraryW(p);
}

static BOOL acc_ready(void)
{
    static BOOL tried;
    if (!tried) {
        HMODULE a = load_sys_dll(L"oleacc.dll"), o = load_sys_dll(L"oleaut32.dll"), c = load_sys_dll(L"ole32.dll");
        HRESULT (WINAPI *init)(void *, DWORD) = c ? (void *)GetProcAddress(c, "CoInitializeEx") : NULL;
        tried = TRUE;
        if (a && o && init && SUCCEEDED(init(NULL, COINIT_APARTMENTTHREADED))) {
            g_acc.from_window = (void *)GetProcAddress(a, "AccessibleObjectFromWindow");
            g_acc.children = (void *)GetProcAddress(a, "AccessibleChildren");
            g_acc.free_string = (void *)GetProcAddress(o, "SysFreeString");
            g_acc.variant_clear = (void *)GetProcAddress(o, "VariantClear");
        }
    }
    return g_acc.from_window && g_acc.children && g_acc.free_string;
}

/* static texts only: not the buttons (they are windows) nor anything typed */
static void free_variant_fields(VARIANT *v)
{
    if (g_acc.variant_clear) { g_acc.variant_clear(v); return; }
    if (V_VT(v) == VT_BSTR && V_BSTR(v)) { g_acc.free_string(V_BSTR(v)); V_BSTR(v) = NULL; }
    else if (V_VT(v) == VT_DISPATCH && V_DISPATCH(v)) { IDispatch_Release(V_DISPATCH(v)); V_DISPATCH(v) = NULL; }
    V_VT(v) = VT_EMPTY;
}

static void acc_text(IAccessible *a, VARIANT self, box *b)
{
    VARIANT role;
    BSTR s = NULL;
    vx_memset(&role, 0, sizeof(role));
    if (IAccessible_get_accRole(a, self, &role) != S_OK) { free_variant_fields(&role); return; }
    if (V_VT(&role) != VT_I4 || V_I4(&role) != ROLE_SYSTEM_STATICTEXT) { free_variant_fields(&role); return; }
    free_variant_fields(&role);
    if (IAccessible_get_accName(a, self, &s) == S_OK && s && s[0]) { vx_wcscatn(b->t, s, TEXTS); vx_wcscatn(b->t, L"\n", TEXTS); }
    if (s) g_acc.free_string(s);
}

static void acc_walk(IAccessible *a, box *b, int depth)
{
    VARIANT v[24], self;
    LONG n = 0, i;
    vx_memset(&self, 0, sizeof(self));
    V_VT(&self) = VT_I4;                                   /* CHILDID_SELF */
    acc_text(a, self, b);
    if (depth > 5 || FAILED(g_acc.children(a, 0, 24, v, &n))) return;
    for (i = 0; i < n; i++) {
        IAccessible *c = NULL;
        if (V_VT(&v[i]) == VT_I4) acc_text(a, v[i], b);
        else if (V_VT(&v[i]) == VT_DISPATCH && V_DISPATCH(&v[i])) {
            if (SUCCEEDED(IDispatch_QueryInterface(V_DISPATCH(&v[i]), &iid_accessible, (void **)&c)) && c) {
                acc_walk(c, b, depth + 1);
                IAccessible_Release(c);
            }
            IDispatch_Release(V_DISPATCH(&v[i]));
        } else {
            free_variant_fields(&v[i]);
        }
    }
}

static void task_dialog(HWND direct_ui, box *b)
{
    IAccessible *a = NULL;
    if (acc_ready() && SUCCEEDED(g_acc.from_window(direct_ui, (DWORD)OBJID_CLIENT, &iid_accessible, (void **)&a)) && a) {
        acc_walk(a, b, 0);
        IAccessible_Release(a);
    }
}

static BOOL CALLBACK each_child(HWND c, LPARAM lp)
{
    box *b = (box *)lp;
    WCHAR cls[40], t[900];
    if (!IsWindowVisible(c) || !GetClassNameW(c, cls, 40)) return TRUE;
    if (++b->controls > 60) return FALSE;
    if (!vx_wcsicmp(cls, L"Static")) {
        text_of(c, t, 900);
        if (t[0]) { vx_wcscatn(b->t, t, TEXTS); vx_wcscatn(b->t, L"\n", TEXTS); }
    } else if (!vx_wcsicmp(cls, L"DirectUIHWND")) {
        task_dialog(c, b);
    } else if (!vx_wcsicmp(cls, L"Button")) {
        text_of(c, t, 60);
        if (t[0]) { vx_wcscatn(b->buttons, L" [", 300); vx_wcscatn(b->buttons, t, 300); vx_wcscatn(b->buttons, L"]", 300); }
    }
    return TRUE;
}

/* Windows 7's and Vista's "... is not a valid Win32 application": a header that
 * asks for a newer Windows, refused before VistaExt can do anything, and not
 * in the event log. The box has nothing but the program's path as its caption
 * in every language. The service looks at that program like at one that could
 * not start, and says "start it again" if that helped. (In the folders it
 * watches, it has done so before; this is for the others.) */
static BOOL refused_program(HWND w)
{
    WCHAR req[MAX_PATH + 16], rep[64], cap[MAX_PATH];
    SIZE_T n;
    DWORD a;
    text_of(w, cap, MAX_PATH);
    n = vx_wcslen(cap);
    if (n < 8 || n > MAX_PATH - 2 || cap[1] != ':' || cap[2] != '\\' || vx_wcsicmp(cap + n - 4, L".exe")) return FALSE;
    a = GetFileAttributesW(cap);
    if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY)) return FALSE;
    vx_wcscpyn(req, L"REFUSED ", MAX_PATH + 16);
    vx_wcscatn(req, cap, MAX_PATH + 16);
    vx_pipe_call(req, rep, 64, 30000, FALSE);
    return TRUE;
}

static void look_at(HWND w)
{
    static box b;                    /* (one thread) */
    static WCHAR req[1023];
    WCHAR cls[40], cap[200], rep[64], num[24] = L"";
    DWORD pid = 0;
    BOOL tracked;
    int i;
    /* a dialog: a message box, or a setup's own small one */
    if (!IsWindowVisible(w) || !GetClassNameW(w, cls, 40) || vx_wcsicmp(cls, L"#32770")) return;
    GetWindowThreadProcessId(w, &pid);
    if (!pid || pid == GetCurrentProcessId()) return;
    for (i = 0; i < 16; i++) if (g_seen[i].w == w && g_seen[i].pid == pid) return;
    vx_cat_num(num, 24, pid);
    vx_wcscpyn(req, L"TRACKED ", 1023);
    vx_wcscatn(req, num, 1023);
    tracked = vx_pipe_call(req, rep, 64, 2000, FALSE) && rep[0] == '1';
    if (!tracked && refused_program(w)) {
        g_seen[g_nseen].w = w;
        g_seen[g_nseen].pid = pid;
        g_nseen = (g_nseen + 1) % 16;
        return;
    }
    g_seen[g_nseen].w = w;
    g_seen[g_nseen].pid = pid;
    g_nseen = (g_nseen + 1) % 16;
    vx_memset(&b, 0, sizeof(b));
    EnumChildWindows(w, each_child, (LPARAM)&b);
    if (b.controls > 12) return;     /* a wizard's page, not a message */
    text_of(w, cap, 200);
    if (!tracked) {
        /* a program VistaExt does not follow: only words that refuse this Windows leave this program */
        vx_wcscpyn(req, cap, 1023);
        vx_wcscatn(req, L"\n", 1023);
        vx_wcscatn(req, b.t, 1023);
        if (!vx_refusal_asks(req)) return;
        vx_wcscpyn(req, L"SAYSOLD ", 1023);
        vx_wcscatn(req, num, 1023);
        vx_wcscatn(req, L" ", 1023);
        vx_wcscatn(req, cap, 1023);
        vx_wcscatn(req, L"\n", 1023);
        vx_wcscatn(req, b.t, 1023);
        vx_pipe_call(req, rep, 64, 2000, FALSE);
        return;
    }
    if (!cap[0] && !b.t[0]) return;
    vx_wcscpyn(req, L"DIALOG ", 1023);
    vx_wcscatn(req, num, 1023);
    vx_wcscatn(req, L" ", 1023);
    vx_wcscatn(req, cap, 1023);
    vx_wcscatn(req, L"\n", 1023);
    vx_wcscatn(req, b.t, 900);       /* (room for the buttons) */
    vx_wcscatn(req, b.buttons, 1023);
    vx_pipe_call(req, rep, 64, 2000, FALSE);
}

static void CALLBACK on_window(HWINEVENTHOOK h, DWORD ev, HWND w, LONG obj, LONG child, DWORD tid, DWORD when)
{
    int i;
    if (!w || obj != OBJID_WINDOW) return;
    if (ev == EVENT_SYSTEM_FOREGROUND) game_front(w);
    for (i = 0; i < 16; i++) if (g_look[i].w == w) return;
    for (i = 0; i < 16; i++) if (!g_look[i].w) { g_look[i].w = w; g_look[i].due = GetTickCount() + LOOK_MS; return; }
}

static DWORD WINAPI messages_thread(LPVOID unused)
{
    HWINEVENTHOOK a, b;
    MSG msg;
    a = SetWinEventHook(EVENT_SYSTEM_DIALOGSTART, EVENT_SYSTEM_DIALOGSTART, NULL, on_window, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    b = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL, on_window, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    if (!a && !b) return 0;
    for (;;) {
        DWORD now = GetTickCount(), wait = INFINITE;
        int i;
        for (i = 0; i < 16; i++) {
            LONG left;
            if (!g_look[i].w) continue;
            if ((left = (LONG)(g_look[i].due - now)) <= 0) {
                HWND w = g_look[i].w;
                g_look[i].w = NULL;
                if (vx_setting(L"Reports", 1) && vx_setting(L"Enabled", 1)) look_at(w);
            } else if ((DWORD)left < wait) wait = (DWORD)left;
        }
        MsgWaitForMultipleObjects(0, NULL, FALSE, wait, QS_ALLINPUT);       /* (the hooks' calls come as messages) */
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    }
}

void watch_messages(void)
{
    HANDLE t = CreateThread(NULL, 0, messages_thread, NULL, 0, NULL);
    if (t) CloseHandle(t);
}
