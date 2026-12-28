/* vxstore.exe - programs of the Microsoft Store on a Windows that has no Store (docs/superpowers/specs, "Get a Store app").
 *
 *   vxstore search <words, or a link to a page of the Store>
 *   vxstore show <ref>
 *   vxstore get <ref> [<folder>]                  (without one: Downloads)
 *
 * Output (UTF-8 when redirected), one item a line, a tab between the parts:
 *   APP <ref> <how> <name> <maker> <version>      how: store   the maker's own installer, named by the Store
 *                                                      maker   a package in the Store; this is its maker's own download
 *                                                      list    not from the Store: only in winget's list
 *                                                      only    nothing but the Store has it: cannot be installed
 *   NOTE <text>                                   a part of the answer is missing
 *   NAME, MAKER, VERSION, KIND (setup, msi, msix, portable, zip), HOST, INNER (what to start in a zip)
 *   PART <file>, PROGRESS <KB> <KB of it all, or 0>, FILE <the downloaded file>
 * <ref>: store:<ID> or winget:<name in winget's list>. Exit codes: store.h. */
#include "store.h"
#include <shlobj.h>

#define APPS 60
typedef struct { WCHAR ref[140], name[128], maker[128], version[64]; int how, rank; } app;
enum { H_STORE, H_MAKER, H_LIST, H_ONLY };
static app g_apps[APPS + 1];                              /* in this order: */
static int order(const app *a) { return a->rank < 0 ? -1 : a->how; }      /* (rank -1: exactly what was asked for, though only the Store has it) */
static int g_napps;
static store_app g_store[25];
static offer g_offer;

static void line(const WCHAR *key, const WCHAR *text)
{
    if (!text[0]) return;
    con_write(key); con_write(L"\t"); con_write(text); con_write(L"\r\n");
}

/* ---- one program under two names ---------------------------------------------------- */
static void lower(WCHAR *s) { CharLowerBuffW(s, (DWORD)vx_wcslen(s)); }
static BOOL letter(WCHAR c) { return IsCharAlphaNumericW(c); }

/* "OpenAI, Inc." and "openai": letters and digits only; <bare>: without what only says which kind of company it is */
static void maker_name(const WCHAR *s, BOOL bare, WCHAR *out, SIZE_T cch)
{
    static const WCHAR *kinds[] = { L"inc", L"llc", L"ltd", L"limited", L"gmbh", L"ab", L"ag", L"corp", L"corporation", L"co", L"company",
                                    L"sa", L"sas", L"srl", L"bv", L"sro", L"oy", L"as", L"kg", L"pte", L"pty" };
    WCHAR w[128];
    SIZE_T o = 0, n;
    unsigned i;
    while (*s) {
        for (; *s && !letter(*s); s++) ;
        for (n = 0; letter(*s); s++) if (n < 127) w[n++] = *s;
        w[n] = 0;
        lower(w);
        for (i = 0; bare && i < sizeof(kinds) / sizeof(kinds[0]); i++) if (!vx_wcscmp(w, kinds[i])) n = 0;
        for (i = 0; i < n && o + 1 < cch; i++) out[o++] = w[i];
    }
    out[o] = 0;
}

/* the kinds of a program that are not each other */
static DWORD editions(const WCHAR *s)
{
    static const WCHAR *k[] = { L"beta", L"preview", L"insider", L"insiders", L"nightly", L"canary", L"dev", L"developer", L"alpha", L"esr", L"lts", L"portable" };
    WCHAR w[32];
    DWORD r = 0;
    unsigned i, n;
    while (*s) {
        for (; *s && !letter(*s); s++) ;
        for (n = 0; letter(*s); s++) if (n < 31) w[n++] = *s;
        w[n] = 0;
        lower(w);
        for (i = 0; i < sizeof(k) / sizeof(k[0]); i++) if (!vx_wcscmp(w, k[i])) r |= 1u << i;
    }
    return r;
}

/* without the maker's name before it ("Mozilla Firefox": "firefox"), in lower case, one space between words */
static void short_name(const WCHAR *name, const WCHAR *maker, WCHAR *out)
{
    WCHAR m[64];
    SIZE_T n = 0, o = 0;
    for (; maker[n] && letter(maker[n]) && n < 63; n++) m[n] = maker[n];
    m[n] = 0;
    if (n && !vx_wcsnicmp(name, m, n) && name[n] == ' ' && letter(name[n + 1])) name += n + 1;
    for (; *name && o < 127; name++) if (*name != ' ' || (o && out[o - 1] != ' ')) out[o++] = *name;
    while (o && out[o - 1] == ' ') o--;
    out[o] = 0;
    lower(out);
}

