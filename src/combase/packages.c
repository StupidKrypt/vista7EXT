/* packages.c - Windows.Management.Deployment.PackageManager for Vista, 7, 8 and 8.1: setup programs that bring their
 * program as a .msix package (Claude's, for one) hand it to this class of Windows 10's. Here msifix installs it
 * (src/msifix/msix.c), with the checks it always makes: a package whose signer Windows does not know is refused.
 *
 *   AddPackageAsync, StagePackageAsync, UpdatePackageAsync     the package is installed, for all users (there is no
 *                       half-way here: "staged" is installed). The same file again right after: already done.
 *   RemovePackageAsync  removed
 *   ProvisionPackageForAllUsersAsync    that is so already, if it is installed
 *   FindPackages...     the packages that msifix installed
 * Everything else: E_NOTIMPL; IPackageManager3, 4, 5, 7 and later: E_NOINTERFACE.
 *
 * On 8 and 8.1 this comes before Windows' own class, which takes no package with a desktop program in it.
 * Interfaces, their IIDs and the order of their methods: the Windows SDK's windows.management.deployment.idl,
 * windows.applicationmodel.idl and windows.foundation.h. */
#include "../common/vx.h"
#include "../common/toolpath.h"
#include "../common/publisherid.h"
#include <objbase.h>

typedef void *HSTR;
typedef HRESULT (WINAPI *mkstr_fn)(const WCHAR *, UINT32, HSTR *);
typedef const WCHAR *(WINAPI *text_fn)(HSTR, UINT32 *);
typedef HRESULT (WINAPI *delstr_fn)(HSTR);
static mkstr_fn g_mkstr;
static text_fn g_text;
static delstr_fn g_delstr;

#define NOT_FOUND      ((HRESULT)0x80073CF1)    /* ERROR_INSTALL_PACKAGE_NOT_FOUND */
#define NOT_INSTALLED  ((HRESULT)0x80073CF9)    /* ERROR_INSTALL_FAILED */
#define CANCELLED_     ((HRESULT)0x800704C7)
#define TWICE          ((HRESULT)0x80000018)    /* E_ILLEGAL_DELEGATE_ASSIGNMENT */
#define NOT_YET        ((HRESULT)0x8000000E)    /* E_ILLEGAL_METHOD_CALL */

#define IID_(n, a, b, c, d, e, f, g, h, i, j, k) static const GUID n = { a, b, c, { d, e, f, g, h, i, j, k } }
IID_(iid_inspectable, 0xAF86E2E0, 0xB12D, 0x4C6A, 0x9C, 0x5A, 0xD7, 0xAA, 0x65, 0x10, 0x1E, 0x90);
IID_(iid_agile,       0x94EA2B94, 0xE9CC, 0x49E0, 0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90);
IID_(iid_factory,     0x00000035, 0x0000, 0x0000, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46);
IID_(iid_async_info,  0x00000036, 0x0000, 0x0000, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46);
IID_(iid_manager,     0x9A7D4B65, 0x5E8F, 0x4FC7, 0xA2, 0xE5, 0x7F, 0x69, 0x25, 0xCB, 0x8B, 0x53);
IID_(iid_manager2,    0xF7AAD08D, 0x0840, 0x46F2, 0xB5, 0xD8, 0xCA, 0xD4, 0x76, 0x93, 0xA0, 0x95);
IID_(iid_manager6,    0x0847E909, 0x53CD, 0x4E4F, 0x83, 0x2E, 0x57, 0xD1, 0x80, 0xF6, 0xE4, 0x47);
IID_(iid_operation,   0x5A97AAB7, 0xB6EA, 0x55AC, 0xA5, 0xDC, 0xD5, 0xB1, 0x64, 0xD9, 0x4E, 0x94);
IID_(iid_result,      0x2563B9AE, 0xB77D, 0x4C1F, 0x8A, 0x7B, 0x20, 0xE6, 0xAD, 0x51, 0x5E, 0xF3);
IID_(iid_result2,     0xFC0E715C, 0x5A01, 0x4BD7, 0xBC, 0xF1, 0x38, 0x1C, 0x8C, 0x82, 0xE0, 0x4A);
IID_(iid_iterable,    0x69AD6AA7, 0x0C49, 0x5F27, 0xA5, 0xEB, 0xEF, 0x4D, 0x59, 0x46, 0x7B, 0x6D);
IID_(iid_iterator,    0x0217F069, 0x025C, 0x5EE6, 0xA8, 0x7F, 0xE7, 0x82, 0xE3, 0xB6, 0x23, 0xAE);
IID_(iid_package,     0x163C792F, 0xBD75, 0x413C, 0xBF, 0x23, 0xB1, 0xFE, 0x7B, 0x95, 0xD8, 0x25);
IID_(iid_package2,    0xA6612FB6, 0x7688, 0x4ACE, 0x95, 0xFB, 0x35, 0x95, 0x38, 0xE7, 0xAA, 0x01);
IID_(iid_package_id,  0x1ADB665E, 0x37C7, 0x4790, 0x99, 0x80, 0xDD, 0x7A, 0xE7, 0x4E, 0x8B, 0xB2);
IID_(iid_uri,         0x9E365E57, 0x48B2, 0x4160, 0x95, 0x6F, 0xC7, 0x38, 0x51, 0x20, 0xBB, 0xFC);

