/* sspicli8.inc - the functions of sspicli.dll (secur32.dll forwards to it)
 * that vxload points at secvx.dll in the Windows 8 build: name, result,
 * parameters, arguments. Vista's list (Windows 8's sspicli has all of them)
 * and SetContextAttributes, which Windows 8's WinINet calls on each TLS
 * connection (SECPKG_ATTR_UI_INFO and SECPKG_ATTR_EARLY_START, read from its
 * code): on 8.0 secvx.dll makes the outgoing TLS connections itself, as on
 * Vista, and its connections must not reach Windows. Used by vxload's tls.c
 * and secvx.c. */
#include "secur32.inc"
SEC_FN(SetContextAttributesA, SECURITY_STATUS, (PCtxtHandle a, ULONG b, PVOID c, ULONG d), (a, b, c, d))
SEC_FN(SetContextAttributesW, SECURITY_STATUS, (PCtxtHandle a, ULONG b, PVOID c, ULONG d), (a, b, c, d))
