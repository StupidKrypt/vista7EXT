/* olevx_int.h - shared by olevx's files: what CoCreateInstance (wmi.c) asks
 * about a class, and does with an object it has just made */
#ifndef OLEVX_INT_H
#define OLEVX_INT_H
#if VX_OS < 601
void link_made(REFCLSID clsid, IUnknown *link);              /* shelllink.c: a shortcut */
void options_made(REFCLSID clsid, IUnknown *obj);            /* globalopt.c: COM's own settings */
BOOL link_class(REFCLSID clsid);                             /* is it that class? */
BOOL taskbar_class(REFCLSID clsid);
/* taskbar.c: Windows 7's ITaskbarList3 and 4; TRUE: this was about the taskbar, *hr is the answer */
BOOL taskbar_made(REFCLSID clsid, IUnknown *outer, DWORD ctx, REFIID iid, void **out, HRESULT *hr);
/* one entry of a function table, which is in read-only memory; *was: the old one */
BOOL point_at(void *const *slot, void *to, void *volatile *was);
#endif
#if VX_OS < 602
/* newclass.c: the older class that answers for one of Windows 8's, after Windows'
 * answer hr; NULL: none does */
const CLSID *older_class(REFCLSID clsid, HRESULT hr);
BOOL dmanip_class(REFCLSID clsid, HRESULT hr);
BOOL dmanip_made(REFCLSID clsid, IUnknown *outer, REFIID iid, void **out, HRESULT *hr);      /* dmanip.c: Direct Manipulation */
#endif
#endif
