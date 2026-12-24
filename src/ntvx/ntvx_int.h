/* shared by the files of ntvx.dll */
#ifndef NTVX_INT_H
#define NTVX_INT_H
#include "../common/vx.h"
#include <winternl.h>

#define NTDLL L"ntdll.dll"

#define ST_ACCESS_VIOLATION     ((NTSTATUS)0xC0000005L)
#define ST_INVALID_INFO_CLASS   ((NTSTATUS)0xC0000003L)
#define ST_INFO_LENGTH_MISMATCH ((NTSTATUS)0xC0000004L)
#define ST_INVALID_HANDLE       ((NTSTATUS)0xC0000008L)
#define ST_INVALID_PARAMETER    ((NTSTATUS)0xC000000DL)
#define ST_NOT_IMPLEMENTED      ((NTSTATUS)0xC0000002L)
#define ST_NOT_SUPPORTED        ((NTSTATUS)0xC00000BBL)
/* STATUS_INVALID_PARAMETER_1 to _12: which one was wrong */
#define ST_INVALID_PARAMETER_N(n) ((NTSTATUS)(0xC00000EEL + (n)))

/* a function of kernelvx's (or, where that only passes it on, of Windows') */
FARPROC ntvx_kernel(const char *name);
/* the status for a last error; the thread's last status when it is the one behind it */
NTSTATUS ntvx_status(DWORD err);
#endif
