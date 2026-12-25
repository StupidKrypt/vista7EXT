/* cap.exe <n> - what VistaExt asks Windows for, where Wine takes more than Windows.
 *
 * 1. How long an attribute list?
 * Vista refuses more than 3 (InitializeProcThreadAttributeList fails with error
 * 87), Windows 7 more than 8, 8.0 more than 11, 8.1 more than 12. Wine takes any
 * number, but keeps it where Windows does: the second DWORD of the list.
 *
 * 2. Is shared memory with an access list given a name? Windows before 8.1 ignores
 * the list of one without (Wine does not). And not where every process looks:
 * a sandboxed child may not put a name there. */
#include "../../src/common/vx.h"
#include <winternl.h>
#include "../../src/common/console.h"

static BOOL named(BOOL dacl)
{
    static ULONG_PTR buf[200];
    const UNICODE_STRING *n = (void *)buf;
    ACL acl;
    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), &sd, FALSE };
    HANDLE h;
    ULONG got = 0;
    SIZE_T i;
    BOOL in_bno = FALSE;
    InitializeAcl(&acl, sizeof(acl), ACL_REVISION);
    InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(&sd, TRUE, &acl, FALSE);
    vx_memset(buf, 0, sizeof(buf));
    h = CreateFileMappingW(INVALID_HANDLE_VALUE, dacl ? &sa : NULL, PAGE_READWRITE, 0, 65536, NULL);
    if (!h) { con_print(L"  CreateFileMapping: error %u\r\n", GetLastError()); return FALSE; }
    NtQueryObject(h, ObjectNameInformation, buf, sizeof(buf) - 2, &got);
    CloseHandle(h);
    for (i = 0; n->Buffer && i + 16 < n->Length / sizeof(WCHAR); i++) if (!vx_wcsnicmp(n->Buffer + i, L"BaseNamedObjects", 16)) in_bno = TRUE;
    con_print(L"  a section %s access list: \"%s\"\r\n", dacl ? L"with an" : L"without", n->Buffer ? n->Buffer : L"");
    return dacl ? n->Length && !in_bno : !n->Length;
}

int wmain(int argc, WCHAR **argv)
{
    static ULONG_PTR room[200];
    DWORD want, most = argc > 1 ? argv[1][0] - '0' : 0, bad = 0;
    if (argc > 1 && argv[1][1]) most = most * 10 + argv[1][1] - '0';
    for (want = 1; want <= 28; want++) {
        SIZE_T need = 0, size;
        LPPROC_THREAD_ATTRIBUTE_LIST l = (void *)room;
        DWORD cap;
        InitializeProcThreadAttributeList(NULL, want, 0, &need);
        size = need;
        if (!need || !InitializeProcThreadAttributeList(l, want, 0, &size)) { con_print(L"  %u attributes: error %u\r\n", want, GetLastError()); bad++; continue; }
        cap = ((DWORD *)room)[1];
        if (cap != (want < most ? want : most)) { con_print(L"  %u attributes: Windows is asked for %u, and takes %u\r\n", want, cap, most); bad++; }
        DeleteProcThreadAttributeList(l);
    }
    if (!named(TRUE) || !named(TRUE) || !named(FALSE)) { con_print(L"  the name of a section is not as it should be\r\n"); bad++; }
    return bad ? 1 : 0;
}
