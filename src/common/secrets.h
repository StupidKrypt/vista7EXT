/* secrets.h - what is private in a text, replaced by "***".
 * Error reports, logs and "Copy the details" are sent to others. They show
 * command lines (launchers hand a game its sign-in that way, Epic Games:
 * -AUTH_PASSWORD=...), paths with the user's name, and what programs wrote.
 *   vx_mask_secrets   passwords and tokens; names and numbers of accounts
 *   vx_mask_private   these, and: the user's name in a path, e-mail addresses,
 *                     Steam's account numbers, Windows' own (S-1-5-21-...),
 *                     and the names given (this PC's users, the PC)
 * In place: a text only gets shorter or keeps its length. Doing it twice
 * changes nothing. private.c knows the names, and does whole files. */
#ifndef VX_SECRETS_H
#define VX_SECRETS_H

static BOOL vx_ends(const WCHAR *b, const WCHAR *e, const WCHAR *w)
{
    SIZE_T n = vx_wcslen(w);
    return (SIZE_T)(e - b) >= n && !vx_wcsnicmp(e - n, w, n);
}
static BOOL vx_is(const WCHAR *b, const WCHAR *e, const WCHAR *w) { return (SIZE_T)(e - b) == vx_wcslen(w) && vx_ends(b, e, w); }

/* the whole name, or its last part: AUTH_PASSWORD, accessToken, epicuserid */
static BOOL vx_secret_name(const WCHAR *b, const WCHAR *e)
{
    static const WCHAR *const names[] = { L"password", L"passwd", L"pwd", L"passphrase", L"token", L"secret", L"apikey", L"api_key", L"api-key",
                                          L"ticket", L"credential", L"credentials", L"username", L"user_name", L"user-name", L"userid", L"user_id",
                                          L"user-id", L"steamid", L"accountid", L"account_id", L"account-id", L"login", L"email", L"e-mail", L"nickname", L"authorization" };
    UINT i;
    if (vx_ends(b, e, L"publickeytoken")) return FALSE;                 /* (of a .NET library) */
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) if (vx_ends(b, e, names[i])) return TRUE;
    return FALSE;
}

/* the ones that also count in "name: value", where a login may just have "failed" */
static BOOL vx_secret_word(const WCHAR *b, const WCHAR *e)
{
    static const WCHAR *const names[] = { L"password", L"passwd", L"pwd", L"passphrase", L"token", L"secret", L"apikey", L"api_key", L"api-key", L"authorization" };
    UINT i;
    if (vx_ends(b, e, L"publickeytoken")) return FALSE;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) if (vx_ends(b, e, names[i])) return TRUE;
    return FALSE;
}

/* in the part of an address after its "?" */
static BOOL vx_secret_query(const WCHAR *b, const WCHAR *e)
{
    return vx_is(b, e, L"code") || vx_is(b, e, L"key") || vx_is(b, e, L"sig") || vx_is(b, e, L"signature") || vx_is(b, e, L"auth") || vx_is(b, e, L"session");
}

static WCHAR *vx_stars(WCHAR *out, SIZE_T n)
{
    SIZE_T i;
    for (i = 0; i < 3 && i < n; i++) *out++ = '*';
    return out;
}

