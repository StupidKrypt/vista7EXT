/* vtable.h - one entry of an object's method table. */
#ifndef VX_VTABLE_H
#define VX_VTABLE_H
/* The tables are in read-only memory. Some DLLs have them on pages with code (Vista's Direct2D, DirectWrite of 8),
 * which other threads may be running at this moment: such a page stays executable all the time.
 * FALSE: it cannot be written, and is as it was. */
static BOOL vx_table_entry(void *const *at, void *to)
{
    MEMORY_BASIC_INFORMATION mi;
    DWORD old;
    if (!VirtualQuery((const void *)at, &mi, sizeof(mi)) ||
        !VirtualProtect((void *)at, sizeof(*at), mi.Protect & 0xF0 ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE, &old)) return FALSE;
    InterlockedExchangePointer((void *volatile *)at, to);
    VirtualProtect((void *)at, sizeof(*at), old, &old);
    return TRUE;
}
#endif
