/* secvx_int.h - shared by secvx's files:
 *   secvx.c   the SSPI functions: what goes to VistaExt's TLS and what to Windows
 *   tls.c     one TLS connection (the handshake, records) with BearSSL
 *   certs.c   the server's certificates, checked by Windows (crypt32) */
#ifndef SECVX_INT_H
#define SECVX_INT_H
#define SECURITY_WIN32
#include "../common/vx.h"
#include <sspi.h>
#include <schannel.h>
#include <wincrypt.h>
#include "bearssl.h"

#ifndef SCH_CRED_REVOCATION_CHECK_END_CERT       /* (Microsoft Learn, SCHANNEL_CRED, dwFlags; not in Wine's header) */
#define SCH_CRED_REVOCATION_CHECK_END_CERT 0x100
#endif

/* the server's certificates, as BearSSL's "X.509 engine" (its first member) */
typedef struct {
    const br_x509_class *vtable;
    HCERTSTORE store;               /* all of them; the server's own holds it, as SChannel's does */
    PCCERT_CONTEXT leaf;
    unsigned char *der;             /* the one being received */
    uint32_t len, got;
    br_x509_decoder_context key;    /* the server's public key */
    BOOL first;                     /* (the server's own comes first) */
    /* how to check them */
    BOOL manual;                    /* the caller does it (WinINet, WinHTTP, .NET) */
    DWORD flags;                    /* SCH_CRED_... */
    const WCHAR *host;
    SECURITY_STATUS status;         /* why they were refused */
} certs;
void certs_init(certs *c, const WCHAR *host, DWORD flags, BOOL manual);
void certs_free(certs *c);

typedef struct {
    CRITICAL_SECTION cs;            /* a program may send and receive on two threads */
    br_ssl_client_context cc;
    br_x509_minimal_context mini;   /* (unused: br_ssl_client_init_full wants one) */
    certs certs;
    WCHAR *host;                    /* heap-allocated full hostname (no length bypass) */
    char sni[260];
    char alpn_buf[256];
    const char *alpn_ptrs[16];
    int alpn_count;
    DWORD lowest, flags;
    BOOL done, closing, resumed;
    const br_ssl_client_certificate_class *asker;     /* (tls.c: the server wants the user's certificate) */
    enum { NOT_ASKED, ASKED, TOLD } asked;            /* ... and whether the program knows of it */
    unsigned char *held;            /* (TOLD) what goes on without one, until the program calls again */
    DWORD held_n, held_used;        /* ... and how much of its bytes, which come a second time, was read for it */
    BYTE *names;                    /* whose certificates it takes: DWORD length, name, and so on */
    DWORD names_len, names_n, names_last;             /* (last: where the newest one begins) */
    SECURITY_STATUS failed;
    DWORD header, trailer, most;    /* SecPkgContext_StreamSizes */
    /* (16 more for sending: with AES-CBC and SHA-384 the library is one byte short of the 16384 Windows always offers) */
    unsigned char buf[BR_SSL_BUFSIZE_BIDI + 16];
} tls;
tls *tls_new(const WCHAR *host, DWORD lowest, DWORD flags, BOOL manual, const BYTE *alpn_blob, DWORD alpn_len);
void tls_free(tls *t);
/* feeds whole records of in[0..n) to the handshake; *used: how much of it;
 * *out, *outlen: what goes to the server (HeapFree); supplied: the program has
 * said beforehand that it goes on without a certificate (ISC_REQ_USE_SUPPLIED_CREDS) */
SECURITY_STATUS tls_handshake(tls *t, BOOL supplied, const unsigned char *in, DWORD n, DWORD *used, unsigned char **out, DWORD *outlen);
SECURITY_STATUS tls_close(tls *t, unsigned char **out, DWORD *outlen);
SECURITY_STATUS tls_encrypt(tls *t, SecBuffer *head, SecBuffer *data, SecBuffer *trail);
/* one record; in place. *plain, *plainlen: the text in it */
SECURITY_STATUS tls_decrypt(tls *t, unsigned char *rec, DWORD n, DWORD *reclen, unsigned char **plain, DWORD *plainlen);
/* the names in the server's request, as SecPkgContext_IssuerListInfoEx has them: its size, or
 * (out: that much room) written with addresses for a copy that will lie at <at> */
DWORD tls_issuers(tls *t, BYTE *out, const BYTE *at);
void tls_info(tls *t, SecPkgContext_ConnectionInfo *ci);
void tls_cipher(tls *t, SecPkgContext_CipherInfo *ci);
#endif
