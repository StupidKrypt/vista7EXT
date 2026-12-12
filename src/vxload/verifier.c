/* verifier.c - keeping Windows' own verifier out of the way.
 *
 * Windows loads its standard verifier provider, verifier.dll, before this
 * one. Even with every check off (VerifierFlags 0x80000000, which is
 * set when the program is registered) it hooks some hundred functions - heap, critical sections, waits,
 * TLS, files, registry - and turns on the debug "page heap" for every heap.
 * Measured on Windows 7: HeapAlloc+HeapFree 21 ns -> 770 ns, a critical
 * section 3 -> 17 ns, process start 2 -> 17 ms.
 *
 * When the verifier is on only for VistaExt, both are undone here, before
 * Windows applies them: verifier.dll's hook lists are emptied, and the page
 * heap flag it added to the process's global flags is taken away again.
 * Nothing is changed unless verifier.dll's provider descriptor is found and
 * looks exactly as expected, and nothing if someone chose real verifier
 * checks or page heap for this program. VX_KEEP_VERIFIER=1 turns this off. */
#include "vxload_int.h"
#include "verifier.h"

static vrf_thunk g_no_thunks[1];

#define FLG_HEAP_PAGE_ALLOCS 0x02000000
#define VX_VERIFIER_FLAGS    0x80000000

static BOOL inside(const void *p, const BYTE *base, SIZE_T size)
{
    return (const BYTE *)p >= base && (const BYTE *)p < base + size;
}

#if VX_OS >= 601
static void ifeo_subkey(const WCHAR *p, SIZE_T len, WCHAR *out /* 20 */)
{
    static const WCHAR hex[] = L"0123456789abcdef";
    ULONGLONG h = 14695981039346656037ULL;
    SIZE_T i;
    for (i = 0; i < len; i++) {
        WCHAR c = vx_low(p[i]);
        h ^= (ULONGLONG)(c & 0xFF);
        h *= 1099511628211ULL;
        h ^= (ULONGLONG)(c >> 8);
        h *= 1099511628211ULL;
    }
    out[0] = 'v'; out[1] = 'x'; out[2] = '_';
    for (i = 0; i < 16; i++) out[3 + i] = hex[(h >> ((15 - i) * 4)) & 15];
    out[19] = 0;
}
#endif

/* this program's GlobalFlag as set in its Image File Execution Options */
static BOOL ifeo_globalflag(ULONG *out)
{
    static const WCHAR pre[] = L"\\Registry\\Machine\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\";
    static WCHAR path[440];
    const UNICODE_STRING *img = &NtCurrentTeb()->Peb->ProcessParameters->ImagePathName;
    SIZE_T n = 0, i, e = img->Length / sizeof(WCHAR), b = e;
    union { KEY_VALUE_PARTIAL_INFORMATION i; BYTE b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 64]; } v;
    UNICODE_STRING name;
    HANDLE k;
    ULONG got, x = 0;
    BOOL ok;
    while (b && img->Buffer[b - 1] != '\\') b--;
    if (e - b > 120) return FALSE;
    for (i = 0; pre[i]; i++) path[n++] = pre[i];
    for (i = b; i < e; i++) path[n++] = img->Buffer[i];
    path[n] = 0;
    if (!(k = key_open(path))) return FALSE;
#if VX_OS >= 601
    {
        ULONG uf = 0;
        if (key_dword(k, L"UseFilter", &uf) && uf) {
            WCHAR sub[20];
            HANDLE sk;
            SIZE_T pre_n = vx_nt_prefix(img->Buffer, e);
            ifeo_subkey(g_exe_len ? g_exe_path : img->Buffer + pre_n, g_exe_len ? g_exe_len : e - pre_n, sub);
            path[n] = '\\';
            for (i = 0; i < 20; i++) path[n + 1 + i] = sub[i];
            if ((sk = key_open(path))) { NtClose(k); k = sk; }
        }
    }
