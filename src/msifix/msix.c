/* msix.c - installing .msix and .appx packages, which Windows knows from 10 on.
 *
 * Most of them hold an ordinary desktop program: a zip file with the program, a description (AppxManifest.xml) and a
 * signature. Windows 10 unpacks it into a folder and reads from the description what a setup would do itself: entries
 * in the Start menu, links (claude://), file types. The same is done here:
 *   1. The signature is checked, and that it is by the publisher whom the package names (msixsign.c).
 *   2. The user is asked. Then, as administrator, everything is checked again and unpacked into
 *      "Program Files\VistaExt Apps\<name of the package>", every 64 KB of it compared with the signed list of hashes.
 *      The service finds new programs there as in any other folder of Program Files.
 *   3. Its entries are made, and one in "Programs and Features" that lists them, to undo them (value "Made").
 * The program runs as if it had come with an ordinary setup: without a "package identity", which programs ask for and
 * do without. Not possible: Store apps (they need Windows 8's or 10's own app system), and what belongs to a package only
 * on Windows 10: its services, Explorer extensions, a registry of its own (Registry.dat). */
#include "msix.h"
#include "../common/publisherid.h"
#include "../common/console.h"
#define COBJMACROS
#include <shlobj.h>
#include <shellapi.h>
#include <xmllite.h>
#include <wincrypt.h>
#include <winver.h>
#include "../common/toolpath.h"

#define BLOCK      ZIP_CHUNK
#define TITLE      L"VistaExt - installing a program"
#define APPS       L"VistaExt Apps"
#define UNINSTALL  L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VistaExt."
#define CLASSES    L"SOFTWARE\\Classes\\"
#define APP_PATHS  L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\"
#define RUN        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run"
#define CANCELLED  1223         /* ERROR_CANCELLED */

static BOOL g_ask;              /* there is somebody to ask: no /quiet */

static void *grab(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
static WCHAR *copy_of(const WCHAR *s)
{
    SIZE_T n = vx_wcslen(s) + 1;
    WCHAR *p = grab(n * sizeof(WCHAR));
    if (p) vx_memcpy(p, s, n * sizeof(WCHAR));
    return p;
}

static int refuse(const WCHAR *why)
{
    say(L"%s\r\n", why);
    if (g_ask) MessageBoxW(NULL, why, TITLE, MB_ICONERROR);
    return 1;
}
#define DAMAGED L"This package is damaged or was changed after its maker signed it. It was not installed.\n\nDownload it again."

BOOL is_package_name(const WCHAR *path)
{
    static const WCHAR *const ends[] = { L".msix", L".msixbundle", L".appx", L".appxbundle" };
    SIZE_T n = vx_wcslen(path), k;
    int i;
    for (i = 0; i < 4; i++) if (n > (k = vx_wcslen(ends[i])) && !vx_wcsicmp(path + n - k, ends[i])) return TRUE;
    return FALSE;
}

/* ---- names from the package --------------------------------------------------------- */
/* A path inside the package's folder, and nothing else: no "..", no drive, no name of a device. */
static BOOL good_path(const WCHAR *p)
{
    static const WCHAR *const devices[] = { L"CON", L"PRN", L"AUX", L"NUL", L"COM", L"LPT", L"CONIN$", L"CONOUT$", L"CLOCK$" };
    SIZE_T all = vx_wcslen(p);
    if (!all || all > 400) return FALSE;
    for (;;) {
        SIZE_T n = 0, base = 0;
        unsigned i;
        for (; p[n] && p[n] != '\\'; n++) {
            WCHAR c = p[n];
            if (c < 32 || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') return FALSE;
        }
        if (!n || p[n - 1] == '.' || p[n - 1] == ' ') return FALSE;             /* (that is also "." and "..") */
        while (base < n && p[base] != '.') base++;
        while (base && p[base - 1] == ' ') base--;
        for (i = 0; i < sizeof(devices) / sizeof(devices[0]); i++) {
            SIZE_T d = vx_wcslen(devices[i]);
            if (!vx_wcsnicmp(p, devices[i], d) && (base == d || (base == d + 1 && (i == 4 || i == 5)))) return FALSE;
        }
        if (!p[n]) return TRUE;
        p += n + 1;
    }
}
/* letters, digits and a few signs: the name of a package, a link, a file type */
static BOOL good_word(const WCHAR *s, SIZE_T min, SIZE_T max)
{
    SIZE_T n = 0;
    for (; s[n]; n++) {
        WCHAR c = s[n];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || ((c == '.' || c == '-' || c == '+' || c == '_') && n))) return FALSE;
    }
    return n >= min && n <= max && s[n - 1] != '.';
}

/* ---- XML (Windows' XmlLite, which reads no outside parts and no DTD) ------------------ */
typedef struct { const WCHAR *name, *value; } attribute;
typedef struct {
    void (*begin)(void *ctx, const WCHAR *name, const attribute *a, UINT n);
    void (*text)(void *ctx, const WCHAR *in, const WCHAR *text);
    void (*end)(void *ctx, const WCHAR *name);
} handlers;

static const WCHAR *get(const attribute *a, UINT n, const WCHAR *name)
{
    for (; n; a++, n--) if (!vx_wcscmp(a->name, name)) return a->value;
    return L"";
}

static const GUID iid_reader = { 0x7279FC81, 0x709D, 0x4095, { 0xB6, 0x3D, 0x69, 0xFE, 0x4B, 0x0D, 0x90, 0x30 } };

static BOOL read_xml(const BYTE *d, DWORD n, const handlers *h, void *ctx)
{
    static attribute at[48];
    static WCHAR open[24][64];
    ULARGE_INTEGER size;
    LARGE_INTEGER zero;
    IStream *s = NULL;
    IXmlReader *r = NULL;
    XmlNodeType t;
    const WCHAR *p;
    HRESULT hr;
    UINT depth = 0, i, k;
    BOOL empty, ok = FALSE;
    size.QuadPart = n; zero.QuadPart = 0;
    if (FAILED(CreateStreamOnHGlobal(NULL, TRUE, &s)) || FAILED(IStream_Write(s, d, n, NULL)) || FAILED(IStream_SetSize(s, size)) ||
        FAILED(IStream_Seek(s, zero, STREAM_SEEK_SET, NULL)) || FAILED(CreateXmlReader(&iid_reader, (void **)&r, NULL)) ||
        FAILED(IXmlReader_SetInput(r, (IUnknown *)s))) goto out;
    while ((hr = IXmlReader_Read(r, &t)) == S_OK) {
        if (t == XmlNodeType_Element) {
            empty = IXmlReader_IsEmptyElement(r);
            if (depth == 24 || FAILED(IXmlReader_GetLocalName(r, &p, NULL))) goto out;
            vx_wcscpyn(open[depth], p, 64);
            for (k = 0, hr = IXmlReader_MoveToFirstAttribute(r); hr == S_OK && k < 48; hr = IXmlReader_MoveToNextAttribute(r)) {
                if (FAILED(IXmlReader_GetLocalName(r, &p, NULL)) || !(at[k].name = copy_of(p))) goto out;
                if (FAILED(IXmlReader_GetValue(r, &p, NULL)) || !(at[k].value = copy_of(p))) goto out;
                k++;
            }
            if (FAILED(hr)) goto out;
            h->begin(ctx, open[depth], at, k);          /* (it copies what it keeps) */
            for (i = 0; i < k; i++) { HeapFree(GetProcessHeap(), 0, (void *)at[i].name); HeapFree(GetProcessHeap(), 0, (void *)at[i].value); }
            if (empty) { if (h->end) h->end(ctx, open[depth]); } else depth++;
        } else if (t == XmlNodeType_EndElement) {
            if (!depth) goto out;
            depth--;
            if (h->end) h->end(ctx, open[depth]);
        } else if ((t == XmlNodeType_Text || t == XmlNodeType_CDATA) && depth && h->text) {
            if (FAILED(IXmlReader_GetValue(r, &p, NULL))) goto out;
            h->text(ctx, open[depth - 1], p);
        }
    }
    ok = hr == S_FALSE && !depth;
out:
    if (r) IXmlReader_Release(r);
    if (s) IStream_Release(s);
    return ok;
}

