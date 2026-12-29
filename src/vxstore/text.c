/* text.c - reading JSON, and the YAML of winget's manifests, where they lie: a value is a piece of the text. */
#include "store.h"

static BOOL space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
static void trim(span *t)
{
    while (t->n && space(*t->s)) t->s++, t->n--;
    while (t->n && space(t->s[t->n - 1])) t->n--;
}

/* how long the value at the beginning of t is (0: none) */
static DWORD value_length(span t)
{
    DWORD i = 0, depth = 0;
    while (i < t.n) {
        char c = t.s[i];
        if (c == '"') {
            for (i++; i < t.n && t.s[i] != '"'; i++) if (t.s[i] == '\\') i++;
            if (i >= t.n) return 0;
            i++;
            if (!depth) return i;
            continue;
        }
        if (c == '{' || c == '[') depth++;
        else if (c == '}' || c == ']') {
            if (!depth) return i;
            if (!--depth) return i + 1;
        } else if (!depth && (c == ',' || space(c))) return i;
        i++;
    }
    return depth ? 0 : i;
}

/* the next value of what is inside brackets, and the comma or colon behind it */
static BOOL take(span *t, span *v)
{
    DWORD n;
    trim(t);
    if (!t->n || !(n = value_length(*t))) return FALSE;
    v->s = t->s; v->n = n;
    t->s += n; t->n -= n;
    trim(t);
    if (t->n && (*t->s == ',' || *t->s == ':')) t->s++, t->n--;
    return TRUE;
}

static BOOL inside(span *t, char open)
{
    trim(t);
    if (t->n < 2 || *t->s != open) return FALSE;
    t->s++; t->n -= 2;
    return TRUE;
}

span json_member(span o, const char *name)
{
    static const span none;
    SIZE_T n = vx_strlen(name), i;
    span k, v;
    if (!inside(&o, '{')) return none;
    while (take(&o, &k)) {
        /* (a colon ends no value: "a" : 1 is read as "a", then 1) */
        if (!take(&o, &v)) return none;
        if (k.n != n + 2 || *k.s != '"') continue;
        for (i = 0; i < n && k.s[i + 1] == name[i]; i++) ;
        if (i == n) return v;
    }
    return none;
}

BOOL json_next(span *a, span *item)
{
    trim(a);
    if (a->n && *a->s == '[' && !inside(a, '[')) return FALSE;
    return take(a, item);
}

static int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

/* "..." of JSON and of YAML: the same but for \x41, \U0001F600 and a few more */
static void quoted(span t, WCHAR *out, SIZE_T cch)
{
    SIZE_T o = 0;
    DWORD i = 1, k;
    while (i + 1 < t.n && o + 2 < cch) {
        char c = t.s[i];
        DWORD digits, v = 0;
        if (c != '\\') {
            int w;
            for (k = i; k + 1 < t.n && t.s[k] != '\\' && k - i < 256; k++) ;
            if (k - i == 256) while (k > i && (t.s[k] & 0xC0) == 0x80) k--;         /* (not in the middle of a character) */
            if (k == i) return;
            if (k - i > cch - 1 - o) { k = i + (DWORD)(cch - 1 - o); while (k > i && (t.s[k] & 0xC0) == 0x80) k--; if (k == i) break; }
            w = MultiByteToWideChar(CP_UTF8, 0, t.s + i, (int)(k - i), out + o, (int)(cch - 1 - o));
            if (w <= 0) break;
            o += (SIZE_T)w;
            i = k;
            continue;
        }
        c = t.s[i + 1];
        i += 2;
        digits = c == 'u' ? 4 : c == 'x' ? 2 : c == 'U' ? 8 : 0;
        if (!digits) {
            if (c == '\r' || c == '\n') {                     /* YAML: the line goes on without a space */
                while (i + 1 < t.n && space(t.s[i])) i++;
                continue;
            }
            out[o++] = c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' || c == 'f' || c == '0' ? ' ' : (WCHAR)(BYTE)c;
            continue;
        }
        for (k = 0; k < digits && i + 1 < t.n && hex(t.s[i]) >= 0; k++, i++) v = v << 4 | (DWORD)hex(t.s[i]);
        if (v > 0xFFFF && v < 0x110000) { out[o++] = (WCHAR)(0xD7C0 + (v >> 10)); out[o++] = (WCHAR)(0xDC00 | (v & 0x3FF)); }
        else out[o++] = v && v < 0x10000 ? (WCHAR)v : '?';
    }
    out[o] = 0;
}

static void plain(span t, WCHAR *out, SIZE_T cch)
{
    int w;
    DWORD n = t.n < cch - 1 ? t.n : (DWORD)cch - 1;
    while (n && n < t.n && (t.s[n] & 0xC0) == 0x80) n--;
    w = n ? MultiByteToWideChar(CP_UTF8, 0, t.s, (int)n, out, (int)cch - 1) : 0;
    out[w > 0 ? w : 0] = 0;
}

void json_text(span t, WCHAR *out, SIZE_T cch)
{
    out[0] = 0;
    if (t.n >= 2 && *t.s == '"') quoted(t, out, cch);
}

/* ---- YAML, as the program that writes winget's manifests puts it: one "key: value" a line, lists as "- key: value";
 * long texts go on in the next line, further in ---- */
BOOL line_next(span *t, span *line)
{
    DWORD i;
    if (!t->n) return FALSE;
    for (i = 0; i < t->n && t->s[i] != '\n'; i++) ;
    line->s = t->s; line->n = i;
    if (line->n && line->s[line->n - 1] == '\r') line->n--;
    if (i < t->n) i++;
    t->s += i; t->n -= i;
    return TRUE;
}

span yaml_value(span l, DWORD indent, const char *key)
{
    static const span none;
    SIZE_T n = vx_strlen(key), i;
    if (l.n < indent + n + 1) return none;
    for (i = 0; i < n; i++) if (l.s[indent + i] != key[i]) return none;
    if (l.s[indent + n] != ':') return none;
    l.s += indent + n + 1; l.n -= indent + (DWORD)n + 1;
    trim(&l);
    return l;
}

void yaml_text(span t, WCHAR *out, SIZE_T cch)
{
    SIZE_T i, o = 0;
    out[0] = 0;
    if (t.n >= 2 && *t.s == '"') { quoted(t, out, cch); return; }
    if (t.n >= 2 && *t.s == '\'' && t.s[t.n - 1] == '\'') {
        t.s++; t.n -= 2;
        plain(t, out, cch);
        for (i = 0; out[i]; i++) { out[o++] = out[i]; if (out[i] == '\'' && out[i + 1] == '\'') i++; }
        out[o] = 0;
        return;
    }
    plain(t, out, cch);
}

void clean(WCHAR *s)
{
    for (; *s; s++) if (*s < ' ' || *s == 0x7F || (*s >= 0x202A && *s <= 0x202E) || (*s >= 0x2066 && *s <= 0x2069)) *s = ' ';
}
