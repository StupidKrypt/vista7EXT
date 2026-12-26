/* appx.h - WinVerifyTrust for .msix and .appx packages (appx.c) */
BOOL appx_begin(WINTRUST_DATA *d);              /* TRUE: a package; Windows is told so in d */
void appx_end(WINTRUST_DATA *d, BOOL begun);
