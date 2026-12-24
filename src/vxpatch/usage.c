/* usage.c - what does a program use of Windows, and who has it? And: what does VistaExt
 * lack? Both as lists to save: text to read, and a table (.csv) with every line.
 *
 * How a program uses something:
 *   at start      in its import table: Windows does not start it without
 *   when needed   in its table of DLLs loaded on demand: that part of it fails without
 *   by name       the name is written in the file: it asks for it while it runs
 *                 (GetProcAddress, LoadLibrary, .NET's DllImport), and most go on without
 * Who has it is asked where VistaExt asks when it sets a program up (where_from). What a
 * function is for, and since which Windows it is there, is in winapi.txt beside this
 * program (third_party/winapi: Microsoft's documentation). COM objects asked for by number
 * are not found; a name in a file may also be just a text. */
#include "patch_int.h"
#include "features.h"
#include "../common/thisversion.h"

enum { AT_START, WHEN_NEEDED, BY_NAME };
static const char *const g_how[] = { "at start", "when needed", "by name" };
/* (FROM_NOBODY for a DLL that is not Windows': OTHERS) */
enum { OTHERS = FROM_NO + 1 };
static const char *const g_who[] = { "Windows", "VistaExt", "own", "Visual C++ runtime", "MISSING", "NOT SUPPORTED", "not found" };

/* ---- text ------------------------------------------------------------------------ */
typedef struct { char *s; SIZE_T n, cap; BOOL bad; } buf;

static void add_n(buf *b, const char *s, SIZE_T n)
{
    if (b->bad) return;
    if (b->n + n + 1 > b->cap) {
        SIZE_T cap = (b->n + n + 1) * 2 + 65536;
        char *p = b->s ? HeapReAlloc(GetProcessHeap(), 0, b->s, cap) : HeapAlloc(GetProcessHeap(), 0, cap);
        if (!p) { b->bad = TRUE; return; }
        b->s = p;
        b->cap = cap;
    }
    vx_memcpy(b->s + b->n, s, n);
    b->s[b->n += n] = 0;
}
static void add(buf *b, const char *s) { add_n(b, s, vx_strlen(s)); }
static void add_num(buf *b, DWORD v) { char t[16]; wsprintfA(t, "%u", v); add(b, t); }
static void add_w(buf *b, const WCHAR *w)
{
    char t[MAX_PATH * 3 + 4];
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, t, sizeof(t), NULL, NULL)) add(b, t);
}
static void add_wide_line(buf *b, const char *what, const WCHAR *w) { add(b, what); add_w(b, w); add(b, "\r\n"); }

/* a cell of the table */
static void cell(buf *b, const char *s, BOOL last)
{
    add_n(b, "\"", 1);
    for (; *s; s++) { if (*s == '"') add_n(b, "\"", 1); add_n(b, s, 1); }
    add(b, last ? "\"\r\n" : "\",");
}

static BOOL save(const WCHAR *path, const buf *b)
{
    DWORD put = 0;
    BOOL ok;
    HANDLE f = b->bad ? INVALID_HANDLE_VALUE : CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    ok = WriteFile(f, "\xEF\xBB\xBF", 3, &put, NULL) && WriteFile(f, b->s, (DWORD)b->n, &put, NULL) && put == b->n;
    CloseHandle(f);
    return ok;
}

/* "C:\list.txt" -> "C:\list.csv" */
static void beside(const WCHAR *out, WCHAR *csv)
{
    SIZE_T n;
    vx_wcscpyn(csv, out, MAX_PATH);
    n = vx_wcslen(csv);
    if (n > 4 && csv[n - 4] == '.') csv[n - 4] = 0;
    vx_wcscatn(csv, L".csv", MAX_PATH);
}

/* ---- the functions of Windows (winapi.txt) ------------------------------------------ */
typedef struct { const char *name, *since, *dll, *header, *text, *more; char only; } api;
/* more: other DLLs that have it, "b.dll,c.dll" or ""; only: '6' (64-bit) or '3' (32-bit) if Windows has it for such programs only, else 0 */
static struct { char *mem; api *a; DWORD n; } g_api;

static int cmp(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return (int)(BYTE)*a - (int)(BYTE)*b;
}

static void load_api(void)
{
    WCHAR path[MAX_PATH];
    HANDLE f;
    DWORD size, got = 0, i, lines = 0;
    char *p, *end;
    SIZE_T n;
    if (g_api.mem) return;
    GetModuleFileNameW(NULL, path, MAX_PATH);
    for (n = vx_wcslen(path); n && path[n - 1] != '\\'; n--) ;
    path[n] = 0;
    vx_wcscatn(path, L"winapi.txt", MAX_PATH);
    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    size = GetFileSize(f, NULL);
    if (size && size < 0x2000000 && (g_api.mem = HeapAlloc(GetProcessHeap(), 0, size + 1)))
        ReadFile(f, g_api.mem, size, &got, NULL);
    CloseHandle(f);
    if (!g_api.mem) return;
    g_api.mem[got] = 0;
    for (i = 0; i < got; i++) lines += g_api.mem[i] == '\n';
    if (!(g_api.a = HeapAlloc(GetProcessHeap(), 0, (lines + 1) * sizeof(api)))) return;
    for (p = g_api.mem, end = p + got; p < end; ) {
        char *field[6];
        int k = 0;
        BOOL skip = *p == '#';
        field[k++] = p;
        for (; p < end && *p != '\n'; p++) {
            if (*p == '\r') *p = 0;
            else if (*p == '\t' && k < 6) { *p = 0; field[k++] = p + 1; }
        }
        if (p < end) *p++ = 0;
        if (skip || k < 5) continue;
        {
            api *a = &g_api.a[g_api.n++];
            char *c = field[2];
            a->name = field[0]; a->since = field[1]; a->dll = field[2]; a->header = field[3]; a->text = field[4];
            while (*c && *c != ',') c++;
            if (*c) *c++ = 0;
            a->more = c;
            a->only = k > 5 ? field[5][0] : 0;
        }
    }
}

