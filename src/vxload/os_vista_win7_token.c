/* vxload: the part for Windows Vista and 7 (build.sh builds it into those only). */
#include "vxload_int.h"

/* ---- token questions from Windows 8 -------------------------------------------
 * "Is this an app container?" came with Windows 8; Vista and 7 answer
 * "invalid parameter". Programs made for Windows 10 ask it, and so do
 * Windows' own DLLs: Internet Explorer 10 and 11 are the same files on 7 and
 * 8 and go by the version they are told, so InternetOpen fails in a program
 * told Windows 10 (Spotify's setup: "unable to connect", error code 50).
 * The answer is the one every desktop program gets from Windows 8 on.
 * Microsoft Learn, TOKEN_INFORMATION_CLASS: TokenIsAppContainer "nonzero if
 * the token is an app container token"; TokenAppContainerSid "if the token is
 * not associated with an app container ... points to NULL";
 * TokenAppContainerNumber "for tokens that are not app container tokens,
 * this value is zero". */
typedef NTSTATUS (NTAPI *qit_fn)(HANDLE, ULONG, PVOID, ULONG, PULONG);
static void *g_real_qit;

static NTSTATUS NTAPI hook_qit(HANDLE token, ULONG cls, PVOID buf, ULONG len, PULONG ret)
{
    qit_fn real = (qit_fn)g_real_qit;
    NTSTATUS st = real(token, cls, buf, len, ret);
    ULONG type, got, need, i;
    if (st != (NTSTATUS)0xC0000003 /* STATUS_INVALID_INFO_CLASS */) return st;
    if (cls == 40 /* TokenIsRestricted */) {
        ULONG restricted = 0;
        BYTE sbuf[256];
        /* Query real TokenRestrictedSids (11): GroupCount > 0 means restricted. */
        st = real(token, 11 /* TokenRestrictedSids */, sbuf, sizeof(sbuf), &got);
        if (st >= 0 && got >= sizeof(ULONG)) restricted = (*(ULONG *)sbuf != 0) ? 1 : 0;
        else if (st == VX_TOO_SMALL) restricted = 1;
        else if (st < 0) return st;
        if (ret) *ret = sizeof(ULONG);
        if (!buf || len < sizeof(ULONG)) return VX_TOO_SMALL;
        *(ULONG *)buf = restricted;
        return 0;
    }
    if (cls == 31 /* TokenAppContainerSid */ || cls == 41 /* TokenProcessTrustLevel */) need = sizeof(PVOID);
    else if (cls == 29 /* TokenIsAppContainer */ || cls == 32 /* TokenAppContainerNumber */) need = sizeof(ULONG);
    else return st;
    /* a real token, that may be asked? (Windows looks at the question first) */
    if ((st = real(token, 8 /* TokenType */, &type, sizeof(type), &got)) < 0) return st;
    if (ret) *ret = need;
    if (!buf || len < need) return VX_TOO_SMALL;
    for (i = 0; i < need; i++) ((BYTE *)buf)[i] = 0;
    return 0;
}

void token_hook(void) { stub_hook("NtQueryInformationToken", (void *)hook_qit, &g_real_qit); }
