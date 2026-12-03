/* calls every PathCch* function of one implementation with every case; each result goes to emit() */
typedef HRESULT (WINAPI *canon_t)(PWSTR, SIZE_T, PCWSTR, ULONG);
typedef HRESULT (WINAPI *canon0_t)(PWSTR, SIZE_T, PCWSTR);
typedef HRESULT (WINAPI *comb_t)(PWSTR, SIZE_T, PCWSTR, PCWSTR, ULONG);
typedef HRESULT (WINAPI *two_t)(PWSTR, SIZE_T);
typedef HRESULT (WINAPI *ext_t)(PWSTR, SIZE_T, PCWSTR);
typedef HRESULT (WINAPI *fext_t)(PCWSTR, SIZE_T, PCWSTR *);
typedef HRESULT (WINAPI *bsex_t)(PWSTR, SIZE_T, PWSTR *, SIZE_T *);
typedef HRESULT (WINAPI *skip_t)(PCWSTR, PCWSTR *);
typedef BOOL (WINAPI *root_t)(PCWSTR);
typedef BOOL (WINAPI *unc_t)(PCWSTR, PCWSTR *);
typedef HRESULT (WINAPI *alc_t)(PCWSTR, ULONG, PWSTR *);
typedef HRESULT (WINAPI *alb_t)(PCWSTR, PCWSTR, ULONG, PWSTR *);
static FARPROC get(const char *name);
static void emit(const char *fn, ULONG extra, const WCHAR *a, const WCHAR *b, HRESULT hr, const WCHAR *res, LONG num);

#define BIG 700
static void copy(WCHAR *d, const WCHAR *s) { while ((*d++ = *s++)) ; }
static SIZE_T len(const WCHAR *s) { SIZE_T n = 0; while (s[n]) n++; return n; }

