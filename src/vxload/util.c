/* util.c - small helpers (no C runtime, no kernel32): text, traces, paths, modules. */
#include "vxload_int.h"

/* ---- text ------------------------------------------------------------------- */
char lc(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

BOOL ieq(const char *a, const char *b)
{
    while (*a && lc(*a) == lc(*b)) a++, b++;
    return !*a && !*b;
}

BOOL seq(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

SIZE_T slen(const char *s) { SIZE_T n = 0; while (s[n]) n++; return n; }
SIZE_T wlen(const WCHAR *s) { SIZE_T n = 0; while (s[n]) n++; return n; }

BOOL ueq(const UNICODE_STRING *u, const WCHAR *w)
{
    SIZE_T n = u->Length / sizeof(WCHAR), i;
    for (i = 0; i < n && w[i]; i++) if (vx_low(u->Buffer[i]) != vx_low(w[i])) return FALSE;
    return i == n && !w[i];
}

void ustr(UNICODE_STRING *u, const WCHAR *s, SIZE_T n)
{
    u->Buffer = (PWSTR)s;
    u->Length = u->MaximumLength = (USHORT)(n * sizeof(WCHAR));
}

/* ---- traces (VX_TRACE) -------------------------------------------------------- */
BOOL g_trace;

/* debug output the way OutputDebugString sends it (DbgPrint is filtered out
 * by default); only with a debugger attached, which handles the exception */
void trace(const char *what, const char *a, const char *b)
{
    char m[300];
    SIZE_T n = 0;
    const char *parts[6] = { "vx: vxload ", what, a ? " " : "", a ? a : "", b ? " -> " : "", b ? b : "" };
    EXCEPTION_RECORD er;
    int i;
    if (!g_trace || !NtCurrentTeb()->Peb->BeingDebugged) return;
    for (i = 0; i < 6; i++) { const char *p = parts[i]; while (*p && n < sizeof(m) - 2) m[n++] = *p++; }
    m[n++] = '\n';
    m[n] = 0;
    for (i = 0; i < (int)sizeof(er); i++) ((BYTE *)&er)[i] = 0;
    er.ExceptionCode = 0x40010006;               /* DBG_PRINTEXCEPTION_C */
    er.NumberParameters = 2;
    er.ExceptionInformation[0] = n + 1;
    er.ExceptionInformation[1] = (ULONG_PTR)m;
    RtlRaiseException(&er);
}

void trace_hex(const char *what, ULONG v)
{
    char b[12];
    int i;
    b[0] = '0'; b[1] = 'x';
    for (i = 0; i < 8; i++) b[2 + i] = "0123456789abcdef"[(v >> ((7 - i) * 4)) & 15];
    b[10] = 0;
    trace(what, b, NULL);
}

void trace_w(const char *what, const WCHAR *w, SIZE_T n)
{
    char b[260];
    SIZE_T i;
    for (i = 0; i < n && i < 259; i++) b[i] = w[i] < 128 ? (char)w[i] : '?';
    b[i] = 0;
    trace(what, b, NULL);
}

/* ---- the process ----------------------------------------------------------------- */
BOOL env_set(const WCHAR *name)
{
    const WCHAR *e = (const WCHAR *)NtCurrentTeb()->Peb->ProcessParameters->Environment;
    SIZE_T n = wlen(name);
    while (e && *e) {
        SIZE_T i = 0;
        while (i < n && vx_low(e[i]) == vx_low(name[i])) i++;
        if (i == n && e[i] == '=') return TRUE;
        while (*e) e++;
        e++;
    }
    return FALSE;
}

/* Write into a read-only or copy-on-write page of a loaded image, then
 * restore original page protection and flush the instruction cache. */
void poke(void *dst, const void *src, SIZE_T n)
{
    static RTL_SRWLOCK lock = RTL_SRWLOCK_INIT;
    void *p = dst;
    SIZE_T sz = n;
    ULONG old;
    SIZE_T i;
    if (!n) return;
    RtlAcquireSRWLockExclusive(&lock);
    /* Try RWX first (code may execute concurrently on another thread); fall
     * back to RW when ACG blocks RWX page transitions on data/IAT pages. */
    if (NtProtectVirtualMemory(NtCurrentProcess(), &p, &sz, PAGE_EXECUTE_READWRITE, &old) < 0) {
        p = dst; sz = n;
        if (NtProtectVirtualMemory(NtCurrentProcess(), &p, &sz, PAGE_READWRITE, &old) < 0) {
            RtlReleaseSRWLockExclusive(&lock);
            return;
        }
    }
    if (n == 8 && !((ULONG_PTR)dst & 7))
        *(volatile ULONGLONG *)dst = *(const ULONGLONG *)src;
    else if (n == 4 && !((ULONG_PTR)dst & 3))
        *(volatile ULONG *)dst = *(const ULONG *)src;
    else
        for (i = 0; i < n; i++) ((volatile BYTE *)dst)[i] = ((const BYTE *)src)[i];
    p = dst; sz = n;
    NtProtectVirtualMemory(NtCurrentProcess(), &p, &sz, old, &old);
    NtFlushInstructionCache(NtCurrentProcess(), dst, n);
    RtlReleaseSRWLockExclusive(&lock);
}

LDR_DATA_TABLE_ENTRY *find_module(const WCHAR *name)
{
    LIST_ENTRY *head = &NtCurrentTeb()->Peb->LdrData->InMemoryOrderModuleList, *e;
    for (e = head->Flink; e && e != head; e = e->Flink) {
        LDR_DATA_TABLE_ENTRY *m = CONTAINING_RECORD(e, LDR_DATA_TABLE_ENTRY, InMemoryOrderLinks);
        if (is_file(&m->FullDllName, name)) return m;
    }
    return NULL;
}

IMAGE_DATA_DIRECTORY *directories(BYTE *base)
{
    IMAGE_NT_HEADERS *nh = RtlImageNtHeader((HMODULE)base);
    if (!nh) return NULL;
    return nh->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC ? ((IMAGE_NT_HEADERS64 *)nh)->OptionalHeader.DataDirectory
                                                                     : ((IMAGE_NT_HEADERS32 *)nh)->OptionalHeader.DataDirectory;
}

/* ---- files and keys ---------------------------------------------------------------- */
BOOL is_file(const UNICODE_STRING *full, const WCHAR *name)
{
    SIZE_T n = full ? full->Length / sizeof(WCHAR) : 0, m = wlen(name), i;
    if (n < m || (n > m && full->Buffer[n - m - 1] != '\\')) return FALSE;
    for (i = 0; i < m; i++) if (vx_low(full->Buffer[n - m + i]) != name[i]) return FALSE;
    return TRUE;
}

BOOL in_windows(const UNICODE_STRING *full)
{
    return !full || !full->Length || vx_in_windows(full->Buffer, full->Length / sizeof(WCHAR));
}

HANDLE key_open(const WCHAR *path)
{
    UNICODE_STRING us;
    OBJECT_ATTRIBUTES oa;
    HANDLE k;
    ustr(&us, path, wlen(path));
    InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
    return NtOpenKey(&k, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &oa) < 0 ? NULL : k;
}

BOOL key_dword(HANDLE k, const WCHAR *name, ULONG *v)
{
    union { KEY_VALUE_PARTIAL_INFORMATION i; BYTE b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8]; } u;
    UNICODE_STRING us;
    ULONG got;
    ustr(&us, name, wlen(name));
    if (NtQueryValueKey(k, &us, KeyValuePartialInformation, &u, sizeof(u), &got) < 0 || u.i.Type != REG_DWORD ||
        u.i.DataLength != sizeof(*v)) return FALSE;
    *v = *(ULONG *)u.i.Data;
    return TRUE;
}

/* a function of one of VistaExt's DLLs, loaded for it (not from a DLL
 * notification: the loader is asked) */
void *own_function(const WCHAR *dll, const char *name)
{
    WCHAR full[MAX_PATH];
    const WCHAR *root = VX_KUSER_SYSTEM_ROOT;
    SIZE_T i = 0, j;
    const WCHAR *sub = L"\\System32\\";
    UNICODE_STRING us;
    ANSI_STRING fn;
    HMODULE h = NULL;
    void *p = NULL;
    /* Load our companion by full System32 path so SetDefaultDllDirectories or
     * a DLL planted in the application directory cannot break or hijack it. */
    while (root[i] && i < MAX_PATH - 48) { full[i] = root[i]; i++; }
    if (i && full[i - 1] == '\\') i--;
    for (j = 0; sub[j] && i < MAX_PATH - 32; j++) full[i++] = sub[j];
    for (j = 0; dll[j] && i + 1 < MAX_PATH; j++) full[i++] = dll[j];
    full[i] = 0;
    ustr(&us, full, i);
    fn.Buffer = (PCHAR)name;
    fn.Length = fn.MaximumLength = (USHORT)slen(name);
    if (LdrLoadDll(NULL, NULL, &us, &h) >= 0 && h && LdrGetProcedureAddress(h, &fn, 0, &p) >= 0)
        return p;
    /* Fallback to bare name only if full path failed (e.g. test setups). */
    ustr(&us, dll, wlen(dll));
    return LdrLoadDll(NULL, NULL, &us, &h) >= 0 && h && LdrGetProcedureAddress(h, &fn, 0, &p) >= 0 ? p : NULL;
}
