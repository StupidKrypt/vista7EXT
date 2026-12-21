/* rtunpack.c - `vxctl runtimes`: Microsoft's DLLs out of Microsoft's downloads,
 * on the PC, with Windows' own cabinet.dll (FDI) and msdelta.dll.
 *
 * VC_redist.<arch>.exe is a WiX Burn bundle: cabinets appended to the program
 * (found by their "MSCF" header; a cabinet's length is in its header). The
 * attached container's members include the "Minimum" and "Additional" runtime
 * cabinets, which hold the DLLs as "<name>.dll_amd64" / "<name>.dll_x86".
 *
 * KB4019990's .msu (Windows 7) is a cabinet holding the update's cabinet,
 * whose payload files ("0", "1") are listed in _manifest_.cix.xml: each
 * <File> has its name, its SHA-1, a <Source type="PA30" name="..."> (the
 * payload member, a delta) and, optionally, <Basis file="id">: the delta is
 * applied to that other file (x64's d3dcompiler_47.dll is a delta of the x86
 * one); without one, to nothing. Every result is checked against its SHA-1.
 *
 * Everything happens in memory: FDI's file callbacks read the cabinet from a
 * buffer and write members into buffers. */
#include "runtimes_int.h"
#include <fdi.h>
#include <msdelta.h>
#include <string.h>

/* ---- buffers and files --------------------------------------------------- */
BOOL rt_buf_put(rt_buf *b, const void *d, SIZE_T n)
{
    if (b->n + n > b->cap) {
        SIZE_T cap = b->cap ? b->cap : 65536;
        BYTE *nd;
        while (cap < b->n + n) cap *= 2;
        nd = b->d ? HeapReAlloc(GetProcessHeap(), 0, b->d, cap) : HeapAlloc(GetProcessHeap(), 0, cap);
        if (!nd) return FALSE;
        b->d = nd; b->cap = cap;
    }
    vx_memcpy(b->d + b->n, d, n);
    b->n += n;
    return TRUE;
}

void rt_buf_free(rt_buf *b)
{
    if (b->d) HeapFree(GetProcessHeap(), 0, b->d);
    b->d = NULL; b->n = b->cap = 0;
}

BOOL rt_read_file(const WCHAR *path, rt_buf *b)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    LARGE_INTEGER sz;
    DWORD got;
    b->d = NULL; b->n = b->cap = 0;
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    if (!GetFileSizeEx(f, &sz) || sz.HighPart || sz.LowPart > (512u << 20) ||
        !(b->d = HeapAlloc(GetProcessHeap(), 0, sz.LowPart + 1)) ||
        !ReadFile(f, b->d, sz.LowPart, &got, NULL) || got != sz.LowPart) {
        CloseHandle(f);
        rt_buf_free(b);
        return FALSE;
    }
    CloseHandle(f);
    b->n = b->cap = sz.LowPart;
    return TRUE;
}

BOOL rt_write_file(const WCHAR *path, const BYTE *d, SIZE_T n)
{
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD put;
    BOOL ok;
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    ok = WriteFile(f, d, (DWORD)n, &put, NULL) && put == n;
    CloseHandle(f);
    if (!ok) DeleteFileW(path);
    return ok;
}

BOOL rt_pe_is(const WCHAR *path, WORD machine, DWORD ms, DWORD ls)
{
    rt_buf b;
    DWORD e, i;
    BOOL ok = FALSE;
    if (!rt_read_file(path, &b)) return FALSE;
    if (b.n > 0x200 && b.d[0] == 'M' && b.d[1] == 'Z' && (e = *(DWORD *)(b.d + 0x3C)) < b.n - 8 &&
        !memcmp(b.d + e, "PE\0\0", 4) && *(WORD *)(b.d + e + 4) == machine) {
        for (i = 0; i + 16 <= b.n; i += 4)                 /* VS_FIXEDFILEINFO is DWORD-aligned */
            if (*(DWORD *)(b.d + i) == 0xFEEF04BD) {
                ok = *(DWORD *)(b.d + i + 8) == ms && *(DWORD *)(b.d + i + 12) == ls;
                break;
            }
    }
    rt_buf_free(&b);
    return ok;
}

/* ---- cabinets, in memory -------------------------------------------------- */
typedef struct { rt_buf *b; SIZE_T pos; } memf;       /* an open "file" */
typedef struct member { struct member *next; char name[260]; rt_buf data; } member;
typedef struct { member *first, **last; memf *out; char name[260]; } fdi_ctx;

