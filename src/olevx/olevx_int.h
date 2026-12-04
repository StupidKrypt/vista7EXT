/* olevx_int.h - shared by olevx's files: objects CoCreateInstance (wmi.c) has
 * just made, on Vista */
#ifndef OLEVX_INT_H
#define OLEVX_INT_H
#if VX_OS < 601
void vx_link_made(REFCLSID clsid, IUnknown *link);              /* shelllink.c: a shortcut */
void vx_options_made(REFCLSID clsid, IUnknown *obj);            /* globalopt.c: COM's own settings */
/* one entry of a function table, which is in read-only memory; *was: the old one */
BOOL vx_point(void *const *slot, void *to, void *volatile *was);
#endif
#endif