static void run_all(void)
{
    static WCHAR b[40000], longs[4][600];
    static const char *const two[] = { "PathCchRemoveFileSpec", "PathCchRemoveBackslash", "PathCchRemoveExtension", "PathCchStripToRoot", "PathCchStripPrefix", "PathCchAddBackslash" };
    static const WCHAR *const heads[] = { L"C:\\", L"\\\\srv\\sh\\", L"\\\\?\\C:\\", L"a\\" };
    unsigned i, j, f;
    const WCHAR *all[COUNT(PATHS) + 4];
    canon_t can = (canon_t)get("PathCchCanonicalizeEx");
    comb_t com = (comb_t)get("PathCchCombineEx");
    canon_t app = (canon_t)get("PathCchAppendEx");
    for (i = 0; i < COUNT(PATHS); i++) all[i] = PATHS[i];
    for (i = 0; i < 4; i++) {                          /* longer than MAX_PATH, in parts of 99 */
        WCHAR *p = longs[i];
        copy(p, heads[i]);
        for (j = 0; j < 3; j++) { WCHAR *q = p + len(p); for (f = 0; f < 99; f++) *q++ = 'l'; *q++ = j < 2 ? '\\' : 0; *q = 0; }
        all[COUNT(PATHS) + i] = p;
    }
    for (i = 0; i < COUNT(all); i++) {
        const WCHAR *in = all[i];
        for (f = 0; f < COUNT(FLAGS); f++) {
            PWSTR al = NULL;
            HRESULT hr;
            b[0] = 0; hr = can(b, BIG, in, FLAGS[f]); emit("CanonicalizeEx", FLAGS[f], in, NULL, hr, b, 0);
            hr = ((alc_t)get("PathAllocCanonicalize"))(in, FLAGS[f], &al); emit("AllocCanonicalize", FLAGS[f], in, NULL, hr, al ? al : L"(none)", 0);
            if (al) LocalFree(al);
            for (j = 0; j < COUNT(MORE); j++) {
                b[0] = 0; hr = com(b, BIG, in, MORE[j], FLAGS[f]); emit("CombineEx", FLAGS[f], in, MORE[j], hr, b, 0);
                copy(b, in); hr = app(b, BIG, MORE[j], FLAGS[f]); emit("AppendEx", FLAGS[f], in, MORE[j], hr, b, 0);
                al = NULL; hr = ((alb_t)get("PathAllocCombine"))(in, MORE[j], FLAGS[f], &al); emit("AllocCombine", FLAGS[f], in, MORE[j], hr, al ? al : L"(none)", 0);
                if (al) LocalFree(al);
            }
        }
        {   /* too small a buffer: exactly enough, and one less */
            HRESULT hr;
            SIZE_T n;
            b[0] = 0; hr = can(b, BIG, in, 0); n = len(b);
            if (hr >= 0 && n) {
                b[0] = 'z'; b[1] = 0; hr = can(b, n + 1, in, 0); emit("Canonicalize-fits", 0, in, NULL, hr, b, 0);
                b[0] = 'z'; b[1] = 0; hr = can(b, n, in, 0); emit("Canonicalize-small", 0, in, NULL, hr, hr < 0 ? L"" : b, 0);
            }
            copy(b, in); hr = ((two_t)get("PathCchAddBackslash"))(b, len(in) + 1); emit("AddBackslash-small", 0, in, NULL, hr, b, 0);
            copy(b, in); hr = ((ext_t)get("PathCchAddExtension"))(b, len(in) + 2, L".q"); emit("AddExtension-small", 0, in, NULL, hr, b, 0);
            copy(b, in); hr = ((ext_t)get("PathCchRenameExtension"))(b, len(in) + 1, L".qqqq"); emit("RenameExtension-small", 0, in, NULL, hr, b, 0);
            copy(b, in); hr = app(b, len(in) + 2, L"xx", 0); emit("Append-small", 0, in, NULL, hr, hr < 0 ? L"" : b, 0);
        }
        for (j = 0; j < COUNT(two); j++) {
            HRESULT hr;
            copy(b, in); hr = ((two_t)get(two[j]))(b, BIG); emit(two[j] + 7, 0, in, NULL, hr, b, 0);
        }
        for (j = 0; j < 2; j++) {
            PWSTR e = NULL;
            SIZE_T rem = 0;
            HRESULT hr;
            copy(b, in); hr = ((bsex_t)get(j ? "PathCchAddBackslashEx" : "PathCchRemoveBackslashEx"))(b, BIG, &e, &rem);
            emit(j ? "AddBackslashEx" : "RemoveBackslashEx", (ULONG)(BIG - rem), in, NULL, hr, b, e ? (LONG)(e - b) : -1);
        }
        for (j = 0; j < COUNT(EXTS); j++) {
            HRESULT hr;
            copy(b, in); hr = ((ext_t)get("PathCchAddExtension"))(b, BIG, EXTS[j]); emit("AddExtension", 0, in, EXTS[j], hr, b, 0);
            copy(b, in); hr = ((ext_t)get("PathCchRenameExtension"))(b, BIG, EXTS[j]); emit("RenameExtension", 0, in, EXTS[j], hr, b, 0);
        }
        { const WCHAR *p = NULL; HRESULT hr = ((fext_t)get("PathCchFindExtension"))(in, BIG, &p); emit("FindExtension", 0, in, NULL, hr, L"", p ? (LONG)(p - in) : -1); }
        { const WCHAR *p = NULL; HRESULT hr = ((skip_t)get("PathCchSkipRoot"))(in, &p); emit("SkipRoot", 0, in, NULL, hr, L"", p ? (LONG)(p - in) : -1); }
        emit("IsRoot", 0, in, NULL, ((root_t)get("PathCchIsRoot"))(in) != 0, L"", 0);
        { const WCHAR *p = NULL; BOOL r = ((unc_t)get("PathIsUNCEx"))(in, &p); emit("IsUNCEx", 0, in, NULL, r != 0, L"", p ? (LONG)(p - in) : -1); }
    }
    {   /* arguments that are not there */
        HRESULT hr;
        b[0] = 0; hr = com(b, BIG, NULL, L"x", 0); emit("CombineEx-null", 0, L"(null)", L"x", hr, b, 0);
        b[0] = 0; hr = com(b, BIG, L"C:\\a", NULL, 0); emit("CombineEx-null", 0, L"C:\\a", L"(null)", hr, b, 0);
        b[0] = 'z'; b[1] = 0; hr = com(b, BIG, NULL, NULL, 0); emit("CombineEx-null", 0, L"(null)", L"(null)", hr, b, 0);
        b[0] = 'z'; hr = com(b, 0, L"a", L"b", 0); emit("CombineEx-null", 1, L"a", L"b", hr, L"", 0);
        b[0] = 'z'; hr = com(b, 0x8001, L"a", L"b", 0); emit("CombineEx-max", 1, L"a", L"b", hr, L"", 0);
        b[0] = 'z'; hr = can(b, 0x8001, L"a", 0); emit("CanonicalizeEx-max", 1, L"a", NULL, hr, L"", 0);
        copy(b, L"a"); hr = app(b, 0x8001, L"b", 0); emit("AppendEx-max", 1, L"a", L"b", hr, L"", 0);
        copy(b, L"a"); hr = ((two_t)get("PathCchAddBackslash"))(b, 0x8001); emit("AddBackslash-max", 1, L"a", NULL, hr, b, 0);
        copy(b, L"a.b"); hr = ((two_t)get("PathCchRemoveExtension"))(b, 0x8001); emit("RemoveExtension-max", 1, L"a.b", NULL, hr, b, 0);
        copy(b, L"C:\\a"); hr = ((two_t)get("PathCchRemoveFileSpec"))(b, 0x8001); emit("RemoveFileSpec-max", 1, L"C:\\a", NULL, hr, b, 0);
        copy(b, L"C:\\a"); hr = ((two_t)get("PathCchStripToRoot"))(b, 0x8001); emit("StripToRoot-max", 1, L"C:\\a", NULL, hr, b, 0);
        copy(b, L"C:\\a"); hr = ((ext_t)get("PathCchAddExtension"))(b, 0x8001, L"b"); emit("AddExtension-max", 1, L"C:\\a", L"b", hr, b, 0);
        copy(b, L"C:\\aaaa"); hr = ((two_t)get("PathCchRemoveFileSpec"))(b, 3); emit("RemoveFileSpec-short", 0, b, NULL, hr, b, 0);
    }
}
