/* olevx_int.h - shared by olevx's files: objects CoCreateInstance (wmi.c) has
 * just made, on Vista */
#ifndef OLEVX_INT_H
#define OLEVX_INT_H
#if VX_OS < 601
void link_made(REFCLSID clsid, IUnknown *link);              /* shelllink.c: a shortcut */
void options_made(REFCLSID clsid, IUnknown *obj);            /* globalopt.c: COM's own settings */
/* taskbar.c: Windows 7's ITaskbarList3 and 4; TRUE: this was about the taskbar, *hr is the answer */
BOOL taskbar_made(REFCLSID clsid, IUnknown *outer, DWORD ctx, REFIID iid, void **out, HRESULT *hr);
/* one entry of a function table, which is in read-only memory; *was: the old one */
BOOL point_at(void *const *slot, void *to, void *volatile *was);
#endif
#endif
