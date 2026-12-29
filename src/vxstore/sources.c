/* sources.c - which installer: from the Store's catalog, or from winget's list.
 *
 * The catalog (what winget's source "msstore" reads: github.com/microsoft/winget-cli) answers without a sign-in. An ID that
 * begins with XP is an ordinary installer on its maker's site, with its SHA-256. One that begins with 9 is a package on
 * Microsoft's servers, which give it to a signed-in work account where its maker allows that: not fetched here.
 *
 * winget's list is a package (source2.msix) with an SQLite file. The SHA-256 of a program's version list is in it, that of
 * each version's manifest in the version list, that of the installer in the manifest. */
#include "store.h"
#include "../msifix/msix.h"

#define LIST_MAX (256u << 20)
#define DAY 864000000000ULL

static void upper(WCHAR *s) { for (; *s; s++) if (*s >= 'a' && *s <= 'z') *s -= 32; }

/* ---- which of a program's installers ---- */
static BOOL pc_is_64bit(void)
{
    SYSTEM_INFO si;
    GetNativeSystemInfo(&si);
    return si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64;
}

typedef struct { WCHAR url[2048], arch[16], type[24], nested[24], locale[24], inner[MAX_PATH]; BYTE sha[SHA_SIZE]; BOOL hashed; } installer;

static int kind_of(const WCHAR *t)
{
    static const struct { const WCHAR *t; int kind; } k[] = {
        { L"exe", K_SETUP }, { L"inno", K_SETUP }, { L"nullsoft", K_SETUP }, { L"burn", K_SETUP }, { L"msi", K_MSI }, { L"wix", K_MSI },
        { L"msix", K_MSIX }, { L"appx", K_MSIX }, { L"portable", K_PORTABLE }, { L"zip", K_ZIP },
    };
    unsigned i;
    for (i = 0; i < sizeof(k) / sizeof(k[0]); i++) if (!vx_wcsicmp(t, k[i].t)) return k[i].kind;
    return K_NONE;
}

/* the smaller the better; -1: not for this PC */
static int fitness(const installer *i, const WCHAR *lang)
{
    static const int by_kind[] = { 0, 0, 2, 40, 50, 60 };
    int kind = kind_of(i->type), f;
    if (kind == K_NONE || !i->hashed || !i->url[0]) return -1;
    f = by_kind[kind];
    if (!vx_wcsicmp(i->arch, L"x86")) f += pc_is_64bit() ? 5 : 0;
    else if (!vx_wcsicmp(i->arch, L"neutral")) f += 3;
    else if (vx_wcsicmp(i->arch, L"x64") || !pc_is_64bit()) return -1;
    if (!i->locale[0]) f += 100;
    else if (!vx_wcsicmp(i->locale, lang)) ;
    else if (!vx_wcsnicmp(i->locale, lang, 2) && (i->locale[2] == '-' || !i->locale[2])) f += 50;
    else f += !vx_wcsnicmp(i->locale, L"en", 2) ? 150 : 300;
    return f;
}

typedef struct { int best; WCHAR lang[24]; } choice;
static void choice_begin(choice *c)
{
    WCHAR a[12] = L"", b[12] = L"";
    LCID l = MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT);
    c->best = -1;
    GetLocaleInfoW(l, LOCALE_SISO639LANGNAME, a, 12);
    GetLocaleInfoW(l, LOCALE_SISO3166CTRYNAME, b, 12);
    vx_wcscpyn(c->lang, a[0] ? a : L"en", 24);
    if (b[0]) { vx_wcscatn(c->lang, L"-", 24); vx_wcscatn(c->lang, b, 24); }
}

static void consider(choice *c, const installer *i, offer *o)
{
    int f = fitness(i, c->lang);
    if (f < 0 || (c->best >= 0 && f >= c->best)) return;
    c->best = f;
    vx_wcscpyn(o->url, i->url, 2048);
    vx_wcscpyn(o->inner, kind_of(i->type) == K_ZIP ? i->inner : L"", MAX_PATH);
    vx_memcpy(o->sha, i->sha, SHA_SIZE);
    o->kind = kind_of(i->type);
}