static const api *find_api(const char *name)
{
    DWORD lo = 0, hi = g_api.n;
    while (lo < hi) {
        DWORD mid = (lo + hi) / 2;
        int c = cmp(name, g_api.a[mid].name);
        if (!c) return &g_api.a[mid];
        if (c < 0) hi = mid; else lo = mid + 1;
    }
    return NULL;
}

static void since_words(const api *a, char *out)
{
    out[0] = 0;
    if (!a || !a->since[0]) return;
    if (a->since[0] == '1' && a->since[1] == '0' && a->since[2] == '.') wsprintfA(out, "Windows 10 (%.10s)", a->since + 3);
    else wsprintfA(out, "Windows %.10s", a->since);
}

static BOOL fits(const char *s, const char *pat)
{
    for (; *pat; s++, pat++) {
        char c = *s, d = *pat;
        if (d == '*') return TRUE;
        if (c >= 'A' && c <= 'Z') c |= 32;
        if (d >= 'A' && d <= 'Z') d |= 32;
        if (c != d) return FALSE;
    }
    return !*s;
}

static const char *area_of(const char *dll, const api *a, const char *name)
{
    unsigned i;
    if (!dll[0]) {
        for (i = 0; i < sizeof(g_area_class) / sizeof(g_area_class[0]); i++)
            if (starts_i(name, g_area_class[i].name)) return g_area_class[i].area;
        return "Windows components (COM, Windows Runtime)";
    }
    if (a) for (i = 0; i < sizeof(g_area_header) / sizeof(g_area_header[0]); i++)
        if (fits(a->header, g_area_header[i].name)) return g_area_header[i].area;
    for (i = 0; i < sizeof(g_area_dll) / sizeof(g_area_dll[0]); i++) if (fits(dll, g_area_dll[i].name)) return g_area_dll[i].area;
    return "Other";
}

/* ---- words kept once ------------------------------------------------------------------ */
typedef struct word { struct word *next; const api *a; int file; BYTE windows, asked; char s[1]; } word;
static word *g_words[8192];

static word *keep(const char *s, SIZE_T n, BOOL lower)
{
    DWORD h = 2166136261u;
    SIZE_T i;
    word *w;
    for (i = 0; i < n; i++) h = (h ^ (BYTE)(lower && s[i] >= 'A' && s[i] <= 'Z' ? s[i] | 32 : s[i])) * 16777619u;
    for (w = g_words[h % 8192]; w; w = w->next) {
        for (i = 0; i < n && w->s[i] == (lower && s[i] >= 'A' && s[i] <= 'Z' ? (char)(s[i] | 32) : s[i]); i++) ;
        if (i == n && !w->s[n]) return w;
    }
    if (!(w = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(word) + n))) return NULL;
    for (i = 0; i < n; i++) w->s[i] = lower && s[i] >= 'A' && s[i] <= 'Z' ? (char)(s[i] | 32) : s[i];
    w->next = g_words[h % 8192];
    g_words[h % 8192] = w;
    return w;
}

/* ---- the lines of the list ------------------------------------------------------------- */
typedef struct { word *dll, *name; const api *a; int file; BYTE how, who; } use;
typedef struct { WCHAR path[MAX_PATH]; BOOL is64, program, looked; } look_file;
typedef struct {
    use *u;
    DWORD n, cap;
    look_file *f;
    int nf, capf;
    const WCHAR *root;          /* the folder; or, for one program, its own */
    BOOL folder, bad;
    int seen;                   /* files that are programs or DLLs */
    WORD kinds[sizeof(g_kind) / sizeof(g_kind[0])];
} list;

static void put(list *l, word *dll, word *name, const api *a, int file, int how, int who)
{
    use *u;
    if (!dll || !name) { l->bad = TRUE; return; }
    if (l->n == l->cap) {
        DWORD cap = l->cap ? l->cap * 2 : 4096;
        use *p = l->u ? HeapReAlloc(GetProcessHeap(), 0, l->u, cap * sizeof(use)) : HeapAlloc(GetProcessHeap(), 0, cap * sizeof(use));
        if (!p) { l->bad = TRUE; return; }
        l->u = p;
        l->cap = cap;
    }
    u = &l->u[l->n++];
    u->dll = dll; u->name = name; u->a = a; u->file = file; u->how = (BYTE)how; u->who = (BYTE)who;
}

static void note_kind(list *l, const char *file)
{
    unsigned i;
    for (i = 0; i < sizeof(g_kind) / sizeof(g_kind[0]); i++) if (fits(file, g_kind[i].name)) l->kinds[i] = 1;
}

static int add_file(const WCHAR *path, void *arg)
{
    static const WCHAR *const ext[] = { L".exe", L".dll", L".node", L".pyd", L".ocx", L".cpl", L".scr", L".asi", L".drv" };
    list *l = arg;
    char name[MAX_PATH];
    unsigned i;
    int k;
    if (WideCharToMultiByte(CP_ACP, 0, file_part(path), -1, name, MAX_PATH, NULL, NULL)) note_kind(l, name);
    for (i = 0; i < sizeof(ext) / sizeof(ext[0]) && !ends_with(path, ext[i]); i++) ;
    if (l->folder ? i == sizeof(ext) / sizeof(ext[0]) : FALSE) return 0;
    for (k = 0; !l->folder && k < l->nf; k++) if (!vx_wcsicmp(l->f[k].path, path)) return 0;
    if (l->nf == l->capf) {
        int cap = l->capf ? l->capf * 2 : 64;
        look_file *p = l->f ? HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, l->f, (SIZE_T)cap * sizeof(look_file))
                            : HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)cap * sizeof(look_file));
        if (!p) { l->bad = TRUE; return 0; }
        l->f = p;
        l->capf = cap;
    }
    vx_wcscpyn(l->f[l->nf++].path, path, MAX_PATH);
    return 1;
}