static void vx_mask_secrets(WCHAR *t)
{
    WCHAR *in = t, *out = t, *name = NULL;       /* name: where the name being read begins, in the output */
    BOOL option = FALSE, quoted = FALSE;         /* a name after - or / ; inside quotes */
    while (*in) {
        WCHAR c = *in;
        BOOL letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (letter) {
            if (!name) {
                WCHAR before = out > t ? out[-1] : ' ';
                name = out;
                option = c == '-' || (before == '/' && (out - 1 == t || out[-2] == ' ' || out[-2] == '"'));
            }
            *out++ = *in++;
            continue;
        }
        if (name && (c == '"' || c == '\'') && vx_secret_name(name, out)) {            /* "name": "value", also 'name' : 'value' */
            const WCHAR *v = in + 1;
            while (*v == ' ') v++;
            if (*v == ':') { v++; while (*v == ' ') v++; } else v = in;
            if (v > in && (*v == '"' || *v == '\'')) {
                const WCHAR *e = v + 1, end = *v++;
                while (*e && *e != end && *e != '\n') e += e[0] == '\\' && e[1] ? 2 : 1;
                while (in < v) *out++ = *in++;
                out = vx_stars(out, (SIZE_T)(e - v));
                in += e - v;
                if (*in == end) *out++ = *in++;
                name = NULL;
                quoted = FALSE;
                continue;
            }
        }
        if (name && c == '>' && name > t && name[-1] == '<' && in[1] != '<' && vx_secret_name(name, out)) {      /* <name>value</name> */
            const WCHAR *v = in + 1, *e = v;
            while (*e && *e != '<' && *e != '\n') e++;
            if (e[0] == '<' && e[1] == '/') {
                *out++ = c;
                out = vx_stars(out, (SIZE_T)(e - v));
                in += 1 + (e - v);
                name = NULL;
                continue;
            }
        }
        if (name && ((c == ':' && !option && vx_secret_word(name, out)) || (c == ' ' && vx_secret_name(name, out)))) {
            /* name: value, name = value, as logs and settings write them */
            const WCHAR *v = in, *e;
            BOOL is = c == ':' && v[1] != ':' && v[1] != '\\' && v[1] != '/';
            if (c == ' ') { while (*v == ' ') v++; is = *v == '=' && v[1] != '='; }
            if (is) {
                v++;
                while (*v == ' ') v++;
                if (c == ':' && vx_ends(name, out, L"authorization")) {        /* Authorization: Basic value */
                    for (e = v; (*e >= 'a' && *e <= 'z') || (*e >= 'A' && *e <= 'Z'); e++) ;
                    if (e > v && *e == ' ' && e[1] > ' ') v = e + 1;
                }
                e = v;
                if (*e == '"' && !quoted) { e++; while (*e && *e != '"' && *e != '\n') e++; if (*e == '"') e++; }
                else while (*e > ' ' && *e != '"' && *e != ',' && *e != ';') e++;
                if (e > v) {
                    while (in < v) *out++ = *in++;
                    out = vx_stars(out, (SIZE_T)(e - v));
                    in += e - v;
                    name = NULL;
                    continue;
                }
            }
        }
        if (name && vx_is(name, out, L"bearer") && c == ' ') {
            const WCHAR *v = ++in;
            *out++ = ' ';
            while (*in > ' ' && *in != '"' && *in != ',') in++;
            out = vx_stars(out, (SIZE_T)(in - v));
            name = NULL;
            continue;
        }
        if (name && (vx_secret_name(name, out) || (c == '=' && name > t && (name[-1] == '?' || name[-1] == '&') && vx_secret_query(name, out))) &&
            (c == '=' || (c == ':' && option) || (c == ' ' && option && !quoted && in[1] && in[1] != ' ' && in[1] != '-' && in[1] != '/'))) {
            const WCHAR *v = in + 1;
            BOOL q = *v == '"' && !quoted;
            SIZE_T n;
            if (c == ' ' && vx_wcsnicmp(name, L"--no-", 5) == 0) { name = NULL; *out++ = *in++; continue; }
            if (q) { v++; while (*v && *v != '"') v++; if (*v) v++; }
            else while (*v && *v != '"' && *v != '&' && *v != '\r' && *v != '\n' && (quoted || *v != ' ')) v++;
            n = (SIZE_T)(v - (in + 1));
            q = c == ' ' && vx_is(name, out, L"-login");                 /* Steam: -login <name> <password> */
            *out++ = c;
            out = vx_stars(out, n);
            in += 1 + n;
            if (q && *in == ' ' && in[1] > ' ' && in[1] != '-' && in[1] != '/' && in[1] != '"') {
                *out++ = *in++;
                for (n = 0; *in > ' '; in++) n++;
                out = vx_stars(out, n);
            }
            name = NULL;
            continue;
        }
        name = NULL;
        if (c == '"') quoted = !quoted;
        else if (c == '\n') quoted = FALSE;                             /* (a file's lines each begin afresh) */
        *out++ = *in++;
    }
    *out = 0;
}

static BOOL vx_word(WCHAR c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c > 127; }

