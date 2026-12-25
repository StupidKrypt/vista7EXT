/* wow64sel.h - a 32-bit thread's selectors, asked by a 64-bit program on Vista, which has
 * no call for it. Every 32-bit program has the same flat ones; fs points at the
 * thread's own block, 0x2000 behind the 64-bit one. As Windows 7, 8 and 8.1 answer. */
#ifndef VX_WOW64SEL_H
#define VX_WOW64SEL_H
LONG WINAPI NtQueryInformationThread(HANDLE, THREADINFOCLASS, PVOID, ULONG, PULONG);
static LONG wow64_selector(HANDLE thread, ULONG selector, ULONG entry[2])
{
    struct { LONG exit; BYTE *teb; ULONG_PTR pid, tid, affinity; LONG prio, base; } tb;   /* THREAD_BASIC_INFORMATION */
    ULONG teb;
    LONG st;
    switch (selector | 3) {                                             /* the lowest two bits are no part of the number */
    case 3:    entry[0] = 0; entry[1] = 0; return 0;
    case 0x23: entry[0] = 0xFFFF; entry[1] = 0x00CFFB00; return 0;      /* code */
    case 0x2B: entry[0] = 0xFFFF; entry[1] = 0x00CFF300; return 0;      /* data */
    case 0x53:                                                          /* fs */
        if ((st = NtQueryInformationThread(thread, (THREADINFOCLASS)0, &tb, sizeof(tb), NULL)) < 0) return st;
        teb = (ULONG)(ULONG_PTR)tb.teb + 0x2000;
        entry[0] = teb << 16 | 0x0FFF;
        entry[1] = (teb & 0xFF000000) | 0x0040F300 | (teb >> 16 & 0xFF);
        return 0;
    }
    return (LONG)0xC0000001L;                                           /* STATUS_UNSUCCESSFUL */
}
#endif