/* the Store's name is the list's, or the list's with an addition ("Spotify - Music and Podcasts") */
static BOOL same_name(const WCHAR *store, const WCHAR *smaker, const WCHAR *lname, const WCHAR *lmaker)
{
    WCHAR a[128], b[128];
    SIZE_T n;
    const WCHAR *p;
    if (editions(store) != editions(lname)) return FALSE;
    short_name(store, smaker, a);
    short_name(lname, lmaker, b);
    for (n = 0; b[n] && !(b[n] == ' ' && b[n + 1] == '('); n++) ;     /* "Mozilla Firefox (en-US)" */
    b[n] = 0;
    if (!n || vx_wcsnicmp(a, b, n)) return FALSE;
    p = a + n;
    if (!*p || *p == ':' || *p == ',') return TRUE;
    if (*p != ' ') return FALSE;
    p++;
    return *p == '(' || *p == '-' || *p == 0x2013 || *p == 0x2014 || *p == '|' || !vx_wcsnicmp(p, L"by ", 3) || !vx_wcsnicmp(p, L"for ", 4);
}

/* who made the program in row <row>: loaded once */
typedef struct { LONGLONG row; span maker; } made_by;
static made_by *g_makers;
static DWORD g_nmakers, g_room;
static BOOL one_maker(void *ctx, const field *f)
{
    (void)ctx;
    if (f[0].type != F_TEXT || f[1].type != F_INT) return TRUE;
    if (g_nmakers == g_room) {
        DWORD n = g_room ? g_room * 2 : 32768;
        made_by *m = g_makers ? HeapReAlloc(GetProcessHeap(), 0, g_makers, n * sizeof(*m)) : HeapAlloc(GetProcessHeap(), 0, n * sizeof(*m));
        if (!m) return FALSE;
        g_makers = m; g_room = n;
    }
    g_makers[g_nmakers].row = f[1].i;
    g_makers[g_nmakers++].maker = f[0].s;
    return TRUE;
}

static BOOL same_maker(const WCHAR *maker, LONGLONG row)
{
    WCHAR a[128], b[128], l[128];
    DWORD i;
    maker_name(maker, FALSE, a, 128);
    maker_name(maker, TRUE, b, 128);
    if (!a[0]) return FALSE;
    for (i = 0; i < g_nmakers; i++) {
        if (g_makers[i].row != row) continue;
        yaml_text(g_makers[i].maker, l, 128);
        if (!vx_wcscmp(l, a) || (b[0] && !vx_wcscmp(l, b))) return TRUE;
    }
    return FALSE;
}

typedef struct { const store_app *a; LONGLONG row; WCHAR id[128], name[128], version[64]; BOOL found; } match;

static BOOL by_family(void *ctx, const field *f)
{
    match *m = ctx;
    WCHAR t[128];
    if (f[0].type != F_TEXT || f[1].type != F_INT || f[0].s.n > 127) return TRUE;
    yaml_text(f[0].s, t, 128);
    if (vx_wcsicmp(t, m->a->family)) return TRUE;
    m->row = f[1].i;
    return FALSE;
}

static BOOL ends(const WCHAR *s, const WCHAR *e) { SIZE_T a = vx_wcslen(s), b = vx_wcslen(e); return a >= b && !vx_wcsicmp(s + a - b, e); }

static BOOL by_name(void *ctx, const field *f)
{
    match *m = ctx;
    WCHAR id[128], name[128], maker[128];
    SIZE_T n;
    if (f[1].type != F_TEXT || f[2].type != F_TEXT) return TRUE;
    yaml_text(f[1].s, id, 128);
    yaml_text(f[2].s, name, 128);
    if (m->row) { if (f[0].i != m->row) return TRUE; }
    else {
        for (n = 0; id[n] && id[n] != '.'; n++) maker[n] = id[n];
        maker[n] = 0;
        if (ends(id, L".MSIX") || !same_name(m->a->name, m->a->maker, name, maker) || !same_maker(m->a->maker, f[0].i)) return TRUE;
        if (m->found && vx_wcslen(id) >= vx_wcslen(m->id)) return TRUE;
    }
    m->found = TRUE;
    vx_wcscpyn(m->id, id, 128);
    vx_wcscpyn(m->name, name, 128);
    m->version[0] = 0;
    if (f[4].type == F_TEXT) yaml_text(f[4].s, m->version, 64);
    return !m->row;
}