/* ---- the block map: every file, and the hashes of its parts --------------------------- */
typedef struct { WCHAR *name; ULONGLONG size; DWORD first, blocks; BOOL seen; } mapped;
typedef struct { mapped *f; DWORD n, room; BYTE *hash; DWORD blocks, hroom; BOOL bad; } blockmap;

static void *more(void *p, SIZE_T n) { return p ? HeapReAlloc(GetProcessHeap(), 0, p, n) : HeapAlloc(GetProcessHeap(), 0, n); }
static void map_begin(void *ctx, const WCHAR *name, const attribute *a, UINT n)
{
    blockmap *m = ctx;
    void *p;
    if (m->bad) return;
    if (!vx_wcscmp(name, L"BlockMap")) {
        if (vx_wcscmp(get(a, n, L"HashMethod"), L"http://www.w3.org/2001/04/xmlenc#sha256")) m->bad = TRUE;
    } else if (!vx_wcscmp(name, L"File")) {
        const WCHAR *s = get(a, n, L"Size");
        mapped *f;
        if (m->n == m->room) {
            if (!(p = more(m->f, (m->room + 1024) * sizeof(*m->f)))) { m->bad = TRUE; return; }
            m->f = p; m->room += 1024;
        }
        f = &m->f[m->n++];
        f->size = 0; f->first = m->blocks; f->blocks = 0; f->seen = FALSE;
        if (!*s) m->bad = TRUE;
        for (; *s; s++) {
            if (*s < '0' || *s > '9' || f->size > (ULONGLONG)1 << 50) { m->bad = TRUE; return; }
            f->size = f->size * 10 + (*s - '0');
        }
        if (!(f->name = copy_of(get(a, n, L"Name"))) || !good_path(f->name)) m->bad = TRUE;
    } else if (!vx_wcscmp(name, L"Block")) {
        DWORD cb = SHA256_SIZE;
        if (!m->n) { m->bad = TRUE; return; }
        if (m->blocks == m->hroom) {
            if (!(p = more(m->hash, (SIZE_T)(m->hroom + 8192) * SHA256_SIZE))) { m->bad = TRUE; return; }
            m->hash = p; m->hroom += 8192;
        }
        if (!CryptStringToBinaryW(get(a, n, L"Hash"), 0, CRYPT_STRING_BASE64, m->hash + (SIZE_T)m->blocks * SHA256_SIZE, &cb, NULL, NULL) || cb != SHA256_SIZE) m->bad = TRUE;
        m->blocks++; m->f[m->n - 1].blocks++;
    }
}
static BOOL read_map(const BYTE *d, DWORD n, blockmap *m)
{
    static const handlers h = { map_begin, NULL, NULL };
    DWORD i;
    vx_memset(m, 0, sizeof(*m));
    if (!read_xml(d, n, &h, m) || m->bad) return FALSE;
    for (i = 0; i < m->n; i++) if (m->f[i].blocks != (m->f[i].size + BLOCK - 1) / BLOCK) return FALSE;
    return m->n != 0;
}
/* (the files come in the same order in both) */
static mapped *find_mapped(blockmap *m, const WCHAR *name, DWORD *hint)
{
    DWORD i, k;
    for (i = 0; i < m->n; i++) {
        k = (*hint + i) % m->n;
        if (!vx_wcsicmp(m->f[k].name, name)) { *hint = k + 1; return &m->f[k]; }
    }
    return NULL;
}

/* one file's content against its hashes, and to where it is wanted */
typedef struct { const blockmap *m; const mapped *f; DWORD block; ULONGLONG got; BOOL wrong; HANDLE to; BYTE *mem; void (*step)(DWORD n); BOOL *stop; } check;
static BOOL checked_out(void *ctx, const BYTE *d, DWORD n)
{
    check *c = ctx;
    BYTE h[SHA256_SIZE];
    const BYTE *want;
    DWORD i, put;
    if (c->block == c->f->blocks || c->got + n > c->f->size || !msix_hash(d, n, h)) { c->wrong = TRUE; return FALSE; }
    want = c->m->hash + (SIZE_T)(c->f->first + c->block++) * SHA256_SIZE;
    for (i = 0; i < SHA256_SIZE; i++) if (h[i] != want[i]) { c->wrong = TRUE; return FALSE; }
    if (c->mem) vx_memcpy(c->mem + c->got, d, n);
    c->got += n;
    if (c->to && (!WriteFile(c->to, d, n, &put, NULL) || put != n)) return FALSE;
    if (c->step) c->step(n);
    return !c->stop || !*c->stop;
}

/* ---- the description (AppxManifest.xml) ------------------------------------------------ */
#define MAXAPPS 32
#define MAXEXT  96
typedef struct { const WCHAR *id, *exe, *name, *args; BOOL desktop, hidden; } application;
enum { EXT_LINK = 1, EXT_TYPE, EXT_FILE, EXT_ALIAS, EXT_START };
typedef struct { int kind, of; const WCHAR *exe, *name, *args; } extension;     /* EXT_FILE: an extension of the EXT_TYPE of */
typedef struct {
    const WCHAR *id, *version, *arch, *publisher, *display, *maker;
    BOOL library, bad, service, runtime;
    application app[MAXAPPS]; int apps;
    extension ext[MAXEXT]; int exts;
    BOOL in_ext;
    int type;                   /* the file type that extensions belong to now */
    const WCHAR *ext_exe, *ext_args;
} manifest;

static BOOL is_desktop(const attribute *a, UINT n)
{
    const WCHAR *b = get(a, n, L"RuntimeBehavior");
    return !vx_wcsicmp(get(a, n, L"EntryPoint"), L"Windows.FullTrustApplication") || !vx_wcsicmp(get(a, n, L"TrustLevel"), L"mediumIL") ||
           !vx_wcsicmp(b, L"packagedClassicApp") || !vx_wcsicmp(b, L"win32App");
}
static void add_ext(manifest *m, int kind, const WCHAR *name, const WCHAR *args)
{
    extension *e = &m->ext[m->exts];
    if (m->exts == MAXEXT) return;
    e->kind = kind;
    e->of = m->type;
    e->exe = m->ext_exe && m->ext_exe[0] ? m->ext_exe : m->apps ? m->app[m->apps - 1].exe : L"";
    e->name = copy_of(name);
    e->args = copy_of(args[0] ? args : m->ext_args ? m->ext_args : L"");
    if (!e->name || !e->args) m->bad = TRUE; else m->exts++;
}
static void man_begin(void *ctx, const WCHAR *name, const attribute *a, UINT n)
{
    manifest *m = ctx;
#define IS(x) !vx_wcscmp(name, x)
    if (IS(L"Identity") && !m->id) {
        m->id = copy_of(get(a, n, L"Name"));
        m->version = copy_of(get(a, n, L"Version"));
        m->arch = copy_of(get(a, n, L"ProcessorArchitecture"));
        m->publisher = copy_of(get(a, n, L"Publisher"));
    } else if (IS(L"PackageDependency")) {
        if (!vx_wcsnicmp(get(a, n, L"Name"), L"Microsoft.WindowsAppRuntime", 27)) m->runtime = TRUE;
    } else if (IS(L"Application")) {
        application *p = &m->app[m->apps];
        if (m->apps == MAXAPPS) return;
        p->id = copy_of(get(a, n, L"Id"));
        p->exe = copy_of(get(a, n, L"Executable"));
        p->args = copy_of(get(a, n, L"Parameters"));
        p->desktop = is_desktop(a, n) && p->exe && p->exe[0];
        p->hidden = FALSE;
        m->apps++;
        if (!p->id || !p->exe || !p->args || (p->desktop && !good_path(p->exe))) m->bad = TRUE;
    } else if (IS(L"VisualElements") && m->apps) {
        m->app[m->apps - 1].name = copy_of(get(a, n, L"DisplayName"));
        m->app[m->apps - 1].hidden = !vx_wcsicmp(get(a, n, L"AppListEntry"), L"none");
    } else if (IS(L"Extension")) {
        m->in_ext = TRUE; m->type = -1;
        m->ext_exe = copy_of(get(a, n, L"Executable"));
        m->ext_args = copy_of(get(a, n, L"Parameters"));
        if (m->ext_exe && m->ext_exe[0] && !good_path(m->ext_exe)) m->bad = TRUE;
    } else if (!m->in_ext) {
        return;
    } else if (IS(L"Service")) m->service = TRUE;
    else if (IS(L"Protocol")) add_ext(m, EXT_LINK, get(a, n, L"Name"), get(a, n, L"Parameters"));
    else if (IS(L"FileTypeAssociation")) {
        m->type = -1;
        add_ext(m, EXT_TYPE, get(a, n, L"Name"), get(a, n, L"Parameters"));
        m->type = m->exts - 1;
    } else if (IS(L"ExecutionAlias")) add_ext(m, EXT_ALIAS, get(a, n, L"Alias"), L"");
    else if (IS(L"StartupTask") && !vx_wcsicmp(get(a, n, L"Enabled"), L"true")) add_ext(m, EXT_START, get(a, n, L"TaskId"), L"");
}
static void man_text(void *ctx, const WCHAR *in, const WCHAR *text)
{
    manifest *m = ctx;
    if (!vx_wcscmp(in, L"DisplayName") && !m->display) m->display = copy_of(text);
    else if (!vx_wcscmp(in, L"PublisherDisplayName") && !m->maker) m->maker = copy_of(text);
    else if ((!vx_wcscmp(in, L"Framework") || !vx_wcscmp(in, L"ResourcePackage")) && !vx_wcsicmp(text, L"true")) m->library = TRUE;
    else if (!vx_wcscmp(in, L"FileType") && m->in_ext && m->type >= 0) add_ext(m, EXT_FILE, text, L"");
}
static void man_end(void *ctx, const WCHAR *name)
{
    manifest *m = ctx;
    if (!vx_wcscmp(name, L"Extension")) { m->in_ext = FALSE; m->type = -1; }
}

