/* crashcodes.h - what a program's exit code says, in plain words: the crash
 * window (vxwatch.exe) and the automatic error reports (vxauto) use the same
 * list. Microsoft Learn: "NTSTATUS Values" ([MS-ERREF] 2.3.1). */
#ifndef VX_CRASHCODES_H
#define VX_CRASHCODES_H
#include "vx.h"

static const WCHAR *crash_words(DWORD c)
{
    switch (c) {
    case 0xC0000005: return L"memory access violation (it used memory it should not have)";
    case 0xC0000006: return L"a file it was reading could not be read (a disk or network problem)";
    case 0x80000003: return L"it stopped itself on purpose (a check inside it failed)";
    case 0xC000001D: return L"it stopped itself, or needs a newer processor (illegal instruction)";
    case 0xC0000409: return L"it stopped itself (security check or \"fail fast\")";
    case 0xC0000602: return L"it stopped itself (\"fail fast\")";
    case 0xC0000374: return L"its memory got damaged (heap corruption)";
    case 0xC00000FD: return L"stack overflow";
    case 0xC0000094: return L"division by zero";
    case 0xC0000096: return L"privileged instruction";
    case 0xC0000417: return L"the C runtime found an invalid parameter";
    case 0xC000041D: return L"an error inside one of its windows that nothing caught";
    case 0xC0000135: return L"a DLL it needs is missing";
    case 0xC0000139: return L"a function it needs is missing from Windows (entry point not found)";
    case 0xC000007B: return L"a DLL of the wrong kind (32/64-bit) or a damaged file";
    case 0xC0000142: return L"a DLL it needs could not start";
    case 0xC06D007E: return L"a DLL it loads while running is missing";
    case 0xC06D007F: return L"a function it loads while running is missing from Windows";
    case 0xE06D7363: return L"an error inside it that nothing caught (C++ exception)";
    case 0xE0434352:
    case 0xE0434F4D: return L"an error inside it that nothing caught (.NET exception)";
    }
    return NULL;
}

/* did it end with a crash? Windows' own error values start with C; a small
 * negative number (-1 and the like) is the program's own exit code */
static BOOL crash_code(DWORD c)
{
    return crash_words(c) != NULL || (c >= 0xC0000000 && c < 0xFFFF0000 && c != 0xC000013A /* Ctrl+C */);
}

/* A program that stops itself with "fail fast" (int 29h: the C runtime, Rust)
 * ends with 0xC0000409 on Windows 8 and later. Vista and 7 do not know the
 * instruction and call it an access violation; kernelvx tells the two apart
 * (watch.c) and notes the newer code. noted: what it noted last. */
static DWORD crash_really(DWORD c, DWORD noted)
{
    return c == 0xC0000005 && noted == 0xC0000409 ? noted : c;
}

/* it did not even start: a DLL or a function it loads at start is the matter */
static BOOL crash_at_start(DWORD c)
{
    return c == 0xC0000135 || c == 0xC0000139 || c == 0xC000007B || c == 0xC0000142;
}
#endif