static BOOL find_match(const blob *db, const store_app *a, match *m)
{
    vx_memset(m, 0, sizeof(*m));
    m->a = a;
    if (!db->d) return FALSE;
    if (!g_makers) index_rows(db, "norm_publishers2", one_maker, NULL);
    if (a->family[0]) index_rows(db, "pfns2", by_family, m);
    index_rows(db, "packages", by_name, m);
    return m->found;
}

/* ---- search -------------------------------------------------------------------------- */
static BOOL listed_already(const WCHAR *ref)
{
    int i;
    for (i = 0; i < g_napps; i++) if (!vx_wcsicmp(g_apps[i].ref, ref)) return TRUE;
    return FALSE;
}

static void put(const WCHAR *scheme, const WCHAR *id, int how, int rank, const WCHAR *name, const WCHAR *maker, const WCHAR *version)
{
    app *a = &g_apps[APPS], t;
    int i;
    vx_wcscpyn(a->ref, scheme, 140);
    vx_wcscatn(a->ref, id, 140);
    if (listed_already(a->ref)) return;
    vx_wcscpyn(a->name, name, 128); vx_wcscpyn(a->maker, maker, 128); vx_wcscpyn(a->version, version, 64);
    clean(a->name); clean(a->maker); clean(a->version);
    a->how = how; a->rank = rank;
    /* in its place: how, then rank, then as they came; the last one falls off */
    for (i = g_napps < APPS ? g_napps : APPS; i > 0 && (order(&g_apps[i - 1]) > order(a) || (order(&g_apps[i - 1]) == order(a) && g_apps[i - 1].rank > rank)); i--) ;
    if (i == APPS) return;
    t = *a;
    if (g_napps < APPS) g_napps++;
    MoveMemory(&g_apps[i + 1], &g_apps[i], (SIZE_T)(g_napps - 1 - i) * sizeof(app));
    g_apps[i] = t;
}

typedef struct { WCHAR words[256]; } query;
static const WCHAR *within(const WCHAR *s, const WCHAR *w, SIZE_T n)
{
    for (; *s; s++) {
        SIZE_T i = 0;
        while (i < n && s[i] == w[i]) i++;
        if (i == n) return s;
    }
    return NULL;
}

/* "Mozilla.Firefox.pt-BR", "Mozilla Firefox (pt-BR)": there are a hundred of these, and the program itself takes the PC's language */
static BOOL one_language(const WCHAR *id, const WCHAR *name)
{
    SIZE_T n = vx_wcslen(id), k, m = vx_wcslen(name);
    for (k = n; k && id[k - 1] != '.'; k--) ;
    n -= k;
    return k && (n == 2 || n == 3 || (n >= 5 && (id[k + 2] == '-' || id[k + 3] == '-'))) && m > n + 2 && name[m - 1] == ')' &&
           name[m - n - 2] == '(' && !vx_wcsnicmp(name + m - n - 1, id + k, n);
}

static BOOL by_words(void *ctx, const field *f)
{
    const query *q = ctx;
    WCHAR id[128], name[128], low[400], moniker[64] = L"", version[64] = L"", maker[128];
    const WCHAR *w = q->words, *hit;
    SIZE_T n, all = vx_wcslen(w);
    int rank;
    if (f[1].type != F_TEXT || f[2].type != F_TEXT) return TRUE;
    yaml_text(f[1].s, id, 128);
    yaml_text(f[2].s, name, 128);
    if (f[3].type == F_TEXT) yaml_text(f[3].s, moniker, 64);
    vx_wcscpyn(low, name, 400); vx_wcscatn(low, L"\n", 400); vx_wcscatn(low, id, 400); vx_wcscatn(low, L"\n", 400); vx_wcscatn(low, moniker, 400);
    lower(low);
    while (*w) {
        for (n = 0; w[n] && w[n] != ' '; n++) ;
        if (n && !within(low, w, n)) return TRUE;
        w += n;
        while (*w == ' ') w++;
    }
    hit = within(low, q->words, all);
    rank = !hit ? 400 : (hit == low || hit[-1] == '\n') && !letter(hit[all]) ? 0 : hit == low || !letter(hit[-1]) ? 100 : 200;
    rank += (int)vx_wcslen(name);
    if (one_language(id, name)) return TRUE;
    if (f[4].type == F_TEXT) yaml_text(f[4].s, version, 64);
    for (n = 0; id[n] && id[n] != '.'; n++) maker[n] = id[n];
    maker[n] = 0;
    put(L"winget:", id, H_LIST, rank, name, maker, version);
    return TRUE;
}