/* ---- a package, opened and checked ----------------------------------------------------- */
typedef struct {
    HANDLE file;
    zip z;
    blockmap map;
    manifest man;
    BYTE id[SHA256_SIZE];       /* the block map's hash: this package and no other */
    ULONGLONG size;             /* of all its files */
    int signature;
    WCHAR subject[1000], who[200];
} package;
static package g_pkg;           /* (too large for the stack) */

/* a bundle has packages for several processors: the best for this PC, read where it lies (they are not packed again) */
typedef struct { BOOL win64, arm; int best; WCHAR name[MAX_PATH]; } bundle;
static void bun_begin(void *ctx, const WCHAR *name, const attribute *a, UINT n)
{
    bundle *b = ctx;
    const WCHAR *arch, *type;
    int v;
    if (vx_wcscmp(name, L"Package")) return;
    type = get(a, n, L"Type"); arch = get(a, n, L"Architecture");
    if (vx_wcsicmp(type, L"application")) return;                   /* (without a type: resources) */
    v = !vx_wcsicmp(arch, L"x64") ? (b->win64 ? 3 : 0) : !vx_wcsicmp(arch, L"x86") ? 2 : !vx_wcsicmp(arch, L"neutral") || !arch[0] ? 1 : 0;
    if (!v) b->arm = TRUE;
    if (v > b->best) { b->best = v; vx_wcscpyn(b->name, get(a, n, L"FileName"), MAX_PATH); }
}

static BOOL windows64(void)
{
    SYSTEM_INFO si;
    GetNativeSystemInfo(&si);
    return si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64;
}

/* 0, or what is said of why not */
static int open_package(package *p, const WCHAR *path)
{
    static const handlers bh = { bun_begin, NULL, NULL }, mh = { man_begin, man_text, man_end };
    static bundle b;
    BYTE types[SHA256_SIZE], *d, *t, *s;
    DWORD n, nt, ns, hint = 0, i;
    LARGE_INTEGER size;
    mapped *f;
    check c;
    int k, r;
    /* (nobody can write to it or put another in its place while it is open) */
    p->file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (p->file == INVALID_HANDLE_VALUE || !GetFileSizeEx(p->file, &size))
        return refuse(L"This package could not be opened. It may still be downloading, or lie in a folder that VistaExt cannot read.\n\n"
                      L"Copy it to this PC (for example to your Desktop), and open it from there.");
    if (!zip_open(&p->z, p->file, 0, (ULONGLONG)size.QuadPart)) return refuse(DAMAGED);
    if ((d = zip_load(&p->z, L"AppxMetadata\\AppxBundleManifest.xml", 16 << 20, &n))) {
        ULONGLONG at;
        b.win64 = windows64();
        if (!read_xml(d, n, &bh, &b)) return refuse(DAMAGED);
        HeapFree(GetProcessHeap(), 0, d);
        if (!b.best) return refuse(b.arm ? L"This package has nothing for this PC: only programs for ARM processors, or for 64-bit Windows."
                                         : L"This package is a collection without a program in it.");
        if ((k = zip_find(&p->z, b.name)) < 0 || p->z.e[k].method || !zip_place(&p->z, (DWORD)k, &at) ||
            !zip_open(&p->z, p->file, at, p->z.e[k].size)) return refuse(DAMAGED);
    }
    if (!(d = zip_load(&p->z, L"AppxBlockMap.xml", 256 << 20, &n)) || !(t = zip_load(&p->z, L"[Content_Types].xml", 16 << 20, &nt)) ||
        !msix_hash(d, n, p->id) || !msix_hash(t, nt, types)) return refuse(DAMAGED);
    if (!(s = zip_load(&p->z, L"AppxSignature.p7x", 16 << 20, &ns)))
        return refuse(L"This package is not signed, so nobody can tell who made it. It was not installed.\n\n"
                      L"Windows 10 does not install such packages either. Download it from its maker.");
    p->signature = msix_signature(s, ns, p->id, types, p->subject, 1000, p->who, 200);
    if (p->signature == SIGNED_BADLY) return refuse(DAMAGED);
    if (p->signature == SIGNED_REVOKED)
        return refuse(L"The certificate this package is signed with was withdrawn, which happens when it was stolen. It was not installed.");
    if (!read_map(d, n, &p->map)) return refuse(DAMAGED);
    HeapFree(GetProcessHeap(), 0, d); HeapFree(GetProcessHeap(), 0, t); HeapFree(GetProcessHeap(), 0, s);

    /* the description, like every file: as the signed list has it */
    k = zip_find(&p->z, L"AppxManifest.xml");
    if (k < 0 || !(f = find_mapped(&p->map, L"AppxManifest.xml", &hint)) || f->size > 16 << 20 || !(d = grab((SIZE_T)f->size + 1))) return refuse(DAMAGED);
    vx_memset(&c, 0, sizeof(c));
    c.m = &p->map; c.f = f; c.mem = d;
    if (zip_read(&p->z, (DWORD)k, checked_out, &c) != ZIP_OK || c.got != f->size) return refuse(DAMAGED);
    r = read_xml(d, (DWORD)f->size, &mh, &p->man);
    HeapFree(GetProcessHeap(), 0, d);
    if (!r || p->man.bad || !p->man.id || !p->man.publisher || !good_word(p->man.id, 3, 50)) return refuse(DAMAGED);
    if (!p->man.version) p->man.version = L"";
    if (!p->man.arch) p->man.arch = L"";
    for (i = 0; i < p->map.n; i++) p->size += p->map.f[i].size;

    if (!msix_same_name(p->man.publisher, p->subject)) {
        say(L"signed by: %s\r\nnames:     %s\r\n", p->subject, p->man.publisher);
        return refuse(L"This package is signed by somebody else than the publisher it names. It was not installed.\n\nDownload it from its maker.");
    }
    if (!vx_wcsnicmp(p->man.arch, L"arm", 3))
        return refuse(L"This package is for PCs with an ARM processor, so it cannot be installed here.\n\nLook for the version for x64 (64-bit) or x86 (32-bit) Windows.");
    if (!vx_wcsicmp(p->man.arch, L"x64") && !windows64())
        return refuse(L"This package is for 64-bit Windows, and this Windows is a 32-bit one.\n\nLook for the version for x86 (32-bit) Windows.");
    if (p->man.library || !p->man.apps)
        return refuse(L"This package is a part of other packages, not a program, and does nothing by itself. VistaExt's own files take its place.");
    for (k = 0; k < p->man.apps && !p->man.app[k].desktop; k++) ;
    if (k == p->man.apps)
        return refuse(L"This is a Store app. It is made for the app system that is part of Windows 10, and cannot run here.\n\n"
                      L"Its maker may have a version for the desktop (.exe or .msi).");
    for (k = 0; k < p->man.apps; k++) {
        application *a = &p->man.app[k];
        if (a->desktop && !find_mapped(&p->map, a->exe, &hint)) return refuse(DAMAGED);
    }
    return 0;
}

