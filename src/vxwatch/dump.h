/* dump.h - see dump.c */
#ifndef VX_DUMP_H
#define VX_DUMP_H
#include <windows.h>
int make_dump(HANDLE proc, DWORD pid, DWORD tid, ULONG_PTR ep, HANDLE dump, HANDLE text);
#endif