/* how much of <s> is a user's folder name (0: none, or everybody's) */
static SIZE_T vx_folder_name(const WCHAR *s)
{
    static const WCHAR *const all[] = { L"Public", L"Default", L"Default User", L"All Users", L"LocalService", L"NetworkService" };
    SIZE_T n = 0, sp = 0;
    UINT i;
    while (n < 64 && s[n] >= ' ' && s[n] != '\\' && s[n] != '/' && s[n] != '"' && s[n] != '<' && s[n] != '>' && s[n] != '|' && s[n] != ':' &&
           s[n] != '*' && s[n] != '?' && s[n] != '%' && s[n] != ';' && s[n] != ',' && s[n] != '\'') { if (s[n] == ' ' && !sp) sp = n; n++; }
    if (s[n] != '\\' && s[n] != '/' && s[n] != '"' && sp) n = sp;       /* the path ends there: other words may follow */
    for (i = 0; i < sizeof(all) / sizeof(all[0]); i++) if (vx_is(s, s + n, all[i])) return 0;
    return n;
}

static void vx_mask_private(WCHAR *t, const WCHAR *const *names, int nnames)
{
    static const WCHAR *const roots[] = { L"Users", L"Documents and Settings" };
    WCHAR *in, *out;
    int i;
    vx_mask_secrets(t);
    for (in = out = t; *in; ) {
        WCHAR before = out > t ? out[-1] : 0;
        SIZE_T n = 0, k;
        if (*in == '\\' || *in == '/') {                                 /* \Users\<name>, also written /Users/ and \\Users\\ */
            for (i = 0; i < 2 && !n; i++) {
                SIZE_T r = vx_wcslen(roots[i]);
                if (vx_wcsnicmp(in + 1, roots[i], r) || (in[1 + r] != '\\' && in[1 + r] != '/')) continue;
                k = 1 + r;
                while (in[k] == '\\' || in[k] == '/') k++;
                if ((n = vx_folder_name(in + k)) != 0) { while (k--) *out++ = *in++; out = vx_stars(out, n); in += n; }
            }
            if (n) continue;
        }
        if (!vx_word(before)) {
            if (!vx_wcsnicmp(in, L"S-1-5-21-", 9)) {                      /* the PC's (or domain's) number, not which user of it */
                SIZE_T last = 0;
                for (k = 9; (in[k] >= '0' && in[k] <= '9') || (in[k] == '-' && in[k + 1] >= '0' && in[k + 1] <= '9'); k++) if (in[k] == '-') last = k;
                if (last > 9) { for (k = 0; k < 9; k++) *out++ = *in++; out = vx_stars(out, last - 9); in += last - 9; continue; }
            }
            if (!vx_wcsnicmp(in, L"7656119", 7)) {
                for (k = 7; in[k] >= '0' && in[k] <= '9'; k++) ;
                if (k == 17 && !vx_word(in[k])) { out = vx_stars(out, 3); in += k; continue; }
            }
            for (i = 0; i < nnames && !n; i++) {
                k = vx_wcslen(names[i]);
                if (k && !vx_wcsnicmp(in, names[i], k) && !vx_word(in[k]) &&
                    vx_wcsnicmp(in + k, L".exe", 4) && vx_wcsnicmp(in + k, L".dll", 4)) n = k;    /* (a program of that name) */
            }
            if (n) { out = vx_stars(out, n); in += n; continue; }
        }
        if (*in == '@' && vx_word(before)) {
            WCHAR *b = out;
            SIZE_T dot = 0;
            while (b > t && (vx_word(b[-1]) || b[-1] == '.' || b[-1] == '-' || b[-1] == '+')) b--;
            for (k = 1; vx_word(in[k]) || in[k] == '-' || (in[k] == '.' && vx_word(in[k + 1])); k++) if (in[k] == '.') dot = k;
            if (dot > 1 && k - dot > 2 && !(in[dot + 1] >= '0' && in[dot + 1] <= '9') && !(in[2] == 'x' && in[3] == '.')) {      /* (icon@2x.png) */
                out = vx_stars(b, 3);
                in += k;
                continue;
            }
        }
        *out++ = *in++;
    }
    *out = 0;
}
#endif