/* ---- the registry, and the list of what was made there --------------------------------- */
static WCHAR g_made[32768];     /* one line each: F file, K key, V key|value, D key|what its default value was set to */
static DWORD g_nmade;

static void made(WCHAR what, const WCHAR *a, const WCHAR *b)
{
    SIZE_T n = vx_wcslen(a) + (b ? vx_wcslen(b) + 1 : 0) + 3;
    WCHAR *p = g_made + g_nmade;
    if (g_nmade + n + 1 >= sizeof(g_made) / sizeof(WCHAR)) return;
    p[0] = what; p[1] = ' '; p[2] = 0;
    vx_wcscatn(p, a, n);
    if (b) { vx_wcscatn(p, L"|", n); vx_wcscatn(p, b, n); }
    g_nmade += (DWORD)n;
}

static BOOL key_there(const WCHAR *sub)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, sub, 0, KEY_READ | VX_REG_VIEW, &k)) return FALSE;
    RegCloseKey(k);
    return TRUE;
}
static BOOL set_text(const WCHAR *sub, const WCHAR *name, const WCHAR *v)
{
    HKEY k;
    LONG r = RegCreateKeyExW(HKEY_LOCAL_MACHINE, sub, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL);
    if (r) return FALSE;
    r = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE *)v, (DWORD)((vx_wcslen(v) + 1) * sizeof(WCHAR)));
    RegCloseKey(k);
    return !r;
}
static BOOL get_text(const WCHAR *sub, const WCHAR *name, WCHAR *out, DWORD cch)
{
    HKEY k;
    DWORD cb = (cch - 1) * sizeof(WCHAR), type = 0;
    LONG r;
    out[0] = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, sub, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    r = RegQueryValueExW(k, name, NULL, &type, (BYTE *)out, &cb);
    RegCloseKey(k);
    if (r || type != REG_SZ) { out[0] = 0; return FALSE; }
    out[cb / sizeof(WCHAR)] = 0;
    return TRUE;
}
static void delete_key(const WCHAR *sub)
{
    HKEY k;
    WCHAR name[256], *full;
    DWORD n;
    SIZE_T cch = vx_wcslen(sub) + 260;
    if (!(full = grab(cch * sizeof(WCHAR)))) return;
    while (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, sub, 0, KEY_READ | VX_REG_VIEW, &k)) {
        LONG r;
        n = 256;
        r = RegEnumKeyExW(k, 0, name, &n, NULL, NULL, NULL, NULL);
        RegCloseKey(k);
        if (r) break;
        vx_wcscpyn(full, sub, cch); vx_wcscatn(full, L"\\", cch); vx_wcscatn(full, name, cch);
        delete_key(full);
        if (key_there(full)) break;
    }
    HeapFree(GetProcessHeap(), 0, full);
    RegDeleteKeyExW(HKEY_LOCAL_MACHINE, sub, VX_REG_VIEW, 0);
}

/* undo a list, as it was saved */
static void undo(WCHAR *list)
{
    WCHAR *p, *next, *bar, now[300];
    HKEY k;
    for (p = list; *p; p = next) {
        next = p + vx_wcslen(p) + 1;
        if (p[1] != ' ') continue;
        for (bar = p + 2; *bar && *bar != '|'; bar++) ;
        if (*bar) *bar++ = 0;
        if (*p == 'F') DeleteFileW(p + 2);
        else if (*p == 'K') delete_key(p + 2);
        else if ((*p == 'V' || (*p == 'D' && get_text(p + 2, NULL, now, 300) && !vx_wcscmp(now, bar))) &&
                 !RegOpenKeyExW(HKEY_LOCAL_MACHINE, p + 2, 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) {
            RegDeleteValueW(k, *p == 'V' ? bar : NULL);
            RegCloseKey(k);
        }
    }
}
static void undo_saved(const WCHAR *entry)
{
    HKEY k;
    DWORD cb = 0, type = 0;
    WCHAR *list = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, entry, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return;
    if (!RegQueryValueExW(k, L"Made", NULL, &type, NULL, &cb) && type == REG_MULTI_SZ && (list = grab((SIZE_T)cb + 8)) &&
        RegQueryValueExW(k, L"Made", NULL, &type, (BYTE *)list, &cb)) list[0] = 0;
    RegCloseKey(k);
    if (list) { undo(list); HeapFree(GetProcessHeap(), 0, list); }
}

/* ---- folders ---------------------------------------------------------------------------- */
/* with everything in it; a link to elsewhere is removed, not followed */
static BOOL delete_long(const WCHAR *dir);
static BOOL delete_folder(const WCHAR *path)
{
    /* (unpack writes names longer than MAX_PATH too: they are found and deleted only this way) */
    WCHAR *dir = grab((vx_wcslen(path) + 5) * sizeof(WCHAR));
    BOOL r;
    if (!dir) return FALSE;
    wsprintfW(dir, L"%s", vx_wcsnicmp(path, L"\\\\?\\", 4) ? L"\\\\?\\" : L"");
    vx_wcscatn(dir, path, vx_wcslen(path) + 5);
    r = delete_long(dir);
    HeapFree(GetProcessHeap(), 0, dir);
    return r;
}
static BOOL delete_long(const WCHAR *dir)
{
    WIN32_FIND_DATAW *f = grab(sizeof(*f));
    SIZE_T cch = vx_wcslen(dir) + MAX_PATH + 3;
    WCHAR *p = grab(cch * sizeof(WCHAR));
    HANDLE h;
    DWORD a = GetFileAttributesW(dir);
    if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_REPARSE_POINT) && f && p) {
        vx_wcscpyn(p, dir, cch); vx_wcscatn(p, L"\\*", cch);
        if ((h = FindFirstFileW(p, f)) != INVALID_HANDLE_VALUE) {
            do {
                if (!vx_wcscmp(f->cFileName, L".") || !vx_wcscmp(f->cFileName, L"..")) continue;
                vx_wcscpyn(p, dir, cch); vx_wcscatn(p, L"\\", cch); vx_wcscatn(p, f->cFileName, cch);
                if (f->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { delete_long(p); continue; }
                if (f->dwFileAttributes & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(p);
            } while (FindNextFileW(h, f));
            FindClose(h);
        }
    }
    if (f) HeapFree(GetProcessHeap(), 0, f);
    if (p) HeapFree(GetProcessHeap(), 0, p);
    return a == INVALID_FILE_ATTRIBUTES || RemoveDirectoryW(dir);
}

/* "C:\Program Files\VistaExt Apps\<name><end>"; name NULL: the folder of all */
static BOOL apps_folder(const WCHAR *name, const WCHAR *end, WCHAR *out /* MAX_PATH */)
{
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_PROGRAM_FILES, NULL, 0, out)) || vx_wcslen(out) > 120) return FALSE;
    vx_wcscatn(out, L"\\" APPS, MAX_PATH);
    if (name) { vx_wcscatn(out, L"\\", MAX_PATH); vx_wcscatn(out, name, MAX_PATH); vx_wcscatn(out, end, MAX_PATH); }
    return TRUE;
}

