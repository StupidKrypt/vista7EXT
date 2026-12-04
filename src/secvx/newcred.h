/* newcred.h - what Windows 10's SChannel has and older headers lack (Microsoft
 * Learn: SCH_CREDENTIALS, TLS_PARAMETERS, SecPkgContext_ApplicationProtocol) */
#ifndef SECVX_NEWCRED_H
#define SECVX_NEWCRED_H
/* TLS_PARAMETERS */
typedef struct { DWORD alpns; void *alpn; DWORD disabled, cryptos; void *crypto; DWORD flags; } new_tls;
/* SCH_CREDENTIALS, dwVersion 5 (Windows 10 1809) */
typedef struct { DWORD version, format, creds; PCCERT_CONTEXT *cred; HCERTSTORE roots; DWORD mappers; void *mapper; DWORD life, flags, tlss; new_tls *tls; } new_cred;
/* SecPkgContext_ApplicationProtocol: all 0 is "none agreed on" */
typedef struct { DWORD status, extension; BYTE size, id[255]; } alpn_answer;

/* the names a program can ask for SChannel by (name: CHARs or WCHARs) */
static BOOL is_schannel(const void *name, BOOL wide)
{
    static const char *const names[] = { UNISP_NAME_A, "Schannel", TLS1SP_NAME_A, SSL3SP_NAME_A };
    int k, i;
    for (k = 0; name && k < 4; k++)
        for (i = 0; ; i++) {
            unsigned c = wide ? ((const WCHAR *)name)[i] : ((const unsigned char *)name)[i], w = (unsigned char)names[k][i];
            if (c >= 'A' && c <= 'Z') c += 32;
            if (w >= 'A' && w <= 'Z') w += 32;
            if (c != w) break;
            if (!c) return TRUE;
        }
    return FALSE;
}
#endif