/* ---- the Store's catalog ---- */
static BOOL is_id(const WCHAR *id)
{
    SIZE_T n = vx_wcslen(id), i;
    if (n < 12 || n > 14) return FALSE;
    for (i = 0; i < n; i++) if (!((id[i] >= '0' && id[i] <= '9') || (id[i] >= 'A' && id[i] <= 'Z') || (id[i] >= 'a' && id[i] <= 'z'))) return FALSE;
    return id[0] == '9' || ((id[0] | 32) == 'x' && (id[1] | 32) == 'p');
}

int store_get(const WCHAR *id, store_app *a, offer *o)
{
    static WCHAR url[400], path[80];
    static installer in;
    span d, v, loc, list, i;
    choice c;
    blob b;
    int r;
    vx_memset(a, 0, sizeof(*a)); vx_memset(o, 0, sizeof(*o));
    if (!is_id(id)) return ST_NOTHING;
    vx_wcscpyn(a->id, id, 24);
    upper(a->id);
    wsprintfW(path, L"packageManifests/%s?market=US", a->id);
    base_url(path, FALSE, url, 400);
    if ((r = net_get(url, NULL, 16u << 20, &b))) return r;
    d.s = (const char *)b.d; d.n = b.n;
    d = json_member(d, "Data");
    v = json_member(d, "Versions");
    if (!json_next(&v, &d)) { blob_free(&b); return ST_NOTHING; }
    loc = json_member(d, "DefaultLocale");
    json_text(json_member(loc, "PackageName"), a->name, 128);
    json_text(json_member(loc, "Publisher"), a->maker, 128);
    json_text(json_member(d, "PackageVersion"), o->version, 64);
    if (!vx_wcsicmp(o->version, L"Unknown")) o->version[0] = 0;
    clean(a->name); clean(a->maker); clean(o->version);
    vx_wcscpyn(o->name, a->name, 128);
    vx_wcscpyn(o->maker, a->maker, 128);
    choice_begin(&c);
    r = ST_NONE_FOR_PC;
    list = json_member(d, "Installers");
    while (json_next(&list, &i)) {
        vx_memset(&in, 0, sizeof(in));
        json_text(json_member(i, "InstallerType"), in.type, 24);
        if (!vx_wcsicmp(in.type, L"msstore")) {
            r = ST_ONLY_STORE;
            json_text(json_member(i, "PackageFamilyName"), a->family, 128);
            break;
        }
        json_text(json_member(i, "Architecture"), in.arch, 16);
        json_text(json_member(i, "InstallerLocale"), in.locale, 24);
        json_text(json_member(i, "InstallerUrl"), in.url, 2048);
        in.hashed = sha_from_hex(json_member(i, "InstallerSha256"), in.sha);
        consider(&c, &in, o);
    }
    if (c.best >= 0) r = ST_OK;
    blob_free(&b);
    return a->name[0] ? r : ST_NOTHING;
}

/* <words> as a JSON string into post */
static void json_quote(const WCHAR *w, char *out, int cb)
{
    char u8[600];
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, u8, sizeof(u8), NULL, NULL), i, o = 0;
    out[o++] = '"';
    for (i = 0; i < n - 1 && o + 4 < cb; i++) {
        if (u8[i] == '"' || u8[i] == '\\') out[o++] = '\\';
        out[o++] = (BYTE)u8[i] < ' ' ? ' ' : u8[i];
    }
    out[o++] = '"';
    out[o] = 0;
}

