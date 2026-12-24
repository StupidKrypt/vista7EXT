/* byname.h - functions of newer Windows that VistaExt gives a program only when it asks for
 * them by name (GetProcAddress): their DLLs have no companion. kernelvx answers
 * (modules.c), and the lists of what VistaExt lacks (vxpatch) must know them.
 *   X(dll, function) */
#ifndef VX_BYNAME_H
#define VX_BYNAME_H
#define VX_BY_NAME(X) \
    X("iphlpapi.dll", GetNetworkConnectivityHint) \
    X("iphlpapi.dll", GetNetworkConnectivityHintForInterface) \
    X("iphlpapi.dll", NotifyNetworkConnectivityHintChange) \
    X("iphlpapi.dll", GetCurrentThreadCompartmentId) \
    X("iphlpapi.dll", SetCurrentThreadCompartmentId) \
    X("crypt32.dll", CertIsWeakHash)
#endif