/* ---- the window that shows how far it is (Windows' own; not in Wine's headers) ----------- */
typedef struct progress progress;
typedef struct {
    HRESULT (WINAPI *QueryInterface)(progress *, REFIID, void **);
    ULONG (WINAPI *AddRef)(progress *);
    ULONG (WINAPI *Release)(progress *);
    HRESULT (WINAPI *Start)(progress *, HWND, IUnknown *, DWORD, const void *);
    HRESULT (WINAPI *Stop)(progress *);
    HRESULT (WINAPI *SetTitle)(progress *, const WCHAR *);
    HRESULT (WINAPI *SetAnimation)(progress *, HINSTANCE, UINT);
    BOOL (WINAPI *HasUserCancelled)(progress *);
    HRESULT (WINAPI *SetProgress)(progress *, DWORD, DWORD);
    HRESULT (WINAPI *SetProgress64)(progress *, ULONGLONG, ULONGLONG);
    HRESULT (WINAPI *SetLine)(progress *, DWORD, const WCHAR *, BOOL, const void *);
} progress_functions;
struct progress { const progress_functions *f; };
static const GUID clsid_progress = { 0xF8383852, 0xFCD3, 0x11D1, { 0xA6, 0xB9, 0x00, 0x60, 0x97, 0xDF, 0x5B, 0xD4 } };
static const GUID iid_progress = { 0xEBBC7C04, 0x315E, 0x11D2, { 0xB6, 0x2F, 0x00, 0x60, 0x97, 0xDF, 0x5B, 0xD4 } };
static progress *g_progress;
static ULONGLONG g_done, g_all;
static BOOL g_stop;

static void progress_step(DWORD n)
{
    g_done += n;
    if (!g_progress) return;
    g_progress->f->SetProgress64(g_progress, g_done, g_all);
    if (g_progress->f->HasUserCancelled(g_progress)) g_stop = TRUE;
}
static void progress_show(const WCHAR *name, ULONGLONG all)
{
    WCHAR l[200];
    g_done = 0; g_all = all; g_stop = FALSE;
    if (!g_ask || FAILED(CoCreateInstance(&clsid_progress, NULL, CLSCTX_INPROC_SERVER, &iid_progress, (void **)&g_progress))) { g_progress = NULL; return; }
    vx_wcscpyn(l, L"Installing ", 200); vx_wcscatn(l, name, 200);
    g_progress->f->SetTitle(g_progress, L"VistaExt");
    g_progress->f->SetLine(g_progress, 1, l, FALSE, NULL);
    g_progress->f->Start(g_progress, NULL, NULL, 2 /* PROGDLG_AUTOTIME */, NULL);
}
static void progress_end(void)
{
    if (!g_progress) return;
    g_progress->f->Stop(g_progress);
    g_progress->f->Release(g_progress);
    g_progress = NULL;
}

/* ---- installing --------------------------------------------------------------------------- */
/* every file of the block map into <dir>, a new folder. 0, 1 (said why), or CANCELLED */
static int unpack(package *p, const WCHAR *dir)
{
    SIZE_T base, cch = MAX_PATH + 420, i;
    WCHAR *path = grab(cch * sizeof(WCHAR)), *q;
    DWORD hint = 0, k, e;
    check c;
    int r;
    if (!path) return 1;
    vx_wcscpyn(path, L"\\\\?\\", cch); vx_wcscatn(path, dir, cch); vx_wcscatn(path, L"\\", cch);
    base = vx_wcslen(path);
    for (k = 0; k < p->z.n; k++) {
        const WCHAR *name = zip_name(&p->z, k);
        mapped *f = find_mapped(&p->map, name, &hint);
        if (!f) {                                       /* not signed: the package's own records, or not for us */
            say(L"  left out: %s\r\n", name);
            continue;
        }
        if (f->seen || p->z.e[k].size != f->size) return refuse(DAMAGED);
        f->seen = TRUE;
        vx_wcscpyn(path + base, f->name, cch - base);
        for (i = base; path[i]; i++)
            if (path[i] == '\\') { path[i] = 0; CreateDirectoryW(path, NULL); path[i] = '\\'; }
        vx_memset(&c, 0, sizeof(c));
        c.m = &p->map; c.f = f; c.step = progress_step; c.stop = &g_stop;
        c.to = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (c.to == INVALID_HANDLE_VALUE) {
            say(L"%s: error %d\r\n", path + 4, (int)GetLastError());
            return refuse(L"A file of the package could not be written. Check that the Windows disk has free space, and that no virus scanner stops it.");
        }
        r = zip_read(&p->z, k, checked_out, &c);
        e = GetLastError();
        CloseHandle(c.to);
        if (g_stop) return CANCELLED;
        if (r == ZIP_STOPPED && !c.wrong) {
            say(L"%s: error %d\r\n", path + 4, (int)e);
            return refuse(L"A file of the package could not be written. Check that the Windows disk has free space.");
        }
        if (r != ZIP_OK || c.wrong || c.got != f->size) { say(L"  damaged: %s\r\n", name); return refuse(DAMAGED); }
    }
    for (k = 0; k < p->map.n; k++) if (!p->map.f[k].seen) {
        for (q = p->map.f[k].name; *q; q++) ;
        say(L"  missing: %s\r\n", p->map.f[k].name);
        return refuse(DAMAGED);
    }
    HeapFree(GetProcessHeap(), 0, path);
    return 0;
}

/* A name may be "ms-resource:AppName", to be looked up in the package's resources, which only Windows 8 and later can
 * read: then what the program itself says that it is called, or the last part of the package's name. */
static const WCHAR *readable(const WCHAR *name, const WCHAR *exe, const WCHAR *id)
{
    static const WCHAR *const ask[] = { L"ProductName", L"FileDescription" };
    WCHAR sub[80], *v, *out;
    struct { WORD lang, page; } *tr;
    UINT n, i;
    DWORD cb, zero;
    BYTE *d;
    if (name && name[0] && vx_wcsnicmp(name, L"ms-resource:", 12)) return name;
    if ((cb = GetFileVersionInfoSizeW(exe, &zero)) && (d = grab(cb)) && GetFileVersionInfoW(exe, 0, cb, d) &&
        VerQueryValueW(d, L"\\VarFileInfo\\Translation", (void **)&tr, &n) && n >= 4)
        for (i = 0; i < 2; i++) {
            wsprintfW(sub, L"\\StringFileInfo\\%04x%04x\\%s", tr->lang, tr->page, ask[i]);
            if (VerQueryValueW(d, sub, (void **)&v, &n) && n > 1 && v[0] && v[0] != ' ' && (out = copy_of(v))) return out;
        }
    for (name = id; *id; id++) if (*id == '.' && id[1]) name = id + 1;
    return name;
}

static void command(const WCHAR *exe, const WCHAR *args, WCHAR *out, SIZE_T cch)
{
    vx_wcscpyn(out, L"\"", cch); vx_wcscatn(out, exe, cch); vx_wcscatn(out, L"\"", cch);
    if (args[0]) { vx_wcscatn(out, L" ", cch); vx_wcscatn(out, args, cch); }
}

static void start_menu(const WCHAR *name, const WCHAR *exe, const WCHAR *args)
{
    WCHAR lnk[MAX_PATH + 100], clean[80], dir[MAX_PATH], *p;
    IShellLinkW *sl;
    IPersistFile *pf;
    SIZE_T n;
    vx_wcscpyn(clean, name, 80);
    for (p = clean; *p; p++) if (*p < 32 || *p == '\\' || *p == '/' || *p == ':' || *p == '*' || *p == '?' || *p == '"' || *p == '<' || *p == '>' || *p == '|') *p = ' ';
    while (p > clean && (p[-1] == '.' || p[-1] == ' ')) *--p = 0;
    if (!clean[0] || FAILED(SHGetFolderPathW(NULL, CSIDL_COMMON_PROGRAMS | CSIDL_FLAG_CREATE, NULL, 0, lnk))) return;
    vx_wcscatn(lnk, L"\\", MAX_PATH + 100); vx_wcscatn(lnk, clean, MAX_PATH + 100);
    n = vx_wcslen(lnk);
    vx_wcscatn(lnk, L".lnk", MAX_PATH + 100);
    if (GetFileAttributesW(lnk) != INVALID_FILE_ATTRIBUTES) {          /* somebody else's: the same program from a setup */
        lnk[n] = 0;
        vx_wcscatn(lnk, L" (package).lnk", MAX_PATH + 100);
    }
    vx_wcscpyn(dir, exe, MAX_PATH);
    for (n = vx_wcslen(dir); n && dir[n] != '\\'; n--) dir[n] = 0;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl))) return;
    IShellLinkW_SetPath(sl, exe);
    IShellLinkW_SetArguments(sl, args);
    IShellLinkW_SetWorkingDirectory(sl, dir);
    if (SUCCEEDED(IShellLinkW_QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
        if (SUCCEEDED(IPersistFile_Save(pf, lnk, TRUE))) made('F', lnk, NULL);
        IPersistFile_Release(pf);
    }
    IShellLinkW_Release(sl);
}

