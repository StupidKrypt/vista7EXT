/* jobs.c - what VistaExt's window does with a program: check it, set it up,
 * undo that.
 *
 * Checking only reads. The other two change HKEY_LOCAL_MACHINE (undoing also
 * files that earlier versions changed), so when the window runs without administrator rights
 * (as it does, like Windows' own) it starts itself a second time with them:
 *
 *   vxcenter /job <window> <operation> "<path>" <settings>
 *
 * Windows asks the user. The second one sends what it does to the window as
 * messages (WM_COPYDATA; Windows lets them pass downwards only) and ends. */
#include "center_int.h"
#include "../common/change.h"
#include "../common/openwith.h"
#include <shellapi.h>

enum { SEND_LINE = 0x56580001, SEND_RESULT };
typedef struct { vxp_stats st; int restored, failed; } result;

static void apply(job *j, vxp_log_fn log, void *ctx)
{
    DWORD flags;
    WCHAR m[700];
    LONG r;
    if (!vx_wcsicmp(j->layer, LAYER_RECOMMENDED)) vxp_layer_for_setup(j->key, j->path, j->layer, 600);
    flags = vxp_flags_for_layer(j->layer);                 /* settings need VistaExt loaded */
    flags |= VXP_USER;                                     /* the user's choice: kept as it is */
    if (!j->isdir && vxp_folder_needs(j->path)) flags |= VXP_REGALL;
    if (j->isdir) vxp_process_dir(j->path, flags, log, ctx, &j->st);
    else vxp_process_file(j->path, flags, log, ctx, &j->st);
    /* nothing for this program, while its folder has settings: saved as
     * "nothing", or the folder's would count again (unticking "Chromium
     * program" for a program in a Chromium folder would change nothing) */
    if (!j->isdir && !j->layer[0]) {
        WCHAR probe[MAX_PATH + 4], had[600];
        SIZE_T n = vx_wcslen(j->path);
        while (n && j->path[n - 1] != '\\') n--;
        vx_wcscpyn(probe, j->path, n + 1 < MAX_PATH ? n + 1 : MAX_PATH);
        vx_wcscatn(probe, L"x", MAX_PATH + 4);
        if (vx_lookup_layer(probe, had, 600) && had[0]) vx_wcscpyn(j->layer, VX_LAYER_NOTHING, 600);
    }
    if ((r = vx_choose_layer(j->key, j->layer))) {
        wsprintfW(m, L"Could not save the settings (error %d).", (int)r);
        log(ctx, m);
        j->st.failed++;
    } else {
        if (j->isdir && j->layer[0]) vx_meta_write(j->key, NULL, L"manual", TRUE);
        if (!vx_wcsicmp(j->layer, VX_LAYER_NOTHING))
            log(ctx, L"Settings saved: none of its own (its folder's do not count for it).");
        else if (j->layer[0]) {
            wsprintfW(m, L"Settings saved: %s", j->layer);
            log(ctx, m);
        }
    }
}

void job_do(job *j, vxp_log_fn log, void *ctx)
{
    if (j->op == OP_CHECK) {
        if (j->isdir) vxp_process_dir(j->path, VXP_DRYRUN, log, ctx, &j->st);
        else vxp_process_file(j->path, VXP_DRYRUN, log, ctx, &j->st);
        return;
    }
    if (j->op == OP_USES) { j->failed = !vxp_uses_list(j->path, j->out, log, ctx, &j->uses); return; }
    if (j->op == OP_LACKS) { j->failed = (j->lacks = vxp_lacks_list(j->out)) < 0; return; }
    vxp_work_begin(INFINITE);                              /* (the service may be at work) */
    if (j->op == OP_APPLY) apply(j, log, ctx);
    else {
        DWORD a = GetFileAttributesW(j->path);
        if (a != INVALID_FILE_ATTRIBUTES) {
            if (j->isdir) j->restored = vxp_restore_dir(j->path, log, ctx, &j->failed);
            else if ((j->restored = vxp_restore_file(j->path, log, ctx)) < 0) { j->restored = 0; j->failed = 1; }
        }
        vx_choose_layer(j->key, L"OFF");                   /* the service leaves it alone from now on */
        vx_meta_delete(j->key);
    }
    vxp_work_end();
}

