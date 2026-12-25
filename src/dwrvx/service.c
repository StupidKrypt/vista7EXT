/* dwrvx - Windows' DirectWrite in a sandboxed process of Vista and 7.
 *
 * DirectWrite asks Windows' font cache service, and starts it when it does not
 * answer. In a closed sandbox it may not even ask which services there are:
 * OpenSCManagerW fails, and Vista's and 7's dwrite.dll throw for that, so the call
 * the program made fails: Chrome 158's pages had no letters on Vista. (Read from
 * dwrite.dll 7.0.6002 and 6.1.7601, 64-bit: any error of OpenSCManagerW is thrown,
 * but "access denied" from the OpenServiceW after it only means that there is no
 * service, and the fonts are read without it.) Chromium knows this and answers
 * for the service itself, but looks for the functions under Windows 8's name
 * (content/child/font_warmup_win.cc, PatchServiceManagerCalls).
 * So the refusal is told one call later. Nothing is opened that Windows refused. */
#include "dwrvx_int.h"

#if VX_OS < 602
static const char g_refused;                               /* its address: no handle of Windows' */
#define REFUSED ((SC_HANDLE)(void *)&g_refused)

static SC_HANDLE WINAPI open_manager(LPCWSTR machine, LPCWSTR db, DWORD access)
{
    SC_HANDLE h = OpenSCManagerW(machine, db, access);
    return h ? h : REFUSED;
}

static SC_HANDLE WINAPI open_service(SC_HANDLE m, LPCWSTR name, DWORD access)
{
    if (m != REFUSED) return OpenServiceW(m, name, access);
    SetLastError(ERROR_ACCESS_DENIED);
    return NULL;
}

static BOOL WINAPI close_handle(SC_HANDLE h) { return h == REFUSED ? TRUE : CloseServiceHandle(h); }

/* The service's port, where it runs already: some sandboxes let a process connect, and what
 * it asks then is refused and thrown. (Chromium answers the same here.) */
static LONG WINAPI connect_port(void *a, void *b, void *c, void *d, ULONG e, void *f, void *g, void *h, void *i, void *j, void *k)
{
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; (void)j; (void)k;
    return (LONG)0xC0000022;                                                 /* STATUS_ACCESS_DENIED */
}

static BOOL same(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

/* only this process's copy of dwrite.dll's table of functions is changed */
void dwr_without_service(void)
{
    static const struct { const char *name; void *to; } g[] = {
        { "OpenSCManagerW", (void *)open_manager }, { "OpenServiceW", (void *)open_service }, { "CloseServiceHandle", (void *)close_handle },
        { "NtAlpcConnectPort", (void *)connect_port },
    };
    static volatile LONG done;
    HANDLE t = NULL;
    BYTE *base;
    IMAGE_NT_HEADERS *nh;
    IMAGE_IMPORT_DESCRIPTOR *d;
    BOOL boxed;
    unsigned i;
    if (InterlockedExchange(&done, 1)) return;
    boxed = !OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t) || IsTokenRestricted(t);     /* as kernelvx's in_sandbox */
    if (t) CloseHandle(t);
    if (!boxed || !(base = (BYTE *)GetModuleHandleW(L"dwrite.dll"))) return;
    nh = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    if (!nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress) return;
    d = (IMAGE_IMPORT_DESCRIPTOR *)(base + nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; d->Name; d++) {
        IMAGE_THUNK_DATA *n = (IMAGE_THUNK_DATA *)(base + d->OriginalFirstThunk), *f = (IMAGE_THUNK_DATA *)(base + d->FirstThunk);
        if (!d->OriginalFirstThunk) continue;
        for (; n->u1.AddressOfData; n++, f++) {
            if (IMAGE_SNAP_BY_ORDINAL(n->u1.Ordinal)) continue;
            for (i = 0; i < sizeof(g) / sizeof(g[0]); i++) {
                DWORD old;
                if (!same((const char *)((IMAGE_IMPORT_BY_NAME *)(base + n->u1.AddressOfData))->Name, g[i].name) ||
                    !VirtualProtect(f, sizeof(*f), PAGE_READWRITE, &old)) continue;
                f->u1.Function = (ULONG_PTR)g[i].to;
                VirtualProtect(f, sizeof(*f), old, &old);
            }
        }
    }
    VX_TRACE("DirectWrite in a sandbox: goes on without the font cache service");
}
#endif
