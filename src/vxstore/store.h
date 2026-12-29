/* store.h - shared by the files of vxstore.exe ("Get a Store app"):
 *   vxstore.c   the command line; searching, and what is one program under two names
 *   sources.c   the Store's catalog and Microsoft's winget list: which installer
 *   index.c     reading winget's list, an SQLite file
 *   text.c      JSON and the manifests' YAML
 *   net.c       fetching, checking, saving
 * Everything read comes from the internet: nothing in it is believed before it was looked at. */
#ifndef VX_STORE_H
#define VX_STORE_H
#include "../common/vx.h"
#include "../common/console.h"

/* what vxstore.exe ends with (src/vxcenter/store.c reads them) */
enum { ST_OK, ST_NOTHING, ST_NO_ANSWER, ST_NOT_IT, ST_NONE_FOR_PC, ST_NOT_WRITTEN, ST_ONLY_STORE, ST_USAGE = 64 };

typedef struct { const char *s; DWORD n; } span;            /* a piece of a text (UTF-8), not ended by a 0 */
typedef struct { BYTE *d; DWORD n; } blob;
void blob_free(blob *b);

/* ---- net.c ---- */
#define SHA_SIZE 32
void base_url(const WCHAR *path, BOOL winget, WCHAR *out, SIZE_T cch);      /* the two servers (VX_STORE_URL: tests) */
int  net_get(const WCHAR *url, const char *post, DWORD max, blob *out);     /* ST_OK or ST_NO_ANSWER */
int  net_save(const WCHAR *url, const WCHAR *file, const BYTE *sha);         /* ST_OK, _NO_ANSWER, _NOT_IT, _NOT_WRITTEN */
BOOL sha_is(const BYTE *d, DWORD n, const BYTE *want);
BOOL sha_from_hex(span hex, BYTE *out);

/* ---- text.c ---- */
span json_member(span object, const char *name);            /* its value; {NULL, 0}: not there */
BOOL json_next(span *array, span *item);                    /* one after the other: *array becomes what is left of it */
void json_text(span value, WCHAR *out, SIZE_T cch);         /* a string's characters; anything else: "" */
BOOL line_next(span *text, span *line);
span yaml_value(span line, DWORD indent, const char *key);  /* "key: value" that begins at <indent> */
void yaml_text(span value, WCHAR *out, SIZE_T cch);
void clean(WCHAR *s);                                       /* tabs and other control characters become spaces */

/* ---- index.c ---- */
typedef struct { int type; LONGLONG i; span s; } field;     /* type: F_... */
enum { F_NULL, F_INT, F_TEXT, F_BLOB };
#define FIELDS 8
typedef BOOL (*row_fn)(void *ctx, const field *f);          /* FIELDS of them, the missing ones F_NULL; FALSE: enough */
BOOL index_ok(const blob *db);
void index_rows(const blob *db, const char *table, row_fn fn, void *ctx);

/* ---- sources.c ---- */
enum { K_NONE, K_SETUP, K_MSI, K_MSIX, K_PORTABLE, K_ZIP };
typedef struct {
    WCHAR name[128], maker[128], version[64], url[2048], inner[MAX_PATH];
    BYTE sha[SHA_SIZE];
    int kind;
} offer;
BOOL list_load(blob *db);                                   /* winget's list: a day old at most, or fetched */
typedef struct { WCHAR id[128], name[128], version[64]; BYTE hash[SHA_SIZE]; LONGLONG row; } listed;
BOOL list_find(const blob *db, const WCHAR *id, listed *out);
int  offer_listed(const listed *p, offer *o);               /* ST_... */
typedef struct { WCHAR id[24], name[128], maker[128], family[128]; } store_app;
int  store_get(const WCHAR *id, store_app *a, offer *o);    /* ST_ONLY_STORE: a package, o is empty */
int  store_search(const WCHAR *words, store_app *a, int max, int *n);
#endif