/* ---- as administrator ---------------------------------------------------------- */
static job *g_job;                  /* the one that runs (the window has one at a time) */
static BOOL g_got;

void job_as_admin(job *j, HWND wnd)
{
    WCHAR args[MAX_PATH + 700], hbuf[32];
    DWORD code;
    int how;
    hbuf[0] = 0;
    vx_cat_num(hbuf, 32, (ULONG_PTR)wnd);
    wsprintfW(args, L"/job %s %d \"%s\" ", hbuf, j->op, j->path);
    vx_wcscatn(args, j->layer, MAX_PATH + 700);
    g_job = j;
    g_got = FALSE;
    how = vx_run_elevated(wnd, L"vxcenter.exe", args, INFINITE, &code);
    if (how == CHANGE_CANCELLED) j->cancelled = TRUE;
    else if (!g_got) j->st.failed = j->failed = 1;         /* it did not start, or ended before its answer */
    g_job = NULL;
}

BOOL job_message(const COPYDATASTRUCT *cd, vxp_log_fn log, void *ctx)
{
    if (!g_job) return FALSE;
    if (cd->dwData == SEND_LINE && cd->cbData >= sizeof(WCHAR) && !((const WCHAR *)cd->lpData)[cd->cbData / sizeof(WCHAR) - 1])
        log(ctx, cd->lpData);
    else if (cd->dwData == SEND_RESULT && cd->cbData == sizeof(result)) {
        const result *r = cd->lpData;
        g_job->st = r->st;
        g_job->restored = r->restored;
        g_job->failed = r->failed;
        g_got = TRUE;
    } else return FALSE;
    return TRUE;
}

static void send(HWND wnd, ULONG_PTR what, const void *data, SIZE_T size)
{
    COPYDATASTRUCT cd;
    DWORD_PTR r;
    if (!wnd) return;
    cd.dwData = what;
    cd.cbData = (DWORD)size;
    cd.lpData = (void *)data;
    /* a window that hangs or is gone does not stop the work in the middle */
    SendMessageTimeoutW(wnd, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, 5000, &r);
}

static void send_line(void *ctx, const WCHAR *line) { send(ctx, SEND_LINE, line, (vx_wcslen(line) + 1) * sizeof(WCHAR)); }

int job_child(void)
{
    static job j;
    result r;
    int argc = 0;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    HWND wnd;
    DWORD a;
    ULONG_PTR n = 0;
    const WCHAR *s;
    if (!argv || argc < 5) return 2;
    for (s = argv[2]; *s >= '0' && *s <= '9'; s++) n = n * 10 + (ULONG_PTR)(*s - '0');
    wnd = (HWND)n;
    j.op = argv[3][0] - '0';
    if ((j.op != OP_APPLY && j.op != OP_UNDO) || !vxp_full_path(argv[4], j.path) || vxp_off_limits(j.path)) return 2;
    a = GetFileAttributesW(j.path);
    if (a == INVALID_FILE_ATTRIBUTES && j.op == OP_APPLY) return 2;
    j.isdir = (a != INVALID_FILE_ATTRIBUTES) ? ((a & FILE_ATTRIBUTE_DIRECTORY) != 0)
                                             : (j.path[0] && j.path[vx_wcslen(j.path) - 1] == '\\');
    {
        SIZE_T len = vx_wcslen(j.path);
        if (j.isdir && len > 3 && j.path[len - 1] == '\\') j.path[len - 1] = 0;
    }
    vx_wcscpyn(j.key, j.path, MAX_PATH);
    if (j.isdir) vx_wcscatn(j.key, L"\\", MAX_PATH);
    vx_wcscpyn(j.layer, rest_of_line(5), 600);
    job_do(&j, send_line, wnd);
    r.st = j.st;
    r.restored = j.restored;
    r.failed = j.failed;
    send(wnd, SEND_RESULT, &r, sizeof(r));
    return 0;
}