#endif
    ok = key_dword(k, L"GlobalFlag", out);
    ustr(&name, L"GlobalFlag", 10);
    if (!ok && NtQueryValueKey(k, &name, KeyValuePartialInformation, &v, sizeof(v), &got) >= 0 && v.i.Type == REG_SZ) {
        const WCHAR *s = (const WCHAR *)v.i.Data;             /* gflags may write "0x02000100" */
        SIZE_T len = v.i.DataLength / sizeof(WCHAR);
        ok = TRUE;
        for (i = len > 2 && s[0] == '0' && vx_low(s[1]) == 'x' ? 2 : 0; ok && i < len && s[i]; i++) {
            WCHAR c = vx_low(s[i]);
            if (c >= '0' && c <= '9') x = x * 16 + (c - '0');
            else if (c >= 'a' && c <= 'f') x = x * 16 + (c - 'a' + 10);
            else ok = FALSE;
        }
        *out = x;
    }
    NtClose(k);
    return ok;
}

void quiet_verifier(void)
{
    LDR_DATA_TABLE_ENTRY *v = find_module(L"verifier.dll"), *nt = find_module(L"ntdll.dll");
    const BYTE *vb, *nb;
    SIZE_T vsize, nsize;
    IMAGE_NT_HEADERS *nh;
    IMAGE_SECTION_HEADER *sec;
    vrf_provider *desc = NULL;
    WORD i;
    ULONG gf;
    if (!v || !nt || env_set(L"VX_KEEP_VERIFIER")) return;
    vb = v->DllBase; nb = nt->DllBase;
    if (!(nh = RtlImageNtHeader((HMODULE)vb)) || !RtlImageNtHeader((HMODULE)nb)) return;
    vsize = nh->OptionalHeader.SizeOfImage;
    nsize = RtlImageNtHeader((HMODULE)nb)->OptionalHeader.SizeOfImage;
    /* the descriptor verifier.dll handed to Windows: in one of its writable
     * sections, with its own hook list and callbacks, and the fields Windows
     * fills in afterwards already filled in (a stack trace function in ntdll) */
    sec = IMAGE_FIRST_SECTION(nh);
    for (i = 0; i < nh->FileHeader.NumberOfSections && !desc; i++, sec++) {
        const BYTE *p = vb + sec->VirtualAddress, *end = p + sec->Misc.VirtualSize;
        if (!(sec->Characteristics & IMAGE_SCN_MEM_WRITE)) continue;
        for (; p + sizeof(vrf_provider) <= end; p += sizeof(void *)) {
            const vrf_provider *d = (const vrf_provider *)p;
            if (d->Length == sizeof(vrf_provider) && inside(d->ProviderDlls, vb, vsize) &&
                inside(d->ProviderDllLoadCallback, vb, vsize) && inside(d->RtlpGetStackTraceAddress, nb, nsize) &&
                d->VerifierImage) {
                if (desc) return;                    /* two candidates: not sure, leave it */
                desc = (vrf_provider *)d;
            }
        }
    }
    if (!desc) { trace("verifier.dll: descriptor not found, left as it is", NULL, NULL); return; }
    if (desc->VerifierFlags != VX_VERIFIER_FLAGS) {
        trace("verifier.dll: verifier checks chosen for this program, left as they are", NULL, NULL);
        return;
    }
    /* empty every hook list (verifier.dll's own code only reaches the old
     * functions through hooks that are now never installed) */
    {
        vrf_dll *dl = desc->ProviderDlls;
        SIZE_T k;
        for (k = 0; k < 64 && inside(dl, vb, vsize) && dl->name; k++, dl++) {
            if (!inside(dl->name, vb, vsize)) return;
            dl->thunks = g_no_thunks;
        }
        trace("verifier.dll: hooks switched off", NULL, NULL);
    }
    /* page heap: only if it was not asked for */
    if ((NtCurrentTeb()->Peb->NtGlobalFlag & FLG_HEAP_PAGE_ALLOCS) && ifeo_globalflag(&gf) && !(gf & FLG_HEAP_PAGE_ALLOCS)) {
        NtCurrentTeb()->Peb->NtGlobalFlag &= ~FLG_HEAP_PAGE_ALLOCS;
        trace("verifier.dll: page heap switched off", NULL, NULL);
    }
}