static rt_buf *g_src;                   /* the cabinet FDI opens (one at a time) */

static void *__cdecl fdi_alloc(ULONG cb) { return HeapAlloc(GetProcessHeap(), 0, cb ? cb : 1); }
static void __cdecl fdi_free(void *p) { HeapFree(GetProcessHeap(), 0, p); }

static INT_PTR __cdecl fdi_open(char *name, int flags, int mode)
{
    memf *f;
    if (!g_src || !(f = fdi_alloc(sizeof(*f)))) return -1;
    f->b = g_src; f->pos = 0;
    return (INT_PTR)f;
}

static UINT __cdecl fdi_read(INT_PTR h, void *pv, UINT cb)
{
    memf *f = (memf *)h;
    SIZE_T left = f->pos < f->b->n ? f->b->n - f->pos : 0;
    if (cb > left) cb = (UINT)left;
    vx_memcpy(pv, f->b->d + f->pos, cb);
    f->pos += cb;
    return cb;
}

static UINT __cdecl fdi_write(INT_PTR h, void *pv, UINT cb)
{
    memf *f = (memf *)h;
    return rt_buf_put(f->b, pv, cb) ? cb : (UINT)-1;
}

static int __cdecl fdi_close(INT_PTR h)
{
    fdi_free((void *)h);
    return 0;
}

static LONG __cdecl fdi_seek(INT_PTR h, LONG dist, int type)
{
    memf *f = (memf *)h;
    LONGLONG p = type == 0 ? dist : type == 1 ? (LONGLONG)f->pos + dist : (LONGLONG)f->b->n + dist;
    if (p < 0 || p > (LONGLONG)f->b->n) return -1;
    f->pos = (SIZE_T)p;
    return (LONG)p;
}

static INT_PTR __cdecl fdi_notify(FDINOTIFICATIONTYPE t, PFDINOTIFICATION n)
{
    fdi_ctx *c = n->pv;
    member *m;
    switch (t) {
    case fdintCOPY_FILE:
        if (!(m = fdi_alloc(sizeof(*m)))) return -1;
        vx_memset(m, 0, sizeof(*m));
        vx_strcpyn(m->name, n->psz1, sizeof(m->name));
        if (!(c->out = fdi_alloc(sizeof(memf)))) { fdi_free(m); return -1; }
        c->out->b = &m->data; c->out->pos = 0;
        m->next = NULL;
        *c->last = m; c->last = &m->next;
        return (INT_PTR)c->out;
    case fdintCLOSE_FILE_INFO:
        fdi_close(n->hf);
        return TRUE;
    case fdintNEXT_CABINET:
        return -1;                                      /* (never a cabinet set) */
    default:
        return 0;
    }
}

static void members_free(member *m)
{
    while (m) {
        member *n = m->next;
        rt_buf_free(&m->data);
        fdi_free(m);
        m = n;
    }
}

/* every member of the cabinet in cab (NULL: not a cabinet, or damaged) */
static member *cab_members(rt_buf *cab)
{
    ERF erf;
    HFDI h;
    fdi_ctx c;
    char none[1] = "", name[2] = "*";
    BOOL ok;
    c.first = NULL; c.last = &c.first; c.out = NULL;
    if (cab->n < 36 || memcmp(cab->d, "MSCF\0\0\0\0", 8)) return NULL;
    if (!(h = FDICreate(fdi_alloc, fdi_free, fdi_open, fdi_read, fdi_write, fdi_close, fdi_seek, cpuUNKNOWN, &erf))) return NULL;
    g_src = cab;
    ok = FDICopy(h, name, none, 0, fdi_notify, NULL, &c);
    g_src = NULL;
    FDIDestroy(h);
    if (!ok) { members_free(c.first); return NULL; }
    return c.first;
}

static BOOL ends_i(const char *s, const char *tail)
{
    SIZE_T n = vx_strlen(s), t = vx_strlen(tail);
    return n >= t && !vx_stricmp(s + n - t, tail);
}

/* ---- the Visual C++ runtime --------------------------------------------------- */
static const char *const g_rt_names[] = {
#define VX_RTDLL(dll, priv, x64only) #dll ".dll",
    VX_RTDLLS
#undef VX_RTDLL
    ""
};

