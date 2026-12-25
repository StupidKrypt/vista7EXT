/* secrets.h - passwords and tokens on a command line, replaced by "***".
 * Error reports, crash logs and "Copy the details" show the command line, and
 * people send those to others. Launchers hand a game its sign-in that way
 * (Epic Games: -AUTH_PASSWORD=...). In place: the text only gets shorter or
 * keeps its length (a value of one or two characters is left out whole). */
#ifndef VX_SECRETS_H
#define VX_SECRETS_H

static BOOL vx_secret_name(const WCHAR *b, const WCHAR *e)
{
    static const WCHAR *const names[] = { L"password", L"passwd", L"pwd", L"passphrase", L"token", L"secret", L"apikey", L"api_key", L"api-key",
                                          L"ticket", L"credential", L"credentials" };
    UINT i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {            /* the whole name, or its last part: AUTH_PASSWORD, accessToken */
        SIZE_T n = vx_wcslen(names[i]);
        if ((SIZE_T)(e - b) >= n && !vx_wcsnicmp(e - n, names[i], n)) return TRUE;
    }
    return FALSE;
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
        if (name && vx_secret_name(name, out) &&
            (c == '=' || (c == ':' && option) || (c == ' ' && option && !quoted && in[1] && in[1] != ' ' && in[1] != '-' && in[1] != '/'))) {
            const WCHAR *v = in + 1;
            BOOL q = *v == '"' && !quoted;
            SIZE_T n;
            int i;
            if (c == ' ' && vx_wcsnicmp(name, L"--no-", 5) == 0) { name = NULL; *out++ = *in++; continue; }
            if (q) { v++; while (*v && *v != '"') v++; if (*v) v++; }
            else while (*v && *v != '"' && *v != '&' && (quoted || *v != ' ')) v++;
            n = (SIZE_T)(v - (in + 1));
            *out++ = c;
            for (i = 0; i < 3 && (SIZE_T)i < n; i++) *out++ = '*';
            in += 1 + n;
            name = NULL;
            continue;
        }
        name = NULL;
        if (c == '"') quoted = !quoted;
        *out++ = *in++;
    }
    *out = 0;
}
#endif