static HRESULT text_out(HSTR *out, const WCHAR *s)
{
    if (!out) return E_POINTER;
    *out = NULL;
    return s && s[0] ? g_mkstr(s, (UINT32)vx_wcslen(s), out) : S_OK;
}
static const WCHAR *text_in(HSTR s) { UINT32 n; const WCHAR *w = s ? g_text(s, &n) : NULL; return w ? w : L""; }
static WCHAR *copy(const WCHAR *s)
{
    SIZE_T n = (vx_wcslen(s) + 1) * sizeof(WCHAR);
    WCHAR *w = HeapAlloc(GetProcessHeap(), 0, n);
    if (w) vx_memcpy(w, s, n);
    return w;
}

/* ---- objects: a count and up to three interfaces, each with IInspectable's six functions first ------------------- */
typedef struct obj obj;
typedef struct { const void *const *vt; obj *o; } face;
struct obj { face f[3]; LONG refs; int kinds; const GUID *iid[3]; void (*gone)(obj *); };

static HRESULT STDMETHODCALLTYPE o_query(face *f, REFIID iid, void **out)
{
    obj *o = f->o;
    int i;
    if (!out) return E_POINTER;
    *out = NULL;
    if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile)) *out = &o->f[0];
    for (i = 0; i < o->kinds && !*out; i++) if (IsEqualIID(iid, o->iid[i])) *out = &o->f[i];
    if (!*out) return E_NOINTERFACE;
    InterlockedIncrement(&o->refs);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE o_add(face *f) { return (ULONG)InterlockedIncrement(&f->o->refs); }
static ULONG STDMETHODCALLTYPE o_release(face *f)
{
    obj *o = f->o;
    LONG n = InterlockedDecrement(&o->refs);
    if (!n) { if (o->gone) o->gone(o); HeapFree(GetProcessHeap(), 0, o); }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE o_iids(face *f, ULONG *n, GUID **list)
{
    int i;
    if (!n || !list) return E_POINTER;
    *n = 0;
    if (!(*list = CoTaskMemAlloc((SIZE_T)f->o->kinds * sizeof(GUID)))) return E_OUTOFMEMORY;
    for (i = 0; i < f->o->kinds; i++) (*list)[i] = *f->o->iid[i];
    *n = (ULONG)i;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE o_name(face *f, HSTR *s) { return text_out(s, f->o->iid[0] == &iid_manager ? L"Windows.Management.Deployment.PackageManager" : NULL); }
static HRESULT STDMETHODCALLTYPE o_trust(face *f, int *t) { if (!t) return E_POINTER; *t = 0; return S_OK; }
#define SIX (void *)o_query, (void *)o_add, (void *)o_release, (void *)o_iids, (void *)o_name, (void *)o_trust

static void *make(SIZE_T size, int kinds, const void *const *v0, const GUID *i0, const void *const *v1, const GUID *i1, const void *const *v2, const GUID *i2)
{
    obj *o = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size);
    int i;
    if (!o) return NULL;
    o->f[0].vt = v0; o->f[1].vt = v1; o->f[2].vt = v2;
    o->iid[0] = i0; o->iid[1] = i1; o->iid[2] = i2;
    for (i = 0; i < 3; i++) o->f[i].o = o;
    o->kinds = kinds; o->refs = 1;
    return o;
}

/* ---- what became of it: IDeploymentResult ------------------------------------------------------------------------- */
typedef struct { obj o; HRESULT hr; WCHAR *text; } result;
static void result_gone(obj *o) { if (((result *)o)->text) HeapFree(GetProcessHeap(), 0, ((result *)o)->text); }
static HRESULT STDMETHODCALLTYPE r_text(face *f, HSTR *s) { return text_out(s, ((result *)f->o)->text); }
static HRESULT STDMETHODCALLTYPE r_activity(face *f, GUID *g) { if (!g) return E_POINTER; vx_memset(g, 0, sizeof(*g)); return S_OK; }
static HRESULT STDMETHODCALLTYPE r_code(face *f, HRESULT *hr) { if (!hr) return E_POINTER; *hr = ((result *)f->o)->hr; return S_OK; }
static HRESULT STDMETHODCALLTYPE r_registered(face *f, BYTE *b) { if (!b) return E_POINTER; *b = SUCCEEDED(((result *)f->o)->hr); return S_OK; }
static const void *const vt_result[] = { SIX, (void *)r_text, (void *)r_activity, (void *)r_code };
static const void *const vt_result2[] = { SIX, (void *)r_registered };

/* ---- the packages there are --------------------------------------------------------------------------------------- */
#define UNINSTALL L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall"
typedef struct { WCHAR name[64], family[80], publisher[1000], arch[16], version[40], display[260], maker[260]; } facts;

static BOOL fact(HKEY k, const WCHAR *name, WCHAR *out, DWORD cch)
{
    DWORD t = 0, n = (cch - 1) * sizeof(WCHAR);
    out[0] = 0;
    if (RegQueryValueExW(k, name, NULL, &t, (BYTE *)out, &n) || t != REG_SZ) { out[0] = 0; return FALSE; }
    out[n / sizeof(WCHAR)] = 0;
    return out[0] != 0;
}
/* the package at i of the list (from *i on), *i: behind it */
static BOOL next_package(DWORD *i, facts *p)
{
    HKEY k, e;
    BOOL ok = FALSE;
    WCHAR key[256];
    DWORD n;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, UNINSTALL, 0, KEY_READ | VX_REG_VIEW, &k)) return FALSE;
    for (; !ok && (n = 256, !RegEnumKeyExW(k, *i, key, &n, NULL, NULL, NULL, NULL)); ++*i) {
        if (vx_wcsnicmp(key, L"VistaExt.", 9) || n - 9 >= 64 || RegOpenKeyExW(k, key, 0, KEY_READ | VX_REG_VIEW, &e)) continue;
        vx_wcscpyn(p->name, key + 9, 64);
        if ((ok = fact(e, L"PackageFamily", p->family, 80) && fact(e, L"PackagePublisher", p->publisher, 1000))) {
            fact(e, L"PackageArch", p->arch, 16); fact(e, L"DisplayVersion", p->version, 40);
            fact(e, L"DisplayName", p->display, 260); fact(e, L"Publisher", p->maker, 260);
        }
        RegCloseKey(e);
    }
    RegCloseKey(k);
    return ok;
}
static BOOL full_name(const facts *p, WCHAR *out /* 200 */)
{
    const WCHAR *id = p->family + vx_wcslen(p->name);
    if (*id != '_') return FALSE;
    wsprintfW(out, L"%s_%s_%s_%s", p->name, p->version, p->arch[0] ? p->arch : L"neutral", id);     /* (an empty resource between the last two) */
    return TRUE;
}