static BOOL windows_has(const WCHAR *exe)
{
    WCHAR p[MAX_PATH];
    if (!GetSystemDirectoryW(p, MAX_PATH)) return TRUE;
    vx_wcscatn(p, L"\\", MAX_PATH); vx_wcscatn(p, exe, MAX_PATH);
    if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) return TRUE;
    if (!GetWindowsDirectoryW(p, MAX_PATH)) return TRUE;
    vx_wcscatn(p, L"\\", MAX_PATH); vx_wcscatn(p, exe, MAX_PATH);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

/* links, file types, short names, start with Windows. What somebody else has already stays theirs. */
static void make_entries(const manifest *m, const WCHAR *dir, const WCHAR *display)
{
    static WCHAR exe[MAX_PATH + 420], cmd[2400], key[400], key2[440], prog[MAXEXT][130], old[300];
    int i;
    for (i = 0; i < m->apps; i++) {
        const application *a = &m->app[i];
        if (!a->desktop || a->hidden) continue;
        vx_wcscpyn(exe, dir, MAX_PATH + 420); vx_wcscatn(exe, L"\\", MAX_PATH + 420); vx_wcscatn(exe, a->exe, MAX_PATH + 420);
        start_menu(readable(a->name, exe, m->id), exe, a->args);
    }
    for (i = 0; i < m->exts; i++) {
        const extension *e = &m->ext[i];
        prog[i][0] = 0;
        if (!e->exe[0] || !good_path(e->exe)) continue;
        vx_wcscpyn(exe, dir, MAX_PATH + 420); vx_wcscatn(exe, L"\\", MAX_PATH + 420); vx_wcscatn(exe, e->exe, MAX_PATH + 420);
        switch (e->kind) {
        case EXT_LINK:
            if (!good_word(e->name, 2, 39)) break;
            vx_wcscpyn(key, CLASSES, 400); vx_wcscatn(key, e->name, 400);
            if (key_there(key)) { say(L"  %s: links are opened by another program already\r\n", e->name); break; }
            made('K', key, NULL);
            wsprintfW(old, L"URL:%s", e->name);
            set_text(key, NULL, old); set_text(key, L"URL Protocol", L"");
            vx_wcscpyn(key2, key, 440); vx_wcscatn(key2, L"\\shell\\open\\command", 440);
            command(exe, e->args[0] ? e->args : L"\"%1\"", cmd, 2400);
            set_text(key2, NULL, cmd);
            break;
        case EXT_TYPE:
            if (!good_word(e->name, 1, 50)) break;
            wsprintfW(prog[i], L"VistaExt.%s.%s", m->id, e->name);
            vx_wcscpyn(key, CLASSES, 400); vx_wcscatn(key, prog[i], 400);
            made('K', key, NULL);
            set_text(key, NULL, display);
            vx_wcscpyn(key2, key, 440); vx_wcscatn(key2, L"\\DefaultIcon", 440);
            command(exe, L"", cmd, 2400); vx_wcscatn(cmd, L",0", 2400);
            set_text(key2, NULL, cmd);
            vx_wcscpyn(key2, key, 440); vx_wcscatn(key2, L"\\shell\\open\\command", 440);
            command(exe, e->args[0] ? e->args : L"\"%1\"", cmd, 2400);
            set_text(key2, NULL, cmd);
            break;
        case EXT_FILE:
            if (e->of < 0 || e->of >= i || !prog[e->of][0] || e->name[0] != '.' || !good_word(e->name + 1, 1, 60)) break;
            vx_wcscpyn(key, CLASSES, 400); vx_wcscatn(key, e->name, 400);
            vx_wcscpyn(key2, key, 440); vx_wcscatn(key2, L"\\OpenWithProgids", 440);
            made('V', key2, prog[e->of]);
            set_text(key2, prog[e->of], L"");
            if (get_text(key, NULL, old, 300) && old[0]) break;
            made('D', key, prog[e->of]);
            set_text(key, NULL, prog[e->of]);
            break;
        case EXT_ALIAS: {
            SIZE_T n = vx_wcslen(e->name);
            if (n < 5 || n > 100 || !good_path(e->name) || vx_wcsicmp(e->name + n - 4, L".exe")) break;
            for (n = 0; e->name[n] && e->name[n] != '\\'; n++) ;
            vx_wcscpyn(key, APP_PATHS, 400); vx_wcscatn(key, e->name, 400);
            if (e->name[n] || key_there(key) || windows_has(e->name)) break;
            made('K', key, NULL);
            set_text(key, NULL, exe);
            break; }
        case EXT_START:
            wsprintfW(old, L"VistaExt.%s", m->id);
            if (get_text(RUN, old, key, 400)) break;
            made('V', RUN, old);
            command(exe, e->args, cmd, 2400);
            set_text(RUN, old, cmd);
            break;
        }
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
}

/* its entry in "Programs and Features". The program that removes it lies beside the packages: they can be removed
 * when VistaExt is not there any more. */
/* what Windows 10 would know the package by, for programs that ask for it (src/combase/packages.c) or start it by that
 * name (src/common/packapp.h) */
static void list_package(const manifest *m, const WCHAR *entry)
{
    WCHAR *w = grab(32768 * sizeof(WCHAR)), id[PUBLISHER_ID];
    HKEY k;
    SIZE_T n = 0, len, more_;
    int i;
    if (!w) return;
    publisher_id(m->publisher, id);
    wsprintfW(w, L"%s_%s", m->id, id);
    set_text(entry, L"PackageFamily", w);
    set_text(entry, L"PackagePublisher", m->publisher);
    set_text(entry, L"PackageArch", m->arch);
    for (i = 0; i < m->apps; i++) {                     /* "Id=folder\program.exe", one after another */
        const application *a = &m->app[i];
        if (!a->desktop || !good_word(a->id, 1, 64)) continue;
        len = vx_wcslen(a->id); more_ = vx_wcslen(a->exe);
        if (n + len + more_ + 3 > 32768) break;
        vx_memcpy(w + n, a->id, len * sizeof(WCHAR)); w[n + len] = '=';
        vx_memcpy(w + n + len + 1, a->exe, (more_ + 1) * sizeof(WCHAR));
        n += len + more_ + 2;
    }
    w[n++] = 0;
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, entry, 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) {
        RegSetValueExW(k, L"PackageApps", 0, REG_MULTI_SZ, (BYTE *)w, (DWORD)(n * sizeof(WCHAR)));
        RegCloseKey(k);
    }
    HeapFree(GetProcessHeap(), 0, w);
}
static BOOL list_program(const package *p, const WCHAR *entry, const WCHAR *dir, const WCHAR *display)
{
    WCHAR self[MAX_PATH], tool[MAX_PATH], cmd[MAX_PATH + 100], icon[MAX_PATH * 2];
    DWORD kb = (DWORD)(p->size >> 10), one = 1;
    int i;
    HKEY k;
    if (!GetModuleFileNameW(NULL, self, MAX_PATH) || !apps_folder(L"msifix.exe", L"", tool)) return FALSE;
    if (vx_wcsicmp(self, tool) && !CopyFileW(self, tool, FALSE) && GetFileAttributesW(tool) == INVALID_FILE_ATTRIBUTES) return FALSE;
    for (i = 0; !p->man.app[i].desktop; i++) ;
    vx_wcscpyn(icon, dir, MAX_PATH * 2); vx_wcscatn(icon, L"\\", MAX_PATH * 2); vx_wcscatn(icon, p->man.app[i].exe, MAX_PATH * 2);
    wsprintfW(cmd, L"\"%s\" /removepackage %s", tool, p->man.id);
    if (!set_text(entry, L"DisplayName", display) || !set_text(entry, L"UninstallString", cmd)) return FALSE;
    vx_wcscatn(cmd, L" /quiet", MAX_PATH + 100);
    set_text(entry, L"QuietUninstallString", cmd);
    set_text(entry, L"DisplayVersion", p->man.version);
    set_text(entry, L"DisplayIcon", icon);
    set_text(entry, L"InstallLocation", dir);
    set_text(entry, L"Publisher", p->man.maker && vx_wcsnicmp(p->man.maker, L"ms-resource:", 12) ? p->man.maker : p->who);
    set_text(entry, L"SignedBy", p->subject);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, entry, 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) return FALSE;
    RegSetValueExW(k, L"EstimatedSize", 0, REG_DWORD, (BYTE *)&kb, 4);
    RegSetValueExW(k, L"NoModify", 0, REG_DWORD, (BYTE *)&one, 4);
    RegSetValueExW(k, L"NoRepair", 0, REG_DWORD, (BYTE *)&one, 4);
    RegSetValueExW(k, L"Made", 0, REG_MULTI_SZ, (BYTE *)g_made, (g_nmade + 1) * sizeof(WCHAR));
    RegCloseKey(k);
    return TRUE;
}