/* a file of this name is among the program's (a plugin finds the program's DLLs) */
static BOOL among_them(const list *l, const char *dll)
{
    WCHAR w[128];
    int k;
    for (k = 0; dll[k] && k < 127; k++) w[k] = (BYTE)dll[k];
    w[k] = 0;
    for (k = 0; l->folder && k < l->nf; k++) if (!vx_wcsicmp(file_part(l->f[k].path), w)) return TRUE;
    return FALSE;
}

/* a DLL that is not there, and of all its functions vxno.dll says so */
static BOOL all_say_no(job *j, DWORD thunk_rva)
{
    DWORD n, ord, i;
    n = thunk_names(j->p, thunk_rva, g_names, MAXNAMES, &ord);
    for (i = 0; i < n && says_no(j, g_names[i]); i++) ;
    return n && !ord && i == n;
}

static void table(list *l, job *j, int file, DWORD name_rva, DWORD thunk_rva, int how)
{
    const char *s = pe_str(j->p, name_rva);
    word *dll, *none = keep("", 0, FALSE);
    DWORD o, n = 0;
    int whole;
    BOOL set;
    if (!s || !*s || !none || !(dll = keep(s, vx_strlen(s), TRUE))) return;
    dll->asked = 1;
    note_kind(l, dll->s);
    set = is_apiset(dll->s);
    whole = set ? FROM_WINDOWS : where_from(j, dll->s, NULL);
    if (whole == FROM_NOBODY && among_them(l, dll->s)) whole = FROM_ITSELF;
    if (whole == FROM_NOBODY && !dll->windows) whole = OTHERS;
    if (whole == FROM_NOBODY && how == AT_START && all_say_no(j, thunk_rva)) whole = FROM_NO;
    if (whole == FROM_ITSELF && !l->folder) {
        WCHAR p[MAX_PATH];
        join(p, j->appdir, dll->s);
        if (file_exists(p)) add_file(p, l);                   /* one program: its own DLLs too */
    }
    if (whole >= FROM_ITSELF) put(l, dll, none, NULL, file, how, whole);
    if (whole == FROM_ITSELF || whole == OTHERS || whole == FROM_RUNTIME) return;
    for (o = rva2off(j->p, thunk_rva); o && o + (j->p->is64 ? 8 : 4) <= j->p->size && n < 65536; o += j->p->is64 ? 8 : 4, n++) {
        ULONGLONG v = j->p->is64 ? *(ULONGLONG *)(j->p->d + o) : *(DWORD *)(j->p->d + o);
        char num[16];
        const char *name = num;
        word *w;
        int who;
        if (!v) break;
        if (j->p->is64 ? v >> 63 : v >> 31) wsprintfA(num, "#%u", (DWORD)(v & 0xFFFF));
        else if (!(name = pe_str(j->p, (DWORD)(v & 0x7FFFFFFF) + 2)) || !*name || vx_strlen(name) > 300) continue;
        if (!(w = keep(name, vx_strlen(name), FALSE))) { l->bad = TRUE; return; }
        if (!w->a) w->a = find_api(name);
        w->file = file + 1;
        who = whole == FROM_NOBODY || whole == FROM_NO ? FROM_NOBODY : where_from(j, dll->s, name);
        if (who == FROM_NOBODY && how == AT_START && says_no(j, name)) who = FROM_NO;
        put(l, dll, w, w->a, file, how, who);
    }
}

static void tables(list *l, job *j, int file)
{
    pe *p = j->p;
    DWORD o;
    if (p->ndir > 1 && p->dir[1].VirtualAddress)
        for (o = rva2off(p, p->dir[1].VirtualAddress); o && o + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= p->size; o += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
            const IMAGE_IMPORT_DESCRIPTOR *id = (const void *)(p->d + o);
            if (!id->Name) break;
            if (id->OriginalFirstThunk || !id->TimeDateStamp)
                table(l, j, file, id->Name, id->OriginalFirstThunk ? id->OriginalFirstThunk : id->FirstThunk, AT_START);
        }
    if (p->ndir > 13 && p->dir[13].VirtualAddress)
        for (o = rva2off(p, p->dir[13].VirtualAddress); o && o + 32 <= p->size; o += 32) {
            const DWORD *dd = (const DWORD *)(p->d + o);
            DWORD name = dd[1], names = dd[4];
            if (!name) break;
            if (!(dd[0] & 1)) { name -= (DWORD)p->base; names -= (DWORD)p->base; }      /* (VC6: addresses) */
            table(l, j, file, name, names, WHEN_NEEDED);
        }
}

