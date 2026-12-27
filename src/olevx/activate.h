/* activate.h - activate.c: TRUE: clsid is ApplicationActivationManager, *out and *hr are filled */
BOOL activation_class(REFCLSID clsid);
BOOL activation_made(REFCLSID clsid, IUnknown *outer, DWORD ctx, REFIID iid, void **out, HRESULT *hr);
