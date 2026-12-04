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
#endif