/* the ID in a link to a page of the Store (https://apps.microsoft.com/detail/<ID>?..., ms-windows-store://pdp/?productid=<ID>),
 * or the ID alone: 12 letters and digits from 9, 14 from XP */
static BOOL id_in(const WCHAR *s, WCHAR *id)
{
    BOOL link = within(s, L"://", 3) != NULL;
    SIZE_T n;
    for (; *s; s += n) {
        while (*s && !letter(*s)) s++;
        for (n = 0; letter(s[n]); n++) ;
        if (!((n == 12 && *s == '9') || (n == 14 && (s[0] | 32) == 'x' && (s[1] | 32) == 'p'))) { if (link) continue; return FALSE; }
        vx_memcpy(id, s, n * sizeof(WCHAR));
        id[n] = 0;
        return link || !s[n];
    }
    return FALSE;
}

static void put_store(const blob *db, const store_app *a, BOOL package, int rank, const WCHAR *version, BOOL exact)
{
    static match m;
    if (!package) put(L"store:", a->id, H_STORE, rank, a->name, a->maker, version);
    else if (find_match(db, a, &m)) put(L"winget:", m.id, H_MAKER, rank, a->name, a->maker, m.version);
    else put(L"store:", a->id, H_ONLY, exact ? -1 : rank, a->name, a->maker, L"");
}

static int search(const WCHAR *words)
{
    static const WCHAR *hows[] = { L"store", L"maker", L"list", L"only" };
    static query q;
    WCHAR id[24];
    blob db = { NULL, 0 };
    BOOL list, link = id_in(words, id);
    SIZE_T n;
    int r, i, k = 0;
    vx_wcscpyn(q.words, words, 256);
    clean(q.words);
    for (n = vx_wcslen(q.words); n && q.words[n - 1] == ' '; ) q.words[--n] = 0;
    for (i = 0; q.words[i] == ' '; i++) ;
    MoveMemory(q.words, q.words + i, (n - i + 1) * sizeof(WCHAR));
    if (!q.words[0]) return ST_USAGE;
    list = list_load(&db);
    if (link) {
        r = store_get(id, &g_store[0], &g_offer);
        if (r == ST_OK || r == ST_ONLY_STORE || r == ST_NONE_FOR_PC) { put_store(&db, &g_store[0], r == ST_ONLY_STORE, 0, g_offer.version, TRUE); r = ST_OK; }
        else return r;
        list = TRUE;
    } else {
        r = store_search(q.words, g_store, 25, &k);
        for (i = 0; i < k; i++) put_store(&db, &g_store[i], g_store[i].id[0] == '9', i, L"", !lstrcmpiW(g_store[i].name, q.words));
        lower(q.words);
        if (db.d) index_rows(&db, "packages", by_words, &q);
    }
    if (r && !list) return ST_NO_ANSWER;
    if (r) line(L"NOTE", L"The Microsoft Store did not answer.");
    if (!list) line(L"NOTE", L"Microsoft's list of the makers' own downloads could not be read.");
    for (i = 0; i < g_napps; i++) {
        const app *a = &g_apps[i];
        con_write(L"APP\t"); con_write(a->ref); con_write(L"\t"); con_write(hows[a->how]); con_write(L"\t"); con_write(a->name);
        con_write(L"\t"); con_write(a->maker); con_write(L"\t"); con_write(a->version); con_write(L"\r\n");
    }
    return g_napps ? ST_OK : ST_NOTHING;
}