typedef struct { obj o; facts p; } package;
static facts *facts_of(face *f) { return &((package *)f->o)->p; }
static HRESULT STDMETHODCALLTYPE i_name(face *f, HSTR *s) { return text_out(s, facts_of(f)->name); }
static HRESULT STDMETHODCALLTYPE i_version(face *f, WORD *v)
{
    const WCHAR *s = facts_of(f)->version;
    int i;
    if (!v) return E_POINTER;
    for (i = 0; i < 4; i++) {
        DWORD x = 0;
        for (; *s >= '0' && *s <= '9'; s++) x = x * 10 + (DWORD)(*s - '0');
        v[i] = (WORD)x;
        if (*s == '.') s++;
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE i_arch(face *f, int *a)        /* Windows.System.ProcessorArchitecture */
{
    const WCHAR *s = facts_of(f)->arch;
    if (!a) return E_POINTER;
    *a = !vx_wcsicmp(s, L"x64") ? 9 : !vx_wcsicmp(s, L"x86") ? 0 : 11;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE i_none(face *f, HSTR *s) { return text_out(s, NULL); }
static HRESULT STDMETHODCALLTYPE i_publisher(face *f, HSTR *s) { return text_out(s, facts_of(f)->publisher); }
static HRESULT STDMETHODCALLTYPE i_pubid(face *f, HSTR *s) { return text_out(s, facts_of(f)->family + vx_wcslen(facts_of(f)->name) + 1); }
static HRESULT STDMETHODCALLTYPE i_full(face *f, HSTR *s) { WCHAR w[200]; return text_out(s, full_name(facts_of(f), w) ? w : NULL); }
static HRESULT STDMETHODCALLTYPE i_family(face *f, HSTR *s) { return text_out(s, facts_of(f)->family); }
static HRESULT STDMETHODCALLTYPE k_id(face *f, void **out) { if (!out) return E_POINTER; o_add(f); *out = &f->o->f[2]; return S_OK; }
static HRESULT STDMETHODCALLTYPE k_nothing(face *f, void **out) { if (!out) return E_POINTER; *out = NULL; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE k_no(face *f, BYTE *b) { if (!b) return E_POINTER; *b = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE k_display(face *f, HSTR *s) { return text_out(s, facts_of(f)->display); }
static HRESULT STDMETHODCALLTYPE k_maker(face *f, HSTR *s) { return text_out(s, facts_of(f)->maker); }
static const void *const vt_package[] = { SIX, (void *)k_id, (void *)k_nothing, (void *)k_no, (void *)k_nothing };
static const void *const vt_package2[] = { SIX, (void *)k_display, (void *)k_maker, (void *)i_none, (void *)k_nothing, (void *)k_no, (void *)k_no, (void *)k_no };
static const void *const vt_id[] = { SIX, (void *)i_name, (void *)i_version, (void *)i_arch, (void *)i_none, (void *)i_publisher, (void *)i_pubid, (void *)i_full, (void *)i_family };

/* a list of them: IIterable, and IIterator over it. (IPackageId is an object of its own on Windows; here it is the
 * package's third interface, which only shows if somebody asks it for IPackage.) */
typedef struct { obj o; LONG n, at; package *p[1]; } list;
static void list_gone(obj *o) { list *l = (list *)o; LONG i; for (i = 0; i < l->n; i++) o_release(&l->p[i]->o.f[0]); }
static const void *const vt_iterable[], *const vt_iterator[];
static HRESULT STDMETHODCALLTYPE l_first(face *f, void **out)
{
    list *l = (list *)f->o, *it;
    LONG i;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!(it = make(sizeof(*it) + (SIZE_T)l->n * sizeof(void *), 1, vt_iterator, &iid_iterator, NULL, NULL, NULL, NULL))) return E_OUTOFMEMORY;
    it->o.gone = list_gone;
    for (i = 0; i < l->n; i++) { it->p[i] = l->p[i]; o_add(&l->p[i]->o.f[0]); }
    it->n = l->n;
    *out = &it->o.f[0];
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE t_current(face *f, void **out)
{
    list *l = (list *)f->o;
    if (!out) return E_POINTER;
    *out = NULL;
    if (l->at >= l->n) return (HRESULT)0x8000000B;          /* E_BOUNDS */
    *out = &l->p[l->at]->o.f[0];
    o_add(*out);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE t_has(face *f, BYTE *b) { list *l = (list *)f->o; if (!b) return E_POINTER; *b = l->at < l->n; return S_OK; }
static HRESULT STDMETHODCALLTYPE t_next(face *f, BYTE *b) { list *l = (list *)f->o; if (!b) return E_POINTER; if (l->at < l->n) l->at++; *b = l->at < l->n; return S_OK; }
static HRESULT STDMETHODCALLTYPE t_many(face *f, UINT32 room, void **out, UINT32 *got)
{
    list *l = (list *)f->o;
    if (!got || (room && !out)) return E_POINTER;
    for (*got = 0; *got < room && l->at < l->n; ++*got, l->at++) { out[*got] = &l->p[l->at]->o.f[0]; o_add(out[*got]); }
    return S_OK;
}
static const void *const vt_iterable[] = { SIX, (void *)l_first };
static const void *const vt_iterator[] = { SIX, (void *)t_current, (void *)t_has, (void *)t_next, (void *)t_many };

/* each of name, publisher, family, full: NULL or "" for any */
static HRESULT find(const WCHAR *name, const WCHAR *publisher, const WCHAR *family, const WCHAR *full, BOOL one, void **out)
{
    enum { MOST = 256 };
    list *l;
    DWORD i = 0;
    WCHAR w[200];
    facts *p;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!(l = make(sizeof(*l) + MOST * sizeof(void *), 1, vt_iterable, &iid_iterable, NULL, NULL, NULL, NULL))) return E_OUTOFMEMORY;
    l->o.gone = list_gone;
    while (l->n < MOST) {
        package *k = make(sizeof(*k), 3, vt_package, &iid_package, vt_package2, &iid_package2, vt_id, &iid_package_id);
        if (!k) break;
        p = &k->p;
        if (!next_package(&i, p)) { o_release(&k->o.f[0]); break; }
        if ((name && name[0] && vx_wcsicmp(name, p->name)) || (publisher && publisher[0] && vx_wcsicmp(publisher, p->publisher)) ||
            (family && family[0] && vx_wcsicmp(family, p->family)) || (full && full[0] && (!full_name(p, w) || vx_wcsicmp(full, w)))) { o_release(&k->o.f[0]); continue; }
        l->p[l->n++] = k;
    }
    if (one) {
        if (l->n) { *out = &l->p[0]->o.f[0]; o_add(*out); }     /* (none: S_OK and NULL, as on Windows) */
        o_release(&l->o.f[0]);
    } else *out = &l->o.f[0];
    return S_OK;
}

/* ---- the work, on a thread of its own: IAsyncOperationWithProgress and IAsyncInfo ---------------------------------- */
enum { ADD, REMOVE, PROVISION };
typedef struct {
    obj o;
    CRITICAL_SECTION cs;
    int what;
    WCHAR *arg;
    BOOL done, set;
    IUnknown *completed, *progress;
    result *res;
} operation;
static CRITICAL_SECTION g_one;          /* one package at a time */
static struct { WCHAR path[MAX_PATH]; FILETIME t; DWORD size; } g_last;

static void op_gone(obj *o)
{
    operation *p = (operation *)o;
    if (p->completed) p->completed->lpVtbl->Release(p->completed);
    if (p->progress) p->progress->lpVtbl->Release(p->progress);
    if (p->res) o_release(&p->res->o.f[0]);
    if (p->arg) HeapFree(GetProcessHeap(), 0, p->arg);
    DeleteCriticalSection(&p->cs);
}
static void tell(operation *p, IUnknown *who)       /* AsyncOperationWithProgressCompletedHandler: Invoke is the fourth */
{
    typedef HRESULT (STDMETHODCALLTYPE *invoke_fn)(void *, void *, int);
    ((invoke_fn)((void **)who->lpVtbl)[3])(who, &p->o.f[0], SUCCEEDED(p->res->hr) ? 1 : 3);
    who->lpVtbl->Release(who);
}
static HRESULT STDMETHODCALLTYPE a_set_progress(face *f, IUnknown *h)
{
    operation *p = (operation *)f->o;
    IUnknown *old;
    if (h) h->lpVtbl->AddRef(h);
    EnterCriticalSection(&p->cs); old = p->progress; p->progress = h; LeaveCriticalSection(&p->cs);
    if (old) old->lpVtbl->Release(old);
    return S_OK;
}
static HRESULT handler_out(operation *p, IUnknown **from, void **out)
{
    if (!out) return E_POINTER;
    EnterCriticalSection(&p->cs);
    if ((*out = *from)) (*from)->lpVtbl->AddRef(*from);
    LeaveCriticalSection(&p->cs);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE a_get_progress(face *f, void **out) { return handler_out((operation *)f->o, &((operation *)f->o)->progress, out); }
static HRESULT STDMETHODCALLTYPE a_set_completed(face *f, IUnknown *h)
{
    operation *p = (operation *)f->o;
    BOOL now = FALSE;
    EnterCriticalSection(&p->cs);
    if (p->set) { LeaveCriticalSection(&p->cs); return TWICE; }
    p->set = TRUE;
    if (h) {
        h->lpVtbl->AddRef(h);
        if (p->done) now = TRUE; else p->completed = h;
    }
    LeaveCriticalSection(&p->cs);
    if (now) tell(p, h);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE a_get_completed(face *f, void **out) { return handler_out((operation *)f->o, &((operation *)f->o)->completed, out); }
static HRESULT STDMETHODCALLTYPE a_results(face *f, void **out)
{
    operation *p = (operation *)f->o;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!p->done) return NOT_YET;
    *out = &p->res->o.f[0];
    o_add(*out);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE n_id(face *f, UINT32 *v) { if (!v) return E_POINTER; *v = 1; return S_OK; }
static HRESULT STDMETHODCALLTYPE n_status(face *f, int *v)      /* Started, Completed, Canceled, Error */
{
    operation *p = (operation *)f->o;
    if (!v) return E_POINTER;
    *v = !p->done ? 0 : SUCCEEDED(p->res->hr) ? 1 : 3;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE n_error(face *f, HRESULT *v) { operation *p = (operation *)f->o; if (!v) return E_POINTER; *v = p->done ? p->res->hr : S_OK; return S_OK; }
static HRESULT STDMETHODCALLTYPE n_cancel(face *f) { return S_OK; }         /* (a package half unpacked is worse) */
static HRESULT STDMETHODCALLTYPE n_close(face *f) { return ((operation *)f->o)->done ? S_OK : NOT_YET; }
static const void *const vt_op[] = { SIX, (void *)a_set_progress, (void *)a_get_progress, (void *)a_set_completed, (void *)a_get_completed, (void *)a_results };
static const void *const vt_info[] = { SIX, (void *)n_id, (void *)n_status, (void *)n_error, (void *)n_cancel, (void *)n_close };

/* msifix's exit code, and what it said last */
static DWORD run_msifix(const WCHAR *what, const WCHAR *arg, WCHAR *said, int cch)
{
    WCHAR exe[MAX_PATH], *line;
    char text[2048];
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    PROCESS_INFORMATION pi;
    STARTUPINFOW si;
    HANDLE r, w;
    DWORD code = ERROR_FILE_NOT_FOUND, n, have = 0, from;
    BOOL ok;
    said[0] = 0;
    if (!tool_path(L"msifix.exe", exe)) { vx_wcscpyn(said, L"VistaExt's msifix.exe is missing. Install VistaExt again.", (SIZE_T)cch); return code; }
    if (!(line = HeapAlloc(GetProcessHeap(), 0, (vx_wcslen(arg) + MAX_PATH + 60) * sizeof(WCHAR)))) return ERROR_OUTOFMEMORY;
    if (!CreatePipe(&r, &w, &sa, 0)) { HeapFree(GetProcessHeap(), 0, line); return GetLastError(); }
    SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);
    vx_wcscpyn(line, L"\"", MAX_PATH); vx_wcscatn(line, exe, MAX_PATH + 50); vx_wcscatn(line, L"\" ", MAX_PATH + 50); vx_wcscatn(line, what, MAX_PATH + 50);
    n = (DWORD)vx_wcslen(line);
    line[n++] = ' '; line[n++] = '"';
    vx_memcpy(line + n, arg, vx_wcslen(arg) * sizeof(WCHAR));
    n += (DWORD)vx_wcslen(arg);
    vx_memcpy(line + n, L"\" /quiet", 9 * sizeof(WCHAR));
    vx_memset(&si, 0, sizeof(si));
    si.cb = sizeof(si); si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = si.hStdError = w;
    ok = CreateProcessW(exe, line, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    if (!ok) code = GetLastError();
    CloseHandle(w);
    HeapFree(GetProcessHeap(), 0, line);
    if (ok) {
        while (ReadFile(r, text + have, sizeof(text) - 1 - have, &n, NULL) && n) {
            have += n;
            if (have > sizeof(text) / 2) {                  /* the end is what counts */
                DWORD cut = have - sizeof(text) / 2;
                memmove(text, text + cut, have - cut);
                have -= cut;
            }
        }
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        while (have && (text[have - 1] == '\n' || text[have - 1] == '\r' || text[have - 1] == ' ')) have--;
        for (from = have; from && text[from - 1] != '\n'; from--) ;
        n = (DWORD)MultiByteToWideChar(CP_UTF8, 0, text + from, (int)(have - from), said, cch - 1);
        said[n] = 0;
    }
    CloseHandle(r);
    return code;
}

static HRESULT work(int what, const WCHAR *arg, WCHAR *said, int cch)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    void *found = NULL;
    HRESULT hr;
    DWORD r;
    said[0] = 0;
    if (what == PROVISION) {
        hr = find(NULL, NULL, arg, NULL, TRUE, &found);
        if (found) { o_release(found); return S_OK; }
        vx_wcscpyn(said, L"This package is not installed.", (SIZE_T)cch);
        return FAILED(hr) ? hr : NOT_FOUND;
    }
    if (what == ADD) {
        if (!GetFileAttributesExW(arg, GetFileExInfoStandard, &a)) { vx_wcscpyn(said, L"The package file is not there.", (SIZE_T)cch); return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND); }
        if (!vx_wcsicmp(arg, g_last.path) && !CompareFileTime(&a.ftLastWriteTime, &g_last.t) && a.nFileSizeLow == g_last.size) return S_OK;
    }
    r = run_msifix(what == ADD ? L"/package" : L"/removepackage", arg, said, cch);
    g_last.path[0] = 0;
    if (!r && what == ADD) { vx_wcscpyn(g_last.path, arg, MAX_PATH); g_last.t = a.ftLastWriteTime; g_last.size = a.nFileSizeLow; }
    if (!r) said[0] = 0;
    return !r ? S_OK : r == ERROR_CANCELLED ? CANCELLED_ : NOT_INSTALLED;
}
static DWORD WINAPI worker(void *arg)
{
    operation *p = arg;
    WCHAR *said = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 1024 * sizeof(WCHAR));
    IUnknown *who;
    /* the program's handler is called here, and may make COM calls of its own (C++/WinRT's co_await goes back to its
     * window's thread that way) */
    BOOL com = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED));
    if (!said) p->res->hr = E_OUTOFMEMORY;
    else {
        EnterCriticalSection(&g_one);
        p->res->hr = work(p->what, p->arg, said, 1024);
        LeaveCriticalSection(&g_one);
        p->res->text = said;
    }
    EnterCriticalSection(&p->cs);
    p->done = TRUE;
    who = p->completed; p->completed = NULL;
    LeaveCriticalSection(&p->cs);
    if (who) tell(p, who);
    o_release(&p->o.f[0]);
    if (com) CoUninitialize();
    return 0;
}
static HRESULT begin(int what, WCHAR *arg /* ours from here on */, void **out)
{
    operation *p;
    HANDLE t;
    if (!out) { if (arg) HeapFree(GetProcessHeap(), 0, arg); return E_POINTER; }
    *out = NULL;
    if (!arg || !(p = make(sizeof(*p), 2, vt_op, &iid_operation, vt_info, &iid_async_info, NULL, NULL))) { if (arg) HeapFree(GetProcessHeap(), 0, arg); return E_OUTOFMEMORY; }
    InitializeCriticalSection(&p->cs);
    p->o.gone = op_gone;
    p->what = what; p->arg = arg;
    if (!(p->res = make(sizeof(result), 2, vt_result, &iid_result, vt_result2, &iid_result2, NULL, NULL))) { o_release(&p->o.f[0]); return E_OUTOFMEMORY; }
    p->res->o.gone = result_gone;
    o_add(&p->o.f[0]);                                      /* the thread's */
    if (!(t = CreateThread(NULL, 0, worker, p, 0, NULL))) { o_release(&p->o.f[0]); o_release(&p->o.f[0]); return E_OUTOFMEMORY; }
    CloseHandle(t);
    *out = &p->o.f[0];
    return S_OK;
}

static int hex(WCHAR c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }

/* %C3%A9 in an address is one letter, in UTF-8 (RFC 3987); PathCreateFromUrl takes each %XX for a letter of the ANSI
 * code page. So these are put in as they are; what is not UTF-8, and %20 and the like, is left to it. */
static WCHAR *utf8_escapes(const WCHAR *w)
{
    WCHAR *o = copy(w);
    SIZE_T n = 0;
    int hi, lo, k, got;
    char b[300];
    if (!o) return NULL;
    while (*w) {
        const WCHAR *r = w;
        for (k = 0; k < 300 && r[0] == '%'; k++, r += 3) {
            hi = hex(r[1]);
            if (hi < 8 || (lo = hex(r[2])) < 0) break;
            b[k] = (char)(hi << 4 | lo);
        }
        got = k ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, b, k, o + n, k) : 0;
        if (got) { n += (SIZE_T)got; w = r; } else o[n++] = *w++;
    }
    o[n] = 0;
    return o;
}

/* a Windows.Foundation.Uri of a file (file:///C:/a%20b.msix, or the path itself) -> the path. FALSE: not a file here */
static HRESULT file_of(IUnknown *uri, WCHAR **path)
{
    typedef HRESULT (STDMETHODCALLTYPE *raw_fn)(void *, HSTR *);
    typedef HRESULT (WINAPI *url_fn)(const WCHAR *, WCHAR *, DWORD *, DWORD);
    void *u = NULL;
    HSTR s = NULL;
    HRESULT hr;
    const WCHAR *w;
    *path = NULL;
    if (!uri) return E_INVALIDARG;
    if (FAILED(hr = uri->lpVtbl->QueryInterface(uri, &iid_uri, &u))) return hr;
    hr = ((raw_fn)(*(void ***)u)[16])(u, &s);               /* RawUri */
    ((IUnknown *)u)->lpVtbl->Release(u);
    if (FAILED(hr)) return hr;
    w = text_in(s);
    if ((w[0] && w[1] == ':') || (w[0] == '\\' && w[1] == '\\')) *path = copy(w);
    else if (!vx_wcsnicmp(w, L"file:", 5)) {
        WCHAR sys[MAX_PATH];
        UINT n = GetSystemDirectoryW(sys, MAX_PATH - 14);
        HMODULE m = NULL;
        url_fn f;
        DWORD len = 2084;
        WCHAR *plain = utf8_escapes(w);
        if (n && n < MAX_PATH - 14) { vx_wcscatn(sys, L"\\shlwapi.dll", MAX_PATH); m = LoadLibraryW(sys); }
        f = m ? (url_fn)(void *)GetProcAddress(m, "PathCreateFromUrlW") : NULL;
        *path = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 2085 * sizeof(WCHAR));
        if (*path && (!f || f(plain ? plain : w, *path, &len, 0) != S_OK)) { HeapFree(GetProcessHeap(), 0, *path); *path = NULL; }
        if (plain) HeapFree(GetProcessHeap(), 0, plain);
    }
    g_delstr(s);
    if (!*path) return E_INVALIDARG;
    for (w = *path; *w; w++) if (*w == '"') return E_INVALIDARG;
    return S_OK;
}

/* ---- the class itself --------------------------------------------------------------------------------------------- */
static HRESULT add(IUnknown *uri, void **out)
{
    WCHAR *path;
    HRESULT hr;
    VX_TRACE("PackageManager: a package is installed by msifix");
    if (!out) return E_POINTER;
    *out = NULL;
    if (FAILED(hr = file_of(uri, &path))) { if (path) HeapFree(GetProcessHeap(), 0, path); return hr; }
    return begin(ADD, path, out);
}
static HRESULT remove_it(HSTR full, void **out)             /* Name_Version_Arch_Resource_Publisher: the name is what counts */
{
    WCHAR *w = copy(text_in(full));
    void *there = NULL;
    HRESULT hr;
    int i;
    if (!out) { if (w) HeapFree(GetProcessHeap(), 0, w); return E_POINTER; }
    *out = NULL;
    if (!w) return E_OUTOFMEMORY;
    hr = w[0] ? find(NULL, NULL, NULL, w, TRUE, &there) : E_INVALIDARG;
    if (there) o_release(there);
    if (FAILED(hr) || !there) { HeapFree(GetProcessHeap(), 0, w); return FAILED(hr) ? hr : NOT_FOUND; }
    for (i = 0; w[i] && w[i] != '_'; i++) ;
    w[i] = 0;
    return begin(REMOVE, w, out);
}
static HRESULT STDMETHODCALLTYPE m_add(face *f, IUnknown *uri, void *deps, DWORD options, void **out) { return add(uri, out); }
static HRESULT STDMETHODCALLTYPE m_remove(face *f, HSTR full, void **out) { return remove_it(full, out); }
static HRESULT STDMETHODCALLTYPE m_stage(face *f, IUnknown *uri, void *deps, void **out) { return add(uri, out); }
static HRESULT STDMETHODCALLTYPE m_not4(face *f, void *a, void *b, DWORD c, void **out) { if (out) *out = NULL; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE m_find(face *f, void **out) { return find(NULL, NULL, NULL, NULL, FALSE, out); }
static HRESULT STDMETHODCALLTYPE m_find_u(face *f, HSTR u, void **out) { return find(NULL, NULL, NULL, NULL, FALSE, out); }
static HRESULT STDMETHODCALLTYPE m_find_np(face *f, HSTR n, HSTR p, void **out) { return find(text_in(n), text_in(p), NULL, NULL, FALSE, out); }
static HRESULT STDMETHODCALLTYPE m_find_unp(face *f, HSTR u, HSTR n, HSTR p, void **out) { return find(text_in(n), text_in(p), NULL, NULL, FALSE, out); }
static HRESULT STDMETHODCALLTYPE m_users(face *f, HSTR n, void **out) { if (out) *out = NULL; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE m_state(face *f, HSTR n, int s) { return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE m_find_full(face *f, HSTR n, void **out) { return find(NULL, NULL, NULL, text_in(n), TRUE, out); }
static HRESULT STDMETHODCALLTYPE m_clean(face *f, HSTR n, HSTR u, void **out) { if (out) *out = NULL; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE m_find_f(face *f, HSTR n, void **out) { return find(NULL, NULL, text_in(n), NULL, FALSE, out); }
static HRESULT STDMETHODCALLTYPE m_find_uf(face *f, HSTR u, HSTR n, void **out) { return find(NULL, NULL, text_in(n), NULL, FALSE, out); }
static HRESULT STDMETHODCALLTYPE m_find_ufull(face *f, HSTR u, HSTR n, void **out) { return find(NULL, NULL, NULL, text_in(n), TRUE, out); }
static const void *const vt_manager[] = { SIX, (void *)m_add, (void *)m_add, (void *)m_remove, (void *)m_stage, (void *)m_not4, (void *)m_find, (void *)m_find_u, (void *)m_find_np,
    (void *)m_find_unp, (void *)m_users, (void *)m_state, (void *)m_find_full, (void *)m_clean, (void *)m_find_f, (void *)m_find_uf, (void *)m_find_ufull };

/* 2: the same with options, and with the types of packages (only main ones, 1, are here; 0 is "the usual") */
static HRESULT STDMETHODCALLTYPE m2_remove(face *f, HSTR full, DWORD o, void **out) { return remove_it(full, out); }
#define TYPED(t, n, p, fam) (!(t) || ((t) & 1) ? find(n, p, fam, NULL, FALSE, out) : find(L"?", NULL, NULL, NULL, FALSE, out))
static HRESULT STDMETHODCALLTYPE m2_find(face *f, DWORD t, void **out) { return TYPED(t, NULL, NULL, NULL); }
static HRESULT STDMETHODCALLTYPE m2_find_u(face *f, HSTR u, DWORD t, void **out) { return TYPED(t, NULL, NULL, NULL); }
static HRESULT STDMETHODCALLTYPE m2_find_np(face *f, HSTR n, HSTR p, DWORD t, void **out) { return TYPED(t, text_in(n), text_in(p), NULL); }
static HRESULT STDMETHODCALLTYPE m2_find_unp(face *f, HSTR u, HSTR n, HSTR p, DWORD t, void **out) { return TYPED(t, text_in(n), text_in(p), NULL); }
static HRESULT STDMETHODCALLTYPE m2_find_f(face *f, HSTR n, DWORD t, void **out) { return TYPED(t, NULL, NULL, text_in(n)); }
static HRESULT STDMETHODCALLTYPE m2_find_uf(face *f, HSTR u, HSTR n, DWORD t, void **out) { return TYPED(t, NULL, NULL, text_in(n)); }
static const void *const vt_manager2[] = { SIX, (void *)m2_remove, (void *)m_add, (void *)m_not4, (void *)m2_find, (void *)m2_find_u, (void *)m2_find_np, (void *)m2_find_unp,
    (void *)m2_find_f, (void *)m2_find_uf, (void *)m_users };

static HRESULT STDMETHODCALLTYPE m6_provision(face *f, HSTR family, void **out) { return begin(PROVISION, copy(text_in(family)), out); }
static HRESULT STDMETHODCALLTYPE m6_appinst(face *f, void *uri, DWORD o, void *vol, void **out) { if (out) *out = NULL; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE m6_add(face *f, IUnknown *uri, void *deps, DWORD o, void *vol, void *opt, void *more, void *rel, void **out) { return add(uri, out); }
static HRESULT STDMETHODCALLTYPE m6_request(face *f, IUnknown *uri, void *deps, DWORD o, void *vol, void *opt, void *rel, void **out) { return add(uri, out); }
static const void *const vt_manager6[] = { SIX, (void *)m6_provision, (void *)m6_appinst, (void *)m6_appinst, (void *)m6_add, (void *)m6_add, (void *)m6_request };

static HRESULT make_manager(void **out)
{
    obj *o;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!(o = make(sizeof(*o), 3, vt_manager, &iid_manager, vt_manager2, &iid_manager2, vt_manager6, &iid_manager6))) return E_OUTOFMEMORY;
    *out = &o->f[0];
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE c_activate(face *f, void **out) { return make_manager(out); }
static const void *const vt_class[] = { SIX, (void *)c_activate };

static BOOL mine(const WCHAR *cls, UINT32 n, void *mkstr, void *text, void *delstr)
{
    static LONG once;
    if (!cls || n != 44 || vx_wcsicmp(cls, L"Windows.Management.Deployment.PackageManager") || !mkstr || !text || !delstr) return FALSE;
    g_mkstr = (mkstr_fn)mkstr; g_text = (text_fn)text; g_delstr = (delstr_fn)delstr;
    if (!InterlockedCompareExchange(&once, 1, 0)) { InitializeCriticalSection(&g_one); vx_pin((void *)worker); once = 2; }
    while (*(volatile LONG *)&once != 2) Sleep(0);
    return TRUE;
}
/* RoGetActivationFactory, RoActivateInstance: REGDB_E_CLASSNOTREG for any other class */
HRESULT packages_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out, void *mkstr, void *text, void *delstr)
{
    obj *o;
    HRESULT hr;
    if (!mine(cls, n, mkstr, text, delstr)) return REGDB_E_CLASSNOTREG;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!(o = make(sizeof(*o), 1, vt_class, &iid_factory, NULL, NULL, NULL, NULL))) return E_OUTOFMEMORY;
    hr = o_query(&o->f[0], iid, out);
    o_release(&o->f[0]);
    return hr;
}
HRESULT packages_make(const WCHAR *cls, UINT32 n, void **out, void *mkstr, void *text, void *delstr)
{
    return mine(cls, n, mkstr, text, delstr) ? make_manager(out) : REGDB_E_CLASSNOTREG;
}