static BOOL ident(BYTE c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
static BOOL upper(BYTE c) { return c >= 'A' && c <= 'Z'; }

/* A documented function: who has it? Asked in every DLL the documentation names; then in the
 * usual ones, because it often names an inner DLL (kernelbase, runtimeobject.lib's) for one
 * that programs, and VistaExt, have elsewhere. */
static int who_has(job *j, const api *a)
{
    static const char *const usual[] = { "kernel32.dll", "user32.dll", "advapi32.dll", "ntdll.dll", "ole32.dll", "combase.dll", "version.dll", "psapi.dll",
        "secur32.dll", "shlwapi.dll", "shell32.dll", "gdi32.dll", "rpcrt4.dll", "" };
    const char *m = a->more;
    int who = where_from(j, a->dll, a->name), k;
    unsigned i;
    if (who >= FROM_RUNTIME && (k = where_quick(j, a->dll, a->name)) < FROM_RUNTIME) who = k;    /* (given by name only: byname.h) */
    while (who >= FROM_RUNTIME && *m) {
        char dll[64];
        for (i = 0; *m && *m != ','; m++) if (i < 63) dll[i++] = *m;
        dll[i] = 0;
        if (*m) m++;
        if ((k = where_quick(j, dll, a->name)) < FROM_RUNTIME) who = k;
    }
    for (i = 0; who >= FROM_RUNTIME && i < sizeof(usual) / sizeof(usual[0]); i++)
        if ((k = where_quick(j, usual[i], a->name)) < FROM_RUNTIME) who = k;
    return who;
}

/* the same for the other kind of program: Windows has some functions for 64-bit programs only
 * (RtlVirtualUnwind), or for 32-bit ones only */
static BOOL other_bits_only(const job *j, const api *a)
{
    logger lg = { NULL, NULL };
    WCHAR dir[MAX_PATH];
    pe p;
    job o;
    if (a->only) return a->only != (j->p->is64 ? '6' : '3');               /* (a 32-bit Windows has no other DLLs to look in) */
    vx_memset(&p, 0, sizeof(p));
    vx_memset(&o, 0, sizeof(o));
    p.is64 = !j->p->is64;
    sys_dir(p.is64, dir);
    o.p = &p; o.log = &lg; o.sysdir = dir; o.appdir = L""; o.path = L"";
    return who_has(&o, a) == FROM_WINDOWS;
}

/* is this Windows Runtime class there? */
static int who_has_class(const char *name)
{
    static const WCHAR base[] = L"SOFTWARE\\Microsoft\\WindowsRuntime\\ActivatableClassId\\";
    WCHAR key[400];
    SIZE_T n = vx_wcslen(base), i;
    DWORD maj = 0, min = 0;
    HKEY k;
    vx_wcscpyn(key, base, 400);
    for (i = 0; name[i] && n < 399; i++) key[n++] = (BYTE)name[i];
    key[n] = 0;
    vx_real_version(&maj, &min);                              /* (Vista and 7 have no Windows Runtime) */
    if ((maj > 6 || (maj == 6 && min >= 2)) && !RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) { RegCloseKey(k); return FROM_WINDOWS; }
    for (i = 0; i < sizeof(g_our_classes) / sizeof(g_our_classes[0]); i++) if (!cmp(name, g_our_classes[i])) return FROM_VISTAEXT;
    return FROM_NOBODY;
}

/* "Windows.UI.Notifications.ToastNotificationManager" at d (step 2: UTF-16) */
static DWORD class_at(const BYTE *d, DWORD left, DWORD step, char *out)
{
    static const char *const no[] = { "Windows.Win32", "Windows.Wdk", "Windows.Forms", "Windows.Common", "Windows.Internal" };
    DWORD n = 0, i, part = 0, parts = 1;
    while ((n + 1) * step <= left && n < 200 && (ident(d[n * step]) || d[n * step] == '.') && (step == 1 || !d[n * step + 1])) {
        out[n] = (char)d[n * step];
        n++;
    }
    while (n && out[n - 1] == '.') n--;
    out[n] = 0;
    for (i = 0; i < n; i++) if (out[i] == '.') { parts++; part = i + 1; if (!upper((BYTE)out[i + 1])) return 0; }
    if (parts < 4 && !(parts == 3 && n - part > 3)) return 0;
    if (out[part] == 'I' && upper((BYTE)out[part + 1])) return 0;                     /* an interface */
    for (i = 0; i < sizeof(no) / sizeof(no[0]); i++) if (starts_i(out, no[i])) return 0;
    return n;
}

/* what is written in the file: functions, Windows Runtime classes, DLLs */
static void names(list *l, job *j, int file)
{
    const BYTE *d = j->p->d;
    DWORD size = j->p->size, i = 0;
    BOOL net = j->p->ndir > 14 && j->p->dir[14].VirtualAddress;       /* (.NET: "Windows.UI" there is a namespace) */
    expset *mine = get_exports(j->path);
    word *none = keep("", 0, FALSE);
    WCHAR (*dlls)[64];
    int k, n;
    while (i < size) {
        DWORD from = i, big = 0, small = 0;
        while (i < size && ident(d[i])) { if (upper(d[i])) big++; else if (d[i] >= 'a') small++; i++; }
        if (i - from >= 5 && i - from < 64 && i < size && !d[i] && small && big > (DWORD)upper(d[from]) && (!from || d[from - 1] != '.')) {
            char s[64];
            const api *a;
            vx_memcpy(s, d + from, i - from);
            s[i - from] = 0;
            {
                int who = FROM_NOBODY;
                const char *dll;
                if (!(a = find_api(s)) && net && i - from < 62) {                /* (.NET adds the W itself) */
                    char t[64];
                    wsprintfA(t, "%sW", s);
                    if ((a = find_api(t))) vx_memcpy(s, t, sizeof(s));
                }
                dll = a ? a->dll : i - from >= 8 ? known_function(j, s) : NULL;
                word *w = dll ? keep(s, vx_strlen(s), FALSE) : NULL;
                if (w && w->file != file + 1 && !(mine && mine->found && find(mine, s) >= 0)) {
                    w->file = file + 1;
                    w->a = a;
                    who = a ? who_has(j, a) : where_from(j, dll, s);
                    if (who != FROM_NOBODY || !a || !other_bits_only(j, a))
                        put(l, keep(dll, vx_strlen(dll), TRUE), w, a, file, BY_NAME, who);
                }
            }
        }
        if (d[from] == 'W' && from + 20 < size && (!from || (!ident(d[from - 1]) && d[from - 1] != '.'))) {
            DWORD step = d[from + 1] ? 1 : 2, c;
            char s[204];
            BOOL maybe = TRUE;
            for (c = 0; c < 8 && maybe; c++) maybe = d[from + c * step] == (BYTE)"Windows."[c];
            if (maybe && !(step == 1 && net) && (c = class_at(d + from, size - from, step, s))) {
                word *w = keep(s, c, FALSE);
                if (w && w->file != file + 1) {
                    w->file = file + 1;
                    put(l, none, w, NULL, file, BY_NAME, who_has_class(s));
                }
                i = from + c * step;
            }
        }
        if (i == from) i++;
    }
    if (!(dlls = HeapAlloc(GetProcessHeap(), 0, 256 * sizeof(*dlls)))) return;
    n = named_in(d, size, dlls);
    for (k = 0; k < n; k++) {
        char s[64];
        word *w;
        int c;
        for (c = 0; dlls[k][c]; c++) s[c] = (char)dlls[k][c];
        s[c] = 0;
        if (!(w = keep(s, (SIZE_T)c, TRUE)) || !w->windows || w->file == file + 1 || is_apiset(w->s)) continue;
        w->file = file + 1;
        note_kind(l, w->s);
        put(l, w, none, NULL, file, BY_NAME, where_from(j, w->s, NULL));
    }
    HeapFree(GetProcessHeap(), 0, dlls);
}

static void look(list *l, int k)
{
    logger lg = { NULL, NULL };
    WCHAR sysdir[MAX_PATH], appdir[MAX_PATH], path[MAX_PATH];
    DWORD size, i, n0 = l->n;
    BYTE *d;
    pe p;
    job j;
    vx_wcscpyn(path, l->f[k].path, MAX_PATH);                 /* (l->f may move) */
    if (!(d = read_file(path, &size))) return;
    if (pe_open(&p, d, size)) {
        l->f[k].looked = TRUE;
        l->f[k].is64 = p.is64;
        l->f[k].program = !(*(WORD *)(d + p.nt + 4 + 18) & IMAGE_FILE_DLL);
        l->seen++;
        vx_memset(&j, 0, sizeof(j));
        sys_dir(p.is64, sysdir);
        vx_wcscpyn(appdir, path, MAX_PATH);
        for (i = (DWORD)vx_wcslen(appdir); i && appdir[i - 1] != '\\'; i--) ;
        appdir[i ? i - 1 : 0] = 0;
        j.p = &p; j.log = &lg; j.sysdir = sysdir; j.appdir = appdir; j.path = path;
        tables(l, &j, k);
        /* the DLLs it imports are not "by name" as well */
        for (i = n0; i < l->n; i++) l->u[i].dll->file = k + 1;
        names(l, &j, k);
    }
    release_file(d);
}

/* ---- in order --------------------------------------------------------------------------- */
static int order(const use *a, const use *b)
{
    int c;
    if (a->who != b->who) return (int)a->who - (int)b->who;
    if (a->dll != b->dll && (c = cmp(a->dll->s, b->dll->s))) return c;
    if (a->name != b->name && (c = cmp(a->name->s, b->name->s))) return c;
    return a->how != b->how ? (int)a->how - (int)b->how : a->file - b->file;
}

static void sort(use *u, DWORD n)
{
    DWORD i, k, start;
    for (start = n / 2; n > 1; ) {                          /* (a heap sort: folders have 100,000 lines) */
        use t;
        if (start) t = u[--start];
        else { t = u[--n]; u[n] = u[0]; }
        for (i = start; (k = i * 2 + 1) < n; i = k) {
            if (k + 1 < n && order(&u[k], &u[k + 1]) < 0) k++;
            if (order(&t, &u[k]) >= 0) break;
            u[i] = u[k];
        }
        u[i] = t;
    }
}

static const WCHAR *short_name(const list *l, int file)
{
    SIZE_T n = vx_wcslen(l->root);
    const WCHAR *p = l->f[file].path;
    return !vx_wcsnicmp(p, l->root, n) && p[n] == '\\' ? p + n + 1 : p;
}

/* the uses [i, end) are of one thing: end */
static DWORD same(const list *l, DWORD i, int *how)
{
    DWORD e = i;
    *how = BY_NAME;
    while (e < l->n && l->u[e].who == l->u[i].who && l->u[e].dll == l->u[i].dll && l->u[e].name == l->u[i].name) {
        if (l->u[e].how < *how) *how = l->u[e].how;
        e++;
    }
    return e;
}

static void missing(const list *l, buf *b, int who, int which, const char *title, const char *means)
{
    DWORD i, e, n = 0;
    int how;
    for (i = 0; i < l->n; i = e) {
        const use *u = &l->u[i];
        char since[40];
        DWORD k, files = 0;
        e = same(l, i, &how);
        if (u->who != who || how != which) continue;
        if (!n++) { add(b, "\r\n"); add(b, title); add(b, "\r\n  ("); add(b, means); add(b, ")\r\n"); }
        add(b, "  ");
        add(b, u->name->s[0] ? u->name->s : "the whole DLL");
        if (u->dll->s[0]) { add(b, "   "); add(b, u->dll->s); }
        since_words(u->a, since);
        if (since[0]) { add(b, "   since "); add(b, since); }
        add(b, "\r\n      ");
        add(b, area_of(u->dll->s, u->a, u->name->s));
        if (u->a && u->a->text[0]) { add(b, ": "); add(b, u->a->text); }
        add(b, "\r\n      used by ");
        for (k = i; k < e; k++) {
            if (k > i && l->u[k].file == l->u[k - 1].file) continue;
            if (files < 4) { if (files) add(b, ", "); add_w(b, short_name(l, l->u[k].file)); }
            files++;
        }
        if (files > 4) { add(b, " and "); add_num(b, files - 4); add(b, " more"); }
        add(b, "\r\n");
    }
}

/* "  kernel32.dll: A, B, C" for all of one owner */
static void by_dll(const list *l, buf *b, int who, const char *title)
{
    DWORD i, e, n = 0;
    word *dll = NULL;
    SIZE_T line = 0;
    int how;
    for (i = 0; i < l->n; i = e) {
        const use *u = &l->u[i];
        e = same(l, i, &how);
        if (u->who != who) continue;
        if (!n++) { add(b, "\r\n"); add(b, title); }
        if (u->dll != dll) { add(b, "\r\n  "); add(b, u->dll->s[0] ? u->dll->s : "Windows Runtime"); dll = u->dll; line = 0; if (u->name->s[0]) add(b, ": "); }
        else if (line > 90) { add(b, ",\r\n      "); line = 0; }
        else add(b, ", ");
        add(b, u->name->s);
        line += vx_strlen(u->name->s) + 2;
    }
    if (n) add(b, "\r\n");
}

typedef struct { const char *area; DWORD n, lacks, ours; const char *some[4]; } area;
static void areas(const list *l, buf *b)
{
    static area a[160];
    DWORD i, e, k, n = 0;
    int how;
    vx_memset(a, 0, sizeof(a));
    for (i = 0; i < l->n; i = e) {
        const use *u = &l->u[i];
        const char *s;
        e = same(l, i, &how);
        if (u->who == FROM_ITSELF || u->who == OTHERS) continue;
        s = area_of(u->dll->s, u->a, u->name->s);
        for (k = 0; k < n && cmp(a[k].area, s); k++) ;
        if (k == n) { if (n == 160) continue; a[n++].area = s; }
        a[k].lacks += u->who == FROM_NOBODY || u->who == FROM_NO;
        a[k].ours += u->who == FROM_VISTAEXT;
        if (a[k].n < 4) a[k].some[a[k].n] = u->name->s[0] ? u->name->s : u->dll->s;
        a[k].n++;
    }
    add(b, "\r\nWHAT IT USES WINDOWS FOR\r\n");
    while (n) {                                              /* most used first */
        DWORD best = 0;
        for (k = 1; k < n; k++) if (a[k].n > a[best].n) best = k;
        add(b, "  "); add(b, a[best].area); add(b, ": "); add_num(b, a[best].n);
        if (a[best].ours) { add(b, ", "); add_num(b, a[best].ours); add(b, " from VistaExt"); }
        if (a[best].lacks) { add(b, ", "); add_num(b, a[best].lacks); add(b, " MISSING"); }
        add(b, "  (");
        for (k = 0; k < a[best].n && k < 4; k++) { if (k) add(b, ", "); add(b, a[best].some[k]); }
        add(b, a[best].n > 4 ? ", ...)\r\n" : ")\r\n");
        a[best] = a[--n];
    }
}

static void head(buf *b, const char *title)
{
    SYSTEMTIME t;
    char s[200];
    DWORD maj = 0, min = 0;
    WCHAR w[MAX_PATH];
    add(b, title);
    add(b, "\r\n\r\n");
    GetLocalTime(&t);
    vx_real_version(&maj, &min);
    sys_dir(TRUE, w);
    wsprintfA(s, "Made %04u-%02u-%02u %02u:%02u by VistaExt %s (%s) on Windows %u.%u\r\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
              VX_VERSION, VX_VERSION_NAME, maj, min);
    add(b, s);
}

static const char g_source[] =
    "\r\nWhat the functions are for, and since which Windows they are there: from Microsoft's documentation\r\n"
    "(https://github.com/MicrosoftDocs/sdk-api, (c) Microsoft Corporation, Creative Commons Attribution 4.0,\r\n"
    "https://creativecommons.org/licenses/by/4.0/), shortened.\r\n";

static void mark_windows_dlls(void)
{
    static const char *const more[] = { "kernel32.dll", "user32.dll", "ntdll.dll", "msvcrt.dll", "d3d12.dll", "dxcore.dll", "xinput1_4.dll", "gameinput.dll",
        "xaudio2_9.dll", "xaudio2_8.dll", "mfplat.dll", "dcomp.dll", "windows.media.dll", "combase.dll", "shcore.dll", "directml.dll", "windows.ui.dll" };
    DWORD i;
    word *w;
    for (i = 0; i < g_api.n; i++) if ((w = keep(g_api.a[i].dll, vx_strlen(g_api.a[i].dll), TRUE))) w->windows = 1;
    /* (the other DLLs of a function are Windows' too, but each is the first of some other function) */
    for (i = 0; i < sizeof(more) / sizeof(more[0]); i++) if ((w = keep(more[i], vx_strlen(more[i]), TRUE))) w->windows = 1;
}

static void forget_words(void)
{
    unsigned i;
    for (i = 0; i < 8192; i++) while (g_words[i]) { word *w = g_words[i]; g_words[i] = w->next; HeapFree(GetProcessHeap(), 0, w); }
}

static void write_uses(list *l, buf *t, buf *c, vxp_uses *u)
{
    DWORD i, e;
    int how, k, bits[2] = { 0, 0 }, programs = 0;
    BOOL any = FALSE;
    cell(c, "who has it", FALSE); cell(c, "function or class", FALSE); cell(c, "DLL", FALSE); cell(c, "how it is used", FALSE);
    cell(c, "what for", FALSE); cell(c, "first Windows", FALSE); cell(c, "description", FALSE); cell(c, "used by", FALSE); cell(c, "bits", TRUE);
    for (i = 0; i < l->n; i++) {
        const use *x = &l->u[i];
        char since[40];
        buf name = { NULL, 0, 0, FALSE };
        since_words(x->a, since);
        add_w(&name, short_name(l, x->file));
        cell(c, g_who[x->who], FALSE); cell(c, x->name->s, FALSE); cell(c, x->dll->s, FALSE); cell(c, g_how[x->how], FALSE);
        cell(c, x->who == FROM_ITSELF || x->who == OTHERS ? "" : area_of(x->dll->s, x->a, x->name->s), FALSE);
        cell(c, since, FALSE); cell(c, x->a ? x->a->text : "", FALSE); cell(c, name.s ? name.s : "", FALSE);
        cell(c, l->f[x->file].is64 ? "64" : "32", TRUE);
        if (name.s) HeapFree(GetProcessHeap(), 0, name.s);
    }
    for (i = 0; i < l->n; i = e) {
        e = same(l, i, &how);
        k = l->u[i].who;
        if (k == FROM_ITSELF || k == OTHERS || k == FROM_RUNTIME) continue;
        u->uses++;
        if (k == FROM_WINDOWS) u->windows++;
        else if (k == FROM_VISTAEXT) u->vistaext++;
        else { u->missing++; u->at_start += how == AT_START && k == FROM_NOBODY; }
    }
    for (k = 0; k < l->nf; k++) if (l->f[k].looked) { bits[l->f[k].is64]++; programs += l->f[k].program; }
    u->files = l->seen;

    head(t, "VistaExt: what a program uses of Windows");
    add_wide_line(t, l->folder ? "Folder:           " : "Program:          ", l->folder ? l->root : l->f[0].path);
    add(t, "Files looked at:  "); add_num(t, (DWORD)l->seen); add(t, " ("); add_num(t, (DWORD)programs); add(t, " programs; ");
    add_num(t, (DWORD)bits[1]); add(t, " are 64-bit, "); add_num(t, (DWORD)bits[0]); add(t, " are 32-bit)\r\n");
    for (i = 0; i < sizeof(g_kind) / sizeof(g_kind[0]); i++) {
        DWORD e2;
        if (!l->kinds[i]) continue;
        for (e2 = 0; e2 < i && !(l->kinds[e2] && !cmp(g_kind[e2].kind, g_kind[i].kind)); e2++) ;
        if (e2 < i) continue;
        add(t, any ? "; " : "Kind of program:  ");
        add(t, g_kind[i].kind);
        any = TRUE;
    }
    if (any) add(t, "\r\n");
    add(t, "\r\nIt uses "); add_num(t, (DWORD)u->uses); add(t, " functions, DLLs and classes of Windows. This Windows has "); add_num(t, (DWORD)u->windows);
    add(t, ", VistaExt adds "); add_num(t, (DWORD)u->vistaext); add(t, ", and "); add_num(t, (DWORD)u->missing); add(t, " are MISSING");
    if (u->missing) { add(t, " ("); add_num(t, (DWORD)u->at_start); add(t, " of them needed at the start of a file)"); }
    add(t, ".\r\nEvery one of them, with the file that uses it: the table beside this text (.csv; a spreadsheet opens it).\r\n");
    if (!u->missing) add(t, "\r\nNothing is missing.\r\n");
    missing(l, t, FROM_NOBODY, AT_START, "MISSING, NEEDED AT START", "Windows does not start a program, or load a DLL, that needs one of these");
    missing(l, t, FROM_NO, AT_START, "NOT SUPPORTED, BUT IT STARTS", "VistaExt cannot do these either; it tells the program so when it calls one, instead of Windows not starting it");
    missing(l, t, FROM_NOBODY, WHEN_NEEDED, "MISSING, LOADED WHEN NEEDED", "the program starts; the part of it that uses one of these fails");
    missing(l, t, FROM_NOBODY, BY_NAME, "MISSING, ASKED FOR BY NAME", "the names are written in the program: it asks for them while it runs, and most programs go on without");
    areas(l, t);
    by_dll(l, t, FROM_VISTAEXT, "ADDED BY VISTAEXT");
    by_dll(l, t, FROM_RUNTIME, "FROM MICROSOFT'S VISUAL C++ RUNTIME, NOT ON THIS PC (its own installer brings it)");
    by_dll(l, t, OTHERS, "DLLS THAT ARE NOT WINDOWS', AND WERE NOT FOUND (a driver's, or another program's)");
    by_dll(l, t, FROM_ITSELF, "ITS OWN DLLS");
    add(t, "\r\nNot in this list: COM objects a program asks for by number, and what is packed or encrypted in it.\r\n");
    if (g_api.n) add(t, g_source);
}

BOOL vxp_uses_list(const WCHAR *path, const WCHAR *out, vxp_log_fn step, void *ctx, vxp_uses *u)
{
    static list l;
    WCHAR root[MAX_PATH], csv[MAX_PATH];
    buf t = { NULL, 0, 0, FALSE }, c = { NULL, 0, 0, FALSE };
    DWORD a = GetFileAttributesW(path);
    BOOL ok = FALSE;
    SIZE_T n;
    int k;
    vx_memset(u, 0, sizeof(*u));
    if (a == INVALID_FILE_ATTRIBUTES) return FALSE;
    pl_lock();
    cache_trim();
    vx_memset(&l, 0, sizeof(l));
    vx_wcscpyn(root, path, MAX_PATH);
    n = vx_wcslen(root);
    l.folder = (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (!l.folder) while (n && root[n - 1] != '\\') n--;
    if (n && root[n - 1] == '\\') n--;
    root[n] = 0;
    l.root = root;
    load_api();
    mark_windows_dlls();
    if (l.folder) walk(root, add_file, &l, 0);
    else add_file(path, &l);
    for (k = 0; k < l.nf && !l.bad; k++) {
        if (step) step(ctx, short_name(&l, k));
        look(&l, k);
    }
    if (l.seen && !l.bad) {
        sort(l.u, l.n);
        write_uses(&l, &t, &c, u);
        beside(out, csv);
        ok = save(out, &t) && save(csv, &c);
    }
    if (t.s) HeapFree(GetProcessHeap(), 0, t.s);
    if (c.s) HeapFree(GetProcessHeap(), 0, c.s);
    if (l.u) HeapFree(GetProcessHeap(), 0, l.u);
    if (l.f) HeapFree(GetProcessHeap(), 0, l.f);
    forget_words();
    pl_unlock();
    return ok;
}

/* ---- what VistaExt lacks ------------------------------------------------------------------ */
int vxp_lacks_list(const WCHAR *out)
{
    logger lg = { NULL, NULL };
    WCHAR dir[2][MAX_PATH], win[MAX_PATH], csv[MAX_PATH];
    buf t = { NULL, 0, 0, FALSE }, c = { NULL, 0, 0, FALSE }, lines[2] = { { NULL, 0, 0, FALSE }, { NULL, 0, 0, FALSE } };
    DWORD i, count[2] = { 0, 0 };
    int b, first = 0, total = -1;
    pe p[2];
    job j[2];
    SYSTEM_INFO si;
    pl_lock();
    cache_trim();
    load_api();
    if (!g_api.n) goto end;
    GetNativeSystemInfo(&si);
    if (si.wProcessorArchitecture != PROCESSOR_ARCHITECTURE_AMD64) first = 1;           /* [0]: 64-bit, [1]: 32-bit */
    vx_memset(j, 0, sizeof(j));
    vx_memset(p, 0, sizeof(p));
    GetWindowsDirectoryW(win, MAX_PATH);
    for (b = 0; b < 2; b++) {
        p[b].is64 = !b;
        sys_dir(!b, dir[b]);
        j[b].p = &p[b]; j[b].log = &lg; j[b].sysdir = dir[b]; j[b].appdir = L""; j[b].path = L"";
    }
    cell(&c, "function", FALSE); cell(&c, "DLL", FALSE); cell(&c, "first Windows", FALSE); cell(&c, "what for", FALSE);
    cell(&c, "64-bit programs", FALSE); cell(&c, "32-bit programs", FALSE); cell(&c, "description", TRUE);
    for (total = 0, i = 0; i < g_api.n; i++) {
        const api *a = &g_api.a[i];
        BOOL lacks[2] = { FALSE, FALSE };
        char since[40];
        buf *x = &lines[!a->since[0]];
        int who[2] = { FROM_NOBODY, FROM_NOBODY };
        for (b = first; b < 2; b++) lacks[b] = (who[b] = who_has(&j[b], a)) >= FROM_RUNTIME;
        if (who[0] == FROM_WINDOWS || who[1] == FROM_WINDOWS) continue;        /* (Windows has it for one kind of program only: as made) */
        if (a->only == '6') lacks[1] = FALSE;                                   /* (32-bit programs have no function tables, on any Windows) */
        if (a->only == '3') lacks[0] = FALSE;
        if (!lacks[0] && !lacks[1]) continue;
        since_words(a, since);
        cell(&c, a->name, FALSE); cell(&c, a->dll, FALSE); cell(&c, since, FALSE); cell(&c, area_of(a->dll, a, a->name), FALSE);
        cell(&c, first ? "" : lacks[0] ? "MISSING" : "there", FALSE); cell(&c, lacks[1] ? "MISSING" : "there", FALSE); cell(&c, a->text, TRUE);
        add(x, "  "); add(x, a->name); add(x, "   "); add(x, a->dll);
        if (since[0]) { add(x, "   since "); add(x, since); }
        if (!first && lacks[0] != lacks[1]) add(x, lacks[0] ? "   (64-bit programs only)" : "   (32-bit programs only)");
        if (a->text[0]) { add(x, "\r\n      "); add(x, a->text); }
        add(x, "\r\n");
        count[!a->since[0]]++;
        total++;
    }
    head(&t, "VistaExt: functions that this Windows lacks, with VistaExt too");
    add(&t, "Looked for: "); add_num(&t, g_api.n); add(&t, " functions in Microsoft's documentation of the Windows API. Not there: "); add_num(&t, (DWORD)total);
    add(&t, ".\r\nThe same as a table: the file beside this text (.csv). Classes and COM objects are not in it: only functions.\r\n");
    add(&t, "\r\nFROM NEWER WINDOWS: "); add_num(&t, count[0]); add(&t, "\r\n");
    if (lines[0].s) add(&t, lines[0].s);
    add(&t, "\r\nTHE DOCUMENTATION DOES NOT SAY WHICH WINDOWS: "); add_num(&t, count[1]);
    add(&t, "\r\n  (also old ones that Microsoft removed, of servers, or of parts of Windows that are not installed)\r\n");
    if (lines[1].s) add(&t, lines[1].s);
    add(&t, g_source);
    beside(out, csv);
    if (lines[0].bad || lines[1].bad || !save(out, &t) || !save(csv, &c)) total = -1;
end:
    if (t.s) HeapFree(GetProcessHeap(), 0, t.s);
    if (c.s) HeapFree(GetProcessHeap(), 0, c.s);
    for (b = 0; b < 2; b++) if (lines[b].s) HeapFree(GetProcessHeap(), 0, lines[b].s);
    pl_unlock();
    return total;
}