/* a member "<runtime DLL>.dll_amd64" or "_x86": written to outdir under the DLL's name */
static int keep_dll(const member *m, const WCHAR *outdir)
{
    char base[260];
    WCHAR path[MAX_PATH];
    SIZE_T n = vx_strlen(m->name), i;
    const char *tail = ends_i(m->name, ".dll_amd64") ? "_amd64" : ends_i(m->name, ".dll_x86") ? "_x86" : NULL;
    if (!tail) return 0;
    n -= vx_strlen(tail);
    if (n >= sizeof(base)) return 0;
    vx_memcpy(base, m->name, n);
    base[n] = 0;
    for (i = 0; g_rt_names[i][0]; i++) {
        if (vx_stricmp(base, g_rt_names[i])) continue;
        wsprintfW(path, L"%s\\%hs", outdir, base);
        return rt_write_file(path, m->data.d, m->data.n) ? 1 : -1;
    }
    return 0;
}

BOOL rt_unpack_vcredist(const WCHAR *exe, const WCHAR *outdir)
{
    rt_buf b;
    SIZE_T i = 0;
    int found = 0;
    BOOL bad = FALSE;
    if (!rt_read_file(exe, &b)) return FALSE;
    while (i + 36 <= b.n && !bad) {
        rt_buf cab;
        member *top, *m;
        DWORD len;
        if (b.d[i] != 'M' || memcmp(b.d + i, "MSCF\0\0\0\0", 8)) { i++; continue; }
        len = *(DWORD *)(b.d + i + 8);
        if (len < 36 || len > b.n - i || b.d[i + 25] != 1) { i++; continue; }       /* versionMajor 1 */
        cab.d = b.d + i; cab.n = cab.cap = len;
        if (!(top = cab_members(&cab))) { i++; continue; }
        for (m = top; m && !bad; m = m->next) {
            member *in, *k;
            int r = keep_dll(m, outdir);
            if (r < 0) bad = TRUE;
            found += r > 0;
            if (!(in = cab_members(&m->data))) continue;        /* (only cabinets have members) */
            for (k = in; k && !bad; k = k->next) {
                r = keep_dll(k, outdir);
                if (r < 0) bad = TRUE;
                found += r > 0;
            }
            members_free(in);
        }
        members_free(top);
        i += len;
    }
    rt_buf_free(&b);
    return !bad && found > 0;
}

/* ---- KB4019990: d3dcompiler_47.dll ------------------------------------------------ */
typedef INT_PTR (WINAPI *apply_fn)(DELTA_FLAG_TYPE, DELTA_INPUT, DELTA_INPUT, LPDELTA_OUTPUT);
typedef BOOL (WINAPI *dfree_fn)(LPVOID);

/* the value of attribute attr="..." in s[0..end) (copied to out) */
static BOOL attr_in(const char *s, const char *end, const char *attr, char *out, SIZE_T cch)
{
    SIZE_T al = vx_strlen(attr), n = 0;
    const char *p;
    for (p = s; p + al + 2 < end; p++) {
        if (memcmp(p, attr, al) || p[al] != '=' || p[al + 1] != '"') continue;
        for (p += al + 2; p < end && *p != '"' && n + 1 < cch; p++) out[n++] = *p;
        out[n] = 0;
        return p < end && *p == '"';
    }
    return FALSE;
}

/* the <File id="id" ...> ... </File> element of the cix, as [*s, *e) */
static BOOL cix_file(const char *x, const char *xend, const char *id, const char **s, const char **e)
{
    const char *p;
    char v[64];
    for (p = x; p + 6 < xend; p++) {
        const char *te, *fe;
        if (memcmp(p, "<File ", 6)) continue;
        for (te = p; te < xend && *te != '>'; te++) ;
        if (!attr_in(p, te, "id", v, sizeof(v)) || vx_strcmp(v, id)) continue;
        for (fe = te; fe + 7 <= xend && memcmp(fe, "</File>", 7); fe++) ;
        if (fe + 7 > xend) return FALSE;
        *s = p; *e = fe;
        return TRUE;
    }
    return FALSE;
}

static BOOL starts_i(const char *s, const char *head)
{
    SIZE_T i;
    for (i = 0; head[i]; i++) if ((s[i] | 32) != (head[i] | 32)) return FALSE;
    return TRUE;
}

static member *find_member(member *list, const char *name)
{
    for (; list; list = list->next) if (!vx_stricmp(list->name, name)) return list;
    return NULL;
}