/* a virus scanner or an indexer may have a new file open for a moment */
static BOOL put_in_place(const WCHAR *from, const WCHAR *to)
{
    int i;
    for (i = 0; !MoveFileExW(from, to, 0); i++) {
        if (i == 60 || (GetLastError() != ERROR_ACCESS_DENIED && GetLastError() != ERROR_SHARING_VIOLATION)) return FALSE;
        Sleep(500);
    }
    return TRUE;
}

/* VistaExt's service notices a new folder by itself, seconds later. A setup starts the program at once, by Explorer, and
 * one made for Windows 10 is "not a valid Win32 application" until it is registered: so now, before this one ends. */
static void prepare(const manifest *m, const WCHAR *dir)
{
    WCHAR req[MAX_PATH + 32], rep[64];
    int i, k;
    for (i = 0; i < m->apps; i++) {
        if (!m->app[i].desktop || vx_wcslen(dir) + vx_wcslen(m->app[i].exe) + 2 > MAX_PATH) continue;
        for (k = 0; k < i && (!m->app[k].desktop || vx_wcsicmp(m->app[k].exe, m->app[i].exe)); k++) ;
        if (k < i) continue;                                    /* (the same program again) */
        wsprintfW(req, L"PREPARE %s\\%s", dir, m->app[i].exe);
        if (!vx_pipe_call(req, rep, 64, 30000, TRUE)) return;    /* (switched off, or not there) */
    }
}

/* What remove_package put down for the next start of Windows is taken back (MoveFileEx keeps it in
 * PendingFileRenameOperations: pairs of "\??\<file>" and "", which stands for "delete"). */
static void keep_remover(const WCHAR *apps)
{
    static const WCHAR key[] = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager", val[] = L"PendingFileRenameOperations";
    WCHAR tool[MAX_PATH], *b;
    DWORD cb = 0, type, n, i, e, t, a, o = 0;
    HKEY h;
    apps_folder(L"msifix.exe", L"", tool);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | VX_REG_VIEW, &h)) return;
    if (!RegQueryValueExW(h, val, NULL, &type, NULL, &cb) && type == REG_MULTI_SZ && cb >= 4 && (b = grab((SIZE_T)cb + 4 * sizeof(WCHAR)))) {
        if (!RegQueryValueExW(h, val, NULL, &type, (BYTE *)b, &cb)) {
            n = cb / sizeof(WCHAR);
            for (i = 0; i < n && b[i]; i = e) {
                t = i + (DWORD)vx_wcslen(b + i) + 1;
                e = t < n ? t + (DWORD)vx_wcslen(b + t) + 1 : n;
                if (t < n && !b[t] && !vx_wcsnicmp(b + i, L"\\??\\", 4) && (!vx_wcsicmp(b + i + 4, tool) || !vx_wcsicmp(b + i + 4, apps))) continue;
                for (a = i; a < e; a++) b[o++] = b[a];
            }
            if (!o) RegDeleteValueW(h, val);
            else if (o < i) { b[o++] = 0; RegSetValueExW(h, val, 0, REG_MULTI_SZ, (const BYTE *)b, o * sizeof(WCHAR)); }
        }
        HeapFree(GetProcessHeap(), 0, b);
    }
    RegCloseKey(h);
}

static int install(package *p)
{
    static WCHAR exe[MAX_PATH + 420], signer[1000];
    WCHAR dir[MAX_PATH], fresh[MAX_PATH], old[MAX_PATH], entry[200];
    const manifest *m = &p->man;
    const WCHAR *display;
    ULARGE_INTEGER room;
    BOOL had;
    int i, r;
    wsprintfW(entry, L"%s%s", UNINSTALL, m->id);
    if (!apps_folder(NULL, NULL, dir) || (!CreateDirectoryW(dir, NULL) && GetLastError() != ERROR_ALREADY_EXISTS))
        return refuse(L"The folder for the program could not be made in Program Files.");
    keep_remover(dir);
    if (GetDiskFreeSpaceExW(dir, &room, NULL, NULL) && room.QuadPart < p->size + (64 << 20))
        return refuse(L"There is not enough free space on the Windows disk for this program.");
    if (get_text(entry, L"SignedBy", signer, 1000) && !msix_same_name(signer, p->subject))
        return refuse(L"A program of this name by another publisher is installed. Remove it in Programs and Features first, if you want this one instead.");
    apps_folder(m->id, L"", dir); apps_folder(m->id, L".new", fresh); apps_folder(m->id, L".old", old);
    delete_folder(fresh); delete_folder(old);
    if (!CreateDirectoryW(fresh, NULL)) return refuse(L"The folder for the program could not be made in Program Files.");
    progress_show(m->display && vx_wcsnicmp(m->display, L"ms-resource:", 12) ? m->display : m->id, p->size);
    r = unpack(p, fresh);
    progress_end();
    if (r) { delete_folder(fresh); return r; }

    had = GetFileAttributesW(dir) != INVALID_FILE_ATTRIBUTES;
    if (had && !MoveFileExW(dir, old, 0)) {
        delete_folder(fresh);
        return refuse(L"The program is running. Close it (also its icon next to the clock), and open the package again.");
    }
    if (!put_in_place(fresh, dir)) {
        if (had) put_in_place(old, dir);
        delete_folder(fresh);
        return refuse(L"The program's folder could not be put in its place. A virus scanner may be checking it: try again in a minute.");
    }
    undo_saved(entry);
    delete_folder(old);
    for (i = 0; !m->app[i].desktop; i++) ;
    vx_wcscpyn(exe, dir, MAX_PATH + 420); vx_wcscatn(exe, L"\\", MAX_PATH + 420); vx_wcscatn(exe, m->app[i].exe, MAX_PATH + 420);
    display = readable(m->display, exe, m->id);
    make_entries(m, dir, display);
    if (!list_program(p, entry, dir, display)) say(L"It could not be listed in Programs and Features (error %d)\r\n", (int)GetLastError());
    set_text(entry, L"Start", exe);
    say(L"Installed: %s %s, in %s\r\n", display, m->version, dir);
    list_package(m, entry);
    prepare(m, dir);
    if (m->service) say(L"Left out: a service of its own, which only Windows 10 can take from a package.\r\n");
    return 0;
}

