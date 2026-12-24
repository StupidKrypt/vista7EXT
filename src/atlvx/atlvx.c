/* atlvx.dll - atlthunk.dll for Windows Vista, 7 and 8 (8.1 has one).
 *
 * A window procedure gets the window, a C++ object needs itself: ATL gives Windows a
 * few bytes of code (a "thunk") that put the object in place of the first parameter and
 * go on to the real procedure. atlthunk.dll makes them (atlthunk.h, Windows SDK).
 *
 * The code of a page is written once, before anybody has a thunk in it, and is only
 * run and read from then on: no memory is ever both writable and executable, so data
 * execution prevention may be on for the program. What changes, the procedure and the
 * parameter, lies in the page behind it, at the same place. */
#include "../common/vx.h"

typedef struct slot { void *arg, *proc; } slot;     /* free: arg is the next free one */
#define PAGE 4096
#define EACH 16                                     /* bytes of code, and of data on x64 */
#define COUNT (PAGE / EACH)

static SRWLOCK g_lock = SRWLOCK_INIT;
static slot *g_free;
static BYTE *g_block;                               /* 64 KB, the least Windows gives: used two pages at a time */
static DWORD g_used = 0x10000;

static void write_code(BYTE *c, slot *s)
{
#ifdef _WIN64
    c[0] = 0x48; c[1] = 0x8B; c[2] = 0x0D;          /* mov rcx, [rip + ...]  (arg) */
    *(LONG *)(c + 3) = (LONG)((BYTE *)&s->arg - (c + 7));
    c[7] = 0xFF; c[8] = 0x25;                       /* jmp [rip + ...]       (proc) */
    *(LONG *)(c + 9) = (LONG)((BYTE *)&s->proc - (c + 13));
#else
    c[0] = 0xA1; *(void **)(c + 1) = &s->arg;       /* mov eax, [arg] */
    *(DWORD *)(c + 5) = 0x04244489;                 /* mov [esp+4], eax */
    c[9] = 0xFF; c[10] = 0x25; *(void **)(c + 11) = &s->proc;       /* jmp [proc] */
#endif
}

static BOOL more(void)
{
    BYTE *c;
    DWORD i, old;
    if (g_used == 0x10000) {
        if (!(c = VirtualAlloc(NULL, 0x10000, MEM_RESERVE, PAGE_READWRITE))) return FALSE;
        g_block = c;
        g_used = 0;
    }
    c = g_block + g_used;
    if (!VirtualAlloc(c, 2 * PAGE, MEM_COMMIT, PAGE_READWRITE)) return FALSE;
    vx_memset(c, 0xCC, PAGE);
    for (i = 0; i < COUNT; i++) write_code(c + i * EACH, (slot *)(c + PAGE + i * EACH));
    if (!VirtualProtect(c, PAGE, PAGE_EXECUTE_READ, &old)) return FALSE;
    FlushInstructionCache(GetCurrentProcess(), c, PAGE);
    g_used += 2 * PAGE;
    for (i = COUNT; i--; ) { slot *s = (slot *)(c + PAGE + i * EACH); s->arg = g_free; g_free = s; }
    return TRUE;
}

VX_EXPORT PVOID WINAPI vx_AtlThunk_AllocateData(void)
{
    slot *s = NULL;
    VX_TRACE("AtlThunk_AllocateData");
    AcquireSRWLockExclusive(&g_lock);
    if (g_free || more()) { s = g_free; g_free = s->arg; s->arg = s->proc = NULL; }
    ReleaseSRWLockExclusive(&g_lock);
    if (!s) SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return s;
}

VX_EXPORT void WINAPI vx_AtlThunk_InitData(PVOID data, void *proc, SIZE_T first)
{
    slot *s = data;
    s->arg = (void *)first;
    s->proc = proc;
}

VX_EXPORT WNDPROC WINAPI vx_AtlThunk_DataToCode(PVOID data) { return (WNDPROC)((BYTE *)data - PAGE); }

VX_EXPORT void WINAPI vx_AtlThunk_FreeData(PVOID data)
{
    slot *s = data;
    if (!s) return;
    AcquireSRWLockExclusive(&g_lock);
    s->proc = NULL;
    s->arg = g_free;
    g_free = s;
    ReleaseSRWLockExclusive(&g_lock);
}