/* the file <id> of the update, expanded and checked against its SHA-1 (depth: Basis chains) */
static BOOL cix_expand(const char *x, const char *xend, member *pay, const char *id, apply_fn apply, dfree_fn dfree,
                       rt_buf *out, int depth)
{
    const char *s, *e, *src, *te;
    char sname[64], sha[64], basis[64], got[65];
    member *m;
    rt_buf base = { 0 };
    DELTA_INPUT in, delta;
    DELTA_OUTPUT o;
    BOOL ok = FALSE;
    out->d = NULL; out->n = out->cap = 0;
    if (depth > 4 || !cix_file(x, xend, id, &s, &e)) return FALSE;
    for (te = s; te < e && *te != '>'; te++) ;
    if (!attr_in(te, e, "value", sha, sizeof(sha))) return FALSE;     /* the first <Hash> is the file's own */
    for (src = te; src + 8 < e && memcmp(src, "<Source ", 8); src++) ;
    if (src + 8 >= e || !attr_in(src, e, "name", sname, sizeof(sname)) || !(m = find_member(pay, sname))) return FALSE;
    {
        const char *bs;
        for (bs = src; bs + 7 < e && memcmp(bs, "<Basis ", 7); bs++) ;
        if (bs + 7 < e) {
            if (!attr_in(bs, e, "file", basis, sizeof(basis)) ||
                !cix_expand(x, xend, pay, basis, apply, dfree, &base, depth + 1)) return FALSE;
        }
    }
    vx_memset(&in, 0, sizeof(in));
    vx_memset(&delta, 0, sizeof(delta));
    in.lpcStart = base.d; in.uSize = base.n;
    delta.lpcStart = m->data.d; delta.uSize = m->data.n;
    vx_memset(&o, 0, sizeof(o));
    if (apply(DELTA_FLAG_NONE, in, delta, &o) && o.lpStart) {
        ok = rt_buf_put(out, o.lpStart, o.uSize) && rt_hash_hex(CALG_SHA1, out->d, out->n, got) && !vx_stricmp(got, sha);
        dfree(o.lpStart);
    }
    rt_buf_free(&base);
    if (!ok) rt_buf_free(out);
    return ok;
}

BOOL rt_unpack_kb(const WCHAR *msu, const WCHAR *outdir_x64, const WCHAR *outdir_x86)
{
    rt_buf b;
    member *top, *m, *pay = NULL, *cix;
    HMODULE md = LoadLibraryW(L"msdelta.dll");
    apply_fn apply = md ? (apply_fn)(void *)GetProcAddress(md, "ApplyDeltaB") : NULL;
    dfree_fn dfree = md ? (dfree_fn)(void *)GetProcAddress(md, "DeltaFree") : NULL;
    int wrote = 0, wanted = (outdir_x64 != NULL) + (outdir_x86 != NULL);
    BOOL bad = FALSE;
    if (!apply || !dfree || !rt_read_file(msu, &b)) return FALSE;
    top = cab_members(&b);
    for (m = top; m && !pay; m = m->next)
        if (ends_i(m->name, ".cab") && vx_stricmp(m->name, "WSUSSCAN.cab")) pay = cab_members(&m->data);
    if (pay && (cix = find_member(pay, "_manifest_.cix.xml"))) {
        const char *x = (const char *)cix->data.d, *xend = x + cix->data.n, *p;
        for (p = x; p + 6 < xend && !bad; p++) {
            const char *te;
            char name[400], id[64];
            const WCHAR *dir;
            rt_buf out;
            if (memcmp(p, "<File ", 6)) continue;
            for (te = p; te < xend && *te != '>'; te++) ;
            if (!attr_in(p, te, "name", name, sizeof(name)) || !attr_in(p, te, "id", id, sizeof(id)) ||
                !ends_i(name, "\\d3dcompiler_47.dll")) continue;
            dir = starts_i(name, "amd64_") ? outdir_x64 : starts_i(name, "x86_") ? outdir_x86 : NULL;
            if (!dir) continue;
            if (!cix_expand(x, xend, pay, id, apply, dfree, &out, 0)) { bad = TRUE; break; }
            {
                WCHAR path[MAX_PATH];
                wsprintfW(path, L"%s\\d3dcompiler_47.dll", dir);
                if (rt_write_file(path, out.d, out.n)) wrote++;
                else bad = TRUE;
            }
            rt_buf_free(&out);
        }
    }
    members_free(pay);
    members_free(top);
    rt_buf_free(&b);
    return !bad && wrote == wanted;
}
