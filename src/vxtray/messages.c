/* messages.c - the message boxes of programs VistaExt follows.
 *
 * A setup that fails usually says why in a message box, and nowhere else. The
 * automatic error reports keep those texts. The service cannot see windows
 * (it runs in a session of its own), so the tray icon, which runs on the
 * user's desktop, reads them: the caption, the text and the buttons - never
 * anything typed into a field. It asks first whether the program is one that
 * is followed; the windows of every other program are left alone.
 *
 * Windows tells about a new dialog (EVENT_SYSTEM_DIALOGSTART). That event is
 * "not sent consistently by the system" (Microsoft Learn, Event Constants),
 * and programs draw boxes of their own, so a window coming to the front
 * (EVENT_SYSTEM_FOREGROUND) is looked at as well. */
#include "vxtray_int.h"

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

static BOOL CALLBACK each_child(HWND c, LPARAM lp)
{
    box *b = (box *)lp;
    WCHAR cls[40], t[900];
    if (!IsWindowVisible(c) || !GetClassNameW(c, cls, 40)) return TRUE;
    if (++b->controls > 60) return FALSE;
    if (!vx_wcsicmp(cls, L"Static")) {
        text_of(c, t, 900);
        if (t[0]) { vx_wcscatn(b->t, t, TEXTS); vx_wcscatn(b->t, L"\n", TEXTS); }
    } else if (!vx_wcsicmp(cls, L"Button")) {
        text_of(c, t, 60);
        if (t[0]) { vx_wcscatn(b->buttons, L" [", 300); vx_wcscatn(b->buttons, t, 300); vx_wcscatn(b->buttons, L"]", 300); }
    }
    return TRUE;
}

static void look_at(HWND w)
{
    static box b;                    /* (one thread) */
    static WCHAR req[1023];
    WCHAR cls[40], cap[200], rep[64], num[24] = L"";
    DWORD pid = 0;
    int i;
    /* a dialog: a message box, or a setup's own small one */
    if (!IsWindowVisible(w) || !GetClassNameW(w, cls, 40) || vx_wcsicmp(cls, L"#32770")) return;
    GetWindowThreadProcessId(w, &pid);
    if (!pid || pid == GetCurrentProcessId()) return;
    for (i = 0; i < 16; i++) if (g_seen[i].w == w && g_seen[i].pid == pid) return;
    vx_cat_num(num, 24, pid);
    vx_wcscpyn(req, L"TRACKED ", 1023);
    vx_wcscatn(req, num, 1023);
    if (!vx_pipe_call(req, rep, 64, 2000, FALSE) || rep[0] != '1') return;
    g_seen[g_nseen].w = w;
    g_seen[g_nseen].pid = pid;
    g_nseen = (g_nseen + 1) % 16;
    vx_memset(&b, 0, sizeof(b));
    EnumChildWindows(w, each_child, (LPARAM)&b);
    if (b.controls > 12) return;     /* a wizard's page, not a message */
    text_of(w, cap, 200);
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