int store_search(const WCHAR *words, store_app *a, int max, int *n)
{
    char post[1400], *p;
    WCHAR url[400];
    span d, i, v, f, x;
    blob b;
    int r;
    *n = 0;
    vx_strcpyn(post, "{\"MaximumResults\":25,\"Query\":{\"KeyWord\":", sizeof(post));
    p = post + vx_strlen(post);
    json_quote(words, p, 1300);
    p += vx_strlen(p);
    vx_strcpyn(p, ",\"MatchType\":\"Substring\"}}", (SIZE_T)(post + sizeof(post) - p));
    base_url(L"manifestSearch", FALSE, url, 400);
    if ((r = net_get(url, post, 16u << 20, &b))) return r;
    d.s = (const char *)b.d; d.n = b.n;
    d = json_member(d, "Data");
    while (*n < max && json_next(&d, &i)) {
        store_app *s = &a[*n];
        vx_memset(s, 0, sizeof(*s));
        json_text(json_member(i, "PackageIdentifier"), s->id, 24);
        json_text(json_member(i, "PackageName"), s->name, 128);
        json_text(json_member(i, "Publisher"), s->maker, 128);
        v = json_member(i, "Versions");
        if (json_next(&v, &x)) { f = json_member(x, "PackageFamilyNames"); if (json_next(&f, &x)) json_text(x, s->family, 128); }
        clean(s->name); clean(s->maker);
        if (is_id(s->id) && s->name[0]) (*n)++;
    }
    blob_free(&b);
    return ST_OK;
}

/* ---- winget's list ---- */
static BOOL list_place(WCHAR *file)                          /* %LOCALAPPDATA%\VistaExt\store\winget.db */
{
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", file, MAX_PATH - 60);
    if (!n || n >= MAX_PATH - 60) return FALSE;
    vx_wcscatn(file, L"\\VistaExt", MAX_PATH);
    CreateDirectoryW(file, NULL);
    vx_wcscatn(file, L"\\store", MAX_PATH);
    CreateDirectoryW(file, NULL);
    vx_wcscatn(file, L"\\winget.db", MAX_PATH);
    return TRUE;
}

static BOOL read_file(const WCHAR *file, BOOL fresh, blob *b)
{
    HANDLE f = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    LARGE_INTEGER z;
    FILETIME t, now;
    DWORD got;
    BOOL ok = FALSE;
    b->d = NULL; b->n = 0;
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    GetSystemTimeAsFileTime(&now);
    if (GetFileSizeEx(f, &z) && z.QuadPart > 0 && z.QuadPart <= LIST_MAX && GetFileTime(f, NULL, NULL, &t)) {
        ULONGLONG a = (ULONGLONG)t.dwHighDateTime << 32 | t.dwLowDateTime, n = (ULONGLONG)now.dwHighDateTime << 32 | now.dwLowDateTime;
        if ((!fresh || (n >= a && n - a < DAY)) && (b->d = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)z.QuadPart + 1))) {
            b->n = (DWORD)z.QuadPart;
            ok = ReadFile(f, b->d, b->n, &got, NULL) && got == b->n;
            b->d[b->n] = 0;
        }
    }
    CloseHandle(f);
    if (!ok) blob_free(b);
    return ok;
}

static BOOL any_row(void *ctx, const field *f) { if (f[1].type == F_TEXT && f[2].type == F_TEXT) *(BOOL *)ctx = TRUE; return FALSE; }
static BOOL list_good(const blob *b)
{
    BOOL any = FALSE;
    index_rows(b, "packages", any_row, &any);
    return any;
}

static BOOL write_file(const WCHAR *file, const blob *b)
{
    HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD put;
    BOOL ok;
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    ok = WriteFile(f, b->d, b->n, &put, NULL) && put == b->n;
    CloseHandle(f);
    return ok;
}

