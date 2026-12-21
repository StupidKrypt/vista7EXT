__declspec(dllexport) int __stdcall priv_fn(void) { return 0; }
int __stdcall DllMainCRTStartup(void *h, unsigned long r, void *p) { return 1; }
