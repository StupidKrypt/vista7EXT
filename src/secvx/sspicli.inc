/* sspicli.inc - the functions of sspicli.dll (secur32.dll forwards to it) that
 * vxload points at secvx.dll on Windows 7 and 8: name, result, parameters,
 * arguments. Used by vxload.c (the way there) and newcred.c (what they do). */
SEC_FN(AcquireCredentialsHandleA, SECURITY_STATUS, (LPSTR a, LPSTR b, ULONG c, PVOID d, PVOID e, SEC_GET_KEY_FN f, PVOID g, PCredHandle h, PTimeStamp i), (a, b, c, d, e, f, g, h, i))
SEC_FN(AcquireCredentialsHandleW, SECURITY_STATUS, (LPWSTR a, LPWSTR b, ULONG c, PVOID d, PVOID e, SEC_GET_KEY_FN f, PVOID g, PCredHandle h, PTimeStamp i), (a, b, c, d, e, f, g, h, i))
SEC_FN(InitializeSecurityContextA, SECURITY_STATUS, (PCredHandle a, PCtxtHandle b, LPSTR c, ULONG d, ULONG e, ULONG f, PSecBufferDesc g, ULONG h, PCtxtHandle i, PSecBufferDesc j, ULONG *k, PTimeStamp l), (a, b, c, d, e, f, g, h, i, j, k, l))
SEC_FN(InitializeSecurityContextW, SECURITY_STATUS, (PCredHandle a, PCtxtHandle b, LPWSTR c, ULONG d, ULONG e, ULONG f, PSecBufferDesc g, ULONG h, PCtxtHandle i, PSecBufferDesc j, ULONG *k, PTimeStamp l), (a, b, c, d, e, f, g, h, i, j, k, l))
SEC_FN(QueryContextAttributesA, SECURITY_STATUS, (PCtxtHandle a, ULONG b, PVOID c), (a, b, c))
SEC_FN(QueryContextAttributesW, SECURITY_STATUS, (PCtxtHandle a, ULONG b, PVOID c), (a, b, c))
SEC_FN(InitSecurityInterfaceA, PSecurityFunctionTableA, (void), ())
SEC_FN(InitSecurityInterfaceW, PSecurityFunctionTableW, (void), ())