/* ---- show, get ------------------------------------------------------------------------ */
static int resolve(const WCHAR *ref)
{
    static listed p;
    static match m;
    blob db;
    int r;
    if (!vx_wcsnicmp(ref, L"store:", 6)) {
        r = store_get(ref + 6, &g_store[0], &g_offer);
        if (r != ST_NONE_FOR_PC || !list_load(&db)) return r;
        /* some makers give the Store only their 64-bit installer: the list may have the same program's other one */
        if (find_match(&db, &g_store[0], &m) && list_find(&db, m.id, &p) && offer_listed(&p, &g_offer) == ST_OK) r = ST_OK;
        blob_free(&db);
        return r;
    }
    if (vx_wcsnicmp(ref, L"winget:", 7) || !ref[7] || vx_wcslen(ref) > 134) return ST_USAGE;
    if (!list_load(&db)) return ST_NO_ANSWER;
    r = list_find(&db, ref + 7, &p) ? offer_listed(&p, &g_offer) : ST_NOTHING;
    blob_free(&db);
    return r;
}

static void host_of(const WCHAR *url, WCHAR *out, SIZE_T cch)
{
    const WCHAR *p = within(url, L"://", 3), *at;
    SIZE_T n = 0;
    out[0] = 0;
    if (!p) return;
    p += 3;
    for (at = p; *at && *at != '/' && *at != '?' && *at != '#'; at++) if (*at == '@') p = at + 1;
    while (n + 1 < cch && p[n] && p[n] != '/' && p[n] != ':' && p[n] != '?' && p[n] != '#') { out[n] = p[n]; n++; }
    out[n] = 0;
}

static void show(void)
{
    static const WCHAR *kinds[] = { L"", L"setup", L"msi", L"msix", L"portable", L"zip" };
    WCHAR host[256];
    host_of(g_offer.url, host, 256);
    line(L"NAME", g_offer.name); line(L"MAKER", g_offer.maker); line(L"VERSION", g_offer.version);
    line(L"KIND", kinds[g_offer.kind]); line(L"HOST", host); line(L"INNER", g_offer.inner);
}

/* a name for the file: the address's own, if it is one Windows starts as what it is; else the program's */
static BOOL good_end(const WCHAR *f, int kind)
{
    switch (kind) {
    case K_SETUP: case K_PORTABLE: return ends(f, L".exe");
    case K_MSI: return ends(f, L".msi");
    case K_MSIX: return ends(f, L".msix") || ends(f, L".appx") || ends(f, L".msixbundle") || ends(f, L".appxbundle");
    }
    return ends(f, L".zip");
}

static BOOL device_name(const WCHAR *f)                     /* "nul.exe" is the device NUL */
{
    static const WCHAR *d[] = { L"con", L"prn", L"aux", L"nul", L"conin$", L"conout$" };
    SIZE_T n = 0;
    unsigned i;
    while (f[n] && f[n] != '.' && f[n] != ' ') n++;
    for (i = 0; i < 6; i++) if (n == vx_wcslen(d[i]) && !vx_wcsnicmp(f, d[i], n)) return TRUE;
    return n == 4 && (!vx_wcsnicmp(f, L"com", 3) || !vx_wcsnicmp(f, L"lpt", 3));
}

static void tidy(WCHAR *f)                                  /* what a file's name cannot have */
{
    SIZE_T n;
    WCHAR *p;
    clean(f);
    for (p = f; *p; p++) if (*p == '\\' || *p == '/' || *p == ':' || *p == '*' || *p == '?' || *p == '"' || *p == '<' || *p == '>' || *p == '|') *p = '_';
    for (n = vx_wcslen(f); n && (f[n - 1] == ' ' || f[n - 1] == '.'); ) f[--n] = 0;
    for (p = f; *p == ' ' || *p == '.'; p++) ;
    if (p != f) MoveMemory(f, p, (vx_wcslen(p) + 1) * sizeof(WCHAR));
}

static int hexval(WCHAR c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }

static void file_name(WCHAR *out /* 120 */)
{
    static const WCHAR *end[] = { L"", L" setup.exe", L".msi", L".msix", L".exe", L".zip" };
    const WCHAR *u = g_offer.url, *p = within(u, L"://", 3), *s;
    char raw[360];
    DWORD n = 0;
    int w;
    s = p = p ? p + 3 : u;
    for (; *p && *p != '?' && *p != '#'; p++) if (*p == '/') s = p + 1;
    for (; s < p && n + 1 < sizeof(raw); s++) {
        if (*s == '%' && p - s > 2 && hexval(s[1]) >= 0 && hexval(s[2]) >= 0) { raw[n++] = (char)(hexval(s[1]) << 4 | hexval(s[2])); s += 2; }
        else raw[n++] = *s < 0x80 ? (char)*s : '_';
    }
    w = n ? MultiByteToWideChar(CP_UTF8, 0, raw, (int)n, out, 119) : 0;
    out[w > 0 ? w : 0] = 0;
    tidy(out);
    if (w > 0 && w < 110 && good_end(out, g_offer.kind) && !device_name(out) && vx_wcslen(out) > 5) return;
    vx_wcscpyn(out, g_offer.name, 80);
    if (g_offer.version[0]) { vx_wcscatn(out, L" ", 100); vx_wcscatn(out, g_offer.version, 100); }
    tidy(out);
    if (!out[0] || device_name(out)) vx_wcscpyn(out, L"Program", 120);
    vx_wcscatn(out, end[g_offer.kind], 120);
}

static BOOL downloads(WCHAR *dir)
{
    static const GUID id = { 0x374DE290, 0x123F, 0x4565, { 0x91, 0x64, 0x39, 0xC4, 0x92, 0x5E, 0x46, 0x7B } };     /* FOLDERID_Downloads */
    WCHAR *p = NULL;
    BOOL ok = SUCCEEDED(SHGetKnownFolderPath(&id, 0, NULL, &p)) && p && vx_wcslen(p) < MAX_PATH - 130;
    if (ok) vx_wcscpyn(dir, p, MAX_PATH);
    CoTaskMemFree(p);
    return ok;
}

static int get(const WCHAR *ref, const WCHAR *to)
{
    WCHAR name[120], dir[MAX_PATH], file[MAX_PATH], num[16];
    SIZE_T dot;
    DWORD a;
    int r = resolve(ref), i;
    if (r) return r;
    show();
    if (to) { if (!(a = GetFullPathNameW(to, MAX_PATH - 130, dir, NULL)) || a >= MAX_PATH - 130) return ST_NOT_WRITTEN; }
    else if (!downloads(dir)) return ST_NOT_WRITTEN;
    a = GetFileAttributesW(dir);
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) return ST_NOT_WRITTEN;
    if (dir[vx_wcslen(dir) - 1] != '\\') vx_wcscatn(dir, L"\\", MAX_PATH);
    file_name(name);
    for (dot = vx_wcslen(name); dot && name[dot] != '.'; dot--) ;
    for (i = 1; i < 1000; i++) {                             /* "name (2).exe", as browsers do */
        vx_wcscpyn(file, dir, MAX_PATH);
        if (i == 1) vx_wcscatn(file, name, MAX_PATH);
        else {
            vx_wcscpyn(file + vx_wcslen(file), name, dot + 1);
            wsprintfW(num, L" (%d)", i);
            vx_wcscatn(file, num, MAX_PATH);
            vx_wcscatn(file, name + dot, MAX_PATH);
        }
        if (GetFileAttributesW(file) == INVALID_FILE_ATTRIBUTES) break;
    }
    r = net_save(g_offer.url, file, g_offer.sha);
    if (!r) line(L"FILE", file);
    return r;
}

int wmain(int argc, WCHAR **argv)
{
    static WCHAR words[600];
    int i, r;
    if (argc >= 3 && !vx_wcsicmp(argv[1], L"search")) {
        for (i = 2; i < argc; i++) { if (i > 2) vx_wcscatn(words, L" ", 600); vx_wcscatn(words, argv[i], 600); }
        return search(words);
    }
    if (argc == 3 && !vx_wcsicmp(argv[1], L"show")) { if (!(r = resolve(argv[2]))) show(); return r; }
    if ((argc == 3 || argc == 4) && !vx_wcsicmp(argv[1], L"get")) return get(argv[2], argc == 4 ? argv[3] : NULL);
    con_write(L"Programs of the Microsoft Store, from their makers:\r\n"
              L"  vxstore search <words, or a link to the Store>\r\n"
              L"  vxstore show <what search names first>\r\n"
              L"  vxstore get <the same> [<folder>]\r\n");
    return ST_USAGE;
}