static int remove_package(const WCHAR *id)
{
    WCHAR dir[MAX_PATH], entry[200], old[MAX_PATH], tool[MAX_PATH], name[200], ask[400];
    WIN32_FIND_DATAW f;
    HANDLE h;
    BOOL others = FALSE;
    if (!good_word(id, 3, 50)) return refuse(L"There is no such package.");
    wsprintfW(entry, L"%s%s", UNINSTALL, id);
    if (!get_text(entry, L"DisplayName", name, 200) || !apps_folder(id, L"", dir)) return refuse(L"There is no such package.");
    wsprintfW(ask, L"Remove %s from this PC?\n\nWhat it saved for you stays.", name);
    if (g_ask && MessageBoxW(NULL, ask, L"VistaExt - removing a program", MB_YESNO | MB_ICONQUESTION) != IDYES) return CANCELLED;
    /* (a folder whose program runs cannot be moved: then nothing is half gone) */
    apps_folder(id, L".old", old);
    delete_folder(old);
    if (GetFileAttributesW(dir) != INVALID_FILE_ATTRIBUTES && !MoveFileExW(dir, old, 0))
        return refuse(L"The program is running. Close it (also its icon next to the clock), and try again.");
    undo_saved(entry);
    delete_key(entry);
    delete_folder(old);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
    /* the last one: this program and the folder go too, when Windows restarts */
    apps_folder(L"*", L"", tool);
    if ((h = FindFirstFileW(tool, &f)) != INVALID_HANDLE_VALUE) {
        do if (vx_wcscmp(f.cFileName, L".") && vx_wcscmp(f.cFileName, L"..") && vx_wcsicmp(f.cFileName, L"msifix.exe")) others = TRUE; while (FindNextFileW(h, &f));
        FindClose(h);
        if (!others) {
            apps_folder(L"msifix.exe", L"", tool);
            MoveFileExW(tool, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
            apps_folder(NULL, NULL, dir);
            MoveFileExW(dir, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
    }
    return 0;
}

/* ---- asking, and administrator rights ------------------------------------------------------ */
/* a part of the package's own words: never so long, nor in so many lines, that it hides what VistaExt says */
static void add_plain(WCHAR *t, SIZE_T cch, const WCHAR *s, SIZE_T most)
{
    SIZE_T n = vx_wcslen(t), i;
    for (i = 0; s[i] && i < most && n + 4 < cch; i++)
        t[n++] = s[i] < 0x20 || s[i] == 0x7F || s[i] == 0x85 || (s[i] >= 0x200B && s[i] <= 0x200F) || (s[i] >= 0x2028 && s[i] <= 0x202E) ||
                 (s[i] >= 0x2066 && s[i] <= 0x2069) ? ' ' : s[i];
    t[n] = 0;
    if (s[i]) vx_wcscatn(t, L"...", cch);
}

static BOOL question(const package *p)
{
    static WCHAR t[3000];
    const manifest *m = &p->man;
    WCHAR entry[200], had[60], n[40];
    BOOL sure = p->signature == SIGNED_WELL;
    const WCHAR *name = m->display && vx_wcsnicmp(m->display, L"ms-resource:", 12) ? m->display : m->id;
    vx_wcscpyn(t, L"Install ", 3000); add_plain(t, 3000, name, 100); vx_wcscatn(t, L" ", 3000); add_plain(t, 3000, m->version, 40); vx_wcscatn(t, L"?\n\nSigned by: ", 3000);
    add_plain(t, 3000, p->who, 600);
    wsprintfW(n, L"\nNeeds %u MB\n", (DWORD)(p->size >> 20) + 1);
    vx_wcscatn(t, n, 3000);
    wsprintfW(entry, L"%s%s", UNINSTALL, m->id);
    if (get_text(entry, L"DisplayVersion", had, 60)) { vx_wcscatn(t, L"It takes the place of version ", 3000); vx_wcscatn(t, had, 3000); vx_wcscatn(t, L".\n", 3000); }
    if (m->service) vx_wcscatn(t, L"\nIt has a service of its own that needs Windows 10: what depends on that will not work.\n", 3000);
    if (m->runtime) vx_wcscatn(t, L"\nIt also needs Microsoft's \"Windows App Runtime\", which is not made for this Windows: it may not start.\n", 3000);
    if (p->signature == SIGNED_EXPIRED)
        vx_wcscatn(t, L"\nThe certificate it is signed with has expired since. That is usual for an older package. Its content is unchanged.\n", 3000);
    if (p->signature == SIGNED_UNKNOWN)
        vx_wcscatn(t, L"\nWARNING: this PC does not know who issued this signer's certificate, so the name above may be false. "
                      L"Install it only if you got it from its maker's own website.\n", 3000);
    return MessageBoxW(NULL, t, TITLE, MB_YESNO | (sure ? MB_ICONQUESTION : MB_ICONWARNING | MB_DEFBUTTON2)) == IDYES;
}

/* this program again, with the same arguments and <more>, as administrator: how it ended */
static int as_administrator(const WCHAR *args)
{
    WCHAR self[MAX_PATH];
    SHELLEXECUTEINFOW se;
    DWORD code = 1;
    if (!GetModuleFileNameW(NULL, self, MAX_PATH)) return 1;
    vx_memset(&se, 0, sizeof(se));
    se.cbSize = sizeof(se);
    se.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    se.lpVerb = L"runas";
    se.lpFile = self;
    se.lpParameters = args;
    se.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&se)) return GetLastError() == ERROR_CANCELLED ? CANCELLED : refuse(L"The installation could not be started as administrator.");
    if (se.hProcess) {
        WaitForSingleObject(se.hProcess, INFINITE);
        GetExitCodeProcess(se.hProcess, &code);
        CloseHandle(se.hProcess);
    }
    return (int)code;
}

/* start it: without administrator rights, and as "Open with VistaExt" does, which sets it up first if the service has
 * not yet. (Where this program itself has those rights, because Windows was told not to ask, so has everything.) */
static void offer_start(const manifest *m)
{
    static WCHAR exe[MAX_PATH + 420], args[MAX_PATH + 460];
    WCHAR entry[200], name[200], ask[400], tray[MAX_PATH];
    wsprintfW(entry, L"%s%s", UNINSTALL, m->id);
    if (!get_text(entry, L"DisplayName", name, 200) || !get_text(entry, L"Start", exe, MAX_PATH + 420)) return;
    wsprintfW(ask, L"%s is installed. You find it in the Start menu.\n\nStart it now?", name);
    if (MessageBoxW(NULL, ask, L"VistaExt", MB_YESNO | MB_ICONINFORMATION) != IDYES) return;
    if (tool_path(L"vxtray.exe", tray)) {
        wsprintfW(args, L"/run \"%s\"", exe);
        ShellExecuteW(NULL, NULL, tray, args, NULL, SW_SHOWNORMAL);
    } else ShellExecuteW(NULL, NULL, exe, NULL, NULL, SW_SHOWNORMAL);
}

int package_main(int argc, WCHAR **argv, BOOL console)
{
    static WCHAR line[MAX_PATH + 200];
    package *p = &g_pkg;
    const WCHAR *what = NULL, *agreed = NULL;
    BOOL remove = FALSE, quiet = FALSE, unknown = FALSE;
    WCHAR path[MAX_PATH], id[SHA256_SIZE * 2 + 1];
    DWORD k;
    int i, r;
    (void)console;
    for (i = 1; i < argc; i++) {
        if (!vx_wcsicmp(argv[i], L"/package")) ;
        else if (!vx_wcsicmp(argv[i], L"/removepackage")) remove = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/quiet")) quiet = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/unknownsigner")) unknown = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/agreed") && i + 1 < argc) agreed = argv[++i];      /* (asked already, before the administrator rights) */
        else if (argv[i][0] == '/' || what) { say(L"msifix /package <file> [/quiet] [/unknownsigner]\r\nmsifix /removepackage <name> [/quiet]\r\n"); return 2; }
        else what = argv[i];
    }
    if (!what) return 2;
    g_ask = !quiet;
    if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED))) return 1;
    if (remove) {
        if (IsUserAnAdmin()) return remove_package(what);
        if (!good_word(what, 3, 50)) return refuse(L"There is no such package.");
        wsprintfW(line, L"/removepackage %s%s", what, quiet ? L" /quiet" : L"");
        return as_administrator(line);
    }
    if (!(k = GetFullPathNameW(what, MAX_PATH, path, NULL)) || k >= MAX_PATH) return refuse(L"This package could not be opened. Copy it to your Desktop, and open it from there.");
    if ((r = open_package(p, path))) return r;
    for (i = 0; i < SHA256_SIZE; i++) wsprintfW(id + i * 2, L"%02x", p->id[i]);
    if (agreed) {
        if (vx_wcscmp(agreed, id)) return refuse(L"The package was changed while it was being installed. It was not installed.");
    } else {
        say(L"%s %s, signed by %s\r\n", p->man.id, p->man.version, p->who);
        if (quiet && !unknown && p->signature != SIGNED_WELL)
            return refuse(L"This PC does not know who issued the certificate of this package's signer, or it has expired. To install it all the same: /unknownsigner");
        if (g_ask && !question(p)) return CANCELLED;
    }
    if (IsUserAnAdmin()) r = install(p);
    else {
        wsprintfW(line, L"/package \"%s\" /agreed %s%s", path, id, quiet ? L" /quiet" : L"");
        r = as_administrator(line);
    }
    if (!r && g_ask && !agreed) offer_start(&p->man);
    return r;
}