BOOL list_load(blob *db)
{
    WCHAR file[MAX_PATH], tmp[MAX_PATH + 12], url[400];
    blob pack;
    HANDLE f;
    zip z;
    BOOL place = list_place(file);
    if (place && read_file(file, TRUE, db)) { if (list_good(db)) return TRUE; blob_free(db); }
    base_url(L"source2.msix", TRUE, url, 400);
    if (net_get(url, NULL, LIST_MAX, &pack)) goto old;
    if (!place) { blob_free(&pack); return FALSE; }
    wsprintfW(tmp, L"%s.%u", file, (unsigned)GetCurrentProcessId());       /* (two at once: each its own) */
    db->d = NULL; db->n = 0;
    if (write_file(tmp, &pack)) {
        f = CreateFileW(tmp, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        vx_memset(&z, 0, sizeof(z));
        if (f != INVALID_HANDLE_VALUE) {
            if (zip_open(&z, f, 0, pack.n)) db->d = zip_load(&z, L"Public\\index.db", LIST_MAX, &db->n);
            CloseHandle(f);
            if (z.e) HeapFree(GetProcessHeap(), 0, z.e);
            if (z.names) HeapFree(GetProcessHeap(), 0, z.names);
        }
    }
    blob_free(&pack);
    if (db->d && list_good(db)) {
        if (write_file(tmp, db)) MoveFileExW(tmp, file, MOVEFILE_REPLACE_EXISTING);
        DeleteFileW(tmp);
        return TRUE;
    }
    DeleteFileW(tmp);
    blob_free(db);
old:                                                         /* yesterday's is better than none */
    if (place && read_file(file, FALSE, db)) { if (list_good(db)) return TRUE; blob_free(db); }
    return FALSE;
}

typedef struct { const WCHAR *id; listed *out; BOOL found; } finding;
static BOOL is_listed(void *ctx, const field *f)
{
    finding *q = ctx;
    if (f[1].type != F_TEXT || f[1].s.n < vx_wcslen(q->id) || f[7].type != F_BLOB || f[7].s.n != SHA_SIZE) return TRUE;
    yaml_text(f[1].s, q->out->id, 128);
    if (vx_wcsicmp(q->out->id, q->id)) return TRUE;
    yaml_text(f[2].s, q->out->name, 128);
    if (f[4].type == F_TEXT) yaml_text(f[4].s, q->out->version, 64);
    clean(q->out->name); clean(q->out->version);
    vx_memcpy(q->out->hash, f[7].s.s, SHA_SIZE);
    q->out->row = f[0].i;
    q->found = TRUE;
    return FALSE;
}

BOOL list_find(const blob *db, const WCHAR *id, listed *out)
{
    finding q = { id, out, FALSE };
    vx_memset(out, 0, sizeof(*out));
    index_rows(db, "packages", is_listed, &q);
    return q.found;
}

/* Windows' compression API with MSZIP: a head of 24 bytes, then blocks of 32 KB. The newest version is at the top: the
 * first block is enough. */
static BOOL first_block(const blob *z, blob *out)
{
    const DWORD UNALIGNED *h = (const DWORD UNALIGNED *)z->d;
    DWORD n;
    if (z->n < 30 || h[0] != 0xC0E5510A || (h[1] & 0xFFFF) != 24 || z->d[7] != 2 || h[3] || h[5]) return FALSE;
    n = h[2] < h[4] ? h[2] : h[4];
    if (!n || n > 32768 || h[6] < 2 || h[6] > z->n - 28 || z->d[28] != 'C' || z->d[29] != 'K') return FALSE;
    if (!(out->d = HeapAlloc(GetProcessHeap(), 0, n + 1))) return FALSE;
    out->n = n;
    out->d[n] = 0;
    if (vx_inflate_memory(z->d + 30, h[6] - 2, out->d, n)) return TRUE;
    blob_free(out);
    return FALSE;
}

/* one line of a manifest's installer, or of what holds for all of them */
static void installer_line(installer *i, span l, DWORD at)
{
    span v;
    if ((v = yaml_value(l, at, "Architecture")).n) yaml_text(v, i->arch, 16);
    else if ((v = yaml_value(l, at, "InstallerType")).n) yaml_text(v, i->type, 24);
    else if ((v = yaml_value(l, at, "InstallerLocale")).n) yaml_text(v, i->locale, 24);
    else if ((v = yaml_value(l, at, "InstallerUrl")).n) yaml_text(v, i->url, 2048);
    else if ((v = yaml_value(l, at, "InstallerSha256")).n) i->hashed = sha_from_hex(v, i->sha);
}

static int read_manifest(const blob *b, offer *o)
{
    static installer common, in;
    span t, l, v;
    choice c;
    int pass;
    choice_begin(&c);
    vx_memset(&common, 0, sizeof(common));
    for (pass = 0; pass < 2; pass++) {                       /* first what holds for all of them, wherever it is */
        BOOL list = FALSE, any = FALSE;
        t.s = (const char *)b->d; t.n = b->n;
        while (line_next(&t, &l)) {
            if (l.n && *l.s != ' ' && *l.s != '-') {
                list = FALSE;
                if (yaml_value(l, 0, "Installers").s) list = TRUE;
                else if (!pass) {
                    installer_line(&common, l, 0);
                    if ((v = yaml_value(l, 0, "PackageName")).n) yaml_text(v, o->name, 128);
                    else if ((v = yaml_value(l, 0, "Publisher")).n) yaml_text(v, o->maker, 128);
                    else if ((v = yaml_value(l, 0, "PackageVersion")).n) yaml_text(v, o->version, 64);
                }
            } else if (!list) {
                if (!pass && (v = yaml_value(l, 2, "RelativeFilePath")).n && *l.s == '-' && !common.inner[0]) yaml_text(v, common.inner, MAX_PATH);
            } else if (pass) {
                if (l.n > 2 && *l.s == '-') {
                    if (any) consider(&c, &in, o);
                    in = common;
                    any = TRUE;
                }
                if (any && l.n > 2 && (l.s[0] == '-' || l.s[2] != ' ')) installer_line(&in, l, 2);
                if (any && (v = yaml_value(l, 4, "RelativeFilePath")).n) yaml_text(v, in.inner, MAX_PATH);
            }
        }
        if (pass && any) consider(&c, &in, o);
    }
    clean(o->name); clean(o->maker); clean(o->version); clean(o->inner);
    return c.best >= 0 ? ST_OK : ST_NONE_FOR_PC;
}

int offer_listed(const listed *p, offer *o)
{
    static const WCHAR hex[] = L"0123456789abcdef";
    static WCHAR path[700], url[900], rel[400];
    WCHAR ver[64];
    BYTE want[SHA_SIZE];
    blob z, y;
    span t, l, v;
    int r;
    unsigned i, k;
    BOOL here = FALSE, hashed = FALSE;
    vx_memset(o, 0, sizeof(*o));
    rel[0] = 0;
    vx_wcscpyn(path, L"packages/", 700);
    vx_wcscatn(path, p->id, 700);
    k = (unsigned)vx_wcslen(path);
    path[k++] = '/';
    for (i = 0; i < 4; i++) { path[k++] = hex[p->hash[i] >> 4]; path[k++] = hex[p->hash[i] & 15]; }
    path[k] = 0;
    vx_wcscatn(path, L"/versionData.mszyml", 700);
    base_url(path, TRUE, url, 900);
    if ((r = net_get(url, NULL, 16u << 20, &z))) return r;
    if (!sha_is(z.d, z.n, p->hash) || !first_block(&z, &y)) { blob_free(&z); return ST_NOT_IT; }
    blob_free(&z);
    t.s = (const char *)y.d; t.n = y.n;
    while (line_next(&t, &l)) {                              /* the version the list names, or else the first */
        if ((v = yaml_value(l, 2, "v")).n) {
            if (here && rel[0] && hashed && !vx_wcscmp(ver, p->version)) break;
            yaml_text(v, ver, 64);
            here = !vx_wcscmp(ver, p->version) || !rel[0];
        } else if (here && (v = yaml_value(l, 2, "rP")).n) yaml_text(v, rel, 400);
        else if (here && (v = yaml_value(l, 2, "s256H")).n) hashed = sha_from_hex(v, want);
    }
    blob_free(&y);
    if (!rel[0] || !hashed) return ST_NOT_IT;
    base_url(rel, TRUE, url, 900);
    if ((r = net_get(url, NULL, 16u << 20, &y))) return r;
    r = sha_is(y.d, y.n, want) ? read_manifest(&y, o) : ST_NOT_IT;
    blob_free(&y);
    if (!o->name[0]) vx_wcscpyn(o->name, p->name, 128);
    return r;
}
